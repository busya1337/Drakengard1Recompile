#include "gs_gpu_context.h"
#include "ps2_runtime.h"
#include "verify_input.h"
#include "iop_bridge.h"
#include "firmware_functions.h"
#include "capture/guest_frame_capture.h"
#include "gs_production_metrics.h"
#include "host_pad_input.h"
#include "host_audio_output.h"
#include "DrakengardConfig.h"
#include "runtime/ee_scheduler.h"
#include "ee_write_watch.h"
#include <exception>
#include <iostream>
#include <memory>

#include <filesystem>
#include <fstream>
#include <array>
#include <algorithm>
#include <cstdlib>
#include <string>
#include <chrono>
#include <cctype>
#include <vector>

namespace {
bool samePath(std::filesystem::path left, std::filesystem::path right) {
    left = left.lexically_normal();
    right = right.lexically_normal();
#ifdef _WIN32
    auto a = left.generic_string();
    auto b = right.generic_string();
    std::transform(a.begin(), a.end(), a.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::transform(b.begin(), b.end(), b.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return a == b;
#else
    return left == right;
#endif
}

bool aliasesPath(const std::filesystem::path& left, const std::filesystem::path& right) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const auto leftAbsolute = fs::absolute(left, ec).lexically_normal();
    if (ec) return true;
    const auto rightAbsolute = fs::absolute(right, ec).lexically_normal();
    if (ec) return true;
    if (samePath(leftAbsolute, rightAbsolute)) return true;
    const auto leftCanonical = fs::weakly_canonical(leftAbsolute, ec);
    if (ec) return true;
    const auto rightCanonical = fs::weakly_canonical(rightAbsolute, ec);
    if (ec) return true;
    if (samePath(leftCanonical, rightCanonical)) return true;
    ec.clear();
    const bool equivalent = fs::equivalent(leftAbsolute, rightAbsolute, ec);
    return !ec && equivalent;
}

bool extractBootElf(const std::filesystem::path& base, const char* destinationArg, const char* isoArg,
                    const std::array<const char*, 4>& configuredInputs) {
    namespace fs = std::filesystem;
    constexpr std::streamoff offset = 287 * 2048;
    constexpr std::streamsize size = 4873284;
    const fs::path dataDir = base / "data";
    const fs::path destination = dataDir / "boot.elf";
    fs::path temp;
    try {
        std::error_code ec;
        if (!aliasesPath(destinationArg, destination) || aliasesPath(destinationArg, isoArg)) return false;
        for (const auto* input : configuredInputs)
            if (input && aliasesPath(destinationArg, input)) return false;

        const auto dataStatus = fs::symlink_status(dataDir, ec);
        if (ec && ec != std::errc::no_such_file_or_directory) return false;
        if (!ec && fs::is_symlink(dataStatus)) return false;
        ec.clear();
        if (!fs::exists(dataStatus)) {
            if (!fs::create_directory(dataDir, ec) || ec) return false;
        } else if (!fs::is_directory(dataStatus)) return false;

        const auto destinationStatus = fs::symlink_status(destination, ec);
        if (ec && ec != std::errc::no_such_file_or_directory) return false;
        if (!ec && fs::is_symlink(destinationStatus)) return false;
        if (!ec && fs::exists(destinationStatus) && !fs::is_regular_file(destinationStatus)) return false;
        ec.clear();

        std::ifstream input(isoArg, std::ios::binary);
        if (!input) return false;
        input.seekg(offset);
        std::vector<char> bytes(static_cast<std::size_t>(size));
        input.read(bytes.data(), size);
        if (input.gcount() != size ||
            bytes[0] != '\x7f' || bytes[1] != 'E' || bytes[2] != 'L' ||
            bytes[3] != 'F' || bytes[4] != '\x01' || bytes[5] != '\x01' ||
            bytes[6] != '\x01') return false;

        const auto suffix = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
        temp = dataDir / ("boot.elf.tmp." + suffix);
        if (fs::exists(temp)) return false;
        const auto fail = [&]() {
            std::error_code cleanupError;
            fs::remove(temp, cleanupError);
            return false;
        };
        {
            std::ofstream output(temp, std::ios::binary | std::ios::trunc);
            if (!output) return fail();
            output.write(bytes.data(), size);
            if (!output) {
                output.close();
                return fail();
            }
        }
        if (!verifyEuropeElf(temp.string().c_str())) return fail();

        fs::rename(temp, destination, ec);
        if (ec) return fail();
        temp.clear();
        return true;
    } catch (...) {
        std::error_code ec;
        if (!temp.empty()) fs::remove(temp, ec);
        return false;
    }
}
}

int main(int argc, char** argv) {
    const auto base = std::filesystem::absolute(argv[0]).parent_path();
    const auto configPath=base/"config"/"Drakengard.ini";
    drakengard::config::setActiveConfigPath(configPath);
    configureHostPadControls(configPath.string());
    std::array<std::string,12> params;
    std::array<char*,13> args{};
    int volume = 0;
    if (argc == 1) {
        std::string error;
        if (!drakengard::config::ensureConfig(base,&error)) {
            std::cerr << "Could not create unified configuration: " << error << '\n'; return 2;
        }
        drakengard::config::DrakengardConfig config;
        if (!drakengard::config::loadConfig(base,&config,nullptr,&error)) {
            std::cerr << "Could not load config/Drakengard.ini: " << error << '\n'; return 2;
        }
        if (!drakengard::config::hasValidFirmwareShape(config)) {
            std::cerr << "Invalid or incomplete firmware entries in config/Drakengard.ini\n"; return 2;
        }
        configureHostPadControls(configPath.string());
        params[0] = argv[0];
        const auto& fw=config.firmware;
        params[1]=fw.bootElf;params[2]=fw.iso;params[3]=fw.bootPlan;params[4]=fw.bootPlanSha256;
        params[5]=fw.hardwareState;params[6]=fw.hardwareStateSha256;params[7]=fw.bios;
        params[8]=fw.biosSha256;params[9]=fw.mec;params[10]=fw.mecSha256;
        for (int i : {1,2,3,5,7,9}) params[i]=(base/params[i]).string();
        volume=config.volume;
        params[11] = "--ee-firmware-entry";
        for (int i=0;i<12;i++) args[i] = params[i].data();
        argc=12;
        argv=args.data();
#ifdef _WIN32
        auto card = drakengard::config::resolveSafeActiveCard(base,config.activeCard);
        if (!std::getenv("DRAKENGARD_READ_ONLY_MEMORY_CARD") && !std::getenv("DRAKENGARD_MEMORY_CARD")) {
            if (card && std::filesystem::is_regular_file(*card)) _wputenv_s(L"DRAKENGARD_MEMORY_CARD", card->c_str());
            else std::cerr << "Configured memory card is unavailable or managed; leaving DRAKENGARD_MEMORY_CARD unset\n";
        }
        _putenv_s("DRAKENGARD_VIRTUAL_PAD","1");
        _putenv_s("DRAKENGARD_IOP_VIDEO_EVENTS","1");
        _putenv_s("DRAKENGARD_IOP_RUNTIME_BUDGET","1000000");
        if (!std::getenv("DRAKENGARD_INTERNAL_SCALE"))
            _putenv_s("DRAKENGARD_INTERNAL_SCALE","1");
        if (!std::getenv("DRAKENGARD_CPU_GS_WORKER"))
            _putenv_s("DRAKENGARD_CPU_GS_WORKER","1");
        if (!std::getenv("DRAKENGARD_GS_DIRECT_TINY"))
            _putenv_s("DRAKENGARD_GS_DIRECT_TINY","1");
#else
        auto card = drakengard::config::resolveSafeActiveCard(base,config.activeCard);
        if (!std::getenv("DRAKENGARD_READ_ONLY_MEMORY_CARD") && !std::getenv("DRAKENGARD_MEMORY_CARD")) {
            if (card && std::filesystem::is_regular_file(*card)) setenv("DRAKENGARD_MEMORY_CARD", card->c_str(), 1);
            else std::cerr << "Configured memory card is unavailable or managed; leaving DRAKENGARD_MEMORY_CARD unset\n";
        }
        setenv("DRAKENGARD_VIRTUAL_PAD","1",1);
        setenv("DRAKENGARD_IOP_VIDEO_EVENTS","1",1);
        setenv("DRAKENGARD_IOP_RUNTIME_BUDGET","1000000",1);
        if (!std::getenv("DRAKENGARD_INTERNAL_SCALE"))
            setenv("DRAKENGARD_INTERNAL_SCALE","1",1);
        if (!std::getenv("DRAKENGARD_CPU_GS_WORKER"))
            setenv("DRAKENGARD_CPU_GS_WORKER","1",1);
        if (!std::getenv("DRAKENGARD_GS_DIRECT_TINY"))
            setenv("DRAKENGARD_GS_DIRECT_TINY","1",1);
#endif
        std::cerr.unsetf(std::ios_base::unitbuf);
    }
    if ((argc != 2 && argc != 3 && argc != 11 && argc != 12) ||
        (argc == 12 && std::string(argv[11]) != "--ee-firmware-init" &&
                       std::string(argv[11]) != "--ee-firmware-entry")) {
        std::cerr << "Pass the locally verified boot ELF; use scripts/run_native.py\n";
        return 2;
    }
    try {
        const bool isoVerified = argc >= 3 && verifyEuropeIso(argv[2]);
        if (argc >= 3 && !isoVerified) {
            std::cerr << "Native input refused: cannot hash file or wrong Europe ISO SHA-256\n";
            return 2;
        }
        if (isoVerified) std::cout << "Verified Europe ISO SHA-256" << std::endl;
        if (!verifyEuropeElf(argv[1])) {
            if (argc < 3 || !extractBootElf(base, argv[1], argv[2], argc >= 11
                    ? std::array<const char*, 4>{argv[3], argv[5], argv[7], argv[9]}
                    : std::array<const char*, 4>{})) {
                if (argc >= 3)
                    std::cerr << "Boot ELF extraction from the ISO failed or destination was not trusted; destination was not replaced\n";
                std::cerr << "Native input refused: cannot hash file or wrong Europe ELF SHA-256\n";
                return 2;
            }
        }
        std::cout << "Verified Europe ELF SHA-256" << std::endl;
        if (argc >= 3) {
            PS2Runtime::IoPaths paths;
            paths.cdImage = argv[2];
            PS2Runtime::setIoPaths(paths);
        }
        if (argc >= 11) {
            drakengard::prepareCooperativeIop({argv[3], argv[4], argv[5], argv[6],
                argv[7], argv[8], argv[9], argv[10], argv[2]});
        }
        auto runtime = std::make_unique<PS2Runtime>();
        struct Diagnostics {
            unsigned frames{};
            GuestFrameCapture capture;
            std::unique_ptr<drakengard::HostAudioOutput> audio;
        } diagnostics;
        runtime->setDebugUiCallbacks(
            [](PS2Runtime&, void*) {},
            [](PS2Runtime& rt, void* data) {
                auto& state = *static_cast<Diagnostics*>(data);
                pollVirtualPadInput();
                state.capture.observe(rt.gs());
                drakengard::pollGsProductionMetrics();
                auto& ticks = state.frames;
                if (++ticks % 120 != 0) return;
                if(state.audio) state.audio->reportProgress();
                const auto snapshot = rt.eeScheduler().snapshot();
                std::cerr << "[diagnostic] frame=" << ticks << " sequence=" << snapshot.sequence
                          << " cycle=" << snapshot.eeCycle << " running=" << snapshot.runningThreadId;
                for (const auto& thread : snapshot.threads) {
                    std::cerr << " tid=" << thread.id << " pc=0x" << std::hex << thread.pc
                              << " ra=0x" << thread.ra << " sp=0x" << thread.sp << std::dec
                              << " state=" << static_cast<int>(thread.status)
                              << " wait=" << static_cast<int>(thread.waitReason);
                }
                std::cerr << std::endl;
            }, nullptr, &diagnostics);
        runtime->setMissingFunctionPolicy(PS2Runtime::MissingFunctionPolicy::Stop);
        // File-driven diagnostics must progress without restoring/focusing the
        // window. Raylib otherwise blocks EndDrawing while iconified, including
        // guest-stop/error propagation. This changes host event waiting only.
        const bool controlled=configureHostPadWindow();
        if (!runtime->initialize("Drakengard PAL RU | experimental")) return 3;
        drakengard::initializeRasterDevice();
        if (volume && !controlled) {
            try {
                diagnostics.audio = std::make_unique<drakengard::HostAudioOutput>(volume / 100.0f);
                std::cerr << "[pal-audio] volume=" << volume << std::endl;
            } catch (const std::exception& e) {
                std::cerr << "[pal-audio] disabled: " << e.what() << std::endl;
            }
        } else std::cerr << "[pal-audio] disabled" << std::endl;
        if (controlled) {
            finishHostPadWindowConfiguration();
            if (!hostPadWindowRunsAlways())
                throw std::runtime_error("Host controller diagnostic requires an always-running window loop");
            if(hostPadWindowHiddenRequested() && !hostPadWindowIsHidden())
                throw std::runtime_error("Hidden controller diagnostic window was not hidden");
            std::cerr << "[diagnostic-host] hidden_requested=" << hostPadWindowHiddenRequested()
                      << " hidden=" << hostPadWindowIsHidden() << '\n';
            std::cerr << "[diagnostic-host] controller source keeps frame/event loop running while minimized\n";
        }
        pollVirtualPadInput();
        diagnostics.capture.enable(runtime->gs());
        if (!runtime->loadELF(argv[1])) return 4;
        if (argc == 12) {
            runFirmwareInitialization(*runtime, argv[7]);
            if (std::string(argv[11]) == "--ee-firmware-init") return 5;
            drakengard::enterGameAfterFirmware();
            std::cerr << "[firmware-game-entry] start loaded ELF after guest BOOTEND; experimental, not full BIOS boot\n";
        }
        try { runtime->run(); }
        catch (...) {
            drakengard::dumpEeWatchedWrites();
            try { diagnostics.capture.saveFinal(runtime->gs()); }
            catch (const std::exception& error) { std::cerr << "Final frame diagnostic failed: " << error.what() << '\n'; }
            throw;
        }
        drakengard::dumpEeWatchedWrites();
        diagnostics.capture.saveFinal(runtime->gs());
        std::cerr << "Diagnostic run ended; this is not a playable-port acceptance result\n";
        return 5;
    } catch (const std::exception& error) {
        std::cerr << "Native blocker: " << error.what() << '\n';
        return 6;
    }
}
