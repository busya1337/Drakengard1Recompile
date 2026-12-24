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
