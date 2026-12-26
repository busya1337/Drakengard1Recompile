#pragma once

#include "gs_frame_replay.h"
#include <cstddef>
#include <cstring>
#include <fstream>
#include <type_traits>

namespace drakengard {

inline constexpr std::array<uint32_t, 4> gsReplayArchiveHeader{
    0x31525347u, sizeof(GSPrimitiveBatch), sizeof(GSTransferCommand), sizeof(GsReplayScanout)
};

// Private capture for replay with the same native ABI. Pixel blocks are stored
// once, including when many consecutive draws share a texture snapshot.
enum class GsReplayArchiveStorage { Compatible, Compact };

// Serialize native ABI fields individually. Padding stays zero even when the
// source object has been copied from storage with indeterminate padding.
namespace gs_replay_archive_detail {
// GSR1/GSR2 use the native 64-bit ABI record sizes.
static_assert(sizeof(GSPrimitiveBatch) == 312);
static_assert(sizeof(GSTransferCommand) == 36);
static_assert(sizeof(GsReplayScanout) == 48);

template<class T>
using NativeBytes = std::array<uint8_t, sizeof(T)>;

template<class T>
inline void scalar(uint8_t* dst, const T& value) {
    static_assert(std::is_trivially_copyable_v<T> && !std::is_class_v<T>);
    std::memcpy(dst, &value, sizeof(T));
}
inline void store(uint8_t* dst, const GSVertex& value) {
    static_assert(std::is_standard_layout_v<GSVertex> && std::is_trivially_copyable_v<GSVertex>);
    scalar(dst + offsetof(GSVertex, x), value.x);
    scalar(dst + offsetof(GSVertex, y), value.y);
    scalar(dst + offsetof(GSVertex, z), value.z);
    scalar(dst + offsetof(GSVertex, r), value.r);
    scalar(dst + offsetof(GSVertex, g), value.g);
    scalar(dst + offsetof(GSVertex, b), value.b);
    scalar(dst + offsetof(GSVertex, a), value.a);
    scalar(dst + offsetof(GSVertex, q), value.q);
    scalar(dst + offsetof(GSVertex, s), value.s);
    scalar(dst + offsetof(GSVertex, t), value.t);
    scalar(dst + offsetof(GSVertex, u), value.u);
    scalar(dst + offsetof(GSVertex, v), value.v);
    scalar(dst + offsetof(GSVertex, fog), value.fog);
}
inline void store(uint8_t* dst, const GSFrameReg& value) {
    static_assert(std::is_standard_layout_v<GSFrameReg> && std::is_trivially_copyable_v<GSFrameReg>);
    scalar(dst + offsetof(GSFrameReg, fbp), value.fbp);
    scalar(dst + offsetof(GSFrameReg, fbw), value.fbw);
    scalar(dst + offsetof(GSFrameReg, psm), value.psm);
    scalar(dst + offsetof(GSFrameReg, fbmsk), value.fbmsk);
}
inline void store(uint8_t* dst, const GSZbufReg& value) {
    static_assert(std::is_standard_layout_v<GSZbufReg> && std::is_trivially_copyable_v<GSZbufReg>);
    scalar(dst + offsetof(GSZbufReg, zbp), value.zbp);
    scalar(dst + offsetof(GSZbufReg, psm), value.psm);
    scalar(dst + offsetof(GSZbufReg, zmask), value.zmask);
}
inline void store(uint8_t* dst, const GSScissorReg& value) {
    static_assert(std::is_standard_layout_v<GSScissorReg> && std::is_trivially_copyable_v<GSScissorReg>);
    scalar(dst + offsetof(GSScissorReg, x0), value.x0);
    scalar(dst + offsetof(GSScissorReg, x1), value.x1);
    scalar(dst + offsetof(GSScissorReg, y0), value.y0);
    scalar(dst + offsetof(GSScissorReg, y1), value.y1);
}
inline void store(uint8_t* dst, const GSTex0Reg& value) {
    static_assert(std::is_standard_layout_v<GSTex0Reg> && std::is_trivially_copyable_v<GSTex0Reg>);
    scalar(dst + offsetof(GSTex0Reg, tbp0), value.tbp0);
    scalar(dst + offsetof(GSTex0Reg, tbw), value.tbw);
    scalar(dst + offsetof(GSTex0Reg, psm), value.psm);
    scalar(dst + offsetof(GSTex0Reg, tw), value.tw);
    scalar(dst + offsetof(GSTex0Reg, th), value.th);
    scalar(dst + offsetof(GSTex0Reg, tcc), value.tcc);
    scalar(dst + offsetof(GSTex0Reg, tfx), value.tfx);
    scalar(dst + offsetof(GSTex0Reg, cbp), value.cbp);
    scalar(dst + offsetof(GSTex0Reg, cpsm), value.cpsm);
    scalar(dst + offsetof(GSTex0Reg, csm), value.csm);
    scalar(dst + offsetof(GSTex0Reg, csa), value.csa);
    scalar(dst + offsetof(GSTex0Reg, cld), value.cld);
}
inline void store(uint8_t* dst, const GSXYOffsetReg& value) {
    static_assert(std::is_standard_layout_v<GSXYOffsetReg> && std::is_trivially_copyable_v<GSXYOffsetReg>);
    scalar(dst + offsetof(GSXYOffsetReg, ofx), value.ofx);
    scalar(dst + offsetof(GSXYOffsetReg, ofy), value.ofy);
}
inline void store(uint8_t* dst, const GSTexaReg& value) {
    static_assert(std::is_standard_layout_v<GSTexaReg> && std::is_trivially_copyable_v<GSTexaReg>);
    scalar(dst + offsetof(GSTexaReg, ta0), value.ta0);
    scalar(dst + offsetof(GSTexaReg, aem), value.aem);
    scalar(dst + offsetof(GSTexaReg, ta1), value.ta1);
}
inline void store(uint8_t* dst, const GSTexClutReg& value) {
    static_assert(std::is_standard_layout_v<GSTexClutReg> && std::is_trivially_copyable_v<GSTexClutReg>);
    scalar(dst + offsetof(GSTexClutReg, cbw), value.cbw);
    scalar(dst + offsetof(GSTexClutReg, cou), value.cou);
    scalar(dst + offsetof(GSTexClutReg, cov), value.cov);
}
inline void store(uint8_t* dst, const GSContext& value) {
    static_assert(std::is_standard_layout_v<GSContext> && std::is_trivially_copyable_v<GSContext>);
    store(dst + offsetof(GSContext, frame), value.frame);
    store(dst + offsetof(GSContext, scissor), value.scissor);
    store(dst + offsetof(GSContext, tex0), value.tex0);
    store(dst + offsetof(GSContext, xyoffset), value.xyoffset);
    store(dst + offsetof(GSContext, zbuf), value.zbuf);
    scalar(dst + offsetof(GSContext, tex1), value.tex1);
    scalar(dst + offsetof(GSContext, miptbp1), value.miptbp1);
    scalar(dst + offsetof(GSContext, miptbp2), value.miptbp2);
    scalar(dst + offsetof(GSContext, clamp), value.clamp);
    scalar(dst + offsetof(GSContext, alpha), value.alpha);
    scalar(dst + offsetof(GSContext, test), value.test);
    scalar(dst + offsetof(GSContext, fba), value.fba);
}
inline void store(uint8_t* dst, const GSPrimReg& value) {
    static_assert(std::is_standard_layout_v<GSPrimReg> && std::is_trivially_copyable_v<GSPrimReg>);
    scalar(dst + offsetof(GSPrimReg, type), value.type);
    scalar(dst + offsetof(GSPrimReg, iip), value.iip);
    scalar(dst + offsetof(GSPrimReg, tme), value.tme);
    scalar(dst + offsetof(GSPrimReg, fge), value.fge);
    scalar(dst + offsetof(GSPrimReg, abe), value.abe);
    scalar(dst + offsetof(GSPrimReg, aa1), value.aa1);
    scalar(dst + offsetof(GSPrimReg, fst), value.fst);
    scalar(dst + offsetof(GSPrimReg, ctxt), value.ctxt);
    scalar(dst + offsetof(GSPrimReg, fix), value.fix);
}
inline void store(uint8_t* dst, const GSBitBltBuf& value) {
    static_assert(std::is_standard_layout_v<GSBitBltBuf> && std::is_trivially_copyable_v<GSBitBltBuf>);
    scalar(dst + offsetof(GSBitBltBuf, sbp), value.sbp);
    scalar(dst + offsetof(GSBitBltBuf, sbw), value.sbw);
    scalar(dst + offsetof(GSBitBltBuf, spsm), value.spsm);
    scalar(dst + offsetof(GSBitBltBuf, dbp), value.dbp);
    scalar(dst + offsetof(GSBitBltBuf, dbw), value.dbw);
    scalar(dst + offsetof(GSBitBltBuf, dpsm), value.dpsm);
}
inline void store(uint8_t* dst, const GSTrxPos& value) {
    static_assert(std::is_standard_layout_v<GSTrxPos> && std::is_trivially_copyable_v<GSTrxPos>);
    scalar(dst + offsetof(GSTrxPos, ssax), value.ssax);
    scalar(dst + offsetof(GSTrxPos, ssay), value.ssay);
    scalar(dst + offsetof(GSTrxPos, dsax), value.dsax);
    scalar(dst + offsetof(GSTrxPos, dsay), value.dsay);
    scalar(dst + offsetof(GSTrxPos, dir), value.dir);
}
inline void store(uint8_t* dst, const GSTrxReg& value) {
    static_assert(std::is_standard_layout_v<GSTrxReg> && std::is_trivially_copyable_v<GSTrxReg>);
    scalar(dst + offsetof(GSTrxReg, rrw), value.rrw);
    scalar(dst + offsetof(GSTrxReg, rrh), value.rrh);
}
inline void store(uint8_t* dst, const GSDrawState& value) {
    static_assert(std::is_standard_layout_v<GSDrawState> && std::is_trivially_copyable_v<GSDrawState>);
    store(dst + offsetof(GSDrawState, context), value.context);
    store(dst + offsetof(GSDrawState, prim), value.prim);
    store(dst + offsetof(GSDrawState, texa), value.texa);
    store(dst + offsetof(GSDrawState, texclut), value.texclut);
    scalar(dst + offsetof(GSDrawState, pabe), value.pabe);
    scalar(dst + offsetof(GSDrawState, scanmsk), value.scanmsk);
    scalar(dst + offsetof(GSDrawState, dimx), value.dimx);
    scalar(dst + offsetof(GSDrawState, dthe), value.dthe);
    scalar(dst + offsetof(GSDrawState, colclamp), value.colclamp);
    scalar(dst + offsetof(GSDrawState, fogR), value.fogR);
    scalar(dst + offsetof(GSDrawState, fogG), value.fogG);
    scalar(dst + offsetof(GSDrawState, fogB), value.fogB);
    scalar(dst + offsetof(GSDrawState, textureWidth), value.textureWidth);
    scalar(dst + offsetof(GSDrawState, textureHeight), value.textureHeight);
    scalar(dst + offsetof(GSDrawState, linearFilter), value.linearFilter);
}
inline void store(uint8_t* dst, const GSPrimitiveBatch& value) {
    static_assert(std::is_standard_layout_v<GSPrimitiveBatch> && std::is_trivially_copyable_v<GSPrimitiveBatch>);
    static_assert(sizeof(value.vertices) == 3 * sizeof(GSVertex));
    for (std::size_t i = 0; i < value.vertices.size(); ++i)
        store(dst + offsetof(GSPrimitiveBatch, vertices) + i * sizeof(GSVertex), value.vertices[i]);
    scalar(dst + offsetof(GSPrimitiveBatch, vertexCount), value.vertexCount);
    store(dst + offsetof(GSPrimitiveBatch, state), value.state);
}
inline void store(uint8_t* dst, const GSTransferCommand& value) {
    static_assert(std::is_standard_layout_v<GSTransferCommand> && std::is_trivially_copyable_v<GSTransferCommand>);
    store(dst + offsetof(GSTransferCommand, bitbltbuf), value.bitbltbuf);
    store(dst + offsetof(GSTransferCommand, trxpos), value.trxpos);
    store(dst + offsetof(GSTransferCommand, trxreg), value.trxreg);
    scalar(dst + offsetof(GSTransferCommand, direction), value.direction);
}
inline void store(uint8_t* dst, const GsReplayScanout& value) {
    static_assert(std::is_standard_layout_v<GsReplayScanout> && std::is_trivially_copyable_v<GsReplayScanout>);
    scalar(dst + offsetof(GsReplayScanout, kind), value.kind);
    store(dst + offsetof(GsReplayScanout, source), value.source);
    scalar(dst + offsetof(GsReplayScanout, originX), value.originX);
    scalar(dst + offsetof(GsReplayScanout, originY), value.originY);
    scalar(dst + offsetof(GsReplayScanout, width), value.width);
    scalar(dst + offsetof(GsReplayScanout, readHeight), value.readHeight);
    scalar(dst + offsetof(GsReplayScanout, displayHeight), value.displayHeight);
    scalar(dst + offsetof(GsReplayScanout, smode2), value.smode2);
}

template<class T>
inline NativeBytes<T> serialize(const T& value) {
    NativeBytes<T> bytes{};
    store(bytes.data(), value);
    return bytes;
}
}

inline void writeGsReplayArchive(std::ostream& file, const GsReplayFrame& frame,
                                 GsReplayArchiveStorage storage = GsReplayArchiveStorage::Compatible) {
    const auto write = [&file]<class T>(const T& value) {
        static_assert(std::is_trivially_copyable_v<T>);
        file.write(reinterpret_cast<const char*>(&value), sizeof(value));
    };
    const auto bytes = [&](std::span<const uint8_t> pixels) {
        write(uint32_t(pixels.size()));
        if (!pixels.empty()) file.write(reinterpret_cast<const char*>(pixels.data()), pixels.size());
    };
    std::unordered_map<GsSnapshotStorageKey, uint32_t, GsSnapshotStorageHash> textures;
    bool encoded = false;
    if (std::any_of(frame.draws.begin(), frame.draws.end(), [](const auto& draw) {
            return draw.encoding != GsSnapshotEncoding::Rgba;
        })) {
        // GSR1 tools bound all decoded blocks together at 272 MiB and cap
        // the complete file at 320 MiB. Keep GSR1 whenever it remains readable.
        uint64_t decoded = frame.initialVramBytes().size();
        for (const auto& upload : frame.colorUploads) decoded += upload.pixels.size();
        for (const auto& draw : frame.draws) {
            if (draw.rgba && textures.try_emplace(draw.storageKey(), 0).second)
                decoded += draw.encoding == GsSnapshotEncoding::Rgba ? draw.storedBytes().size() :
                    uint64_t(draw.batch.state.textureWidth) * draw.batch.state.textureHeight * 4;
        }
        const uint64_t fileBytes = decoded + sizeof(gsReplayArchiveHeader) + 2 * sizeof(uint64_t) +
            sizeof(GsReplayScanout) + 3 * sizeof(uint32_t) + GsReplayFrame::PageCount +
            frame.draws.size() * (sizeof(GSPrimitiveBatch) + 2 + sizeof(uint32_t)) + textures.size() * sizeof(uint32_t) +
            frame.colorUploads.size() * (sizeof(GSTransferCommand) + 3 * sizeof(uint32_t));
        encoded = storage == GsReplayArchiveStorage::Compact || decoded > 272ull * 1024 * 1024 ||
                  fileBytes > 320ull * 1024 * 1024;
        textures.clear();
    }
    auto header = gsReplayArchiveHeader;
    if (encoded) header[0] = 0x32525347u; // GSR2 adds one storage encoding per draw.
    write(header);
    write(frame.startTick);
    write(frame.endTick);
    const auto writeNative = [&](const auto& value) {
        const auto data = gs_replay_archive_detail::serialize(value);
        file.write(reinterpret_cast<const char*>(data.data()), data.size());
    };
    writeNative(frame.scanout);
    bytes(frame.initialVramBytes());
    for (std::size_t page = 0; page < GsReplayFrame::PageCount; ++page) write(uint8_t(frame.uploadedPages[page]));

    write(uint32_t(frame.draws.size()));
    for (const auto& draw : frame.draws) {
        writeNative(draw.batch);
        write(uint8_t(draw.status));
        write(uint8_t(draw.matchesVram));
        if (encoded) write(uint8_t(draw.encoding));
        if (draw.rgba) {
            const auto [entry, inserted] = textures.try_emplace(draw.storageKey(), uint32_t(textures.size()) + 1u);
            write(entry->second);
            if (inserted) {
                if (!encoded && draw.encoding != GsSnapshotEncoding::Rgba) {
                    std::vector<uint8_t> oneTexture;
                    bytes(draw.decodedPixels(oneTexture));
                } else {
                    bytes(draw.storedBytes());
                }
            }
        } else {
            write(uint32_t(0));
        }
    }
    write(uint32_t(frame.colorUploads.size()));
    for (const auto& upload : frame.colorUploads) {
        write(uint32_t(upload.beforeDraw));
        writeNative(upload.transfer);
        write(upload.firstPixel);
        bytes(upload.pixels);
    }
    if (!file) throw std::runtime_error("Could not write GS replay archive");
}

}
