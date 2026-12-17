#include "app/system/Updater.h"

#include "GitCommit.h"
#include "app/system/AppInfo.h"
#include "app/system/Config.h"
#include "app/system/Files.h"
#include "app/system/Platform.h"
#include "app/system/ProxyHttp.h"
#include "app/system/Zip.h"

#include <core/network/http.hpp>
#include <nlohmann/json.hpp>

#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <string_view>

namespace Updater {

    bool useGitHubCliCredentials() {
        return Config::data().value("useGitHubCliCredentials", false);
    }

    void setUseGitHubCliCredentials(bool enabled) {
        Config::data()["useGitHubCliCredentials"] = enabled;
        Config::save();
    }

    namespace {
        constexpr std::string_view ACTIONS_URL =
                "https://api.github.com/repos/bi-software/b-music/actions/workflows/build.yml/runs?per_page=1";

        std::string githubToken() {
#ifdef _WIN32
            constexpr const char* command = "gh auth token 2>NUL";
#else
            constexpr const char* command = "gh auth token 2>/dev/null";
#endif
            std::optional<std::string> result = Platform::commandOutput(command);
            if (!result) {
                return std::string();
            }
            const size_t first = result->find_first_not_of(" \t\r\n");
            if (first == std::string::npos) {
                return std::string();
            }
            const size_t last = result->find_last_not_of(" \t\r\n");
            return result->substr(first, last - first + 1);
        }

        std::unique_ptr<b_music_base_ncm::HttpClient> createHttpClient() {
            b_music_base_ncm::HttpConfig config;
            config.connect_timeout_ms = 15000;
            config.read_timeout_ms = 30000;
            config.follow_redirects = true;
            if (ProxyHttp::enabled()) {
                config.proxy_url = Platform::systemProxy();
            }
            return std::make_unique<b_music_base_ncm::HttpClient>(std::move(config));
        }

        std::vector<std::pair<std::string, std::string>> githubHeaders(const std::string& token) {
            std::vector<std::pair<std::string, std::string>> headers = {
                    {"Accept", "application/vnd.github+json"},
                    {"X-GitHub-Api-Version", "2022-11-28"},
                    {"User-Agent", "B-Music-Updater"},
            };
            if (!token.empty()) {
                headers.emplace_back("Authorization", "Bearer " + token);
            }
            return headers;
        }

        std::optional<b_music_base_ncm::HttpResponse>
        get(b_music_base_ncm::HttpClient& client, const std::string& url,
            const std::vector<std::pair<std::string, std::string>>& headers, std::string& error) {
            auto response = client.raw_request(b_music_base_ncm::HttpMethod::Get, url, {}, headers, false);
            if (!response) {
                error = response.error().message;
                return std::nullopt;
            }
            if (response->status_code != 200) {
                error = "服务器返回 " + std::to_string(response->status_code);
                return std::nullopt;
            }
            return std::move(response).value();
        }

        std::string artifactName();

        std::string nightlyLinkUrl(std::string_view branch) {
            const std::string ref = branch.empty() ? "master" : std::string(branch);
            return "https://nightly.link/bi-software/b-music/workflows/build.yml/" + ref + "/" + artifactName() +
                    ".zip";
        }

        std::string artifactDownloadUrl(b_music_base_ncm::HttpClient& client, std::int64_t workflowRunId,
                                        const std::string& token) {
            if (workflowRunId <= 0 || token.empty()) {
                return std::string();
            }
            const std::string url = "https://api.github.com/repos/bi-software/b-music/actions/runs/" +
                    std::to_string(workflowRunId) + "/artifacts?per_page=100";
            std::string error;
            std::optional<b_music_base_ncm::HttpResponse> response = get(client, url, githubHeaders(token), error);
            if (!response) {
                return std::string();
            }
            nlohmann::json document = nlohmann::json::parse(response->body, nullptr, false);
            if (document.is_discarded() || !document.is_object() || !document.contains("artifacts") ||
                !document["artifacts"].is_array()) {
                return std::string();
            }
            for (const nlohmann::json& artifact : document["artifacts"]) {
                if (artifact.is_object() && artifact.value("name", std::string()) == artifactName() &&
                    !artifact.value("expired", true) && artifact.contains("id") && artifact["id"].is_number_integer()) {
                    return "https://api.github.com/repos/bi-software/b-music/actions/artifacts/" +
                            std::to_string(artifact["id"].get<std::int64_t>()) + "/zip";
                }
            }
            return std::string();
        }

        std::string downloadArchive(b_music_base_ncm::HttpClient& client, const std::string& url,
                                    const std::filesystem::path& archive,
                                    const std::vector<std::pair<std::string, std::string>>& headers) {
            std::string error;
            std::optional<b_music_base_ncm::HttpResponse> response = get(client, url, headers, error);
            if (!response || !Files::write(archive, response->body)) {
                return response ? "无法保存更新包" : error;
            }
            return std::string();
        }

        std::string artifactName() {
#ifdef _WIN32
            return "b-music-windows-x86_64";
#elif defined(__APPLE__)
#if defined(__aarch64__) || defined(__arm64__)
            return "b-music-macos-arm64";
#else
            return "b-music-macos-x86_64";
#endif
#else
            return "b-music-linux-x86_64";
#endif
        }

        bool isCandidate(std::string_view name) {
#ifdef _WIN32
            return name.ends_with(".exe");
#elif defined(__APPLE__)
            return name.ends_with("/Contents/MacOS/b-music") || name == "b-music";
#else
            return name.ends_with(".AppImage") || name == "b-music";
#endif
        }

    }

