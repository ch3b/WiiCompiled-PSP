#if MKW_PSP_NATIVE_DRIVE
#include "menu-model/menu-vehicle-preview.h"
#include "menu-model/menu-driver-preview.h"
#include "menu-trophy/trophy-preview.h"
#endif
#if MKW_PSP_KART_BANK
#include "../native-course/kart-bank.h"
#endif

#include "native-boot.h"
#include "licence-save-file.h"
#if MKW_PSP_NATIVE_DRIVE
#include "grand-prix-save.h"
#endif
#include "psp_button_edges.h"
#include "psp_native_cup_page.h"

#include <pspctrl.h>
#include <pspdisplay.h>
#include <pspge.h>
#include <pspgu.h>
#include <pspiofilemgr.h>
#include <pspkernel.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <memory>
#include <new>

#if MKW_PSP_NATIVE_DRIVE
bool PspRunLuigiDrive(const PspRaceRequest& request);
#else
extern "C" int PspOriginalMain();
#endif

namespace {
using namespace PspNativeMenu;
PspRaceRequest pendingRace;
bool racePending = false;
#if MKW_PSP_NATIVE_DRIVE
PspLicenceSave::GrandPrixSave grandPrixSave;
#endif

#if MKW_PSP_NATIVE_BOOT
constexpr unsigned kWidth = 480, kHeight = 272, kStride = 512;
constexpr unsigned kSurfaceBytes = kStride * kHeight * sizeof(uint32_t);
#if !MKW_PSP_NATIVE_DRIVE
constexpr unsigned kAssetOffset = 3 * kSurfaceBytes + kStride * kHeight * sizeof(uint16_t);
#endif
constexpr auto kDirections = PSP_CTRL_LEFT | PSP_CTRL_RIGHT | PSP_CTRL_UP | PSP_CTRL_DOWN;
constexpr const char* kClassNames[] = {"50cc", "100cc", "150cc", "Mirror"};
constexpr size_t kKartStatsOffset = kDriftStillOffset + 8;
alignas(64) uint32_t commands[8192];

struct Licence {
    LicenceCard card;
    std::array<char16_t, 11> miiName{};
    std::array<uint32_t, 4> flags{};
    std::array<std::array<CupResult, 8>, 4> cups{};
    // RKSYS::ResetRKPD starts new licences in Manual.
    unsigned drift = 1;

    bool Unlocked(unsigned bit) const { return flags[bit / 32] & (1u << (bit % 32)); }

    unsigned CupUnlocks(unsigned engine) const
    {
        unsigned mask = 0x33;
        constexpr unsigned cups[] = {2, 3, 6, 7};
        constexpr unsigned baseBits[] = {14, 18, 22, 26};
        for (unsigned i = 0; i < std::size(cups); ++i)
            if (Unlocked(baseBits[i] + engine)) mask |= 1u << cups[i];
        return mask;
    }
};

void Log(const char* event, unsigned value)
{
    if (auto* log = std::fopen("native-boot.log", "a")) {
        std::fprintf(log, "%s=%u us=%u\n", event, value, unsigned(sceKernelGetSystemTimeLow()));
        std::fclose(log);
    }
}

MenuScreen AssetPack(MenuScreen screen)
{
    switch (screen) {
    case MenuScreen::Main:
    case MenuScreen::SinglePlayer: return MenuScreen::Licence;
    case MenuScreen::Class:
    case MenuScreen::Drift:
    case MenuScreen::Loading: return MenuScreen::Cup;
    default: return screen;
    }
}

bool ReadAsset(uint8_t* destination, SceUID file, size_t length)
{
    if (file < 0) return false;
    alignas(64) uint8_t staging[4096];
    size_t offset = 0;
    while (offset < length) {
        const auto size = std::min(sizeof(staging), length - offset);
        const int bytes = sceIoRead(file, staging, size);
        if (bytes <= 0) break;
        std::memcpy(destination + offset, staging, bytes);
        offset += bytes;
    }
    return offset == length && sceIoRead(file, staging, 1) == 0;
}

bool ReadAsset(uint8_t* destination, const char* path, size_t length)
{
    const auto file = sceIoOpen(path, PSP_O_RDONLY, 0);
    if (file < 0) return false;
    const bool exact = ReadAsset(destination, file, length);
    sceIoClose(file);
    return exact;
}

class MenuMovie {
public:
    ~MenuMovie() { Close(); }

    bool Open(const char* path)
    {
        Close();
        file_ = sceIoOpen(path, PSP_O_RDONLY, 0);
        if (file_ < 0) return false;
        std::array<uint32_t, kMenuMovieHeader / sizeof(uint32_t)> header;
        const auto size = sceIoLseek32(file_, 0, PSP_SEEK_END);
        if (sceIoLseek32(file_, 0, PSP_SEEK_SET) != 0 ||
            sceIoRead(file_, header.data(), sizeof(header)) != sizeof(header) ||
            std::memcmp(header.data(), "WCMOV001", 8) ||
            header[2] != kMenuMovieWidth || header[3] != kMenuMovieHeight ||
            !header[4] || header[4] > 60000 || !header[5] || header[5] > 3600 ||
            size != int(kMenuMovieHeader + header[5] * kMenuMovieFrameBytes)) {
            Close();
            return false;
        }
        buffer_.reset(new (std::nothrow) Buffer);
        if (!buffer_) {
            Close();
            return false;
        }
        rate_ = header[4];
        count_ = header[5];
        frame_ = count_;
        next_ = 0;
        return true;
    }

    void Close()
    {
        if (file_ >= 0) sceIoClose(file_);
        file_ = -1;
        buffer_.reset();
    }

    std::span<const uint8_t> Frame(uint32_t elapsed)
    {
        if (!buffer_) return {};
        const unsigned frame = (uint64_t(elapsed) * rate_ / 1000000000u) % count_;
        if (frame != frame_) {
            const auto offset = int(kMenuMovieHeader + frame * kMenuMovieFrameBytes);
            if ((frame != next_ && sceIoLseek32(file_, offset, PSP_SEEK_SET) != offset) ||
                sceIoRead(file_, buffer_->pixels.data(), kMenuMovieFrameBytes) != kMenuMovieFrameBytes) {
                Close();
                return {};
            }
            sceKernelDcacheWritebackRange(buffer_->pixels.data(), kMenuMovieFrameBytes);
            frame_ = frame;
            next_ = frame + 1;
        }
        return buffer_->pixels;
    }

    unsigned Index() const { return frame_; }

private:
    struct alignas(64) Buffer { std::array<uint8_t, kMenuMovieFrameBytes> pixels; };
    std::unique_ptr<Buffer> buffer_;
    SceUID file_ = -1;
    unsigned rate_ = 0, count_ = 0, frame_ = 0, next_ = 0;
};

bool LoadUi(uint8_t* destination, MenuScreen screen)
{
    const auto pack = AssetPack(screen);
    const char* path = pack == MenuScreen::Driver ? "driver.ui" :
                       pack == MenuScreen::Kart ? "kart.ui" :
                       pack == MenuScreen::Licence ? "licence.ui" :
                       pack == MenuScreen::Mii ? "mii.ui" :
                       pack == MenuScreen::Start ? "start.ui" : "cup.ui";
    return ReadAsset(destination, path, kCupUiBytes) &&
           ValidateCupUi({destination, kCupUiBytes}, pack) &&
           (pack != MenuScreen::Kart || !std::memcmp(destination + kDriftStillOffset, "WCSTAT01", 8));
}

bool IsModePage(MenuScreen screen)
{
    return screen == MenuScreen::Main || screen == MenuScreen::SinglePlayer;
}

const char* ModeMoviePath(MenuScreen screen)
{
    return screen == MenuScreen::Main ? "main-menu.movie" : "single-player.movie";
}

class ModeView {
public:
    bool Load(MenuScreen screen)
    {
        const auto path = screen == MenuScreen::Main ? "main-menu.view" : "single-player.view";
        return Load(path, ModeViewBytes(screen),
                    [screen](auto view) { return ValidateModeView(view, screen); });
    }

