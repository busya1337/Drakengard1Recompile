#pragma once

#include "sif_channel.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace drakengard {

// Host-owned memory and routing. A true return means the complete range was handled.
struct NativeSifSink {
    virtual ~NativeSifSink() = default;
    virtual bool readEe(uint32_t address, uint8_t* data, size_t size) = 0;
    virtual bool writeEe(uint32_t address, const uint8_t* data, size_t size) = 0;
    virtual bool readIop(uint32_t address, uint8_t* data, size_t size) = 0;
    virtual bool writeIop(uint32_t address, const uint8_t* data, size_t size) = 0;
    // For chainSegment=false bytes are already copied to IOP iopDst; this is
    // notification/routing only. For true, eeSrc/size identify raw EE bytes;
    // the bridge reads them, assembles complete packets, writes packets to
    // iopDst, then routes them. Chain tags are fully validated before any callback.
    virtual void deliverEeToIopDma(uint32_t iopDst, uint32_t eeSrc,
                                   uint32_t size, bool chainSegment) = 0;
    virtual void notifySif0ReceiveArmed(bool armed) = 0;
};

class NativeSifCore {
public:
    static constexpr uint32_t EeRamSize = 32u * 1024u * 1024u;
    static constexpr uint32_t IopRamSize = 2u * 1024u * 1024u;
    // SMFLAG bits published by the native peer: SIFINIT, CMDINIT, BOOTEND.
    static constexpr uint32_t SifStatInit = 0x10000, SifStatCommandInit = 0x20000, SifStatBootEnd = 0x40000;

    void reset() {
        m_chan = {};
        m_enable = 0; m_eeAddress = 0; m_iopAddress = 0x1e340;
        m_eeFlags = m_iopFlags = m_control = m_unused = m_sif250 = 0;
        m_swRegs = {}; m_swRegs[0] = 0x1e340;
        m_sif0Armed = m_sif0Completion = m_sif1Completion = false;
        m_nextId = 1; m_error.clear();
    }
    NativeSifCore() { reset(); }

    bool contains(uint32_t a) const {
        return (a >= 0x1000c000 && a < 0x1000c100) ||
               (a >= 0x1000c400 && a < 0x1000c500) ||
               (a >= 0x1000f200 && a <= 0x1000f260) ||
               a == 0x1000f520 || a == 0x1000f590;
    }
    bool read(uint32_t a, uint32_t& v) const {
        if (a & 3u) return false;
        if (a >= 0x1000c000 && a < 0x1000c100) return channelRead(0, a, v);
        if (a >= 0x1000c400 && a < 0x1000c500) return channelRead(1, a, v);
        if (a == 0x1000f520) { v = m_enable; return true; }
        if (a == 0x1000f590) { v = m_enable; return true; }
        if (a >= 0x1000f200 && a <= 0x1000f260) {
            switch (a) {
            case 0x1000f200: v = m_eeAddress; break;
            case 0x1000f210: v = m_iopAddress; break;
            case 0x1000f220: v = m_eeFlags; break;
            case 0x1000f230: v = m_iopFlags; break;
            case 0x1000f240: v = m_control | 0xf0000102u; break;
            case 0x1000f250: v = m_sif250; break;
            case 0x1000f260: v = m_unused; break;
            default: v = 0; break;
            }
            return true;
        }
        return false;
    }
    // MAINADDR is a plain store; MSFLAG and SMFLAG are W1S flag registers.
    // The target's SifIopReset writes SMFLAG 0x40000, 0x10000, then 0x20000
    // before polling 0x40000, so flag writes must accumulate rather than replace.
    bool write(uint32_t a, uint32_t v, NativeSifSink& sink) {
        if (!contains(a)) return false;
        if (a & 3u) { m_error = "unaligned SIF MMIO write"; return false; }
        if (a >= 0x1000c000 && a < 0x1000c100) return channelWrite(0, a, v, sink);
        if (a >= 0x1000c400 && a < 0x1000c500) return channelWrite(1, a, v, sink);
        if (a == 0x1000f590 || a == 0x1000f520) {
            const bool resume = (m_enable & 0x10000) && !(v & 0x10000) && (m_chan[1][0] & 0x100);
            m_enable = v;
            return !resume || chain(sink);
        }
        if (a >= 0x1000f200 && a <= 0x1000f260) {
            switch (a) {
            case 0x1000f200: m_eeAddress = v; break;
            case 0x1000f210: if (v >= IopRamSize) { m_error = "invalid IOP command address"; return false; } m_iopAddress = v; break;
            case 0x1000f220: m_eeFlags |= v; break;
            case 0x1000f230: m_iopFlags |= v; break;
            case 0x1000f240: m_control = v; break;
            case 0x1000f250: m_sif250 = v; break;
            case 0x1000f260: m_unused = v; break;
            default: break;
            }
            return true;
        }
        return false;
    }

