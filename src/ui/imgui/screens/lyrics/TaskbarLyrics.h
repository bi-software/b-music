#pragma once

#if defined(_WIN32)
#include <cstdint>

namespace TaskbarLyrics {

    enum class Position { Auto, Left, Right };

    struct Options {
        Position position = Position::Auto;
        int maxWidth = 360;
        int fontSize = 14;
        int opacity = 100;
        uint32_t played = 0;
        uint32_t unplayed = 0;
        bool cover = true;
        bool translation = true;
        bool highlight = true;
        bool controls = true;

        bool operator==(const Options&) const = default;
    };

    const Options& options();
    void setOptions(Options value);
    uint32_t defaultColor();
    bool enabled();
    void setEnabled(bool on);
    void invalidateLayout();
    bool busy();
    void frame();
    void shutdown();
}
#endif
