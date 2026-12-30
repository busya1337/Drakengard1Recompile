#include "sif_transport.h"
#include "mcserv_bounds.h"
#include "sif_channel.h"
#include "fileio_rpc.h"
#include "cdvd_rpc.h"
#include "iop_bridge.h"
#include "runtime/ps2_memory.h"
#include "ps2_iop_transport.h"
#include "loadfile_rpc.h"
#include "iso_media.h"
#include "pad_rpc.h"
#include "ezsound_rpc.h"
#include "Kernel/Syscalls/Common.h"
#include "Kernel/Stubs/MemoryCard.h"
#include <array>
#include <cstring>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <unordered_map>
#include <vector>
#include <cstdio>
#include <limits>
#include <algorithm>
#include <unordered_set>
#include <cstdlib>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

namespace drakengard { void syncActiveNativeSaveFiles(); }

// Frequent SIF/mcserv diagnostics stay silent unless DRAKENGARD_VERBOSE_LOG is set.
static const bool sifTransportVerboseLog = std::getenv("DRAKENGARD_VERBOSE_LOG") != nullptr;

namespace drakengard {
namespace {
struct Copy { uint32_t source{}, size{}; std::vector<uint8_t> bytes; };
enum class Provider { Iop, FileIo, Cdvd, LoadFile, Pad, FileIo2, EzSound };
constexpr uint32_t EzSoundSid = 0x04649765u;
struct Binding { uint32_t sid{}; Provider provider{}; SifServer server; };
enum class EzSoundMemorySpace : uint32_t { Ee, Iop };
struct EzSoundMemoryProbe {
    EzSoundMemorySpace space{};
    uint32_t address{};
    std::vector<uint8_t> bytes;
};

class EzSoundRpcDump {
public:
    EzSoundRpcDump() noexcept {
        try {
            const char* setting = std::getenv("DRAKENGARD_EZSOUND_DUMP");
            if (!setting || std::strcmp(setting, "1") != 0) return;
            std::error_code error;
            const auto directory = std::filesystem::temp_directory_path(error);
            if (error) return;
            const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
#if defined(_WIN32)
            const auto pid = _getpid();
#else
            const auto pid = getpid();
#endif
            const auto stem = "Drakengard-EzSound-" + std::to_string(pid) + "-" +
                              std::to_string(stamp);
            path_ = directory / (stem + ".log");
            file_.open(path_, std::ios::out | std::ios::trunc);
            if (!file_) return;
            enabled_ = true;
            file_ << "Bounded private EzSound RPC capture; max_records=128 max_words="
                  << EzSoundDiagnosticWordLimit << '\n';
            std::cerr << "[ezsound-dump] private capture=" << path_.string() << '\n';
            rawPath_ = directory / (stem + "-raw.bin");
            rawFile_.open(rawPath_, std::ios::out | std::ios::binary | std::ios::trunc);
            if (rawFile_) {
                rawFile_.write("EZSRAW2\n", 8);
                rawEnabled_ = static_cast<bool>(rawFile_);
                if (rawEnabled_)
                    std::cerr << "[ezsound-dump] private raw capture=" << rawPath_.string()
                              << " records<=8 base_record_bytes=0x221c\n";
            }
        } catch (...) {
            enabled_ = false;
        }
    }

    bool enabled() const { return enabled_ && records_ < 128; }
    bool wantsPointerProbes(uint32_t function, std::span<const uint8_t> request) const {
        if (!rawEnabled_ || function != 0 || rawRecords_ >= 8 || pointerRecords_ >= 4)
            return false;
        const uint32_t sequence = ezSoundRpcWord(request, 1);
        return ezSoundLooksLikeRamAddress(ezSoundRpcWord(request, 2)) &&
               ezSoundLooksLikeRamAddress(ezSoundRpcWord(request, 3)) &&
               (!haveLastPointerSequence_ || sequence != lastPointerSequence_);
    }

    void record(uint32_t function, uint32_t client, uint32_t eeSource,
                uint32_t receiveAddress, uint32_t sendSize, uint32_t receiveSize,
                std::span<const uint8_t> request, std::span<const uint8_t> response,
                std::span<const EzSoundMemoryProbe> probes,
                uint64_t elapsedUs) noexcept {
        if (!enabled()) return;
        try {
            file_ << "record=" << records_ << " function=0x" << std::hex << function
                  << " client=0x" << client << " ee_payload_source=0x" << eeSource
                  << " ee_response_destination=0x" << receiveAddress
                  << " send=0x" << sendSize << " receive=0x" << receiveSize
                  << std::dec << " elapsed_us=" << elapsedUs << " request_";
            writeEzSoundRpcWordSummary(file_, request, previousRequest_[function]);
            file_ << " response_";
            writeEzSoundRpcWordSummary(file_, response, previousResponse_[function]);
            file_ << '\n';
            const uint32_t function0Call = function == 0 ? function0Calls_++ : 0;
            if (function == 0 && function0Summaries_ < 128) {
                file_ << "  full_request ";
                writeEzSoundRpcBufferSummary(file_, request, previousRequest_[0]);
                file_ << "\n  full_response ";
                writeEzSoundRpcBufferSummary(file_, response, previousResponse_[0]);
                file_ << '\n';
                ++function0Summaries_;
            }
            if (!probes.empty()) {
                file_ << "  pointer_probes";
                for (const auto& probe : probes) {
                    file_ << ' ' << (probe.space == EzSoundMemorySpace::Ee ? "EE" : "IOP")
                          << "@0x" << std::hex << probe.address << std::dec << ':';
                    writeEzSoundRpcBufferSummary(file_, probe.bytes, {});
                }
                file_ << '\n';
            }
            writeRawRecord(function, records_, function0Call, request, response, probes);
            previousRequest_[function].assign(request.begin(), request.end());
            previousResponse_[function].assign(response.begin(), response.end());
            ++records_;
            file_.flush();
            if (!file_) enabled_ = false;
        } catch (...) {
            enabled_ = false;
        }
    }

private:
    void writeRawRecord(uint32_t function, uint32_t recordIndex, uint32_t function0Call,
                        std::span<const uint8_t> request,
                        std::span<const uint8_t> response,
                        std::span<const EzSoundMemoryProbe> probes) noexcept {
        if (!rawEnabled_ || function != 0 || rawRecords_ >= 8 ||
            request.size() != 0x2000 || response.size() != 0x200) return;
        const uint32_t sequence = ezSoundRpcWord(request, 1);
        const bool pointerCommand =
            ezSoundLooksLikeRamAddress(ezSoundRpcWord(request, 2)) &&
            ezSoundLooksLikeRamAddress(ezSoundRpcWord(request, 3));
        const bool initial = function0Call < 2;
        const bool active = pointerCommand && pointerRecords_ < 4 &&
            (!haveLastPointerSequence_ || sequence != lastPointerSequence_);
        const bool late = function0Call >= 125;
        if (!initial && !active && !late) return;
        try {
            const auto word = [this](uint32_t value) {
                const uint8_t bytes[]{uint8_t(value), uint8_t(value >> 8),
                                      uint8_t(value >> 16), uint8_t(value >> 24)};
                rawFile_.write(reinterpret_cast<const char*>(bytes), sizeof(bytes));
            };
            word(recordIndex);
            word(function0Call);
            word(rawRecords_);
            word(function);
            word(static_cast<uint32_t>(request.size()));
            word(static_cast<uint32_t>(response.size()));
            word(static_cast<uint32_t>(probes.size()));
            rawFile_.write(reinterpret_cast<const char*>(request.data()),
                            static_cast<std::streamsize>(request.size()));
            rawFile_.write(reinterpret_cast<const char*>(response.data()),
                            static_cast<std::streamsize>(response.size()));
            for (const auto& probe : probes) {
                word(static_cast<uint32_t>(probe.space));
                word(probe.address);
                word(static_cast<uint32_t>(probe.bytes.size()));
                rawFile_.write(reinterpret_cast<const char*>(probe.bytes.data()),
                               static_cast<std::streamsize>(probe.bytes.size()));
            }
            rawFile_.flush();
            if (!rawFile_) {
                rawEnabled_ = false;
                return;
            }
            ++rawRecords_;
            if (active) {
                ++pointerRecords_;
                lastPointerSequence_ = sequence;
                haveLastPointerSequence_ = true;
            }
        } catch (...) {
            rawEnabled_ = false;
        }
    }

