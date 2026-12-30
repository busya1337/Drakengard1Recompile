#pragma once

#include "gs_path1_capture.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <functional>
#include <memory>
#include <stdexcept>
#include <thread>

#if defined(_M_IX86) || defined(_M_X64) || defined(__i386__) || defined(__x86_64__)
#if defined(_MSC_VER)
#include <intrin.h>
#else
#include <immintrin.h>
#endif
#endif

namespace drakengard {

namespace detail {
inline bool mtvuWorkerStatsEnabled() noexcept {
    const char* value = std::getenv("DRAKENGARD_WORKER_STATS");
    return value && std::strcmp(value, "1") == 0;
}

inline uint64_t mtvuWorkerNowNs() noexcept {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

inline void mtvuWorkerAdd(std::atomic<uint64_t>& counter, uint64_t value) noexcept {
    counter.fetch_add(value, std::memory_order_relaxed);
}
}

class MtvuWorker;
inline thread_local MtvuWorker* mtvuProducer = nullptr;

namespace detail {
inline void mtvuWaitForChange(const std::atomic<uint64_t>& counter,
                              uint64_t observed) noexcept {
    for (unsigned i = 0; i < 256; ++i) {
        if (counter.load(std::memory_order_acquire) != observed)
            return;
#if defined(_M_IX86) || defined(_M_X64) || defined(__i386__) || defined(__x86_64__)
        _mm_pause();
#else
        std::atomic_signal_fence(std::memory_order_seq_cst);
#endif
    }
    counter.wait(observed, std::memory_order_acquire);
}
}

class MtvuWorker {
    static constexpr uint32_t MaxPacketBytes = 64u * 1024u;
    static constexpr uint64_t SlotCount = 8;

    struct Slot {
        std::array<uint8_t, MaxPacketBytes> data;
        uint32_t size{};
        GsKickOrigin origin{};
    };

public:
    struct Stats {
        uint64_t runs{}, kicks{}, maxQueueDepth{};
        uint64_t producerActiveNs{}, producerWaits{}, producerWaitNs{};
        uint64_t consumerWaits{}, consumerWaitNs{}, overlapKicks{}, overlapNs{};
        bool enabled{};
    };

    MtvuWorker()
        : m_slots(std::make_unique<Slot[]>(SlotCount)),
          m_collectStats(detail::mtvuWorkerStatsEnabled()),
          m_thread([this] { workerLoop(); }) {}

    MtvuWorker(const MtvuWorker&) = delete;
    MtvuWorker& operator=(const MtvuWorker&) = delete;

    ~MtvuWorker() {
        m_stopping.store(true, std::memory_order_release);
        m_jobSequence.fetch_add(1, std::memory_order_release);
        m_jobSequence.notify_one();
        if (m_thread.joinable())
            m_thread.join();
        reportStats();
    }

    Stats stats() const noexcept {
        return {
            m_statsRuns.load(std::memory_order_relaxed),
            m_statsKicks.load(std::memory_order_relaxed),
            m_statsMaxQueueDepth.load(std::memory_order_relaxed),
            m_statsProducerActiveNs.load(std::memory_order_relaxed),
            m_statsProducerWaits.load(std::memory_order_relaxed),
            m_statsProducerWaitNs.load(std::memory_order_relaxed),
            m_statsConsumerWaits.load(std::memory_order_relaxed),
            m_statsConsumerWaitNs.load(std::memory_order_relaxed),
            m_statsOverlapKicks.load(std::memory_order_relaxed),
            m_statsOverlapNs.load(std::memory_order_relaxed),
            m_collectStats
        };
    }

