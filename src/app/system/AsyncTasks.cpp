#include "app/system/AsyncTasks.h"

#include <exception>
#include <utility>

AsyncTasks::~AsyncTasks() {
    stop();
}

void AsyncTasks::run(Work work, Failure fail) {
    workers.start([this, work = std::move(work), fail = std::move(fail), token = stopping.get_token()] {
        Continuation next;
        try {
            next = work(token);
        } catch (const std::exception& error) {
            next = fail ? fail(error.what()) : nullptr;
        }
        finished.post(std::move(next));
    });
}

bool AsyncTasks::poll(size_t maxCallbacks) {
    workers.reap();
    return finished.poll(maxCallbacks);
}

void AsyncTasks::cancel() {
    stopping.request_stop();
}

void AsyncTasks::stop() {
    cancel();
    workers.joinAll();
}
