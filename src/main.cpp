#include "ui/imgui/screens/shell/ImGuiApp.h"
#include "app/system/Platform.h"

#if !defined(_WIN32)
#include <csignal>
#endif

#include <filesystem>
#include <string_view>

int main(int argc, char** argv) {
    if (argc == 4 && std::string_view(argv[1]) == "--b-music-apply-update") {
        return Platform::applyUpdate(std::filesystem::path(argv[2]), std::filesystem::path(argv[3])) ? 0 : 1;
    }
#if defined(_WIN32)
    Platform::registerAppIdentity();
#else
    std::signal(SIGPIPE, SIG_IGN);
#endif
    return ImGuiApp::run();
}
