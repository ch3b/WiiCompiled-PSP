#pragma once

#include "trophy-vertices.h"

#include <cstdlib>
#include <memory>

namespace PspMenuPreview {
struct TrophyReflections {
    struct Map {
        unsigned width{}, height{};
        std::array<const void*, 2> pixels{};
    };
    std::array<uint8_t, 16> parts{};
    std::array<Map, 8> maps{};
};

class TrophyPreview {
public:
    bool Load(const char* meshPath, const char* posePath, const char* reflectionPath);
    bool Draw(unsigned ticks, void* drawBuffer) const;
    unsigned LoadStage() const { return loadStage_; }
    bool Ready() const { return vertices_ != nullptr; }

private:
    struct Free {
        void operator()(void* data) const { std::free(data); }
    };

    std::unique_ptr<uint8_t, Free> mesh_, pose_, textures_;
    std::unique_ptr<TrophyVertex, Free> vertices_;
    std::array<const void*, 16> texturePixels_{};
    TrophyAssets assets_;
    std::array<std::array<uint8_t, 28>, 16> reflectionSamplers_{};
    unsigned loadStage_ = 0;
    TrophyReflections reflections_;
    std::unique_ptr<uint8_t, Free> reflectionTexels_;
    std::unique_ptr<TrophyNormalVertex, Free> normals_;
};
} // namespace PspMenuPreview
