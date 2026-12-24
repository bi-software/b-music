#pragma once

#include <cstdint>

namespace DesktopLyrics {

    enum Align { ALIGN_LEFT, ALIGN_CENTER, ALIGN_RIGHT };

    bool supported();
    void setHost(void* handle);
    bool enabled();
    void setEnabled(bool on);
    int lines();
    void setLines(int count);
    int align();
    void setAlign(int value);
    bool locked();
    void setLocked(bool on);
    bool hiddenOnFullscreen();
    void setHiddenOnFullscreen(bool on);
    uint32_t playedColor();
    void setPlayedColor(uint32_t argb);
    uint32_t defaultPlayedColor();
    uint32_t unplayedColor();
    void setUnplayedColor(uint32_t argb);
    uint32_t defaultUnplayedColor();
    bool busy();
    bool claimCursor();
    void frame(float scale);
    void shutdown();
}