    bool LoadClass(unsigned rows)
    {
        const auto path = rows == 4 ? "class-4.view" : "class-3.view";
        return Load(path, ClassViewBytes(rows),
                    [rows](auto view) { return ValidateClassView(view, rows); });
    }

    bool LoadDriver()
    {
        return Load("driver.view", kDriverViewBytes, ValidateDriverView);
    }

    bool LoadMiiPicker()
    {
        return Load("mii.view", kMiiPickerBytes, ValidateMiiPicker, {kMiiAnimatedViewBytes});
    }

    bool LoadDrift()
    {
        return Load("drift.view", kDriftViewBytes, ValidateDriftView, {kDriftAnimatedViewBytes});
    }

    bool LoadCourse()
    {
        return Load("cup.view", kCourseViewBytes, ValidateCourseView, {kCourseAnimatedViewBytes});
    }

    bool LoadCupStatus()
    {
        return Load("cup-status.view", kCupStatusBytes, ValidateCupStatus);
    }

    bool LoadCourse(SceUID file)
    {
        return LoadOpened(file, kCourseViewBytes, ValidateCourseView, {kCourseAnimatedViewBytes});
    }

    bool LoadCupStatus(SceUID file)
    {
        return LoadOpened(file, kCupStatusBytes, ValidateCupStatus);
    }

    bool LoadKartFrames()
    {
        return Load("kart-frames.view", kKartFrameBytes, ValidateKartFrames,
                    {kKartNamedFrameBytes, kKartChromeFrameBytes, kKartPortraitFrameBytes, kKartModelFrameBytes});
    }

    std::span<const uint8_t> Data() const { return view_; }

private:
    template<class Validator>
    bool Load(const char* path, unsigned size, Validator validate, std::initializer_list<unsigned> alternateSizes = {})
    {
        SceIoStat stat{};
        if (sceIoGetstat(path, &stat) < 0) return false;
        return LoadVerified(stat.st_size, size, validate, alternateSizes,
                            [path](auto* data, auto length) { return ReadAsset(data, path, length); });
    }

    template<class Validator>
    bool LoadOpened(SceUID file, unsigned size, Validator validate,
                    std::initializer_list<unsigned> alternateSizes = {})
    {
        if (file < 0) return false;
        const int length = sceIoLseek32(file, 0, PSP_SEEK_END);
        if (length < 0 || sceIoLseek32(file, 0, PSP_SEEK_SET) != 0) return false;
        return LoadVerified(length, size, validate, alternateSizes,
                            [file](auto* data, auto bytes) { return ReadAsset(data, file, bytes); });
    }

    template<class Validator, class Reader>
    bool LoadVerified(size_t length, unsigned size, Validator validate,
                      std::initializer_list<unsigned> alternateSizes, Reader read)
    {
        for (const unsigned alternate : alternateSizes)
            if (length == alternate) size = alternate;
        if (length != size) return false;
        auto data = std::unique_ptr<Block[]>(new (std::nothrow) Block[size / sizeof(Block)]);
        if (!data) return false;
        auto* pixels = reinterpret_cast<uint8_t*>(data.get());
        const std::span<const uint8_t> view(pixels, size);
        if (!read(pixels, size) || !validate(view)) return false;
        sceKernelDcacheWritebackRange(pixels, size);
        data_ = std::move(data);
        view_ = {pixels, size};
        return true;
    }

    struct alignas(64) Block { uint8_t bytes[64]; };
    static_assert(ModeViewBytes(MenuScreen::Main) % sizeof(Block) == 0);
    static_assert(ModeViewBytes(MenuScreen::SinglePlayer) % sizeof(Block) == 0);
    static_assert(ClassViewBytes(3) % sizeof(Block) == 0 && ClassViewBytes(4) % sizeof(Block) == 0);
    static_assert(kMiiPickerBytes % sizeof(Block) == 0);
    static_assert(kCourseViewBytes % sizeof(Block) == 0 && kDriftViewBytes % sizeof(Block) == 0);
    static_assert(kDriverViewBytes % sizeof(Block) == 0 && kKartFrameBytes % sizeof(Block) == 0);
    std::unique_ptr<Block[]> data_;
    std::span<const uint8_t> view_;
};

uint16_t Read16(const uint8_t* at)
{
    return (uint16_t(at[0]) << 8) | at[1];
}

bool IsDefaultMii(std::array<uint8_t, 8> id)
{
    // RFL::SearchDefaultData compares the six consecutive supplied default CreateIDs.
    if (id[3] >= PspLicenceSave::kGuestCount) return false;
    id[3] = 0;
    return id == PspLicenceSave::kFirstGuestId;
}

Licence ReadLicence(std::span<const uint8_t> slot)
{
    const auto* data = slot.data();
    Licence licence;
    if (std::memcmp(data + 8, "RKPD", 4)) return licence;

    auto& card = licence.card;
    card.occupied = true;
    // RKSYS::LicenseMgr::ReadRFLCreateID.
    std::copy_n(data + 48, card.miiId.size(), card.miiId.begin());
    // RKSYS::LicenseMgr::ReadMiiName copies ten UTF-16 units from slot +28.
    for (unsigned i = 0; i < licence.miiName.size() - 1; ++i)
        licence.miiName[i] = char16_t(Read16(data + 28 + i * 2));
    for (unsigned i = 0; i < card.name.size() - 1; ++i) {
        const unsigned ch = licence.miiName[i];
        if (!ch) break;
        card.name[i] = ch >= 32 && ch <= 126 ? char(ch) : '?';
    }
    if (!std::strcmp(card.name.data(), "no name")) card.name[0] = 0;
    for (unsigned i = 0; i < licence.flags.size(); ++i) {
        const auto* at = data + 0x38 + 4 * i;
        licence.flags[i] = (uint32_t(Read16(at)) << 16) | Read16(at + 2);
    }
    card.mirror = licence.Unlocked(52);
    for (unsigned engine = 0; engine < card.completed.size(); ++engine)
        card.cupUnlocks |= licence.CupUnlocks(engine);
    // DriftSelect::OnActivate highlights Automatic only for RKSYS value 1.
    licence.drift = (Read16(data + 0xf2) >> 14) == 1 ? 0 : 1;
    for (unsigned engine = 0; engine < card.completed.size(); ++engine) {
        const unsigned available = licence.CupUnlocks(engine);
        for (unsigned cup = 0; cup < 8; ++cup) {
            const auto award = PspLicenceSave::ReadCupAward(slot, engine, cup);
            if (!award.completed) continue;
            card.completed[engine] |= 1u << cup;
            licence.cups[engine][cup] = {award.trophy, award.rank, true};
            if (award.trophy < 3 && (available & (1u << cup)))
                card.medals[engine][cup] = award.trophy + 1;
        }
    }
    return licence;
}

std::array<Licence, PspLicenceSave::kSlots> ReadLicences()
{
    std::array<Licence, PspLicenceSave::kSlots> licences{};
    const auto file = PspLicenceSave::OpenForRead();
    if (file < 0) return licences;
    alignas(64) uint8_t data[4096];
    for (unsigned slot = 0; slot < licences.size(); ++slot) {
        const int offset = slot * PspLicenceSave::kLicenceStride;
        if (sceIoLseek32(file, offset, PSP_SEEK_SET) != offset ||
            !PspLicenceSave::ReadAll(file, data)) break;
        if (!slot && std::memcmp(data, "RKSD0006", 8)) break;
        licences[slot] = ReadLicence(data);
    }
    sceIoClose(file);
    return licences;
}

struct CourseRoster {
    bool restricted = false;
    std::array<uint64_t, 24> vehicles{};

