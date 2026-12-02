#include "farm-actors.h"
#include <cstdint>
#include "guard-clip.h"

#include <game/field/BoxColManager.hh>
#include <game/field/ObjectDirector.hh>
#include <game/field/obj/ObjectChoropu.hh>
#include <game/field/obj/ObjectCow.hh>
#include <game/system/RaceManager.hh>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <pspgu.h>
#include <pspgum.h>
#include <pspkernel.h>

namespace {
using CourseClip::Vertex;
using namespace Kinoko::Field;
constexpr long MaxPackBytes = 512 * 1024;
constexpr unsigned MaxVertices = 8192;
constexpr unsigned VertexType = GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF |
                                GU_INDEX_16BIT | GU_TRANSFORM_3D;
constexpr unsigned Cutout = 2, Blend = 4, DoubleRgb = 8;
constexpr float WorldScale = .01f;
enum ModelId { Cow, Mole, Hole, ModelCount };
enum CowClip { Wait, Walk, EatStart, Eat, EatEnd };

struct Header {
    char magic[8];
    unsigned size, models, textures, draws, clips;
};
struct Model {
    unsigned firstDraw, drawCount, firstClip, clipCount, bones;
    float radius;
};
struct Texture {
    unsigned offset;
    uint16_t width, height, flags;
    uint8_t wrapU, wrapV;
};
struct DrawBatch {
    unsigned vertices, indices, vertexCount, indexCount, material;
};
struct Clip {
    unsigned offset, frames, loop;
};
struct SkinVertex {
    Vertex point;
    unsigned bone;
};
using SkinMatrix = float[3][4];
static_assert(sizeof(Header) == 28 && sizeof(Model) == 24 && sizeof(Texture) == 12);
static_assert(sizeof(DrawBatch) == 20 && sizeof(Clip) == 12 && sizeof(SkinVertex) == 28);

struct Tables {
    explicit Tables(const unsigned char* data)
        : header(*reinterpret_cast<const Header*>(data)),
          models(reinterpret_cast<const Model*>(&header + 1)),
          textures(reinterpret_cast<const Texture*>(models + ModelCount)),
          batches(reinterpret_cast<const DrawBatch*>(textures + header.textures)),
          clips(reinterpret_cast<const Clip*>(batches + header.draws)) {}

