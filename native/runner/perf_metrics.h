#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace drakengard {
struct PerfFrameTiming {
    uint64_t frameStart{}, uploadEnd{}, drawStart{}, drawEnd{}, presentStart{};
};
struct PerfOverlayInstrumentation {
    static constexpr std::size_t CpuCount = 17, LatchCount = 13;
    std::array<double, CpuCount> cpuSelfMs{}, cpuInclMs{};
    std::array<uint64_t, CpuCount> cpuCalls{};
    std::array<double, 5> nativeMs{};
    std::array<double, LatchCount> latchMs{};
    struct Gpu {
        uint64_t queryTotalNs{}, queryCount{}, queryMaxNs{}, submits{}, draws{}, barriers{},
            uploadBytes{}, readbackBytes{}, uploadCalls{}, readbackCalls{}, submitCpuNs{}, queryDrops{};
    } gpu;
    bool gpuAvailable{};
};
struct PerfOverlaySnapshot {
    bool warmed{}, profilerWarmed{}, perFrameAvailable{}, gpuAvailable{}, gpuQueryAvailable{}, gpuQueryIncomplete{};
    double windowSeconds{}, gsFps{}, uiFps{}, frameAvgMs{}, frameMaxMs{}, uploadMs{}, drawMs{}, presentMs{}, otherMs{};
    uint64_t uiFrames{}, gsUpdates{}, gpuQueriesDropped{};
    std::array<double,17> cpuSelfMsPerFrame{}, cpuInclMsPerFrame{};
    std::array<double,17> cpuCallsPerFrame{};
    std::array<double,5> nativeMsPerFrame{};
    std::array<double,13> latchMsPerFrame{};
    double gpuAvgQueryMs{}, gpuMaxQueryMs{}, gpuMsPerFrame{}, gpuSubmitsPerFrame{}, gpuDrawsPerFrame{}, gpuBarriersPerFrame{};
    double uploadMBps{}, readbackMBps{}, uploadCallsPerSecond{}, readbackCallsPerSecond{}, submitCpuMsPerFrame{};
};

