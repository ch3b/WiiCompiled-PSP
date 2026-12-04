#if MKW_PSP_NATIVE_DRIVE
#include "menu-model/menu-driver-preview.h"
#include "menu-model/menu-vehicle-preview.h"
#include "menu-trophy/trophy-preview.h"
#endif
#include "psp_native_cup_page.h"
#include "psp_native_ui_font.h"

#include <pspgu.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string_view>

namespace PspNativeMenu {
namespace {

constexpr unsigned kLabelOffset = 112;
constexpr unsigned kGuestCount = 6;
constexpr uint32_t kWhite = 0xffffffff, kBlack = 0xff131313, kDisabled = 0x6bffffff;
struct LicenceSlotLayout {
    float x, y, scaleX, scaleY, parentX, parentY, frameX, frameY;
};
struct LicencePaneLayout {
    float x, y, width, height;
};
struct LicenceLayout {
    float canvasWidth, canvasHeight, imageWidth, frameWidth, frameHeight, active, inactive;
    std::array<LicenceSlotLayout, 4> slots;
    LicencePaneLayout newLabel, player, classLabel, options;
    LicencePaneLayout optionIcon, optionCapsule, optionLabel;
    std::array<float, 3> newAdvance;
    std::array<std::array<float, 2>, 3> fixedLabelSizes;
    std::array<float, 2> optionShadowSize;
    float optionShadowY;
    float titleX, titleY;
    std::array<LicencePaneLayout, 4> classRows;
    std::array<std::array<float, 2>, 8> cupIcons;
    LicencePaneLayout back;
    std::array<float, 2> backArrowSize;
    LicencePaneLayout portrait;
    std::array<float, 2> reservedBackGlyph;
    float playerPaneWidth;
};
static_assert(sizeof(LicenceLayout) + 8 <= kLicenceViewHeader);
struct LicenceMedalLayout {
    float width, height;
    std::array<float, 8> columns;
    std::array<float, 4> rows;
};
static_assert(sizeof(LicenceMedalLayout) + 8 == kLicenceMedalBytes);
struct DriverLayout {
    struct State {
        LicencePaneLayout frame, portrait;
    };
    std::array<std::array<State, 2>, 3> buttons;
    std::array<std::array<std::array<float, 2>, 24>, 3> centers;
    std::array<float, 2> name;
};
static_assert(sizeof(DriverLayout) + 8 <= kDriverViewHeader);

struct ModePane {
    float x, y, width, height, u0, v0, u1, v1;
    std::array<uint8_t, 4> opacity;
};
constexpr unsigned kModePaneOffset = 64;
static_assert(kModePaneOffset + 16 * sizeof(ModePane) == kModeStateHeader);
const uint8_t* ModeState(std::span<const uint8_t> view, unsigned focus)
{
    return view.data() + kModeViewHeader + kLicenceTextureBytes + focus * kModeStateBytes;
}
uint32_t ModeWord(const uint8_t* position)
{
    uint32_t value;
    std::memcpy(&value, position, sizeof(value));
    return value;
}

struct Quad {
    float x, y, w, h, u, v, uw, vh;
    uint32_t color;
};
struct Vertex {
    float u, v;
    uint32_t color;
    float x, y, z;
};

class Batch {
public:
    void Sprite(float x, float y, float w, float h, float u, float v, float uw, float vh,
                uint32_t color = kWhite)
    {
        if (size_ < items_.size()) items_[size_++] = {x, y, w, h, u, v, uw, vh, color};
    }

