#pragma once

#include <cstdint>
#include <vector>

namespace DesktopLyrics {

    enum Align { ALIGN_LEFT, ALIGN_CENTER, ALIGN_RIGHT };
    enum class RhythmMode { Mixed, Beat, Voice };

    constexpr int MIN_RHYTHM_HZ = 8;
    constexpr int MAX_RHYTHM_HZ = 48;
    constexpr int DEFAULT_RHYTHM_HZ = 24;
    constexpr int MIN_RHYTHM_BAR_WIDTH = 2;
    constexpr int MAX_RHYTHM_BAR_WIDTH = 12;
    constexpr int DEFAULT_RHYTHM_BAR_WIDTH = 3;
    constexpr int MIN_RHYTHM_BAR_GAP = 4;
    constexpr int MAX_RHYTHM_BAR_GAP = 28;
    constexpr int DEFAULT_RHYTHM_BAR_GAP = 10;
    constexpr int MIN_RHYTHM_HEIGHT = 40;
    constexpr int MAX_RHYTHM_HEIGHT = 360;
    constexpr int DEFAULT_RHYTHM_HEIGHT = 220;
    constexpr int MIN_RHYTHM_SPAN = 30;
    constexpr int MAX_RHYTHM_SPAN = 100;
    constexpr int DEFAULT_RHYTHM_SPAN = 100;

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
    bool rhythmEnabled();
    void setRhythmEnabled(bool on);
    RhythmMode rhythmMode();
    void setRhythmMode(RhythmMode mode);
    int rhythmFrequency();
    void setRhythmFrequency(int hz);
    int rhythmBarWidth();
    void setRhythmBarWidth(int px);
    int rhythmBarGap();
    void setRhythmBarGap(int px);
    int rhythmHeight();
    void setRhythmHeight(int px);
    int rhythmSpan();
    void setRhythmSpan(int percent);
    bool rhythmStyleDefault();
    void resetRhythmStyle();
    void sampleRhythmPreview(std::vector<float>& out, int count, float dt);
    uint32_t rhythmColor();
    void setRhythmColor(uint32_t argb);
    uint32_t defaultRhythmColor();
    bool busy();
    bool claimCursor();
    void frame(float scale);
    void shutdown();
}
