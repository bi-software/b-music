#include "app/player/EqPresets.h"
#include "app/player/AudioOutput.h"
#include "app/system/Config.h"

namespace EqPresets {
    namespace {
        using Equalizer::Settings;
        using nlohmann::json;
        struct Preset {
            const char* name;
            std::array<float, 10> curve;
        };

        constexpr Preset presets[] = {
            {"平直", {}},
            {"低音增强", {6,6,4,2,0,0,0,0,0,0}},
            {"深沉低频", {7,5,2,0,-1,-1,0,1,0,0}},
            {"低音削减", {-6,-5,-3,-1,0,0,0,0,0,0}},
            {"高音增强", {0,0,0,0,0,0,1,3,4,5}},
            {"柔和高频", {0,0,1,1,0,0,-1,-2,-4,-5}},
            {"人声突出", {-3,-2,-1,0,1,3,4,2,0,-1}},
            {"女声", {-2,-2,-1,0,0,1,3,4,1,2}},
            {"男声", {-3,-1,2,3,1,1,2,1,0,-1}},
            {"流行", {-1,1,3,2,0,1,3,2,1,1}},
            {"摇滚", {4,4,2,0,-2,-1,2,4,3,2}},
            {"电子", {5,4,1,-1,-2,0,1,2,4,4}},
            {"舞曲", {3,5,4,0,-2,-1,1,2,3,1}},
            {"嘻哈", {5,5,3,1,-1,1,2,0,2,1}},
            {"爵士", {3,2,1,2,-1,-1,0,1,2,3}},
            {"古典", {2,2,1,0,-1,-1,0,1,2,2}},
            {"民谣", {-1,0,1,2,0,2,2,1,2,1}},
            {"钢琴", {0,1,2,1,0,2,3,2,1,0}},
            {"原声吉他", {-3,-2,0,2,1,0,2,3,2,0}},
            {"金属", {3,4,1,-2,-3,1,3,4,2,1}},
            {"现场", {-2,0,1,2,2,2,1,2,1,0}},
            {"电影", {5,3,1,-1,0,1,3,2,2,1}},
            {"播客", {-7,-5,-2,0,1,2,4,2,-2,-4}},
            {"夜间聆听", {-4,-3,-1,0,1,2,1,-1,-3,-4}},
            {"小型扬声器", {-6,-3,3,2,0,-1,1,2,1,0}},
            {"温暖", {1,2,3,2,1,0,-1,-1,-2,-2}},
            {"清透", {-1,0,-1,-2,-1,0,2,3,2,3}}
        };

        json encode(const Settings& s) {
            return {{"preamp", s.preamp}, {"gain", std::vector<float>(s.gain.begin(), s.gain.begin() + s.bands)}};
        }

        bool decode(const json& data, Settings& s) {
            if (!data.is_object() || !data.contains("gain") || !data["gain"].is_array()) return false;
            const auto& gains = data["gain"];
            if (gains.empty() || gains.size() > 20 || gains.size() % 5) return false;
            auto db = [](const json& v) {
                return v.is_number() ? (float) std::clamp(v.get<double>(), -12.0, 12.0) : 0.0f;
            };
            s.bands = (int) gains.size();
            s.preamp = data.contains("preamp") ? db(data["preamp"]) : 0;
            for (int i = 0; i < s.bands; ++i) s.gain[i] = db(gains[i]);
            return true;
        }
    }

    Library& library() {
        static Library instance;
        return instance;
    }

    std::vector<std::string> Library::names() const {
        std::vector<std::string> result;
        for (const auto& [name, _] : saved) result.push_back(name);
        for (const auto& preset : presets) result.emplace_back(preset.name);
        return result;
    }

    bool Library::builtin(const std::string& name) const {
        for (const auto& preset : presets) if (name == preset.name) return true;
        return false;
    }

    bool Library::select(const std::string& name) {
        auto found = saved.find(name);
        if (found != saved.end()) {
            current = found->second;
        } else {
            if (!builtin(name)) return false;
            int bands = current.bands;
            current = {};
            for (const auto& preset : presets) {
                if (name != preset.name) continue;
                std::copy(preset.curve.begin(), preset.curve.end(), current.gain.begin());
                current.preamp = -*std::max_element(current.gain.begin(), current.gain.end());
                break;
            }
            Equalizer::resize(current, bands);
        }
        current.enabled = true;
        selected = name;
        return true;
    }

    void restore() {
        auto& lib = library();
        lib = {};
        const auto& data = Config::data();
        auto item = data.find("equalizer");
        if (item != data.end() && decode(*item, lib.current)) {
            const auto& eq = *item;
            lib.current.enabled = eq.contains("enabled") && eq["enabled"] == true;
            if (eq.contains("presets") && eq["presets"].is_object()) {
                for (const auto& [name, curve] : eq["presets"].items()) {
                    Settings s;
                    if (!name.empty() && !lib.builtin(name) && decode(curve, s)) lib.saved.emplace(name, s);
                }
            }
            lib.selected = eq.contains("selected") && eq["selected"].is_string() ? eq["selected"].get<std::string>() : "";
            if (!lib.saved.contains(lib.selected) && !lib.builtin(lib.selected)) lib.selected.clear();
        }
        AudioOutput::setEqualizer(lib.current);
    }

    bool save() {
        const auto& lib = library();
        auto data = encode(lib.current);
        data["enabled"] = lib.current.enabled;
        data["selected"] = lib.selected;
        for (const auto& [name, s] : lib.saved) data["presets"][name] = encode(s);
        Config::data()["equalizer"] = std::move(data);
        return Config::save();
    }
}
