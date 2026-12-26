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
using U = unsigned;
using GlxCreateContext = GLXContext (*)(Display*, GLXFBConfig, GLXContext, Bool, const int*);

constexpr unsigned kWidth = 640;
constexpr unsigned kHeight = 480;
constexpr uint32_t kOverwritePixel = 0xff5d6e7fu;

struct UiContext {
    Display* display{};
    GLXContext context{};
    GLXPbuffer pbuffer{};
    GLuint texture{};
    ~UiContext() {
        if (!display) return;
        if (context && glXMakeCurrent(display, pbuffer, context) && texture) {
            glDeleteTextures(1, &texture);
            texture = 0;
        }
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
    if (!configs || count == 0) {
        if (configs) XFree(configs);
        throw std::runtime_error("no GLX pbuffer config");
    }
    GLXFBConfig config = configs[0];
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

uint32_t pixel(unsigned frame, unsigned y) {
    return ((frame & 255u) << 16u) | (y & 511u) | ((y & 1u) ? 0x80000000u : 0u);
}

bool check(GLuint texture, unsigned frame, const std::vector<uint8_t>* diagnostic = nullptr) {
    glBindTexture(GL_TEXTURE_2D, texture);
    std::vector<uint8_t> actual(size_t(kWidth) * kHeight * 4u);
    glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, actual.data());
    for (unsigned y = 0; y < kHeight; ++y) {
        for (unsigned x = 0; x < kWidth; ++x) {
            const size_t offset = (size_t(y) * kWidth + x) * 4u;
            const uint32_t got = uint32_t(actual[offset]) | (uint32_t(actual[offset + 1u]) << 8u) |
                (uint32_t(actual[offset + 2u]) << 16u) | (uint32_t(actual[offset + 3u]) << 24u);
            if (got != (pixel(frame, y) | 0xff000000u)) return false;
        }
    }
    return !diagnostic || (diagnostic->size() == actual.size() &&
        std::memcmp(diagnostic->data(), actual.data(), actual.size()) == 0);
}

GSPrimitiveBatch ownerDraw() {
    GSPrimitiveBatch batch{};
    batch.vertexCount = 2;
    batch.state.prim.type = GS_PRIM_SPRITE;
    batch.state.context.frame = {300, 10, GS_PSM_CT32, 0};
    batch.state.context.test = 0x30000;
    batch.state.context.scissor = {0, 0, 0, 0};
    batch.vertices[1].x = 1;
    batch.vertices[1].y = 1;
    return batch;
}

GSPrimitiveBatch overwriteDraw() {
    GSPrimitiveBatch batch{};
    batch.vertexCount = 2;
    batch.state.prim.type = GS_PRIM_SPRITE;
    batch.state.context.frame = {80, 10, GS_PSM_CT32, 0};
    batch.state.context.test = 0x30000;
    batch.state.context.zbuf.zmask = true;
    batch.state.context.scissor = {0, kWidth - 1u, 0, kHeight - 1u};
    batch.vertices[1].x = float(kWidth);
    batch.vertices[1].y = float(kHeight);
    batch.vertices[1].r = uint8_t(kOverwritePixel);
    batch.vertices[1].g = uint8_t(kOverwritePixel >> 8u);
    batch.vertices[1].b = uint8_t(kOverwritePixel >> 16u);
    batch.vertices[1].a = uint8_t(kOverwritePixel >> 24u);
    return batch;
}

void fillVram(std::vector<uint8_t>& vram, unsigned frame) {
    std::fill(vram.begin(), vram.end(), 0);
    for (unsigned y = 0; y < kHeight; ++y) {
        for (unsigned x = 0; x < kWidth; ++x) {
            const auto address = drakengard::fastAddressByteC32(80u << 5u, 10u, x, y);
            const auto value = pixel(frame, y);
            std::memcpy(vram.data() + address, &value, sizeof(value));
        }
    }
}
}

