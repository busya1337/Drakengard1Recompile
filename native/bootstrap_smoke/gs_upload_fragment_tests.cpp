#include "gs_gpu.h"
#include "gs_upload_diagnostics.h"
// The upstream address tables are the oracle used by WriteVramUnlocked.
#include "../../tools/ps2recomp/ps2xRuntime/src/lib/gs/ps2_gs_memory.cpp"
#include <cstdlib>

namespace {
void check(bool value) { if (!value) std::abort(); }

template<GSMem::PixelStorageMode P, class Table>
unsigned address(const Table& table, unsigned base, unsigned bw, unsigned x, unsigned y) {
    using Traits = GSMem::PixelStorageTraits<P>;
    const uint32_t bits = Traits::Address(table, base, bw, x, y) * GSMem::UnpackedBitWidth(P) + Traits::BitOffset();
    return (bits / 8) & (GSMem::MEMORY_SIZE - sizeof(typename Traits::PackedT));
}
unsigned pixelAddress(unsigned p, unsigned base, unsigned bw, unsigned x, unsigned y) {
    using namespace GSMem;
    switch (p) {
    case 0: return address<C32>(PageTableC32,base,bw,x,y);
    case 1: return address<C24>(PageTableC32,base,bw,x,y);
    case 2: return address<C16>(PageTableC16,base,bw,x,y);
    case 10: return address<C16S>(PageTableC16S,base,bw,x,y);
    case 19: return address<P8>(PageTableP8,base,bw,x,y);
    case 20: return address<P4>(PageTableP4,base,bw,x,y);
    case 27: return address<P8H>(PageTableC32,base,bw,x,y);
    case 36: return address<P4HL>(PageTableC32,base,bw,x,y);
    case 44: return address<P4HH>(PageTableC32,base,bw,x,y);
    case 48: return address<Z32>(PageTableZ32,base,bw,x,y);
    case 49: return address<Z24>(PageTableZ32,base,bw,x,y);
    case 50: return address<Z16>(PageTableZ16,base,bw,x,y);
    case 58: return address<Z16S>(PageTableZ16S,base,bw,x,y);
    default: std::abort();
    }
}
// Independent packet decoding oracle, following the upload switch's byte consumption.
unsigned packetPixels(unsigned psm, unsigned bytes, unsigned remaining) {
    unsigned n = 0;
    switch (psm) {
    case 0: case 48: n = bytes / 4; break;
    case 1: case 49: n = bytes / 3; break;
    case 2: case 10: case 50: case 58: n = bytes / 2; break;
    case 19: case 27: n = bytes; break;
    case 20: case 36: case 44: n = bytes * 2; break;
    default: std::abort();
    }
    return n < remaining ? n : remaining;
}
}