    bool enabled_{};
    unsigned records_{};
    unsigned function0Summaries_{};
    unsigned rawRecords_{};
    bool rawEnabled_{};
    std::filesystem::path path_;
    std::filesystem::path rawPath_;
    std::ofstream file_;
    std::ofstream rawFile_;
    unsigned function0Calls_{};
    unsigned pointerRecords_{};
    uint32_t lastPointerSequence_{};
    bool haveLastPointerSequence_{};
    std::array<std::vector<uint8_t>, 2> previousRequest_;
    std::array<std::vector<uint8_t>, 2> previousResponse_;
};

class RuntimeBackend final : public SifBackend, public FileIoHost, public CdvdHost {
public:
    explicit RuntimeBackend(PS2Runtime* value) : runtime(value) {}
    PS2Runtime* runtime;
    uint8_t* ram{};
    SifChannel channel;
    bool interrupt{};
    unsigned replyLogs{}, fileIoOpenLogs{}, fileIoReadLogs{}, fileIoIsoLogs{};
    unsigned fileIoRpcLogs{}, fileIoCallbackLogs{}, cdvdRpcLogs{};
    unsigned padRpcLogs{}, fileIo2RpcLogs{}, sifCallLogs{}, ezLogs{};
    EzSoundRpcDump ezSoundDump;
    std::unordered_map<uint32_t,unsigned> bindAttempts;
    std::unordered_map<uint32_t, Copy> copies;
    std::unordered_map<uint32_t, Binding> bindings;
    std::unique_ptr<IsoMedia> media;
    std::unique_ptr<CdvdRpc> drive;
    struct IsoOpenFile { IsoFile file; uint32_t position{}; };
    std::unordered_map<int32_t, IsoOpenFile> isoFiles;
    int32_t nextIsoFd{0x40000000};
    std::unique_ptr<IsoMedia> fileMedia;
    std::unordered_map<uint32_t, std::string> loadedModules;
    std::unordered_set<uint32_t> stoppedModules;
    uint32_t nextModuleId{1};
    unsigned loadFileLogs{};
    unsigned moduleLogs{};
    unsigned setAddrLogs{}, getAddrLogs{}, moduleOpLogs{};
    unsigned fileIo2Logs{};
    std::unordered_map<uint32_t,uint32_t> sysmemBlocks;

    uint32_t loadNativeModule(std::string_view rawName, std::string_view source) {
        std::string name = lowerAscii(std::string(rawName));
        if (name.empty()) throw std::runtime_error("Empty loadfile module name");
        uint32_t id=nextModuleId++;
        if (!id) id=nextModuleId++;
        loadedModules[id]=name;
        if (moduleLogs++<32) std::cerr << "[native-loadfile] module=" << name << " id=" << id << " source=" << source << '\n';
        if (name=="mcserv" || name=="xmcserv") {
            ensureNativeMcservRoutes(runtime);
            if (moduleLogs<32) std::cerr << "[native-loadfile] mcserv route ensured id=" << id << '\n';
        } else if (name=="sdrdrv" || name=="sdr_driver" || name=="libsd") {
            try {
                const auto loaded=runtime->loadIopModule("rom0:LIBSD.IRX",nullptr,0);
                if (moduleLogs<32) std::cerr << "[native-loadfile] sdr/libsd native moduleId=" << loaded.moduleId << " handled=" << loaded.handled << " id=" << id << '\n';
            } catch (const std::exception& e) { if (moduleLogs<32) std::cerr << "[native-loadfile] sdr/libsd failed: " << e.what() << '\n'; }
        } else if (name=="padman" || name=="xpadman") {
            if (moduleLogs<32) std::cerr << "[native-loadfile] module=padman id=" << id << " native pad RPC\n";
        } else if (name=="ezsound") {
            if (moduleLogs<32) std::cerr << "[native-loadfile] module=ezsound id=" << id << " native EzSound RPC (ADPCM upload audio HLE)\n";
        } else if (moduleLogs<32) std::cerr << "[native-loadfile] module=" << name << " id=" << id << " native-service=pending\n";
        return id;
    }
    bool hasLoadedModule(std::string_view name) const {
        for (const auto& item:loadedModules) if(item.second==name && !stoppedModules.contains(item.first)) return true;
        return false;
    }
    int32_t readFileBytes(int32_t descriptor,void* dst,uint32_t bytes) {
        auto iso=isoFiles.find(descriptor);
        if(iso!=isoFiles.end()) {
            const uint64_t remaining=iso->second.file.size>iso->second.position?iso->second.file.size-iso->second.position:0;
            const uint32_t count=static_cast<uint32_t>(std::min<uint64_t>(bytes,remaining));
            if(count && (!fileMedia || !fileMedia->readFile(iso->second.file,iso->second.position,
                std::span<uint8_t>(static_cast<uint8_t*>(dst),count)))) return -1;
            iso->second.position+=count;
            return static_cast<int32_t>(count);
        }
        const int64_t result=runtime->vfs().read(descriptor,static_cast<uint8_t*>(dst),bytes);
        if(result<0 || result>int64_t(bytes)) return -1;
        return static_cast<int32_t>(result);
    }

