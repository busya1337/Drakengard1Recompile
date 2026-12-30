#pragma once
#include <array>
#include <cstdint>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>
#include <cstring>

namespace drakengard {
inline constexpr uint32_t LoadFileSid = 0x80000006u;
inline constexpr uint32_t LoadFileVersionWord = 0x30303832u;
inline constexpr uint32_t IopRamSize = 0x200000u;
inline constexpr uint32_t LoadFileModLoad=0x00, LoadFileElfLoad=0x01, LoadFileSetAddr=0x02, LoadFileGetAddr=0x03;
inline constexpr uint32_t LoadFileMgModLoad=0x04, LoadFileMgElfLoad=0x05, LoadFileModBufLoad=0x06, LoadFileModStop=0x07;
inline constexpr uint32_t LoadFileModUnload=0x08, LoadFileSearchByName=0x09, LoadFileSearchByAddress=0x0a, LoadFileGetVersion=0xff;
inline uint32_t readLe32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1])<<8 | uint32_t(p[2])<<16 | uint32_t(p[3])<<24; }
inline void writeLe32(uint8_t* p, uint32_t v) { for (unsigned i=0;i<4;i++) p[i]=uint8_t(v>>(i*8)); }
inline uint16_t readLe16(const uint8_t* p) { return uint16_t(p[0]) | uint16_t(p[1])<<8; }
inline std::string lowerAscii(std::string value) {
    for (char& c : value) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return value;
}

template <class Reader>
std::optional<std::string> readIrxModuleName(Reader&& read) {
    std::array<uint8_t, 0x34> hdr{};
    if (!read(0, std::span<uint8_t>(hdr)) || std::memcmp(hdr.data(), "\x7f" "ELF", 4) ||
        hdr[4] != 1 || hdr[5] != 1) return std::nullopt;
    const uint32_t shoff=readLe32(hdr.data()+0x20);
    const uint16_t entsize=readLe16(hdr.data()+0x2e), count=readLe16(hdr.data()+0x30), stridx=readLe16(hdr.data()+0x32);
    if (entsize!=40 || count<1 || count>64 || stridx>=count ||
        uint64_t(shoff)+uint64_t(count)*40>IopRamSize) return std::nullopt;
    std::array<uint8_t,40> sh{};
    if (!read(shoff+uint32_t(stridx)*40, std::span<uint8_t>(sh))) return std::nullopt;
    const uint32_t stroff=readLe32(sh.data()+16), strsize=readLe32(sh.data()+20);
    if (strsize<2 || strsize>65536 || uint64_t(stroff)+strsize>IopRamSize) return std::nullopt;
    std::vector<uint8_t> strings(strsize);
    if (!read(stroff, std::span<uint8_t>(strings))) return std::nullopt;
    for (uint32_t i=0;i<count;i++) {
        if (!read(shoff+i*40, std::span<uint8_t>(sh))) return std::nullopt;
        const uint32_t nameoff=readLe32(sh.data()), off=readLe32(sh.data()+16), size=readLe32(sh.data()+20);
        if (nameoff>=strings.size()) return std::nullopt;
        size_t nameend=nameoff;
        while (nameend<strings.size() && strings[nameend]) ++nameend;
        if (nameend==strings.size()) return std::nullopt;
        if (nameend-nameoff!=7 || std::memcmp(strings.data()+nameoff,".iopmod",7)) continue;
        if (size<27 || off>=IopRamSize || uint64_t(off)+size>IopRamSize) return std::nullopt;
        std::vector<uint8_t> buf(size<128?size:128);
        if (!read(off, std::span<uint8_t>(buf))) return std::nullopt;
        size_t end=26;
        while (end<buf.size() && buf[end]) ++end;
        if (end==buf.size() || end==26) return std::nullopt;
        for (size_t j=26;j<end;j++) if (buf[j]<0x20 || buf[j]>0x7e) return std::nullopt;
        return std::string(reinterpret_cast<const char*>(buf.data()+26),end-26);
    }
    return std::nullopt;
}
}
