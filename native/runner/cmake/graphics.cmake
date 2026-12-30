# Correct PCRTC framebuffer reads in a build-local copy of the pinned backend.
file(READ "${CMAKE_SOURCE_DIR}/ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp" graphics_source)
include("${CMAKE_CURRENT_LIST_DIR}/pinned_patch.cmake")
drakengard_replace_pinned(graphics_source "#include <stdexcept>"
    "#include <stdexcept>\n#include <memory>" "GS <memory> include")
drakengard_replace_pinned(graphics_source
    "    const uint32_t stride = fbw * 64u * bytesPerPixel;\n\n    for (uint32_t y = 0; y < height; ++y)"
    "    const uint32_t stride = fbw * 64u * bytesPerPixel;\n\n    if (useLocalMemoryLayout && frame.psm == GS_PSM_CT32 &&\n        drakengard::copyFrameToHostRgbaCt32Fast(m_vram, basePtr, fbw, width, height,\n            sourceOriginX, sourceOriginY, preserveAlpha, outPixels))\n        return true;\n\n    for (uint32_t y = 0; y < height; ++y)"
    "GS CT32 block scanout conversion")
set(copy_begin "        selected = displayFrame;\n        pixels.clear();")
string(REPLACE "${copy_begin}"
    "        const uint32_t readHeight=gsScanoutReadHeight(height,request.smode2);\n${copy_begin}"
    graphics_next "${graphics_source}")
if(graphics_next STREQUAL graphics_source)
    message(FATAL_ERROR "Pinned GS scanout source contract changed")
endif()
set(graphics_source "${graphics_next}")
foreach(frame IN ITEMS "request.preferredSource" "displayFrame" "candidate")
    string(REPLACE "CopyFrameToHostRgba(${frame}, width, height,"
        "CopyFrameToHostRgba(${frame}, width, readHeight," graphics_next "${graphics_source}")
    if(graphics_next STREQUAL graphics_source)
        message(FATAL_ERROR "Pinned GS framebuffer read changed: ${frame}")
    endif()
    set(graphics_source "${graphics_next}")
endforeach()
set(copy_end "        return true;\n    };\n\n    if (valid1 && valid2)")
string(REPLACE "${copy_end}"
    "        expandGsFrameScanout(pixels,kHostFrameWidth*4u,height,request.smode2);\n${copy_end}"
    graphics_next "${graphics_source}")
if(graphics_next STREQUAL graphics_source)
    message(FATAL_ERROR "Pinned GS scanout completion changed")
endif()
set(graphics_file "${CMAKE_BINARY_DIR}/private_scanout_GsCpuBackend.cpp")
set(color_anchor "                const TextureCombineResult color = combineTexture(tex, r, g, b, a, tr, tg, tb, ta);")
string(REPLACE "${color_anchor}"
    "${color_anchor}\n                if ((x%16)==0 && (y%4)==0) observeGsColor(state,r,g,b,a,texel,color.r,color.g,color.b,color.a);"
    graphics_diagnostic "${graphics_next}")
if(graphics_diagnostic STREQUAL graphics_next)
    message(FATAL_ERROR "Pinned GS sprite color diagnostic point changed")
endif()
# Pin the complete old four-channel arithmetic before replacing its body.
string(FIND "${graphics_diagnostic}" "    const uint8_t r = lerpChannel(" bilinear_begin)
string(FIND "${graphics_diagnostic}" "\n}\n\nvoid GSCpuBackend::DrawSprite" bilinear_end)
if(bilinear_begin LESS 0 OR bilinear_end LESS bilinear_begin)
    message(FATAL_ERROR "Pinned GS bilinear function boundary changed")
endif()
math(EXPR bilinear_length "${bilinear_end} - ${bilinear_begin}")
string(SUBSTRING "${graphics_diagnostic}" ${bilinear_begin} ${bilinear_length} bilinear_channels)
string(SHA256 bilinear_hash "${bilinear_channels}")
if(NOT bilinear_hash STREQUAL "bd835128f1eb8ffbf87d5094768ff304dde8fc22da0858aec8310216ad478d55")
    message(FATAL_ERROR "Pinned GS bilinear interpolation contract changed")
endif()
string(REPLACE "${bilinear_channels}"
    "    return drakengard::filterGsBilinearRgba(c00, c10, c01, c11, fx, fy);"
    graphics_filtered "${graphics_diagnostic}")
# The observed T8/CT32/CSA0 path indexes the already loaded CLUT directly.
# Read both current halfword banks on every sample.
set(clut_lookup_anchor "            return LookupCLUT(state, static_cast<u8>(out), tex.cpsm, tex.csm, tex.csa, tex.psm);")
string(REPLACE "${clut_lookup_anchor}"
    "            if (tex.psm == GS_PSM_T8 && tex.cpsm == GS_PSM_CT32 && tex.csa == 0u) {\n                const auto index = static_cast<u8>(out);\n                return uint32_t(m_clut[index]) | (uint32_t(m_clut[index + 256u]) << 16u);\n            }\n${clut_lookup_anchor}"
    graphics_clut_fast "${graphics_filtered}")
if(graphics_clut_fast STREQUAL graphics_filtered)
    message(FATAL_ERROR "Pinned GS indexed texture sample point changed")
endif()
string(REPLACE "    DrawPrimitive(batch);"
    "    const auto metricStart = drakengard::beginGsDrawMetric();\n    drakengard::GsFragmentScope fragments(batch);\n    drakengard::caimVifTrace.draw(batch);\n    DrawPrimitive(batch);\n    fragments.complete();\n    drakengard::completeGsDrawMetric(metricStart, batch);"
    graphics_measured "${graphics_clut_fast}")
if(graphics_measured STREQUAL graphics_clut_fast)
    message(FATAL_ERROR "Pinned GS completed-draw metric point changed")
endif()
string(REPLACE "void GSCpuBackend::LoadClutUnlocked(const GSTex0Reg &tex0, const GSTexClutReg &texclut)\n{"
    "void GSCpuBackend::LoadClutUnlocked(const GSTex0Reg &tex0, const GSTexClutReg &texclut)\n{\n    drakengard::observeGsClutLoad();"
    graphics_clut_measured "${graphics_measured}")
if(graphics_clut_measured STREQUAL graphics_measured)
    message(FATAL_ERROR "Pinned GS CLUT-load metric point changed")
endif()
drakengard_replace_pinned(graphics_clut_measured
    "void GSCpuBackend::LoadClutUnlocked(const GSTex0Reg &tex0, const GSTexClutReg &texclut)\n{\n    drakengard::observeGsClutLoad();"
    "void GSCpuBackend::LoadClutUnlocked(const GSTex0Reg &tex0, const GSTexClutReg &texclut)\n{\n    drakengard::observeGsClutLoad();\n    ++m_clutGeneration;\n    m_clutPaletteValid = false;"
    "invalidate cached GPU palette when the loaded CLUT changes")
drakengard_replace_pinned(graphics_clut_measured
    "uint32_t GSCpuBackend::SampleTexture(const GSDrawState &state, float s, float t, float q, uint16_t u, uint16_t v)\n{"
    [=[const uint32_t* GSCpuBackend::ClutPaletteTable(const GSDrawState& state)
{
    const auto& tex = state.context.tex0;
    const std::array<uint32_t, 16> key{
        tex.psm, tex.cpsm, tex.csm, tex.csa, state.texa.ta0, state.texa.ta1, state.texa.aem,
        m_clutPaletteLoadKey[0], m_clutPaletteLoadKey[1], m_clutPaletteLoadKey[2],
        m_clutPaletteLoadKey[3], m_clutPaletteLoadKey[4], m_clutPaletteLoadKey[5],
        m_clutPaletteLoadKey[6], m_clutPaletteLoadKey[7], m_clutPaletteLoadKey[8]};
    if (!m_clutPaletteValid || m_clutPaletteGeneration != m_clutGeneration || m_clutPaletteKey != key) {
        for (uint32_t i = 0; i < m_clutPalette.size(); ++i)
            m_clutPalette[i] = LookupCLUT(state, static_cast<uint8_t>(i), tex.cpsm, tex.csm, tex.csa, tex.psm);
        m_clutPaletteKey = key;
        m_clutPaletteGeneration = m_clutGeneration;
        m_clutPaletteValid = true;
    }
    return m_clutPalette.data();
}

uint32_t GSCpuBackend::SampleTexture(const GSDrawState &state, float s, float t, float q, uint16_t u, uint16_t v)
{]=]
    "cache LookupCLUT output for GPU palette uploads")
if(graphics_clut_measured STREQUAL graphics_measured)
    message(FATAL_ERROR "Pinned GS palette table insertion point changed")
endif()
# Windows/Wine TLS blocks are only 16-byte aligned; GSCpuBackend requires 64.
drakengard_replace_pinned(graphics_clut_measured
    "    thread_local GSCpuBackend snapshotBackend;"
    "    thread_local std::unique_ptr<GSCpuBackend> snapshotBackendOwner = std::make_unique<GSCpuBackend>();\n    auto& snapshotBackend = *snapshotBackendOwner;"
    "GS scanout backend aligned allocation")
# The pinned frontend constructs the concrete backend. Compile both GS units
# against its owned pool and give direct library clients the same class layout.
include("${CMAKE_CURRENT_LIST_DIR}/gs_cpu_fifo.cmake")
set(gs_backend_include "${CMAKE_BINARY_DIR}/private_gs_include")
set(gs_backend_header "${gs_backend_include}/runtime/gs/gs_cpu_backend.h")
file(READ "${CMAKE_SOURCE_DIR}/ps2xRuntime/include/runtime/gs/gs_cpu_backend.h" gs_backend_decl)
drakengard_replace_pinned(gs_backend_decl "#include <mutex>"
    "#include <mutex>\n#include \"${REPO_ROOT}/native/runner/gs_cpu_rows.h\"" "GS CPU row pool declaration")
drakengard_replace_pinned(gs_backend_decl "    size_t m_localToHostReadPos = 0;"
    "    size_t m_localToHostReadPos = 0;\n    drakengard::GsCpuRowsOwner m_cpuRows;" "GS CPU row pool owner")
drakengard_fifo_declaration(gs_backend_decl "${REPO_ROOT}/native/runner/gs_cpu_draw_fifo.h")
file(CONFIGURE OUTPUT "${gs_backend_header}" CONTENT "${gs_backend_decl}" @ONLY)
# The generated runner already searches private_headers first. Keep its unity
# compile flags stable while exposing only the GS overlay to other consumers.
file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/private_headers/runtime/gs/gs_cpu_backend.h"
    CONTENT "#pragma once\n#include \"${gs_backend_header}\"\n" @ONLY)
target_include_directories(ps2_runtime BEFORE INTERFACE
    "$<BUILD_INTERFACE:$<$<NOT:$<STREQUAL:$<TARGET_PROPERTY:NAME>,ps2EntryRunner>>:${gs_backend_include}>>")
include("${CMAKE_CURRENT_LIST_DIR}/gs_progressive_types.cmake")
drakengard_generate_progressive_gs_types(
    "${CMAKE_SOURCE_DIR}/ps2xRuntime/include/runtime/gs/gs_types.h"
    "${CMAKE_BINARY_DIR}/private_headers")
target_include_directories(ps2_runtime BEFORE PUBLIC "${CMAKE_BINARY_DIR}/private_headers")
set(gs_pinned_decl "#include \"runtime/gs/gs_cpu_backend.h\"")
set(gs_owned_decl "#include \"${gs_backend_header}\"")
drakengard_replace_pinned(graphics_clut_measured "${gs_pinned_decl}" "${gs_owned_decl}" "GS CPU backend include")
string(FIND "${graphics_clut_measured}" "void GSCpuBackend::WritePixel(" fragment_begin)
string(FIND "${graphics_clut_measured}" "\nuint32_t GSCpuBackend::LookupCLUT" fragment_end)
if(fragment_begin LESS 0 OR fragment_end LESS fragment_begin)
    message(FATAL_ERROR "Pinned GS pixel observation boundary changed")
endif()
math(EXPR fragment_length "${fragment_end} - ${fragment_begin}")
string(SUBSTRING "${graphics_clut_measured}" ${fragment_begin} ${fragment_length} fragment_body)
string(SHA256 fragment_hash "${fragment_body}")
if(NOT fragment_hash STREQUAL "aa63f006cd83bab547b5cd80bfe8da09823b02df87584efdee433db251408a02")
    message(FATAL_ERROR "Pinned GS pixel body changed")
endif()
set(fragment_observed "${fragment_body}")
drakengard_replace_pinned(fragment_observed
    "    const auto &ctx = state.context;"
    "    drakengard::observeGsFragment(drakengard::GsFragmentProbe::Enter);\n    const auto &ctx = state.context;" "GS fragment stage 0")
