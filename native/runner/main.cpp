#include "gs_gpu_context.h"
#include "ps2_runtime.h"
#include "verify_input.h"
#include "iop_bridge.h"
#include "firmware_functions.h"
#include "capture/guest_frame_capture.h"
#include "gs_production_metrics.h"
#include "host_pad_input.h"
#include "host_audio_output.h"
#include "runtime/ee_scheduler.h"
#include "ee_write_watch.h"
#include <exception>
#include <iostream>
#include <memory>

#include <filesystem>
#include <fstream>
#include <array>
#include <cstdlib>
#include <string>

int main(int argc, char** argv) {
    const auto base = std::filesystem::absolute(argv[0]).parent_path();
    configureHostPadControls((base / "config" / "controls.ini").string());
    std::array<std::string,12> params;
    std::array<char*,13> args{};
    int volume = 0;
    if (argc == 1) {
        std::ifstream config(base / "Drakengard.ini");
        params[0] = argv[0];
        std::ifstream settings(base / "volume.txt");
        int percent = 5;
        if (!settings) volume = 5;
        else if (settings >> percent && percent >= 0 && percent <= 100) volume = percent;
        for (int i=1;i<=10;i++) {
            if (!std::getline(config, params[i]) || params[i].empty()) {
                std::cerr << "Missing or incomplete Drakengard.ini beside executable\n";
                return 2;
            }
            if (i <= 2 || i%2 == 1)
                params[i] = (base / params[i]).string();
        }
        params[11] = "--ee-firmware-entry";
        for (int i=0;i<12;i++) args[i] = params[i].data();
        argc=12;
        argv=args.data();
#ifdef _WIN32
        auto card = base / "saves" / "Slot1.ps2";
        if (!std::getenv("DRAKENGARD_READ_ONLY_MEMORY_CARD") &&
            !std::getenv("DRAKENGARD_MEMORY_CARD") && std::filesystem::is_regular_file(card))
            _wputenv_s(L"DRAKENGARD_MEMORY_CARD", card.c_str());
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
        auto card = base / "saves" / "Slot1.ps2";
        if (!std::getenv("DRAKENGARD_READ_ONLY_MEMORY_CARD") &&
            !std::getenv("DRAKENGARD_MEMORY_CARD") && std::filesystem::is_regular_file(card))
            setenv("DRAKENGARD_MEMORY_CARD", card.c_str(), 1);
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
        if (!verifyEuropeElf(argv[1])) {
            std::cerr << "Native input refused: cannot hash file or wrong Europe ELF SHA-256\n";
            return 2;
        }
        std::cout << "Verified Europe ELF SHA-256" << std::endl;
        if (argc >= 3) {
            if (!verifyEuropeIso(argv[2])) {
                std::cerr << "Native input refused: cannot hash file or wrong Europe ISO SHA-256\n";
                return 2;
            }
            std::cout << "Verified Europe ISO SHA-256" << std::endl;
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
