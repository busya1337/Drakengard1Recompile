#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#include "gs_gpu_wgl.h"
#include "gs_gpu.h"
#include "gs_gpu_bridge.h"

using namespace drakengard::gpu_detail;

enum class Variant { General, Fast, Tri, Sprite };

bool isUnavailable(std::string_view error) {
    return error == "No suitable GS OpenGL pixel format" ||
           error == "GS WGL bootstrap failed" ||
           error == "GS rasterization requires OpenGL 4.3 core" ||
           error == "Cannot activate GS raster context" ||
           error == "OpenGL function unavailable: wglCreateContextAttribsARB";
}

void setFloat(Command& c, std::size_t i, float value) {
    std::memcpy(&c[i], &value, sizeof(value));
}

Command draw(uint32_t x, uint32_t y, uint32_t z, uint32_t color, uint32_t ztest,
             Variant variant, bool zte) {
    Command c{};
    c[0] = c[30] = x;
    c[1] = c[31] = y;
    c[2] = 0; c[3] = 1; c[4] = 0;
    c[6] = 0; c[7] = 48; c[8] = (zte ? 1u << 16 : 0u) | (ztest << 17); c[11] = 1;
    c[27] = 0; c[34] = z; c[35] = color;
    if (variant == Variant::Fast || variant == Variant::Tri) {
        c[27] = 3;
        setFloat(c, 32, float(x)); setFloat(c, 33, float(y));
        setFloat(c, 40, float(x + 2u)); setFloat(c, 41, float(y));
        setFloat(c, 48, float(x)); setFloat(c, 49, float(y + 2u));
        c[42] = c[50] = z; c[51] = color;
        if (variant == Variant::Tri) c[8] |= 3u; // Alpha test ALWAYS selects the tri shader.
    } else if (variant == Variant::Sprite) {
        c[27] = 6;
        setFloat(c, 32, float(x)); setFloat(c, 33, float(y));
        setFloat(c, 40, float(x + 1u)); setFloat(c, 41, float(y + 1u));
        c[42] = z; c[43] = color;
    }
    return c;
}

enum class TrianglePath { General, Fast, Tri };

struct Point {
    float x, y;
};

Command coverageTriangle(Point a, Point b, Point c, uint32_t color,
                         TrianglePath path, bool sourceOver) {
    Command command{};
    command[0] = 2; command[1] = 2; command[30] = 7; command[31] = 7;
    command[2] = 0; command[3] = 1; command[4] = 0;
    command[5] = path == TrianglePath::General ? 0xff000000u : 0u;
    command[6] = 0; command[7] = 48; command[8] = 1u << 17; command[11] = 1;
    command[26] = sourceOver ? 2u : 0u;
    command[27] = 3;
    if (path == TrianglePath::Tri) command[8] |= 3u; // ALWAYS alpha test selects shaderTri.
    if (sourceOver) command[9] = 0x44; // (Cs - Cd) * As / 128 + Cd.
    const Point vertices[]{a, b, c};
    const std::size_t offsets[]{32, 40, 48};
    for (std::size_t i = 0; i < 3; ++i) {
        setFloat(command, offsets[i], vertices[i].x);
        setFloat(command, offsets[i] + 1, vertices[i].y);
        command[offsets[i] + 2] = 1;
        command[offsets[i] + 3] = color;
    }
    return command;
}

std::vector<uint8_t> runTopLeftQuad(Device& d, std::vector<uint8_t>& host,
                                    TrianglePath path, bool reverse, bool sourceOver) {
    d.invalidateStorage();
    std::fill(host.begin(), host.end(), 0);
    d.ensureStorage(host.data());
    constexpr Point a{2.0625f, 2.0625f}, b{6.0625f, 2.0625f};
    constexpr Point c{6.0625f, 6.0625f}, e{2.0625f, 6.0625f};
    constexpr uint32_t firstColor = 0xff0000ffu;
    constexpr uint32_t secondColor = 0xff00ff00u;
    const auto first = reverse ? coverageTriangle(c, b, a, sourceOver ? 0x40000040u : firstColor,
                                                   path, sourceOver)
                               : coverageTriangle(a, b, c, sourceOver ? 0x40000040u : firstColor,
                                                   path, sourceOver);
    const auto second = reverse ? coverageTriangle(e, c, a, sourceOver ? 0x40000040u : secondColor,
                                                    path, sourceOver)
                                : coverageTriangle(a, c, e, sourceOver ? 0x40000040u : secondColor,
                                                    path, sourceOver);
    cmds = {first, second};
    d.submit();
    d.barrier(0x2200);
    std::vector<uint8_t> result(Device::size);
    d.bind(Device::ssbo, d.buffers[0]);
    d.read(Device::ssbo, 0, ptrdiff_t(result.size()), result.data());
    return result;
}

