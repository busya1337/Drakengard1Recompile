#pragma once

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <exception>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

class GS;

namespace drakengard {

void processGsGifPacketOnWorker(GS* gs, const uint8_t* data, uint32_t sizeBytes);

class GsGifWorker {
public:
    explicit GsGifWorker(GS* gs) : m_gs(gs), m_thread([this] { run(); }) {}

    ~GsGifWorker() {
        stop();
    }

    void enqueue(const uint8_t* data, uint32_t sizeBytes) {
        if (!data && sizeBytes)
            throw std::invalid_argument("null GS GIF packet data");
        std::vector<uint8_t> packet;
        if (sizeBytes)
            packet.assign(data, data + sizeBytes);
        {
            std::lock_guard lock(m_mutex);
            if (m_stopping)
                throw std::runtime_error("GS GIF worker is shutting down");
            m_queue.push_back(std::move(packet));
        }
        m_ready.notify_one();
    }

    bool isWorkerThread() const noexcept {
        return m_thread.get_id() == std::this_thread::get_id();
    }

    void drain() {
        if (isWorkerThread())
            return;
        std::exception_ptr failure;
        {
            std::unique_lock lock(m_mutex);
            m_idle.wait(lock, [&] { return m_queue.empty() && !m_active; });
            failure = std::exchange(m_failure, {});
        }
        if (failure)
            std::rethrow_exception(failure);
    }

    void stop() {
        {
            std::lock_guard lock(m_mutex);
            m_stopping = true;
        }
        m_ready.notify_one();
        if (m_thread.joinable() && !isWorkerThread())
            m_thread.join();
    }

private:
    void run() {
        for (;;) {
            std::vector<uint8_t> packet;
            {
                std::unique_lock lock(m_mutex);
                m_ready.wait(lock, [&] { return m_stopping || !m_queue.empty(); });
                if (m_queue.empty()) {
                    if (m_stopping)
                        return;
                    continue;
                }
                packet = std::move(m_queue.front());
                m_queue.pop_front();
                m_active = true;
            }

            try {
                processGsGifPacketOnWorker(m_gs, packet.data(), static_cast<uint32_t>(packet.size()));
            } catch (...) {
                std::lock_guard lock(m_mutex);
                if (!m_failure)
                    m_failure = std::current_exception();
            }

            {
                std::lock_guard lock(m_mutex);
                m_active = false;
                if (m_queue.empty())
                    m_idle.notify_all();
            }
        }
    }

    GS* m_gs;
    std::thread m_thread;
    std::mutex m_mutex;
    std::condition_variable m_ready;
    std::condition_variable m_idle;
    std::deque<std::vector<uint8_t>> m_queue;
    std::exception_ptr m_failure;
    bool m_active{};
    bool m_stopping{};
};

inline std::mutex& gsGifWorkerRegistryMutex() {
    static std::mutex mutex;
    return mutex;
}

inline std::unordered_map<const GS*, std::shared_ptr<GsGifWorker>>& gsGifWorkerRegistry() {
    static std::unordered_map<const GS*, std::shared_ptr<GsGifWorker>> workers;
    return workers;
}

inline std::shared_ptr<GsGifWorker> findGsGifWorker(const GS* gs) {
    std::lock_guard lock(gsGifWorkerRegistryMutex());
    const auto it = gsGifWorkerRegistry().find(gs);
    return it == gsGifWorkerRegistry().end() ? nullptr : it->second;
}

inline void enqueueGsGifPacket(GS* gs, const uint8_t* data, uint32_t sizeBytes) {
    if (!gs)
        throw std::invalid_argument("null GS GIF worker owner");
    std::shared_ptr<GsGifWorker> worker;
    {
        std::lock_guard lock(gsGifWorkerRegistryMutex());
        auto& workers = gsGifWorkerRegistry();
        auto& entry = workers[gs];
        if (!entry)
            entry = std::make_shared<GsGifWorker>(gs);
        worker = entry;
    }
    worker->enqueue(data, sizeBytes);
}

inline bool isGsGifWorkerThread(const GS* gs) {
    const auto worker = findGsGifWorker(gs);
    return worker && worker->isWorkerThread();
}

inline void drainGsGifWorker(const GS* gs) {
    if (const auto worker = findGsGifWorker(gs))
        worker->drain();
}

inline void shutdownGsGifWorker(const GS* gs) {
    const auto worker = findGsGifWorker(gs);
    if (!worker)
        return;
    worker->stop();
    std::lock_guard lock(gsGifWorkerRegistryMutex());
    auto& workers = gsGifWorkerRegistry();
    const auto it = workers.find(gs);
    if (it != workers.end() && it->second == worker)
        workers.erase(it);
}

} // namespace drakengard
