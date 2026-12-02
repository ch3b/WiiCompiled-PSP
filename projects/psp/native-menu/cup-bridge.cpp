#include "guest_abi/guest_abi.h"
#include "psp_native_cup_page.h"
#include "native-boot.h"
#include "race-entry.h"

#include <pspctrl.h>
#include <pspkernel.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <pspiofilemgr.h>
#include <span>
#include <string_view>

extern "C" void CupOriginalSceneDraw(CpuContext*);
extern "C" void CupOriginalSectionUpdate(CpuContext*);
extern "C" uint8_t* PspNativeMenuVram();
extern "C" bool SubmitNativeMenu(std::span<const uint8_t> ui, PspNativeMenu::MenuScreen,
                                    const PspNativeMenu::CupPage&, const char*, unsigned, const PspNativeMenu::MenuExtras&, uint32_t, unsigned);

namespace {
using namespace PspNativeMenu;

constexpr uint32_t kCupPage = 0x6e, kDriftPage = 0x6d, kClassPage = 0x6a, kDriverPage = 0x6b, kStartPage = 0x4b, kKartPage = 0x6c, kLicencePage = 0x65, kMiiPage = 0x60;
constexpr uint32_t kGrandPrix = 0x48, kMiiSection = 0x45;
constexpr uint32_t kFirstLicenceSection = 0x3f, kLastLicenceSection = 0x43;
constexpr uint32_t kTransitionFadeUs = 175000;
constexpr uint32_t kTransitionHoldUs = 3500000;
constexpr unsigned kTransitionShade = 96;
constexpr uint32_t kActive = 4;
constexpr uint32_t kSectionManager = 0x809c1e38;
#if MKW_PSP_ORIGINAL_RACE_TRACE
constexpr uint32_t kKartManager = 0x809c18f8;

uint32_t TraceRead(uint32_t address)
{
    uint32_t value = 0;
    if (address >= 0x80000000) Memory::TryRead32(address, value);
    return value;
}

bool RaceTrace(CpuContext* ctx, uint32_t section)
{
    const auto sectionId = TraceRead(section);
    if (sectionId != kDirectRaceSection && sectionId != kGrandPrixDriveSection) return false;
    static const bool skipDraw = [] {
        if (auto* file = std::fopen("qa-original-sim-only", "rb")) {
            std::fclose(file);
            return true;
        }
        return false;
    }();
    const auto start = sceKernelGetSystemTimeLow();
    const auto manager = TraceRead(kKartManager); // Kart::Manager::CreateInstance
    const auto player = TraceRead(TraceRead(manager + 0x20)); // GetKartPlayer(0)
    const auto links = TraceRead(player);
    const auto holder = TraceRead(TraceRead(links + 8) + 0x90);
    const auto dynamics = TraceRead(holder + 4);
    const auto readFloat = [](uint32_t address) { return std::bit_cast<float>(TraceRead(address)); };
    // SetKartPosition, GetMtx, GetSpeed and GetDriftState in the PAL image.
    const float x = readFloat(dynamics + 0x68), y = readFloat(dynamics + 0x6c);
    const float z = readFloat(dynamics + 0x70), speed = readFloat(dynamics + 0xd4);
    const float forwardX = readFloat(holder + 0xa4), forwardZ = readFloat(holder + 0xc4);
    const unsigned drift = TraceRead(TraceRead(links + 0x28) + 0xfc) >> 16;
    const bool ready = dynamics && std::isfinite(x) && std::isfinite(y) && std::isfinite(z) &&
        std::isfinite(speed) && std::isfinite(forwardX) && std::isfinite(forwardZ);
    if (!ready || !skipDraw) CupOriginalSceneDraw(ctx);
    static uint32_t previous = 0;
    static unsigned frames = 0;
    if (ready) {
        if (auto* file = std::fopen("original-race-frames.log", "a")) {
            std::fprintf(file, "frame=%u section=%02x players=%u interval_us=%u draw_us=%u draw_skipped=%u "
                "position=%.4f,%.4f,%.4f speed=%.4f forward=%.6f,%.6f drift=%u\n",
                ++frames, sectionId, TraceRead(manager + 0x24) >> 24,
                previous ? unsigned(start - previous) : 0,
                unsigned(sceKernelGetSystemTimeLow() - start), skipDraw,
                x, y, z, speed, forwardX, forwardZ, drift);
            std::fclose(file);
        }
        previous = start;
    }
    return true;
}
#endif
constexpr uint32_t kCupControlOffset = 1732;
constexpr uint32_t kFirstButtonOffset = 372;
constexpr uint32_t kButtonStride = 596;
constexpr uint32_t kButtonIdOffset = 576;
constexpr uint32_t kCupControlCurrent = 5180;

CupPage focus;
MenuScreen screen;
uint8_t* assets;
MenuScreen loadedPack;
MenuExtras extras;
auto& kart = extras.kart;
uint32_t kartButtons[2 * kKartMaxRows];
uint32_t miiButtons[10];
uint32_t activePage, fallbackPage;
uint32_t previousButtons, repeatAt;
uint32_t visualExitAt, visualEntryAt;
bool visualExit;
bool cupSelectionAvailable;
bool classSwitchAttempted;
bool hideHandoffMenus;
bool directRaceQueued;
uint32_t pageButtons[4];
uint32_t driverButtons[kAllDrivers.size()];
unsigned lastDrift, classOptions;
const char* engineClass = "50cc";

bool LoadAssets(MenuScreen requested)
{
    const auto pack = requested == MenuScreen::Driver || requested == MenuScreen::Kart ||
                      requested == MenuScreen::Licence || requested == MenuScreen::Mii ||
                      requested == MenuScreen::Start ?
                      requested : MenuScreen::Cup;
    if (assets && loadedPack == pack) return true;
    assets = nullptr;
    auto* vram = PspNativeMenuVram();
    if (!vram) return false;
    const char* path = pack == MenuScreen::Driver ? "driver.ui" :
                       pack == MenuScreen::Kart ? "kart.ui" :
                       pack == MenuScreen::Licence ? "licence.ui" :
                       pack == MenuScreen::Mii ? "mii.ui" :
                       pack == MenuScreen::Start ? "start.ui" : "cup.ui";
    const auto file = sceIoOpen(path, PSP_O_RDONLY, 0);
    if (file < 0) return false;
    alignas(64) uint8_t staging[2048];
    size_t offset = 0;
    while (offset < kCupUiBytes) {
        const auto requested = std::min(sizeof(staging), size_t(kCupUiBytes) - offset);
        const int bytes = sceIoRead(file, staging, requested);
        if (bytes <= 0) break;
        std::memcpy(vram + offset, staging, bytes);
        offset += bytes;
    }
    const bool exact = offset == kCupUiBytes && sceIoRead(file, staging, 1) == 0;
    sceIoClose(file);
    if (!exact || !ValidateCupUi(std::span(vram, kCupUiBytes), pack)) return false;
    assets = vram;
    loadedPack = pack;
    return true;
}

uint32_t FindPage(uint32_t section, MenuScreen& result, bool settled = true)
{
    uint32_t sectionId, id, count, top, state;
    if (!section || !Memory::TryRead32(section, sectionId)) return 0;
    const bool licence = sectionId >= kFirstLicenceSection && sectionId <= kLastLicenceSection;
    if ((!licence && sectionId != kGrandPrix && sectionId != kMiiSection) ||
        !Memory::TryRead32(section + 892, count) || !count || count > 10 ||
        !Memory::TryRead32(section + 852 + 4 * (count - 1), top) || !top ||
        !Memory::TryRead32(top + 4, id) ||
        (settled && (!Memory::TryRead32(top + 8, state) || state != kActive)))
        return 0;
    if (licence) {
        if (id != kLicencePage) return 0;
        result = MenuScreen::Licence;
        return top;
    }
    if (sectionId == kMiiSection) {
        if (id != kMiiPage) return 0;
        result = MenuScreen::Mii;
        return top;
    }
    if (id != kCupPage && id != kDriftPage && id != kClassPage &&
        id != kDriverPage && id != kStartPage && id != kKartPage) return 0;
    result = id == kCupPage ? MenuScreen::Cup : id == kDriftPage ? MenuScreen::Drift :
             id == kClassPage ? MenuScreen::Class :
             id == kDriverPage ? MenuScreen::Driver :
             id == kKartPage ? MenuScreen::Kart : MenuScreen::Start;
    return top;
}

uint32_t CurrentSection()
{
    uint32_t manager = 0, section = 0;
    if (Memory::TryRead32(kSectionManager, manager) && manager)
        Memory::TryRead32(manager, section);
    return section;
}

void Log(const char* event, unsigned value)
{
    if (auto* log = std::fopen("native-cup.log", "a")) {
        std::fprintf(log, "%s=%u us=%u\n", event, value, unsigned(sceKernelGetSystemTimeLow()));
        std::fclose(log);
    }
}

bool EnterCup(uint32_t page)
{
    const auto control = page + kCupControlOffset;
    uint32_t initial = 0;
    if (!Memory::TryRead32(control + kCupControlCurrent, initial)) return false;
    unsigned unlocked = 0;
    for (unsigned i = 0; i < 8; ++i) {
        uint32_t id;
        if (!Memory::TryRead32(control + kFirstButtonOffset + i * kButtonStride + kButtonIdOffset, id) ||
            (id != i && id != UINT32_MAX)) {
            Log("button-layout-mismatch", i);
            return false;
        }
        if (id == i) unlocked |= 1u << i;
    }
    if (!(unlocked & 1)) return false;
    uint32_t raceData = 0, engine = 0;
    constexpr const char* classes[] = {"50cc", "100cc", "150cc", "Mirror"};
    if (Memory::TryRead32(0x809bd728u, raceData) && raceData)
        Memory::TryRead32(raceData + 0x1760, engine);
    engineClass = engine < 4 ? classes[engine] : "";
    focus.Reset(initial, unlocked);
    Log("unlocked", focus.Unlocked());
    return true;
}

unsigned ReadMenuButtons(uint32_t page, unsigned count, bool classButtons = false)
{
    uint32_t buttons = 0, id = 0;
    if (!Memory::TryRead32(page + 72, buttons) || !buttons) return 0;
    unsigned unlocked = 0;
    for (unsigned i = 0; i < count; ++i) {
        if (!Memory::TryRead32(buttons + i * 4, pageButtons[i]) || !pageButtons[i] ||
            !Memory::TryRead32(pageButtons[i] + kButtonIdOffset, id)) break;
        if (classButtons && i < 2 && id == i + 4) classOptions |= 1u << i;
        else if (id != i) break;
        unlocked |= 1u << i;
    }
    return unlocked;
}

bool ReadFocusedButton(uint32_t page, uint32_t& id)
{
    uint32_t manager = 0, manipulator = 0, owner = 0;
    return Memory::TryRead32(page + 56, manager) && manager &&
           Memory::TryRead32(manager + 84, manipulator) && manipulator >= 372 &&
           Memory::TryRead32(manipulator + 60, owner) && owner == manager &&
           Memory::TryRead32(manipulator - 372 + kButtonIdOffset, id);
}

bool EnterDrift(uint32_t page)
{
    const unsigned unlocked = ReadMenuButtons(page, 3);
    if ((unlocked & 3) != 3) {
        Log("drift-layout-mismatch", unlocked);
        return false;
    }
    // The game assigns ID 0 to Manual and ID 1 to Automatic.
    // The authored screen displays Automatic above Manual.
    std::swap(pageButtons[0], pageButtons[1]);
    uint32_t id;
    const unsigned initial = ReadFocusedButton(page, id) && id < 2 ? 1 - id : lastDrift;
    focus.Reset(initial, unlocked);
    return true;
}

bool EnterClass(uint32_t page)
{
    uint32_t toggle, licenseManager, slotWord, unlockWord, raceData, initial;
    if (!Memory::TryRead32(page + 1864, toggle) ||
        !Memory::TryRead32(0x809bd748u, licenseManager) || !licenseManager ||
        !Memory::TryRead32(licenseManager + 52, slotWord) || (slotWord & 65535) >= 4 ||
        !Memory::TryRead32(licenseManager + 56 + (slotWord & 65535) * 37872 +
                           36864, unlockWord) ||
        !Memory::TryRead32(0x809bd728u, raceData) || !raceData ||
        !Memory::TryRead32(raceData + 6016, initial)) {
        Log("class-profile-unavailable", page);
        return false;
    }
    const unsigned count = unlockWord & (1u << 20) ? 4 : 3;
    classOptions = toggle >> 24 ? kClassSwitchAvailable : 0;
    const unsigned unlocked = ReadMenuButtons(page, count, true);
    if (unlocked != (1u << count) - 1) {
        Log("class-layout-mismatch", unlocked);
        return false;
    }
    focus.Reset(initial & 3, unlocked);
    return true;
}

bool EnterDriver(uint32_t page)
{
    constexpr uint32_t kControl = 1732;
    uint32_t count, controlButtons, initialId = 0;
    if (!Memory::TryRead32(page + kControl + 428, count) || count < std::size(kDriverRoster) ||
        count > 45 || !Memory::TryRead32(page + kControl + 432, controlButtons) ||
        !controlButtons) return false;
    ReadFocusedButton(page, initialId);
    unsigned available = 0;
    for (unsigned i = 0; i < count; ++i) {
        const uint32_t button = controlButtons + 608 * i;
        uint32_t id;
        if (!Memory::TryRead32(button + kButtonIdOffset, id)) return false;
        if (id == UINT32_MAX || id == 0xffffff9c) continue;
        if (id >= kAllDrivers.size()) {
            if (PspPendingRace()) continue;
            Log("driver-extra-slot", id);
            return false;
        }
        if (available & (1u << id)) return false;
        available |= 1u << id;
        driverButtons[id] = button;
    }
    for (const auto id : kDriverRoster)
        if (!(available & (1u << id))) return false;

    const auto mask = MakeDriverView(available, extras.driver);
    const auto& ids = extras.driver.ids;
    focus.Reset(std::find(ids.begin(), ids.end(), initialId) - ids.begin(), mask);
    return true;
}

bool ReadHalfword(uint32_t address, int& result)
{
    uint32_t word;
    if (!Memory::TryRead32(address & ~3u, word)) return false;
    result = static_cast<int16_t>(word >> ((address & 2) ? 0 : 16));
    return true;
}

bool ReadKartStats(uint32_t character, uint32_t vehicle, uint32_t driverTable,
                   uint32_t vehicleTable, KartTile& tile)
{
    // MachineGraph groups the Mii driver bonuses by weight.
    if (character >= 24 && character <= 27) character = 24;
    else if (character >= 30 && character <= 33) character = 25;
    else if (character >= 36 && character <= 39) character = 26;
    if (character > 44) return false;

    uint32_t driverStats, vehicleStats;
    if (!Memory::TryRead32(driverTable + 4 * character, driverStats) || !driverStats ||
        !Memory::TryRead32(vehicleTable + 4 * vehicle, vehicleStats) || !vehicleStats) return false;
    for (unsigned stat = 0; stat < tile.bars.size(); ++stat) {
        int bonus, base;
        if (!ReadHalfword(driverStats + 2 * stat, bonus) ||
            !ReadHalfword(vehicleStats + 2 * stat, base)) return false;
        const int padding = stat == 0 ? 10 : 5;
        const float scale = stat == 0 ? 35.0f : 30.0f;
        tile.bars[stat] = std::clamp(float(bonus + base + padding) / scale, 0.0f, 1.0f);
    }
    return true;
}

bool EnterKart(uint32_t page)
{
    uint32_t mode, rows, pageControls, grid, rowList, driverTable, vehicleTable;
    uint32_t manager, parameters, character;
    if (!Memory::TryRead32(page + 1772, mode) || mode > 2 ||
        !Memory::TryRead32(page + 2568, rows) || !rows || rows > kKartMaxRows ||
        !Memory::TryRead32(page + 36, pageControls) || !pageControls ||
        !Memory::TryRead32(pageControls + (mode == 2 ? 8 : 4), grid) || !grid ||
        !Memory::TryRead32(grid + 104, rowList) || !rowList ||
        !Memory::TryRead32(page + 2172 + 376, driverTable) || !driverTable ||
        !Memory::TryRead32(page + 2172 + 380, vehicleTable) || !vehicleTable ||
        !Memory::TryRead32(kSectionManager, manager) || !manager ||
        !Memory::TryRead32(manager + 152, parameters) || !parameters ||
        !Memory::TryRead32(parameters + 300, character)) return false;
    kart = {};
    kart.rows = rows;
    kart.columns = mode == 2 ? 2 : 1;
    uint32_t currentId = UINT32_MAX;
    ReadFocusedButton(page, currentId);
    unsigned available = 0, initial = 0;
    for (unsigned row = 0; row < rows; ++row) {
        uint32_t group, buttons;
        if (!Memory::TryRead32(rowList + 4 * row, group) || !group ||
            !Memory::TryRead32(group + 104, buttons) || !buttons) return false;
        for (unsigned col = 0; col < kart.columns; ++col) {
            uint32_t button = 0, id = UINT32_MAX;
            const unsigned tile = row * kart.columns + col;
            if (!Memory::TryRead32(buttons + 4 * col, button)) return false;
            if (!button) continue;
            if (!Memory::TryRead32(button + kButtonIdOffset, id)) return false;
            if (id >= 36) continue;
            kart.tiles[tile].id = id;
            if (!PspPendingRace() &&
                !ReadKartStats(character, id, driverTable, vehicleTable, kart.tiles[tile])) return false;
            kartButtons[tile] = button;
            if (id == currentId || !available) initial = tile;
            available |= 1u << tile;
        }
    }
    if (!available) return false;
    focus.Reset(initial, available);
    Log("kart-roster", available);
    return true;
}

bool EnterLicence(uint32_t page)
{
    constexpr uint32_t kLicenceManager = 0x809bd748u;
    uint32_t manager, records, initial = 1;
    if (!Memory::TryRead32(kLicenceManager, manager) || !manager ||
        !Memory::TryRead32(manager + 20, records) || !records) return false;

    {
        constexpr unsigned slot = 0;
        const auto button = page + 1128;
        const auto record = records;
        uint32_t id, magic;
        if (!Memory::TryRead32(button + kButtonIdOffset, id) || id != slot + 1 ||
            !Memory::TryRead32(record + 8, magic)) return false;
        auto& card = extras.licence;
        card = {};
        card.occupied = magic == 0x524b5044u;
        if (card.occupied) {
            for (unsigned c = 0; c < card.name.size() - 1; ++c) {
                int charCode;
                if (!ReadHalfword(record + 28 + 2 * c, charCode) || !charCode) break;
                card.name[c] = charCode >= 32 && charCode <= 126 ? char(charCode) : '?';
            }
            if (std::string_view(card.name.data()) == "no name") card.name[0] = '\0';
            for (unsigned engine = 0; engine < card.completed.size(); ++engine) {
                for (unsigned cup = 0; cup < 8; ++cup) {
                    const auto status = record + 8 + engine * 768 + cup * 96 + 530;
                    int flags;
                    if (!ReadHalfword(status, flags)) return false;
                    if (flags & 0x8000) card.completed[engine] |= 1u << cup;
                }
            }
        }
    }
    uint32_t options;
    if (!Memory::TryRead32(page + 3512 + kButtonIdOffset, options) || options != 5) return false;
    ReadFocusedButton(page, initial);
    focus.Reset(initial == 5 ? 4 : 0, 0x11);
    return true;
}

bool EnterMii(uint32_t page, bool selectTab = false)
{
    uint32_t tab, offset, buttonArray;
    if (!Memory::TryRead32(page + 3484, tab) || tab > 1 ||
        !Memory::TryRead32(page + 3480, offset) || offset > 100 ||
        !Memory::TryRead32(page + 72, buttonArray) || !buttonArray) return false;
    unsigned count = 6;
    if (!tab) {
        uint32_t manager, word;
        if (!Memory::TryRead32(0x809bd710u, manager) || !manager ||
            !Memory::TryRead32(manager + 724, word)) return false;
        count = word >> 24;
    }
    count = count > offset ? std::min(10u, count - unsigned(offset)) : 0;
    for (unsigned index = 0; index < count; ++index) {
        uint32_t id;
        if (!Memory::TryRead32(buttonArray + index * 4, miiButtons[index]) ||
            !miiButtons[index] ||
            !Memory::TryRead32(miiButtons[index] + kButtonIdOffset, id) ||
            id != index) {
            Log("mii-button-mismatch", index);
            return false;
        }
    }
    extras.miiTab = tab;
    extras.miiCount = count;
    extras.miiPortraits = 0;
    uint32_t initial = 0;
    if (!selectTab) ReadFocusedButton(page, initial);
    if (selectTab || initial >= count) initial = 10 + tab;
    focus.Reset(initial, (3u << 10) | ((1u << count) - 1));
    return true;
}

bool CopyMiiPortrait(uint32_t object, uint16_t* pixels, unsigned index)
{
    uint32_t size, image;
    if (!Memory::TryRead32(object + 8, size) || !Memory::TryRead32(object + 12, image) ||
        !image) return false;
    const unsigned width = 1 + (size & 1023);
    const unsigned height = 1 + ((size >> 10) & 1023);
    const unsigned format = (size >> 20) & 15;
    if (width < 16 || height < 16 || width > 128 || height > 128 ||
        (format != 5 && format != 6)) return false;
    const unsigned bytes = format == 5 ? 32 : 64;
    const unsigned stride = (width + 3) / 4;
    const uint32_t address = 0x80000000u | ((image & 0xffffff) << 5);
    const auto* data = Memory::GetPointer(address, stride * ((height + 3) / 4) * bytes);
    if (!data) return false;

    bool hasColor = false;
    for (unsigned y = 0; y < 32; ++y) {
        for (unsigned x = 0; x < 32; ++x) {
            const unsigned sx = x * width / 32, sy = y * height / 32;
            const auto* block = data + ((sy / 4) * stride + sx / 4) * bytes;
            const unsigned position = 2 * ((sy & 3) * 4 + (sx & 3));
            uint16_t p;
            if (format == 6) {
                p = uint16_t(block[position] >> 4) << 12 |
                    uint16_t(block[position + 33] >> 4) << 8 |
                    uint16_t(block[position + 32] >> 4) << 4 |
                    (block[position + 1] >> 4);
            } else {
                const unsigned word = (block[position] << 8) | block[position + 1];
                p = word & 0x8000 ? 0xf000 | ((word & 30) << 7) | ((word >> 2) & 0xf0) | ((word >> 11) & 15)
                                  : (((word >> 12) * 15 + 3) / 7 << 12) |
                                    ((word & 15) << 8) | (word & 0xf0) | ((word >> 8) & 15);
            }
            hasColor |= (p & 0xf000) && (p & 0xfff);
            pixels[(96 + y) * kCupUiWidth + 144 + 32*index + x] = p;
        }
    }
    return hasColor;
}

void UpdateMiiPortraits(uint32_t page)
{
    if (!assets || !extras.miiCount) return;
    uint32_t group, textures;
    if (!Memory::TryRead32(page + 68, group) || !group ||
        !Memory::TryRead32(group + 8, textures) || !textures) return;
    auto* pixels = reinterpret_cast<uint16_t*>(assets + kCupUiTextureOffset);
    for (unsigned index = 0; index < extras.miiCount; ++index) {
        if (CopyMiiPortrait(textures + 36 * index, pixels, index))
            extras.miiPortraits |= 1u << index;
    }
    Log("mii-portraits", extras.miiPortraits);
}

bool Enter(uint32_t page, MenuScreen next, unsigned buttons, bool handoff)
{
    const bool supported = next == MenuScreen::Cup ? EnterCup(page) :
                           next == MenuScreen::Drift ? EnterDrift(page) :
                           next == MenuScreen::Class ? EnterClass(page) :
                           next == MenuScreen::Driver ? EnterDriver(page) :
                           next == MenuScreen::Kart ? EnterKart(page) :
                           next == MenuScreen::Licence ? EnterLicence(page) :
                           next == MenuScreen::Mii ? EnterMii(page) :
                           cupSelectionAvailable && ReadMenuButtons(page, 2) == 3;
    if (!supported) return false;
    if (!handoff && !LoadAssets(next)) {
        Log("asset-load-failed", kCupUiBytes);
        return false;
    }
    if (!handoff && next == MenuScreen::Mii) UpdateMiiPortraits(page);
    visualEntryAt = visualExit ? sceKernelGetSystemTimeLow() : 0;
    visualExit = false;
    screen = next;
    classSwitchAttempted = false;
    previousButtons = buttons;
    repeatAt = sceKernelGetSystemTimeLow() + 300000;
    activePage = page;
    Log("native-page", screen == MenuScreen::Cup ? kCupPage : screen == MenuScreen::Drift ? kDriftPage :
                       screen == MenuScreen::Class ? kClassPage :
                       screen == MenuScreen::Driver ? kDriverPage :
                       screen == MenuScreen::Kart ? kKartPage :
                       screen == MenuScreen::Licence ? kLicencePage :
                       screen == MenuScreen::Mii ? kMiiPage : kStartPage);
    Log("focus", focus.Focus());
    return true;
}

CupAction UpdateList(unsigned pressed, uint32_t now)
{
    if (pressed & PSP_CTRL_CIRCLE) return CupAction::Back;
    if (pressed & PSP_CTRL_CROSS) return CupAction::Confirm;
    if (screen == MenuScreen::Start) return CupAction::None;
    const auto current = focus.Focus();
    if (screen == MenuScreen::Mii) {
        if (current >= 10) {
            if (pressed & (PSP_CTRL_LEFT | PSP_CTRL_RIGHT)) focus.MoveTo(current ^ 1, now);
            if (pressed & PSP_CTRL_DOWN) focus.MoveTo(0, now);
        } else {
            if ((pressed & PSP_CTRL_LEFT) && current % 5) focus.MoveTo(current - 1, now);
            if ((pressed & PSP_CTRL_RIGHT) && current % 5 < 4) focus.MoveTo(current + 1, now);
            if (pressed & PSP_CTRL_UP)
                focus.MoveTo(current < 5 ? 10 + extras.miiTab : current - 5, now);
            if (pressed & PSP_CTRL_DOWN) focus.MoveTo(current + 5, now);
        }
    } else if (screen == MenuScreen::Licence) {
        if (pressed & (PSP_CTRL_UP | PSP_CTRL_RIGHT)) focus.MoveTo(4, now);
        if (pressed & (PSP_CTRL_DOWN | PSP_CTRL_LEFT)) focus.MoveTo(0, now);
    } else if (screen == MenuScreen::Kart) {
        if ((pressed & (PSP_CTRL_LEFT | PSP_CTRL_RIGHT)) && kart.columns == 2)
            focus.MoveTo(current ^ 1, now);
        const int step = (pressed & PSP_CTRL_DOWN ? 1 : 0) - (pressed & PSP_CTRL_UP ? 1 : 0);
        if (step) {
            for (int row = int(current / kart.columns) + step; row >= 0 && row < int(kart.rows); row += step) {
                const unsigned target = row * kart.columns + current % kart.columns;
                if (kart.tiles[target].id >= 36) continue;
                focus.MoveTo(target, now);
                break;
            }
        }
    } else if (screen == MenuScreen::Driver) {
        const unsigned columns = extras.driver.columns;
        if (columns == 2 && (pressed & (PSP_CTRL_LEFT | PSP_CTRL_RIGHT))) focus.MoveTo(current ^ 1, now);
        if (columns == 4 && (pressed & PSP_CTRL_LEFT) && current % columns) focus.MoveTo(current - 1, now);
        if (columns == 4 && (pressed & PSP_CTRL_RIGHT) && current % columns + 1 < columns) focus.MoveTo(current + 1, now);
        if ((pressed & PSP_CTRL_UP) && current >= columns) focus.MoveTo(current - columns, now);
        if (pressed & PSP_CTRL_DOWN) focus.MoveTo(current + columns, now);
    } else if (screen == MenuScreen::Class) {
        if ((pressed & (PSP_CTRL_UP | PSP_CTRL_LEFT)) && current) focus.MoveTo(current - 1, now);
        if (pressed & (PSP_CTRL_DOWN | PSP_CTRL_RIGHT)) focus.MoveTo(current + 1, now);
    } else if (pressed & (PSP_CTRL_UP | PSP_CTRL_LEFT)) {
        if (current == 1) focus.MoveTo(0, now);
        if (current == 0) focus.MoveTo(2, now);
    } else if (pressed & (PSP_CTRL_DOWN | PSP_CTRL_RIGHT)) {
        if (current == 0) focus.MoveTo(1, now);
        if (current == 2) focus.MoveTo(0, now);
    }
    return CupAction::None;
}
bool HandoffFocus(const PspRaceRequest& request, uint32_t now)
{
    unsigned target = 0;
    switch (screen) {
    case MenuScreen::Licence: break;
    case MenuScreen::Mii:
        if (request.guestMii < 0) return false;
        target = extras.miiTab == 1 ? unsigned(request.guestMii) : 11;
        break;
    case MenuScreen::Class: target = request.engine; break;
    case MenuScreen::Driver: {
        const auto& ids = extras.driver.ids;
        const auto driver = std::find(ids.begin(), ids.end(), request.driver);
        if (driver == ids.end()) return false;
        target = driver - ids.begin();
        break;
    }
    case MenuScreen::Kart:
        while (target < kart.tiles.size() && kart.tiles[target].id != request.vehicle) ++target;
        if (target == kart.tiles.size()) return false;
        break;
    case MenuScreen::Drift: target = request.drift; break;
    case MenuScreen::Cup: target = request.cup; break;
    case MenuScreen::Start: return true;
    default: return false;
    }
    focus.MoveTo(target, now);
    return focus.Focus() == target;
}

} // namespace