    void Load()
    {
#if MKW_PSP_KART_BANK
        restricted = true;
        PspKartBank::Bank bank;
        if (bank.Load())
            for (const auto& entry : bank.Entries())
                vehicles[entry.driver] |= uint64_t{1} << entry.vehicle;
#elif MKW_PSP_NATIVE_DRIVE && MKW_PSP_KINOKO
        auto* file = std::fopen("course.psp", "rb");
        if (!file) return;
        Read(file);
        std::fclose(file);
#endif
    }

    bool Has(unsigned driver, unsigned vehicle) const
    {
        return !restricted || (driver < vehicles.size() && vehicle < 36 &&
                               (vehicles[driver] & (uint64_t{1} << vehicle)));
    }

private:
    void Read(std::FILE* file)
    {
        constexpr unsigned headerBytes = 44, textureBytes = 12, batchBytes = 32;
        uint8_t header[headerBytes];
        if (std::fread(header, 1, 8, file) != 8 || std::memcmp(header, "WCTRACK6", 8))
            return;
        restricted = true;
        if (std::fread(header + 8, 1, headerBytes - 8, file) != headerBytes - 8)
            return;
        const auto word = [&header](unsigned offset) {
            return uint32_t(header[offset]) | (uint32_t(header[offset + 1]) << 8) |
                   (uint32_t(header[offset + 2]) << 16) | (uint32_t(header[offset + 3]) << 24);
        };
        const auto bytes = word(8), textures = word(12), batches = word(16), roster = word(24);
        if (bytes > 12 * 1024 * 1024 || !textures || textures > 128 || batches > 4096 ||
            roster < headerBytes + textureBytes * textures + batchBytes * batches || roster >= bytes ||
            std::fseek(file, 0, SEEK_END) || std::ftell(file) != long(bytes) ||
            std::fseek(file, long(roster), SEEK_SET))
            return;
        const int count = std::fgetc(file);
        if (count <= 0 || 1 + 2 * unsigned(count) + batches > bytes - roster)
            return;
        decltype(vehicles) pending{};
        for (int i = 0; i < count; ++i) {
            const int driver = std::fgetc(file), vehicle = std::fgetc(file);
            if (driver < 0 || driver >= int(pending.size()) || vehicle < 0 || vehicle >= 18)
                return;
            pending[driver] |= 1u << vehicle;
        }
        vehicles = pending;
    }
};

class Frontend {
public:
    Frontend(uint8_t* pixels, std::span<const uint8_t> licenceView, std::span<const uint8_t> guestView,
             std::array<Licence, 4>& licences)
        : pixels_(pixels), licences_(licences)
    {
        extras_.licenceView = licenceView;
        extras_.guestView = guestView;
        for (unsigned slot = 0; slot < licences.size(); ++slot)
            extras_.licences[slot] = licences[slot].card;
        UseLicence(0);
#if MKW_PSP_NATIVE_DRIVE
        RefreshLicenceNames();
#endif
#if MKW_PSP_RACE_BENCH
        if (auto* file = std::fopen("qa-gp-selection", "rb")) {
            const bool read = std::fread(qaSelection_.data(), 1, qaSelection_.size(), file) ==
                qaSelection_.size();
            qaSelectionValid_ = read && std::fgetc(file) == EOF &&
                qaSelection_[0] < 24 && qaSelection_[1] < 36;
            std::fclose(file);
            qaSelectionRequested_ = true;
        }
#endif
    }

#if MKW_PSP_NATIVE_DRIVE
    ~Frontend() { WaitForCourseAssets(); }
#endif

    bool Enter(MenuScreen screen, unsigned initial, unsigned available)
    {
        const auto pack = AssetPack(screen);
        if ((!loaded_ || pack != pack_) && !LoadUi(pixels_, screen)) {
            Log("missing-pack", unsigned(pack));
            return false;
        }
#if MKW_PSP_NATIVE_DRIVE
        if (!loaded_ || pack != pack_) sceKernelDcacheWritebackRange(pixels_, kCupUiBytes);
#endif
        loaded_ = true;
        pack_ = pack;
#if MKW_PSP_NATIVE_DRIVE
        if (screen_ == MenuScreen::Kart || screen == MenuScreen::Kart) {
            cardPreview_ = {};
            cardAttempted_ = 0;
            extras_.vehicleCardMask = 0;
        }
#endif
        screen_ = screen;
        extras_.cupResults = Profile().cups[request_.engine];
        page_.Reset(initial, available);
        extras_.modeView = {};
        extras_.driverView = screen == MenuScreen::Driver ? driverView_.Data() : std::span<const uint8_t>{};
        extras_.kartFrames = screen == MenuScreen::Kart ? kartFrames_.Data() : std::span<const uint8_t>{};
        if (screen == MenuScreen::Mii) {
            miiConfirmAt_ = 0;
            if (!extras_.guestView.empty()) {
                if (!miiPickerChecked_) {
                    miiPickerChecked_ = true;
                    Log("mii-view", miiPicker_.LoadMiiPicker());
                }
                extras_.modeView = miiPicker_.Data();
            }
        }
        if (screen == MenuScreen::Cup) {
            cupConfirmAt_ = 0;
            if (!courseViewChecked_) {
                courseViewChecked_ = true;
#if MKW_PSP_NATIVE_DRIVE
                if (!WaitForCourseAssets()) LoadCourseAssets();
#else
                courseView_.LoadCourse();
                cupStatus_.LoadCupStatus();
#endif
                LogCourseAssets();
            }
            extras_.modeView = courseView_.Data();
            extras_.cupStatus = cupStatus_.Data();
        }
        if (screen == MenuScreen::Drift) {
            driftConfirmAt_ = 0;
            if (!driftViewChecked_) {
                driftViewChecked_ = true;
                Log("drift-view", driftView_.LoadDrift());
            }
            extras_.modeView = driftView_.Data();
            Log("drift-movie", movie_.Open("drift.movie"));
#if MKW_PSP_NATIVE_DRIVE
            PrefetchCourseAssets();
#endif
        } else if (IsModePage(screen)) {
            extras_.modeView = (screen == MenuScreen::Main ? mainView_ : singleView_).Data();
            Log("mode-movie", movie_.Open(ModeMoviePath(screen)));
        } else if (screen == MenuScreen::Class && !classView_.Data().empty()) {
            const bool movie = movie_.Open("class-selection.movie");
            Log("class-movie", movie);
            if (movie) extras_.modeView = classView_.Data();
        } else if (screen == MenuScreen::Cup && !extras_.modeView.empty()) {
            OpenCupMovie(sceKernelGetSystemTimeLow());
        } else {
            movie_.Close();
        }
        enteredAt_ = sceKernelGetSystemTimeLow();
        frame_ = 0;
#if MKW_PSP_NATIVE_DRIVE
        lastDriverPreview_ = 0xff;
        lastVehicleDriver_ = 0xff;
        driverConfirmAt_ = 0;
#endif
        Log("page", unsigned(screen));
        if (screen == MenuScreen::Cup && !extras_.cupStatus.empty()) LogCupReadback();
        return true;
    }

