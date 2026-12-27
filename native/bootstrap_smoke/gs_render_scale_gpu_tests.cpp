#define GL_GLEXT_PROTOTYPES
#include "gs_gpu_bridge.h"
#include "gs_gpu_progressive_present.h"
#include "gs_gpu_glx.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
using namespace drakengard;
using GlxCreateContext = GLXContext (*)(Display*, GLXFBConfig, GLXContext, Bool, const int*);
constexpr unsigned kWidth = 640, kHeight = 480;
constexpr unsigned kScaledWidth = 2 * kWidth, kScaledHeight = 2 * kHeight;

struct UiContext {
    Display* display{};
    GLXContext context{};
    GLXPbuffer pbuffer{};
    GLuint texture{};
    ~UiContext() {
        if (!display) return;
        if (context && glXMakeCurrent(display, pbuffer, context) && texture)
            glDeleteTextures(1, &texture);
        if (glXGetCurrentContext() == context || glXGetCurrentDisplay() == display)
            glXMakeCurrent(display, None, nullptr);
        if (pbuffer) glXDestroyPbuffer(display, pbuffer);
        if (context) glXDestroyContext(display, context);
        XCloseDisplay(display);
    }
};

void makeUiContext(UiContext& ui) {
    ui.display = XOpenDisplay(nullptr);
    if (!ui.display) throw std::runtime_error("cannot open X display");
    const int attrs[] = {GLX_X_RENDERABLE, True, GLX_DRAWABLE_TYPE, GLX_PBUFFER_BIT,
        GLX_RENDER_TYPE, GLX_RGBA_BIT, GLX_DOUBLEBUFFER, True, None};
    int count{};
    GLXFBConfig* configs = glXChooseFBConfig(ui.display, DefaultScreen(ui.display), attrs, &count);
    if (!configs || !count) {
        if (configs) XFree(configs);
        throw std::runtime_error("no GLX pbuffer config");
    }
    const auto config = configs[0];
    XFree(configs);
    auto create = reinterpret_cast<GlxCreateContext>(glXGetProcAddressARB(
        reinterpret_cast<const GLubyte*>("glXCreateContextAttribsARB")));
    if (!create) throw std::runtime_error("glXCreateContextAttribsARB unavailable");
    const int ctxAttrs[] = {GLX_CONTEXT_MAJOR_VERSION_ARB, 4, GLX_CONTEXT_MINOR_VERSION_ARB, 3,
        GLX_CONTEXT_PROFILE_MASK_ARB, GLX_CONTEXT_CORE_PROFILE_BIT_ARB, None};
    ui.context = create(ui.display, config, nullptr, True, ctxAttrs);
    const int pbAttrs[] = {GLX_PBUFFER_WIDTH, 1, GLX_PBUFFER_HEIGHT, 1, None};
    ui.pbuffer = ui.context ? glXCreatePbuffer(ui.display, config, pbAttrs) : 0;
    if (!ui.context || !ui.pbuffer || !glXMakeCurrent(ui.display, ui.pbuffer, ui.context))
        throw std::runtime_error("cannot create GLX UI pbuffer");
}

GSPrimitiveBatch triangle(unsigned fbp = 80, unsigned psm = GS_PSM_CT32,
                          unsigned zbp = 100, unsigned zpsm = GS_PSM_Z32,
                          bool zmask = true, uint8_t red = 255, uint8_t green = 0,
                          double depth = 0) {
    GSPrimitiveBatch batch{};
    batch.vertexCount = 3;
    batch.state.prim.type = GS_PRIM_TRIANGLE;
    batch.state.context.frame = {fbp, 10, uint8_t(psm), 0};
    batch.state.context.zbuf = {zbp, uint8_t(zpsm), zmask};
    batch.state.context.test = 0x20000;
    batch.state.context.scissor = {0, kWidth - 1, 0, kHeight - 1};
    // The edge at x=10.5 bisects guest pixel (10,10) at the 2x sample positions.
    batch.vertices[0] = {10.5f, 0.0f};
    batch.vertices[1] = {100.0f, 0.0f};
    batch.vertices[2] = {10.5f, 100.0f};
    for (auto& vertex : batch.vertices) {
        vertex.z = depth;
        vertex.r = red;
        vertex.g = green;
        vertex.b = 0;
        vertex.a = 255;
    }
    return batch;
}

uint32_t ct16Address(unsigned base, unsigned bw, unsigned x, unsigned y) {
    const unsigned page = (base >> 5u) + (y >> 6u) * bw + (x >> 6u);
    const unsigned block = kGsBlockTableC16[(y >> 3u) & 7u][(x >> 4u) & 3u];
    return ((page << 13u) + (((base & 31u) + block) << 8u) +
            kGsColumnTable16[y & 7u][x & 15u] * 2u) & (4u * 1024u * 1024u - 2u);
}

uint16_t native16(const std::vector<uint8_t>& vram, unsigned base, unsigned x, unsigned y) {
    uint16_t value{};
    std::memcpy(&value, vram.data() + ct16Address(base, 10, x, y), sizeof(value));
    return value;
}