void checkTopLeftQuad(Device& d, std::vector<uint8_t>& host,
                      TrianglePath path, bool reverse, bool sourceOver) {
    const auto pixels = runTopLeftQuad(d, host, path, reverse, sourceOver);
    for (uint32_t y = 2; y < 6; ++y) {
        for (uint32_t x = 2; x < 6; ++x) {
            uint32_t actual{};
            std::memcpy(&actual, pixels.data() +
                        drakengard::fastAddressByteC32(0, 1, x, y), sizeof(actual));
            const uint32_t expected = sourceOver
                ? (path == TrianglePath::General ? 32u : 0x40000020u)
                : (x >= y ? 0xff0000ffu : 0xff00ff00u);
            if (actual != expected)
                throw std::runtime_error("GS top-left quad mismatch at (" +
                    std::to_string(x) + "," + std::to_string(y) + "), expected " +
                    std::to_string(expected) + ", got " + std::to_string(actual));
        }
    }
}

std::vector<uint8_t> runAxisSharedEdge(Device& d, std::vector<uint8_t>& host,
                                       TrianglePath path, bool vertical,
                                       bool reverse, bool reverseOrder, bool sourceOver) {
    d.invalidateStorage();
    std::fill(host.begin(), host.end(), 0);
    d.ensureStorage(host.data());
    std::array<Point, 3> first, second;
    if (vertical) {
        constexpr Point lt{2.0625f, 2.0625f}, rt{6.0625f, 2.0625f};
        constexpr Point lb{2.0625f, 6.0625f}, rb{6.0625f, 6.0625f};
        constexpr Point edgeTop{4.5f, 2.0625f}, edgeBottom{4.5f, 6.0625f};
        first = {lt, edgeTop, edgeBottom};
        second = {edgeTop, rb, edgeBottom};
    } else {
        constexpr Point edgeLeft{2.0625f, 4.5f}, edgeRight{6.0625f, 4.5f};
        constexpr Point upper{4.0625f, 2.0625f}, lower{4.0625f, 6.0625f};
        first = {edgeLeft, upper, edgeRight};
        second = {edgeLeft, edgeRight, lower};
    }
    if (reverse) {
        std::swap(first[1], first[2]);
        std::swap(second[1], second[2]);
    }
    const uint32_t firstColor = sourceOver ? 0x40000040u : 0xff0000ffu;
    const uint32_t secondColor = sourceOver ? 0x40000040u : 0xff00ff00u;
    const auto a = coverageTriangle(first[0], first[1], first[2], firstColor, path, sourceOver);
    const auto b = coverageTriangle(second[0], second[1], second[2], secondColor, path, sourceOver);
    cmds = reverseOrder ? std::vector<Command>{b, a} : std::vector<Command>{a, b};
    d.submit();
    d.barrier(0x2200);
    std::vector<uint8_t> result(Device::size);
    d.bind(Device::ssbo, d.buffers[0]);
    d.read(Device::ssbo, 0, ptrdiff_t(result.size()), result.data());
    return result;
}