    bool getReg(uint32_t n, uint32_t& v) const {
        if (n == 1) { v = m_eeAddress; return true; }
        if (n == 2) { v = m_iopAddress; return true; }
        if (n == 3) { v = m_eeFlags; return true; }
        if (n == 4) { v = m_iopFlags; return true; }
        const uint32_t index = n & 0x7fffffffu;
        if (index < m_swRegs.size()) { v = m_swRegs[index]; return true; }
        return false;
    }
    bool setReg(uint32_t n, uint32_t v, uint32_t& prev) {
        // BIOS SetReg stores MAINADDR, W1S-sets MSFLAG/SMFLAG, and returns the
        // resulting register value; other in-range numbers are software slots.
        if (n == 1 || n == 3 || n == 4) {
            if (n == 1) m_eeAddress = v;
            else if (n == 3) m_eeFlags |= v;
            else m_iopFlags |= v;
            prev = n == 1 ? m_eeAddress : n == 3 ? m_eeFlags : m_iopFlags;
            return true;
        }
        const uint32_t index = n & 0x7fffffffu;
        if (index < m_swRegs.size()) {
            m_swRegs[index] = v; prev = v; return true;
        }
        return false;
    }
    void setIopFlags(uint32_t bits) { m_iopFlags = bits; }
    void orIopFlags(uint32_t bits) { m_iopFlags |= bits; }
    void markCommandReceiverReady() { m_iopAddress = 0x1e340; m_swRegs[0] = 0x1e340; m_iopFlags |= SifStatCommandInit; }
    void markIopBootReady() { m_iopFlags |= SifStatBootEnd; }
    bool stopSif0(NativeSifSink& sink) {
        m_chan[0][0] = m_chan[0][8] = 0; m_sif0Armed = false;
        sink.notifySif0ReceiveArmed(false); return true;
    }
    int32_t dmaStat(uint32_t id) const { (void)id; return -1; }
    uint32_t setDma(uint32_t dmat, uint32_t count, NativeSifSink& sink) {
        m_error.clear();
        if (!count || count > 32 || (dmat & 3u) || !valid(dmat, size_t(count) * 16, EeRamSize)) return fail("invalid descriptor list");
        std::array<Descriptor, 32> ds{};
        std::array<uint8_t, 16> raw{};
        for (uint32_t i = 0; i < count; ++i) {
            if (!sink.readEe(dmat + i * 16, raw.data(), raw.size())) return fail("cannot read descriptor list");
            auto& d = ds[i]; d.src = le(raw.data()); d.dst = le(raw.data()+4); d.size = le(raw.data()+8); d.attr = le(raw.data()+12);
            if (d.size > EeRamSize) return fail("descriptor too large");
            const bool bothLow = d.src < IopRamSize && d.dst < IopRamSize;
            // In the overlapping low address range attr bit 0 selects direction:
            // 0 = EE-to-IOP, 1 = IOP-to-EE (SIF_DMA_TO_IOP convention).
            if (bothLow) d.eeToIop = (d.attr & 1u) == 0;
            else if (d.dst < IopRamSize) d.eeToIop = true;
            else if (d.src < IopRamSize && isEe(d.dst)) d.eeToIop = false;
            else return fail("descriptor direction invalid");
            const bool rangesValid = d.eeToIop
                ? (isEe(d.src) && valid(physical(d.src),d.size,EeRamSize) && valid(d.dst,d.size,IopRamSize))
                : (valid(d.src,d.size,IopRamSize) && isEe(d.dst) && valid(physical(d.dst),d.size,EeRamSize));
            if (!rangesValid) return fail("descriptor range invalid");
        }
        std::array<uint8_t, 4096> chunk{};
        for (uint32_t i = 0; i < count; ++i) {
            const auto& d = ds[i]; size_t off = 0;
            while (off < d.size) {
                size_t len = d.size - off < chunk.size() ? d.size - off : chunk.size();
                if (d.eeToIop) {
                    if (!sink.readEe(physical(d.src) + uint32_t(off), chunk.data(), len) ||
                        !sink.writeIop(d.dst + uint32_t(off), chunk.data(), len)) return fail("DMA sink rejected EE-to-IOP copy");
                } else {
                    if (!sink.readIop(d.src + uint32_t(off), chunk.data(), len) ||
                        !sink.writeEe(physical(d.dst) + uint32_t(off), chunk.data(), len)) return fail("DMA sink rejected IOP-to-EE copy");
                }
                off += len;
            }
            if (d.size && d.eeToIop) sink.deliverEeToIopDma(d.dst,physical(d.src),d.size,false);
        }
        uint32_t id;
        do { id = m_nextId++; } while (!id);
        return id;
    }
    uint32_t setDChain(NativeSifSink& sink) {
        m_chan[0][0] = 0x184; m_chan[0][8] = 0; m_sif0Armed = true;
        sink.notifySif0ReceiveArmed(true); return 1;
    }
    bool startSifReceive(NativeSifSink& sink) { return setDChain(sink) != 0; }
    bool deliverSif0Reply(uint32_t addr, const uint8_t* data, size_t size, bool irq, NativeSifSink& sink) {
        if (!valid(addr,size,EeRamSize) || !sink.writeEe(addr,data,size)) return false;
        if (irq && m_sif0Armed) m_sif0Completion = true;
        return true;
    }
    bool takeSif0Completion() { bool v=m_sif0Completion; m_sif0Completion=false; return v; }
    bool takeSif1Completion() { bool v=m_sif1Completion; m_sif1Completion=false; return v; }
    const std::string& lastError() const { return m_error; }

private:
    struct Descriptor { uint32_t src{},dst{},size{},attr{}; bool eeToIop{}; };
    std::array<std::array<uint32_t,64>,2> m_chan{};
    uint32_t m_enable{},m_eeAddress{},m_iopAddress{},m_eeFlags{},m_iopFlags{},m_control{},m_unused{},m_sif250{};
    std::array<uint32_t,32> m_swRegs{};
    uint32_t m_nextId{1};
    bool m_sif0Armed{},m_sif0Completion{},m_sif1Completion{};
    std::string m_error;
    static bool valid(uint32_t a,size_t n,uint32_t limit) { return a <= limit && n <= size_t(limit-a); }
    static bool isEe(uint32_t a) { return a < EeRamSize || (a >= 0x20000000u && a < 0x40000000u) || (a >= 0x80000000u && a < 0xa0000000u); }
    static uint32_t physical(uint32_t a) { return a < EeRamSize ? a : a & 0x1fffffffu; }
    static uint32_t le(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1])<<8 | uint32_t(p[2])<<16 | uint32_t(p[3])<<24; }
    uint32_t fail(const char* e) { m_error=e; return 0; }
    bool channelRead(unsigned c,uint32_t a,uint32_t& v) const {
        const uint32_t off=(a-(c?0x1000c400:0x1000c000))&0xff;
        v=m_chan[c][off>>2];
        return true;
    }
    bool channelWrite(unsigned c,uint32_t a,uint32_t v,NativeSifSink& sink) {
        const uint32_t off=(a-(c?0x1000c400:0x1000c000))&0xff;
        if(off==0) {
            if (!(v & 0x100)) { m_chan[c][0]=v; if(c==0) { m_sif0Armed=false; sink.notifySif0ReceiveArmed(false); } return true; }
            if ((v&0xffffu)!=0x184) { m_error="unsupported SIF DMA mode"; return false; }
            m_chan[c][0]=v;
            if(c==0) { m_sif0Armed=true; sink.notifySif0ReceiveArmed(true); return true; }
            if(m_enable&0x10000) return true;
            return chain(sink);
        }
        m_chan[c][off>>2]=v;
        return true;
    }
    bool chain(NativeSifSink& sink) {
        m_error.clear();
        struct Segment { uint32_t address, size; };
        std::array<Segment,1024> segments{};
        size_t segmentCount=0;
        uint32_t tag=m_chan[1][12]; std::array<uint8_t,16> b{};
        uint32_t finalMadr=0, endTadr=0;
        bool terminated=false;
        for(unsigned hops=0;hops<segments.size();++hops) {
            if(!valid(tag,16,EeRamSize) || !sink.readEe(tag,b.data(),16)) return chainFail("invalid SIF1 tag address");
            uint32_t w=le(b.data()), addr=le(b.data()+4), qwc=w&0xffffu, id=(w>>28)&7u;
            if(id!=0 && id!=1 && id!=2 && id!=3 && id!=4 && id!=7)
                return chainFail("unsupported SIF1 CALL/RET tag");
            const uint64_t bytes64=uint64_t(qwc)*16; if(bytes64>EeRamSize) return chainFail("SIF1 payload too large");
            uint32_t payload=tag+16;
            if(id==0 || id==3 || id==4) payload=addr;
            if(!valid(payload,size_t(bytes64),EeRamSize)) return chainFail("invalid SIF1 payload range");
            if(bytes64) segments[segmentCount++]={payload,uint32_t(bytes64)};
            finalMadr=payload+uint32_t(bytes64);
            if(id==0 || id==7) { endTadr=tag+16; terminated=true; break; }
            if(id==1) tag=payload+uint32_t(bytes64);
            else if(id==2) tag=addr;
            else if(id==3 || id==4) tag+=16;
        }
        if(!terminated) return chainFail("SIF1 tag budget exceeded");
        for(size_t i=0;i<segmentCount;++i)
            sink.deliverEeToIopDma(m_iopAddress,segments[i].address,segments[i].size,true);
        m_chan[1][4]=finalMadr;
        m_chan[1][12]=endTadr;
        m_chan[1][8]=0;
        m_chan[1][0]&=~0x100u;
        m_sif1Completion=true;
        return true;
    }
    bool chainFail(const char* e) { m_error=e; m_chan[1][0]&=~0x100u; return false; }
};
}