    CheckResult check(std::stop_token token) {
        CheckResult out;
        if (token.stop_requested()) {
            out.error = "已取消";
            return out;
        }
        const std::string credentialToken = useGitHubCliCredentials() ? githubToken() : std::string();
        std::unique_ptr<b_music_base_ncm::HttpClient> client = createHttpClient();
        std::string error;
        std::optional<b_music_base_ncm::HttpResponse> response =
                get(*client, std::string(ACTIONS_URL), githubHeaders(credentialToken), error);
        if (!response) {
            out.error = error.empty() ? "无法获取构建列表" : error;
            return out;
        }
        nlohmann::json document = nlohmann::json::parse(response->body, nullptr, false);
        if (document.is_discarded() || !document.is_object() || !document.contains("workflow_runs") ||
            !document["workflow_runs"].is_array() || document["workflow_runs"].empty()) {
            out.error = "构建列表格式无效";
            return out;
        }
        const nlohmann::json& run = document["workflow_runs"][0];
        if (!run.is_object() || !run.contains("head_sha") || !run["head_sha"].is_string() ||
            run.value("status", std::string()) != "completed" || run.value("conclusion", std::string()) != "success") {
            out.error = "最新构建尚未成功";
            return out;
        }
        out.headSha = run["head_sha"].get<std::string>();
        out.branch = run.value("head_branch", std::string("master"));
        out.runId = run.value("id", std::int64_t(0));
        if (*B_MUSIC_COMMIT == '\0') {
            out.newer = true;
        } else {
            const std::string local = B_MUSIC_COMMIT;
            out.newer = !out.headSha.starts_with(local) && !local.starts_with(out.headSha);
        }
        return out;
    }

    InstallResult install(std::int64_t runId, std::string branch, std::stop_token token,
                          const std::function<bool(std::uint64_t, std::uint64_t)>& progress) {
        InstallResult out;
        if (token.stop_requested()) {
            out.error = "已取消";
            return out;
        }
        const std::filesystem::path target = Platform::executablePath();
        if (target.empty()) {
            out.error = "无法定位程序文件";
            return out;
        }
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const std::filesystem::path folder =
                std::filesystem::temp_directory_path() / ("b-music-update-" + std::to_string(stamp));
        std::error_code ec;
        std::filesystem::create_directories(folder, ec);
        if (ec) {
            out.error = "无法创建更新目录";
            return out;
        }
        const std::string credentialToken = useGitHubCliCredentials() ? githubToken() : std::string();
        std::unique_ptr<b_music_base_ncm::HttpClient> client = createHttpClient();
        const std::filesystem::path archive =
                std::filesystem::temp_directory_path() / ("b-music-update-" + std::to_string(stamp) + ".zip");
        const std::string actionsUrl = artifactDownloadUrl(*client, runId, credentialToken);
        std::string downloadError;
        if (!actionsUrl.empty()) {
            downloadError = downloadArchive(*client, actionsUrl, archive, githubHeaders(credentialToken));
        }
        if (!std::filesystem::exists(archive)) {
            const std::string url = nightlyLinkUrl(branch);
            downloadError = downloadArchive(*client, url, archive, {{"User-Agent", "B-Music-Updater"}});
        }
        if (!std::filesystem::exists(archive)) {
            std::filesystem::remove_all(folder, ec);
            out.error = downloadError.empty() ? "无法下载更新包" : downloadError;
            return out;
        }
        std::optional<ZipReader> zip = ZipReader::open(archive);
        if (!zip) {
            std::filesystem::remove(archive, ec);
            std::filesystem::remove_all(folder, ec);
            out.error = "更新包无效";
            return out;
        }
        std::optional<std::vector<ZipReader::Entry>> entries = zip->entries();
        if (!entries) {
            std::filesystem::remove(archive, ec);
            std::filesystem::remove_all(folder, ec);
            out.error = "更新包无效";
            return out;
        }
        std::filesystem::path source;
        for (const ZipReader::Entry& entry : *entries) {
            if (!entry.directory && isCandidate(entry.name)) {
                const std::filesystem::path unpacked = folder / std::filesystem::path(entry.name).filename();
                if (zip->extract(entry.name, unpacked)) {
                    source = unpacked;
                }
                break;
            }
        }
        if (token.stop_requested()) {
            std::filesystem::remove(archive, ec);
            std::filesystem::remove_all(folder, ec);
            out.error = "已取消";
            return out;
        }
        if (source.empty()) {
            std::filesystem::remove(archive, ec);
            std::filesystem::remove_all(folder, ec);
            out.error = "更新包中没有可执行文件";
            return out;
        }
        const std::filesystem::path replacement =
                target.parent_path() / (target.filename().string() + ".update-" + std::to_string(stamp));
        std::filesystem::copy_file(source, replacement, std::filesystem::copy_options::overwrite_existing, ec);
        if (ec) {
            std::filesystem::remove(archive, ec);
            std::filesystem::remove_all(folder, ec);
            out.error = "无法解压更新文件";
            return out;
        }
#ifndef _WIN32
        std::filesystem::permissions(replacement, std::filesystem::status(target).permissions(), ec);
        if (ec) {
            std::filesystem::remove(replacement, ec);
            std::filesystem::remove(archive, ec);
            std::filesystem::remove_all(folder, ec);
            out.error = "无法设置更新文件权限";
            return out;
        }
#endif
        std::filesystem::remove(archive, ec);
        std::filesystem::remove_all(folder, ec);
        if (progress && !progress(1, 1)) {
            std::filesystem::remove(replacement, ec);
            out.error = "已取消";
            return out;
        }
        if (!Platform::launchUpdate(target, replacement)) {
            std::filesystem::remove(replacement, ec);
            out.error = "无法启动更新程序";
            return out;
        }
        out.started = true;
        return out;
    }
}
