#include "gs_scanout.h"
#include <cstdlib>
#include <vector>

namespace {
void check(bool value) { if (!value) std::abort(); }
}

int main() {
    using namespace drakengard;
    check(hostScanoutRowStep(3) == 2);
    check(hostScanoutRowStep(3, true) == 1);
    check(hostScanoutRowStep(2) == 1);
    check(hostScanoutRowStep(0) == 1);
    check(hostFieldSampleOffset(3, 0) == 0.30f);
    check(hostFieldSampleOffset(3, 0, true) == 0.0f);
    check(hostFieldSampleOffset(3, 1) == -0.30f);
    check(hostFieldSampleOffset(2, 1) == 0.0f);

    check(gsScanoutReadHeight(511, 3) == 256);
    check(gsScanoutReadHeight(480, 3, true) == 480);
    check(gsScanoutReadHeight(511, 2) == 511);
    check(gsScanoutReadHeight(448, 3) == 224);
    check(gsScanoutReadHeight(63, 3) == 32);
    check(gsScanoutReadHeight(1, 3) == 1);
    check(gsScanoutReadHeight(0, 3) == 0);

    // Odd interlaced height: exact-size buffer, row y holds byte y, then each
    // row y must duplicate source row y/2 (510 copies the untouched row 255).
    {
        constexpr uint32_t stride = 1, height = 511;
        std::vector<uint8_t> pixels(stride * height);
        for (uint32_t y = 0; y < height; ++y) pixels[y] = uint8_t(y);
        expandGsFrameScanout(pixels, stride, height, 3);
        for (uint32_t y : {0u, 1u, 2u, 509u, 510u})
            check(pixels[y] == uint8_t(y / 2));
        check(pixels[510] == 255);
    }

    // Even interlaced height expands the same way.
    {
        constexpr uint32_t stride = 1, height = 448;
        std::vector<uint8_t> pixels(stride * height);
        for (uint32_t y = 0; y < height; ++y) pixels[y] = uint8_t(y);
        expandGsFrameScanout(pixels, stride, height, 3);
        for (uint32_t y : {0u, 1u, 2u, 446u, 447u})
            check(pixels[y] == uint8_t(y / 2));
        check(pixels[447] == 223);
    }
}
