#pragma once

#include "licence-save.h"

#include <pspiofilemgr.h>

#include <array>
#include <memory>
#include <new>

namespace PspLicenceSave {

inline constexpr char kPath[] = "WiiCompiled/NAND/title/00010004/524d4350/data/rksys.dat";
inline constexpr char kBackupPath[] = "WiiCompiled/NAND/title/00010004/524d4350/data/rksys.dat.bak";
inline constexpr char kPendingPath[] = "WiiCompiled/NAND/title/00010004/524d4350/data/rksys.dat.tmp";

inline SceUID OpenForRead()
{
    const auto file = sceIoOpen(kPath, PSP_O_RDONLY, 0);
    return file >= 0 ? file : sceIoOpen(kBackupPath, PSP_O_RDONLY, 0);
}

enum class SaveResult { Failed, Unchanged, Written };

inline bool ReadAll(SceUID file, std::span<uint8_t> data)
{
    while (!data.empty()) {
        const int count = sceIoRead(file, data.data(), data.size());
        if (count <= 0) return false;
        data = data.subspan(count);
    }
    return true;
}

inline bool WriteAll(SceUID file, std::span<const uint8_t> data)
{
    while (!data.empty()) {
        const int count = sceIoWrite(file, data.data(), data.size());
        if (count <= 0) return false;
        data = data.subspan(count);
    }
    return true;
}

inline bool EnsureSaveDirectories()
{
    constexpr const char* directories[] = {
        "WiiCompiled", "WiiCompiled/NAND", "WiiCompiled/NAND/title",
        "WiiCompiled/NAND/title/00010004", "WiiCompiled/NAND/title/00010004/524d4350",
        "WiiCompiled/NAND/title/00010004/524d4350/data",
    };
    for (const char* path : directories) {
        SceIoStat info{};
        if (sceIoGetstat(path, &info) >= 0) {
            if (!FIO_S_ISDIR(info.st_mode)) return false;
        } else if (sceIoMkdir(path, 0777) < 0) {
            return false;
        }
    }
    return true;
}

inline SaveResult UpdateSave(auto editCore, bool allowCreation = false)
{
    struct alignas(64) Core { std::array<uint8_t, kCoreBytes> bytes; };
    std::unique_ptr<Core> core(new (std::nothrow) Core);
    if (!core) return SaveResult::Failed;

    // Recover a save interrupted between the two renames before rewriting it.
    auto source = sceIoOpen(kPath, PSP_O_RDONLY, 0);
    bool fresh = false;
    if (source < 0) {
        SceIoStat info{};
        if (sceIoGetstat(kPath, &info) >= 0) return SaveResult::Failed;
        if (sceIoGetstat(kBackupPath, &info) >= 0) {
            if (sceIoRename(kBackupPath, kPath) < 0) return SaveResult::Failed;
            source = sceIoOpen(kPath, PSP_O_RDONLY, 0);
            if (source < 0) return SaveResult::Failed;
        } else {
            if (!allowCreation || !EnsureSaveDirectories()) return SaveResult::Failed;
            fresh = true;
        }
    }

    if (fresh) ResetCore(core->bytes);
    const auto edit = fresh || ReadAll(source, core->bytes)
        ? editCore(std::span<uint8_t>(core->bytes)) : EditResult::Invalid;
    if (edit != EditResult::Changed) {
        if (!fresh) sceIoClose(source);
        return edit == EditResult::Unchanged ? SaveResult::Unchanged : SaveResult::Failed;
    }

    const auto pending = sceIoOpen(kPendingPath, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0666);
    if (pending < 0) {
        if (!fresh) sceIoClose(source);
        return SaveResult::Failed;
    }
    bool copied = WriteAll(pending, core->bytes);
    alignas(64) std::array<uint8_t, 4096> tail;
    if (fresh) {
        // A new PAL rksys.dat reserves the remainder for the empty ghost slots.
        constexpr unsigned fileSize = 0x2bc000;
        static_assert((fileSize - kCoreBytes) % tail.size() == 0);
        tail.fill(0);
        for (unsigned offset = kCoreBytes; copied && offset < fileSize; offset += tail.size())
            copied = WriteAll(pending, tail);
    } else {
        while (copied) {
            const int count = sceIoRead(source, tail.data(), tail.size());
            if (count <= 0) {
                copied = count == 0;
                break;
            }
            copied = WriteAll(pending, std::span(tail).first(count));
        }
        sceIoClose(source);
    }

    const bool closed = sceIoClose(pending) >= 0;
    if (!copied || !closed) {
        sceIoRemove(kPendingPath);
        return SaveResult::Failed;
    }

    if (!fresh) {
        sceIoRemove(kBackupPath);
        if (sceIoRename(kPath, kBackupPath) < 0) {
            sceIoRemove(kPendingPath);
            return SaveResult::Failed;
        }
    }
    if (sceIoRename(kPendingPath, kPath) < 0) {
        if (!fresh) sceIoRename(kBackupPath, kPath);
        sceIoRemove(kPendingPath);
        return SaveResult::Failed;
    }
    if (!fresh) sceIoRemove(kBackupPath);
    return SaveResult::Written;
}

inline SaveResult StoreDefaultDrift(unsigned slot, unsigned selection)
{
    return UpdateSave([=](auto core) { return SetDefaultDrift(core, slot, selection); });
}

inline SaveResult StoreGuestLicence(unsigned slot, unsigned guest)
{
    return UpdateSave([=](auto core) { return CreateGuestLicence(core, slot, guest); }, true);
}

inline SaveResult StoreCupAward(unsigned slot, unsigned engine, unsigned cup, CupAward award)
{
    return UpdateSave([=](auto core) { return SetCupAward(core, slot, engine, cup, award); });
}

} // namespace PspLicenceSave
