#pragma once

#if defined(_WIN32)
namespace TaskbarLyrics {

    bool enabled();
    void setEnabled(bool on);
    void invalidateLayout();
    bool busy();
    void frame();
    void shutdown();
}
#endif