extern "C" void PspOriginalSectionUpdate(CpuContext* ctx)
{
    if (const auto* handoff = PspPendingRace(); handoff && PspTryEnterGrandPrixRace(*ctx, *handoff)) {
        Log("race-direct-queued", handoff->cup);
        PspFinishRaceHandoff();
        directRaceQueued = true;
        hideHandoffMenus = true;
        return;
    }
    MenuScreen next;
    const uint32_t page = FindPage(ctx->gpr[3], next);
    if (!page || page == fallbackPage) {
        activePage = 0;
        if (!page) fallbackPage = 0;
        CupOriginalSectionUpdate(ctx);
        return;
    }
    SceCtrlData data{};
    if (sceCtrlPeekBufferPositive(&data, 1) <= 0) return;
    const auto* handoff = PspPendingRace();
    if (page != activePage && !Enter(page, next, data.Buttons, handoff)) {
        if (handoff) {
            Log("race-handoff-page-unavailable", page);
            PspFinishRaceHandoff();
        }
        visualExit = false;
        fallbackPage = page;
        Log("fallback", page);
        CupOriginalSectionUpdate(ctx);
        return;
    }

    const uint32_t now = sceKernelGetSystemTimeLow();
    unsigned pressed = data.Buttons & ~previousButtons;
    previousButtons = data.Buttons;
    constexpr auto directions = PSP_CTRL_LEFT | PSP_CTRL_RIGHT | PSP_CTRL_UP | PSP_CTRL_DOWN;
    if (!(data.Buttons & directions) || (pressed & directions)) repeatAt = now + 300000;
    else if (int32_t(now - repeatAt) >= 0) {
        pressed |= data.Buttons & directions;
        repeatAt = now + 105000;
    }
    if (screen == MenuScreen::Class && (classOptions & kClassSwitchAvailable) &&
        (handoff ? bool(classOptions & 3) != handoff->mixedVehicles && !classSwitchAttempted :
                   bool(pressed & PSP_CTRL_START))) {
        classSwitchAttempted = true;
        CpuContext call = *ctx;
        CpuContextScope scope(&call);
        call.gpr[3] = page;
        call.gpr[4] = 0;
        InvokeDirectCpu<0x8083fbc8u>(&call);
        classOptions = kClassSwitchAvailable;
        const unsigned count = focus.Unlocked() & 8 ? 4 : 3;
        ReadMenuButtons(page, count, true);
        return;
    }
    if (handoff) {
        if (!HandoffFocus(*handoff, now)) {
            Log("race-handoff-selection-unavailable", unsigned(screen));
            PspFinishRaceHandoff();
            hideHandoffMenus = false;
            return;
        }
        pressed = PSP_CTRL_CROSS;
    }
    const auto oldFocus = focus.Focus();
    const auto action = screen != MenuScreen::Cup ? UpdateList(pressed, now) : focus.Update({
        bool(pressed & PSP_CTRL_LEFT), bool(pressed & PSP_CTRL_RIGHT),
        bool(pressed & PSP_CTRL_UP), bool(pressed & PSP_CTRL_DOWN),
        bool(pressed & PSP_CTRL_CROSS), bool(pressed & PSP_CTRL_CIRCLE)
    }, now);
    if (focus.Focus() != oldFocus) Log("focus", focus.Focus());
    if (action == CupAction::None) return;

    CpuContext call = *ctx;
    CpuContextScope scope(&call);
    Log(action == CupAction::Confirm ? "confirm" : "back", focus.Focus());
    if (screen == MenuScreen::Mii) {
        call.gpr[3] = page;
        call.gpr[5] = 0;
        if (action == CupAction::Back) {
            call.gpr[4] = 0;
            InvokeDirectCpu<0x80848b60u>(&call);
        } else if (focus.Focus() >= 10) {
            call.gpr[4] = 0;
            call.gpr[6] = focus.Focus() - 10;
            InvokeDirectCpu<0x80848e44u>(&call);
            if (EnterMii(page, true) && !handoff) UpdateMiiPortraits(page);
            return;
        } else {
            call.gpr[4] = miiButtons[focus.Focus()];
            InvokeDirectCpu<0x808487ecu>(&call);
        }
    } else if (screen == MenuScreen::Licence) {
        call.gpr[3] = page;
        call.gpr[5] = 0;
        if (action == CupAction::Back) {
            call.gpr[4] = 0;
            InvokeDirectCpu<0x805ebcd0u>(&call);
        } else if (focus.Focus() == 4) {
            call.gpr[4] = page + 3512;
            InvokeDirectCpu<0x805ebb44u>(&call);
        } else {
            call.gpr[4] = page + 1128;
            InvokeDirectCpu<0x805eb7a0u>(&call);
        }
    } else if (screen == MenuScreen::Start) {
        call.gpr[3] = page;
        call.gpr[4] = action == CupAction::Confirm ? pageButtons[0] : 0;
        if (action == CupAction::Confirm) {
            if (handoff) {
                PspTraceMenuRaceSetup();
                Log("race-handoff-complete", handoff->cup);
                PspFinishRaceHandoff();
            }
            InvokeDirectCpu<0x80842948u>(&call);
        }
        else InvokeDirectCpu<0x808429acu>(&call);
        cupSelectionAvailable = false;
    } else if (screen == MenuScreen::Kart) {
        call.gpr[3] = page;
        call.gpr[4] = action == CupAction::Confirm ? kartButtons[focus.Focus()] : 0;
        call.gpr[5] = 0;
        call.fpr[1].d = 0.0;
        if (action == CupAction::Confirm) {
            Log("kart-game-id", kart.tiles[focus.Focus()].id);
            InvokeDirectCpu<0x80846c1cu>(&call);
        } else {
            InvokeDirectCpu<0x80846fc0u>(&call);
        }
    } else if (screen == MenuScreen::Driver) {
        call.gpr[3] = action == CupAction::Confirm ? page + 1732 : page;
        call.gpr[4] = action == CupAction::Confirm ? driverButtons[extras.driver.ids[focus.Focus()]] : 0;
        call.gpr[5] = 0;
        call.fpr[1].d = 0.0;
        if (action == CupAction::Confirm) InvokeDirectCpu<0x807e35fcu>(&call);
        else InvokeDirectCpu<0x8083e928u>(&call);
    } else if (screen != MenuScreen::Cup) {
        call.gpr[3] = page;
        call.gpr[4] = action == CupAction::Confirm ? pageButtons[focus.Focus()] : 0;
        if (screen == MenuScreen::Drift && action == CupAction::Confirm) {
            uint32_t id;
            if (Memory::TryRead32(call.gpr[4] + kButtonIdOffset, id)) Log("drift-game-id", id);
        }
        call.gpr[5] = 0;
        call.fpr[1].d = 0.0;
        if (screen == MenuScreen::Class) {
            if (action == CupAction::Confirm) InvokeDirectCpu<0x8083f988u>(&call);
            else InvokeDirectCpu<0x8083fbb8u>(&call);
        } else if (action == CupAction::Confirm) {
            if (focus.Focus() < 2) lastDrift = focus.Focus();
            InvokeDirectCpu<0x8084e388u>(&call);
        } else {
            InvokeDirectCpu<0x8084e6f8u>(&call);
        }
    } else if (action == CupAction::Confirm) {
        call.gpr[3] = page + kCupControlOffset;
        call.gpr[4] = call.gpr[3] + kFirstButtonOffset + focus.Focus() * kButtonStride;
        call.gpr[5] = 0;
        InvokeDirectCpu<0x807e5d68u>(&call);
        cupSelectionAvailable = true;
    } else {
        call.gpr[3] = page;
        call.gpr[4] = 0;
        InvokeDirectCpu<0x80841b54u>(&call);
    }
    visualExit = screen != MenuScreen::Licence && screen != MenuScreen::Mii;
    visualExitAt = now;
    fallbackPage = page;
    activePage = 0;
}