    bool Draw(const void* texels, unsigned width = kCupUiWidth, unsigned height = kCupUiHeight,
              bool linear = false, unsigned textureFormat = GU_PSM_4444, unsigned textureEffect = GU_TFX_MODULATE)
    {
        if (!size_) return true;
        auto* start = static_cast<Vertex*>(sceGuGetMemory(size_ * 2 * sizeof(Vertex)));
        if (!start) return false;
        auto* vertex = start;
        for (size_t i = 0; i < size_; ++i) {
            const auto& s = items_[i];
            *vertex++ = {s.u, s.v, s.color, s.x, s.y, 0};
            *vertex++ = {s.u + s.uw, s.v + s.vh, s.color, s.x + s.w, s.y + s.h, 0};
        }
        if (texels) {
            sceGuEnable(GU_TEXTURE_2D);
            sceGuTexMode(textureFormat, 0, 0, GU_FALSE);
            sceGuTexImage(0, width, height, width, texels);
            sceGuTexWrap(GU_CLAMP, GU_CLAMP);
            const auto filter = width == kCupUiWidth && !linear ? GU_NEAREST : GU_LINEAR;
            sceGuTexFilter(filter, filter);
            sceGuTexFunc(textureEffect, GU_TCC_RGBA);
            sceGuTexFlush();
        } else {
            sceGuDisable(GU_TEXTURE_2D);
        }
        sceGuDrawArray(GU_SPRITES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF |
                                  GU_TRANSFORM_2D, size_ * 2, nullptr, start);
        size_ = 0;
        return true;
    }

private:
    std::array<Quad, 320> items_;
    size_t size_ = 0;
};

std::string_view Label(std::span<const uint8_t> ui, unsigned index)
{
    const auto* start = reinterpret_cast<const char*>(ui.data() + kLabelOffset + index * kCupLabelStride);
    const auto* end = static_cast<const char*>(std::memchr(start, 0, kCupLabelStride));
    return {start, end ? size_t(end - start) : kCupLabelStride};
}

unsigned Glyph(unsigned char ch)
{
    return ch >= 32 && ch <= 126 ? ch - 32 : 31;
}

float TextWidth(std::span<const uint8_t> ui, std::string_view text, float scale)
{
    float width = 0;
    for (unsigned char ch : text) width += ui[16 + Glyph(ch)] * scale;
    return width;
}

void Text(Batch& batch, std::span<const uint8_t> ui, std::string_view text,
          float x, float y, float scale, uint32_t color, bool centered = false)
{
    if (centered) x -= TextWidth(ui, text, scale) * .5f;
    for (unsigned char ch : text) {
        const unsigned i = Glyph(ch);
        if (i) batch.Sprite(x, y, 16 * scale, 16 * scale, (i % 32) * 16, (i / 32) * 16,
                            16, 16, color);
        x += ui[16 + i] * scale;
    }
}

void DrawChrome(Batch& batch, std::span<const uint8_t> ui, unsigned titleIndex,
                bool licence = false, bool authoredText = false, bool authoredRails = false)
{
    if (!authoredRails) {
        batch.Sprite(0, 0, 128, 38, 0, 48, 8, 40);
        batch.Sprite(128, 0, 116, 38, 8, 48, 116, 40);
        batch.Sprite(244, 0, 236, 38, 124, 48, 8, 40);
        batch.Sprite(365, 0, 115, 24, 264, 48, 128, 30);
        if (!licence) batch.Sprite(132, 233, 348, 17, 152, 91, 96, 1);
        batch.Sprite(0, 227, 109, 45, 132, 88, 8, -40);
        batch.Sprite(109, 227, 83, 45, 140, 88, 116, -40);
        batch.Sprite(192, 227, 288, 45, 256, 88, 8, -40);
        batch.Sprite(379, 248, 101, 24, 392, 48, -128, 30);
    }
    if (!authoredRails) batch.Sprite(25, 234, 105, 24, 0, 91, 104, 25);
    const auto title = Label(ui, titleIndex);
    if (licence && !authoredText) {
        // The text pane in obi_top_text.brlyt maps opaque glyphs to RGB 123.
        Text(batch, ui, title, 25, 12, 1.05f, 0xff7b7b7b);
    } else if (!authoredText) {
        Text(batch, ui, title, 24, 13, 1.05f, kBlack);
        Text(batch, ui, title, 26, 13, 1.05f, kBlack);
        Text(batch, ui, title, 25, 14, 1.05f, kBlack);
        Text(batch, ui, title, 25, 12, 1.05f, kWhite);
    }
    if (!authoredRails) batch.Sprite(43, 239, 16, 14, 112, 91, 32, 32);
    if (!authoredText) Text(batch, ui, Label(ui, 1), 65, 237, 1.0f, kBlack);
}

void DrawSelectionBorder(Batch& batch, float left, float top, float width, float height,
                         uint32_t color = kWhite)
{
    batch.Sprite(left, top, width, 3, 400, 48, 48, 1, color);
    batch.Sprite(left, top + height - 3, width, 3, 400, 71, 48, 1, color);
    batch.Sprite(left, top + 3, 3, height - 6, 400, 49, 1, 22, color);
    batch.Sprite(left + width - 3, top + 3, 3, height - 6, 447, 49, 1, 22, color);
}

void DrawFocusGlint(Batch& batch, float left, float top, float width, uint32_t now)
{
    constexpr uint32_t period = 2600000, sweep = 900000;
    const uint32_t phase = now % period;
    if (phase >= sweep) return;
    const float t = float(phase) / sweep;
    const float span = width * 0.38f;
    const float x = left + (width - span) * t;
    const auto opacity = static_cast<uint32_t>(175 * (1.0f - (2 * t - 1) * (2 * t - 1)));
    batch.Sprite(x, top, span, 8, 0, 120, 96, 8, 0xffffffu | opacity << 24);
}

void DrawClass(Batch& batch, std::span<const uint8_t> ui, const CupPage& page,
               unsigned options, uint32_t now)
{
    const bool mirror = page.Unlocked() & 8;
    for (unsigned option = 0; option < (mirror ? 4u : 3u); ++option) {
        const float highlight = page.Highlight(option, now);
        const float halfWidth = 179 + 20 * highlight;
        const float left = 240 - halfWidth;
        const float top = 49 + option * (mirror ? 44 : 55);
        const float height = (mirror ? 35 : 40) + 3 * highlight;
        DrawSelectionBorder(batch, left, top, 2 * halfWidth, height);
        if (option == page.Focus()) DrawFocusGlint(batch, left, top, 2 * halfWidth, now);
        batch.Sprite(left + 23, top + 5, 30, 29, 144 + option * 28, 96, 28, 28);
        const unsigned label = 50 + 3 * option;
        Text(batch, ui, Label(ui, label), 352 + 8 * highlight, top + 2, 1.25f, kWhite, true);
        const unsigned subtitle = options & (1u << option) ? 57 : label + 1;
        Text(batch, ui, Label(ui, subtitle), 352 + 8 * highlight, top + 20, 0.82f, kWhite, true);
    }
    const unsigned selected = page.Focus();
    const unsigned description = options & (1u << selected) ? 62 + selected : 52 + 3 * selected;
    Text(batch, ui, Label(ui, description), 305, 234, 0.88f, kWhite, true);
    if (options & kClassSwitchAvailable) Text(batch, ui, "START  Switch", 382, 24, 0.82f, kWhite, true);
}

void DrawDriver(Batch& batch, std::span<const uint8_t> ui, const CupPage& page,
                const DriverView& driver, uint32_t now)
{
    const bool narrow = driver.columns > 2;
    const unsigned count = driver.columns * 6;
    for (unsigned tile = 0; tile < count; ++tile) {
        const unsigned id = driver.ids[tile];
        const float highlight = page.Highlight(tile, now);
        const float center = (narrow ? 169 : 235) + (tile % driver.columns) * (narrow ? 80 : 149);
        const float top = 38 + (tile / driver.columns) * 32.4f;
        const float halfWidth = (narrow ? 36.0f : 57.5f) + 4 * highlight;
        const float left = center - halfWidth;
        const float height = 26 + 4 * highlight;
        const auto color = page.Unlocked() & (1u << tile) ? kWhite : kDisabled;
        DrawSelectionBorder(batch, left, top, 2 * halfWidth, height, color);
        if (tile == page.Focus()) {
            batch.Sprite(left + 3, top + 3, 2 * halfWidth - 6, height - 6,
                         400, 48, 48, 24, 0x735d9c9c);
            DrawFocusGlint(batch, left, top, 2 * halfWidth, now);
        }
        const float size = 26 + 3 * highlight;
        if (id < kAllDrivers.size()) {
            batch.Sprite(center - size * 0.5f, top + (height - size) * 0.5f, size, size,
                         144 + id % 12 * 30, 96 + id / 12 * 16, 24, 16, color);
        } else {
            Text(batch, ui, "?", center, top + 4, 1.0f, kWhite, true);
        }
    }
    batch.Sprite(18, 197, 145, 19, 152, 91, 96, 1, 0xffa6a8aa);
    Text(batch, ui, Label(ui, 2 + driver.ids[page.Focus()]), 90, 198, 1.02f, kWhite, true);
}

struct KartFrame {
    float left, top;
    uint16_t u, v, width, height;
};
static_assert(sizeof(KartFrame) == 16);

const uint8_t* KartFrameLayout(std::span<const uint8_t> view, unsigned columns, unsigned rows)
{
    if (view.empty() || columns < 1 || columns > 2 || rows < 3 || rows > 6) return nullptr;
    const auto* layout = view.data() + 8;
    for (unsigned row = 3; row <= rows; ++row) {
        for (unsigned col = 1; col <= 2; ++col) {
            if (rows == row && columns == col) return layout;
            layout += 4 + 8 * row * col + 2 * sizeof(KartFrame);
        }
    }
    return nullptr;
}

KartFrame ReadKartFrame(const uint8_t* layout, unsigned count, bool selected)
{
    KartFrame frame;
    std::memcpy(&frame, layout + 4 + 8 * count + sizeof(KartFrame) * selected, sizeof(frame));
    return frame;
}

void KartFrameCenter(const uint8_t* layout, unsigned index, float& x, float& y)
{
    std::memcpy(&x, layout + 4 + 8 * index, sizeof(x));
    std::memcpy(&y, layout + 8 + 8 * index, sizeof(y));
}

constexpr unsigned kKartNameOffset = 768;
struct KartNameplate {
    float x, y, width, height;
    uint16_t textureWidth, textureHeight;
};
static_assert(sizeof(KartNameplate) == 20);

bool HasKartPortraitPanes(std::span<const uint8_t> view)
{
    return (view.size() == kKartPortraitFrameBytes && !std::memcmp(view.data(), "WCKRTF05", 8)) ||
           (view.size() == kKartModelFrameBytes && !std::memcmp(view.data(), "WCKRTF06", 8));
}

bool HasKartChrome(std::span<const uint8_t> view)
{
    return HasKartPortraitPanes(view) ||
           (view.size() == kKartChromeFrameBytes && !std::memcmp(view.data(), "WCKRTF04", 8));
}

std::array<float, 2> KartPortraitSize(std::span<const uint8_t> view, unsigned columns, unsigned rows)
{
    constexpr unsigned kPortraitSizesOffset = 736;
    std::array<uint16_t, 2> size;
    const unsigned index = 2 * (rows - 3) + columns - 1;
    std::memcpy(size.data(), view.data() + kPortraitSizesOffset + index * sizeof(size), sizeof(size));
    return {size[0] / 256.0f, size[1] / 256.0f};
}

bool HasKartStatPanel(std::span<const uint8_t> view)
{
    return HasKartChrome(view) ||
           (view.size() == kKartNamedFrameBytes && !std::memcmp(view.data(), "WCKRTF03", 8));
}

bool HasKartNameplates(std::span<const uint8_t> view)
{
    return HasKartStatPanel(view) ||
           (view.size() == kKartNamedFrameBytes && !std::memcmp(view.data(), "WCKRTF02", 8));
}

constexpr unsigned kKartNameTextOffset = kKartNameOffset + sizeof(KartNameplate) + 4;

KartNameplate ReadKartNameplate(std::span<const uint8_t> view, unsigned offset)
{
    KartNameplate plate;
    std::memcpy(&plate, view.data() + offset, sizeof(plate));
    return plate;
}

std::array<uint16_t, 2> KartNameCoords(std::span<const uint8_t> view, unsigned offset, unsigned id)
{
    std::array<uint16_t, 2> coords;
    std::memcpy(coords.data(), view.data() + offset + sizeof(KartNameplate)
                + id * sizeof(coords), sizeof(coords));
    return coords;
}

void DrawKartNameplate(Batch& batch, std::span<const uint8_t> view, unsigned offset, unsigned id)
{
    const auto plate = ReadKartNameplate(view, offset);
    const auto [u, v] = KartNameCoords(view, offset, id);
    batch.Sprite(plate.x, plate.y, plate.width, plate.height, u, v,
                 plate.textureWidth, plate.textureHeight);
}

constexpr unsigned kKartStatGraphOffset = kKartNameTextOffset + sizeof(KartNameplate) + 36 * 4;
constexpr unsigned kKartStatPanelOffset = kKartStatGraphOffset + sizeof(KartNameplate) + 4;
constexpr unsigned kKartStatSpacingOffset = kKartStatPanelOffset + sizeof(KartNameplate) + 4;
static_assert(kKartStatSpacingOffset + sizeof(float) <= kKartFrameHeader);

float KartStatRowSpacing(std::span<const uint8_t> view)
{
    float spacing;
    std::memcpy(&spacing, view.data() + kKartStatSpacingOffset, sizeof(spacing));
    return spacing;
}

void DrawKartStats(Batch& batch, std::span<const uint8_t> view, const KartTile& tile)
{
    DrawKartNameplate(batch, view, kKartStatPanelOffset, 0);
    const auto graph = ReadKartNameplate(view, kKartStatGraphOffset);
    const auto [u, v] = KartNameCoords(view, kKartStatGraphOffset, 0);
    const float spacing = KartStatRowSpacing(view);
    for (unsigned i = 0; i < tile.bars.size(); ++i) {
        const auto scale = tile.bars[i];
        if (scale > 0)
            batch.Sprite(graph.x, graph.y + i * spacing, graph.width * scale, graph.height,
                         u, v, graph.textureWidth, graph.textureHeight);
    }
}

float KartCardScale(const uint8_t* layout, const CupPage& page, unsigned index, uint32_t now)
{
    const bool focused = index == page.Focus();
    if (page.PreviousFocus() == page.Focus() || (!focused && index != page.PreviousFocus()))
        return focused ? 1.0f : 0.9f;
    const float lastFrame = (focused ? layout[2] : layout[3]) - 1;
    const float t = std::min(page.FocusAge(now) * (60.0f / 1000000.0f) / lastFrame, 1.0f);
    // The supplied RLPA Hermite tracks start at 0.9 and 1.0.
    return focused ? 0.9f + 0.1f * (t + t*t*(1 - t)) : 1.0f - 0.1f * (t*t*(2 - t));
}

bool DrawKartFrames(Batch& batch, const CupPage& page, const MenuExtras& extras, uint32_t now)
{
    const auto& kart = extras.kart;
    const auto* layout = KartFrameLayout(extras.kartFrames, kart.columns, kart.rows);
    if (!layout) return true;
    const unsigned count = kart.rows * kart.columns;
    for (unsigned index = 0; index < count; ++index) {
        float x, y;
        KartFrameCenter(layout, index, x, y);
        const bool focused = index == page.Focus();
        const auto frame = ReadKartFrame(layout, count, focused);
        const float zoom = KartCardScale(layout, page, index, now) / (focused ? 1.0f : 0.9f);
        const auto color = page.Unlocked() & (1u << index) ? kWhite : kDisabled;
        batch.Sprite(x + frame.left * zoom, y + frame.top * zoom,
                     frame.width * zoom, frame.height * zoom,
                     frame.u, frame.v, frame.width, frame.height, color);
    }
    if (!batch.Draw(extras.kartFrames.data() + kKartFrameHeader, kKartFrameSize, kKartFrameSize))
        return false;
    const unsigned id = kart.tiles[page.Focus()].id;
    if (HasKartNameplates(extras.kartFrames) && id < 36) {
        DrawKartNameplate(batch, extras.kartFrames, kKartNameOffset, 0);
        DrawKartNameplate(batch, extras.kartFrames, kKartNameTextOffset, id);
    }
    if (HasKartStatPanel(extras.kartFrames))
        DrawKartStats(batch, extras.kartFrames, kart.tiles[page.Focus()]);
    if (!HasKartNameplates(extras.kartFrames)) return true;
    return batch.Draw(extras.kartFrames.data() + kKartFrameBytes, kKartFrameSize, kKartNameAtlasHeight);
}

bool DrawKartPortraits(Batch& batch, const CupPage& page, const MenuExtras& extras, uint32_t now)
{
    const auto& view = extras.kartFrames;
    if (!HasKartPortraitPanes(view)) return true;
    const auto& kart = extras.kart;
    const auto* layout = KartFrameLayout(view, kart.columns, kart.rows);
    if (!layout) return true;
    const auto [width, height] = KartPortraitSize(view, kart.columns, kart.rows);
    constexpr unsigned tileWidth = 96, tileHeight = 50, columns = 5;
    const unsigned count = kart.rows * kart.columns;
    const auto draw = [&](bool models) {
        for (unsigned index = 0; index < count; ++index) {
            const unsigned id = kart.tiles[index].id;
            if (id >= 36 || models != bool(extras.vehicleCardMask & (1u << index))) continue;
            float x, y;
            KartFrameCenter(layout, index, x, y);
            const float scale = KartCardScale(layout, page, index, now);
            float u = 1 + (tileWidth + 2) * (id % columns);
            float v = 1 + (tileHeight + 2) * (id / columns);
            float tw = tileWidth, th = tileHeight;
#if MKW_PSP_NATIVE_DRIVE
            if (models) {
                using Preview = PspMenuPreview::VehiclePreview;
                constexpr unsigned perRow = Preview::CardAtlasWidth / Preview::CardWidth;
                tw = Preview::CardWidth;
                th = Preview::CardHeight;
                u = (index % perRow) * tw;
                v = (index / perRow) * th;
            }
#endif
            batch.Sprite(x - width * scale * .5f, y - height * scale * .5f, width * scale,
                         height * scale, u, v, tw, th,
                         page.Unlocked() & (1u << index) ? kWhite : kDisabled);
        }
    };
    draw(false);
    if (!batch.Draw(view.data() + kKartChromeFrameBytes, kKartFrameSize, kKartFrameSize, true))
        return false;
#if MKW_PSP_NATIVE_DRIVE
    draw(true);
    using Preview = PspMenuPreview::VehiclePreview;
    return batch.Draw(Preview::CardTexels(), Preview::CardAtlasWidth, Preview::CardAtlasHeight, true, GU_PSM_8888);
#else
    return true;
#endif
}

void DrawKart(Batch& batch, std::span<const uint8_t> ui, const CupPage& page,
              const MenuExtras& extras, uint32_t now)
{
    const auto& kart = extras.kart;
    const auto* layout = KartFrameLayout(extras.kartFrames, kart.columns, kart.rows);
    const auto& selected = kart.tiles[page.Focus()];
    if (!HasKartStatPanel(extras.kartFrames)) {
        for (unsigned stat = 0; stat < selected.bars.size(); ++stat) {
            const float y = 53 + 18 * stat;
            Text(batch, ui, Label(ui, 2 + stat), 12, y, 0.85f, kWhite);
            batch.Sprite(12, y + 11, 94, 6, 266, 80, 96, 8);
            const float filled = 94 * selected.bars[stat];
            if (filled > 0) batch.Sprite(13, y + 13, filled * 0.97f, 3, 368, 80, 8, 8, 0xff65d9ff);
        }
    }
    if (!HasKartNameplates(extras.kartFrames) || selected.id >= 36) {
        batch.Sprite(13, 195, 172, 24, 152, 91, 96, 1, 0xffaaaaaa);
        Text(batch, ui, Label(ui, 9 + selected.id), 99, 199, 0.95f, kWhite, true);
    }
    const unsigned visible = kart.rows;
    const float tileHeight = visible <= 3 ? 53 : 29;
    const float center = kart.columns == 1 ? 351 : 294;
    const float pitch = kart.columns == 1 ? 0 : 117;
    for (unsigned row = 0; row < visible; ++row) {
        for (unsigned col = 0; col < kart.columns; ++col) {
            const unsigned index = row * kart.columns + col;
            const unsigned id = kart.tiles[index].id;
            const float highlight = page.Highlight(index, now);
            const float half = (kart.columns == 1 ? 103 : 53) + 3 * highlight;
            float x = center + col * pitch;
            float top = 38 + row * (tileHeight + 3);
            if (layout) {
                KartFrameCenter(layout, index, x, top);
                top -= (visible <= 3 ? 53 : 29) * .5f;
            } else {
                const float left = x - half;
                DrawSelectionBorder(batch, left, top, 2 * half, tileHeight);
                if (index == page.Focus()) DrawFocusGlint(batch, left, top, 2 * half, now);
            }
            if (id >= 36) {
                Text(batch, ui, "?", x, top + 5, 1.2f, kWhite, true);
                continue;
            }

            if (HasKartPortraitPanes(extras.kartFrames)) continue;
            const float iconW = visible <= 3 ? 78 : 45;
            const float iconH = visible <= 3 ? 37 : 21;
            batch.Sprite(x - 0.5f * iconW, top + 1, iconW, iconH,
                         144 + id % 18 * 20, 96 + id / 18 * 16, 20, 16);
            if (!HasKartChrome(extras.kartFrames))
                Text(batch, ui, Label(ui, 9 + id), x, top + iconH, 0.73f, kWhite, true);
        }
    }
}

void DrawLicence(Batch& batch, std::span<const uint8_t> ui, const CupPage& page,
                 const MenuExtras& extras, uint32_t now)
{
    {
        const auto& card = extras.licence;
        constexpr unsigned slot = 0;
        const float glow = page.Highlight(slot, now);
        const float left = 40 - 3 * glow;
        const float top = 44 - 2 * glow;
        const float width = 190 + 6 * glow;
        const float height = 86 + 4 * glow;
        const uint32_t color = slot == page.Focus() ? kWhite : 0xffaab9c6;
        if (!card.occupied) {
            batch.Sprite(left + 5, top + 5, width - 10, height - 10, 511, 95, 1, 1, 0xff24211b);
            DrawSelectionBorder(batch, left, top, width, height);
            Text(batch, ui, Label(ui, 2), left + width / 2, top + 33, 1.35f, kWhite, true);
        } else {
            batch.Sprite(left, top, width, height, 266, 80, 184, 48, color);
            const auto name = card.name[0] ? std::string_view(card.name.data()) : "Player";
            Text(batch, ui, name, left + width * 0.66f, top + 5, 1.0f, kWhite, true);
            for (unsigned cup = 0; cup < 8; ++cup)
                batch.Sprite(left + width * (0.39f + 0.069f * cup), top + 35, 9, 9,
                             144 + 14 * cup, 98, 14, 14);
            constexpr std::string_view classes[] = {"50cc", "100cc", "150cc", "Mirror"};
            for (unsigned engine = 0; engine < 4; ++engine) {
                const float y = top + 41 + engine * 9.2f;
                Text(batch, ui, classes[engine], left + width * 0.20f, y, 0.60f, kWhite, true);
                for (unsigned cup = 0; cup < 8; ++cup) {
                    if (!(card.completed[engine] & (1u << cup))) continue;
                    batch.Sprite(left + width * (0.403f + 0.069f * cup), y + 4,
                                 5, 4, 511, 95, 1, 1, 0xff58c9ff);
                }
            }
        }
        if (slot == page.Focus()) DrawFocusGlint(batch, left + 6, top + 2, width - 12, now);
    }
    constexpr float optionScale = 36;
    batch.Sprite(424 - optionScale / 2, 30 - optionScale / 2, optionScale, optionScale,
                 452, 48, 44, 40, kDisabled);
    Text(batch, ui, Label(ui, 3), 385, 30, 0.84f, kDisabled, true);
}

std::array<float, 2> AddAuthoredBack(Batch& batch, const LicenceLayout& layout)
{
    const auto& plate = layout.back;
    const auto [arrowW, arrowH] = layout.backArrowSize;
    const auto [backW, backH] = layout.fixedLabelSizes[2];
    constexpr float buttonWidth = 16, buttonHeight = 14;
    constexpr float spacing = 2;
    const float centerY = plate.y + plate.height / 2;
    const float left = plate.x + (plate.width - arrowW - buttonWidth - backW - spacing * 2) / 2;
    const float buttonX = left + arrowW + spacing;
    batch.Sprite(plate.x, plate.y, plate.width, plate.height, 144, 224, plate.width, plate.height);
    batch.Sprite(left, centerY - arrowH / 2, arrowW, arrowH, 384, 224, arrowW, arrowH);
    batch.Sprite(buttonX + buttonWidth + spacing, centerY - backH / 2,
                 backW, backH, 256, 224, backW, backH);
    return {buttonX, centerY - buttonHeight / 2};
}

bool DrawDetailsBack(Batch& batch, std::span<const uint8_t> ui, std::span<const uint8_t> licence)
{
    if (licence.empty()) {
        batch.Sprite(25, 234, 105, 24, 0, 91, 104, 25);
        batch.Sprite(43, 239, 16, 14, 112, 91, 32, 32);
        Text(batch, ui, Label(ui, 1), 65, 237, 1.0f, kBlack);
        return batch.Draw(ui.data() + kCupUiTextureOffset);
    }
    LicenceLayout layout;
    std::memcpy(&layout, licence.data() + 8, sizeof(layout));
    const auto [x, y] = AddAuthoredBack(batch, layout);
    if (!batch.Draw(licence.data() + kLicenceViewHeader + kLicenceTextureBytes,
                    kLicenceViewWidth, kLicenceViewHeight, true)) return false;
    batch.Sprite(x, y, 16, 14, 112, 91, 32, 32);
    return batch.Draw(ui.data() + kCupUiTextureOffset);
}

bool DrawAuthoredDriver(Batch& batch, std::span<const uint8_t> ui, const CupPage& page,
                        const MenuExtras& extras)
{
    const auto* view = extras.driverView.data();
    const auto* background = view + kDriverViewHeader;
    const auto* art = background + kLicenceTextureBytes;
    DriverLayout layout;
    std::memcpy(&layout, view + 8, sizeof(layout));
    batch.Sprite(0, 0, 480, 272, 0, 0, kLicenceViewWidth, kLicenceViewHeight);
    if (!batch.Draw(background, kLicenceViewWidth, kLicenceViewHeight, true)) return false;

#if MKW_PSP_NATIVE_DRIVE
    if (extras.driverPreview && !extras.driverPreview->DrawCharacter(
            extras.driverTicks, extras.driverConfirmed, extras.drawBuffer)) return false;
#endif

    const unsigned columns = extras.driver.columns;
    if (columns < 2 || columns > 4) return false;
    const unsigned style = columns - 2;
    for (unsigned tile = 0; tile < columns * 6; ++tile) {
        const auto [x, y] = layout.centers[style][tile];
        const bool focused = tile == page.Focus();
        const auto& [frame, portrait] = layout.buttons[style][focused];
        const auto color = page.Unlocked() & (1u << tile) ? kWhite : kDisabled;
        batch.Sprite(x + frame.x, y + frame.y, frame.width, frame.height,
                     style * 160, 256 + 48 * focused, frame.width, frame.height, color);
        const auto id = std::min<unsigned>(extras.driver.ids[tile], kAllDrivers.size());
        batch.Sprite(x + portrait.x, y + portrait.y, portrait.width, portrait.height,
                     64 * (id % 8), 64 * (id / 8), 64, 64, color);
    }
    const unsigned id = extras.driver.ids[page.Focus()];
    if (id < kAllDrivers.size()) {
        const auto [x, y] = layout.name;
        batch.Sprite(x, y, 128, 20, 128 * (id % 4), 392 + 20 * (id / 4), 128, 20);
    }
    return batch.Draw(art, 512, 512, true) && DrawDetailsBack(batch, ui, extras.licenceView);
}

bool DrawAuthoredLicence(Batch& batch, std::span<const uint8_t> ui, const CupPage& page,
                         const MenuExtras& extras, uint32_t now)
{
    const auto* view = extras.licenceView.data();
    const auto* background = view + kLicenceViewHeader;
    const auto* art = background + kLicenceTextureBytes;
    const bool showMedals = LicenceHasMedalData(extras.licenceView.size());
    const auto coreBytes = extras.licenceView.size() - (showMedals ? kLicenceMedalBytes : 0);
    const auto* portraits = coreBytes == kLicencePortraitViewBytes ? view + kLicenceViewBytes : nullptr;
    LicenceMedalLayout medals;
    if (showMedals) std::memcpy(&medals, view + coreBytes + 8, sizeof(medals));
    std::array<int, 4> portraitIndex{-1, -1, -1, -1};
    if (portraits) {
        for (unsigned slot = 0; slot < portraitIndex.size(); ++slot) {
            const auto& id = extras.licences[slot].miiId;
            if (id == decltype(LicenceCard::miiId){}) continue;
            for (unsigned tile = 0; tile < portraitIndex.size(); ++tile) {
                if (!std::memcmp(portraits + 8 + tile * id.size(), id.data(), id.size())) {
                    portraitIndex[slot] = int(tile);
                    break;
                }
            }
        }
    }
    std::array<int, 4> guestIndex{-1, -1, -1, -1};
    const auto guestPortraits = extras.guestView.size() == 2 * kGuestViewBytes
        ? extras.guestView.last(kGuestViewBytes) : extras.guestView;
    if (guestPortraits.size() == kGuestViewBytes) {
        for (unsigned slot = 0; slot < guestIndex.size(); ++slot) {
            const auto& card = extras.licences[slot];
            if (!card.occupied || portraitIndex[slot] >= 0 || card.miiId == decltype(card.miiId){})
                continue;
            for (unsigned tile = 0; tile < kGuestCount; ++tile) {
                const auto* id = guestPortraits.data() + 8 + tile * card.miiId.size();
                if (!std::memcmp(id, card.miiId.data(), card.miiId.size())) {
                    guestIndex[slot] = int(tile);
                    break;
                }
            }
        }
    }
    LicenceLayout layout;
    std::memcpy(&layout, view + 8, sizeof(layout));
    const bool authoredRails = view[7] == '2';
    const bool authoredText = layout.fixedLabelSizes[0][0] > 0;
    batch.Sprite(0, 0, 480, 272, 0, 0, kLicenceViewWidth, kLicenceViewHeight);
    if (!batch.Draw(background, kLicenceViewWidth, kLicenceViewHeight, true)) return false;

    DrawChrome(batch, ui, 0, true, authoredText, authoredRails);
    if (!batch.Draw(ui.data() + kCupUiTextureOffset)) return false;

    const float anchorX = 480 / layout.canvasWidth;
    const float imageX = 480 / layout.imageWidth;
    const float imageY = 272 / layout.canvasHeight;
    const auto cardPosition = [&](unsigned slot) {
        const auto& control = layout.slots[slot];
        const float focus = page.Highlight(slot, now);
        const float scale = layout.inactive + (layout.active - layout.inactive) * focus;
        const float x = 240 + anchorX * control.x +
                        imageX * control.scaleX * (control.parentX + scale * control.frameX);
        const float y = 136 - imageY * (control.y + control.scaleY * (control.parentY + scale * control.frameY));
        return std::array{x, y, imageX * control.scaleX * scale, imageY * control.scaleY * scale};
    };
    for (unsigned slot = 0; slot < layout.slots.size(); ++slot) {
        const auto [x, y, sx, sy] = cardPosition(slot);
        const float w = layout.frameWidth * sx, h = layout.frameHeight * sy;
        batch.Sprite(x - w / 2, y - h / 2, w, h, 0, 0, layout.frameWidth, layout.frameHeight);
        const auto& card = extras.licences[slot];
        if (card.occupied) {
            if (!authoredRails) continue;
            const auto& portrait = layout.portrait;
            if (portraitIndex[slot] < 0 && guestIndex[slot] < 0)
                batch.Sprite(x + portrait.x * sx, y - portrait.y * sy, portrait.width * sx,
                             portrait.height * sy, 448, 128, 64, 64);
            for (unsigned engine = 0; engine < (card.mirror ? 4u : 3u); ++engine) {
                const auto& row = layout.classRows[engine];
                const float width = row.width * sx / imageX;
                const float height = row.height * sy / imageY;
                batch.Sprite(x + row.x * sx - width / 2, y - row.y * sy - height / 2, width, height,
                             0, 192 + engine * 16, row.width, row.height);
                if (!showMedals) continue;
                for (unsigned cup = 0; cup < medals.columns.size(); ++cup) {
                    const auto medal = card.medals[engine][cup];
                    if (medal == 0) continue;
                    batch.Sprite(x + medals.columns[cup] * sx, y - medals.rows[engine] * sy,
                                 medals.width * sx, medals.height * sy, 144 + 16 * (medal - 1), 192, 10, 10);
                }
            }
            for (unsigned cup = 0; cup < layout.cupIcons.size(); ++cup) {
                const auto [cx, cy] = layout.cupIcons[cup];
                const unsigned tile = card.cupUnlocks & (1u << cup) ? cup : 8;
                batch.Sprite(x + (cx - 7) * sx, y - (cy + 7) * sy, 14 * sx, 14 * sy,
                             16 * tile, 168, 14, 14);
            }
            continue;
        }
        const auto& text = layout.newLabel;
        const float fontWidth = text.width * sx, fontHeight = text.height * sy;
        float cursor = x + text.x * sx;
        for (const auto advance : layout.newAdvance) cursor -= advance * fontWidth / 2;
        for (unsigned i = 0; i < layout.newAdvance.size(); ++i) {
            batch.Sprite(cursor, y - text.y * sy - fontHeight / 2, fontWidth, fontHeight,
                         256 + 16 * i, 128, 16, 16);
            cursor += layout.newAdvance[i] * fontWidth;
        }
    }
    const float optionX = 240 + layout.options.x * anchorX;
    const float optionY = 136 - layout.options.y * imageY;
    const float optionScale = layout.options.width;
    const auto optionSprite = [&](const LicencePaneLayout& pane, unsigned atlasX) {
        const float sx = imageX * optionScale, sy = imageY * optionScale;
        batch.Sprite(optionX + (pane.x - pane.width / 2) * sx,
                     optionY - (pane.y + pane.height / 2) * sy,
                     pane.width * sx, pane.height * sy, atlasX, 0, 128, 128, kDisabled);
    };
    optionSprite(layout.optionIcon, 256);
    optionSprite(layout.optionCapsule, 384);
    float backButtonX = 0, backButtonY = 0;
    if (authoredText) {
        const auto [titleW, titleH] = layout.fixedLabelSizes[0];
        const auto [optionW, optionH] = layout.fixedLabelSizes[1];
        const auto [backW, backH] = layout.fixedLabelSizes[2];
        const float right = optionX + layout.optionLabel.x * optionScale * imageX;
        const float titleX = authoredRails ? 240 + layout.titleX * anchorX : 25;
        const float titleY = authoredRails ? 136 - layout.titleY * imageY - titleH / 2 : 12;
        batch.Sprite(titleX, titleY, titleW, titleH, 256, 160, titleW, titleH);
        const float scale = authoredRails ? optionScale : 1.0f;
        if (authoredRails) {
            const auto [width, height] = layout.optionShadowSize;
            const float top = optionY - layout.optionShadowY * scale * imageY - height * scale / 2;
            batch.Sprite(right - width * scale, top, width * scale, height * scale, 384, 192, width, height, kDisabled);
        }
        const float top = optionY - layout.optionLabel.y * optionScale * imageY - optionH * scale / 2;
        batch.Sprite(right - optionW * scale, top, optionW * scale, optionH * scale,
                     256, 192, optionW, optionH, kDisabled);
        if (authoredRails) {
            const auto button = AddAuthoredBack(batch, layout);
            backButtonX = button[0];
            backButtonY = button[1];
        } else {
            batch.Sprite(65, 237, backW, backH, 256, 224, backW, backH);
        }
    }
    if (!batch.Draw(art, kLicenceViewWidth, kLicenceViewHeight, true)) return false;
    if (portraits) {
        const auto& pane = layout.portrait;
        for (unsigned slot = 0; slot < layout.slots.size(); ++slot) {
            if (portraitIndex[slot] < 0 || !extras.licences[slot].occupied) continue;
            const auto [x, y, sx, sy] = cardPosition(slot);
            batch.Sprite(x + pane.x * sx, y - pane.y * sy, pane.width * sx, pane.height * sy,
                         0, portraitIndex[slot] * kLicencePortraitTile, kLicencePortraitExtent, kLicencePortraitExtent);
        }
        if (!batch.Draw(portraits + kLicencePortraitHeader, kLicencePortraitTile, 4 * kLicencePortraitTile,
                        true, GU_PSM_8888)) return false;
    }
    const auto& pane = layout.portrait;
    bool drawGuests = false;
    for (unsigned slot = 0; slot < guestIndex.size(); ++slot) {
        if (guestIndex[slot] < 0) continue;
        const auto [x, y, sx, sy] = cardPosition(slot);
        const auto tile = unsigned(guestIndex[slot]);
        batch.Sprite(x + pane.x * sx, y - pane.y * sy, pane.width * sx, pane.height * sy,
                     kLicencePortraitTile * (tile % 4), kLicencePortraitTile * (tile / 4),
                     kLicencePortraitExtent, kLicencePortraitExtent);
        drawGuests = true;
    }
    if (drawGuests && !batch.Draw(guestPortraits.data() + kGuestViewHeader,
                                  kGuestViewWidth, kGuestViewHeight, true, GU_PSM_8888)) return false;
    const auto* names = extras.licenceNames;
    if (names) {
        for (unsigned slot = 0; slot < names->names.size(); ++slot) {
            if (!extras.licences[slot].occupied) continue;
            const auto [left, width, advance] = names->names[slot];
            if (!width) continue;
            const auto [x, y, sx, sy] = cardPosition(slot);
            const auto& label = layout.player;
            // Text::GlobalHandler::Calc scales this line horizontally to the pane width.
            const float paneWidth = layout.playerPaneWidth > 0 ? layout.playerPaneWidth : 129;
            const float scale = sx * std::min(label.width / names->fontWidth,
                                              paneWidth / std::max(1u, advance));
            const float height = label.height * sy;
            batch.Sprite(x + label.x * sx + (left - advance / 2.0f) * scale,
                         y - label.y * sy - height / 2, width * scale, height,
                         0, slot * LicenceNameView::kBandHeight, width, names->fontHeight);
        }
        if (!batch.Draw(names->pixels.data(), LicenceNameView::kWidth,
                        LicenceNameView::kBandHeight * names->names.size(), true)) return false;
    }
    if (authoredRails)
        batch.Sprite(backButtonX, backButtonY, 16, 14, 112, 91, 32, 32);

    for (unsigned slot = 0; slot < layout.slots.size(); ++slot) {
        const auto [x, y, sx, sy] = cardPosition(slot);
        const auto& card = extras.licences[slot];
        if (!card.occupied) continue;
        const auto& label = layout.player;
        const std::string_view value = card.name[0] ? std::string_view(card.name.data()) : "Player";
        const float size = label.height * sy / 16;
        if (!names)
            Text(batch, ui, value, x + label.x * sx, y - label.y * sy - 8 * size, size, kWhite, true);
        if (authoredRails) continue;
        constexpr std::string_view classes[] = {"50cc", "100cc", "150cc", "Mirror"};
        for (unsigned engine = 0; engine < std::size(classes); ++engine) {
            const auto& text = layout.classLabel;
            const float size = text.height * sy / 16;
            Text(batch, ui, classes[engine], x + text.x * sx,
                 y - text.y * sy + engine * sy * 16.6667f - 8 * size, size, kWhite, true);
        }
    }
    if (!authoredText) {
        const auto label = Label(ui, 3);
        const float size = layout.optionLabel.height * optionScale * imageY / 16;
        const float right = optionX + layout.optionLabel.x * optionScale * imageX;
        Text(batch, ui, label, right - TextWidth(ui, label, size),
             optionY - layout.optionLabel.y * optionScale * imageY - 8 * size, size, 0x6bd29600);
    }
    return batch.Draw(ui.data() + kCupUiTextureOffset);
}

std::array<float, 3> MiiTile(unsigned index, float highlight)
{
    const float size = 44 + 7 * highlight;
    return {100 + 70.0f * (index % 5) - size / 2, 112 + 57.0f * (index / 5) - size / 2, size};
}

struct MiiPortraitPose {
    LicencePaneLayout bounds;
    uint32_t color, environment;
};
constexpr unsigned kMiiPortraitPoses = 3;
static_assert(sizeof(MiiPortraitPose) == 24);
static_assert(16 + kMiiConfirmFrames * kGuestCount * kMiiPortraitPoses * sizeof(MiiPortraitPose)
              <= kMiiAnimatedViewBytes - kMiiPickerBytes);

bool DrawGuestPortraits(Batch& batch, const CupPage& page, const MenuExtras& extras, uint32_t now)
{
    if (extras.guestView.empty() || !extras.miiTab) return true;
    std::array<MiiPortraitPose, kMiiPortraitPoses> poses{};
    unsigned frame = extras.miiConfirmFrame;
    if (frame >= kMiiConfirmFrames && page.PreviousFocus() != page.Focus())
        frame = unsigned(uint64_t(page.FocusAge(now)) * 60 / 1000000);
    const unsigned focus = page.Focus();
    const bool animated = extras.modeView.size() == kMiiAnimatedViewBytes &&
                          focus < kGuestCount && frame < kMiiConfirmFrames;
    if (animated) {
        const auto sample = frame * kGuestCount + focus;
        const auto* record = extras.modeView.data() + kMiiPickerBytes + 16 + sample * sizeof(poses);
        std::memcpy(poses.data(), record, sizeof(poses));
    }
    const auto drawPortrait = [&batch](unsigned index, const LicencePaneLayout& bounds, uint32_t color) {
        batch.Sprite(bounds.x, bounds.y, bounds.width, bounds.height,
                     kLicencePortraitTile * (index % 4), kLicencePortraitTile * (index / 4),
                     kLicencePortraitExtent, kLicencePortraitExtent, color);
    };
    for (unsigned index = 0; index < extras.miiCount; ++index) {
        const auto [left, top, size] = MiiTile(index, page.Highlight(index, now));
        LicencePaneLayout portrait{left + 4, top + 4, size - 8, size - 8};
        if (!extras.modeView.empty()) {
            const auto* state = ModeState(extras.modeView, page.Focus());
            std::memcpy(&portrait, state + 4 + index * sizeof(portrait), sizeof(portrait));
        }
        drawPortrait(index, animated && index == focus ? poses[0].bounds : portrait, kWhite);
    }
    const auto* texels = extras.guestView.data() + kGuestViewHeader;
    if (!batch.Draw(texels, kGuestViewWidth, kGuestViewHeight, true, GU_PSM_8888)) return false;
    if (animated) {
        for (unsigned light = 1; light < poses.size(); ++light) {
            const auto& pose = poses[light];
            if (!(pose.color >> 24)) continue;
            drawPortrait(focus, pose.bounds, pose.color);
            sceGuTexEnvColor(pose.environment);
            if (!batch.Draw(texels, kGuestViewWidth, kGuestViewHeight, true,
                            GU_PSM_8888, GU_TFX_BLEND)) return false;
        }
    }
    return true;
}

void DrawMii(Batch& batch, std::span<const uint8_t> ui, const CupPage& page,
             const MenuExtras& extras, uint32_t now)
{
    for (unsigned tab = 0; tab < 2; ++tab) {
        const float left = 49 + 143 * tab;
        batch.Sprite(left, 48, 108, 26, 511, 95, 1, 1,
                     tab == extras.miiTab ? 0xff655022 : 0x6b303030);
        const auto color = tab == extras.miiTab ? kWhite : kDisabled;
        DrawSelectionBorder(batch, left, 48, 108, 26, color);
        Text(batch, ui, Label(ui, 2 + tab), left + 54, 54, 0.95f, color, true);
    }
    for (unsigned index = 0; index < extras.miiCount; ++index) {
        const auto [left, top, size] = MiiTile(index, page.Highlight(index, now));
        batch.Sprite(left, top, size, size, 511, 95, 1, 1, 0xff40372a);
        DrawSelectionBorder(batch, left, top, size, size);
        if (index == page.Focus()) DrawFocusGlint(batch, left, top, size, now);
        if (!extras.guestView.empty() && extras.miiTab) continue;
        const bool decoded = extras.miiPortraits & (1u << index);
        batch.Sprite(left + 4, top + 4, size - 8, size - 8,
                     decoded ? 144 + index * 32 : 452, decoded ? 96 : 48,
                     decoded ? 32 : 44, decoded ? 32 : 40);
        if (!decoded) {
            const char number[] = {char('0' + (index + 1) / 10), char('0' + (index + 1) % 10), 0};
            Text(batch, ui, number + (index < 9), left + size * 0.76f, top + size - 14,
                 0.75f, kWhite, true);
        }
    }
    if (!extras.miiCount)
        Text(batch, ui, "No Miis", 235, 130, 1.05f, kWhite, true);
}

struct DriftPanel {
    float left, top, width, height;
};

DriftPanel Panel(unsigned option, float highlight)
{
    const float halfWidth = 124 + 14 * highlight;
    return {319 - halfWidth, 53 + option * 83.0f, 2 * halfWidth, 70 + 4 * highlight};
}

bool DrawDriftExamples(Batch& batch, const uint8_t* stills, std::span<const uint8_t> movie,
                       const CupPage& page, uint32_t now)
{
    const bool playing = !movie.empty();
    for (unsigned option = 0; option < 2; ++option) {
        const float highlight = page.Highlight(option, now);
        const auto [left, top, width, height] = Panel(option, highlight);
        const auto shade = static_cast<uint32_t>(105 + 81 * highlight);
        const auto color = 0xff000000u | shade * 0x010101u;
        if (playing)
            batch.Sprite(left + 3, top + 3, width - 6, height - 6, 0.5f,
                         (1 - option) * (kMenuMovieHeight / 2) + 0.5f,
                         kMenuMovieWidth - 1, kMenuMovieHeight / 2 - 1, color);
        else
            batch.Sprite(left + 3, top + 3, width - 6, height - 6,
                         64 * option + 0.5f, 0.5f, 63.0f, 31.0f, color);
    }
    if (playing) return batch.Draw(movie.data(), kMenuMovieWidth, kMenuMovieHeight, true, GU_PSM_5650);
    return batch.Draw(stills, kDriftStillWidth, kDriftStillHeight);
}

void DrawDrift(Batch& batch, std::span<const uint8_t> ui, const CupPage& page, uint32_t now)
{
    for (unsigned option = 0; option < 2; ++option) {
        const float highlight = page.Highlight(option, now);
        const auto [left, top, width, height] = Panel(option, highlight);
        DrawSelectionBorder(batch, left, top, width, height);
        if (option == page.Focus()) DrawFocusGlint(batch, left, top, width, now);
        Text(batch, ui, Label(ui, 43 + option), 319, top + height - 24,
             1.24f + 0.15f * highlight, kWhite, true);
    }
    Text(batch, ui, Label(ui, 45), 430, 25, 0.95f,
         page.Focus() == 2 ? 0xff7de4ff : kWhite, true);
    Text(batch, ui, Label(ui, 46 + page.Focus()), 305, 234, 0.88f, kWhite, true);
}

bool DrawModeFilm(const uint8_t* state, std::span<const uint8_t> movie)
{
    if (movie.empty()) return true;
    const unsigned count = ModeWord(state);
    auto* first = static_cast<Vertex*>(sceGuGetMemory(count * 6 * sizeof(Vertex)));
    if (!first) return false;
    auto* out = first;
    for (unsigned i = 0; i < count; ++i) {
        ModePane pane;
        std::memcpy(&pane, state + kModePaneOffset + i * sizeof(pane), sizeof(pane));
        std::array<Vertex, 4> corners;
        for (unsigned j = 0; j < corners.size(); ++j) {
            const bool right = j & 1, bottom = j & 2;
            corners[j] = {(right ? pane.u1 : pane.u0) * kMenuMovieWidth,
                          (bottom ? pane.v1 : pane.v0) * kMenuMovieHeight,
                          0xffffffu | uint32_t(pane.opacity[j]) << 24,
                          pane.x + (right ? pane.width : 0), pane.y + (bottom ? pane.height : 0), 0};
        }
        for (unsigned corner : {0, 1, 2, 1, 3, 2}) *out++ = corners[corner];
    }
    sceGuEnable(GU_TEXTURE_2D);
    sceGuTexMode(GU_PSM_5650, 0, 0, GU_FALSE);
    sceGuTexImage(0, kMenuMovieWidth, kMenuMovieHeight, kMenuMovieWidth, movie.data());
    sceGuTexWrap(GU_CLAMP, GU_CLAMP);
    sceGuTexFilter(GU_LINEAR, GU_LINEAR);
    sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);
    sceGuTexFlush();
    sceGuShadeModel(GU_SMOOTH);
    sceGuDrawArray(GU_TRIANGLES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF |
                   GU_TRANSFORM_2D, count * 6, nullptr, first);
    return true;
}

bool DrawMode(Batch& batch, std::span<const uint8_t> ui, const MenuExtras& extras, unsigned focus)
{
    const auto* state = ModeState(extras.modeView, focus);
    const auto drawLayer = [&batch](const uint8_t* pixels) {
        batch.Sprite(0, 0, 480, 272, 0, 0, kLicenceViewWidth, kLicenceViewHeight);
        return batch.Draw(pixels, kLicenceViewWidth, kLicenceViewHeight, true);
    };
    if (!drawLayer(extras.modeView.data() + kModeViewHeader) ||
#if MKW_PSP_NATIVE_DRIVE
        (extras.vehiclePreview &&
         !extras.driverPreview->DrawSeated(*extras.vehiclePreview, extras.vehicleTicks, true, extras.drawBuffer)) ||
#endif
        !DrawModeFilm(state, extras.movieFrame) ||
        !drawLayer(state + kModeStateHeader)) return false;
    return DrawDetailsBack(batch, ui, extras.licenceView);
}

struct AnimatedPane {
    float x, y, width, height, centerX, centerY;
    uint16_t u, v, textureWidth, textureHeight;
};
struct AnimatedFrame {
    float xScale, yScale, alpha;
};
static_assert(sizeof(AnimatedPane) == 32 && sizeof(AnimatedFrame) == 12);
static_assert(4 * sizeof(AnimatedPane) + kDriftLightFrames * 2 * sizeof(AnimatedFrame) <= kDriftLightHeader);

bool DrawDriftLight(Batch& batch, const MenuExtras& extras, const CupPage& page, uint32_t now)
{
    if (extras.modeView.size() != kDriftAnimatedViewBytes) return true;
    unsigned frameIndex = extras.driftConfirmFrame;
    if (frameIndex >= kDriftLightFrames && page.PreviousFocus() != page.Focus()) {
        // PushButton::HandleSelect starts the same light tracks as the OK group.
        // SelectInitial starts only the selected base state.
        frameIndex = unsigned(uint64_t(page.FocusAge(now)) * 60 / 1000000);
    }
    if (frameIndex >= kDriftLightFrames) return true;
    const auto* animation = extras.modeView.data() + kDriftViewBytes;
    for (unsigned light = 0; light < 2; ++light) {
        AnimatedPane pane;
        AnimatedFrame frame;
        std::memcpy(&pane, animation + (page.Focus() * 2 + light) * sizeof(pane), sizeof(pane));
        const unsigned index = frameIndex * 2 + light;
        std::memcpy(&frame, animation + 4 * sizeof(pane) + index * sizeof(frame), sizeof(frame));
        const auto opacity = uint32_t(std::clamp(frame.alpha, 0.0f, 255.0f));
        if (!opacity) continue;
        batch.Sprite(pane.centerX + (pane.x - pane.centerX) * frame.xScale,
                     pane.centerY + (pane.y - pane.centerY) * frame.yScale,
                     pane.width * frame.xScale, pane.height * frame.yScale,
                     pane.u, pane.v, pane.textureWidth, pane.textureHeight, (opacity << 24) | 0xffffff);
    }
    return batch.Draw(animation + kDriftLightHeader, kDriftLightWidth, kDriftLightHeight, true);
}

struct CupLightCrop {
    uint16_t u, v, width, height;
};
struct CupLightPose {
    float x, y, width, height, alpha;
};
constexpr unsigned kCupLightPanes = 4, kCupLightCups = 8;
constexpr unsigned kCupLightCrops = kCupLightPanes * kCupLightCups;
constexpr unsigned kCupLightFramesOffset = 16 + kCupLightCrops * sizeof(CupLightCrop);
static_assert(sizeof(CupLightCrop) == 8 && sizeof(CupLightPose) == 20);
static_assert(kCupLightFramesOffset + kCupConfirmFrames * kCupLightCrops * sizeof(CupLightPose) <= kCupLightHeader);

bool DrawCupLights(Batch& batch, const MenuExtras& extras, unsigned cup)
{
    if (extras.modeView.size() != kCourseAnimatedViewBytes || extras.cupConfirmFrame >= kCupConfirmFrames)
        return true;
    const auto* data = extras.modeView.data() + kCourseViewBytes;
    for (unsigned i = 0; i < kCupLightPanes; ++i) {
        const unsigned pane = cup * kCupLightPanes + i;
        const unsigned frame = extras.cupConfirmFrame * kCupLightCrops + pane;
        CupLightCrop crop;
        CupLightPose pose;
        std::memcpy(&crop, data + 16 + pane * sizeof(crop), sizeof(crop));
        std::memcpy(&pose, data + kCupLightFramesOffset + frame * sizeof(pose), sizeof(pose));
        const auto alpha = uint32_t(pose.alpha);
        if (!alpha || !pose.width || !pose.height) continue;
        batch.Sprite(pose.x, pose.y, pose.width, pose.height,
                     crop.u, crop.v, crop.width, crop.height, (alpha << 24) | 0xffffff);
    }
    return batch.Draw(data + kCupLightHeader, kCupLightWidth, kCupLightHeight, true);
}

bool DrawCupStatus(Batch& batch, const MenuExtras& extras, unsigned cup)
{
    if (extras.cupStatus.empty() || extras.cupEngine >= 4) return true;
    const auto result = extras.cupResults[cup];
    const unsigned state = result.played && result.trophy < 4 && result.rank < 9
        ? 1 + 9 * result.trophy + result.rank : 0;
    const auto* at = extras.cupStatus.data() + kCupStatusHeader +
                     (extras.cupEngine * kCupStatusStates + state) * kCupStatusEntryBytes;
    std::array<uint16_t, 4> rect;
    std::memcpy(rect.data(), at, sizeof(rect));
    const auto [x, y, w, h] = rect;
    constexpr float sx = 480.0f / kLicenceViewWidth, sy = 272.0f / kLicenceViewHeight;
    batch.Sprite(x * sx, y * sy, w * sx, h * sy, 0, 0, w, h);
    return batch.Draw(at + kCupStatusHeader, kCupStatusWidth, kCupStatusHeight, true);
}

bool DrawAuthoredCourses(Batch& batch, std::span<const uint8_t> ui,
                         const MenuExtras& extras, const CupPage& page)
{
    const auto* background = extras.modeView.data() + kModeViewHeader;
    const auto* state = ModeState(extras.modeView, page.Focus());
    batch.Sprite(0, 0, 480, 272, 0, 0, kLicenceViewWidth, kLicenceViewHeight);
    if (!batch.Draw(background, kLicenceViewWidth, kLicenceViewHeight, true) ||
#if MKW_PSP_NATIVE_DRIVE
        (extras.trophy && !std::memcmp(extras.modeView.data(), "WCCUPV04", 8) &&
         !extras.trophy->Draw(extras.trophyTicks, extras.drawBuffer)) ||
#endif
#if MKW_PSP_NATIVE_DRIVE
        (extras.vehiclePreview &&
         !extras.driverPreview->DrawSeated(*extras.vehiclePreview, extras.vehicleTicks, true, extras.drawBuffer)) ||
#endif
        (ModeWord(state) && !DrawModeFilm(state, extras.movieFrame))) return false;
    batch.Sprite(0, 0, 480, 272, 0, 0, kLicenceViewWidth, kLicenceViewHeight);
    if (!batch.Draw(state + kModeStateHeader, kLicenceViewWidth, kLicenceViewHeight, true)) return false;
    for (unsigned cup = 0; cup < 8; ++cup) {
        LicencePaneLayout icon;
        std::memcpy(&icon, state + (ModeWord(state) ? 128 : 4) + cup * sizeof(icon), sizeof(icon));
        const bool unlocked = page.Unlocked() & (1u << cup);
        batch.Sprite(icon.x, icon.y, icon.width, icon.height,
                     unlocked ? 256 + 32 * cup : 448, unlocked ? 96 : 48, 32, 32,
                     unlocked ? kWhite : kDisabled);
    }
    return batch.Draw(ui.data() + kCupUiTextureOffset) && DrawCupStatus(batch, extras, page.Focus()) &&
           DrawCupLights(batch, extras, page.Focus()) && DrawDetailsBack(batch, ui, extras.licenceView);
}

bool ValidateModeState(const uint8_t* state, unsigned count)
{
    if (ModeWord(state) != count) return false;
    for (unsigned i = 0; i < count; ++i) {
        ModePane pane;
        std::memcpy(&pane, state + kModePaneOffset + i * sizeof(pane), sizeof(pane));
        if (!(pane.x >= 0 && pane.y >= 0 && pane.width > 0 && pane.height > 0 &&
              pane.x + pane.width <= 480 && pane.y + pane.height <= 272 &&
              pane.u0 >= 0 && pane.v0 >= 0 && pane.u1 > pane.u0 && pane.v1 > pane.v0 &&
              pane.u1 <= 1 && pane.v1 <= 1)) return false;
    }
    return true;
}

} // namespace

