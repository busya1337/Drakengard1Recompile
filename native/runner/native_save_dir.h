#pragma once

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace drakengard {
class NativeSaveFiles;
inline std::mutex activeNativeSaveFilesMutex;
inline NativeSaveFiles* activeNativeSaveFiles{};

// Native saves keep system.dat and numbered slotNN.dat files in saves/.
// The game still talks to a normal PS2 memory-card directory, so the runner
// stages BESLES-52322/<files> in a private temporary directory and mirrors the
// two save files back atomically while the game runs.
class NativeSaveFiles {
public:
    static constexpr std::size_t SystemBytes = 128;
    static constexpr std::size_t SlotBytes = 1296;

    NativeSaveFiles(std::filesystem::path savesDirectory, int slotNumber)
        : saves(std::filesystem::absolute(std::move(savesDirectory))),
          slot(slotNumber > 0 ? slotNumber : 1),
          slotFile(saves / slotFileName(slot)),
          systemFile(saves / "system.dat") {
        namespace fs = std::filesystem;
        std::error_code ec;
        const auto status = fs::symlink_status(saves, ec);
        if (ec && ec != std::errc::no_such_file_or_directory)
            throw std::runtime_error("Cannot inspect native saves directory");
        if (!ec && fs::is_symlink(status))
            throw std::runtime_error("Native saves directory must not be a symlink");
        if (!ec && !fs::is_directory(status))
            throw std::runtime_error("Native saves path is not a directory");
        fs::create_directories(saves, ec);
        if (ec)
            throw std::runtime_error("Cannot create native saves directory");
        saves = fs::canonical(saves, ec);
        if (ec)
            throw std::runtime_error("Cannot resolve native saves directory");
        slotFile = saves / slotFileName(slot);
        systemFile = saves / "system.dat";

        const auto stamp = static_cast<unsigned long long>(
            std::chrono::steady_clock::now().time_since_epoch().count());
        staging = fs::temp_directory_path(ec) /
            ("drakengard-native-save-" + std::to_string(stamp));
        if (ec || !fs::create_directories(staging, ec) || ec)
            throw std::runtime_error("Cannot create native save staging directory");
        stageSaveDir = staging / "BESLES-52322";
        stageSystem = stageSaveDir / "BESLES-52322";
        stageSlot = stageSaveDir / "gamefile";

        try {
            acquireLease();
            fs::create_directories(stageSaveDir, ec);
            if (ec) throw std::runtime_error("Cannot create native save staging folder");
            const bool hasSystem = fs::is_regular_file(systemFile, ec) && !ec;
            ec.clear();
            const bool hasSlot = fs::is_regular_file(slotFile, ec) && !ec;
            if (hasSystem || hasSlot) {
                if (hasSystem) {
                    fs::copy_file(systemFile, stageSystem, fs::copy_options::overwrite_existing, ec);
                    if (ec) throw std::runtime_error("Cannot stage native system save");
                }
                if (hasSlot) {
                    fs::copy_file(slotFile, stageSlot, fs::copy_options::overwrite_existing, ec);
                    if (ec) throw std::runtime_error("Cannot stage native slot save");
                }
            }
        } catch (...) {
            releaseLease();
            fs::remove_all(staging, ec);
            throw;
        }
        std::lock_guard lock(activeNativeSaveFilesMutex);
        activeNativeSaveFiles = this;
    }

    NativeSaveFiles(const NativeSaveFiles&) = delete;
    NativeSaveFiles& operator=(const NativeSaveFiles&) = delete;

    ~NativeSaveFiles() {
        {
            std::lock_guard lock(activeNativeSaveFilesMutex);
            if (activeNativeSaveFiles == this) activeNativeSaveFiles = nullptr;
        }
        try { syncNow(); } catch (...) {}
        releaseLease();
        std::error_code ec;
        std::filesystem::remove_all(staging, ec);
    }

    void syncNow() {
        std::lock_guard lock(syncMutex);
        syncOnce();
    }

    const std::filesystem::path& stagingRoot() const { return staging; }
    const std::filesystem::path& savesDirectory() const { return saves; }
    const std::filesystem::path& slotPath() const { return slotFile; }
    const std::filesystem::path& systemPath() const { return systemFile; }
    int slotNumber() const { return slot; }

    static std::string slotFileName(int slotNumber) {
        if (slotNumber < 1) slotNumber = 1;
        auto digits = std::to_string(slotNumber);
        if (digits.size() < 2) digits.insert(digits.begin(), '0');
        return "slot" + digits + ".dat";
    }

private:
    void acquireLease() {
        namespace fs = std::filesystem;
        leaseFile = slotFile;
        leaseFile += ".drakengard.lock";
#ifdef _WIN32
        lease = CreateFileW(leaseFile.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                            OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (lease == INVALID_HANDLE_VALUE)
            throw std::runtime_error("Cannot acquire native save lease");
        leaseHeld = true;
#else
        const std::string native = leaseFile.string();
        lease = ::open(native.c_str(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (lease == -1)
            throw std::runtime_error("Cannot open native save lease");
        if (::flock(lease, LOCK_EX | LOCK_NB) != 0) {
            ::close(lease);
            lease = -1;
            throw std::runtime_error("Native save slot is already in use");
        }
        leaseHeld = true;
#endif
    }

    void releaseLease() {
        if (!leaseHeld) return;
#ifdef _WIN32
        if (lease != INVALID_HANDLE_VALUE) CloseHandle(lease);
        lease = INVALID_HANDLE_VALUE;
#else
        if (lease != -1) {
            ::flock(lease, LOCK_UN);
            ::close(lease);
        }
        lease = -1;
#endif
        std::error_code ec;
        std::filesystem::remove(leaseFile, ec);
        leaseHeld = false;
    }

    static bool readExact(const std::filesystem::path& path, std::size_t expected,
                          std::vector<char>* bytes) {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(path, ec) || ec) return false;
        if (std::filesystem::file_size(path, ec) != expected || ec) return false;
        std::ifstream input(path, std::ios::binary);
        if (!input) return false;
        bytes->resize(expected);
        input.read(bytes->data(), static_cast<std::streamsize>(expected));
        return input.gcount() == static_cast<std::streamsize>(expected) && !input.bad();
    }

    static bool writeAtomic(const std::filesystem::path& target,
                            const std::vector<char>& bytes) {
        namespace fs = std::filesystem;
        std::error_code ec;
        if (fs::is_symlink(fs::symlink_status(target, ec)) && !ec)
            throw std::runtime_error("Native save file must not be a symlink");
        auto temp = target;
        temp += ".tmp";
        {
            std::ofstream output(temp, std::ios::binary | std::ios::trunc);
            if (!output) return false;
            output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            output.flush();
            if (!output) {
                output.close();
                fs::remove(temp, ec);
                return false;
            }
        }
#ifdef _WIN32
        if (!MoveFileExW(temp.c_str(), target.c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            fs::remove(temp, ec);
            return false;
        }
#else
        if (::rename(temp.c_str(), target.c_str()) != 0) {
            std::remove(temp.c_str());
            return false;
        }
#endif
        return true;
    }

    void syncFile(const std::filesystem::path& staged,
                  const std::filesystem::path& target, std::size_t expected) {
        std::vector<char> bytes;
        if (!readExact(staged, expected, &bytes)) return;
        std::vector<char> existing;
        if (readExact(target, expected, &existing) && existing == bytes)
            return;
        writeAtomic(target, bytes);
    }

    void syncOnce() {
        syncFile(stageSystem, systemFile, SystemBytes);
        syncFile(stageSlot, slotFile, SlotBytes);
    }

    std::filesystem::path saves;
    int slot{1};
    std::filesystem::path slotFile;
    std::filesystem::path systemFile;
    std::filesystem::path staging;
    std::filesystem::path stageSaveDir;
    std::filesystem::path stageSystem;
    std::filesystem::path stageSlot;
    std::filesystem::path leaseFile;
    std::mutex syncMutex;
#ifdef _WIN32
    HANDLE lease{INVALID_HANDLE_VALUE};
#else
    int lease{-1};
#endif
    bool leaseHeld{false};
};

inline void syncActiveNativeSaveFiles() {
    std::lock_guard lock(activeNativeSaveFilesMutex);
    if (activeNativeSaveFiles) activeNativeSaveFiles->syncNow();
}
}