    template<class Run, class Consume>
    void run(Run&& execute, Consume&& consume) {
        if (m_running.test_and_set(std::memory_order_acquire))
            throw std::logic_error("recursive or concurrent MTVU worker run");
        struct RunOwner {
            std::atomic_flag& flag;
            ~RunOwner() { flag.clear(std::memory_order_release); }
        } owner{m_running};

        auto job = [&execute] { std::invoke(execute); };
        m_head.store(0, std::memory_order_relaxed);
        m_tail.store(0, std::memory_order_relaxed);
        m_jobFailure = {};
        m_jobDone.store(false, std::memory_order_relaxed);
        m_jobStartedNs.store(0, std::memory_order_relaxed);
        m_jobFinishedNs.store(0, std::memory_order_relaxed);
        m_executeContext = &job;
        using Job = decltype(job);
        m_execute = [](void* context) {
            std::invoke(*static_cast<Job*>(context));
        };
        m_jobSequence.fetch_add(1, std::memory_order_release);
        m_jobSequence.notify_one();
        if (m_collectStats)
            detail::mtvuWorkerAdd(m_statsRuns, 1);

        std::exception_ptr consumeFailure;
        for (;;) {
            const auto tail = m_tail.load(std::memory_order_relaxed);
            const auto head = m_head.load(std::memory_order_acquire);
            if (tail != head) {
                Slot& slot = m_slots[tail % SlotCount];
                const uint64_t consumeStarted = m_collectStats ? detail::mtvuWorkerNowNs() : 0;
                if (!consumeFailure) {
                    try {
                        std::invoke(consume, slot.data.data(), slot.size, slot.origin);
                    } catch (...) {
                        consumeFailure = std::current_exception();
                    }
                }
                if (m_collectStats) {
                    const uint64_t consumeFinished = detail::mtvuWorkerNowNs();
                    const uint64_t jobStarted = m_jobStartedNs.load(std::memory_order_acquire);
                    const uint64_t jobFinished = m_jobFinishedNs.load(std::memory_order_acquire);
                    const uint64_t overlapStart = std::max(consumeStarted, jobStarted);
                    const uint64_t overlapEnd = std::min(consumeFinished,
                        jobFinished == 0 ? consumeFinished : jobFinished);
                    if (overlapEnd > overlapStart) {
                        detail::mtvuWorkerAdd(m_statsOverlapNs, overlapEnd - overlapStart);
                        detail::mtvuWorkerAdd(m_statsOverlapKicks, 1);
                    }
                }
                m_tail.store(tail + 1, std::memory_order_release);
                signalProgress();
                continue;
            }
            if (m_jobDone.load(std::memory_order_acquire) &&
                m_tail.load(std::memory_order_relaxed) ==
                    m_head.load(std::memory_order_acquire))
                break;

            const auto progress = m_progress.load(std::memory_order_acquire);
            if (m_tail.load(std::memory_order_relaxed) ==
                    m_head.load(std::memory_order_acquire) &&
                !m_jobDone.load(std::memory_order_acquire)) {
                const uint64_t waitStarted = m_collectStats ? detail::mtvuWorkerNowNs() : 0;
                detail::mtvuWaitForChange(m_progress, progress);
                if (m_collectStats) {
                    detail::mtvuWorkerAdd(m_statsConsumerWaits, 1);
                    detail::mtvuWorkerAdd(m_statsConsumerWaitNs,
                        detail::mtvuWorkerNowNs() - waitStarted);
                }
            }
        }

        if (consumeFailure)
            std::rethrow_exception(consumeFailure);
        if (m_jobFailure)
            std::rethrow_exception(m_jobFailure);
    }

    void emit(const uint8_t* data, uint32_t size, GsKickOrigin origin) {
        if (mtvuProducer != this)
            throw std::logic_error("MTVU emit is only valid on its producer thread");
        if (!data && size)
            throw std::invalid_argument("null MTVU packet data");
        if (size > MaxPacketBytes)
            throw std::length_error("MTVU packet exceeds 64 KiB");

        const auto head = m_head.load(std::memory_order_relaxed);
        while (head - m_tail.load(std::memory_order_acquire) >= SlotCount) {
            const auto progress = m_progress.load(std::memory_order_acquire);
            if (head - m_tail.load(std::memory_order_acquire) >= SlotCount) {
                const uint64_t waitStarted = m_collectStats ? detail::mtvuWorkerNowNs() : 0;
                detail::mtvuWaitForChange(m_progress, progress);
                if (m_collectStats) {
                    detail::mtvuWorkerAdd(m_statsProducerWaits, 1);
                    detail::mtvuWorkerAdd(m_statsProducerWaitNs,
                        detail::mtvuWorkerNowNs() - waitStarted);
                }
            }
        }

        Slot& slot = m_slots[head % SlotCount];
        if (size)
            std::memcpy(slot.data.data(), data, size);
        slot.size = size;
        slot.origin = origin;
        m_head.store(head + 1, std::memory_order_release);
        if (m_collectStats) {
            detail::mtvuWorkerAdd(m_statsKicks, 1);
            uint64_t current = m_statsMaxQueueDepth.load(std::memory_order_relaxed);
            const uint64_t depth = head + 1 - m_tail.load(std::memory_order_acquire);
            while (current < depth &&
                   !m_statsMaxQueueDepth.compare_exchange_weak(current, depth, std::memory_order_relaxed)) {}
        }
        signalProgress();
    }

private:
    void signalProgress() noexcept {
        m_progress.fetch_add(1, std::memory_order_release);
        m_progress.notify_all();
    }