bool PrepareLicenceNames(std::FILE& resource,
                         const std::array<std::array<char16_t, 11>, 4>& names, LicenceNameView& view)
{
    UiFont font(resource);
    if (!font || font.CellHeight() >= LicenceNameView::kBandHeight) return false;
    view.fontWidth = font.CellWidth();
    view.fontHeight = font.CellHeight();
    // The supplied W076 player pane's two TEV colors.
    constexpr std::array<unsigned, 3> low{86, 74, 255}, high{229, 255, 253};
    std::array<uint8_t, 64 * 64> samples;
    for (unsigned slot = 0; slot < names.size(); ++slot) {
        std::array<UiFont::Glyph, 10> glyphs{};
        unsigned count = 0;
        int left = 0, right = 0, cursor = 0;
        for (const auto c : std::span(names[slot]).first<10>()) {
            if (!c) break;
            auto& glyph = glyphs[count++];
            glyph = font.Find(c);
            if (glyph.width) {
                left = std::min(left, cursor + glyph.left);
                right = std::max(right, cursor + glyph.left + int(glyph.width));
            }
            cursor += glyph.advance;
        }
        const auto width = unsigned(right - left);
        if (width >= LicenceNameView::kWidth) return false;
        auto* pixels = view.pixels.data() + slot * LicenceNameView::kWidth * LicenceNameView::kBandHeight;
        view.names[slot] = {left, width, unsigned(cursor)};
        cursor = -left;
        for (const auto& glyph : std::span(glyphs).first(count)) {
            if (!font.Pixels(glyph, samples)) return false;
            for (unsigned y = 0; y < view.fontHeight; ++y) {
                for (unsigned x = 0; x < glyph.width; ++x) {
                    const uint8_t pixel = samples[y * glyph.width + x];
                    if (!(pixel >> 4)) continue;
                    const auto intensity = pixel & 15;
                    uint16_t color = (pixel & 0xf0) << 8;
                    for (unsigned channel = 0; channel < low.size(); ++channel) {
                        const auto value = (low[channel] * (15 - intensity) + high[channel] * intensity + 127) / 255;
                        color |= value << (4 * channel);
                    }
                    pixels[y * LicenceNameView::kWidth + cursor + glyph.left + x] = color;
                }
            }
            cursor += glyph.advance;
        }
    }
    return true;
}

