#include "gs_present_rate.h"
#include <chrono>
#include <cmath>
#include <cstdlib>

int main() {
    using Rate = drakengard::GsPresentRate;
    using namespace std::chrono_literals;
    Rate rate;
    const Rate::Clock::time_point start{};
    auto check = [](bool condition) { if (!condition) std::abort(); };
    check(!rate.observe(start, std::nullopt));
    check(!rate.observe(start + 100ms, 0));
    check(!rate.observe(start + 200ms, 0));
    check(!rate.observe(start + 400ms, 7));
    check(!rate.observe(start + 500ms, 3));
    check(!rate.observe(start + 600ms, 7));
    auto first = rate.observe(start + 1s, 7);
    check(first && std::abs(*first - 2.0) < 1e-9);
    auto idle = rate.observe(start + 2s, 7);
    check(idle && *idle == 0.0);
    auto skipped = rate.observe(start + 3s, std::nullopt);
    check(skipped && *skipped == 0.0);
    auto resumed = rate.observe(start + 3500ms, 12);
    check(!resumed);
    auto delayed = rate.observe(start + 5s, 15);
    check(delayed && std::abs(*delayed - 1.0) < 1e-9);
}
