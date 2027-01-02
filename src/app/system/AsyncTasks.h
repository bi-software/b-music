#pragma once

#include "app/system/CallbackQueue.h"
#include "app/system/TaskThreads.h"

#include <functional>
#include <stop_token>
#include <string>

class AsyncTasks {
public:
    using Continuation = CallbackQueue::Callback;
    using Work = std::function<Continuation(std::stop_token)>;
    using Failure = std::function<Continuation(const std::string&)>;

    AsyncTasks() = default;
    AsyncTasks(const AsyncTasks&) = delete;
    AsyncTasks& operator=(const AsyncTasks&) = delete;
    ~AsyncTasks();

    void run(Work work, Failure fail);
    bool poll(size_t maxCallbacks = 0);
    void cancel();
    void stop();

private:
    CallbackQueue finished;
    std::stop_source stopping;
    TaskThreads workers;
};