bool ValidateModeView(std::span<const uint8_t> view, MenuScreen screen)
{
    const unsigned controls = ModeControlCount(screen);
    if (view.size() != ModeViewBytes(screen) || (reinterpret_cast<uintptr_t>(view.data()) & 15) ||
        std::memcmp(view.data(), "WCMODE02", 8) || ModeWord(view.data() + 8) != controls) return false;
    for (unsigned focus = 0; focus < controls; ++focus) {
        std::array<float, 4> center;
        std::memcpy(center.data(), view.data() + 16 + focus * sizeof(center), sizeof(center));
        if (!(std::fabs(center[0]) <= 512 && std::fabs(center[1]) <= 272 &&
              center[2] > 0 && center[2] <= 480 && center[3] > 0 && center[3] <= 272)) return false;
        if (!ValidateModeState(ModeState(view, focus), screen == MenuScreen::Main ? 7u : 16u))
            return false;
    }
    return true;
}

bool ValidateClassView(std::span<const uint8_t> view, unsigned rows)
{
    if ((rows != 3 && rows != 4) || view.size() != ClassViewBytes(rows) ||
        (reinterpret_cast<uintptr_t>(view.data()) & 15) ||
        std::memcmp(view.data(), "WCCLAS01", 8) || ModeWord(view.data() + 8) != rows) return false;
    for (unsigned index = 0; index < rows * kClassViewVariants; ++index)
        if (!ValidateModeState(ModeState(view, index), rows)) return false;
    return true;
}

