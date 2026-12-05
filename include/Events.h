#pragma once

#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <queue>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Events {

class EventLoop {
public:
    struct Mailbox {
        std::mutex mtx;
        std::condition_variable cv;
        std::queue<std::function<void()>> tasks;
        std::atomic<bool> stopRequested{false};
    };
private:
    static inline std::mutex registryMtx;
    static inline std::unordered_map<std::thread::id, std::shared_ptr<Mailbox>> mailboxes;

public:
    static std::shared_ptr<Mailbox> getMailbox(std::thread::id id = std::this_thread::get_id()) {
        std::lock_guard<std::mutex> lock(registryMtx);
        auto& mb = mailboxes[id];
        if (!mb) {
            mb = std::make_shared<Mailbox>();
        }
        return mb;
    }

    static void addTask(const std::shared_ptr<Mailbox>& mb, std::function<void()> task) {
        {
            std::lock_guard<std::mutex> lock(mb->mtx);
            mb->tasks.push(task);
        }
        mb->cv.notify_all();
    }

    static void run() {
        const auto mb = getMailbox();

        while (true) {
            std::queue<std::function<void()>> localTasks;
            {
                std::unique_lock<std::mutex> lock(mb->mtx);
                mb->cv.wait(lock, [&] {
                    return !mb->tasks.empty() || mb->stopRequested.load();
                });

                if (mb->stopRequested.load() && mb->tasks.empty()) {
                    break;
                }

                std::swap(localTasks, mb->tasks);
            }
            while (!localTasks.empty()) {
                localTasks.front()();
                localTasks.pop();
            }
        }
    }

    static void stop(const std::thread::id id) {
        const auto mb = getMailbox(id);
        mb->stopRequested.store(true);
        mb->cv.notify_all();
    }
    static void stopAll() {
        std::vector<std::shared_ptr<Mailbox>> allMailboxes;
        {
            std::lock_guard<std::mutex> lock(registryMtx);
            allMailboxes.reserve(mailboxes.size());
            for (auto& [id, mb] : mailboxes) {
                if (mb) {
                    allMailboxes.push_back(mb);
                }
            }

            for (auto& mb : allMailboxes) {
                {
                    std::lock_guard<std::mutex> lock(mb->mtx);
                    mb->stopRequested.store(true);
                }
                mb->cv.notify_all();
            }
        }
    }
};

class Connection {
    private:
        std::shared_ptr<std::atomic<bool>> attached;

    public:
        Connection() = default;
        explicit Connection(std::shared_ptr<std::atomic<bool>> flag)
            : attached(std::move(flag)) {}

        void disconnect() {
            if (attached) {
                attached->store(false);
            }
        }

        bool isConnected() const {
            return attached && attached->load();
        }
};

template <typename... FireArgs>
class Event {
    private:
        struct Listener {
            std::shared_ptr<EventLoop::Mailbox> targetMailbox;
            std::function<void(FireArgs...)> callback;
            std::thread::id threadId{};
        };
        struct ConnectionSlot {
            std::shared_ptr<EventLoop::Mailbox> targetMailbox;
            std::function<void(FireArgs...)> callback;
            std::thread::id threadId{};
            std::shared_ptr<std::atomic<bool>> attached;
            bool once = false;
        };

        std::vector<Listener> listeners;
        std::vector<ConnectionSlot> connections;
        std::vector<Connection> onceConnections;
        mutable std::mutex mtx;
        size_t nextId = 0;

    public:

        template <typename Func>
        void onEvent(Func&& callback) {
            auto mb = EventLoop::getMailbox();
            std::lock_guard<std::mutex> lock(mtx);
            listeners.push_back(Listener{
               .targetMailbox = std::move(mb),
                .callback = std::function<void(FireArgs...)>(std::forward<Func>(callback)),
                .threadId = std::this_thread::get_id()
            });
        }

        template <typename Func>
        Connection connect(Func&& callback) {
            auto mb = EventLoop::getMailbox();
            auto flag = std::make_shared<std::atomic<bool>>(true);

            std::lock_guard<std::mutex> lock(mtx);
            connections.push_back(ConnectionSlot{
                .targetMailbox = std::move(mb),
                .callback = std::function<void(FireArgs...)>(std::forward<Func>(callback)),
                .threadId = std::this_thread::get_id(),
                .attached = flag
            });

            return Connection(flag);
        }

        template <typename Func>
        void once(Func&& callback) {
            auto mb = EventLoop::getMailbox();
            auto flag = std::make_shared<std::atomic<bool>>(true);

            std::lock_guard<std::mutex> lock(mtx);
            connections.push_back(ConnectionSlot{
                .targetMailbox = std::move(mb),
                .callback = std::function<void(FireArgs...)>(std::forward<Func>(callback)),
                .threadId = std::this_thread::get_id(),
                .attached = flag,
                .once = true
            });
            onceConnections.emplace_back(flag); // push back a raw connection object
        }

        void fireEvent(FireArgs... args, const std::thread::id threadId = {}) {
            std::vector<Listener> listenersCopy;
            std::vector<ConnectionSlot> connectionsCopy;
            {
                std::lock_guard<std::mutex> lock(mtx);

                std::erase_if(connections, [](const ConnectionSlot& c) {
                    return !c.attached->load();
                });
                listenersCopy = listeners;
                connectionsCopy = connections;
            }

            auto sharedArgs = std::make_shared<std::tuple<std::decay_t<FireArgs>...>>(std::move(args)...);

            if (threadId != std::thread::id{}) { // fire only event's in certain thread
                for (auto& listener : listenersCopy) {
                    if (threadId == listener.threadId) {
                        EventLoop::addTask(listener.targetMailbox, [cb = listener.callback, sharedArgs]() {
                            std::apply(cb, *sharedArgs);
                        });
                    }
                }
                for (auto& connection : connectionsCopy) {
                    if (threadId == connection.threadId) {
                        EventLoop::addTask(connection.targetMailbox, [cb = connection.callback, attached = connection.attached, isOnce = connection.once, sharedArgs]() {
                            if (attached->load()) {
                                attached->store(false);
                            }
                           std::apply(cb, *sharedArgs);
                        });
                    }
                }
            }
            else { // fire events in every thread
                for (auto& listener : listenersCopy) {
                    EventLoop::addTask(listener.targetMailbox, [cb = listener.callback, sharedArgs]() {
                        std::apply(cb, *sharedArgs);
                    });
                }
                for (auto& connection : connectionsCopy) {
                    EventLoop::addTask(connection.targetMailbox, [cb = connection.callback, attached = connection.attached, isOnce = connection.once, sharedArgs]() {
                        if (attached->load()) {
                            if (isOnce) {
                                attached->store(false);
                            }
                            std::apply(cb, *sharedArgs);
                        }
                    });
                }
            }
        }
};
}