    bool Draw(uint32_t now)
    {
        const auto elapsed = now - enteredAt_;
#if MKW_PSP_NATIVE_DRIVE
        extras_.trophy = screen_ == MenuScreen::Cup && trophy_.Ready() ? &trophy_ : nullptr;
        extras_.trophyTicks = frame_;
        extras_.driverPreview = nullptr;
        extras_.vehiclePreview = nullptr;
        if (screen_ == MenuScreen::Kart || screen_ == MenuScreen::Drift || screen_ == MenuScreen::Cup) {
            const unsigned kart = screen_ == MenuScreen::Kart ? extras_.kart.tiles[page_.Focus()].id : request_.vehicle;
            if (request_.driver != lastVehicleDriver_ || kart != lastVehicle_) {
                lastVehicleDriver_ = request_.driver;
                lastVehicle_ = kart;
                vehiclePreviewReady_ = driverPreview_.Select(request_.driver) &&
                                       vehiclePreview_.Select(request_.driver, kart);
                Log("vehicle-preview", vehiclePreviewReady_ ? kart : 255);
            }
            if (vehiclePreviewReady_) {
                extras_.driverPreview = &driverPreview_;
                extras_.vehiclePreview = &vehiclePreview_;
                extras_.vehicleTicks = frame_;
            }
        }
        if (screen_ == MenuScreen::Driver && !extras_.driverView.empty()) {
            const unsigned id = extras_.driver.ids[page_.Focus()];
            if (id != lastDriverPreview_) {
                lastDriverPreview_ = id;
                driverPreviewSince_ = frame_;
                driverPreviewReady_ = driverPreview_.Select(id);
                Log("driver-preview", driverPreviewReady_ ? id : 255);
            }
            if (driverPreviewReady_) {
                extras_.driverPreview = &driverPreview_;
                extras_.driverConfirmed = driverConfirmAt_ != 0;
                extras_.driverTicks = frame_ - (extras_.driverConfirmed ? driverConfirmAt_ : driverPreviewSince_);
            }
        }
        extras_.drawBuffer = drawBuffer_;
#endif
        extras_.driftConfirmFrame = screen_ == MenuScreen::Drift && driftConfirmAt_
            ? frame_ - driftConfirmAt_ : kDriftLightFrames;
        extras_.miiConfirmFrame = screen_ == MenuScreen::Mii && miiConfirmAt_
            ? frame_ - miiConfirmAt_ : kMiiConfirmFrames;
        extras_.cupEngine = request_.engine;
        extras_.cupConfirmFrame = screen_ == MenuScreen::Cup && cupConfirmAt_
            ? frame_ - cupConfirmAt_ : kCupConfirmFrames;
        extras_.movieFrame = movie_.Frame(screen_ == MenuScreen::Cup ? now - cupMovieAt_ : elapsed);
#if MKW_PSP_NATIVE_DRIVE
        KartCardModel card{};
        unsigned cardSlot = extras_.kart.tiles.size();
        if (screen_ == MenuScreen::Kart && extras_.kartFrames.size() == kKartModelFrameBytes) {
            const unsigned count = extras_.kart.rows * extras_.kart.columns;
            for (unsigned slot = 0; slot < count; ++slot) {
                if (cardAttempted_ & (1u << slot)) continue;
                cardAttempted_ |= 1u << slot;
                const unsigned id = extras_.kart.tiles[slot].id;
                card = ReadKartCardModel(extras_.kartFrames, extras_.kart.rows, id);
                if (card.width && card.height && cardPreview_.Select(request_.driver, id, false)) {
                    cardSlot = slot;
                    break;
                }
            }
        }
#endif
        sceGuStart(GU_DIRECT, commands);
        sceGuClearColor(0xff000000u);
        sceGuClear(GU_COLOR_BUFFER_BIT);
#if MKW_PSP_NATIVE_DRIVE
        if (cardSlot < extras_.kart.tiles.size() &&
            cardPreview_.CacheCard(cardSlot, card.transform, card.width, card.height, drawBuffer_)) {
            extras_.vehicleCardMask |= 1u << cardSlot;
            Log("vehicle-card-model", extras_.kart.tiles[cardSlot].id);
        }
#endif
        const std::span<const uint8_t> ui(pixels_, kCupUiBytes);
        constexpr unsigned duration = 140000;
        const auto shade = elapsed < duration ? (duration - elapsed) * 96 / duration : 0;
        const bool drawn = DrawNativeMenu(ui, screen_, page_, kClassNames[request_.engine],
                                          ClassOptions(), extras_, now) && DrawNativeMenuFade(ui, shade);
        sceGuFinish();
        if (!drawn || sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE) < 0) return false;
        sceDisplayWaitVblankStart();
#if MKW_PSP_NATIVE_DRIVE
        drawBuffer_ = sceGuSwapBuffers();
#else
        sceGuSwapBuffers();
#endif
        if (frame_++ == 0) firstFrameAt_ = sceKernelGetSystemTimeLow();
        if (frame_ == 91) {
            Log("page-90-frame-us", sceKernelGetSystemTimeLow() - firstFrameAt_);
            if (!extras_.movieFrame.empty())
                Log(IsModePage(screen_) ? "mode-movie-frame" :
                        screen_ == MenuScreen::Class ? "class-movie-frame" :
                        screen_ == MenuScreen::Cup ? "cup-movie-frame" : "drift-movie-frame", movie_.Index());
        }
        return true;
    }

    bool Update(unsigned buttons, uint32_t now)
    {
#if MKW_PSP_NATIVE_DRIVE
        if (screen_ == MenuScreen::Driver && driverConfirmAt_) {
            if (frame_ - driverConfirmAt_ >= kDriverConfirmFrames) return EnterKart();
            return true;
        }
#endif
        if (screen_ == MenuScreen::Mii && miiConfirmAt_) {
            if (frame_ - miiConfirmAt_ < kMiiConfirmFrames) return true;
            Log("mii-confirm-ready", frame_ - miiConfirmAt_);
#if MKW_PSP_NATIVE_DRIVE
            const auto saved = PspLicenceSave::StoreGuestLicence(licenceSlot_, request_.guestMii);
            Log("licence-save-create", unsigned(saved));
            if (saved == PspLicenceSave::SaveResult::Written) {
                licences_[licenceSlot_] = ReadLicences()[licenceSlot_];
                extras_.licence = Profile().card;
                extras_.licences[licenceSlot_] = Profile().card;
                RefreshLicenceNames();
            }
#endif
            return EnterTop();
        }
        if (screen_ == MenuScreen::Drift && driftConfirmAt_) {
            if (frame_ - driftConfirmAt_ >= kDriftConfirmFrames)
                return Enter(MenuScreen::Cup, request_.cup, CupMask());
            return true;
        }
        if (screen_ == MenuScreen::Cup && cupConfirmAt_) {
            if (frame_ - cupConfirmAt_ < kCupConfirmFrames) return true;
            request_.unlockedDrivers = LicenceDrivers();
            request_.eligibleOpponentVehicles = EligibleOpponentVehicles(request_.engine);
            launch_ = Enter(MenuScreen::Loading, page_.Focus(), CupMask());
            if (launch_ && Profile().card.occupied) {
                const auto saved = PspLicenceSave::StoreDefaultDrift(licenceSlot_, request_.drift);
                Log("licence-save-drift", unsigned(saved));
            }
            return launch_;
        }
        const auto old = page_.Focus();
        const auto action = Navigate(buttons, now);
        if (old != page_.Focus()) {
            Log("focus", page_.Focus());
            if (screen_ == MenuScreen::Cup && !extras_.modeView.empty()) OpenCupMovie(now);
        }
        if (action == CupAction::Back) return Back();
        if (action == CupAction::Confirm) return Confirm();
        return true;
    }

#if MKW_PSP_NATIVE_DRIVE
    void BindGrandPrixSave(PspLicenceSave::GrandPrixSave& save) const
    {
        save.End();
        if (Profile().card.occupied) save.Begin(licenceSlot_, Profile().card.miiId, request_);
    }
#endif
    bool Launch() const { return launch_; }
    const PspRaceRequest& Request() const { return request_; }
    bool ShowLicence(unsigned slot = 0)
    {
        return Enter(MenuScreen::Licence, slot, extras_.licenceView.empty() ? 1 : 0x0f);
    }

private:
    void OpenCupMovie(uint32_t now)
    {
        char path[16];
        std::snprintf(path, sizeof(path), "cup-%u.movie", page_.Focus());
        cupMovieAt_ = now;
        Log("cup-movie", movie_.Open(path));
    }

    void LogCupReadback() const
    {
        const auto marker = sceIoOpen("qa-gp-observe", PSP_O_RDONLY, 0);
        if (marker < 0) return;
        sceIoClose(marker);
        const unsigned cup = page_.Focus();
        const auto& result = extras_.cupResults[cup];
        if (auto* log = std::fopen("native-boot.log", "a")) {
            std::fprintf(log, "licence-cup-readback slot=%u engine=%u cup=%u played=%u trophy=%u rank=%u\n",
                         licenceSlot_, request_.engine, cup, unsigned(result.played),
                         unsigned(result.trophy), unsigned(result.rank));
            std::fclose(log);
        }
    }

