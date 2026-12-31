#include "app/music/SearchBackfill.h"
#include "app/music/PlaybackSource.h"
#include "app/music/SongRights.h"
#include "app/player/Player.h"

#include <core/unblock/unblock.hpp>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <map>
#include <mutex>
#include <set>
#include <string_view>
#include <utility>

namespace SearchBackfill {

    namespace {
        using Clock = std::chrono::steady_clock;
        using b_music_base_ncm::MusicDetail;
        using b_music_base_ncm::unblock::BodianCandidate;

        constexpr size_t ARTIST_LIMIT = 2;
        constexpr size_t CACHE_LIMIT = 16;
        constexpr int PAGE_SIZE = 200;
        constexpr int PAGE_LIMIT = 3;
        constexpr auto KEEP = std::chrono::hours(6);

        struct Catalog {
            std::int64_t artist = 0;
            std::vector<MusicDetail> songs;
            int pages = 0;
            bool complete = false;
            Clock::time_point at;
        };

        std::mutex lock;
        std::map<std::string, Catalog> catalogs;

        bool ascii(const std::string& text) {
            return std::all_of(text.begin(), text.end(), [](char c) { return (unsigned char) c < 0x80; });
        }

        std::string leadArtist(const std::string& artists) {
            size_t end = artists.size();
            for (std::string_view mark : {"&", "、", "/", ";"}) {
                end = std::min(end, artists.find(mark));
            }
            std::string name = artists.substr(0, end);
            while (!name.empty() && name.back() == ' ') {
                name.pop_back();
            }
            return name;
        }

        bool sungBy(const MusicDetail& song, const std::string& artist) {
            return std::find(song.singers.begin(), song.singers.end(), artist) != song.singers.end();
        }

        const MusicDetail* closest(const std::vector<MusicDetail>& songs, const BodianCandidate& wanted) {
            const MusicDetail* best = nullptr;
            std::pair<int, std::int64_t> score;
            for (const MusicDetail& song : songs) {
                int rank = b_music_base_ncm::unblock::bodian_match_rank(song, wanted);
                if (rank < 0) {
                    continue;
                }
                std::pair<int, std::int64_t> next{rank, std::llabs(song.duration - wanted.duration_ms)};
                if (best == nullptr || next < score) {
                    best = &song;
                    score = next;
                }
            }
            return best;
        }

        Catalog cached(const std::string& artist) {
            std::lock_guard guard(lock);
            auto found = catalogs.find(artist);
            if (found == catalogs.end() || Clock::now() - found->second.at > KEEP) {
                return {};
            }
            return found->second;
        }

        void remember(const std::string& artist, const Catalog& catalog) {
            std::lock_guard guard(lock);
            catalogs[artist] = catalog;
            if (catalogs.size() > CACHE_LIMIT) {
                catalogs.erase(std::min_element(catalogs.begin(), catalogs.end(), [](const auto& a, const auto& b) {
                    return a.second.at < b.second.at;
                }));
            }
        }

        std::int64_t artistId(MusicApi::Client& client, const std::string& name) {
            auto found = client.search_typed(name, b_music_base_ncm::SearchType::Artist, 5);
            if (!found) {
                return -1;
            }
            for (const auto& artist : found->artists) {
                if (artist.name == name) {
                    return artist.id;
                }
            }
            for (const auto& artist : found->artists) {
                MusicDetail probe;
                probe.name = name;
                probe.singers = {artist.name};
                if (b_music_base_ncm::unblock::bodian_match_rank(probe, {1, name, name, 0}) == 0) {
                    return artist.id;
                }
            }
            return 0;
        }

