#include "app/player/DiscordRpc.h"
#include "app/player/Player.h"
#include "app/system/AppInfo.h"
#include "app/system/Config.h"
#include "app/system/Json.h"

#include <nlohmann/json.hpp>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <deque>
#ifdef BMS_RPC_TEST_LOG
#include <fstream>
#endif
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace DiscordRpc {

    namespace {
        using Clock = std::chrono::steady_clock;

        constexpr std::string_view BUILTIN_APP_ID = "1586733346099040431";
        constexpr const char* APP_ICON_KEY = "logo";
        constexpr const char* APP_REPO_URL = "https://github.com/bi-software/b-music";

        constexpr const char* KEY_ENABLED = "discordRpcEnabled";
        constexpr const char* KEY_USE_CUSTOM_APP = "discordRpcUseCustomApplication";
        constexpr const char* KEY_CUSTOM_APP_ID = "discordRpcCustomApplicationId";
        constexpr const char* KEY_DISPLAY = "discordRpcDisplay";
        constexpr const char* KEY_SHOW_PAUSED = "discordRpcShowPaused";
        constexpr const char* KEY_SHOW_BUTTON = "discordRpcShowButton";

        constexpr std::uint32_t OP_HANDSHAKE = 0;
        constexpr std::uint32_t OP_FRAME = 1;
        constexpr std::uint32_t OP_CLOSE = 2;
        constexpr std::uint32_t OP_PING = 3;
        constexpr std::uint32_t OP_PONG = 4;

        constexpr std::uint32_t MAX_FRAME_BYTES = 64u * 1024u;
        constexpr auto RETRY_INTERVAL = std::chrono::seconds(5);
        constexpr auto MIN_UPDATE_INTERVAL = std::chrono::milliseconds(1000);
        constexpr auto DEBOUNCE_DELAY = std::chrono::milliseconds(350);
        constexpr auto BURST_DEBOUNCE_DELAY = std::chrono::milliseconds(2500);
        constexpr auto LOADING_DELAY = std::chrono::milliseconds(1200);
        constexpr auto CLEAR_POLL_INTERVAL = std::chrono::milliseconds(10);
        constexpr auto CLEAR_TIMEOUT = std::chrono::seconds(5);
        constexpr auto IPC_POLL_INTERVAL = std::chrono::milliseconds(500);
        // Leave one of Discord's five updates per 20 seconds available to clear the activity.
        constexpr size_t MAX_VISIBLE_UPDATES = 4;
        constexpr auto ACTIVITY_WINDOW = std::chrono::milliseconds(20500);
        constexpr auto HANDSHAKE_TIMEOUT = std::chrono::milliseconds(2500);
        constexpr auto CONNECT_TIMEOUT = std::chrono::milliseconds(500);
        constexpr auto WRITE_TIMEOUT = std::chrono::milliseconds(500);
        constexpr double DRIFT_THRESHOLD_SECONDS = 2.5;

        struct TrackSnapshot {
            bool hasSong = false;
            std::int64_t songId = 0;
            std::string file;
            std::string title;
            std::string artists;
            std::string album;
            std::string cover;
            bool playing = false;
            double position = 0.0;
            double duration = 0.0;
            double speed = 1.0;
            std::uint64_t seeks = 0;
            Clock::time_point sampledAt{};

            bool visible(bool showPaused) const {
                return hasSong && (playing || showPaused);
            }

            bool sameSong(const TrackSnapshot& other) const {
                if (!file.empty() || !other.file.empty()) {
                    return file == other.file;
                }
                return songId == other.songId && (songId > 0 || (title == other.title && artists == other.artists));
            }
        };

        std::mutex stateLock;
        std::condition_variable wake;
        std::thread worker;
        std::atomic<bool> running{false};
        bool stopping = false;

        bool rpcEnabled = false;
        bool rpcUseCustomApp = false;
        std::string rpcCustomAppId;
        DisplayMode rpcDisplay = DisplayMode::Song;
        bool rpcShowPaused = true;
        bool rpcShowButton = true;

        Status currentStatus = Status::Disabled;
        std::string connectedUser;

        TrackSnapshot desired;
        std::uint64_t desiredVersion = 0;
        Clock::time_point desiredChangedAt{};
        std::uint64_t configVersion = 0;

        bool refreshSnapshotLocked() {
            const auto state = Player::state();
            const auto* song = state == Player::State::Loading ? nullptr : Player::current();
            const auto now = Clock::now();
            if (!song) {
                if (!desired.hasSong) {
                    return false;
                }
                desired = {};
            } else {
                bool playing = state == Player::State::Playing;
                double pos = std::max(0.0, Player::position());
                double dur = Player::duration();
                if (dur <= 0.5 && song->durationMs > 0) {
                    dur = (double) song->durationMs / 1000.0;
                }
                double speed = Player::speed();
                auto seeks = Player::seeks();
                double elapsed = std::chrono::duration<double>(now - desired.sampledAt).count();
                double expected = desired.position + elapsed * desired.speed;
                bool sameTrack = desired.hasSong && desired.songId == song->id && desired.file == song->file &&
                        desired.title == song->name && desired.artists == song->artists && desired.album == song->album &&
                        desired.cover == song->cover;
                bool timingChanged = desired.seeks != seeks || std::fabs(dur - desired.duration) > 1.0 ||
                        std::fabs(speed - desired.speed) > 1e-4 ||
                        (playing && std::fabs(pos - expected) > DRIFT_THRESHOLD_SECONDS);
                if (sameTrack && desired.playing == playing && !timingChanged) {
                    return false;
                }
                desired.hasSong = true;
                desired.songId = song->id;
                desired.file = song->file;
                desired.title = song->name;
                desired.artists = song->artists;
                desired.album = song->album;
                desired.cover = song->cover;
                desired.playing = playing;
                desired.position = pos;
                desired.duration = dur;
                desired.speed = speed;
                desired.seeks = seeks;
                desired.sampledAt = now;
            }
            desiredVersion++;
            desiredChangedAt = now;
            return true;
        }

        bool validApplicationId(std::string_view id) {
            if (id.empty() || id.front() == '0') {
                return false;
            }
            std::uint64_t value;
            const char* end = id.data() + id.size();
            auto result = std::from_chars(id.data(), end, value);
            return result.ec == std::errc{} && result.ptr == end;
        }

        std::string_view applicationIdLocked() {
            return rpcUseCustomApp ? std::string_view(rpcCustomAppId) : BUILTIN_APP_ID;
        }

        DisplayMode parseDisplayMode(const std::string& value) {
            if (value == "artist") {
                return DisplayMode::Artist;
            }
            if (value == "app") {
                return DisplayMode::App;
            }
            return DisplayMode::Song;
        }

        const char* displayModeKey(DisplayMode mode) {
            switch (mode) {
                case DisplayMode::Artist: return "artist";
                case DisplayMode::App: return "app";
                case DisplayMode::Song:
                default: return "song";
            }
        }

        int statusDisplayType(DisplayMode mode) {
            switch (mode) {
                case DisplayMode::App: return 0;
                case DisplayMode::Artist: return 1;
                case DisplayMode::Song:
                default: return 2;
            }
        }

        size_t utf8Codepoints(const std::string& text) {
            size_t count = 0;
            for (unsigned char c : text) {
                if ((c & 0xC0u) != 0x80u) {
                    count++;
                }
            }
            return count;
        }

        std::string truncateUtf8(const std::string& text, size_t maxBytes) {
            if (text.size() <= maxBytes) {
                return text;
            }
            if (maxBytes <= 3) {
                return text.substr(0, maxBytes);
            }
            size_t limit = maxBytes - 3;
            size_t i = 0;
            size_t lastBoundary = 0;
            while (i < text.size()) {
                unsigned char c = (unsigned char) text[i];
                size_t step = 1;
                if ((c & 0x80u) == 0) {
                    step = 1;
                } else if ((c & 0xE0u) == 0xC0u) {
                    step = 2;
                } else if ((c & 0xF0u) == 0xE0u) {
                    step = 3;
                } else if ((c & 0xF8u) == 0xF0u) {
                    step = 4;
                }
                if (i + step > limit) {
                    break;
                }
                i += step;
                lastBoundary = i;
            }
            return text.substr(0, lastBoundary) + "...";
        }

        std::string fitDiscordField(const std::string& text, size_t maxBytes = 128) {
            if (text.empty()) {
                return {};
            }
            std::string out = truncateUtf8(text, maxBytes);
            if (utf8Codepoints(out) < 2) {
                out += "\xE2\x80\x8B";
            }
            return out;
        }

        std::string normalizeCoverUrl(const std::string& raw) {
            if (raw.empty()) {
                return {};
            }
            std::string url = raw;
            if (url.rfind("http://", 0) == 0) {
                url.replace(0, 7, "https://");
            }
            if (url.rfind("https://", 0) != 0) {
                return {};
            }
            if (url.find("music.126.net/") != std::string::npos && url.find('?') == std::string::npos) {
                url += "?param=512y512";
            }
            if (url.size() > 256) {
                return {};
            }
            return url;
        }

        std::uint32_t currentPid() {
#ifdef _WIN32
            return (std::uint32_t) GetCurrentProcessId();
#else
            return (std::uint32_t) getpid();
#endif
        }

        std::int64_t currentEpochSeconds() {
            return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch())
                    .count();
        }

        void writeLe32(std::uint8_t* dst, std::uint32_t value) {
            dst[0] = (std::uint8_t) (value & 0xFFu);
            dst[1] = (std::uint8_t) ((value >> 8) & 0xFFu);
            dst[2] = (std::uint8_t) ((value >> 16) & 0xFFu);
            dst[3] = (std::uint8_t) ((value >> 24) & 0xFFu);
        }

        std::uint32_t readLe32(const std::uint8_t* src) {
            return (std::uint32_t) src[0] | ((std::uint32_t) src[1] << 8) | ((std::uint32_t) src[2] << 16) |
                    ((std::uint32_t) src[3] << 24);
        }

        class IpcPipe {
        public:
            ~IpcPipe() {
                close();
            }

            bool isOpen() const {
#ifdef _WIN32
                return handle != INVALID_HANDLE_VALUE;
#else
                return fd >= 0;
#endif
            }

            bool connect() {
                close();
#ifdef _WIN32
                for (int i = 0; i < 10 && running; i++) {
                    std::string path = "\\\\.\\pipe\\discord-ipc-" + std::to_string(i);
                    auto openPipe = [&] {
                        return CreateFileA(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                           FILE_FLAG_OVERLAPPED, nullptr);
                    };
                    HANDLE h = openPipe();
                    if (h == INVALID_HANDLE_VALUE && GetLastError() == ERROR_PIPE_BUSY &&
                        WaitNamedPipeA(path.c_str(), 100)) {
                        h = openPipe();
                    }
                    if (h != INVALID_HANDLE_VALUE) {
                        ioEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
                        if (!ioEvent) {
                            CloseHandle(h);
                            return false;
                        }
                        DWORD mode = PIPE_READMODE_BYTE;
                        SetNamedPipeHandleState(h, &mode, nullptr, nullptr);
                        handle = h;
                        return true;
                    }
                }
                return false;
#else
                std::vector<std::string> roots;
                for (const char* env : {"XDG_RUNTIME_DIR", "TMPDIR", "TMP", "TEMP"}) {
                    const char* value = std::getenv(env);
                    if (value != nullptr && value[0] != '\0') {
                        std::string dir(value);
                        while (dir.size() > 1 && dir.back() == '/') {
                            dir.pop_back();
                        }
                        if (std::find(roots.begin(), roots.end(), dir) == roots.end()) {
                            roots.push_back(dir);
                        }
                    }
                }
                if (std::find(roots.begin(), roots.end(), "/tmp") == roots.end()) {
                    roots.emplace_back("/tmp");
                }
                std::vector<std::string> dirs;
                for (const std::string& root : roots) {
                    dirs.push_back(root);
                    dirs.push_back(root + "/app/com.discordapp.Discord");
                    dirs.push_back(root + "/snap.discord");
                }
                const auto deadline = Clock::now() + CONNECT_TIMEOUT;
                for (const std::string& dir : dirs) {
                    for (int i = 0; i < 10; i++) {
                        if (!running || Clock::now() >= deadline) {
                            return false;
                        }
                        std::string path = dir + "/discord-ipc-" + std::to_string(i);
                        if (path.size() >= sizeof(sockaddr_un::sun_path)) {
                            continue;
                        }
                        int sock = ::socket(AF_UNIX, SOCK_STREAM, 0);
                        if (sock < 0) {
                            continue;
                        }
                        sockaddr_un addr{};
                        addr.sun_family = AF_UNIX;
                        std::memcpy(addr.sun_path, path.c_str(), path.size() + 1);
                        if (connectUnix(sock, addr, deadline)) {
#ifdef SO_NOSIGPIPE
                            int one = 1;
                            setsockopt(sock, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
                            fd = sock;
                            return true;
                        }
                        ::close(sock);
                    }
                }
                return false;
#endif
            }

            void close() {
#ifdef _WIN32
                if (handle != INVALID_HANDLE_VALUE) {
                    CloseHandle(handle);
                    handle = INVALID_HANDLE_VALUE;
                    CloseHandle(ioEvent);
                    ioEvent = nullptr;
                }
#else
                if (fd >= 0) {
                    ::close(fd);
                    fd = -1;
                }
#endif
            }

            bool sendFrame(std::uint32_t opcode, const std::string& payload) {
                if (!isOpen() || payload.size() > MAX_FRAME_BYTES) {
                    return false;
                }
                std::vector<std::uint8_t> packet(8 + payload.size());
                writeLe32(packet.data(), opcode);
                writeLe32(packet.data() + 4, (std::uint32_t) payload.size());
                if (!payload.empty()) {
                    std::memcpy(packet.data() + 8, payload.data(), payload.size());
                }
                return writeAll(packet.data(), packet.size());
            }

            enum class ReadState { None, Frame, Broken };

            ReadState tryReadFrame(std::uint32_t& opcode, std::string& payload) {
                if (!isOpen()) {
                    return ReadState::Broken;
                }
#ifdef _WIN32
                DWORD available = 0;
                if (!PeekNamedPipe(handle, nullptr, 0, nullptr, &available, nullptr)) {
                    return ReadState::Broken;
                }
                if (available < 8) {
                    return ReadState::None;
                }
#else
                pollfd pfd{};
                pfd.fd = fd;
                pfd.events = POLLIN;
                int ready = ::poll(&pfd, 1, 0);
                if (ready < 0) {
                    return errno == EINTR ? ReadState::None : ReadState::Broken;
                }
                if (ready == 0) {
                    return ReadState::None;
                }
                if ((pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0 && (pfd.revents & POLLIN) == 0) {
                    return ReadState::Broken;
                }
#endif
                std::uint8_t header[8];
                if (!readExact(header, 8)) {
                    return ReadState::Broken;
                }
                opcode = readLe32(header);
                std::uint32_t length = readLe32(header + 4);
                if (length > MAX_FRAME_BYTES) {
                    return ReadState::Broken;
                }
                payload.resize(length);
                if (length > 0 && !readExact(reinterpret_cast<std::uint8_t*>(payload.data()), length)) {
                    return ReadState::Broken;
                }
                return ReadState::Frame;
            }

        private:
#ifdef _WIN32
            bool finishIo(OVERLAPPED& io, BOOL completed, DWORD& count, Clock::time_point deadline) {
                if (!completed) {
                    if (GetLastError() != ERROR_IO_PENDING) {
                        return false;
                    }
                    while (running && Clock::now() < deadline) {
                        DWORD result = WaitForSingleObject(io.hEvent, 25);
                        if (result == WAIT_OBJECT_0) {
                            return GetOverlappedResult(handle, &io, &count, FALSE) && count != 0;
                        }
                        if (result != WAIT_TIMEOUT) {
                            break;
                        }
                    }
                    CancelIoEx(handle, &io);
                    // The kernel may still reference the stack OVERLAPPED and the frame until cancellation completes.
                    GetOverlappedResult(handle, &io, &count, TRUE);
                    return false;
                }
                return GetOverlappedResult(handle, &io, &count, FALSE) && count != 0;
            }
#else
            static bool connectUnix(int sock, const sockaddr_un& addr, Clock::time_point deadline) {
                int flags = fcntl(sock, F_GETFL, 0);
                if (flags < 0 || fcntl(sock, F_SETFL, flags | O_NONBLOCK) < 0) {
                    return false;
                }
                if (::connect(sock, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == 0) {
                    return true;
                }
                // On Linux a full AF_UNIX queue returns EAGAIN with no pending connection.
                if (errno != EINPROGRESS) {
                    return false;
                }
                while (running) {
                    const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now());
                    if (left.count() <= 0) {
                        return false;
                    }
                    pollfd pfd{sock, POLLOUT, 0};
                    const auto wait = std::min(left, std::chrono::milliseconds(25));
                    int ready = ::poll(&pfd, 1, static_cast<int>(wait.count()));
                    if (ready == 0 || (ready < 0 && errno == EINTR)) {
                        continue;
                    }
                    if (ready < 0 || (pfd.revents & POLLOUT) == 0 ||
                        (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) {
                        return false;
                    }
                    int error = 0;
                    socklen_t size = sizeof(error);
                    return getsockopt(sock, SOL_SOCKET, SO_ERROR, &error, &size) == 0 && error == 0;
                }
                return false;
            }
#endif

            bool writeAll(const std::uint8_t* data, size_t size) {
                size_t sent = 0;
                auto deadline = Clock::now() + WRITE_TIMEOUT;
                while (sent < size) {
                    if (Clock::now() >= deadline) {
                        return false;
                    }
#ifdef _WIN32
                    OVERLAPPED io{};
                    io.hEvent = ioEvent;
                    DWORD written = 0;
                    BOOL completed = WriteFile(handle, data + sent, (DWORD) (size - sent), nullptr, &io);
                    if (!finishIo(io, completed, written, deadline)) {
                        return false;
                    }
                    sent += written;
#else
#ifdef MSG_NOSIGNAL
                    constexpr int sendFlags = MSG_NOSIGNAL;
#else
                    constexpr int sendFlags = 0;
#endif
                    ssize_t written = ::send(fd, data + sent, size - sent, sendFlags);
                    if (written < 0) {
                        if (errno == EINTR) {
                            continue;
                        }
                        if (errno == EAGAIN || errno == EWOULDBLOCK) {
                            pollfd pfd{fd, POLLOUT, 0};
                            if (!running || (::poll(&pfd, 1, 25) < 0 && errno != EINTR)) {
                                return false;
                            }
                            continue;
                        }
                        return false;
                    }
                    if (written == 0) {
                        return false;
                    }
                    sent += (size_t) written;
#endif
                }
                return true;
            }

            bool readExact(std::uint8_t* data, size_t size) {
                size_t got = 0;
                Clock::time_point deadline = Clock::now() + std::chrono::milliseconds(1500);
                while (got < size) {
                    if (!running || Clock::now() >= deadline) {
                        return false;
                    }
#ifdef _WIN32
                    OVERLAPPED io{};
                    io.hEvent = ioEvent;
                    DWORD readBytes = 0;
                    BOOL completed = ReadFile(handle, data + got, (DWORD) (size - got), nullptr, &io);
                    if (!finishIo(io, completed, readBytes, deadline)) {
                        return false;
                    }
                    got += readBytes;
#else
                    ssize_t readBytes = ::recv(fd, data + got, size - got, 0);
                    if (readBytes < 0) {
                        if (errno == EINTR) {
                            continue;
                        }
                        if (errno == EAGAIN || errno == EWOULDBLOCK) {
                            pollfd pfd{fd, POLLIN, 0};
                            if (::poll(&pfd, 1, 100) < 0 && errno != EINTR) {
                                return false;
                            }
                            continue;
                        }
                        return false;
                    }
                    if (readBytes == 0) {
                        return false;
                    }
                    got += (size_t) readBytes;
#endif
                }
                return true;
            }

#ifdef _WIN32
            HANDLE handle = INVALID_HANDLE_VALUE;
            HANDLE ioEvent = nullptr;
#else
            int fd = -1;
#endif
        };

        void setStatus(Status value, std::string user = {}) {
            std::lock_guard<std::mutex> guard(stateLock);
            currentStatus = value;
            connectedUser = std::move(user);
        }

        std::string buildActivityFrame(const TrackSnapshot& snap, DisplayMode display, bool showPaused, bool withButton,
                                       const std::string& nonce) {
            nlohmann::json args;
            args["pid"] = currentPid();

            if (!snap.visible(showPaused)) {
                args["activity"] = nullptr;
            } else {
                nlohmann::json activity;
                activity["type"] = 2;
                activity["status_display_type"] = statusDisplayType(display);

                std::string details = fitDiscordField(snap.title.empty() ? AppInfo::NAME : snap.title);
                std::string stateText = snap.artists;
                if (!snap.playing) {
                    stateText = stateText.empty() ? "已暂停" : (stateText + " · 已暂停");
                }
                std::string state = fitDiscordField(stateText.empty() ? AppInfo::NAME : stateText);

                activity["details"] = details;
                activity["state"] = state;

                if (snap.playing) {
                    double rate = snap.speed > 0.01 ? snap.speed : 1.0;
                    double elapsedSinceSample =
                            std::max(0.0, std::chrono::duration<double>(Clock::now() - snap.sampledAt).count());
                    double currentPos = std::max(0.0, snap.position + elapsedSinceSample * rate);
                    std::int64_t nowEpoch = currentEpochSeconds();
                    std::int64_t startEpoch = nowEpoch - (std::int64_t) std::llround(currentPos / rate);
                    nlohmann::json timestamps;
                    timestamps["start"] = startEpoch;
                    if (snap.duration > 0.5) {
                        std::int64_t totalReal = (std::int64_t) std::llround(snap.duration / rate);
                        std::int64_t endEpoch = startEpoch + std::max<std::int64_t>(1, totalReal);
                        if (endEpoch > nowEpoch) {
                            timestamps["end"] = endEpoch;
                        }
                    }
                    activity["timestamps"] = std::move(timestamps);
                }

                std::string coverUrl = normalizeCoverUrl(snap.cover);
                std::string albumText = fitDiscordField(snap.album.empty() ? AppInfo::NAME : snap.album);
                nlohmann::json assets;
                if (!coverUrl.empty()) {
                    assets["large_image"] = coverUrl;
                    assets["large_text"] = albumText;
                    assets["small_image"] = APP_ICON_KEY;
                    assets["small_text"] = snap.playing ? AppInfo::NAME : "已暂停";
                } else {
                    assets["large_image"] = APP_ICON_KEY;
                    assets["large_text"] = albumText;
                    if (!snap.playing) {
                        assets["small_image"] = APP_ICON_KEY;
                        assets["small_text"] = "已暂停";
                    }
                }
                activity["assets"] = std::move(assets);

                if (withButton) {
                    nlohmann::json button;
                    button["label"] = AppInfo::NAME;
                    button["url"] = APP_REPO_URL;
                    activity["buttons"] = nlohmann::json::array({std::move(button)});
                }

                args["activity"] = std::move(activity);
            }

            nlohmann::json payload;
            payload["cmd"] = "SET_ACTIVITY";
            payload["args"] = std::move(args);
            payload["nonce"] = nonce;
            return payload.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
        }

        std::string buildClearFrame(std::uint64_t nonceSeq) {
            nlohmann::json payload;
            payload["cmd"] = "SET_ACTIVITY";
            payload["args"] = {{"pid", currentPid()}, {"activity", nullptr}};
            payload["nonce"] = "b-music-clear-" + std::to_string(nonceSeq);
            return payload.dump();
        }

        void workerLoop() {
            IpcPipe pipe;
            bool handshakeOk = false;
            std::uint64_t sentDesiredVersion = 0;
            std::uint64_t sentConfigVersion = 0;
            std::uint64_t nonceSeq = 1;
            std::string lastActivityNonce;
            Clock::time_point lastSendAt{};
            std::deque<Clock::time_point> recentUpdates;
            TrackSnapshot published;
            Clock::time_point clearedAt{};
            Clock::time_point nextConnectAt{};
            bool isEnabled = false;
            std::string appId;
#ifdef BMS_RPC_TEST_LOG
            std::ofstream trace(BMS_RPC_TEST_LOG);
            auto logEvent = [&](const char* event) {
                const auto now = std::chrono::system_clock::now().time_since_epoch();
                trace << std::chrono::duration_cast<std::chrono::milliseconds>(now).count()
                      << " #" << (nonceSeq - 1) << " " << event << std::endl;
            };
#endif

            auto connectionChanged = [&] {
                return stopping || isEnabled != rpcEnabled || appId != applicationIdLocked();
            };

            auto recordUpdate = [&] {
                lastSendAt = Clock::now();
                if (recentUpdates.size() == MAX_VISIBLE_UPDATES) {
                    recentUpdates.pop_front();
                }
                recentUpdates.push_back(lastSendAt);
            };

            auto disconnect = [&](bool clearFirst) {
                if (pipe.isOpen() && handshakeOk && clearFirst && published.hasSong &&
                    pipe.sendFrame(OP_FRAME, buildClearFrame(nonceSeq++))) {
                    recordUpdate();
                }
                pipe.close();
                handshakeOk = false;
                lastActivityNonce.clear();
            };

            while (true) {
                bool reconnect = false;
                DisplayMode wantDisplay = DisplayMode::Song;
                bool wantShowPaused = true;
                bool wantShowButton = true;
                TrackSnapshot snap;
                std::uint64_t curDesiredVer = 0;
                std::uint64_t curConfigVer = 0;
                Clock::time_point changedAt{};

                {
                    std::lock_guard<std::mutex> guard(stateLock);
                    if (stopping) {
                        break;
                    }
                    if (connectionChanged()) {
                        isEnabled = rpcEnabled;
                        appId = applicationIdLocked();
                        reconnect = true;
                    }
                    wantDisplay = rpcDisplay;
                    wantShowPaused = rpcShowPaused;
                    wantShowButton = rpcShowButton;
                    snap = desired;
                    curDesiredVer = desiredVersion;
                    curConfigVer = configVersion;
                    changedAt = desiredChangedAt;
                }

                if (reconnect) {
                    disconnect(true);
                    nextConnectAt = {};
                }

                if (!isEnabled || appId.empty()) {
                    setStatus(isEnabled ? Status::MissingApplicationId : Status::Disabled);
                    std::unique_lock<std::mutex> lock(stateLock);
                    wake.wait(lock, connectionChanged);
                    continue;
                }

                if (!pipe.isOpen()) {
                    Clock::time_point now = Clock::now();
                    if (now < nextConnectAt) {
                        std::unique_lock<std::mutex> lock(stateLock);
                        wake.wait_until(lock, nextConnectAt, connectionChanged);
                        continue;
                    }
                    setStatus(Status::Waiting);
                    if (!pipe.connect()) {
                        nextConnectAt = Clock::now() + RETRY_INTERVAL;
                        continue;
                    }
                    nlohmann::json hs = {{"v", 1}, {"client_id", appId}};
                    if (!pipe.sendFrame(OP_HANDSHAKE, hs.dump())) {
                        pipe.close();
                        nextConnectAt = Clock::now() + RETRY_INTERVAL;
                        continue;
                    }

                    Clock::time_point hsDeadline = Clock::now() + HANDSHAKE_TIMEOUT;
                    std::string userLabel;
                    bool gotReady = false;
                    bool invalidApp = false;
                    while (Clock::now() < hsDeadline) {
                        {
                            std::lock_guard<std::mutex> guard(stateLock);
                            if (connectionChanged()) {
                                break;
                            }
                        }
                        std::uint32_t op = 0;
                        std::string body;
                        auto state = pipe.tryReadFrame(op, body);
                        if (state == IpcPipe::ReadState::Broken) {
                            break;
                        }
                        if (state == IpcPipe::ReadState::None) {
                            std::this_thread::sleep_for(std::chrono::milliseconds(25));
                            continue;
                        }
                        if (op == OP_CLOSE) {
                            auto doc = nlohmann::json::parse(body, nullptr, false);
                            invalidApp = Json::integer(doc, "code") == 4000;
                            break;
                        }
                        if (op == OP_PING) {
                            if (!pipe.sendFrame(OP_PONG, body)) {
                                break;
                            }
                            continue;
                        }
                        if (op == OP_FRAME) {
                            auto doc = nlohmann::json::parse(body, nullptr, false);
                            if (Json::text(doc, "evt") == "READY") {
                                if (doc.is_object() && doc.contains("data") && doc["data"].is_object() &&
                                    doc["data"].contains("user") && doc["data"]["user"].is_object()) {
                                    const auto& user = doc["data"]["user"];
                                    userLabel = Json::text(user, "global_name");
                                    if (userLabel.empty()) {
                                        userLabel = Json::text(user, "username");
                                    }
                                }
                                gotReady = true;
                                break;
                            }
                        }
                    }

                    if (!gotReady) {
                        pipe.close();
                        if (invalidApp) {
                            setStatus(Status::InvalidApplicationId);
                            std::unique_lock<std::mutex> lock(stateLock);
                            wake.wait(lock, connectionChanged);
                            continue;
                        }
                        setStatus(Status::Waiting);
                        nextConnectAt = Clock::now() + RETRY_INTERVAL;
                        continue;
                    }

                    handshakeOk = true;
                    sentDesiredVersion = 0;
                    sentConfigVersion = 0;
                    lastSendAt = {};
                    published = {};
                    clearedAt = {};
                    setStatus(Status::Connected, std::move(userLabel));
                    continue;
                }

                bool broken = false;
                bool activityError = false;
                while (running) {
                    std::uint32_t op = 0;
                    std::string body;
                    auto state = pipe.tryReadFrame(op, body);
                    if (state == IpcPipe::ReadState::None) {
                        break;
                    }
                    if (state == IpcPipe::ReadState::Broken || op == OP_CLOSE) {
                        broken = true;
                        break;
                    }
                    if (op == OP_PING && !pipe.sendFrame(OP_PONG, body)) {
                        broken = true;
                        break;
                    }
                    if (op == OP_FRAME && !lastActivityNonce.empty()) {
                        auto doc = nlohmann::json::parse(body, nullptr, false);
                        if (Json::text(doc, "cmd") != "SET_ACTIVITY" || Json::text(doc, "nonce") != lastActivityNonce) {
                            continue;
                        }
                        lastActivityNonce.clear();
                        if (Json::text(doc, "evt") == "ERROR") {
#ifdef BMS_RPC_TEST_LOG
                            logEvent("error");
#endif
                            activityError = true;
                            break;
                        }
#ifdef BMS_RPC_TEST_LOG
                        auto data = doc.find("data");
                        if (!published.hasSong || data == doc.end() || !data->contains("details")) {
                            logEvent("ack");
                        } else {
                            const auto expected =
                                    fitDiscordField(published.title.empty() ? AppInfo::NAME : published.title);
                            logEvent(Json::text(*data, "details") == expected ? "ack match" : "ack mismatch");
                        }
#endif
                    }
                }
                if (broken || activityError) {
                    disconnect(activityError);
                    setStatus(activityError ? Status::ActivityError : Status::Waiting);
                    nextConnectAt = Clock::now() + RETRY_INTERVAL;
                    continue;
                }

                bool needsSend = (sentDesiredVersion != curDesiredVer) || (sentConfigVersion != curConfigVer);
                if (needsSend) {
                    // End the previous activity before publishing a different song on the same connection.
                    const bool visible = snap.visible(wantShowPaused);
                    const bool replacing = visible && published.hasSong && !published.sameSong(snap);
                    const bool show = visible && !replacing;
                    if (!show && !published.hasSong && sentDesiredVersion != 0) {
                        sentDesiredVersion = curDesiredVer;
                        sentConfigVersion = curConfigVer;
                        continue;
                    }
                    Clock::time_point now = Clock::now();
                    while (!recentUpdates.empty() && recentUpdates.front() + ACTIVITY_WINDOW <= now) {
                        recentUpdates.pop_front();
                    }
                    Clock::time_point earliest = now;
                    const bool waitingForClear = show && clearedAt != Clock::time_point{} && !lastActivityNonce.empty();
                    if (waitingForClear) {
                        if (now >= clearedAt + CLEAR_TIMEOUT) {
#ifdef BMS_RPC_TEST_LOG
                            logEvent("clear timeout");
#endif
                            disconnect(false);
                            setStatus(Status::Waiting);
                            continue;
                        }
                        earliest = std::min(clearedAt + CLEAR_TIMEOUT, now + CLEAR_POLL_INTERVAL);
                    }
                    // Budget both frames before clearing so the matching reply can trigger an immediate publish.
                    const size_t needed = replacing ? 2 : 1;
                    if (visible && recentUpdates.size() + needed > MAX_VISIBLE_UPDATES) {
                        const size_t index = recentUpdates.size() + needed - MAX_VISIBLE_UPDATES - 1;
                        earliest = std::max(earliest, recentUpdates[index] + ACTIVITY_WINDOW);
                    }
                    if (published.hasSong) {
                        earliest = std::max(earliest, lastSendAt + MIN_UPDATE_INTERVAL);
                        auto delay = snap.hasSong ? DEBOUNCE_DELAY : LOADING_DELAY;
                        if (visible && recentUpdates.size() + needed >= MAX_VISIBLE_UPDATES) {
                            delay = BURST_DEBOUNCE_DELAY;
                        }
                        earliest = std::max(earliest, changedAt + delay);
                    }
                    if (now < earliest) {
                        std::unique_lock<std::mutex> lock(stateLock);
                        wake.wait_until(lock, std::min(earliest, now + IPC_POLL_INTERVAL), [&] {
                            return connectionChanged() || desiredVersion != curDesiredVer || configVersion != curConfigVer;
                        });
                        continue;
                    }
                    {
                        std::lock_guard<std::mutex> guard(stateLock);
                        if (connectionChanged() || desiredVersion != curDesiredVer || configVersion != curConfigVer) {
                            continue;
                        }
                    }
                    lastActivityNonce = "b-music-" + std::to_string(nonceSeq++);
                    if (replacing) {
                        snap = {};
                    }
                    std::string frame =
                            buildActivityFrame(snap, wantDisplay, wantShowPaused, wantShowButton, lastActivityNonce);
                    if (!pipe.sendFrame(OP_FRAME, frame)) {
                        disconnect(false);
                        setStatus(Status::Waiting);
                        nextConnectAt = Clock::now() + RETRY_INTERVAL;
                        continue;
                    }
                    recordUpdate();
#ifdef BMS_RPC_TEST_LOG
                    logEvent(replacing ? "clear for switch" : show ? "publish" : "clear");
#endif
                    clearedAt = !show && published.hasSong ? lastSendAt : Clock::time_point{};
                    published = show ? std::move(snap) : TrackSnapshot{};
                    if (replacing) {
                        continue;
                    }
                    sentDesiredVersion = curDesiredVer;
                    sentConfigVersion = curConfigVer;
                }

                std::unique_lock<std::mutex> lock(stateLock);
                wake.wait_for(lock, IPC_POLL_INTERVAL, [&] {
                    return connectionChanged() || desiredVersion != sentDesiredVersion ||
                            configVersion != sentConfigVersion;
                });
            }
            disconnect(true);
        }
    }

    void start() {
        std::lock_guard<std::mutex> guard(stateLock);
        if (running) {
            return;
        }
        const auto& cfg = Config::data();
        rpcEnabled = Json::boolean(cfg, KEY_ENABLED, false);
        rpcUseCustomApp = Json::boolean(cfg, KEY_USE_CUSTOM_APP, false);
        rpcCustomAppId = Json::text(cfg, KEY_CUSTOM_APP_ID);
        if (!validApplicationId(rpcCustomAppId)) {
            rpcCustomAppId.clear();
        }
        rpcDisplay = parseDisplayMode(Json::text(cfg, KEY_DISPLAY, "song"));
        rpcShowPaused = Json::boolean(cfg, KEY_SHOW_PAUSED, true);
        rpcShowButton = Json::boolean(cfg, KEY_SHOW_BUTTON, true);
        currentStatus = rpcEnabled ? Status::Waiting : Status::Disabled;
        connectedUser.clear();
        stopping = false;
        running = true;
        desired = {};
        desiredVersion = 1;
        configVersion = 1;
        desiredChangedAt = {};
        if (rpcEnabled) {
            refreshSnapshotLocked();
        }
        worker = std::thread(workerLoop);
    }

    void poll() {
        {
            std::lock_guard<std::mutex> guard(stateLock);
            if (!running || !rpcEnabled || !refreshSnapshotLocked()) {
                return;
            }
        }
        wake.notify_all();
    }

    void stop() {
        std::thread toJoin;
        {
            std::lock_guard<std::mutex> guard(stateLock);
            if (!running) {
                return;
            }
            stopping = true;
            running = false;
            toJoin = std::move(worker);
        }
        wake.notify_all();
        if (toJoin.joinable()) {
            toJoin.join();
        }
    }

    bool enabled() {
        std::lock_guard<std::mutex> guard(stateLock);
        return rpcEnabled;
    }

    void setEnabled(bool on) {
        {
            std::lock_guard<std::mutex> guard(stateLock);
            if (rpcEnabled == on) {
                return;
            }
            rpcEnabled = on;
            desired = {};
            if (on && running) {
                refreshSnapshotLocked();
            }
            configVersion++;
        }
        Config::data()[KEY_ENABLED] = on;
        Config::save();
        wake.notify_all();
    }

    bool useCustomApplication() {
        std::lock_guard<std::mutex> guard(stateLock);
        return rpcUseCustomApp;
    }

    void setUseCustomApplication(bool custom) {
        {
            std::lock_guard<std::mutex> guard(stateLock);
            if (rpcUseCustomApp == custom) {
                return;
            }
            rpcUseCustomApp = custom;
        }
        Config::data()[KEY_USE_CUSTOM_APP] = custom;
        Config::save();
        wake.notify_all();
    }

    std::string customApplicationId() {
        std::lock_guard<std::mutex> guard(stateLock);
        return rpcCustomAppId;
    }

    bool setCustomApplicationId(const std::string& id) {
        if (!id.empty() && !validApplicationId(id)) {
            return false;
        }
        {
            std::lock_guard<std::mutex> guard(stateLock);
            if (rpcCustomAppId == id) {
                return true;
            }
            rpcCustomAppId = id;
        }
        Config::data()[KEY_CUSTOM_APP_ID] = id;
        Config::save();
        wake.notify_all();
        return true;
    }

    DisplayMode displayMode() {
        std::lock_guard<std::mutex> guard(stateLock);
        return rpcDisplay;
    }

    void setDisplayMode(DisplayMode mode) {
        {
            std::lock_guard<std::mutex> guard(stateLock);
            if (rpcDisplay == mode) {
                return;
            }
            rpcDisplay = mode;
            configVersion++;
        }
        Config::data()[KEY_DISPLAY] = displayModeKey(mode);
        Config::save();
        wake.notify_all();
    }

    bool showWhenPaused() {
        std::lock_guard<std::mutex> guard(stateLock);
        return rpcShowPaused;
    }

    void setShowWhenPaused(bool on) {
        {
            std::lock_guard<std::mutex> guard(stateLock);
            if (rpcShowPaused == on) {
                return;
            }
            rpcShowPaused = on;
            configVersion++;
        }
        Config::data()[KEY_SHOW_PAUSED] = on;
        Config::save();
        wake.notify_all();
    }

    bool showButton() {
        std::lock_guard<std::mutex> guard(stateLock);
        return rpcShowButton;
    }

    void setShowButton(bool on) {
        {
            std::lock_guard<std::mutex> guard(stateLock);
            if (rpcShowButton == on) {
                return;
            }
            rpcShowButton = on;
            configVersion++;
        }
        Config::data()[KEY_SHOW_BUTTON] = on;
        Config::save();
        wake.notify_all();
    }

    Status status() {
        std::lock_guard<std::mutex> guard(stateLock);
        return currentStatus;
    }

    std::string statusText() {
        std::lock_guard<std::mutex> guard(stateLock);
        switch (currentStatus) {
            case Status::Disabled: return "未启用";
            case Status::MissingApplicationId: return "请填写 Application ID";
            case Status::InvalidApplicationId: return "Application ID 无效";
            case Status::ActivityError: return "状态更新失败，稍后重试";
            case Status::Waiting: return "等待 Discord 客户端";
            case Status::Connected: return connectedUser.empty() ? "已连接" : ("已连接 · " + connectedUser);
        }
        return {};
    }
}
