#include "capture/gs_rejected_replay.h"

#include <chrono>
#include <cstddef>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>

namespace {
namespace fs = std::filesystem;
using drakengard::GsReplayFrame;
using drakengard::retainRejectedGsReplay;

void require(bool pass, const char* message) {
    if (!pass) throw std::runtime_error(message);
}

void env(const char* name, const std::string& value) {
#ifdef _WIN32
    require(_putenv_s(name, value.c_str()) == 0, "Cannot set test environment");
#else
    require((value.empty() ? unsetenv(name) : setenv(name, value.c_str(), 1)) == 0, "Cannot set test environment");
#endif
}

std::string read(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    require(file.is_open(), "Expected archive or sentinel file is absent");
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

std::string normal(const GsReplayFrame& frame) {
    std::ostringstream out(std::ios::binary);
    drakengard::writeGsReplayArchive(out, frame);
    return out.str();
}

// Poison known ABI padding without changing any field or invalidating bools.
void poisonFramePadding(GSFrameReg& frame, unsigned char poison) {
    auto* bytes = reinterpret_cast<unsigned char*>(&frame);
    for (std::size_t i = offsetof(GSFrameReg, psm) + sizeof(frame.psm);
         i < offsetof(GSFrameReg, fbmsk); ++i) bytes[i] = poison;
}

void poisonTransferPadding(GSTransferCommand& transfer, unsigned char poison) {
    auto* bytes = reinterpret_cast<unsigned char*>(&transfer.bitbltbuf);
    for (std::size_t i = offsetof(GSBitBltBuf, spsm) + sizeof(transfer.bitbltbuf.spsm);
         i < offsetof(GSBitBltBuf, dbp); ++i) bytes[i] = poison;
    bytes = reinterpret_cast<unsigned char*>(&transfer.trxpos);
    for (std::size_t i = offsetof(GSTrxPos, dir) + sizeof(transfer.trxpos.dir);
         i < sizeof(GSTrxPos); ++i) bytes[i] = poison;
}

void checkArchivePadding() {
    GsReplayFrame a, b;
    auto initialize = [](GsReplayFrame& frame, unsigned char poison) {
        frame.startTick = 13;
        frame.endTick = 29;
        frame.scanout.kind = drakengard::GsReplayScanout::Kind::Direct;
        frame.scanout.source.fbp = 17;
        frame.scanout.source.fbw = 8;
        frame.scanout.source.psm = 3;
        frame.scanout.source.fbmsk = 0x12345678;
        frame.scanout.width = 640;
        poisonFramePadding(frame.scanout.source, poison);
        frame.draws.resize(1);
        auto& batch = frame.draws[0].batch;
        batch.vertexCount = 2;
        batch.vertices[0].x = 21;
        batch.state.context.frame.fbp = 23;
        batch.state.context.frame.fbw = 7;
        batch.state.context.frame.psm = 4;
        batch.state.context.frame.fbmsk = 0x87654321;
        batch.state.textureWidth = 32;
        poisonFramePadding(batch.state.context.frame, poison);
        frame.colorUploads.emplace_back();
        auto& transfer = frame.colorUploads[0].transfer;
        transfer.bitbltbuf.sbp = 11;
        transfer.bitbltbuf.sbw = 4;
        transfer.bitbltbuf.spsm = 2;
        transfer.bitbltbuf.dbp = 19;
        transfer.bitbltbuf.dbw = 6;
        transfer.bitbltbuf.dpsm = 1;
        transfer.trxpos.ssax = 5;
        transfer.trxpos.dir = 1;
        transfer.trxreg.rrw = 32;
        transfer.direction = 2;
        poisonTransferPadding(transfer, poison);
    };
    initialize(a, 0x55);
    initialize(b, 0xaa);
    const auto first = normal(a);
    require(first == normal(b), "Archive bytes depend on source padding");

    // Check serialized fields at their ABI offsets as well as equality.
    const std::size_t scanoutOffset = sizeof(drakengard::gsReplayArchiveHeader) + 2 * sizeof(uint64_t);
    auto fieldEquals = [&](std::size_t offset, const auto& value) {
        require(offset + sizeof(value) <= first.size() &&
                std::memcmp(first.data() + offset, &value, sizeof(value)) == 0,
                "Archive omitted a nonzero field");
    };
    fieldEquals(scanoutOffset + offsetof(drakengard::GsReplayScanout, source) + offsetof(GSFrameReg, fbmsk),
                a.scanout.source.fbmsk);
    const std::size_t drawOffset = scanoutOffset + sizeof(drakengard::GsReplayScanout) +
        sizeof(uint32_t) + GsReplayFrame::PageCount + sizeof(uint32_t);
    fieldEquals(drawOffset + offsetof(GSPrimitiveBatch, state) + offsetof(GSDrawState, context) +
                offsetof(GSContext, frame) + offsetof(GSFrameReg, fbmsk),
                a.draws[0].batch.state.context.frame.fbmsk);
    const std::size_t transferOffset = drawOffset + sizeof(GSPrimitiveBatch) + 2 + sizeof(uint32_t) +
        sizeof(uint32_t) + sizeof(uint32_t);
    fieldEquals(transferOffset + offsetof(GSTransferCommand, bitbltbuf) + offsetof(GSBitBltBuf, dbp),
                a.colorUploads[0].transfer.bitbltbuf.dbp);
    fieldEquals(transferOffset + offsetof(GSTransferCommand, direction), a.colorUploads[0].transfer.direction);
    auto zeroPadding = [&](std::size_t offset, std::size_t size) {
        require(offset + size <= first.size(), "Archive padding lies outside output");
        for (std::size_t i = 0; i < size; ++i)
            require(first[offset + i] == 0, "Archive contains nonzero padding");
    };
    constexpr auto framePadding = offsetof(GSFrameReg, psm) + sizeof(GSFrameReg::psm);
    constexpr auto framePaddingSize = offsetof(GSFrameReg, fbmsk) - framePadding;
    zeroPadding(scanoutOffset + offsetof(drakengard::GsReplayScanout, source) + framePadding, framePaddingSize);
    zeroPadding(drawOffset + offsetof(GSPrimitiveBatch, state) + offsetof(GSDrawState, context) +
                offsetof(GSContext, frame) + framePadding, framePaddingSize);
    zeroPadding(transferOffset + offsetof(GSTransferCommand, trxpos) + offsetof(GSTrxPos, dir) + sizeof(GSTrxPos::dir),
                sizeof(GSTrxPos) - offsetof(GSTrxPos, dir) - sizeof(GSTrxPos::dir));
}

void setOutput(const fs::path& directory) {
    env("DRAKENGARD_FRAME_OUTPUT", (directory / "frame.ppm").string());
}

void check(const fs::path& dir, bool failure) {
    GsReplayFrame frame;
    frame.startTick = 70; frame.endTick = 71;
    std::vector<uint8_t> vram(GSMem::MEMORY_SIZE, 0x71);
    frame.sharedInitialVram = std::make_shared<drakengard::GsVBlankVram>(vram);
    frame.uploadedPages.set(14);
    frame.scanout.kind = drakengard::GsReplayScanout::Kind::Direct;
    frame.scanout.width = 640; frame.scanout.readHeight = 256;
    frame.draws.resize(2);
    frame.draws[0].rgba = std::make_shared<const std::vector<uint8_t>>(16, 0xb5);
    frame.draws[1].rgba = frame.draws[0].rgba;
    GsReplayFrame::ColorUpload upload{};
    upload.beforeDraw=1; upload.firstPixel=1; upload.pixels={0x80,0x23,0x12,0xff};
    frame.colorUploads.push_back(upload);
    constexpr auto primitive = "Unsupported GS primitive or framebuffer state: FBP=32";
    constexpr auto otherPrimitive = "Unsupported GS primitive or framebuffer state: FBP=7";
    constexpr auto depth = "GS replay draw addresses an unsupported depth surface";
    setOutput(dir);
    env("DRAKENGARD_GS_REJECT_ARCHIVES", ""); retainRejectedGsReplay(frame, primitive);
    env("DRAKENGARD_GS_REJECT_ARCHIVES", "0"); retainRejectedGsReplay(frame, primitive);
    env("DRAKENGARD_GS_REJECT_ARCHIVES", "1");
    env("DRAKENGARD_FRAME_OUTPUT", ""); retainRejectedGsReplay(frame, primitive);
    setOutput(dir);
    frame.status = GsReplayFrame::Status::BudgetExceeded;
    retainRejectedGsReplay(frame, depth);
    require(fs::is_empty(dir), "Disabled or incomplete frame performed file I/O");
    frame.status = GsReplayFrame::Status::Complete;
    if (failure) {
        const auto blocked = dir/"regular-file";
        std::ofstream(blocked) << "existing";
        setOutput(blocked);
        retainRejectedGsReplay(frame, primitive);
        setOutput(dir);
        retainRejectedGsReplay(frame, otherPrimitive);
        retainRejectedGsReplay(frame, depth);
        require(read(blocked) == "existing" && read(dir/"gs-reject-2-70-71.bin") == normal(frame),
                "Failed capture damaged existing data or blocked subsequent CPU fallback sampling");
        require(std::distance(fs::directory_iterator(dir), {}) == 2, "A failed reason was attempted more than once");
        return;
    }
    const auto previous = dir/"gs-reject-1-70-71.bin";
    const auto abandoned = dir/"gs-reject-1-70-71.partial";
    std::ofstream(previous) << "previous capture";
    fs::create_directory(abandoned);
    std::ofstream(abandoned/"replay.bin") << "previous incomplete capture";
    retainRejectedGsReplay(frame, primitive);
    require(read(previous) == "previous capture" && read(abandoned/"replay.bin") == "previous incomplete capture",
            "Capture overwrote prior archive or staging data");
    require(read(dir/"gs-reject-1-70-71-1.bin") == normal(frame), "First archive differs from the original serializer");
    frame.startTick = 71; frame.endTick = 72;
    retainRejectedGsReplay(frame, otherPrimitive);
    frame.startTick = 80; frame.endTick = 81;
    retainRejectedGsReplay(frame, depth);
    require(read(dir/"gs-reject-2-80-81.bin") == normal(frame), "Second archive does not describe its own interval");
    frame.startTick=84; frame.endTick=85;
    retainRejectedGsReplay(frame, "GS perspective texture coordinates outside supported range: 19,-7,0");
    require(std::distance(fs::directory_iterator(dir), {}) == 4, "Unexpected third archive or staging residue");
    using drakengard::gsRejectedReplay::reasonClass;
    require(reasonClass("GS replay draw 1 samples written depth page 43") ==
            reasonClass("GS replay draw 52 samples written depth page 192"), "Draw indices split a single cause");
    require(reasonClass("GS image upload overlaps color page 37 (base=8)") !=
            reasonClass("GS image upload overlaps depth page 37 (base=8)"), "Different affected surfaces merged");
}
}

int main(int argc, char**) {
    try {
        const auto parent = fs::canonical(fs::current_path());
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        auto dir = parent / ("gs-rejected-replay-test-"+std::to_string(stamp));
        require(fs::create_directory(dir), "Could not reserve a fresh test directory");
        checkArchivePadding();
        check(dir, argc > 1);
        require(fs::canonical(dir).parent_path() == parent, "Test output escaped its working directory");
        fs::remove_all(dir);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
