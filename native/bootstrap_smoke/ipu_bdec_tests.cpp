#include "ee_ipu.h"
#include "ee_ipu_dma.h"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>
#include <source_location>
#include <string>
#include <vector>

namespace {
using drakengard::EeIpu;
using drakengard::EeIpuDma;
using Qw=std::array<uint8_t,16>;
void check(bool value,const std::source_location where=std::source_location::current()) {
    if (!value) throw std::runtime_error("BDEC regression line "+std::to_string(where.line()));
}
// H.262 Table B.9 coded_block_pattern codes, indexed by pattern value (bit 5 = block 0).
constexpr const char* cbpCodes[64]{
        "000000001", "01011", "01001", "001101", "1101", "0010111", "0010011", "00011111",
        "1100", "0010110", "0010010", "00011110", "10011", "00011011", "00010111", "00010011",
        "1011", "0010101", "0010001", "00011101", "10001", "00011001", "00010101", "00010001",
        "001111", "00001111", "00001101", "000000011", "01111", "00001011", "00000111", "000000111",
        "1010", "0010100", "0010000", "00011100", "001110", "00001110", "00001100", "000000010",
        "10000", "00011000", "00010100", "00010000", "01110", "00001010", "00000110", "000000110",
        "10010", "00011010", "00010110", "00010010", "01101", "00001001", "00000101", "000000101",
        "01100", "00001000", "00000100", "000000100", "111", "01010", "01000", "001100"
};
struct Stream {
    std::string bits;
    void put(unsigned value,unsigned size) {
        for (unsigned i=size;i;--i) bits+=((value>>(i-1))&1)?'1':'0';
    }
    void raw(const char* code) { bits+=code; }
    void dc(int difference,bool chroma=false) {
        unsigned size=0; for (unsigned magnitude=unsigned(std::abs(difference));magnitude;magnitude>>=1) ++size;
        constexpr unsigned codes[]{4,0,1,5,6,14,30,62,126,254,510,511};
        constexpr unsigned lengths[]{3,2,2,3,3,4,5,6,7,8,9,9};
        if (chroma) put(size<3?size:size==11?1023:(1u<<(size<11?size:10))-2,size<3?2:size<11?size:10);
        else put(codes[size],lengths[size]);
        if (size) put(difference<0?unsigned(difference+int((1u<<size)-1)):unsigned(difference),size);
    }
    void eob() { put(6,4); }
    void block(int difference,bool chroma=false) { dc(difference,chroma); eob(); }
    void macro(const std::array<int,6>& differences) {
        for (unsigned b=0;b<6;++b) block(differences[b],b>=4);
    }
    std::vector<Qw> quads() const {
        std::vector<Qw> result((bits.size()+127)/128+1);
        for (unsigned i=0;i<bits.size();++i) if (bits[i]=='1') result[i/128][(i%128)/8]|=uint8_t(1u<<(7-i%8));
        return result;
    }
};
void feed(EeIpu& ipu,const Stream& stream) { for (const auto& q:stream.quads()) check(ipu.push(q)); }
std::vector<uint8_t> drain(EeIpu& ipu) {
    std::vector<uint8_t> bytes;
    Qw q{};
    while (ipu.pop(q)) bytes.insert(bytes.end(),q.begin(),q.end());
    return bytes;
}
void setup(EeIpu& ipu) {
    ipu.write(EeIpu::Command,0x50000000);
    Qw matrix{}; matrix.fill(16);
    for (unsigned i=0;i<4;++i) check(ipu.push(matrix));
    check(ipu.takeInterrupt());
    ipu.write(EeIpu::Control,0x01620000);
}
void testResidualPattern() {
    for (unsigned sign: {0u,1u}) {
        EeIpu ipu;
        ipu.write(EeIpu::Command,0x58000000);
        Qw matrix{}; matrix.fill(16);
        for(unsigned i=0;i<4;i++) check(ipu.push(matrix));
        check(ipu.takeInterrupt());
        ipu.write(EeIpu::Control,0x02200000);
        Stream s;
        s.put(10,4); // only first luma block
        s.put(1,1); s.put(sign,1); s.put(2,2);
        s.put(0xabcdef01,32); feed(ipu,s);
        ipu.write(EeIpu::Command,0x20080000);
        const auto buf=drain(ipu);
        check(buf.size()==768 && ipu.takeInterrupt());
        check(((ipu.read(EeIpu::Control)>>8)&63)==32);
        for(unsigned i=0;i<384;++i) {
            const int sample=int16_t(buf[2*i]|(buf[2*i+1]<<8));
            check(sample==((i<128 && i%16<8)?(sign?-3:3):0));
        }
    }
}
void testLayoutAndPredictors() {
    EeIpu ipu; setup(ipu);
    Stream s; s.macro({32,32,-64,64,-32,64}); s.put(0xabcdef01,32); feed(ipu,s);
    ipu.write(EeIpu::Command,0x2c010000);
    check(ipu.outputCount()==8 && (ipu.read(EeIpu::Control)&0x80000000) && !ipu.takeInterrupt());
    auto bytes=drain(ipu);
    check(bytes.size()==768 && ipu.outputCount()==0);
    check(!(ipu.read(EeIpu::Control)&0x80000000) && ipu.takeInterrupt() && !ipu.takeInterrupt());
    check(ipu.read(EeIpu::Top)==0xabcdef01);
    // IDP2: one DC unit gives 1/4 pixel; Y blocks share a predictor.
    for (unsigned i=0;i<384;++i) {
        const unsigned y=i/16,x=i%16;
        const unsigned want=i>=320?144:i>=256?120:y<8?(x<8?136:144):(x<8?128:144);
        check(bytes[2*i]==want && bytes[2*i+1]==0);
    }
    // Next command retains the Y/Cb/Cr predictors when DCR=0, after a real BCLR.
    ipu.write(EeIpu::Command,0); ipu.takeInterrupt();
    Stream next; next.macro({0,0,0,0,0,0}); next.put(0xfedcba98,32); feed(ipu,next);
    ipu.write(EeIpu::Command,0x28010000);
    bytes=drain(ipu);
    for (unsigned i=0;i<384;++i) check(bytes[i*2]==(i>=320?144:i>=256?120:144));
}
void testMovieDiagnosticsCaptureDecodedPlanes() {
    EeIpu ipu(true); setup(ipu);
    Stream stream;
    stream.macro({32,32,-64,64,-32,64}); stream.put(0xabcdef01,32); feed(ipu,stream);
    ipu.write(EeIpu::Command,0x2c010000);
    check(drain(ipu).size()==768 && ipu.takeInterrupt());
    ipu.write(EeIpu::Command,0); ipu.takeInterrupt();

    std::array<uint8_t,384> yuv{};
    std::fill_n(yuv.begin(),256,uint8_t(81));
    std::fill_n(yuv.begin()+256,64,uint8_t(90));
    std::fill_n(yuv.begin()+320,64,uint8_t(240));
    ipu.write(EeIpu::Command,0x70000001);
    for (unsigned at=0;at<yuv.size();at+=16)
        check(ipu.push(std::span<const uint8_t,16>(yuv.data()+at,16)));
    check(drain(ipu).size()==1024);
    drakengard::IpuMovieStats stats;
    check(ipu.takeMovieStats(stats) && stats.decodedMacroblocks==1 &&
          stats.decoded.samples==384);
    check(stats.decoded.minimum==std::array<uint8_t,3>{128,120,144} &&
          stats.decoded.maximum==std::array<uint8_t,3>{144,120,144});
}
void testStarvationAndStartCode() {
    EeIpu ipu; setup(ipu);
    Stream s;
    // Force several real quadword boundaries: signed escape at each position.
    for (unsigned b=0;b<6;++b) {
        s.dc(0,b>=4);
        for (unsigned i=0;i<5;++i) { s.put(1,6); s.put(0,6); s.put(i%2?4095:1,12); }
        s.eob();
    }
    while (s.bits.size()%8) s.put(0,1);
    s.put(0,8); s.put(0x000001b3,32);
    auto quads=s.quads();
    ipu.write(EeIpu::Command,0x2c010000);
    check((ipu.read(EeIpu::Control)&0x80000000) && !ipu.takeInterrupt());
    for (unsigned i=0;i<quads.size();++i) {
        check(ipu.push(quads[i]));
        if (i+1<quads.size()-1) check(!ipu.takeInterrupt());
    }
    check(drain(ipu).size()==768);
    check(ipu.takeInterrupt() && !(ipu.read(EeIpu::Control)&0x80000000));
    check((ipu.read(EeIpu::Control)&0xc000)==0x8000);
    check(ipu.read(EeIpu::Top)==0x000001b3);
    // Reset discards pending output and busy command, preserving tables.
    ipu.write(EeIpu::Command,0); ipu.takeInterrupt();
    Stream flat; flat.macro({0,0,0,0,0,0}); flat.put(0x80808080,32); feed(ipu,flat);
    ipu.write(EeIpu::Command,0x2c010000); check(ipu.outputCount()==8);
    ipu.write(EeIpu::Control,0x40000000); check(ipu.outputCount()==0 && ipu.takeInterrupt());
    check(!(ipu.read(EeIpu::Control)&0x80000000));
}
void testScratchDma() {
    EeIpu ipu; setup(ipu); EeIpuDma dma;
    std::vector<uint8_t> ram(0x4000,0xa5),scratch(0x4000,0xcc);
    Stream s; s.macro({0,0,0,0,0,0}); s.put(0xabcdef01,32); feed(ipu,s);
    constexpr uint32_t from=0x1000b000;
    dma.write(from+0x10,0x80001800); dma.write(from+0x20,48); dma.write(from,0x100);
    dma.pump(ipu,ram,scratch,true);
    check(dma.read(from+0x20)==48 && !dma.takeCompletions());
    ipu.write(EeIpu::Command,0x2c010000);
    dma.pump(ipu,ram,scratch,false);
    check(dma.read(from+0x20)==48 && scratch[0x1800]==0xcc);
    dma.pump(ipu,ram,scratch,true);
    check(dma.read(from+0x20)==0 && dma.read(from+0x10)==0x80001b00 && !(dma.read(from)&0x100));
    check(dma.takeCompletions()==8 && !dma.takeCompletions() && ipu.takeInterrupt());
    for (unsigned i=0;i<scratch.size();++i)
        check(scratch[i]==(i<0x1800 || i>=0x1b00?0xcc:(i%2?0:128)));
    check(std::all_of(ram.begin(),ram.end(),[](uint8_t v){return v==0xa5;}));
    // Invalid SPR MADRs fail before a quadword is popped or RDRAM touched.
    for (auto address:{0x80004000u,0xa0001800u,0x70004000u}) {
        ipu.write(EeIpu::Command,0); ipu.takeInterrupt(); feed(ipu,s);
        ipu.write(EeIpu::Command,0x2c010000);
        dma.write(from+0x10,address); dma.write(from+0x20,1); dma.write(from,0x100);
        bool refused=false;
        try { dma.pump(ipu,ram,scratch,true); } catch (const std::runtime_error&) { refused=true; }
        check(refused && ipu.outputCount()==8 && dma.read(from+0x20)==1 && !dma.takeCompletions());
        check(std::all_of(ram.begin(),ram.end(),[](uint8_t v){return v==0xa5;}));
        dma.write(from,0); ipu.write(EeIpu::Control,0x41620000); ipu.takeInterrupt();
    }
}
void testAcPixelsAndPartialDma() {
    EeIpu ipu; setup(ipu); EeIpuDma dma;
    Stream s; s.dc(0); s.put(2,2); s.put(0,1); s.eob(); // run0,+1 => horizontal AC
    for (unsigned b=1;b<6;++b) s.block(0,b>=4);
    s.put(0xabcdef01,32); feed(ipu,s);
    ipu.write(EeIpu::Command,0x2c080000); // scale8 => coefficient8 with matrix16
    std::vector<uint8_t> ram(768,0xa5),scratch(0x4000,0xcc);
    constexpr uint32_t from=0x1000b000;
    dma.write(from+0x20,8); dma.write(from,0x100); dma.pump(ipu,ram,scratch,true);
    check(dma.takeCompletions()==8 && !ipu.takeInterrupt() && (ipu.read(EeIpu::Control)&0x80000000));
    dma.write(from+0x20,40); dma.write(from,0x100); dma.pump(ipu,ram,scratch,true);
    check(dma.takeCompletions()==8 && ipu.takeInterrupt());
    constexpr unsigned expected[]{129,129,129,128,128,127,127,127};
    for (unsigned y=0;y<8;++y) for (unsigned x=0;x<8;++x) check(ram[(y*16+x)*2]==expected[x]);
    check(ram[16]==128 && ram[512]==128 && ram[640]==128);
}
void testEscapeRunBoundary() {
    for (unsigned run: {62u}) {
        EeIpu ipu; setup(ipu);
        Stream s;
        s.dc(0);
        s.put(1,6); s.put(run,6); s.put(1,12);
        s.eob();
        for (unsigned b=1;b<6;++b) s.block(0,b>=4);
        s.put(0xabcdef01,32);
        feed(ipu,s);
        ipu.write(EeIpu::Command,0x2c010000);
        check(drain(ipu).size()==768 && ipu.takeInterrupt());
    }
}
void setupNonIntra(EeIpu& ipu);
void setupNonIntra(EeIpu& ipu) {
    ipu.write(EeIpu::Command,0x58000000);
    Qw matrix{}; matrix.fill(16);
    for (unsigned i=0;i<4;i++) check(ipu.push(matrix));
    check(ipu.takeInterrupt());
    ipu.write(EeIpu::Control,0x01620000);
}
void testNonIntraBoundaries() {
    // Each case is one complete block; every block of a cbp=63 macroblock uses it.
    const char* cases[]{
        "000001" "111111" "000000000001" "10",                    // escape run 63 at first => index 63, then EOB
        "000001" "111110" "111111111111" "111" "10",              // escape run 62 (-1) => index 62, (0,+-1) at 63, EOB
        "10" "00000000011111" "0" "10",                           // first (0,+1), (0,16) at 1, EOB
        "1110",                                                   // first (0,-1), EOB
        "10" "0111" "10",                                         // first (0,+1), (1,-1) at 2, EOB
        "000001" "000000" "011111111111" "000001" "111110" "100000000001" "10", // escapes +2047 then -2047 at 63
    };
    for (const char* block:cases) {
        EeIpu ipu; setupNonIntra(ipu);
        Stream s; s.raw(cbpCodes[63]);
        for (unsigned b=0;b<6;++b) s.raw(block);
        s.put(0xabcdef01,32); feed(ipu,s);
        ipu.write(EeIpu::Command,0x24010000);
        check(drain(ipu).size()==768 && ipu.takeInterrupt());
        check(ipu.read(EeIpu::Top)==0xabcdef01);
    }
}
void testOverflowContinuation() {
    for (bool intra:{false,true}) for (bool escape:{false,true}) for (unsigned run:{0u,63u}) {
        if (!escape && run) continue;
        std::vector<uint8_t> expected;
        for (bool overflow:{false,true}) {
            EeIpu ipu; if (intra) setup(ipu); else setupNonIntra(ipu);
            Stream s;
            if (!intra) s.raw(cbpCodes[48]); // first two blocks
            if (intra) s.dc(0);
            s.put(1,6); s.put(intra?62:63,6); s.put(1,12); // coefficient 63
            if (overflow) {
                if (escape) { s.put(1,6); s.put(run,6); }
                else s.raw(intra?"10":"11");
            } else if (intra) s.eob(); else s.raw("10");
            if (intra) {
                for (unsigned b=1;b<6;++b) s.block(b==1?32:0,b>=4);
            } else s.raw("1010"); // next block first coefficient and EOB
            const unsigned consumed=static_cast<unsigned>(s.bits.size());
            s.put(0xabcdef01,32); feed(ipu,s);
            ipu.write(EeIpu::Command,intra?0x2c010000:0x24080000);
            EeIpuDma dma;
            std::vector<uint8_t> ram(768,0xa5),scratch(0x4000,0xcc);
            constexpr uint32_t from=0x1000b000;
            dma.write(from+0x20,8); dma.write(from,0x100); dma.pump(ipu,ram,scratch,true);
            check(dma.takeCompletions()==8 && !ipu.takeInterrupt());
            dma.write(from+0x20,40); dma.write(from,0x100); dma.pump(ipu,ram,scratch,true);
            check(dma.takeCompletions()==8 && ipu.takeInterrupt());
            check(dma.read(from+0x20)==0 && !(dma.read(from)&0x100));
            check((ipu.read(EeIpu::Position)&127)==consumed%128);
            check(ipu.read(EeIpu::Top)==0xabcdef01);
            check(ram[16]==(intra?136:1) && ram[17]==0);
            if (!overflow) expected=ram; else check(ram==expected);
        }
    }
}
void testOverflowSplitInput() {
    for (bool intra:{false,true}) for (bool escape:{false,true}) for (unsigned start:{118u,127u}) {
        if (!escape && start==118) continue;
        Stream body;
        if (intra) body.dc(0);
        else { body.raw(cbpCodes[48]); body.raw("10"); }
        for (unsigned i=0;i<13;++i) body.raw(intra?"100":"110");
        body.put(1,6); body.put(49,6); body.put(1,12); // coefficient 63
        const unsigned skip=start-static_cast<unsigned>(body.bits.size());
        check(skip<=63);
        Stream s; s.bits=std::string(skip,'0')+body.bits;
        check(s.bits.size()==start);
        if (escape) { s.put(1,6); s.put(63,6); }
        else s.raw(intra?"10":"11");
        if (intra) for (unsigned b=1;b<6;++b) s.block(b==1?32:0,b>=4);
        else s.raw("1010");
        const unsigned consumed=static_cast<unsigned>(s.bits.size());
        s.put(0xabcdef01,32);
        const auto quads=s.quads();
        std::vector<uint8_t> expected;
        for (bool split:{false,true}) {
            EeIpu ipu; if (intra) setup(ipu); else setupNonIntra(ipu);
            if (split) check(ipu.push(quads[0]));
            else for (const auto& q:quads) check(ipu.push(q));
            ipu.write(EeIpu::Command,(intra?0x2c010000:0x24080000)|skip);
            if (split) {
                check((ipu.read(EeIpu::Control)&0x80000000u) && !ipu.takeInterrupt());
                check(ipu.outputCount()==0);
                for (unsigned i=1;i<quads.size();++i) check(ipu.push(quads[i]));
            }
            const auto output=drain(ipu);
            check(output.size()==768 && ipu.takeInterrupt() && !ipu.takeInterrupt());
            check(!(ipu.read(EeIpu::Control)&0x80000000u));
            check((ipu.read(EeIpu::Position)&127)==consumed%128);
            check(ipu.read(EeIpu::Top)==0xabcdef01);
            check(output[16]==(intra?136:1) && output[17]==0);
            if (!split) expected=output; else check(output==expected);
        }
    }
}
void testImmediateIntraEscapeOverflow() {
    std::vector<uint8_t> expected;
    for (bool overflow:{false,true}) {
        EeIpu ipu; setup(ipu);
        Stream s; s.dc(0);
        if (overflow) { s.put(1,6); s.put(63,6); }
        else s.eob();
        for (unsigned b=1;b<6;++b) s.block(b==1?32:0,b>=4);
        const unsigned consumed=static_cast<unsigned>(s.bits.size());
        s.put(0xabcdef01,32); feed(ipu,s);
        ipu.write(EeIpu::Command,0x2c010000);
        const auto output=drain(ipu);
        check(output.size()==768 && ipu.takeInterrupt());
        check((ipu.read(EeIpu::Position)&127)==consumed%128 && ipu.read(EeIpu::Top)==0xabcdef01);
        check(output[0]==128 && output[16]==136);
        if (!overflow) expected=output; else check(output==expected);
    }
}
void testInvalidAcStillRejected() {
    // Unlike PCSX2, this implementation rejects invalid AC prefixes and in-range
    // MPEG-2 escape levels 0/-2048; overflow exits before validating the level.
    for (bool intra:{false,true}) for (unsigned kind:{0u,1u,2u}) {
        EeIpu ipu; if (intra) setup(ipu); else setupNonIntra(ipu);
        Stream s;
        if (intra) s.dc(0); else s.raw(cbpCodes[32]);
        if (kind) { s.put(1,6); s.put(0,6); s.put(kind==1?0:2048,12); }
        else s.put(0,32);
        feed(ipu,s);
        bool rejected=false;
        try { ipu.write(EeIpu::Command,intra?0x2c010000:0x24010000); }
        catch (const std::runtime_error& error) {
            rejected=std::string(error.what()).find(kind?"Forbidden MPEG2 BDEC escape level":"Malformed BDEC AC prefix")==0;
        }
        check(rejected);
    }
}
void testCbpPatternMatrix() {
    for (unsigned pattern=0;pattern<64;++pattern) {
        EeIpu ipu; setupNonIntra(ipu);
        Stream s; s.raw(cbpCodes[pattern]);
        for (unsigned b=0;b<6;++b) if (pattern&(32u>>b)) s.raw("1010"); // first (0,+1), EOB
        s.put(0xabcdef01,32); feed(ipu,s);
        ipu.write(EeIpu::Command,0x24010000);
        check(drain(ipu).size()==768 && ipu.takeInterrupt());
        check(ipu.read(EeIpu::Top)==0xabcdef01);
    }
}
void testSkipAndFieldDct() {
    EeIpu ipu; setup(ipu);
    Stream s; s.put(0xa5,8); s.macro({32,32,-64,64,0,0}); s.put(0xabcdef01,32);
    // FB is charged once on command start even when no input exists yet.
    ipu.write(EeIpu::Command,0x2e010008);
    check((ipu.read(EeIpu::Position)&127)==8 && !ipu.takeInterrupt());
    feed(ipu,s); const auto bytes=drain(ipu);
    check(bytes.size()==768 && ipu.takeInterrupt() && ipu.read(EeIpu::Top)==0xabcdef01);
    // Field DCT places blocks 0/1 on even luma lines and 2/3 on odd lines.
    for (unsigned y=0;y<16;++y) for (unsigned x=0;x<16;++x) {
        const unsigned want=(y%2)?(x<8?128:144):(x<8?136:144);
        check(bytes[(y*16+x)*2]==want);
    }
}
}
int main() {
    try { testResidualPattern(); testLayoutAndPredictors(); testMovieDiagnosticsCaptureDecodedPlanes(); testStarvationAndStartCode(); testScratchDma(); testAcPixelsAndPartialDma(); testEscapeRunBoundary(); testNonIntraBoundaries(); testOverflowContinuation(); testOverflowSplitInput(); testImmediateIntraEscapeOverflow(); testInvalidAcStillRejected(); testCbpPatternMatrix(); testSkipAndFieldDct(); std::cout<<"BDEC state/output regressions passed\n"; }
    catch (const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
}
