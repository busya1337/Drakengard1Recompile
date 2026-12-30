#include "iop_bridge.h"
#include "native_sif_core.h"
#include "sif1_stream.h"
#include "ps2_runtime.h"
#include "runtime/ps2_memory.h"
#include "sif_transport.h"
#include "strict_device_error.h"
#include "ee_intc_status.h"
#include "ee_ipu_dma.h"
#include "pad_rpc.h"
#include "ezsound_audio.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <utility>
#include <vector>

namespace drakengard {
std::recursive_mutex& nativeSifBridgeMutex() {
    static std::recursive_mutex mutex;
    return mutex;
}

namespace {
class Bridge;

class BridgeSink final : public NativeSifSink {
public:
    Bridge* owner{};
    bool readEe(uint32_t address, uint8_t* data, size_t size) override;
    bool writeEe(uint32_t address, const uint8_t* data, size_t size) override;
    bool readIop(uint32_t address, uint8_t* data, size_t size) override;
    bool writeIop(uint32_t address, const uint8_t* data, size_t size) override;
    void deliverEeToIopDma(uint32_t iopDst, uint32_t eeSrc, uint32_t size, bool chainSegment) override;
    void notifySif0ReceiveArmed(bool armed) override;
};

class Bridge {
public:
    struct PadSlot { bool open{}; uint32_t area{}; uint8_t modeIndex{1}; uint8_t lock{}; uint32_t frame{}; std::array<uint8_t,6> actDir{}, actAlign{}; };
    std::array<std::array<PadSlot,8>,2> pads{};
    unsigned padLogs{};
    NativeSifCore core;
    BridgeSink sink;
    PS2Runtime* runtime{};
    std::span<uint8_t> eeRam, eeScratchpad;
    bool lastSinkArmed{}, lastVideoEvent{};
    NativeSif1Stream chainStream;
    VirtualPadInput lastPad{};
    bool hasPad{};
    std::function<void(std::array<int32_t,2>)> audioSink;
    std::atomic<bool> audioEnabled{};
    EzSoundAudioProducer ezSoundAudio;
    EeIntcStatus intcStatus;
    EeIpu ipu;
    EeIpuDma ipuDma;
    uint64_t ipuCommands{};
    uint64_t ipuBPictureTypes{};
    uint64_t ipuMotionCommands{};
    uint64_t ipuInputTransfers{},ipuOutputTransfers{};
    uint64_t ipuLargeOutputTransfers{},ipuCscCommands{};
    uint32_t ipuToStart{},ipuToQwc{},ipuFromStart{},ipuFromQwc{};
    uint64_t ipuToMovieFrame{},ipuFromMovieFrame{},ipuMovieTraceLogs{};
    bool ipuTraceEnabled{eeIpuTraceEnabled()};

