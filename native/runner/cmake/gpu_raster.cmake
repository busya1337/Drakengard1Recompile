include("${CMAKE_CURRENT_LIST_DIR}/pinned_patch.cmake")

function(drakengard_track_gpu_upload variable)
    set(src "${${variable}}")
    string(FIND "${src}" "GSCpuBackend::UploadImageImmediate(" begin)
    if(begin LESS 0)
        message(FATAL_ERROR "Missing GS upload method")
    endif()
    string(SUBSTRING "${src}" ${begin} -1 tail)
    string(FIND "${tail}" "\n}" finish)
    if(finish LESS 0)
        message(FATAL_ERROR "Missing end of GS upload method")
    endif()
    string(SUBSTRING "${tail}" 0 ${finish} body)
    set(before_call "const bool gpuUploadTracked = drakengard::gpuBridge.beforeUpload(this, m_transfer.bitbltbuf.dbp, m_transfer.bitbltbuf.dbw, m_transfer.bitbltbuf.dpsm, m_transfer.trxpos.dsax, m_transfer.trxpos.dsay, m_transfer.trxreg.rrw, m_transfer.trxreg.rrh, data && m_vram, sizeBytes, m_transferState.direction, m_transferState.copiedPixels, m_transferState.totalPixels, m_transferState.x, m_transferState.y);")
    set(upload_scope "drakengard::GpuBridge::UploadScope gpuUploadScope(drakengard::gpuBridge, this, gpuUploadTracked);")
    set(call "drakengard::gpuBridge.observeUpload(this, m_transfer.bitbltbuf.dbp, m_transfer.bitbltbuf.dbw, m_transfer.bitbltbuf.dpsm, m_transfer.trxpos.dsax, m_transfer.trxpos.dsay, m_transfer.trxreg.rrw, m_transfer.trxreg.rrh, data && m_vram, sizeBytes, m_transferState.direction, m_transferState.copiedPixels, m_transferState.totalPixels, m_transferState.x, m_transferState.y);\n    ${before_call}\n    ${upload_scope}")
    # Upgrade an already overlaid backend when regenerating in place.
    string(REPLACE "m_transferState.copiedPixels, m_transferState.totalPixels);"
        "m_transferState.copiedPixels, m_transferState.totalPixels, m_transferState.x, m_transferState.y);" body "${body}")
    if(NOT body MATCHES "gpuUploadTracked")
        string(REPLACE "drakengard::gpuBridge.beforeUpload(this, m_transfer.bitbltbuf.dbp, m_transfer.bitbltbuf.dbw, m_transfer.bitbltbuf.dpsm, m_transfer.trxpos.dsax, m_transfer.trxpos.dsay, m_transfer.trxreg.rrw, m_transfer.trxreg.rrh);"
            "${before_call}" body "${body}")
        string(REPLACE "drakengard::gpuBridge.beforeUpload(this, m_transfer.bitbltbuf.dbp, m_transfer.bitbltbuf.dbw, m_transfer.bitbltbuf.dpsm, m_transfer.trxpos.dsax, m_transfer.trxpos.dsay, m_transfer.trxreg.rrw, m_transfer.trxreg.rrh, sizeBytes, m_transferState.copiedPixels, m_transferState.totalPixels, m_transferState.x, m_transferState.y);"
            "${before_call}" body "${body}")
        string(REPLACE "drakengard::gpuBridge.beforeUpload(this, m_transfer.bitbltbuf.dbp, m_transfer.bitbltbuf.dbw, m_transfer.bitbltbuf.dpsm, m_transfer.trxpos.dsax, m_transfer.trxpos.dsay, m_transfer.trxreg.rrw, m_transfer.trxreg.rrh, data && m_vram, sizeBytes, m_transferState.direction, m_transferState.copiedPixels, m_transferState.totalPixels, m_transferState.x, m_transferState.y);"
            "${before_call}" body "${body}")
    endif()
    string(REPLACE "drakengard::GpuBridge::UploadScope gpuUploadScope(drakengard::gpuBridge, this);"
        "${upload_scope}" body "${body}")
    string(REPLACE "drakengard::gpuBridge.barrier(this, __func__);" "${call}" body "${body}")
    string(REPLACE "drakengard::gpuBridge.barrier(this);" "${call}" body "${body}")
    if(NOT body MATCHES "GpuBridge::UploadScope")
        string(REPLACE "${before_call}" "${before_call}\n    ${upload_scope}" body "${body}")
    endif()
    if(NOT body MATCHES "m_transferState.copiedPixels == 0u &&")
        set(upload_anchor "    const uint32_t dsax = m_transfer.trxpos.dsax;\n    uint32_t offset = 0u;")
        set(upload_fast_path [=[    const uint32_t rrh = m_transfer.trxreg.rrh;
    const uint32_t dsay = m_transfer.trxpos.dsay;
    const uint32_t totalPixels = m_transferState.totalPixels;
    if (m_transferState.direction == 0u && m_transferState.copiedPixels == 0u &&
        totalPixels > 0u && rrw > 0u && rrh > 0u && totalPixels == rrw * rrh)
    {
        uint64_t requiredBytes = 0u;
        switch (dpsm)
        {
        case GS_PSM_CT32:
        case GS_PSM_Z32: requiredBytes = uint64_t(totalPixels) * 4u; break;
        case GS_PSM_CT24:
        case GS_PSM_Z24: requiredBytes = uint64_t(totalPixels) * 3u; break;
        case GS_PSM_CT16:
        case GS_PSM_CT16S:
        case GS_PSM_Z16:
        case GS_PSM_Z16S: requiredBytes = uint64_t(totalPixels) * 2u; break;
        case GS_PSM_T8:
        case GS_PSM_T8H: requiredBytes = totalPixels; break;
        case GS_PSM_T4:
        case GS_PSM_T4HL:
        case GS_PSM_T4HH: requiredBytes = (uint64_t(totalPixels) + 1u) / 2u; break;
        default: break;
        }
        if (requiredBytes != 0u && uint64_t(sizeBytes) >= requiredBytes)
        {
            const auto writeFallback = [&](uint32_t x, uint32_t y, uint32_t value) {
                m_writeVramFuncs[dpsm & 0x3Fu](m_vram, dbp, dbw, x, y, value);
            };
            uint32_t lastX = dsax + ((totalPixels - 1u) % rrw);
            uint32_t lastY = dsay + ((totalPixels - 1u) / rrw);
            if (!drakengard::fastUploadImage(m_vram, data, dpsm, dbp, dbw, dsax, dsay, rrw, rrh))
            switch (dpsm)
            {
            case GS_PSM_CT32:
            {
                const uint8_t* source = data;
                for (uint32_t y = 0; y < rrh; ++y)
                    for (uint32_t x = 0; x < rrw; ++x)
                    {
                        uint32_t value = 0u;
                        std::memcpy(&value, source, sizeof(value));
                        source += sizeof(value);
                        drakengard::fastWriteFrameOrDepth(m_vram, dpsm, dbp, dbw, dsax + x, dsay + y, value);
                    }
                break;
            }
            case GS_PSM_Z16:
            case GS_PSM_Z16S:
            {
                const uint8_t* source = data;
                for (uint32_t y = 0; y < rrh; ++y)
                    for (uint32_t x = 0; x < rrw; ++x)
                    {
                        uint16_t value = 0u;
                        std::memcpy(&value, source, sizeof(value));
                        source += sizeof(value);
                        drakengard::fastWriteFrameOrDepth(m_vram, dpsm, dbp, dbw, dsax + x, dsay + y, value);
                    }
                break;
            }
            case GS_PSM_Z32:
            {
                const uint8_t* source = data;
                for (uint32_t y = 0; y < rrh; ++y)
                    for (uint32_t x = 0; x < rrw; ++x)
                    {
                        uint32_t value = 0u;
                        std::memcpy(&value, source, sizeof(value));
                        source += sizeof(value);
                        writeFallback(dsax + x, dsay + y, value);
                    }
                break;
            }
            case GS_PSM_CT24:
            case GS_PSM_Z24:
            {
                const uint8_t* source = data;
                for (uint32_t y = 0; y < rrh; ++y)
                    for (uint32_t x = 0; x < rrw; ++x)
                    {
                        const uint32_t value = uint32_t(source[0]) |
                                               (uint32_t(source[1]) << 8u) |
                                               (uint32_t(source[2]) << 16u);
                        source += 3u;
                        writeFallback(dsax + x, dsay + y, value);
                    }
                break;
            }
            case GS_PSM_CT16:
            case GS_PSM_CT16S:
            {
                const uint8_t* source = data;
                for (uint32_t y = 0; y < rrh; ++y)
                    for (uint32_t x = 0; x < rrw; ++x)
                    {
                        uint16_t value = 0u;
                        std::memcpy(&value, source, sizeof(value));
                        source += sizeof(value);
                        writeFallback(dsax + x, dsay + y, value);
                    }
                break;
            }
            case GS_PSM_T8:
            case GS_PSM_T8H:
            {
                const uint8_t* source = data;
                for (uint32_t y = 0; y < rrh; ++y)
                    for (uint32_t x = 0; x < rrw; ++x)
                        writeFallback(dsax + x, dsay + y, *source++);
                break;
            }
            case GS_PSM_T4:
            case GS_PSM_T4HL:
            case GS_PSM_T4HH:
            {
                uint32_t x = dsax;
                uint32_t y = dsay;
                const uint32_t rowEnd = dsax + rrw;
                const uint8_t* source = data;
                for (uint32_t pixel = 0; pixel < totalPixels; pixel += 2u)
                {
                    lastX = x;
                    lastY = y;
                    const uint8_t packed = *source++;
                    writeFallback(x, y, packed & 0x0Fu);
                    if (++x == rowEnd) { x = dsax; ++y; }
                    if (pixel + 1u < totalPixels)
                    {
                        writeFallback(x, y, (packed >> 4u) & 0x0Fu);
                        if (++x == rowEnd) { x = dsax; ++y; }
                    }
                }
                break;
            }
            default:
                break;
            }
            m_transferState.x = lastX;
            m_transferState.y = lastY;
            m_transferState.copiedPixels = totalPixels;
            m_transferState.direction = 3u;
            m_transferState.totalPixels = 0u;
            return;
        }
    }]=])
        string(REPLACE "${upload_anchor}" "${upload_anchor}\n${upload_fast_path}" body "${body}")
    endif()
    if(NOT body MATCHES "fastUploadImage")
        set(fast_upload_switch "            uint32_t lastY = dsay + ((totalPixels - 1u) / rrw);\n            switch (dpsm)")
        string(REPLACE "${fast_upload_switch}"
            "            uint32_t lastY = dsay + ((totalPixels - 1u) / rrw);\n            if (!drakengard::fastUploadImage(m_vram, data, dpsm, dbp, dbw, dsax, dsay, rrw, rrh))\n            switch (dpsm)"
            body "${body}")
    endif()
    if(NOT body MATCHES "gpuBridge[.]beforeUpload")
        message(FATAL_ERROR "Missing GS upload barrier")
    endif()
    string(SUBSTRING "${src}" 0 ${begin} prefix)
    math(EXPR end "${begin} + ${finish}")
    string(SUBSTRING "${src}" ${end} -1 suffix)
    set("${variable}" "${prefix}${body}${suffix}" PARENT_SCOPE)