bool ValidateMiiPicker(std::span<const uint8_t> view)
{
    const bool animated = view.size() == kMiiAnimatedViewBytes;
    if ((!animated && view.size() != kMiiPickerBytes) || (reinterpret_cast<uintptr_t>(view.data()) & 15) ||
        std::memcmp(view.data(), "WCMIIV01", 8) || ModeWord(view.data() + 8) != kGuestCount) return false;
    if (animated) {
        const auto* data = view.data() + kMiiPickerBytes;
        if (std::memcmp(data, "WCMIIL01", 8)) return false;
        for (unsigned i = 0; i < kMiiConfirmFrames * kGuestCount * kMiiPortraitPoses; ++i) {
            MiiPortraitPose pose;
            std::memcpy(&pose, data + 16 + i * sizeof(pose), sizeof(pose));
            const auto& p = pose.bounds;
            if (!std::isfinite(p.x) || !std::isfinite(p.y) ||
                !(p.width > 0 && p.width <= 480 && p.height > 0 && p.height <= 272)) return false;
        }
    }
    for (unsigned focus = 0; focus < 6; ++focus) {
        const auto* state = ModeState(view, focus);
        if (ModeWord(state)) return false;
        for (unsigned index = 0; index < 6; ++index) {
            LicencePaneLayout portrait;
            std::memcpy(&portrait, state + 4 + index * sizeof(portrait), sizeof(portrait));
            if (!(portrait.x >= 0 && portrait.y >= 0 && portrait.width > 0 && portrait.height > 0 &&
                  portrait.x + portrait.width <= 480 && portrait.y + portrait.height <= 272)) return false;
        }
    }
    return true;
}