void checkAxisSharedEdge(Device& d, std::vector<uint8_t>& host, TrianglePath path,
                         bool vertical, bool reverse, bool reverseOrder, bool sourceOver) {
    const auto pixels = runAxisSharedEdge(d, host, path, vertical, reverse, reverseOrder, sourceOver);
    const uint32_t expected = sourceOver
        ? (path == TrianglePath::General ? 32u : 0x40000020u)
        : 0xff00ff00u;
    for (uint32_t i = 2; i < 6; ++i) {
        const uint32_t x = vertical ? 4u : i, y = vertical ? i : 4u;
        uint32_t actual{};
        std::memcpy(&actual, pixels.data() +
                    drakengard::fastAddressByteC32(0, 1, x, y), sizeof(actual));
        if (actual != expected)
            throw std::runtime_error(std::string(vertical ? "vertical" : "horizontal") +
                " shared-edge mismatch at (" + std::to_string(x) + "," +
                std::to_string(y) + "), expected " + std::to_string(expected) +
                ", got " + std::to_string(actual));
    }
}

std::vector<uint8_t> runPair(Device& d, std::vector<uint8_t>& host, bool separate,
                             Variant variant, bool zte) {
    d.invalidateStorage();
    std::fill(host.begin(), host.end(), 0);
    d.ensureStorage(host.data());
    const auto a = draw(0, 0, 100, 100, 1, variant, zte);
    const auto b = draw(32, 16, 50, 200, 2, variant, zte);
    if ((a[8] & ~3u) != (zte ? 0x30000u : 0x20000u) ||
        (b[8] & ~3u) != (zte ? 0x50000u : 0x40000u))
        throw std::runtime_error("TEST register encoding mismatch");
    cmds.clear();
    if (separate) {
        cmds.push_back(a);
        d.submit();
        d.barrier(0x2200);
        cmds.clear();
        cmds.push_back(b);
        d.submit();
    } else {
        cmds.push_back(a);
        cmds.push_back(b);
        d.submit();
        if (d.plannedSegments.size() != 2u ||
            d.plannedSegments[0].i != 0u || d.plannedSegments[0].end != 1u ||
            d.plannedSegments[1].i != 1u || d.plannedSegments[1].end != 2u)
            throw std::runtime_error("cross-alias planner did not split the paired dispatches");
    }
    d.barrier(0x2200);
    std::vector<uint8_t> result(Device::size);
    d.bind(Device::ssbo, d.buffers[0]);
    d.read(Device::ssbo, 0, ptrdiff_t(result.size()), result.data());
    return result;
}

std::vector<uint8_t> runNonAdjacent(Device& d, std::vector<uint8_t>& host,
                                    bool separate, bool zte) {
    d.invalidateStorage();
    std::fill(host.begin(), host.end(), 0);
    d.ensureStorage(host.data());
    const auto a = draw(0, 0, 100, 100, 1, Variant::General, zte);
    const auto b = draw(128, 0, 150, 77, 1, Variant::General, zte);
    const auto c = draw(32, 16, 50, 200, 2, Variant::General, zte);
    if (a[2] != b[2] || b[2] != c[2] || a[6] != b[6] || b[6] != c[6] ||
        a[3] != b[3] || b[3] != c[3] || a[4] != b[4] || b[4] != c[4] ||
        a[7] != b[7] || b[7] != c[7])
        throw std::runtime_error("non-adjacent fixture does not use one framebuffer/depth target");
    cmds.clear();
    if (separate) {
        for (const auto& command : {a, b, c}) {
            cmds.assign(1, command);
            d.submit();
            d.barrier(0x2200);
        }
    } else {
        cmds = {a, b, c};
        d.submit();
        if (d.plannedSegments.size() != 2u ||
            d.plannedSegments[0].i != 0u || d.plannedSegments[0].end != 2u ||
            d.plannedSegments[1].i != 2u || d.plannedSegments[1].end != 3u)
            throw std::runtime_error("non-adjacent alias did not preserve the first access");
    }
    d.barrier(0x2200);
    std::vector<uint8_t> result(Device::size);
    d.bind(Device::ssbo, d.buffers[0]);
    d.read(Device::ssbo, 0, ptrdiff_t(result.size()), result.data());
    return result;
}

