#pragma once
#include "gs_gpu_context.h"
#include "gs_gpu_shader.h"
#include "gs_cpu_fastpath.h"
#include "gs_gpu_shadow.h"
#include <stdexcept>
#include <string>
#include <chrono>
#include <bitset>
#include <iostream>
#include <cstdlib>

namespace drakengard {
namespace gpu_detail {
using U=uint32_t;
using Command=std::array<U,320>;
inline std::vector<Command> cmds;
inline uint8_t* vram{};
template<class Signature> auto load(const char* name) {
    auto p=gpuProc(name);
    if(!p) throw std::runtime_error(std::string("OpenGL 4.3 function missing: ")+name);
    return reinterpret_cast<Signature*>(p);
}
 // Conservative page footprints used only for CPU/GPU ownership tracking.
 struct Footprint {
    std::bitset<512> bits;
    void rectangle(U base,U bw,U p,U x0,U y0,U x1,U y1) {
        if(x1<x0||y1<y0)return;
        U w=64,h=32;
        switch(p) {
        case 0: case 1: case 27: case 36: case 44: case 48: case 49: break;
        case 2: case 10: case 50: case 58: h=64;break;
        case 19: w=128;h=64;break;
        case 20: w=128;h=128;break;
        default: bits.set();return;
        }
        // The base is in 256-byte blocks. A non-page-aligned base can
        // carry into the next page. Include that page for every span.
        const uint64_t pitch=uint64_t(bw)*64/w;
        const uint64_t rows=uint64_t(y1/h)-y0/h+1;
        const uint64_t cols=uint64_t(x1/w)-x0/w+1;
        if(rows>512||cols>=512){bits.set();return;}
        for(uint64_t row=y0/h;row<=y1/h;row++){
            uint64_t first=(base>>5)+row*pitch+x0/w;
            for(uint64_t col=0;col<cols+((base&31u)?1u:0u);col++)
                bits.set((first+col)&511u);
        }
    }
    void command(const Command& c,bool dispatchOnly=false) {
        rectangle(c[2],c[3],c[4],c[0],c[1],c[30],c[31]);
        // writePixel reads depth only for ZTST 2/3 and writes it only
        // when ZMSK is zero. Keep depth in the CPU ownership footprint.
        if(!dispatchOnly||!c[11]||((c[8]>>17)&3u)>=2u)
            rectangle(c[6],c[3],c[7],c[0],c[1],c[30],c[31]);
        if(c[26]&1u) {
            if(!c[15]||!c[16]){bits.set();return;}
            U x=(c[17]&3u)>=2u?1023u:c[15]-1;
            U y=((c[17]>>2)&3u)>=2u?1023u:c[16]-1;
            rectangle(c[12],c[13],c[14],0,0,x,y);
        }
    }
 };
 inline Footprint pendingFootprint;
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
 // Commands with disjoint GS pages can execute without a shader-storage
 // barrier between them. Track all accesses since the last barrier.
 struct DispatchHazards {
    std::bitset<512> accessed;
    bool before(const Command& c) {
        Footprint current;
        current.command(c,true);
        bool conflict=(accessed & current.bits).any();
        if(conflict)accessed.reset();
        accessed|=current.bits;
        return conflict;
    }
 };
 struct Device {
    static constexpr U ssbo=0x90d2, size=4194304;
    U program{},buffers[3]{};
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
        auto s=load<U(U)>("glCreateShader")(0x91b9);
        const char* text=shader;
        load<void(U,int,const char**,const int*)>("glShaderSource")(s,1,&text,nullptr);
        load<void(U)>("glCompileShader")(s);check(s,false);
        program=load<U()>("glCreateProgram")();
        load<void(U,U)>("glAttachShader")(program,s);
        load<void(U)>("glLinkProgram")(program);check(program,true);
        load<void(U)>("glDeleteShader")(s);
        load<void(int,U*)>("glGenBuffers")(3,buffers);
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
            const U p=c[14];
            bool indexed=p==19||p==20;
            U w=indexed?128:64;
            U h=p==20?128:(p==19||((p<16||p>=48)&&(p&2)))?64:32;
            // Region clamp/repeat bounds may exceed the nominal texture size.
            // Zero extents can yield invalid negative coordinates, so cover all.
            if(!c[15]||!c[16]){bits.set();return;}
            U x=(c[17]&2)?1023:c[15]-1;
            U y=(c[17]&8)?1023:c[16]-1;
            U pages=(y/h)*(c[13]*64/w)+x/w+1;
            range(c[12]>>5,pages+((c[12]&31)?1:0));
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
    static bool shadowRequested() {
        const char* value=std::getenv("DRAKENGARD_GS_SHADOW_UPLOAD");
        return value && value[0]=='1';
    }
    GpuUploadShadow shadow{shadowRequested()};
    void submit(){
        auto started=std::chrono::steady_clock::now();
        Pages sources,destinations;
        for(auto& c:cmds){
            destinations.surface(c,c[2],c[4]);
            if(!c[11])destinations.surface(c,c[6],c[7]);
            if(c[11]&&((c[8]>>17)&3)>=2)sources.surface(c,c[6],c[7]);
            if(c[26]&1)sources.texture(c);
        }
        if(ownershipProfileEnabled())ownershipProfile.submitted(destinations.bits);
        sources.bits|=destinations.bits;
        drawCount+=cmds.size();
        select(program);
        bind(ssbo,buffers[0]);
        if(!writes){shadow.invalidateAll();allocate(ssbo,size,nullptr,0x88e8);}
        Pages uploads;
        uploads.bits=shadow.changed(sources.bits,vram);
        writes+=uploads.each([&](U pos,U len){
            ++uploadCalls;update(ssbo,pos,len,vram+pos);
            shadow.record(pos,len,vram);
        },1);
        bind(ssbo,buffers[1]);allocate(ssbo,cmds.size()*sizeof(Command),cmds.data(),0x88e0);
        static auto base=load<void(U,U,U)>("glBindBufferBase");
        for(U i=0;i<3;i++)base(ssbo,i,buffers[i]);
        U start=0;
        DispatchHazards hazards;
        for(auto& c:cmds){
            if(hazards.before(c)){barrier(0x2000);++dispatchBarriers;}
            uniform(0,start);
            dispatch((c[30]-c[0]+8)/8,(c[31]-c[1]+8)/8,1);
            start+=c.size();
        }
        shadow.invalidate(destinations.bits);
        barrier(0x2200);
        bind(ssbo,buffers[0]);
        reads+=destinations.each([&](U pos,U len){
            ++readbackCalls;read(ssbo,pos,len,vram+pos);
            shadow.record(pos,len,vram);
        });
        syncNs+=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-started).count();
        if(auto e=error()){
            shadow.invalidateAll();
            throw std::runtime_error("GS GPU GL error "+std::to_string(e));
        }
        static U n=0;
        if(++n<=3||n%256==0)std::cerr<<"[gs-gpu] flush="<<n<<" draws="<<drawCount
            <<" uploaded="<<writes<<" downloaded="<<reads<<" upload_calls="<<uploadCalls
            <<" readback_calls="<<readbackCalls<<" dispatch_barriers="<<dispatchBarriers
            <<" submit_ms="<<syncNs*1e-6<<std::endl;
    }
};
}
inline void gpuDiscard() noexcept {
    gpu_detail::cmds.clear();
    gpu_detail::pendingFootprint.bits.reset();
    gpu_detail::vram=nullptr;
}
inline void gpuFlush(){
    if(gpu_detail::cmds.empty())return;
    GpuContextScope scope;
    static gpu_detail::Device gpu;
    gpu.submit();
    gpu_detail::cmds.clear();
    gpu_detail::pendingFootprint.bits.reset();
}
template<class Lookup> void gpuDraw(const GSPrimitiveBatch& batch,uint8_t* ram,uint32_t bytes,Lookup lookup) {
    using namespace gpu_detail;
    if(bytes<Device::size)throw std::runtime_error("GPU requires 4 MiB GS memory");
    if(vram!=ram||cmds.size()>=2048)gpuFlush();
    vram=ram;
    const auto& s=batch.state;const auto& a=s.context;const auto& t=a.tex0;
    Command c{};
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
        if(c[27]==6||!c[27]){x=std::trunc(v.x)-float(a.xyoffset.ofx>>4);y=std::trunc(v.y)-float(a.xyoffset.ofy>>4);}
        l=std::min(l,int(std::floor(x)));top=std::min(top,int(std::floor(y)));
        r=std::max(r,int(std::ceil(x)));bottom=std::max(bottom,int(std::ceil(y)));
        c[i]=std::bit_cast<U>(x);c[i+1]=std::bit_cast<U>(y);c[i+2]=U(v.z);
        c[i+3]=v.r|(v.g<<8)|(v.b<<16)|(U(v.a)<<24);
        float u=v.s*s.textureWidth,w=v.t*s.textureHeight,q=v.q;
        if(s.prim.fst){u=v.u/16.f;w=v.v/16.f;q=1;}
        if(c[27]==6){
            u/=std::max(std::abs(q),1e-7f);w/=std::max(std::abs(q),1e-7f);
            if(s.prim.fst){u=std::floor(u);w=std::floor(w);}
        }
        c[i+4]=std::bit_cast<U>(u);c[i+5]=std::bit_cast<U>(w);c[i+6]=std::bit_cast<U>(q);c[i+7]=v.fog;
    }
    if(c[27]==6){r=std::max(l,r-1);bottom=std::max(top,bottom-1);}
    l=std::max(l,int(a.scissor.x0));r=std::min(r,int(a.scissor.x1));
    top=std::max(top,int(a.scissor.y0));bottom=std::min(bottom,int(a.scissor.y1));
    if(r<l||bottom<top)return;
    c[0]=l;c[1]=top;c[30]=r;c[31]=bottom;
    if(s.prim.tme&&t.psm>=16&&t.psm<48)for(U i=0;i<256;i++)c[64+i]=lookup(i);
    cmds.push_back(c);
    pendingFootprint.command(c);
}
}
