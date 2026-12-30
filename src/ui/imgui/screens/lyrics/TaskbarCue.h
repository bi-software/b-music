#pragma once

#include "app/music/Lyrics.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string>
#include <vector>

namespace TaskbarLyrics {

    struct Cue {
        const Lyrics::Line* line = nullptr;
        const Lyrics::Line* preview = nullptr;
        int span = 0;
    };

    class Timeline {
        std::vector<size_t> entries;
        std::int64_t song = 0;
        unsigned revision = 0;
        bool loaded = false;

    public:
        Cue at(std::int64_t id, unsigned version, const std::vector<Lyrics::Line>& lines, double ms) {
            if (!loaded || id != song || version != revision) {
                entries.clear();
                for (size_t i = 0; i < lines.size(); ++i) {
                    const auto& line = lines[i];
                    if (line.credit || line.interlude || line.text.find_first_not_of(" \t\r\n") == std::string::npos) {
                        continue;
                    }
                    entries.push_back(i);
                }
                song = id;
                revision = version;
                loaded = true;
            }
            if (entries.empty()) {
                return {};
            }

            // Hold the first or most recent sung line through intros, interludes and outros.
            auto next = std::upper_bound(entries.begin(), entries.end(), ms, [&](double time, size_t index) {
                return time < lines[index].start;
            });
            if (next == entries.begin()) {
                ++next;
            }
            const auto& line = lines[*std::prev(next)];
            const auto* following = next == entries.end() ? nullptr : &lines[*next];
            int span = line.duration > 0 ? line.duration : following ? following->start - line.start : 5000;
            return {&line, line.translation.empty() ? following : nullptr, span};
        }
    };
}