    Bridge() { sink.owner=this; }
    bool eePhysical(uint32_t address,uint32_t bytes,uint32_t& physical) const {
        const bool direct=address<0x02000000u || (address>=0x20000000u&&address<0x22000000u) ||
            (address>=0x80000000u&&address<0x82000000u) ||
            (address>=0xa0000000u&&address<0xa2000000u);
        physical=address&0x01ffffffu;
        return direct && physical<0x02000000u && bytes<=0x02000000u-physical &&
            eeRam.data()!=nullptr && physical<=eeRam.size() && bytes<=eeRam.size()-physical;
    }
    VirtualPadInput currentPadInput() const { return hasPad?lastPad:neutralPadInput(); }
    void writePadSlot(PadSlot& slot,uint32_t index) {
        const auto data=makePadData(currentPadInput(),slot.frame,slot.modeIndex,slot.lock);
        std::memcpy(eeRam.data()+slot.area+index*PadDataNewBytes,&data,sizeof(data));
    }
    void writePadBoth(PadSlot& slot) { slot.frame++; writePadSlot(slot,0); slot.frame++; writePadSlot(slot,1); }
    void writePadNext(PadSlot& slot) { slot.frame++; writePadSlot(slot,slot.frame&1); }
    void pumpIpu() {
        uint32_t suspendWord{};
        const bool enabled = runtime && runtime->memory().read32(0x1000e000u) & 1u &&
            core.read(0x1000f520u, suspendWord) && !(suspendWord & 0x10000u);
        ipuDma.pump(ipu,eeRam,eeScratchpad,enabled);
        if (!ipuTraceEnabled) return;
        IpuMovieStats stats;
        while (ipu.takeMovieStats(stats)) {
            if (++ipuMovieTraceLogs>64) continue;
            std::cerr << "[ipu-movie-frame] id=" << stats.frameId << " command=0x" << std::hex
                      << stats.command << std::dec << " picture_type=" << stats.pictureType
                      << " macroblocks=" << stats.macroblocks << " decoded_macroblocks="
                      << stats.decodedMacroblocks << " decoded_picture_types=0x" << std::hex
                      << stats.decodedPictureTypes << " decoded_yuv_fnv1a64=0x"
                      << stats.decoded.fnv1a << std::dec << " decoded_y="
                      << unsigned(stats.decoded.minimum[0]) << ':' << unsigned(stats.decoded.maximum[0])
                      << " decoded_cb=" << unsigned(stats.decoded.minimum[1]) << ':'
                      << unsigned(stats.decoded.maximum[1]) << " decoded_cr="
                      << unsigned(stats.decoded.minimum[2]) << ':' << unsigned(stats.decoded.maximum[2])
                      << " csc_yuv_fnv1a64=0x" << std::hex << stats.cscInput.fnv1a
                      << std::dec << " y=" << unsigned(stats.cscInput.minimum[0]) << ':'
                      << unsigned(stats.cscInput.maximum[0]) << " cb="
                      << unsigned(stats.cscInput.minimum[1]) << ':'
                      << unsigned(stats.cscInput.maximum[1]) << " cr="
                      << unsigned(stats.cscInput.minimum[2]) << ':'
                      << unsigned(stats.cscInput.maximum[2]) << " rgba_fnv1a64=0x"
                      << std::hex << stats.rgbaFnv1a << std::dec << " nonblack_pixels="
                      << stats.nonBlackPixels << '\n';
        }
    }
    uint32_t readIntcStatus() const { return intcStatus.read(); }
    void acknowledgeIntcStatus(uint32_t value) {
        intcStatus.acknowledge(value);
        drakengard::trace::emitCounted(drakengard::trace::Kind::EeIntcAck, value, 0, 0, 0);
    }
    void latchIntcCause(uint32_t cause) {
        intcStatus.raise(cause);
        drakengard::trace::emitCounted(drakengard::trace::Kind::EeIntcRaise, cause, 0, 0, 0);
    }
    uint32_t readIpu(uint32_t address) {
        pumpIpu();
        return EeIpuDma::owns(address)?ipuDma.read(address):ipu.read(address);
    }
    uint64_t readIpu64(uint32_t address) { pumpIpu(); return ipu.read64(address); }
    void writeIpu(uint32_t address,uint32_t value) {
        pumpIpu();
        if (EeIpuDma::owns(address)) {
            ipuDma.write(address,value);
            if (address==0x1000b400u && (value&0x100u)) {
                ipuToStart=ipuDma.read(0x1000b410u); ipuToQwc=ipuDma.read(0x1000b420u);
                ipuToMovieFrame=ipu.diagnosticCurrentMovieFrameId();
            }
            if (address==0x1000b000u && (value&0x100u)) {
                ipuFromStart=ipuDma.read(0x1000b010u); ipuFromQwc=ipuDma.read(0x1000b020u);
                ipuFromMovieFrame=ipu.diagnosticCurrentMovieFrameId();
            }
        }
        else ipu.write(address,value);
        pumpIpu();
        if (address==EeIpu::Command) {
            const auto count=++ipuCommands;
            if (ipuTraceEnabled && count<=64 && (count<=16 || (count&(count-1))==0))
                std::cerr << "[ee-ipu-command] value=0x" << std::hex << value
                          << " result=0x" << ipu.diagnosticCommand()
                          << " bp=0x" << ipu.read(EeIpu::Position) << std::dec << " count=" << count << '\n';
            if ((value&0xfc000000u)==0x34000000u && ((ipu.read(EeIpu::Control)>>24)&7u)==3) {
                const auto bCount=++ipuBPictureTypes;
                if (ipuTraceEnabled && bCount<=64 && (bCount<=16 || (bCount&(bCount-1))==0))
                    std::cerr << "[ee-ipu-b-mbt] result=0x" << std::hex << ipu.diagnosticCommand()
                              << " ctrl=0x" << ipu.read(EeIpu::Control)
                              << " bp=0x" << ipu.read(EeIpu::Position) << " top=0x" << ipu.read(EeIpu::Top)
                              << std::dec << " count=" << bCount << '\n';
            }
            if ((value&0xfc000000u)==0x38000000u) {
                const auto motionCount=++ipuMotionCommands;
                if (ipuTraceEnabled && motionCount<=64 && (motionCount<=16 || (motionCount&(motionCount-1))==0))
                    std::cerr << "[ee-ipu-motion] value=0x" << std::hex << value
                              << " result=0x" << ipu.diagnosticCommand()
                              << " ctrl=0x" << ipu.read(EeIpu::Control)
                              << " bp=0x" << ipu.read(EeIpu::Position)
                              << " top=0x" << ipu.read(EeIpu::Top)
                              << std::dec << " count=" << motionCount << '\n';
            }
            if ((value>>28)==7) {
                const auto cscCount=++ipuCscCommands;
                if (ipuTraceEnabled && cscCount<=64 && (cscCount<=16 || (cscCount&(cscCount-1))==0))
                    std::cerr << "[ee-ipu-csc] movie_frame=" << std::dec << ipu.diagnosticCurrentMovieFrameId()
                              << " value=0x" << std::hex << value
                              << " ctrl=0x" << ipu.read(EeIpu::Control)
                              << " bp=0x" << ipu.read(EeIpu::Position)
                              << std::dec << " macroblocks=" << (value&0x7ffu)
                              << " count=" << cscCount << '\n';
            }
        }
    }
    void writeIpuInput(std::span<const uint8_t,16> bytes) {
        pumpIpu();
        if (!ipu.push(bytes)) throw StrictDeviceError("CPU IPU input FIFO write would overflow");
        pumpIpu();
    }
    void readIpuOutput(std::span<uint8_t,16> bytes) {
        pumpIpu();
        if (!ipu.pop(bytes)) throw StrictDeviceError("CPU IPU output FIFO is empty");
        pumpIpu();
    }
    bool takeIpuInterrupt() { pumpIpu(); return ipu.takeInterrupt(); }
    uint32_t takeIpuDmaCompletions() {
        pumpIpu(); const auto causes=ipuDma.takeCompletions();
        if ((causes&16u) && ipuTraceEnabled) {
            const auto count=++ipuInputTransfers;
            if (count<=64 && (count<=16 || (count&(count-1))==0)) {
                const uint64_t size=uint64_t(ipuToQwc)*16;
                const uint64_t offset=ipuToStart&0x1fffffffu;
                std::cerr << "[ee-ipu-to-complete] movie_frame=";
                if (ipuToMovieFrame) std::cerr << ipuToMovieFrame;
                else std::cerr << "unassigned";
                std::cerr << " start=0x" << std::hex << ipuToStart
                          << " end=0x" << ipuDma.read(0x1000b410u)
                          << " qwc=0x" << ipuToQwc;
                if (!(ipuToStart&0x80000000u) && offset<=eeRam.size() &&
                    size<=eeRam.size()-offset) {
                    uint64_t hash=14695981039346656037ull;
                    for (uint64_t i=0;i<size;++i) hash=(hash^eeRam[offset+i])*1099511628211ull;
                    std::cerr << " source_fnv1a64=0x" << hash;
                }
                std::cerr << std::dec << " count=" << count << '\n';
            }
        }
        if (causes&8u) {
            const auto count=++ipuOutputTransfers;
            const auto large=ipuFromQwc>48?++ipuLargeOutputTransfers:0;
            if (ipuTraceEnabled && count<=64 &&
                (count<=16 || (count&(count-1))==0 || (large && large<=64 && (large<=16 || (large&(large-1))==0)))) {
                std::cerr << "[ee-ipu-from-complete] movie_frame=";
                if (ipuFromMovieFrame) std::cerr << std::dec << ipuFromMovieFrame;
                else std::cerr << "unassigned";
                std::cerr << " start=0x" << std::hex << ipuFromStart
                          << " end=0x" << ipuDma.read(0x1000b010u) << " qwc=0x" << ipuFromQwc;
                if ((ipuFromStart&0x80000000u) && (ipuFromStart&0x7fffffffu)<eeScratchpad.size()) {
                    const auto offset=ipuFromStart&0x7fffffffu;
                    const uint64_t size=uint64_t(ipuFromQwc)*16;
                    if (size<=eeScratchpad.size()-offset) {
                        uint64_t hash=14695981039346656037ull;
                        for (uint64_t i=0;i<size;++i) hash=(hash^eeScratchpad[offset+i])*1099511628211ull;
                        std::cerr << " scratch_fnv1a64=0x" << hash;
                    }
                } else if (!(ipuFromStart&0x80000000u)) {
                    const auto offset=ipuFromStart&0x1fffffffu;
                    const uint64_t size=uint64_t(ipuFromQwc)*16;
                    if (offset<eeRam.size() && size<=eeRam.size()-offset) {
                        uint64_t hash=14695981039346656037ull;
                        for (uint64_t i=0;i<size;++i) hash=(hash^eeRam[offset+i])*1099511628211ull;
                        std::cerr << " ram_fnv1a64=0x" << hash;
                    }
                }
                std::cerr << " ctrl=0x" << ipu.read(EeIpu::Control) << " top=0x" << ipu.read(EeIpu::Top)
                          << std::dec << " count=" << count << '\n';
            }
        }
        return causes;
    }
};
Bridge bridge;

bool BridgeSink::readEe(uint32_t a, uint8_t* data, size_t n) {
    const bool segment = a < 0x2000000u || (a >= 0x20000000u && a < 0x40000000u) || (a >= 0x80000000u && a < 0xa0000000u);
    const uint32_t physical = a < 0x2000000u ? a : a & 0x1fffffffu;
    if (!segment || physical > NativeSifCore::EeRamSize || n > NativeSifCore::EeRamSize - physical) return false;
    if (!n) return true;
    if (!owner->eeRam.data()) return false;
    std::memcpy(data, owner->eeRam.data()+physical, n); return true;
}
bool BridgeSink::writeEe(uint32_t a, const uint8_t* data, size_t n) {
    const bool segment = a < 0x2000000u || (a >= 0x20000000u && a < 0x40000000u) || (a >= 0x80000000u && a < 0xa0000000u);
    const uint32_t physical = a < 0x2000000u ? a : a & 0x1fffffffu;
    if (!segment || physical > NativeSifCore::EeRamSize || n > NativeSifCore::EeRamSize - physical) return false;
    if (!n) return true;
    if (!owner->eeRam.data()) return false;
    std::memcpy(owner->eeRam.data()+physical, data, n); return true;
}
bool BridgeSink::readIop(uint32_t a, uint8_t* data, size_t n) { return owner->runtime && owner->runtime->readIopMemory(a,data,n); }
bool BridgeSink::writeIop(uint32_t a, const uint8_t* data, size_t n) { return owner->runtime && owner->runtime->writeIopMemory(a,data,n); }
void BridgeSink::deliverEeToIopDma(uint32_t dst, uint32_t src, uint32_t size, bool chainSegment) {
    auto route = [&](uint32_t source, uint32_t destination, uint32_t bytes) {
        try { processSifTransfer(owner->runtime, owner->eeRam.data(), {ps2x::iop::SifTransferKind::SetDma, ps2x::iop::SifTransferPhase::AfterCopy, source, destination, bytes}); }
        catch (const StrictDeviceError&) { throw; }
        catch (const std::exception& e) { throw StrictDeviceError(e.what()); }
    };
    if (!chainSegment) { route(src,dst,size); return; }
    try {
        std::array<uint8_t,4096> chunk{};
        const uint32_t physicalSrc = src < 0x2000000u ? src : src & 0x1fffffffu;
        for (size_t offset=0; offset<size;) {
            const size_t count=std::min<size_t>(chunk.size(),size-offset);
            if (!readEe(src+uint32_t(offset),chunk.data(),count)) throw StrictDeviceError("Cannot read SIF stream from EE RAM");
            owner->chainStream.append(physicalSrc+uint32_t(offset),chunk.data(),count); offset+=count;
        }
        while (auto packet=owner->chainStream.next()) {
            if (!packet->bytes.empty() &&
                !writeIop(packet->target,packet->bytes.data(),packet->bytes.size()))
                throw StrictDeviceError("Cannot write SIF1 chain payload to IOP RAM");
            route(packet->sourceEe,packet->target,static_cast<uint32_t>(packet->bytes.size()));
        }
    } catch (const StrictDeviceError&) { owner->chainStream.reset(); throw; }
    catch (const std::exception& e) { owner->chainStream.reset(); throw StrictDeviceError(e.what()); }
}
void BridgeSink::notifySif0ReceiveArmed(bool armed) {
    owner->lastSinkArmed=armed;
    nativeSifChannelSetReceiveEnabled(owner->runtime,armed);
}
}

void initializeNativeSif(PS2Runtime& runtime) {
    {
        std::lock_guard lock(nativeSifBridgeMutex());
        bridge.runtime=&runtime;
        bridge.eeRam={runtime.memory().getRDRAM(),PS2_RAM_SIZE};
        bridge.eeScratchpad={runtime.memory().getScratchpad(),0x4000u};
        bridge.core.reset(); bridge.chainStream.reset(); bridge.lastSinkArmed=false; bridge.pads={};
        bridge.ezSoundAudio.reset();
        bridge.core.markCommandReceiverReady();
        // Native peer is SIFINIT|CMDINIT|BOOTEND (0x70000), not firmware execution.
        bridge.core.orIopFlags(0x50000u);
        bridge.core.startSifReceive(bridge.sink);
    }
    ensureNativeMcservRoutes(&runtime);
}
void resetNativeSifForReboot() {
    std::lock_guard lock(nativeSifBridgeMutex()); bridge.core.reset(); bridge.core.markCommandReceiverReady(); bridge.core.orIopFlags(0x50000u);
    bridge.core.startSifReceive(bridge.sink);
    bridge.chainStream.reset(); bridge.pads={}; bridge.ezSoundAudio.reset();
}
void deliverNativeSif0Reply(uint32_t address,const uint8_t* data,size_t size,bool raiseInterrupt) {
    std::lock_guard lock(nativeSifBridgeMutex());
    try {
        if (!bridge.core.deliverSif0Reply(address,data,size,raiseInterrupt,bridge.sink))
            throw StrictDeviceError("Native SIF0 reply rejected");
    } catch (const StrictDeviceError&) { throw; }
    catch (const std::exception& e) { throw StrictDeviceError(e.what()); }
}
void nativeBridgeSetSif0Receive(bool armed) {
    std::lock_guard lock(nativeSifBridgeMutex());
    if (armed) bridge.core.startSifReceive(bridge.sink);
    else bridge.core.stopSif0(bridge.sink);
}
bool strictIopActive() { return false; }
bool invokeNativeSifSyscall(uint8_t*, R5900Context* ctx, PS2Runtime* runtime, uint32_t number) {
    std::lock_guard lock(nativeSifBridgeMutex());
    if (runtime) { bridge.runtime=runtime; bridge.eeRam={runtime->memory().getRDRAM(),PS2_RAM_SIZE}; bridge.eeScratchpad={runtime->memory().getScratchpad(),0x4000u}; }
    if (!ctx || !bridge.runtime) throw StrictDeviceError("Native SIF syscall requires context and runtime");
    if (number==0x6b) { bridge.core.stopSif0(bridge.sink); return true; }
    if (number==0x76) { ensureNativeMcservRoutes(bridge.runtime); setReturnS32(ctx,bridge.core.dmaStat(getRegU32(ctx,4))); return true; }
    if (number==0x77) {
        ensureNativeMcservRoutes(bridge.runtime);
        static unsigned logs{};
        static const bool verbose=std::getenv("DRAKENGARD_VERBOSE_LOG")!=nullptr;
        if (logs++<32 && verbose) {
            const uint32_t dmat=getRegU32(ctx,4), count=getRegU32(ctx,5);
            std::array<uint8_t,16> d{};
            std::cerr << "[native-sif-setdma] dmat=0x" << std::hex << dmat << " count=" << std::dec << count;
            if (bridge.sink.readEe(dmat,d.data(),d.size())) {
                auto word=[&](unsigned p){ return uint32_t(d[p])|uint32_t(d[p+1])<<8|uint32_t(d[p+2])<<16|uint32_t(d[p+3])<<24; };
                std::cerr << " src=0x" << std::hex << word(0) << " dst=0x" << word(4) << " size=0x" << word(8) << " attr=0x" << word(12);
            }
            std::cerr << std::dec << '\n';
        }
        try { setReturnS32(ctx,static_cast<int32_t>(bridge.core.setDma(getRegU32(ctx,4),getRegU32(ctx,5),bridge.sink))); }
        catch (const StrictDeviceError&) { throw; } catch (const std::exception& e) { throw StrictDeviceError(e.what()); }
        return true;
    }
    if (number==0x78) { ensureNativeMcservRoutes(bridge.runtime); try { setReturnS32(ctx,static_cast<int32_t>(bridge.core.setDChain(bridge.sink))); }
        catch (const StrictDeviceError&) { throw; } catch (const std::exception& e) { throw StrictDeviceError(e.what()); } return true; }
    return false;
}
bool getLastVirtualPadInput(VirtualPadInput& out) { std::lock_guard lock(nativeSifBridgeMutex()); if(!bridge.hasPad) return false; out=bridge.lastPad; return true; }
void setCooperativeAudioSink(std::function<void(std::array<int32_t,2>)> sink) {
    std::lock_guard lock(nativeSifBridgeMutex());
    const char* statsSetting=std::getenv("DRAKENGARD_EZSOUND_AUDIO_STATS");
    if (!sink && bridge.audioEnabled.load(std::memory_order_relaxed) &&
        statsSetting && std::strcmp(statsSetting,"1")==0) {
        const auto& audio = bridge.ezSoundAudio;
        std::cerr << "[ezsound-audio] calls=" << audio.calls()
                  << " upload_calls=" << audio.uploadCalls()
                  << " decoded_frames=" << audio.decodedFrames()
                  << " decoded_samples=" << audio.decodedSamples()
                  << " nonzero_samples=" << audio.nonzeroSamples()
                  << " active_streams=" << audio.activeStreams()
                  << " dropped_samples=" << audio.droppedSamples()
                  << " underruns=" << audio.underruns() << '\n';
    }
    bridge.audioSink=std::move(sink);
    bridge.audioEnabled.store(bool(bridge.audioSink),std::memory_order_release);
}
void observeEzSoundRpc(uint32_t function, std::span<const uint8_t> request) {
    if (!bridge.audioEnabled.load(std::memory_order_acquire)) return;
    std::lock_guard lock(nativeSifBridgeMutex());
    if (!bridge.audioSink) return;
    bridge.ezSoundAudio.noteRpcCall();
    if (function != 0 || request.size() < 0x14 || !bridge.runtime) return;
    EzSoundUpload upload;
    if (!parseEzSoundUpload(request,upload) || upload.source>0x02000000u ||
        upload.size>0x02000000u-upload.source) return;
    std::array<uint8_t,0x10000> bytes{};
    if (!bridge.runtime->readIopMemory(upload.source,bytes.data(),upload.size)) return;
    bridge.ezSoundAudio.upload(upload.state,upload.destination,{bytes.data(),upload.size});
}
EzSoundAudioStats getEzSoundAudioStats() {
    std::lock_guard lock(nativeSifBridgeMutex());
    const auto& audio=bridge.ezSoundAudio;
    return {audio.calls(),audio.uploadCalls(),audio.decodedFrames(),audio.decodedSamples(),
            audio.nonzeroSamples(),audio.droppedSamples(),audio.underruns()};
}
bool advanceFirmwareIopWhileEeIdle() { return false; }
void advanceFirmwareIopForEeCycles(uint64_t cycles) {
    if (!bridge.audioEnabled.load(std::memory_order_acquire)) return;
    std::lock_guard lock(nativeSifBridgeMutex());
    if (bridge.audioSink) bridge.ezSoundAudio.advance(cycles,bridge.audioSink);
}
void firmwareIopVideoEvent(bool start) {
    std::lock_guard lock(nativeSifBridgeMutex()); bridge.lastVideoEvent=start;
    if(start) for(auto& port:bridge.pads) for(auto& slot:port) if(slot.open) bridge.writePadNext(slot);
}
void publishVirtualPadInput(const VirtualPadInput& input) { std::lock_guard lock(nativeSifBridgeMutex()); bridge.lastPad=input; bridge.hasPad=true; }
bool nativePadRpc(uint32_t sid,std::span<const uint8_t> request,std::span<uint8_t> response) {
    std::lock_guard lock(nativeSifBridgeMutex());
    if(sid==PadExtSid) {
        std::fill(response.begin(),response.end(),0);
        std::copy_n(request.begin(),std::min(request.size(),response.size()),response.begin());
        static unsigned logs{}; if(logs++==0) std::cerr << "[native-pad] ext sid\n";
        return true;
    }
    if(sid!=PadMainSid) return false;
    if(request.size()<PadDataNewBytes || response.size()<PadDataNewBytes)
        throw std::runtime_error("Unsupported padman RPC buffer size");
    if(!bridge.eeRam.data()) throw std::runtime_error("Padman RPC without EE RAM");
    std::fill(response.begin(),response.end(),0);
    std::copy_n(request.begin(),PadDataNewBytes,response.begin());
    const auto req=std::span<const uint8_t>(request);
    const auto out=std::span<uint8_t>(response);
    const uint32_t command=readPadWord(req,0);
    if(bridge.padLogs++<64) std::cerr << "[native-pad] cmd=0x" << std::hex << command << std::dec << '\n';
    const uint32_t port=readPadWord(req,1), slotNo=readPadWord(req,2);
    auto valid=[&]() { return port<2 && slotNo<8; };
    auto open=[&]() { return valid() && bridge.pads[port][slotNo].open; };
    switch(command) {
    case PadCmdInit: bridge.pads={}; writePadWord(out,3,1); break;
    case PadCmdEnd: for(auto& p:bridge.pads) for(auto& s:p) s.open=false; writePadWord(out,3,1); break;
    case PadCmdGetModVer: writePadWord(out,3,PadModVersion); break;
    case PadCmdOpen: {
        const uint32_t area=readPadWord(req,4);
        uint32_t physical{};
        if(valid() && bridge.eePhysical(area,PadEeAreaBytes,physical)) {
            auto& target=bridge.pads[port][slotNo]; target={}; target.open=true; target.area=physical; target.modeIndex=1;
            bridge.writePadBoth(target); writePadWord(out,3,1); writePadWord(out,5,area);
            if(bridge.padLogs<64) std::cerr << "[native-pad] open port=" << port << " slot=" << slotNo << " area=0x" << std::hex << area << std::dec << '\n';
        } else writePadWord(out,3,0);
        break;
    }
    case PadCmdClose:
        if(open()) { bridge.pads[port][slotNo].open=false; writePadWord(out,3,1); } else writePadWord(out,3,0);
        break;
    case PadCmdSetMainMode: {
        const uint32_t mode=readPadWord(req,3), value=readPadWord(req,4);
        if(open() && mode<2) { auto& p=bridge.pads[port][slotNo]; p.modeIndex=uint8_t(mode); p.lock=uint8_t(value); bridge.writePadBoth(p); writePadWord(out,5,1); }
        else writePadWord(out,5,0);
        break;
    }
    case PadCmdInfoMode: {
        uint32_t result=0;
        if(open()) {
            auto& p=bridge.pads[port][slotNo]; const auto term=readPadWord(req,3), offs=readPadWord(req,4);
            switch(term) {
            case 1: case 2: result=p.modeIndex?7:4; break;
            case 3: result=p.modeIndex; break;
            case 4: result=offs==0xffffffffu?2:offs==0?4:offs==1?7:0; break;
            default: result=uint32_t(-1); break;
            }
        }
        writePadWord(out,5,result); break;
    }
    case PadCmdInfoAct: {
        uint32_t result=0;
        if(open()) { const auto act=readPadWord(req,3), val=readPadWord(req,4);
            if(act==0xffffffffu) result=2;
            else if(act<2 && val>=1 && val<=4) result=act==0?std::array<uint8_t,4>{1,0,0x2c,0}[val-1]:std::array<uint8_t,4>{1,0,0x3c,0}[val-1];
            else result=uint32_t(-1);
        }
        writePadWord(out,5,result); break;
    }
    case PadCmdInfoComb:
        writePadWord(out,5,open()?(readPadWord(req,3)==0xffffffffu?0u:uint32_t(-1)):0u); break;
    case PadCmdSetActDir: case PadCmdSetActAlign:
        if(open()) { auto& dst=command==PadCmdSetActDir?bridge.pads[port][slotNo].actDir:bridge.pads[port][slotNo].actAlign; std::copy_n(request.begin()+12,6,dst.begin()); }
        writePadWord(out,5,open()?1:0); break;
    case PadCmdGetBtnMask: writePadWord(out,3,open()?0xffffu:0u); break;
    case PadCmdSetBtnInfo: writePadWord(out,4,open()?1:0); break;
    case PadCmdSetVref: writePadWord(out,7,open()?1:0); break;
    case PadCmdGetPortMax: writePadWord(out,3,2); break;
    case PadCmdGetSlotMax: writePadWord(out,3,1); break;
    case PadCmd14: writePadWord(out,2,1); break;
    default:
        if(bridge.padLogs<96) std::cerr << "[native-pad] unsupported cmd=0x" << std::hex << command << std::dec << '\n';
        return false;
    }
    return true;
}
bool takeFirmwareDmaCompletion() { std::lock_guard lock(nativeSifBridgeMutex()); return bridge.core.takeSif1Completion(); }
bool takeFirmwareSif0Completion() { std::lock_guard lock(nativeSifBridgeMutex()); return bridge.core.takeSif0Completion(); }
std::optional<uint32_t> firmwareDmaRead(uint32_t address) {
    std::lock_guard lock(nativeSifBridgeMutex()); if(!bridge.core.contains(address)) return std::nullopt;
    uint32_t value{}; if(!bridge.core.read(address,value)) throw StrictDeviceError("Rejected native SIF MMIO read"); return value;
}
bool firmwareDmaWrite(uint32_t address,uint32_t value) {
    std::lock_guard lock(nativeSifBridgeMutex()); if(!bridge.core.contains(address)) return false;
    ensureNativeMcservRoutes(bridge.runtime);
    uint32_t chcr{};
    const bool chainStart = address==0x1000c400u && (value&0x100u);
    const bool resume = (address==0x1000f520u || address==0x1000f590u) &&
        !(value&0x10000u) && bridge.core.read(0x1000c400u,chcr) && (chcr&0x100u);
    if ((chainStart || resume) && bridge.runtime &&
        !(bridge.runtime->memory().read32(0x1000e000u)&1u))
        throw StrictDeviceError("Native SIF1 DMA requires guest DMAE enable (D_CTRL bit 0)");
    try { if(!bridge.core.write(address,value,bridge.sink)) throw StrictDeviceError(bridge.core.lastError().empty()?"Rejected native SIF MMIO write":bridge.core.lastError()); }
    catch(const StrictDeviceError&) { throw; } catch(const std::exception& e) { throw StrictDeviceError(e.what()); }
    if (address == 0x1000f590u)
        drakengard::trace::emitCounted(drakengard::trace::Kind::EeDmaControl, address, value, 0, 0);
    return true;
}
std::optional<uint32_t> cooperativeSifRead(uint32_t address) { return firmwareDmaRead(address); }
bool cooperativeSifWrite(uint32_t address,uint32_t value) { return firmwareDmaWrite(address,value); }
std::optional<uint32_t> cooperativeSifGetReg(uint32_t number) { std::lock_guard lock(nativeSifBridgeMutex()); uint32_t value{}; return bridge.core.getReg(number,value)?std::optional<uint32_t>(value):std::nullopt; }
std::optional<uint32_t> cooperativeSifSetReg(uint32_t number,uint32_t value) { std::lock_guard lock(nativeSifBridgeMutex()); uint32_t previous{}; return bridge.core.setReg(number,value,previous)?std::optional<uint32_t>(previous):std::nullopt; }
std::optional<uint32_t> eeIntcRead(uint32_t address) { if(address!=EeIntcStatus::Address) return std::nullopt; std::lock_guard lock(nativeSifBridgeMutex()); return bridge.readIntcStatus(); }
bool eeIntcWrite(uint32_t address,uint32_t value) { if(address!=EeIntcStatus::Address) return false; std::lock_guard lock(nativeSifBridgeMutex()); bridge.acknowledgeIntcStatus(value); return true; }
void latchEeIntcCause(uint32_t cause) { std::lock_guard lock(nativeSifBridgeMutex()); bridge.latchIntcCause(cause); }
std::optional<uint32_t> eeIpuRead(uint32_t address) { if(!EeIpu::ownsRegisters(address)&&!EeIpuDma::owns(address)) return std::nullopt; std::lock_guard lock(nativeSifBridgeMutex()); try{return bridge.readIpu(address);}catch(const std::exception& e){throw StrictDeviceError(e.what());} }
std::optional<uint64_t> eeIpuRead64(uint32_t address) { if(!EeIpu::ownsRegisters(address)) return std::nullopt; std::lock_guard lock(nativeSifBridgeMutex()); try{return bridge.readIpu64(address);}catch(const std::exception& e){throw StrictDeviceError(e.what());} }
bool eeIpuWrite(uint32_t address,uint32_t value) { if(!EeIpu::ownsRegisters(address)&&!EeIpuDma::owns(address)) return false; std::lock_guard lock(nativeSifBridgeMutex()); try{bridge.writeIpu(address,value);return true;}catch(const std::exception& e){throw StrictDeviceError(e.what());} }
bool eeIpuWrite64(uint32_t address,uint64_t value) { if(!EeIpu::ownsRegisters(address)) return false; if(address!=EeIpu::Command) throw StrictDeviceError("Unsupported IPU 64-bit register write"); return eeIpuWrite(address,static_cast<uint32_t>(value)); }
void writeEeIpuInput(std::span<const uint8_t,16> bytes) { std::lock_guard lock(nativeSifBridgeMutex()); try{bridge.writeIpuInput(bytes);}catch(const std::exception& e){throw StrictDeviceError(e.what());} }
void readEeIpuOutput(std::span<uint8_t,16> bytes) { std::lock_guard lock(nativeSifBridgeMutex()); try{bridge.readIpuOutput(bytes);}catch(const std::exception& e){throw StrictDeviceError(e.what());} }
bool takeEeIpuInterrupt() { std::lock_guard lock(nativeSifBridgeMutex()); try{return bridge.takeIpuInterrupt();}catch(const std::exception& e){throw StrictDeviceError(e.what());} }
uint32_t takeEeIpuDmaCompletions() { std::lock_guard lock(nativeSifBridgeMutex()); try{return bridge.takeIpuDmaCompletions();}catch(const std::exception& e){throw StrictDeviceError(e.what());} }
}
