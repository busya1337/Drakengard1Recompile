#ifdef _WIN32
#include "gs_gpu_wgl.h"
#else
#include "gs_gpu_glx.h"
#endif
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string_view>

int main() {
#ifndef _WIN32
    if (!std::getenv("DISPLAY")) {
        std::cerr << "GS GLX context skipped: no X display\n";
        return 77;
    }
#endif
    try {
        drakengard::initializeRasterDevice();
    } catch (const std::exception& error) {
#ifdef _WIN32
        std::cerr << "GS WGL context skipped: " << error.what() << '\n';
        return 77;
#else
        std::cerr << "GS GLX context failed: " << error.what() << '\n';
        return 1;
#endif
    }
    try {
        {
            drakengard::GpuContextScope scope;
            using GetString = const unsigned char* (*)(unsigned);
            const auto getString = reinterpret_cast<GetString>(drakengard::gpuProc("glGetString"));
            const auto* version = getString(0x1f02);
            if (!version || !std::string_view(reinterpret_cast<const char*>(version)).starts_with("4.")) {
                std::cerr << "Unexpected OpenGL version for GS raster context\n";
                return 1;
            }
        }
        // Repeated activation must restore the empty context before the next scope.
        drakengard::GpuContextScope again;
        if (!drakengard::gpuProc("glGetString")) return 1;
    } catch (const std::exception& error) {
        std::cerr << "GS raster context activation failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
