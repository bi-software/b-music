#pragma once

#include <string>

namespace DiscordRpc {

    enum class DisplayMode { Song, Artist, App };
    enum class Status { Disabled, MissingApplicationId, InvalidApplicationId, Waiting, Connected, ActivityError };

    void start();
    void poll();
    void stop();

    bool enabled();
    void setEnabled(bool on);

    bool useCustomApplication();
    void setUseCustomApplication(bool custom);
    std::string customApplicationId();
    bool setCustomApplicationId(const std::string& id);

    DisplayMode displayMode();
    void setDisplayMode(DisplayMode mode);

    bool showWhenPaused();
    void setShowWhenPaused(bool on);

    bool showButton();
    void setShowButton(bool on);

    Status status();
    std::string statusText();
}
