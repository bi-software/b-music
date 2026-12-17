#include "app/system/Updater.h"

#include "GitCommit.h"
#include "app/system/AppInfo.h"
#include "app/system/Files.h"
#include "app/system/Platform.h"
#include "app/system/ProxyHttp.h"
#include "app/system/Zip.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <filesystem>
#include <optional>
#include <string_view>

namespace Updater {

    namespace {
        constexpr std::string_view ACTIONS_URL =
                "https://api.github.com/repos/bi-software/b-music/actions/workflows/build.yml/runs?per_page=1";

        std::string quote(const std::string& value) {
            std::string out = "\"";
            for (char c : value) {
                if (c == '"') {
                    out += '\\';
                }
                out += c;
            }
            out += '"';
            return out;
        }

        const char* nullDevice() {
#ifdef _WIN32
            return "NUL";
#else
            return "/dev/null";
#endif
        }

        std::string queryActions() {
            const std::string command = "gh api " + quote(std::string(ACTIONS_URL)) +
                    " -H \"Accept: application/vnd.github+json\" 2>" + nullDevice();
            if (std::optional<std::string> result = Platform::commandOutput(command)) {
                return *result;
            }
            ProxyHttp::Response response = ProxyHttp::get(std::string(ACTIONS_URL));
            return response.reached && response.status == 200 ? response.body : std::string();
        }

        std::string artifactName() {
#ifdef _WIN32
            return "b-music-windows-x86_64.zip";
#elif defined(__APPLE__)
#if defined(__aarch64__) || defined(__arm64__)
            return "b-music-macos-arm64.zip";
#else
            return "b-music-macos-x86_64.zip";
#endif
#else
            return "b-music-linux-x86_64.zip";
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

        std::string downloadArchive(const std::string& url, const std::filesystem::path& archive,
                                    const std::function<bool(std::uint64_t, std::uint64_t)>& progress) {
            ProxyHttp::Response response = ProxyHttp::download(url, progress);
            if (!response.reached || response.status != 200 || !Files::write(archive, response.body)) {
                return ProxyHttp::describe(response);
            }
            return std::string();
        }
    }

    CheckResult check(std::stop_token token) {
        CheckResult out;
        if (token.stop_requested()) {
            out.error = "已取消";
            return out;
        }
        const std::string body = queryActions();
        if (body.empty()) {
            out.error = "无法获取构建列表";
            return out;
        }
        nlohmann::json document = nlohmann::json::parse(body, nullptr, false);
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
        if (*B_MUSIC_COMMIT == '\0') {
            out.newer = true;
        } else {
            const std::string local = B_MUSIC_COMMIT;
            out.newer = !out.headSha.starts_with(local) && !local.starts_with(out.headSha);
        }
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
        const std::string ghCommand = "gh run download " + std::to_string(runId) +
                " --repo bi-software/b-music --name " + quote(artifactName()) + " --dir " + quote(folder.string()) +
                " >" + nullDevice() + " 2>" + nullDevice();
        std::filesystem::path source;
        if (runId > 0 && Platform::commandOutput(ghCommand)) {
            std::error_code walkError;
            for (std::filesystem::recursive_directory_iterator it(folder, walkError), end; !walkError && it != end;
                 it.increment(walkError)) {
                if (it->is_regular_file(walkError) && isCandidate(it->path().filename().string())) {
                    source = it->path();
                    break;
                }
            }
        }
        const std::filesystem::path archive =
                std::filesystem::temp_directory_path() / ("b-music-update-" + std::to_string(stamp) + ".zip");
        if (source.empty()) {
            const std::string url =
                    "https://nightly.link/bi-software/b-music/workflows/build.yml/master/" + artifactName();
            if (std::string error = downloadArchive(url, archive, progress); !error.empty()) {
                std::filesystem::remove_all(folder, ec);
                out.error = error;
                return out;
            }
            std::optional<ZipReader> zip = ZipReader::open(archive);
            if (!zip) {
                out.error = "更新包无效";
                return out;
            }
            std::optional<std::vector<ZipReader::Entry>> entries = zip->entries();
            if (!entries) {
                out.error = "更新包无效";
                return out;
            }
            for (const ZipReader::Entry& entry : *entries) {
                if (!entry.directory && isCandidate(entry.name)) {
                    const std::filesystem::path unpacked = folder / std::filesystem::path(entry.name).filename();
                    if (zip->extract(entry.name, unpacked)) {
                        source = unpacked;
                    }
                    break;
                }
            }
        }
        if (token.stop_requested()) {
            std::filesystem::remove(archive, ec);
            std::filesystem::remove_all(folder, ec);
            out.error = "已取消";
            return out;
        }
        if (source.empty()) {
            out.error = "更新包中没有可执行文件";
            return out;
        }
        const std::filesystem::path replacement =
                target.parent_path() / (target.filename().string() + ".update-" + std::to_string(stamp));
        std::filesystem::copy_file(source, replacement, std::filesystem::copy_options::overwrite_existing, ec);
        if (ec) {
            out.error = "无法解压更新文件";
            return out;
        }
#ifndef _WIN32
        std::filesystem::permissions(replacement, std::filesystem::status(target).permissions(), ec);
        if (ec) {
            std::filesystem::remove(replacement, ec);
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