std::vector<uint8_t> runAfailDepthMask(Device& d, std::vector<uint8_t>& host, bool separate) {
    d.invalidateStorage();
    std::fill(host.begin(), host.end(), 0);
    d.ensureStorage(host.data());
    auto a = draw(0, 0, 100, 100, 1, Variant::General, true);
    auto b = draw(0, 0, 50, 200, 2, Variant::General, true);
    constexpr uint32_t depthBase = 32u * 32u;
    a[6] = b[6] = depthBase;
    a[8] = 0x32ffbu; // ZTE, ZTST=ALWAYS, alpha fail, AFAIL=ZB_ONLY.
    if (((a[8] >> 12u) & 3u) != 2u || (a[8] & 1u) == 0u ||
        ((a[8] >> 1u) & 7u) != 5u || ((a[8] >> 4u) & 255u) != 255u)
        throw std::runtime_error("AFAIL test register does not select failing ZB_ONLY");
    a[11] = 0;        // Unmasked first depth, masked second depth below.
    if (b[11] != 1u || a[6] != b[6])
        throw std::runtime_error("AFAIL fixture did not select mixed depth masks");
    cmds.clear();
    if (separate) {
        cmds.push_back(a);
        d.submit();
        d.barrier(0x2200);
        cmds.assign(1, b);
        d.submit();
    } else {
        cmds = {a, b};
        d.submit();
        if (d.plannedSegments.size() != 1u ||
            d.plannedSegments[0].i != 0u || d.plannedSegments[0].end != 2u)
            throw std::runtime_error("same-pixel AFAIL depth write was not kept in one segment");
    }
    d.barrier(0x2200);
    std::vector<uint8_t> result(Device::size);
    d.bind(Device::ssbo, d.buffers[0]);
    d.read(Device::ssbo, 0, ptrdiff_t(result.size()), result.data());
    return result;
}

std::vector<uint8_t> runLocalDepthWrite(Device& d, std::vector<uint8_t>& host,
                                        Variant variant, bool zte) {
    d.invalidateStorage();
    std::fill(host.begin(), host.end(), 0);
    d.ensureStorage(host.data());
    auto a = draw(0, 0, 100, 100, 1, variant, zte);
    auto b = draw(0, 0, 50, 200, 2, variant, zte);
    a[6] = b[6] = 32u * 32u;
    a[11] = 0;
    cmds.clear();
    cmds.push_back(a);
    cmds.push_back(b);
    d.submit();
    if (d.plannedSegments.size() != 1u || d.plannedSegments[0].end != 2u)
        throw std::runtime_error("disjoint framebuffer/depth pair was not locally grouped");
    d.barrier(0x2200);
    std::vector<uint8_t> result(Device::size);
    d.bind(Device::ssbo, d.buffers[0]);
    d.read(Device::ssbo, 0, ptrdiff_t(result.size()), result.data());
    return result;
}

std::vector<uint8_t> runTileBoundaryDraws(Device& d, std::vector<uint8_t>& host,
                                          Variant variant, bool individually) {
    struct PixelDraw { uint32_t x, y, z, color; };
    constexpr PixelDraw pixels[]{
        {15, 15, 50, 0xff0000ffu}, {16, 16, 60, 0xff00ff00u},
        {31, 31, 70, 0xffff0000u}, {32, 32, 80, 0xff00ffffu},
        {47, 16, 90, 0xffffff00u}, {48, 31, 100, 0xffff00ffu},
        {31, 31, 110, 0xff123456u}, {16, 16, 120, 0xff654321u},
    };
    d.invalidateStorage();
    std::fill(host.begin(), host.end(), 0);
    d.ensureStorage(host.data());
    std::vector<Command> commands;
    for (const auto& pixel : pixels) {
        auto command = draw(pixel.x, pixel.y, pixel.z, pixel.color, 1, variant, true);
        command[6] = 32u * 32u; // Separate depth page; ZMSK keeps it untouched.
        if (command[2] == command[6] || command[11] != 1u ||
            ((command[8] >> 17u) & 3u) != 1u)
            throw std::runtime_error("tile fixture must use separate, masked ALWAYS depth");
        commands.push_back(command);
    }

    if (individually) {
        for (const auto& command : commands) {
            cmds.assign(1, command);
            d.submit();
            d.barrier(0x2200);
        }
    } else {
        cmds = commands;
        d.submit();
        if (d.plannedSegments.size() != 1u ||
            d.plannedSegments[0].i != 0u ||
            d.plannedSegments[0].end != commands.size() ||
            (d.plannedSegments[0].tileInfo & 0x80000000u) != 0u ||
            d.tileIndices.empty())
            throw std::runtime_error("tile fixture did not select the non-sequential binned path");
    }
    d.barrier(0x2200);
    std::vector<uint8_t> result(Device::size);
    d.bind(Device::ssbo, d.buffers[0]);
    d.read(Device::ssbo, 0, ptrdiff_t(result.size()), result.data());
    return result;
}

