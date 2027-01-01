#pragma once

#if defined(_WIN32)
#include "ui/imgui/screens/lyrics/TaskbarLyrics.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <vector>

namespace TaskbarLayout {

    struct Placement {
        HWND bar = nullptr;
        HWND tray = nullptr;
        RECT bounds = {};
        RECT trayBounds = {};
        RECT slot = {};
        UINT dpi = 96;
        bool light = false;
        bool alignRight = false;

        bool operator==(const Placement& other) const {
            return bar == other.bar && tray == other.tray && dpi == other.dpi && light == other.light &&
                    alignRight == other.alignRight &&
                    EqualRect(&bounds, &other.bounds) && EqualRect(&trayBounds, &other.trayBounds) &&
                    EqualRect(&slot, &other.slot);
        }
    };

    inline RECT findSlot(RECT bar, std::vector<RECT> occupied, UINT dpi, bool iconsOnLeft,
                         bool alignRight, int maxWidth) {
        auto px = [dpi](int value) { return MulDiv(value, dpi, 96); };
        const LONG gap = px(8);
        const LONG height = std::min<LONG>(px(36), bar.bottom - bar.top - px(4));
        if (height < px(20) || occupied.empty()) {
            return {};
        }
        std::sort(occupied.begin(), occupied.end(), [](RECT a, RECT b) { return a.left < b.left; });
        // Leave space for another application button while Explorer updates the task list.
        const LONG reserve = iconsOnLeft ? px(48) : 0;
        RECT slot = {};
        LONG left = bar.left + gap;
        LONG top = (bar.top + bar.bottom - height) / 2;
        occupied.push_back({bar.right, bar.top, bar.right, bar.bottom});
        for (const RECT& item : occupied) {
            if (item.bottom <= bar.top || item.top >= bar.bottom || item.left > bar.right || item.right <= bar.left) {
                continue;
            }
            LONG right = item.left - gap;
            LONG room = right - left - reserve;
            if (room >= px(128)) {
                LONG width = std::min<LONG>(room, px(maxWidth));
                if (!alignRight) {
                    return {left + reserve, top, left + reserve + width, top + height};
                }
                slot = {right - width, top, right, top + height};
            }
            left = std::max(left, item.right + gap);
        }
        return slot;
    }

    bool lightTheme();
    Placement query(TaskbarLyrics::Position position, int maxWidth);
    bool current(const Placement& placement);
    bool contains(HWND bar, POINT point, HWND overlay = nullptr);
    bool visible(const Placement& placement);
}
#endif
