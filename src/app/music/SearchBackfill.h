#pragma once

#include "app/music/MusicApi.h"

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

namespace SearchBackfill {

    struct Match {
        size_t rank = 0;
        b_music_base_ncm::MusicDetail song;
    };

    bool enabled();
    std::vector<Match> find(MusicApi::Client& client, const std::string& words,
                            const std::vector<b_music_base_ncm::MusicDetail>& shown, size_t limit,
                            const std::function<bool()>& alive);
}