    bool handleFileIo2(uint32_t function,const std::vector<uint8_t>& request,std::vector<uint8_t>& response) {
        if(fileIo2Logs++<64) std::cerr << "[fileio2] function=0x" << std::hex << function << std::dec << '\n';
        auto require=[&](size_t size) { if(request.size()<size) throw std::runtime_error("Short FileIO2 request"); };
        auto word=[&](size_t index) { require(index*4+4); return readLe32(request.data()+index*4); };
        auto result=[&](uint32_t value) { writeLe32(response.data(),value); };
        auto allocate=[&](uint32_t size) {
            if(!size || size>IopRamSize) return uint32_t{0};
            const uint32_t addr=runtime->allocateIopMemory(size,64);
            if(addr) sysmemBlocks[addr]=size;
            return addr;
        };
        switch(function) {
        case 1: {
            const uint32_t size=word(0), addr=allocate(size); result(addr);
            if(fileIo2Logs<64) std::cerr << "[fileio2] alloc size=0x" << std::hex << size << " addr=0x" << addr << std::dec << '\n';
            return true;
        }
        case 2: {
            const uint32_t addr=word(0); auto it=sysmemBlocks.find(addr);
            const bool ok=it!=sysmemBlocks.end() && runtime->freeIopMemory(addr);
            if(it!=sysmemBlocks.end()) sysmemBlocks.erase(it);
            result(ok?0u:uint32_t(-1));
            if(fileIo2Logs<64) std::cerr << "[fileio2] free addr=0x" << std::hex << addr << " ok=" << ok << std::dec << '\n';
            return true;
        }
        case 3: {
            require(5);
            const uint32_t dst=readLe32(request.data());
            const size_t pathEnd=std::min<size_t>(request.size(),260);
            auto begin=request.begin()+4;
            auto end=std::find(begin,request.begin()+pathEnd,uint8_t{0});
            if(end==request.begin()+pathEnd || end==begin) throw std::runtime_error("Invalid FileIO2 path");
            for(auto it=begin;it!=end;++it) if(*it<0x20 || *it>0x7e) throw std::runtime_error("Invalid FileIO2 path");
            const std::string path(begin,end);
            if(dst>=IopRamSize) { result(uint32_t(-1)); return true; }
            const int32_t fd=fileOpen(path,1);
            if(fd<0) {
                result(uint32_t(-1));
                if(fileIo2Logs<64) std::cerr << "[fileio2] readfile open failed path=" << path << '\n';
                return true;
            }
            const int32_t size=fileSeek(fd,0,2);
            if(size<0 || uint64_t(size)>IopRamSize-dst || fileSeek(fd,0,0)<0) {
                fileClose(fd); result(uint32_t(-1));
                if(fileIo2Logs<64) std::cerr << "[fileio2] readfile too large/seek failed path=" << path << '\n';
                return true;
            }
            std::vector<uint8_t> data(static_cast<size_t>(size));
            size_t offset=0;
            while(offset<data.size()) {
                const auto chunk=static_cast<uint32_t>(std::min<size_t>(data.size()-offset,0x100000));
                const int32_t got=readFileBytes(fd,data.data()+offset,chunk);
                if(got<=0) break;
                offset+=static_cast<size_t>(got);
            }
            fileClose(fd);
            if(offset!=data.size()) {
                result(uint32_t(-2));
                if(fileIo2Logs<64) std::cerr << "[fileio2] readfile short path=" << path << " got=" << offset << " want=" << data.size() << '\n';
            } else {
                if(!data.empty() && !runtime->writeIopMemory(dst,data.data(),data.size()))
                    throw std::runtime_error("Cannot write FileIO2 file data to IOP RAM");
                result(0);
                if(fileIo2Logs<64) std::cerr << "[fileio2] readfile path=" << path << " dst=0x" << std::hex << dst << " size=0x" << size << std::dec << '\n';
            }
            return true;
        }
        case 4: {
            const uint32_t size=word(0), mode=word(1), addr=word(2);
            if(addr || (mode!=0 && mode!=1)) {
                if(fileIo2Logs<64) std::cerr << "[fileio2] unsupported alloc mode=" << mode << " addr=0x" << std::hex << addr << std::dec << '\n';
                result(0); return true;
            }
            const uint32_t allocated=allocate(size); result(allocated);
            if(fileIo2Logs<64) std::cerr << "[fileio2] alloc_ex size=0x" << std::hex << size << " addr=0x" << allocated << std::dec << '\n';
            return true;
        }
        case 5: result(0x1e0000u); return true;
        case 6: case 7: {
            uint64_t used=0; for(const auto& item:sysmemBlocks) used+=item.second;
            for(const auto& item:bindings) used+=80u+item.second.server.capacity;
            constexpr uint64_t total=0x1e0000u;
            // Alignment and fragmentation are not counted; unrelated IOP allocations are not counted.
            result(used<total?static_cast<uint32_t>(total-used):0u); return true;
        }
        case 8: case 9: {
            const uint32_t addr=word(0); uint32_t value=0;
            for(const auto& item:sysmemBlocks) if(addr>=item.first && uint64_t(addr)<uint64_t(item.first)+item.second) {
                value=function==8?item.first:item.second; break;
            }
            result(value); return true;
        }
        default:
            if(fileIo2Logs<64) std::cerr << "[fileio2] unsupported function=0x" << std::hex << function << std::dec << '\n';
            return false;
        }
    }

