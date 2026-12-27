#include "perf_metrics.h"
#include "perf_bars.h"
#include <cstdio>
#include <cstdlib>

#define CHECK(expression) do { \
    if (!(expression)) { \
        std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #expression); \
        std::abort(); \
    } \
} while (false)

using namespace drakengard;
int main() {
    CHECK(perfBarWidth(0.06,0.6,100)==10);
    CHECK(perfBarWidth(0.12,0.6,100)==20);
    CHECK(perfBarWidth(0,0.6,100)==0&&perfBarWidth(1,0,100)==0);
    CHECK(perfBarWidth(2,0.6,100)==100);
    CHECK(perfBarDisplayedValue(0.124,2)==0.12);
    PerfOverlaySnapshot bars{};
    bars.cpuSelfMsPerFrame[0]=0.126;bars.nativeMsPerFrame[0]=0.24;bars.latchMsPerFrame[0]=0.36;
    bars.gpuAvgQueryMs=0.48;bars.gpuMaxQueryMs=900;bars.gpuMsPerFrame=0.6;bars.submitCpuMsPerFrame=0.3;
    bars.cpuCallsPerFrame[0]=12;bars.gpuSubmitsPerFrame=3;bars.gpuDrawsPerFrame=6;bars.gpuBarriersPerFrame=9;
    bars.uploadMBps=4;bars.readbackMBps=8;bars.uploadCallsPerSecond=15;bars.readbackCallsPerSecond=30;
    bars.gsFps=59.94;bars.uiFps=60.01;bars.frameAvgMs=16.67;bars.frameMaxMs=21.24;
    bars.uploadMs=0.06;bars.drawMs=0.12;bars.presentMs=16.67;bars.otherMs=0.03;
    const auto scales=perfBarScales(bars);
    CHECK(scales.milliseconds==0.6&&scales.count==12);
    CHECK(scales.megabytesPerSecond==8&&scales.callsPerSecond==30);
    CHECK(scales.fps==60&&scales.frameMilliseconds==21.24);
    CHECK(scales.framePhaseMilliseconds==16.67&&scales.milliseconds==0.6);
    PerfOverlaySnapshot lifetimeMax{};lifetimeMax.gpuMaxQueryMs=9;
    CHECK(perfBarScales(lifetimeMax).milliseconds==0);
    CHECK(perfBarWidth(lifetimeMax.gpuMaxQueryMs,perfBarScales(lifetimeMax).milliseconds,70)==0);
    CHECK(perfBarWidth(perfBarDisplayedValue(0.124,2),scales.milliseconds,100)==
          perfBarWidth(perfBarDisplayedValue(0.123,2),scales.milliseconds,100));
    constexpr PerfBarKind kinds[]={PerfBarKind::CpuSelf,PerfBarKind::CpuInclusive,PerfBarKind::CpuCalls,
        PerfBarKind::Native,PerfBarKind::Latch,PerfBarKind::GpuQuery,PerfBarKind::SubmitCpu,
        PerfBarKind::GpuSubmits,PerfBarKind::GpuDraws,PerfBarKind::GpuBarriers,PerfBarKind::Upload,PerfBarKind::Readback,
        PerfBarKind::Fps,PerfBarKind::FrameTotal,PerfBarKind::UiDraw,PerfBarKind::Present,PerfBarKind::Other};
    for(std::size_t i=0;i<std::size(kinds);++i){
        const auto color=perfBarColor(kinds[i]),again=perfBarColor(kinds[i]);
        CHECK(color.r==again.r&&color.g==again.g&&color.b==again.b);
        for(std::size_t j=0;j<i;++j){
            const auto other=perfBarColor(kinds[j]);
            CHECK(color.r!=other.r||color.g!=other.g||color.b!=other.b);
        }
    }
    PerfOverlayMetrics m(100);
    m.beginFrame(10);m.endUpload(20);m.beginDraw(25);m.endDraw(35);m.beginPresent(40);
    CHECK(!m.observePresented(50,1));
    CHECK(!m.observePresented(80,1));
    CHECK(!m.observePresented(90,0));
    CHECK(m.observePresented(160,2));
    auto s=m.snapshot();CHECK(s.uiFrames==3&&s.gsUpdates==2&&s.warmed);
    CHECK(s.frameMaxMs>0&&s.frameAvgMs>0);
    CHECK(s.otherMs>=0&&s.gsFps>0&&s.uiFps>0);
    for(unsigned i=0;i<220;++i)m.observePresented(170+i*10,i+3);
    CHECK(m.graphValues().size()==PerfOverlayMetrics::GraphCapacity);
    m.setLevel(3);CHECK(m.graphValues().empty());
    PerfOverlayInstrumentation p;p.gpuAvailable=true;
    for(int i=0;i<2;++i){m.observePresented(1000+i*50,10+i,p);}
    p.cpuSelfMs[0]=10;p.cpuInclMs[0]=20;p.cpuCalls[0]=6;p.nativeMs[0]=4;p.latchMs[0]=2;
    p.gpu.queryTotalNs=6'000'000;p.gpu.queryCount=2;p.gpu.queryMaxNs=4'000'000;
    p.gpu.submits=4;p.gpu.draws=12;p.gpu.uploadBytes=2'000'000;p.gpu.uploadCalls=4;
    CHECK(m.observePresented(1200,12,p));CHECK(!m.snapshot().profilerWarmed);
    p.cpuSelfMs[0]=14;p.cpuInclMs[0]=28;p.cpuCalls[0]=10;p.nativeMs[0]=8;p.latchMs[0]=4;
    p.gpu.queryTotalNs=10'000'000;p.gpu.queryCount=4;p.gpu.queryMaxNs=6'000'000;
    p.gpu.submits=8;p.gpu.draws=20;p.gpu.uploadBytes=4'000'000;p.gpu.uploadCalls=8;
    m.observePresented(1300,13,p);
    p.cpuSelfMs[0]=18;p.cpuInclMs[0]=36;p.cpuCalls[0]=15;p.nativeMs[0]=12;p.latchMs[0]=6;
    p.gpu.queryTotalNs=16'000'000;p.gpu.queryCount=7;p.gpu.queryMaxNs=9'000'000;
    p.gpu.submits=14;p.gpu.draws=31;p.gpu.uploadBytes=6'000'000;p.gpu.uploadCalls=14;
    CHECK(m.observePresented(1400,14,p));
    s=m.snapshot();CHECK(s.profilerWarmed&&s.gpuQueryAvailable);
    CHECK(s.cpuSelfMsPerFrame[0]>=0&&s.gpuAvgQueryMs>0&&s.gpuDrawsPerFrame>0);
    CHECK(s.gpuMaxQueryMs==9);
    m.observePresented(1500,15,p);
    CHECK(m.snapshot().gpuMaxQueryMs==9&&!m.snapshot().gpuQueryAvailable);
    p.gpuAvailable=false;m.setLevel(3);m.observePresented(2000,1,p);m.observePresented(2100,2,p);m.observePresented(2200,3,p);
    CHECK(!m.snapshot().gpuAvailable);
    p.gpuAvailable=true;p.gpu={};m.setLevel(3);m.observePresented(3000,1,p);m.observePresented(3100,2,p);m.observePresented(3200,3,p);
    CHECK(!m.snapshot().gpuQueryAvailable);

    PerfOverlayMetrics noGs(100);
    PerfOverlayInstrumentation zero{};
    zero.gpuAvailable=true;
    noGs.setLevel(3);
    noGs.observePresented(100,std::nullopt,zero);
    CHECK(noGs.observePresented(200,std::nullopt,zero));
    zero.cpuSelfMs[0]=10;zero.cpuInclMs[0]=20;zero.cpuCalls[0]=4;
    zero.nativeMs[0]=8;zero.latchMs[0]=6;
    zero.gpu.queryTotalNs=5'000'000;zero.gpu.queryCount=1;zero.gpu.queryMaxNs=9'000'000;
    zero.gpu.submits=2;zero.gpu.draws=4;zero.gpu.barriers=3;zero.gpu.submitCpuNs=7'000'000;
    zero.gpu.uploadBytes=2'000'000;zero.gpu.uploadCalls=2;
    CHECK(noGs.observePresented(300,std::nullopt,zero));
    s=noGs.snapshot();
    CHECK(s.profilerWarmed&&!s.perFrameAvailable&&s.gsUpdates==0&&s.gpuQueryAvailable);
    CHECK(s.cpuSelfMsPerFrame[0]==0&&s.nativeMsPerFrame[0]==0&&s.latchMsPerFrame[0]==0);
    CHECK(s.gpuMsPerFrame==0&&s.gpuSubmitsPerFrame==0&&s.gpuDrawsPerFrame==0);
    CHECK(s.gpuBarriersPerFrame==0&&s.submitCpuMsPerFrame==0);
    CHECK(s.gpuAvgQueryMs==5&&s.gpuMaxQueryMs==9&&s.uploadMBps>0);

    PerfOverlayMetrics fractional(100);
    PerfOverlayInstrumentation sample{};
    fractional.setLevel(3);
    fractional.observePresented(100,std::nullopt,sample);
    fractional.observePresented(150,1,sample);
    CHECK(fractional.observePresented(200,2,sample));
    sample.cpuCalls[0]=1;
    fractional.observePresented(250,3,sample);
    CHECK(fractional.observePresented(300,4,sample));
    CHECK(fractional.snapshot().cpuCallsPerFrame[0]==0.5);

    PerfOverlayMetrics dropped(100);
    sample={};sample.gpuAvailable=true;
    dropped.setLevel(3);
    dropped.observePresented(100,std::nullopt,sample);
    dropped.observePresented(150,1,sample);
    CHECK(dropped.observePresented(200,2,sample));
    sample.gpu.queryTotalNs=4'000'000;sample.gpu.queryCount=1;sample.gpu.queryMaxNs=6'000'000;
    dropped.observePresented(250,3,sample);
    CHECK(dropped.observePresented(300,4,sample));
    sample.gpu.queryTotalNs=9'000'000;sample.gpu.queryCount=2;sample.gpu.queryDrops=1;
    sample.gpu.submits=2;sample.gpu.draws=4;sample.gpu.barriers=3;sample.gpu.uploadBytes=2'000'000;
    dropped.observePresented(350,5,sample);
    CHECK(dropped.observePresented(400,6,sample));
    CHECK(dropped.snapshot().gpuQueryIncomplete&&!dropped.snapshot().gpuQueryAvailable);
    CHECK(dropped.snapshot().gpuQueriesDropped==1&&dropped.snapshot().gpuAvgQueryMs==0&&dropped.snapshot().gpuMsPerFrame==0);
    CHECK(dropped.snapshot().gpuSubmitsPerFrame==1&&dropped.snapshot().gpuDrawsPerFrame==2);
    CHECK(dropped.snapshot().uploadMBps>0);
}
