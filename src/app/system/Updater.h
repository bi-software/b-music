#pragma once

#include <cstdint>
#include <functional>
#include <cstdint>
#include <stop_token>
#include <string>

namespace Updater {

    bool useGitHubCliCredentials();
    void setUseGitHubCliCredentials(bool enabled);

    struct CheckResult {
        bool newer = false;
        std::string headSha;
        std::string branch;
        std::int64_t runId = 0;
        std::string error;
    };

    struct InstallResult {
        bool started = false;
        std::string error;
    };

    CheckResult check(std::stop_token token);
    InstallResult install(std::int64_t runId, std::string branch, std::stop_token token,
                          const std::function<bool(std::uint64_t, std::uint64_t)>& progress);
}