    const Header& header;
    const Model* models;
    const Texture* textures;
    const DrawBatch* batches;
    const Clip* clips;
};

bool Fits(unsigned size, unsigned at, unsigned count)
{
    return at <= size && count <= size - at;
}

unsigned TextureBytes(const Texture& tex)
{
    unsigned bytes = 0;
    for (unsigned i = 0; i <= ((tex.flags >> 1) & 3u); ++i)
        bytes += 2u * (tex.width >> i) * (tex.height >> i);
    return bytes;
}

bool Valid(const unsigned char* data, unsigned size)
{
    if (size < sizeof(Header)) return false;
    const auto& h = *reinterpret_cast<const Header*>(data);
    if (std::memcmp(h.magic, "WCFARM01", 8) || h.size != size ||
        h.models != ModelCount || !h.textures || h.textures > 8 ||
        !h.draws || h.draws > 16 || h.clips != 9)
        return false;
    const unsigned tableEnd = sizeof(Header) + ModelCount * sizeof(Model) +
        h.textures * sizeof(Texture) + h.draws * sizeof(DrawBatch) + h.clips * sizeof(Clip);
    if (tableEnd > size) return false;
    const auto hasBlob = [&](unsigned offset, unsigned count) {
        return offset >= tableEnd && !(offset & 15) && Fits(size, offset, count);
    };
    const Tables table(data);
    for (unsigned i = 0; i < h.textures; ++i) {
        const auto& tex = table.textures[i];
        const auto minSide = std::min(tex.width, tex.height);
        if (minSide < 8 || tex.width > 128 || tex.height > 128 ||
            (tex.width & (tex.width - 1)) || (tex.height & (tex.height - 1)) ||
            tex.flags & ~7u || (minSide >> ((tex.flags >> 1) & 3u)) < 8 ||
            tex.wrapU > 1 || tex.wrapV > 1 || !hasBlob(tex.offset, TextureBytes(tex)))
            return false;
    }
    constexpr unsigned RequiredClips[]{7, 2, 0};
    unsigned nextBatch = 0, nextClip = 0;
    for (unsigned i = 0; i < ModelCount; ++i) {
        const auto& model = table.models[i];
        if (model.firstDraw != nextBatch || model.firstClip != nextClip ||
            model.clipCount != RequiredClips[i] || !model.drawCount ||
            !model.bones || model.bones > 16 || !(model.radius > 0 && model.radius < 20) ||
            !Fits(h.draws, model.firstDraw, model.drawCount) ||
            !Fits(h.clips, model.firstClip, model.clipCount))
            return false;
        nextBatch += model.drawCount;
        nextClip += model.clipCount;
        for (unsigned j = model.firstDraw; j < nextBatch; ++j) {
            const auto& draw = table.batches[j];
            if (!draw.vertexCount || draw.vertexCount > 1024 || !draw.indexCount ||
                draw.indexCount > 4096 || draw.indexCount % 3 ||
                (draw.material & 0xffff) >= h.textures ||
                (draw.material >> 16) & ~(Cutout | Blend | DoubleRgb) ||
                !hasBlob(draw.vertices, draw.vertexCount * sizeof(SkinVertex)) ||
                !hasBlob(draw.indices, draw.indexCount * sizeof(uint16_t)))
                return false;
            const auto* vertices = reinterpret_cast<const SkinVertex*>(data + draw.vertices);
            const auto* indices = reinterpret_cast<const uint16_t*>(data + draw.indices);
            for (unsigned vertex = 0; vertex < draw.vertexCount; ++vertex)
                if (vertices[vertex].bone >= model.bones) return false;
            for (unsigned index = 0; index < draw.indexCount; ++index)
                if (indices[index] >= draw.vertexCount) return false;
        }
        for (unsigned j = model.firstClip; j < nextClip; ++j) {
            const auto& clip = table.clips[j];
            if (!clip.frames || clip.frames > 240 || clip.loop > 1 ||
                !hasBlob(clip.offset, clip.frames * model.bones * sizeof(SkinMatrix)))
                return false;
        }
    }
    return nextBatch == h.draws && nextClip == h.clips;
}

float Dot(const ScePspFVector3& a, const ScePspFVector3& b)
{
    return a.x*b.x + a.y*b.y + a.z*b.z;
}

bool Visible(const FarmActors::View& view, const ScePspFVector3& position, float radius)
{
    const ScePspFVector3 relative{position.x - view.eye.x,
                                 position.y - view.eye.y,
                                 position.z - view.eye.z};
    const float depth = Dot(relative, view.forward);
    return depth + radius >= 1 && depth - radius <= 4000 &&
        std::abs(Dot(relative, view.right)) <= depth * view.slopeX + radius * 1.5f &&
        std::abs(Dot(relative, view.up)) <= depth * view.slopeY + radius * 1.5f;
}

bool Exposed(const ObjectBase& object)
{
    const auto* unit = object.unit();
    return unit && !unit->m_flag.onBit(eBoxColFlag::Intangible);
}

void Bind(const unsigned char* data, const Texture& tex, unsigned flags)
{
    sceGuEnable(GU_DEPTH_TEST);
    sceGuDepthMask(flags & Blend ? GU_TRUE : GU_FALSE);
    if (flags & Cutout) {
        sceGuEnable(GU_ALPHA_TEST);
        sceGuAlphaFunc(GU_GEQUAL, 128, 255);
    } else {
        sceGuDisable(GU_ALPHA_TEST);
    }
    if (flags & Blend) {
        sceGuEnable(GU_BLEND);
        sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
    } else {
        sceGuDisable(GU_BLEND);
    }
    const unsigned mipCount = (tex.flags >> 1) & 3u;
    sceGuTexMode(tex.flags & 1 ? GU_PSM_4444 : GU_PSM_5650, mipCount, 0, GU_TRUE);
    const auto* pixels = data + tex.offset;
    for (unsigned level = 0; level <= mipCount; ++level) {
        const unsigned width = tex.width >> level, height = tex.height >> level;
        sceGuTexImage(level, width, height, width, pixels);
        pixels += width * height * 2;
    }
    sceGuTexLevelMode(GU_TEXTURE_AUTO, 0);
    sceGuTexFilter(mipCount ? GU_LINEAR_MIPMAP_NEAREST : GU_LINEAR, GU_LINEAR);
    sceGuTexWrap(tex.wrapU ? GU_REPEAT : GU_CLAMP, tex.wrapV ? GU_REPEAT : GU_CLAMP);
    sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);
    if (flags & DoubleRgb) sceGuEnable(GU_FRAGMENT_2X);
    else sceGuDisable(GU_FRAGMENT_2X);
}
} // namespace

void FarmActors::Free::operator()(void* ptr) const
{
    std::free(ptr);
}

bool FarmActors::Load(const char* path)
{
    auto* file = std::fopen(path, "rb");
    if (!file) return false;
    std::fseek(file, 0, SEEK_END);
    const long size = std::ftell(file);
    if (size <= 0 || size > MaxPackBytes) {
        std::fclose(file);
        return false;
    }
    pack_.reset(static_cast<unsigned char*>(memalign(64, size)));
    std::rewind(file);
    const bool read = pack_ && std::fread(pack_.get(), 1, size, file) == static_cast<size_t>(size);
    std::fclose(file);
    if (read && Valid(pack_.get(), size)) {
        vertices_.reset(static_cast<unsigned char*>(memalign(64, MaxVertices * sizeof(Vertex))));
        if (vertices_) {
            sceKernelDcacheWritebackRange(pack_.get(), size);
            return true;
        }
    }
    pack_.reset();
    return false;
}