    void LogCourseAssets() const
    {
        if (auto* log = std::fopen("native-boot.log", "a")) {
            const auto now = unsigned(sceKernelGetSystemTimeLow());
            std::fprintf(log, "course-view=%u us=%u\ncup-status=%u us=%u\n",
                         unsigned(!courseView_.Data().empty()), now,
                         unsigned(!cupStatus_.Data().empty()), now);
#if MKW_PSP_NATIVE_DRIVE
            std::fprintf(log, "course-trophy=%u us=%u\n", unsigned(trophy_.Ready()), now);
            if (!trophy_.Ready())
                std::fprintf(log, "course-trophy-stage=%u us=%u\n", trophy_.LoadStage(), now);
#endif
            std::fclose(log);
        }
    }

#if MKW_PSP_NATIVE_DRIVE
    void LoadCourseAssets()
    {
        courseView_.LoadCourse();
        cupStatus_.LoadCupStatus();
        trophy_.Load("trophy.mesh", "trophy.pose", "trophy.refl");
    }

    static int ReadCourseOnWorker(SceSize size, void* argument)
    {
        if (size != sizeof(Frontend*)) return -1;
        Frontend* menu = nullptr;
        std::memcpy(&menu, argument, sizeof(menu));
        menu->courseView_.LoadCourse(menu->courseFiles_[0]);
        menu->cupStatus_.LoadCupStatus(menu->courseFiles_[1]);
        menu->trophy_.Load("trophy.mesh", "trophy.pose", "trophy.refl");
        return 0;
    }

    void PrefetchCourseAssets()
    {
        if (courseViewChecked_ || courseWorker_ >= 0) return;
        // Drift keeps its own view. Release the older views before loading Course.
        classView_ = {};
        classRows_ = 0;
        driverView_ = {};
        driverViewChecked_ = false;
        kartFrames_ = {};
        kartFramesChecked_ = false;
        miiPicker_ = {};
        miiPickerChecked_ = false;

        courseWorker_ = sceKernelCreateThread("PSP Course assets", ReadCourseOnWorker,
                                              0x30, 24 * 1024, PSP_THREAD_ATTR_USER, nullptr);
        if (courseWorker_ < 0) return;
        // Native relative paths are resolved against the caller's PSP thread.
        courseFiles_ = {sceIoOpen("cup.view", PSP_O_RDONLY, 0),
                        sceIoOpen("cup-status.view", PSP_O_RDONLY, 0)};
        auto* self = this;
        if (sceKernelStartThread(courseWorker_, sizeof(self), &self) < 0) {
            sceKernelDeleteThread(courseWorker_);
            courseWorker_ = -1;
            CloseCourseFiles();
        }
    }

    void CloseCourseFiles()
    {
        for (const auto file : courseFiles_)
            if (file >= 0) sceIoClose(file);
        courseFiles_.fill(-1);
    }

    bool WaitForCourseAssets()
    {
        if (courseWorker_ < 0) return false;
        sceKernelWaitThreadEnd(courseWorker_, nullptr);
        sceKernelDeleteThread(courseWorker_);
        courseWorker_ = -1;
        CloseCourseFiles();
        return true;
    }

    void RefreshLicenceNames()
    {
        if (!extras_.licenceView.empty() && extras_.licenceView[7] == '2' &&
            std::any_of(licences_.begin(), licences_.end(), [](const auto& licence) { return licence.card.occupied; })) {
            if (auto* file = std::fopen("ui-name.font", "rb")) {
                if (!licenceNames_) licenceNames_.reset(new (std::nothrow) LicenceNameView);
                std::array<std::array<char16_t, 11>, 4> names{};
                for (unsigned slot = 0; slot < licences_.size(); ++slot) {
                    const auto& licence = licences_[slot];
                    if (!licence.card.occupied) continue;
                    if (licence.card.name[0])
                        names[slot] = licence.miiName;
                    else
                        std::copy_n(u"Player", 7, names[slot].begin());
                }
                const bool prepared = licenceNames_ && PrepareLicenceNames(*file, names, *licenceNames_);
                std::fclose(file);
                if (prepared) {
                    sceKernelDcacheWritebackRange(licenceNames_->pixels.data(), sizeof(licenceNames_->pixels));
                    Log("licence-name-font", 1);
                } else {
                    licenceNames_.reset();
                }
            }
        }
        extras_.licenceNames = licenceNames_.get();
    }
#endif

    const Licence& Profile() const { return licences_[licenceSlot_]; }

    void UseLicence(unsigned slot)
    {
        licenceSlot_ = slot;
        extras_.licence = Profile().card;
        // The original GP Class page starts at 50cc for a newly selected Licence.
        request_ = {};
        request_.drift = Profile().drift;
        request_.mixedVehicles = Profile().Unlocked(30) || Profile().Unlocked(31);
        request_.localMiiName = Profile().miiName;
        request_.localMiiDefault = IsDefaultMii(Profile().card.miiId);
    }

    uint32_t LicenceDrivers() const
    {
        constexpr unsigned lockedIds[] = {5, 13, 4, 12, 18, 20, 15, 17, 22, 19, 21, 23};
        uint32_t available = 0;
        for (const auto id : kDriverRoster) available |= 1u << id;
        for (unsigned i = 0; i < std::size(lockedIds); ++i)
            if (Profile().Unlocked(i)) available |= 1u << lockedIds[i];
        return available;
    }

    bool KartUnlocked(unsigned vehicle) const
    {
        constexpr unsigned unlocks[] = {34, 37, 40, 35, 38, 41, 36, 39, 42,
                                        43, 46, 49, 44, 47, 50, 45, 48, 51};
        const unsigned kart = vehicle % 18;
        return kart < 9 || Profile().Unlocked(unlocks[vehicle / 18 * 9 + kart - 9]);
    }

    bool MixedClass(unsigned engine) const
    {
        return engine >= 2 || (ClassOptions() & (1u << engine));
    }

    bool VehicleInClass(unsigned engine, unsigned vehicle) const
    {
        return (MixedClass(engine) || vehicle / 18 == engine) && KartUnlocked(vehicle);
    }

    uint64_t EligibleOpponentVehicles(unsigned engine) const
    {
        uint64_t available = 0;
        for (unsigned vehicle = 0; vehicle < 36; ++vehicle)
            if (VehicleInClass(engine, vehicle)) available |= uint64_t{1} << vehicle;
        return available;
    }

    uint32_t RaceDrivers(unsigned engine) const
    {
        const auto available = LicenceDrivers();
        if (!roster_.restricted) return available;
        uint32_t drivers = 0;
        for (unsigned driver = 0; driver < std::size(PspRaceDriverWeights); ++driver) {
            if (!(available & (1u << driver))) continue;
            for (unsigned vehicle = PspRaceDriverWeights[driver]; vehicle < 36; vehicle += 3) {
                if (VehicleInClass(engine, vehicle) && roster_.Has(driver, vehicle)) {
                    drivers |= 1u << driver;
                    break;
                }
            }
        }
        return drivers;
    }

    unsigned ClassOptions() const
    {
        const unsigned available = (Profile().Unlocked(30) ? 1 : 0) | (Profile().Unlocked(31) ? 2 : 0);
        return available ? kClassSwitchAvailable | (request_.mixedVehicles ? available : 0) : 0;
    }

    unsigned CupMask() const
    {
#if MKW_PSP_NATIVE_DRIVE
        return 1; // This package has the Mushroom Cup opener, Luigi Circuit.
#else
        return Profile().CupUnlocks(request_.engine);
#endif
    }

