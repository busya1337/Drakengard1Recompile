# Preserve the immutable vector zero register at the shared writeback boundary.
# FMAC normalization and flags happen before applyDest and remain untouched.
function(drakengard_prepare_micro_vf0 upstream_root output)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${upstream_root}/ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp")
    file(READ "${upstream_root}/ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp" source)
    string(FIND "${source}" "void VU1Interpreter::applyDest(" begin)
    string(FIND "${source}" "void VU1Interpreter::applyDestAcc(" end)
    if(begin LESS 0 OR end LESS begin)
        message(FATAL_ERROR "Pinned micro VU writeback boundaries changed")
    endif()
    math(EXPR length "${end}-${begin}")
    string(SUBSTRING "${source}" ${begin} ${length} body)
    string(SHA256 digest "${body}")
    if(NOT digest STREQUAL "91ab01e16a37608b4ae003d2559e270f67febce30d63ae5b72b9f052f77f1abb")
        message(FATAL_ERROR "Unreviewed micro VU destination writeback body")
    endif()
    set(anchor "void VU1Interpreter::applyDest(float *dst, const float *result, uint8_t dest)\n{")
    string(REPLACE "${anchor}" "${anchor}\n    if (dst == m_state.vf[0]) {\n        drakengard::observeMicroVf0Discard(m_state.pc,dest,result,[this](uint32_t lower) { return vfReadLanes(decodeLowerUsage(lower),0u); });\n        return;\n    }" prepared "${source}")
    if(prepared STREQUAL source)
        message(FATAL_ERROR "Pinned micro VU destination writeback changed")
    endif()
    set(anchor "    m_activeVuData = vuData;")
    string(REPLACE "${anchor}" "    const drakengard::NativePhaseTime timing(drakengard::vu1WallNanoseconds, m_unit == Unit::VU1);\n    const auto vifWork = drakengard::Vif1WorkTime::vuRun(m_unit == Unit::VU1, m_cycle);\n    drakengard::MicroVf0RunScope vf0Scope(static_cast<unsigned>(m_unit),vuCode,codeSize);\n${anchor}" next "${prepared}")
    if(next STREQUAL prepared)
        message(FATAL_ERROR "Pinned micro VU run entry changed")
    endif()
    set(prepared "${next}")
    include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/pinned_patch.cmake")
    drakengard_replace_pinned(prepared
        [=[    while (m_cycle < budgetEnd && !m_stopRequested)
    {
        commitReadyPipelines();]=]
        [=[    // Settle the current cycle once on entry. Every subsequent pair
    // reaches its boundary through advanceOneCycle(), which commits pipelines
    // before PATH1 can read the newly visible VU memory.
    if (m_cycle < budgetEnd && !m_stopRequested)
        commitReadyPipelines();
    while (m_cycle < budgetEnd && !m_stopRequested)
    {]=]
        "micro VU instruction boundary commit")
    drakengard_replace_pinned(prepared
        [=[        for (uint32_t reg = 1; reg < m_viReady.size(); ++reg)
        {
            if ((usage->viRead & (1u << reg)) != 0u)
                ready = std::max(ready, m_viReady[reg]);
        }]=]
        [=[        for (uint32_t reads = usage->viRead & 0xfffeu; reads != 0u; reads &= reads - 1u)
            ready = std::max(ready, m_viReady[std::countr_zero(reads)]);]=]
        "micro VU integer dependency reads")
    drakengard_replace_pinned(prepared
        [=[    for (uint32_t reg = 1; reg < m_viReady.size(); ++reg)
    {
        if ((decoded.lowerUsage.viWrite & (1u << reg)) != 0u)
            m_viReady[reg] = m_cycle + (decoded.lowerUsage.viLatency != 0u ? decoded.lowerUsage.viLatency : decoded.lowerUsage.latency);
    }]=]
        [=[    const auto viLatency = decoded.lowerUsage.viLatency != 0u
                               ? decoded.lowerUsage.viLatency : decoded.lowerUsage.latency;
    for (uint32_t writes = decoded.lowerUsage.viWrite & 0xfffeu; writes != 0u; writes &= writes - 1u)
        m_viReady[std::countr_zero(writes)] = m_cycle + viLatency;]=]
        "micro VU integer dependency writes")
    drakengard_replace_pinned(prepared
        [=[        uint8_t writtenVi = 0u;
        int32_t oldVi = 0;
        for (uint32_t reg = 1; reg < 16u; ++reg)
        {
            if ((decoded.lowerUsage.viWrite & (1u << reg)) != 0u)
            {
                writtenVi = static_cast<uint8_t>(reg);
                oldVi = m_state.vi[reg];
                break;
            }
        }]=]
        [=[        // VI0 is immutable. Preserve the first writable destination in mask order.
        const uint32_t viWrites = decoded.lowerUsage.viWrite & 0xfffeu;
        const auto writtenVi = static_cast<uint8_t>(viWrites ? std::countr_zero(viWrites) : 0u);
        const int32_t oldVi = writtenVi ? m_state.vi[writtenVi] : 0;]=]
        "micro VU integer writeback destination")
    set(anchor "execLower(decoded.lower, vuData, dataSize, gs, memory, decoded.upper);")
    string(REGEX MATCHALL "execLower\\(decoded[.]lower, vuData, dataSize, gs, memory, decoded[.]upper\\)" calls "${prepared}")
    list(LENGTH calls count)
    if(NOT count EQUAL 2)
        message(FATAL_ERROR "Pinned micro VU lower dispatch changed")
    endif()
    string(REPLACE "${anchor}" "{ drakengard::MicroVf0LowerScope vf0Phase; ${anchor} }" prepared "${prepared}")
    set(anchor "    if (m_activeMemory)\n        m_activeMemory->submitGifPacket(GifPathId::Path1, m_xgkick.packet.data(), m_xgkick.totalBytes);")
    string(REPLACE "${anchor}"
        "    const drakengard::NativePhaseTime timing(drakengard::xgkickWallNanoseconds);\n    drakengard::caimVifTrace.kick(m_state.pc,m_xgkick.sourceAddress,m_xgkick.packet.data(),m_xgkick.totalBytes);\n    drakengard::GsKickOfferScope kickOrigin(m_xgkick.packet.data(),m_xgkick.totalBytes,{true,m_state.pc,m_xgkick.sourceAddress,m_xgkick.totalBytes,m_xgkick.issueCycle,m_cycle});\n${anchor}"
        next "${prepared}")
    if(next STREQUAL prepared)
        message(FATAL_ERROR "Pinned XGKICK submit boundary changed")
    endif()
    drakengard_replace_pinned(next "    m_xgkick = {};\n    m_vfReady = {};"
        "    drakengard::resetVuKickProgress(m_xgkick);\n    m_vfReady = {};" "VU1 scheduler XGKICK reset")
    drakengard_replace_pinned(next "    m_xgkick = {};\n    m_xgkick.active = true;"
        "    drakengard::resetVuKickProgress(m_xgkick);\n    m_xgkick.active = true;" "VU1 XGKICK issue reset")
    drakengard_replace_pinned(next
        [=[        for (uint32_t i = 0; i < 16u; ++i)
        {
            const uint32_t source = (m_xgkick.sourceAddress + m_xgkick.copiedBytes + i) % m_activeVuDataSize;
            m_xgkick.packet[m_xgkick.copiedBytes + i] = m_activeVuData[source];
        }]=]
        [=[        drakengard::copyVuKickQword(m_xgkick.packet.data() + qwordOffset, m_activeVuData,
                                    m_activeVuDataSize, m_xgkick.sourceAddress + qwordOffset);]=]
        "VU1 XGKICK single-cycle qword read")
    if(ARGC GREATER 2)
        include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/vu_vf_write_slots.cmake")
        drakengard_prepare_vu_writeback_header("${upstream_root}" "${ARGV2}")
        drakengard_adapt_vf_write_slots(next)
        drakengard_adapt_pending_write_slots(next)
    endif()
    set(next "#include \"vu_xgkick.h\"\n#include <bit>\n#include \"caim_vif_trace.h\"\n#include \"vu_micro_vf0.h\"\n#include \"gs_path1_capture.h\"\n#include \"native_phase_time.h\"\n#include \"vif1_phase_time.h\"\n${next}")
    drakengard_adapt_vu_operand_normalizer(next)
    drakengard_adapt_vu_decode_profile(next)
    drakengard_adapt_vu_hot_profile(next)
    file(CONFIGURE OUTPUT "${output}" CONTENT "${next}" @ONLY)
endfunction()

function(drakengard_adapt_vu_hot_profile variable)
    set(source "${${variable}}")
    drakengard_replace_pinned(source
        "void VU1Interpreter::commitReadyPipelines()\n{"
        "void VU1Interpreter::commitReadyPipelines()\n{\n    const drakengard::VuHotScope hot(drakengard::VuHotPhase::Commit, m_unit == Unit::VU1);"
        "VU1 commit profiling")
    drakengard_replace_pinned(source
        "uint64_t VU1Interpreter::calculatePairReadyCycle(const DecodedInstructionPair &decoded) const\n{"
        "uint64_t VU1Interpreter::calculatePairReadyCycle(const DecodedInstructionPair &decoded) const\n{\n    const drakengard::VuHotScope hot(drakengard::VuHotPhase::Ready, m_unit == Unit::VU1);"
        "VU1 ready profiling")
    drakengard_replace_pinned(source
        "void VU1Interpreter::progressXgkick()\n{\n    if (!m_xgkick.active || !m_activeVuData || m_activeVuDataSize == 0u)\n        return;"
        "void VU1Interpreter::progressXgkick()\n{\n    if (!m_xgkick.active || !m_activeVuData || m_activeVuDataSize == 0u)\n        return;\n    const drakengard::VuHotScope hot(drakengard::VuHotPhase::Xgkick, m_unit == Unit::VU1);"
        "VU1 active XGKICK profiling")
    foreach(op Upper Lower)
        if(op STREQUAL "Upper")
            set(call "execUpper(decoded.upper);")
        else()
            set(call "execLower(decoded.lower, vuData, dataSize, gs, memory, decoded.upper);")
        endif()
        # Literal replacement preserves the existing lower dispatch scope.
        string(FIND "${source}" "${call}" found)
        if(found LESS 0)
            message(FATAL_ERROR "Pinned VU1 ${op} dispatch changed")
        endif()
        string(REPLACE "${call}" "{ const drakengard::VuHotScope hot(drakengard::VuHotPhase::${op}, m_unit == Unit::VU1); ${call} }" source "${source}")
    endforeach()
    set(${variable} "#include \"vu_hot_profile.h\"\n${source}" PARENT_SCOPE)
endfunction()

function(drakengard_adapt_vu_decode_profile variable)
    set(source "${${variable}}")
    drakengard_replace_pinned(source
        [=[    const uint32_t pairCount = std::min<uint32_t>(codeSize / 8u, kMaxDecodedPairs);
    for (uint32_t i = 0; i < pairCount; ++i)
        m_decodedCodeCache[i] = decodeInstructionPair(vuCode, i * 8u);]=]
        [=[    const uint32_t pairCount = std::min<uint32_t>(codeSize / 8u, kMaxDecodedPairs);
    drakengard::VuDecodeRebuildScope profile(m_unit == Unit::VU1 && drakengard::vuDecodeProfiling(), pairCount);
    if (profile.enabled)
    {
        const bool comparable = m_decodedCodeCacheValid && m_cachedVuCode == vuCode &&
            m_cachedMemory == memory && m_cachedCodeSize == codeSize;
        if (!comparable) profile.cold = pairCount;
        for (uint32_t i = 0; i < pairCount; ++i)
        {
            if (comparable && drakengard::vuPairChanged(vuCode + i * 8u,
                    m_decodedCodeCache[i].lower, m_decodedCodeCache[i].upper))
                ++profile.changed;
            m_decodedCodeCache[i] = decodeInstructionPair(vuCode, i * 8u);
        }
    }
    else
    {
        for (uint32_t i = 0; i < pairCount; ++i)
            m_decodedCodeCache[i] = decodeInstructionPair(vuCode, i * 8u);
    }]=] "VU1 decode rebuild profiling")
    set(${variable} "#include \"vu_decode_profile.h\"\n${source}" PARENT_SCOPE)
endfunction()

function(drakengard_adapt_vu_operand_normalizer variable)
    set(source "${${variable}}")
    drakengard_replace_pinned(source
        [=[float VU1Interpreter::normalizeOperand(float value) const
{
    uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    const uint32_t exponent = (bits >> 23) & 0xFFu;
    if (exponent == 0u)
    {
        bits &= 0x80000000u;
    }
    else if (exponent == 0xFFu)
    {
        bits = (bits & 0x80000000u) | 0x7F7FFFFFu;
    }
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}]=]
        [=[float VU1Interpreter::normalizeOperand(float value) const
{
    return drakengard::normalizeVuOperand(value);
}]=] "micro VU input bit normalization")
    set("${variable}" "#include \"vu_upper_operands.h\"\n${source}" PARENT_SCOPE)
endfunction()

function(drakengard_prepare_vu_upper upstream_root output)
    set(path "${upstream_root}/ps2xRuntime/src/lib/vu/ps2_vu1_upper.cpp")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
    file(READ "${path}" upper)
    drakengard_replace_pinned(upper
        [=[    float normalizedVs[4];
    float normalizedVt[4];
    float normalizedAcc[4];
    for (uint32_t component = 0; component < 4u; ++component)
    {
        normalizedVs[component] = normalizeOperand(m_state.vf[fs][component]);
        normalizedVt[component] = normalizeOperand(m_state.vf[ft][component]);
        normalizedAcc[component] = normalizeOperand(m_state.acc[component]);
    }
    const float *vs = normalizedVs;
    const float *vt = normalizedVt;
    const float *acc = normalizedAcc;
    const float q = normalizeOperand(m_state.q);
    const float i = normalizeOperand(m_state.i);]=]
        [=[    const drakengard::VuUpperLanes vs{m_state.vf[fs]}, vt{m_state.vf[ft]}, acc{m_state.acc};
    const drakengard::VuUpperScalar q{m_state.q}, i{m_state.i};]=]
        "upper VU normalized source registers")
    drakengard_replace_pinned(upper "broadcast(vt, op & 3)" "vt[op & 3]" "upper VU broadcast lane")
    drakengard_replace_pinned(upper "broadcast(vt, specialOp & 3)" "vt[specialOp & 3]" "special upper VU broadcast lane")
    file(CONFIGURE OUTPUT "${output}" CONTENT "#include \"vu_upper_operands.h\"\n${upper}" @ONLY)
endfunction()
