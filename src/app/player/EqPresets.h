#pragma once

#include "app/player/Equalizer.h"
#include <map>
#include <string>
#include <vector>

namespace EqPresets {
    struct Library {
        Equalizer::Settings current;
        std::string selected = "平直";
        std::map<std::string, Equalizer::Settings> saved;

        std::vector<std::string> names() const;
        bool builtin(const std::string& name) const;
        bool select(const std::string& name);
    };

    Library& library();
    void restore();
    bool save();
}
