#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace AudioTags {

    struct Info {
        std::string title;
        std::vector<std::string> artists;
        std::string album;
        std::string cover;
        std::string comment;
        std::string lyrics;
    };

    bool write(const std::filesystem::path& source, const std::filesystem::path& target, const Info& info);
}
