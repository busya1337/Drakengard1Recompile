#pragma once

#include <cstdint>
#include <cstring>
#include <immintrin.h>

#if defined(MMI_HEADER_ORDER_PROBE) && defined(MMI_PREPARED_HELPER_EXPECTED) && \
    !defined(MMI_ORDERING_TEST_MACRO)
#error mmi_isa.h was included before its required source macro
#endif

struct alignas(16) R5900Context
{
    __m128i r[32]{};
    uint32_t pc{};
    uint64_t hi{}, lo{}, hi1{}, lo1{};
};
