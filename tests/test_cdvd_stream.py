import os
import pathlib
import shutil
import subprocess
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[1]


class CdvdStreamTests(unittest.TestCase):
    def test_stream_state_reads_and_bounds_cpp(self):
        compiler = os.environ.get("CXX") or shutil.which("clang++") or shutil.which("g++")
        self.assertIsNotNone(compiler, "clang++ or g++ is required for the CDVD stream test")
        code = r'''
#include "cdvd_rpc.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <vector>
using namespace drakengard;

IsoMedia::IsoMedia(const std::filesystem::path&) { m_sectors = 1000; }
bool IsoMedia::readSectors(uint32_t lsn, uint32_t count, std::span<uint8_t> out) {
    if (uint64_t(lsn) + count > m_sectors || out.size() != size_t(count) * 2048) return false;
    for (uint32_t sector = 0; sector < count; ++sector) {
        auto* data = out.data() + size_t(sector) * 2048;
        std::fill_n(data, 2048, uint8_t(0));
        const uint32_t value = lsn + sector;
        for (unsigned byte = 0; byte < 4; ++byte) data[byte] = uint8_t(value >> (byte * 8));
    }
    return true;
}
std::optional<IsoFile> IsoMedia::find(const std::string&) const { return std::nullopt; }

struct Host final : CdvdHost {
    std::vector<uint8_t> ram = std::vector<uint8_t>(2 * 1024 * 1024);
    bool validEe(uint32_t address, size_t bytes) override {
        return uint64_t(address) + bytes <= ram.size();
    }
    void writeEe(uint32_t address, const void* data, size_t bytes) override {
        std::memcpy(ram.data() + address, data, bytes);
    }
};

static void put(std::span<uint8_t> bytes, size_t word, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) bytes[word * 4 + i] = uint8_t(value >> (i * 8));
}
static uint32_t get(std::span<const uint8_t> bytes) {
    return uint32_t(bytes[0]) | uint32_t(bytes[1]) << 8 |
           uint32_t(bytes[2]) << 16 | uint32_t(bytes[3]) << 24;
}
static uint32_t eeWord(const Host& host, uint32_t address) {
    return get(std::span<const uint8_t>(host.ram).subspan(address, 4));
}
static uint32_t stream(CdvdRpc& rpc, Host& host, uint32_t command,
                       uint32_t arg0 = 0, uint32_t arg1 = 0, uint32_t buffer = 0,
                       uint32_t mode = 0) {
    std::array<uint8_t, 20> args{};
    std::array<uint8_t, 4> reply{};
    put(args, 0, arg0); put(args, 1, arg1); put(args, 2, buffer);
    put(args, 3, command); put(args, 4, mode);
    assert(rpc.call(0x80000595u, 9, args, reply, host));
    return get(reply);
}
static void cdInit(CdvdRpc& rpc, Host& host) {
    std::array<uint8_t, 4> args{};
    std::array<uint8_t, 4> reply{};
    assert(rpc.call(0x80000592u, 0, args, reply, host));
    assert(get(reply) == 1);
}

int main() {
    IsoMedia media("fake");
    CdvdRpc rpc(media);
    Host host;
    cdInit(rpc, host);
    assert(stream(rpc, host, 6) == 0); // STAT before INIT
    assert(stream(rpc, host, 5, 80, 5, 0x120600) == 1);
    assert(stream(rpc, host, 6) == 0); // INIT has no data until START

    assert(stream(rpc, host, 1, 100) == 1);
    assert(stream(rpc, host, 6) == 80); // 80 total sectors in five 16-sector banks
    assert(stream(rpc, host, 7) == 1);
    assert(stream(rpc, host, 6) == 0);
    assert(stream(rpc, host, 2, 0, 1, 0x1000) == 0); // paused read
    assert(stream(rpc, host, 8) == 1);
    assert(stream(rpc, host, 6) == 80);

    assert(stream(rpc, host, 2, 0, 2, 0x1000, 0x1234) == 2);
    assert(host.ram[0x1000] == 100 && host.ram[0x1000 + 2048] == 101);
    assert(stream(rpc, host, 6) == 80); // synchronous producer refills consumed sectors

    assert(stream(rpc, host, 4, 400) == 1); // SEEK is an absolute LSN and starts the stream
    assert(stream(rpc, host, 2, 0, 1, 0x1000) == 1);
    assert(eeWord(host, 0x1000) == 400);
    assert(stream(rpc, host, 9, 700) == 1); // SEEKF is also an absolute LSN
    assert(stream(rpc, host, 2, 0, 1, 0x1000) == 1);
    assert(eeWord(host, 0x1000) == 700);
    assert(stream(rpc, host, 4, 1000) == 0); // invalid seek leaves current position intact
    assert(stream(rpc, host, 2, 0, 1, 0x1000) == 1);
    assert(eeWord(host, 0x1000) == 701);

    assert(stream(rpc, host, 3) == 1);
    assert(stream(rpc, host, 6) == 0);
    assert(stream(rpc, host, 2, 0, 1, 0x1000) == 0);
    assert(stream(rpc, host, 1, 995) == 1);
    assert(stream(rpc, host, 6) == 5); // never report sectors beyond media EOF
    const uint32_t partial = stream(rpc, host, 2, 0, 10, 0x1000);
    assert((partial & 0xffffu) == 5 && (partial >> 16) == 0x20);
    assert(eeWord(host, 0x1000) == 995 && eeWord(host, 0x1000 + 4 * 2048) == 999);
    assert(stream(rpc, host, 6) == 0);

    assert(stream(rpc, host, 1, 10) == 1);
    bool rejected = false;
    try { (void)stream(rpc, host, 2, 0, 1, 0); }
    catch (const std::runtime_error&) { rejected = true; }
    assert(rejected); // active reads still reject invalid EE targets

    assert(stream(rpc, host, 3) == 1);
    assert(stream(rpc, host, 5, 10, 3, 0x120600) == 1);
    assert(stream(rpc, host, 1, 20) == 1);
    assert(stream(rpc, host, 6) == 9); // cdvdstm rounds each bank down to whole sectors
}
'''
        with tempfile.TemporaryDirectory(prefix="cdvd-stream-") as temp:
            src = pathlib.Path(temp) / "cdvd_stream_test.cpp"
            exe = pathlib.Path(temp) / "cdvd_stream_test.exe"
            src.write_text(code, encoding="utf-8")
            built = subprocess.run(
                [compiler, "-std=c++20", "-O1", "-Wall", "-Wextra",
                 "-I", str(ROOT / "native/runner"), str(src),
                 str(ROOT / "native/runner/cdvd_rpc.cpp"), "-o", str(exe)],
                capture_output=True, text=True, timeout=60)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            ran = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)
            self.assertIn("mode=0x1234", ran.stderr)
            self.assertIn("lsn=0x64 next=0x66", ran.stderr)


if __name__ == "__main__":
    unittest.main()