    unsigned RaceClasses() const
    {
        unsigned classes = Profile().card.mirror ? 15 : 7;
        if (roster_.restricted) {
            for (unsigned engine = 0; engine < 4; ++engine)
                if (!RaceDrivers(engine)) classes &= ~(1u << engine);
        }
        return classes;
    }

    bool EnterMode(MenuScreen screen)
    {
        return Enter(screen, 0, 1);
    }

    bool EnterTop()
    {
        if (!modeChecked_) {
            modeChecked_ = true;
            ModeView mainView, singleView;
            MenuMovie movies;
            if (!extras_.licenceView.empty() && extras_.licenceView[7] == '2' &&
                mainView.Load(MenuScreen::Main) && singleView.Load(MenuScreen::SinglePlayer) &&
                movies.Open(ModeMoviePath(MenuScreen::Main)) && movies.Open(ModeMoviePath(MenuScreen::SinglePlayer))) {
                mainView_ = std::move(mainView);
                singleView_ = std::move(singleView);
            }
        }
        return mainView_.Data().empty() ? EnterClass() : EnterMode(MenuScreen::Main);
    }

    bool EnterClass()
    {
        if (!rosterLoaded_) {
            roster_.Load();
            rosterLoaded_ = true;
        }
        const auto classes = RaceClasses();
        if (!classes) {
            Log("no-packaged-race-classes", 0);
            return true;
        }
        const unsigned rows = Profile().card.mirror ? 4 : 3;
        if (!extras_.licenceView.empty() && extras_.licenceView[7] == '2' && classRows_ != rows) {
            classRows_ = rows;
            classView_ = {};
            classView_.LoadClass(rows);
        }
        return Enter(MenuScreen::Class, request_.engine, classes);
    }

    bool EnterDriver()
    {
        if (!driverViewChecked_ && !extras_.licenceView.empty() && extras_.licenceView[7] == '2') {
            driverViewChecked_ = true;
            Log("driver-view", driverView_.LoadDriver());
        }
        auto buttons = MakeDriverView(LicenceDrivers(), extras_.driver);
        if (!driverView_.Data().empty()) Log("driver-columns", extras_.driver.columns);
        if (roster_.restricted) {
            const auto drivers = RaceDrivers(request_.engine);
            for (unsigned i = 0; i < extras_.driver.ids.size(); ++i) {
                const auto id = extras_.driver.ids[i];
                if (id >= std::size(PspRaceDriverWeights) || !(drivers & (1u << id)))
                    buttons &= ~(1u << i);
            }
        }
#if MKW_PSP_RACE_BENCH
        if (qaSelectionRequested_) {
            if (!qaSelectionValid_) {
                Log("invalid-qa-gp-selection", 0);
                return false;
            }
            const auto& ids = extras_.driver.ids;
            const auto selected = std::find(ids.begin(), ids.end(), qaSelection_[0]);
            const auto index = unsigned(selected - ids.begin());
            if (selected == ids.end() || !(buttons & (1u << index))) {
                Log("qa-driver-unavailable", qaSelection_[0]);
                return false;
            }
            driverFocus_ = index;
        } else if (auto* marker = std::fopen("qa-gp-mario", "rb")) {
            std::fclose(marker);
            const auto& ids = extras_.driver.ids;
            const auto selected = std::find(ids.begin(), ids.end(), 0u);
            if (selected != ids.end()) driverFocus_ = selected - ids.begin();
        } else if (roster_.restricted && roster_.Has(7, 1) && !driverFocus_) {
            // The unmarked benchmark historically started with the base Luigi kart.
            const auto& ids = extras_.driver.ids;
            const auto selected = std::find(ids.begin(), ids.end(), 7u);
            if (selected != ids.end()) driverFocus_ = selected - ids.begin();
        }
#endif
        return Enter(MenuScreen::Driver, driverFocus_, buttons);
    }

    bool EnterKart()
    {
        if (!kartFramesChecked_) {
            kartFramesChecked_ = true;
            Log("kart-frames", kartFrames_.LoadKartFrames());
        }
        // KartSelect uses weight, followed by separate rows for karts and bikes.
        const unsigned weight = PspRaceDriverWeights[request_.driver];
        const bool mixed = MixedClass(request_.engine);
        auto& kart = extras_.kart;
        kart = {};
        kart.columns = mixed ? 2 : 1;
        unsigned mask = 0;
        unsigned initial = 0;
        for (unsigned kind = 0; kind < 2; ++kind) {
            if (!mixed && kind != request_.engine) continue;
            unsigned row = 0;
            for (unsigned slot = 0; slot < kKartMaxRows; ++slot) {
                const unsigned id = kind * 18 + slot * 3 + weight;
                if (!KartUnlocked(id)) continue;
                const unsigned index = row * kart.columns + (mixed ? kind : 0);
                kart.tiles[index].id = id;
                if (roster_.Has(request_.driver, id)) mask |= 1u << index;
                if (id == request_.vehicle) initial = index;
                ++row;
            }
            kart.rows = std::max(row, kart.rows);
        }
#if MKW_PSP_RACE_BENCH
        if (qaSelectionRequested_) {
            const auto selected = std::find_if(kart.tiles.begin(), kart.tiles.end(), [this](const auto& tile) {
                return tile.id == qaSelection_[1];
            });
            const auto index = unsigned(selected - kart.tiles.begin());
            if (selected == kart.tiles.end() || !(mask & (1u << index))) {
                Log("qa-kart-unavailable", qaSelection_[1]);
                return false;
            }
            initial = index;
        }
#endif
        if (!Enter(MenuScreen::Kart, initial, mask)) return false;
        const auto* table = pixels_ + kKartStatsOffset;
        for (auto& tile : kart.tiles) {
            if (tile.id >= 36) continue;
            for (unsigned i = 0; i < tile.bars.size(); ++i) {
                const auto bonus = int16_t(Read16(table + 14 * request_.driver + 2 * i));
                const auto base = int16_t(Read16(table + 14 * (27 + tile.id) + 2 * i));
                tile.bars[i] = std::clamp(float(base + bonus + (i == 0 ? 10 : 5)) /
                                           (i == 0 ? 35.0f : 30.0f), 0.0f, 1.0f);
            }
        }
        return true;
    }

    bool EnterGuestMii()
    {
        extras_.miiTab = 1;
        extras_.miiCount = 6;
        return Enter(MenuScreen::Mii, 0, 0x3f);
    }

    void MoveGrid(unsigned columns, unsigned rows, int horizontal, int vertical, uint32_t now)
    {
        const int column = int(page_.Focus() % columns), row = int(page_.Focus() / columns);
        const auto move = [this, columns, now](int x, int y) {
            const unsigned target = unsigned(y) * columns + unsigned(x);
            if (!(page_.Unlocked() & (1u << target))) return false;
            page_.MoveTo(target, now);
            return true;
        };
        if (horizontal) {
            for (int x = column + horizontal; x >= 0 && x < int(columns); x += horizontal)
                if (move(x, row)) return;
        } else if (vertical) {
            for (int y = row + vertical; y >= 0 && y < int(rows); y += vertical) {
                if (move(column, y)) return;
                for (int distance = 1; distance < int(columns); ++distance) {
                    if (column >= distance && move(column - distance, y)) return;
                    if (column + distance < int(columns) && move(column + distance, y)) return;
                }
            }
        }
    }

