#include "app/system/Updates.h"
#include "app/system/About.h"
#include "app/system/AppInfo.h"
#include "app/system/AsyncTasks.h"
#include "app/system/Config.h"
#include "app/system/Json.h"
#include "app/system/Notices.h"
#include "app/system/Platform.h"
#include "app/system/ProxyHttp.h"

#include <array>
#include <charconv>
#include <chrono>
#include <optional>
#include <string_view>

namespace Updates {

    namespace {
        using Clock = std::chrono::steady_clock;
        using Version = std::array<unsigned, 4>;
        constexpr const char* CONFIG_KEY = "autoCheckUpdates";
        constexpr std::uint64_t MAX_RESPONSE = 2 * 1024 * 1024;

        std::optional<AsyncTasks> tasks;
        bool enabled = true;
        Clock::time_point nextCheck;
        Result latest;
        std::optional<Version> notified;

        std::optional<Version> parseVersion(std::string_view text) {
            if (text.starts_with('v') || text.starts_with('V')) {
                text.remove_prefix(1);
            }
            if (text.empty()) {
                return std::nullopt;
            }
            Version parts{};
            for (size_t i = 0; i < parts.size(); ++i) {
                const char* end = text.data() + text.size();
                auto [ptr, error] = std::from_chars(text.data(), end, parts[i]);
                if (error != std::errc{} || ptr - text.data() > 10) {
                    return std::nullopt;
                }
                if (ptr == end && i > 0) {
                    return parts;
                }
                if (ptr == end || *ptr != '.') {
                    return std::nullopt;
                }
                text.remove_prefix(ptr - text.data() + 1);
            }
            return std::nullopt;
        }

        Result inspect(const ProxyHttp::Response& response) {
            if (response.reached && response.status == 404) {
                return {Status::Unpublished, {}};
            }
            if (!response.reached || response.status != 200 || response.body.size() > MAX_RESPONSE) {
                return {Status::Failed, {}};
            }
            auto release = nlohmann::json::parse(response.body, nullptr, false);
            if (Json::boolean(release, "draft", true) || Json::boolean(release, "prerelease", true)) {
                return {Status::Failed, {}};
            }
            std::string tag = Json::text(release, "tag_name");
            auto build = tag.find('+');
            if (build != std::string::npos) {
                if (build + 1 == tag.size() || tag.find('+', build + 1) != std::string::npos) {
                    return {Status::Failed, {}};
                }
                tag.resize(build);
            }
            auto remote = parseVersion(tag);
            auto local = parseVersion(AppInfo::VERSION);
            if (!remote || !local) {
                return {Status::Failed, {}};
            }
            if (*remote <= *local) {
                return {Status::Current, {}};
            }
            if (!tag.starts_with('v') && !tag.starts_with('V')) {
                tag.insert(0, "v");
            }
            return {Status::Available, tag};
        }

        void finish(const Result& value) {
            latest = value;
            nextCheck = Clock::now() + std::chrono::hours(latest.status == Status::Failed ? 1 : 24);
            if (!enabled || latest.status != Status::Available) {
                return;
            }
            auto version = parseVersion(latest.version);
            if (version > notified) {
                notified = version;
                Notices::offer(Notices::Kind::Info, "发现新版本 " + latest.version, "查看更新", "", openRelease, 10000);
            }
        }
    }

    void start() {
        if (tasks) {
            return;
        }
        tasks.emplace();
        enabled = Json::boolean(Config::data(), CONFIG_KEY, true);
        if (enabled) {
            check();
        }
    }

    void poll() {
        if (!tasks) {
            return;
        }
        if (latest.status == Status::Checking) {
            tasks->poll();
        } else if (enabled && Clock::now() >= nextCheck) {
            check();
        }
    }

    void stop() {
        tasks.reset();
        latest = {};
        nextCheck = {};
        notified.reset();
    }

    bool automatic() {
        return enabled;
    }

    void setAutomatic(bool on) {
        enabled = on;
        Config::data()[CONFIG_KEY] = on;
        Config::save();
    }

    const Result& result() {
        return latest;
    }

    void check() {
        if (!tasks || latest.status == Status::Checking) {
            return;
        }
        latest = {Status::Checking, {}};
        tasks->run(
                [](std::stop_token stop) -> AsyncTasks::Continuation {
                    std::string url =
                            std::string("https://api.github.com/repos/") + About::REPOSITORY + "/releases/latest";
                    auto deadline = Clock::now() + std::chrono::seconds(15);
                    auto response = ProxyHttp::download(url, [&](std::uint64_t done, std::uint64_t) {
                        return !stop.stop_requested() && done <= MAX_RESPONSE && Clock::now() < deadline;
                    });
                    return [value = inspect(response)] { finish(value); };
                },
                [](const std::string&) -> AsyncTasks::Continuation { return [] { finish({Status::Failed, {}}); }; });
    }

    void openRelease() {
        Platform::openUrl(std::string(About::REPOSITORY_URL) + "/releases/latest");
    }
}
