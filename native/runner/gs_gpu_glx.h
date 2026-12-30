#pragma once
// Include once, at the end of the GS backend translation unit.
#include "gs_gpu_context.h"
#include <GL/glx.h>
#include <GL/glxext.h>
#include <dlfcn.h>
#include <cstdint>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <string>

namespace drakengard {
namespace {
int xErrorCode = 0;
int captureXError(Display*, XErrorEvent* event) {
    xErrorCode = event->error_code;
    return 0;
}
struct XErrorGuard {
    Display* display;
    XErrorHandler previous;
    explicit XErrorGuard(Display* target)
        : display(target), previous(XSetErrorHandler(captureXError)) { xErrorCode = 0; }
    ~XErrorGuard() {
        XSync(display, False);
        XSetErrorHandler(previous);
    }
};
struct RasterDevice {
    std::mutex mutex;
    Display* display{};
    GLXContext context{};
    GLXPbuffer pbuffer{};
    ~RasterDevice() {
        if (!display) return;
        if (context && glXGetCurrentContext() == context)
            glXMakeCurrent(display, None, nullptr);
        if (pbuffer) glXDestroyPbuffer(display, pbuffer);
        if (context) glXDestroyContext(display, context);
        XCloseDisplay(display);
    }
};
RasterDevice& rasterDevice() {
    static RasterDevice device;
    return device;
}
}
void* gpuProc(const char* name) {
    auto entry = reinterpret_cast<uintptr_t>(
        glXGetProcAddressARB(reinterpret_cast<const GLubyte*>(name)));
    if (!entry) entry = reinterpret_cast<uintptr_t>(dlsym(RTLD_DEFAULT, name));
    if (!entry) throw std::runtime_error(std::string("OpenGL function unavailable: ") + name);
    return reinterpret_cast<void*>(entry);
}
void initializeRasterDevice() {
    if (!useGpuRaster()) {
        std::cerr << "[gs-raster] explicit CPU reference mode\n";
        return;
    }
    auto& d = rasterDevice();
    if (d.context) return;
    const auto sharedContext = glXGetCurrentContext();
    auto* sharedDisplay = sharedContext ? glXGetCurrentDisplay() : nullptr;
    d.display = XOpenDisplay(sharedDisplay ? DisplayString(sharedDisplay) : nullptr);
    if (!d.display) throw std::runtime_error("No X display for GS OpenGL context");
    {
        XErrorGuard guard(d.display);
        int screen = DefaultScreen(d.display);
        if (sharedContext) {
            int contextScreen{};
            if (glXQueryContext(sharedDisplay, sharedContext, GLX_SCREEN, &contextScreen) != Success)
                throw std::runtime_error("Cannot query raylib GLX screen");
            screen = contextScreen;
        }
        int sharedConfigId{};
        if (sharedContext
            && glXQueryContext(sharedDisplay, sharedContext, GLX_FBCONFIG_ID, &sharedConfigId) != Success)
            throw std::runtime_error("Cannot query raylib GLX framebuffer config");
        const int fbAttributes[] = {
            GLX_X_RENDERABLE, True,
            GLX_DRAWABLE_TYPE, GLX_PBUFFER_BIT,
            GLX_RENDER_TYPE, GLX_RGBA_BIT,
            GLX_FBCONFIG_ID, sharedConfigId,
            None};
        const int standaloneFbAttributes[] = {
            GLX_X_RENDERABLE, True,
            GLX_DRAWABLE_TYPE, GLX_PBUFFER_BIT,
            GLX_RENDER_TYPE, GLX_RGBA_BIT,
            None};
        int configCount{};
        GLXFBConfig* configs = glXChooseFBConfig(
            d.display, screen, sharedContext ? fbAttributes : standaloneFbAttributes, &configCount);
        if (!configs || configCount < 1) {
            if (configs) XFree(configs);
            throw std::runtime_error("No GLX framebuffer config for GS OpenGL context");
        }
        GLXFBConfig config = configs[0];
        if (sharedContext) {
            int configId{}, drawableType{};
            if (glXGetFBConfigAttrib(d.display, config, GLX_FBCONFIG_ID, &configId) != Success
                || configId != sharedConfigId
                || glXGetFBConfigAttrib(d.display, config, GLX_DRAWABLE_TYPE, &drawableType) != Success
                || !(drawableType & GLX_PBUFFER_BIT)) {
                XFree(configs);
                throw std::runtime_error("Raylib GLX framebuffer config cannot create a pbuffer");
            }
        }
        XFree(configs);
        using CreateContext = GLXContext (*)(Display*, GLXFBConfig, GLXContext, Bool, const int*);
        const auto create = reinterpret_cast<CreateContext>(gpuProc("glXCreateContextAttribsARB"));
        const int contextAttributes[] = {
            GLX_CONTEXT_MAJOR_VERSION_ARB, 4,
            GLX_CONTEXT_MINOR_VERSION_ARB, 3,
            GLX_CONTEXT_PROFILE_MASK_ARB, GLX_CONTEXT_CORE_PROFILE_BIT_ARB,
            None};
        d.context = create(d.display, config, sharedContext, True, contextAttributes);
        if (d.context) {
            const int pbufferAttributes[] = {GLX_PBUFFER_WIDTH, 1, GLX_PBUFFER_HEIGHT, 1, None};
            d.pbuffer = glXCreatePbuffer(d.display, config, pbufferAttributes);
        }
    }
    if (xErrorCode)
        throw std::runtime_error("GS GLX initialization failed with X error " + std::to_string(xErrorCode));
    if (!d.context)
        throw std::runtime_error("GS rasterization requires OpenGL 4.3 core");
    if (!d.pbuffer)
        throw std::runtime_error("Cannot create GS GLX pbuffer surface");
    {
        GpuContextScope current;
        using GetString = const unsigned char* (*)(unsigned);
        const auto getString = reinterpret_cast<GetString>(gpuProc("glGetString"));
        std::cerr << "[gs-raster] OpenGL compute renderer=" << getString(0x1f01)
                  << " version=" << getString(0x1f02) << " CPU fallback disabled" << std::endl;
    }
}
GpuContextScope::GpuContextScope() {
    auto& d = rasterDevice();
    d.mutex.lock();
    previousDc = glXGetCurrentDisplay();
    previousSurface = reinterpret_cast<void*>(static_cast<uintptr_t>(glXGetCurrentDrawable()));
    previousContext = glXGetCurrentContext();
    if (!d.context || !glXMakeCurrent(d.display, d.pbuffer, d.context)) {
        d.mutex.unlock();
        throw std::runtime_error("Cannot activate GS raster context");
    }
}
GpuContextScope::~GpuContextScope() {
    auto& d = rasterDevice();
    auto* display = static_cast<Display*>(previousDc);
    auto drawable = static_cast<GLXDrawable>(reinterpret_cast<uintptr_t>(previousSurface));
    auto context = static_cast<GLXContext>(previousContext);
    const bool restored = context
        ? glXMakeCurrent(display ? display : d.display, drawable, context)
        : glXMakeCurrent(d.display, None, nullptr);
    if (!restored) {
        std::cerr << "[gs-raster] failed to restore calling OpenGL context" << std::endl;
        std::terminate();
    }
    d.mutex.unlock();
}
inline void runOnRasterThread(void (*fn)(void*), void* context) {
    GpuContextScope scope;
    fn(context);
}
}
