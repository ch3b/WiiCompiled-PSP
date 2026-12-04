#include "menu-vehicle-preview.h"

#include <cstdio>
#include <malloc.h>
#include <string_view>

namespace PspMenuPreview {
namespace {
TrophyBytes ReadVehicleFile(const char* path, size_t bound, auto& storage)
{
    const std::unique_ptr<std::FILE, decltype(&std::fclose)> file(std::fopen(path, "rb"), std::fclose);
    if (!file || std::fseek(file.get(), 0, SEEK_END) != 0) return {};
    const auto size = std::ftell(file.get());
    if (size <= 0 || size_t(size) > bound || std::fseek(file.get(), 0, SEEK_SET) != 0) return {};
    storage.reset(static_cast<uint8_t*>(memalign(64, size_t(size))));
    if (!storage || std::fread(storage.get(), 1, size_t(size), file.get()) != size_t(size)) return {};
    return {storage.get(), size_t(size)};
}
} // namespace

bool VehiclePreview::Select(unsigned driver, unsigned vehicle, bool seated)
{
    if (driver == driver_ && vehicle == vehicle_ && (!seated || pose_)) return true;
    if (driver >= 24 || vehicle >= 36) return false;
    VehiclePreview next;
    char path[32];
    if (seated) {
        if (driver != driver_ || !pose_) {
            std::snprintf(path, sizeof(path), "menu-vehicles/%02u.kpose", driver);
            if (!next.clips_.Read(ReadVehicleFile(path, 2 * 1024 * 1024, next.pose_), driver)) return false;
        } else {
            next.clips_ = clips_;
        }
    }

    std::snprintf(path, sizeof(path), "menu-vehicles/%02u-%02u.kart", driver, vehicle);
    std::unique_ptr<uint8_t, Free> bytes;
    VehicleAssets mesh;
    if (!mesh.Read(ReadVehicleFile(path, 2 * 1024 * 1024, bytes))) return false;
    const auto count = VehicleVertexCount(mesh);
    const auto textureBytes = VehicleTextureBytes(mesh);
    if (!count || !textureBytes) return false;
    next.vertices_.reset(static_cast<VehicleGuVertex*>(memalign(64, 2 * count * sizeof(VehicleGuVertex))));
    next.textures_.reset(static_cast<uint8_t*>(memalign(64, textureBytes)));
    if (!next.vertices_ || !next.textures_) return false;
    next.draw_.vertices = {next.vertices_.get(), count};
    next.draw_.maskVertices = {next.vertices_.get() + count, count};
    if (!PrepareVehicleDraw(mesh, {next.textures_.get(), textureBytes}, next.draw_)) return false;

    if (seated && driver == driver_ && pose_) next.pose_ = std::move(pose_);
    next.driver_ = driver;
    next.vehicle_ = vehicle;
    next.placement_ = mesh.placement;
    next.hasPlacement_ = mesh.hasPlacement;
    *this = std::move(next);
    return true;
}
const VehicleClips::Clip* VehiclePreview::WaitClip() const
{
    if (vehicle_ >= 36) return nullptr;
    const char* name = "kart-wait";
    if (vehicle_ >= 18) {
        switch (vehicle_ % 3) {
        case 0: name = "sdf_bike-wait"; break;
        case 1: name = vehicle_ == 22 || vehicle_ == 31 || vehicle_ == 34 ? "ma_bike-wait" : "mdf_bike-wait"; break;
        case 2: name = vehicle_ == 26 || vehicle_ == 29 || vehicle_ == 35 ? "lb_bike-wait" : "ldf_bike-wait"; break;
        }
    }
    for (const auto& clip : std::span(clips_.clips).first(clips_.count))
        if (std::string_view(reinterpret_cast<const char*>(clip.name.data())) == name) return &clip;
    return nullptr;
}
} // namespace PspMenuPreview