endfunction()

function(drakengard_track_gpu_cpu_writes variable)
    set(src "${${variable}}")
    string(FIND "${src}" "gpuBridge.afterCpuWrite" tracked)
    if(tracked GREATER_EQUAL 0)
        return()
    endif()
    # Direct CPU writes leave the host page newer than the GPU mirror.
    string(REPLACE "    drakengard::gpuBridge.barrier(this, __func__);\n    drakengard::gsFrameReplayCapture.vramWrite(this);\n    WriteVramUnlocked(psm, base, bw, x, y, value);"
        "    drakengard::gpuBridge.barrier(this, __func__);\n    drakengard::gsFrameReplayCapture.vramWrite(this);\n    WriteVramUnlocked(psm, base, bw, x, y, value);\n    markClutPagesRect(psm, base, bw, x, y, 1u, 1u);\n    drakengard::gpuBridge.afterCpuWrite(this, base, bw, psm, x, y);"
        next "${src}")
    if(next STREQUAL src)
        message(FATAL_ERROR "Pinned GS WriteVram hook point changed")
    endif()
    set(src "${next}")
    string(REPLACE "    if (!data || sizeBytes == 0u || !m_vram || m_transferState.direction != 0u)\n        return;\n    if (m_transfer.trxreg.rrw == 0u || m_transfer.trxreg.rrh == 0u || m_transferState.totalPixels == 0u)\n        return;"
        "    if (!data || sizeBytes == 0u || !m_vram || m_transferState.direction != 0u)\n        return;\n    if (m_transfer.trxreg.rrw == 0u || m_transfer.trxreg.rrh == 0u || m_transferState.totalPixels == 0u)\n        return;\n    markClutPagesRect(m_transfer.bitbltbuf.dpsm, m_transfer.bitbltbuf.dbp,\n                      m_transfer.bitbltbuf.dbw, m_transfer.trxpos.dsax, m_transfer.trxpos.dsay,\n                      m_transfer.trxreg.rrw, m_transfer.trxreg.rrh);"
        next "${src}")
    if(next STREQUAL src)
        message(FATAL_ERROR "Pinned GS image upload validity point changed")
    endif()
    set(src "${next}")
    string(REPLACE "    m_transferState.copiedPixels = total;\n    m_transferState.direction = 3u;\n}\n\nvoid GSCpuBackend::PerformLocalToHostTransfer()"
        "    drakengard::gpuBridge.afterCpuLocalTransfer(this);\n    m_transferState.copiedPixels = total;\n    m_transferState.direction = 3u;\n}\n\nvoid GSCpuBackend::PerformLocalToHostTransfer()"
        next "${src}")
    if(next STREQUAL src)
        message(FATAL_ERROR "Pinned GS local transfer hook point changed")
    endif()
    set(src "${next}")
    string(REPLACE "    if (total == 0u)\n    {\n        m_transferState.direction = 3u;\n        return;\n    }\n\n    for (uint32_t pixel = 0; pixel < total; ++pixel)"
        "    if (total == 0u)\n    {\n        m_transferState.direction = 3u;\n        return;\n    }\n\n    markClutPagesRect(m_transfer.bitbltbuf.dpsm, m_transfer.bitbltbuf.dbp,\n                      m_transfer.bitbltbuf.dbw, m_transfer.trxpos.dsax, m_transfer.trxpos.dsay,\n                      rrw, rrh);\n    for (uint32_t pixel = 0; pixel < total; ++pixel)"
        next "${src}")
    if(next STREQUAL src)
        message(FATAL_ERROR "Pinned GS local transfer destination point changed")
    endif()
    set(src "${next}")
    string(REPLACE "        m_vram = vram;\n        m_vramSize = vramSize;\n        ResetUnlocked();"
        "        m_vram = vram;\n        m_vramSize = vramSize;\n        ResetUnlocked();\n        drakengard::gpuBridge.backingChanged(this);"
        next "${src}")
    if(next STREQUAL src)
        message(FATAL_ERROR "Pinned GS backing hook point changed")
    endif()
    set("${variable}" "${next}" PARENT_SCOPE)
