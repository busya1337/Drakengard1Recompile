#include "ee_spawn_diagnostic.h"
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <vector>

namespace {
void check(bool value) { static unsigned index{}; if(!value)throw std::runtime_error("EE spawn observation regression "+std::to_string(index)); ++index; }
template<class T>
void store(std::vector<uint8_t>& ram,uint32_t address,const T& value) {
    std::memcpy(ram.data()+address,&value,sizeof(value));
}
}

int main() {
    try {
        constexpr uint32_t list=0x1000,object=0x2000,caim=0x3b05f0;
        std::vector<uint8_t> ram(drakengard::EeSpawnDiagnostic::RamSize);
        const uint32_t objectRef=object,vtable=0x12345678,ui=4,vm=7;
        const uint16_t field24=0x1234,field26=0x5678;
        const std::array<float,4> position{1.25f,-2.5f,3.75f,1.0f};
        const float distance=9.125f;
        const std::array<float,4> copyAfterClamp{10.0f,20.0f,30.0f,40.0f};
        const std::array<uint32_t,4> lowerLimit{0x7fffffffu,0xffffffffu,0x3f800000u,0x40000000u};
        const std::array<uint32_t,4> upperLimit{0xffffffffu,0x7fffffffu,0x40400000u,0x40800000u};
        store(ram,list,objectRef);store(ram,object+0x90,vtable);
        store(ram,object+0x24,field24);store(ram,object+0x26,field26);
        store(ram,object+0x80,position);store(ram,object+0xe4,distance);
        store(ram,0x4fbd30,ui);store(ram,0x3b4f44,vm);
        store(ram,caim+0x220,copyAfterClamp);
        store(ram,caim+0x230,lowerLimit);store(ram,caim+0x240,upperLimit);
        const auto before=ram;

        drakengard::EeSpawnDiagnostic probe;
        const auto initial=probe.observe(ram.data(),list,1,objectRef,1);
        check(initial.find("[ee-spawn] call=1")!=std::string::npos);
        check(initial.find("ui@0x4fbd30=0x4")!=std::string::npos);
        check(initial.find("vm@0x3b4f44=0x7")!=std::string::npos);
        check(initial.find("ref=0x2000 list=0x1000")!=std::string::npos);
        check(initial.find("addr=0x2000 +0x90=0x12345678 +0x24=0x1234 +0x26=0x5678")!=std::string::npos);
        check(initial.find("+0x80=(1.25,-2.5,3.75,1) +0xe4=9.125")!=std::string::npos);
        check(initial.find("caim+0x220=(10,20,30,40)")!=std::string::npos);
        check(initial.find("caim+0x230_bits=(0x7fffffff,0xffffffff,0x3f800000,0x40000000)")!=std::string::npos);
        check(initial.find("caim+0x240_bits=(0xffffffff,0x7fffffff,0x40400000,0x40800000)")!=std::string::npos);
        check(ram==before);

        for(unsigned i=1;i<16;++i) store(ram,list+i*4,objectRef);
        drakengard::EeSpawnDiagnostic objectLimit;
        const auto cappedObjects=objectLimit.observe(ram.data(),list,17,objectRef,1);
        check(cappedObjects.find("{i=10 addr=")!=std::string::npos);
        check(cappedObjects.find("{i=a addr=")==std::string::npos);
        check(cappedObjects.find("{i=16 ")==std::string::npos);
        for(unsigned i=1;i<16;++i) store(ram,list+i*4,uint32_t{});
        drakengard::EeSpawnDiagnostic nullList;
        check(nullList.observe(ram.data(),0,1,0,1).find("objects=[]")!=std::string::npos);
        drakengard::EeSpawnDiagnostic unalignedList;
        check(unalignedList.observe(ram.data(),list+1,1,0,1).find("objects=[]")!=std::string::npos);
        drakengard::EeSpawnDiagnostic stopAtZeroProbe;
        const auto stopAtZero=stopAtZeroProbe.observe(ram.data(),list,16,0,1);
        check(stopAtZero.find("{i=0 addr=0x2000 ")!=std::string::npos);
        check(stopAtZero.find("{i=1 ")==std::string::npos);

        check(probe.observe(ram.data(),list,1,objectRef,2).empty());
        const auto changed=probe.observe(ram.data(),list,2,objectRef,3);
        check(changed.find("call=3")!=std::string::npos);
        check(changed.find("count=2")!=std::string::npos);
        for(unsigned call=4;call<=11;++call)
            check(probe.observe(ram.data(),list,2,objectRef,call).find("call="+std::to_string(call))!=std::string::npos);
        for(unsigned call=12;call<60;++call)
            check(probe.observe(ram.data(),list,2,objectRef,call).empty());
        check(probe.observe(ram.data(),list,2,objectRef,60).find("call=60")!=std::string::npos);

        drakengard::EeSpawnDiagnostic bounds;
        const auto edge=bounds.observe(ram.data(),0x1ffffffcu,0xffffffffu,0,1);
        check(edge.find("objects=[]")!=std::string::npos);
        const auto noRam=bounds.observe(nullptr,list,1,0,2);
        check(noRam.find("call=2")!=std::string::npos);
        drakengard::EeSpawnDiagnostic capped;
        unsigned lines=0;
        uint64_t call=1;
        if(!capped.observe(ram.data(),list,1,0,call++).empty()) ++lines;
        for(unsigned change=0;change<64;++change) {
            const auto count=change+2;
            if(!capped.observe(ram.data(),list,count,0,call++).empty()) ++lines;
            for(unsigned after=0;after<8;++after)
                if(!capped.observe(ram.data(),list,count,0,call++).empty()) ++lines;
        }
        check(lines==256);
        check(ram==before);

        std::ostringstream captured;
        auto* old=std::cerr.rdbuf(captured.rdbuf());
#ifdef _WIN32
        _putenv_s("DRAKENGARD_EE_SPAWN_STATS","");
#else
        unsetenv("DRAKENGARD_EE_SPAWN_STATS");
#endif
        drakengard::diagnoseEeSpawn(ram.data(),list,1,0,1);
        std::cerr.rdbuf(old);
        check(captured.str().empty());
        check(!drakengard::diagnoseEeLocation(ram.data(),0x149bd8,0x14e7ec,0,0x5000,0,0,0,0));
#ifdef _WIN32
        _putenv_s("DRAKENGARD_EE_SPAWN_STATS","1");
#else
        setenv("DRAKENGARD_EE_SPAWN_STATS","1",1);
#endif
        old=std::cerr.rdbuf(captured.rdbuf());
        check(drakengard::diagnoseEeSpawn(ram.data(),list,1,0,1));
        std::cerr.rdbuf(old);
        check(captured.str().find("[ee-spawn] call=1")!=std::string::npos);

        const std::array<float,3> current{1.5f,-2.25f,3.75f},mapPoint{4.0f,5.0f,6.0f};
        const std::array<float,3> areaA{-1.0f,-2.0f,-3.0f},areaB{7.0f,8.0f,9.0f};
        const std::array<float,3> transform{10.0f,11.0f,12.0f},coordinate{20.0f,21.0f,22.0f};
        store(ram,0x3b0670,current);store(ram,0x5000,std::array<char,9>{'C','o','o','r','d','\n','"','X','\0'});
        store(ram,0x6000+0x50,transform);store(ram,0x7000+0x30,coordinate);
        store(ram,0x8000,mapPoint);store(ram,0x9000,areaA);store(ram,0xa000,areaB);
        for(const auto [address,text]:{std::pair{0x55b068u,"ErrA"},std::pair{0x55b098u,"ErrB"},
                                      std::pair{0x55b6a8u,"ErrC"},std::pair{0x55b280u,"ErrD"},
                                      std::pair{0x55b2b0u,"ErrE"}})
            std::memcpy(ram.data()+address,text,5);
        const auto locationBefore=ram;
        captured.str({});captured.clear();
        old=std::cerr.rdbuf(captured.rdbuf());
        auto location=[&](uint32_t entry,uint32_t ra,uint32_t a0,uint32_t a1,
                          uint32_t r5=0,uint32_t r6=0,uint32_t r7=0,uint32_t s2=0) {
            return drakengard::diagnoseEeLocation(ram.data(),entry,ra,a0,a1,r5,r6,r7,s2);
        };
        check(location(0x149bd8,0x14e7ec,0,0x5000));
        check(location(0x149bd8,0x14cfcc,0,0x5000));
        check(location(0x149bd8,0x14f7c4,0,0x5000));
        check(location(0x149d58,0x14e818,7,0));
        for(const auto error:{0x55b068u,0x55b098u,0x55b6a8u,0x55b280u,0x55b2b0u})
            check(location(0x14b3f0,0,error,0));
        check(location(0x12b15c,0x14d04c,0,0,42,0x8000,3));
        check(location(0x142950,0x14f824,0,0,0x9000,0xa000));
        check(location(0x173904,0x123456,0x3b05f0,0x6000));
        check(location(0x173904,0x14e920,0x3b05f0,0x6000,0,0,0,0x7000));
        check(!location(0x149bd8,0x1234,0,0x5000));
        check(!location(0x149d58,0x1234,7,0));
        check(!location(0x14b3f0,0,0x55b069,0));
        check(!location(0x12b15c,0,0,0,42,0x8000,3));
        check(!location(0x142950,0,0,0,0x9000,0xa000));
        check(!location(0x173904,0x14e920,0,0x6000));
        check(location(0x173904,0,0x3b05f0,0xfffffff0));
        check(captured.str().find("name=\"Coord??X\"")!=std::string::npos);
        check(captured.str().find("resolved_index=7")!=std::string::npos);
        check(captured.str().find("id=42 mode=3 mapPoint=(4,5,6)")!=std::string::npos);
        check(captured.str().find("areaA=(-1,-2,-3) areaB=(7,8,9)")!=std::string::npos);
        check(captured.str().find("transform_xyz=(10,11,12) coord_xyz=(20,21,22)")!=std::string::npos);
        check(captured.str().find("transform_xyz=unavailable")!=std::string::npos);
        const auto firstLocationOutput=captured.str();
        unsigned locationLines=static_cast<unsigned>(std::count(firstLocationOutput.begin(),firstLocationOutput.end(),'\n'));
        for(unsigned i=0;i<70;++i) location(0x149d58,0x14e818,i,0);
        std::cerr.rdbuf(old);
        const auto finalLocationOutput=captured.str();
        const auto allLocationLines=static_cast<unsigned>(std::count(finalLocationOutput.begin(),finalLocationOutput.end(),'\n'));
        check(locationLines==14);
        check(allLocationLines==64);
        check(ram==locationBefore);
        std::cout<<"EE spawn observation bounds, sampling, fields and read-only behavior passed\n";
        return 0;
    } catch(const std::exception& error) { std::cerr<<error.what()<<'\n';return 1; }
}
