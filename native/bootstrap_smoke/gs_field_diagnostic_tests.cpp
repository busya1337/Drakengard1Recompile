#include "gs_field_diagnostic.h"
#include <array>
#include <chrono>
#include <string>

int main(int argc, char** argv) {
    if (argc != 2) return 1;
    const auto dir = std::filesystem::path(argv[1]) /
        ("field-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
#ifdef _WIN32
    _putenv_s("DRAKENGARD_FIELD_CAPTURE_DIR", dir.string().c_str());
    _putenv_s("DRAKENGARD_FIELD_START_TICK", "10");
#else
    setenv("DRAKENGARD_FIELD_CAPTURE_DIR", dir.string().c_str(), 1);
    setenv("DRAKENGARD_FIELD_START_TICK", "10", 1);
#endif
    std::array<uint8_t, 16> pixels{};
    drakengard::gsFieldRegisters = {0x2000, 10, {8, 24}};
    drakengard::gsFieldSourceFrame = 41;
    drakengard::captureGsFields(9, 3, 2, 2, pixels, 1, 2);
    drakengard::captureGsFields(10, 3, 2, 2, pixels, 1, 2);
    drakengard::captureGsFields(10, 3, 2, 2, pixels, 1, 2);
    pixels[0] = 100;
    drakengard::gsFieldRegisters = {0, 11, {8, 24}};
    drakengard::gsFieldUsedProgressive = true;
    drakengard::gsFieldSourceFrame = 42;
    drakengard::captureGsFields(11, 3, 2, 2, pixels, 1, 2);
    drakengard::gsFieldRequestReplaced = true;
    drakengard::gsFieldUsedProgressive = false;
    drakengard::gsFieldSourceFrame = 43;
    drakengard::captureGsFields(13, 1, 2, 2, pixels, 1, 2);
    const auto read = [&](const char* name) {
        std::ifstream file(dir / name);
        return std::string((std::istreambuf_iterator<char>(file)), {});
    };
    const auto replaced = read("field-13.txt");
    const auto interlaced = read("field-10.txt");
    std::ifstream log(dir / "field-11.txt");
    const std::string contents((std::istreambuf_iterator<char>(log)), {});
    const bool ok = contents.find("previous=10") != std::string::npos &&
        contents.find("adjacent=1") != std::string::npos &&
        contents.find("field_expected=1 field=0 field_mismatch=1") != std::string::npos &&
        contents.find("ofy0=8 ofy1=24") != std::string::npos &&
        contents.find("changed_rgb_pixels=1") != std::string::npos &&
        contents.find("used_progressive=1 source_frame=42 has_pref=") != std::string::npos &&
        interlaced.find("used_progressive=0 has_pref=") != std::string::npos &&
        interlaced.find("source_frame=") == std::string::npos &&
        replaced.find("adjacent=0 request_replaced=1 registers_valid=0") != std::string::npos &&
        replaced.find("field=-1 field_mismatch=-1 csr=unavailable smode2=1 ofy0=-1 ofy1=-1") != std::string::npos &&
        replaced.find("used_progressive=0 has_pref=") != std::string::npos &&
        replaced.find("source_frame=") == std::string::npos &&
        !std::filesystem::exists(dir / "field-9.txt") &&
        std::filesystem::file_size(dir / "field-11.ppm") > 12;
    log.close();
    for (const char* name : {"field-10.txt", "field-10.ppm", "field-11.txt", "field-11.ppm", "field-13.txt", "field-13.ppm"})
        std::filesystem::remove(dir / name);
    std::filesystem::remove(dir);
    return ok ? 0 : 1;
}
