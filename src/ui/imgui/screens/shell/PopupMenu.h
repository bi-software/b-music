#pragma once

#include "ui/imgui/menu/MenuItem.h"

#include <functional>

namespace PopupMenu {

    void open(void* hostWindow, std::function<MenuItems()> builder, float minWidth = 152.0f);
    void close();
    bool active();
    bool coversCursor();
    void frame(float scale);
    void shutdown();
}