uint16_t nativeZ16(const std::vector<uint8_t>& vram, unsigned base, unsigned x, unsigned y) {
    uint16_t value{};
    std::memcpy(&value, vram.data() + fastAddressByteZ16(false, base, 10, x, y), sizeof(value));
    return value;
}

void submit(const void* backend, const GSPrimitiveBatch& batch, std::vector<uint8_t>& vram) {
    gpuBridge.submit(backend, batch, vram.data(), uint32_t(vram.size()), [](uint32_t) { return 0u; });
}

std::vector<uint8_t> readTexture(GLuint texture) {
    glBindTexture(GL_TEXTURE_2D, texture);
    std::vector<uint8_t> pixels(size_t(kScaledWidth) * kScaledHeight * 4u);
    glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    return pixels;
}

const uint8_t* pixel(const std::vector<uint8_t>& pixels, unsigned x, unsigned y) {
    return pixels.data() + (size_t(y) * kScaledWidth + x) * 4u;
}

void checkShadowPixel(const std::vector<uint8_t>& pixels) {
    // At least one of the four subpixels is covered and one is clear.
    unsigned red{}, black{};
    for (unsigned y : {20u, 21u}) for (unsigned x : {20u, 21u}) {
        const auto* p = pixel(pixels, x, y);
        if (p[0] > 200 && p[1] == 0 && p[2] == 0) ++red;
        if (p[0] < 20 && p[1] < 20 && p[2] < 20) ++black;
    }
    if (!red || !black) throw std::runtime_error("2x snapshot did not retain per-subsample coverage");
}

void fillGreen(std::vector<uint8_t>& vram) {
    const uint32_t value = 0xff00ff00u;
    const auto address = fastAddressByteC32(80u << 5u, 10u, 10, 10);
    std::memcpy(vram.data() + address, &value, sizeof(value));
}

void resetFixture(std::vector<uint8_t>& vram, const void* backend) {
    std::fill(vram.begin(), vram.end(), 0);
    gpuBridge.backingChanged(backend);
}
}