void checkDeferredFlushPublication(Device& d, std::vector<uint8_t>& host) {
    d.invalidateStorage();
    std::fill(host.begin(), host.end(), 0);
    d.ensureStorage(host.data());
    int backend{};
    auto& bridge = drakengard::gpuBridge;
    bridge.owner.store(&backend);
    vram = host.data();
    const uint64_t deferredBytes = bridge.deferredColorBytes;
    const uint64_t deferredPublishes = bridge.deferredColorPublishes;
    cmds = {draw(0, 0, 100, 100, 1, Variant::General, false)};

    bridge.barrierColor(&backend, "Flush");
    uint32_t hostPixel{};
    std::memcpy(&hostPixel, host.data() +
                drakengard::fastAddressByteC32(0, 1, 0, 0), sizeof(hostPixel));
    if (hostPixel != 0 || !d.gpuNewerColor.any() ||
        bridge.deferredColorBytes != deferredBytes + 8192u ||
        bridge.deferredColorPublishes != deferredPublishes + 1u)
        throw std::runtime_error("Flush published color pages instead of deferring host readback");

    bridge.barrier(&backend, "test_readback");
    std::memcpy(&hostPixel, host.data() +
                drakengard::fastAddressByteC32(0, 1, 0, 0), sizeof(hostPixel));
    if (hostPixel != 100u || d.gpuNewer.any())
        throw std::runtime_error("Host readback did not publish the deferred color page");
    bridge.detach(&backend);
}

