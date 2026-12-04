#include "menu-driver-preview.h"

#include <cstdio>
#include <malloc.h>

namespace PspMenuPreview {
bool DriverPreview::Select(unsigned id)
{
    if (id == id_) return true;
    if (id >= 24) return false;

    const auto read = [id](const char* suffix, size_t max, auto& storage) -> std::span<const uint8_t> {
        char path[32];
        std::snprintf(path, sizeof(path), "menu-drivers/%02u.%s", id, suffix);
        const std::unique_ptr<std::FILE, decltype(&std::fclose)> file(std::fopen(path, "rb"), std::fclose);
        if (!file || std::fseek(file.get(), 0, SEEK_END) != 0) return {};
        const long length = std::ftell(file.get());
        if (length <= 0 || size_t(length) > max || std::fseek(file.get(), 0, SEEK_SET) != 0) return {};
        storage.reset(static_cast<uint8_t*>(memalign(64, size_t(length))));
        if (!storage || std::fread(storage.get(), 1, size_t(length), file.get()) != size_t(length)) return {};
        return {storage.get(), size_t(length)};
    };

    // Hold the currently bound preview until the replacement is fully staged.
    DriverPreview next;
    const auto mesh = read("mesh", 768 * 1024, next.mesh_);
    const auto skin = read("skin", 512 * 1024, next.skin_);
    if (!next.model_.Prepare(mesh, skin, id)) return false;

    size_t textureBytes = 0;
    for (const auto& part : std::span(next.model_.parts).first(next.model_.partCount)) {
        const auto& image = next.model_.textures[part.texture];
        const size_t width = image.width * (part.wrapU == 2 ? 2 : 1);
        const size_t height = image.height * (part.wrapV == 2 ? 2 : 1);
        textureBytes += (width * height * image.PixelBytes() + 63u) & ~size_t(63);
    }
    next.textureStorage_.reset(static_cast<uint8_t*>(memalign(64, textureBytes)));
    next.vertices_.reset(static_cast<DriverGuVertex*>(memalign(64, 2 * next.model_.corners * sizeof(DriverGuVertex))));
    next.points_.reset(static_cast<DriverGuPoint*>(
        memalign(64, next.model_.maxVertices * sizeof(DriverGuPoint))));
    if (!next.textureStorage_ || !next.vertices_ || !next.points_) return false;

    next.draw_.vertices = {next.vertices_.get(), next.model_.corners};
    next.draw_.maskVertices = {next.vertices_.get() + next.model_.corners, next.model_.corners};
    next.draw_.points = {next.points_.get(), next.model_.maxVertices};
    if (!PrepareDriverTextures(next.model_, {next.textureStorage_.get(), textureBytes}, next.draw_))
        return false;

    next.id_ = id;
    *this = std::move(next);
    return true;
}

bool DriverPreview::Draw(unsigned clip, unsigned frame)
{
    return id_ != 0xff && DrawDriverBase(model_, draw_, clip, frame);
}
bool DriverPreview::DrawPose(std::span<const uint8_t> matrices, unsigned frames, unsigned bones, unsigned frame,
                             const DriverLightMaps* lights, const VehicleGuTarget& target, const GuMatrix& normalToUv)
{
    if (id_ == 0xff || bones != model_.skin.bones) return false;
    const auto previous = model_.skin.clips[0];
    model_.skin.clips[0] = {matrices, frames};
    const bool ok = DrawDriverBase(model_, draw_, 0, frame, lights, &target, &normalToUv);
    model_.skin.clips[0] = previous;
    return ok;
}
} // namespace PspMenuPreview
