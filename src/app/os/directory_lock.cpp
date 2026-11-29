#include "os/fs.hpp"
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>

namespace voyemu::os {
namespace {
// The arrival order of the threads of this process waiting for each locked directory.
struct DirectoryQueues {
    std::mutex mutex;
    std::condition_variable changed;
    std::map<std::pair<std::uint64_t, std::uint64_t>, std::deque<std::uint64_t>> waiting;
    std::uint64_t next = 0;
};

DirectoryQueues &directory_queues() {
    static DirectoryQueues queues;

    return queues;
}
} // namespace

bool DirectoryLock::enter_queue(std::chrono::steady_clock::time_point deadline) {
    auto &queues = directory_queues();
    std::unique_lock lock(queues.mutex);

    ticket_ = ++queues.next;
    auto &line = queues.waiting[{device_, inode_}];
    line.push_back(ticket_);

    return queues.changed.wait_until(lock, deadline, [&] {
        return line.front() == ticket_;
    });
}

DirectoryLock::~DirectoryLock() {
    if (status_ == Status::held) {
        leave_queue();
    }
}

DirectoryLock::Status DirectoryLock::status() const {
    return status_;
}

void DirectoryLock::leave_queue() {
    release_handle();

    if (!ticket_) {
        return;
    }

    auto &queues = directory_queues();
    {
        std::lock_guard lock(queues.mutex);
        const auto line = queues.waiting.find({device_, inode_});
        std::erase(line->second, ticket_);

        if (line->second.empty()) {
            queues.waiting.erase(line);
        }
    }
    ticket_ = 0;
    queues.changed.notify_all();
}
} // namespace voyemu::os
