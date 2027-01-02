#pragma once

#include <deque>
#include <functional>
#include <mutex>
#include <utility>

// Producers may post from any thread; the owner polls and runs callbacks.
// Producers must be stopped before the queue is destroyed.
class CallbackQueue {
public:
    using Callback = std::function<void()>;

    void post(Callback next) {
        if (!next) {
            return;
        }
        std::lock_guard<std::mutex> guard(lock);
        pending.push_back(std::move(next));
    }

    // Take one batch so callbacks run outside the lock and may post or poll again.
    bool poll(size_t maxCount = 0) {
        std::deque<Callback> ready;
        bool more = false;
        {
            std::lock_guard<std::mutex> guard(lock);
            if (maxCount == 0 || pending.size() <= maxCount) {
                ready.swap(pending);
            } else {
                for (size_t i = 0; i < maxCount; i++) {
                    ready.push_back(std::move(pending.front()));
                    pending.pop_front();
                }
                more = !pending.empty();
            }
        }
        for (Callback& next : ready) {
            next();
        }
        if (!more && !ready.empty()) {
            std::lock_guard<std::mutex> guard(lock);
            more = !pending.empty();
        }
        return more;
    }

private:
    std::mutex lock;
    std::deque<Callback> pending;
};
