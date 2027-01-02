#include "gs_gpu_context.h"
#include "perf_state.h"
#include "ps2_runtime.h"
#include "verify_input.h"
#include "iop_bridge.h"
#include "capture/guest_frame_capture.h"
#include "gs_production_metrics.h"
#include "host_pad_input.h"
#include "host_audio_output.h"
#include "DrakengardConfig.h"
#include "ConfigManager.h"
#include "ActionBindings.h"
#include "test_menu.h"
#include "direct_input.h"
#include "runtime/ee_scheduler.h"
#include "ee_write_watch.h"
#include "native_save_dir.h"
#include "reference_trace.h"
#include <exception>
#include <iostream>
#include <memory>
#include <filesystem>
#include <fstream>
#include <ios>
#include <optional>
#include <array>
#include <algorithm>
#include <cstdlib>
#include <string>
#include <chrono>
#include <cctype>
#include <vector>
#include <charconv>
#include <cstdint>

namespace {
struct SilentAudioProbe {
    uint64_t producedFrames{}, nonzeroFrames{}, firstNonzeroFrame{};
    bool active{};
    void push(std::array<int32_t,2> pcm) noexcept {
        const auto frame=++producedFrames;
        if (pcm[0] || pcm[1]) {
            ++nonzeroFrames;
            if (!firstNonzeroFrame) firstNonzeroFrame=frame;
        }
    }
    void report() const {
        const auto stats=drakengard::getEzSoundAudioStats();
        std::cerr << "[ezsound-audio-probe] produced_frames=" << producedFrames
                  << " nonzero_frames=" << nonzeroFrames
                  << " decoded_frames=" << stats.decodedFrames
                  << " decoded_samples=" << stats.decodedSamples
                  << " dropped=" << stats.droppedSamples
                  << " underruns=" << stats.underruns
                  << " first_nonzero_frame=" << firstNonzeroFrame << '\n';
    }
    ~SilentAudioProbe() {
        if (!active) return;
        drakengard::setCooperativeAudioSink({});
        report();
    }
};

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

bool extractBootElf(const std::filesystem::path& base, const std::filesystem::path& destinationArg,
                    const std::filesystem::path& isoArg) {
    namespace fs = std::filesystem;
    constexpr std::streamoff offset = 287 * 2048;
    constexpr std::streamsize size = 4873284;
    const fs::path dataDir = base / "data";
    const fs::path destination = dataDir / "boot.elf";
    fs::path temp;
    try {
        std::error_code ec;
        if (!aliasesPath(destinationArg, destination) || aliasesPath(destinationArg, isoArg)) return false;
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
        if (!ec && fs::exists(destinationStatus) && fs::hard_link_count(destination, ec) > 1) return false;
        if (ec && ec != std::errc::no_such_file_or_directory) return false;
        ec.clear();
        if (fs::exists(destination) && aliasesPath(destination, isoArg)) return false;

        std::ifstream input(isoArg, std::ios::binary);
        if (!input) return false;
        input.seekg(offset);
        std::vector<char> bytes(static_cast<std::size_t>(size));
        input.read(bytes.data(), size);
        if (input.gcount() != size || bytes[0] != '\x7f' || bytes[1] != 'E' ||
            bytes[2] != 'L' || bytes[3] != 'F' || bytes[4] != '\x01' ||
            bytes[5] != '\x01' || bytes[6] != '\x01') return false;

        temp = dataDir / ("boot.elf.tmp." +
            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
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

bool looksLikeRawCard(const std::filesystem::path& path) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const auto status = fs::symlink_status(path, ec);
    if (!ec && fs::is_regular_file(status)) return true;
    std::string extension = path.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return extension == ".ps2" || extension == ".mcd";
}

std::optional<std::filesystem::path> environmentPath(const char* name) {
    const char* value = std::getenv(name);
    if (!value || !*value) return std::nullopt;
    return std::filesystem::path(value);
}

int slotFromFileName(const std::filesystem::path& path) {
    std::string name = path.filename().string();
    std::transform(name.begin(), name.end(), name.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (name.rfind("slot", 0) != 0 || name.size() < 8 || name.substr(name.size() - 4) != ".dat")
        return 0;
    const std::string digits = name.substr(4, name.size() - 8);
    int value = 0;
    const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), value);
    return !digits.empty() && error == std::errc{} && end == digits.data() + digits.size() &&
        value > 0 ? value : 0;
}

void setDefaultEnvironment(bool iniMode) {
#ifdef _WIN32
    if (iniMode) {
        _putenv_s("DRAKENGARD_VIRTUAL_PAD", "1");
        _putenv_s("DRAKENGARD_IOP_VIDEO_EVENTS", "1");
        std::cerr.unsetf(std::ios_base::unitbuf);
    }
    if (!std::getenv("DRAKENGARD_INTERNAL_SCALE")) _putenv_s("DRAKENGARD_INTERNAL_SCALE", "1");
    if (!std::getenv("DRAKENGARD_CPU_GS_WORKER")) _putenv_s("DRAKENGARD_CPU_GS_WORKER", "1");
    if (!std::getenv("DRAKENGARD_GS_DIRECT_TINY")) _putenv_s("DRAKENGARD_GS_DIRECT_TINY", "1");
    if (!std::getenv("DRAKENGARD_VU_FAST_BLOCK")) _putenv_s("DRAKENGARD_VU_FAST_BLOCK", "1");
#else
    if (iniMode) {
        setenv("DRAKENGARD_VIRTUAL_PAD", "1", 1);
        setenv("DRAKENGARD_IOP_VIDEO_EVENTS", "1", 1);
        std::cerr.unsetf(std::ios_base::unitbuf);
    }
    if (!std::getenv("DRAKENGARD_INTERNAL_SCALE")) setenv("DRAKENGARD_INTERNAL_SCALE", "1", 1);
    if (!std::getenv("DRAKENGARD_CPU_GS_WORKER")) setenv("DRAKENGARD_CPU_GS_WORKER", "1", 1);
    if (!std::getenv("DRAKENGARD_GS_DIRECT_TINY")) setenv("DRAKENGARD_GS_DIRECT_TINY", "1", 1);
    if (!std::getenv("DRAKENGARD_VU_FAST_BLOCK")) setenv("DRAKENGARD_VU_FAST_BLOCK", "1", 1);
#endif
}

struct ActionBindingRuntime {
    std::string profile;
    std::string device{"keyboard"};
    drakengard::ActionBindings bindings;
    bool applied{};
    bool attempted{};
};

void refreshActionBindings(ActionBindingRuntime& state, const std::filesystem::path& configDir,
                           const std::string& activeProfile, const std::string& activeDevice) {
    if (state.attempted && state.profile == activeProfile && state.device == activeDevice) return;
    state = ActionBindingRuntime{};
    state.profile = activeProfile;
    state.device = activeDevice;
    state.attempted = true;
    if (!drakengard::validControlProfileName(activeProfile)) return;
    const auto path = drakengard::actionBindingsPath(configDir, activeProfile);
    if (path.empty()) return;
    std::error_code ec;
    const auto status = std::filesystem::symlink_status(path, ec);
    if (ec == std::errc::no_such_file_or_directory) {
        std::cerr << "[action-bindings] warning: missing bindings file " << path
                  << "; using legacy controls\n";
        return;
    }
    if (ec) {
        std::cerr << "[action-bindings] warning: cannot inspect " << path << ": " << ec.message()
                  << "; using legacy controls\n";
        return;
    }
    if (!std::filesystem::exists(status)) {
        std::cerr << "[action-bindings] warning: missing bindings file " << path
                  << "; using legacy controls\n";
        return;
    }
    if (std::filesystem::is_symlink(status) || !std::filesystem::is_regular_file(status)) {
        std::cerr << "[action-bindings] warning: refusing non-regular bindings file " << path
                  << "; using legacy controls\n";
        return;
    }
    std::string error;
    if (!state.bindings.loadFile(path, activeProfile, activeDevice, &error)) {
        std::cerr << "[action-bindings] warning: "
                  << (error.empty() ? "invalid bindings file" : error) << " (" << path
                  << "); using legacy controls\n";
        state.bindings = {};
        return;
    }
    state.applied = true;
    std::cerr << "[action-bindings] loaded profile=" << activeProfile
              << " device=" << activeDevice
              << " file=" << path.string() << '\n';
}

drakengard::ControlSettings effectiveControls(const drakengard::config::DrakengardConfig& cfg,
                                              const ActionBindingRuntime& keyboardState,
                                              const ActionBindingRuntime& gamepadState) {
    auto controls = cfg.controls;
    for (const auto* state : {&keyboardState, &gamepadState})
        if (state->applied && controls.profiles.contains(state->profile) &&
            controls.profiles.at(state->profile).device == state->device)
            controls.profiles.at(state->profile) =
                drakengard::applyActionBindings(controls.profiles.at(state->profile), state->bindings);
    return controls;
}
}

void drakengard::syncActiveNativeSaveFiles() {
    std::lock_guard lock(activeNativeSaveFilesMutex);
    if (activeNativeSaveFiles) activeNativeSaveFiles->syncNow();
}

int main(int argc, char** argv) {
    drakengard::trace::enableFromEnv();
    const auto base = std::filesystem::absolute(argv[0]).parent_path();
    const auto configPath = base / "config" / "Drakengard.ini";
    drakengard::config::setActiveConfigPath(configPath);
    const bool iniMode = argc == 1;
    drakengard::config::ConfigManager configManager;
    drakengard::config::DrakengardConfig config;
    int volume = 0;
    std::filesystem::path elfPath;
    std::filesystem::path isoPath;
    std::optional<std::filesystem::path> nativeSaveDir;
    int nativeSlot = 1;
    bool nativeSlotExplicit = false;
    for (const char* key : {"DRAKENGARD_MEMORY_CARD", "DRAKENGARD_READ_ONLY_MEMORY_CARD"}) {
        if (auto card = environmentPath(key); card && looksLikeRawCard(*card)) {
            std::cerr << "Raw PS2 memory-card images are not supported by the native HLE runner; "
                         "use native saves/slotNN.dat files\n";
            return 2;
        }
    }
    for (const char* key : {"DRAKENGARD_NATIVE_SAVE_DIR", "DRAKENGARD_SAVE_DIR",
                            "DRAKENGARD_SAVES_DIR"}) {
        if (auto value = environmentPath(key)) {
            nativeSaveDir = std::move(value);
            break;
        }
    }
    for (const char* key : {"DRAKENGARD_SAVE_FILE", "DRAKENGARD_SLOT_FILE"}) {
        if (auto value = environmentPath(key)) {
            const int slot = slotFromFileName(*value);
            if (slot != 0) {
                if (!nativeSaveDir) nativeSaveDir = value->parent_path();
                nativeSlot = slot;
                nativeSlotExplicit = true;
                break;
            }
        }
    }
    for (const char* key : {"DRAKENGARD_SAVE_SLOT", "DRAKENGARD_NATIVE_SLOT"}) {
        if (auto value = environmentPath(key)) {
            const std::string text = value->string();
            int slot = 0;
            const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), slot);
            if (!text.empty() && error == std::errc{} && end == text.data() + text.size() && slot > 0) {
                nativeSlot = slot;
                nativeSlotExplicit = true;
                break;
            }
        }
    }
    if (!nativeSaveDir) {
        if (auto card = environmentPath("DRAKENGARD_MEMORY_CARD"))
            nativeSaveDir = std::move(card);
    }

    if (iniMode) {
        std::string error;
        if (!configManager.load(base, true, &error)) {
            std::cerr << "Could not load config/Drakengard.ini: " << error << '\n';
            return 2;
        }
        config = configManager.snapshot();
        if (!drakengard::config::hasValidFirmwareShape(config)) {
            std::cerr << "Invalid or incomplete firmware entries in config/Drakengard.ini\n";
            return 2;
        }
        elfPath = base / config.firmware.bootElf;
        isoPath = base / config.firmware.iso;
        volume = config.volume;
        if (const auto card = drakengard::config::resolveSafeActiveCard(base, config.activeCard)) {
            if (slotFromFileName(*card)) {
                if (!nativeSaveDir) nativeSaveDir = card->parent_path();
            } else if (!nativeSaveDir && !looksLikeRawCard(*card)) {
                nativeSaveDir = *card;
            }
        }
    } else if (argc == 2 || argc == 3) {
        configManager.load(base, false);
        config = configManager.snapshot();
        elfPath = argv[1];
        isoPath = argc == 3 ? std::filesystem::path(argv[2]) : PS2Runtime::getIoPaths().cdImage;
        if (isoPath.empty()) {
            std::cerr << "Native HLE runner requires an ISO path or configured disc image\n";
            return 2;
        }
    } else {
        std::cerr << "Native HLE runner takes ELF and optional ISO (no firmware/BIOS arguments)\n";
        return 2;
    }
    if (!nativeSlotExplicit)
        nativeSlot = config.activeSlot > 0 ? config.activeSlot : 1;
    ActionBindingRuntime keyboardBindings, gamepadBindings;
    const auto configDir = base / "config";
    refreshActionBindings(keyboardBindings, configDir, config.controls.activeKeyboard,
                          config.controls.activeKeyboardProfile().device);
    refreshActionBindings(gamepadBindings, configDir, config.controls.activeGamepad,
                          config.controls.activeGamepadProfile().device);
    drakengard::configurePerfOverlay(config.perfOverlay);
    configManager.addListener([&](const drakengard::config::DrakengardConfig& cfg) {
        const auto previousKeyboardProfile = keyboardBindings.profile;
        const auto previousDevice = keyboardBindings.device;
        drakengard::configurePerfOverlay(cfg.perfOverlay);
        drakengard::configureDirectInput({cfg.mouse.sensitivity, cfg.mouse.invertX,
                                          cfg.mouse.invertY, cfg.mouse.centerRate});
        refreshActionBindings(keyboardBindings, configDir, cfg.controls.activeKeyboard,
                              cfg.controls.activeKeyboardProfile().device);
        refreshActionBindings(gamepadBindings, configDir, cfg.controls.activeGamepad,
                              cfg.controls.activeGamepadProfile().device);
        if (previousKeyboardProfile != cfg.controls.activeKeyboard ||
            previousDevice != cfg.controls.activeKeyboardProfile().device)
            drakengard::testMenuQueueUiAction(drakengard::HostUiAction::ResetDirectInputMouseLook);
        applyHostPadControls(effectiveControls(cfg, keyboardBindings, gamepadBindings));
    });
    drakengard::configureDirectInput({config.mouse.sensitivity, config.mouse.invertX,
                                      config.mouse.invertY, config.mouse.centerRate});
    applyHostPadControls(effectiveControls(config, keyboardBindings, gamepadBindings));
    drakengard::configureTestMenu(config.debug.testMenu, &configManager);
    drakengard::configureTestMenuControls(configDir,
        [&](const drakengard::ActionBindings& candidate, std::string* error) {
            const auto snapshot = configManager.snapshot();
            const bool keyboard = candidate.profile == snapshot.controls.activeKeyboard &&
                candidate.device == snapshot.controls.activeKeyboardProfile().device;
            const bool gamepad = candidate.profile == snapshot.controls.activeGamepad &&
                candidate.device == snapshot.controls.activeGamepadProfile().device;
            if (!keyboard && !gamepad) {
                if (error) *error = "Active profile or device changed";
                return false;
            }
            const auto validation = candidate.validate();
            const auto conflicts = candidate.findConflicts();
            if (!validation.empty() || !conflicts.empty()) {
                if (error) *error = !validation.empty() ? validation.front() : conflicts.front();
                return false;
            }
            auto& runtime = keyboard ? keyboardBindings : gamepadBindings;
            runtime.profile = candidate.profile;
            runtime.device = candidate.device;
            runtime.bindings = candidate;
            runtime.applied = true;
            runtime.attempted = true;
            applyHostPadControls(effectiveControls(snapshot, keyboardBindings, gamepadBindings));
            if (error) error->clear();
            return true;
        });
    struct TestMenuShutdownGuard {
        ~TestMenuShutdownGuard() { drakengard::testMenuShutdown(); }
    } testMenuShutdownGuard;
    setDefaultEnvironment(iniMode);
    if (!nativeSaveDir)
        nativeSaveDir = iniMode ? (base / "saves") : (std::filesystem::current_path() / "saves");

    try {
        if (!verifyEuropeIso(isoPath.string().c_str())) {
            std::cerr << "Native input refused: cannot hash file or wrong Europe ISO SHA-256\n";
            return 2;
        }
        std::cout << "Verified Europe ISO SHA-256" << std::endl;
        const auto trustedElf = base / "data" / "boot.elf";
        if (!verifyEuropeElf(elfPath.string().c_str())) {
            if (!extractBootElf(base, elfPath, isoPath)) {
                std::cerr << "Boot ELF extraction refused or failed; destination was not replaced\n";
                std::cerr << "Native input refused: cannot hash file or wrong Europe ELF SHA-256\n";
                return 2;
            }
        } else if (!aliasesPath(elfPath, trustedElf) && !std::filesystem::is_regular_file(elfPath)) {
            std::cerr << "Native input refused: ELF path is not a regular file\n";
            return 2;
        }
        if (!verifyEuropeElf(elfPath.string().c_str())) {
            std::cerr << "Native input refused: cannot hash file or wrong Europe ELF SHA-256\n";
            return 2;
        }
        std::cout << "Verified Europe ELF SHA-256" << std::endl;

        PS2Runtime::IoPaths paths = PS2Runtime::getIoPaths();
        paths.cdImage = isoPath;
        auto nativeSaves = std::make_unique<drakengard::NativeSaveFiles>(*nativeSaveDir, nativeSlot);
        paths.mcRoot = nativeSaves->stagingRoot();
        std::cerr << "[native-saves] saves=" << nativeSaves->savesDirectory()
                  << " slot=" << nativeSaves->slotNumber()
                  << " files=system.dat," << drakengard::NativeSaveFiles::slotFileName(nativeSlot)
                  << " staging=" << paths.mcRoot << '\n';
        PS2Runtime::setIoPaths(paths);
        auto runtime = std::make_unique<PS2Runtime>();
        struct Diagnostics {
            unsigned frames{};
            GuestFrameCapture capture;
            std::unique_ptr<drakengard::HostAudioOutput> audio;
            SilentAudioProbe audioProbe;
        } diagnostics;
        runtime->setDebugUiCallbacks(
            [](PS2Runtime&, void*) {},
            [](PS2Runtime& rt, void* data) {
                auto& state = *static_cast<Diagnostics*>(data);
                drakengard::testMenuDrawOverlay();
                state.capture.observe(rt.gs());
                drakengard::pollGsProductionMetrics();
                auto& ticks = state.frames;
                if (++ticks % 120 != 0) return;
                drakengard::trace::checkpoint(5, ticks);
                if (state.audio) state.audio->reportProgress();
                if (state.audioProbe.active) state.audioProbe.report();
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
            },
            [](PS2Runtime&, void*) { stopHostInputThread(); },
            &diagnostics);
        runtime->setMissingFunctionPolicy(PS2Runtime::MissingFunctionPolicy::Stop);
        const bool controlled = configureHostPadWindow();
        const char* audioProbeSetting=std::getenv("DRAKENGARD_AUDIO_PROBE");
        const bool audioProbeRequested=audioProbeSetting && std::string(audioProbeSetting)=="1";
        if (!runtime->initialize("Drakengard PAL RU | experimental")) return 3;
        drakengard::initializeRasterDevice();
        drakengard::initializeNativeSif(*runtime);
        const bool audioProbe=audioProbeRequested && controlled && hostPadWindowHiddenRequested();
        if (audioProbe) {
            diagnostics.audioProbe.active=true;
            drakengard::setCooperativeAudioSink([&probe=diagnostics.audioProbe](std::array<int32_t,2> pcm) noexcept {
                probe.push(pcm);
            });
            std::cerr << "[ezsound-audio-probe] enabled=silent hidden_controlled=1\n";
        }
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
            if (hostPadWindowHiddenRequested() && !hostPadWindowIsHidden())
                throw std::runtime_error("Hidden controller diagnostic window was not hidden");
            std::cerr << "[diagnostic-host] hidden_requested=" << hostPadWindowHiddenRequested()
                      << " hidden=" << hostPadWindowIsHidden() << '\n';
            std::cerr << "[diagnostic-host] controller source keeps frame/event loop running while minimized\n";
        }
        pollVirtualPadInput();
        diagnostics.capture.enable(runtime->gs());
        if (!runtime->loadELF(elfPath.string().c_str())) return 4;
        // loadELF derives I/O paths from the ELF location, including mcRoot.
        // Keep those paths and restore the isolated native-save staging root.
        auto loadedPaths = PS2Runtime::getIoPaths();
        loadedPaths.mcRoot = nativeSaves->stagingRoot();
        PS2Runtime::setIoPaths(loadedPaths);
        drakengard::trace::checkpoint(2);
        startHostInputThread();
        try { runtime->run(); }
        catch (...) {
            stopHostInputThread();
            releaseDirectMouseCapture();
            drakengard::testMenuShutdown();
            drakengard::trace::checkpoint(6);
            drakengard::dumpEeWatchedWrites();
            try { diagnostics.capture.saveFinal(runtime->gs()); }
            catch (const std::exception& error) { std::cerr << "Final frame diagnostic failed: " << error.what() << '\n'; }
            throw;
        }
        stopHostInputThread();
        releaseDirectMouseCapture();
        drakengard::testMenuShutdown();
        drakengard::trace::checkpoint(7);
        drakengard::dumpEeWatchedWrites();
        diagnostics.capture.saveFinal(runtime->gs());
        std::cerr << "Diagnostic run ended; this is not a playable-port acceptance result\n";
        return 5;
    } catch (const std::exception& error) {
        stopHostInputThread();
        releaseDirectMouseCapture();
        drakengard::testMenuShutdown();
        std::cerr << "Native blocker: " << error.what() << '\n';
        return 6;
    }
}
