#pragma once

#include "scheduler_test_support.h"

class EeDeviceSafePoint {
public:
    void advance(EeScheduler &, PS2Runtime &, uint64_t, bool, const R5900Context *) {}
};
