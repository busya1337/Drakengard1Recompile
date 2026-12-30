#pragma once
#include "gs_frontend_profile.h"
#include "gs_cpu_phases.h"
#include "perf_state.h"
#include "gs_gpu_context.h"
#include "gs_gpu_shader.h"
#include "gs_cpu_fastpath.h"
#include "gs_gpu_shadow.h"
#include "gs_dispatch_check_policy.h"
#include "gs_gpu_capture.h"
#include "gs_geometry_capture.h"
#include "gs_scene_diagnostic.h"
#include <stdexcept>
#include <string>
#include <chrono>
#include <bitset>
#include <cstring>
#include <iostream>
#include <sstream>
#include <cstdlib>
#include <algorithm>
#include <vector>
#include <array>

namespace drakengard {
namespace gpu_detail {
using U=uint32_t;
using Command=std::array<U,320>;
inline std::vector<Command> cmds=[] {
    std::vector<Command> commands;
    commands.reserve(2048);
    return commands;
}();
inline constexpr U kProgressiveSnapshotMarker=0xffffffffu;
inline bool isProgressiveSnapshot(const Command& command) { return command[27]==kProgressiveSnapshotMarker; }
inline bool sceneStatsEnabled() {
    static const bool enabled=[] {
        const char* value=std::getenv("DRAKENGARD_GS_SCENE_STATS");
        return value&&value[0]=='1';
    }();
    return enabled;
}
inline gs_scene::Diagnostic sceneStats;
inline uint8_t* vram{};
inline uint64_t gpuLastFlushNs{};
inline uint64_t gpuClockNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
template<class Signature> auto load(const char* name) {
    auto p=gpuProc(name);
    if(!p) throw std::runtime_error(std::string("OpenGL 4.3 function missing: ")+name);
    return reinterpret_cast<Signature*>(p);
}
 // Conservative page footprints used only for CPU/GPU ownership tracking.
 struct Footprint {
    std::bitset<512> bits;
    void rectangle(U base,U bw,U p,U x0,U y0,U x1,U y1,std::bitset<512>* also=nullptr) {
        if(x1<x0||y1<y0)return;
        U w=64,h=32;
        switch(p) {
        case 0: case 1: case 27: case 36: case 44: case 48: case 49: break;
        case 2: case 10: case 50: case 58: h=64;break;
        case 19: w=128;h=64;break;
        case 20: w=128;h=128;break;
        default: bits.set();if(also)also->set();return;
        }
        // The base is in 256-byte blocks. A non-page-aligned base can
        // carry into the next page. Include that page for every span.
        const uint64_t pitch=uint64_t(bw)*64/w;
        const uint64_t rows=uint64_t(y1/h)-y0/h+1;
        const uint64_t cols=uint64_t(x1/w)-x0/w+1;
        if(rows>512||cols>=512){bits.set();if(also)also->set();return;}
        for(uint64_t row=y0/h;row<=y1/h;row++){
            uint64_t first=(base>>5)+row*pitch+x0/w;
            for(uint64_t col=0;col<cols+((base&31u)?1u:0u);col++){
                const auto page=(first+col)&511u;
                bits.set(page);
                if(also)also->set(page);
            }
        }
    }
    void texture(const Command& c) {
        if(!c[15]||!c[16]){bits.set();return;}
        auto bounds=[](U mode,U n,U lo,U hi,U& first,U& last){
            switch(mode){
            case 0: case 1: first=0;last=n-1;break;
            case 2: first=lo;last=std::max(lo,hi);break;
            default: first=hi;last=lo|hi;break;
            }
        };
        U x0,x1,y0,y1;
        bounds(c[17]&3u,c[15],c[18],c[19],x0,x1);
        bounds((c[17]>>2)&3u,c[16],c[20],c[21],y0,y1);
        rectangle(c[12],c[13],c[14],x0,y0,x1,y1);
    }
    void command(const Command& c,bool dispatchOnly=false,Footprint* writes=nullptr) {
        rectangle(c[2],c[3],c[4],c[0],c[1],c[30],c[31],writes?&writes->bits:nullptr);
        // writePixel reads depth only for ZTST 2/3 and writes it only
        // when ZMSK is zero. Keep depth in the CPU ownership footprint.
        if(!dispatchOnly||!c[11]||((c[8]>>17)&3u)>=2u)
            rectangle(c[6],c[3],c[7],c[0],c[1],c[30],c[31],
                writes&&!c[11]?&writes->bits:nullptr);
        if(c[26]&1u)texture(c);
    }
 };
 inline Footprint pendingFootprint;
 inline Footprint pendingWriteFootprint;
 struct UploadEvent {
     std::size_t commandIndex{};
     std::bitset<512> pages;
     std::vector<uint8_t> snapshot;
 };
 // Diagnostic estimate only. Actual readbacks remain unchanged.
 inline bool ownershipProfileEnabled() {
    static const bool enabled=[] {
        const char* value=std::getenv("DRAKENGARD_GS_OWNERSHIP_PROFILE");
        return value && value[0]=='1';
    }();
    return enabled;
 }
 struct OwnershipProfile {
    std::bitset<512> hypotheticalDirty;
    uint64_t flushes{}, eagerPages{}, cpuAccesses{}, overlappingPages{}, fullPublications{};
    void submitted(const std::bitset<512>& pages) {
        hypotheticalDirty |= pages;
        eagerPages += pages.count();
        ++flushes;
    }
    void cpuAccess(const std::bitset<512>& pages,bool full) {
        auto overlap=hypotheticalDirty & pages;
        ++cpuAccesses;
        overlappingPages+=overlap.count();
        if(full)++fullPublications;
        hypotheticalDirty &= ~pages;
        if(cpuAccesses % 4096 == 0)
            std::cerr<<"[gs-ownership-profile] flushes="<<flushes
                <<" eager_pages="<<eagerPages<<" cpu_accesses="<<cpuAccesses
                <<" overlap_pages="<<overlappingPages<<" full_publications="<<fullPublications<<std::endl;
    }
 };
 inline OwnershipProfile ownershipProfile;
 // Conservative page accesses matching writePixel and texel in the shader.
 // Framebuffer reads are unconditional when writePixel reaches the test.
  struct DispatchAccess {
     Footprint reads, writes;
    explicit DispatchAccess(const Command& c) {
        reads.rectangle(c[2],c[3],c[4],c[0],c[1],c[30],c[31]);
        writes.rectangle(c[2],c[3],c[4],c[0],c[1],c[30],c[31]);
        // put may read or atomically modify the destination word.
        if(!c[11] || ((c[8]>>17)&3u)>=2u)
            reads.rectangle(c[6],c[3],c[7],c[0],c[1],c[30],c[31]);
        if(!c[11]) writes.rectangle(c[6],c[3],c[7],c[0],c[1],c[30],c[31]);
        if(c[26]&1u)reads.texture(c);
     }
  };
  struct DispatchTargetPages {
     std::bitset<512> fbRead,fbWrite,depthRead,depthWrite;
     explicit DispatchTargetPages(const Command& c) {
         Footprint fb;
         fb.rectangle(c[2],c[3],c[4],c[0],c[1],c[30],c[31]);
         fbRead=fb.bits;
         fbWrite=fbRead;
         Footprint depth;
         if(!c[11]||((c[8]>>17)&3u)>=2u)
             depth.rectangle(c[6],c[3],c[7],c[0],c[1],c[30],c[31]);
         depthRead=depth.bits;
         if(!c[11])depthWrite=depth.bits;
     }
  };
  struct DispatchAccessProfile {
    std::bitset<512> reads,writes;
    uint64_t readOnly{},raw{},war{},waw{};
    void before(const Command& c,bool barrier) {
        DispatchAccess current(c);
        bool r=(writes & current.reads.bits).any();
        bool a=(reads & current.writes.bits).any();
        bool w=(writes & current.writes.bits).any();
        if(r)++raw;
        if(a)++war;
        if(w)++waw;
        if(!r&&!a&&!w&&(reads & current.reads.bits).any())++readOnly;
        if(barrier){reads.reset();writes.reset();}
        reads|=current.reads.bits;
        writes|=current.writes.bits;
    }
 };
 inline bool dispatchProfileEnabled() {
    static const bool enabled=[] {
        const char* value=std::getenv("DRAKENGARD_GS_DISPATCH_PROFILE");
        return value && value[0]=='1';
    }();
    return enabled;
 }
 // Commands with disjoint GS pages can execute without a shader-storage
 // barrier between them. Track all accesses since the last barrier.
 struct DispatchHazards {
    std::bitset<512> accessed;
    std::bitset<512> reads,writes;
    bool readWrite;
    explicit DispatchHazards(bool rw=false):readWrite(rw) {}
    static bool textureConflict(const std::bitset<512>& writes,
                                const std::bitset<512>& textureReads,
                                const std::bitset<512>& nextTextureReads,
                                const std::bitset<512>& nextWrites) {
        return (writes & nextTextureReads).any() || (textureReads & nextWrites).any();
    }
    static bool crossFramebufferDepthConflict(const std::bitset<512>& framebufferWrites,
                                               const std::bitset<512>& depthReads,
                                               const std::bitset<512>& nextFramebufferWrites,
                                               const std::bitset<512>& nextDepthReads) {
        return (framebufferWrites & nextDepthReads).any() ||
               (depthReads & nextFramebufferWrites).any();
    }
    // shortcut: same-primitive FB/depth aliases remain unmodeled, upgrade if a focused repro needs intra-primitive ordering.
    bool before(const Command& c) {
        if(readWrite) {
            DispatchAccess current(c);
            bool conflict=(writes & (current.reads.bits|current.writes.bits)).any() ||
                (reads & current.writes.bits).any();
            if(conflict){reads.reset();writes.reset();}
            reads|=current.reads.bits;
            writes|=current.writes.bits;
            return conflict;
        }
        Footprint current;
        current.command(c,true);
        bool conflict=(accessed & current.bits).any();
        if(conflict)accessed.reset();
        accessed|=current.bits;
        return conflict;
    }
 };
 inline bool dispatchRwBarriersEnabled() {
    static const bool enabled=[] {
        const char* value=std::getenv("DRAKENGARD_GS_DISPATCH_RW_BARRIERS");
        return value && value[0]=='1';
    }();
    return enabled;
 }
 struct Device {
    static constexpr U ssbo=0x90d2, size=4194304;
    static constexpr U timeQueryCapacity=256;
    struct PlannedSegment {
        std::size_t i{},end{},uploadFrom{},uploadTo{};
        U minX{},minY{},maxX{},maxY{};
        int segmentType{};
        bool allFast{};
        bool snapshot{};
        U tableBase{},tileInfo{};
    };
    U program{},programFast{},programTri{},programSprite{},programSnapshot{},buffers[5]{},snapshotBuffers[3]{};
    struct SnapshotSlot {
        uint64_t frame{};
        U sourceFbp{},sourceFbw{},width{},height{};
        void* ready{};
        void* released{};
        bool valid{};
    };
    SnapshotSlot snapshotSlots[3]{};
    U snapshotNext{};
    void invalidateProgressiveSnapshots() noexcept {
        for (auto& slot : snapshotSlots) slot.valid=false;
    }
    void invalidateProgressiveFrame(uint64_t frame) noexcept {
        for (auto& slot : snapshotSlots)
            if (slot.frame==frame) slot.valid=false;
    }
    std::vector<PlannedSegment> plannedSegments;
    std::vector<U> tileTable,tileIndices,tileCounts;
    void (*bind)(U,U)=load<void(U,U)>("glBindBuffer");
    void (*allocate)(U,ptrdiff_t,const void*,U)=load<void(U,ptrdiff_t,const void*,U)>("glBufferData");
    void (*select)(U)=load<void(U)>("glUseProgram");
    void (*uniform)(int,U)=load<void(int,U)>("glUniform1ui");
    void (*dispatch)(U,U,U)=load<void(U,U,U)>("glDispatchCompute");
    void (*barrier)(U)=load<void(U)>("glMemoryBarrier");
    void (*read)(U,ptrdiff_t,ptrdiff_t,void*)=load<void(U,ptrdiff_t,ptrdiff_t,void*)>("glGetBufferSubData");
    U (*error)()=load<U()>("glGetError");
    void check(U obj,bool link){
        int ok=0;
        load<void(U,U,int*)>(link?"glGetProgramiv":"glGetShaderiv")(obj,link?0x8b82:0x8b81,&ok);
        if(ok)return;
        char buf[8192]{};
        load<void(U,int,int*,char*)>(link?"glGetProgramInfoLog":"glGetShaderInfoLog")(obj,sizeof(buf),nullptr,buf);
        std::cerr<<"[gs-gpu] shader failure "<<buf<<std::endl;
        throw std::runtime_error(buf);
    }
    Device(){
        auto makeProgram=[&](const char* text){
            auto s=load<U(U)>("glCreateShader")(0x91b9);
            load<void(U,int,const char**,const int*)>("glShaderSource")(s,1,&text,nullptr);
            load<void(U)>("glCompileShader")(s);check(s,false);
            U p=load<U()>("glCreateProgram")();
            load<void(U,U)>("glAttachShader")(p,s);
            load<void(U)>("glLinkProgram")(p);check(p,true);
            load<void(U)>("glDeleteShader")(s);
            return p;
        };
        program=makeProgram(shader);
        programFast=makeProgram(shaderFast);
        programTri=makeProgram(shaderTri);
        programSprite=makeProgram(shaderSprite);
        programSnapshot=makeProgram(shaderSnapshot);
        load<void(int,U*)>("glGenBuffers")(5,buffers);
        load<void(int,U*)>("glGenBuffers")(3,snapshotBuffers);
        for (U buffer : snapshotBuffers) {
            bind(ssbo,buffer);
            allocate(ssbo,ptrdiff_t(640u*512u*4u),nullptr,0x88e9);
        }
        // Tables encode bit positions in an 8 KiB page, independent of base.
        std::vector<U> tab;
        for(U y=0;y<32;y++)for(U x=0;x<64;x++)tab.push_back(fastAddressByteC32(0,1,x,y)*8);
        for(bool alt:{false,true})for(U y=0;y<64;y++)for(U x=0;x<64;x++)
            tab.push_back((fastAddressByteZ16(alt,0,1,x,y)*8)^49152u);
        for(U y=0;y<64;y++)for(U x=0;x<128;x++)tab.push_back(fastAddressByteP8(0,2,x,y)*8);
        for(U y=0;y<128;y++)for(U x=0;x<128;x++){
            U addr,shift; fastAddressByteP4(0,2,x,y,addr,shift);tab.push_back(addr*8+shift);
        }
        bind(ssbo,buffers[2]); allocate(ssbo,tab.size()*4,tab.data(),0x88e4);
        std::cerr<<"[gs-gpu] GL compute program linked"<<std::endl;
    }
    void executeProgressiveSnapshot(const Command& marker) {
        const uint64_t frame=uint64_t(marker[4])|(uint64_t(marker[5])<<32u);
        const U baseBlock=marker[0],fbw=marker[1],width=marker[2],height=marker[3];
        if (baseBlock%32u || baseBlock/32u>=512u || !fbw ||
            !width || !height || width>640u || height>512u) return;
        const U slot=snapshotNext++%3u;
        invalidateProgressiveFrame(frame);
        auto fenceSync=load<void*(U,U)>("glFenceSync");
        auto waitSync=load<void(void*,U,uint64_t)>("glWaitSync");
        auto deleteSync=load<void(void*)>("glDeleteSync");
        auto flush=load<void()>("glFlush");
        auto& metadata=snapshotSlots[slot];
        if (metadata.released) {
            waitSync(metadata.released,0,~uint64_t(0));
            deleteSync(metadata.released);
            metadata.released=nullptr;
        }
        const U buffer=snapshotBuffers[slot];
        auto base=load<void(U,U,U)>("glBindBufferBase");
        base(ssbo,0,buffers[0]);
        base(ssbo,2,buffers[2]);
        base(ssbo,5,buffer);
        select(programSnapshot);
        uniform(0,baseBlock);
        uniform(1,fbw);
        uniform(2,width);
        uniform(3,height);
        dispatch((width+7u)/8u,(height+7u)/8u,1u);
        barrier(0x2000|0x0200|0x0100|0x0080);
        if(metadata.ready) deleteSync(metadata.ready);
        metadata={frame,baseBlock/32u,fbw,width,height,
                  fenceSync(0x9117,0),nullptr,true};
        if (!metadata.ready) {
            metadata.valid=false;
            throw std::runtime_error("GS GPU progressive snapshot fence creation failed");
        }
        flush();
        if(auto e=error()) {
            metadata.valid=false;
            throw std::runtime_error("GS GPU progressive snapshot GL error "+std::to_string(e));
        }
    }
    bool waitProgressiveSnapshot(uint64_t frame,U sourceFbp,U sourceFbw,U width,U height,
                                 U targetTexture,std::vector<uint8_t>* out) {
        for (U slot=0;slot<3u;++slot) {
            auto& metadata=snapshotSlots[slot];
            if (!metadata.valid || metadata.frame!=frame ||
                metadata.sourceFbp!=sourceFbp || metadata.sourceFbw!=sourceFbw ||
                metadata.width!=width || metadata.height!=height) continue;
            auto waitSync=load<void(void*,U,uint64_t)>("glWaitSync");
            auto deleteSync=load<void(void*)>("glDeleteSync");
            auto fenceSync=load<void*(U,U)>("glFenceSync");
            auto flush=load<void()>("glFlush");
            auto bindBuffer=load<void(U,U)>("glBindBuffer");
            auto getInt=load<void(U,int*)>("glGetIntegerv");
            auto bindTexture=load<void(U,U)>("glBindTexture");
            auto pixelStore=load<void(U,int)>("glPixelStorei");
            auto texSubImage=load<void(U,int,int,int,int,int,U,U,const void*)>("glTexSubImage2D");
            constexpr U pixelUnpackBuffer=0x88ec, texture2d=0x0de1;
            int previousBuffer=0,previousTexture=0;
            int alignment=4,rowLength=0,skipRows=0,skipPixels=0;
            getInt(0x88ef,&previousBuffer);
            getInt(0x8069,&previousTexture);
            getInt(0x0cf5,&alignment); getInt(0x0cf2,&rowLength);
            getInt(0x0cf3,&skipRows); getInt(0x0cf4,&skipPixels);
            waitSync(metadata.ready,0,~uint64_t(0));
            bindBuffer(pixelUnpackBuffer,snapshotBuffers[slot]);
            bindTexture(texture2d,targetTexture);
            pixelStore(0x0cf5,1); pixelStore(0x0cf2,0);
            pixelStore(0x0cf3,0); pixelStore(0x0cf4,0);
            texSubImage(texture2d,0,0,0,int(width),int(height),0x1908,0x1401,nullptr);
            if(out) {
                out->resize(size_t(width)*height*4u);
                read(pixelUnpackBuffer,0,ptrdiff_t(out->size()),out->data());
            }
            bindBuffer(pixelUnpackBuffer,U(previousBuffer));
            bindTexture(texture2d,U(previousTexture));
            pixelStore(0x0cf5,alignment); pixelStore(0x0cf2,rowLength);
            pixelStore(0x0cf3,skipRows); pixelStore(0x0cf4,skipPixels);
            if(metadata.released) deleteSync(metadata.released);
            metadata.released=fenceSync(0x9117,0);
            flush();
            if(!metadata.released)
                throw std::runtime_error("GS GPU progressive release fence creation failed");
            if(auto e=error())throw std::runtime_error("GS GPU progressive present GL error "+std::to_string(e));
            return true;
        }
        return false;
    }
    // Each GS page is 8192 bytes. Conservatively bound all SSBO addresses
    // reachable from the shader, including wraparound at the end of VRAM.
    struct Pages {
        std::bitset<512> bits;
        void range(U first,U count){
            if(count>=512){bits.set();return;}
            for(U i=0;i<count;i++)bits.set((first+i)&511u);
        }
        void surface(const Command& c,U base,U psm){
            U h=(psm&2u)?64u:32u;
            for(U y=c[1]/h;y<=c[31]/h;y++)
                range((base>>5)+y*c[3]+c[0]/64,c[30]/64-c[0]/64+1);
        }
        void texture(const Command& c){
            Footprint footprint;
            footprint.texture(c);
            bits|=footprint.bits;
        }
        template<class F> U each(F fn,U maxGap=0)const{
            U total=0;
            for(U j=0;j<512;){
                if(!bits[j]){++j;continue;}
                const U start=j++;
                U end=j;
                // Uploads may include small gaps because host memory is
                // authoritative before dispatch. Readbacks must leave gaps alone.
                while(j<512){
                    if(bits[j]){end=++j;continue;}
                    if(j-end>=maxGap)break;
                    ++j;
                }
                U bytes=(end-start)*8192;
                fn(start*8192,bytes);
                total+=bytes;
                j=end;
            }
            return total;
        }
    };
    void (*update)(U,ptrdiff_t,ptrdiff_t,const void*)=load<void(U,ptrdiff_t,ptrdiff_t,const void*)>("glBufferSubData");
    uint64_t writes{},reads{},syncNs{},drawCount{},dispatchBarriers{},uploadCalls{},readbackCalls{};
     U timeQueries[timeQueryCapacity]{},timeQueryModes[timeQueryCapacity]{},timeQueryCapture[timeQueryCapacity]{},
       timeRingNext{},timeRingRead{},timeQueriesPending{};
    bool timeQueriesReady{};
    uint64_t queryTimeNs{},queryTimeCount{},queryTimeMax{};
    DispatchAccessProfile dispatchProfile;
    std::bitset<512> gpuNewer, gpuNewerColor, gpuNewerDepth;
    bool storageReady{};
    // Shader-storage barriers alone do not order subsequent buffer updates.
    bool dispatchNeedsBufferUpdateBarrier{};
    void beforeBufferUpdate(int testMode) {
        if (!dispatchNeedsBufferUpdateBarrier) return;
        if (testMode != 5) barrier(0x2200);
        dispatchNeedsBufferUpdateBarrier=false;
    }
    std::vector<UploadEvent> uploadEvents;
    uint64_t stagedUploadBytes{};
     static bool gpuTimeProfilingEnabled() {
        return gpuTimeLoggingEnabled() || perfGpuTimingRequested().load(std::memory_order_relaxed);
     }
     static bool gpuTimeLoggingEnabled() {
        static const bool enabled=[] {
            const char* value=std::getenv("DRAKENGARD_GS_GPU_TIME");
            return value&&value[0]=='1';
        }();
        return enabled;
     }
     static bool gpuTestCycleEnabled() {
        static const bool enabled=[] {
            const char* value=std::getenv("DRAKENGARD_GS_GPU_TEST_CYCLE");
            return value&&value[0]=='1';
        }();
        return enabled;
     }
     static uint64_t gpuTestDelayMs() {
        static const uint64_t delay=[] {
            const char* value=std::getenv("DRAKENGARD_GS_GPU_TEST_DELAY_MS");
            return value?uint64_t(std::strtoull(value,nullptr,10)):0;
        }();
        return delay;
     }
     void drainGpuTimeQueries() {
        if(!timeQueriesPending)return;
        static auto available=load<void(U,U,U*)>("glGetQueryObjectuiv");
        static auto result=load<void(U,U,uint64_t*)>("glGetQueryObjectui64v");
        const U reportEvery=gpuTestCycleEnabled()?16:64;
        U lastMode{};
        while(timeQueriesPending){
            U ready{};
            available(timeQueries[timeRingRead],0x8867,&ready);
            if(!ready)break;
            uint64_t ns{};
            result(timeQueries[timeRingRead],0x8866,&ns);
            lastMode=timeQueryModes[timeRingRead];
            if(timeQueryCapture[timeRingRead])
                perfGpuRecordQuery(ns);
            timeQueryCapture[timeRingRead]=0;
            if(gpuTimeLoggingEnabled()){
                queryTimeNs+=ns;
                queryTimeMax=std::max(queryTimeMax,ns);
                ++queryTimeCount;
            }
            timeRingRead=(timeRingRead+1)%timeQueryCapacity;
            --timeQueriesPending;
            if(gpuTimeLoggingEnabled()&&queryTimeCount==reportEvery){
                std::cerr<<"[gs-gpu-time] submits="<<queryTimeCount
                    <<" total_ms="<<queryTimeNs*1e-6
                    <<" avg_ms="<<(double(queryTimeNs)*1e-6/double(queryTimeCount))
                    <<" max_ms="<<queryTimeMax*1e-6<<" mode="<<lastMode<<std::endl;
                queryTimeNs=queryTimeCount=queryTimeMax=0;
            }
        }
    }
    static bool checkErrorsEnabled() {
        static const bool enabled=[] {
            const char* value=std::getenv("DRAKENGARD_GS_CHECK_ERRORS");
            return value&&value[0]=='1';
        }();
        return enabled;
    }
    void invalidateStorage() noexcept {
        uploadEvents.clear();
        stagedUploadBytes=0;
        storageReady=false;
        dispatchNeedsBufferUpdateBarrier=false;
        drakengard::gsGpuCapture.reset();
        invalidateProgressiveSnapshots();
        gpuNewer.reset();
        gpuNewerColor.reset();
        gpuNewerDepth.reset();
        shadow.invalidateAll();
    }
    void ensureStorage(uint8_t* host) {
        if(storageReady||!host)return;
        bind(ssbo,buffers[0]);
        allocate(ssbo,size,host,0x88e8);
        barrier(0x2200);
        if(auto e=error()){
            invalidateStorage();
            throw std::runtime_error("GS GPU GL error "+std::to_string(e));
        }
        storageReady=true;
        gpuNewer.reset();
        gpuNewerColor.reset();
        gpuNewerDepth.reset();
        writes+=size;
        ++uploadCalls;
        if(perfGpuTimingRequested().load(std::memory_order_relaxed))
            perfGpuRecordUpload(size);
        shadow.record(0,size,host);
    }
    void queueUpload(const std::bitset<512>& pages,uint8_t* host) {
        if(!storageReady||!host||pages.none())return;
        const auto commandIndex=cmds.size();
        if(!uploadEvents.empty()&&uploadEvents.back().commandIndex==commandIndex){
            auto& event=uploadEvents.back();
            const auto previousPages=event.pages;
            const auto mergedPages=previousPages|pages;
            const auto previousCount=previousPages.count();
            event.snapshot.resize(mergedPages.count()*8192);
            std::size_t oldPage=previousCount;
            std::size_t newPage=mergedPages.count();
            for(int page=511;page>=0;--page){
                if(!mergedPages[page])continue;
                const std::size_t destination=(newPage-1)*8192;
                if(pages[page])
                    std::memcpy(event.snapshot.data()+destination,host+page*8192,8192);
                else {
                    const std::size_t source=(oldPage-1)*8192;
                    std::memmove(event.snapshot.data()+destination,event.snapshot.data()+source,8192);
                }
                if(previousPages[page])--oldPage;
                --newPage;
            }
            event.pages=mergedPages;
            stagedUploadBytes+=event.snapshot.size()-(previousCount*8192);
            return;
        }
        UploadEvent event;
        event.commandIndex=commandIndex;
        event.pages=pages;
        event.snapshot.resize(pages.count()*8192);
        std::size_t offset=0;
        for(unsigned page=0;page<512;++page)if(pages[page]){
            std::memcpy(event.snapshot.data()+offset,host+page*8192,8192);
            offset+=8192;
        }
        stagedUploadBytes+=event.snapshot.size();
        uploadEvents.push_back(std::move(event));
    }
    void publish(const std::bitset<512>& pages,uint8_t* host){
        publish(pages,host,std::bitset<512>{});
    }
    // skipPages are fully overwritten by the caller's host data: clear their GPU-newer
    // state without reading them back.
    void publish(const std::bitset<512>& pages,uint8_t* host,const std::bitset<512>& skipPages){
        drainGpuTimeQueries();
        static uint64_t publishCount{};
        const bool periodicErrorCheck=++publishCount%128==0;
        if(!host||!storageReady)return;
        static const bool profile=[] {
            const char* value=std::getenv("DRAKENGARD_GS_READBACK_PROFILE");
            return value&&value[0]=='1';
        }();
        static uint64_t profilePublishes{},profileCalls{},profileBytes{},profileNs{},profileBarrierNs{};
        if(profile)++profilePublishes;
        auto reportReadbackProfile=[&]{
            if(profile&&profilePublishes%64==0){
                std::cerr<<"[gs-gpu-readback] calls="<<profileCalls<<" bytes="<<profileBytes
                    <<" ms="<<profileNs*1e-6<<" barrier_ms="<<profileBarrierNs*1e-6<<" per_call_ms="
                    <<(profileCalls?double(profileNs)*1e-6/double(profileCalls):0.0)<<std::endl;
                profileCalls=profileBytes=profileNs=profileBarrierNs=0;
            }
        };
        const std::bitset<512> newer=pages&gpuNewer;
        Pages download;
        download.bits=newer&~skipPages;
        static bool noPublish=[] {
            const char* v=std::getenv("DRAKENGARD_GS_GPU_TEST_MODE");
            if(!v||!*v) return false;
            int m=std::atoi(v);
            return m==3||m==4;
        }();
        if(noPublish||download.bits.none()){
            gpuNewer&=~newer;
            gpuNewerColor&=~newer;
            gpuNewerDepth&=~newer;
            reportReadbackProfile();
            return;
        }
        if(profile){
            const auto barrierStarted=std::chrono::steady_clock::now();
            barrier(0x2200);
            profileBarrierNs+=std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now()-barrierStarted).count();
        }else barrier(0x2200);
        dispatchNeedsBufferUpdateBarrier=false;
        bind(ssbo,buffers[0]);
        const uint64_t callStart=readbackCalls,byteStart=reads;
        auto readPages=[&]{
            return download.each([&](U pos,U len){
                ++readbackCalls;read(ssbo,pos,len,host+pos);
                if(perfGpuTimingRequested().load(std::memory_order_relaxed))
                    perfGpuRecordReadback(len);
                shadow.record(pos,len,host);
            });
        };
        if(profile){
            const auto readbackStarted=std::chrono::steady_clock::now();
            reads+=readPages();
            profileCalls+=readbackCalls-callStart;
            profileBytes+=reads-byteStart;
            profileNs+=std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now()-readbackStarted).count();
            reportReadbackProfile();
        }else reads+=readPages();
        if(checkErrorsEnabled()||periodicErrorCheck){
            if(auto e=error()){
                invalidateStorage();
                throw std::runtime_error("GS GPU GL error "+std::to_string(e));
            }
        }
        gpuNewer&=~newer;
        gpuNewerColor&=~newer;
        gpuNewerDepth&=~newer;
    }
    void publishAll(uint8_t* host) {
        std::bitset<512> all; all.set();
        publish(all,host);
    }
    static bool shadowRequested() {
        const char* value=std::getenv("DRAKENGARD_GS_SHADOW_UPLOAD");
        return value && value[0]=='1';
    }
    GpuUploadShadow shadow{shadowRequested()};
    DispatchCheckPolicy selfCheckPolicy;
    void dispatchCheckSummary(const char* reason) const {
        const auto& p=selfCheckPolicy;
        std::cerr<<"[gs-dispatch-self-check] summary="<<reason
            <<" eligible="<<p.eligible<<" attempts="<<p.attempts
            <<" match="<<p.matches<<" no_change="<<p.noChange
            <<" nondeterministic="<<p.nondeterministic<<" mismatch="<<p.mismatches
            <<" errors="<<p.errors<<" changed_bytes="<<p.changedBytes<<std::endl;
    }
    DispatchCheckPolicy::Result runDispatchCheck(uint64_t& changed, std::size_t& offset) {
        // All writes go to a temporary SSBO. The normal VRAM buffer and
        // host backing remain untouched, including on an exception.
        std::vector<uint8_t> initial(size), first(size), second(size), candidate(size);
        auto base=load<void(U,U,U)>("glBindBufferBase");
        auto gen=load<void(int,U*)>("glGenBuffers");
        auto del=load<void(int,const U*)>("glDeleteBuffers");
        auto verify=[&] {
            if(auto e=error()) throw std::runtime_error("GS dispatch self-check GL error "+std::to_string(e));
        };
        verify();
        U scratch{};
        struct Restore {
            Device& device;
            decltype(base) bindBase;
            decltype(del) deleteBuffers;
            U& scratch;
            ~Restore() {
                bindBase(ssbo,0,device.buffers[0]);
                device.bind(ssbo,device.buffers[2]);
                if(scratch) deleteBuffers(1,&scratch);
            }
        } restore{*this,base,del,scratch};
        barrier(0x2200);
        bind(ssbo,buffers[0]);
        read(ssbo,0,size,initial.data());
        verify();
        gen(1,&scratch);
        verify();
        if(!scratch) throw std::runtime_error("GS dispatch self-check could not allocate buffer");
        base(ssbo,0,scratch);
        bind(ssbo,scratch);
        verify();
        const U checkTileTable[]{0,1},checkTileIndices[]{0};
        bind(ssbo,buffers[3]);
        allocate(ssbo,sizeof(checkTileTable),checkTileTable,0x88e0);
        base(ssbo,3,buffers[3]);
        bind(ssbo,buffers[4]);
        allocate(ssbo,sizeof(checkTileIndices),checkTileIndices,0x88e0);
        base(ssbo,4,buffers[4]);
        bind(ssbo,scratch);
        auto run=[&](bool rw,std::vector<uint8_t>& output) {
            allocate(ssbo,size,initial.data(),0x88e8);
            verify();
            DispatchHazards hazards(rw);
            U start=0;
            for(const auto& c:cmds) {
                if(rw) { if(hazards.before(c)) barrier(0x2000); }
                else barrier(0x2000);
                uniform(0,start);
                uniform(1,1);
                uniform(2,c[0]|(c[1]<<16));
                uniform(3,0x80000000u);
                uniform(4,0u);
                dispatch((c[30]-c[0]+8)/8,(c[31]-c[1]+8)/8,1);
                verify();
                start+=c.size();
            }
            barrier(0x2200);
            read(ssbo,0,size,output.data());
            verify();
        };
        run(false,first);
        run(false,second);
        if(first!=second)
            return selfCheckPolicy.record(false,false,0);
        run(true,candidate);
        for(std::size_t i=0;i<initial.size();++i)
            changed+=initial[i]!=first[i];
        auto mismatch=std::mismatch(first.begin(),first.end(),candidate.begin());
        offset=std::distance(first.begin(),mismatch.first);
        return selfCheckPolicy.record(true,mismatch.first==first.end(),changed);
    }
    void dispatchSelfCheck() {
        static const bool enabled=[] {
            const char* value=std::getenv("DRAKENGARD_GS_DISPATCH_SELF_CHECK");
            return value && value[0]=='1';
        }();
        if(!enabled||!uploadEvents.empty()||
           std::any_of(cmds.begin(),cmds.end(),[](const Command& c){return isProgressiveSnapshot(c);})) return;
        static const DispatchCheckPolicy settings=DispatchCheckPolicy::fromEnvironment();
        if(!selfCheckPolicy.eligible && !selfCheckPolicy.attempts) selfCheckPolicy=settings;
        auto& p=selfCheckPolicy;
        if(p.done() || cmds.size()<2) return;
        DispatchHazards selection(true);
        std::size_t barriers=0;
        for(const auto& c:cmds) barriers+=selection.before(c);
        const auto skipped=cmds.size()-1-barriers;
        if(!skipped || !p.select()) return;
        std::cerr<<"[gs-dispatch-self-check] commands="<<cmds.size()
            <<" skipped="<<skipped<<" attempt="<<p.attempts
            <<" limit="<<p.limit<<" interval="<<p.interval<<" skip="<<p.skip<<std::endl;
        uint64_t changed=0;
        std::size_t offset=0;
        DispatchCheckPolicy::Result result;
        try {
            result=runDispatchCheck(changed,offset);
        } catch(const std::exception& e) {
            ++p.errors;
            std::cerr<<"[gs-dispatch-self-check] error="<<e.what()<<std::endl;
            dispatchCheckSummary("error");
            throw;
        } catch(...) {
            ++p.errors;
            dispatchCheckSummary("unknown_error");
            throw;
        }
        switch(result) {
        case DispatchCheckPolicy::Result::Match:
            std::cerr<<"[gs-dispatch-self-check] match changed_bytes="<<changed<<std::endl;
            break;
        case DispatchCheckPolicy::Result::NoChange:
            std::cerr<<"[gs-dispatch-self-check] no_change"<<std::endl;
            break;
        case DispatchCheckPolicy::Result::Nondeterministic:
            std::cerr<<"[gs-dispatch-self-check] forced baseline is nondeterministic"<<std::endl;
            break;
        case DispatchCheckPolicy::Result::Mismatch:
            std::cerr<<"[gs-dispatch-self-check] mismatch offset="<<offset
                <<" changed_bytes="<<changed<<std::endl;
            dispatchCheckSummary("mismatch");
            throw std::runtime_error("GS dispatch self-check mismatch");
        }
        if(p.done()) dispatchCheckSummary("limit");
     }
     void submit(){
        drainGpuTimeQueries();
        const bool capturePerf = perfGpuTimingRequested().load(std::memory_order_relaxed);
        const auto perfSubmitStarted = capturePerf ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        const uint64_t perfDrawStart = drawCount, perfBarrierStart = dispatchBarriers;
        plannedSegments.clear();
        tileTable.clear();
        tileIndices.clear();
        tileCounts.clear();
        drakengard::gsGpuCapture.submit(cmds,uploadEvents,[&](uint8_t* dst){
            barrier(0x2200);
            bind(ssbo,buffers[0]);
            read(ssbo,0,size,dst);
        });
        int testMode=0;
        static const int testModeOverride=[] {
            const char* value=std::getenv("DRAKENGARD_GS_GPU_TEST_MODE");
            return value&&*value?std::atoi(value):-1;
        }();
        if(testModeOverride>=0&&testModeOverride<=5)
            testMode=testModeOverride;
        else if(gpuTestCycleEnabled()){
            static const auto firstSubmit=std::chrono::steady_clock::now();
            const auto elapsedMs=uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now()-firstSubmit).count());
            const uint64_t delayMs=gpuTestDelayMs();
            if(elapsedMs>=delayMs)
                testMode=int(((elapsedMs-delayMs)/1000/3)%3);
        }
        struct TimeQueryGuard {
            Device& device;
            void (*endQuery)(U){};
            bool active{};
            void finish() {
                if(!active)return;
                endQuery(0x88bf);
                device.timeRingNext=(device.timeRingNext+1)%Device::timeQueryCapacity;
                ++device.timeQueriesPending;
                active=false;
            }
            ~TimeQueryGuard(){finish();}
        } timeQuery{*this};
        if(gpuTimeProfilingEnabled()){
            static auto gen=load<void(int,U*)>("glGenQueries");
            static auto begin=load<void(U,U)>("glBeginQuery");
            static auto end=load<void(U)>("glEndQuery");
            if(!timeQueriesReady){
                gen(timeQueryCapacity,timeQueries);
                timeQueriesReady=true;
            }
            if(timeQueriesPending<timeQueryCapacity){
                begin(0x88bf,timeQueries[timeRingNext]);
                timeQueryModes[timeRingNext]=U(testMode);
                timeQueryCapture[timeRingNext]=perfGpuTimingRequested().load(std::memory_order_relaxed);
                timeQuery.endQuery=end;
                timeQuery.active=true;
            } else if(perfGpuTimingRequested().load(std::memory_order_relaxed)) perfGpuRecordQueryDrop();
        }
        static uint64_t submitCount{};
        const bool periodicErrorCheck=++submitCount%128==0;
        static const bool submitProfileEnabled=[] {
            const char* value=std::getenv("DRAKENGARD_GS_SUBMIT_PROFILE");
            return value&&value[0]=='1';
        }();
        static uint64_t submitsProfiled{},cmdNs{},uploadNs{},uploadbarNs{};
        static uint64_t dispatchNs{},segbarNs{},finalbarNs{};
        static double profileErrorReportedMs{};
        constexpr uint64_t kMaxSegmentCommands=64;
        constexpr uint64_t kMaxSegmentWork=1500000;
        struct CommandStats {
            uint64_t submits{},cmds{},fastCmds{},generalCmds{},fastSegments{},generalSegments{},segs{},maxSeg{};
            uint64_t clsGeneral{},clsOpaque{},clsTri{},clsSprite{};
            uint64_t splitUpload{},splitTexture{},splitTarget{},splitAlias{},splitClass{},splitWork{};
            uint64_t uploadsApplied{},uploadsHoisted{};
            uint64_t conflictFbRead{},conflictFbWrite{},conflictDepthRead{},conflictDepthWrite{},conflictTexRead{};
             uint64_t dispPixels{},cmdRoundedPixels{},segCmdEvals{},maxSegEvals{},maxSegW{},maxSegH{},hugeBboxCmds{},maxBboxX1{},maxBboxY1{};
            uint64_t typ0{},typ12{},typ35{},typ6{},typOther{};
            uint64_t abe{},atest{},date{},fbmsk{},tme{};
            uint64_t fp0{},fp1{},fp2{},fp10{},fpOther{};
            uint64_t z48{},z49{},z50{},z58{},zOther{};
        };
        static const bool cmdStatsEnabled=[] {
            const char* value=std::getenv("DRAKENGARD_GS_CMD_STATS");
            return value&&value[0]=='1';
        }();
        static CommandStats cmdStats;
        if(cmdStatsEnabled)++cmdStats.submits;
        auto started=std::chrono::steady_clock::now();
        dispatchProfile.reads.reset();
        dispatchProfile.writes.reset();
        Pages destinations,destinationsColor,destinationsDepth;
        for(auto& c:cmds){
            if(isProgressiveSnapshot(c)) continue;
            ++drawCount;
            destinations.surface(c,c[2],c[4]);
            destinationsColor.surface(c,c[2],c[4]);
            if(!c[11]){
                destinations.surface(c,c[6],c[7]);
                destinationsDepth.surface(c,c[6],c[7]);
            }
        }
        if(ownershipProfileEnabled())ownershipProfile.submitted(destinations.bits);
        std::chrono::steady_clock::time_point cmdStarted{};
        if(submitProfileEnabled)cmdStarted=std::chrono::steady_clock::now();
        U activeProgram=0;
        auto useProgram=[&](U p){ if(p!=activeProgram){ select(p);activeProgram=p; } };
        useProgram(program);
        bind(ssbo,buffers[1]);allocate(ssbo,cmds.size()*sizeof(Command),cmds.data(),0x88e0);
        static auto base=load<void(U,U,U)>("glBindBufferBase");
        for(U i=0;i<3;i++)base(ssbo,i,buffers[i]);
        if(submitProfileEnabled)cmdNs+=std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now()-cmdStarted).count();
        dispatchSelfCheck();
        auto broadClass=[](const Command& c){
            int typ=int(c[27]),fp=int(c[4]),zp=int(c[7]);
            bool fpOk=fp==0||fp==1||fp==2||fp==10;
            bool zpOk=zp==48||zp==49||zp==50||zp==58;
            bool clean=(c[8]&(1u<<14))==0&&c[5]==0u;
            if(typ>=3&&typ<=5&&clean&&fpOk&&zpOk)return 1;
            if(typ==6&&clean&&fpOk&&zpOk)return 2;
            return 0;
        };
        auto fastOpaqueEligible=[&](const Command& c){
            return broadClass(c)==1&&(c[26]&2u)==0u&&(c[8]&1u)==0u;
        };
        std::bitset<512> uploadedPages;
        bool pendingSegmentDispatch=false;
        auto applyUploads=[&](std::size_t from,std::size_t to){
            if(from==to)return;
            beforeBufferUpdate(testMode);
            bind(ssbo,buffers[0]);
            for(std::size_t i=from;i<to;++i){
                const auto& event=uploadEvents[i];
                uploadedPages|=event.pages;
                Pages uploads;
                uploads.bits=event.pages;
                std::size_t offset=0;
                std::chrono::steady_clock::time_point uploadStarted{};
                if(submitProfileEnabled)uploadStarted=std::chrono::steady_clock::now();
                writes+=uploads.each([&](U pos,U len){
                    ++uploadCalls;
                    update(ssbo,pos,len,event.snapshot.data()+offset);
                    if(capturePerf)perfGpuRecordUpload(len);
                    offset+=len;
                });
                if(submitProfileEnabled)uploadNs+=std::chrono::duration_cast<std::chrono::nanoseconds>(
                    std::chrono::steady_clock::now()-uploadStarted).count();
                shadow.invalidate(event.pages);
            }
            std::chrono::steady_clock::time_point uploadbarStarted{};
            if(submitProfileEnabled)uploadbarStarted=std::chrono::steady_clock::now();
            if(testMode!=5)barrier(0x2200);
            if(submitProfileEnabled)uploadbarNs+=std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now()-uploadbarStarted).count();
            pendingSegmentDispatch=false;
            dispatchProfile.reads.reset();
            dispatchProfile.writes.reset();
            if(cmdStatsEnabled)cmdStats.uploadsApplied+=to-from;
        };
        std::size_t nextUpload=0;
        auto textureReads=[&](const Command& c){
            Footprint texture;
            if(c[26]&1u)texture.texture(c);
            return texture.bits;
        };
        struct AccessPages {
            std::bitset<512> fbRead,fbWrite,depthRead,depthWrite,texRead;
        };
        auto commandPages=[&](const Command& c){
            AccessPages pages;
            DispatchTargetPages target(c);
            pages.fbRead=target.fbRead;
            pages.fbWrite=target.fbWrite;
            pages.depthRead=target.depthRead;
            pages.depthWrite=target.depthWrite;
            pages.texRead=textureReads(c);
            return pages;
        };
        auto buildSegmentTiles=[&](PlannedSegment& seg){
            if(seg.end-seg.i<=2u){
                seg.tileInfo=0x80000000u;
                seg.tableBase=0;
                return;
            }
            const U paddedW=((seg.maxX-seg.minX+8u)/8u)*8u;
            const U paddedH=((seg.maxY-seg.minY+8u)/8u)*8u;
            const U gx0=seg.minX>>4,gy0=seg.minY>>4;
            const U gx1=(seg.minX+paddedW-1u)>>4,gy1=(seg.minY+paddedH-1u)>>4;
            const U tilesW=gx1-gx0+1u,tilesH=gy1-gy0+1u;
            if(gx0>255u||gy0>255u||gx1<gx0||gy1<gy0||tilesW>255u||tilesH>255u||
               uint64_t(tilesW)*tilesH>4096u||uint64_t(tilesW)*tilesH==1u){
                seg.tileInfo=0x80000000u;
                seg.tableBase=0;
                return;
            }
            seg.tileInfo=gx0|(gy0<<8u)|(tilesW<<16u);
            const std::size_t cells=std::size_t(tilesW)*tilesH;
            tileCounts.assign(cells,0u);
            auto tileRange=[&](const Command& cmd,int& tx0,int& ty0,int& tx1,int& ty1){
                tx0=std::max(0,std::min(int(tilesW)-1,int(cmd[0]>>4)-int(gx0)));
                ty0=std::max(0,std::min(int(tilesH)-1,int(cmd[1]>>4)-int(gy0)));
                tx1=std::max(0,std::min(int(tilesW)-1,int(cmd[30]>>4)-int(gx0)));
                ty1=std::max(0,std::min(int(tilesH)-1,int(cmd[31]>>4)-int(gy0)));
            };
            for(std::size_t k=seg.i;k<seg.end;++k){
                int tx0,ty0,tx1,ty1;
                tileRange(cmds[k],tx0,ty0,tx1,ty1);
                for(int ty=ty0;ty<=ty1;++ty)for(int tx=tx0;tx<=tx1;++tx)
                    ++tileCounts[std::size_t(ty)*tilesW+U(tx)];
            }
            const U baseEntry=U(tileTable.size()/2u);
            seg.tableBase=baseEntry;
            const std::size_t oldIndexSize=tileIndices.size();
            U total=0;
            for(U c=0;c<tilesW*tilesH;++c){
                tileTable.push_back(U(oldIndexSize+total));
                tileTable.push_back(tileCounts[c]);
                total+=tileCounts[c];
            }
            tileIndices.resize(oldIndexSize+total);
            std::fill(tileCounts.begin(),tileCounts.end(),0u);
            for(std::size_t k=seg.i;k<seg.end;++k){
                int tx0,ty0,tx1,ty1;
                tileRange(cmds[k],tx0,ty0,tx1,ty1);
                for(int ty=ty0;ty<=ty1;++ty)for(int tx=tx0;tx<=tx1;++tx){
                    const U cell=U(ty)*tilesW+U(tx);
                    const U entry=(baseEntry+cell)*2u;
                    tileIndices[tileTable[entry]+tileCounts[cell]++]=U(k-seg.i);
                }
            }
        };
        for(std::size_t i=0;i<cmds.size();){
            std::size_t uEnd=nextUpload;
            while(uEnd<uploadEvents.size()&&uploadEvents[uEnd].commandIndex<=i)++uEnd;
            if(isProgressiveSnapshot(cmds[i])){
                PlannedSegment seg;
                seg.i=i;
                seg.end=i+1u;
                seg.uploadFrom=nextUpload;
                seg.uploadTo=uEnd;
                seg.snapshot=true;
                plannedSegments.push_back(seg);
                nextUpload=uEnd;
                ++i;
                continue;
            }
            const auto& first=cmds[i];
            int segmentType=broadClass(first);
            bool allFast=fastOpaqueEligible(first);
            std::size_t end=i+1;
            U minX=first[0],minY=first[1],maxX=first[30],maxY=first[31];
            const auto firstPages=commandPages(first);
            std::bitset<512> segmentFbRead=firstPages.fbRead,segmentFbWrite=firstPages.fbWrite;
            std::bitset<512> segmentDepthRead=firstPages.depthRead,segmentDepthWrite=firstPages.depthWrite;
            std::bitset<512> segmentTexRead=firstPages.texRead;
            std::bitset<512> segmentWrites=segmentFbWrite|segmentDepthWrite;
            std::bitset<512> segmentAccess=segmentFbRead|segmentFbWrite|segmentDepthRead|
                                             segmentDepthWrite|segmentTexRead;
            for(;end<cmds.size();++end){
                if(isProgressiveSnapshot(cmds[end])) break;
                bool uploadConflict=false;
                while(uEnd<uploadEvents.size()&&uploadEvents[uEnd].commandIndex<=end){
                    const auto& pages=uploadEvents[uEnd].pages;
                    if((pages&segmentAccess).any()){
                        if(cmdStatsEnabled){
                            if((pages&segmentFbRead).any())++cmdStats.conflictFbRead;
                            if((pages&segmentFbWrite).any())++cmdStats.conflictFbWrite;
                            if((pages&segmentDepthRead).any())++cmdStats.conflictDepthRead;
                            if((pages&segmentDepthWrite).any())++cmdStats.conflictDepthWrite;
                            if((pages&segmentTexRead).any())++cmdStats.conflictTexRead;
                        }
                        uploadConflict=true;
                        break;
                    }
                    if(cmdStatsEnabled)++cmdStats.uploadsHoisted;
                    ++uEnd;
                }
                if(uploadConflict){
                    if(cmdStatsEnabled)++cmdStats.splitUpload;
                    break;
                }
                const auto& candidate=cmds[end];
                if(candidate[2]!=first[2]||candidate[3]!=first[3]||candidate[4]!=first[4]||
                   candidate[6]!=first[6]||candidate[7]!=first[7]){
                    if(cmdStatsEnabled)++cmdStats.splitTarget;
                    break;
                }
                const auto candidatePages=commandPages(candidate);
                if(DispatchHazards::textureConflict(segmentWrites,segmentTexRead,
                        candidatePages.texRead,candidatePages.fbWrite|candidatePages.depthWrite)){
                    if(cmdStatsEnabled)++cmdStats.splitTexture;
                    break;
                }
                if(DispatchHazards::crossFramebufferDepthConflict(segmentFbWrite,segmentDepthRead,
                        candidatePages.fbWrite,candidatePages.depthRead)){
                    if(cmdStatsEnabled)++cmdStats.splitAlias;
                    break;
                }
                if(broadClass(candidate)!=segmentType){
                    if(cmdStatsEnabled)++cmdStats.splitClass;
                    break;
                }
                const U nextMinX=std::min(minX,candidate[0]),nextMinY=std::min(minY,candidate[1]);
                const U nextMaxX=std::max(maxX,candidate[30]),nextMaxY=std::max(maxY,candidate[31]);
                const uint64_t nextCount=uint64_t(end-i)+1;
                const uint64_t nextW=nextMaxX>=nextMinX?(uint64_t(nextMaxX-nextMinX)+8u)/8u*8u:0;
                const uint64_t nextH=nextMaxY>=nextMinY?(uint64_t(nextMaxY-nextMinY)+8u)/8u*8u:0;
                const uint64_t nextArea=nextW*nextH;
                if(nextCount>kMaxSegmentCommands||nextArea*nextCount>kMaxSegmentWork){
                    if(cmdStatsEnabled)++cmdStats.splitWork;
                    break;
                }
                minX=nextMinX;minY=nextMinY;maxX=nextMaxX;maxY=nextMaxY;
                segmentFbRead|=candidatePages.fbRead;
                segmentFbWrite|=candidatePages.fbWrite;
                segmentDepthRead|=candidatePages.depthRead;
                segmentDepthWrite|=candidatePages.depthWrite;
                segmentTexRead|=candidatePages.texRead;
                segmentWrites|=candidatePages.fbWrite|candidatePages.depthWrite;
                segmentAccess|=candidatePages.fbRead|candidatePages.fbWrite|candidatePages.depthRead|
                               candidatePages.depthWrite|candidatePages.texRead;
                allFast=allFast&&fastOpaqueEligible(candidate);
            }
            PlannedSegment seg;
            seg.i=i;seg.end=end;seg.uploadFrom=nextUpload;seg.uploadTo=uEnd;
            seg.minX=minX;seg.minY=minY;seg.maxX=maxX;seg.maxY=maxY;
            seg.segmentType=segmentType;seg.allFast=allFast;
            buildSegmentTiles(seg);
            plannedSegments.push_back(seg);
            if(cmdStatsEnabled){
                const uint64_t count=end-i;
                ++cmdStats.segs;
                int selectedClass=segmentType==0?0:segmentType==1?(allFast?1:2):3;
                if(selectedClass==0)++cmdStats.generalSegments;else ++cmdStats.fastSegments;
                cmdStats.maxSeg=std::max(cmdStats.maxSeg,count);
                const uint64_t segW=maxX-minX+1,segH=maxY-minY+1;
                const uint64_t area=uint64_t((maxX-minX+8)/8)*8*
                                    uint64_t((maxY-minY+8)/8)*8;
                cmdStats.dispPixels+=area;
                cmdStats.segCmdEvals+=area*count;
                cmdStats.maxSegEvals=std::max(cmdStats.maxSegEvals,area*count);
                cmdStats.maxSegW=std::max(cmdStats.maxSegW,segW);
                cmdStats.maxSegH=std::max(cmdStats.maxSegH,segH);
                for(std::size_t j=i;j<end;++j){
                     const auto& c=cmds[j];
                     ++cmdStats.cmds;
                     cmdStats.cmdRoundedPixels+=uint64_t((c[30]-c[0]+8)/8)*8*
                                                uint64_t((c[31]-c[1]+8)/8)*8;
                     if(c[30]-c[0]+1>640||c[31]-c[1]+1>448)++cmdStats.hugeBboxCmds;
                    cmdStats.maxBboxX1=std::max<uint64_t>(cmdStats.maxBboxX1,c[30]);
                    cmdStats.maxBboxY1=std::max<uint64_t>(cmdStats.maxBboxY1,c[31]);
                    if(selectedClass==0)++cmdStats.generalCmds;else ++cmdStats.fastCmds;
                    if(selectedClass==0)++cmdStats.clsGeneral;
                    else if(selectedClass==1)++cmdStats.clsOpaque;
                    else if(selectedClass==2)++cmdStats.clsTri;
                    else ++cmdStats.clsSprite;
                    int typ=int(c[27]),fp=int(c[4]),zp=int(c[7]);
                    if(typ==0)++cmdStats.typ0;
                    else if(typ==1||typ==2)++cmdStats.typ12;
                    else if(typ>=3&&typ<=5)++cmdStats.typ35;
                    else if(typ==6)++cmdStats.typ6;
                    else ++cmdStats.typOther;
                    if(c[26]&2u)++cmdStats.abe;
                    if(c[8]&1u)++cmdStats.atest;
                    if(c[8]&(1u<<14))++cmdStats.date;
                    if(c[5]!=0u)++cmdStats.fbmsk;
                    if(c[26]&1u)++cmdStats.tme;
                    if(fp==0)++cmdStats.fp0;
                    else if(fp==1)++cmdStats.fp1;
                    else if(fp==2)++cmdStats.fp2;
                    else if(fp==10)++cmdStats.fp10;
                    else ++cmdStats.fpOther;
                    if(zp==48)++cmdStats.z48;
                    else if(zp==49)++cmdStats.z49;
                    else if(zp==50)++cmdStats.z50;
                    else if(zp==58)++cmdStats.z58;
                    else ++cmdStats.zOther;
                }
            }
            nextUpload=uEnd;
            i=end;
        }
        const std::size_t tailUploadFrom=nextUpload;
        static U emptyTileData{};
        std::chrono::steady_clock::time_point tileStarted{};
        if(submitProfileEnabled)tileStarted=std::chrono::steady_clock::now();
        bind(ssbo,buffers[3]);
        allocate(ssbo,std::max<std::size_t>(4,tileTable.size()*sizeof(U)),
                 tileTable.empty()?&emptyTileData:tileTable.data(),0x88e0);
        bind(ssbo,buffers[4]);
        allocate(ssbo,std::max<std::size_t>(4,tileIndices.size()*sizeof(U)),
                 tileIndices.empty()?&emptyTileData:tileIndices.data(),0x88e0);
        base(ssbo,3,buffers[3]);
        base(ssbo,4,buffers[4]);
        if(submitProfileEnabled)cmdNs+=std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now()-tileStarted).count();
        pendingSegmentDispatch=false;
        for(const auto& seg:plannedSegments){
            if(seg.snapshot){
                if(pendingSegmentDispatch){
                    barrier(0x2200);
                    ++dispatchBarriers;
                    pendingSegmentDispatch=false;
                }
                applyUploads(seg.uploadFrom,seg.uploadTo);
                executeProgressiveSnapshot(cmds[seg.i]);
                if(sceneStatsEnabled()){
                    const auto completion=sceneStats.complete(cmds[seg.i][6]);
                    if(completion.report){
                        std::ostringstream line;
                        const U sourceFbp=cmds[seg.i][0]>>5u;
                        const uint64_t frame=uint64_t(cmds[seg.i][4])|
                            (uint64_t(cmds[seg.i][5])<<32u);
                        const auto* all=completion.interval;
                        const auto* source=all?gs_scene::findTarget(*all,sourceFbp):nullptr;
                        auto difference=[](uint64_t total,uint64_t part){return total>=part?total-part:0;};
                        line<<"[gs-scene] interval="<<completion.number
                            <<" frame="<<frame<<" source_fbp="<<sourceFbp;
                        if(all){
                            const auto& totalCounts=all->counts;
                            line<<" tri_in="<<totalCounts.trianglesIn
                                <<" tri_ok="<<totalCounts.trianglesAccepted
                                <<" tri_scissor_drop="<<totalCounts.trianglesScissorDropped
                                <<" tri_tex_in="<<totalCounts.texturedTrianglesIn
                                <<" tri_tex_ok="<<totalCounts.texturedTrianglesAccepted;
                        }
                        if(source||(all&&!all->targetOverflow)){
                            const gs_scene::Counts emptyCounts{};
                            const auto& sourceCounts=source?source->counts:emptyCounts;
                            line<<" source_tri="<<sourceCounts.trianglesAccepted<<"/"<<sourceCounts.trianglesIn
                                <<" source_tri_drop="<<sourceCounts.trianglesScissorDropped
                                <<" source_tri_tex="<<sourceCounts.texturedTrianglesAccepted
                                    <<"/"<<sourceCounts.texturedTrianglesIn
                                <<" other_tri="<<difference(all->counts.trianglesAccepted,sourceCounts.trianglesAccepted)
                                <<"/"<<difference(all->counts.trianglesIn,sourceCounts.trianglesIn)
                                <<" source_sprites="<<sourceCounts.spritesAccepted<<"/"<<sourceCounts.spritesIn
                                <<" source_sprites_drop="<<sourceCounts.spritesScissorDropped
                                <<" other_sprites="<<difference(all->counts.spritesAccepted,sourceCounts.spritesAccepted)
                                <<"/"<<difference(all->counts.spritesIn,sourceCounts.spritesIn)
                                <<" source_tex_bases="<<(source?source->textureBaseCount:0);
                            if(source&&source->textureBaseOverflow)line<<" source_tex_overflow=1";
                            if(source&&source->groupOverflow)line<<" groups_overflow=1";
                            line<<" source_abe="<<sourceCounts.alphaBlend
                                <<" source_atest="<<sourceCounts.alphaTest
                                <<" source_zte="<<sourceCounts.depthTestEnabled
                                <<" source_z="<<sourceCounts.depthTest[0]<<","<<sourceCounts.depthTest[1]
                                    <<","<<sourceCounts.depthTest[2]<<","<<sourceCounts.depthTest[3]
                                <<" source_zmask="<<sourceCounts.depthMasked
                                <<" source_fog="<<sourceCounts.fogOn<<"/"<<sourceCounts.fogOff;
                            if(source)for(const auto& group:source->groups)if(group.used)
                                line<<" group{tbp="<<group.textureBase<<" n="<<group.count
                                    <<" test="<<group.test<<" zpsm="<<group.depthPsm
                                    <<" ztst="<<group.depthTest<<" zmask="<<group.depthMasked
                                    <<" box="<<group.minX<<","<<group.minY<<"-"<<group.maxX<<","<<group.maxY<<"}";
                        }else{
                            line<<" source_target=untracked";
                        }
                        if(all&&all->targetOverflow)line<<" target_overflow=1";
                        if(!all)line<<" interval_overflow=1";
                        line<<" visibility=unknown\n";
                        const std::string output=line.str();
                        std::cerr.write(output.data(),static_cast<std::streamsize>(output.size()));
                    }
                }
                activeProgram=0;
                continue;
            }
            applyUploads(seg.uploadFrom,seg.uploadTo);
            if(pendingSegmentDispatch){
                std::chrono::steady_clock::time_point segbarStarted{};
                if(submitProfileEnabled)segbarStarted=std::chrono::steady_clock::now();
                if(testMode!=5)barrier(0x2000);
                if(submitProfileEnabled)segbarNs+=std::chrono::duration_cast<std::chrono::nanoseconds>(
                    std::chrono::steady_clock::now()-segbarStarted).count();
                ++dispatchBarriers;
                pendingSegmentDispatch=false;
            }
            if(dispatchProfileEnabled())
                for(std::size_t j=seg.i;j<seg.end;++j)dispatchProfile.before(cmds[j],j==seg.i);
            const U origin=seg.minX|(seg.minY<<16);
            const int selectedClass=seg.segmentType==0?0:seg.segmentType==1?(seg.allFast?1:2):3;
            U selected=selectedClass==1?programFast:selectedClass==2?programTri:
                       selectedClass==3?programSprite:program;
            std::chrono::steady_clock::time_point dispatchStarted{};
            if(submitProfileEnabled)dispatchStarted=std::chrono::steady_clock::now();
            useProgram(selected);
            uniform(0,U(seg.i*320u));
            uniform(1,testMode==2?0:U(seg.end-seg.i));
            uniform(2,origin);
            uniform(3,seg.tileInfo);
            uniform(4,seg.tableBase);
            if(testMode!=1&&testMode!=4){
                dispatch((seg.maxX-seg.minX+8)/8,(seg.maxY-seg.minY+8)/8,1);
                dispatchNeedsBufferUpdateBarrier=true;
            }
            if(submitProfileEnabled)dispatchNs+=std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now()-dispatchStarted).count();
            pendingSegmentDispatch=true;
        }
        applyUploads(tailUploadFrom,uploadEvents.size());
        shadow.invalidate(destinations.bits);
        gpuNewerColor&=~uploadedPages;
        gpuNewerDepth&=~uploadedPages;
        gpuNewerColor|=destinationsColor.bits;
        gpuNewerDepth|=destinationsDepth.bits;
        gpuNewer=gpuNewerColor|gpuNewerDepth;
        std::chrono::steady_clock::time_point finalbarStarted{};
        if(submitProfileEnabled)finalbarStarted=std::chrono::steady_clock::now();
        // Host readback issues GL_BUFFER_UPDATE_BARRIER_BIT only when it consumes GPU-owned pages.
        if(testMode!=5)barrier(0x2000);
        if(submitProfileEnabled)finalbarNs+=std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now()-finalbarStarted).count();
        timeQuery.finish();
        syncNs+=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-started).count();
        static const bool errorProfileEnabled=[] {
            const char* value=std::getenv("DRAKENGARD_GS_ERROR_PROFILE");
            return value&&value[0]=='1';
        }();
        static double errorProfileMs{};
        U errorCode;
        if(errorProfileEnabled){
            const auto errorStarted=std::chrono::steady_clock::now();
            errorCode=error();
            errorProfileMs+=std::chrono::duration<double,std::milli>(
                std::chrono::steady_clock::now()-errorStarted).count();
        }else if(checkErrorsEnabled()||periodicErrorCheck)errorCode=error();
        else errorCode=0;
        if(errorCode){
            invalidateStorage();
            throw std::runtime_error("GS GPU GL error "+std::to_string(errorCode));
        }
        if(submitProfileEnabled&&++submitsProfiled==60){
            const uint64_t totalNs=cmdNs+uploadNs+uploadbarNs+dispatchNs+segbarNs+finalbarNs;
            std::cerr<<"[gs-submit-profile] submits="<<submitsProfiled
                <<" cmd_ms="<<cmdNs*1e-6<<" upload_ms="<<uploadNs*1e-6
                <<" uploadbar_ms="<<uploadbarNs*1e-6<<" dispatch_ms="<<dispatchNs*1e-6
                <<" segbar_ms="<<segbarNs*1e-6<<" finalbar_ms="<<finalbarNs*1e-6
                <<" error_ms="<<(errorProfileEnabled?errorProfileMs-profileErrorReportedMs:0.0)
                <<" total_ms="<<totalNs*1e-6<<std::endl;
            submitsProfiled=cmdNs=uploadNs=uploadbarNs=dispatchNs=segbarNs=finalbarNs=0;
            profileErrorReportedMs=errorProfileMs;
        }
        static U n=0;
        if(dispatchProfileEnabled() && (n<3||(n+1)%256==0))
            std::cerr<<"[gs-dispatch-profile] read_read_only="<<dispatchProfile.readOnly
                <<" raw="<<dispatchProfile.raw<<" war="<<dispatchProfile.war
                <<" waw="<<dispatchProfile.waw<<std::endl;
        if(++n<=3||n%256==0)std::cerr<<"[gs-gpu] flush="<<n<<" draws="<<drawCount
            <<" uploaded="<<writes<<" downloaded="<<reads<<" upload_calls="<<uploadCalls
            <<" readback_calls="<<readbackCalls<<" dispatch_barriers="<<dispatchBarriers
            <<" submit_ms="<<syncNs*1e-6<<" error_ms="<<errorProfileMs<<std::endl;
        if(capturePerf)
            perfGpuRecordSubmit(std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now()-perfSubmitStarted).count(),
                drawCount-perfDrawStart,dispatchBarriers-perfBarrierStart);
        if(cmdStatsEnabled&&cmdStats.submits==256){
            std::cerr<<"[gs-gpu-cmdstats] submits="<<cmdStats.submits
                <<" cmds="<<cmdStats.cmds<<" fastCmds="<<cmdStats.fastCmds<<" generalCmds="<<cmdStats.generalCmds
                <<" fastSegments="<<cmdStats.fastSegments<<" generalSegments="<<cmdStats.generalSegments
                <<" segs="<<cmdStats.segs<<" maxSeg="<<cmdStats.maxSeg
                 <<" segCmdEvals="<<cmdStats.segCmdEvals<<" maxSegEvals="<<cmdStats.maxSegEvals
                 <<" dispPixels="<<cmdStats.dispPixels
                 <<" cmdRoundedPixels="<<cmdStats.cmdRoundedPixels
                 <<" avgSegPixels="<<(cmdStats.segs?double(cmdStats.dispPixels)/cmdStats.segs:0.0)
                <<" maxSegW="<<cmdStats.maxSegW<<" maxSegH="<<cmdStats.maxSegH
                <<" hugeBboxCmds="<<cmdStats.hugeBboxCmds
                <<" maxBoxX="<<cmdStats.maxBboxX1<<" maxBoxY="<<cmdStats.maxBboxY1
                <<" clsGeneral="<<cmdStats.clsGeneral<<" clsOpaque="<<cmdStats.clsOpaque
                <<" clsTri="<<cmdStats.clsTri<<" clsSprite="<<cmdStats.clsSprite
                <<" splitUpload="<<cmdStats.splitUpload<<" splitTexture="<<cmdStats.splitTexture
                <<" splitTarget="<<cmdStats.splitTarget<<" splitAlias="<<cmdStats.splitAlias
                <<" splitClass="<<cmdStats.splitClass
                <<" splitWork="<<cmdStats.splitWork
                <<" uploadsApplied="<<cmdStats.uploadsApplied<<" uploadsHoisted="<<cmdStats.uploadsHoisted
                <<" conflictFbRead="<<cmdStats.conflictFbRead<<" conflictFbWrite="<<cmdStats.conflictFbWrite
                <<" conflictDepthRead="<<cmdStats.conflictDepthRead<<" conflictDepthWrite="<<cmdStats.conflictDepthWrite
                <<" conflictTexRead="<<cmdStats.conflictTexRead
                <<" typ0="<<cmdStats.typ0<<" typ12="<<cmdStats.typ12<<" typ35="<<cmdStats.typ35
                <<" typ6="<<cmdStats.typ6<<" typOther="<<cmdStats.typOther
                <<" abe="<<cmdStats.abe<<" atest="<<cmdStats.atest<<" date="<<cmdStats.date
                <<" fbmsk="<<cmdStats.fbmsk<<" tme="<<cmdStats.tme
                <<" fp0="<<cmdStats.fp0<<" fp1="<<cmdStats.fp1<<" fp2="<<cmdStats.fp2
                <<" fp10="<<cmdStats.fp10<<" fpOther="<<cmdStats.fpOther
                <<" z48="<<cmdStats.z48<<" z49="<<cmdStats.z49<<" z50="<<cmdStats.z50
                <<" z58="<<cmdStats.z58<<" zOther="<<cmdStats.zOther<<std::endl;
            cmdStats={};
        }
    }
};
inline Device*& gpuDeviceSlot() { static Device* device{}; return device; }
inline Device* gpuDeviceIfCreated() noexcept { return gpuDeviceSlot(); }
inline Device& gpuDevice() {
    Device*& slot=gpuDeviceSlot();
    if(!slot) slot=new Device();
    return *slot;
}
inline bool queueProgressiveSnapshot(uint64_t frame,U sourceFbp,U sourceFbw,U width,U height) {
    if(sourceFbp>=512u||!sourceFbw||!width||!height||width>640u||height>512u)
        return false;
    pendingFootprint.rectangle(sourceFbp*32u,sourceFbw,0u,0u,0u,width-1u,height-1u);
    Command marker{};
    marker[0]=sourceFbp<<5u;
    marker[1]=sourceFbw;
    marker[2]=width;
    marker[3]=height;
    marker[4]=U(frame);
    marker[5]=U(frame>>32u);
    if(sceneStatsEnabled())marker[6]=sceneStats.freeze();
    else marker[6]=gs_scene::noRecord;
    marker[27]=kProgressiveSnapshotMarker;
    cmds.push_back(marker);
    if (gsGeometryCapture.takePairedRequest()) {
        gsGpuCapture.requestAtMarker(cmds.size()-1);
        gsGeometryCapture.request();
    }
    return true;
}
}
inline void gpuDiscard() noexcept {
    gpu_detail::cmds.clear();
    gpu_detail::sceneStats.reset();
    gpu_detail::pendingFootprint.bits.reset();
    gpu_detail::pendingWriteFootprint.bits.reset();
    gpu_detail::vram=nullptr;
    if(auto* device=gpu_detail::gpuDeviceIfCreated()) device->invalidateStorage();
}
inline void gpuFlush(){
    if(gpu_detail::cmds.empty()&&
       (!gpu_detail::gpuDeviceIfCreated()||gpu_detail::gpuDeviceIfCreated()->uploadEvents.empty()))return;
    const drakengard::GsCpuPhaseScope cpuFlush(drakengard::GsCpuPhase::GpuFlush);
    gpu_detail::gpuLastFlushNs=gpu_detail::gpuClockNs();
    static const bool profileEnabled=[] {
        const char* value=std::getenv("DRAKENGARD_GS_FLUSH2_PROFILE");
        return value&&value[0]=='1';
    }();
    if(!profileEnabled){
        try {
            runGpuTask([&]{ gpu_detail::gpuDevice().submit(); });
        } catch(...) {
            gpu_detail::cmds.clear();
            gpu_detail::sceneStats.reset();
            gpu_detail::pendingFootprint.bits.reset();
            gpu_detail::pendingWriteFootprint.bits.reset();
            throw;
        }
    }else{
        using Clock=std::chrono::steady_clock;
        Clock::time_point t0{};
        static uint64_t calls{},submitNs{},totalNs{};
        auto record=[&](Clock::time_point t3){
            const auto elapsed=std::chrono::duration_cast<std::chrono::nanoseconds>(t3-t0).count();
            ++calls;
            submitNs+=elapsed;
            totalNs+=elapsed;
            if(calls==60){
                try {
                    std::cerr<<"[gs-flush2-profile] calls="<<calls
                        <<" ctor_ms=0 submit_ms="<<submitNs*1e-6
                        <<" dtor_ms=0 total_ms="<<totalNs*1e-6<<std::endl;
                } catch(...) {}
                calls=submitNs=totalNs=0;
            }
        };
        t0=Clock::now();
        try {
            runGpuTask([&]{ gpu_detail::gpuDevice().submit(); });
        } catch(...) {
            gpu_detail::cmds.clear();
            gpu_detail::sceneStats.reset();
            gpu_detail::pendingFootprint.bits.reset();
            gpu_detail::pendingWriteFootprint.bits.reset();
            record(Clock::now());
            throw;
        }
        record(Clock::now());
    }
    gpu_detail::cmds.clear();
    gpu_detail::pendingFootprint.bits.reset();
    gpu_detail::pendingWriteFootprint.bits.reset();
    if(auto* device=gpu_detail::gpuDeviceIfCreated()){
        device->uploadEvents.clear();
        device->stagedUploadBytes=0;
    }
}
template<class Lookup> void gpuDraw(const GSPrimitiveBatch& batch,uint8_t* ram,uint32_t bytes,Lookup lookup,const uint32_t* palette=nullptr) {
    const drakengard::GsFeTimeScope feDraw(drakengard::GsFeCat::GpuDraw);
    const drakengard::GsCpuPhaseScope cpuDraw(drakengard::GsCpuPhase::GpuDraw);
    using namespace gpu_detail;
    if(bytes<Device::size)throw std::runtime_error("GPU requires 4 MiB GS memory");
    if(vram!=ram||cmds.size()>=2048)gpuFlush();
    if(vram!=ram){
        if(auto* device=gpuDeviceIfCreated()) device->invalidateStorage();
    }
    vram=ram;
    if(sceneStatsEnabled())sceneStats.observeBacking(ram);
    const auto& s=batch.state;const auto& a=s.context;const auto& t=a.tex0;
    const drakengard::GsCpuPhaseScope cpuBuild(drakengard::GsCpuPhase::GpuCommandBuild);
    Command& c=cmds.emplace_back();
    c[2]=a.frame.fbp*32;c[3]=std::max<U>(a.frame.fbw,1);c[4]=a.frame.psm;c[5]=a.frame.fbmsk;
    c[6]=a.zbuf.zbp*32;c[7]=a.zbuf.psm|48;c[8]=a.test;c[9]=a.alpha&255;c[10]=(a.alpha>>32)&255;c[11]=a.zbuf.zmask;
    c[12]=t.tbp0;c[13]=t.tbw;c[14]=t.psm;c[15]=s.textureWidth;c[16]=s.textureHeight;
    c[17]=a.clamp&15;for(int j=0;j<4;j++)c[18+j]=(a.clamp>>(4+10*j))&1023;
    c[22]=s.texa.ta0;c[23]=s.texa.ta1;c[24]=s.texa.aem;c[25]=s.linearFilter;
    c[26]=s.prim.tme|(s.prim.abe<<1)|(s.pabe<<2)|((s.colclamp&1)<<3)|((a.fba&1)<<4)|(s.prim.iip<<5)|(s.prim.fge<<6);
    c[27]=U(s.prim.type);c[28]=t.tfx|(t.tcc<<2);c[29]=s.fogR|(s.fogG<<8)|(s.fogB<<16);
    int l=4096,r=-4096,top=4096,bottom=-4096;
    for(U j=0;j<batch.vertexCount&&j<3;j++){
        auto& v=batch.vertices[j];U i=32+8*j;
        float x=v.x-float(a.xyoffset.ofx>>4),y=v.y-float(a.xyoffset.ofy>>4);
        if(c[27]==6){
            x=std::ceil(v.x-float(a.xyoffset.ofx)/16.f);
            y=std::ceil(v.y-float(a.xyoffset.ofy)/16.f);
        }else if(c[27]==0||c[27]==1||c[27]==2){
            x=float(int(std::trunc(v.x))-int(a.xyoffset.ofx>>4));
            y=float(int(std::trunc(v.y))-int(a.xyoffset.ofy>>4));
        }
        if(c[27]==6){
            int ix=int(x),iy=int(y);
            l=std::min(l,ix);top=std::min(top,iy);r=std::max(r,ix);bottom=std::max(bottom,iy);
        }else{
            l=std::min(l,int(std::floor(x)));top=std::min(top,int(std::floor(y)));
            r=std::max(r,int(std::ceil(x)));bottom=std::max(bottom,int(std::ceil(y)));
        }
        c[i]=std::bit_cast<U>(x);c[i+1]=std::bit_cast<U>(y);c[i+2]=U(v.z);
        c[i+3]=v.r|(v.g<<8)|(v.b<<16)|(U(v.a)<<24);
        float u=v.s*s.textureWidth,w=v.t*s.textureHeight,q=v.q;
        if(s.prim.fst){u=v.u/16.f;w=v.v/16.f;q=1;}
        if(c[27]==6){
            if(s.prim.fst){u=std::floor(u);w=std::floor(w);}
            else{
                float qq=std::abs(q)>1e-8f?q:1.0f;
                u=(v.s/qq)*s.textureWidth;w=(v.t/qq)*s.textureHeight;
            }
        }
        c[i+4]=std::bit_cast<U>(u);c[i+5]=std::bit_cast<U>(w);c[i+6]=std::bit_cast<U>(q);c[i+7]=v.fog;
    }
    // Sprite endpoints are half-open; leave degenerate intervals empty.
    if(c[27]==6){--r;--bottom;}
    l=std::max(l,int(a.scissor.x0));r=std::min(r,int(a.scissor.x1));
    top=std::max(top,int(a.scissor.y0));bottom=std::min(bottom,int(a.scissor.y1));
    const bool clipped=r<l||bottom<top;
    if(sceneStatsEnabled())
        sceneStats.draw(a.frame.fbp,c[27]>=3&&c[27]<=5,c[27]==6,s.prim.tme,
            s.prim.abe,(a.test&1u)!=0,(a.test>>17u)&3u,(a.test&(1u<<16u))!=0,a.zbuf.zmask,
            s.prim.fge,t.tbp0,a.test,a.zbuf.psm,clipped,
            clipped?0u:U(l),clipped?0u:U(top),clipped?0u:U(r),clipped?0u:U(bottom));
    if(clipped){cmds.pop_back();return;}
    c[0]=l;c[1]=top;c[30]=r;c[31]=bottom;
    if(s.prim.tme&&t.psm>=16&&t.psm<48){ const drakengard::GsFeTimeScope feClut(drakengard::GsFeCat::ClutLookup); drakengard::GsFeNotePalettedCmd(); if(palette)std::memcpy(&c[64],palette,256*sizeof(U));else for(U i=0;i<256;i++)c[64+i]=lookup(i); }
    {
        const drakengard::GsCpuPhaseScope cpuFootprint(drakengard::GsCpuPhase::GpuFootprint);
        pendingFootprint.command(c,false,&pendingWriteFootprint);
    }
    static const uint64_t flushIntervalNs=[] {
        const char* value=std::getenv("DRAKENGARD_GS_FLUSH_INTERVAL_US");
        if(!value||!*value)return uint64_t(2000000);
        const long long intervalUs=std::strtoll(value,nullptr,10);
        if(intervalUs<=0)return uint64_t(0);
        const uint64_t us=uint64_t(intervalUs);
        return us>(~uint64_t{} /1000u)?~uint64_t{}:us*1000u;
    }();
    static const std::size_t minCmds=[] {
        const char* value=std::getenv("DRAKENGARD_GS_FLUSH_MIN_CMDS");
        if(!value||!*value)return std::size_t(32);
        return std::max<std::size_t>(1,std::strtoull(value,nullptr,10));
    }();
    static uint64_t drawTicks{};
    const drakengard::GsCpuPhaseScope cpuFlushCheck(drakengard::GsCpuPhase::GpuFlushCheck);
    if(cmds.size()>=2048)gpuFlush();
    else if(flushIntervalNs!=0&&((++drawTicks&7u)==0u)&&cmds.size()>=minCmds){
        const uint64_t now=gpuClockNs();
        if(now>=gpuLastFlushNs&&now-gpuLastFlushNs>=flushIntervalNs)gpuFlush();
    }
}
}