    bool handleLoadFileCall(uint32_t function, const std::vector<uint8_t>& request, uint32_t receive, uint32_t receiveSize) {
        if (loadFileLogs++<64) std::cerr << "[loadfile-rpc] function=0x" << std::hex << function << " send=0x" << request.size() << " receive=0x" << receiveSize << std::dec << '\n';
        if (receiveSize<4) throw std::runtime_error("Unsupported loadfile RPC receive size");
        std::vector<uint8_t> response(receiveSize,0);
        auto put=[&](unsigned index,uint32_t value) { if (receiveSize<(index+1)*4) throw std::runtime_error("Short loadfile RPC reply"); writeLe32(response.data()+index*4,value); };
        auto readName=[&](size_t start) {
            if (request.size()<start+252) throw std::runtime_error("Short loadfile module path");
            size_t end=start; while (end<start+252 && request[end]) ++end;
            if (end==start+252 || end==start) throw std::runtime_error("Invalid loadfile module path");
            for (size_t i=start;i<end;i++) if (request[i]<0x20 || request[i]>0x7e) throw std::runtime_error("Invalid loadfile module path");
            return std::string(reinterpret_cast<const char*>(request.data()+start),end-start);
        };
        switch(function) {
        case LoadFileGetVersion:
            put(0,LoadFileVersionWord);
            if (moduleOpLogs++==0) std::cerr << "[native-loadfile] version=2800\n";
            break;
        case LoadFileModLoad: {
            if (request.size()<512 || receiveSize<8) throw std::runtime_error("Short loadfile module-load request");
            const std::string path=readName(8);
            std::string leaf=path.substr(path.find_last_of("\\/")==std::string::npos?0:path.find_last_of("\\/")+1);
            leaf=lowerAscii(leaf);
            if (const auto colon=leaf.rfind(':'); colon!=std::string::npos) leaf.erase(0,colon+1);
            const auto semi=leaf.rfind(';');
            if (semi!=std::string::npos && semi+1<leaf.size() && std::all_of(leaf.begin()+semi+1,leaf.end(),[](unsigned char c){return c>='0'&&c<='9';})) leaf.resize(semi);
            if (leaf.ends_with(".irx")) leaf.resize(leaf.size()-4);
            if (leaf.empty()) throw std::runtime_error("Empty loadfile module leaf");
            const auto id=loadNativeModule(leaf,path); put(0,id); put(1,0);
            if (moduleOpLogs++<32) std::cerr << "[native-loadfile] load path=" << path << " module=" << leaf << " id=" << id << '\n';
            break;
        }
        case LoadFileModBufLoad: {
            if (request.size()<512 || receiveSize<8) throw std::runtime_error("Short loadfile buffer-load request");
            const uint32_t ptr=readLe32(request.data());
            if (!ptr || ptr>=IopRamSize) { put(0,uint32_t(-1)); put(1,0); break; }
            auto name=readIrxModuleName([&](uint32_t off,std::span<uint8_t> out) {
                return uint64_t(off)+out.size()<=IopRamSize-ptr && (out.empty() || runtime->readIopMemory(ptr+off,out.data(),out.size()));
            });
            if (!name) { if(moduleOpLogs++<32) std::cerr << "[native-loadfile] invalid IRX at iop=0x" << std::hex << ptr << std::dec << '\n'; put(0,uint32_t(-1)); put(1,0); break; }
            const auto id=loadNativeModule(*name,"buffer"); put(0,id); put(1,0);
            if (moduleOpLogs++<32) std::cerr << "[native-loadfile] loadbuf irx=" << *name << " id=" << id << " iop=0x" << std::hex << ptr << std::dec << '\n';
            break;
        }
        case LoadFileSetAddr:
        case LoadFileGetAddr: {
            if (request.size()<(function==LoadFileSetAddr?12u:8u)) throw std::runtime_error("Short loadfile address request");
            const uint32_t addr=readLe32(request.data()), type=readLe32(request.data()+4);
            const uint32_t size=type==0?1:type==1?2:type==2?4:0;
            if (!size) throw std::runtime_error(function==LoadFileSetAddr?"Unsupported loadfile SET_ADDR type":"Unsupported loadfile GET_ADDR type");
            if (addr>=IopRamSize || size>IopRamSize-addr) throw std::runtime_error("loadfile address outside IOP RAM");
            uint32_t value{};
            if (function==LoadFileSetAddr) {
                value=readLe32(request.data()+8); uint8_t bytes[4]; writeLe32(bytes,value);
                if(!runtime->writeIopMemory(addr,bytes,size)) throw std::runtime_error("Cannot write IOP address via loadfile");
                put(0,0); if(setAddrLogs++<16) std::cerr << "[native-loadfile] set_addr addr=0x" << std::hex << addr << " type=" << type << " val=0x" << value << std::dec << '\n';
            } else {
                uint8_t bytes[4]{}; if(!runtime->readIopMemory(addr,bytes,size)) throw std::runtime_error("Cannot read IOP address via loadfile");
                value=size==1?bytes[0]:size==2?uint32_t(bytes[0])|(uint32_t(bytes[1])<<8):readLe32(bytes);
                put(0,value); if(getAddrLogs++<16) std::cerr << "[native-loadfile] get_addr addr=0x" << std::hex << addr << " type=" << type << " val=0x" << value << std::dec << '\n';
            }
            break;
        }
        case LoadFileModStop: {
            if(request.size()<8 || receiveSize<8) throw std::runtime_error("Short loadfile stop request");
            const uint32_t id=readLe32(request.data()); const bool found=loadedModules.contains(id);
            if (found) stoppedModules.insert(id);
            put(0,found?id:0); put(1,0);
            if(moduleOpLogs++<32) std::cerr << "[native-loadfile] stop id=" << id << " found=" << found << '\n';
            break;
        }
        case LoadFileModUnload: {
            if(request.size()<4) throw std::runtime_error("Short loadfile unload request");
            const uint32_t id=readLe32(request.data()); const bool found=loadedModules.erase(id)!=0;
            stoppedModules.erase(id); put(0,found?0u:uint32_t(-1));
            if(moduleOpLogs++<32) std::cerr << "[native-loadfile] unload id=" << id << '\n';
            break;
        }
        case LoadFileSearchByName: {
            const auto name=lowerAscii(readName(8)); uint32_t id=0;
            for(const auto& item:loadedModules) if(item.second==name) { id=item.first; break; }
            put(0,id); if(moduleOpLogs++<32) std::cerr << "[native-loadfile] search name=" << name << " id=" << id << '\n';
            break;
        }
        case LoadFileSearchByAddress:
            if(request.size()<4) throw std::runtime_error("Short loadfile address search request");
            put(0,0); if(moduleOpLogs++<8) std::cerr << "[native-loadfile] search_by_address ptr=0x" << std::hex << readLe32(request.data()) << std::dec << '\n';
            break;
        default:
            std::cerr << "[native-loadfile] unsupported function=0x" << std::hex << function << " send=0x" << request.size() << " receive=0x" << receiveSize << std::dec << '\n';
            return false;
        }
        writeEe(receive,response.data(),response.size());
        return true;
    }

