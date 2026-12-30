#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>

namespace drakengard {
class EeSpawnDiagnostic {
public:
    std::string observe(const uint8_t* ram,uint32_t list,uint32_t count,uint32_t target,uint64_t call) {
        const bool initial=!initialized_;
        const bool changed=initialized_ && count!=previousCount_ && changes_<64;
        if (!initialized_) initialized_=true;
        else if (count!=previousCount_ && changes_<64) {
            ++changes_;
            afterChange_=8;
        }
        previousCount_=count;
        const bool afterChange=afterChange_ && !changed;
        if (afterChange) --afterChange_;
        if ((!initial && !changed && !afterChange && call%60) || logged_>=256) return {};
        ++logged_;

        std::ostringstream line;
        line << "[ee-spawn] call=" << call << std::hex
             << " ui@0x4fbd30=0x" << word(ram,0x4fbd30)
             << " vm@0x3b4f44=0x" << word(ram,0x3b4f44)
             << " ref=0x" << target << " list=0x" << physical(list)
             << std::dec << " count=" << count;
        const auto caim=0x3b05f0u;
        for (const auto offset:{0x220u,0x230u,0x240u}) {
            line << std::hex << " caim+0x" << offset;
            if (offset==0x220u) line << '=' << vector(ram,caim+offset);
            else line << "_bits=" << rawVector(ram,caim+offset);
        }
        const uint32_t listPhysical=physical(list);
        const unsigned entries=std::min(count,16u);
        line << " objects=[";
        bool first=true;
        for (unsigned i=0;listPhysical && !(listPhysical&3u) && i<entries;++i) {
            uint32_t ref{};
            if (listPhysical>RamSize-sizeof(ref)-i*sizeof(ref) ||
                !read(ram,listPhysical+i*sizeof(ref),ref)) break;
            if (!ref) break;
            const uint32_t object=physical(ref);
            if (!first) line << ',';
            first=false;
            line << "{i=" << std::dec << i << " addr=0x" << std::hex << object;
            if (object && !(object&3u) && object<=RamSize-0xe8u) {
                uint32_t vtable{};
                uint16_t field24{},field26{};
                std::array<float,4> xyzw{};
                float distance{};
                read(ram,object+0x90,vtable);
                read(ram,object+0x24,field24);
                read(ram,object+0x26,field26);
                read(ram,object+0x80,xyzw);
                read(ram,object+0xe4,distance);
                line << " +0x90=0x" << vtable << " +0x24=0x" << field24
                     << " +0x26=0x" << field26 << std::setprecision(9)
                     << std::defaultfloat << " +0x80=(" << xyzw[0] << ','
                     << xyzw[1] << ',' << xyzw[2] << ',' << xyzw[3]
                     << ") +0xe4=" << distance;
            }
            line << '}';
        }
        line << "]\n";
        return line.str();
    }

    std::string observeLocation(const uint8_t* ram,uint32_t entry,uint32_t ra,uint32_t a0,
                                uint32_t a1,uint32_t r5,uint32_t r6,uint32_t r7,uint32_t s2) {
        if (locationLines_>=64) return {};
        ++locationLines_;
        std::ostringstream line;
        line << "[ee-location] entry=0x" << std::hex << entry << " ra=0x" << ra
             << " a0=0x" << a0 << " a1=0x" << a1 << " caim="
             << vector3(ram,0x3b0670u,0);
        switch (entry) {
        case 0x149bd8:
            line << " name=\"" << ascii(ram,a1) << '"';
            break;
        case 0x149d58:
            line << std::dec << " resolved_index=" << a0;
            break;
        case 0x14b3f0:
            line << " error_ptr=0x" << a0 << " error=\"" << ascii(ram,a0) << '"';
            break;
        case 0x12b15c:
            line << std::dec << " id=" << r5 << " mode=" << r7
                 << " mapPoint=" << vector3(ram,r6,0);
            break;
        case 0x142950:
            line << " areaA=" << vector3(ram,r5,0) << " areaB=" << vector3(ram,r6,0);
            break;
        case 0x173904:
            line << " transform_xyz=" << vector3(ram,a1,0x50);
            if (ra==0x14e920) line << " coord_xyz=" << vector3(ram,s2,0x30);
            break;
        default:
            return {};
        }
        line << '\n';
        return line.str();
    }

    static constexpr uint32_t RamSize=32u*1024u*1024u;

private:
    static uint32_t physical(uint32_t address) { return address&0x1fffffffu; }

