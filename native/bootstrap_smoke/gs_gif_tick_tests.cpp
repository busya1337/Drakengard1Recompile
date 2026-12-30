#include "gs_gif_worker.h"

#include <condition_variable>
#include <iostream>
#include <mutex>
#include <vector>

struct GS {};

namespace {
std::mutex mutex;
std::condition_variable changed;
bool firstStarted = false;
bool releaseFirst = false;
bool firstTickMatched = false;
std::vector<std::optional<uint64_t>> observedTicks;
}

namespace drakengard {
void processGsGifPacketOnWorker(GS*, const uint8_t*, uint32_t) {
    std::unique_lock lock(::mutex);
    observedTicks.push_back(gsGifSubmissionTick);
    if (observedTicks.size() == 1) {
        firstTickMatched = gsGifSubmissionTick.has_value() && *gsGifSubmissionTick == 17u;
        firstStarted = true;
        changed.notify_all();
        changed.wait(lock, [] { return releaseFirst; });
    }
}
}

int main() {
    GS gs;
    const uint8_t packet = 0;
    drakengard::enqueueGsGifPacket(&gs, &packet, sizeof(packet), 17);
    {
        std::unique_lock lock(mutex);
        changed.wait(lock, [] { return firstStarted; });
    }

    drakengard::enqueueGsGifPacket(&gs, &packet, sizeof(packet), 23);
    {
        std::lock_guard lock(mutex);
        releaseFirst = true;
    }
    changed.notify_all();
    drakengard::drainGsGifWorker(&gs);
    drakengard::shutdownGsGifWorker(&gs);

    const std::vector<std::optional<uint64_t>> expected{17, 23};
    if (!firstTickMatched || observedTicks != expected) {
        std::cerr << "GS GIF worker submission ticks did not match\n";
        return 1;
    }
    return 0;
}