extern "C" void PspOriginalGameSceneDraw(CpuContext* ctx)
{
    MenuScreen current;
    const auto section = CurrentSection();
#if MKW_PSP_ORIGINAL_RACE_TRACE
    if (RaceTrace(ctx, section)) return;
#endif
    const auto now = sceKernelGetSystemTimeLow();
    if (PspPendingRace()) hideHandoffMenus = true;
    if (hideHandoffMenus) {
        uint32_t sectionId = 0;
        if (!PspPendingRace() && section && Memory::TryRead32(section, sectionId) &&
            (directRaceQueued ? sectionId == kDirectRaceSection : sectionId != kGrandPrix)) {
            hideHandoffMenus = false;
            directRaceQueued = false;
        } else if (LoadAssets(MenuScreen::Start) &&
                   SubmitNativeMenu(std::span(assets, kCupUiBytes), MenuScreen::Loading, focus,
                                    engineClass, 0, extras, now, 0)) {
            return;
        }
    }
    if (activePage && assets && FindPage(section, current) == activePage) {
        const auto elapsed = now - visualEntryAt;
        const unsigned shade = visualEntryAt && elapsed < kTransitionFadeUs ?
                               kTransitionShade * (kTransitionFadeUs - elapsed) / kTransitionFadeUs : 0;
        if (SubmitNativeMenu(std::span(assets, kCupUiBytes), screen, focus, engineClass,
                             classOptions, extras, now, shade)) return;
    } else if (visualExit && assets) {
        const auto elapsed = now - visualExitAt;
        const auto next = FindPage(section, current, false);
        if (next && current != MenuScreen::Licence && elapsed < kTransitionHoldUs) {
            const unsigned shade = kTransitionShade * std::min(elapsed, kTransitionFadeUs) /
                                   kTransitionFadeUs;
            if (SubmitNativeMenu(std::span(assets, kCupUiBytes), screen, focus, engineClass,
                                 classOptions, extras, now, shade)) return;
        }
        visualExit = false;
    }
    CupOriginalSceneDraw(ctx);
}
