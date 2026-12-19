#pragma once

#include <string>

namespace Updates {

    enum class Status { Idle, Checking, Current, Available, Unpublished, Failed };

    struct Result {
        Status status = Status::Idle;
        std::string version;
    };

    void start();
    void poll();
    void stop();
    bool automatic();
    void setAutomatic(bool enabled);
    const Result& result();
    void check();
    void openRelease();
}