drakengard_replace_pinned(fragment_observed
    "    if (x < ctx.scissor.x0 || x > ctx.scissor.x1 || y < ctx.scissor.y0 || y > ctx.scissor.y1)\n        return;"
    "    if (x < ctx.scissor.x0 || x > ctx.scissor.x1 || y < ctx.scissor.y0 || y > ctx.scissor.y1) {\n        drakengard::observeGsFragment(drakengard::GsFragmentProbe::ScissorReject);\n        return;\n    }" "GS fragment stage 1")
drakengard_replace_pinned(fragment_observed
    "    if (!writeMask.writesAnything())"
    "    if(drakengard::gsFragmentProbe) drakengard::gsFragmentProbe->mask(writeMask.writeRgb,writeMask.writeAlpha,writeMask.writeDepth);\n    if (!writeMask.writesAnything())" "GS fragment stage 2")
drakengard_replace_pinned(fragment_observed
    "    if (!writeMask.writesAnything())\n    {"
    "    if (!writeMask.writesAnything())\n    {\n        drakengard::observeGsFragment(drakengard::GsFragmentProbe::AlphaReject);" "GS fragment stage 3")
drakengard_replace_pinned(fragment_observed
    "    if (!passesDestinationAlphaTest(ctx.test, static_cast<uint8_t>(fpsm), rawFramebufferPixel))\n    {"
    "    if (!passesDestinationAlphaTest(ctx.test, static_cast<uint8_t>(fpsm), rawFramebufferPixel))\n    {\n        drakengard::observeGsFragment(drakengard::GsFragmentProbe::DestinationReject);" "GS fragment stage 4")
drakengard_replace_pinned(fragment_observed
    "    if (!zpass)\n    {"
    "    if(drakengard::gsFragmentProbe) drakengard::gsFragmentProbe->testDepth(static_cast<uint32_t>(z),storedZ,zpass);\n    if (!zpass)\n    {\n        drakengard::observeGsFragment(drakengard::GsFragmentProbe::DepthReject);" "GS fragment stage 5")
drakengard_replace_pinned(fragment_observed
    "        WriteVramUnlocked(fpsm, fbp, fbw, x, y, pixel);"
    "        WriteVramUnlocked(fpsm, fbp, fbw, x, y, pixel);\n        drakengard::observeGsFragment(drakengard::GsFragmentProbe::FrameWrite);" "GS fragment stage 6")
drakengard_replace_pinned(fragment_observed
    "        WriteVramUnlocked(zpsm, zbp, fbw, x, y, z);"
    "        WriteVramUnlocked(zpsm, zbp, fbw, x, y, z);\n        drakengard::observeGsFragment(drakengard::GsFragmentProbe::DepthWrite);" "GS fragment stage 7")
drakengard_replace_pinned(fragment_observed
    "    u32 rawFramebufferPixel = 0;\n    u32 fbrgba = 0;\n    if (frmw)"
    "    u32 rawFramebufferPixel = 0;\n    u32 fbrgba = 0;\n    if (destinationAlphaTestNeedsRead)" "GS lazy framebuffer read for DATE only")
drakengard_replace_pinned(fragment_observed
    "    if (writeMask.writesFramebuffer())\n    {"
    [=[    if (writeMask.writesFramebuffer())
    {
        if (frmw && !destinationAlphaTestNeedsRead)
        {
            rawFramebufferPixel = ReadVramUnlocked(fpsm, fbp, fbw, x, y);
            fbrgba = rawFramebufferPixel;
            if (bitsPerPixel(fpsm) == 16)
            {
                fbrgba = Rgba5551ToRgba8888(fbrgba);
            }
            else if (fpsm == GS_PSM_CT24)
            {
                fbrgba |= 0x80000000u;
            }
        }]=] "GS deferred framebuffer read inside frame write")
drakengard_replace_pinned(fragment_observed
    [=[                r = clampU8(((pickRGB(asel, r, dr) - pickRGB(bsel, r, dr)) * cAlpha >> 7) + pickRGB(dsel, r, dr));
                g = clampU8(((pickRGB(asel, g, dg) - pickRGB(bsel, g, dg)) * cAlpha >> 7) + pickRGB(dsel, g, dg));
                b = clampU8(((pickRGB(asel, b, db) - pickRGB(bsel, b, db)) * cAlpha >> 7) + pickRGB(dsel, b, db));]=]
    [=[                const auto packChannel = [clampColor = (state.colclamp & 1u) != 0](int value) {
                    return drakengard::packGsBlendChannel(value, clampColor);
                };
                if ((alphaReg & 0xffu) == 0x44u)
                {
                    // (Cs - Cd) * As / 128 + Cd, retaining the signed shift.
                    r = packChannel(((int(r) - dr) * a >> 7) + dr);
                    g = packChannel(((int(g) - dg) * a >> 7) + dg);
                    b = packChannel(((int(b) - db) * a >> 7) + db);
                }
                else
                {
                    r = packChannel(((pickRGB(asel, r, dr) - pickRGB(bsel, r, dr)) * cAlpha >> 7) + pickRGB(dsel, r, dr));
                    g = packChannel(((pickRGB(asel, g, dg) - pickRGB(bsel, g, dg)) * cAlpha >> 7) + pickRGB(dsel, g, dg));
                    b = packChannel(((pickRGB(asel, b, db) - pickRGB(bsel, b, db)) * cAlpha >> 7) + pickRGB(dsel, b, db));
                }]=] "GS source alpha blend fast path")
string(REPLACE "${fragment_body}" "${fragment_observed}" graphics_clut_measured "${graphics_clut_measured}")
drakengard_replace_pinned(graphics_clut_measured
    "    const auto metricStart = drakengard::beginGsDrawMetric();"
    [=[    const auto snapshotTexture = [&](bool compact = false) {
        const auto& state = batch.state;
        const auto& tex = state.context.tex0;
        const auto lookup = [&](uint8_t index) {
            return LookupCLUT(state, index, tex.cpsm, tex.csm, tex.csa, tex.psm);
        };
        std::optional<drakengard::GsFastClut> palette;
        const auto texels = std::size_t(state.textureWidth) * state.textureHeight;
        if ((tex.psm == GS_PSM_T8 && texels >= 512) || (tex.psm == GS_PSM_T4 && texels >= 32))
            palette = drakengard::buildGsFastClut(state, m_clut, lookup);
        const auto encoding = drakengard::gsLiveTextureEncoding(state, compact);
        return drakengard::snapshotGsTexture(batch, m_texturePageCache, m_vram,
            [&](unsigned x, unsigned y, const auto& readCached, bool compareVram) -> std::pair<uint32_t, bool> {
                if (tex.psm == GS_PSM_CT32) {
                    const auto address = drakengard::fastAddressByteC32(tex.tbp0, tex.tbw, x, y);
                    const auto* bytes = readCached(address);
                    uint32_t value;
                    std::memcpy(&value, bytes, sizeof(value));
                    return {value, compareVram &&
                                   (bytes == m_vram + address || std::memcmp(bytes, m_vram + address, sizeof(value)) == 0)};
                }
                uint8_t index;
                if (tex.psm == GS_PSM_T4) {
                    uint32_t address, shift;
                    drakengard::fastAddressByteP4(tex.tbp0, tex.tbw, x, y, address, shift);
                    index = static_cast<uint8_t>((*readCached(address) >> shift) & 15u);
                } else {
                    index = *readCached(drakengard::fastAddressByteP8(tex.tbp0, tex.tbw, x, y));
                }
                if (encoding != drakengard::GsSnapshotEncoding::Rgba) return {index, false};
                return {palette ? palette->entries[index] : lookup(index), false};
            }, encoding, [&](uint8_t index) { return palette ? palette->entries[index] : lookup(index); });
    };
    drakengard::gsFrameReplayCapture.draw(this, batch, [&] {
        const bool compact = drakengard::gsFrameReplayCapture.ownsVBlank(this);
        return drakengard::gsSnapshotCache.get(this, batch, [&] { return snapshotTexture(compact); }, compact);
    }, {m_vram, m_vramSize});
    if (const auto* sink = drakengard::GsTextureSnapshotScope::active)
    {
        sink->submit(snapshotTexture());
    }
    const auto metricStart = drakengard::beginGsDrawMetric();]=] "GS texture snapshot before draw")
drakengard_replace_pinned(graphics_clut_measured
    "                const TextureCombineResult color = combineTexture(tex, shadeR, shadeG, shadeB, shadeA, tr, tg, tb, ta);"
    "                const TextureCombineResult color = combineTexture(tex, shadeR, shadeG, shadeB, shadeA, tr, tg, tb, ta);\n                if(drakengard::gsFragmentProbe) drakengard::gsFragmentProbe->texture(ta,color.a);" "GS triangle texture alpha observation")
drakengard_replace_pinned(graphics_clut_measured
    "    SnapshotVram(snapshot);\n    if (snapshot.empty())"
    [=[    std::optional<drakengard::GsReplayFrame> replay;
    auto& capture = drakengard::gsFrameReplayCapture;
    const auto displayConfigured = [&] {
        const auto pmode = decodePmode(request.pmode);
        return (pmode.enableCrt1 && hasDisplaySetup(request.display1, decodeDisplayFrame(request.dispfb1))) ||
               (pmode.enableCrt2 && hasDisplaySetup(request.display2, decodeDisplayFrame(request.dispfb2)));
    };
    if (drakengard::gsProducerVBlankTick) {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_vram && m_vramSize)
            capture.closeVBlank(this, request, {m_vram, m_vramSize}, displayConfigured());
        return {};
    }
    auto* completed = drakengard::gsDisplayVBlankInterval;
    if (completed) {
        replay.emplace(std::move(completed->frame));
    }
    else if (capture.active() && !capture.vblankActive())
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        snapshot.clear();
        if (m_vram && m_vramSize)
        {
            snapshot.assign(m_vram, m_vram + m_vramSize);
            replay = capture.boundary(this, request.vsyncTick, snapshot, displayConfigured());
        }
    }
    else
        SnapshotVram(snapshot);
    if (completed ? !completed->finalVram : snapshot.empty())]=] "GS frame replay VRAM boundary")
drakengard_replace_pinned(graphics_clut_measured
    "    snapshotBackend.Initialize(snapshot.data(), static_cast<uint32_t>(snapshot.size()));"
    [=[    thread_local std::shared_ptr<const drakengard::GsVBlankVram> boundImage;
    if (completed) {
        completed->finalVram->bindForScanout(snapshotBackend);
        boundImage = completed->finalVram;
    } else {
        snapshotBackend.Initialize(snapshot.data(), static_cast<uint32_t>(snapshot.size()));
        boundImage.reset();
    }]=]
    "GS CPU scanout reads completed VBlank storage")
drakengard_replace_pinned(graphics_clut_measured
    "    return snapshotBackend.PresentFromLocalMemory(request);"
    [=[    if (!replay) return snapshotBackend.PresentFromLocalMemory(request);
    const struct ScanoutScope {
        ~ScanoutScope() { drakengard::gsReplayScanout = nullptr; }
    } scanoutScope;
    drakengard::gsReplayScanout = &replay->scanout;
    auto result = snapshotBackend.PresentFromLocalMemory(request);
    if (result && replay->pairCpuPixels) {
        replay->cpuPixels = result.pixels;
        replay->cpuWidth = result.width;
        replay->cpuHeight = result.height;
        replay->cpuStride = kHostFrameWidth;
    }
    if (completed)
        capture.publishVBlankScanout(completed->session, std::move(*replay));
    else
        capture.publish(std::move(*replay));
    return result;]=] "GS frame replay scanout boundary")
drakengard_replace_pinned(graphics_clut_measured
    "            result.sourceFbp = selected1.fbp;\n            return result;"
    "            result.sourceFbp = selected1.fbp;\n            if (auto* scanout = drakengard::gsReplayScanout)\n                scanout->kind = drakengard::GsReplayScanout::Kind::Composite;\n            return result;"
    "GS composite scanout selection")
drakengard_replace_pinned(graphics_clut_measured
    "    result.sourceFbp = selected.fbp;\n    return result;"
    [=[    result.sourceFbp = selected.fbp;
    if (auto* scanout = drakengard::gsReplayScanout)
    {
        using Kind = drakengard::GsReplayScanout::Kind;
        const bool alternate = selected.fbp != displayFrame.fbp || selected.fbw != displayFrame.fbw ||
                               selected.psm != displayFrame.psm;
        const auto kind = result.usedPreferred ? Kind::PreferredTexture : alternate ? Kind::AlternateFrame : Kind::Direct;
        *scanout = {kind, selected, kind == Kind::Direct ? origin.x : 0u, kind == Kind::Direct ? origin.y : 0u,
                    result.width, gsScanoutReadHeight(result.height, request.smode2), result.height, request.smode2};
    }
    return result;]=] "GS single-source scanout selection")
