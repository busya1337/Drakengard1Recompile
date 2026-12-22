#pragma once
#include <bitset>
#include <cstdint>
#include <cstring>
#include <vector>

namespace drakengard::gpu_detail {
// A byte copy of known GL buffer contents. Validity is independent of host
// pointer identity. Only complete pages recorded after transfer become valid.
struct GpuUploadShadow {
    static constexpr unsigned pageBytes = 8192, pageCount = 512;
    using Pages = std::bitset<pageCount>;
    std::vector<uint8_t> bytes;
    Pages valid;

    explicit GpuUploadShadow(bool enabled) {
        if(enabled) bytes.resize(pageBytes * pageCount);
    }
    bool enabled() const { return !bytes.empty(); }
    Pages changed(const Pages& requested,const uint8_t* host) const {
        if(!enabled()) return requested;
        Pages result;
        for(unsigned p=0;p<pageCount;++p) if(requested[p] &&
            (!valid[p] || std::memcmp(bytes.data()+p*pageBytes,host+p*pageBytes,pageBytes)))
            result.set(p);
        return result;
    }
    // Record the entire actual transfer, including any merged gaps.
    void record(unsigned pos,unsigned len,const uint8_t* host) {
        if(!enabled()) return;
        if(pos%pageBytes || len%pageBytes || pos>bytes.size() || len>bytes.size()-pos) {
            invalidateAll(); return;
        }
        std::memcpy(bytes.data()+pos,host+pos,len);
        for(unsigned p=pos/pageBytes;p<(pos+len)/pageBytes;++p)valid.set(p);
    }
    void invalidate(const Pages& pages) { valid &= ~pages; }
    void invalidateAll() { valid.reset(); }
};
}
