#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "native_phase_time.h"

class GS;

namespace drakengard {

void processGsGifPacketOnWorker(GS* gs, const uint8_t* data, uint32_t sizeBytes);

inline thread_local const GS* gsGifWorkerContext{};
inline thread_local std::optional<uint64_t> gsGifSubmissionTick;

class GsGifWorkerContext {
public:
    explicit GsGifWorkerContext(const GS* gs, std::optional<uint64_t> tick = std::nullopt)
        : m_previousGs(std::exchange(gsGifWorkerContext, gs)),
          m_previousTick(std::exchange(gsGifSubmissionTick, tick)) {}
    ~GsGifWorkerContext() {
        gsGifSubmissionTick = m_previousTick;
        gsGifWorkerContext = m_previousGs;
    }

private:
    const GS* m_previousGs;
    std::optional<uint64_t> m_previousTick;
};

class GsGifWorker {
public:
    explicit GsGifWorker(GS* gs) : m_gs(gs) {
        m_thread = std::thread([this] { run(); });
    }

    ~GsGifWorker() {
        stop();
    }

    void enqueue(const uint8_t* data, uint32_t sizeBytes, std::optional<uint64_t> tick = std::nullopt) {
        if (!data && sizeBytes)
            throw std::invalid_argument("null GS GIF packet data");
        std::vector<uint8_t> packet;
        if (sizeBytes)
            packet.assign(data, data + sizeBytes);
        bool notify;
        {
            std::lock_guard lock(m_mutex);
            if (m_stopping)
                throw std::runtime_error("GS GIF worker is shutting down");
            notify = m_queue.empty() && !m_active;
            m_outstanding.fetch_add(1, std::memory_order_release);
            try {
                m_queue.push_back({std::move(packet), tick});
            } catch (...) {
                m_outstanding.fetch_sub(1, std::memory_order_release);
                m_idle.notify_all();
                throw;
            }
        }
        if (notify)
            m_ready.notify_one();
    }

    std::mutex& submissionMutex() noexcept {
        return m_submissionMutex;
    }

    void drain() {
        if (gsGifWorkerContext == m_gs)
            return;
        if (m_outstanding.load(std::memory_order_acquire) == 0 &&
            !m_hasFailure.load(std::memory_order_acquire))
            return;
        std::exception_ptr failure;
        {
            std::unique_lock lock(m_mutex);
            if (!m_queue.empty() || m_active) {
                NativeWaitTime timing(gifDrainWaitNanoseconds, gifDrainWaitCount);
                m_idle.wait(lock, [&] { return m_queue.empty() && !m_active; });
            }
            failure = std::exchange(m_failure, {});
            m_hasFailure.store(false, std::memory_order_release);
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
        if (m_thread.joinable() && gsGifWorkerContext != m_gs)
            m_thread.join();
    }

private:
    void run() {
        std::deque<Packet> packets;
        for (;;) {
            {
                std::unique_lock lock(m_mutex);
                m_ready.wait(lock, [&] { return m_stopping || !m_queue.empty(); });
                if (m_queue.empty()) {
                    if (m_stopping)
                        return;
                    continue;
                }
                packets.swap(m_queue);
                m_active = true;
            }

            const auto batchSize = packets.size();
            while (!packets.empty()) {
                auto& packet = packets.front();
                try {
                    GsGifWorkerContext context(m_gs, packet.tick);
                    processGsGifPacketOnWorker(m_gs, packet.data.data(), static_cast<uint32_t>(packet.data.size()));
                } catch (...) {
                    std::lock_guard lock(m_mutex);
                    if (!m_failure) {
                        m_failure = std::current_exception();
                        m_hasFailure.store(true, std::memory_order_release);
                    }
                }

                packets.pop_front();
            }

            {
                std::lock_guard lock(m_mutex);
                m_active = !m_queue.empty();
                m_outstanding.fetch_sub(batchSize, std::memory_order_release);
                if (!m_active)
                    m_idle.notify_all();
            }
        }
    }

    GS* m_gs;
    std::thread m_thread;
    std::mutex m_submissionMutex;
    std::mutex m_mutex;
    std::condition_variable m_ready;
    std::condition_variable m_idle;
    struct Packet {
        std::vector<uint8_t> data;
        std::optional<uint64_t> tick;
    };
    std::deque<Packet> m_queue;
    std::exception_ptr m_failure;
    std::atomic<uint64_t> m_outstanding{};
    std::atomic<bool> m_hasFailure{};
    bool m_active{};
    bool m_stopping{};
};

inline void lockGsGifSubmissionMutex(std::unique_lock<std::mutex>& lock) {
    if (lock.try_lock())
        return;
    NativeWaitTime timing(gifSubmissionLockWaitNanoseconds, gifSubmissionLockWaitCount);
    lock.lock();
}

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

inline std::shared_ptr<GsGifWorker> getOrCreateGsGifWorker(GS* gs) {
    std::lock_guard lock(gsGifWorkerRegistryMutex());
    auto& entry = gsGifWorkerRegistry()[gs];
    if (!entry)
        entry = std::make_shared<GsGifWorker>(gs);
    return entry;
}

class GsGifWorkerSyncScope {
public:
    explicit GsGifWorkerSyncScope(const GS* gs) {
        if (gs && gsGifWorkerContext == gs)
            return;
        m_worker = getOrCreateGsGifWorker(const_cast<GS*>(gs));
        if (gsGifWorkerContext != gs) {
            m_submissionLock = std::unique_lock<std::mutex>(m_worker->submissionMutex(), std::defer_lock);
            lockGsGifSubmissionMutex(m_submissionLock);
            m_worker->drain();
        }
    }

private:
    std::shared_ptr<GsGifWorker> m_worker;
    std::unique_lock<std::mutex> m_submissionLock;
};

inline void enqueueGsGifPacket(GS* gs, const uint8_t* data, uint32_t sizeBytes,
                               std::optional<uint64_t> tick = std::nullopt) {
    if (!gs)
        throw std::invalid_argument("null GS GIF worker owner");
    const auto worker = getOrCreateGsGifWorker(gs);
    if (gsGifWorkerContext != gs) {
        std::unique_lock<std::mutex> submission(worker->submissionMutex(), std::defer_lock);
        lockGsGifSubmissionMutex(submission);
        worker->enqueue(data, sizeBytes, tick);
    } else {
        worker->enqueue(data, sizeBytes, tick);
    }
}

inline bool isGsGifWorkerThread(const GS* gs) {
    return gsGifWorkerContext == gs;
}

inline void drainGsGifWorker(const GS* gs) {
    if (gsGifWorkerContext == gs)
        return;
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