    CupAction Navigate(unsigned buttons, uint32_t now)
    {
        if (screen_ == MenuScreen::Cup) return page_.Update({
            bool(buttons & PSP_CTRL_LEFT), bool(buttons & PSP_CTRL_RIGHT),
            bool(buttons & PSP_CTRL_UP), bool(buttons & PSP_CTRL_DOWN),
            bool(buttons & PSP_CTRL_CROSS), bool(buttons & PSP_CTRL_CIRCLE)
        }, now);
        if (buttons & PSP_CTRL_CIRCLE) return CupAction::Back;
        if (buttons & PSP_CTRL_CROSS) return CupAction::Confirm;
        const bool left = buttons & PSP_CTRL_LEFT, right = buttons & PSP_CTRL_RIGHT;
        const bool up = buttons & PSP_CTRL_UP, down = buttons & PSP_CTRL_DOWN;
        const auto current = page_.Focus();
        switch (screen_) {
        case MenuScreen::Main:
        case MenuScreen::SinglePlayer:
            page_.MoveTo(MoveModeFocus(extras_.modeView, current, int(right) - int(left),
                                       int(down) - int(up)), now);
            break;
        case MenuScreen::Licence:
            if (up && current >= 2) {
                page_.MoveTo(current - 2, now);
            } else if (down && current < 2) {
                page_.MoveTo(current + 2, now);
            } else if (left && current % 2) {
                page_.MoveTo(current - 1, now);
            } else if (right && !(current % 2)) {
                page_.MoveTo(current + 1, now);
            }
            break;
        case MenuScreen::Mii:
            if (left && current % 5) page_.MoveTo(current - 1, now);
            if (right && current % 5 < 4) page_.MoveTo(current + 1, now);
            if (up && current >= 5) page_.MoveTo(current - 5, now);
            if (down) page_.MoveTo(current + 5, now);
            break;
        case MenuScreen::Class:
            if ((buttons & PSP_CTRL_START) && (ClassOptions() & kClassSwitchAvailable)) {
                request_.mixedVehicles = !request_.mixedVehicles;
                if (roster_.restricted) page_.Reset(current, RaceClasses());
                Log("class-vehicles", ClassOptions() & 3);
            }
            if (left == right && up != down) {
                const unsigned step = up ? 3 : 1;
                for (unsigned target = (page_.Focus() + step) % 4; target != page_.Focus();
                     target = (target + step) % 4) {
                    if (page_.Unlocked() & (1u << target)) {
                        page_.MoveTo(target, now);
                        break;
                    }
                }
            }
            break;
        case MenuScreen::Driver: {
            const unsigned columns = extras_.driver.columns;
            if (roster_.restricted || columns != 2) {
                MoveGrid(columns, 6, int(right) - int(left), int(down) - int(up), now);
                break;
            }
            if (left || right) page_.MoveTo(current ^ 1, now);
            if (up && current >= columns) page_.MoveTo(current - columns, now);
            if (down) page_.MoveTo(current + columns, now);
            break;
        }
        case MenuScreen::Kart: {
            const auto columns = extras_.kart.columns;
            if (roster_.restricted) {
                MoveGrid(columns, extras_.kart.rows, int(right) - int(left), int(down) - int(up), now);
                break;
            }
            if ((left || right) && columns == 2) page_.MoveTo(current ^ 1, now);
            if (up && current >= columns) page_.MoveTo(current - columns, now);
            if (down) page_.MoveTo(current + columns, now);
            break;
        }
        case MenuScreen::Drift:
            if (up || down || left || right) page_.MoveTo(current ^ 1, now);
            break;
        default: break;
        }
        return CupAction::None;
    }

    bool Back()
    {
        switch (screen_) {
        case MenuScreen::Licence:
#if !MKW_PSP_NATIVE_DRIVE
            sceKernelExitGame();
#endif
            return false;
        case MenuScreen::Main:
        case MenuScreen::Mii: return ShowLicence(licenceSlot_);
        case MenuScreen::SinglePlayer: return EnterMode(MenuScreen::Main);
        case MenuScreen::Class:
            return singleView_.Data().empty() ? ShowLicence(licenceSlot_) : EnterMode(MenuScreen::SinglePlayer);
        case MenuScreen::Driver: return EnterClass();
        case MenuScreen::Kart: return EnterDriver();
        case MenuScreen::Drift: return EnterKart();
        case MenuScreen::Cup: return Enter(MenuScreen::Drift, request_.drift, 3);
        case MenuScreen::Start: return Enter(MenuScreen::Cup, request_.cup, CupMask());
        default: return true;
        }
    }

    bool Confirm()
    {
        const unsigned focus = page_.Focus();
        switch (screen_) {
        case MenuScreen::Licence:
            if (focus != licenceSlot_) {
                UseLicence(focus);
                driverFocus_ = 0;
            }
            return Profile().card.occupied || request_.guestMii >= 0 ? EnterTop() : EnterGuestMii();
        case MenuScreen::Mii: {
            request_.guestMii = int(focus);
            request_.localMiiDefault = true;
            // All six supplied RFL default records at 0x8024C4D0 share this name.
            std::copy_n(PspLicenceSave::kGuestName, std::size(PspLicenceSave::kGuestName),
                        request_.localMiiName.begin());
            miiConfirmAt_ = frame_;
            Log("mii-confirm", focus);
            return true;
        }
        case MenuScreen::Main: return focus == 0 ? EnterMode(MenuScreen::SinglePlayer) : true;
        case MenuScreen::SinglePlayer: return focus == 0 ? EnterClass() : true;
        case MenuScreen::Class:
            request_.engine = focus;
            return EnterDriver();
        case MenuScreen::Driver:
            driverFocus_ = focus;
            request_.driver = extras_.driver.ids[focus];
#if MKW_PSP_NATIVE_DRIVE
            if (driverPreviewReady_) {
                driverConfirmAt_ = frame_;
                Log("driver-confirm", request_.driver);
                return true;
            }
#endif
            return EnterKart();
        case MenuScreen::Kart:
            request_.vehicle = extras_.kart.tiles[focus].id;
            return Enter(MenuScreen::Drift, request_.drift, 3);
        case MenuScreen::Drift:
            licences_[licenceSlot_].drift = focus;
            request_.drift = focus;
            driftConfirmAt_ = frame_;
            Log("drift-confirm", focus);
            return true;
        case MenuScreen::Cup:
            request_.cup = focus;
            cupConfirmAt_ = frame_;
            Log("cup-confirm", focus);
            return true;
        default: return true;
        }
    }

    uint8_t* pixels_;
#if MKW_PSP_NATIVE_DRIVE
    PspMenuPreview::TrophyPreview trophy_;
    SceUID courseWorker_ = -1;
    std::array<SceUID, 2> courseFiles_{-1, -1};
    PspMenuPreview::DriverPreview driverPreview_;
    PspMenuPreview::VehiclePreview vehiclePreview_, cardPreview_;
    uint32_t cardAttempted_ = 0;
    bool vehiclePreviewReady_ = false;
    unsigned lastVehicleDriver_ = 0xff, lastVehicle_ = 0xff;
    // CharacterSelect::OnButtonDriverClick uses the greater of the OK BRLAN
    // and the manager's longest sel_gut clip. The stock pack is 31 vs 78.
    static constexpr unsigned kDriverConfirmFrames = 78;
    bool driverPreviewReady_ = false;
    unsigned driverConfirmAt_ = 0;
    unsigned lastDriverPreview_ = 0xff, driverPreviewSince_ = 0;
    void* drawBuffer_ = nullptr;
#endif
    std::array<Licence, 4>& licences_;
#if MKW_PSP_NATIVE_DRIVE
    std::unique_ptr<LicenceNameView> licenceNames_;
#endif
    CourseRoster roster_;
    MenuExtras extras_;
    MenuMovie movie_;
    uint32_t cupMovieAt_ = 0;
    ModeView mainView_, singleView_, classView_, driverView_, kartFrames_, courseView_, cupStatus_, driftView_, miiPicker_;
    unsigned classRows_ = 0;
    // LoadNextPageById waits for PadEasy's 31-frame OK group.
    static constexpr unsigned kDriftConfirmFrames = kDriftLightFrames;
    // Offline Grand Prix changes section after the CupSelectCup OK group.
    unsigned driftConfirmAt_ = 0, cupConfirmAt_ = 0;
    // MiiSelect waits for common_w019_mii's 31-frame OK group.
    unsigned miiConfirmAt_ = 0;
    bool modeChecked_ = false, driverViewChecked_ = false, kartFramesChecked_ = false, courseViewChecked_ = false, driftViewChecked_ = false, miiPickerChecked_ = false;
    CupPage page_;
    PspRaceRequest request_;
    MenuScreen screen_{}, pack_{};
    uint32_t enteredAt_ = 0, firstFrameAt_ = 0;
    unsigned frame_ = 0, driverFocus_ = 0, licenceSlot_ = 0;
    bool loaded_ = false, launch_ = false, rosterLoaded_ = false;
#if MKW_PSP_RACE_BENCH
    std::array<uint8_t, 2> qaSelection_{};
    bool qaSelectionRequested_ = false, qaSelectionValid_ = false;
#endif
};

