#pragma once

#include "app/music/MusicSearch.h"

#include <cstdint>
#include <string>
#include <vector>

namespace Artists {

    enum class SongSort { Hot, Time };

    struct Detail {
        std::int64_t id = 0;
        std::string name;
        std::string alias;
        std::string avatar;
        std::string cover;
        std::string brief;
        std::string identity;
        int songCount = 0;
        int albumCount = 0;
        int mvCount = 0;
        std::int64_t userId = 0;
        bool followed = false;
        bool loading = false;
        bool loaded = false;
        std::string problem;
    };

    struct SongList {
        std::vector<MusicSearch::Song> items;
        int offset = 0;
        int total = 0;
        bool more = true;
        bool loading = false;
        std::string problem;
    };

    struct AlbumList {
        std::vector<MusicSearch::Album> items;
        int offset = 0;
        bool more = true;
        bool loading = false;
        std::string problem;
    };

    struct MvList {
        std::vector<MusicSearch::Mv> items;
        int offset = 0;
        bool more = true;
        bool loading = false;
        std::string problem;
    };

    struct Similar {
        std::vector<MusicSearch::Artist> items;
        bool loading = false;
        bool loaded = false;
        std::string problem;
    };

    const Detail& get(std::int64_t id);
    void open(std::int64_t id);
    const SongList& songs(std::int64_t id, SongSort sort);
    void moreSongs(std::int64_t id, SongSort sort);
    const AlbumList& albums(std::int64_t id);
    void moreAlbums(std::int64_t id);
    const MvList& mvs(std::int64_t id);
    void moreMvs(std::int64_t id);
    const Similar& similar(std::int64_t id);
    void retrySimilar(std::int64_t id);
    void follow(std::int64_t id, bool on);
    void clear();
}