int main(int argc, char** argv) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    SetEnvironmentVariableA("DRAKENGARD_GS_GPU_TEST_MODE", nullptr);
    SetEnvironmentVariableA("DRAKENGARD_GS_DISPATCH_SELF_CHECK", nullptr);
    bool capabilityEstablished = false;
    try {
        if (!isUnavailable("GS rasterization requires OpenGL 4.3 core") ||
            isUnavailable("OpenGL function unavailable: glDispatchCompute") ||
            isUnavailable("Cannot register GS window class") ||
            isUnavailable("synthetic shader compile failure"))
            throw std::runtime_error("GPU capability skip classification is incorrect");
        if (!drakengard::useGpuRaster()) {
            std::puts("GS cross-alias GPU test skipped: GPU raster explicitly disabled");
            return 77;
        }
        drakengard::initializeRasterDevice();
        capabilityEstablished = true;
        if (argc == 2 && std::string_view(argv[1]) == "--test-renderer-failure")
            throw std::runtime_error("injected renderer failure after GPU capability established");
        std::vector<uint8_t> host(Device::size);
        drakengard::runGpuTask([&] {
            auto& d = gpuDevice();
            checkDeferredFlushPublication(d, host);
            for (const auto variant : {Variant::General, Variant::Fast, Variant::Tri, Variant::Sprite})
                for (bool zte : {true, false}) {
                    const auto reference = runPair(d, host, true, variant, zte);
                    const auto planned = runPair(d, host, false, variant, zte);
                    if (reference != planned)
                        throw std::runtime_error("planned output differs from two ordered dispatches");
                    uint32_t aPixel{}, bPixel{};
                    std::memcpy(&aPixel, planned.data() +
                                drakengard::fastAddressByteC32(0, 1, 0, 0), sizeof(aPixel));
                    std::memcpy(&bPixel, planned.data() +
                                drakengard::fastAddressByteC32(0, 1, 32, 16), sizeof(bPixel));
                    if (aPixel != 100u || bPixel != 0u)
                        throw std::runtime_error("GEQUAL alias pair output mismatch (expected A=100, B=0)");
                    if (zte) {
                        const auto ordered = runNonAdjacent(d, host, true, true);
                        const auto planned = runNonAdjacent(d, host, false, true);
                        if (ordered != planned)
                            throw std::runtime_error("non-adjacent planned output differs from ordered dispatches");
                        uint32_t first{}, middle{}, last{};
                        std::memcpy(&first, planned.data() +
                                    drakengard::fastAddressByteC32(0, 1, 0, 0), sizeof(first));
                        std::memcpy(&middle, planned.data() +
                                    drakengard::fastAddressByteC32(0, 1, 128, 0), sizeof(middle));
                        std::memcpy(&last, planned.data() +
                                    drakengard::fastAddressByteC32(0, 1, 32, 16), sizeof(last));
                        if (first != 100u || middle != 77u || last != 0u)
                            throw std::runtime_error("non-adjacent alias output mismatch (expected 100,77,0)");
                    }
                    const auto localDepth = runLocalDepthWrite(d, host, variant, zte);
                    uint32_t rejected{};
                    std::memcpy(&rejected, localDepth.data() +
                                drakengard::fastAddressByteC32(0, 1, 0, 0), sizeof(rejected));
                    if (rejected != 100u)
                        throw std::runtime_error("local ALWAYS depth write was not visible to later GEQUAL");
                }
            const auto afailReference = runAfailDepthMask(d, host, true);
            const auto afailPlanned = runAfailDepthMask(d, host, false);
            if (afailReference != afailPlanned)
                throw std::runtime_error("AFAIL/mixed-depth-mask output differs from ordered dispatches");
            uint32_t afailFrame{}, afailDepth{};
            constexpr uint32_t depthBase = 32u * 32u;
            std::memcpy(&afailFrame, afailPlanned.data() +
                        drakengard::fastAddressByteC32(0, 1, 0, 0), sizeof(afailFrame));
            std::memcpy(&afailDepth, afailPlanned.data() +
                        (drakengard::fastAddressByteC32(depthBase, 1, 0, 0) ^ 6144u),
                        sizeof(afailDepth));
            if (afailFrame != 0u || afailDepth != 100u)
                throw std::runtime_error("AFAIL=ZB_ONLY/mixed-mask framebuffer/depth words mismatch");
            for (const bool reverse : {false, true}) {
                checkTopLeftQuad(d, host, TrianglePath::General, reverse, true);
                checkTopLeftQuad(d, host, TrianglePath::Tri, reverse, true);
                checkTopLeftQuad(d, host, TrianglePath::Fast, reverse, false);
            }
            for (const auto path : {TrianglePath::General, TrianglePath::Tri})
                for (const bool vertical : {false, true})
                    for (const bool reverse : {false, true})
                        for (const bool reverseOrder : {false, true})
                            checkAxisSharedEdge(d, host, path, vertical, reverse, reverseOrder, true);
            for (const bool vertical : {false, true})
                for (const bool reverse : {false, true})
                    for (const bool reverseOrder : {false, true})
                        checkAxisSharedEdge(d, host, TrianglePath::Fast, vertical,
                                            reverse, reverseOrder, false);
            for (const auto variant : {Variant::General, Variant::Fast, Variant::Tri, Variant::Sprite}) {
                const auto ordered = runTileBoundaryDraws(d, host, variant, true);
                const auto binned = runTileBoundaryDraws(d, host, variant, false);
                if (ordered != binned)
                    throw std::runtime_error("binned tile-boundary draws differ from ordered full-VRAM output");
            }
        });
    } catch (const std::exception& e) {
        if (!capabilityEstablished && isUnavailable(e.what())) {
            std::fprintf(stderr, "GS cross-alias GPU test skipped: %s\n", e.what());
            return 77;
        }
        std::fprintf(stderr, "GS cross-alias GPU test failed: %s\n", e.what());
        return 1;
    }
    std::puts("GS cross-framebuffer/depth alias dispatch ordering passed");
    std::puts("GS top-left triangle coverage passed");
    std::puts("GS binned tile-order full-VRAM equivalence passed");
    return 0;
}