unsigned FarmActors::Draw(const View& view, bool translucent)
{
    if (!pack_) return 0;
    const Tables table(pack_.get());
    unsigned triangles = 0;
    const auto drawActor = [&](ObjectBase& object, ModelId type, unsigned animation, unsigned frame) {
        const auto& model = table.models[type];
        const auto& native = object.transform();
        const auto& scale = object.scale();
        const ScePspFVector3 position{native[0,3] * WorldScale, native[1,3] * WorldScale,
                                    native[2,3] * WorldScale};
        const float radius = model.radius * std::max({scale.x, scale.y, scale.z});
        if (!Visible(view, position, radius)) return;
        const ScePspFMatrix4 matrix{
            {native[0,0]*scale.x, native[1,0]*scale.x, native[2,0]*scale.x, 0},
            {native[0,1]*scale.y, native[1,1]*scale.y, native[2,1]*scale.y, 0},
            {native[0,2]*scale.z, native[1,2]*scale.z, native[2,2]*scale.z, 0},
            {position.x, position.y, position.z, 1},
        };
        const SkinMatrix* bones = nullptr;
        if (animation < model.clipCount) {
            const auto& clip = table.clips[model.firstClip + animation];
            frame = clip.loop ? frame % clip.frames : std::min(frame, clip.frames - 1);
            bones = reinterpret_cast<const SkinMatrix*>(pack_.get() + clip.offset) + frame * model.bones;
        }
        for (unsigned i = model.firstDraw; i < model.firstDraw + model.drawCount; ++i) {
            const auto& batch = table.batches[i];
            const unsigned flags = batch.material >> 16;
            if (bool(flags & Blend) != translucent || written_ + batch.vertexCount > MaxVertices) continue;
            const auto* source = reinterpret_cast<const SkinVertex*>(pack_.get() + batch.vertices);
            auto* vertices = reinterpret_cast<Vertex*>(vertices_.get()) + written_;
            written_ += batch.vertexCount;
            for (unsigned j = 0; j < batch.vertexCount; ++j) {
                vertices[j] = source[j].point;
                if (!bones) continue;
                const auto& m = bones[source[j].bone];
                const auto& v = source[j].point.point;
                vertices[j].point.x = m[0][0]*v.x + m[0][1]*v.y + m[0][2]*v.z + m[0][3];
                vertices[j].point.y = m[1][0]*v.x + m[1][1]*v.y + m[1][2]*v.z + m[1][3];
                vertices[j].point.z = m[2][0]*v.x + m[2][1]*v.y + m[2][2]*v.z + m[2][3];
            }
            sceKernelDcacheWritebackRange(vertices, batch.vertexCount * sizeof(Vertex));
            Bind(pack_.get(), table.textures[batch.material & 0xffff], flags);
            auto modelMatrix = matrix;
            sceGumLoadMatrix(&modelMatrix);
            sceGumDrawArray(GU_TRIANGLES, VertexType, batch.indexCount, pack_.get() + batch.indices, vertices);
            triangles += batch.indexCount / 3;
        }
    };

    const auto tick = Kinoko::System::RaceManager::Instance()->timer();
    for (auto* object : ObjectDirector::Instance()->objects()) {
        if (object->id() == ObjectId::Cow && !translucent &&
            !static_cast<ObjectCollidable*>(object)->collision()) {
            auto& herd = *static_cast<ObjectCowHerd*>(object);
            auto& leader = *herd.visualLeader();
            const unsigned mode = leader.visualState();
            unsigned frame = leader.visualFrame();
            unsigned clip = mode == 2 ? Walk : Wait;
            if (mode == 0 && tick < leader.visualStartFrame()) frame = tick;
            if (mode == 1) {
                const unsigned eatingStarts = 40;
                const unsigned eatingEnds = eatingStarts + leader.visualEatFrames() + 1;
                if (frame < eatingStarts) clip = EatStart;
                else if (frame < eatingEnds) { clip = Eat; frame -= eatingStarts; }
                else { clip = EatEnd; frame -= eatingEnds; }
            }
            drawActor(leader, Cow, clip, frame);
            for (auto* follower : herd.visualFollowers()) {
                const unsigned followerFrame =
                    tick < follower->visualStartFrame() ? tick : follower->visualFrame();
                drawActor(*follower, Cow, follower->visualState() ? Walk : Wait, followerFrame);
            }
        } else if (object->id() == ObjectId::Choropu && Exposed(*object)) {
            if (!std::strcmp(object->getName(), "holl")) {
                if (translucent) drawActor(*object, Hole, 0, 0);
            } else if (!translucent) {
                const auto& mole = *static_cast<ObjectChoropu*>(object);
                if (mole.visualState() == 1 || mole.visualState() == 3)
                    drawActor(*object, Mole, unsigned(mole.visualState() == 3), mole.visualFrame());
            }
        }
    }
    if (triangles) sceGumLoadIdentity();
    return triangles;
}