bool ValidateDriftView(std::span<const uint8_t> view)
{
    const bool animated = view.size() == kDriftAnimatedViewBytes;
    if ((!animated && view.size() != kDriftViewBytes) || (reinterpret_cast<uintptr_t>(view.data()) & 15) ||
        std::memcmp(view.data(), animated ? "WCDRFT02" : "WCDRFT01", 8) ||
        ModeWord(view.data() + 8) != 2 || !ValidateModeState(ModeState(view, 0), 2) ||
        !ValidateModeState(ModeState(view, 1), 2)) return false;
    if (!animated) return true;
    const auto* animation = view.data() + kDriftViewBytes;
    for (unsigned i = 0; i < 4; ++i) {
        AnimatedPane pane;
        std::memcpy(&pane, animation + i * sizeof(pane), sizeof(pane));
        if (!(pane.x >= 0 && pane.y >= 0 && pane.width > 0 && pane.height > 0 &&
              pane.x + pane.width <= 480 && pane.y + pane.height <= 272 &&
              pane.centerX >= 0 && pane.centerX <= 480 && pane.centerY >= 0 && pane.centerY <= 272 &&
              pane.textureWidth && pane.textureHeight &&
              pane.u + pane.textureWidth <= kDriftLightWidth &&
              pane.v + pane.textureHeight <= kDriftLightHeight)) return false;
    }
    for (unsigned i = 0; i < kDriftLightFrames * 2; ++i) {
        AnimatedFrame frame;
        std::memcpy(&frame, animation + 4 * sizeof(AnimatedPane) + i * sizeof(frame), sizeof(frame));
        if (!(frame.xScale >= 0 && frame.xScale <= 4 && frame.yScale >= 0 && frame.yScale <= 4 &&
              std::isfinite(frame.alpha))) return false;
    }
    return true;
}

bool ValidateCupStatus(std::span<const uint8_t> view)
{
    if (view.size() != kCupStatusBytes || std::memcmp(view.data(), "WCCSTS01", 8) ||
        ModeWord(view.data() + 8) != 4 * kCupStatusStates) return false;
    for (unsigned i = 0; i < 4 * kCupStatusStates; ++i) {
        std::array<uint16_t, 4> rect;
        std::memcpy(rect.data(), view.data() + kCupStatusHeader + i * kCupStatusEntryBytes, sizeof(rect));
        const auto [x, y, w, h] = rect;
        if (!w || !h || w > kCupStatusWidth || h > kCupStatusHeight ||
            x + w > kLicenceViewWidth || y + h > kLicenceViewHeight) return false;
    }
    return true;
}