int main() {
    if (const char* display = std::getenv("DISPLAY"); !display || !*display) {
        std::cerr << "GS render-scale GPU test skipped: no X display\n";
        return 77;
    }
    struct Backend {} backend;
    try {
        if (!configureStartupGpuScale(2)) throw std::runtime_error("could not configure 2x GPU scale");
        UiContext ui;
        makeUiContext(ui);
        initializeRasterDevice();
        glGenTextures(1, &ui.texture);
        glBindTexture(GL_TEXTURE_2D, ui.texture);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, GLsizei(kScaledWidth), GLsizei(kScaledHeight));

        std::vector<uint8_t> vram(4u * 1024u * 1024u);
        bool extraChecksPassed = true;
        const auto extraFailure = [&](const char* message) {
            std::cerr << "GS render-scale GPU check failed: " << message << '\n';
            extraChecksPassed = false;
        };
        submit(&backend, triangle(80, GS_PSM_CT32, 300, GS_PSM_Z32), vram);
        gpuBridge.barrier(&backend, "2x resolve check");
        uint32_t resolved{};
        const auto address = fastAddressByteC32(80u << 5u, 10u, 10, 10);
        std::memcpy(&resolved, vram.data() + address, sizeof(resolved));
        const unsigned r = resolved & 255u, g = (resolved >> 8u) & 255u;
        const unsigned b = (resolved >> 16u) & 255u, a = resolved >> 24u;
        if (r < 110 || r > 145 || g > 5 || b > 5 || a < 110 || a > 145)
            throw std::runtime_error("native VRAM did not contain a half-red 4-sample resolve");

        if (!gpuBridge.queueProgressiveSnapshot(&backend, 1, 80, 10, kWidth, kHeight) ||
            !gpuBridge.presentProgressiveSnapshot(&backend, 1, 80, 10, kWidth, kHeight,
                                                  ui.texture, nullptr))
            throw std::runtime_error("2x progressive snapshot presentation failed");
        checkShadowPixel(readTexture(ui.texture));

        resetFixture(vram, &backend);
        submit(&backend, triangle(81, GS_PSM_CT16, 310, GS_PSM_Z32), vram);
        gpuBridge.barrier(&backend, "CT16 resolve check");
        const uint16_t resolved16 = native16(vram, 81u << 5u, 10, 10);
        if (((resolved16 & 31u) != 15u && (resolved16 & 31u) != 16u) ||
            (resolved16 & 0x8000u) == 0 ||
            (resolved16 & 0x7fe0u) != 0) {
            std::cerr << "CT16 native raw pixel=0x" << std::hex << resolved16 << std::dec << '\n';
            extraFailure("CT16 resolve was not half-intensity red");
        }

        resetFixture(vram, &backend);
        const auto ct24Address = fastAddressByteC32(82u << 5u, 10u, 10, 10);
        const uint32_t ct24Seed = 0x7a000000u;
        std::memcpy(vram.data() + ct24Address, &ct24Seed, sizeof(ct24Seed));
        submit(&backend, triangle(82, GS_PSM_CT24, 311, GS_PSM_Z32), vram);
        gpuBridge.barrier(&backend, "CT24 resolve check");
        uint32_t resolved24{};
        std::memcpy(&resolved24, vram.data() + ct24Address, sizeof(resolved24));
        if ((resolved24 & 0xffu) < 126u || (resolved24 & 0xffu) > 129u ||
            (resolved24 & 0x00ffff00u) != 0 || (resolved24 >> 24u) != 0x7au)
            extraFailure("CT24 resolve or preserved high byte mismatch");

        resetFixture(vram, &backend);
        auto depthDraw = triangle(83, GS_PSM_CT32, 330, GS_PSM_Z16, false, 0, 0, 0x1234);
        depthDraw.state.context.frame.fbmsk = 0xffffffffu;
        submit(&backend, depthDraw, vram);
        gpuBridge.barrier(&backend, "Z16 resolve check");
        if (nativeZ16(vram, 330u << 5u, 10, 10) != 0x1234u)
            extraFailure("partial Z16 resolve did not retain the maximum covered depth");
        const auto maskedDepthAddress = fastAddressByteZ16(false, 331u << 5u, 10u, 10, 10);
        const uint16_t maskedSeed = 0x4567u;
        std::memcpy(vram.data() + maskedDepthAddress, &maskedSeed, sizeof(maskedSeed));
        gpuBridge.afterCpuWrite(&backend, 331u << 5u, 10u, GS_PSM_Z16, 10, 10);
        auto maskedDepthDraw = triangle(84, GS_PSM_CT32, 331, GS_PSM_Z16, true, 0, 0, 0x2222);
        maskedDepthDraw.state.context.frame.fbmsk = 0xffffffffu;
        submit(&backend, maskedDepthDraw, vram);
        gpuBridge.barrier(&backend, "masked Z16 check");
        if (nativeZ16(vram, 331u << 5u, 10, 10) != maskedSeed)
            extraFailure("zmask=true overwrote native depth");

        // Same color pages, distinct depth tuple: the second surface must start from the resolved first draw.
        resetFixture(vram, &backend);
        submit(&backend, triangle(90, GS_PSM_CT32, 350, GS_PSM_Z32, true, 255, 0), vram);
        submit(&backend, triangle(90, GS_PSM_CT32, 351, GS_PSM_Z32, true, 0, 255), vram);
        gpuBridge.barrier(&backend, "overlapping shadow surfaces");
        uint32_t aliasColor{};
        const auto aliasAddress = fastAddressByteC32(90u << 5u, 10u, 10, 10);
        std::memcpy(&aliasColor, vram.data() + aliasAddress, sizeof(aliasColor));
        if ((aliasColor & 255u) < 55u || (aliasColor & 255u) > 75u ||
            ((aliasColor >> 8u) & 255u) < 118u || ((aliasColor >> 8u) & 255u) > 138u) {
            std::cerr << "alias CT32 pixel=0x" << std::hex << aliasColor << std::dec << '\n';
            extraFailure("overlapping color alias reused stale shadow data");
        }

        resetFixture(vram, &backend);
        submit(&backend, triangle(80, GS_PSM_CT32, 300, GS_PSM_Z32), vram);
        gpuBridge.barrier(&backend, "partial upload shadow seed");
        fillGreen(vram);
        gpuBridge.afterCpuWrite(&backend, 80u << 5u, 10u, GS_PSM_CT32, 10, 10);
        if (!gpuBridge.queueProgressiveSnapshot(&backend, 2, 80, 10, kWidth, kHeight) ||
            !gpuBridge.presentProgressiveSnapshot(&backend, 2, 80, 10, kWidth, kHeight,
                                                  ui.texture, nullptr))
            throw std::runtime_error("snapshot after CPU upload failed");
        const auto uploaded = readTexture(ui.texture);
        for (unsigned y : {20u, 21u}) for (unsigned x : {20u, 21u}) {
            const auto* p = pixel(uploaded, x, y);
            if (p[0] != 0 || p[1] != 255 || p[2] != 0 || p[3] != 255) {
                std::cerr << "partial-upload pixel (" << x << "," << y << ")="
                          << unsigned(p[0]) << "," << unsigned(p[1]) << ","
                          << unsigned(p[2]) << "," << unsigned(p[3]) << '\n';
                extraFailure("partial CPU upload snapshot retained stale shadow coverage");
            }
        }
        if (!extraChecksPassed) throw std::runtime_error("one or more added scale-2 checks failed");
        gpuBridge.backingChanged(&backend);
        gpuBridge.detach(&backend);
        std::cout << "GS 2x coverage, CT16/24, depth, alias and partial-upload checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        gpuBridge.detach(&backend);
        std::cerr << "GS render-scale GPU test failed: " << e.what() << '\n';
        return 1;
    }
}
