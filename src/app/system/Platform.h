#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace Platform {

    struct Drive {
        std::filesystem::path root;
        std::uint64_t free = 0;
    };

    std::filesystem::path musicFolder();
    std::filesystem::path videosFolder();
    std::filesystem::path downloadsFolder();
    std::vector<std::filesystem::path> musicLibrary();
    std::vector<Drive> fixedDrives();
    std::string systemProxy();
    std::filesystem::path executablePath();
    bool launchUpdate(const std::filesystem::path& target, const std::filesystem::path& replacement);
    bool applyUpdate(const std::filesystem::path& target, const std::filesystem::path& replacement);
    std::optional<std::string> commandOutput(const std::string& command);
    void reveal(const std::filesystem::path& path);
    void open(const std::filesystem::path& path);
    void openUrl(const std::string& url);
}