    static bool valid(const uint8_t* ram,uint32_t address,size_t size) {
        address=physical(address);
        return ram && size<=RamSize && address<=RamSize-size;
    }

    template<class T>
    static bool read(const uint8_t* ram,uint32_t address,T& value) {
        if (!valid(ram,address,sizeof(T))) return false;
        address=physical(address);
        std::memcpy(&value,ram+address,sizeof(T));
        return true;
    }

    static uint32_t word(const uint8_t* ram,uint32_t address) {
        uint32_t value{};
        read(ram,address,value);
        return value;
    }

    static std::string vector(const uint8_t* ram,uint32_t address) {
        std::array<float,4> value{};
        if (!read(ram,address,value)) return "unavailable";
        std::ostringstream text;
        text << std::setprecision(9) << std::defaultfloat << '('
             << value[0] << ',' << value[1] << ',' << value[2] << ',' << value[3] << ')';
        return text.str();
    }

    static std::string rawVector(const uint8_t* ram,uint32_t address) {
        std::array<uint32_t,4> value{};
        if (!read(ram,address,value)) return "unavailable";
        std::ostringstream text;
        text << std::hex << "(0x" << value[0] << ",0x" << value[1]
             << ",0x" << value[2] << ",0x" << value[3] << ')';
        return text.str();
    }

    static std::string vector3(const uint8_t* ram,uint32_t base,uint32_t offset) {
        const uint32_t address=physical(base);
        if (offset>RamSize-3*sizeof(float) || address>RamSize-offset-3*sizeof(float))
            return "unavailable";
        std::array<float,3> value{};
        if (!read(ram,address+offset,value)) return "unavailable";
        std::ostringstream text;
        text << std::setprecision(9) << std::defaultfloat << '('
             << value[0] << ',' << value[1] << ',' << value[2] << ')';
        return text.str();
    }

    static std::string ascii(const uint8_t* ram,uint32_t address) {
        address=physical(address);
        if (!valid(ram,address,1)) return "unavailable";
        std::string text;
        for (unsigned i=0;i<16 && address<=RamSize-1-i;++i) {
            char value{};
            std::memcpy(&value,ram+address+i,1);
            if (!value) break;
            const auto c=static_cast<unsigned char>(value);
            text.push_back(c>=0x20 && c<=0x7e && c!='"' && c!='\\' ? value : '?');
        }
        return text;
    }

    uint32_t previousCount_{};
    unsigned changes_{};
    unsigned afterChange_{};
    unsigned logged_{};
    unsigned locationLines_{};
    bool initialized_{};
};

inline EeSpawnDiagnostic& eeSpawnDiagnostic() {
    static EeSpawnDiagnostic diagnostic;
    return diagnostic;
}

inline bool diagnoseEeSpawn(uint8_t* ram,uint32_t list,uint32_t count,uint32_t target,uint64_t call) {
    const char* enabled=std::getenv("DRAKENGARD_EE_SPAWN_STATS");
    if (!enabled || enabled[0]!='1' || enabled[1]!='\0') return false;
    const auto line=eeSpawnDiagnostic().observe(ram,list,count,target,call);
    if (!line.empty()) std::cerr.write(line.data(),static_cast<std::streamsize>(line.size()));
    return !line.empty();
}

inline bool diagnoseEeLocation(const uint8_t* ram,uint32_t entry,uint32_t ra,uint32_t a0,
                               uint32_t a1,uint32_t r5,uint32_t r6,uint32_t r7,uint32_t s2) {
    const bool candidate=(entry==0x149bd8 && (ra==0x14e7ec || ra==0x14cfcc || ra==0x14f7c4)) ||
        (entry==0x149d58 && ra==0x14e818) ||
        (entry==0x14b3f0 && (a0==0x55b068 || a0==0x55b098 || a0==0x55b280 ||
                             a0==0x55b2b0 || a0==0x55b6a8)) ||
        (entry==0x12b15c && ra==0x14d04c) ||
        (entry==0x142950 && ra==0x14f824) ||
        (entry==0x173904 && a0==0x3b05f0);
    if (!candidate) return false;
    const char* enabled=std::getenv("DRAKENGARD_EE_SPAWN_STATS");
    if (!enabled || enabled[0]!='1' || enabled[1]!='\0') return false;
    const auto line=eeSpawnDiagnostic().observeLocation(ram,entry,ra,a0,a1,r5,r6,r7,s2);
    if (!line.empty()) std::cerr.write(line.data(),static_cast<std::streamsize>(line.size()));
    return !line.empty();
}
}
