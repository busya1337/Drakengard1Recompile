#include "caim_vif_trace.h"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <iterator>
#include <source_location>
#include <vector>
namespace {
void check(bool value,std::source_location where=std::source_location::current()) {
    if(!value)throw std::runtime_error("Caim VIF identity regression at "+std::to_string(where.line()));
}
void store(std::array<uint8_t,152>& data,unsigned offset,uint32_t value) { std::memcpy(data.data()+offset,&value,4); }
struct Registers { uint32_t cycle=0x101,mask=0,mode=0,row[4]{},col[4]{}; };
struct Batch {
    struct Vertex { float x{},y{},z{};uint8_t r{},g{},b{},a{}; };
    struct State { struct Prim { unsigned type=3; } prim; } state;
    std::array<Vertex,3> vertices{};
    uint8_t vertexCount=3;
};
}
int main() {
    std::filesystem::path directory;
    try {
        for(unsigned i=0;i<100;++i) {
            auto candidate=std::filesystem::temp_directory_path()/("d1-caim-vif-"+
                std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())+"-"+std::to_string(i));
            if(std::filesystem::create_directory(candidate)) { directory=candidate;break; }
        }
        check(!directory.empty());const auto output=(directory/"trace.jsonl").string();
        drakengard::CaimVifTrace trace;
        const std::array<uint32_t,12> tags{
            0x30000003,0x798a30,0,0x7908000e,
            0x30000003,0x798ee0,0,0x7908003e,
            2,0x799210,0,0x6e08406e};
        const auto tagBytes=reinterpret_cast<const uint8_t*>(tags.data());
        trace.boundary(true,0,0,nullptr);
        check(!trace.begin(0x10008000,0x665bc0,0x145,nullptr));
        std::array<uint8_t,152> stream{};
        store(stream,4,0x7908000e);store(stream,60,0x7908003e);store(stream,116,0x6e08406e);
        const auto original=stream;
        std::array<uint8_t,4096> vu{},code{};const auto vuOriginal=vu;
        Registers regs;
        for(unsigned phase=0;phase<2;++phase) {
            trace.boundary(true,1,phase,output.c_str());
            check(!trace.begin(0x10008000,0x665bc0,0x145,tagBytes));
            trace.boundary(true,0,phase,output.c_str());
            check(!trace.begin(0x1000a000,0x665bc0,0x145,tagBytes));
            check(!trace.begin(0x10008000,0x665bd0,0x145,tagBytes));
            auto wrongTags=tags;wrongTags[1]^=16;
            check(!trace.begin(0x10008000,0x665bc0,0x145,
                               reinterpret_cast<const uint8_t*>(wrongTags.data())));
            check(trace.begin(0x10008000,0x665bc0,0x145,tagBytes));
            auto different=stream;different[4]=0;
            trace.queue(true,different.data(),different.size());
            check(!trace.enter(different.data(),different.size(),0));
            check(trace.begin(0x10008000,0x665bc0,0x145,tagBytes));
            trace.queue(true,stream.data(),stream.size());
            const auto copy=stream;
            check(!trace.enter(copy.data(),copy.size(),0));
            check(!trace.enter(stream.data(),stream.size(),1));
            check(trace.enter(stream.data(),stream.size(),0));
            trace.unpack(false,0x7908000e,regs,stream.data(),48,vu.data(),vu.size(),true);
            trace.unpack(true,0x7908000e,regs,stream.data(),48,vu.data(),vu.size(),true);
            trace.leave(true);check(!trace.active());check(trace.following());
            check(!trace.enter(stream.data(),stream.size(),0));
            for(unsigned i=0;i<8;++i) {
                trace.micro(false,0,code.data(),vu.data(),8);trace.micro(true,0,code.data(),vu.data(),0);
            }
            for(unsigned i=0;i<20;++i)trace.dma(0x1000d000,0x100,0x2000,8,0,0);
            check(!trace.following());
            trace.boundary(false,0,phase,output.c_str());
            trace.boundary(true,0,phase,output.c_str());
            check(!trace.begin(0x10008000,0x665bc0,0x145,tagBytes));
        }
        check(stream==original && vu==vuOriginal);
        std::ifstream input(output);std::string text((std::istreambuf_iterator<char>(input)),{});
        // Later calls cannot exhaust the other fade phase or grow the finite DMA history.
        check(std::count(text.begin(),text.end(),'\n')==50);
        input.close();
        drakengard::CaimVifTrace provenance;
        provenance.boundary(true,0,0,output.c_str());
        check(provenance.begin(0x10008000,0x665bc0,0x145,tagBytes));
        provenance.queue(true,stream.data(),stream.size());
        check(provenance.enter(stream.data(),stream.size(),0));
        provenance.leave(true);
        provenance.micro(false,0,code.data(),vu.data(),8);
        provenance.micro(true,0,code.data(),vu.data(),0);
        std::array<uint8_t,128> payload{},packet{},copiedPacket{};
        payload.fill(0x42);packet=payload;copiedPacket=packet;
        Batch batch;
        provenance.output(0x2000,payload.data(),payload.size(),0);
        auto wrong=payload;wrong[17]^=1;
        provenance.begin(0x1000a000,0x1000,0x105,nullptr);
        provenance.outputSource(0x1000a000,0x2000,wrong.size(),wrong.data(),0);
        provenance.queueOutput(0x1000a000,packet.data(),packet.size());
        auto previous=provenance.enterGif(packet.data(),packet.size());
        check(!provenance.draw(batch));provenance.leaveGif(previous);
        provenance.output(0x2000,payload.data(),payload.size(),0);
        provenance.outputSource(0x1000a000,0x2000,payload.size(),payload.data(),0);
        provenance.queueOutput(0x1000a000,packet.data(),packet.size());
        // A byte-identical copy has no provenance until the actual queue relay.
        previous=provenance.enterGif(copiedPacket.data(),copiedPacket.size());
        check(!provenance.draw(batch));provenance.leaveGif(previous);
        provenance.relayGif(2,packet.data(),packet.size(),copiedPacket.data());
        previous=provenance.enterGif(copiedPacket.data(),copiedPacket.size());
        check(!provenance.draw(batch));provenance.leaveGif(previous);
        provenance.relayGif(3,packet.data(),packet.size(),copiedPacket.data());
        previous=provenance.enterGif(copiedPacket.data(),copiedPacket.size());
        for(unsigned i=0;i<8;++i)check(provenance.draw(batch));
        check(!provenance.draw(batch));provenance.leaveGif(previous);
        // The consumed pointer cannot confer identity on a reused allocation.
        previous=provenance.enterGif(copiedPacket.data(),copiedPacket.size());
        check(!provenance.draw(batch));provenance.leaveGif(previous);
        check(payload==packet && packet==copiedPacket);
        provenance.output(0x2000,payload.data(),payload.size(),0);
        provenance.outputSource(0x10009000,0x2000,payload.size(),payload.data(),0);
        provenance.queueOutput(0x10009000,packet.data(),packet.size());
        std::array<uint8_t,16384> vu1{},vu1Code{};
        auto outer=provenance.enterOutputVif(copiedPacket.data(),copiedPacket.size());
        provenance.vu1(false,0x14000000,0,0,vu1Code.data(),vu1.data());
        provenance.kick(8,0,packet.data(),packet.size());
        previous=provenance.enterGif(packet.data(),packet.size());
        check(!provenance.draw(batch));provenance.leaveGif(previous);
        provenance.leaveOutputVif(outer);
        outer=provenance.enterOutputVif(packet.data(),packet.size());
        // A setup microprogram before the target UNPACK cannot inherit Caim.
        provenance.vu1(false,0x14000000,0,0,vu1Code.data(),vu1.data());
        provenance.kick(8,0,packet.data(),packet.size());
        previous=provenance.enterGif(packet.data(),packet.size());
        check(!provenance.draw(batch));provenance.leaveGif(previous);
        provenance.unpack(false,0x6c080000,regs,packet.data(),packet.size(),vu1.data(),vu1.size(),true);
        provenance.unpack(true,0x6c080000,regs,packet.data(),packet.size(),vu1.data(),vu1.size(),true);
        provenance.vu1(false,0x14000000,0,0,vu1Code.data(),vu1.data());
        provenance.kick(8,0,packet.data(),packet.size());
        provenance.relayGif(3,packet.data(),packet.size(),copiedPacket.data());
        previous=provenance.enterGif(copiedPacket.data(),copiedPacket.size());
        check(!provenance.draw(batch));provenance.leaveGif(previous);
        provenance.relayGif(1,packet.data(),packet.size(),copiedPacket.data());
        previous=provenance.enterGif(copiedPacket.data(),copiedPacket.size());
        check(provenance.draw(batch));provenance.leaveGif(previous);
        provenance.vu1(true,0x14000000,0,0,vu1Code.data(),vu1.data());
        provenance.leaveOutputVif(outer);
        const auto prepare=[&](drakengard::CaimVifTrace& trace) {
            trace.boundary(true,0,0,output.c_str());
            check(trace.begin(0x10008000,0x665bc0,0x145,tagBytes));
            trace.queue(true,stream.data(),stream.size());
            check(trace.enter(stream.data(),stream.size(),0));trace.leave(true);
            trace.micro(false,0,code.data(),vu.data(),8);trace.micro(true,0,code.data(),vu.data(),0);
        };
        for(const uint32_t size:{1536u,192u,1632u,240u}) {
            drakengard::CaimVifTrace rangeTrace;prepare(rangeTrace);
            std::vector<uint8_t> range(size,0x35);
            rangeTrace.output(0x3000,range.data(),size,0);
            constexpr uint32_t offset=64,partialBytes=32,streamOffset=77;
            rangeTrace.outputSource(0x1000a000,0x3000+offset,partialBytes,
                                    range.data()+offset,streamOffset);
            std::array<uint8_t,64> packetBytes{};
            rangeTrace.queueOutput(0x1000a000,packetBytes.data(),packetBytes.size());
            auto gifPrevious=rangeTrace.enterGif(packetBytes.data(),packetBytes.size());
            check(rangeTrace.draw(batch));rangeTrace.leaveGif(gifPrevious);
            auto mismatch=range;mismatch[offset]^=1;
            drakengard::CaimVifTrace mismatchTrace;prepare(mismatchTrace);
            mismatchTrace.output(0x3000,mismatch.data(),size,0);
            mismatchTrace.outputSource(0x1000a000,0x3000+offset,partialBytes,
                                       range.data()+offset,streamOffset);
            mismatchTrace.queueOutput(0x1000a000,packetBytes.data(),packetBytes.size());
            gifPrevious=mismatchTrace.enterGif(packetBytes.data(),packetBytes.size());
            check(!mismatchTrace.draw(batch));mismatchTrace.leaveGif(gifPrevious);
        }
        {
            drakengard::CaimVifTrace legacy;prepare(legacy);
            std::array<uint8_t,128> exportedBytes{};exportedBytes.fill(0x43);
            legacy.output(0x9000,exportedBytes.data(),exportedBytes.size(),0);
            std::array<uint8_t,160> dmaBytes{};dmaBytes.fill(0x22);
            std::copy(exportedBytes.begin(),exportedBytes.end(),dmaBytes.begin()+16);
            legacy.outputSource(0x10009000,0x8ff0,dmaBytes.size(),dmaBytes.data(),100);
            std::array<uint8_t,256> packetBytes{};
            legacy.queueOutput(0x10009000,packetBytes.data(),packetBytes.size());
            auto outputPrevious=legacy.enterOutputVif(packetBytes.data(),packetBytes.size());
            legacy.unpack(true,0,regs,packetBytes.data()+100,150,vu.data(),vu.size(),true);
            legacy.vu1(false,0,0,0,code.data(),vu.data());
            legacy.vu1(true,0,0,0,code.data(),vu.data());
            legacy.leaveOutputVif(outputPrevious);
            std::ifstream traceFile(output);std::string traceText((std::istreambuf_iterator<char>(traceFile)),{});
            check(traceText.find("\"address\":36864,\"bytes\":128,\"stream_offset\":116")!=std::string::npos);
            check(traceText.find("\"event\":\"vu1_before\"")!=std::string::npos);
        }
        {
            drakengard::CaimVifTrace ambiguous;prepare(ambiguous);
            std::array<uint8_t,128> range{};range.fill(0x47);
            ambiguous.output(0xa000,range.data(),range.size(),0);
            std::array<uint8_t,32> crossing{};crossing.fill(0x47);
            ambiguous.outputSource(0x1000a000,0x9ff0,crossing.size(),crossing.data(),0);
            ambiguous.outputSource(0x1000a000,0xa000,8,range.data(),0);
            std::array<uint8_t,64> packetBytes{};
            ambiguous.queueOutput(0x1000a000,packetBytes.data(),packetBytes.size());
            auto gifPrevious=ambiguous.enterGif(packetBytes.data(),packetBytes.size());
            check(!ambiguous.draw(batch));ambiguous.leaveGif(gifPrevious);
        }
        {
            drakengard::CaimVifTrace multiple;prepare(multiple);
            std::array<std::array<uint8_t,192>,4> ranges{};
            for(unsigned i=0;i<ranges.size();++i) {
                ranges[i].fill(static_cast<uint8_t>(0x60+i));
                multiple.output(0x8000+i*0x100,ranges[i].data(),ranges[i].size(),0);
            }
            multiple.outputSource(0x10009000,0x8000+16,16,ranges[0].data()+16,8);
            multiple.outputSource(0x1000a000,0x8300+32,16,ranges[3].data()+32,12);
            std::array<uint8_t,64> packetBytes{};
            multiple.queueOutput(0x10009000,packetBytes.data(),packetBytes.size());
            multiple.queueOutput(0x1000a000,packetBytes.data(),packetBytes.size());
            auto outputPrevious=multiple.enterOutputVif(packetBytes.data(),packetBytes.size());
            multiple.unpack(true,0,regs,packetBytes.data(),packetBytes.size(),vu1.data(),vu1.size(),true);
            auto gifPrevious=multiple.enterGif(packetBytes.data(),packetBytes.size());
            check(multiple.draw(batch));
            multiple.leaveGif(gifPrevious);
            multiple.leaveOutputVif(outputPrevious);
        }
        {
            drakengard::CaimVifTrace stale;prepare(stale);
            std::array<uint8_t,192> range{};range.fill(0x51);
            stale.output(0x4000,range.data(),range.size(),0);
            std::array<uint8_t,16> overwrite{};overwrite.fill(0x52);
            stale.output(0x4070,overwrite.data(),overwrite.size(),0);
            stale.outputSource(0x1000a000,0x4000,32,range.data(),0);
            std::array<uint8_t,64> packetBytes{};
            stale.queueOutput(0x1000a000,packetBytes.data(),packetBytes.size());
            auto gifPrevious=stale.enterGif(packetBytes.data(),packetBytes.size());
            check(!stale.draw(batch));stale.leaveGif(gifPrevious);
            stale.output(0x4000,range.data(),range.size(),0);
            stale.boundary(true,0,1,output.c_str());
            check(stale.begin(0x10008000,0x665bc0,0x145,tagBytes));
            stale.queue(true,stream.data(),stream.size());
            check(stale.enter(stream.data(),stream.size(),0));stale.leave(true);
            stale.micro(false,0,code.data(),vu.data(),8);stale.micro(true,0,code.data(),vu.data(),0);
            stale.outputSource(0x1000a000,0x4000,32,range.data(),0);
            stale.queueOutput(0x1000a000,packetBytes.data(),packetBytes.size());
            gifPrevious=stale.enterGif(packetBytes.data(),packetBytes.size());
            check(!stale.draw(batch));stale.leaveGif(gifPrevious);
            stale.output(0x6000,range.data(),range.size(),0);
            std::vector<uint8_t> tooLarge(4097);
            stale.output(0x7000,tooLarge.data(),tooLarge.size(),0);
            stale.outputSource(0x1000a000,0x7000,32,tooLarge.data(),0);
            stale.queueOutput(0x1000a000,packetBytes.data(),packetBytes.size());
            gifPrevious=stale.enterGif(packetBytes.data(),packetBytes.size());
            check(!stale.draw(batch));stale.leaveGif(gifPrevious);
        }
        {
            const auto consumerOutput=(directory/"consumer.jsonl").string();
            drakengard::CaimVifTrace consumer;
            std::array<uint8_t,64> packetBytes{},copiedBytes{},wrongBytes{};
            for(unsigned i=0;i<40;++i) {
                auto previous=consumer.enterGif(wrongBytes.data(),wrongBytes.size());
                consumer.leaveGif(previous);
            }
            consumer.boundary(true,0,0,consumerOutput.c_str());
            check(consumer.begin(0x10008000,0x665bc0,0x145,tagBytes));
            consumer.queue(true,stream.data(),stream.size());
            check(consumer.enter(stream.data(),stream.size(),0));consumer.leave(true);
            consumer.micro(false,0,code.data(),vu.data(),8);consumer.micro(true,0,code.data(),vu.data(),0);
            std::array<uint8_t,128> range{};range.fill(0x61);
            consumer.output(0x5000,range.data(),range.size(),0);
            consumer.outputSource(0x1000a000,0x5000,range.size(),range.data(),0);
            consumer.queueOutput(0x1000a000,packetBytes.data(),packetBytes.size());
            for(unsigned i=0;i<7;++i) {
                auto previous=consumer.enterGif(wrongBytes.data(),wrongBytes.size());
                consumer.leaveGif(previous);
            }
            consumer.relayGif(3,packetBytes.data(),packetBytes.size(),copiedBytes.data());
            auto oldScope=consumer.enterGif(copiedBytes.data(),copiedBytes.size());
            check(consumer.draw(batch));
            auto extra=consumer.enterGif(wrongBytes.data(),wrongBytes.size());
            consumer.leaveGif(extra);

            consumer.boundary(true,0,1,consumerOutput.c_str());
            check(consumer.begin(0x10008000,0x665bc0,0x145,tagBytes));
            consumer.queue(true,stream.data(),stream.size());
            check(consumer.enter(stream.data(),stream.size(),0));consumer.leave(true);
            consumer.micro(false,0,code.data(),vu.data(),8);consumer.micro(true,0,code.data(),vu.data(),0);
            consumer.output(0x6000,range.data(),range.size(),0);
            consumer.outputSource(0x1000a000,0x6000,range.size(),range.data(),0);
            consumer.queueOutput(0x1000a000,packetBytes.data(),packetBytes.size());
            auto current=consumer.enterGif(packetBytes.data(),packetBytes.size());
            check(consumer.draw(batch));consumer.leaveGif(current);
            consumer.leaveGif(oldScope);

            std::ifstream traceFile(consumerOutput);std::string traceText((std::istreambuf_iterator<char>(traceFile)),{});
            const auto count=[&](const std::string& value) {
                std::size_t found=0,at=0;
                while((at=traceText.find(value,at))!=std::string::npos) { ++found;at+=value.size(); }
                return found;
            };
            check(count("\"event\":\"gif_consumer_entry\",\"generation\":1,\"phase\":0,\"resource\":6053472,\"mesh\":7950928,\"channel\":268468224,\"target\":1")==8);
            check(count("\"event\":\"gif_consumer_exit\",\"generation\":1,\"phase\":0,\"resource\":6053472,\"mesh\":7950928,\"channel\":268468224,\"target\":1")==8);
            check(count("\"event\":\"gif_consumer_entry\",\"generation\":2,\"phase\":1,\"resource\":6053472,\"mesh\":7950928,\"channel\":268468224,\"target\":2")==1);
            check(count("\"event\":\"gif_consumer_exit\",\"generation\":2,\"phase\":1,\"resource\":6053472,\"mesh\":7950928,\"channel\":268468224,\"target\":2")==1);
            check(traceText.find("\"target\":1,\"path\":3,\"bytes\":64,\"matched\":true,\"path3_copy_status\":\"copied\",\"path3_masked_copy_status\":\"unavailable_at_hook\",\"output_generation\":1,\"output_phase\":0")!=std::string::npos);
            check(traceText.find("\"event\":\"gif_consumer_exit\",\"generation\":1,\"phase\":0,\"resource\":6053472,\"mesh\":7950928,\"channel\":268468224,\"target\":1,\"path\":3,\"bytes\":64,\"matched\":true,\"path3_copy_status\":\"copied\"")!=std::string::npos);
            check(traceText.find("\"target\":2,\"path\":3,\"bytes\":64,\"matched\":true,\"path3_copy_status\":\"not_observed\",\"path3_masked_copy_status\":\"unavailable_at_hook\",\"output_generation\":2,\"output_phase\":1")!=std::string::npos);
        }
        std::filesystem::remove_all(directory);
        std::cout<<"Caim producer/queue/channel identity, fade reservation and read-only bounds passed\n";
    } catch(const std::exception& error) {
        if(!directory.empty()) { std::error_code ignored;std::filesystem::remove_all(directory,ignored); }
        std::cerr<<error.what()<<'\n';return 1;
    }
}
