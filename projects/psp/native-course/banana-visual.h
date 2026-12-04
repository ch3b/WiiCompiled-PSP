#pragma once

#include <pspgu.h>
#include <pspgum.h>
#include <pspkernel.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <span>
#include <cstdint>

namespace BananaVisual {
struct Instance {
    ScePspFVector3 position, right, up, forward;
    float scale;
};

struct SourceVertex {
    float u, v;
    uint8_t color[4];
    ScePspFVector3 normal, position;
};

struct Header {
    char magic[8];
    uint32_t size, bodyVertices, shadowVertices, body, shadow, mips[3];
    float scaleS, scaleT, translateS, translateT, baseLod, environmentLod;
    uint32_t environment, red, green, blue;
};

struct Vertex {
    float u, v;
    uint32_t color;
    float x,y,z;
};

static_assert(sizeof(Header)==80 && sizeof(SourceVertex)==36 && sizeof(Vertex)==24);
constexpr unsigned BodyVertices = 102 * 3, MaxInstances = 16;
constexpr unsigned ScratchStride = 512, ScratchRows = 288, ScratchBytes = ScratchStride * ScratchRows * 4;

class Model {
public:
    bool Load()
    {
        auto* file = std::fopen("banana.psp","rb");
        if (!file) return false;
        Header header{};
        const bool valid = std::fread(&header, sizeof(header), 1, file) == 1 &&
            std::memcmp(header.magic,"WCBANAN1",8)==0 &&
            header.size < 65536 && header.size >= sizeof(Header)+4 &&
            header.bodyVertices==BodyVertices && header.shadowVertices==44*3 &&
            Fits(header,header.body,sizeof(SourceVertex)*BodyVertices) &&
            Fits(header,header.shadow,sizeof(ScePspFVector3)*header.shadowVertices) &&
            Fits(header,header.environment,32*32*4) &&
            Fits(header,header.mips[0],64*128*4) && Fits(header,header.mips[1],32*64*4) &&
            Fits(header,header.mips[2],16*32*4);
        if (!valid) {
            std::fclose(file);
            return false;
        }
        auto data = std::make_unique<uint8_t[]>(header.size);
        std::memcpy(data.get(),&header,sizeof(header));
        const auto bytes = header.size - sizeof(header);
        const bool loaded = std::fread(data.get()+sizeof(header),1,bytes,file)==bytes;
        std::fclose(file);
        if (!loaded) return false;
        header_ = header;
        data_ = std::move(data);
        std::memcpy(&alpha_,data_.get()+header_.size-4,4);
        if (alpha_ > 255) return false;
        const auto* source=reinterpret_cast<const SourceVertex*>(data_.get()+header_.body);
        for (unsigned i=0;i<BodyVertices;++i) {
            const auto& v=source[i];
            const auto& c=v.color;
            const auto& p=v.position;
            radius_=std::max(radius_,std::sqrt(Dot(p,p)));
            diffuse_[i]={v.u,v.v,Rgba(c[0],c[1],c[2],alpha_),p.x,p.y,p.z};
            tint_[i]={v.u,v.v,Rgba(header_.red*(255-c[0])/255, header_.green*(255-c[1])/255,
                                  header_.blue*(255-c[2])/255,255),p.x,p.y,p.z};
        }
        sceKernelDcacheWritebackRange(data_.get(),header_.size);
        sceKernelDcacheWritebackRange(diffuse_.data(),sizeof(diffuse_));
        sceKernelDcacheWritebackRange(tint_.data(),sizeof(tint_));
        return true;
    }

    float Radius() const { return radius_; }