        bool grow(MusicApi::Client& client, const std::string& name, Catalog& catalog) {
            if (catalog.artist == 0) {
                catalog.artist = artistId(client, name);
                catalog.at = Clock::now();
                if (catalog.artist < 0) {
                    catalog.artist = 0;
                    return false;
                }
                if (catalog.artist == 0) {
                    catalog.complete = true;
                    remember(name, catalog);
                    return false;
                }
            }
            auto page = client.get_artist_songs(catalog.artist, "hot", PAGE_SIZE, catalog.pages * PAGE_SIZE);
            if (!page || !page->is_success) {
                return false;
            }
            bool removed = std::any_of(page->songs.begin(), page->songs.end(),
                                       [](const MusicDetail& song) { return song.no_copyright; });
            catalog.pages++;
            catalog.complete = !page->more || page->songs.empty() || !removed || catalog.pages >= PAGE_LIMIT;
            catalog.songs.insert(catalog.songs.end(), std::make_move_iterator(page->songs.begin()),
                                 std::make_move_iterator(page->songs.end()));
            remember(name, catalog);
            return true;
        }

        std::vector<Match> search(MusicApi::Client& client, const std::string& words,
                                  const std::vector<MusicDetail>& shown, size_t limit,
                                  const std::function<bool()>& alive) {
            std::vector<Match> out;
            auto found = b_music_base_ncm::unblock::bodian_lookup(client.http(), words);
            if (!found || !alive()) {
                return out;
            }
            if (found->size() > limit) {
                found->resize(limit);
            }
            std::vector<std::pair<std::string, std::vector<size_t>>> artists;
            std::set<std::pair<std::string, std::string>> seen;
            for (size_t i = 0; i < found->size(); i++) {
                const BodianCandidate& song = (*found)[i];
                std::string artist = leadArtist(song.artist);
                if (artist.empty() || !seen.emplace(artist, song.name).second) {
                    continue;
                }
                bool present = std::any_of(shown.begin(), shown.end(), [&](const MusicDetail& item) {
                    return sungBy(item, artist) && b_music_base_ncm::unblock::bodian_match_rank(item, song) >= 0;
                });
                if (present) {
                    continue;
                }
                auto group = std::find_if(artists.begin(), artists.end(),
                                          [&](const auto& item) { return item.first == artist; });
                if (group == artists.end()) {
                    if (artists.size() >= ARTIST_LIMIT) {
                        continue;
                    }
                    group = artists.insert(artists.end(), {artist, {}});
                }
                group->second.push_back(i);
            }

            std::set<std::int64_t> taken;
            for (const MusicDetail& song : shown) {
                taken.insert(song.song_id);
            }
            for (const auto& [artist, wanted] : artists) {
                Catalog catalog = cached(artist);
                auto missing = [&] {
                    return std::any_of(wanted.begin(), wanted.end(),
                                       [&](size_t i) { return closest(catalog.songs, (*found)[i]) == nullptr; });
                };
                while (!catalog.complete && missing()) {
                    if (!alive()) {
                        return {};
                    }
                    if (!grow(client, artist, catalog)) {
                        break;
                    }
                }
                for (size_t i : wanted) {
                    const MusicDetail* song = closest(catalog.songs, (*found)[i]);
                    if (song != nullptr && song->no_copyright && taken.insert(song->song_id).second) {
                        out.push_back({i, *song});
                    }
                }
            }
            std::sort(out.begin(), out.end(), [](const Match& a, const Match& b) { return a.rank < b.rank; });
            return out;
        }
    }

    bool enabled() {
        return SongRights::unblock() && Player::sourceOptions().allows("bodian");
    }

    std::vector<Match> find(MusicApi::Client& client, const std::string& words, const std::vector<MusicDetail>& shown,
                            size_t limit, const std::function<bool()>& alive) {
        auto out = search(client, words, shown, limit, alive);
        if (!out.empty() || !ascii(words) || !alive()) {
            return out;
        }
        auto tips = b_music_base_ncm::unblock::bodian_suggest(client.http(), words);
        if (!tips || tips->empty() || ascii(tips->front()) || !alive()) {
            return out;
        }
        return search(client, tips->front(), shown, limit, alive);
    }
}