    void rebootIop(std::string_view arguments, uint32_t mode) override {
        std::cerr << "[iop-reboot-native] mode=" << mode << " bytes=" << arguments.size()
                  << " arguments=";
        for (unsigned char byte : arguments) {
            if (byte >= 0x20 && byte <= 0x7e) std::cerr << char(byte);
            else std::cerr << "<" << unsigned(byte) << ">";
        }
        std::cerr << '\n';
        channel.reset(); channel.setCommandAddress(0x1e340u); channel.startReceive();
        for (const auto& item : bindings) {
            try { if (item.second.server.address) runtime->freeIopMemory(item.second.server.address); }
            catch (...) {}
            try { if (item.second.server.buffer) runtime->freeIopMemory(item.second.server.buffer); }
            catch (...) {}
        }
        for (const auto& item : sysmemBlocks) {
            try { runtime->freeIopMemory(item.first); }
            catch (...) {}
        }
        bindings.clear(); copies.clear(); loadedModules.clear(); stoppedModules.clear(); bindAttempts.clear(); nextModuleId=1; isoFiles.clear(); sysmemBlocks.clear(); interrupt = false;
        replyLogs=fileIoOpenLogs=fileIoReadLogs=fileIoIsoLogs=fileIoRpcLogs=fileIoCallbackLogs=0;
        cdvdRpcLogs=padRpcLogs=fileIo2RpcLogs=sifCallLogs=ezLogs=0;
        resetNativeSifForReboot();
    }

    int32_t fileOpen(const std::string& path, uint32_t flags) override {
        const auto& paths = PS2Runtime::getIoPaths();
        const int32_t descriptor = runtime->vfs().open(path, flags,
            {paths.hostRoot, paths.cdRoot, paths.mcRoot}, runtime->romDevice());
        if (descriptor>=0) {
            const unsigned n=fileIoOpenLogs++;
            if(n<32 || (n&255u)==0) std::cerr << "[fileio-open] path=" << path << " fd=" << descriptor << '\n';
            return descriptor;
        }
        if (PS2Runtime::getIoPaths().cdImage.empty()) return descriptor;
        if (!fileMedia) try { fileMedia=std::make_unique<IsoMedia>(PS2Runtime::getIoPaths().cdImage); }
            catch(const std::exception& e) {
                const unsigned n=fileIoIsoLogs++;
                if(n<32 || (n&255u)==0) std::cerr << "[fileio-iso] cannot open ISO: " << e.what() << '\n';
                return descriptor;
            }
        const auto found=fileMedia->find(path); if(!found) return descriptor;
        if(nextIsoFd<=0) throw std::runtime_error("ISO FileIO descriptor space exhausted");
        const int32_t isofd=nextIsoFd++; isoFiles.emplace(isofd,IsoOpenFile{*found,0});
        const unsigned n=fileIoIsoLogs++;
        if(n<32 || (n&255u)==0) std::cerr << "[fileio-iso] open path=" << path << " fd=0x" << std::hex << isofd << std::dec << " lsn=" << found->lsn << " size=" << found->size << '\n';
        return isofd;
    }
    int32_t fileClose(int32_t descriptor) override { if(isoFiles.erase(descriptor)) return 0; return runtime->vfs().close(descriptor); }
    int32_t fileRead(int32_t descriptor, uint32_t address, uint32_t bytes) override {
        auto iso=isoFiles.find(descriptor);
        if(iso!=isoFiles.end()) {
            if(!validEe(address,bytes)) throw std::runtime_error("Invalid FileIO read target");
            const uint64_t remaining=iso->second.file.size>iso->second.position?iso->second.file.size-iso->second.position:0;
            const uint32_t count=static_cast<uint32_t>(std::min<uint64_t>(bytes,remaining));
            if(count && (!ram || !fileMedia->readFile(iso->second.file,iso->second.position,std::span<uint8_t>(ram+(address&0x1fffffffu),count))))
                throw std::runtime_error("ISO FileIO read failed");
            iso->second.position+=count;
            const unsigned n=fileIoReadLogs++;
            if(n<32 || (n&255u)==0) std::cerr << "[fileio-read] fd=0x" << std::hex << descriptor << " bytes=0x" << bytes << " result=" << std::dec << count << '\n';
            return static_cast<int32_t>(count);
        }
        if (!validEe(address, bytes)) throw std::runtime_error("Invalid FileIO read target");
        const int64_t result = runtime->vfs().read(descriptor, ram + (address & 0x1fffffffu), bytes);
        if (result > int64_t(bytes)) throw std::runtime_error("FileIO read exceeded request");
        const unsigned n=fileIoReadLogs++;
        if(n<32 || (n&255u)==0) std::cerr << "[fileio-read] fd=" << descriptor << " bytes=" << bytes << " result=" << result << '\n';
        return static_cast<int32_t>(result);
    }
    int32_t fileSeek(int32_t descriptor, int32_t offset, uint32_t whence) override {
        if (whence > 2) throw std::runtime_error("Invalid FileIO seek origin");
        auto iso=isoFiles.find(descriptor);
        if(iso!=isoFiles.end()) {
            const int64_t base=whence==0?0:whence==1?iso->second.position:iso->second.file.size;
            const int64_t target=base+int64_t(offset);
            if(target<0 || target>iso->second.file.size || target>std::numeric_limits<int32_t>::max()) return -1;
            iso->second.position=static_cast<uint32_t>(target); return static_cast<int32_t>(target);
        }
        const int origins[] = {SEEK_SET, SEEK_CUR, SEEK_END};
        const int64_t result = runtime->vfs().seek(descriptor, offset, origins[whence]);
        if (result > std::numeric_limits<int32_t>::max())
            throw std::runtime_error("Unsupported FileIO position above signed 32-bit range");
        return static_cast<int32_t>(result);
    }