bool ValidateCourseView(std::span<const uint8_t> view)
{
    const bool animated = view.size() == kCourseAnimatedViewBytes;
    if ((!animated && view.size() != kCourseViewBytes) || (reinterpret_cast<uintptr_t>(view.data()) & 15) ||
        ModeWord(view.data() + 8) != 8) return false;
    if (animated) {
        const auto* light = view.data() + kCourseViewBytes;
        if (std::memcmp(light, "WCCUPL03", 8)) return false;
        for (unsigned i = 0; i < kCupLightCrops; ++i) {
            CupLightCrop crop;
            std::memcpy(&crop, light + 16 + i * sizeof(crop), sizeof(crop));
            if (!crop.width || !crop.height || crop.u + crop.width > kCupLightWidth ||
                crop.v + crop.height > kCupLightHeight) return false;
        }
        for (unsigned i = 0; i < kCupConfirmFrames * kCupLightCrops; ++i) {
            CupLightPose pose;
            std::memcpy(&pose, light + kCupLightFramesOffset + i * sizeof(pose), sizeof(pose));
            if (!std::isfinite(pose.x) || !std::isfinite(pose.y) ||
                !(pose.width >= 0 && pose.width <= 480 && pose.height >= 0 && pose.height <= 272 &&
                  pose.alpha >= 0 && pose.alpha <= 255)) return false;
        }
    }
    const bool withMovie = !std::memcmp(view.data(), "WCCUPV03", 8) ||
                           !std::memcmp(view.data(), "WCCUPV04", 8);
    if (!withMovie && std::memcmp(view.data(), "WCCUPV02", 8)) return false;
    for (unsigned focus = 0; focus < 8; ++focus) {
        const auto* state = ModeState(view, focus);
        if (!ValidateModeState(state, withMovie ? 1 : 0)) return false;
        for (unsigned cup = 0; cup < 8; ++cup) {
            LicencePaneLayout icon;
            std::memcpy(&icon, state + (withMovie ? 128 : 4) + cup * sizeof(icon), sizeof(icon));
            if (!(icon.x >= 0 && icon.y >= 0 && icon.width > 0 && icon.height > 0 &&
                  icon.x + icon.width <= 480 && icon.y + icon.height <= 272)) return false;
        }
    }
    return true;
}

KartCardModel ReadKartCardModel(std::span<const uint8_t> view, unsigned rows, unsigned id)
{
    KartCardModel card{};
    if (view.size() != kKartModelFrameBytes || rows < 3 || rows > 6 || id >= 36) return card;
    const auto* data = view.data() + kKartPortraitFrameBytes;
    uint16_t width, height;
    std::memcpy(&width, data, sizeof(width));
    std::memcpy(&height, data + 2 * (rows - 2), sizeof(height));
    const unsigned index = (rows - 3) * 36 + id;
    std::memcpy(card.transform.data(), data + 64 + index * sizeof(card.transform), sizeof(card.transform));
    if (card.transform[0] || card.transform[1] || card.transform[2]) {
        card.width = width;
        card.height = height;
    }
    return card;
}

bool ValidateKartFrames(std::span<const uint8_t> view)
{
    if ((view.size() != kKartFrameBytes && view.size() != kKartNamedFrameBytes &&
         view.size() != kKartChromeFrameBytes && view.size() != kKartPortraitFrameBytes &&
         view.size() != kKartModelFrameBytes) ||
        (reinterpret_cast<uintptr_t>(view.data()) & 15)) return false;
    if (view.size() == kKartFrameBytes) {
        if (std::memcmp(view.data(), "WCKRTF01", 8)) return false;
    } else if (!HasKartNameplates(view)) {
        return false;
    }
    const auto validTiles = [&](unsigned offset, unsigned count) {
        const auto pane = ReadKartNameplate(view, offset);
        if (!(pane.x >= 0 && pane.y >= 0 && pane.width > 0 && pane.height > 0 &&
              pane.x + pane.width <= 480 && pane.y + pane.height <= 272 &&
              pane.textureWidth && pane.textureHeight)) return false;
        for (unsigned id = 0; id < count; ++id) {
            const auto [u, v] = KartNameCoords(view, offset, id);
            if (u + pane.textureWidth > kKartFrameSize || v + pane.textureHeight > kKartNameAtlasHeight)
                return false;
        }
        return true;
    };
    if (HasKartNameplates(view) &&
        (!validTiles(kKartNameOffset, 1) || !validTiles(kKartNameTextOffset, 36))) return false;
    if (HasKartStatPanel(view)) {
        if (!validTiles(kKartStatGraphOffset, 1) || !validTiles(kKartStatPanelOffset, 1)) return false;
        const auto graph = ReadKartNameplate(view, kKartStatGraphOffset);
        const float spacing = KartStatRowSpacing(view);
        if (!(spacing > 0 && graph.y + 6 * spacing + graph.height <= 272)) return false;
    }
    for (unsigned rows = 3; rows <= 6; ++rows) {
        for (unsigned columns = 1; columns <= 2; ++columns) {
            if (HasKartPortraitPanes(view)) {
                const auto [width, height] = KartPortraitSize(view, columns, rows);
                if (!(width > 0 && width <= 480 && height > 0 && height <= 272)) return false;
            }
            const auto* layout = KartFrameLayout(view, columns, rows);
            if (layout[0] != columns || layout[1] != rows || layout[2] < 2 || layout[3] < 2) return false;
            const unsigned count = columns * rows;
            for (unsigned index = 0; index < count; ++index) {
                float x, y;
                KartFrameCenter(layout, index, x, y);
                if (!(x >= 0 && x <= 480 && y >= 0 && y <= 272)) return false;
            }
            for (const bool selected : {false, true}) {
                const auto frame = ReadKartFrame(layout, count, selected);
                if (!(std::abs(frame.left) <= 480 && std::abs(frame.top) <= 272 &&
                      frame.width && frame.height && frame.u + frame.width <= kKartFrameSize &&
                      frame.v + frame.height <= kKartFrameSize)) return false;
            }
        }
    }
    if (view.size() == kKartModelFrameBytes) {
        for (unsigned rows = 3; rows <= 6; ++rows) {
            for (unsigned id = 0; id < 36; ++id) {
                const auto card = ReadKartCardModel(view, rows, id);
                if (card.width > 512 || card.height > 256 ||
                    !std::all_of(card.transform.begin(), card.transform.end(),
                                 [](float value) { return std::isfinite(value); })) return false;
            }
        }
    }
    return true;
}

bool ValidateDriverView(std::span<const uint8_t> view)
{
    if (view.size() != kDriverViewBytes || (reinterpret_cast<uintptr_t>(view.data()) & 15) ||
        std::memcmp(view.data(), "WCDRVV01", 8)) return false;
    DriverLayout layout;
    std::memcpy(&layout, view.data() + 8, sizeof(layout));
    for (unsigned style = 0; style < layout.centers.size(); ++style) {
        for (const auto& [frame, portrait] : layout.buttons[style]) {
            if (!(std::abs(frame.x) <= 160 && std::abs(frame.y) <= 64 &&
                  frame.width > 0 && frame.width <= 160 && frame.height > 0 && frame.height <= 48 &&
                  std::abs(portrait.x) <= 160 && std::abs(portrait.y) <= 64 &&
                  portrait.width > 0 && portrait.width <= 64 && portrait.height > 0 && portrait.height <= 64))
                return false;
        }
        for (unsigned tile = 0; tile < (style + 2) * 6; ++tile) {
            const auto [x, y] = layout.centers[style][tile];
            if (!(x >= 0 && x <= 480 && y >= 0 && y <= 272)) return false;
        }
    }
    return layout.name[0] >= 0 && layout.name[0] + 128 <= 480 &&
           layout.name[1] >= 0 && layout.name[1] + 20 <= 272;
}

unsigned MoveModeFocus(std::span<const uint8_t> view, unsigned focus, int horizontal, int vertical)
{
    const unsigned count = ModeWord(view.data() + 8);
    // SinglePlayer selects CalcDistanceVerticalWrappingOnly. Its four touch
    // panes share their X center and are disjoint along Y.
    if (count == 4)
        return horizontal || !vertical ? focus : (focus + count + vertical) % count;

    // MainMenu selects CalcDistanceNoWrapping. The authored touch extents
    // reject candidates that still overlap the departure center on an input axis.
    const auto center = [view](unsigned index) {
        std::array<float, 4> position;
        std::memcpy(position.data(), view.data() + 16 + index * sizeof(position), sizeof(position));
        return position;
    };
    const auto [x, y, halfWidth, halfHeight] = center(focus);
    unsigned best = focus;
    int bestScore = 0;
    const float length = horizontal && vertical ? 1.41421356f : 1.0f;
    for (unsigned next = 0; next < count; ++next) {
        if (next == focus) continue;
        const auto [nx, ny, nextWidth, nextHeight] = center(next);
        const float dx = nx - x, dy = y - ny;
        if ((horizontal && dx * horizontal <= std::max(halfWidth, nextWidth)) ||
            (vertical && dy * vertical <= std::max(halfHeight, nextHeight))) continue;
        const float forward = (dx * horizontal + dy * vertical) / length;
        if (forward <= 0) continue;
        const float lateral = (dx * vertical - dy * horizontal) / length;
        const int score = int(forward + lateral * lateral);
        if (best == focus || score < bestScore) {
            best = next;
            bestScore = score;
        }
    }
    return best;
}

bool ValidateLicenceView(std::span<const uint8_t> view)
{
    if (!IsLicenceViewSize(view.size()) ||
        (reinterpret_cast<uintptr_t>(view.data()) & 15) ||
        std::memcmp(view.data(), "WCLCV00", 7) || (view[7] != '1' && view[7] != '2')) return false;
    const bool showMedals = LicenceHasMedalData(view.size());
    const auto coreBytes = view.size() - (showMedals ? kLicenceMedalBytes : 0);
    if (coreBytes == kLicencePortraitViewBytes &&
        (view[7] != '2' || std::memcmp(view.data() + kLicenceViewBytes, "WCLPR001", 8))) return false;
    if (showMedals) {
        const auto* data = view.data() + coreBytes;
        if (view[7] != '2' || std::memcmp(data, "WCLMED01", 8)) return false;
        LicenceMedalLayout medals;
        std::memcpy(&medals, data + 8, sizeof(medals));
        if (!(medals.width > 0 && medals.width <= 32 && medals.height > 0 && medals.height <= 32))
            return false;
        for (const auto x : medals.columns)
            if (!(std::abs(x) < 256)) return false;
        for (const auto y : medals.rows)
            if (!(std::abs(y) < 256)) return false;
    }
    std::array<float, sizeof(LicenceLayout) / sizeof(float)> values;
    std::memcpy(values.data(), view.data() + 8, sizeof(values));
    for (const auto value : values)
        if (!std::isfinite(value) || value < -2048 || value > 2048) return false;
    LicenceLayout layout;
    std::memcpy(&layout, values.data(), sizeof(layout));
    if (layout.fixedLabelSizes[0][0] != 0) {
        for (const auto [width, height] : layout.fixedLabelSizes)
            if (width <= 0 || width > 256 || height <= 0 || height > 32) return false;
    }
    if (view[7] == '2') {
        const auto [width, height] = layout.optionShadowSize;
        const auto [arrowWidth, arrowHeight] = layout.backArrowSize;
        if (layout.fixedLabelSizes[0][0] <= 0 || width <= 0 || width > 128 || height <= 0 || height > 32)
            return false;
        if (layout.back.width <= 0 || layout.back.width > 112 || layout.back.height <= 0 ||
            layout.back.height > 32 || arrowWidth <= 0 || arrowWidth > 128 ||
            arrowHeight <= 0 || arrowHeight > 32 || layout.portrait.width <= 0 || layout.portrait.height <= 0)
            return false;
        for (const auto& row : layout.classRows)
            if (row.width <= 0 || row.width > 128 || row.height <= 0 || row.height > 16) return false;
        if (layout.playerPaneWidth < 0 || layout.playerPaneWidth > 256) return false;
    }
    return values[0] >= 480 && values[1] >= 272 && values[2] >= 480 &&
           values[3] == 250 && values[4] == 166 &&
           values[5] > 0 && values[5] <= 2 && values[6] > 0 && values[6] <= 2;
}

