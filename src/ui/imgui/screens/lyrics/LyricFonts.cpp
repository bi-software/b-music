#include "ui/imgui/screens/lyrics/LyricFonts.h"
#include "app/system/Config.h"
#include "ui/imgui/panel/UiFont.h"

namespace LyricFonts {

    namespace {
        constexpr int SLOTS = UiFont::LYRIC_PREVIEW;
        const char* const KEYS[SLOTS] = {"lyricFontScroll", "lyricFontMotion", "lyricFontDesktop", "lyricFontTaskbar"};

        Choice chosen[SLOTS];
        bool restored = false;

        std::string text(const nlohmann::json& node, const char* key) {
            auto found = node.find(key);
            return found != node.end() && found->is_string() ? found->get<std::string>() : std::string();
        }

        int number(const nlohmann::json& node, const char* key) {
            auto found = node.find(key);
            return found != node.end() && found->is_number_integer() ? found->get<int>() : 0;
        }

        void request(int slot) {
            UiFont::LyricFont font;
            font.file = chosen[slot].file;
            font.face = chosen[slot].face;
            font.weight = chosen[slot].weight;
            UiFont::requestLyricFont(slot, font);
        }

        void restore() {
            if (restored) {
                return;
            }
            restored = true;
            const nlohmann::json& data = Config::data();
            for (int slot = 0; slot < SLOTS; slot++) {
                auto found = data.find(KEYS[slot]);
                if (found == data.end() || !found->is_object()) {
                    continue;
                }
                chosen[slot].name = text(*found, "name");
                chosen[slot].style = text(*found, "style");
                chosen[slot].file = text(*found, "file");
                chosen[slot].face = number(*found, "face");
                chosen[slot].weight = number(*found, "weight");
                if (!chosen[slot].file.empty()) {
                    request(slot);
                }
            }
        }
    }

    void sync() {
        restore();
    }

    Choice current(int slot) {
        restore();
        return slot >= 0 && slot < SLOTS ? chosen[slot] : Choice();
    }

    void set(int slot, const Choice& choice) {
        restore();
        if (slot < 0 || slot >= SLOTS) {
            return;
        }
        chosen[slot] = choice.file.empty() ? Choice() : choice;
        nlohmann::json& data = Config::data();
        if (chosen[slot].file.empty()) {
            data.erase(KEYS[slot]);
        } else {
            data[KEYS[slot]] = {{"name", chosen[slot].name},
                                {"style", chosen[slot].style},
                                {"file", chosen[slot].file},
                                {"face", chosen[slot].face},
                                {"weight", chosen[slot].weight}};
        }
        Config::save();
        request(slot);
    }

    std::string label(int slot) {
        Choice choice = current(slot);
        if (choice.file.empty()) {
            return "默认";
        }
        return choice.style.empty() ? choice.name : choice.name + " " + choice.style;
    }
}