bool RunNativeMenu(bool firstFrameOnly = false)
{
    const auto started = sceKernelGetSystemTimeLow();
#if MKW_PSP_NATIVE_DRIVE
    struct alignas(64) MenuPixels { std::array<uint8_t, kCupUiBytes> data; };
    std::unique_ptr<MenuPixels> pixels(new (std::nothrow) MenuPixels);
    if (!pixels) return false;
    auto* menuPixels = pixels->data.data();
#else
    if (sceGeEdramGetSize() < kAssetOffset + kCupUiBytes) return false;
    const auto base = reinterpret_cast<uintptr_t>(sceGeEdramGetAddr()) | 0x40000000u;
    auto* menuPixels = reinterpret_cast<uint8_t*>(base + kAssetOffset);
#endif
    auto licences = ReadLicences();
    std::span<const uint8_t> licenceView, guestView;
    struct alignas(64) GuestBlock { uint8_t bytes[64]; };
    static_assert(kGuestViewBytes % sizeof(GuestBlock) == 0);
    std::unique_ptr<GuestBlock[]> guest;
#if MKW_PSP_NATIVE_DRIVE
    struct alignas(64) LicencePixels {
        std::array<uint8_t, kLicencePortraitViewBytes + kLicenceMedalBytes> data;
    };
    std::unique_ptr<LicencePixels> licencePixels;
    SceIoStat stat{};
    if (sceIoGetstat("licence.view", &stat) >= 0 &&
        stat.st_size > 0 && stat.st_size <= kLicencePortraitViewBytes + kLicenceMedalBytes &&
        IsLicenceViewSize(unsigned(stat.st_size))) {
        const auto bytes = size_t(stat.st_size);
        licencePixels.reset(new (std::nothrow) LicencePixels);
        if (licencePixels) {
            auto* view = licencePixels->data.data();
            if (ReadAsset(view, "licence.view", bytes) && ValidateLicenceView({view, bytes})) {
                licenceView = {view, bytes};
                sceKernelDcacheWritebackRange(view, bytes);
            }
        }
    }
    if (sceIoGetstat("guest.view", &stat) >= 0 &&
        (stat.st_size == kGuestViewBytes || stat.st_size == 2 * kGuestViewBytes)) {
        const auto file = sceIoOpen("guest.view", PSP_O_RDONLY, 0);
        if (file >= 0) {
            const auto bytes = size_t(stat.st_size);
            guest.reset(new (std::nothrow) GuestBlock[bytes / sizeof(GuestBlock)]);
            auto* texels = reinterpret_cast<uint8_t*>(guest.get());
            const bool loaded = guest && PspLicenceSave::ReadAll(file, {texels, bytes});
            sceIoClose(file);
            if (loaded && !std::memcmp(texels, "WCMIIG01", 8)) {
                const bool licenceGuests = bytes == 2 * kGuestViewBytes &&
                    !std::memcmp(texels + kGuestViewBytes, "WCLICG01", 8);
                guestView = {texels, licenceGuests ? bytes : kGuestViewBytes};
                sceKernelDcacheWritebackRange(texels, guestView.size());
                Log("guest-portraits", 6);
                if (licenceGuests) Log("licence-guest-portraits", 6);
            } else {
                guest.reset();
            }
        }
    }
#endif
    Frontend menu(menuPixels, licenceView, guestView, licences);
    if (!menu.ShowLicence()) return false;
    if (sceDisplaySetMode(0, kWidth, kHeight) < 0 || sceGuInit() < 0) return false;

    sceGuStart(GU_DIRECT, commands);
    sceGuDrawBuffer(GU_PSM_8888, nullptr, kStride);
    sceGuDispBuffer(kWidth, kHeight, reinterpret_cast<void*>(kSurfaceBytes), kStride);
    sceGuOffset(2048 - kWidth / 2, 2048 - kHeight / 2);
    sceGuViewport(2048, 2048, kWidth, kHeight);
    sceGuFinish();
    sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE);
    sceGuDisplay(GU_TRUE);

    PspButtonEdges buttonEdges;
    buttonEdges.Reset();
    unsigned held = 0;
    uint32_t repeatAt = started;
#if MKW_PSP_RACE_BENCH
    uint32_t nextBenchConfirm = started + 500000;
#endif
    bool shown = false;
    for (;;) {
#if MKW_PSP_NATIVE_DRIVE
        if (PspHomeExitRequested()) break;
#endif
        const auto now = sceKernelGetSystemTimeLow();
        SceCtrlData pad{};
        unsigned pressed = 0;
        if (buttonEdges.Poll(pad, pressed)) held = pad.Buttons;
#if MKW_PSP_RACE_BENCH
        pressed = 0;
        if (int32_t(now - nextBenchConfirm) >= 0) {
            pressed = PSP_CTRL_CROSS;
            nextBenchConfirm = now + 440000;
        }
#endif
        if (!(held & kDirections) || (pressed & kDirections)) repeatAt = now + 300000;
        else if (int32_t(now - repeatAt) >= 0) {
            pressed |= held & kDirections;
            repeatAt = now + 105000;
        }
        if (shown && !menu.Update(pressed, now)) break;
        if (!menu.Draw(sceKernelGetSystemTimeLow())) break;
        if (!shown) Log("first-interactive-frame-us", sceKernelGetSystemTimeLow() - started);
        shown = true;
        if (firstFrameOnly) break;
        if (menu.Launch()) {
            pendingRace = menu.Request();
#if MKW_PSP_NATIVE_DRIVE
            menu.BindGrandPrixSave(grandPrixSave);
#endif
            Log("race-class", pendingRace.engine);
            Log("race-driver", pendingRace.driver);
            Log("race-vehicle", pendingRace.vehicle);
            Log("race-drift", pendingRace.drift);
            if (pendingRace.guestMii >= 0) Log("race-mii-guest", unsigned(pendingRace.guestMii));
            Log("race-confirm", pendingRace.cup);
            break;
        }
    }
    sceGuTerm();
    return menu.Launch();
}
#endif
} // namespace

const PspRaceRequest* PspPendingRace()
{
    return racePending ? &pendingRace : nullptr;
}

void PspFinishRaceHandoff()
{
    racePending = false;
}

PspGrandPrixSaveResult PspSaveCompletedGrandPrix(const PspGrandPrixResult& result)
{
#if MKW_PSP_NATIVE_DRIVE
    const auto saved = grandPrixSave.Complete(result);
    Log("licence-save-award", unsigned(saved));
    return saved;
#else
    (void)result;
    return PspGrandPrixSaveResult::Ineligible;
#endif
}

extern "C" int PspMenuBoot()
{
#if MKW_PSP_NATIVE_DRIVE
    while (!PspHomeExitRequested() && RunNativeMenu() && !PspHomeExitRequested()) {
        const bool ran = PspRunLuigiDrive(pendingRace);
        grandPrixSave.End();
        if (!ran) return 1;
#if MKW_PSP_RACE_BENCH
        if (auto* marker = std::fopen("qa-gp-finish-flow", "rb")) {
            std::fclose(marker);
            RunNativeMenu(true);
        }
        break;
#endif
    }
    return 0;
#else
#if MKW_PSP_NATIVE_BOOT
    racePending = RunNativeMenu();
    if (!racePending) return 1;
#endif
    return PspOriginalMain();
#endif
}
