#pragma once

#include "perf_metrics.h"
#include "perf_state.h"
#include "gs_cpu_phases.h"
#include "native_phase_time.h"
#include "gs_gpu_context.h"
#include "perf_bars.h"
#include "gs_present_rate.h"

#include <raylib.h>
#include <chrono>
#include <cstdio>
#include <iostream>

namespace drakengard {
enum class ControlKey;
ControlKey hostControlKeyFromRaylibKey(int key);
bool hostControlKeyBound(ControlKey key);
inline PerfOverlayMetrics perfMetrics;
inline PerfOverlayLevel perfSeenLevel = perfOverlayLevel.load(std::memory_order_relaxed);
inline uint64_t perfNow() { return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
    std::chrono::steady_clock::now().time_since_epoch()).count()); }
inline void perfOverlayReset() { perfMetrics.reset(); perfSeenLevel=perfOverlayLevel.load(std::memory_order_relaxed); }
inline void perfOverlayBeginFrame(){if(perfOverlayLevel.load(std::memory_order_relaxed)!=PerfOverlayLevel::Off)perfMetrics.beginFrame(perfNow());}
inline void perfOverlayEndUpload(){if(perfOverlayLevel.load(std::memory_order_relaxed)!=PerfOverlayLevel::Off)perfMetrics.endUpload(perfNow());}
inline void perfOverlayBeginDraw(){if(perfOverlayLevel.load(std::memory_order_relaxed)!=PerfOverlayLevel::Off)perfMetrics.beginDraw(perfNow());}
inline void perfOverlayEndDraw(){if(perfOverlayLevel.load(std::memory_order_relaxed)!=PerfOverlayLevel::Off)perfMetrics.endDraw(perfNow());}
inline void perfOverlayBeginPresent(){if(perfOverlayLevel.load(std::memory_order_relaxed)!=PerfOverlayLevel::Off)perfMetrics.beginPresent(perfNow());}
inline PerfFrameTiming perfOverlayTakeFrameTiming(){return perfMetrics.timing();}
inline void perfOverlayToggleFromMain() {
    const auto level=cyclePerfOverlayLevel();perfMetrics.setLevel(static_cast<int>(level));perfSeenLevel=level;
    std::cerr<<"[perf-overlay] level="<<perfOverlayLevelName(level)<<'\n';
}
inline void perfOverlayHandleInput() {
    if(!liveFpsOverlayHidden().load(std::memory_order_relaxed) && IsKeyPressed(KEY_F9)&&
       !hostControlKeyBound(hostControlKeyFromRaylibKey(KEY_F9))) perfOverlayToggleFromMain();
}

