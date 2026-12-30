import pathlib
import re
import shutil
import subprocess
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[1]
HEADER = (ROOT / "native/runner/iop_bridge.h").read_text()
SOURCE = (ROOT / "native/runner/iop_bridge.cpp").read_text()
OVERLAY = (ROOT / "native/runner/overlay.cmake").read_text()
DISPATCH = (ROOT / "native/runner/cmake/dispatch.cmake").read_text()
SIF = (ROOT / "native/runner/cmake/sif.cmake").read_text()
SYSCALLS = (ROOT / "native/runner/cmake/syscalls.cmake").read_text()
MAIN = (ROOT / "native/runner/main.cpp").read_text()
TRANSPORT = (ROOT / "native/runner/sif_transport.cpp").read_text()


class NativeBridgeTests(unittest.TestCase):
    def test_mcserv_bounds_cpp(self):
        compiler = shutil.which("g++") or shutil.which("c++")
        self.assertIsNotNone(compiler, "g++ or c++ is required for the MCSERV bounds test")
        code = r'''
#include "mcserv_bounds.h"
#include <array>
#include <cassert>
using namespace drakengard;
static void put(std::array<uint8_t,1044>& r, size_t o, uint32_t v) {
    for (int i=0;i<4;i++) r[o+i]=uint8_t(v>>(i*8));
}
int main() {
    auto valid=[](uint32_t a,size_t n){ return a>=0x1000 && uint64_t(a)+n<=0x02000000u; };
    std::array<uint8_t,1044> name{}; name[0]=1;
    validateMcservRequest(2,name,0x1000,valid); validateMcservRequest(0x71,name,0x1000,valid);
    validateMcservRequest(0x0C,name,0x1000,valid);
    put(name,12,1); put(name,16,0x2000);
    validateMcservRequest(0x0D,name,0x1000,valid); validateMcservRequest(0x76,name,0x1000,valid);
    std::array<uint8_t,48> d{};
    validateMcservRequest(1,d,0x1000,valid); validateMcservRequest(0x78,d,0x1000,valid);
    validateMcservRequest(0xFE,{},0,valid); validateMcservRequest(0x70,{},0,valid);
    std::array<uint8_t,1044> x{}; // descriptor fields share the same offsets
    put(x,28,0x2000); put(x,12,8); put(x,24,0x3000);
    validateMcservRequest(5,std::span<const uint8_t>(x.data(),48),0x1000,valid);
    validateMcservRequest(0x73,std::span<const uint8_t>(x.data(),48),0x1000,valid);
    validateMcservRequest(6,std::span<const uint8_t>(x.data(),48),0x1000,valid);
    validateMcservRequest(0x74,std::span<const uint8_t>(x.data(),48),0x1000,valid);
    auto fails=[&](uint32_t f, std::span<const uint8_t> r, uint32_t s) {
        try { validateMcservRequest(f,r,s,valid); } catch (const std::runtime_error&) { return true; }
        return false;
    };
    put(x,24,0x02000000); assert(fails(5,{x.data(),48},0x1000)); assert(fails(0x74,{x.data(),48},0x1000));
    put(x,28,0x02000000); assert(fails(1,{x.data(),48},0x1000)); assert(fails(0x73,{x.data(),48},0x1000));
    assert(fails(2,{x.data(),48},0x1000)); assert(fails(2,{name.data(),name.size()},0));
    put(name,16,0x02000000); assert(fails(0x0C,name,0x1000));
    put(name,12,0x7fffffff); put(name,16,0x1000); assert(fails(0x0D,name,0x1000));
    assert(fails(0x0D,{name.data(),name.size()},0x01fffff0));
}
'''
        with tempfile.TemporaryDirectory() as temp:
            src = pathlib.Path(temp) / "mcserv_bounds_test.cpp"
            exe = pathlib.Path(temp) / "mcserv_bounds_test"
            src.write_text(code, encoding="utf-8")
            built = subprocess.run([compiler, "-std=c++20", "-O1", "-Wall", "-Wextra",
                                    "-I", str(ROOT / "native/runner"), str(src), "-o", str(exe)],
                                   capture_output=True, text=True, timeout=30)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            ran = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
        self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)
        self.assertIn("MCSERV request changed after SIF transfer",
                      (ROOT / "native/runner/sif_transport.cpp").read_text(encoding="utf-8"))

    def test_ezsound_rpc_cpp(self):
        compiler = shutil.which("g++") or shutil.which("c++")
        self.assertIsNotNone(compiler, "g++ or c++ is required for the EzSound RPC test")
        code = r'''
#include "ezsound_rpc.h"
#include "ezsound_audio.h"
#include <array>
#include <cassert>
#include <sstream>
#include <vector>
using namespace drakengard;
int main() {
    std::array<uint8_t,8> request{0,0,0,0,0x78,0x56,0x34,0x12};
    std::array<uint8_t,8> response{};
    assert(handleEzSoundRpc(0,request,response));
    assert(response[0]==0x78 && response[1]==0x56 && response[2]==0x34 && response[3]==0x12);
    for(size_t i=4;i<response.size();i++) assert(response[i]==0);
    response.fill(0xAA);
    assert(handleEzSoundRpc(0,std::span<const uint8_t>(request.data(),7),response));
    for(auto byte:response) assert(byte==0xAA);
    response.fill(0xAA);
    assert(handleEzSoundRpc(0,request,std::span<uint8_t>(response.data(),3)));
    for(auto byte:response) assert(byte==0xAA);
    response.fill(0);
    assert(handleEzSoundRpc(1,request,response));
    for(auto byte:response) assert(byte==0);
    assert(!handleEzSoundRpc(2,request,response));

    std::array<uint8_t,9> words{1,2,3,4,0x78,0x56,0x34,0x12,9};
    std::array<uint8_t,8> previous{1,2,3,4,4,3,2,1};
    assert(ezSoundRpcWord(words,0)==0x04030201);
    assert(ezSoundRpcWord(words,2)==9);
    assert(ezSoundRpcWord(words,~size_t(0))==0);
    std::ostringstream summary;
    writeEzSoundRpcWordSummary(summary,words,previous);
    assert(summary.str().find("changed=[4:12345678,8:9]")!=std::string::npos);

    std::array<uint8_t,20> block{0,0,0,0,1,0,0,0,0,0,0,0,0,0x10,0,0,2,0,0,0};
    std::array<uint8_t,20> prior{0,0,0,0,1,0,0,0,0,0,0,0,0xf0,0x0f,0,0,1,0,0,0};
    std::ostringstream stats;
    writeEzSoundRpcBufferSummary(stats,block,prior);
    assert(stats.str().find("nonzero_words=3 min=0x1 max=0x1000 changed_words=2")!=std::string::npos);
    assert(stats.str().find("0x4..0x8,0xc..0x14")!=std::string::npos);
    assert(stats.str().find("ram_address_candidates=[0xc:0x1000]")!=std::string::npos);
    assert(stats.str().find("rising=2 [0xc:0xff0->0x1000,0x10:0x1->0x2]")!=std::string::npos);
    assert(stats.str().find("fnv1a64=0x")!=std::string::npos);

    std::array<uint8_t,20> descriptor{};
    const auto put=[&](size_t at,uint32_t value) {
        for(size_t i=0;i<4;i++) descriptor[at+i]=uint8_t(value>>(i*8));
    };
    put(4,1); put(8,0x48500); put(12,0x5010); put(16,16);
    EzSoundUpload upload{};
    assert(parseEzSoundUpload(descriptor,upload));
    assert(upload.state==1 && upload.source==0x48500 &&
           upload.destination==0x5010 && upload.size==16);
    assert(!parseEzSoundUpload(std::span<const uint8_t>(descriptor.data(),19),upload));
    put(4,13); assert(!parseEzSoundUpload(descriptor,upload));
    put(4,1); put(16,15); assert(!parseEzSoundUpload(descriptor,upload));

    EzSoundAudioProducer audio;
    audio.noteRpcCall();
    std::array<uint8_t,16> frame{};
    for(size_t i=2;i<frame.size();i++) frame[i]=0x11;
    assert(audio.upload(1,0x5010,frame));
    assert(audio.upload(1,0x5010,frame)); // repeated RPC upload is idempotent
    assert(audio.calls()==1 && audio.uploadCalls()==2 &&
           audio.decodedFrames()==1 && audio.decodedSamples()==28);
    assert(audio.nonzeroSamples()==28 && audio.activeStreams()==1);
    std::vector<std::array<int32_t,2>> output;
    auto sink=[&](std::array<int32_t,2> sample) { output.push_back(sample); };
    audio.advance(0,sink);
    audio.advance(294912000/1000,sink);
    assert(!output.empty() && output[0][0]>0 && output[0][0]==output[0][1]);
    assert(audio.activeStreams()==0 && audio.underruns()>0);
    assert(!audio.upload(0,0,frame) && !audio.upload(1,0x200000,frame));
}
'''
        with tempfile.TemporaryDirectory() as temp:
            src = pathlib.Path(temp) / "ezsound_rpc_test.cpp"
            exe = pathlib.Path(temp) / "ezsound_rpc_test"
            src.write_text(code, encoding="utf-8")
            built = subprocess.run([compiler, "-std=c++20", "-O1", "-Wall", "-Wextra",
                                    "-I", str(ROOT / "native/runner"), str(src), "-o", str(exe)],
                                   capture_output=True, text=True, timeout=30)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            ran = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)

    def test_pad_rpc_data_cpp(self):
        compiler = shutil.which("g++") or shutil.which("c++")
        self.assertIsNotNone(compiler, "g++ or c++ is required for the pad data test")
        code = r'''
#include "pad_rpc.h"
#include <cassert>
using namespace drakengard;
static_assert(sizeof(PadDataNew)==128);
static_assert(offsetof(PadDataNew,frame)==88 && offsetof(PadDataNew,length)==96);
static_assert(offsetof(PadDataNew,modeCurId)==101 && offsetof(PadDataNew,state)==112);
int main() {
    auto neutral=neutralPadInput();
    assert(neutral.connected && neutral.buttons==0xffff && neutral.axes[0]==0x7f && neutral.pressure[0]==0xff);
    VirtualPadInput input; input.connected=true; input.buttons=0xfffe; input.axes={0x10,0x20,0x30,0x40};
    for(size_t i=0;i<input.pressure.size();i++) input.pressure[i]=uint8_t(i+1);
    std::array<uint8_t,32> data{}; buildPadButtonData(data,input,PadIdAnalog);
    assert(data[0]==0 && data[1]==0x79 && data[2]==0xfe && data[3]==0xff);
    assert(data[4]==0x10 && data[5]==0x20 && data[6]==0x30 && data[7]==0x40);
    for(size_t i=0;i<12;i++) assert(data[8+i]==i+1);
    auto pad=makePadData(input,7,1);
    assert(pad.frame==7 && pad.length==32 && pad.modeCurId==0x79 && pad.data[1]==0x79 && pad.modeCurOffs==1);
    assert(pad.padding[4]==0xff && pad.padding[5]==0xff && pad.padding[6]==0x03 && pad.padding[7]==0x00);
    assert(pad.modeTable[0]==4 && pad.modeTable[1]==7 && pad.buttonDataReady==1);
    assert(pad.state==6 && pad.reqState==0 && pad.data==data);
    assert(pad.actData[0]==(std::array<uint8_t,4>{1,0,0x2c,0}));
    assert(pad.actData[1]==(std::array<uint8_t,4>{1,0,0x3c,0}));
    auto digital=makePadData(input,2,0);
    assert(digital.modeCurId==0x41 && digital.data[1]==0x41);
    input.connected=false; auto disconnected=makePadData(input,3,1);
    assert(disconnected.data[2]==0xff && disconnected.data[3]==0xff);
    assert(disconnected.data[4]==0x7f && disconnected.data[8]==0xff);
    std::array<uint8_t,8> words{}; writePadWord(words,1,0x12345678);
    assert(readPadWord(words,1)==0x12345678);
}
'''
        with tempfile.TemporaryDirectory() as temp:
            src = pathlib.Path(temp) / "pad_data_test.cpp"
            exe = pathlib.Path(temp) / "pad_data_test"
            src.write_text(code, encoding="utf-8")
            built = subprocess.run([compiler, "-std=c++20", "-O1", "-Wall", "-Wextra",
                                    "-I", str(ROOT / "native/runner"), str(src), "-o", str(exe)],
                                   capture_output=True, text=True, timeout=30)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            ran = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)

    def test_pad_provider_wiring(self):
        bridge = (ROOT / "native/runner/iop_bridge.cpp").read_text()
        header = (ROOT / "native/runner/pad_rpc.h").read_text()
        for token in ("nativePadRpc", "writePadNext", "pads", "firmwareIopVideoEvent"):
            self.assertIn(token, bridge)
        for token in ("Provider::Pad", "nativePadRpc", "padReady", "sdrdrv"):
            self.assertIn(token, TRANSPORT)
        self.assertIn("PadMainSid=0x80000100u", header)
        self.assertIn("struct PadDataNew", header)

    def test_mcserv_getdir_wiring(self):
        for token in ("function == 0x0Du", "ps2_stubs::sceMcGetDir",
                      "getMemoryCardDebugSnapshot().lastResult", "source + 20u"):
            self.assertIn(token, TRANSPORT)

    def test_loadfile_irx_parser_cpp(self):
        compiler = shutil.which("g++") or shutil.which("c++")
        self.assertIsNotNone(compiler, "g++ or c++ is required for the loadfile parser test")
        code = r'''
#include "loadfile_rpc.h"
#include <cassert>
#include <algorithm>
using namespace drakengard;
static void put16(std::vector<uint8_t>& b,size_t p,uint16_t v){b[p]=uint8_t(v);b[p+1]=uint8_t(v>>8);}
static void put32(std::vector<uint8_t>& b,size_t p,uint32_t v){writeLe32(b.data()+p,v);}
static std::vector<uint8_t> elf(const std::string& module) {
    std::vector<uint8_t> b(0x400);
    b[0]=0x7f;b[1]='E';b[2]='L';b[3]='F';b[4]=1;b[5]=1;b[6]=1;
    put32(b,0x20,0x100);put16(b,0x2e,40);put16(b,0x30,3);put16(b,0x32,0);
    const std::string names("\0.shstrtab\0.iopmod\0",19);
    put32(b,0x100+4,3);put32(b,0x100+16,0x200);put32(b,0x100+20,names.size());
    put32(b,0x128,1);put32(b,0x128+4,3);put32(b,0x128+16,0x200);put32(b,0x128+20,names.size());
    put32(b,0x150,11);put32(b,0x150+16,0x300);put32(b,0x150+20,0x1a+module.size()+1);
    std::copy(names.begin(),names.end(),b.begin()+0x200);
    std::copy(module.begin(),module.end(),b.begin()+0x31a);
    return b;
}
static auto parse(const std::vector<uint8_t>& b) {
    return readIrxModuleName([&](uint32_t off,std::span<uint8_t> out){
        if(uint64_t(off)+out.size()>b.size())return false;
        std::copy_n(b.begin()+off,out.size(),out.begin());return true;
    });
}
int main() {
    auto b=elf("padman");assert(parse(b)==std::optional<std::string>("padman"));
    b[0]=0;assert(!parse(b));b=elf("padman");put32(b,0x20,0x300000);assert(!parse(b));
    b=elf("padman");put32(b,0x150,1);assert(!parse(b));
    b=elf("padman");std::fill(b.begin()+0x300+26,b.begin()+0x300+33,'x');assert(!parse(b));
    b=elf("LoadModuleByEE");assert(parse(b)==std::optional<std::string>("LoadModuleByEE"));
    b=elf("padman");b[0x300+26]=1;assert(!parse(b));
}
'''
        with tempfile.TemporaryDirectory() as temp:
            src = pathlib.Path(temp) / "loadfile_test.cpp"
            exe = pathlib.Path(temp) / "loadfile_test"
            src.write_text(code, encoding="utf-8")
            built = subprocess.run([compiler, "-std=c++20", "-O1", "-Wall", "-Wextra",
                                    "-I", str(ROOT / "native/runner"), str(src), "-o", str(exe)],
                                   capture_output=True, text=True, timeout=30)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            ran = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)

    def test_loadfile_and_iso_fallback_wiring(self):
        for token in ("Provider::LoadFile", "LoadFileSid", "readIrxModuleName",
                      "loadNativeModule", "fileMedia", "isoFiles", "readFile"):
            self.assertIn(token, TRANSPORT)
        iso_header = (ROOT / "native/runner/iso_media.h").read_text()
        loadfile_header = (ROOT / "native/runner/loadfile_rpc.h").read_text()
        self.assertIn("bool readFile(", iso_header)
        self.assertIn("readIrxModuleName", loadfile_header)
        self.assertIn("LoadFileVersionWord = 0x30303832", loadfile_header)

    def test_cdvd_read_clock_static_wiring(self):
        cdvd = (ROOT / "native/runner/cdvd_rpc.cpp").read_text()
        self.assertIn("if (function == 1)", cdvd)
        self.assertIn("reply.size() == 16", cdvd)
        self.assertIn("reply[7] = 0x12", cdvd)
        self.assertIn("reply[11] = 0x04", cdvd)
        self.assertIn("arguments.size() == 300", cdvd)
        self.assertIn("destinationWord = 73", cdvd)
        for token in ("if (function == 9)", "Unsupported CDVD stream request shape",
                      "[cdvd-stream]", "m_streamLsn", "m_streamPaused"):
            self.assertIn(token, cdvd)

    def test_fileio2_provider_wiring(self):
        for token in ("Provider::FileIo2", "handleFileIo2", "sysmemBlocks",
                      "readFileBytes", "sid==0x80000003u"):
            self.assertIn(token, TRANSPORT)

    def test_ezsound_provider_wiring(self):
        for token in ("EzSoundSid = 0x04649765u", "Provider::EzSound",
                      "native EzSound RPC", "ezSoundReady", "[ezsound-rpc]",
                      '"ezsound_rpc.h"', "handleEzSoundRpc", "observeEzSoundRpc"):
            self.assertIn(token, TRANSPORT)
        self.assertIn("audioEnabled", SOURCE)
        self.assertIn("readIopMemory(upload.source", SOURCE)
        self.assertIn("parseEzSoundUpload", SOURCE)
        self.assertIn("ezSoundAudio.advance(cycles", SOURCE)

    def test_ezsound_diagnostic_capture_is_opt_in_and_bounded(self):
        for token in ('"DRAKENGARD_EZSOUND_DUMP"', 'std::filesystem::temp_directory_path',
                      'max_records=128', 'records_ < 128', 'elapsed_us=',
                      'ee_payload_source=', 'ee_response_destination=',
                      'function0Summaries_ < 128', 'rawRecords_ >= 8',
                      'pointerRecords_ < 4', 'EZSRAW2', 'Drakengard-EzSound-',
                      '-raw.bin', 'full_request', 'pointer_probes',
                      'probeEzSoundPointers', '0x10000u',
                      'writeEzSoundRpcBufferSummary'):
            self.assertIn(token, TRANSPORT)

    def test_ezsound_silent_probe_is_hidden_and_opt_in(self):
        for token in ('"DRAKENGARD_AUDIO_PROBE"', 'audioProbeRequested && controlled && hostPadWindowHiddenRequested()',
                      'setCooperativeAudioSink', '[ezsound-audio-probe]',
                      'getEzSoundAudioStats', 'first_nonzero_frame',
                      'state.audioProbe.report()'):
            self.assertIn(token, MAIN)
        probe_setup = MAIN[MAIN.index('if (audioProbe)'):MAIN.index('if (volume && !controlled)')]
        self.assertNotIn("HostAudioOutput", probe_setup)
        self.assertNotIn("InitAudioDevice", probe_setup)
        self.assertNotIn("PlayAudioStream", probe_setup)

    def test_no_firmware_bootstrap_dependencies(self):
        forbidden = ("iop_boot.h", "IopBoot", "BootstrapSession",
                     "invokeFirmwareSifSyscall", "runFirmwareInitialization")
        for token in forbidden:
            with self.subTest(token=token):
                self.assertNotIn(token, HEADER)
                self.assertNotIn(token, SOURCE)

    def test_native_sif_syscalls_and_preserved_ipu(self):
        self.assertIn("NativeSifCore core", SOURCE)
        self.assertIn("pumpIpu()", SOURCE)
        self.assertIn("ipuDma.pump", SOURCE)
        start = SOURCE.index("if (number==0x6b)")
        end = SOURCE.index("if (number==0x76)", start)
        stop_branch = SOURCE[start:end]
        self.assertNotRegex(stop_branch, r"(?:ctx->r\[2\]|setReturn)")
        for syscall in ("0x6b", "0x76", "0x77", "0x78"):
            self.assertIn(f"number=={syscall}", SOURCE)
        self.assertRegex(SOURCE, r"bool strictIopActive\(\)\s*\{\s*return false;\s*\}")
        self.assertIn("NativeSif1Stream chainStream", SOURCE)
        self.assertIn("deliverNativeSif0Reply", SOURCE)
        self.assertIn("deliverSif0Reply", SOURCE)
        self.assertIn("ensureNativeMcservRoutes", SOURCE)
        self.assertIn("0x1000e000u", SOURCE)
        for token in ("sif0Latch", "sifStream", "IopBoot", "iop_boot.h",
                      "notifyNativeSif0ReplyDelivered"):
            self.assertNotIn(token, SOURCE)
        self.assertIn('../iop_probe/dualshock2.h', HEADER)

    def test_native_runner_integration_has_no_firmware_lifecycle(self):
        for token in ("firmware-005", "prepare_firmware.py", "firmware_functions.cpp",
                      "drakengard_strict_iop", "drakengard_iop_engine", "firmware_units"):
            with self.subTest(token=token):
                self.assertNotIn(token, OVERLAY)
        self.assertIn("cmake/iop_subsystem.cmake", OVERLAY)
        self.assertIn("drakengard_configure_hle_iop_subsystem", OVERLAY)
        self.assertNotIn("lookupFirmwareFunction", DISPATCH)
        self.assertNotIn("firmware_functions.h", DISPATCH)
        for source in (SIF, SYSCALLS):
            self.assertNotIn("invokeFirmwareSifSyscall", source)
            self.assertNotIn("firmware_functions.h", source)
            self.assertNotIn("native_sif_removed_header", source)
        for token in ("firmware_functions.h", "runFirmwareInitialization",
                      "prepareCooperativeIop", "enterGameAfterFirmware"):
            self.assertNotIn(token, MAIN)
        self.assertIn("initializeNativeSif(*runtime)", MAIN)
        self.assertNotIn("activateCooperativeIop", TRANSPORT)
        self.assertIn("resetNativeSifForReboot", TRANSPORT)
        self.assertIn("deliverNativeSif0Reply", TRANSPORT)
        self.assertIn("ensureNativeMcservRoutes", TRANSPORT)
        self.assertIn("nativeSifChannelSetReceiveEnabled", TRANSPORT)
        self.assertNotIn("notifyNativeSif0ReplyDelivered", TRANSPORT)
        self.assertNotIn("sif0Latch", TRANSPORT)
        reboot = TRANSPORT[TRANSPORT.index("void rebootIop"):TRANSPORT.index("int32_t fileOpen")]
        self.assertIn("freeIopMemory", reboot)
        self.assertIn("channel.startReceive()", reboot)
        reply = TRANSPORT[TRANSPORT.index("void replyEe"):TRANSPORT.index("SifServer bind")]
        self.assertIn("validEe(address, size)", reply)
        self.assertIn("deliverNativeSif0Reply(address & 0x1fffffffu", reply)
        reset = SOURCE[SOURCE.index("void resetNativeSifForReboot"):SOURCE.index("void deliverNativeSif0Reply")]
        self.assertIn("bridge.core.startSifReceive(bridge.sink)", reset)
        core = (ROOT / "native/runner/native_sif_core.h").read_text()
        self.assertIn("m_iopFlags |= v", core)
        self.assertIn("m_eeFlags |= v", core)

    @unittest.skipUnless((ROOT / "tools/ps2recomp/ps2xRuntime/src/lib/ps2_runtime.cpp").exists(),
                         "upstream source is not present in public preparation checkout")
    def test_cmake_replacement_anchors_match_upstream(self):
        runtime = (ROOT / "tools/ps2recomp/ps2xRuntime/src/lib/ps2_runtime.cpp").read_text()
        sif = (ROOT / "tools/ps2recomp/ps2xRuntime/src/lib/Kernel/Stubs/SIF.cpp").read_text()
        system = (ROOT / "tools/ps2recomp/ps2xRuntime/src/lib/Kernel/Syscalls/System.cpp").read_text()
        for anchor in ("return generatedFunctionTableSlot(address, slot) && g_ps2RecompiledFunctionTable[slot] != nullptr;",
                       "pushDispatchPc(address);", "m_iopSubsystem->onSifTransfer(transfer);"):
            self.assertIn(anchor, runtime)
        self.assertIn("ps2_syscalls::dispatchDmacHandlersForCause(rdram, runtime, 5u);", sif)
        self.assertIn("void sceSifSetDma(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)", sif)
        self.assertIn("void sceSifDmaStat(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)", sif)
        self.assertIn("void sceSifSetDChain(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)", sif)
        self.assertIn("// Bootstrap default: avoid hard-failing loops that probe syscall availability.", system)
        self.assertIn('std::cerr << "Warning: Unimplemented PS2 syscall called. PC=0x"', system)

    def test_native_sif1_stream_cpp(self):
        compiler = shutil.which("g++") or shutil.which("c++")
        self.assertIsNotNone(compiler, "g++ or c++ is required for the native SIF1 stream test")
        code = r'''
#include "sif1_stream.h"
#include <cassert>
#include <cstdint>
#include <stdexcept>
#include <vector>
using drakengard::NativeSif1Stream;

static void put(std::vector<uint8_t>& b, uint32_t v) {
    for (unsigned i=0;i<4;i++) b.push_back(uint8_t(v>>(8*i)));
}
static std::vector<uint8_t> header(uint32_t target, uint32_t count, bool terminal=true) {
    std::vector<uint8_t> b;
    put(b,target|(terminal?0x80000000u:0u)); put(b,count); put(b,0); put(b,0);
    return b;
}
static std::vector<uint8_t> payload(unsigned n, uint8_t seed) {
    std::vector<uint8_t> b(n);
    for (unsigned i=0;i<n;i++) b[i]=uint8_t(seed+i);
    return b;
}
static void append(std::vector<uint8_t>& a,const std::vector<uint8_t>& b) {
    a.insert(a.end(),b.begin(),b.end());
}
static void freshValid(NativeSif1Stream& s, uint32_t base) {
    auto b=header(0x1e340,4); auto p=payload(16,0x20); append(b,p);
    s.append(base,b.data(),b.size());
    auto packet=s.next(); assert(packet && packet->target==0x1e340 && packet->bytes==p);
}
int main() {
    {
        NativeSif1Stream s; auto b=header(0x1e340,4); auto p=payload(16,1); append(b,p);
        s.append(0x1000,b.data(),b.size()); auto packet=s.next();
        assert(packet && packet->target==0x1e340 && packet->sourceEe==0x1010 && packet->bytes==p);
        assert(!s.next());
    }
    {
        NativeSif1Stream s; auto h=header(0x100,8); auto p=payload(32,0x30);
        s.append(0x2000,h.data(),7); assert(!s.next());
        s.append(0x8000,h.data()+7,9); assert(!s.next());
        s.append(0xa000,p.data(),5); assert(!s.next());
        s.append(0xb005,p.data()+5,11); assert(!s.next());
        s.append(0x90000,p.data()+16,16); auto packet=s.next();
        assert(packet && packet->target==0x100 && packet->sourceEe==0xa000 && packet->bytes==p);
    }
    {
        NativeSif1Stream s; auto h=header(0x1e340,4); auto p=payload(16,0x40);
        s.append(0x4000,h.data(),h.size()); assert(!s.next());
        s.append(0x9000,p.data(),p.size()); auto packet=s.next();
        assert(packet && packet->sourceEe==0x9000 && packet->bytes==p);
    }
    {
        NativeSif1Stream s; auto a=header(0x100,4); auto pa=payload(16,0x50); append(a,pa);
        auto b=header(0x1e340,4); auto pb=payload(16,0x70); append(b,pb); append(a,b);
        s.append(0x5000,a.data(),a.size()); auto one=s.next(); auto two=s.next();
        assert(one && one->target==0x100 && one->bytes==pa);
        assert(two && two->target==0x1e340 && two->bytes==pb);
        assert(!s.next());
    }
    {
        NativeSif1Stream s;
        auto first=header(0x1e000,4,false); auto a=payload(16,0xa0); append(first,a);
        auto second=header(0x1e340,4,true); auto b=payload(16,0xb0); append(first,second); append(first,b);
        s.append(0x1000,first.data(),first.size());
        auto one=s.next(); auto two=s.next();
        assert(one && one->target==0x1e000 && one->sourceEe==0x1010 && one->bytes==a);
        assert(two && two->target==0x1e340 && two->sourceEe==0x1030 && two->bytes==b);
        assert(!s.next());
    }
    {
        NativeSif1Stream s; auto h=header(0x1e000,4,false); auto p=payload(16,0xc0);
        append(h,p); s.append(0x2000,h.data(),h.size());
        auto packet=s.next();
        assert(packet && packet->target==0x1e000 && packet->sourceEe==0x2010 && packet->bytes==p);
        assert(!s.next());
    }
    {
        NativeSif1Stream s; auto a=header(0x100,4); auto pa=payload(16,0x10); append(a,pa);
        auto b=header(0x200,8); auto pb=payload(32,0x80);
        std::vector<uint8_t> first=a; append(first,b); append(first,std::vector<uint8_t>(pb.begin(),pb.begin()+16));
        s.append(0x6000,first.data(),first.size()); auto one=s.next(); assert(one && one->target==0x100);
        assert(!s.next()); s.append(0xa000,pb.data()+16,16); auto two=s.next();
        assert(two && two->target==0x200 && two->bytes==pb);
    }
    {
        const uint32_t badTags[]={0x81000100u,0x80000101u,0x80200000u,0x801ffff0u};
        const uint32_t badCounts[]={4,2,4,8};
        for (unsigned i=0;i<4;i++) {
            NativeSif1Stream s; auto bad=header(badTags[i]&0xffffffu,badCounts[i],(badTags[i]&0x80000000u)!=0);
            uint32_t tag=badTags[i]; for(unsigned n=0;n<4;n++) bad[n]=uint8_t(tag>>(n*8));
            bool threw=false; s.append(0x7000,bad.data(),bad.size());
            try { (void)s.next(); } catch(const std::runtime_error&) { threw=true; }
            assert(threw); freshValid(s,0x8000); s.reset(); freshValid(s,0x9000);
        }
    }
    {
        NativeSif1Stream s; auto empty=header(0x1e000,0,false);
        s.append(0x100,empty.data(),empty.size()); assert(!s.next());
        freshValid(s,0x200);
        auto terminal=header(0x1e000,0,true); s.append(0x300,terminal.data(),terminal.size());
        auto packet=s.next(); assert(packet && packet->target==0x1e000 && packet->sourceEe==0x300 && packet->bytes.empty());
        assert(!s.next());
    }
    {
        NativeSif1Stream s; auto partial=header(0x100,8); auto p=payload(16,0x20); append(partial,p);
        s.append(0x1000,partial.data(),partial.size()); assert(!s.next());
        s.reset(); freshValid(s,0x3000);
    }
}
'''
        with tempfile.TemporaryDirectory() as temp:
            src = pathlib.Path(temp) / "sif1_stream_test.cpp"
            exe = pathlib.Path(temp) / "sif1_stream_test"
            src.write_text(code, encoding="utf-8")
            built = subprocess.run(
                [compiler, "-std=c++20", "-O1", "-Wall", "-Wextra",
                 "-I", str(ROOT / "native/runner"), str(src), "-o", str(exe)],
                capture_output=True, text=True, timeout=30)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            ran = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)


if __name__ == "__main__":
    unittest.main()