    void reportStats() const {
        if (!m_collectStats)
            return;
        const auto s = stats();
        std::fprintf(stderr,
            "[mtvu-worker-stats] runs=%llu kicks=%llu max_queue_depth=%llu "
            "producer_active_ms=%.3f producer_waits=%llu producer_wait_ms=%.3f "
            "consumer_waits=%llu consumer_wait_ms=%.3f overlap_kicks=%llu overlap_ms=%.3f\n",
            static_cast<unsigned long long>(s.runs),
            static_cast<unsigned long long>(s.kicks),
            static_cast<unsigned long long>(s.maxQueueDepth),
            static_cast<double>(s.producerActiveNs) / 1'000'000.0,
            static_cast<unsigned long long>(s.producerWaits),
            static_cast<double>(s.producerWaitNs) / 1'000'000.0,
            static_cast<unsigned long long>(s.consumerWaits),
            static_cast<double>(s.consumerWaitNs) / 1'000'000.0,
            static_cast<unsigned long long>(s.overlapKicks),
            static_cast<double>(s.overlapNs) / 1'000'000.0);
    }

    void workerLoop() {
        uint64_t observed = 0;
        for (;;) {
            auto sequence = m_jobSequence.load(std::memory_order_acquire);
            while (sequence == observed) {
                if (m_stopping.load(std::memory_order_acquire))
                    return;
                detail::mtvuWaitForChange(m_jobSequence, sequence);
                sequence = m_jobSequence.load(std::memory_order_acquire);
            }
            observed = sequence;
            if (m_stopping.load(std::memory_order_acquire))
                return;

            const auto execute = m_execute;
            void* const context = m_executeContext;
            auto* const previousProducer = mtvuProducer;
            mtvuProducer = this;
            const uint64_t jobStarted = m_collectStats ? detail::mtvuWorkerNowNs() : 0;
            if (m_collectStats)
                m_jobStartedNs.store(jobStarted, std::memory_order_release);
            try {
                execute(context);
            } catch (...) {
                m_jobFailure = std::current_exception();
            }
            const uint64_t jobFinished = m_collectStats ? detail::mtvuWorkerNowNs() : 0;
            if (m_collectStats) {
                m_jobFinishedNs.store(jobFinished, std::memory_order_release);
                detail::mtvuWorkerAdd(m_statsProducerActiveNs, jobFinished - jobStarted);
            }
            mtvuProducer = previousProducer;
            m_execute = nullptr;
            m_executeContext = nullptr;
            m_jobDone.store(true, std::memory_order_release);
            signalProgress();
        }
    }

    std::unique_ptr<Slot[]> m_slots;
    std::atomic_flag m_running = ATOMIC_FLAG_INIT;
    std::atomic<uint64_t> m_head{};
    std::atomic<uint64_t> m_tail{};
    std::atomic<uint64_t> m_progress{};
    std::atomic<uint64_t> m_jobSequence{};
    std::atomic<bool> m_jobDone{true};
    std::atomic<bool> m_stopping{};
    bool m_collectStats = false;
    std::atomic<uint64_t> m_statsRuns{};
    std::atomic<uint64_t> m_statsKicks{};
    std::atomic<uint64_t> m_statsMaxQueueDepth{};
    std::atomic<uint64_t> m_statsProducerActiveNs{};
    std::atomic<uint64_t> m_statsProducerWaits{};
    std::atomic<uint64_t> m_statsProducerWaitNs{};
    std::atomic<uint64_t> m_statsConsumerWaits{};
    std::atomic<uint64_t> m_statsConsumerWaitNs{};
    std::atomic<uint64_t> m_statsOverlapKicks{};
    std::atomic<uint64_t> m_statsOverlapNs{};
    std::atomic<uint64_t> m_jobStartedNs{};
    std::atomic<uint64_t> m_jobFinishedNs{};
    void* m_executeContext{};
    void (*m_execute)(void*){};
    std::exception_ptr m_jobFailure;
    std::thread m_thread;
};

} // namespace drakengard
