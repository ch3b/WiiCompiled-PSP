#pragma once

#include <array>
#include <cstdint>
#include <cstdio>
#include <span>

namespace PspMenuPreview {
class TrophyPreview;
class DriverPreview;
class VehiclePreview;
}

namespace PspNativeMenu {

enum class MenuScreen { Cup, Drift, Class, Driver, Start, Kart, Licence, Mii, Records, Loading, Main, SinglePlayer };
inline constexpr unsigned kDriverRoster[] = {6, 1, 8, 14, 0, 7, 10, 16, 11, 2, 9, 3};
inline constexpr std::array<uint8_t, 24> kAllDrivers = {
    6, 12, 8, 13, 1, 14, 4, 5,
    0, 7, 10, 17, 16, 18, 15, 20,
    11, 2, 19, 23, 9, 22, 3, 21,
};
struct DriverView {
    std::array<uint8_t, kAllDrivers.size()> ids{};
    unsigned columns = 2;
};
unsigned MakeDriverView(uint32_t available, DriverView& view);
inline constexpr unsigned kKartMaxRows = 6;
struct KartTile {
    uint8_t id = 0xff;
    std::array<float, 7> bars{};
};
struct KartView {
    std::array<KartTile, 2 * kKartMaxRows> tiles{};
    unsigned rows = 0;
    unsigned columns = 0;
};
struct LicenceCard {
    std::array<char, 11> name{};
    std::array<uint8_t, 8> miiId{};
    std::array<uint8_t, 4> completed{};
    std::array<std::array<uint8_t, 8>, 4> medals{};
    uint8_t cupUnlocks = 0x33;
    bool mirror = false;
    bool occupied = false;
};
struct CupResult {
    uint8_t trophy = 0, rank = 0;
    bool played = false;
};
struct LicenceNameView {
    static constexpr unsigned kWidth = 512, kBandHeight = 64;
    struct Name {
        int left = 0;
        unsigned width = 0, advance = 0;
    };
    std::array<Name, 4> names{};
    unsigned fontWidth = 0, fontHeight = 0;
    alignas(64) std::array<uint16_t, kWidth * kBandHeight * 4> pixels{};
};
bool PrepareLicenceNames(std::FILE& font,
                         const std::array<std::array<char16_t, 11>, 4>& names, LicenceNameView& view);
inline constexpr unsigned kCupStatusHeader = 64, kCupStatusWidth = 256, kCupStatusHeight = 16;
inline constexpr unsigned kCupStatusStates = 1 + 4 * 9;
inline constexpr unsigned kCupStatusEntryBytes = kCupStatusHeader + 2 * kCupStatusWidth * kCupStatusHeight;
inline constexpr unsigned kCupStatusBytes = kCupStatusHeader + 4 * kCupStatusStates * kCupStatusEntryBytes;
bool ValidateCupStatus(std::span<const uint8_t> view);

inline constexpr unsigned kCupConfirmFrames = 31, kMiiConfirmFrames = 31;

struct MenuExtras {
    std::array<CupResult, 8> cupResults;
    KartView kart;
    DriverView driver;
    LicenceCard licence;
    std::array<LicenceCard, 4> licences{};
    std::span<const uint8_t> licenceView{};
    std::span<const uint8_t> guestView{};
    std::span<const uint8_t> movieFrame{};
    std::span<const uint8_t> modeView{};
    std::span<const uint8_t> driverView{}, kartFrames{}, cupStatus{};
    unsigned cupEngine = 0, cupConfirmFrame = kCupConfirmFrames;
    const PspMenuPreview::TrophyPreview* trophy = nullptr;
    void* drawBuffer = nullptr;
    unsigned trophyTicks = 0;
    PspMenuPreview::DriverPreview* driverPreview = nullptr;
    unsigned driverTicks = 0;
    PspMenuPreview::VehiclePreview* vehiclePreview = nullptr;
    unsigned driftConfirmFrame = 31;
    unsigned vehicleTicks = 0;
    uint32_t vehicleCardMask = 0;
    bool driverConfirmed = false;
    const LicenceNameView* licenceNames = nullptr;
    unsigned miiCount = 0, miiTab = 0, miiConfirmFrame = kMiiConfirmFrames;
    unsigned miiPortraits = 0;
};
inline constexpr unsigned kLicenceViewHeader = 512;
inline constexpr unsigned kLicenceViewWidth = 512, kLicenceViewHeight = 256;
inline constexpr unsigned kLicenceTextureBytes = kLicenceViewWidth * kLicenceViewHeight * 2;
inline constexpr unsigned kLicenceViewBytes = kLicenceViewHeader + 2 * kLicenceTextureBytes;
inline constexpr unsigned kLicencePortraitHeader = 64, kLicencePortraitTile = 128, kLicencePortraitExtent = 96;
inline constexpr unsigned kLicencePortraitViewBytes = kLicenceViewBytes + kLicencePortraitHeader +
                                                     4 * kLicencePortraitTile * kLicencePortraitTile * 4;
inline constexpr unsigned kLicenceMedalBytes = 64;
constexpr bool LicenceHasMedalData(unsigned bytes)
{
    return bytes == kLicenceViewBytes + kLicenceMedalBytes ||
           bytes == kLicencePortraitViewBytes + kLicenceMedalBytes;
}
constexpr bool IsLicenceViewSize(unsigned bytes)
{
    return bytes == kLicenceViewBytes || bytes == kLicencePortraitViewBytes || LicenceHasMedalData(bytes);
}
bool ValidateLicenceView(std::span<const uint8_t> view);
inline constexpr unsigned kGuestViewHeader = 64, kGuestViewWidth = 512, kGuestViewHeight = 256;
inline constexpr unsigned kGuestViewBytes = kGuestViewHeader + kGuestViewWidth * kGuestViewHeight * 4;

inline constexpr unsigned kClassSwitchAvailable = 1u << 8;

enum class CupAction { None, Confirm, Back };

struct CupInput {
    bool left, right, up, down, confirm, back;
};

class CupPage {
public:
    void Reset(unsigned initial, unsigned unlocked);
    CupAction Update(CupInput pressed, uint32_t now);
    void MoveTo(unsigned next, uint32_t now);
    unsigned Focus() const { return focus_; }
    unsigned Unlocked() const { return unlocked_; }
    unsigned PreviousFocus() const { return previous_; }
    uint32_t FocusAge(uint32_t now) const { return now - changed_; }
    float Highlight(unsigned cup, uint32_t now) const;

private:
    unsigned focus_ = 0, previous_ = 0, unlocked_ = 1;
    uint32_t changed_ = 0;
    bool moving_ = false;
};

inline constexpr unsigned kCupUiWidth = 512, kCupUiHeight = 128;
inline constexpr unsigned kCupLabelCount = 79, kCupLabelStride = 64;
inline constexpr unsigned kCupUiTextureOffset = 16 + 96 + kCupLabelCount * kCupLabelStride;
inline constexpr unsigned kDriftStillOffset = kCupUiTextureOffset + kCupUiWidth * kCupUiHeight * 2;
inline constexpr unsigned kDriftStillWidth = 128, kDriftStillHeight = 32;
inline constexpr unsigned kModeViewHeader = 192, kModeStateHeader = 640;
inline constexpr unsigned kModeStateBytes = kModeStateHeader + kLicenceTextureBytes;
inline constexpr unsigned kCourseViewBytes = kModeViewHeader + kLicenceTextureBytes + 8 * kModeStateBytes;
inline constexpr unsigned kCupLightHeader = 20160, kCupLightWidth = 512, kCupLightHeight = 128;
inline constexpr unsigned kCourseAnimatedViewBytes =
    kCourseViewBytes + kCupLightHeader + kCupLightWidth * kCupLightHeight * 2;
bool ValidateCourseView(std::span<const uint8_t> view);
inline constexpr unsigned kMiiPickerBytes = kModeViewHeader + kLicenceTextureBytes + 6 * kModeStateBytes;
inline constexpr unsigned kMiiAnimatedViewBytes = kMiiPickerBytes + 13440;
bool ValidateMiiPicker(std::span<const uint8_t> view);
inline constexpr unsigned kDriftViewBytes = kModeViewHeader + kLicenceTextureBytes + 2 * kModeStateBytes;
inline constexpr unsigned kDriftLightFrames = 31, kDriftLightHeader = 896;
inline constexpr unsigned kDriftLightWidth = 512, kDriftLightHeight = 64;
inline constexpr unsigned kDriftAnimatedViewBytes =
    kDriftViewBytes + kDriftLightHeader + 2 * kDriftLightWidth * kDriftLightHeight;
bool ValidateDriftView(std::span<const uint8_t> view);
inline constexpr unsigned kModeMaxControls = 8;
inline constexpr unsigned kClassViewVariants = 5;
constexpr unsigned ModeControlCount(MenuScreen screen) { return screen == MenuScreen::Main ? 8 : 4; }
constexpr unsigned ModeViewBytes(MenuScreen screen)
{
    return kModeViewHeader + kLicenceTextureBytes + ModeControlCount(screen) * kModeStateBytes;
}
bool ValidateModeView(std::span<const uint8_t> view, MenuScreen screen);
constexpr unsigned ClassViewBytes(unsigned rows)
{
    return kModeViewHeader + kLicenceTextureBytes + kClassViewVariants * rows * kModeStateBytes;
}
bool ValidateClassView(std::span<const uint8_t> view, unsigned rows);
inline constexpr unsigned kKartFrameHeader = 1024, kKartFrameSize = 512;
inline constexpr unsigned kKartFrameBytes = kKartFrameHeader + 2 * kKartFrameSize * kKartFrameSize;
inline constexpr unsigned kKartNameAtlasHeight = 256;
inline constexpr unsigned kKartNamedFrameBytes = kKartFrameBytes + 2 * kKartFrameSize * kKartNameAtlasHeight;
inline constexpr unsigned kKartChromeFrameBytes = kKartNamedFrameBytes + 2 * kKartFrameSize * kKartNameAtlasHeight;
inline constexpr unsigned kKartPortraitFrameBytes = kKartChromeFrameBytes + 2 * kKartFrameSize * kKartFrameSize;
inline constexpr unsigned kKartModelFrameBytes = kKartPortraitFrameBytes + 64 + 4 * 36 * 12 * sizeof(float);
struct KartCardModel {
    std::array<float, 12> transform;
    unsigned width{}, height{};
};
KartCardModel ReadKartCardModel(std::span<const uint8_t> view, unsigned rows, unsigned id);
bool ValidateKartFrames(std::span<const uint8_t> view);
inline constexpr unsigned kDriverViewHeader = 1024, kDriverViewArtBytes = 512 * 512 * 2;
inline constexpr unsigned kDriverViewBytes = kDriverViewHeader + kLicenceTextureBytes + kDriverViewArtBytes;
bool ValidateDriverView(std::span<const uint8_t> view);
unsigned MoveModeFocus(std::span<const uint8_t> view, unsigned focus, int horizontal, int vertical);

inline constexpr unsigned kMenuMovieWidth = 256, kMenuMovieHeight = 128, kMenuMovieHeader = 64;
inline constexpr unsigned kMenuMovieFrameBytes = kMenuMovieWidth * kMenuMovieHeight * sizeof(uint16_t);
inline constexpr unsigned kCupUiBytes = kDriftStillOffset + kDriftStillWidth * kDriftStillHeight * 2;

// Verify once when loading. Keep the validated, aligned texture data alive
// through list completion.
bool ValidateCupUi(std::span<const uint8_t> resource, MenuScreen screen);
bool DrawNativeMenu(std::span<const uint8_t> ui, MenuScreen screen,
                 const CupPage& page, const char* engineClass, unsigned classOptions, const MenuExtras& extras, uint32_t now);

bool DrawNativeMenuFade(std::span<const uint8_t> ui, unsigned shade);

} // namespace PspNativeMenu