foreach(replay_write IN ITEMS
    "    m_vram = vram;"
    "    ResetUnlocked();\n}\n\nvoid GSCpuBackend::ResetUnlocked()"
    "    WriteVramUnlocked(psm, base, bw, x, y, value);"
    "    const uint32_t x0 = context.scissor.x0;")
    drakengard_replace_pinned(graphics_clut_measured "${replay_write}"
        "    drakengard::gsFrameReplayCapture.vramWrite(this);\n${replay_write}" "GS frame replay external VRAM write")
endforeach()
drakengard_replace_pinned(graphics_clut_measured
    "    const uint32_t rrw = m_transfer.trxreg.rrw;\n    const uint32_t dsax = m_transfer.trxpos.dsax;\n    uint32_t offset = 0u;"
    "    drakengard::gsFrameReplayCapture.imageUpload(this, m_transfer, m_transferState.copiedPixels, {data, sizeBytes});\n    const uint32_t rrw = m_transfer.trxreg.rrw;\n    const uint32_t dsax = m_transfer.trxpos.dsax;\n    uint32_t offset = 0u;" "GS replay host image upload")
drakengard_replace_pinned(graphics_clut_measured
    "    if (command.direction == 2u)\n        PerformLocalToLocalTransfer();"
    "    if (command.direction == 2u)\n    {\n        drakengard::gsFrameReplayCapture.vramWrite(this);\n        PerformLocalToLocalTransfer();\n    }"
    "GS frame replay local transfer")
drakengard_replace_pinned(graphics_clut_measured
    "    m_texturePageCache.Invalidate();\n    m_transfer = {};"
    "    m_texturePageCache.Invalidate();\n    m_clutDirtyPages.reset();\n    m_clutCacheValid = false;\n    drakengard::gsSnapshotCache.onReset(this);\n    m_transfer = {};"
    "GS snapshot cache reset hook")
drakengard_replace_pinned(graphics_clut_measured
    "void GSCpuBackend::ResetUnlocked()\n{"
    [=[void GSCpuBackend::markClutPagesRect(uint32_t psm,uint32_t base,uint32_t bw,
                                            uint32_t x,uint32_t y,uint32_t width,uint32_t height)
{
    if (!drakengard::useGpuRaster() || !m_vram || !width || !height || x > 2047u || y > 2047u)
        return;
    const uint32_t x1 = static_cast<uint32_t>(std::min<uint64_t>(2047u, uint64_t(x) + width - 1u));
    const uint32_t y1 = static_cast<uint32_t>(std::min<uint64_t>(2047u, uint64_t(y) + height - 1u));
    drakengard::gpu_detail::Footprint pages;
    pages.rectangle(base, std::max(bw, 1u), psm, x, y, x1, y1);
    m_clutDirtyPages |= pages.bits;
}

void GSCpuBackend::ResetUnlocked()
{
    drakengard::gpuBridge.invalidateProgressiveSnapshots(this);]=] "GS CLUT page dirty tracking")
drakengard_replace_pinned(graphics_clut_measured
    "    LoadClutUnlocked(tex0, texclut);"
    "    LoadClutUnlocked(tex0, texclut);\n    drakengard::gsSnapshotCache.onClutLoad(this, m_clut);"
    "GS snapshot cache CLUT hook")
drakengard_replace_pinned(graphics_clut_measured
    "void GSCpuBackend::TextureFlush()\n{\n    std::lock_guard<std::mutex> lock(m_mutex);\n    m_texturePageCache.Invalidate();\n}"
    "void GSCpuBackend::TextureFlush()\n{\n    std::lock_guard<std::mutex> lock(m_mutex);\n    m_texturePageCache.Invalidate();\n    drakengard::gsSnapshotCache.onTextureFlush(this);\n}"
    "GS snapshot cache flush hook")
drakengard_replace_pinned(graphics_clut_measured
    "    DrawPrimitive(batch);\n    fragments.complete();"
    [=[    auto& capture = drakengard::gsFrameReplayCapture;
    using CaptureClock = drakengard::GsFrameReplayCapture::Clock;
    const auto drawStart = capture.active() ? CaptureClock::now() : CaptureClock::time_point{};
    DrawPrimitive(batch);
    if (drawStart != CaptureClock::time_point{})
        capture.recordCpuDraw(this, drawStart, CaptureClock::now());
    drakengard::gsSnapshotCache.onDrawComplete(this, batch);
    fragments.complete();]=]
    "GS snapshot cache draw completion hook")
drakengard_replace_pinned(graphics_clut_measured
    "uint32_t GSCpuBackend::ReadVramUnlocked(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const\n{\n    if (!m_vram)\n        return 0u;\n    return m_readVramFuncs[psm & 0x3Fu](m_vram, base, bw, x, y);\n}"
    "uint32_t GSCpuBackend::ReadVramUnlocked(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const\n{\n    if (!m_vram)\n        return 0u;\n    if (const auto fast = drakengard::fastReadFrameOrDepth(m_vram, psm, base, bw, x, y)) return *fast;\n    return m_readVramFuncs[psm & 0x3Fu](m_vram, base, bw, x, y);\n}"
    "GS fast frame and depth read")
drakengard_replace_pinned(graphics_clut_measured
    "void GSCpuBackend::WriteVramUnlocked(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)\n{\n    if (!m_vram)\n        return;\n    m_writeVramFuncs[psm & 0x3Fu](m_vram, base, bw, x, y, value);\n}"
    "void GSCpuBackend::WriteVramUnlocked(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)\n{\n    if (!m_vram)\n        return;\n    if (drakengard::fastWriteFrameOrDepth(m_vram, psm, base, bw, x, y, value)) return;\n    m_writeVramFuncs[psm & 0x3Fu](m_vram, base, bw, x, y, value);\n}"
    "GS fast frame and depth write")
drakengard_replace_pinned(graphics_clut_measured
    "    return GSMem::ReadTexture(m_texturePageCache, m_vram, psm, base, bw, x, y);"
    "    if (const auto fast = drakengard::fastReadTexture(m_texturePageCache, m_vram, psm, base, bw, x, y)) return *fast;\n    return GSMem::ReadTexture(m_texturePageCache, m_vram, psm, base, bw, x, y);"
    "GS fast texture read")
drakengard_replace_pinned(graphics_clut_measured
    "    minX = clampInt(minX, ctx.scissor.x0, ctx.scissor.x1);"
    "    if (maxX + 1 < static_cast<int>(ctx.scissor.x0) || minX - 1 > static_cast<int>(ctx.scissor.x1) ||\n        maxY + 1 < static_cast<int>(ctx.scissor.y0) || minY - 1 > static_cast<int>(ctx.scissor.y1))\n        return;\n\n    minX = clampInt(minX, ctx.scissor.x0, ctx.scissor.x1);"
    "GS triangle early scissor cull")
drakengard_replace_pinned(graphics_clut_measured
    "    for (int y = minY; y <= maxY; ++y)\n    {\n        float py = static_cast<float>(y) + 0.5f;"
    "    const auto fastClut = drakengard::buildGsFastClut(state, m_clut, [&](uint8_t idx) {\n        return LookupCLUT(state, idx, ctx.tex0.cpsm, ctx.tex0.csm, ctx.tex0.csa, ctx.tex0.psm);\n    });\n    for (int y = minY; y <= maxY; ++y)\n    {\n        float py = static_cast<float>(y) + 0.5f;"
    "GS triangle predecoded CLUT")
drakengard_replace_pinned(graphics_clut_measured
    "                uint32_t texel = SampleTexture(state, is, it, iq, iu, iv);"
    "                uint32_t texel = fastClut.valid ? drakengard::sampleIndexedFast(rowCache, m_vram, state, fastClut, is, it, iq, iu, iv) : SampleTexture(state, is, it, iq, iu, iv);\n                lastSampledY = y;"
    "GS triangle fast indexed sample")
drakengard_replace_pinned(graphics_clut_measured
    "            double z = v0.z * w0 + v1.z * w1 + v2.z * w2;\n\n"
    ""
    "GS triangle depth interpolation moved to general output")
drakengard_replace_pinned(graphics_clut_measured
    "    constexpr float kEdgeEpsilon = 1.0e-4f;"
    [=[    constexpr float kEdgeEpsilon = 1.0e-4f;
    const bool clampColor = (state.colclamp & 1u) != 0;
    // NEVER with FB_ONLY updates RGBA for every alpha. ALWAYS passes Z without reading it.
    const bool untexturedFbOnly = !state.prim.tme && ctx.test == 0x31001u;
    const bool simpleBlend = ctx.frame.psm == GS_PSM_CT32 && ctx.frame.fbmsk == 0 &&
                             ((ctx.zbuf.zmask && ctx.test == (3u << 16)) || untexturedFbOnly) &&
                             (ctx.fba & 1u) == 0 && state.prim.abe &&
                             (ctx.alpha & 0xffu) == 0x44u && !state.pabe && !state.prim.fge &&
                             !drakengard::gsFragmentProbe && ctx.scissor.x0 <= ctx.scissor.x1 &&
                             ctx.scissor.y0 <= ctx.scissor.y1;
    const auto blendBase = GSInternal::framePageBaseToBlock(ctx.frame.fbp);
    const auto blendWidth = std::max<uint32_t>(ctx.frame.fbw, 1u);]=]
    "GS triangle framebuffer blend eligibility")
drakengard_replace_pinned(graphics_clut_measured
    [=[            const uint8_t fog = clampU8(static_cast<int>(v0.fog * w0 + v1.fog * w1 + v2.fog * w2));
            WritePixel(state, x, y, static_cast<u32>(z + 0.5), r, g, b, a, fog);]=]
    [=[            if (simpleBlend) {
                const auto address = drakengard::fastAddressByteC32(blendBase, blendWidth, x, y);
                drakengard::blendGsCt32SourceAlpha(m_vram + address, r, g, b, a, clampColor);
            } else {
                const double z = v0.z * w0 + v1.z * w1 + v2.z * w2;
                const uint8_t fog = clampU8(static_cast<int>(v0.fog * w0 + v1.fog * w1 + v2.fog * w2));
                WritePixel(state, x, y, static_cast<u32>(z + 0.5), r, g, b, a, fog);
            }]=]
    "GS triangle CT32 source alpha output")
drakengard_replace_pinned(graphics_clut_measured
    "    const auto blendBase = GSInternal::framePageBaseToBlock(ctx.frame.fbp);"
    [=[    std::optional<drakengard::GsCt32FogDepth> fogDepth;
    if (!drakengard::gsFragmentProbe && maxX - minX >= 15 && maxY - minY >= 7 &&
        drakengard::GsCt32FogDepth::supports(state)) {
        fogDepth.emplace(state, [&](uint8_t alpha) { return classifyAlphaTest(ctx.test, alpha, ctx.frame.psm); });
    }
    const auto blendBase = GSInternal::framePageBaseToBlock(ctx.frame.fbp);]=]
    "GS CT32 fog and depth eligibility")
drakengard_replace_pinned(graphics_clut_measured
    "                WritePixel(state, x, y, static_cast<u32>(z + 0.5), r, g, b, a, fog);"
    [=[                if (fogDepth)
                    fogDepth->write(m_vram, x, y, static_cast<u32>(z + 0.5), r, g, b, a, fog);
                else
                    WritePixel(state, x, y, static_cast<u32>(z + 0.5), r, g, b, a, fog);]=]
    "GS CT32 fog and depth output")
set(graphics_clut_measured "#include \"gs_ct32_fog_depth.h\"\n${graphics_clut_measured}")
drakengard_replace_pinned(graphics_clut_measured
    "    for (int y = minY; y <= maxY; ++y)\n    {\n        float py = static_cast<float>(y) + 0.5f;"
    [=[#if defined(DRAKENGARD_GS_BILINEAR_SSE2)
    std::optional<drakengard::GsGouraudUvTriangle> gouraudUv;
    if (simpleBlend && fastClut.valid && maxX - minX >= 15 && maxY - minY >= 7 &&
        drakengard::GsGouraudUvTriangle::supports(batch)) {
        gouraudUv.emplace(batch, fx0, fy0, fx1, fy1, fx2, fy2, winding, invAbsDenom);
        static std::atomic_flag reported{};
        if (!reported.test(std::memory_order_relaxed) && drakengard::gsFrameReplayCapture.active() &&
            !reported.test_and_set(std::memory_order_relaxed))
            std::cerr << "[gs-cpu] SSE2 Gouraud UV triangle rows active during frame capture\n";
    }
#endif
    const auto drawRows = [&](int firstY, int endY, auto& rowCache)
    {
#if defined(DRAKENGARD_GS_BILINEAR_SSE2)
    if (gouraudUv) {
        drakengard::GsGouraudUvP8Sampler sampler(rowCache, m_vram, state, fastClut);
        return gouraudUv->drawRows(minX, maxX, firstY, endY, kEdgeEpsilon,
            [&](int x, int y, uint16_t u, uint16_t v, uint8_t shade) {
                const uint32_t texel = sampler.sample(u, v);
                const uint32_t color = drakengard::GsGouraudUvTriangle::modulate(texel, shade);
                const auto address = drakengard::fastAddressByteC32(blendBase, blendWidth, x, y);
                drakengard::blendGsCt32SourceAlpha(m_vram + address, uint8_t(color), uint8_t(color >> 8),
                                                    uint8_t(color >> 16), uint8_t(color >> 24), clampColor);
            });
    }
#endif
    int lastSampledY = -1;
    for (int y = firstY; y < endY; ++y)
    {
        float py = static_cast<float>(y) + 0.5f;]=]
    "GS triangle row range")
drakengard_replace_pinned(graphics_clut_measured
    "        }\n    }\n}\n\nvoid GSCpuBackend::DrawLine("
    [=[        }
    }
    return lastSampledY;
    };

    static const bool serialRequested = std::getenv("DRAKENGARD_SERIAL_CPU_GS") != nullptr;
    const auto rowCount = maxY - minY + 1;
    const auto columnCount = maxX - minX + 1;
    const auto& tex = ctx.tex0;
    const auto endPage = uint64_t(ctx.frame.fbp) + uint64_t(maxY / 32) * blendWidth + uint32_t(maxX) / 64;
    if (!serialRequested && fastClut.valid && ctx.frame.psm == GS_PSM_CT32 && !drakengard::gsFragmentProbe &&
        (ctx.clamp & 0xau) == 0 && std::has_single_bit(state.textureWidth) &&
        std::has_single_bit(state.textureHeight) && minX >= 0 && minY >= 0 &&
        ctx.scissor.x0 <= ctx.scissor.x1 && ctx.scissor.y0 <= ctx.scissor.y1 &&
        rowCount >= 24 && columnCount >= 1 && rowCount * columnCount >= 8192 &&
        uint32_t(maxX) < blendWidth * 64 && endPage < drakengard::kGsFastPageCount) {
        bool independentDepth = false;
        if (!ctx.zbuf.zmask && (ctx.zbuf.psm == GS_PSM_Z16 || ctx.zbuf.psm == GS_PSM_Z16S)) {
            const auto colorFirst = uint64_t(ctx.frame.fbp) + uint64_t(minY / 32) * blendWidth + uint32_t(minX) / 64;
            const auto depthFirst = uint64_t(ctx.zbuf.zbp) + uint64_t(minY / 64) * blendWidth + uint32_t(minX) / 64;
            const auto depthLast = uint64_t(ctx.zbuf.zbp) + uint64_t(maxY / 64) * blendWidth + uint32_t(maxX) / 64;
            independentDepth = depthLast < drakengard::kGsFastPageCount &&
                               (depthLast < colorFirst || endPage < depthFirst);
        }
        const auto coordinatesSafe = [&] {
            if (state.prim.fst) return true;
            const float qMin = std::min({v0.q, v1.q, v2.q});
            const float qMax = std::max({v0.q, v1.q, v2.q});
            const auto bounded = [qMin](const GSVertex& vertex) {
                return std::isfinite(vertex.q) && std::abs(vertex.s) < 4096.0f * qMin &&
                       std::abs(vertex.t) < 4096.0f * qMin;
            };
            // Leave near-zero and large ratio STQ inputs to the serial path.
            return qMin > 1.0e-6f && qMax <= 64.0f && qMax < qMin * 128.0f &&
                   bounded(v0) && bounded(v1) && bounded(v2);
        };
        const auto reads = drakengard::computeGsTexturePages(tex.psm, tex.tbp0, tex.tbw,
                                                           state.textureWidth, state.textureHeight);
        const auto writes = drakengard::computeGsDrawWrittenPages(batch);
        auto* workers = (simpleBlend || independentDepth) && coordinatesSafe() && !reads.intersects(writes) &&
                           drakengard::gsSnapshotCache.allTexturePagesFlushed(this, reads)
                            ? m_cpuRows.available() : nullptr;
        if (workers) {
            // Each row writes distinct color/depth words and all source pages stay
            // immutable. Only the last sampled page needs to be retained by the GS cache.
            const auto laneCount = workers->lanes();
            std::array<drakengard::GsFlushedTextureReader, drakengard::GsCpuRows::MaxLanes> laneReaders;
            std::array<int, drakengard::GsCpuRows::MaxLanes> lastRows;
#if defined(DRAKENGARD_GS_BILINEAR_SSE2)
            const auto fpEnvironment = _mm_getcsr();
#endif
            workers->run([&](unsigned lane) noexcept {
#if defined(DRAKENGARD_GS_BILINEAR_SSE2)
                const auto oldEnvironment = _mm_getcsr();
                _mm_setcsr(fpEnvironment);
#endif
                constexpr int blockHeight = 8; // One CT32 swizzle block, without shared writes.
                int last = -1;
                for (int band = minY / blockHeight + int(lane); band <= maxY / blockHeight;
                     band += int(laneCount)) {
                    const auto first = std::max(minY, band * blockHeight);
                    const auto end = std::min(maxY + 1, (band + 1) * blockHeight);
                    last = std::max(last, drawRows(first, end, laneReaders[lane]));
                }
                lastRows[lane] = last;
#if defined(DRAKENGARD_GS_BILINEAR_SSE2)
                _mm_setcsr(oldEnvironment);
#endif
            });
            const auto last = std::max_element(lastRows.begin(), lastRows.begin() + laneCount);
            if (*last >= 0) m_texturePageCache.Resolve(m_vram, laneReaders[std::size_t(last - lastRows.begin())].lastAddress);
            thread_local bool reportedColor = false;
            thread_local bool reportedDepth = false;
            auto& reported = independentDepth ? reportedDepth : reportedColor;
            if (!reported) {
                reported = true;
                std::cerr << "[gs-cpu] parallel CT32 triangle rows active, lanes=" << laneCount
                          << " depth=" << independentDepth << '\n';
            }
            return;
        }
    }
    drawRows(minY, maxY + 1, m_texturePageCache);
}

void GSCpuBackend::DrawLine(]=]
    "GS triangle synchronous row workers")
