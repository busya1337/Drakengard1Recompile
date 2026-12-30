#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <span>
#include "../iop_probe/dualshock2.h"

class PS2Runtime;
struct R5900Context;

namespace drakengard {
struct EzSoundAudioStats {
    uint64_t calls{}, uploadCalls{}, decodedFrames{}, decodedSamples{};
    uint64_t nonzeroSamples{}, droppedSamples{}, underruns{};
};
std::recursive_mutex& nativeSifBridgeMutex();
void nativeBridgeSetSif0Receive(bool armed);
void initializeNativeSif(PS2Runtime& runtime);
void resetNativeSifForReboot();
void deliverNativeSif0Reply(uint32_t address, const uint8_t* data, size_t size, bool raiseInterrupt);
bool invokeNativeSifSyscall(uint8_t* ram, R5900Context* ctx, PS2Runtime* runtime, uint32_t number);
bool getLastVirtualPadInput(VirtualPadInput& out);
void setCooperativeAudioSink(std::function<void(std::array<int32_t,2>)> sink);
void observeEzSoundRpc(uint32_t function, std::span<const uint8_t> request);
EzSoundAudioStats getEzSoundAudioStats();
bool strictIopActive();
bool advanceFirmwareIopWhileEeIdle();
void advanceFirmwareIopForEeCycles(uint64_t cycles);
void firmwareIopVideoEvent(bool start);
void publishVirtualPadInput(const VirtualPadInput& input);
bool nativePadRpc(uint32_t sid, std::span<const uint8_t> request, std::span<uint8_t> response);
bool takeFirmwareDmaCompletion();
bool takeFirmwareSif0Completion();
std::optional<uint32_t> firmwareDmaRead(uint32_t address);
bool firmwareDmaWrite(uint32_t address, uint32_t value);
std::optional<uint32_t> eeIntcRead(uint32_t address);
bool eeIntcWrite(uint32_t address, uint32_t value);
void latchEeIntcCause(uint32_t cause);
std::optional<uint32_t> eeIpuRead(uint32_t address);
std::optional<uint64_t> eeIpuRead64(uint32_t address);
bool eeIpuWrite(uint32_t address, uint32_t value);
bool eeIpuWrite64(uint32_t address, uint64_t value);
void writeEeIpuInput(std::span<const uint8_t,16> bytes);
void readEeIpuOutput(std::span<uint8_t,16> bytes);
bool takeEeIpuInterrupt();
uint32_t takeEeIpuDmaCompletions();
std::optional<uint32_t> cooperativeSifGetReg(uint32_t number);
std::optional<uint32_t> cooperativeSifSetReg(uint32_t number, uint32_t value);
std::optional<uint32_t> cooperativeSifRead(uint32_t address);
bool cooperativeSifWrite(uint32_t address, uint32_t value);
}