    bool validEe(uint32_t address, size_t size) override {
        const uint32_t physical = address & 0x1fffffffu;
        const bool direct = address < PS2_RAM_SIZE ||
            (address >= 0x20000000u && address < 0x40000000u) ||
            (address >= 0x80000000u && address < 0xc0000000u);
        return ram && direct && physical < PS2_RAM_SIZE && size <= PS2_RAM_SIZE - physical &&
               size <= uint64_t(UINT32_MAX) + 1 - address;
    }
    bool readEe(uint32_t address, void* data, size_t size) override {
        if (!validEe(address, size)) return false;
        if (size) std::memcpy(data, ram + (address & 0x1fffffffu), size);
        return true;
    }
    std::vector<EzSoundMemoryProbe> probeEzSoundPointers(
        std::span<const uint8_t> request) {
        std::vector<EzSoundMemoryProbe> probes;
        const size_t size = std::min(ezSoundRpcWord(request, 4), 0x10000u);
        if (!size) return probes;
        for (size_t wordIndex : {size_t{2}, size_t{3}}) {
            const uint32_t address = ezSoundRpcWord(request, wordIndex);
            if (!ezSoundLooksLikeRamAddress(address)) continue;
            if (validEe(address, size)) {
                std::vector<uint8_t> bytes(size);
                if (readEe(address, bytes.data(), bytes.size()))
                    probes.push_back({EzSoundMemorySpace::Ee, address, std::move(bytes)});
            }
            if (address < IopRamSize && size <= IopRamSize - address) {
                std::vector<uint8_t> bytes(size);
                if (runtime->readIopMemory(address, bytes.data(), bytes.size()))
                    probes.push_back({EzSoundMemorySpace::Iop, address, std::move(bytes)});
            }
        }
        return probes;
    }
    bool readIop(uint32_t address, void* data, size_t size) override {
        return size == 0 || runtime->readIopMemory(address, data, size);
    }
    void writeEe(uint32_t address, const void* data, size_t size) override {
        if (!validEe(address, size)) throw std::runtime_error("Invalid EE SIF write range");
        if (size) std::memcpy(ram + (address & 0x1fffffffu), data, size);
    }
    void replyEe(uint32_t address, const void* data, size_t size, bool raiseInterrupt) override {
        if (!validEe(address, size)) throw std::runtime_error("Invalid EE SIF write range");
        deliverNativeSif0Reply(address & 0x1fffffffu,
                               static_cast<const uint8_t*>(data),size,raiseInterrupt);
        if (replyLogs++ < 64)
            std::cerr << "[sif-reply] destination=0x" << std::hex << address
                      << " bytes=0x" << size << " irq=" << raiseInterrupt << std::dec << '\n';
    }
    SifServer bind(uint32_t sid) override {
        auto previous = bindings.find(sid);
        if (previous != bindings.end()) return previous->second.server;
        if (sid==0x80000400u || sid==0x80000480u) ensureNativeMcservRoutes(runtime);
        const bool nativeRoute = PS2IopTransport::canBindRpc(runtime, sid);
        const bool padReady=(sid==PadMainSid || sid==PadExtSid) &&
            (hasLoadedModule("padman") || hasLoadedModule("xpadman"));
        const bool ezSoundReady=sid==EzSoundSid && hasLoadedModule("ezsound");
        Provider provider = nativeRoute ? Provider::Iop : sid == 0x80000001u ? Provider::FileIo :
            sid==0x80000003u ? Provider::FileIo2 : sid==LoadFileSid ? Provider::LoadFile :
            padReady ? Provider::Pad : ezSoundReady ? Provider::EzSound : Provider::Cdvd;
        bool available = nativeRoute || sid == 0x80000001u || sid == 0x80000003u ||
            sid==LoadFileSid || padReady || ezSoundReady;
        if (!available && CdvdRpc::supports(sid) && !PS2Runtime::getIoPaths().cdImage.empty()) {
            if (!media) {
                media = std::make_unique<IsoMedia>(PS2Runtime::getIoPaths().cdImage);
                drive = std::make_unique<CdvdRpc>(*media);
                std::cerr << "[cdvd-media] actual sectors=" << media->sectors()
                          << " files=" << media->fileCount() << '\n';
            }
            available = true;
        }
        const unsigned attempt=bindAttempts[sid]++;
        if (attempt < 3 || (attempt & 63u) == 63u)
            std::cerr << "[sif-bind] sid=0x" << std::hex << sid
                      << " available=" << available << std::dec << '\n';
        if (!available) return {};
        constexpr uint32_t capacity = 0x4000;
        const uint32_t record = runtime->allocateIopMemory(80, 16);
        if (!record) throw std::runtime_error("Cannot allocate IOP RPC server record");
        const uint32_t buffer = runtime->allocateIopMemory(capacity, 64);
        if (!buffer) {
            runtime->freeIopMemory(record);
            throw std::runtime_error("Cannot allocate IOP RPC receive buffer");
        }
        // Opaque HLE server handle backed by real, separate IOP RAM.
        uint32_t words[20]{};
        words[0] = sid; words[2] = buffer;
        if (!runtime->writeIopMemory(record, words, sizeof(words)))
            throw std::runtime_error("Cannot initialize IOP RPC server record");
        Binding binding{sid, provider, {record, buffer, capacity}};
        bindings.emplace(sid, binding);
        return binding.server;
    }
    bool call(const SifServer& server, uint32_t client, uint32_t function,
              uint32_t sendSize, uint32_t receive, uint32_t receiveSize) override {
        const Binding* binding = nullptr;
        for (const auto& item : bindings)
            if (item.second.server.address == server.address) binding = &item.second;
        if (!binding) throw std::runtime_error("Unknown native RPC binding");
        uint32_t source = 0;
        std::vector<uint8_t> snapshot(sendSize);
        if (sendSize) {
            auto copy = copies.find(server.buffer & 0x1fffffffu);
            if (copy == copies.end() || copy->second.size < sendSize)
                throw std::runtime_error("RPC payload lacks a verified EE-to-IOP transfer");
            source = copy->second.source;
            if (!readIop(server.buffer, snapshot.data(), sendSize) ||
                std::memcmp(snapshot.data(), copy->second.bytes.data(), sendSize) != 0)
                throw std::runtime_error("RPC copied payload differs from its recorded SIF transfer");
            copies.erase(copy);
        }
        if (binding->provider == Provider::FileIo) {
            const unsigned n=fileIoRpcLogs++;
            if (n < 64 || (n & 1023u) == 0)
                std::cerr << "[fileio-rpc] function=0x" << std::hex << function
                          << " send=0x" << sendSize << " receive=0x" << receiveSize << std::dec << '\n';
            if (receiveSize < 4 || receiveSize > 16)
                throw std::runtime_error("Unsupported FileIO RPC result size");
            const auto result = fileIoRpc(function, snapshot, *this);
            if (!result) throw std::runtime_error("Unsupported native FileIO RPC function");
            std::vector<uint8_t> response(receiveSize, 0);
            for (unsigned byte = 0; byte < 4; ++byte) response[byte] = uint8_t(uint32_t(*result) >> (byte * 8));
            writeEe(receive, response.data(), response.size());
            if (function == 0xff && fileIoCallbackLogs++ < 4)
                std::cerr << "[fileio-rpc] newer callback-buffer extension rejected; no version advertised\n";
            return true;
        }
        if (binding->provider == Provider::Cdvd) {
            if (!drive || receiveSize > 64) throw std::runtime_error("Unsupported CDVD RPC reply shape");
            std::vector<uint8_t> response(receiveSize, 0);
            const auto previousReads = drive->readCount();
            const auto previousSectors = drive->sectorsRead();
            const bool handled = drive->call(binding->sid, function, snapshot, response, *this);
            const unsigned n=cdvdRpcLogs++;
            if (n < 64 || (n & 1023u) == 0)
                std::cerr << "[cdvd-rpc] sid=0x" << std::hex << binding->sid
                          << " function=0x" << function << " send=0x" << sendSize
                          << " receive=0x" << receiveSize << " handled=" << handled << std::dec << '\n';
            if (!handled) return false;
            if (receiveSize) writeEe(receive, response.data(), response.size());
            const uint64_t readCount=drive->readCount();
            if (readCount != previousReads && (readCount <= 64 || (readCount & 255u) == 0))
                std::cerr << "[cdvd-read] actual lsn=" << drive->lastLsn()
                          << " sectors=" << drive->sectorsRead() - previousSectors << '\n';
            return true;
        }
        if (binding->provider == Provider::LoadFile) return handleLoadFileCall(function,snapshot,receive,receiveSize);
        if (binding->provider == Provider::Pad) {
            if (receiveSize!=PadDataNewBytes || snapshot.size()!=PadDataNewBytes)
                throw std::runtime_error("Unsupported padman RPC buffer size");
            std::vector<uint8_t> response(receiveSize,0);
            if(!nativePadRpc(binding->sid,snapshot,response)) return false;
            writeEe(receive,response.data(),response.size());
            if(padRpcLogs++<128) std::cerr << "[pad-rpc] sid=0x" << std::hex << binding->sid
                << " cmd=0x" << readPadWord(snapshot,0) << std::dec << '\n';
            return true;
        }
        if (binding->provider == Provider::FileIo2) {
            if (receiveSize < 4) throw std::runtime_error("Unsupported FileIO2 reply size");
            std::vector<uint8_t> response(receiveSize,0);
            if (!handleFileIo2(function,snapshot,response)) return false;
            writeEe(receive,response.data(),response.size());
            const unsigned n=fileIo2RpcLogs++;
            if (n < 128 || (n & 1023u) == 0) std::cerr << "[fileio2-rpc] function=0x" << std::hex << function
                << " send=0x" << snapshot.size() << " receive=0x" << receiveSize << std::dec << '\n';
            return true;
        }
        if (binding->provider == Provider::EzSound) {
            const unsigned n=ezLogs++;
            if (n < 64 || (n & 4095u) == 0) std::cerr << "[ezsound-rpc] function=0x" << std::hex << function
                << " send=0x" << sendSize << " receive=0x" << receiveSize << std::dec << '\n';
            if (function == 0 && sendSize > 0x10000u)
                throw std::runtime_error("Unsupported EzSound send size");
            if (receiveSize > 0x10000u)
                throw std::runtime_error("Unsupported EzSound receive size");
            std::vector<uint8_t> response(receiveSize,0);
            const bool capture = ezSoundDump.enabled();
            const auto started = capture ? std::chrono::steady_clock::now() :
                                           std::chrono::steady_clock::time_point{};
            if (!handleEzSoundRpc(function,snapshot,response)) {
                std::cerr << "[ezsound-rpc] unsupported function=0x" << std::hex << function << std::dec << '\n';
                return false;
            }
            observeEzSoundRpc(function,snapshot);
            if (receiveSize) {
                writeEe(receive,response.data(),response.size());
            }
            if (capture) {
                const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
                    std::chrono::steady_clock::now() - started).count();
                std::vector<EzSoundMemoryProbe> probes;
                try {
                    if (ezSoundDump.wantsPointerProbes(function, snapshot))
                        probes = probeEzSoundPointers(snapshot);
                } catch (...) {}
                ezSoundDump.record(function, client, source, receive, sendSize, receiveSize,
                                   snapshot, response, probes, static_cast<uint64_t>(elapsed));
            }
            return true;
        }
        if (binding->sid == 0x80000400u || binding->sid == 0x80000480u)
            validateMcservRequest(function, snapshot, source, [this](uint32_t address, size_t size) {
                return validEe(address, size);
            });
        if ((binding->sid == 0x80000400u || binding->sid == 0x80000480u) && !snapshot.empty()) {
            std::vector<uint8_t> current(snapshot.size());
            if (!readEe(source, current.data(), current.size()) ||
                std::memcmp(current.data(), snapshot.data(), snapshot.size()) != 0)
                throw std::runtime_error("MCSERV request changed after SIF transfer");
        }
        if ((binding->sid == 0x80000400u || binding->sid == 0x80000480u) && function == 0x0Du) {
            if (snapshot.size() < 1044 || receiveSize < 4)
                throw std::runtime_error("MCSERV GetDir requires a 1044-byte request and 4-byte reply");
            const auto readLe32 = [&snapshot](size_t offset) {
                return uint32_t(snapshot[offset]) | (uint32_t(snapshot[offset + 1]) << 8) |
                    (uint32_t(snapshot[offset + 2]) << 16) | (uint32_t(snapshot[offset + 3]) << 24);
            };
            const int32_t maxEntries = static_cast<int32_t>(readLe32(12));
            const uint32_t tableAddress = readLe32(16);
            R5900Context ctx{};
            setRegU32(&ctx, 4, readLe32(0));
            setRegU32(&ctx, 5, readLe32(4));
            setRegU32(&ctx, 6, source + 20u);
            setRegU32(&ctx, 7, readLe32(8));
            setRegU32(&ctx, 8, static_cast<uint32_t>(maxEntries));
            setRegU32(&ctx, 9, tableAddress);
            ps2_stubs::sceMcGetDir(runtime->memory().getRDRAM(), &ctx, runtime);
            const int32_t result = ps2_stubs::getMemoryCardDebugSnapshot().lastResult;
            const uint32_t value = static_cast<uint32_t>(result);
            const uint8_t response[4] = {uint8_t(value), uint8_t(value >> 8),
                                         uint8_t(value >> 16), uint8_t(value >> 24)};
            writeEe(receive, response, sizeof(response));
            const unsigned n = sifCallLogs++;
            if (n < 64 || (n & 1023u) == 0)
                std::cerr << "[mcserv-getdir] sid=0x" << std::hex << binding->sid
                          << " function=0x" << function << " result=" << std::dec << result << '\n';
            return true;
        }
        ps2x::iop::RpcRequest request{};
        request.clientAddress = client; request.serverAddress = server.address;
        request.serverBuffer = server.buffer; request.sid = binding->sid;
        request.function = function;
        request.send = {source, sendSize}; request.receive = {receive, receiveSize};
        const auto result = PS2IopTransport::handleRpc(runtime, ram, nullptr, request);
        const unsigned n=sifCallLogs++;
        if ((n < 64 || (n & 1023u) == 0) && sifTransportVerboseLog)
            std::cerr << "[sif-call] sid=0x" << std::hex << binding->sid
                      << " function=0x" << function << " handled=" << result.handled << std::dec << '\n';
        if (!result.handled || result.guestFunction != 0) return false;
        if ((binding->sid == 0x80000400u || binding->sid == 0x80000480u) &&
            (function == 0x06u || function == 0x74u ||
             function == 0x03u || function == 0x72u ||
             function == 0x0Au || function == 0x7Au ||
             function == 0x0Fu || function == 0x79u ||
             function == 0x10u || function == 0x77u ||
             function == 0x11u || function == 0x80u))
            syncActiveNativeSaveFiles();
        if (receiveSize && result.resultAddress != receive) {
            if (!result.resultAddress || !validEe(result.resultAddress, receiveSize))
                throw std::runtime_error("RPC service did not provide a valid result range");
            std::memmove(ram + (receive & 0x1fffffffu), ram + (result.resultAddress & 0x1fffffffu), receiveSize);
        }
        return true;
    }
};

std::unordered_map<PS2Runtime*, std::shared_ptr<RuntimeBackend>> channels;
}