int main() {
    const char* display = std::getenv("DISPLAY");
    if (!display || !*display) {
        std::cerr << "GS progressive GPU test skipped: no X display\n";
        return 77;
    }
    try {
        UiContext ui;
        makeUiContext(ui);
        using namespace drakengard;
        initializeRasterDevice();
        glGenTextures(1, &ui.texture);
        glBindTexture(GL_TEXTURE_2D, ui.texture);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, GLsizei(kWidth), GLsizei(kHeight));

        constexpr size_t vramBytes = 4u * 1024u * 1024u;
        std::vector<uint8_t> vram(vramBytes);
        struct Backend {} backend;
        const auto initial = ownerDraw();
        gpuBridge.submit(&backend, initial, vram.data(), uint32_t(vram.size()),
                         [](uint32_t) { return 0u; });

        auto queueFrame = [&](unsigned frame) {
            fillVram(vram, frame);
            gpuBridge.afterCpuLocalTransfer(&backend); // Queue backing updates before the marker.
            if (!gpuBridge.queueProgressiveSnapshot(&backend, frame, 80, 10, kWidth, kHeight))
                throw std::runtime_error("snapshot marker queue failed");
            gpuBridge.submit(&backend, overwriteDraw(), vram.data(), uint32_t(vram.size()),
                             [](uint32_t) { return 0u; });
            auto* device = gpu_detail::gpuDeviceIfCreated();
            if (!device) throw std::runtime_error("raster device unavailable");
            const uint64_t readbacksBefore = device->readbackCalls;
            if (!gpuBridge.presentProgressiveSnapshot(&backend, frame, 80, 10, kWidth, kHeight,
                                                      ui.texture, nullptr) ||
                !check(ui.texture, frame, nullptr))
                throw std::runtime_error("ordinary progressive presentation failed");
            if (device->readbackCalls != readbacksBefore)
                throw std::runtime_error("ordinary progressive presentation read back device pages");
            gpuBridge.barrier(&backend, "overwrite check");
            for (unsigned y = 0; y < kHeight; ++y) {
                for (unsigned x = 0; x < kWidth; ++x) {
                    const auto address = fastAddressByteC32(80u << 5u, 10u, x, y);
                    uint32_t value{};
                    std::memcpy(&value, vram.data() + address, sizeof(value));
                    if (value != kOverwritePixel)
                        throw std::runtime_error("post-marker draw did not overwrite fixture rows");
                }
            }
        };
        for (unsigned parity = 0; parity < 2; ++parity) {
            for (unsigned reuse = 0; reuse < 4; ++reuse) {
                const unsigned frame = 100u + parity * 20u + reuse;
                std::vector<uint8_t> diagnostic;
                queueFrame(frame);
                if (!gpuBridge.presentProgressiveSnapshot(&backend, frame, 80, 10, kWidth, kHeight,
                                                          ui.texture, &diagnostic))
                    throw std::runtime_error("shared-context texture presentation failed");
                if (!check(ui.texture, frame, &diagnostic))
                    throw std::runtime_error("progressive texture or diagnostic bytes mismatch");
                if (!gpuBridge.presentProgressiveSnapshot(&backend, frame, 80, 10, kWidth, kHeight,
                                                          ui.texture, &diagnostic) ||
                    !check(ui.texture, frame, &diagnostic))
                    throw std::runtime_error("same tick could not be presented again");
                if (gpuBridge.presentProgressiveSnapshot(&backend, frame + 1000u, 80, 10, kWidth,
                                                         kHeight, ui.texture, &diagnostic))
                    throw std::runtime_error("mismatched frame tick was accepted");
            }
        }

        std::vector<uint8_t> diagnostic;
        for (unsigned frame = 200; frame < 204; ++frame) queueFrame(frame);
        if (gpuBridge.presentProgressiveSnapshot(&backend, 200, 80, 10, kWidth, kHeight,
                                                 ui.texture, &diagnostic))
            throw std::runtime_error("evicted snapshot tick was accepted");
        if (!gpuBridge.presentProgressiveSnapshot(&backend, 203, 80, 10, kWidth, kHeight,
                                                  ui.texture, &diagnostic) ||
            !check(ui.texture, 203, &diagnostic))
            throw std::runtime_error("latest snapshot failed after three-slot reuse");

        gpuBridge.invalidateProgressiveSnapshots(&backend);
        if (gpuBridge.presentProgressiveSnapshot(&backend, 203, 80, 10, kWidth, kHeight,
                                                 ui.texture, &diagnostic))
            throw std::runtime_error("invalidated snapshot tick was accepted");
        queueFrame(250);
        if (!gpuBridge.presentProgressiveSnapshot(&backend, 250, 80, 10, kWidth, kHeight,
                                                  ui.texture, &diagnostic) ||
            !check(ui.texture, 250, &diagnostic))
            throw std::runtime_error("snapshot after invalidation failed");
        gpuBridge.backingChanged(&backend);
        if (gpuBridge.presentProgressiveSnapshot(&backend, 250, 80, 10, kWidth, kHeight,
                                                 ui.texture, &diagnostic))
            throw std::runtime_error("last valid snapshot survived backend reset");
        gpuBridge.detach(&backend);
        std::cout << "GS progressive marker, compute capture, shared texture and slot reuse passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "GS progressive GPU test failed: " << e.what() << '\n';
        return 1;
    }
}
