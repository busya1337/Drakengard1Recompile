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
    set(call "drakengard::gpuBridge.beforeUpload(this, m_transfer.bitbltbuf.dbp, m_transfer.bitbltbuf.dbw, m_transfer.bitbltbuf.dpsm, m_transfer.trxpos.dsax, m_transfer.trxpos.dsay, m_transfer.trxreg.rrw, m_transfer.trxreg.rrh);")
    string(REPLACE "drakengard::gpuBridge.barrier(this, __func__);" "${call}" body "${body}")
    string(REPLACE "drakengard::gpuBridge.barrier(this);" "${call}" body "${body}")
    if(NOT body MATCHES "gpuBridge[.]beforeUpload")
        message(FATAL_ERROR "Missing GS upload barrier")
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
        set("${variable}" "${src}" PARENT_SCOPE)
        return()
    endif()
    drakengard_replace_pinned(src "using namespace GSInternal;"
        "using namespace GSInternal;\n#include \"gs_gpu_bridge.h\"" "GPU raster bridge")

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
    drakengard_replace_pinned(src "    const auto snapshotTexture = [&](bool compact = false) {"
        [=[    if (drakengard::useGpuRaster()) {
        const auto& state = batch.state;
        const auto& tex = state.context.tex0;
        drakengard::gpuBridge.submit(this, batch, m_vram, m_vramSize, [&](uint32_t i) {
            return LookupCLUT(state, uint8_t(i), tex.cpsm, tex.csm, tex.csa, tex.psm);
        });
        return;
    }
    const auto snapshotTexture = [&](bool compact = false) {]=] "route guest draw before CPU paths")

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
    if(WIN32)
        string(APPEND src "\n#include \"gs_gpu_wgl.h\"\n")
    else()
        string(APPEND src "\n#include \"gs_gpu_glx.h\"\n")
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