inline PerfOverlayInstrumentation perfOverlaySample() {
    PerfOverlayInstrumentation out;
    const auto cpu=gsCpuPhaseSnapshot(); const double scale=gsCpuPhaseNsPerTick()/1e6;
    for(unsigned i=0;i<gsCpuPhaseCount;++i){out.cpuSelfMs[i]=cpu.selfTicks[i]*scale;out.cpuInclMs[i]=cpu.inclTicks[i]*scale;out.cpuCalls[i]=cpu.calls[i];}
    const auto native=NativePhaseSnapshot{};out.nativeMs={native.iop/1e6,native.vif1/1e6,native.vu1/1e6,native.xgkick/1e6,native.latch/1e6};
    const auto latch=gsLatchSnapshot();for(std::size_t i=0;i<latch.size();++i)out.latchMs[i]=latch[i]/1e6;
    const auto gpu=perfGpuSnapshot();out.gpu={gpu.queryTotalNs,gpu.queryCount,gpu.queryMaxNs,gpu.submits,gpu.drawCommands,gpu.dispatchBarriers,
        gpu.uploadBytes,gpu.readbackBytes,gpu.uploadCalls,gpu.readbackCalls,gpu.submitCpuNs,gpu.queryDrops};
    out.gpuAvailable=useGpuRaster();return out;
}
inline void perfOverlayObservePresented(std::optional<uint64_t> tick, uint64_t nowNs=perfNow(),
                                        std::optional<PerfFrameTiming> timing=std::nullopt) {
    const auto level=perfOverlayLevel.load(std::memory_order_relaxed);if(level==PerfOverlayLevel::Off)return;
    if(level!=perfSeenLevel){perfMetrics.setLevel(static_cast<int>(level));perfSeenLevel=level;}
    perfMetrics.observePresented(nowNs,tick,level==PerfOverlayLevel::Profiler?perfOverlaySample():PerfOverlayInstrumentation{},timing);
}
inline void perfText(const char* fmt,double a,double b=0,double c=0,double d=0){
    char text[256];std::snprintf(text,sizeof(text),fmt,a,b,c,d);DrawText(text,0,0,14,WHITE);
}
inline void perfOverlayDraw() {
    auto level=perfOverlayLevel.load(std::memory_order_relaxed);
    if(level==PerfOverlayLevel::Off)return;
    const auto&s=perfMetrics.snapshot();
    const int screenWidth=std::max(1,GetScreenWidth()),screenHeight=std::max(1,GetScreenHeight());
    const int x=std::min(12,screenWidth-1),y=std::min(12,screenHeight-1);
    const int preferredWidth=level==PerfOverlayLevel::Profiler?860:level==PerfOverlayLevel::Detailed?420:340;
    const int preferredHeight=level==PerfOverlayLevel::Profiler?600:level==PerfOverlayLevel::Detailed?154:40;
    const int w=std::min(preferredWidth,screenWidth-x),h=std::min(preferredHeight,screenHeight-y);
    BeginScissorMode(x,y,w,h);
    struct ScissorGuard { ~ScissorGuard(){EndScissorMode();} } scissorGuard;
    DrawRectangle(x,y,w,h,Color{0,0,0,190});
    char line[256];
    if(level==PerfOverlayLevel::Simple){
        std::snprintf(line,sizeof(line),"GS FPS: %.1f  UI frame: %.1f ms  [F9]",s.warmed?s.gsFps:0.0,s.warmed?s.frameAvgMs:0.0);
        if(!s.warmed)std::snprintf(line,sizeof(line),"GS FPS: --  UI frame: -- ms  [F9]");
        DrawText(line,x+10,y+10,18,WHITE);return;
    }
    const bool profiler=level==PerfOverlayLevel::Profiler;
    const int panelWidth=profiler?std::max(0,(w-30)/2):0, rightX=profiler?x+15+panelWidth:0;
    const int trackWidth=profiler?std::max(0,std::min(76,panelWidth/5-4)):0;
    constexpr int cellPadding=12;
    const auto scales=profiler?perfBarScales(s):PerfBarScales{};
    if(level==PerfOverlayLevel::Profiler){
        auto summary=[&](const char* label,double value,int decimals,PerfBarKind kind,double scale,int bx,int by,int cw){
            char text[48];DrawText(label,bx,by,12,Color{205,210,220,255});
            if(!s.warmed)std::snprintf(text,sizeof(text),"--");
            else std::snprintf(text,sizeof(text),"%.*f",decimals,perfBarDisplayedValue(value,decimals));
            const int vw=MeasureText(text,12);DrawText(text,bx+cw-cellPadding-vw,by,12,WHITE);
            const int tw=std::min(trackWidth,std::max(0,cw-cellPadding));
            const auto c=perfBarColor(kind);const int bw=perfBarWidth(s.warmed?perfBarDisplayedValue(value,decimals):0,scale,tw);
            const int tx=bx+cw-cellPadding-tw;
            if(bw>0)DrawRectangle(tx,by+14,bw,5,Color{c.r,c.g,c.b,255});
        };
        const int cw=(w-20)/4;
        const char* labels[]={"GS FPS","UI FPS","frame avg ms","frame max ms"};
        const double vals[]={s.gsFps,s.uiFps,s.frameAvgMs,s.frameMaxMs};
        const int decs[]={1,1,2,2};
        const PerfBarKind kinds[]={PerfBarKind::Fps,PerfBarKind::Fps,PerfBarKind::FrameTotal,PerfBarKind::FrameTotal};
        const double limits[]={scales.fps,scales.fps,scales.frameMilliseconds,scales.frameMilliseconds};
        summary(w>=760?"PROFILER [F9] GS FPS":"PROF [F9] GS FPS",vals[0],decs[0],kinds[0],limits[0],x+10,y+5,cw-4);
        for(int i=1;i<4;++i)summary(labels[i],vals[i],decs[i],kinds[i],limits[i],x+10+i*cw,y+5,cw-4);
    const char* labels2[]={"upload ms","draw ms","present ms","other ms"};
        const double vals2[]={s.uploadMs,s.drawMs,s.presentMs,s.otherMs};
        const PerfBarKind kinds2[]={PerfBarKind::Upload,PerfBarKind::UiDraw,PerfBarKind::Present,PerfBarKind::Other};
        for(int i=0;i<4;++i)summary(labels2[i],vals2[i],2,kinds2[i],scales.framePhaseMilliseconds,x+10+i*cw,y+25,cw-4);
    }else{
        std::snprintf(line,sizeof(line),"DETAIL [F9]  GS %.1f  UI %.1f  frame %.2f / %.2f ms",
            s.gsFps,s.uiFps,s.frameAvgMs,s.frameMaxMs);
        if(!s.warmed)std::snprintf(line,sizeof(line),"DETAIL [F9]  GS --  UI --  frame --");
        DrawText(line,x+10,y+8,16,WHITE);
        std::snprintf(line,sizeof(line),"upload %.2f  draw %.2f  present %.2f  other %.2f ms",s.uploadMs,s.drawMs,s.presentMs,s.otherMs);
        DrawText(line,x+10,y+29,14,WHITE);
    }
    if(level==PerfOverlayLevel::Detailed){
        if(w<=20||h<=58)return;
        const auto graphSize=perfMetrics.graphSize();const int gy=y+58,gh=80,gw=w-20;
        DrawLine(x+10,gy+gh-int(20.0*gh/50),x+10+gw,gy+gh-int(20.0*gh/50),Color{220,170,70,180});
        DrawLine(x+10,gy+gh-int(33.3*gh/50),x+10+gw,gy+gh-int(33.3*gh/50),Color{220,90,70,180});
        for(std::size_t i=1;i<graphSize;++i){const double prev=perfMetrics.graphAt(i-1),value=perfMetrics.graphAt(i);
            int xx=x+10+int((i-1)*gw/std::max<std::size_t>(1,graphSize-1));
            int nx=x+10+int(i*gw/std::max<std::size_t>(1,graphSize-1));
            DrawLine(xx,gy+gh-int(std::min(50.0,prev)*gh/50),nx,gy+gh-int(std::min(50.0,value)*gh/50),
                value>33.3?RED:value>20?GOLD:GREEN);}
        return;
    }
    const int graphY=y+50, graphH=52, graphW=w-20;
    if(w>20&&h>graphY-y+graphH){
        DrawLine(x+10,graphY+graphH-int(20.0*graphH/50),x+10+graphW,graphY+graphH-int(20.0*graphH/50),Color{220,170,70,180});
        DrawLine(x+10,graphY+graphH-int(33.3*graphH/50),x+10+graphW,graphY+graphH-int(33.3*graphH/50),Color{220,90,70,180});
        const auto graphSize=perfMetrics.graphSize();
        for(std::size_t i=1;i<graphSize;++i){
            const double prev=perfMetrics.graphAt(i-1),value=perfMetrics.graphAt(i);
            const int xx=x+10+int((i-1)*graphW/std::max<std::size_t>(1,graphSize-1));
            const int nx=x+10+int(i*graphW/std::max<std::size_t>(1,graphSize-1));
            DrawLine(xx,graphY+graphH-int(std::min(50.0,prev)*graphH/50),
                nx,graphY+graphH-int(std::min(50.0,value)*graphH/50),value>33.3?RED:value>20?GOLD:GREEN);
        }
    }
    int left=y+112,right=y+112;
    auto textAt=[&](const char*t,int col,int& row){DrawText(t,col,row,12,WHITE);row+=15;};
    auto bar=[&](int bx,int by,double value,int decimals,PerfBarKind kind,PerfBarUnit unit){
        const int shown=perfBarWidth(perfBarDisplayedValue(value,decimals),perfBarScale(scales,unit),trackWidth);
        const auto c=perfBarColor(kind);
        if(shown>0)DrawRectangle(bx,by,shown,6,Color{c.r,c.g,c.b,255});
    };
    auto cell=[&](const char* label,double value,int decimals,PerfBarKind kind,PerfBarUnit unit,int bx,int by,int cellWidth){
        char valueText[48];std::snprintf(valueText,sizeof(valueText),"%.*f",decimals,perfBarDisplayedValue(value,decimals));
        DrawText(label,bx,by,12,Color{205,210,220,255});
        const int valueWidth=MeasureText(valueText,12);
        DrawText(valueText,bx+cellWidth-cellPadding-valueWidth,by,12,WHITE);
        const int tw=std::min(trackWidth,std::max(0,cellWidth-cellPadding));
        const int shown=perfBarWidth(perfBarDisplayedValue(value,decimals),perfBarScale(scales,unit),tw);
        const auto c=perfBarColor(kind);
        const int tx=bx+cellWidth-cellPadding-tw;
        if(shown>0)DrawRectangle(tx,by+14,shown,6,Color{c.r,c.g,c.b,255});
    };
    if(!s.profilerWarmed) {
        textAt("CPU / native / GPU profiler warming up",x+10,left);
    }
    else if(!s.perFrameAvailable){
        textAt("Per-GS-frame metrics unavailable: no GS updates",x+10,left);
        if(!s.gpuAvailable)textAt("GPU: n/a (CPU renderer)",x+w/2,right);
        else if(s.gpuQueryAvailable){
            const int queryCell=panelWidth/2;
            cell("GPU avg",s.gpuAvgQueryMs,2,PerfBarKind::GpuQuery,PerfBarUnit::Milliseconds,rightX,right,queryCell);
            cell("max(all)",s.gpuMaxQueryMs,2,PerfBarKind::GpuQuery,PerfBarUnit::Milliseconds,rightX+queryCell,right,queryCell);
            right+=20;
        }else{
            if(s.gpuQueryIncomplete) {
                std::snprintf(line,sizeof(line),"GPU query incomplete: %llu dropped",static_cast<unsigned long long>(s.gpuQueriesDropped));
                DrawText(line,rightX,right,12,WHITE);right+=15;
            }
            DrawText("GPU query avg n/a",rightX,right,12,WHITE);
            const int queryCell=panelWidth/2;
            cell("max(all)",s.gpuMaxQueryMs,2,PerfBarKind::GpuQuery,PerfBarUnit::Milliseconds,rightX+queryCell,right,queryCell);
            right+=20;
        }
        const int halfPanel=panelWidth/2;
        cell("Upload MB/s",s.uploadMBps,2,PerfBarKind::Upload,PerfBarUnit::MegabytesPerSecond,rightX,right,halfPanel);
        cell("Readback MB/s",s.readbackMBps,2,PerfBarKind::Readback,PerfBarUnit::MegabytesPerSecond,rightX+halfPanel,right,halfPanel);right+=20;
        cell("Upload calls/s",s.uploadCallsPerSecond,1,PerfBarKind::Upload,PerfBarUnit::CallsPerSecond,rightX,right,halfPanel);
        cell("Readback calls/s",s.readbackCallsPerSecond,1,PerfBarKind::Readback,PerfBarUnit::CallsPerSecond,rightX+halfPanel,right,halfPanel);
    }
    else {
        const int cpuLabel=x+10, cpuCell=trackWidth+cellPadding;
        const int colPitch=cpuCell+5, col0=x+10+panelWidth-(3*cpuCell+10);
        DrawText("CPU ms/GS",cpuLabel,left,11,WHITE);
        DrawText("self",col0,left,12,WHITE);DrawText("inclusive",col0+colPitch,left,12,WHITE);
        DrawText("calls",col0+2*colPitch,left,12,WHITE);
        left+=20;
        for(unsigned i=0;i<gsCpuPhaseCount&&left<y+h-8;++i)if(s.cpuCallsPerFrame[i]>0||s.cpuSelfMsPerFrame[i]>0.001||s.cpuInclMsPerFrame[i]>0.001){
            DrawText(gsCpuPhaseNames[i],cpuLabel,left,12,WHITE);
            cell("",s.cpuSelfMsPerFrame[i],2,PerfBarKind::CpuSelf,PerfBarUnit::Milliseconds,col0,left,cpuCell);
            cell("",s.cpuInclMsPerFrame[i],2,PerfBarKind::CpuInclusive,PerfBarUnit::Milliseconds,col0+colPitch,left,cpuCell);
            cell("",s.cpuCallsPerFrame[i],2,PerfBarKind::CpuCalls,PerfBarUnit::Count,col0+2*colPitch,left,cpuCell);
            left+=20;
        }
        DrawText("Native ms/frame",rightX,right,12,WHITE);right+=17;
        const char* nativeNames[]={"iop","vif1","vu1","xgkick","latch"};
        const int nativeCell=panelWidth/5;
        for(int i=0;i<5;++i){
            const int bx=rightX+i*nativeCell;
            DrawText(nativeNames[i],bx,right,11,Color{205,210,220,255});
            char value[32];std::snprintf(value,sizeof(value),"%.2f",perfBarDisplayedValue(s.nativeMsPerFrame[i],2));
            DrawText(value,bx,right+12,11,WHITE);
            bar(bx,right+25,s.nativeMsPerFrame[i],2,PerfBarKind::Native,PerfBarUnit::Milliseconds);
        }
        right+=38;
        DrawText("Latch ms/frame",rightX,right,12,WHITE);right+=17;
        for(unsigned i=0;i<gsLatchPhaseNames.size()&&right<y+h-150;++i)if(s.latchMsPerFrame[i]>0.01){
            DrawText(gsLatchPhaseNames[i],rightX,right,12,WHITE);
            cell("",s.latchMsPerFrame[i],2,PerfBarKind::Latch,PerfBarUnit::Milliseconds,
                rightX+panelWidth-100,right,100);
            right+=20;
        }
        if(!s.gpuAvailable)textAt("GPU: n/a (CPU renderer)",rightX,right);
        else if(!s.gpuQueryAvailable){
            if(s.gpuQueryIncomplete) {
                std::snprintf(line,sizeof(line),"GPU query incomplete: %llu dropped",static_cast<unsigned long long>(s.gpuQueriesDropped));
                textAt(line,rightX,right);
            } else textAt("GPU query warming",rightX,right);
            std::snprintf(line,sizeof(line),"max(all) %.2f ms",s.gpuMaxQueryMs);textAt(line,rightX,right);
            bar(rightX,right-1,s.gpuMaxQueryMs,2,PerfBarKind::GpuQuery,PerfBarUnit::Milliseconds);
            right+=6;
        } else {
            DrawText("GPU query ms",rightX,right,12,WHITE);right+=16;
            const int queryCell=panelWidth/3;
            cell("avg",s.gpuAvgQueryMs,2,PerfBarKind::GpuQuery,PerfBarUnit::Milliseconds,rightX,right,queryCell);
            cell("max(all)",s.gpuMaxQueryMs,2,PerfBarKind::GpuQuery,PerfBarUnit::Milliseconds,rightX+queryCell,right,queryCell);
            cell("frame",s.gpuMsPerFrame,2,PerfBarKind::GpuQuery,PerfBarUnit::Milliseconds,rightX+2*queryCell,right,queryCell);
            right+=22;
        }
        if(s.gpuAvailable) {
            const int queryCell=panelWidth/3,halfPanel=panelWidth/2;
            if(s.perFrameAvailable) {
                DrawText("GPU counters / frame",rightX,right,12,WHITE);right+=16;
                cell("submits",s.gpuSubmitsPerFrame,1,PerfBarKind::GpuSubmits,PerfBarUnit::Count,rightX,right,queryCell);
                cell("draws",s.gpuDrawsPerFrame,1,PerfBarKind::GpuDraws,PerfBarUnit::Count,rightX+queryCell,right,queryCell);
                cell("barriers",s.gpuBarriersPerFrame,1,PerfBarKind::GpuBarriers,PerfBarUnit::Count,rightX+2*queryCell,right,queryCell);right+=22;
                cell("Submit CPU ms/frame",s.submitCpuMsPerFrame,2,PerfBarKind::SubmitCpu,PerfBarUnit::Milliseconds,rightX,right,panelWidth);right+=20;
            }
            cell("Upload MB/s",s.uploadMBps,2,PerfBarKind::Upload,PerfBarUnit::MegabytesPerSecond,rightX,right,halfPanel);
            cell("Readback MB/s",s.readbackMBps,2,PerfBarKind::Readback,PerfBarUnit::MegabytesPerSecond,rightX+halfPanel,right,halfPanel);right+=20;
            cell("Upload calls/s",s.uploadCallsPerSecond,1,PerfBarKind::Upload,PerfBarUnit::CallsPerSecond,rightX,right,halfPanel);
            cell("Readback calls/s",s.readbackCallsPerSecond,1,PerfBarKind::Readback,PerfBarUnit::CallsPerSecond,rightX+halfPanel,right,halfPanel);
        }
    }
}
}