int main() {
    using namespace drakengard;
    GSMem::InitLookupTables();
    for (unsigned p : {0u,1u,2u,10u,19u,20u,27u,36u,44u,48u,49u,50u,58u})
        for (unsigned base : {0u, 31u, 16383u}) for (unsigned bw : {1u, 3u})
            for (unsigned width : {1u, 7u, 65u, 129u}) for (unsigned height : {1u, 3u, 67u}) {
                const unsigned x = 61, y = 62, total = width * height;
                for (unsigned copied : {0u, total / 2, total - 1})
                    for (unsigned bytes : {1u, 3u, 17u, 900u}) {
                        gpu_detail::Footprint fragment;
                        check(gsUploadFragment(fragment,base,bw,p,x,y,width,height,
                            x + copied % width,y + copied / width,copied,total,bytes));
                        const auto n = packetPixels(p,bytes,total-copied);
                        check(gsUploadPossiblePixels(p,bytes,total-copied) == n);
                        for (unsigned i = copied; i < copied + n; ++i) {
                            const auto addr = pixelAddress(p,base,bw,x+i%width,y+i/width);
                            check(fragment.bits[(addr / 8192) & 511]);
                            if (p == 0 || p == 50 || p == 58) {
                                const auto fast = p == 0 ? fastAddressByteC32(base,bw,x+i%width,y+i/width)
                                    : fastAddressByteZ16(p == 58,base,bw,x+i%width,y+i/width);
                                check(fragment.bits[(fast / 8192) & 511]);
                            }
                        }
                    }
            }
    gpu_detail::Footprint invalid;
    check(!gsUploadFragment(invalid,0,1,63,0,0,4,4,0,0,0,16,4));
    check(!gsUploadFragment(invalid,0,1,0,0,0,4,4,2,0,1,16,4));
    check(!gsUploadFragment(invalid,0,1,0,0,0,4,4,1,0,1,15,4));
    check(!gsUploadFragment(invalid,0,1,0,0,0,4,4,0,0,16,16,4));
    check(!gsUploadFragment(invalid,0,1,0,UINT32_MAX,0,2,1,0,0,0,2,4));

    // A packet touching one page can pass unrelated queued accesses, but
    // cannot pass either a reader (WAR) or a writer (WAW, and RAW for
    // packed read/modify/write formats).
    gpu_detail::Footprint full, packet, readElsewhere, writeElsewhere, overlap;
    full.rectangle(0,2,0,0,0,127,63);
    check(gsUploadFragment(packet,0,2,0,0,0,128,64,0,0,0,8192,4));
    readElsewhere.rectangle(0,2,0,64,0,64,0);
    writeElsewhere.rectangle(0,2,0,0,32,0,32);
    overlap.rectangle(0,2,0,0,0,0,0);
    check((full.bits & readElsewhere.bits).any());
    check((full.bits & writeElsewhere.bits).any());
    check(!(packet.bits & readElsewhere.bits).any());
    check(!(packet.bits & writeElsewhere.bits).any());
    check((packet.bits & overlap.bits).any());

    // The second page wraps to page zero at the end of GS memory.
    gpu_detail::Footprint wrapped, pageZero, pageLast;
    check(gsUploadFragment(wrapped,16352,2,0,0,0,128,1,64,0,64,128,4));
    pageZero.rectangle(0,1,0,0,0,0,0);
    pageLast.rectangle(16352,1,0,0,0,0,0);
    check((wrapped.bits & pageZero.bits).any());
    check(!(wrapped.bits & pageLast.bits).any());

    // Two disjoint framebuffers share a texture. The existing barrier
    // remains required by the current policy and is classified read/read.
    gpu_detail::Command a{}, b{};
    a[3]=b[3]=1; a[11]=b[11]=1;
    a[12]=b[12]=64; a[13]=b[13]=1;
    a[15]=b[15]=64; a[16]=b[16]=32;
    a[26]=b[26]=1; b[2]=32;
    gpu_detail::DispatchHazards hazards;
    gpu_detail::DispatchAccessProfile profile;
    profile.before(a,hazards.before(a));
    bool conflict=hazards.before(b);
    check(conflict);
    profile.before(b,conflict);
    check(profile.readOnly==1 && !profile.raw && !profile.war && !profile.waw);
    // A subsequent framebuffer overlaps the previous framebuffer.
    profile.before(b,hazards.before(b));
    check(profile.raw==1 && profile.war==1 && profile.waw==1);
    // Texture reads of the previous framebuffer must count as RAW.
    a[12]=32; a[2]=96;
    profile.before(a,hazards.before(a));
    check(profile.raw==2);

    // Depth stores may use a read/modify/write even with ZTST=1.
    gpu_detail::Command depth{};
    depth[3]=1; depth[6]=64; depth[7]=50; depth[8]=1u<<17;
    gpu_detail::DispatchAccess unmasked(depth);
    check(unmasked.reads.bits[2] && unmasked.writes.bits[2]);
    depth[11]=1;
    gpu_detail::DispatchAccess masked(depth);
    check(!masked.reads.bits[2] && !masked.writes.bits[2]);
    depth[11]=0; depth[7]=49;
    gpu_detail::DispatchAccess depth24(depth);
    check(depth24.reads.bits[2] && depth24.writes.bits[2]);
    gpu_detail::DispatchAccessProfile depthProfile;
    auto depthReader=depth;
    depthReader[11]=1; depthReader[8]=(1u<<16)|(2u<<17);
    depthProfile.before(depthReader,false);
    depth[2]=32;
    depthProfile.before(depth,false);
    check(depthProfile.war==1);

    // Shared texture T, disjoint framebuffer pages X and Y.
    gpu_detail::Command x{}, y{}, c{};
    x[3]=y[3]=c[3]=1;
    x[11]=y[11]=c[11]=1;
    x[26]=y[26]=c[26]=1;
    x[12]=y[12]=64; x[13]=y[13]=c[13]=1;
    x[15]=y[15]=c[15]=64; x[16]=y[16]=c[16]=32;
    y[2]=32;
    gpu_detail::DispatchHazards legacy, rw(true);
    check(!legacy.before(x) && legacy.before(y));
    check(!rw.before(x) && !rw.before(y));
    c[2]=96; c[12]=0; // C samples X (RAW).
    check(rw.before(c));
    gpu_detail::DispatchHazards war(true);
    check(!war.before(x) && !war.before(y));
    c[2]=64; c[12]=128; // C writes T (WAR).
    check(war.before(c));
    gpu_detail::DispatchHazards waw(true);
    check(!waw.before(x));
    c[2]=0; c[26]=0;
    check(waw.before(c));
    // Physical page 511 + one page aliases page zero.
    gpu_detail::DispatchHazards wrap(true);
    x[2]=16352; x[30]=64;
    y[2]=0; y[26]=0;
    check(!wrap.before(x) && wrap.before(y));
    gpu_detail::DispatchHazards depthHazard(true);
    depth[2]=0; depth[11]=1; depth[8]=(1u<<16)|(2u<<17);
    check(!depthHazard.before(depth));
    depth[2]=32; depth[11]=0; depth[8]=1u<<17;
    check(depthHazard.before(depth));
}