void processSifTransfer(PS2Runtime* runtime, uint8_t* ram, const ps2x::iop::SifTransfer& transfer) {
    if (!runtime) return;
    if (transfer.kind != ps2x::iop::SifTransferKind::SetDma ||
        transfer.phase != ps2x::iop::SifTransferPhase::AfterCopy) return;
    std::lock_guard lock(nativeSifBridgeMutex());
    auto state = channels[runtime];
    if (!state) {
        state = std::make_shared<RuntimeBackend>(runtime);
        channels[runtime] = state;
    }
    state->ram = ram;
    for (const auto& binding : state->bindings)
        if ((binding.second.server.buffer & 0x1fffffffu) == (transfer.destinationAddress & 0x1fffffffu) &&
            transfer.size <= binding.second.server.capacity) {
            Copy copy{transfer.sourceAddress, transfer.size, std::vector<uint8_t>(transfer.size)};
            if (transfer.size &&
                !runtime->readIopMemory(transfer.destinationAddress, copy.bytes.data(), transfer.size))
                throw std::runtime_error("Cannot snapshot SIF RPC payload from IOP RAM");
            state->copies[transfer.destinationAddress & 0x1fffffffu] = std::move(copy);
        }
    state->channel.receive(transfer.destinationAddress, transfer.size, *state);
}

