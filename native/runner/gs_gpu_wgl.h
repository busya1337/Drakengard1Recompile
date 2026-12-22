#pragma once
// Include once, at the end of the GS backend translation unit. Keep Win32
// declarations and macros out of the public interface and raylib.
#include "gs_gpu_context.h"
#include <cstdint>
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

namespace drakengard {
namespace {
struct RasterDevice {
    std::mutex mutex;
    HWND window{};
    HDC dc{};
    HGLRC context{};
    ~RasterDevice() {
        if (context) wglDeleteContext(context);
        if (dc) ReleaseDC(window, dc);
        if (window) DestroyWindow(window);
    }
};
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
    if (d.context) return;
    WNDCLASSW cls{};
    cls.hInstance = GetModuleHandleW(nullptr);
    cls.style = CS_OWNDC;
    cls.lpfnWndProc = DefWindowProcW;
    cls.lpszClassName = L"DrakengardRasterContext";
    if (!RegisterClassW(&cls)) throw std::runtime_error("Cannot register GS window class");
    d.window = CreateWindowExW(0, cls.lpszClassName,L"",WS_POPUP,0,0,1,1,
                               nullptr,nullptr,cls.hInstance,nullptr);
    if (!d.window || !(d.dc = GetDC(d.window))) throw std::runtime_error("Cannot create GS device context");
    PIXELFORMATDESCRIPTOR descriptor{};
    descriptor.nSize = sizeof(descriptor);
    descriptor.nVersion = 1;
    descriptor.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL;
    descriptor.iPixelType = PFD_TYPE_RGBA;
    descriptor.cColorBits = 32;
    auto format = ChoosePixelFormat(d.dc,&descriptor);
    if (!format || !SetPixelFormat(d.dc,format,&descriptor))
        throw std::runtime_error("No suitable GS OpenGL pixel format");
    d.context = wglCreateContext(d.dc);
    if (!d.context) throw std::runtime_error("GS WGL bootstrap failed");
    using CreateContext = HGLRC (WINAPI*)(HDC,HGLRC,const int*);
    HGLRC compute{};
    {
        GpuContextScope current;
        auto create = reinterpret_cast<CreateContext>(gpuProc("wglCreateContextAttribsARB"));
        const int attributes[] = {0x2091,4,0x2092,3,0x9126,1,0}; // 4.3 core
        compute = create(d.dc,nullptr,attributes);
    }
    if (!compute) throw std::runtime_error("GS rasterization requires OpenGL 4.3 core");
    wglDeleteContext(d.context);
    d.context = compute;
    GpuContextScope current;
    using GetString = const unsigned char* (WINAPI*)(unsigned);
    const auto getString = reinterpret_cast<GetString>(gpuProc("glGetString"));
    std::cerr << "[gs-raster] OpenGL compute renderer=" << getString(0x1f01)
              << " version=" << getString(0x1f02) << " CPU fallback disabled" << std::endl;
}
GpuContextScope::GpuContextScope() {
    auto& d = rasterDevice();
    d.mutex.lock();
    previousDc = wglGetCurrentDC();
    previousContext = wglGetCurrentContext();
    if (!d.context || !wglMakeCurrent(d.dc,d.context)) {
        d.mutex.unlock();
        throw std::runtime_error("Cannot activate GS raster context");
    }
}
GpuContextScope::~GpuContextScope() {
    if (!wglMakeCurrent(static_cast<HDC>(previousDc), static_cast<HGLRC>(previousContext))) {
        std::cerr << "[gs-raster] failed to restore calling OpenGL context" << std::endl;
        std::terminate();
    }
    rasterDevice().mutex.unlock();
}
}
