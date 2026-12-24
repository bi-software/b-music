#pragma once

#include "app/music/MusicSearch.h"

#include <cstdint>
#include <string>
#include <vector>

namespace Users {

    struct Detail {
        std::int64_t id = 0;
        std::string nickname;
        std::string avatar;
        std::string background;
        std::string signature;
        int level = 0;
        int gender = 0;
        std::int64_t birthday = 0;
        int province = 0;
        int city = 0;
        int follows = 0;
        int fans = 0;
        int playlistCount = 0;
        std::int64_t listened = 0;
        std::int64_t artistId = 0;
        bool followed = false;
        bool loading = false;
        bool loaded = false;
        std::string problem;
    };

    struct PlaylistList {
        std::vector<MusicSearch::Playlist> created;
        std::vector<MusicSearch::Playlist> collected;
        int offset = 0;
        bool more = true;
        bool loading = false;
        std::string problem;
    };

    struct Record {
        std::vector<MusicSearch::Song> songs;
        std::vector<int> counts;
        bool loading = false;
        bool loaded = false;
        std::string problem;
    };

    struct People {
        std::vector<MusicSearch::User> items;
        std::int64_t lastTime = 0;
        int offset = 0;
        bool more = true;
        bool loading = false;
        std::string problem;
    };

    const Detail& get(std::int64_t id);
    void open(std::int64_t id);
    const PlaylistList& playlists(std::int64_t id);
    void morePlaylists(std::int64_t id);
    const People& follows(std::int64_t id);
    void moreFollows(std::int64_t id);
    const People& fans(std::int64_t id);
    void moreFans(std::int64_t id);
    void follow(std::int64_t id, bool on);
    const Record& record(std::int64_t id, bool week);
    void reloadRecord(std::int64_t id, bool week);
    void clear();
}
