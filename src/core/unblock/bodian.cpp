#include <core/client/json_helpers.hpp>
#include <core/crypto/crypto.hpp>
#include <core/unblock/unblock.hpp>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <initializer_list>
#include <utility>

namespace b_music_base_ncm::unblock {

namespace {

using detail::j_i64;
using detail::j_int;
using detail::j_str;

constexpr long kConnectTimeoutMs = 5000;
constexpr long kReadTimeoutMs = 8000;
constexpr long kSuggestTimeoutMs = 2000;
constexpr std::int64_t kDurationToleranceMs = 5000;

struct Quality {
  std::string_view bitrate;
  std::string_view level;
};

constexpr std::array<Quality, 3> kQualities = {{{"2000kflac", "lossless"},
                                                {"320kmp3", "exhigh"},
                                                {"128kmp3", "standard"}}};

std::string normalize(std::string_view text) {
  std::string out;
  for (const char c : text) {
    const auto byte = static_cast<unsigned char>(c);
    if (byte >= 0x80 || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z')) {
      out.push_back(c);
    } else if (c >= 'A' && c <= 'Z') {
      out.push_back(static_cast<char>(c - 'A' + 'a'));
    }
  }
  return out;
}

std::string base_title(std::string_view text) {
  std::size_t end = text.size();
  for (const std::string_view mark : {"(", "（", "[", "【"}) {
    const auto at = text.find(mark);
    if (at != std::string_view::npos && at > 0) {
      end = std::min(end, at);
    }
  }
  return normalize(text.substr(0, end));
}

bool instrumental(std::string_view text) {
  const std::string name = normalize(text);
  for (const std::string_view mark :
       {"伴奏", "纯音乐", "instrumental", "karaoke"}) {
    if (name.find(mark) != std::string::npos) {
      return true;
    }
  }
  return false;
}

bool same_artist(const MusicDetail &song, std::string_view artist) {
  if (song.singers.empty()) {
    return true;
  }
  const std::string found = normalize(artist);
  return !found.empty() &&
         std::any_of(song.singers.begin(), song.singers.end(),
                     [&](const std::string &singer) {
                       const std::string wanted = normalize(singer);
                       return !wanted.empty() &&
                              (found.find(wanted) != std::string::npos ||
                               wanted.find(found) != std::string::npos);
                     });
}

std::vector<std::pair<std::string, std::string>> search_headers() {
  return {{"User-Agent", "Dart/3.3 (dart:io)"},
          {"plat", "win"},
          {"api-ver", "application/json"},
          {"channel", "W1"},
          {"brand", "Windows 11"},
          {"net", "wifi"},
          {"content-type", "application/json"},
          {"ver", "1.1.5"},
          {"svrver", "13"},
          {"devid", "0"},
          {"qimei36", "0"}};
}

std::size_t first_quality(std::string_view level) {
  if (level == "standard") {
    return 2;
  }
  return level == "higher" || level == "exhigh" ? 1 : 0;
}

}

int bodian_match_rank(const MusicDetail &song,
                      const BodianCandidate &candidate) {
  if (instrumental(candidate.name) != instrumental(song.name) ||
      !same_artist(song, candidate.artist)) {
    return -1;
  }
  if (song.duration > 0 && candidate.duration_ms > 0 &&
      std::llabs(candidate.duration_ms - song.duration) >
          kDurationToleranceMs) {
    return -1;
  }
  if (normalize(candidate.name) == normalize(song.name)) {
    return 0;
  }
  const std::string base = base_title(song.name);
  return !base.empty() && base_title(candidate.name) == base ? 1 : -1;
}

Result<std::vector<BodianCandidate>> bodian_lookup(HttpClient &http,
                                                   std::string_view keyword) {
  if (keyword.empty()) {
    return make_error(Errc::InvalidArgument, "Keyword is empty");
  }
  BMN_TRY_ASSIGN(
      const auto resp,
      http.raw_request(HttpMethod::Get,
                       "https://bd-api.kuwo.cn/api/search/music/"
                       "list?pn=0&rn=20&correct=1&uid=-1&token=&keyword=" +
                           crypto::url_encode(keyword),
                       {}, search_headers(), false, kConnectTimeoutMs,
                       kReadTimeoutMs));
  const auto doc = nlohmann::json::parse(resp.body, nullptr, false);
  if (!doc.is_object() || !doc.contains("data") || !doc["data"].is_object() ||
      !doc["data"].contains("resultList") ||
      !doc["data"]["resultList"].is_array()) {
    return make_error(Errc::JsonParseError, "Invalid Bodian search response");
  }
  std::vector<BodianCandidate> out;
  for (const auto &item : doc["data"]["resultList"]) {
    if (!item.is_object()) {
      continue;
    }
    BodianCandidate cand{};
    cand.id = j_i64(item, "id");
    cand.name = j_str(item, "name");
    cand.artist = j_str(item, "artist");
    cand.duration_ms = j_i64(item, "duration") * 1000;
    if (cand.id > 0 && !cand.name.empty()) {
      out.push_back(std::move(cand));
    }
  }
  return out;
}

Result<std::vector<std::string>> bodian_suggest(HttpClient &http,
                                                std::string_view keyword) {
  BMN_TRY_ASSIGN(
      const auto resp,
      http.raw_request(HttpMethod::Get,
                       "https://bd-api.kuwo.cn/api/search/tip/list?keyword=" +
                           crypto::url_encode(keyword),
                       {}, search_headers(), false, kSuggestTimeoutMs,
                       kSuggestTimeoutMs));
  const auto doc = nlohmann::json::parse(resp.body, nullptr, false);
  if (!doc.is_object() || !doc.contains("data") || !doc["data"].is_object()) {
    return make_error(Errc::JsonParseError, "Invalid Bodian suggest response");
  }
  return detail::j_str_array(doc["data"], "resultList");
}

Result<std::vector<BodianCandidate>> bodian_search(HttpClient &http,
                                                   const MusicDetail &song) {
  if (song.name.empty()) {
    return make_error(Errc::InvalidArgument, "Song name is empty");
  }
  std::string keyword = song.name;
  if (!song.singers.empty()) {
    keyword += " " + song.singers.front();
  }
  BMN_TRY_ASSIGN(auto found, bodian_lookup(http, keyword));
  std::vector<BodianCandidate> out;
  for (const int rank : {0, 1}) {
    for (const auto &cand : found) {
      if (bodian_match_rank(song, cand) == rank) {
        out.push_back(cand);
      }
    }
  }
  if (out.empty()) {
    return make_error(Errc::NotFound, "No matching Bodian song");
  }
  return out;
}

Result<PlayUrlInfo> bodian_track(HttpClient &http,
                                 const BodianCandidate &candidate,
                                 std::string_view level) {
  const std::vector<std::pair<std::string, std::string>> headers = {
      {"User-Agent", "Dart/2.19 (dart:io)"},
      {"plat", "ar"},
      {"channel", "aliopen"}};
  for (std::size_t i = first_quality(level); i < kQualities.size(); ++i) {
    const std::string url = "https://mobi.kuwo.cn/mobi.s?f=web&user=0&source="
                            "kwplayerhd_ar_4.3.0.8_tianbao_T1A_qirui.apk&type="
                            "convert_url_with_sign&br=" +
                            std::string(kQualities[i].bitrate) +
                            "&rid=" + std::to_string(candidate.id);
    BMN_TRY_ASSIGN(const auto resp,
                   http.raw_request(HttpMethod::Get, url, {}, headers, false,
                                    kConnectTimeoutMs, kReadTimeoutMs));
    const auto doc = nlohmann::json::parse(resp.body, nullptr, false);
    if (!doc.is_object() || !doc.contains("data") || !doc["data"].is_object()) {
      continue;
    }
    const auto &data = doc["data"];
    const std::string format = j_str(data, "format");
    const std::int64_t duration = j_i64(data, "duration") * 1000;
    PlayUrlInfo info{};
    info.url = j_str(data, "url");
    if (!info.url.starts_with("http") ||
        (format != "mp3" && format != "flac" && format != "aac")) {
      continue;
    }
    if (duration > 0 && candidate.duration_ms > 0 &&
        duration + kDurationToleranceMs < candidate.duration_ms) {
      continue;
    }
    info.code = 200;
    info.br = j_int(data, "bitrate") * 1000;
    info.type = format == "aac" ? "m4a" : format;
    info.encode_type = format;
    info.level = format == "flac"     ? "lossless"
                 : info.br >= 320'000 ? "exhigh"
                                      : "standard";
    info.source = "bodian";
    return info;
  }
  return make_error(Errc::NotFound, "No playable Bodian URL");
}

Result<PlayUrlInfo> bodian_match(HttpClient &http, const MusicDetail &song,
                                 std::string_view level) {
  BMN_TRY_ASSIGN(const auto candidates, bodian_search(http, song));
  Error last = make_error(Errc::NotFound, "No playable Bodian URL");
  for (std::size_t i = 0; i < std::min<std::size_t>(candidates.size(), 2);
       ++i) {
    auto found = bodian_track(http, candidates[i], level);
    if (found) {
      found->id = song.song_id;
      return found;
    }
    last = found.error();
  }
  return last;
}

}