bool ValidateCupUi(std::span<const uint8_t> resource, MenuScreen screen)
{
    const char* magic = screen == MenuScreen::Driver ? "WCDRVU10" :
                        screen == MenuScreen::Kart ? "WCKRTU10" :
                        screen == MenuScreen::Licence ? "WCLICUI9" :
                        screen == MenuScreen::Mii ? "WCMIIUI9" :
                        screen == MenuScreen::Start ? "WCOKGU10" : "WCCUPUI9";
    const bool legacyStart = resource.size() == kCupUiBytes && screen == MenuScreen::Start &&
                             !std::memcmp(resource.data(), "WCOKGUI9", 8);
    if (resource.size() != kCupUiBytes || (reinterpret_cast<uintptr_t>(resource.data()) & 15) ||
        (!legacyStart && std::memcmp(resource.data(), magic, 8))) return false;
    for (unsigned glyph = 0; glyph < 95; ++glyph)
        if (!resource[16 + glyph] || resource[16 + glyph] > 32) return false;
    for (unsigned label = 0; label < kCupLabelCount; ++label)
        if (!std::memchr(resource.data() + kLabelOffset + label * kCupLabelStride, 0, kCupLabelStride)) return false;
    return true;
}

bool DrawNativeMenu(std::span<const uint8_t> ui, MenuScreen screen,
                 const CupPage& page, const char* engineClass, unsigned classOptions, const MenuExtras& extras, uint32_t now)
{
    if (ui.size() != kCupUiBytes) return false;
    const auto* pixels = ui.data() + kCupUiTextureOffset;
    sceGuScissor(0, 0, 480, 272);
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuDisable(GU_ALPHA_TEST);
    sceGuDisable(GU_COLOR_TEST);
    sceGuDisable(GU_COLOR_LOGIC_OP);
    sceGuDisable(GU_CULL_FACE);
    sceGuDisable(GU_DEPTH_TEST);
    sceGuDisable(GU_STENCIL_TEST);
    sceGuDisable(GU_DITHER);
    sceGuPixelMask(0);
    sceGuEnable(GU_BLEND);
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);

    constexpr float gridX = 226, gridY = 44, columnWidth = 62, rowHeight = 49;
    Batch batch;
    if (screen == MenuScreen::Main || screen == MenuScreen::SinglePlayer)
        return DrawMode(batch, ui, extras, page.Focus());
    if (screen == MenuScreen::Class && !extras.modeView.empty()) {
        const unsigned rows = ModeWord(extras.modeView.data() + 8);
        const unsigned variant = (classOptions & kClassSwitchAvailable) ? 1 + (classOptions & 3) : 0;
        return DrawMode(batch, ui, extras, variant * rows + page.Focus());
    }
    if (screen == MenuScreen::Loading) {
        DrawChrome(batch, ui, 0);
        Text(batch, ui, "Loading race...", 240, 119, 1.42f, kWhite, true);
        return batch.Draw(pixels);
    }
    if (screen == MenuScreen::Mii) {
        if (!extras.modeView.empty())
            return DrawMode(batch, ui, extras, page.Focus()) && DrawGuestPortraits(batch, page, extras, now);
        DrawChrome(batch, ui, 0);
        DrawMii(batch, ui, page, extras, now);
        return batch.Draw(pixels) && DrawGuestPortraits(batch, page, extras, now);
    }
    if (screen == MenuScreen::Licence) {
        if (!extras.licenceView.empty()) return DrawAuthoredLicence(batch, ui, page, extras, now);
        DrawChrome(batch, ui, 0);
        DrawLicence(batch, ui, page, extras, now);
        return batch.Draw(pixels);
    }
    if (screen == MenuScreen::Kart) {
        const bool authored = HasKartChrome(extras.kartFrames) && !extras.licenceView.empty();
        if (authored) {
            batch.Sprite(0, 0, 480, 272, 0, 0, kLicenceViewWidth, kLicenceViewHeight);
            if (!batch.Draw(extras.kartFrames.data() + kKartNamedFrameBytes,
                            kLicenceViewWidth, kLicenceViewHeight, true)) return false;
        } else {
            DrawChrome(batch, ui, 0);
            if (!batch.Draw(pixels)) return false;
        }
#if MKW_PSP_NATIVE_DRIVE
        if (extras.vehiclePreview &&
            !extras.driverPreview->DrawSeated(*extras.vehiclePreview, extras.vehicleTicks, false, extras.drawBuffer))
            return false;
#endif
        if (!DrawKartFrames(batch, page, extras, now)) return false;
        DrawKart(batch, ui, page, extras, now);
        if (!batch.Draw(pixels) || !DrawKartPortraits(batch, page, extras, now)) return false;
        return !authored || DrawDetailsBack(batch, ui, extras.licenceView);
    }
    if (screen == MenuScreen::Driver) {
        if (!extras.driverView.empty()) return DrawAuthoredDriver(batch, ui, page, extras);
        DrawChrome(batch, ui, 0);
        DrawDriver(batch, ui, page, extras.driver, now);
        return batch.Draw(pixels);
    }
    if (screen == MenuScreen::Class) {
        DrawChrome(batch, ui, 49);
        DrawClass(batch, ui, page, classOptions, now);
        return batch.Draw(pixels);
    }
    if (screen == MenuScreen::Drift) {
        if (!extras.modeView.empty() && !extras.movieFrame.empty())
            return DrawMode(batch, ui, extras, page.Focus()) && DrawDriftLight(batch, extras, page, now);
        if (!DrawDriftExamples(batch, ui.data() + kDriftStillOffset, extras.movieFrame, page, now)) return false;
        DrawChrome(batch, ui, 42);
        DrawDrift(batch, ui, page, now);
        return batch.Draw(pixels);
    }
    if (screen == MenuScreen::Cup && !extras.modeView.empty())
        return DrawAuthoredCourses(batch, ui, extras, page);
    const bool confirmation = screen == MenuScreen::Start;
    const bool authoredConfirmation = confirmation && !std::memcmp(ui.data(), "WCOKGU10", 8);
    // MenuEndConfirm changes the top label while the selected Cup stays behind it.
    DrawChrome(batch, ui, authoredConfirmation ? 77 : 0);
    for (unsigned cup = 0; cup < 8; ++cup) {
        const float x = gridX + (cup % 4) * columnWidth;
        const float y = gridY + (cup / 4) * rowHeight;
        const float highlight = page.Highlight(cup, now);
        const float emphasis = highlight * 4;
        batch.Sprite(x - 23 - emphasis, y - 1, 46 + 2 * emphasis, 24,
                     400, 48, 48, 24);
        if (cup == page.Focus())
            DrawFocusGlint(batch, x - 23 - emphasis, y - 1, 46 + 2 * emphasis, now);
        const unsigned icon = page.Unlocked() & (1u << cup) ? cup : 8;
        const float radius = 18 * (1.0f + highlight * 0.24f);
        const float u = icon == 8 ? 448 : 256 + icon * 32;
        const float v = icon == 8 ? 48 : 96;
        batch.Sprite(x - radius, y - radius - highlight * 2.88f,
                     2 * radius, 2 * radius, u, v, 32, 32, icon == 8 ? kDisabled : kWhite);
    }

    const unsigned label = 2 + page.Focus() * 5;
    const float x = gridX + (page.Focus() % 4) * columnWidth;
    const float y = gridY + 12 + (page.Focus() / 4) * rowHeight;
    Text(batch, ui, Label(ui, label), x + 1, y + 1, 0.98f, kBlack, true);
    Text(batch, ui, Label(ui, label), x, y, 0.98f, kWhite, true);
    for (unsigned course = 0; course < 4; ++course)
        Text(batch, ui, Label(ui, label + 1 + course), 320, 119 + course * 29,
             1.0f, kWhite, true);
    char status[40];
    const auto result = extras.cupResults[page.Focus()];
    constexpr const char* trophies[] = {"Gold", "Silver", "Bronze", "?"};
    constexpr const char* ranks[] = {"***", "**", "*", "A", "B", "C", "D", "E", "F"};
    const auto trophy = result.played ? trophies[result.trophy & 3] : "?";
    const auto rank = result.played && result.rank < std::size(ranks) ? ranks[result.rank] : "?";
    std::snprintf(status, sizeof(status), "%s  Trophy: %s  Rank: %s", engineClass, trophy, rank);
    Text(batch, ui, status, 248, 235, 0.88f, kBlack);
    Text(batch, ui, status, 247, 234, 0.88f, kWhite);
    if (confirmation) {
        const bool authored = authoredConfirmation;
        if (authored) {
            // The authored rails divide the content from the title and Back controls.
            batch.Sprite(0, 38, 480, 189, 511, 95, 1, 1, 0x65000000);
        } else {
            batch.Sprite(0, 0, 480, 272, 511, 95, 1, 1, 0x65000000);
            batch.Sprite(301, 135, 164, 24, 400, 48, 48, 24, 0xff757575);
        }
        if (!batch.Draw(pixels)) return false;

        const float railHeight = authored ? 8 : 12;
        batch.Sprite(0, authored ? 34 : 20, 480, railHeight, 0, 24, 128, 8);
        batch.Sprite(0, authored ? 223 : 243, 480, railHeight, 0, 32, 128, -8);
        // The 441×171 waku pane in common_w109_go_button.brlyt is centered
        // at its parent origin (0, 0). Retain the original PSP sprite size.
        constexpr float width = 192;
        const float height = authored ? width * 171 / 441 : 65.0f;
        const float centerX = authored ? 480 * .5f : 380.0f;
        const float centerY = authored ? 272 * .5f : 143.5f;
        batch.Sprite(centerX - width * .5f, centerY - height * .5f, width, height, 0, 0, 128, 24);
        if (!batch.Draw(ui.data() + kDriftStillOffset, 128, 32)) return false;

        if (authored) {
            // This text pane is slightly left and above the waku center.
            const float scale = width / 441;
            constexpr float textScale = 1.46f;
            const float textX = centerX - 2.071f * scale;
            const float textY = centerY - 3.905f * scale - 8 * textScale;
            DrawFocusGlint(batch, centerX - 79, centerY - 28.5f, 161, now);
            Text(batch, ui, Label(ui, 78), textX, textY, textScale, kWhite, true);
        } else {
            batch.Sprite(311, 135, 140, 14, 386, 80, 64, 14, 0xb8ffffff);
            Text(batch, ui, Label(ui, 77), 22, 5, 1.0f, kWhite);
            DrawFocusGlint(batch, 301, 115, 161, now);
            Text(batch, ui, Label(ui, 78), 380, 129, 1.46f, kWhite, true);
        }
    }
    return batch.Draw(pixels);
}

bool DrawNativeMenuFade(std::span<const uint8_t> ui, unsigned shade)
{
    if (!shade) return true;
    Batch batch;
    batch.Sprite(0, 0, 480, 272, 511, 95, 1, 1, shade << 24);
    return batch.Draw(ui.data() + kCupUiTextureOffset);
}

} // namespace PspNativeMenu
