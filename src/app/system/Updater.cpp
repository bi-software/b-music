#include "app/system/Updater.h"

#include "GitCommit.h"
#include "app/system/About.h"
#include "app/system/AppInfo.h"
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

    namespace {
        constexpr std::string_view ACTIONS_URL =
                "https://api.github.com/repos/bi-software/b-music/actions/workflows/build.yml/runs?per_page=1";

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

        std::vector<std::pair<std::string, std::string>> githubHeaders() {
            std::vector<std::pair<std::string, std::string>> headers = {
                    {"Accept", "application/vnd.github+json"},
                    {"X-GitHub-Api-Version", "2022-11-28"},
                    {"User-Agent", "B-Music-Updater"},
            };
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

        std::string nightlyLinkUrl(std::int64_t workflowRunId) {
            if (workflowRunId <= 0) {
                return "https://nightly.link/bi-software/b-music/workflows/build/master/" + artifactName() + ".zip";
            }
            return "https://nightly.link/bi-software/b-music/actions/runs/" + std::to_string(workflowRunId) + "/" +
                    artifactName() + ".zip";
        }

        std::optional<std::string> masterSha(std::string_view body) {
            size_t offset = 0;
            while (offset + 4 <= body.size()) {
                size_t length = 0;
                for (char c : body.substr(offset, 4)) {
                    length *= 16;
                    if (c >= '0' && c <= '9') length += c - '0';
                    else if (c >= 'a' && c <= 'f') length += c - 'a' + 10;
                    else if (c >= 'A' && c <= 'F') length += c - 'A' + 10;
                    else return std::nullopt;
                }
                offset += 4;
                if (length == 0) continue;
                if (length < 4 || length - 4 > body.size() - offset) return std::nullopt;
                std::string_view packet = body.substr(offset, length - 4);
                offset += length - 4;
                const size_t end = packet.find_first_of(std::string_view("\0\n", 2));
                packet = packet.substr(0, end);
                if (packet.size() != 58 || packet.substr(40) != " refs/heads/master") continue;
                for (char c : packet.substr(0, 40)) {
                    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return std::nullopt;
                }
                return std::string(packet.substr(0, 40));
            }
            return std::nullopt;
        }

        bool isNewer(const std::string& sha) {
            const std::string local = B_MUSIC_COMMIT;
            return local.empty() || (!sha.starts_with(local) && !local.starts_with(sha));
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
        std::unique_ptr<b_music_base_ncm::HttpClient> client = createHttpClient();
        std::string error;
        auto response = client->raw_request(b_music_base_ncm::HttpMethod::Get, std::string(ACTIONS_URL), {},
                                            githubHeaders(), false);
        if (!response) {
            out.error = response.error().message;
            return out;
        }
        if (response->status_code == 403 || response->status_code == 429) {
            if (token.stop_requested()) {
                out.error = "已取消";
                return out;
            }
            auto refs = get(*client, std::string(About::REPOSITORY_URL) + ".git/info/refs?service=git-upload-pack",
                            {{"User-Agent", "B-Music-Updater"}}, error);
            if (!refs) {
                out.error = error.empty() ? "无法获取最新提交" : error;
                return out;
            }
            auto sha = masterSha(refs->body);
            if (!sha) {
                out.error = "无法解析最新提交";
                return out;
            }
            out.headSha = *sha;
            out.newer = isNewer(out.headSha);
            return out;
        }
        if (response->status_code != 200) {
            out.error = "服务器返回 " + std::to_string(response->status_code);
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
        out.runId = run.value("id", std::int64_t(0));
        out.newer = isNewer(out.headSha);
        return out;
    }

    InstallResult install(std::int64_t runId, std::stop_token token,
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
        std::unique_ptr<b_music_base_ncm::HttpClient> client = createHttpClient();
        const std::filesystem::path archive =
                std::filesystem::temp_directory_path() / ("b-music-update-" + std::to_string(stamp) + ".zip");
        const std::string url = nightlyLinkUrl(runId);
        std::string downloadError = downloadArchive(*client, url, archive, {{"User-Agent", "B-Music-Updater"}});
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
