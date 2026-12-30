#include "gs_present_rate.h"
#include <chrono>
#include <cmath>
#include <cstdlib>

int main() {
    using Rate = drakengard::GsPresentRate;
    using namespace std::chrono_literals;
    const Rate::Clock::time_point start{};
    auto check = [](bool condition) { if (!condition) std::abort(); };
    auto near = [](double actual, double expected) { return std::abs(actual - expected) < 1e-9; };

    // Sixty swaps over three seconds: 20 fresh requests/s, but only 10 sources/s.
    Rate progressive;
    check(!progressive.observe(start, std::nullopt));
    unsigned windows = 0;
    for (uint64_t request = 1; request <= 60; ++request) {
        const auto report = progressive.observe(start + std::chrono::milliseconds(request * 50),
            Rate::Observation{Rate::Mode::HostProgressive, request, (request - 1) / 2});
        if (report) {
            ++windows;
            check(near(report->requestFps, 20.0));
            check(near(report->sourceFps, 10.0));
            check(report->repeatedSources == 10);
        }
    }
    check(windows == 3);

    // Nearest-rank percentiles preserve the alternating 5/95 ms cadence.
    Rate varied;
    check(!varied.observe(start, std::nullopt));
    auto now = start;
    for (uint64_t frame = 0; frame < 20; ++frame) {
        now += 5ms;
        const auto report = varied.observe(now, Rate::Observation{Rate::Mode::Live, frame, frame});
        check(!report);
        if (frame + 1 < 20) now += ((frame % 2) == 0 ? 0ms : 90ms);
    }
    const auto variedReport = varied.observe(start + 1s, std::nullopt);
    check(variedReport && near(variedReport->requestFps, 20.0));
    check(near(variedReport->sourceFps, 20.0));
    check(variedReport->frameMsP50 && near(*variedReport->frameMsP50, 5.0));
    check(variedReport->frameMsP95 && near(*variedReport->frameMsP95, 95.0));
    check(variedReport->frameMsMax && near(*variedReport->frameMsMax, 95.0));

    // Duplicate swaps, out-of-order identities, skipped/failed presents and zero are safe.
    Rate edges;
    check(!edges.observe(start, std::nullopt));
    check(!edges.observe(start + 100ms, Rate::Observation{Rate::Mode::Live, 0, 10}));
    check(!edges.observe(start + 200ms, Rate::Observation{Rate::Mode::Live, 0, 10}));
    check(!edges.observe(start + 300ms, Rate::Observation{Rate::Mode::Live, 1, 10}));
    check(!edges.observe(start + 350ms, Rate::Observation{Rate::Mode::Live, 0, 10}));
    check(!edges.observe(start + 400ms, Rate::Observation{Rate::Mode::Live, 2, 9}));
    check(!edges.observe(start + 500ms, std::nullopt));
    const auto recovered = edges.observe(start + 600ms, Rate::Observation{Rate::Mode::Live, 2, 11});
    check(!recovered);
    const auto edgeReport = edges.observe(start + 1s, std::nullopt);
    check(edgeReport && near(edgeReport->requestFps, 3.0));
    check(near(edgeReport->sourceFps, 2.0) && edgeReport->repeatedSources == 1);
    check(edgeReport->frameMsMax && near(*edgeReport->frameMsMax, 500.0));
    const auto idle = edges.observe(start + 2s, std::nullopt);
    check(idle && idle->requestFps == 0 && idle->sourceFps == 0 && idle->repeatedSources == 0);
    check(!idle->frameMsP50 && !idle->frameMsP95 && !idle->frameMsMax);

    // Each identity mode has its own monotonic baseline.
    Rate transitions;
    check(!transitions.observe(start, std::nullopt));
    check(!transitions.observe(start + 100ms, Rate::Observation{Rate::Mode::HostProgressive, 50, 0}));
    check(!transitions.observe(start + 200ms, Rate::Observation{Rate::Mode::HostTick, 1, 1}));
    check(!transitions.observe(start + 300ms, Rate::Observation{Rate::Mode::Live, 0, 0}));
    check(!transitions.observe(start + 400ms, Rate::Observation{Rate::Mode::HostProgressive, 51, 1}));
    const auto transitionReport = transitions.observe(start + 1s, std::nullopt);
    check(transitionReport && transitionReport->requestFps == 4.0 && transitionReport->sourceFps == 4.0);
}