bool takeSifReplyInterrupt(PS2Runtime* runtime) {
    std::lock_guard lock(nativeSifBridgeMutex());
    auto state = channels.find(runtime);
    if (state == channels.end()) return false;
    const bool pending = state->second->interrupt;
    state->second->interrupt = false;
    return pending;
}

void resetSifChannel(PS2Runtime* runtime) {
    std::lock_guard lock(nativeSifBridgeMutex());
    channels.erase(runtime);
}

void stopSifReceive(PS2Runtime* runtime) {
    if (!runtime) throw std::runtime_error("SIF0 stop without runtime");
    std::lock_guard lock(nativeSifBridgeMutex());
    nativeBridgeSetSif0Receive(false);
    std::cerr << "[sif0-stop] native receive disabled\n";
}

void startSifReceive(PS2Runtime* runtime) {
    if (!runtime) throw std::runtime_error("SIF0 start without runtime");
    std::lock_guard lock(nativeSifBridgeMutex());
    auto& state = channels[runtime];
    if (!state) state = std::make_shared<RuntimeBackend>(runtime);
    state->ram = runtime->memory().getRDRAM();
    state->channel.startReceive();
    nativeBridgeSetSif0Receive(true);
}

void nativeSifChannelSetReceiveEnabled(PS2Runtime* runtime, bool enabled) {
    if (!runtime) return;
    std::lock_guard lock(nativeSifBridgeMutex());
    const auto state=channels.find(runtime);
    if (state!=channels.end()) state->second->channel.setReceiveEnabled(enabled);
}

void ensureNativeMcservRoutes(PS2Runtime* runtime) {
    if (!runtime) return;
    std::lock_guard lock(nativeSifBridgeMutex());
    if (PS2IopTransport::canBindRpc(runtime,0x80000400u) &&
        PS2IopTransport::canBindRpc(runtime,0x80000480u)) return;
    static unsigned failures{}, successes{};
    try {
        const auto loaded=runtime->loadIopModule("rom0:MCSERV.IRX",nullptr,0);
        const bool mc=PS2IopTransport::canBindRpc(runtime,0x80000400u);
        const bool xmc=PS2IopTransport::canBindRpc(runtime,0x80000480u);
        if ((mc || xmc) && successes++<8 && sifTransportVerboseLog)
            std::cerr << "[native-hle] mcserv ensured moduleId=" << loaded.moduleId
                      << " canBind=" << mc << ',' << xmc << '\n';
        else if (!mc && !xmc && failures++<8 && sifTransportVerboseLog)
            std::cerr << "[native-hle] mcserv load did not register routes moduleId="
                      << loaded.moduleId << " handled=" << loaded.handled << '\n';
    } catch (const std::exception& e) {
        if (failures++<8 && sifTransportVerboseLog) std::cerr << "[native-hle] mcserv registration failed: " << e.what() << '\n';
    }
}
}
