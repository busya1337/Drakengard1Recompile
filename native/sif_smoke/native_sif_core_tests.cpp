#include "native_sif_core.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
void require(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }
struct Sink : drakengard::NativeSifSink {
    std::vector<uint8_t> ee=std::vector<uint8_t>(drakengard::NativeSifCore::EeRamSize);
    std::vector<uint8_t> iop=std::vector<uint8_t>(drakengard::NativeSifCore::IopRamSize);
    unsigned deliveries{},arms{},readIopCalls{},writeEeCalls{}; uint32_t lastDst{},lastSrc{},lastSize{}; bool chain{};
    std::vector<uint8_t> chainBytes;
    bool readEe(uint32_t a,uint8_t* p,size_t n) override { if(a>ee.size()||n>ee.size()-a)return false; std::memcpy(p,ee.data()+a,n);return true; }
    bool writeEe(uint32_t a,const uint8_t* p,size_t n) override { ++writeEeCalls; if(a>ee.size()||n>ee.size()-a)return false; std::memcpy(ee.data()+a,p,n);return true; }
    bool readIop(uint32_t a,uint8_t* p,size_t n) override { ++readIopCalls; if(a>iop.size()||n>iop.size()-a)return false; std::memcpy(p,iop.data()+a,n);return true; }
    bool writeIop(uint32_t a,const uint8_t* p,size_t n) override { if(a>iop.size()||n>iop.size()-a)return false; std::memcpy(iop.data()+a,p,n);return true; }
    void deliverEeToIopDma(uint32_t d,uint32_t src,uint32_t n,bool c) override {
        ++deliveries;lastDst=d;lastSrc=src;lastSize=n;chain=c;
        if(c) { require(d==0x1e340,"chain command destination"); chainBytes.insert(chainBytes.end(),ee.begin()+src,ee.begin()+src+n); }
        else require(std::equal(ee.begin()+src,ee.begin()+src+n,iop.begin()+d),"SetDma callback before IOP copy");
    }
    void notifySif0ReceiveArmed(bool b) override { arms += b ? 1 : 100; }
};
void put(Sink& s,uint32_t a,uint32_t v) { for(unsigned i=0;i<4;i++)s.ee[a+i]=uint8_t(v>>(i*8)); }
uint32_t get(drakengard::NativeSifCore& c,uint32_t a) { uint32_t v=0;require(c.read(a,v),"read");return v; }
void descriptor(Sink& s,uint32_t a,uint32_t src,uint32_t dst,uint32_t n,uint32_t attr=0) { put(s,a,src);put(s,a+4,dst);put(s,a+8,n);put(s,a+12,attr); }
void tag(Sink& s,uint32_t a,uint32_t id,uint32_t qwc,uint32_t addr) { put(s,a,(id<<28)|qwc);put(s,a+4,addr);put(s,a+8,0);put(s,a+12,0); }
struct ChannelBackend : drakengard::SifBackend {
    std::vector<uint8_t> iop=std::vector<uint8_t>(2u*1024u*1024u);
    std::array<uint8_t,8192> ee{};
    bool readIop(uint32_t a,void* p,size_t n) override { if(a+n>iop.size())return false;std::memcpy(p,iop.data()+a,n);return true; }
    bool readEe(uint32_t a,void* p,size_t n) override { if(a+n>ee.size())return false;std::memcpy(p,ee.data()+a,n);return true; }
    bool validEe(uint32_t a,size_t n) override { return a<=ee.size()&&n<=ee.size()-a; }
    void writeEe(uint32_t a,const void* p,size_t n) override { std::memcpy(ee.data()+a,p,n); }
    void replyEe(uint32_t a,const void* p,size_t n,bool) override { writeEe(a,p,n); }
    drakengard::SifServer bind(uint32_t) override { return {}; }
    void rebootIop(std::string_view,uint32_t) override {}
    bool call(const drakengard::SifServer&,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t) override { return false; }
};
}
int main() try {
    using drakengard::NativeSifCore;
    Sink s; NativeSifCore c; uint32_t prev=0;
    require(get(c,0x1000f230)==0 && get(c,0x1000f210)==0x1e340,"reset mapping");
    require(c.getReg(0x80000000,prev)&&prev==0x1e340,"initial SIF_SYSREG_SUBADDR");
    c.markCommandReceiverReady(); c.markIopBootReady();
    require(get(c,0x1000f230)==0x60000 && get(c,0x1000f210)==0x1e340&&c.getReg(0x80000000,prev)&&prev==0x1e340,"SMFLAG publication");
    require(c.setReg(4,0x10000,prev)&&prev==0x70000&&get(c,0x1000f230)==0x70000,"BIOS SetReg(4) W1S and new-value return");
    c.reset();
    require(c.setReg(4,0x40000,prev)&&prev==0x40000,"SifIopReset SetReg(4) BOOTEND");
    require(c.setReg(4,0x10000,prev)&&prev==0x50000,"SifIopReset SetReg(4) SIFINIT");
    require(c.setReg(4,0x20000,prev)&&prev==0x70000&&c.getReg(4,prev)&&prev==0x70000&&
            (prev&0x40000),"SifIopSync retains BOOTEND after three W1S writes");
    c.reset(); c.markCommandReceiverReady(); c.markIopBootReady();
    require(c.write(0x1000f230,0x40000,s)&&get(c,0x1000f230)==0x60000&&c.getReg(4,prev)&&prev==0x60000,"F230 W1S preserves published bits");
    require(c.write(0x1000f230,0x20000,s)&&get(c,0x1000f230)==0x60000,"F230 W1S accumulated status");
    require(c.setReg(1,0x1234,prev)&&prev==0x1234&&c.getReg(1,prev)&&prev==0x1234&&get(c,0x1000f200)==0x1234,"SetReg(1)");
    require(c.setReg(3,0x5678,prev)&&prev==0x5678&&c.getReg(3,prev)&&prev==0x5678&&get(c,0x1000f220)==0x5678,"SetReg(3) W1S");
    require(c.write(0x1000f220,0x10,s)&&c.write(0x1000f220,0x2,s)&&
            get(c,0x1000f220)==0x567a,"F220 W1S accumulated status");
    require(c.getReg(2,prev)&&prev==0x1e340&&c.setReg(2,0x999,prev)&&prev==0x999&&
            c.getReg(2,prev)&&prev==0x1e340&&c.getReg(0x80000002,prev)&&prev==0x999,
            "BIOS asymmetry: GetReg(2) is F210, SetReg(2) is swRegs[2]");
    require(c.setReg(0x80000000,0x5555,prev)&&prev==0x5555&&c.getReg(0x80000000,prev)&&prev==0x5555,"software register zero");
    require(c.setReg(0x8000001f,0x1f,prev)&&prev==0x1f&&c.getReg(0x8000001f,prev)&&prev==0x1f&&
            !c.getReg(0x80000020,prev),"software register table bounds");
    for(uint32_t n=1;n<=4;n++){uint32_t v;require(c.getReg(n,v),"kernel GetReg");}
    require(c.getReg(5,prev),"GetReg software fallback for low index");
    c.write(0x1000c000,0x184,s); c.write(0x1000c020,99,s); c.stopSif0(s);
    require(get(c,0x1000c000)==0&&get(c,0x1000c020)==0,"stop SIF0");
    for (uint32_t i=0;i<4;i++) require(c.write(0x1000c440+i*4,0xabc000+i,s),"write distinct DMA offsets");
    for (uint32_t i=0;i<4;i++) require(get(c,0x1000c440+i*4)==0xabc000+i,"DMA offset alias");
    uint32_t oldChcr=get(c,0x1000c400);
    require(c.contains(0x1000c400)&&!c.write(0x1000c400,0x101,s)&&get(c,0x1000c400)==oldChcr&&!c.lastError().empty(),"rejected channel mode state");
    uint32_t oldIop=get(c,0x1000f210);
    require(c.contains(0x1000f210)&&!c.write(0x1000f210,NativeSifCore::IopRamSize,s)&&get(c,0x1000f210)==oldIop&&!c.lastError().empty(),"rejected IOP address state");
    descriptor(s,0x100,0x1000,0x1e340,16); descriptor(s,0x110,0x1100,0x300,64);
    for(unsigned i=0;i<16;i++)s.ee[0x1000+i]=uint8_t(i+1);
    auto one=c.setDma(0x100,2,s); require(one&&c.dmaStat(one)==-1&&s.deliveries==2&&s.iop[0x1e340]==1,"SetDma EE-to-IOP");
    descriptor(s,0x120,0x500,0x200000,16); for(unsigned i=0;i<16;i++)s.iop[0x500+i]=uint8_t(90+i);
    auto two=c.setDma(0x120,1,s);require(two&&two!=one&&s.ee[0x200000]==90,"SetDma IOP-to-EE");
    for(unsigned i=0;i<16;i++)s.iop[0x500+i]=uint8_t(120+i);
    descriptor(s,0x150,0x500,0x1800,16,1);
    auto overlapIopToEe=c.setDma(0x150,1,s);
    require(overlapIopToEe&&s.ee[0x1800]==120,"attr bit selects overlapping IOP-to-EE");
    for(unsigned i=0;i<16;i++)s.ee[0x1800+i]=uint8_t(150+i);
    descriptor(s,0x160,0x1800,0x500,16,0);
    auto overlapEeToIop=c.setDma(0x160,1,s);
    require(overlapEeToIop&&s.iop[0x500]==150,"attr bit selects overlapping EE-to-IOP");
    descriptor(s,0x170,0x500,0x1800,16,1);
    descriptor(s,0x180,0x1ffff0,0x200000,32,1);
    const auto readsBeforeInvalid=s.readIopCalls, writesBeforeInvalid=s.writeEeCalls, callbacksBeforeInvalid=s.deliveries;
    require(!c.setDma(0x170,2,s)&&!c.lastError().empty()&&s.readIopCalls==readsBeforeInvalid&&
            s.writeEeCalls==writesBeforeInvalid&&s.deliveries==callbacksBeforeInvalid,
            "cross-boundary IOP source rejected atomically");
    descriptor(s,0x190,0x1fffe0,0x200000,32,1);
    for(unsigned i=0;i<32;i++)s.iop[0x1fffe0+i]=uint8_t(i+7);
    require(c.setDma(0x190,1,s)&&s.ee[0x200000]==7&&s.ee[0x20001f]==38,
            "IOP source ending exactly at RAM boundary");
    descriptor(s,0x130,0x1000,0x1e340,0); auto beforeZero=s.deliveries;
    require(c.setDma(0x130,1,s)&&s.deliveries==beforeZero,"zero-size descriptor skipped");
    descriptor(s,0x140,0x1fffff0,0x1e340,64); auto deliveries=s.deliveries;
    require(!c.setDma(0x140,1,s)&&s.deliveries==deliveries&&!c.lastError().empty(),"atomic invalid DMA");
    require(!c.setDma(0x100,0,s)&&!c.setDma(0x102,1,s)&&!c.setDma(0x100,33,s),"DMA list validation");
    require(c.setDChain(s)==1&&get(c,0x1000c000)==0x184&&s.arms>0,"SIF0 arm");
    c.write(0x1000f590,0x10000,s);require(get(c,0x1000f520)==0x10000,"DMAE alias");
    c.write(0x1000f590,0,s);
    // REF -> CNT -> NEXT (nonlinear jump) -> END.
    tag(s,0x5000,3,1,0x6000); tag(s,0x5010,1,1,0);
    tag(s,0x5030,2,1,0x5100); tag(s,0x5100,7,1,0);
    for(unsigned i=0;i<16;i++){s.ee[0x6000+i]=uint8_t(i+1);s.ee[0x5020+i]=uint8_t(i+17);s.ee[0x5040+i]=uint8_t(i+33);s.ee[0x5110+i]=uint8_t(i+49);}
    s.chainBytes.clear(); c.write(0x1000c430,0x5000,s);
    require(c.write(0x1000c400,0x184,s)&&c.takeSif1Completion()&&s.chainBytes.size()==64,"REF/CNT/NEXT/END chain");
    for(unsigned i=0;i<64;i++) require(s.chainBytes[i]==uint8_t(i+1),"chain payload order");
    require(get(c,0x1000c430)==0x5110&&get(c,0x1000c410)==0x5120&&get(c,0x1000c420)==0&&get(c,0x1000c400)==0x84,"chain completion registers");
    require(!c.takeSif1Completion(),"one-shot SIF1 latch");
    // REFE payload follows an earlier REF payload.
    tag(s,0x5200,3,1,0x6200); tag(s,0x5210,0,1,0x6210);
    for(unsigned i=0;i<16;i++){s.ee[0x6200+i]=uint8_t(70+i);s.ee[0x6210+i]=uint8_t(86+i);}
    s.chainBytes.clear(); c.write(0x1000c410,0x777,s); c.write(0x1000c430,0x5200,s);
    require(c.write(0x1000c400,0x184,s)&&c.takeSif1Completion()&&s.chainBytes.size()==32&&
            get(c,0x1000c430)==0x5220&&get(c,0x1000c410)==0x6220,"REF/REFE chain");
    for(unsigned i=0;i<32;i++) require(s.chainBytes[i]==uint8_t(70+i),"REFE payload order");
    // A zero-QWC REF contributes no callback; END still completes.
    tag(s,0x5300,3,0,0x6300);tag(s,0x5310,7,0,0);
    s.chainBytes.clear(); auto beforeEmpty=s.deliveries;
    c.write(0x1000c430,0x5300,s);
    require(c.write(0x1000c400,0x184,s)&&c.takeSif1Completion()&&s.deliveries==beforeEmpty,"zero-QWC REF then END");
    // A suspended STR remains pending and resumes when DMAE is unsuspended.
    tag(s,0x5400,7,1,0); for(unsigned i=0;i<16;i++)s.ee[0x5410+i]=uint8_t(200+i);
    c.write(0x1000c430,0x5400,s); auto beforeSuspend=s.deliveries;
    require(c.write(0x1000f590,0x10000,s)&&c.write(0x1000c400,0x184,s)&&
            (get(c,0x1000c400)&0x100)&&s.deliveries==beforeSuspend,"SIF1 pending while DMAE suspended");
    require(c.write(0x1000f590,0,s)&&!(get(c,0x1000c400)&0x100)&&s.deliveries==beforeSuspend+1,
            "SIF1 resumes on DMAE unsuspend");
    tag(s,0x4100,5,0,0);c.write(0x1000c430,0x4100,s);
    auto beforeUnsupported=s.deliveries;
    require(!c.write(0x1000c400,0x184,s)&&!(get(c,0x1000c400)&0x100)&&s.deliveries==beforeUnsupported&&
            !c.lastError().empty()&&c.takeSif1Completion()&&!c.takeSif1Completion(),
            "invalid chain is atomic and preserves earlier completion latch");
    tag(s,0x4110,6,0,0);c.write(0x1000c430,0x4110,s);beforeUnsupported=s.deliveries;
    require(!c.write(0x1000c400,0x184,s)&&s.deliveries==beforeUnsupported&&!c.takeSif1Completion()&&
            !c.lastError().empty(),"RET chain rejected atomically");
    tag(s,0x4200,2,0,0x4200);c.write(0x1000c430,0x4200,s);
    require(!c.write(0x1000c400,0x184,s)&&!c.takeSif1Completion(),"chain budget rejected");
    tag(s,0x4300,0,0,0);c.write(0x1000c430,0x4300,s);
    require(c.write(0x1000c400,0x184,s)&&c.takeSif1Completion(),"valid chain after failure");
    c.write(0x1000c000,0x184,s); uint8_t reply[4]={1,2,3,4};
    require(c.deliverSif0Reply(0x100,reply,4,true,s)&&c.takeSif0Completion()&&!c.takeSif0Completion(),"SIF0 reply latch");
    c.stopSif0(s); c.deliverSif0Reply(0x100,reply,4,true,s);require(!c.takeSif0Completion(),"stopped SIF0");
    require(c.write(0x1000f250,0x55,s)&&get(c,0x1000f250)==0x55&&get(c,0x1000f240)==0xf0000102u&&
            c.read(0x1000f260,prev)&&!c.read(0x1000f202,prev),"register convention/alignment");
    require(c.contains(0x1000f202)&&!c.write(0x1000f202,1,s)&&!c.lastError().empty(),"unaligned owned write rejected");
    ChannelBackend b; drakengard::SifChannel link;
    auto packet=[&](uint32_t dest,uint32_t cmd,uint32_t size,uint32_t option){
        std::fill(b.iop.begin()+dest,b.iop.begin()+dest+24,0);
        for(unsigned i=0;i<4;i++){b.iop[dest+i]=uint8_t(size>>(i*8));b.iop[dest+8+i]=uint8_t(cmd>>(i*8));b.iop[dest+12+i]=uint8_t(option>>(i*8));}
        if(cmd==0x80000000) { b.iop[dest+17]=0x10; }
        link.receive(dest,size,b);
    };
    packet(0x12340,0x80000000,20,0);require(!link.ready(),"unrelated destination ignored");
    packet(0x1e340,0x80000000,20,0);
    b.ee[0x1000]=0;
    packet(0x1e340,0x80000002,16,1);require(link.ready(),"command address accepted");
    link.reset();packet(0x1e340,0x80000000,20,0);
    b.ee[0x1000]=0;link.setCommandAddress(0x2220);packet(0x2220,0x80000002,16,1);require(link.ready(),"configured command address");
    std::cout<<"Native SIF core: 15 scenario groups passed\n";
    return 0;
} catch(const std::exception& e) { std::cerr<<e.what()<<'\n';return 1; }