    unsigned Draw(std::span<const Instance> instances, ScePspFVector3 right, ScePspFVector3 up,
                  unsigned scratchAt, const void* target, uintptr_t vram)
    {
        if (!data_ || instances.empty()) return 0;
        const auto* source=reinterpret_cast<const SourceVertex*>(data_.get()+header_.body);
        unsigned count=0;
        // Three passes evaluate the authored two-texture TEV color using an RGBA scratch target.
        sceGuDrawBufferList(GU_PSM_8888,reinterpret_cast<void*>(scratchAt),ScratchStride);
        // On PSP the framebuffer's alpha byte is also its stencil plane.
        sceGuPixelMask(0);
        sceGuClearColor(0);
        sceGuClearStencil(0);
        sceGuClear(GU_COLOR_BUFFER_BIT | GU_STENCIL_BUFFER_BIT);
        sceGuEnable(GU_DEPTH_TEST);
        sceGuDepthFunc(GU_GEQUAL);
        sceGuDepthMask(GU_FALSE);
        sceGuDisable(GU_ALPHA_TEST);
        sceGuDisable(GU_BLEND);
        sceGuDisable(GU_CULL_FACE);
        sceGuDisable(GU_FRAGMENT_2X);
        sceGuPixelMask(0);
        sceGuEnable(GU_TEXTURE_2D);
        sceGuTexMode(GU_PSM_8888,2,0,GU_FALSE);
        for (unsigned mip=0;mip<3;++mip)
            sceGuTexImage(mip,64>>mip,128>>mip,64>>mip,data_.get()+header_.mips[mip]);
        sceGuTexWrap(GU_REPEAT,GU_REPEAT);
        sceGuTexFilter(GU_LINEAR_MIPMAP_LINEAR,GU_LINEAR);
        sceGuTexLevelMode(GU_TEXTURE_AUTO,header_.baseLod);
        sceGuTexFunc(GU_TFX_MODULATE,GU_TCC_RGBA);
        for (const auto& instance:instances) {
            SetModel(instance);
            Emit(diffuse_.data());
        }

        // Add the raster-color complement of the authored base TEV register.
        sceGuDepthFunc(GU_EQUAL);
        sceGuDepthMask(GU_TRUE);
        sceGuPixelMask(0xff000000u);
        sceGuEnable(GU_BLEND);
        sceGuBlendFunc(GU_ADD,GU_FIX,GU_FIX,0xffffffff,0xffffffff);
        sceGuDisable(GU_TEXTURE_2D);
        for (const auto& instance:instances) {
            SetModel(instance);
            Emit(tint_.data());
        }

        // Add the normal-projected shell_spe RGB scaled by the base stage's alpha.
        sceGuEnable(GU_TEXTURE_2D);
        sceGuTexMode(GU_PSM_8888,0,0,GU_FALSE);
        sceGuTexImage(0,32,32,32,data_.get()+header_.environment);
        sceGuTexWrap(GU_CLAMP,GU_CLAMP);
        sceGuTexFilter(GU_LINEAR,GU_LINEAR);
        sceGuTexLevelMode(GU_TEXTURE_AUTO,header_.environmentLod);
        sceGuTexFunc(GU_TFX_REPLACE,GU_TCC_RGB);
        sceGuBlendFunc(GU_ADD,GU_DST_ALPHA,GU_FIX,0,0xffffffff);
        for (const auto& instance:instances) {
            auto& vertices=environment_[count++];
            for (unsigned i=0;i<BodyVertices;++i) {
                const auto& n=source[i].normal;
                ScePspFVector3 world{
                    instance.right.x*n.x + instance.up.x*n.y + instance.forward.x*n.z,
                    instance.right.y*n.x + instance.up.y*n.y + instance.forward.y*n.z,
                    instance.right.z*n.x + instance.up.z*n.y + instance.forward.z*n.z};
                const float length=std::sqrt(Dot(world,world));
                auto& vertex=vertices[i];
                vertex=diffuse_[i];
                vertex.u=(.5f+.5f*Dot(world,right)/length)*header_.scaleS+header_.translateS;
                vertex.v=(.5f-.5f*Dot(world,up)/length)*header_.scaleT+header_.translateT;
            }
            sceKernelDcacheWritebackRange(vertices.data(),sizeof(vertices));
            SetModel(instance);
            Emit(vertices.data());
        }

        // The authored last stage outputs K3A. Also use that nonzero alpha as coverage
        // when compositing the otherwise opaque, already depth-tested Banana fragments.
        sceGuPixelMask(0x00ffffffu);
        sceGuDisable(GU_BLEND);
        sceGuDisable(GU_TEXTURE_2D);
        sceGuStencilFunc(GU_ALWAYS, alpha_, 255);
        sceGuStencilOp(GU_KEEP, GU_KEEP, GU_REPLACE);
        sceGuEnable(GU_STENCIL_TEST);
        for (const auto& instance:instances) {
            SetModel(instance);
            Emit(diffuse_.data());
        }
        sceGuPixelMask(0);
        sceGuDisable(GU_STENCIL_TEST);
        sceGuDrawBufferList(GU_PSM_5650,const_cast<void*>(target),ScratchStride);
        sceGuTexFlush();
        sceGuDepthFunc(GU_GEQUAL);
        sceGuDisable(GU_DEPTH_TEST);
        sceGuEnable(GU_ALPHA_TEST);
        sceGuAlphaFunc(GU_GREATER,0,255);
        sceGuEnable(GU_TEXTURE_2D);
        sceGuTexMode(GU_PSM_8888,0,0,GU_FALSE);
        sceGuTexFilter(GU_NEAREST,GU_NEAREST);
        sceGuTexFunc(GU_TFX_REPLACE,GU_TCC_RGBA);
        // Both texture image heights are powers of two within the reserved scratch region.
        Blit(vram+scratchAt,0,256,256);
        Blit(vram+scratchAt+256*ScratchStride*4,256,16,32);
        sceGuDisable(GU_ALPHA_TEST);
        sceGuTexFilter(GU_LINEAR,GU_LINEAR);
        sceGumLoadIdentity();
        return count;
    }

private:
    static bool Fits(const Header& header, unsigned offset, size_t bytes)
    {
        return offset>=sizeof(Header) && !(offset&15) && offset<=header.size && bytes<=header.size-offset;
    }

