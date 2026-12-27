#pragma once

#include "perf_metrics.h"
#include "perf_state.h"
#include "gs_cpu_phases.h"
#include "native_phase_time.h"
#include "gs_gpu_context.h"

#include <raylib.h>
#include <chrono>
#include <cstdio>
#include <iostream>

namespace drakengard {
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

inline PerfOverlayInstrumentation perfOverlaySample() {
    PerfOverlayInstrumentation out;
    const auto cpu=gsCpuPhaseSnapshot(); const double scale=gsCpuPhaseNsPerTick()/1e6;
    for(unsigned i=0;i<gsCpuPhaseCount;++i){out.cpuSelfMs[i]=cpu.selfTicks[i]*scale;out.cpuInclMs[i]=cpu.inclTicks[i]*scale;out.cpuCalls[i]=cpu.calls[i];}
    const auto native=NativePhaseSnapshot{};out.nativeMs={native.iop/1e6,native.vif1/1e6,native.vu1/1e6,native.xgkick/1e6,native.latch/1e6};
    const auto latch=gsLatchSnapshot();for(std::size_t i=0;i<latch.size();++i)out.latchMs[i]=latch[i]/1e6;
    const auto gpu=perfGpuSnapshot();out.gpu={gpu.queryTotalNs,gpu.queryCount,gpu.queryMaxNs,gpu.submits,gpu.drawCommands,gpu.dispatchBarriers,
        gpu.uploadBytes,gpu.readbackBytes,gpu.uploadCalls,gpu.readbackCalls,gpu.submitCpuNs};
    out.gpuAvailable=useGpuRaster();return out;
}
inline void perfOverlayObservePresented(std::optional<uint64_t> tick) {
    const auto level=perfOverlayLevel.load(std::memory_order_relaxed);if(level==PerfOverlayLevel::Off)return;
    if(level!=perfSeenLevel){perfMetrics.setLevel(static_cast<int>(level));perfSeenLevel=level;}
    perfMetrics.observePresented(perfNow(),tick,level==PerfOverlayLevel::Profiler?perfOverlaySample():PerfOverlayInstrumentation{});
}
inline void perfText(const char* fmt,double a,double b=0,double c=0,double d=0){
    char text[256];std::snprintf(text,sizeof(text),fmt,a,b,c,d);DrawText(text,0,0,14,WHITE);
}
inline void perfOverlayDraw() {
    auto level=perfOverlayLevel.load(std::memory_order_relaxed);
    if(IsKeyPressed(KEY_F9)){level=cyclePerfOverlayLevel();perfMetrics.setLevel(static_cast<int>(level));perfSeenLevel=level;
        std::cerr<<"[perf-overlay] level="<<perfOverlayLevelName(level)<<'\n';}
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
    std::snprintf(line,sizeof(line),"%s [F9]  GS %.1f  UI %.1f  frame %.2f / %.2f ms",
        level==PerfOverlayLevel::Profiler?"PROFILER":"DETAIL",s.gsFps,s.uiFps,s.frameAvgMs,s.frameMaxMs);
    if(!s.warmed)std::snprintf(line,sizeof(line),"%s [F9]  GS --  UI --  frame --",level==PerfOverlayLevel::Profiler?"PROFILER":"DETAIL");
    DrawText(line,x+10,y+8,16,WHITE);
    std::snprintf(line,sizeof(line),"upload %.2f  draw %.2f  EndDrawing %.2f  other %.2f ms",s.uploadMs,s.drawMs,s.presentMs,s.otherMs);
    DrawText(line,x+10,y+29,14,WHITE);
    if(level==PerfOverlayLevel::Detailed){
        if(w<=20||h<=58)return;
        auto graph=perfMetrics.graphValues();const int gy=y+58,gh=80,gw=w-20;
        DrawLine(x+10,gy+gh-int(20.0*gh/50),x+10+gw,gy+gh-int(20.0*gh/50),Color{220,170,70,180});
        DrawLine(x+10,gy+gh-int(33.3*gh/50),x+10+gw,gy+gh-int(33.3*gh/50),Color{220,90,70,180});
        for(std::size_t i=1;i<graph.size();++i){int xx=x+10+int((i-1)*gw/std::max<std::size_t>(1,graph.size()-1));
            int nx=x+10+int(i*gw/std::max<std::size_t>(1,graph.size()-1));
            DrawLine(xx,gy+gh-int(std::min(50.0,graph[i-1])*gh/50),nx,gy+gh-int(std::min(50.0,graph[i])*gh/50),
                graph[i]>33.3?RED:graph[i]>20?GOLD:GREEN);}
        return;
    }
    const int graphY=y+50, graphH=52, graphW=w-20;
    if(w>20&&h>graphY-y+graphH){
        DrawLine(x+10,graphY+graphH-int(20.0*graphH/50),x+10+graphW,graphY+graphH-int(20.0*graphH/50),Color{220,170,70,180});
        DrawLine(x+10,graphY+graphH-int(33.3*graphH/50),x+10+graphW,graphY+graphH-int(33.3*graphH/50),Color{220,90,70,180});
        auto graph=perfMetrics.graphValues();
        for(std::size_t i=1;i<graph.size();++i){
            const int xx=x+10+int((i-1)*graphW/std::max<std::size_t>(1,graph.size()-1));
            const int nx=x+10+int(i*graphW/std::max<std::size_t>(1,graph.size()-1));
            DrawLine(xx,graphY+graphH-int(std::min(50.0,graph[i-1])*graphH/50),
                nx,graphY+graphH-int(std::min(50.0,graph[i])*graphH/50),graph[i]>33.3?RED:graph[i]>20?GOLD:GREEN);
        }
    }
    int left=y+112,right=y+112;
    auto textAt=[&](const char*t,int col,int& row){DrawText(t,col,row,12,WHITE);row+=15;};
    if(!s.profilerWarmed)textAt("CPU / native / GPU profiler warming up",x+10,left);
    else if(!s.perFrameAvailable){
        textAt("Per-GS-frame metrics unavailable: no GS updates",x+10,left);
        if(!s.gpuAvailable)textAt("GPU: n/a (CPU renderer)",x+w/2,right);
        else if(s.gpuQueryAvailable){
            std::snprintf(line,sizeof(line),"GPU query avg %.2f / max(all) %.2f ms",s.gpuAvgQueryMs,s.gpuMaxQueryMs);textAt(line,x+w/2,right);
            std::snprintf(line,sizeof(line),"Upload/readback %.2f/%.2f MB/s; calls %.1f/%.1f s",
                s.uploadMBps,s.readbackMBps,s.uploadCallsPerSecond,s.readbackCallsPerSecond);textAt(line,x+w/2,right);
        }else{
            std::snprintf(line,sizeof(line),"GPU query avg n/a / max(all) %.2f ms",s.gpuMaxQueryMs);textAt(line,x+w/2,right);
            std::snprintf(line,sizeof(line),"Upload/readback %.2f/%.2f MB/s; calls %.1f/%.1f s",
                s.uploadMBps,s.readbackMBps,s.uploadCallsPerSecond,s.readbackCallsPerSecond);textAt(line,x+w/2,right);
        }
    }
    else {
        textAt("CPU ms/GS frame: self / inclusive / calls",x+10,left);
        for(unsigned i=0;i<gsCpuPhaseCount&&left<y+h-8;++i)if(s.cpuCallsPerFrame[i]||s.cpuSelfMsPerFrame[i]>0.001){
            std::snprintf(line,sizeof(line),"%-17s %5.2f / %5.2f / %llu",gsCpuPhaseNames[i],s.cpuSelfMsPerFrame[i],s.cpuInclMsPerFrame[i],(unsigned long long)s.cpuCallsPerFrame[i]);textAt(line,x+10,left);}
        std::snprintf(line,sizeof(line),"Native ms/frame iop %.2f vif1 %.2f vu1 %.2f xgkick %.2f latch %.2f",
            s.nativeMsPerFrame[0],s.nativeMsPerFrame[1],s.nativeMsPerFrame[2],s.nativeMsPerFrame[3],s.nativeMsPerFrame[4]);textAt(line,x+w/2,right);
        for(unsigned i=0;i<gsLatchPhaseNames.size()&&right<y+h-68;++i)if(s.latchMsPerFrame[i]>0.01){
            std::snprintf(line,sizeof(line),"latch %-20s %.2f ms/frame",gsLatchPhaseNames[i],s.latchMsPerFrame[i]);textAt(line,x+w/2,right);}
        if(!s.gpuAvailable)textAt("GPU: n/a (CPU renderer)",x+w/2,right);
        else if(!s.gpuQueryAvailable){
            std::snprintf(line,sizeof(line),"GPU query warming; max(all) %.2f ms",s.gpuMaxQueryMs);textAt(line,x+w/2,right);
        }
        else {std::snprintf(line,sizeof(line),"GPU query avg %.2f / max(all) %.2f ms; %.2f ms/frame; submits %.1f draws %.1f",
            s.gpuAvgQueryMs,s.gpuMaxQueryMs,s.gpuMsPerFrame,s.gpuSubmitsPerFrame,s.gpuDrawsPerFrame);textAt(line,x+w/2,right);
            std::snprintf(line,sizeof(line),"Upload/readback %.2f/%.2f MB/s; calls %.1f/%.1f s",
                s.uploadMBps,s.readbackMBps,s.uploadCallsPerSecond,s.readbackCallsPerSecond);textAt(line,x+w/2,right);
            std::snprintf(line,sizeof(line),"Barriers %.1f/frame; submit CPU %.2f ms/frame",
                s.gpuBarriersPerFrame,s.submitCpuMsPerFrame);textAt(line,x+w/2,right);}
    }
}
}
