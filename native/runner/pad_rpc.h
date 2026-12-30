#pragma once
#include <array>
#include <cstdint>
#include <cstddef>
#include <span>
#include <cstring>
#include "../iop_probe/dualshock2.h"

namespace drakengard {
inline constexpr uint32_t PadMainSid=0x80000100u, PadExtSid=0x80000101u, PadModVersion=0x0405u;
inline constexpr uint32_t PadCmdOpen=0x01, PadCmdInfoAct=0x03, PadCmdInfoComb=0x04, PadCmdInfoMode=0x05;
inline constexpr uint32_t PadCmdSetMainMode=0x06, PadCmdSetActDir=0x07, PadCmdSetActAlign=0x08;
inline constexpr uint32_t PadCmdGetBtnMask=0x09, PadCmdSetBtnInfo=0x0a, PadCmdSetVref=0x0b;
inline constexpr uint32_t PadCmdGetPortMax=0x0c, PadCmdGetSlotMax=0x0d, PadCmdClose=0x0e;
inline constexpr uint32_t PadCmdEnd=0x0f, PadCmdInit=0x10, PadCmdGetModVer=0x12, PadCmd14=0x14;
inline constexpr uint8_t PadStateStable=6, PadReqComplete=0, PadIdDigital=0x41, PadIdAnalog=0x79, PadModelDualShock2=3;
inline constexpr size_t PadEeAreaBytes=256, PadDataNewBytes=128;

struct PadDataNew {
    std::array<uint8_t,32> data{};
    std::array<uint32_t,2> actDirData{};
    std::array<uint32_t,2> actAlignData{};
    std::array<std::array<uint8_t,4>,8> actData{};
    std::array<uint16_t,4> modeTable{};
    uint32_t frame{}, findPadRetries{}, length{};
    uint8_t modeConfig{}, modeCurId{}, model{}, buttonDataReady{}, nrOfModes{}, modeCurOffs{};
    uint8_t nrOfActuators{}, numActComb{}, valC6{}, mode{}, lock{}, actDirSize{};
    uint8_t state{}, reqState{}, currentTask{}, runTask{}, stat70bit{};
    std::array<uint8_t,11> padding{};
};
static_assert(sizeof(PadDataNew)==128);
static_assert(offsetof(PadDataNew,frame)==88 && offsetof(PadDataNew,length)==96);
static_assert(offsetof(PadDataNew,modeCurId)==101 && offsetof(PadDataNew,buttonDataReady)==103);
static_assert(offsetof(PadDataNew,nrOfModes)==104 && offsetof(PadDataNew,modeCurOffs)==105);
static_assert(offsetof(PadDataNew,state)==112 && offsetof(PadDataNew,reqState)==113);
static_assert(offsetof(PadDataNew,padding)==117);

inline VirtualPadInput neutralPadInput() {
    VirtualPadInput input; input.connected=true; input.buttons=0xffff; input.axes={0x7f,0x7f,0x7f,0x7f};
    input.pressure.fill(0xff); return input;
}
inline void buildPadButtonData(std::array<uint8_t,32>& out,const VirtualPadInput& input,uint8_t modeCurId) {
    out.fill(0); out[0]=0; out[1]=modeCurId;
    const uint16_t buttons=input.connected?input.buttons:0xffff;
    out[2]=uint8_t(buttons); out[3]=uint8_t(buttons>>8);
    for(size_t i=0;i<4;i++) out[4+i]=input.connected?input.axes[i]:0x7f;
    for(size_t i=0;i<12;i++) out[8+i]=input.connected?input.pressure[i]:0xff;
}
inline PadDataNew makePadData(const VirtualPadInput& input,uint32_t frame,uint8_t modeIndex,uint8_t lock=0) {
    PadDataNew out{};
    out.modeCurId=modeIndex?PadIdAnalog:PadIdDigital;
    buildPadButtonData(out.data,input,out.modeCurId);
    out.actData[0]={1,0,0x2c,0}; out.actData[1]={1,0,0x3c,0};
    out.modeTable={4,7,0,0}; out.frame=frame; out.length=32; out.modeConfig=2;
    out.model=PadModelDualShock2; out.buttonDataReady=1; out.nrOfModes=2; out.modeCurOffs=modeIndex;
    out.nrOfActuators=2; out.mode=modeIndex; out.lock=lock; out.state=PadStateStable;
    out.reqState=PadReqComplete; out.currentTask=1;
    // libpad requires the DS2 capability descriptor copied by PADMAN.
    out.padding[4]=0xff; out.padding[5]=0xff; out.padding[6]=0x03; out.padding[7]=0x00;
    return out;
}
inline uint32_t readPadWord(std::span<const uint8_t> bytes,size_t index) {
    const size_t offset=index*4;
    return offset+4<=bytes.size()?uint32_t(bytes[offset])|(uint32_t(bytes[offset+1])<<8)|
        (uint32_t(bytes[offset+2])<<16)|(uint32_t(bytes[offset+3])<<24):0;
}
inline void writePadWord(std::span<uint8_t> bytes,size_t index,uint32_t value) {
    const size_t offset=index*4;
    if(offset+4>bytes.size()) return;
    for(size_t i=0;i<4;i++) bytes[offset+i]=uint8_t(value>>(i*8));
}
}
