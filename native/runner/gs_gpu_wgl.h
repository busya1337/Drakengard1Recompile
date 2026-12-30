#pragma once
// Include once, at the end of the GS backend translation unit. Keep Win32
// declarations and macros out of the public interface and raylib.
#include "gs_gpu_context.h"
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <exception>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#define Rectangle Win32Rectangle
#define CloseWindow Win32CloseWindow
#define ShowCursor Win32ShowCursor
#define DrawText Win32DrawText
#include <windows.h>
#undef Rectangle
#undef CloseWindow
#undef ShowCursor
#undef DrawText
#include <mutex>
#include <stdexcept>
#include <iostream>
#include <condition_variable>
#include <deque>
#include <thread>

namespace drakengard {
namespace {
struct RasterDevice {
    struct Job {
        void (*fn)(void*);
        void* context;
        bool done{};
        std::exception_ptr error;
    };
    std::mutex mutex;
    std::mutex jobsMutex;
    std::condition_variable jobsChanged;
    std::deque<Job*> jobs;
    std::thread worker;
    bool stopping{};
    bool initializedOk{};
    std::exception_ptr initError;
    HWND window{};
    HDC dc{};
    HGLRC context{};
    ~RasterDevice() {
        {
            std::lock_guard lock(jobsMutex);
            stopping = true;
        }
        jobsChanged.notify_all();
        if (worker.joinable()) worker.join();
        if (context) wglDeleteContext(context);
        if (dc) ReleaseDC(window, dc);
        if (window) DestroyWindow(window);
    }
};
struct RasterContextProfile {
    uint64_t scopes{}, lockNs{}, enterNs{}, restoreNs{};
};
bool contextProfileEnabled() {
    static const bool enabled = [] {
        const char* value = std::getenv("DRAKENGARD_GS_CONTEXT_PROFILE");
        return value && value[0] == '1' && value[1] == '\0';
    }();
    return enabled;
}
RasterContextProfile& rasterContextProfile() {
    static RasterContextProfile profile;
    return profile;
}
uint64_t elapsedNanoseconds(std::chrono::steady_clock::duration elapsed) {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count());
}
RasterDevice& rasterDevice() {
    static RasterDevice device;
    return device;
}
}
void* gpuProc(const char* name) {
    auto entry = wglGetProcAddress(name);
    auto address = reinterpret_cast<uintptr_t>(entry);
    if (address < 4 || address == UINTPTR_MAX)
        entry = GetProcAddress(GetModuleHandleW(L"opengl32.dll"),name);
    if (!entry) throw std::runtime_error(std::string("OpenGL function unavailable: ") + name);
    return reinterpret_cast<void*>(entry);
}
void initializeRasterDevice() {
    if (!useGpuRaster()) {
        std::cerr << "[gs-raster] explicit CPU reference mode\n";
        return;
    }
    auto& d = rasterDevice();
    if (d.worker.joinable()) {
        std::unique_lock lock(d.jobsMutex);
        d.jobsChanged.wait(lock, [&] { return d.initializedOk || d.initError; });
        if (d.initError) std::rethrow_exception(d.initError);
        return;
    }
    WNDCLASSW cls{};
    cls.hInstance = GetModuleHandleW(nullptr);
    cls.style = CS_OWNDC;
    cls.lpfnWndProc = DefWindowProcW;
    cls.lpszClassName = L"DrakengardRasterContext";
    if (!RegisterClassW(&cls)) throw std::runtime_error("Cannot register GS window class");
    const auto sharedContext = wglGetCurrentContext();
    const auto sharedDc = sharedContext ? wglGetCurrentDC() : nullptr;
    RECT bounds{};
    if (sharedDc) {
        const auto hostWindow = WindowFromDC(sharedDc);
        if (hostWindow) GetWindowRect(hostWindow, &bounds);
    }
    d.window = CreateWindowExW(0, cls.lpszClassName,L"",WS_POPUP,bounds.left,bounds.top,1,1,
                               nullptr,nullptr,cls.hInstance,nullptr);
    if (!d.window || !(d.dc = GetDC(d.window))) throw std::runtime_error("Cannot create GS device context");
    PIXELFORMATDESCRIPTOR descriptor{};
    descriptor.nSize = sizeof(descriptor);
    descriptor.nVersion = 1;
    descriptor.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL;
    descriptor.iPixelType = PFD_TYPE_RGBA;
    descriptor.cColorBits = 32;
    const int format = sharedContext ? GetPixelFormat(sharedDc) : ChoosePixelFormat(d.dc,&descriptor);
    PIXELFORMATDESCRIPTOR hostFormat{};
    if (!format || (sharedContext
            && (!DescribePixelFormat(sharedDc, format, sizeof(hostFormat), &hostFormat)
                || !DescribePixelFormat(d.dc, format, sizeof(descriptor), &descriptor)
                || hostFormat.dwFlags != descriptor.dwFlags
                || hostFormat.iPixelType != descriptor.iPixelType
                || hostFormat.cColorBits != descriptor.cColorBits
                || hostFormat.cDepthBits != descriptor.cDepthBits
                || hostFormat.cStencilBits != descriptor.cStencilBits
                || hostFormat.iLayerType != descriptor.iLayerType))
        || !SetPixelFormat(d.dc,format,&descriptor))
        throw std::runtime_error("No suitable GS OpenGL pixel format");
    d.context = wglCreateContext(d.dc);
    if (!d.context) throw std::runtime_error("GS WGL bootstrap failed");
    using CreateContext = HGLRC (WINAPI*)(HDC,HGLRC,const int*);
    HGLRC compute{};
    {
        GpuContextScope current;
        auto create = reinterpret_cast<CreateContext>(gpuProc("wglCreateContextAttribsARB"));
        const int attributes[] = {0x2091,4,0x2092,3,0x9126,1,0}; // 4.3 core
        compute = create(d.dc,sharedContext,attributes);
    }
    if (!compute) throw std::runtime_error("GS rasterization requires OpenGL 4.3 core");
    wglDeleteContext(d.context);
    d.context = compute;
    d.worker = std::thread([&d] {
        try {
            if (!wglMakeCurrent(d.dc, d.context))
                throw std::runtime_error("Cannot activate GS raster context");
            using GetString = const unsigned char* (WINAPI*)(unsigned);
            const auto getString = reinterpret_cast<GetString>(gpuProc("glGetString"));
            std::cerr << "[gs-raster] OpenGL compute renderer=" << getString(0x1f01)
                      << " version=" << getString(0x1f02) << " CPU fallback disabled" << std::endl;
        } catch (...) {
            {
                std::lock_guard lock(d.jobsMutex);
                d.initError = std::current_exception();
            }
            d.jobsChanged.notify_all();
            wglMakeCurrent(nullptr, nullptr);
            return;
        }
        {
            std::lock_guard lock(d.jobsMutex);
            d.initializedOk = true;
        }
        d.jobsChanged.notify_all();
        for (;;) {
            RasterDevice::Job* job;
            {
                std::unique_lock lock(d.jobsMutex);
                d.jobsChanged.wait(lock, [&] { return d.stopping || !d.jobs.empty(); });
                if (d.stopping && d.jobs.empty()) break;
                job = d.jobs.front();
                d.jobs.pop_front();
            }
            try {
                job->fn(job->context);
            } catch (...) {
                job->error = std::current_exception();
            }
            {
                std::lock_guard lock(d.jobsMutex);
                job->done = true;
            }
            d.jobsChanged.notify_all();
        }
        wglMakeCurrent(nullptr, nullptr);
    });
    {
        std::unique_lock lock(d.jobsMutex);
        d.jobsChanged.wait(lock, [&] { return d.initializedOk || d.initError; });
        if (d.initError) std::rethrow_exception(d.initError);
    }
}
void runOnRasterThread(void (*fn)(void*), void* context) {
    auto& d = rasterDevice();
    if (d.worker.joinable() && std::this_thread::get_id() == d.worker.get_id()) {
        fn(context);
        return;
    }
    RasterDevice::Job job{fn, context};
    {
        std::lock_guard lock(d.jobsMutex);
        if (!d.worker.joinable() || !d.initializedOk || d.stopping) {
            if (d.initError) std::rethrow_exception(d.initError);
            throw std::runtime_error("Cannot activate GS raster context");
        }
        d.jobs.push_back(&job);
    }
    d.jobsChanged.notify_one();
    {
        std::unique_lock lock(d.jobsMutex);
        d.jobsChanged.wait(lock, [&] { return job.done; });
    }
    if (job.error) std::rethrow_exception(job.error);
}
GpuContextScope::GpuContextScope() {
    auto& d = rasterDevice();
    const bool profile = contextProfileEnabled();
    const auto lockStarted = profile ? std::chrono::steady_clock::now()
                                     : std::chrono::steady_clock::time_point{};
    d.mutex.lock();
    const auto lockAcquired = profile ? std::chrono::steady_clock::now()
                                      : std::chrono::steady_clock::time_point{};
    previousDc = wglGetCurrentDC();
    previousContext = wglGetCurrentContext();
    const auto enterStarted = profile ? std::chrono::steady_clock::now()
                                      : std::chrono::steady_clock::time_point{};
    const bool entered = d.context && wglMakeCurrent(d.dc,d.context);
    const auto enterFinished = profile ? std::chrono::steady_clock::now()
                                       : std::chrono::steady_clock::time_point{};
    if (!entered) {
        d.mutex.unlock();
        throw std::runtime_error("Cannot activate GS raster context");
    }
    if (profile) {
        auto& stats = rasterContextProfile();
        stats.lockNs += elapsedNanoseconds(lockAcquired - lockStarted);
        stats.enterNs += elapsedNanoseconds(enterFinished - enterStarted);
    }
}
GpuContextScope::~GpuContextScope() {
    const bool profile = contextProfileEnabled();
    const auto restoreStarted = profile ? std::chrono::steady_clock::now()
                                        : std::chrono::steady_clock::time_point{};
    if (!wglMakeCurrent(static_cast<HDC>(previousDc), static_cast<HGLRC>(previousContext))) {
        std::cerr << "[gs-raster] failed to restore calling OpenGL context" << std::endl;
        std::terminate();
    }
    if (profile) {
        const auto restoreElapsed = elapsedNanoseconds(
            std::chrono::steady_clock::now() - restoreStarted);
        auto& stats = rasterContextProfile();
        stats.restoreNs += restoreElapsed;
        if (++stats.scopes == 60u) {
            std::cerr << "[gs-wgl-profile] scopes=" << stats.scopes
                      << " lock_ms=" << (stats.lockNs / 1e6)
                      << " enter_ms=" << (stats.enterNs / 1e6)
                      << " restore_ms=" << (stats.restoreNs / 1e6)
                      << " total_ms=" << ((stats.lockNs + stats.enterNs + stats.restoreNs) / 1e6) << '\n';
            stats = {};
        }
    }
    rasterDevice().mutex.unlock();
}
}
