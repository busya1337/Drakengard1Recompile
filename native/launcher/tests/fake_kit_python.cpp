#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>

int main(int argc, char** argv) {
    std::filesystem::path installDir;
    for (int i = 1; i + 1 < argc; ++i)
        if (std::string(argv[i]) == "--install-dir") installDir = argv[++i];
    std::cout << "{\"stage\":\"prepare\"}\n" << std::flush;
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    std::cout << "FAKE_KIT_BUILD_MARKER\n" << std::flush;
    if (std::getenv("FAKE_KIT_FAIL")) return 1;
    if (installDir.empty()) return 2;
    std::error_code error;
    std::filesystem::create_directories(installDir, error);
    if (error) return 3;
    std::ofstream launcher(installDir / "DrakengardLauncher.exe", std::ios::binary);
    launcher << "test launcher";
    if (!launcher) return 4;
    std::cout << "{\"stage\":\"activate\"}\n" << std::flush;
    return 0;
}
