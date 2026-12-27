#pragma once

#include <string>

namespace DiscordRpc {

    enum class DisplayMode { Song, Artist, App };
    enum class Status { Disabled, Waiting, Connected };

    void start();
    void poll();
    void stop();

    bool enabled();
    void setEnabled(bool on);

    DisplayMode displayMode();
    void setDisplayMode(DisplayMode mode);

    bool showWhenPaused();
    void setShowWhenPaused(bool on);

    bool showButton();
    void setShowButton(bool on);

    Status status();
    std::string statusText();
}