drakengard_replace_pinned(graphics_clut_measured
    "        for (int y = drawY0; y <= drawY1; ++y)\n        {\n            float ty = (static_cast<float>(y - unclippedY0) + 0.5f) / spriteH;"
    "        const auto fastClut = drakengard::buildGsFastClut(state, m_clut, [&](uint8_t idx) {\n            return LookupCLUT(state, idx, tex.cpsm, tex.csm, tex.csa, tex.psm);\n        });\n        for (int y = drawY0; y <= drawY1; ++y)\n        {\n            float ty = (static_cast<float>(y - unclippedY0) + 0.5f) / spriteH;"
    "GS sprite predecoded CLUT")
drakengard_replace_pinned(graphics_clut_measured
    "                    texel = SampleTexture(state, 0.0f, 0.0f, 1.0f, sampleU, sampleV);"
    "                    texel = fastClut.valid ? drakengard::sampleIndexedFast(m_texturePageCache, m_vram, state, fastClut, 0.0f, 0.0f, 1.0f, sampleU, sampleV) : SampleTexture(state, 0.0f, 0.0f, 1.0f, sampleU, sampleV);"
    "GS sprite fast indexed sample fst")
drakengard_replace_pinned(graphics_clut_measured
    "                    texel = SampleTexture(state, texUf / static_cast<float>(texW), texVf / static_cast<float>(texH), 1.0f, 0u, 0u);"
    "                    texel = fastClut.valid ? drakengard::sampleIndexedFast(m_texturePageCache, m_vram, state, fastClut, texUf / static_cast<float>(texW), texVf / static_cast<float>(texH), 1.0f, 0u, 0u) : SampleTexture(state, texUf / static_cast<float>(texW), texVf / static_cast<float>(texH), 1.0f, 0u, 0u);"
    "GS sprite fast indexed sample stq")
drakengard_replace_pinned(graphics_clut_measured
    "        float u0f, v0f, u1f, v1f;"
    [=[        if (!drakengard::gsFragmentProbe && drakengard::drawGsCt32DecalSprite(batch,
                {unclippedX0, spanX, drawX0, drawX1}, {unclippedY0, spanY, drawY0, drawY1},
                m_vram, m_texturePageCache)) return;

        float u0f, v0f, u1f, v1f;]=]
    "GS CT32 sprite with exact horizontal texel centers")