    static uint32_t Rgba(unsigned r,unsigned g,unsigned b,unsigned a)
    {
        return r|(g<<8)|(b<<16)|(a<<24);
    }

    static float Dot(ScePspFVector3 a,ScePspFVector3 b)
    {
        return a.x*b.x+a.y*b.y+a.z*b.z;
    }

    static void SetModel(const Instance& pose)
    {
        const float s=pose.scale;
        ScePspFMatrix4 matrix{
            {pose.right.x*s,pose.right.y*s,pose.right.z*s,0.f},
            {pose.up.x*s,pose.up.y*s,pose.up.z*s,0.f},
            {pose.forward.x*s,pose.forward.y*s,pose.forward.z*s,0.f},
            {pose.position.x,pose.position.y,pose.position.z,1.f}};
        sceGumLoadMatrix(&matrix);
    }

    static void Emit(const Vertex* vertices)
    {
        sceGumDrawArray(GU_TRIANGLES,GU_TEXTURE_32BITF|GU_COLOR_8888|GU_VERTEX_32BITF|GU_TRANSFORM_3D,
                        BodyVertices,nullptr,vertices);
    }

    static void Blit(uintptr_t pixels, unsigned row, unsigned height, unsigned texHeight)
    {
        struct SpriteVertex { float u,v,x,y,z; };
        auto* verts=static_cast<SpriteVertex*>(sceGuGetMemory(2*sizeof(SpriteVertex)));
        verts[0]={0,0,0,float(row),0};
        verts[1]={480.f,float(height),480.f,float(row+height),0};
        sceGuTexImage(0,512,texHeight,512,reinterpret_cast<void*>(pixels));
        sceGuDrawArray(GU_SPRITES,GU_TEXTURE_32BITF|GU_VERTEX_32BITF|GU_TRANSFORM_2D,2,nullptr,verts);
    }

    Header header_{};
    std::unique_ptr<uint8_t[]> data_;
    uint32_t alpha_{};
    float radius_{};
    alignas(16) std::array<Vertex,BodyVertices> diffuse_{}, tint_{};
    alignas(16) std::array<std::array<Vertex,BodyVertices>,MaxInstances> environment_{};
};
}