endfunction()

function(drakengard_use_color_barrier variable method)
    set(src "${${variable}}")
    string(FIND "${src}" "void GSCpuBackend::${method}(" begin)
    if(begin LESS 0)
        message(FATAL_ERROR "Missing GS ${method} method")
    endif()
    string(SUBSTRING "${src}" ${begin} -1 tail)
    string(FIND "${tail}" "\n}\n" finish)
    if(finish LESS 0)
        message(FATAL_ERROR "Missing end of GS ${method} method")
    endif()
    string(SUBSTRING "${tail}" 0 ${finish} body)
    string(REPLACE "drakengard::gpuBridge.barrier(this, __func__);"
        "drakengard::gpuBridge.barrierColor(this, __func__);" body "${body}")
    if(NOT body MATCHES "gpuBridge[.]barrierColor[(]this, __func__[)]")
        message(FATAL_ERROR "Missing GS ${method} barrier")
    endif()
    string(SUBSTRING "${src}" 0 ${begin} prefix)
    math(EXPR end "${begin} + ${finish}")
    string(SUBSTRING "${src}" ${end} -1 suffix)
    set("${variable}" "${prefix}${body}${suffix}" PARENT_SCOPE)
endfunction()

function(drakengard_gpu_raster variable)
    set(src "${${variable}}")
    if(src MATCHES "gs_gpu_bridge[.]h")
        # Update diagnostic arguments in an already generated backend.
        string(REPLACE "drakengard::gpuBridge.barrier(this, __func__);\n    LoadClutUnlocked(tex0, texclut);"
            "drakengard::gpuBridge.beforeClut(this, tex0, texclut);\n    LoadClutUnlocked(tex0, texclut);" src "${src}")
        string(REPLACE "drakengard::gpuBridge.barrier(this);\n    LoadClutUnlocked(tex0, texclut);"
            "drakengard::gpuBridge.beforeClut(this, tex0, texclut);\n    LoadClutUnlocked(tex0, texclut);" src "${src}")
        string(REPLACE "gpuBridge.barrier(this)" "gpuBridge.barrier(this, __func__)" src "${src}")
        string(REPLACE [[gpuBridge.barrier(&cpu)]] [[gpuBridge.barrier(&cpu, "ReleaseCpuBacking")]] src "${src}")
        drakengard_track_gpu_upload(src)
        drakengard_track_gpu_cpu_writes(src)
        drakengard_use_color_barrier(src Flush)
        drakengard_use_color_barrier(src Sync)
        set("${variable}" "${src}" PARENT_SCOPE)
        return()
    endif()
    drakengard_replace_pinned(src "using namespace GSInternal;"
        "using namespace GSInternal;\n#include \"gs_gpu_bridge.h\"\n#include \"gs_gpu_progressive_present.h\"" "GPU raster bridge")

    drakengard_replace_pinned(src "    m_drawFifo.shutdown();"
        "    m_drawFifo.shutdown();\n    drakengard::gpuBridge.detach(this);" "release compute commands")
    # Publish queued GPU changes at all direct local-memory boundaries.
    # SubmitImmediate itself stays batched. The backend mutex protects both
    # m_vram and the ordering between software transfers and compute dispatch.
    set(lock "std::lock_guard<std::mutex> lock(m_mutex);")
    set(boundary "${lock}\n    drakengard::gpuBridge.barrier(this);")
    drakengard_replace_pinned(src "${lock}" "${boundary}" "GS local memory barriers")
    drakengard_replace_pinned(src "std::lock_guard lock(cpu.m_mutex);"
        "std::lock_guard lock(cpu.m_mutex);\n    drakengard::gpuBridge.barrier(&cpu);" "release GS backing")
    drakengard_replace_pinned(src "${boundary}\n    if (!m_vram || batch.vertexCount == 0u)"
        "${lock}\n    if (!m_vram || batch.vertexCount == 0u)" "batch contiguous draws")
    # A no-op palette load or a status query doesn't inspect GS memory.
    drakengard_replace_pinned(src "${boundary}\n    if (!m_vram || (!isFourBitIndexedPsm(tex0.psm)"
        "${lock}\n    if (!m_vram || (!isFourBitIndexedPsm(tex0.psm)" "skip no-op palette barrier")
    drakengard_replace_pinned(src "    LoadClutUnlocked(tex0, texclut);"
        "    drakengard::gpuBridge.barrier(this);\n    LoadClutUnlocked(tex0, texclut);" "sync real palette reads")
    drakengard_replace_pinned(src "${boundary}\n    GSTransferSnapshot result = m_transferState;"
        "${lock}\n    GSTransferSnapshot result = m_transferState;" "query pending transfer status")
    drakengard_replace_pinned(src "void GSCpuBackend::DrawPrimitive(const GSPrimitiveBatch &batch)\n{"
        "void GSCpuBackend::DrawPrimitive(const GSPrimitiveBatch &batch)\n{\n    drakengard::gpuBridge.cpuDraw();" "count reference draws")
    foreach(comment IN ITEMS "submit command buffers here." "wait on fences/readbacks here.")
        drakengard_replace_pinned(src "// CPU backend is immediate. GPU backends may ${comment}"
            "${boundary}" "synchronize GPU writes")
    endforeach()
    drakengard_replace_pinned(src "    if (const auto* sink = drakengard::GsTextureSnapshotScope::active)"
        [=[    if (drakengard::useGpuRaster()) {
        if (callerHooks) drakengard::caimVifTrace.draw(batch);
        const auto& state = batch.state;
        const auto& tex = state.context.tex0;
        const uint32_t* palette = nullptr;
        if (state.prim.tme && tex.psm >= 16 && tex.psm < 48)
            palette = ClutPaletteTable(state);
        drakengard::gpuBridge.submit(this, batch, m_vram, m_vramSize, [&](uint32_t i) {
            return LookupCLUT(state, uint8_t(i), tex.cpsm, tex.csm, tex.csa, tex.psm);
        }, palette);
        return;
    }
    if (const auto* sink = drakengard::GsTextureSnapshotScope::active)]=] "route guest draw before CPU paths")

    drakengard_replace_pinned(src "    const uint32_t x0 = context.scissor.x0;"
        [=[    if (drakengard::useGpuRaster()) {
        GSPrimitiveBatch clear{};
        clear.vertexCount = 2;
        clear.state.prim.type = GS_PRIM_SPRITE;
        clear.state.context.frame = context.frame;
        clear.state.context.scissor = context.scissor;
        clear.state.context.fba = context.fba;
        clear.state.context.zbuf.zmask = true;
        clear.state.context.test = 1u << 17;
        clear.vertices[0].x = float(context.scissor.x0);
        clear.vertices[0].y = float(context.scissor.y0);
        clear.vertices[1].x = float(context.scissor.x1) + 1.f;
        clear.vertices[1].y = float(context.scissor.y1) + 1.f;
        for (auto& vertex : clear.vertices) {
            vertex.r = uint8_t(rgba);
            vertex.g = uint8_t(rgba >> 8);
            vertex.b = uint8_t(rgba >> 16);
            vertex.a = uint8_t(rgba >> 24);
        }
        drakengard::gpuBridge.submit(this, clear, m_vram, m_vramSize, [](uint32_t){return 0u;});
        return true;
    }
    drakengard::gpuBridge.cpuDraw();
    const uint32_t x0 = context.scissor.x0;]=] "route GS framebuffer clear")
    # Remove barriers that only update metadata. Real CLUT reads retain the
    # barrier inserted immediately before LoadClutUnlocked above.
    foreach(method IN ITEMS GetTransferSnapshot LoadClutImmediate TextureFlushImmediate)
        string(FIND "${src}" "GSCpuBackend::${method}(" begin)
        if(begin LESS 0)
            message(FATAL_ERROR "Missing GS method ${method}")
        endif()
        string(SUBSTRING "${src}" ${begin} -1 tail)
        string(FIND "${tail}" "\n}" finish)
        if(finish LESS 0)
            message(FATAL_ERROR "Missing end of GS method ${method}")
        endif()
        string(SUBSTRING "${tail}" 0 ${finish} body)
        string(REPLACE "    drakengard::gpuBridge.barrier(this);\n" "" body "${body}")
        if(method STREQUAL "LoadClutImmediate")
            string(REPLACE "    LoadClutUnlocked(" "    drakengard::gpuBridge.beforeClut(this, tex0, texclut);\n    LoadClutUnlocked(" body "${body}")
            if(NOT body MATCHES "m_clutDirtyPages")
                string(REPLACE [=[    drakengard::gpuBridge.beforeClut(this, tex0, texclut);
    LoadClutUnlocked(tex0, texclut);
    drakengard::gsSnapshotCache.onClutLoad(this, m_clut);]=] [=[    const bool clutGpuRaster = drakengard::useGpuRaster();
    const bool clutCacheEligible = clutGpuRaster &&
        !drakengard::gsFrameReplayCapture.active() && !drakengard::GsTextureSnapshotScope::active &&
        !drakengard::gsFragmentProbe && !drakengard::caimVifTrace.capturesCurrentGifDraw() &&
        !drakengard::gsMetricPath();
    const std::array<uint32_t, 9> clutKey{tex0.psm, tex0.cpsm, tex0.csm, tex0.csa, tex0.cbp,
                                          tex0.cld, texclut.cbw, texclut.cou, texclut.cov};
    m_clutPaletteLoadKey = clutKey;
    // Source pages are a pure function of the key fields, so a key match reuses the cached pages.
    bool clutCacheHit = clutCacheEligible && m_clutCacheValid &&
        m_clutCacheKey == clutKey && (m_clutDirtyPages & m_clutCacheSourcePages).none() &&
        drakengard::gpuBridge.clutSourceCacheClean(this, m_clutCacheSourcePages,
                                                    m_clutCacheGpuGeneration);
    if (!clutCacheHit) {
        std::bitset<512> clutSourcePages;
        if (clutGpuRaster)
            clutSourcePages = drakengard::gpuBridge.clutSourcePages(
                tex0.csm, tex0.cbp, tex0.cpsm, texclut.cou, texclut.cov, texclut.cbw);
        const bool clutSourceChanged = drakengard::gpuBridge.beforeClut(
            this, tex0, texclut, clutGpuRaster ? &clutSourcePages : nullptr);
        clutCacheHit = clutCacheEligible && !clutSourceChanged && m_clutCacheValid &&
            m_clutCacheKey == clutKey && m_clutCacheSourcePages == clutSourcePages &&
            m_clutCacheGpuGeneration == drakengard::gpuBridge.publishGeneration() &&
            (m_clutDirtyPages & clutSourcePages).none();
        if (!clutCacheHit) {
            LoadClutUnlocked(tex0, texclut);
            m_clutDirtyPages &= ~clutSourcePages;
            if (clutCacheEligible) {
                m_clutCacheKey = clutKey;
                m_clutCacheSourcePages = clutSourcePages;
                m_clutCacheGpuGeneration = drakengard::gpuBridge.publishGeneration();
                m_clutCacheValid = true;
            } else m_clutCacheValid = false;
        }
    }
    static const bool clutProfile = [] {
        const char* value = std::getenv("DRAKENGARD_GS_CLUT_PROFILE");
        return value && value[0] == '1' && value[1] == '\0';
    }();
    if (clutProfile) {
        static std::mutex profileMutex;
        static uint64_t calls{}, hits{}, misses{}, loads{}, skipped{};
        std::lock_guard<std::mutex> profileLock(profileMutex);
        ++calls;
        if (clutCacheEligible) {
            if (clutCacheHit) ++hits;
            else ++misses;
        } else {
            ++skipped;
        }
        if (!clutCacheHit) ++loads;
        if (calls % 4096u == 0u) {
            std::cerr << "[gs-clut-cache] calls=" << calls << " eligible=" << (calls - skipped)
                      << " hits=" << hits << " misses=" << misses << " loads=" << loads
                      << " skipped=" << skipped << std::endl;
            calls = hits = misses = loads = skipped = 0;
        }
    }
    // Hit: palette unchanged since the stored epoch, so skip the 1KB palette compare.
    if (!(clutCacheHit && drakengard::gsSnapshotCache.onClutLoadKnown(this, m_clutCacheEpoch)))
        m_clutCacheEpoch = drakengard::gsSnapshotCache.onClutLoad(this, m_clut);]=] body "${body}")
            endif()
            if(NOT body MATCHES "m_clutDirtyPages")
                message(FATAL_ERROR "Pinned GS CLUT cache insertion point changed")
            endif()
        endif()
        string(SUBSTRING "${src}" 0 ${begin} prefix)
        math(EXPR end "${begin} + ${finish}")
        string(SUBSTRING "${src}" ${end} -1 suffix)
        set(src "${prefix}${body}${suffix}")
    endforeach()
    # Beginning a host upload only sets transfer registers. Local copies and
    # readbacks access VRAM immediately and must publish pending GPU writes.
    drakengard_replace_pinned(src
        "GSCpuBackend::BeginTransferImmediate(const GSTransferCommand &command)\n{\n    std::lock_guard<std::mutex> lock(m_mutex);\n    drakengard::gpuBridge.barrier(this);"
        "GSCpuBackend::BeginTransferImmediate(const GSTransferCommand &command)\n{\n    std::lock_guard<std::mutex> lock(m_mutex);\n    if (command.direction == 1u || command.direction == 2u) drakengard::gpuBridge.barrier(this);"
        "defer upload register synchronization")
    # Capture the actual GS method responsible for each publication.
    string(REPLACE "gpuBridge.barrier(this)" "gpuBridge.barrier(this, __func__)" src "${src}")
    string(REPLACE [[gpuBridge.barrier(&cpu)]] [[gpuBridge.barrier(&cpu, "ReleaseCpuBacking")]] src "${src}")
    drakengard_track_gpu_upload(src)
    drakengard_track_gpu_cpu_writes(src)
    drakengard_replace_pinned(src
        [=[void GSCpuBackend::Flush()
{
    DrainCpuCommands();
    std::lock_guard<std::mutex> lock(m_mutex);
    drakengard::gpuBridge.barrier(this, __func__);
}]=]
        [=[void GSCpuBackend::Flush()
{
    static const bool profile = [] {
        const char *value = std::getenv("DRAKENGARD_GS_FLUSH_PROFILE");
        return value && value[0] == '1' && value[1] == '\0';
    }();
    if (!profile)
    {
        DrainCpuCommands();
        std::lock_guard<std::mutex> lock(m_mutex);
        drakengard::gpuBridge.barrier(this, __func__);
        return;
    }

    using Clock = std::chrono::steady_clock;
    static std::mutex profileMutex;
    static uint64_t drainNs = 0;
    static uint64_t lockNs = 0;
    static uint64_t barrierNs = 0;
    static uint64_t calls = 0;

    const auto drainStart = Clock::now();
    DrainCpuCommands();
    const auto drainEnd = Clock::now();

    std::unique_lock<std::mutex> lock(m_mutex, std::defer_lock);
    const auto lockStart = Clock::now();
    lock.lock();
    const auto lockEnd = Clock::now();

    const auto barrierStart = Clock::now();
    drakengard::gpuBridge.barrier(this, __func__);
    const auto barrierEnd = Clock::now();
    lock.unlock();

    const auto drainElapsed = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(drainEnd - drainStart).count());
    const auto lockElapsed = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(lockEnd - lockStart).count());
    const auto barrierElapsed = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(barrierEnd - barrierStart).count());
    std::lock_guard<std::mutex> profileLock(profileMutex);
    drainNs += drainElapsed;
    lockNs += lockElapsed;
    barrierNs += barrierElapsed;
    if (++calls == 60u)
    {
        std::cerr << "[gs-flush-profile] calls=" << calls
                  << " drain_ms=" << (drainNs / 1e6)
                  << " lock_ms=" << (lockNs / 1e6)
                  << " barrier_ms=" << (barrierNs / 1e6)
                  << " total_ms=" << ((drainNs + lockNs + barrierNs) / 1e6) << '\n';
        drainNs = lockNs = barrierNs = calls = 0;
    }
}]=] "GS Flush timing profile")
    drakengard_use_color_barrier(src Flush)
    drakengard_use_color_barrier(src Sync)
    if(WIN32)
        string(APPEND src "\n#include \"gs_gpu_wgl.h\"\n")
    else()
        string(APPEND src "\n#include \"gs_gpu_glx.h\"\n")
    endif()
    string(FIND "${src}" "GSCpuBackend::SubmitImmediate(" submitImmediateBegin)
    if(submitImmediateBegin LESS 0)
        message(FATAL_ERROR "Missing GS SubmitImmediate method")
    endif()
    string(SUBSTRING "${src}" ${submitImmediateBegin} -1 submitImmediateTail)
    string(FIND "${submitImmediateTail}" "\n}\n" submitImmediateFinish)
    if(submitImmediateFinish LESS 0)
        message(FATAL_ERROR "Missing end of GS SubmitImmediate method")
    endif()
    string(SUBSTRING "${submitImmediateTail}" 0 ${submitImmediateFinish} submitImmediateBody)
    string(FIND "${submitImmediateBody}" "drakengard::gsFrameReplayCapture.draw(" drawCapturePos)
    string(FIND "${submitImmediateBody}" "if (drakengard::useGpuRaster()) {" gpuRasterPos)
    string(FIND "${submitImmediateBody}" "if (const auto* sink = drakengard::GsTextureSnapshotScope::active)" textureSinkPos)
    string(FIND "${submitImmediateBody}" "if (callerHooks) drakengard::caimVifTrace.draw(batch);" caimGpuPos)
    string(FIND "${submitImmediateBody}" "drakengard::gpuBridge.submit(this, batch" gpuSubmitPos)
    if(NOT (drawCapturePos GREATER_EQUAL 0 AND gpuRasterPos GREATER_EQUAL 0 AND textureSinkPos GREATER_EQUAL 0 AND drawCapturePos LESS gpuRasterPos AND gpuRasterPos LESS textureSinkPos))
        message(FATAL_ERROR "GS draw capture must run before the GPU raster early return")
    endif()
    if(NOT (caimGpuPos GREATER gpuRasterPos AND caimGpuPos LESS gpuSubmitPos AND gpuSubmitPos LESS textureSinkPos))
        message(FATAL_ERROR "Caim draw trace must run on the caller before GPU submission")
    endif()
    set("${variable}" "${src}" PARENT_SCOPE)
endfunction()

# Also support already configured builds of this exact revision.
if(CMAKE_SCRIPT_MODE_FILE AND DEFINED GS_BUILD)
    set(path "${GS_BUILD}/private_scanout_GsCpuBackend.cpp")
    file(READ "${path}" original)
    set(source "${original}")
    drakengard_gpu_raster(source)
    if(NOT source STREQUAL original)
        file(WRITE "${path}" "${source}")
    endif()
endif()