set(graphics_clut_measured "#include \"gs_ct32_decal_sprite.h\"\n${graphics_clut_measured}")
set(graphics_clut_measured "#include \"gs_ct32_z16s_clear.h\"\n${graphics_clut_measured}")
drakengard_replace_pinned(graphics_clut_measured
    [=[    else
    {
        for (int y = drawY0; y <= drawY1; ++y)
            for (int x = drawX0; x <= drawX1; ++x)
                WritePixel(state, x, y, z1, r, g, b, a, v1.fog);]=]
    [=[    else
    {
        if (!drakengard::gsFragmentProbe && drakengard::drawGsCt32Z16sClear(batch, drawX0, drawY0,
                drawX1, drawY1, pack32(r, g, b, a), z1, m_vram)) return;
        for (int y = drawY0; y <= drawY1; ++y)
            for (int x = drawX0; x <= drawX1; ++x)
                WritePixel(state, x, y, z1, r, g, b, a, v1.fog);]=]
    "GS untextured CT32 and Z16S full-stride sprite clear")
include("${CMAKE_CURRENT_LIST_DIR}/gs_p8_sprite.cmake")
drakengard_prepare_p8_sprites(graphics_clut_measured)
drakengard_fifo_backend(graphics_clut_measured)
include("${CMAKE_CURRENT_LIST_DIR}/gpu_raster.cmake")
drakengard_gpu_raster(graphics_clut_measured)
drakengard_replace_pinned(graphics_clut_measured
    "    thread_local std::vector<uint8_t> snapshot;"
    [=[    if (request.hasProgressiveSource && request.progressiveSource.frame <= request.vsyncTick &&
        drakengard::useGpuRaster() && drakengard::progressiveTargetTexture &&
        !drakengard::gsFrameReplayCapture.active()) {
        const auto& source = request.progressiveSource;
        PresentationFrame result{};
        result.width = source.width;
        result.height = source.height;
        result.displayFbp = source.destFbp;
        result.sourceFbp = source.sourceFbp;
        result.progressive = true;
        result.sourceFrame = source.frame;
        std::vector<uint8_t>* optionalPixels = nullptr;
        static const bool frameOutput = [] {
            const char* value = std::getenv("DRAKENGARD_FRAME_OUTPUT");
            return value && *value;
        }();
        static const bool frameRateTrace = std::getenv("DRAKENGARD_FRAME_RATE_TRACE") != nullptr;
        if (frameOutput || drakengard::gsMetricPath() || frameRateTrace ||
            drakengard::gsFieldCaptureEnabled())
            optionalPixels = &result.pixels;
        const bool presented = drakengard::gpuBridge.presentProgressiveSnapshot(this, source.frame,
                source.sourceFbp, source.sourceFbw, source.width, source.height,
                drakengard::progressiveTargetTexture, optionalPixels);
        if (presented)
            return result;
    }
    thread_local std::vector<uint8_t> snapshot;]=]
    "GS direct GPU progressive presentation gate")
include("${CMAKE_CURRENT_LIST_DIR}/gs_latch_profile.cmake")
drakengard_profile_scanout(graphics_clut_measured)
file(CONFIGURE OUTPUT "${graphics_file}"
    CONTENT "#include \"caim_vif_trace.h\"\n#include \"gs_production_metrics.h\"\n#include \"gs_field_diagnostic.h\"\n#include \"gs_bilinear.h\"\n#include \"gs_scanout.h\"\n#include \"gs_vblank_capture.h\"\n#include \"gs_cpu_fastpath.h\"\n#include \"gs_scanout_fast.h\"\n#include \"gs_cpu_rows.h\"\n#include \"gs_gouraud_uv.h\"\n#include \"capture/gs_color_diagnostic.h\"\n${graphics_clut_measured}" @ONLY)
set_source_files_properties("${graphics_file}" TARGET_DIRECTORY ps2_runtime PROPERTIES
    INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/ps2xRuntime/src/lib/gs")
get_target_property(runtime_sources ps2_runtime SOURCES)
list(FILTER runtime_sources EXCLUDE REGEX "/gs_cpu_backend[.]cpp$")
set_property(TARGET ps2_runtime PROPERTY SOURCES "${runtime_sources}")
target_sources(ps2_runtime PRIVATE "${graphics_file}")

# Observe the original XYZ packets immediately before vertexKick; preserve all decoding.
include("${CMAKE_CURRENT_LIST_DIR}/pinned_patch.cmake")

function(drakengard_drain_gs_frontend_method source_var method)
    set(anchor "GS::${method}(")
    string(FIND "${${source_var}}" "${anchor}" method_begin)
    if(method_begin LESS 0)
        message(FATAL_ERROR "Pinned GS frontend method missing: ${method}")
    endif()
    string(SUBSTRING "${${source_var}}" ${method_begin} -1 method_tail)
    string(FIND "${method_tail}" "{" body_offset)
    if(body_offset LESS 0)
        message(FATAL_ERROR "Pinned GS frontend body missing: ${method}")
    endif()
    math(EXPR body_begin "${method_begin} + ${body_offset} + 1")
    string(SUBSTRING "${${source_var}}" 0 ${body_begin} method_prefix)
    string(SUBSTRING "${${source_var}}" ${body_begin} -1 method_suffix)
    set("${source_var}" "${method_prefix}\n    drakengard::GsGifWorkerSyncScope gifSync(this);\n${method_suffix}" PARENT_SCOPE)
endfunction()

file(READ "${CMAKE_SOURCE_DIR}/ps2xRuntime/include/runtime/gs/gs_frontend.h" gs_frontend_decl)
drakengard_replace_pinned(gs_frontend_decl "#include <vector>"
    "#include <vector>\n#include \"${REPO_ROOT}/native/runner/gs_gif_worker.h\"" "GS GIF worker declaration include")
drakengard_replace_pinned(gs_frontend_decl
    "#include \"runtime/gs/gs_backend.h\""
    [=[#include "runtime/gs/gs_backend.h"

namespace drakengard { class GsProgressiveSourceTracker; }]=]
    "GS progressive tracker forward declaration")
drakengard_replace_pinned(gs_frontend_decl
    "    std::unique_ptr<GSRasterBackend> m_backend;"
    [=[    std::unique_ptr<drakengard::GsProgressiveSourceTracker> m_progressiveSource;
    std::unique_ptr<GSRasterBackend> m_backend;]=]
    "GS progressive tracker member")
drakengard_replace_pinned(gs_frontend_decl "    ~GS() = default;" "    ~GS();" "GS GIF worker destructor declaration")
drakengard_replace_pinned(gs_frontend_decl
    "        return m_ctx[(index != 0) ? 1 : 0].frame;"
    "        drakengard::GsGifWorkerSyncScope gifSync(this);\n        return m_ctx[(index != 0) ? 1 : 0].frame;"
    "GS context frame drain")
drakengard_replace_pinned(gs_frontend_decl
    "    uint64_t nativeImageUploadCount() const { return m_nativeImageUploadCount; }"
    "    uint64_t nativeImageUploadCount() const { drakengard::GsGifWorkerSyncScope gifSync(this); return m_nativeImageUploadCount; }"
    "GS image upload count drain")
drakengard_replace_pinned(gs_frontend_decl
    "    uint64_t nativePackedGIFPacketCount() const { return m_nativePackedGIFPacketCount; }"
    "    uint64_t nativePackedGIFPacketCount() const { drakengard::GsGifWorkerSyncScope gifSync(this); return m_nativePackedGIFPacketCount; }"
    "GS packed GIF count drain")
set(gs_frontend_header "${gs_backend_include}/runtime/gs/gs_frontend.h")
file(CONFIGURE OUTPUT "${gs_frontend_header}" CONTENT "${gs_frontend_decl}" @ONLY)
file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/private_headers/runtime/gs/gs_frontend.h"
    CONTENT "#pragma once\n#include \"${gs_frontend_header}\"\n" @ONLY)
target_include_directories(ps2_runtime BEFORE PRIVATE "${gs_backend_include}")

file(READ "${CMAKE_SOURCE_DIR}/ps2xRuntime/src/lib/gs/gs_frontend.cpp" frontend_source)
include("${CMAKE_CURRENT_LIST_DIR}/gif_image2.cmake")
drakengard_enable_gif_image2_frontend(frontend_source)
drakengard_replace_pinned(frontend_source "${gs_pinned_decl}" "${gs_owned_decl}" "GS frontend CPU backend include")
drakengard_replace_pinned(frontend_source
    "void GS::init(uint8_t *vram, uint32_t vramSize, GSRegisters *privRegs)\n{"
    [=[GS::~GS()
{
    try { drakengard::drainGsGifWorker(this); } catch (...) {}
    try { drakengard::shutdownGsGifWorker(this); } catch (...) {}
}

void GS::init(uint8_t *vram, uint32_t vramSize, GSRegisters *privRegs)
{]=]
    "GS GIF worker teardown")
drakengard_replace_pinned(frontend_source
    "GS::GS()\n    : m_backend(std::make_unique<GSCpuBackend>())\n{\n    reset();\n}"
    [=[GS::GS()
    : m_progressiveSource(std::make_unique<drakengard::GsProgressiveSourceTracker>()),
      m_backend(std::make_unique<GSCpuBackend>())
{
    reset();
}]=]
    "GS progressive tracker ownership")
drakengard_replace_pinned(frontend_source
    "void GS::processGIFPacket(const uint8_t *data, uint32_t sizeBytes)\n{\n    std::lock_guard<std::recursive_mutex> lock(m_stateMutex);"
    "void GS::processGIFPacket(const uint8_t *data, uint32_t sizeBytes)\n{\n    const drakengard::GsFeTimeScope feProfile(drakengard::GsFeCat::ProcessGif);\n    const drakengard::GsCpuPhaseScope cpuProcessGif(drakengard::GsCpuPhase::ProcessGifTotal);\n    std::unique_lock<std::recursive_mutex> lock(m_stateMutex, std::defer_lock);\n    { const drakengard::GsFeTimeScope feLock(drakengard::GsFeCat::ProcessLock); const drakengard::GsCpuPhaseScope cpuLock(drakengard::GsCpuPhase::ProcessLock); lock.lock(); }"
    "GS frontend processGIFPacket timer and lock")
drakengard_replace_pinned(frontend_source
    "    const drakengard::GsCpuPhaseScope cpuProcessGif(drakengard::GsCpuPhase::ProcessGifTotal);\n    std::unique_lock<std::recursive_mutex> lock(m_stateMutex, std::defer_lock);"
    [=[    const drakengard::GsCpuPhaseScope cpuProcessGif(drakengard::GsCpuPhase::ProcessGifTotal);
    std::optional<drakengard::GsGifWorkerSyncScope> gifSync;
    if (!drakengard::isGsGifWorkerThread(this)) {
        if (drakengard::caimVifTrace.capturesCurrentGifDraw() || drakengard::gsFragmentProbe ||
            drakengard::gsCurrentDmaSource || drakengard::gsGifPacketContext.id ||
            drakengard::gsPath1CaptureNeedsCopiedIdentity()) {
            gifSync.emplace(this);
        } else {
            drakengard::enqueueGsGifPacket(this, data, sizeBytes,
                m_privRegs ? m_privRegs->vsyncTick.load(std::memory_order_acquire) : 0u);
            return;
        }
    }
    std::unique_lock<std::recursive_mutex> lock(m_stateMutex, std::defer_lock);]=]
    "GS GIF packet worker dispatch")
drakengard_replace_pinned(frontend_source
    "bool GS::processNativePackedGIFPacket(const uint8_t *data, uint32_t sizeBytes)\n{"
    "void drakengard::processGsGifPacketOnWorker(GS* gs, const uint8_t* data, uint32_t sizeBytes)\n{\n    gs->processGIFPacket(data, sizeBytes);\n}\n\nbool GS::processNativePackedGIFPacket(const uint8_t *data, uint32_t sizeBytes)\n{"
    "GS GIF worker callback")
drakengard_replace_pinned(frontend_source
    "    if (tryProcessNativeImageUploadPacket(data, sizeBytes))\n        return;"
    "    {\n        if (drakengard::gsGeometryCapture.active()) drakengard::gsGeometryCapture.packet(data,sizeBytes,false);\n        const drakengard::GsCpuPhaseScope cpuImage(drakengard::GsCpuPhase::ImageUpload);\n        if (tryProcessNativeImageUploadPacket(data, sizeBytes))\n            return;\n    }"
    "GS frontend image upload CPU phase scope")
drakengard_replace_pinned(frontend_source
    "    if (!validatePackedGifPacket(data, sizeBytes))\n        return false;\n\n    const bool processed = visitPackedGifPacket(data, sizeBytes, [&](const PackedGifPacketTag &tag)"
    "    if (!validatePackedGifPacket(data, sizeBytes))\n        return false;\n\n    if (drakengard::gsGeometryCapture.active()) drakengard::gsGeometryCapture.packet(data,sizeBytes,true);\n\n    const bool processed = visitPackedGifPacket(data, sizeBytes, [&](const PackedGifPacketTag &tag)"
    "GS packed geometry packet capture")
drakengard_replace_pinned(frontend_source
    "        else if (flg == GIF_FMT_REGLIST)\n        {"
    "        else if (flg == GIF_FMT_REGLIST)\n        {\n            const drakengard::GsCpuPhaseScope cpuReglist(drakengard::GsCpuPhase::Reglist);"
    "GS frontend reglist CPU phase scope")
drakengard_replace_pinned(frontend_source
    "        else if (flg == GIF_FMT_IMAGE || flg == GIF_FMT_IMAGE2)\n        {\n            uint32_t imageBytes = nloop * 16;\n            if (offset + imageBytes > sizeBytes)\n                imageBytes = sizeBytes - offset;\n            processImageData(data + offset, imageBytes);\n            offset += imageBytes;\n        }"
    "        else if (flg == GIF_FMT_IMAGE || flg == GIF_FMT_IMAGE2)\n        {\n            const drakengard::GsCpuPhaseScope cpuImageData(drakengard::GsCpuPhase::ImageData);\n            uint32_t imageBytes = nloop * 16;\n            if (offset + imageBytes > sizeBytes)\n                imageBytes = sizeBytes - offset;\n            processImageData(data + offset, imageBytes);\n            offset += imageBytes;\n        }"
    "GS frontend image data CPU phase scope")
drakengard_replace_pinned(frontend_source
    "void GS::writeRegisterPacked(uint8_t regDesc, uint64_t lo, uint64_t hi)\n{"
    "void GS::writeRegisterPacked(uint8_t regDesc, uint64_t lo, uint64_t hi)\n{\n    const drakengard::GsFeTimeScope feProfile(drakengard::GsFeCat::WritePacked);\n    drakengard::GsFeNotePacked(regDesc);\n    const drakengard::GsCpuPhaseScope cpuWrite(drakengard::GsCpuPhase::WritePacked);"
    "GS frontend writeRegisterPacked timer and descriptor count")
drakengard_replace_pinned(frontend_source
    "void GS::writeRegisterUnlocked(uint8_t regAddr, uint64_t value)\n{"
    "void GS::writeRegisterUnlocked(uint8_t regAddr, uint64_t value)\n{\n    const drakengard::GsFeTimeScope feProfile(drakengard::GsFeCat::WriteUnlocked);\n    const drakengard::GsCpuPhaseScope cpuUnlocked(drakengard::GsCpuPhase::WriteUnlocked);\n    drakengard::GsFeNoteUnlocked(regAddr);"
    "GS frontend writeRegisterUnlocked timer and register count")
# TEX0/TEX2 with cld 0/6/7 are no-ops in GSCpuBackend::LoadClut; skip the FIFO
# submit and GPU publish they would otherwise cost on every rewrite.
drakengard_replace_pinned(frontend_source
    "        m_backend->LoadClut(t, m_texclut);"
    "        if (t.cld != 0u && t.cld != 6u && t.cld != 7u) m_backend->LoadClut(t, m_texclut);"
    "GS frontend TEX0/TEX2 no-op CLUT load skip")
drakengard_replace_pinned(frontend_source
    "void GS::vertexKick(bool drawing)\n{"
    "void GS::vertexKick(bool drawing)\n{\n    const drakengard::GsFeTimeScope feProfile(drakengard::GsFeCat::VertexKick);\n    const drakengard::GsCpuPhaseScope cpuVertex(drakengard::GsCpuPhase::VertexKick);"
    "GS frontend vertexKick timer")
drakengard_replace_pinned(frontend_source
    "    ++m_vtxCount;\n    ++m_vtxIndex;"
    "    ++m_vtxCount;\n    if (drakengard::gsGeometryCapture.active()) drakengard::gsGeometryCapture.vertex(drawing,m_vtxCount,m_vtxQueue[(m_vtxCount-1)%kMaxVerts],m_prim,activeContext());\n    ++m_vtxIndex;"
    "GS vertex geometry capture")
drakengard_replace_pinned(frontend_source
    "GSPrimitiveBatch GS::buildDrawBatch(int vertexCount) const\n{"
    "GSPrimitiveBatch GS::buildDrawBatch(int vertexCount) const\n{\n    const drakengard::GsFeTimeScope feProfile(drakengard::GsFeCat::BuildBatch);\n    const drakengard::GsCpuPhaseScope cpuBuild(drakengard::GsCpuPhase::BuildBatch);"
    "GS frontend buildDrawBatch timer")
drakengard_replace_pinned(frontend_source
    "        GSPrimitiveBatch batch = buildDrawBatch(needed);\n        updatePreferredDisplaySourceForDraw(batch);\n        m_backend->Submit(batch);\n        recordDrawDebugEventUnlocked(needed);"
    [=[        GSPrimitiveBatch batch = buildDrawBatch(needed);
        updatePreferredDisplaySourceForDraw(batch);
        const uint64_t gsTick = drakengard::gsGifSubmissionTick ? *drakengard::gsGifSubmissionTick : (m_privRegs ? m_privRegs->vsyncTick.load(std::memory_order_acquire) : 0u);
        bool progressiveCompleted = false;
        if (drakengard::gsProgressiveEnabled() && drakengard::useGpuRaster()) {
            if (drakengard::gsFrameReplayCapture.active())
                m_progressiveSource->reset();
            else
                progressiveCompleted = m_progressiveSource->observe(batch, gsTick);
        }
        { const drakengard::GsFeTimeScope feSubmit(drakengard::GsFeCat::BackendSubmit); m_backend->Submit(batch); }
        if (progressiveCompleted) {
            GSProgressiveSource source{};
            const bool haveSnapshot = m_progressiveSource->completedSnapshot(gsTick, source);
            if (haveSnapshot && !drakengard::gpuBridge.queueProgressiveSnapshot(m_backend.get(), source.frame,
                    source.sourceFbp, source.sourceFbw, source.width, source.height))
                m_progressiveSource->reset();
            else if (haveSnapshot)
                drakengard::gsGeometryCapture.marker(source.frame);
        }
        { const drakengard::GsFeTimeScope feDebug(drakengard::GsFeCat::DebugRecord); recordDrawDebugEventUnlocked(needed); }
        drakengard::GsFeNoteDraw();]=]
    "GS frontend draw submit and debug timers")
drakengard_replace_pinned(frontend_source
    "            m_backend->BeginTransfer(command);"
    [=[            if (drakengard::gsProgressiveEnabled() && drakengard::useGpuRaster()) {
                if (drakengard::gsFrameReplayCapture.active())
                    m_progressiveSource->reset();
                else {
                    const uint64_t gsTick = drakengard::gsGifSubmissionTick ? *drakengard::gsGifSubmissionTick : (m_privRegs ? m_privRegs->vsyncTick.load(std::memory_order_acquire) : 0u);
                    m_progressiveSource->observeTransfer(command, gsTick);
                }
            }
            m_backend->BeginTransfer(command);]=]
    "GS progressive transfer source observation")
drakengard_replace_pinned(frontend_source
    "void GS::latchHostPresentationFrame()\n{\n    GSPresentationRequest request{};"
    [=[void GS::latchHostPresentationFrame()
{
    if (const auto* tick = drakengard::gsProducerVBlankTick) {
        // The EE cuts on the actual VBlank, before publishing its tick to the UI.
        // Keep register selection and backend writes ordered with vertexKick.
        std::lock_guard<std::recursive_mutex> lock(m_stateMutex);
        auto* cpu = dynamic_cast<GSCpuBackend*>(m_backend.get());
        if (cpu && m_privRegs) {
            auto request = buildPresentationRequestUnlocked();
            request.vsyncTick = *tick;
            cpu->Present(request);
        }
        return;
    }
    GSPresentationRequest request{};]=]
    "GS producer VBlank capture")
drakengard_replace_pinned(frontend_source
    "            frame = m_backend->Present(request);"
    [=[            auto completed = drakengard::gsFrameReplayCapture.vblankActive()
                ? drakengard::gsFrameReplayCapture.takeVBlank(m_backend.get()) : std::nullopt;
            if (completed) request = completed->request;
            if (drakengard::gsFieldCaptureEnabled()) drakengard::gsFieldRequestReplaced = completed.has_value();
            const drakengard::GsDisplayVBlankScope source(completed ? &*completed : nullptr);
            frame = m_backend->Present(request);
            if (drakengard::gsFieldCaptureEnabled()) drakengard::gsFieldUsedPreferred = frame.usedPreferred;]=]
    "GS CPU and HD presentation from the same completed VBlank")
drakengard_replace_pinned(frontend_source
    "            m_hostPresentationFrame.clear();\n            m_hasHostPresentationFrame = false;\n            m_hostPresentationWidth = m_hostPresentationHeight = 0u;\n            return;"
    "            m_hostPresentationFrame.clear();\n            m_hasHostPresentationFrame = false;\n            m_hostPresentationWidth = m_hostPresentationHeight = 0u;\n            drakengard::latchedHostProgressive = false;\n            drakengard::latchedHostHasPixels = false;\n            return;"
    "clear progressive latch on failed UI presentation")
drakengard_replace_pinned(frontend_source
    "    const bool hasFrame = static_cast<bool>(frame);"
    "    const bool hasFrame = static_cast<bool>(frame);\n    drakengard::gsLatchedHostTick = request.vsyncTick;\n    drakengard::latchedHostScanoutMode = hasFrame ? request.smode2 : 0;\n    drakengard::latchedHostProgressive = hasFrame && frame.progressive;\n    drakengard::latchedHostHasPixels = !frame.pixels.empty();\n    drakengard::latchedHostFrameWidth = hasFrame ? frame.width : 0u;\n    drakengard::latchedHostFrameHeight = hasFrame ? frame.height : 0u;\n    drakengard::gsFieldUsedProgressive = hasFrame && frame.progressive;\n    drakengard::gsFieldSourceFrame = frame.sourceFrame;"
    "host scanout mode from the latched presentation request")
drakengard_replace_pinned(frontend_source
    "        request = buildPresentationRequestUnlocked();"
    "        if (drakengard::gsFieldCaptureEnabled()) drakengard::gsFieldRequestReplaced = false;\n        request = buildPresentationRequestUnlocked();"
    "reset field diagnostic request provenance")
drakengard_replace_pinned(frontend_source
    "    request.vsyncTick = m_privRegs->vsyncTick.load(std::memory_order_acquire);"
    "    request.vsyncTick = m_privRegs->vsyncTick.load(std::memory_order_acquire);\n    if (drakengard::gsFieldCaptureEnabled()) drakengard::gsFieldRegisters = {m_privRegs->csr.load(std::memory_order_acquire), request.vsyncTick, {m_ctx[0].xyoffset.ofy, m_ctx[1].xyoffset.ofy}, request.display2, request.dispfb2, request.hasPreferredSource, request.preferredSource.fbp, request.preferredSource.fbw, request.preferredSource.psm, request.preferredDestFbp};"
    "field diagnostic register snapshot")
drakengard_replace_pinned(frontend_source
    "    request.hasPreferredSource = m_hasPreferredDisplaySource;\n    return request;"
    "    request.hasPreferredSource = m_hasPreferredDisplaySource;\n    (void)drakengard::fillGsProgressiveRequest(request, *m_progressiveSource);\n    return request;"
    "GS progressive request metadata")
drakengard_replace_pinned(frontend_source
    "    m_hasPreferredDisplaySource = false;\n    if (m_backend)"
    "    m_hasPreferredDisplaySource = false;\n    m_progressiveSource->reset();\n    if (m_backend)"
    "reset GS progressive source tracker")
drakengard_replace_pinned(frontend_source
    "bool GS::clearFramebufferContext(uint32_t contextIndex, uint32_t rgba)\n{\n    std::lock_guard<std::recursive_mutex> lock(m_stateMutex);"
    "bool GS::clearFramebufferContext(uint32_t contextIndex, uint32_t rgba)\n{\n    std::lock_guard<std::recursive_mutex> lock(m_stateMutex);\n    m_progressiveSource->reset();"
    "GS progressive source reset on framebuffer context clear")
drakengard_replace_pinned(frontend_source
    "bool GS::clearActiveFramebuffer(uint32_t rgba)\n{\n    std::lock_guard<std::recursive_mutex> lock(m_stateMutex);"
    "bool GS::clearActiveFramebuffer(uint32_t rgba)\n{\n    std::lock_guard<std::recursive_mutex> lock(m_stateMutex);\n    m_progressiveSource->reset();"
    "GS progressive source reset on active framebuffer clear")
drakengard_replace_pinned(frontend_source
    "void GS::setRasterBackend(std::unique_ptr<GSRasterBackend> backend)\n{\n    if (!backend)\n        backend = std::make_unique<GSCpuBackend>();\n\n    std::lock_guard<std::recursive_mutex> lock(m_stateMutex);"
    "void GS::setRasterBackend(std::unique_ptr<GSRasterBackend> backend)\n{\n    if (!backend)\n        backend = std::make_unique<GSCpuBackend>();\n\n    std::lock_guard<std::recursive_mutex> lock(m_stateMutex);\n    m_progressiveSource->reset();"
    "GS progressive source reset on raster backend replacement")
drakengard_replace_pinned(frontend_source
    "void GS::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)\n{\n    std::lock_guard<std::recursive_mutex> lock(m_stateMutex);"
    "void GS::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)\n{\n    std::lock_guard<std::recursive_mutex> lock(m_stateMutex);\n    m_progressiveSource->reset();"
    "GS progressive source reset on direct VRAM write")
drakengard_replace_pinned(frontend_source
    "        vtx.fog = f;\n        vertexKick(!adk);"
    "        vtx.fog = f;\n        drakengard::observeGsRawVertex(0x104u,lo,hi);\n        vertexKick(!adk);" "packed XYZF2 sample")
drakengard_replace_pinned(frontend_source
    "        vtx.fog = m_curFog;\n        vertexKick(!adk);"
    "        vtx.fog = m_curFog;\n        drakengard::observeGsRawVertex(0x105u,lo,hi);\n        vertexKick(!adk);" "packed XYZ2 sample")
drakengard_replace_pinned(frontend_source
    "        vtx.fog = static_cast<uint8_t>((hi >> 36) & 0xFF);\n        vertexKick(false);"
    "        vtx.fog = static_cast<uint8_t>((hi >> 36) & 0xFF);\n        drakengard::observeGsRawVertex(0x10cu,lo,hi);\n        vertexKick(false);" "packed XYZF3 sample")
drakengard_replace_pinned(frontend_source
    "        vtx.fog = m_curFog;\n        vertexKick(false);"
    "        vtx.fog = m_curFog;\n        drakengard::observeGsRawVertex(0x10du,lo,hi);\n        vertexKick(false);" "packed XYZ3 sample")
foreach(vertex_register IN ITEMS XYZF2 XYZ2)
    drakengard_replace_pinned(frontend_source
        "        vertexKick(regAddr == GS_REG_${vertex_register});"
        "        drakengard::observeGsRawVertex(0x200u|regAddr,value,0);\n        vertexKick(regAddr == GS_REG_${vertex_register});"
        "register ${vertex_register} sample")
endforeach()
drakengard_replace_pinned(frontend_source
    "        recordGifTagDebugEventUnlocked(sizeBytes, nloop, flg, nreg);"
    "        recordGifTagDebugEventUnlocked(sizeBytes, nloop, flg, nreg);\n        drakengard::observeGsGifTag(offset-16u,tagLo,tagHi);"
    "active GIF tag sample")
drakengard_replace_pinned(frontend_source
    "                    writeRegisterPacked(regs[r], lo, hi);"
    "                    drakengard::gsCurrentGifDataOffset=offset-16u;\n                    writeRegisterPacked(regs[r], lo, hi);"
    "packed GIF data offset")
drakengard_replace_pinned(frontend_source
    "                    writeRegisterUnlocked(regs[r], loadLE64(data + offset));"
    "                    drakengard::gsCurrentGifDataOffset=offset;\n                    writeRegisterUnlocked(regs[r], loadLE64(data + offset));"
    "register GIF data offset")
# Debug histories are normally paused; skip their out-of-line early-out on hot writes.
drakengard_replace_pinned(frontend_source
    "    recordRegisterDebugEventUnlocked(regAddr, value);"
    "    if (!m_debugHistoryPaused) recordRegisterDebugEventUnlocked(regAddr, value);"
    "paused GS register history fast path")
drakengard_replace_pinned(frontend_source
    "        recordGifTagDebugEventUnlocked(sizeBytes, nloop, flg, nreg);"
    "        if (!m_debugHistoryPaused) recordGifTagDebugEventUnlocked(sizeBytes, nloop, flg, nreg);"
    "paused GS GIF history fast path")
drakengard_replace_pinned(frontend_source
    "        recordGifTagDebugEventUnlocked(sizeBytes, tag.nloop, GIF_FMT_PACKED, tag.nreg);"
    "        if (!m_debugHistoryPaused) recordGifTagDebugEventUnlocked(sizeBytes, tag.nloop, GIF_FMT_PACKED, tag.nreg);"
    "paused native packed GIF history fast path")
drakengard_replace_pinned(frontend_source
    "        drakengard::observeGsGifTag(offset-16u,tagLo,tagHi);"
    "        if (drakengard::gsGifPacketContext.id) drakengard::observeGsGifTag(offset-16u,tagLo,tagHi);"
    "active GIF tag diagnostic fast path")
# Keep malformed packet truncation behavior while checking against a hoisted end pointer.
drakengard_replace_pinned(frontend_source
    "    uint32_t offset = 0;\n    while (offset + 16 <= sizeBytes)"
    "    const uint8_t* end = data + sizeBytes;\n    uint32_t offset = 0;\n    while (offset <= sizeBytes && end - (data + offset) >= 16)"
    "GS GIF tag bounds")
drakengard_replace_pinned(frontend_source
    "while (offset <= sizeBytes && end - (data + offset) >= 16)\n    {"
    "while (offset <= sizeBytes && end - (data + offset) >= 16)\n    {\n        const drakengard::GsCpuPhaseScope cpuTagSetup(drakengard::GsCpuPhase::TagSetup);"
    "GS GIF tag loop TagSetup CPU phase scope")
drakengard_replace_pinned(frontend_source
    "                    if (offset + 16 > sizeBytes)"
    "                    if (offset > sizeBytes || end - (data + offset) < 16)"
    "GS packed GIF bounds")
drakengard_replace_pinned(frontend_source
    "                    if (offset + 8 > sizeBytes)"
    "                    if (offset > sizeBytes || end - (data + offset) < 8)"
    "GS reglist GIF bounds")
# Valid packed tags skip per-entry bounds checks; malformed tags retain the
# original per-entry truncation behavior, including writes before truncation.
# A+D (descriptor 0xE) dominates complete tags; bypass its packed-register switch.
drakengard_replace_pinned(frontend_source
    [=[            for (uint32_t loop = 0; loop < nloop; ++loop)
            {
                for (uint32_t r = 0; r < nreg; ++r)
                {
                    if (offset > sizeBytes || end - (data + offset) < 16)
                        return;
                    uint64_t lo = loadLE64(data + offset);
                    uint64_t hi = loadLE64(data + offset + 8);
                    offset += 16;
                    drakengard::gsCurrentGifDataOffset=offset-16u;
                    writeRegisterPacked(regs[r], lo, hi);
                }
            }]=]
    [=[            const drakengard::GsCpuPhaseScope cpuTag(drakengard::GsCpuPhase::ParseTag);
            const uint32_t packedEntries = nloop * nreg;
            if (offset <= sizeBytes && packedEntries <= (sizeBytes - offset) / 16u)
            {
                for (uint32_t loop = 0; loop < nloop; ++loop)
                {
                    for (uint32_t r = 0; r < nreg; ++r)
                    {
                        uint64_t lo = loadLE64(data + offset);
                        uint64_t hi = loadLE64(data + offset + 8);
                        offset += 16;
                        drakengard::gsCurrentGifDataOffset=offset-16u;
                        const uint8_t regDesc = regs[r];
                        if (regDesc == 0x0Eu)
                        {
                            const drakengard::GsFeTimeScope feProfile(drakengard::GsFeCat::WritePacked);
                            const drakengard::GsCpuPhaseScope cpuWrite(drakengard::GsCpuPhase::WritePacked);
                            drakengard::GsFeNotePacked(regDesc);
                            writeRegisterUnlocked(static_cast<uint8_t>(hi), lo);
                        }
#if !(defined(AGRESSIVE_LOGS) && AGRESSIVE_LOGS)
                        // Inline RGBAQ/ST/UV/XYZF2/XYZ2 with the same field math as writeRegisterPacked; debug-log builds keep the original path.
                        else if (regDesc >= 0x01u && regDesc <= 0x05u)
                        {
                            const drakengard::GsFeTimeScope feProfile(drakengard::GsFeCat::WritePacked);
                            const drakengard::GsCpuPhaseScope cpuWrite(drakengard::GsCpuPhase::WritePacked);
                            drakengard::GsFeNotePacked(regDesc);
                            switch (regDesc)
                            {
                            case 0x01u:
                                m_curR = static_cast<uint8_t>(lo);
                                m_curG = static_cast<uint8_t>(lo >> 32);
                                m_curB = static_cast<uint8_t>(hi);
                                m_curA = static_cast<uint8_t>(hi >> 32);
                                break;
                            case 0x02u:
                            {
                                uint32_t sBits = static_cast<uint32_t>(lo);
                                uint32_t tBits = static_cast<uint32_t>(lo >> 32);
                                uint32_t qBits = static_cast<uint32_t>(hi);
                                std::memcpy(&m_curS, &sBits, 4);
                                std::memcpy(&m_curT, &tBits, 4);
                                std::memcpy(&m_curQ, &qBits, 4);
                                if (m_curQ == 0.0f)
                                    m_curQ = 1.0f;
                                break;
                            }
                            case 0x03u:
                                m_curU = static_cast<uint16_t>(lo & 0x3FFFu);
                                m_curV = static_cast<uint16_t>((lo >> 32) & 0x3FFFu);
                                break;
                            case 0x04u:
                            {
                                uint16_t x = static_cast<uint16_t>(lo);
                                uint16_t y = static_cast<uint16_t>(lo >> 32);
                                uint32_t z = static_cast<uint32_t>((hi >> 4) & 0xFFFFFF);
                                uint8_t f = static_cast<uint8_t>((hi >> 36) & 0xFF);
                                bool adk = ((hi >> 47) & 1) != 0;
                                drakengard::observeGsRawVertex(0x104u,lo,hi);
                                GSVertex &vtx = m_vtxQueue[m_vtxCount % kMaxVerts];
                                vtx.x = static_cast<float>(x) * 0.0625f;
                                vtx.y = static_cast<float>(y) * 0.0625f;
                                vtx.z = static_cast<float>(z);
                                vtx.r = m_curR;
                                vtx.g = m_curG;
                                vtx.b = m_curB;
                                vtx.a = m_curA;
                                vtx.q = m_curQ;
                                vtx.s = m_curS;
                                vtx.t = m_curT;
                                vtx.u = m_curU;
                                vtx.v = m_curV;
                                vtx.fog = f;
                                vertexKick(!adk);
                                break;
                            }
                            case 0x05u:
                            {
                                uint16_t x = static_cast<uint16_t>(lo);
                                uint16_t y = static_cast<uint16_t>(lo >> 32);
                                uint32_t z = static_cast<uint32_t>(hi);
                                bool adk = ((hi >> 47) & 1) != 0;
                                drakengard::observeGsRawVertex(0x105u,lo,hi);
                                GSVertex &vtx = m_vtxQueue[m_vtxCount % kMaxVerts];
                                vtx.x = static_cast<float>(x) * 0.0625f;
                                vtx.y = static_cast<float>(y) * 0.0625f;
                                vtx.z = static_cast<float>(z);
                                vtx.r = m_curR;
                                vtx.g = m_curG;
                                vtx.b = m_curB;
                                vtx.a = m_curA;
                                vtx.q = m_curQ;
                                vtx.s = m_curS;
                                vtx.t = m_curT;
                                vtx.u = m_curU;
                                vtx.v = m_curV;
                                vtx.fog = m_curFog;
                                vertexKick(!adk);
                                break;
                            }
                            }
                        }
#endif
                        else
                            writeRegisterPacked(regDesc, lo, hi);
                    }
                }
            }
            else
            {
                for (uint32_t loop = 0; loop < nloop; ++loop)
                {
                    for (uint32_t r = 0; r < nreg; ++r)
                    {
                        if (offset > sizeBytes || end - (data + offset) < 16)
                            return;
                        uint64_t lo = loadLE64(data + offset);
                        uint64_t hi = loadLE64(data + offset + 8);
                        offset += 16;
                        drakengard::gsCurrentGifDataOffset=offset-16u;
                        writeRegisterPacked(regs[r], lo, hi);
                    }
                }
            }]=]
    "GS packed GIF complete-payload fast path")
# Narrow casts already discard these high bits; multiplication by 1/16 is
# exact for the unsigned 16-bit fixed-point coordinates.
foreach(packed_assignment IN ITEMS
        "m_curR = static_cast<uint8_t>(lo & 0xFF);|m_curR = static_cast<uint8_t>(lo);"
        "m_curG = static_cast<uint8_t>((lo >> 32) & 0xFF);|m_curG = static_cast<uint8_t>(lo >> 32);"
        "m_curB = static_cast<uint8_t>(hi & 0xFF);|m_curB = static_cast<uint8_t>(hi);"
        "m_curA = static_cast<uint8_t>((hi >> 32) & 0xFF);|m_curA = static_cast<uint8_t>(hi >> 32);"
        "uint32_t sBits = static_cast<uint32_t>(lo & 0xFFFFFFFF);|uint32_t sBits = static_cast<uint32_t>(lo);"
        "uint32_t tBits = static_cast<uint32_t>((lo >> 32) & 0xFFFFFFFF);|uint32_t tBits = static_cast<uint32_t>(lo >> 32);"
        "uint32_t qBits = static_cast<uint32_t>(hi & 0xFFFFFFFF);|uint32_t qBits = static_cast<uint32_t>(hi);"
        "uint16_t x = static_cast<uint16_t>(lo & 0xFFFF);|uint16_t x = static_cast<uint16_t>(lo);"
        "uint16_t y = static_cast<uint16_t>((lo >> 32) & 0xFFFF);|uint16_t y = static_cast<uint16_t>(lo >> 32);"
        "static_cast<float>(x) / 16.0f|static_cast<float>(x) * 0.0625f"
        "static_cast<float>(y) / 16.0f|static_cast<float>(y) * 0.0625f")
    string(FIND "${packed_assignment}" "|" packed_separator)
    string(SUBSTRING "${packed_assignment}" 0 ${packed_separator} packed_anchor)
    math(EXPR packed_replacement_start "${packed_separator} + 1")
    string(SUBSTRING "${packed_assignment}" ${packed_replacement_start} -1 packed_replacement)
    drakengard_replace_pinned(frontend_source "${packed_anchor}"
        "${packed_replacement}" "GS packed vertex bit extraction")
endforeach()
# The long register classifiers are debug-only; compile/evaluate them only with logging enabled.
drakengard_replace_pinned(frontend_source
    "    const bool interestingReg ="
    "    PS2_IF_AGRESSIVE_LOGS({\n        const bool interestingReg ="
    "GS debug register classifier guard")
drakengard_replace_pinned(frontend_source
    "    PS2_IF_AGRESSIVE_LOGS({\n        if (interestingReg)"
    "        if (interestingReg)"
    "GS debug register classifier body")
drakengard_replace_pinned(frontend_source
    "    const bool isCopyRelevantReg ="
    "    PS2_IF_AGRESSIVE_LOGS({\n        const bool isCopyRelevantReg ="
    "GS copy debug register classifier guard")
drakengard_replace_pinned(frontend_source
    "    PS2_IF_AGRESSIVE_LOGS({\n        if (isCopyRelevantReg"
    "        if (isCopyRelevantReg"
    "GS copy debug register classifier body")
set(frontend_file "${CMAKE_BINARY_DIR}/private_sampled_GsFrontend.cpp")
foreach(gs_fence IN ITEMS Finish Signal Label)
    string(TOUPPER "${gs_fence}" gs_fence_name)
    drakengard_replace_pinned(frontend_source "    case GS_REG_${gs_fence_name}:\n    {"
        "    case GS_REG_${gs_fence_name}:\n    {\n        drakengard::gsFrameReplayCapture.guestFence(m_backend.get(), drakengard::GsDrawFence::${gs_fence});"
        "GS guest ${gs_fence} timing")
endforeach()
drakengard_replace_pinned(frontend_source "            m_backend->BeginTransfer(command);"
    "            if (command.direction == 1) drakengard::gsFrameReplayCapture.guestFence(m_backend.get(), drakengard::GsDrawFence::Readback);\n            m_backend->BeginTransfer(command);"
    "GS local-to-host transfer timing")
foreach(read_method IN ITEMS ConsumeLocalToHostBytes ReadVram)
    drakengard_replace_pinned(frontend_source "    return m_backend ? m_backend->${read_method}("
        "    drakengard::gsFrameReplayCapture.guestFence(m_backend.get(), drakengard::GsDrawFence::Readback);\n    return m_backend ? m_backend->${read_method}("
        "GS ${read_method} timing")
endforeach()
drakengard_fifo_frontend(frontend_source)
drakengard_replace_pinned(frontend_source
    "if (!completed) {\n                m_backend->Flush();"
    "const bool directProgressive = request.hasProgressiveSource &&\n                drakengard::progressiveTargetTexture && drakengard::useGpuRaster() &&\n                !drakengard::gsFrameReplayCapture.active() &&\n                dynamic_cast<GSCpuBackend*>(m_backend.get());\n            if (!completed && !directProgressive) {\n                m_backend->Flush();"
    "skip legacy latch flush on direct GPU progressive path")
drakengard_profile_frontend(frontend_source)
set(frontend_source "#include \"gs_field_diagnostic.h\"\n#include \"gs_progressive_source.h\"\n${frontend_source}")
foreach(gs_drain_method IN ITEMS
        init setRasterBackend lockDisplaySnapshot getDebugSnapshot getDebugHistory
        clearDebugHistory isDebugHistoryPaused setDebugHistoryPaused getPreferredDisplaySource
        latchHostPresentationFrame copyLatchedHostPresentationFrame getLastDisplayBaseBytes
        refreshDisplaySnapshot processNativePackedGIFPacket uploadImageNative writeRegister
        clearFramebufferContext clearActiveFramebuffer consumeLocalToHostBytes ReadVram WriteVram)
    drakengard_drain_gs_frontend_method(frontend_source "${gs_drain_method}")
endforeach()
file(CONFIGURE OUTPUT "${frontend_file}"
    CONTENT "#include \"gs_frontend_profile.h\"\n#include \"gs_cpu_phases.h\"\n#include \"caim_vif_trace.h\"\n#include \"gs_production_metrics.h\"\n#include \"gs_gif_worker.h\"\n#include \"gs_gpu_bridge.h\"\n#include \"gs_scanout.h\"\n#include \"gs_vblank_capture.h\"\n${frontend_source}" @ONLY)
set_source_files_properties("${frontend_file}" TARGET_DIRECTORY ps2_runtime PROPERTIES
    INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/ps2xRuntime/src/lib/gs")
get_target_property(runtime_sources ps2_runtime SOURCES)
list(FILTER runtime_sources EXCLUDE REGEX "/gs_frontend[.]cpp$")
set_property(TARGET ps2_runtime PROPERTY SOURCES "${runtime_sources}")
target_sources(ps2_runtime PRIVATE "${frontend_file}")

file(READ "${CMAKE_SOURCE_DIR}/ps2xRuntime/src/lib/gs/ps2_gif_arbiter.cpp" arbiter_source)
drakengard_enable_gif_image2_arbiter(arbiter_source)
drakengard_replace_pinned(arbiter_source
    "void GifArbiter::submit(GifPathId pathId, const uint8_t *data, uint32_t sizeBytes, bool path2DirectHl)\n{"
    "void GifArbiter::submit(GifPathId pathId, const uint8_t *data, uint32_t sizeBytes, bool path2DirectHl)\n{\n    const drakengard::GsFeTimeScope feProfile(drakengard::GsFeCat::ArbiterSubmit);\n    if (data && sizeBytes >= 16u && m_processFn && ((pathId == GifPathId::Path1 && !path2DirectHl) || pathId == GifPathId::Path2) && m_queue.empty() &&\n        !drakengard::gsPath1CaptureNeedsCopiedIdentity() &&\n        !drakengard::caimVifTrace.needsGifRelay(unsigned(pathId), data, sizeBytes)) {\n        drakengard::GsGifPacketScope packetScope(unsigned(pathId), data, sizeBytes);\n        drakengard::CaimGifConsumerScope caimPacket(data, sizeBytes);\n        { const drakengard::GsFeTimeScope feProcess(drakengard::GsFeCat::GifProcess); m_processFn(data, sizeBytes); }\n        return;\n    }"
    "GIF arbiter submit timer")
drakengard_replace_pinned(arbiter_source
    "            m_processFn(pkt.data.data(), static_cast<uint32_t>(pkt.data.size()));"
    "            drakengard::GsGifPacketScope packetScope(unsigned(pkt.pathId),pkt.data.data(),static_cast<uint32_t>(pkt.data.size()));\n            drakengard::CaimGifConsumerScope caimPacket(pkt.data.data(),static_cast<uint32_t>(pkt.data.size()));\n            { const drakengard::GsFeTimeScope feProcess(drakengard::GsFeCat::GifProcess); m_processFn(pkt.data.data(), static_cast<uint32_t>(pkt.data.size())); }"
    "GIF packet source scope")
set(arbiter_file "${CMAKE_BINARY_DIR}/private_observed_GifArbiter.cpp")
drakengard_replace_pinned(arbiter_source
    "    m_queue.push_back(std::move(pkt));"
    "    if(unsigned(pathId)==3u) drakengard::relayGsDmaSource(data,sizeBytes,pkt.data.data());\n    drakengard::caimVifTrace.relayGif(unsigned(pathId),data,sizeBytes,pkt.data.data());\n    if(unsigned(pathId)==1u) drakengard::relayGsKickOrigin(data,sizeBytes,pkt.data.data());\n    m_queue.push_back(std::move(pkt));"
    "GIF source copied buffer identity")
file(CONFIGURE OUTPUT "${arbiter_file}"
    CONTENT "#include \"gs_frontend_profile.h\"\n#include \"caim_vif_trace.h\"\n#include \"gs_production_metrics.h\"\n${arbiter_source}" @ONLY)
get_target_property(runtime_sources ps2_runtime SOURCES)
list(FILTER runtime_sources EXCLUDE REGEX "/ps2_gif_arbiter[.]cpp$")
set_property(TARGET ps2_runtime PROPERTY SOURCES "${runtime_sources}")
target_sources(ps2_runtime PRIVATE "${arbiter_file}")

file(READ "${CMAKE_SOURCE_DIR}/ps2xRuntime/src/lib/ps2_vif1_interpreter.cpp" vif_source)
drakengard_replace_pinned(vif_source
    "            if (m_vu1Data && totalBytes > 0 && pos + totalBytes <= sizeBytes)"
    "            if (drakengard::gsMetricPath()) { const bool complete=m_vu1Data && totalBytes>0 && pos+totalBytes<=sizeBytes; drakengard::observeVifUnpack(cmd,vif1_regs.cycle,vif1_regs.mode,complete,data+pos,complete?totalBytes:0u); }\n            if (m_vu1Data && totalBytes > 0 && pos + totalBytes <= sizeBytes)"
    "VIF1 UNPACK command observation")
include("${CMAKE_CURRENT_LIST_DIR}/vif0_unpack.cmake")
drakengard_prepare_vif0_unpack("${CMAKE_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/private_headers/vif0_unpack.h")
drakengard_adapt_vif0_unpack(vif_source)
include("${CMAKE_CURRENT_LIST_DIR}/caim_vif_trace.cmake")
drakengard_trace_caim_vif(vif_source)
drakengard_replace_pinned(vif_source
    "            if (m_vu1Data && totalBytes > 0 && pos + totalBytes <= sizeBytes)"
    "            const bool fastUnpack = m_vu1Data && totalBytes > 0 && pos + totalBytes <= sizeBytes &&\n                drakengard::vif1FastUnpack(vif1_regs, writeVectorCount, sourceVectorCount, vuAddr,\n                    cl, wl, maskEnable, zeroExtend, static_cast<uint8_t>(vl), static_cast<uint8_t>(vn),\n                    m_vu1Data, data + pos);\n            drakengard::observeVif1UnpackParams(cl, wl, vif1_regs.mode & 3u, maskEnable, zeroExtend, fastUnpack);\n            if (!fastUnpack && m_vu1Data && totalBytes > 0 && pos + totalBytes <= sizeBytes)"
    "VIF1 common-format UNPACK fast path")
drakengard_replace_pinned(vif_source
    "        uint32_t cmd;\n        memcpy(&cmd, data + pos, 4);\n        pos += 4;\n\n        uint8_t opcode = (cmd >> 24) & 0x7F;"
    "        uint32_t cmd;\n        memcpy(&cmd, data + pos, 4);\n        pos += 4;\n\n        uint8_t opcode = (cmd >> 24) & 0x7F;\n        drakengard::observeVif1Profile(cmd);\n        const drakengard::Vif1ProfileTimer vifProfileTimer(cmd);"
    "VIF1 command profile")
drakengard_replace_pinned(vif_source
    "            const uint32_t chunkQw = std::min<uint32_t>(m_vif1PendingPath2ImageQwc, availableQw);"
    "            const uint32_t chunkQw = std::min<uint32_t>(m_vif1PendingPath2ImageQwc, availableQw);\n            drakengard::observeVif1Path2Chunk(chunkQw);"
    "VIF1 Path 2 image chunk profile")
drakengard_replace_pinned(vif_source
    "void PS2Memory::processVIF1Data(const uint8_t *data, uint32_t sizeBytes)\n{"
    "void PS2Memory::processVIF1Data(const uint8_t *data, uint32_t sizeBytes)\n{\n    const drakengard::NativePhaseTime timing(drakengard::vif1WallNanoseconds);"
    "VIF1 execution timing")
# The Caim trace is a serial-EE diagnostic (DRAKENGARD_CAIM_VIF_TRACE forces
# serial); keep worker-thread VIF1 runs away from its process-global state.
drakengard_replace_pinned(vif_source
    "    drakengard::CaimVifConsumerScope caimConsumer(data,sizeBytes,1);\n    drakengard::CaimOutputVifScope caimOutput(data,sizeBytes);"
    "    std::optional<drakengard::CaimVifConsumerScope> caimConsumer;\n    std::optional<drakengard::CaimOutputVifScope> caimOutput;\n    if (!onVif1Worker())\n    {\n        caimConsumer.emplace(data,sizeBytes,1);\n        caimOutput.emplace(data,sizeBytes);\n    }"
    "VIF1 worker Caim consumer scope")
drakengard_replace_pinned(vif_source
    "            drakengard::caimVifTrace.unpack(false,cmd,vif1_regs,data+pos,totalBytes,m_vu1Data,PS2_VU1_DATA_SIZE,m_vu1Data && totalBytes<=sizeBytes-pos);"
    "            if (!onVif1Worker()) drakengard::caimVifTrace.unpack(false,cmd,vif1_regs,data+pos,totalBytes,m_vu1Data,PS2_VU1_DATA_SIZE,m_vu1Data && totalBytes<=sizeBytes-pos);"
    "VIF1 worker Caim pre-unpack scope")
drakengard_replace_pinned(vif_source
    "            drakengard::caimVifTrace.unpack(true,cmd,vif1_regs,data+pos,totalBytes,m_vu1Data,PS2_VU1_DATA_SIZE,m_vu1Data && totalBytes<=sizeBytes-pos);"
    "            if (!onVif1Worker()) drakengard::caimVifTrace.unpack(true,cmd,vif1_regs,data+pos,totalBytes,m_vu1Data,PS2_VU1_DATA_SIZE,m_vu1Data && totalBytes<=sizeBytes-pos);"
    "VIF1 worker Caim post-unpack scope")
drakengard_replace_pinned(vif_source
    "                drakengard::caimVifTrace.vu1(false,cmd,runTop,runItop,m_vu1Code,m_vu1Data);\n                m_vu1MscalCallback(startPC, runTop, runItop);\n                drakengard::caimVifTrace.vu1(true,cmd,runTop,runItop,m_vu1Code,m_vu1Data);"
    "                if (!onVif1Worker()) drakengard::caimVifTrace.vu1(false,cmd,runTop,runItop,m_vu1Code,m_vu1Data);\n                m_vu1MscalCallback(startPC, runTop, runItop);\n                if (!onVif1Worker()) drakengard::caimVifTrace.vu1(true,cmd,runTop,runItop,m_vu1Code,m_vu1Data);"
    "VIF1 worker Caim MSCAL scope")
drakengard_replace_pinned(vif_source
    "                drakengard::caimVifTrace.vu1(false,cmd,runTop,runItop,m_vu1Code,m_vu1Data);\n                m_vu1MscntCallback(runTop, runItop);\n                drakengard::caimVifTrace.vu1(true,cmd,runTop,runItop,m_vu1Code,m_vu1Data);"
    "                if (!onVif1Worker()) drakengard::caimVifTrace.vu1(false,cmd,runTop,runItop,m_vu1Code,m_vu1Data);\n                m_vu1MscntCallback(runTop, runItop);\n                if (!onVif1Worker()) drakengard::caimVifTrace.vu1(true,cmd,runTop,runItop,m_vu1Code,m_vu1Data);"
    "VIF1 worker Caim MSCNT scope")
set(vif_file "${CMAKE_BINARY_DIR}/private_observed_Vif1.cpp")
file(CONFIGURE OUTPUT "${vif_file}" CONTENT "#include <optional>\n#include \"vif0_unpack.h\"\n#include \"caim_vif_trace.h\"\n#include \"gs_production_metrics.h\"\n#include \"native_phase_time.h\"\n#include \"vif1_unpack_profile.h\"\n#include \"vif1_unpack_fast.h\"\n${vif_source}" @ONLY)
set_source_files_properties("${vif_file}" TARGET_DIRECTORY ps2_runtime PROPERTIES
    INCLUDE_DIRECTORIES "${CMAKE_BINARY_DIR}/private_headers")
get_target_property(runtime_sources ps2_runtime SOURCES)
list(FILTER runtime_sources EXCLUDE REGEX "/ps2_vif1_interpreter[.]cpp$")
set_property(TARGET ps2_runtime PROPERTY SOURCES "${runtime_sources}")
target_sources(ps2_runtime PRIVATE "${vif_file}")
