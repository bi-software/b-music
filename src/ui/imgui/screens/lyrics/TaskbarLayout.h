#pragma once

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <vector>

namespace TaskbarLayout {

    struct Placement {
        HWND bar = nullptr;
        RECT bounds = {};
        RECT slot = {};
        UINT dpi = 96;
        bool light = false;

        bool operator==(const Placement& other) const {
            return bar == other.bar && dpi == other.dpi && light == other.light &&
                    EqualRect(&bounds, &other.bounds) && EqualRect(&slot, &other.slot);
        }
    };

    inline RECT leftSlot(RECT bar, std::vector<RECT> occupied, UINT dpi) {
        auto px = [dpi](int value) { return MulDiv(value, dpi, 96); };
        const LONG gap = px(8);
        const LONG height = std::min<LONG>(px(36), bar.bottom - bar.top - px(4));
        if (height < px(20) || occupied.empty()) {
            return {};
        }
        std::sort(occupied.begin(), occupied.end(), [](RECT a, RECT b) { return a.left < b.left; });
        LONG left = bar.left + gap;
        LONG top = (bar.top + bar.bottom - height) / 2;
        occupied.push_back({bar.right, bar.top, bar.right, bar.bottom});
        for (const RECT& item : occupied) {
            if (item.bottom <= bar.top || item.top >= bar.bottom || item.left > bar.right) {
                continue;
            }
            LONG room = item.left - gap - left;
            if (room >= px(128)) {
                return {left, top, left + std::min<LONG>(room, px(360)), top + height};
            }
            left = std::max(left, item.right + gap);
        }
        return {};
    }

    Placement query();
    bool current(const Placement& placement);
    bool contains(HWND bar, POINT point, HWND overlay = nullptr);
    bool visible(const Placement& placement);
}
#endif
