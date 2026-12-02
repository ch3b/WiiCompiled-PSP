#include "psp_native_cup_page.h"

#include <algorithm>
#include <bit>

namespace PspNativeMenu {

unsigned MakeDriverView(uint32_t available, DriverView& view)
{
    view.ids.fill(0xff);
    uint32_t base = 0;
    for (const auto id : kDriverRoster) base |= 1u << id;
    if (available == base) {
        view.columns = 2;
        std::copy(std::begin(kDriverRoster), std::end(kDriverRoster), view.ids.begin());
        return (1u << std::size(kDriverRoster)) - 1;
    }

    view.columns = 4;
    unsigned buttons = 0;
    for (unsigned i = 0; i < kAllDrivers.size(); ++i) {
        const auto id = kAllDrivers[i];
        if (!(available & (1u << id))) continue;
        view.ids[i] = id;
        buttons |= 1u << i;
    }
    return buttons;
}

void CupPage::Reset(unsigned initial, unsigned unlocked)
{
    unlocked_ = unlocked ? unlocked : 1u;
    focus_ = initial < 32 && (unlocked_ & (1u << initial)) ? initial : unsigned(std::countr_zero(unlocked_));
    previous_ = focus_;
    changed_ = 0;
    moving_ = false;
}

CupAction CupPage::Update(CupInput pressed, uint32_t now)
{
    if (pressed.back) return CupAction::Back;
    if (pressed.confirm) return CupAction::Confirm;

    const int horizontal = int(pressed.right) - int(pressed.left);
    const bool vertical = pressed.up != pressed.down;
    unsigned next = focus_;
    if (horizontal) {
        for (int step = 1; step < 4; ++step) {
            const auto candidate = (focus_ & 4u) | ((int(focus_ & 3u) + 4 + horizontal * step) & 3);
            if (unlocked_ & (1u << candidate)) {
                next = candidate;
                break;
            }
        }
    } else if (vertical) {
        const unsigned row = (focus_ ^ 4u) & 4u;
        const int column = int(focus_ & 3u);
        for (int distance = 0; distance <= 3 && next == focus_; ++distance) {
            for (int side : {-1, 1}) {
                const int target = column + side * distance;
                if (target >= 0 && target < 4 && (unlocked_ & (1u << (row + target)))) {
                    next = row + target;
                    break;
                }
            }
        }
    }
    MoveTo(next, now);
    return CupAction::None;
}

void CupPage::MoveTo(unsigned next, uint32_t now)
{
    if (next != focus_ && next < 32 && (unlocked_ & (1u << next))) {
        previous_ = focus_;
        focus_ = next;
        changed_ = now;
        moving_ = true;
    }
}

float CupPage::Highlight(unsigned cup, uint32_t now) const
{
    if (!moving_) return cup == focus_ ? 1.0f : 0.0f;
    constexpr uint32_t duration = 125000;
    const float t = float(std::min(now - changed_, duration)) / float(duration);
    const float eased = t * (2.0f - t);
    if (cup == focus_) return eased;
    return cup == previous_ ? 1.0f - eased : 0.0f;
}

} // namespace PspNativeMenu