class PerfOverlayMetrics {
public:
    static constexpr std::size_t GraphCapacity=180;
    explicit PerfOverlayMetrics(uint64_t refreshNs=1'000'000'000): refreshNs(std::max<uint64_t>(1,refreshNs)) {}
    void reset(){const auto window=refreshNs;const auto level=level_;*this=PerfOverlayMetrics(window);level_=level;}
    void setLevel(int level){level_=level;reset();}
    void beginFrame(uint64_t n){if(level_) frameStart=n;}
    void endUpload(uint64_t n){if(level_) uploadEnd=n;}
    void beginDraw(uint64_t n){if(level_) drawStart=n;}
    void endDraw(uint64_t n){if(level_) drawEnd=n;}
    void beginPresent(uint64_t n){if(level_) presentStart=n;}
    PerfFrameTiming timing() const { return {frameStart,uploadEnd,drawStart,drawEnd,presentStart}; }
    bool observePresented(uint64_t now,std::optional<uint64_t> tick,const PerfOverlayInstrumentation& sample={},
                          std::optional<PerfFrameTiming> frameTiming=std::nullopt) {
        if(!level_) return false;
        if(tick&&*tick&&(!lastTick||*tick>*lastTick)){++gsInWindow;lastTick=tick;}
        if(!hasPresented){hasPresented=true;lastPresented=windowStart=now;return false;}
        const uint64_t ns=now>=lastPresented?now-lastPresented:0;
        const double interval=ns/1e6;
        lastPresented=now; graph[graphCount%GraphCapacity]=interval; ++graphCount; ++uiInWindow;
        sumFrame+=interval;maxFrame=std::max(maxFrame,interval);
        const auto t=frameTiming.value_or(timing());
        const double up=span(t.frameStart,t.uploadEnd),draw=span(t.drawStart,t.drawEnd),present=span(t.presentStart,now);
        sumUpload+=up;sumDraw+=draw;sumPresent+=present;sumOther+=std::max(0.0,interval-up-draw-present);
        if(now<windowStart||now-windowStart<refreshNs)return false;
        const double sec=(now-windowStart)/1e9;
        snapshotData.windowSeconds=sec;snapshotData.uiFrames=uiInWindow;snapshotData.gsUpdates=gsInWindow;
        snapshotData.uiFps=uiInWindow/sec;snapshotData.gsFps=gsInWindow/sec;
        snapshotData.frameAvgMs=uiInWindow?sumFrame/uiInWindow:0;snapshotData.frameMaxMs=maxFrame;
        snapshotData.uploadMs=uiInWindow?sumUpload/uiInWindow:0;snapshotData.drawMs=uiInWindow?sumDraw/uiInWindow:0;
        snapshotData.presentMs=uiInWindow?sumPresent/uiInWindow:0;snapshotData.otherMs=uiInWindow?sumOther/uiInWindow:0;
        snapshotData.warmed=uiInWindow!=0;
        if(level_==3)updateProfiler(sample,sec,gsInWindow);
        uiInWindow=gsInWindow=0;sumFrame=maxFrame=sumUpload=sumDraw=sumPresent=sumOther=0;windowStart=now;
        return true;
    }
    const PerfOverlaySnapshot& snapshot()const{return snapshotData;}
    std::vector<double> graphValues()const{
        const auto n=std::min(graphCount,GraphCapacity);std::vector<double> out;out.reserve(n);
        const auto start=graphCount>GraphCapacity?graphCount%GraphCapacity:0;
        for(std::size_t i=0;i<n;++i) out.push_back(graph[(start+i)%GraphCapacity]);
        return out;
    }
    std::size_t graphSize() const { return std::min(graphCount, GraphCapacity); }
    double graphAt(std::size_t i) const {
        const auto n=graphSize();
        const auto start=graphCount>GraphCapacity?graphCount%GraphCapacity:0;
        return i<n?graph[(start+i)%GraphCapacity]:0;
    }
private:
    static double span(uint64_t a,uint64_t b){return b>=a?(b-a)/1e6:0;}
    static uint64_t delta(uint64_t a,uint64_t b){return b>=a?b-a:0;}
    void updateProfiler(const PerfOverlayInstrumentation&s,double sec,uint64_t count){
        snapshotData.gpuAvailable=s.gpuAvailable;
        snapshotData.perFrameAvailable=count>0;
        snapshotData.gpuMaxQueryMs=s.gpu.queryMaxNs/1e6;
        if(!profilerBaseline){previous=s;profilerBaseline=true;snapshotData.profilerWarmed=false;snapshotData.gpuQueryAvailable=false;return;}
        snapshotData.cpuSelfMsPerFrame.fill(0);snapshotData.cpuInclMsPerFrame.fill(0);snapshotData.cpuCallsPerFrame.fill(0);
        snapshotData.nativeMsPerFrame.fill(0);snapshotData.latchMsPerFrame.fill(0);
        snapshotData.gpuMsPerFrame=snapshotData.gpuSubmitsPerFrame=snapshotData.gpuDrawsPerFrame=0;
        snapshotData.gpuBarriersPerFrame=snapshotData.submitCpuMsPerFrame=0;
        for(std::size_t i=0;i<17;++i){
            if(count){
                snapshotData.cpuSelfMsPerFrame[i]=std::max(0.0,s.cpuSelfMs[i]-previous.cpuSelfMs[i])/count;
                snapshotData.cpuInclMsPerFrame[i]=std::max(0.0,s.cpuInclMs[i]-previous.cpuInclMs[i])/count;
                snapshotData.cpuCallsPerFrame[i]=delta(previous.cpuCalls[i],s.cpuCalls[i])/double(count);
            }
        }
        if(count){
            for(std::size_t i=0;i<5;++i)snapshotData.nativeMsPerFrame[i]=std::max(0.0,s.nativeMs[i]-previous.nativeMs[i])/count;
            for(std::size_t i=0;i<13;++i)snapshotData.latchMsPerFrame[i]=std::max(0.0,s.latchMs[i]-previous.latchMs[i])/count;
        }
        const auto&a=previous.gpu;const auto&b=s.gpu;const auto q=delta(a.queryCount,b.queryCount),ns=delta(a.queryTotalNs,b.queryTotalNs);
        snapshotData.gpuQueriesDropped=delta(a.queryDrops,b.queryDrops);
        snapshotData.gpuQueryIncomplete=snapshotData.gpuQueriesDropped>0;
        snapshotData.gpuQueryAvailable=s.gpuAvailable&&q>0&&!snapshotData.gpuQueryIncomplete;
        snapshotData.gpuAvgQueryMs=snapshotData.gpuQueryAvailable?ns/double(q)/1e6:0;
        snapshotData.gpuMaxQueryMs=b.queryMaxNs/1e6;
        if(count){
            snapshotData.gpuMsPerFrame=snapshotData.gpuQueryIncomplete?0:ns/1e6/count;
            snapshotData.gpuSubmitsPerFrame=delta(a.submits,b.submits)/double(count);
            snapshotData.gpuDrawsPerFrame=delta(a.draws,b.draws)/double(count);
            snapshotData.gpuBarriersPerFrame=delta(a.barriers,b.barriers)/double(count);
            snapshotData.submitCpuMsPerFrame=delta(a.submitCpuNs,b.submitCpuNs)/1e6/count;
        }
        snapshotData.uploadMBps=delta(a.uploadBytes,b.uploadBytes)/sec/1e6;snapshotData.readbackMBps=delta(a.readbackBytes,b.readbackBytes)/sec/1e6;
        snapshotData.uploadCallsPerSecond=delta(a.uploadCalls,b.uploadCalls)/sec;snapshotData.readbackCallsPerSecond=delta(a.readbackCalls,b.readbackCalls)/sec;
        snapshotData.profilerWarmed=true;previous=s;
    }
    uint64_t refreshNs,frameStart{},uploadEnd{},drawStart{},drawEnd{},presentStart{},lastPresented{},windowStart{};
    int level_{1};bool hasPresented{},profilerBaseline{};std::optional<uint64_t>lastTick;
    uint64_t uiInWindow{},gsInWindow{},graphCount{};double sumFrame{},maxFrame{},sumUpload{},sumDraw{},sumPresent{},sumOther{};
    std::array<double,GraphCapacity>graph{};PerfOverlayInstrumentation previous{};PerfOverlaySnapshot snapshotData{};
};
}
