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
    drakengard_replace_pinned(source
        "uint32_t VU1Interpreter::calculateFmacProductSticky(uint8_t dest) const\n{\n"
        "uint32_t VU1Interpreter::calculateFmacProductSticky(uint8_t dest) const\n{\n    if (dest == 0u)\n        return 0u;\n"
        "micro VU empty FMAC sticky destination")
    drakengard_replace_pinned(source
        "void VU1Interpreter::applyFmacDest(float *dst, float *result, uint8_t dest)\n{\n"
        "void VU1Interpreter::applyFmacDest(float *dst, float *result, uint8_t dest)\n{\n    if (dest == 0u)\n        return;\n"
        "micro VU empty FMAC destination")
    drakengard_replace_pinned(source
        "void VU1Interpreter::applyFmacDestAcc(float *result, uint8_t dest)\n{\n"
        "void VU1Interpreter::applyFmacDestAcc(float *result, uint8_t dest)\n{\n    if (dest == 0u)\n        return;\n"
        "micro VU empty FMAC ACC destination")
    math(EXPR length "${end}-${begin}")
    string(SUBSTRING "${source}" ${begin} ${length} body)
    string(SHA256 digest "${body}")
    if(NOT digest STREQUAL "91ab01e16a37608b4ae003d2559e270f67febce30d63ae5b72b9f052f77f1abb")
        message(FATAL_ERROR "Unreviewed micro VU destination writeback body")
    endif()
    set(anchor "void VU1Interpreter::applyDest(float *dst, const float *result, uint8_t dest)\n{")
    string(REPLACE "${anchor}" "${anchor}\n    if (dst == m_state.vf[0]) {\n        drakengard::observeMicroVf0Discard(m_state.pc,dest,result,[this](uint32_t lower) { return vfReadLanes(decodeLowerUsage(lower),0u); });\n        return;\n    }\n    if (dest == 0u)\n        return;\n    if (dest == 0xFu) {\n        std::memcpy(dst, result, 16u);\n        return;\n    }" prepared "${source}")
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
        [=[        m_state.vf[0][0] = 0.0f;
        m_state.vf[0][1] = 0.0f;
        m_state.vf[0][2] = 0.0f;
        m_state.vf[0][3] = 1.0f;
]=]
        "" "micro VU redundant per-pair VF0 reset")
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
    if ((decoded.lowerUsage.viWrite & 0xfffeu) != 0u)
        m_dataReadyHighWater = std::max(m_dataReadyHighWater, m_cycle + viLatency);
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
        const auto writtenVi = execPlan.writtenVi;
        int32_t oldVi = 0;]=]
        "micro VU integer writeback destination")
    set(anchor "execLower(decoded.lower, vuData, dataSize, gs, memory, decoded.upper);")
    string(REGEX MATCHALL "execLower\\(decoded[.]lower, vuData, dataSize, gs, memory, decoded[.]upper\\)" calls "${prepared}")
    list(LENGTH calls count)
    if(NOT count EQUAL 2)
        message(FATAL_ERROR "Pinned micro VU lower dispatch changed")
    endif()
    string(REPLACE "${anchor}"
        "{ drakengard::MicroVf0LowerScope vf0Phase; if (writtenVi != 0u && (execPlan.flags & drakengard::VuPlanDelaysBranchVi) != 0u) oldVi = m_state.vi[writtenVi]; ${anchor} }"
        prepared "${prepared}")
    set(finish_xgkick_entry [=[void VU1Interpreter::finishXgkick()
{
    if (!m_xgkick.active)
        return;]=])
    drakengard_replace_pinned(prepared "${finish_xgkick_entry}"
        [=[void VU1Interpreter::finishXgkick()
{
    if (!m_xgkick.active)
        return;
    drakengard::vu1TraceOnPacket(m_xgkick.packet.data(), m_xgkick.totalBytes);
    if (m_activeMemory && m_unit == Unit::VU1 && drakengard::mtvuProducer) {
        drakengard::mtvuProducer->emit(m_xgkick.packet.data(), m_xgkick.totalBytes,
            {true,m_state.pc,m_xgkick.sourceAddress,m_xgkick.totalBytes,m_xgkick.issueCycle,m_cycle});
        m_xgkick.active = false;
        return;
    }]=]
        "VU1 worker XGKICK producer handoff")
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
    set(next "#include \"vu_xgkick.h\"\n#include \"vu1_trace.h\"\n#include \"mtvu_worker.h\"\n#include \"vu_exec_plan.h\"\n#include <bit>\n#include \"caim_vif_trace.h\"\n#include \"vu_micro_vf0.h\"\n#include \"gs_path1_capture.h\"\n#include \"native_phase_time.h\"\n#include \"vif1_phase_time.h\"\n${next}")
    drakengard_replace_pinned(next
        "            else if (format == 2u)\n                tagBytes += static_cast<uint64_t>(nloop) * 16u;"
        "            else if (format == 2u || format == 3u)\n                tagBytes += static_cast<uint64_t>(nloop) * 16u;"
        "micro VU XGKICK IMAGE2 size")
    drakengard_adapt_vu_operand_normalizer(next)
    drakengard_adapt_vu_decode_profile(next)
    drakengard_adapt_vu_hot_profile(next)
    drakengard_adapt_vu_lower_fast(next)
    drakengard_adapt_vu_exec_plan(next)
    drakengard_replace_pinned(next
        [=[void VU1Interpreter::advanceOneCycle()
{
    ++m_cycle;
    m_state.cycles = m_cycle;
    // LSU commits become visible at the cycle boundary before PATH1 consumes
    // its next qword from VU memory.
    commitReadyPipelines();
    progressXgkick();
}]=]
        [=[void VU1Interpreter::advanceOneCycle()
{
    ++m_cycle;
    m_state.cycles = m_cycle;
    const bool efuReady =
        ((m_efuSlots & 1u) != 0u && m_efu[0].readyCycle <= m_cycle) ||
        ((m_efuSlots & 2u) != 0u && m_efu[1].readyCycle <= m_cycle);
    if (!m_xgkick.active && m_xgkick.cycleCredit == 0u && !efuReady &&
        (!m_fdiv.valid || m_fdiv.readyCycle > m_cycle) &&
        (m_flagCount == 0u || m_flagPipeline[m_flagHead].readyCycle > m_cycle))
        return;
    // LSU commits become visible at the cycle boundary before PATH1 consumes
    // its next qword from VU memory.
    commitReadyPipelines();
    progressXgkick();
}]=] "micro VU idle cycle fast path")
    drakengard_replace_pinned(next
        [=[    if (!decoded.iBit)
        decoded.lowerUsage = decodeLowerUsage(decoded.lower);

    const uint8_t upperWriteReg = decoded.upperUsage.vfWrite.reg;]=]
        [=[    if (!decoded.iBit)
        decoded.lowerUsage = decodeLowerUsage(decoded.lower);

    const InstructionUsage &upperUsage = decoded.upperUsage;
    const InstructionUsage &lowerUsage = decoded.lowerUsage;
    decoded.lowerUsage.waitFlags = static_cast<uint8_t>(
        (lowerUsage.pipeline == PipelineFdiv ? 1u : 0u) |
        (lowerUsage.pipeline == PipelineEfu ? 2u : 0u) |
        (lowerUsage.pipeline == PipelineXgkick ? 4u : 0u) |
        (lowerUsage.waitQ ? 8u : 0u) | (lowerUsage.waitP ? 16u : 0u));
    decoded.upperUsage.waitFlags = static_cast<uint8_t>(
        (upperUsage.pipeline == PipelineFdiv ? 1u : 0u) |
        (upperUsage.pipeline == PipelineEfu ? 2u : 0u) |
        (upperUsage.pipeline == PipelineXgkick ? 4u : 0u) |
        (upperUsage.waitQ ? 8u : 0u) | (upperUsage.waitP ? 16u : 0u));
    const bool hasAnyDataRead =
        (upperUsage.vfReadCount | upperUsage.viRead | upperUsage.accRead |
         lowerUsage.vfReadCount | lowerUsage.viRead | lowerUsage.accRead) != 0u;
    decoded.readyFlags = static_cast<uint8_t>(
        (hasAnyDataRead ? 2u : 0u) |
        (!hasAnyDataRead && (upperUsage.waitFlags | lowerUsage.waitFlags) == 0u ? 1u : 0u));

    const uint8_t upperWriteReg = decoded.upperUsage.vfWrite.reg;]=]
        "micro VU no-wait decode flag")
    drakengard_replace_pinned(next
        [=[void VU1Interpreter::advanceTo(uint64_t targetCycle)
{
    while (m_cycle < targetCycle)
        advanceOneCycle();
}]=]
        [=[void VU1Interpreter::advanceTo(uint64_t targetCycle)
{
    // XGKICK transfers and pending cycle credits progress every cycle.
    if (m_xgkick.active || m_xgkick.cycleCredit != 0u || targetCycle == m_cycle + 1u)
    {
        while (m_cycle < targetCycle)
            advanceOneCycle();
        return;
    }
    while (m_cycle < targetCycle)
    {
        uint64_t next = targetCycle;
        bool readyNow = false;
        const auto consider = [&](uint64_t readyCycle) {
            if (readyCycle <= m_cycle)
                readyNow = true;
            else if (readyCycle < next)
                next = readyCycle;
        };
        // The FIFO head retires first; every entry uses the same latency.
        if (m_flagCount != 0u)
            consider(m_flagPipeline[m_flagHead].readyCycle);
        if (m_fdiv.valid)
            consider(m_fdiv.readyCycle);
        for (uint32_t slots = m_efuSlots; slots != 0u; slots &= slots - 1u)
            consider(m_efu[std::countr_zero(slots)].readyCycle);
        if (readyNow)
        {
            advanceOneCycle();
            continue;
        }
        m_cycle = next;
        m_state.cycles = m_cycle;
        commitReadyPipelines();
    }
}]=] "micro VU advanceTo idle cycle skip")
    drakengard_replace_pinned(next
        [=[    const uint64_t budgetEnd = m_cycle + maxCycles;
    bool programEnded = false;]=]
        [=[    const uint64_t budgetEnd = m_cycle + maxCycles;
    bool programEnded = false;
    // VU code cannot change during run; VIF/EE uploads occur only between runs.
    const DecodedInstructionPair *decodedCache = nullptr;
    uint32_t decodedCachePairs = 0;
    const bool profileVuOps = m_unit == Unit::VU1 && drakengard::vuHotProfiling();
    DecodedInstructionPair decodedFallback{};
    drakengard::PairExecPlan execPlanFallback{};
    if (memory &&
        ((m_unit == Unit::VU1 && vuCode == memory->getVU1Code()) ||
         (m_unit == Unit::VU0 && vuCode == memory->getVU0Code())) && codeSize >= 8u)
    {
        (void)getDecodedInstructionPairForPc(vuCode, codeSize, memory, 0u);
        if (m_decodedCodeCacheValid && m_cachedVuCode == vuCode &&
            m_cachedMemory == memory && m_cachedCodeSize == codeSize)
        {
            decodedCache = m_decodedCodeCache.data();
            const uint32_t pairCount = codeSize / 8u;
            decodedCachePairs = pairCount < kMaxDecodedPairs ? pairCount : kMaxDecodedPairs;
        }
    }]=] "micro VU run decoded-cache setup")
    drakengard_replace_pinned(next
        [=[        const DecodedInstructionPair decoded = getDecodedInstructionPairForPc(vuCode, codeSize, memory, m_state.pc);]=]
        [=[        const DecodedInstructionPair *decodedPtr = nullptr;
        const drakengard::PairExecPlan *execPlanPtr = nullptr;
        if (decodedCache != nullptr && (m_state.pc & 7u) == 0u && (m_state.pc >> 3) < decodedCachePairs)
        {
            decodedPtr = &decodedCache[m_state.pc >> 3];
            execPlanPtr = &m_execPlanCache[m_state.pc >> 3];
        }
        else
        {
            decodedFallback = getDecodedInstructionPairForPc(vuCode, codeSize, memory, m_state.pc);
            decodedPtr = &decodedFallback;
            execPlanFallback = drakengard::makePairExecPlan(
                decodedFallback.lower, decodedFallback.upper, decodedFallback.iBit,
                decodedFallback.upperVfShadowReg != 0u,
                decodedFallback.lowerUsage.delaysNextBranchRead,
                decodedFallback.lowerUsage.reserved || decodedFallback.upperUsage.reserved,
                decodedFallback.lowerUsage.viWrite,
                decodedFallback.eBit || decodedFallback.mBit || decodedFallback.dBit ||
                    decodedFallback.tBit || decodedFallback.upperUsage.waitFlags != 0u ||
                    decodedFallback.lowerUsage.waitFlags != 0u);
            execPlanPtr = &execPlanFallback;
        }
        const DecodedInstructionPair &decoded = *decodedPtr;
        const drakengard::PairExecPlan &execPlan = *execPlanPtr;]=]
        "micro VU decoded-cache hot lookup")
    drakengard_replace_pinned(next
        [=[            float immediate = 0.0f;
            std::memcpy(&immediate, &decoded.lower, sizeof(immediate));
            m_state.i = normalizeOperand(immediate);]=]
        [=[            const float immediate = std::bit_cast<float>(execPlan.immI);
            m_state.i = normalizeOperand(immediate);]=]
        "micro VU planned immediate")
    drakengard_replace_pinned(next
        "        uint64_t readyCycle = calculatePairReadyCycle(decoded);"
        [=[        const bool dependenciesReady = m_cycle >= m_dataReadyHighWater &&
                                       !m_fdiv.valid && m_efuSlots == 0u && !m_xgkick.active;
        uint64_t readyCycle = dependenciesReady || (decoded.readyFlags & 1u) != 0u
                                  ? m_cycle : calculatePairReadyCycle(decoded);]=]
        "micro VU no-pending-dependency fast path")
    drakengard_replace_pinned(next
        [=[        for (uint32_t index = 0; index < usage->vfReadCount; ++index)
        {
            const VfAccess &access = usage->vfRead[index];
            for (uint32_t component = 0; component < 4u; ++component)
            {
                if ((access.lanes & laneForComponent(component)) != 0u)
                    ready = std::max(ready, m_vfReady[access.reg][component]);
            }
        }]=]
        [=[        for (uint32_t index = 0; index < usage->vfReadCount; ++index)
        {
            const VfAccess &access = usage->vfRead[index];
            if (access.lanes == 0xFu)
                ready = std::max(ready, m_vfRegReady[access.reg]);
            else if (access.lanes != 0u)
            {
                for (uint32_t component = 0; component < 4u; ++component)
                    if ((access.lanes & laneForComponent(component)) != 0u)
                        ready = std::max(ready, m_vfReady[access.reg][component]);
            }
        }]=]
        "micro VU full-lane dependency reads")
    drakengard_replace_pinned(next
        [=[        for (uint32_t component = 0; component < 4u; ++component)
        {
            if ((usage->accRead & laneForComponent(component)) != 0u)
                ready = std::max(ready, m_accReady[component]);
        }]=]
        [=[        if (usage->accRead == 0xFu)
        {
            ready = std::max(ready, m_accRegReady);
        }
        else if (usage->accRead != 0u)
        {
            for (uint32_t component = 0; component < 4u; ++component)
                if ((usage->accRead & laneForComponent(component)) != 0u)
                    ready = std::max(ready, m_accReady[component]);
        }]=]
        "micro VU full-lane ACC dependency reads")
    drakengard_replace_pinned(next
        [=[        for (uint32_t component = 0; component < 4u; ++component)
        {
            if ((lowerWrite.lanes & laneForComponent(component)) != 0u)
                m_vfReady[lowerWrite.reg][component] = m_cycle + latency;
        }]=]
        [=[        if (lowerWrite.lanes == 0xFu)
        {
            m_vfReady[lowerWrite.reg][0] = m_cycle + latency;
            m_vfReady[lowerWrite.reg][1] = m_cycle + latency;
            m_vfReady[lowerWrite.reg][2] = m_cycle + latency;
            m_vfReady[lowerWrite.reg][3] = m_cycle + latency;
        }
        else
        {
            for (uint32_t component = 0; component < 4u; ++component)
                if ((lowerWrite.lanes & laneForComponent(component)) != 0u)
                    m_vfReady[lowerWrite.reg][component] = m_cycle + latency;
        }
        if (lowerWrite.lanes != 0u)
            m_dataReadyHighWater = std::max(m_dataReadyHighWater, m_cycle + latency);]=]
        "micro VU full-lane lower write readiness")
    drakengard_replace_pinned(next
        [=[        for (uint32_t component = 0; component < 4u; ++component)
        {
            if ((upperWrite.lanes & laneForComponent(component)) != 0u)
                m_vfReady[upperWrite.reg][component] = m_cycle + latency;
        }]=]
        [=[        if (upperWrite.lanes == 0xFu)
        {
            m_vfReady[upperWrite.reg][0] = m_cycle + latency;
            m_vfReady[upperWrite.reg][1] = m_cycle + latency;
            m_vfReady[upperWrite.reg][2] = m_cycle + latency;
            m_vfReady[upperWrite.reg][3] = m_cycle + latency;
        }
        else
        {
            for (uint32_t component = 0; component < 4u; ++component)
                if ((upperWrite.lanes & laneForComponent(component)) != 0u)
                    m_vfReady[upperWrite.reg][component] = m_cycle + latency;
        }
        if (upperWrite.lanes != 0u)
            m_dataReadyHighWater = std::max(m_dataReadyHighWater, m_cycle + latency);]=]
        "micro VU full-lane upper write readiness")
    drakengard_replace_pinned(next
        [=[    for (uint32_t component = 0; component < 4u; ++component)
    {
        if ((decoded.upperUsage.accWrite & laneForComponent(component)) != 0u)
            m_accReady[component] = m_cycle + kAccForwardLatency;
    }]=]
        [=[    if (decoded.upperUsage.accWrite == 0xFu)
    {
        m_accReady[0] = m_cycle + kAccForwardLatency;
        m_accReady[1] = m_cycle + kAccForwardLatency;
        m_accReady[2] = m_cycle + kAccForwardLatency;
        m_accReady[3] = m_cycle + kAccForwardLatency;
    }
    else
    {
        for (uint32_t component = 0; component < 4u; ++component)
            if ((decoded.upperUsage.accWrite & laneForComponent(component)) != 0u)
                m_accReady[component] = m_cycle + kAccForwardLatency;
    }
    if (decoded.upperUsage.accWrite != 0u)
        m_dataReadyHighWater = std::max(m_dataReadyHighWater, m_cycle + kAccForwardLatency);]=]
        "micro VU full-lane ACC write readiness")
    string(FIND "${next}" "        const VfAccess upperWrite = decoded.upperUsage.vfWrite;" writeBegin)
    string(FIND "${next}" "\n        if (decoded.iBit)" writeEnd)
    if(writeBegin LESS 0 OR writeEnd LESS writeBegin)
        message(FATAL_ERROR "Pinned micro VU run destination capture changed")
    endif()
    string(SUBSTRING "${next}" 0 ${writeBegin} writePrefix)
    string(SUBSTRING "${next}" ${writeEnd} -1 writeSuffix)
    set(next "${writePrefix}${writeSuffix}")
    drakengard_replace_pinned(next
        "        if (decoded.iBit)\n"
        "        if ((execPlan.flags & drakengard::VuPlanIBit) != 0u)\n"
        "micro VU planned immediate flag")

    string(FIND "${next}" "        if (hasUpperWrite)" writeBegin)
    string(FIND "${next}" "        markPairWrites(decoded);" writeEnd)
    if(writeBegin LESS 0 OR writeEnd LESS writeBegin)
        message(FATAL_ERROR "Pinned micro VU deferred destination writeback changed")
    endif()
    string(SUBSTRING "${next}" 0 ${writeBegin} writePrefix)
    string(SUBSTRING "${next}" ${writeEnd} -1 writeSuffix)
    set(next "${writePrefix}${writeSuffix}")
    drakengard_replace_pinned(next
        "        const bool dependenciesReady = m_cycle >= m_dataReadyHighWater &&"
        [=[        if ((execPlan.flags & drakengard::VuPlanFastLinear) != 0u &&
            !m_state.branchPending && !m_state.ebit && !m_state.haltAfterDelaySlot &&
            m_state.branchDelay == 0u && !m_viBranchBackupValid &&
            m_cycle >= m_dataReadyHighWater && m_flagCount == 0u && m_efuSlots == 0u &&
            !m_fdiv.valid && !m_xgkick.active && m_xgkick.cycleCredit == 0u)
        {
            if ((execPlan.flags & drakengard::VuPlanFastBlock) != 0u &&
                m_fastBlockLengthCache &&
#ifdef DRAKENGARD_VU_FAST_BLOCK_TEST
                drakengard::vuFastBlockTest::enabled &&
#endif
                decodedCache != nullptr && (m_state.pc & 7u) == 0u &&
                (m_state.pc >> 3) < decodedCachePairs)
            {
                const uint32_t blockIndex = m_state.pc >> 3;
                const uint32_t blockCount = static_cast<uint32_t>(
                    std::min<uint64_t>(m_fastBlockLengthCache[blockIndex], budgetEnd - m_cycle));
                if (blockCount > 1u)
                {
                    if (m_unit == Unit::VU1 && drakengard::vuDecodeProfiling())
                        drakengard::recordVuFastBlock(blockCount);
#ifdef DRAKENGARD_VU_FAST_BLOCK_TEST
                    ++drakengard::vuFastBlockTest::entries;
                    if (blockCount > drakengard::vuFastBlockTest::longest)
                        drakengard::vuFastBlockTest::longest = blockCount;
#endif
                    uint32_t blockPc = m_state.pc;
                    uint64_t blockCycle = m_cycle;
                    for (uint32_t pair = 0; pair < blockCount; ++pair)
                    {
                        const DecodedInstructionPair &blockDecoded = decodedCache[blockIndex + pair];
                        const drakengard::PairExecPlan &blockPlan = m_execPlanCache[blockIndex + pair];
                        m_state.pc = blockPc;
                        m_cycle = blockCycle;
                        if (blockPlan.upperOpId == drakengard::VuUpperOpId::Nop2ff)
                            m_currentUpperInstruction = blockDecoded.upper;
                        else if (profileVuOps)
                        {
                            const drakengard::VuHotScope hot(
                                drakengard::VuHotPhase::Upper, true, blockDecoded.upper);
                            (void)execUpperPlanned(blockDecoded.upper, blockPlan);
                        }
                        else
                            (void)execUpperPlanned(blockDecoded.upper, blockPlan);
                        if (blockPlan.lowerOpId != drakengard::VuLowerOpId::Nop)
                        {
                            drakengard::MicroVf0LowerScope vf0Phase;
                            if (profileVuOps)
                            {
                                const drakengard::VuHotScope hot(
                                    drakengard::VuHotPhase::Lower, true, blockDecoded.lower);
                                (void)execLowerPlanned(blockPlan, vuData, dataSize);
                            }
                            else
                                (void)execLowerPlanned(blockPlan, vuData, dataSize);
                        }
                        m_viBranchBackupValid = false;
                        markPairWrites(blockDecoded);
                        m_state.vi[0] = 0;
                        blockPc += 8u;
                        ++blockCycle;
                    }
                    m_state.pc = blockPc >= codeSize ? 0u : blockPc;
                    m_cycle = blockCycle;
                    m_state.cycles = m_cycle;
                    continue;
                }
            }
            if (execPlan.upperOpId == drakengard::VuUpperOpId::Nop2ff)
                m_currentUpperInstruction = decoded.upper;
            else if (profileVuOps)
            {
                const drakengard::VuHotScope hot(drakengard::VuHotPhase::Upper, true, decoded.upper);
                (void)execUpperPlanned(decoded.upper, execPlan);
            }
            else
                (void)execUpperPlanned(decoded.upper, execPlan);
            if (execPlan.lowerOpId != drakengard::VuLowerOpId::Nop)
            {
                drakengard::MicroVf0LowerScope vf0Phase;
                if (profileVuOps)
                {
                    const drakengard::VuHotScope hot(drakengard::VuHotPhase::Lower, true, decoded.lower);
                    (void)execLowerPlanned(execPlan, vuData, dataSize);
                }
                else
                    (void)execLowerPlanned(execPlan, vuData, dataSize);
            }

            m_viBranchBackupValid = false;
            markPairWrites(decoded);
            m_state.vi[0] = 0;
            uint32_t nextPc = m_state.pc + 8u;
            if (nextPc >= codeSize)
                nextPc = 0u;
            m_state.pc = nextPc;
            ++m_cycle;
            m_state.cycles = m_cycle;
            continue;
        }

        const bool dependenciesReady = m_cycle >= m_dataReadyHighWater &&]=]
        "micro VU planned linear-pair and superblock fast paths")
    drakengard_replace_pinned(next
        [=[            advanceTo(readyCycle);
            readyCycle = calculatePairReadyCycle(decoded);]=]
        [=[            const bool xgkickWasActive = m_xgkick.active;
            advanceTo(readyCycle);
            if (!xgkickWasActive)
                break;
            readyCycle = calculatePairReadyCycle(decoded);]=]
        "micro VU fixed readiness deadline")
    drakengard_adapt_vu_pipeline_masks(next)
    file(CONFIGURE OUTPUT "${output}" CONTENT "${next}" @ONLY)
endfunction()

function(drakengard_adapt_vu_pipeline_masks variable)
    set(source "${${variable}}")
    drakengard_replace_pinned(source
        [=[        long double exactResult = 0.0L;
        if (calculateFmacExactResult(component, exactResult))]=]
        [=[        const uint32_t bits = std::bit_cast<uint32_t>(result[component]);
        const uint32_t exponent = (bits >> 23) & 0xFFu;
        if (exponent >= 1u && exponent <= 253u)
        {
            laneFlags[component] = (bits & 0x80000000u) != 0u ? 0x2u : 0u;
            continue;
        }

        long double exactResult = 0.0L;
        if (calculateFmacExactResult(component, exactResult))]=]
        "micro VU normal FMAC flag fast path")
    drakengard_replace_pinned(source
        [=[uint32_t VU1Interpreter::calculateFmacProductSticky(uint8_t dest) const
{
    if (dest == 0u)
        return 0u;
    uint32_t extraSticky = 0u;
    const uint32_t upper = m_currentUpperInstruction;
    const uint8_t op = static_cast<uint8_t>(upper & 0x3Fu);
    const uint8_t special = op >= 0x3Cu ? static_cast<uint8_t>((upper & 3u) | ((upper >> 4) & 0x7Cu)) : 0xFFu;
    const bool productSum =
        (op >= 0x08u && op <= 0x0Fu) ||
        op == 0x21u || op == 0x23u || op == 0x25u || op == 0x27u ||
        op == 0x29u || op == 0x2Du || op == 0x2Eu ||
        (special >= 0x08u && special <= 0x0Fu) ||
        special == 0x21u || special == 0x23u || special == 0x25u ||
        special == 0x27u || special == 0x29u || special == 0x2Du;
    if (!productSum)
        return 0u;

    const uint8_t fs = FS(upper);
    const uint8_t ft = FT(upper);
    for (uint32_t component = 0; component < 4u; ++component)
    {
        if ((dest & laneForComponent(component)) == 0u)
            continue;
        static constexpr uint8_t crossLeft[4] = {1u, 2u, 0u, 3u};
        static constexpr uint8_t crossRight[4] = {2u, 0u, 1u, 3u};
        const uint8_t leftComponent = op == 0x2Eu ? crossLeft[component] : static_cast<uint8_t>(component);
        const float left = normalizeOperand(m_state.vf[fs][leftComponent]);
        float right = 0.0f;
        if ((op >= 0x08u && op <= 0x0Fu) || (special >= 0x08u && special <= 0x0Fu))
        {
            right = normalizeOperand(m_state.vf[ft][(op >= 0x08u && op <= 0x0Fu ? op : special) & 3u]);
        }
        else if (op == 0x21u || op == 0x25u || special == 0x21u || special == 0x25u)
        {
            right = normalizeOperand(m_state.q);
        }
        else if (op == 0x23u || op == 0x27u || special == 0x23u || special == 0x27u)
        {
            right = normalizeOperand(m_state.i);
        }
        else if (op == 0x2Eu)
        {
            right = normalizeOperand(m_state.vf[ft][crossRight[component]]);
        }
        else
        {
            right = normalizeOperand(m_state.vf[ft][component]);
        }

        float product = left * right;
        const long double exactProduct = static_cast<long double>(left) * static_cast<long double>(right);
        const uint8_t productFlags = normalizeFmacExactResult(product, exactProduct);
        // Product-sum instructions report Z/S/U/O from the add/subtract result
        // as current flags, while every product condition accumulates into the
        // corresponding sticky flag.
        extraSticky |= productFlags & 0xFu;
    }
    return extraSticky;
}]=]
        [=[uint32_t VU1Interpreter::calculateFmacProductSticky(uint8_t dest) const
{
    if (dest == 0u)
        return 0u;
    const uint32_t upper = m_currentUpperInstruction;
    const uint8_t encodedOp = static_cast<uint8_t>(upper & 0x3Fu);
    const bool isSpecial = encodedOp >= 0x3Cu;
    const uint8_t special = isSpecial ? static_cast<uint8_t>((upper & 3u) | ((upper >> 4) & 0x7Cu)) : 0xFFu;
    const uint8_t productOp = isSpecial ? special : encodedOp;
    const bool productSum =
        (productOp >= 0x08u && productOp <= 0x0Fu) ||
        productOp == 0x21u || productOp == 0x23u ||
        productOp == 0x25u || productOp == 0x27u ||
        productOp == 0x29u || productOp == 0x2Du ||
        (!isSpecial && productOp == 0x2Eu);
    if (!productSum)
        return 0u;

    const uint8_t fs = FS(upper);
    const uint8_t ft = FT(upper);
    const bool vectorBroadcast = productOp >= 0x08u && productOp <= 0x0Fu;
    const bool qProduct = productOp == 0x21u || productOp == 0x25u;
    const bool iProduct = productOp == 0x23u || productOp == 0x27u;
    const float scalarRight =
        vectorBroadcast ? normalizeOperand(m_state.vf[ft][productOp & 3u]) :
        qProduct ? normalizeOperand(m_state.q) :
        iProduct ? normalizeOperand(m_state.i) : 0.0f;
    const drakengard::VuUpperLanes left{m_state.vf[fs]};
    const drakengard::VuUpperLanes right{m_state.vf[ft]};
    static constexpr uint8_t crossLeft[4] = {1u, 2u, 0u, 3u};
    static constexpr uint8_t crossRight[4] = {2u, 0u, 1u, 3u};
    uint32_t extraSticky = 0u;
    for (uint32_t component = 0; component < 4u; ++component)
    {
        if ((dest & laneForComponent(component)) == 0u)
            continue;
        const uint8_t leftComponent =
            productOp == 0x2Eu ? crossLeft[component] : static_cast<uint8_t>(component);
        const double leftValue = static_cast<double>(left[leftComponent]);
        const double rightValue = static_cast<double>(
            vectorBroadcast || qProduct || iProduct ? scalarRight :
            right[productOp == 0x2Eu ? crossRight[component] : component]);
        // Two normalized finite 24-bit significands multiply exactly in binary64.
        const double exactProduct = leftValue * rightValue;
        const double magnitude = std::fabs(exactProduct);
        uint32_t flags = std::signbit(exactProduct) ? 0x2u : 0u;
        if (magnitude == 0.0)
            flags |= 0x1u;
        else if (magnitude < static_cast<double>(std::numeric_limits<float>::min()))
            flags |= 0x5u;
        else if (magnitude > static_cast<double>(std::numeric_limits<float>::max()))
            flags |= 0x8u;
        extraSticky |= flags;
    }
    return extraSticky;
}]=]
        "micro VU exact FMAC product sticky calculation")
    drakengard_replace_pinned(source
        [=[void VU1Interpreter::applyFmacDest(float *dst, float *result, uint8_t dest)
{
    if (dest == 0u)
        return;
    uint8_t laneFlags[4]{};
    normalizeFmacResult(result, dest, laneFlags);
    updateFmacFlags(laneFlags, dest, calculateFmacProductSticky(dest));
    applyDest(dst, result, dest);
}]=]
        [=[void VU1Interpreter::applyFmacDest(float *dst, float *result, uint8_t dest)
{
    if (dest == 0u)
        return;
    const uint32_t extraSticky = calculateFmacProductSticky(dest);

    if (dest == 0xFu)
    {
        uint32_t mac = 0u;
        uint32_t status = 0u;
        // Normal results need only sign flags; product sticky was calculated above.
        const auto normal = [](uint32_t bits) {
            const uint32_t exponent = (bits >> 23) & 0xFFu;
            return exponent >= 1u && exponent <= 253u;
        };
        const uint32_t xBits = std::bit_cast<uint32_t>(result[0]);
        const uint32_t yBits = std::bit_cast<uint32_t>(result[1]);
        const uint32_t zBits = std::bit_cast<uint32_t>(result[2]);
        const uint32_t wBits = std::bit_cast<uint32_t>(result[3]);
        const bool normalResultFastPath =
            normal(xBits) && normal(yBits) && normal(zBits) && normal(wBits);
        if (normalResultFastPath)
        {
            mac = ((xBits >> 31) << 7) | ((yBits >> 31) << 6) |
                  ((zBits >> 31) << 5) | ((wBits >> 31) << 4);
            status = mac != 0u ? 2u : 0u;
        }

        if (!normalResultFastPath) for (uint32_t component = 0; component < 4u; ++component)
        {
            const uint32_t bits = std::bit_cast<uint32_t>(result[component]);
            const uint32_t exponent = (bits >> 23) & 0xFFu;
            uint8_t flags = 0u;
            if (exponent >= 1u && exponent <= 253u)
                flags = (bits & 0x80000000u) != 0u ? 0x2u : 0u;
            else
            {
                long double exactResult = 0.0L;
                if (calculateFmacExactResult(component, exactResult))
                    flags = normalizeFmacExactResult(result[component], exactResult);
                else
                {
                    uint32_t resultFlags = 0u;
                    result[component] = normalizeResult(result[component], resultFlags);
                    flags = static_cast<uint8_t>(resultFlags);
                }
            }

            const uint8_t lane = laneForComponent(component);
            if ((flags & 0x1u) != 0u)
                mac |= lane;
            if ((flags & 0x2u) != 0u)
                mac |= static_cast<uint32_t>(lane) << 4;
            if ((flags & 0x4u) != 0u)
                mac |= static_cast<uint32_t>(lane) << 8;
            if ((flags & 0x8u) != 0u)
                mac |= static_cast<uint32_t>(lane) << 12;
            status |= flags;
        }

        const uint32_t slot = (m_flagHead + m_flagCount) & 7u;
        if (m_flagCount < kMaxFlagEntries)
        {
            FlagPipelineEntry &entry = m_flagPipeline[slot];
            entry = {};
            entry.valid = true;
            entry.issueCycle = m_cycle;
            entry.readyCycle = m_cycle + kFmacLatency;
            entry.mac = mac;
            entry.status = status;
            entry.extraSticky = extraSticky;
            entry.clip = 0u;
            entry.writesMac = true;
            entry.writesStatus = true;
            entry.writesSticky = false;
            entry.writesClip = false;
            ++m_flagCount;
        }
        else
            reportReservedInstruction(true, 0xFFFFFFFFu);

        if (dst == m_state.vf[0])
            drakengard::observeMicroVf0Discard(m_state.pc,dest,result,[this](uint32_t lower) { return vfReadLanes(decodeLowerUsage(lower),0u); });
        else
            std::memcpy(dst, result, 16u);
        return;
    }

    uint8_t laneFlags[4]{};
    normalizeFmacResult(result, dest, laneFlags);

    uint32_t mac = 0u;
    uint32_t status = 0u;
    for (uint32_t component = 0; component < 4u; ++component)
    {
        const uint8_t lane = laneForComponent(component);
        if ((dest & lane) == 0u)
            continue;

        const uint32_t flags = laneFlags[component];
        if ((flags & 0x1u) != 0u)
            mac |= lane;
        if ((flags & 0x2u) != 0u)
            mac |= static_cast<uint32_t>(lane) << 4;
        if ((flags & 0x4u) != 0u)
            mac |= static_cast<uint32_t>(lane) << 8;
        if ((flags & 0x8u) != 0u)
            mac |= static_cast<uint32_t>(lane) << 12;
        status |= flags;
    }

    const uint32_t slot = (m_flagHead + m_flagCount) & 7u;
    if (m_flagCount < kMaxFlagEntries)
    {
        FlagPipelineEntry &entry = m_flagPipeline[slot];
        entry = {};
        entry.valid = true;
        entry.issueCycle = m_cycle;
        entry.readyCycle = m_cycle + kFmacLatency;
        entry.mac = mac;
        entry.status = status;
        entry.extraSticky = extraSticky;
        entry.clip = 0u;
        entry.writesMac = true;
        entry.writesStatus = true;
        entry.writesSticky = false;
        entry.writesClip = false;
        ++m_flagCount;
    }
    else
        reportReservedInstruction(true, 0xFFFFFFFFu);

    applyDest(dst, result, dest);
}]=]
        "micro VU fused FMAC flags and writeback")
    drakengard_replace_pinned(source
        [=[void VU1Interpreter::applyFmacDestAcc(float *result, uint8_t dest)
{
    if (dest == 0u)
        return;
    uint8_t laneFlags[4]{};
    normalizeFmacResult(result, dest, laneFlags);
    updateFmacFlags(laneFlags, dest, calculateFmacProductSticky(dest));
    applyDestAcc(result, dest);
}]=]
        [=[void VU1Interpreter::applyFmacDestAcc(float *result, uint8_t dest)
{
    if (dest == 0u)
        return;
    applyFmacDest(m_state.acc, result, dest);
}]=]
        "micro VU FMAC ACC shared writeback")

    drakengard_replace_pinned(source
        "    m_flagPipeline = {};\n    m_fdiv = {};\n    m_efu = {};\n"
        "    m_flagPipeline = {};\n    m_flagHead = 0;\n    m_flagCount = 0;\n    m_fdiv = {};\n    m_efu = {};\n    m_efuSlots = 0;\n"
        "micro VU flag FIFO reset")
    drakengard_replace_pinned(source
        "    m_vfReady = {};\n    m_viReady = {};\n    m_accReady = {};\n"
        "    m_vfReady = {};\n    m_vfRegReady = {};\n    m_viReady = {};\n    m_accReady = {};\n    m_accRegReady = 0;\n"
        "micro VU full-register readiness reset")

    drakengard_replace_pinned(source
        [=[    FlagPipelineEntry *entry = nullptr;
    for (FlagPipelineEntry &candidate : m_flagPipeline)
    {
        if (!candidate.valid)
        {
            entry = &candidate;
            break;
        }
    }
    if (!entry)
    {
        reportReservedInstruction(true, 0xFFFFFFFFu);
        return;
    }

    *entry = {};
    entry->valid = true;
    entry->issueCycle = m_cycle;
    entry->readyCycle = m_cycle + kFmacLatency;
    entry->mac = mac;
    entry->status = status;
    entry->extraSticky = extraSticky;
    entry->writesMac = true;
    entry->writesStatus = true;]=]
        [=[    const uint32_t slot = (m_flagHead + m_flagCount) & 7u;
    if (m_flagCount < kMaxFlagEntries)
    {
        FlagPipelineEntry &entry = m_flagPipeline[slot];
        entry = {};
        entry.valid = true;
        entry.issueCycle = m_cycle;
        entry.readyCycle = m_cycle + kFmacLatency;
        entry.mac = mac;
        entry.status = status;
        entry.extraSticky = extraSticky;
        entry.clip = 0u;
        entry.writesMac = true;
        entry.writesStatus = true;
        entry.writesSticky = false;
        entry.writesClip = false;
        ++m_flagCount;
    }
    else
    {
        reportReservedInstruction(true, 0xFFFFFFFFu);
        return;
    }]=]
        "micro VU FMAC flag FIFO enqueue")
    drakengard_replace_pinned(source
        [=[    for (FlagPipelineEntry &entry : m_flagPipeline)
    {
        if (entry.valid && entry.issueCycle == m_cycle)
            entry.writesStatus = false;
    }

    for (FlagPipelineEntry &entry : m_flagPipeline)
    {
        if (!entry.valid)
        {
            entry = {};
            entry.valid = true;
            entry.issueCycle = m_cycle;
            entry.readyCycle = m_cycle + kFmacLatency;
            entry.status = static_cast<uint32_t>(immediate) & 0xFC0u;
            entry.writesSticky = true;
            return;
        }
    }
    reportReservedInstruction(false, 0xFFFFFFFEu);]=]
        [=[    for (uint32_t offset = 0; offset < m_flagCount; ++offset)
    {
        const uint32_t slot = (m_flagHead + m_flagCount - 1u - offset) & 7u;
        FlagPipelineEntry &entry = m_flagPipeline[slot];
        if (entry.issueCycle != m_cycle)
            break;
        if (entry.issueCycle == m_cycle)
            entry.writesStatus = false;
    }

    if (m_flagCount < kMaxFlagEntries)
    {
        const uint32_t slot = (m_flagHead + m_flagCount) & 7u;
        FlagPipelineEntry &entry = m_flagPipeline[slot];
        entry = {};
        entry.valid = true;
        entry.issueCycle = m_cycle;
        entry.readyCycle = m_cycle + kFmacLatency;
        entry.mac = 0u;
        entry.status = static_cast<uint32_t>(immediate) & 0xFC0u;
        entry.extraSticky = 0u;
        entry.clip = 0u;
        entry.writesMac = false;
        entry.writesStatus = false;
        entry.writesSticky = true;
        entry.writesClip = false;
        ++m_flagCount;
        return;
    }
    reportReservedInstruction(false, 0xFFFFFFFEu);]=]
        "micro VU FSSET flag FIFO enqueue")
    drakengard_replace_pinned(source
        [=[    for (FlagPipelineEntry &entry : m_flagPipeline)
    {
        if (!entry.valid)
        {
            entry = {};
            entry.valid = true;
            entry.issueCycle = m_cycle;
            entry.readyCycle = m_cycle + kFmacLatency;
            entry.clip = m_workingClip;
            entry.writesClip = true;
            return;
        }
    }
    reportReservedInstruction(true, 0xFFFFFFFDu);]=]
        [=[    if (m_flagCount < kMaxFlagEntries)
    {
        const uint32_t slot = (m_flagHead + m_flagCount) & 7u;
        FlagPipelineEntry &entry = m_flagPipeline[slot];
        entry = {};
        entry.valid = true;
        entry.issueCycle = m_cycle;
        entry.readyCycle = m_cycle + kFmacLatency;
        entry.mac = 0u;
        entry.status = 0u;
        entry.extraSticky = 0u;
        entry.clip = m_workingClip;
        entry.writesMac = false;
        entry.writesStatus = false;
        entry.writesSticky = false;
        entry.writesClip = true;
        ++m_flagCount;
        return;
    }
    reportReservedInstruction(true, 0xFFFFFFFDu);]=]
        "micro VU CLIP flag FIFO enqueue")
    drakengard_replace_pinned(source
        [=[    for (FlagPipelineEntry &entry : m_flagPipeline)
    {
        if (entry.valid && entry.issueCycle == m_cycle)
            entry.writesClip = false;
    }
    for (FlagPipelineEntry &entry : m_flagPipeline)
    {
        if (!entry.valid)
        {
            entry = {};
            entry.valid = true;
            entry.issueCycle = m_cycle;
            entry.readyCycle = m_cycle + kFmacLatency;
            entry.clip = m_workingClip;
            entry.writesClip = true;
            return;
        }
    }
    reportReservedInstruction(false, 0xFFFFFFFAu);]=]
        [=[    for (uint32_t offset = 0; offset < m_flagCount; ++offset)
    {
        const uint32_t slot = (m_flagHead + m_flagCount - 1u - offset) & 7u;
        FlagPipelineEntry &entry = m_flagPipeline[slot];
        if (entry.issueCycle != m_cycle)
            break;
        if (entry.issueCycle == m_cycle)
            entry.writesClip = false;
    }
    if (m_flagCount < kMaxFlagEntries)
    {
        const uint32_t slot = (m_flagHead + m_flagCount) & 7u;
        FlagPipelineEntry &entry = m_flagPipeline[slot];
        entry = {};
        entry.valid = true;
        entry.issueCycle = m_cycle;
        entry.readyCycle = m_cycle + kFmacLatency;
        entry.mac = 0u;
        entry.status = 0u;
        entry.extraSticky = 0u;
        entry.clip = m_workingClip;
        entry.writesMac = false;
        entry.writesStatus = false;
        entry.writesSticky = false;
        entry.writesClip = true;
        ++m_flagCount;
        return;
    }
    reportReservedInstruction(false, 0xFFFFFFFAu);]=]
        "micro VU FCSET flag FIFO enqueue")
    drakengard_replace_pinned(source
        [=[    for (ScalarPipelineEntry &entry : m_efu)
    {
        if (!entry.valid)
        {
            entry.valid = true;
            entry.readyCycle = m_cycle + latency;
            entry.value = value;
            // EFU throughput is one cycle shorter than result visibility.
            m_efuResourceReady = m_cycle + (latency > 0u ? latency - 1u : 0u);
            return;
        }
    }
    reportReservedInstruction(false, 0xFFFFFFF9u);]=]
        [=[    const uint8_t freeSlots = static_cast<uint8_t>(~m_efuSlots) & 0x3u;
    if (freeSlots != 0u)
    {
        const uint32_t slot = std::countr_zero(freeSlots);
        ScalarPipelineEntry &entry = m_efu[slot];
        m_efuSlots |= static_cast<uint8_t>(1u << slot);
        entry.valid = true;
        entry.readyCycle = m_cycle + latency;
        entry.value = value;
        // EFU throughput is one cycle shorter than result visibility.
        m_efuResourceReady = m_cycle + (latency > 0u ? latency - 1u : 0u);
        return;
    }
    reportReservedInstruction(false, 0xFFFFFFF9u);]=]
        "micro VU EFU slot enqueue")
    drakengard_replace_pinned(source
        "    const drakengard::VuHotScope hot(drakengard::VuHotPhase::Commit, m_unit == Unit::VU1);\n"
        [=[    const drakengard::VuHotScope hot(drakengard::VuHotPhase::Commit, m_unit == Unit::VU1);
    const bool efuReady =
        ((m_efuSlots & 1u) != 0u && m_efu[0].readyCycle <= m_cycle) ||
        ((m_efuSlots & 2u) != 0u && m_efu[1].readyCycle <= m_cycle);
    if (!efuReady && (!m_fdiv.valid || m_fdiv.readyCycle > m_cycle) &&
        (m_flagCount == 0u || m_flagPipeline[m_flagHead].readyCycle > m_cycle))
        return;
]=]
        "micro VU idle pipeline commit gate")
    drakengard_replace_pinned(source
        [=[    for (FlagPipelineEntry &entry : m_flagPipeline)
    {
        if (!entry.valid || entry.readyCycle > m_cycle)
            continue;

        if (entry.writesMac)
            m_state.mac = entry.mac;
        if (entry.writesStatus)
        {
            const uint32_t current = entry.status & 0xFu;
            m_state.status = (m_state.status & 0xFF0u) | current | ((current | entry.extraSticky) << 6);
        }
        if (entry.writesSticky)
        {
            m_state.status = (m_state.status & 0x03Fu) | (entry.status & 0xFC0u);
        }
        if (entry.writesClip)
            m_state.clip = entry.clip;
        entry = {};
    }]=]
        [=[    if (m_flagCount == 1u)
    {
        FlagPipelineEntry &entry = m_flagPipeline[m_flagHead];
        if (entry.readyCycle <= m_cycle)
        {
            if (entry.writesMac)
                m_state.mac = entry.mac;
            if (entry.writesStatus)
            {
                const uint32_t current = entry.status & 0xFu;
                m_state.status = (m_state.status & 0xFF0u) | current | ((current | entry.extraSticky) << 6);
            }
            if (entry.writesSticky)
                m_state.status = (m_state.status & 0x03Fu) | (entry.status & 0xFC0u);
            if (entry.writesClip)
                m_state.clip = entry.clip;
            entry = {};
            m_flagHead = static_cast<uint8_t>((m_flagHead + 1u) & 7u);
            m_flagCount = 0u;
        }
    }
    else while (m_flagCount != 0u)
    {
        FlagPipelineEntry &entry = m_flagPipeline[m_flagHead];
        if (entry.readyCycle > m_cycle)
            break;

        if (entry.writesMac)
            m_state.mac = entry.mac;
        if (entry.writesStatus)
        {
            const uint32_t current = entry.status & 0xFu;
            m_state.status = (m_state.status & 0xFF0u) | current | ((current | entry.extraSticky) << 6);
        }
        if (entry.writesSticky)
        {
            m_state.status = (m_state.status & 0x03Fu) | (entry.status & 0xFC0u);
        }
        if (entry.writesClip)
            m_state.clip = entry.clip;
        entry = {};
        m_flagHead = static_cast<uint8_t>((m_flagHead + 1u) & 7u);
        --m_flagCount;
    }]=]
        "micro VU flag FIFO retirement")
    drakengard_replace_pinned(source
        [=[    for (ScalarPipelineEntry &entry : m_efu)
    {
        if (entry.valid && entry.readyCycle <= m_cycle)
        {
            m_state.p = entry.value;
            entry = {};
        }
    }]=]
        [=[    for (uint32_t slots = m_efuSlots; slots != 0u; slots &= slots - 1u)
    {
        const uint32_t slot = std::countr_zero(slots);
        ScalarPipelineEntry &entry = m_efu[slot];
        if (entry.readyCycle <= m_cycle)
        {
            m_state.p = entry.value;
            m_efuSlots &= static_cast<uint8_t>(~(1u << slot));
        }
    }]=]
        "micro VU EFU slot retirement")
    drakengard_replace_pinned(source
        [=[        for (const ScalarPipelineEntry &entry : m_efu)
            if (entry.valid)
                ready = std::max(ready, entry.readyCycle);]=]
        [=[        for (uint32_t slots = m_efuSlots; slots != 0u; slots &= slots - 1u)
            ready = std::max(ready, m_efu[std::countr_zero(slots)].readyCycle);]=]
        "micro VU pending EFU dependency slots")
    drakengard_replace_pinned(source
        [=[        if (lowerWrite.lanes == 0xFu)
        {
            m_vfReady[lowerWrite.reg][0] = m_cycle + latency;
            m_vfReady[lowerWrite.reg][1] = m_cycle + latency;
            m_vfReady[lowerWrite.reg][2] = m_cycle + latency;
            m_vfReady[lowerWrite.reg][3] = m_cycle + latency;
        }
        else
        {
            for (uint32_t component = 0; component < 4u; ++component)
                if ((lowerWrite.lanes & laneForComponent(component)) != 0u)
                    m_vfReady[lowerWrite.reg][component] = m_cycle + latency;
        }]=]
        [=[        if (lowerWrite.lanes == 0xFu)
        {
            m_vfReady[lowerWrite.reg][0] = m_cycle + latency;
            m_vfReady[lowerWrite.reg][1] = m_cycle + latency;
            m_vfReady[lowerWrite.reg][2] = m_cycle + latency;
            m_vfReady[lowerWrite.reg][3] = m_cycle + latency;
            m_vfRegReady[lowerWrite.reg] = m_cycle + latency;
        }
        else
        {
            for (uint32_t component = 0; component < 4u; ++component)
                if ((lowerWrite.lanes & laneForComponent(component)) != 0u)
                    m_vfReady[lowerWrite.reg][component] = m_cycle + latency;
            m_vfRegReady[lowerWrite.reg] = std::max(std::max(m_vfReady[lowerWrite.reg][0], m_vfReady[lowerWrite.reg][1]),
                                                     std::max(m_vfReady[lowerWrite.reg][2], m_vfReady[lowerWrite.reg][3]));
        }]=]
        "micro VU lower full-register readiness")
    drakengard_replace_pinned(source
        [=[        if (upperWrite.lanes == 0xFu)
        {
            m_vfReady[upperWrite.reg][0] = m_cycle + latency;
            m_vfReady[upperWrite.reg][1] = m_cycle + latency;
            m_vfReady[upperWrite.reg][2] = m_cycle + latency;
            m_vfReady[upperWrite.reg][3] = m_cycle + latency;
        }
        else
        {
            for (uint32_t component = 0; component < 4u; ++component)
                if ((upperWrite.lanes & laneForComponent(component)) != 0u)
                    m_vfReady[upperWrite.reg][component] = m_cycle + latency;
        }]=]
        [=[        if (upperWrite.lanes == 0xFu)
        {
            m_vfReady[upperWrite.reg][0] = m_cycle + latency;
            m_vfReady[upperWrite.reg][1] = m_cycle + latency;
            m_vfReady[upperWrite.reg][2] = m_cycle + latency;
            m_vfReady[upperWrite.reg][3] = m_cycle + latency;
            m_vfRegReady[upperWrite.reg] = m_cycle + latency;
        }
        else
        {
            for (uint32_t component = 0; component < 4u; ++component)
                if ((upperWrite.lanes & laneForComponent(component)) != 0u)
                    m_vfReady[upperWrite.reg][component] = m_cycle + latency;
            m_vfRegReady[upperWrite.reg] = std::max(std::max(m_vfReady[upperWrite.reg][0], m_vfReady[upperWrite.reg][1]),
                                                     std::max(m_vfReady[upperWrite.reg][2], m_vfReady[upperWrite.reg][3]));
        }]=]
        "micro VU upper full-register readiness")
    drakengard_replace_pinned(source
        [=[    if (decoded.upperUsage.accWrite == 0xFu)
    {
        m_accReady[0] = m_cycle + kAccForwardLatency;
        m_accReady[1] = m_cycle + kAccForwardLatency;
        m_accReady[2] = m_cycle + kAccForwardLatency;
        m_accReady[3] = m_cycle + kAccForwardLatency;
    }
    else
    {
        for (uint32_t component = 0; component < 4u; ++component)
            if ((decoded.upperUsage.accWrite & laneForComponent(component)) != 0u)
                m_accReady[component] = m_cycle + kAccForwardLatency;
    }]=]
        [=[    if (decoded.upperUsage.accWrite == 0xFu)
    {
        m_accReady[0] = m_cycle + kAccForwardLatency;
        m_accReady[1] = m_cycle + kAccForwardLatency;
        m_accReady[2] = m_cycle + kAccForwardLatency;
        m_accReady[3] = m_cycle + kAccForwardLatency;
        m_accRegReady = m_cycle + kAccForwardLatency;
    }
    else if (decoded.upperUsage.accWrite != 0u)
    {
        for (uint32_t component = 0; component < 4u; ++component)
            if ((decoded.upperUsage.accWrite & laneForComponent(component)) != 0u)
                m_accReady[component] = m_cycle + kAccForwardLatency;
        m_accRegReady = std::max(std::max(m_accReady[0], m_accReady[1]),
                                 std::max(m_accReady[2], m_accReady[3]));
    }]=]
        "micro VU full-register ACC readiness")
    drakengard_replace_pinned(source
        [=[    if ((decoded.lowerUsage.viWrite & 0xfffeu) != 0u)
        m_dataReadyHighWater = std::max(m_dataReadyHighWater, m_cycle + viLatency);
    for (uint32_t writes = decoded.lowerUsage.viWrite & 0xfffeu; writes != 0u; writes &= writes - 1u)
        m_viReady[std::countr_zero(writes)] = m_cycle + viLatency;]=]
        [=[    uint32_t viWrites = decoded.lowerUsage.viWrite & 0xfffeu;
    if (viWrites != 0u)
    {
        m_dataReadyHighWater = std::max(m_dataReadyHighWater, m_cycle + viLatency);
        m_viReady[std::countr_zero(viWrites)] = m_cycle + viLatency;
        viWrites &= viWrites - 1u;
        for (; viWrites != 0u; viWrites &= viWrites - 1u)
            m_viReady[std::countr_zero(viWrites)] = m_cycle + viLatency;
    }]=]
        "micro VU common integer dependency writes")
    string(FIND "${source}" "uint64_t VU1Interpreter::calculatePairReadyCycle(const DecodedInstructionPair &decoded) const" readyBegin)
    string(FIND "${source}" "\nvoid VU1Interpreter::markPairWrites" readyEnd)
    if(readyBegin LESS 0 OR readyEnd LESS readyBegin)
        message(FATAL_ERROR "Pinned micro VU pair readiness function changed")
    endif()
    string(SUBSTRING "${source}" 0 ${readyBegin} readyPrefix)
    string(SUBSTRING "${source}" ${readyEnd} -1 readySuffix)
    set(source "${readyPrefix}uint64_t VU1Interpreter::calculatePairReadyCycle(const DecodedInstructionPair &decoded) const
{
    const drakengard::VuHotScope hot(drakengard::VuHotPhase::Ready, m_unit == Unit::VU1);
    uint64_t ready = m_cycle;
    const auto processVfRead = [&](const VfAccess &access) {
        if (access.lanes == 0xFu)
            ready = std::max(ready, m_vfRegReady[access.reg]);
        else if (access.lanes != 0u)
        {
            for (uint32_t component = 0; component < 4u; ++component)
                if ((access.lanes & laneForComponent(component)) != 0u)
                    ready = std::max(ready, m_vfReady[access.reg][component]);
        }
    };
    const auto processUsage = [&](const InstructionUsage &usage) {
        if ((usage.vfReadCount | usage.viRead | usage.accRead) == 0u)
            return;
        switch (usage.vfReadCount)
        {
        case 0:
            break;
        case 1:
            processVfRead(usage.vfRead[0]);
            break;
        case 2:
            processVfRead(usage.vfRead[0]);
            processVfRead(usage.vfRead[1]);
            break;
        default:
            for (uint32_t index = 0; index < usage.vfReadCount; ++index)
                processVfRead(usage.vfRead[index]);
            break;
        }
        for (uint32_t reads = usage.viRead & 0xfffeu; reads != 0u; reads &= reads - 1u)
            ready = std::max(ready, m_viReady[std::countr_zero(reads)]);
        if (usage.accRead == 0xFu)
            ready = std::max(ready, m_accRegReady);
        else if (usage.accRead != 0u)
        {
            for (uint32_t component = 0; component < 4u; ++component)
                if ((usage.accRead & laneForComponent(component)) != 0u)
                    ready = std::max(ready, m_accReady[component]);
        }
    };
    if ((decoded.readyFlags & 2u) != 0u)
    {
        processUsage(decoded.upperUsage);
        processUsage(decoded.lowerUsage);
    }
    const uint8_t waitFlags = decoded.upperUsage.waitFlags | decoded.lowerUsage.waitFlags;
    if (waitFlags != 0u)
    {
        if ((waitFlags & 0x9u) != 0u && m_fdiv.valid)
            ready = std::max(ready, m_fdiv.readyCycle);
        if ((waitFlags & 0x2u) != 0u)
            ready = std::max(ready, m_efuResourceReady);
        if ((waitFlags & 0x10u) != 0u)
        {
            for (uint32_t slots = m_efuSlots; slots != 0u; slots &= slots - 1u)
                ready = std::max(ready, m_efu[std::countr_zero(slots)].readyCycle);
        }
        if ((waitFlags & 0x4u) != 0u && m_xgkick.active)
            ready = std::max(ready, m_cycle + 1u);
    }
    return ready;
}
${readySuffix}")
    drakengard_replace_pinned(source
        "    if ((decoded.readyFlags & 2u) != 0u)\n"
        "    if (m_cycle < m_dataReadyHighWater && (decoded.readyFlags & 2u) != 0u)\n"
        "VU1 dependency scan only while pending")
    set(${variable} "${source}" PARENT_SCOPE)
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
        # NOP fast paths skip both the call and the hot scope. The scope is
        # created only around real execution, so NOPs leave no profile sample.
        if(op STREQUAL "Upper")
            set(call "execUpper(decoded.upper);")
            set(expected 3)
            # Special 0x2f returns without arithmetic or writeback. Preserve
            # execUpper's instruction latch and all surrounding scheduling.
            set(dispatch "if (execPlan.upperOpId == drakengard::VuUpperOpId::Nop2ff)\n                m_currentUpperInstruction = decoded.upper;\n            else\n            {\n                const drakengard::VuHotScope hot(drakengard::VuHotPhase::Upper, m_unit == Unit::VU1, decoded.upper);\n                if (!execUpperPlanned(decoded.upper, execPlan)) ${call}\n            }")
        else()
            set(call "execLower(decoded.lower, vuData, dataSize, gs, memory, decoded.upper);")
            set(expected 2)
            # Lower NOPs (0 and 0x8000033c) return immediately in execLower.
            set(dispatch "if (execPlan.lowerOpId != drakengard::VuLowerOpId::Nop)\n            {\n                const drakengard::VuHotScope hot(drakengard::VuHotPhase::Lower, m_unit == Unit::VU1, decoded.lower);\n                if (!execLowerPlanned(execPlan, vuData, dataSize)) ${call}\n            }")
        endif()
        # Literal replacement preserves the existing lower dispatch scope.
        string(FIND "${source}" "${call}" found)
        if(found LESS 0)
            message(FATAL_ERROR "Pinned VU1 ${op} dispatch changed")
        endif()
        string(REPLACE "${call}" "__DRK_VU_DISPATCH__" counted "${source}")
        string(REGEX MATCHALL "__DRK_VU_DISPATCH__" matches "${counted}")
        list(LENGTH matches count)
        if(NOT count EQUAL expected)
            message(FATAL_ERROR "Pinned VU1 ${op} dispatch count changed")
        endif()
        string(REPLACE "${call}" "${dispatch}" source "${source}")
    endforeach()
    set(${variable} "#include \"vu_hot_profile.h\"\n${source}" PARENT_SCOPE)
endfunction()

function(drakengard_adapt_vu_lower_fast variable)
    set(source "${${variable}}")
    drakengard_replace_pinned(source
        "void VU1Interpreter::run(uint8_t *vuCode, uint32_t codeSize,"
        [=[bool VU1Interpreter::execLowerFast(uint32_t instr, uint8_t *vuData, uint32_t dataSize)
{
    const uint8_t opHi = (instr >> 25) & 0x7Fu;
    switch (opHi)
    {
    case 0x00: // LQ
    {
        const uint8_t it = FT(instr);
        const uint8_t is = VIS(instr);
        const uint8_t dest = (instr >> 21) & 0xFu;
        const int16_t imm = IMM11(instr);
        uint32_t addr = static_cast<uint32_t>(static_cast<int32_t>(m_state.vi[is] + imm)) * 16u;
        addr &= dataSize - 1u;
        if (addr + 16u <= dataSize)
        {
            if (dest == 0xFu && it != 0u)
                std::memcpy(m_state.vf[it], vuData + addr, 16u);
            else
            {
                float tmp[4];
                std::memcpy(tmp, vuData + addr, 16u);
                applyDest(m_state.vf[it], tmp, dest);
            }
        }
        return true;
    }
    case 0x01: // SQ
    {
        const uint8_t is = FS(instr);
        const uint8_t it = VIT(instr);
        const uint8_t dest = (instr >> 21) & 0xFu;
        const int16_t imm = IMM11(instr);
        uint32_t addr = static_cast<uint32_t>(static_cast<int32_t>(m_state.vi[it] + imm)) * 16u;
        addr &= dataSize - 1u;
        if (addr + 16u <= dataSize)
        {
            uint32_t words[4]{};
            std::memcpy(words, m_state.vf[is], sizeof(words));
            if (dest == 0xFu && m_activeVuData && addr + 16u <= m_activeVuDataSize)
            {
                m_dataReadyHighWater = std::max(m_dataReadyHighWater, m_cycle + 1u);
                std::memcpy(m_activeVuData + addr, words, 16u);
            }
            else
                queueStore(addr, words, dest);
        }
        return true;
    }
    case 0x04: // ILW
    {
        const uint8_t it = VIT(instr);
        const uint8_t is = VIS(instr);
        const uint8_t dest = (instr >> 21) & 0xFu;
        const int16_t imm = IMM11(instr);
        uint32_t addr = static_cast<uint32_t>(static_cast<int32_t>(m_state.vi[is] + imm)) * 16u;
        addr &= dataSize - 1u;
        if (addr + 16u <= dataSize)
        {
            const int comp = (dest & 0x8u) ? 0 : (dest & 0x4u) ? 1 : (dest & 0x2u) ? 2 : 3;
            uint32_t value;
            std::memcpy(&value, vuData + addr + comp * 4, sizeof(value));
            if (it != 0u)
                m_state.vi[it] = static_cast<int32_t>(static_cast<int16_t>(value & 0xFFFFu));
        }
        return true;
    }
    case 0x05: // ISW
    {
        const uint8_t it = VIT(instr);
        const uint8_t is = VIS(instr);
        const uint8_t dest = (instr >> 21) & 0xFu;
        const int16_t imm = IMM11(instr);
        uint32_t addr = static_cast<uint32_t>(static_cast<int32_t>(m_state.vi[is] + imm)) * 16u;
        addr &= dataSize - 1u;
        if (addr + 16u <= dataSize)
        {
            const uint32_t value = static_cast<uint32_t>(static_cast<uint16_t>(m_state.vi[it] & 0xFFFF));
            const uint32_t words[4] = {value, value, value, value};
            if (dest == 0xFu && m_activeVuData && addr + 16u <= m_activeVuDataSize)
            {
                m_dataReadyHighWater = std::max(m_dataReadyHighWater, m_cycle + 1u);
                std::memcpy(m_activeVuData + addr, words, 16u);
            }
            else
                queueStore(addr, words, dest);
        }
        return true;
    }
    case 0x08: // IADDIU
    case 0x09: // ISUBIU
    {
        const uint8_t it = VIT(instr);
        const uint8_t is = VIS(instr);
        const int16_t imm = static_cast<int16_t>(instr & 0x7FFu) | ((instr >> 10) & 0x7800u);
        if (it != 0u)
            m_state.vi[it] = static_cast<int16_t>(opHi == 0x08u
                ? m_state.vi[is] + imm : m_state.vi[is] - imm);
        return true;
    }
    case 0x20: // B
    {
        const uint32_t target = (m_state.pc + 8u + IMM11(instr) * 8) & microAddressMask();
        m_state.branchPending = true;
        m_state.branchTarget = target;
        m_state.branchDelay = 1u;
        return true;
    }
    case 0x21: // BAL
    {
        const uint8_t it = VIT(instr);
        const uint32_t target = (m_state.pc + 8u + IMM11(instr) * 8) & microAddressMask();
        if (it != 0u)
            m_state.vi[it] = static_cast<int32_t>((m_state.pc + 16u) / 8u);
        m_state.branchPending = true;
        m_state.branchTarget = target;
        m_state.branchDelay = 1u;
        return true;
    }
    case 0x24: // JR
    {
        const uint8_t is = VIS(instr);
        m_state.branchPending = true;
        m_state.branchTarget = (static_cast<uint32_t>(static_cast<uint16_t>(readBranchVi(is))) * 8u) & microAddressMask();
        m_state.branchDelay = 1u;
        return true;
    }
    case 0x25: // JALR
    {
        const uint8_t it = VIT(instr);
        const uint8_t is = VIS(instr);
        const uint32_t target = (static_cast<uint32_t>(static_cast<uint16_t>(readBranchVi(is))) * 8u) & microAddressMask();
        if (it != 0u)
            m_state.vi[it] = static_cast<int32_t>((m_state.pc + 16u) / 8u);
        m_state.branchPending = true;
        m_state.branchTarget = target;
        m_state.branchDelay = 1u;
        return true;
    }
    case 0x28: // IBEQ
    case 0x29: // IBNE
    {
        const uint8_t it = VIT(instr);
        const uint8_t is = VIS(instr);
        const bool equal = static_cast<int16_t>(readBranchVi(is)) == static_cast<int16_t>(readBranchVi(it));
        if (equal == (opHi == 0x28u))
        {
            m_state.branchTarget = (m_state.pc + 8u + IMM11(instr) * 8) & microAddressMask();
            m_state.branchPending = true;
            m_state.branchDelay = 1u;
        }
        return true;
    }
    case 0x2C: // IBLTZ
    case 0x2D: // IBGTZ
    case 0x2E: // IBLEZ
    case 0x2F: // IBGEZ
    {
        const int16_t value = static_cast<int16_t>(readBranchVi(VIS(instr)));
        const bool take = opHi == 0x2Cu ? value < 0 : opHi == 0x2Du ? value > 0
                        : opHi == 0x2Eu ? value <= 0 : value >= 0;
        if (take)
        {
            m_state.branchTarget = (m_state.pc + 8u + IMM11(instr) * 8) & microAddressMask();
            m_state.branchPending = true;
            m_state.branchDelay = 1u;
        }
        return true;
    }
    case 0x40:
    {
        const uint8_t funct = instr & 0x3Fu;
        const uint8_t viT = VIT(instr);
        const uint8_t viS = VIS(instr);
        const uint8_t viD = VID(instr);
        switch (funct)
        {
        case 0x30: // IADD
            if (viD != 0u)
                m_state.vi[viD] = static_cast<int16_t>(m_state.vi[viS] + m_state.vi[viT]);
            return true;
        case 0x31: // ISUB
            if (viD != 0u)
                m_state.vi[viD] = static_cast<int16_t>(m_state.vi[viS] - m_state.vi[viT]);
            return true;
        case 0x32: // IADDI
        {
            const int16_t imm5 = static_cast<int16_t>(static_cast<int32_t>((instr >> 6) & 0x1Fu) << 27 >> 27);
            if (viT != 0u)
                m_state.vi[viT] = static_cast<int16_t>(m_state.vi[viS] + imm5);
            return true;
        }
        case 0x34: // IAND
            if (viD != 0u)
                m_state.vi[viD] = m_state.vi[viS] & m_state.vi[viT];
            return true;
        case 0x35: // IOR
            if (viD != 0u)
                m_state.vi[viD] = m_state.vi[viS] | m_state.vi[viT];
            return true;
        default:
            break;
        }
        if (funct >= 0x3Cu && ((instr & 0x3u) | ((instr >> 4) & 0x7Cu)) == 0x30u)
        {
            const uint8_t vfT = FT(instr);
            const uint8_t vfS = FS(instr);
            const uint8_t dest = (instr >> 21) & 0xFu;
            if (dest == 0xFu && vfT != 0u)
                std::memmove(m_state.vf[vfT], m_state.vf[vfS], 16u);
            else
            {
                float tmp[4];
                std::memcpy(tmp, m_state.vf[vfS], 16u);
                applyDest(m_state.vf[vfT], tmp, dest);
            }
            return true;
        }
        break;
    }
    default:
        break;
    }
    return false;
}

void VU1Interpreter::run(uint8_t *vuCode, uint32_t codeSize,]=]
        "VU1 lower fast dispatch function")
    set(anchor "execLower(decoded.lower, vuData, dataSize, gs, memory, decoded.upper);")
    string(REGEX MATCHALL "execLower\\(decoded[.]lower, vuData, dataSize, gs, memory, decoded[.]upper\\)" calls "${source}")
    list(LENGTH calls count)
    if(NOT count EQUAL 2)
        message(FATAL_ERROR "Pinned VU1 lower fast dispatch changed")
    endif()
    string(REPLACE "${anchor}"
        "if (!execLowerFast(decoded.lower, vuData, dataSize)) ${anchor}"
        source "${source}")
    set(${variable} "${source}" PARENT_SCOPE)
endfunction()

function(drakengard_adapt_vu_exec_plan variable)
    set(source "${${variable}}")
    drakengard_replace_pinned(source
        "void VU1Interpreter::run(uint8_t *vuCode, uint32_t codeSize,"
        [=[bool VU1Interpreter::execUpperPlanned(uint32_t instr, const drakengard::PairExecPlan &plan)
{
    m_currentUpperInstruction = instr;
    if (plan.upperOpId == drakengard::VuUpperOpId::Fallback)
        return false;

    const uint8_t fd = plan.fd;
    const uint8_t dest = plan.dest;
    const drakengard::VuUpperLanes vs{m_state.vf[plan.fs]};
    const drakengard::VuUpperLanes vt{m_state.vf[plan.ft]};
    const drakengard::VuUpperLanes acc{m_state.acc};
    const drakengard::VuUpperScalar q{m_state.q}, i{m_state.i};
    float result[4]{};
    if ((plan.flags & drakengard::VuPlanUpperSpecial) != 0u)
    {
        const uint8_t ft = plan.ft;
        const auto floatToInt = [](float value, float scale) {
            const double scaled = static_cast<double>(value) * static_cast<double>(scale);
            if (scaled >= static_cast<double>(std::numeric_limits<int32_t>::max()))
                return std::numeric_limits<int32_t>::max();
            if (scaled <= static_cast<double>(std::numeric_limits<int32_t>::min()))
                return std::numeric_limits<int32_t>::min();
            return static_cast<int32_t>(scaled);
        };
        switch (plan.upperOpcode)
        {
        case 0x00: case 0x01: case 0x02: case 0x03:
            for (uint32_t c = 0; c < 4u; ++c) result[c] = vs[c] + vt[plan.bcLane];
            applyFmacDestAcc(result, dest);
            return true;
        case 0x04: case 0x05: case 0x06: case 0x07:
            for (uint32_t c = 0; c < 4u; ++c) result[c] = vs[c] - vt[plan.bcLane];
            applyFmacDestAcc(result, dest);
            return true;
        case 0x08: case 0x09: case 0x0A: case 0x0B:
            for (uint32_t c = 0; c < 4u; ++c) result[c] = acc[c] + vs[c] * vt[plan.bcLane];
            applyFmacDestAcc(result, dest);
            return true;
        case 0x0C: case 0x0D: case 0x0E: case 0x0F:
            for (uint32_t c = 0; c < 4u; ++c) result[c] = acc[c] - vs[c] * vt[plan.bcLane];
            applyFmacDestAcc(result, dest);
            return true;
        case 0x10: case 0x11: case 0x12: case 0x13:
        case 0x14: case 0x15: case 0x16: case 0x17:
        {
            static constexpr float scaleByFraction[4] = {1.0f, 16.0f, 4096.0f, 32768.0f};
            const float scale = scaleByFraction[plan.upperOpcode & 3u];
            for (uint32_t c = 0; c < 4u; ++c)
            {
                int32_t value = 0;
                std::memcpy(&value, &m_state.vf[plan.fs][c], sizeof(value));
                if (plan.upperOpcode < 0x14u)
                    result[c] = static_cast<float>(value) / scale;
                else
                {
                    value = floatToInt(vs[c], scale);
                    std::memcpy(&result[c], &value, sizeof(value));
                }
            }
            applyDest(m_state.vf[ft], result, dest);
            return true;
        }
        case 0x18: case 0x19: case 0x1A: case 0x1B:
            for (uint32_t c = 0; c < 4u; ++c) result[c] = vs[c] * vt[plan.bcLane];
            applyFmacDestAcc(result, dest);
            return true;
        case 0x1C:
            for (uint32_t c = 0; c < 4u; ++c) result[c] = vs[c] * q;
            applyFmacDestAcc(result, dest);
            return true;
        case 0x1D:
            for (uint32_t c = 0; c < 4u; ++c) result[c] = drakengard::vuAbsRaw(m_state.vf[plan.fs][c]);
            applyDest(m_state.vf[ft], result, dest);
            return true;
        case 0x1E:
            for (uint32_t c = 0; c < 4u; ++c) result[c] = vs[c] * i;
            applyFmacDestAcc(result, dest);
            return true;
        case 0x1F:
        {
            uint32_t wBits = 0u;
            std::memcpy(&wBits, &m_state.vf[ft][3], sizeof(wBits));
            const int32_t limit = (wBits & 0x7F800000u) != 0u
                ? static_cast<int32_t>(wBits & 0x7FFFFFFFu) : 0x007FFFFF;
            const auto exceedsClipPlane = [limit](float value, uint32_t signMask) {
                uint32_t bits = 0u;
                std::memcpy(&bits, &value, sizeof(bits));
                bits ^= signMask;
                int32_t orderedBits = 0;
                std::memcpy(&orderedBits, &bits, sizeof(orderedBits));
                return orderedBits > limit;
            };
            uint32_t flags = 0u;
            for (uint32_t c = 0; c < 3u; ++c)
            {
                if (exceedsClipPlane(m_state.vf[plan.fs][c], 0u))
                    flags |= 1u << (c * 2u);
                if (exceedsClipPlane(m_state.vf[plan.fs][c], 0x80000000u))
                    flags |= 1u << (c * 2u + 1u);
            }
            queueClip(flags);
            return true;
        }
        case 0x20:
            for (uint32_t c = 0; c < 4u; ++c) result[c] = vs[c] + q;
            applyFmacDestAcc(result, dest);
            return true;
        case 0x21:
            for (uint32_t c = 0; c < 4u; ++c) result[c] = acc[c] + vs[c] * q;
            applyFmacDestAcc(result, dest);
            return true;
        case 0x22:
            for (uint32_t c = 0; c < 4u; ++c) result[c] = vs[c] + i;
            applyFmacDestAcc(result, dest);
            return true;
        case 0x23:
            for (uint32_t c = 0; c < 4u; ++c) result[c] = acc[c] + vs[c] * i;
            applyFmacDestAcc(result, dest);
            return true;
        case 0x24:
            for (uint32_t c = 0; c < 4u; ++c) result[c] = vs[c] - q;
            applyFmacDestAcc(result, dest);
            return true;
        case 0x25:
            for (uint32_t c = 0; c < 4u; ++c) result[c] = acc[c] - vs[c] * q;
            applyFmacDestAcc(result, dest);
            return true;
        case 0x26:
            for (uint32_t c = 0; c < 4u; ++c) result[c] = vs[c] - i;
            applyFmacDestAcc(result, dest);
            return true;
        case 0x27:
            for (uint32_t c = 0; c < 4u; ++c) result[c] = acc[c] - vs[c] * i;
            applyFmacDestAcc(result, dest);
            return true;
        case 0x28:
            for (uint32_t c = 0; c < 4u; ++c) result[c] = vs[c] + vt[c];
            applyFmacDestAcc(result, dest);
            return true;
        case 0x29:
            for (uint32_t c = 0; c < 4u; ++c) result[c] = acc[c] + vs[c] * vt[c];
            applyFmacDestAcc(result, dest);
            return true;
        case 0x2A:
            for (uint32_t c = 0; c < 4u; ++c) result[c] = vs[c] * vt[c];
            applyFmacDestAcc(result, dest);
            return true;
        case 0x2C:
            for (uint32_t c = 0; c < 4u; ++c) result[c] = vs[c] - vt[c];
            applyFmacDestAcc(result, dest);
            return true;
        case 0x2D:
            for (uint32_t c = 0; c < 4u; ++c) result[c] = acc[c] - vs[c] * vt[c];
            applyFmacDestAcc(result, dest);
            return true;
        case 0x2E:
            result[0] = vs[1] * vt[2];
            result[1] = vs[2] * vt[0];
            result[2] = vs[0] * vt[1];
            result[3] = 0.0f;
            applyFmacDestAcc(result, dest);
            return true;
        case 0x2F: case 0x30:
            return true;
        default:
            return false;
        }
    }
    if (plan.upperOpcode > 0x2Fu)
        return false;
    switch (plan.upperOpcode)
    {
    case 0x00: case 0x01: case 0x02: case 0x03:
        for (uint32_t c = 0; c < 4u; ++c) result[c] = vs[c] + vt[plan.bcLane];
        applyFmacDest(m_state.vf[fd], result, dest);
        return true;
    case 0x04: case 0x05: case 0x06: case 0x07:
        for (uint32_t c = 0; c < 4u; ++c) result[c] = vs[c] - vt[plan.bcLane];
        applyFmacDest(m_state.vf[fd], result, dest);
        return true;
    case 0x08: case 0x09: case 0x0A: case 0x0B:
        for (uint32_t c = 0; c < 4u; ++c) result[c] = acc[c] + vs[c] * vt[plan.bcLane];
        applyFmacDest(m_state.vf[fd], result, dest);
        return true;
    case 0x0C: case 0x0D: case 0x0E: case 0x0F:
        for (uint32_t c = 0; c < 4u; ++c) result[c] = acc[c] - vs[c] * vt[plan.bcLane];
        applyFmacDest(m_state.vf[fd], result, dest);
        return true;
    case 0x10: case 0x11: case 0x12: case 0x13:
        for (uint32_t c = 0; c < 4u; ++c)
            result[c] = drakengard::vuMaxRaw(m_state.vf[plan.fs][c], m_state.vf[plan.ft][plan.bcLane]);
        applyDest(m_state.vf[fd], result, dest);
        return true;
    case 0x14: case 0x15: case 0x16: case 0x17:
        for (uint32_t c = 0; c < 4u; ++c)
            result[c] = drakengard::vuMiniRaw(m_state.vf[plan.fs][c], m_state.vf[plan.ft][plan.bcLane]);
        applyDest(m_state.vf[fd], result, dest);
        return true;
    case 0x18: case 0x19: case 0x1A: case 0x1B:
        for (uint32_t c = 0; c < 4u; ++c) result[c] = vs[c] * vt[plan.bcLane];
        applyFmacDest(m_state.vf[fd], result, dest);
        return true;
    case 0x1C:
        for (uint32_t c = 0; c < 4u; ++c) result[c] = vs[c] * q;
        applyFmacDest(m_state.vf[fd], result, dest);
        return true;
    case 0x1D:
        for (uint32_t c = 0; c < 4u; ++c) result[c] = drakengard::vuMaxRaw(m_state.vf[plan.fs][c], m_state.i);
        applyDest(m_state.vf[fd], result, dest);
        return true;
    case 0x1E:
        for (uint32_t c = 0; c < 4u; ++c) result[c] = vs[c] * i;
        applyFmacDest(m_state.vf[fd], result, dest);
        return true;
    case 0x1F:
        for (uint32_t c = 0; c < 4u; ++c) result[c] = drakengard::vuMiniRaw(m_state.vf[plan.fs][c], m_state.i);
        applyDest(m_state.vf[fd], result, dest);
        return true;
    case 0x20:
        for (uint32_t c = 0; c < 4u; ++c) result[c] = vs[c] + q;
        applyFmacDest(m_state.vf[fd], result, dest);
        return true;
    case 0x21:
        for (uint32_t c = 0; c < 4u; ++c) result[c] = acc[c] + vs[c] * q;
        applyFmacDest(m_state.vf[fd], result, dest);
        return true;
    case 0x22:
        for (uint32_t c = 0; c < 4u; ++c) result[c] = vs[c] + i;
        applyFmacDest(m_state.vf[fd], result, dest);
        return true;
    case 0x23:
        for (uint32_t c = 0; c < 4u; ++c) result[c] = acc[c] + vs[c] * i;
        applyFmacDest(m_state.vf[fd], result, dest);
        return true;
    case 0x24:
        for (uint32_t c = 0; c < 4u; ++c) result[c] = vs[c] - q;
        applyFmacDest(m_state.vf[fd], result, dest);
        return true;
    case 0x25:
        for (uint32_t c = 0; c < 4u; ++c) result[c] = acc[c] - vs[c] * q;
        applyFmacDest(m_state.vf[fd], result, dest);
        return true;
    case 0x26:
        for (uint32_t c = 0; c < 4u; ++c) result[c] = vs[c] - i;
        applyFmacDest(m_state.vf[fd], result, dest);
        return true;
    case 0x27:
        for (uint32_t c = 0; c < 4u; ++c) result[c] = acc[c] - vs[c] * i;
        applyFmacDest(m_state.vf[fd], result, dest);
        return true;
    case 0x28:
        for (uint32_t c = 0; c < 4u; ++c) result[c] = vs[c] + vt[c];
        applyFmacDest(m_state.vf[fd], result, dest);
        return true;
    case 0x29:
        for (uint32_t c = 0; c < 4u; ++c) result[c] = acc[c] + vs[c] * vt[c];
        applyFmacDest(m_state.vf[fd], result, dest);
        return true;
    case 0x2A:
        for (uint32_t c = 0; c < 4u; ++c) result[c] = vs[c] * vt[c];
        applyFmacDest(m_state.vf[fd], result, dest);
        return true;
    case 0x2B:
        for (uint32_t c = 0; c < 4u; ++c)
            result[c] = drakengard::vuMaxRaw(m_state.vf[plan.fs][c], m_state.vf[plan.ft][c]);
        applyDest(m_state.vf[fd], result, dest);
        return true;
    case 0x2C:
        for (uint32_t c = 0; c < 4u; ++c) result[c] = vs[c] - vt[c];
        applyFmacDest(m_state.vf[fd], result, dest);
        return true;
    case 0x2D:
        for (uint32_t c = 0; c < 4u; ++c) result[c] = acc[c] - vs[c] * vt[c];
        applyFmacDest(m_state.vf[fd], result, dest);
        return true;
    case 0x2E:
        result[0] = acc[0] - vs[1] * vt[2];
        result[1] = acc[1] - vs[2] * vt[0];
        result[2] = acc[2] - vs[0] * vt[1];
        result[3] = 0.0f;
        applyFmacDest(m_state.vf[fd], result, dest);
        return true;
    case 0x2F:
        for (uint32_t c = 0; c < 4u; ++c)
            result[c] = drakengard::vuMiniRaw(m_state.vf[plan.fs][c], m_state.vf[plan.ft][c]);
        applyDest(m_state.vf[fd], result, dest);
        return true;
    default:
        return false;
    }
}

bool VU1Interpreter::execLowerPlanned(const drakengard::PairExecPlan &plan,
                                     uint8_t *vuData, uint32_t dataSize)
{
    const auto address = [&](uint8_t base, int16_t immediate) {
        uint32_t value = static_cast<uint32_t>(static_cast<int32_t>(m_state.vi[base] + immediate)) * 16u;
        return value & (dataSize - 1u);
    };
    const auto target = [&]() {
        return (m_state.pc + 8u + static_cast<uint32_t>(plan.byteOffset)) & microAddressMask();
    };
    const auto setBranch = [&](uint32_t branchTarget) {
        m_state.branchPending = true;
        m_state.branchTarget = branchTarget;
        m_state.branchDelay = 1u;
    };

    switch (plan.lowerOpId)
    {
    case drakengard::VuLowerOpId::Nop:
        return true;
    case drakengard::VuLowerOpId::LqFull:
    {
        const uint32_t addr = address(plan.src1 & 0xFu, plan.imm);
        const uint8_t vf = plan.dst;
        if (addr + 16u <= dataSize)
        {
            if (vf != 0u)
                std::memcpy(m_state.vf[vf], vuData + addr, 16u);
            else
            {
                float value[4];
                std::memcpy(value, vuData + addr, 16u);
                applyDest(m_state.vf[vf], value, plan.destMask);
            }
        }
        return true;
    }
    case drakengard::VuLowerOpId::LqMasked:
    {
        const uint32_t addr = address(plan.src1 & 0xFu, plan.imm);
        if (addr + 16u <= dataSize)
        {
            float value[4];
            std::memcpy(value, vuData + addr, 16u);
            applyDest(m_state.vf[plan.dst], value, plan.destMask);
        }
        return true;
    }
    case drakengard::VuLowerOpId::SqFull:
    {
        const uint32_t addr = address(plan.dst & 0xFu, plan.imm);
        if (addr + 16u <= dataSize)
        {
            uint32_t words[4]{};
            std::memcpy(words, m_state.vf[plan.src1], sizeof(words));
            if (m_activeVuData && addr + 16u <= m_activeVuDataSize)
            {
                m_dataReadyHighWater = std::max(m_dataReadyHighWater, m_cycle + 1u);
                std::memcpy(m_activeVuData + addr, words, 16u);
            }
            else
                queueStore(addr, words, plan.destMask);
        }
        return true;
    }
    case drakengard::VuLowerOpId::SqMasked:
    {
        const uint32_t addr = address(plan.dst & 0xFu, plan.imm);
        if (addr + 16u <= dataSize)
        {
            uint32_t words[4]{};
            std::memcpy(words, m_state.vf[plan.src1], sizeof(words));
            queueStore(addr, words, plan.destMask);
        }
        return true;
    }
    case drakengard::VuLowerOpId::Ilw:
    {
        const uint32_t addr = address(plan.src1 & 0xFu, plan.imm);
        if (addr + 16u <= dataSize)
        {
            uint32_t value = 0u;
            std::memcpy(&value, vuData + addr + plan.comp * 4u, sizeof(value));
            if ((plan.dst & 0xFu) != 0u)
                m_state.vi[plan.dst & 0xFu] = static_cast<int32_t>(static_cast<int16_t>(value & 0xFFFFu));
        }
        return true;
    }
    case drakengard::VuLowerOpId::IswFull:
    {
        const uint32_t addr = address(plan.src1 & 0xFu, plan.imm);
        if (addr + 16u <= dataSize)
        {
            const uint32_t value = static_cast<uint32_t>(static_cast<uint16_t>(m_state.vi[plan.dst & 0xFu]));
            const uint32_t words[4] = {value, value, value, value};
            if (m_activeVuData && addr + 16u <= m_activeVuDataSize)
            {
                m_dataReadyHighWater = std::max(m_dataReadyHighWater, m_cycle + 1u);
                std::memcpy(m_activeVuData + addr, words, 16u);
            }
            else
                queueStore(addr, words, plan.destMask);
        }
        return true;
    }
    case drakengard::VuLowerOpId::IswMasked:
    {
        const uint32_t addr = address(plan.src1 & 0xFu, plan.imm);
        if (addr + 16u <= dataSize)
        {
            const uint32_t value = static_cast<uint32_t>(static_cast<uint16_t>(m_state.vi[plan.dst & 0xFu]));
            const uint32_t words[4] = {value, value, value, value};
            queueStore(addr, words, plan.destMask);
        }
        return true;
    }
    case drakengard::VuLowerOpId::Iaddiu:
    {
        const uint8_t dst = plan.dst & 0xFu;
        if (dst != 0u)
            m_state.vi[dst] = static_cast<int16_t>(m_state.vi[plan.src1 & 0xFu] + plan.imm);
        return true;
    }
    case drakengard::VuLowerOpId::Isubiu:
    {
        const uint8_t dst = plan.dst & 0xFu;
        if (dst != 0u)
            m_state.vi[dst] = static_cast<int16_t>(m_state.vi[plan.src1 & 0xFu] - plan.imm);
        return true;
    }
    case drakengard::VuLowerOpId::Iadd:
    {
        if (plan.viD != 0u)
            m_state.vi[plan.viD] = static_cast<int16_t>(
                m_state.vi[plan.src1 & 0xFu] + m_state.vi[plan.src2]);
        return true;
    }
    case drakengard::VuLowerOpId::Isub:
    {
        if (plan.viD != 0u)
            m_state.vi[plan.viD] = static_cast<int16_t>(
                m_state.vi[plan.src1 & 0xFu] - m_state.vi[plan.src2]);
        return true;
    }
    case drakengard::VuLowerOpId::Iand:
    {
        if (plan.viD != 0u)
            m_state.vi[plan.viD] = m_state.vi[plan.src1 & 0xFu] & m_state.vi[plan.src2];
        return true;
    }
    case drakengard::VuLowerOpId::Ior:
    {
        if (plan.viD != 0u)
            m_state.vi[plan.viD] = m_state.vi[plan.src1 & 0xFu] | m_state.vi[plan.src2];
        return true;
    }
    case drakengard::VuLowerOpId::Iaddi:
    {
        const uint8_t dst = plan.dst & 0xFu;
        if (dst != 0u)
            m_state.vi[dst] = static_cast<int16_t>(m_state.vi[plan.src1 & 0xFu] + plan.imm);
        return true;
    }
    case drakengard::VuLowerOpId::MoveFull:
    {
        if (plan.dst != 0u)
            std::memmove(m_state.vf[plan.dst], m_state.vf[plan.src1], 16u);
        else
        {
            float value[4];
            std::memcpy(value, m_state.vf[plan.src1], 16u);
            applyDest(m_state.vf[plan.dst], value, plan.destMask);
        }
        return true;
    }
    case drakengard::VuLowerOpId::MoveMasked:
    {
        float value[4];
        std::memcpy(value, m_state.vf[plan.src1], 16u);
        applyDest(m_state.vf[plan.dst], value, plan.destMask);
        return true;
    }
    case drakengard::VuLowerOpId::Mr32:
    {
        const float value[4] = {m_state.vf[plan.src1][1], m_state.vf[plan.src1][2],
                                m_state.vf[plan.src1][3], m_state.vf[plan.src1][0]};
        applyDest(m_state.vf[plan.dst], value, plan.destMask);
        return true;
    }
    case drakengard::VuLowerOpId::LqiFull:
    {
        const uint8_t base = plan.src1 & 0xFu;
        const uint32_t addr = (static_cast<uint32_t>(static_cast<uint16_t>(m_state.vi[base])) * 16u) & (dataSize - 1u);
        if (addr + 16u <= dataSize)
        {
            if (plan.dst != 0u)
                std::memcpy(m_state.vf[plan.dst], vuData + addr, 16u);
            else
            {
                float value[4];
                std::memcpy(value, vuData + addr, 16u);
                applyDest(m_state.vf[plan.dst], value, plan.destMask);
            }
        }
        if (base != 0u)
            m_state.vi[base] = static_cast<int16_t>(m_state.vi[base] + 1);
        return true;
    }
    case drakengard::VuLowerOpId::SqiFull:
    {
        const uint8_t base = plan.dst & 0xFu;
        const uint32_t addr = (static_cast<uint32_t>(static_cast<uint16_t>(m_state.vi[base])) * 16u) & (dataSize - 1u);
        if (addr + 16u <= dataSize)
        {
            uint32_t words[4]{};
            std::memcpy(words, m_state.vf[plan.src1], sizeof(words));
            queueStore(addr, words, plan.destMask);
        }
        if (base != 0u)
            m_state.vi[base] = static_cast<int16_t>(m_state.vi[base] + 1);
        return true;
    }
    case drakengard::VuLowerOpId::Lqd:
    {
        const uint8_t base = plan.src1 & 0xFu;
        if (base != 0u)
            m_state.vi[base] = static_cast<int16_t>(m_state.vi[base] - 1);
        const uint32_t addr = (static_cast<uint32_t>(static_cast<uint16_t>(m_state.vi[base])) * 16u) & (dataSize - 1u);
        if (addr + 16u <= dataSize)
        {
            float value[4];
            std::memcpy(value, vuData + addr, 16u);
            applyDest(m_state.vf[plan.dst], value, plan.destMask);
        }
        return true;
    }
    case drakengard::VuLowerOpId::Sqd:
    {
        const uint8_t base = plan.dst & 0xFu;
        if (base != 0u)
            m_state.vi[base] = static_cast<int16_t>(m_state.vi[base] - 1);
        const uint32_t addr = (static_cast<uint32_t>(static_cast<uint16_t>(m_state.vi[base])) * 16u) & (dataSize - 1u);
        if (addr + 16u <= dataSize)
        {
            uint32_t words[4]{};
            std::memcpy(words, m_state.vf[plan.src1], sizeof(words));
            queueStore(addr, words, plan.destMask);
        }
        return true;
    }
    case drakengard::VuLowerOpId::Mfir:
    {
        float value[4];
        const int32_t integer = static_cast<int32_t>(static_cast<int16_t>(m_state.vi[plan.src1 & 0xFu] & 0xFFFF));
        std::memcpy(&value[0], &integer, sizeof(integer));
        value[1] = value[0]; value[2] = value[0]; value[3] = value[0];
        applyDest(m_state.vf[plan.dst], value, plan.destMask);
        return true;
    }
    case drakengard::VuLowerOpId::Ilwr:
    {
        const uint32_t addr = (static_cast<uint32_t>(static_cast<uint16_t>(m_state.vi[plan.src1 & 0xFu])) * 16u) & (dataSize - 1u);
        if (addr + 16u <= dataSize)
        {
            uint32_t value = 0u;
            std::memcpy(&value, vuData + addr + plan.comp * 4u, sizeof(value));
            if ((plan.dst & 0xFu) != 0u)
                m_state.vi[plan.dst & 0xFu] = static_cast<int32_t>(static_cast<int16_t>(value & 0xFFFFu));
        }
        return true;
    }
    case drakengard::VuLowerOpId::Iswr:
    {
        const uint32_t addr = (static_cast<uint32_t>(static_cast<uint16_t>(m_state.vi[plan.src1 & 0xFu])) * 16u) & (dataSize - 1u);
        if (addr + 16u <= dataSize)
        {
            const uint32_t value = static_cast<uint32_t>(static_cast<uint16_t>(m_state.vi[plan.dst & 0xFu] & 0xFFFF));
            const uint32_t words[4] = {value, value, value, value};
            if (plan.destMask == 0xFu && m_activeVuData && addr + 16u <= m_activeVuDataSize)
            {
                m_dataReadyHighWater = std::max(m_dataReadyHighWater, m_cycle + 1u);
                std::memcpy(m_activeVuData + addr, words, 16u);
            }
            else
                queueStore(addr, words, plan.destMask);
        }
        return true;
    }
    case drakengard::VuLowerOpId::Div:
    {
        const uint8_t fsf = plan.destMask & 3u;
        const uint8_t ftf = (plan.destMask >> 2) & 3u;
        const float num = normalizeOperand(m_state.vf[plan.src1][fsf]);
        const float den = normalizeOperand(m_state.vf[plan.dst][ftf]);
        uint32_t statusDi = 0u;
        float result = 0.0f;
        if (den == 0.0f)
        {
            statusDi = num == 0.0f ? 0x10u : 0x20u;
            result = std::signbit(num) != std::signbit(den)
                ? -std::numeric_limits<float>::max() : std::numeric_limits<float>::max();
        }
        else
            result = num / den;
        uint32_t ignoredFlags = 0u;
        result = normalizeResult(result, ignoredFlags);
        queueQ(result, 7u, statusDi);
        return true;
    }
    case drakengard::VuLowerOpId::Sqrt:
    {
        const uint8_t ftf = (plan.destMask >> 2) & 3u;
        const float value = normalizeOperand(m_state.vf[plan.dst][ftf]);
        queueQ(std::sqrt(std::fabs(value)), 7u, value < 0.0f ? 0x10u : 0u);
        return true;
    }
    case drakengard::VuLowerOpId::Rsqrt:
    {
        const uint8_t fsf = plan.destMask & 3u;
        const uint8_t ftf = (plan.destMask >> 2) & 3u;
        const float num = normalizeOperand(m_state.vf[plan.src1][fsf]);
        const float radicand = normalizeOperand(m_state.vf[plan.dst][ftf]);
        const float den = std::sqrt(std::fabs(radicand));
        uint32_t statusDi = radicand < 0.0f ? 0x10u : 0u;
        float result = 0.0f;
        if (den != 0.0f)
            result = num / den;
        else
        {
            statusDi = num == 0.0f ? 0x10u : 0x20u;
            result = std::signbit(num)
                ? -std::numeric_limits<float>::max() : std::numeric_limits<float>::max();
        }
        uint32_t ignoredFlags = 0u;
        result = normalizeResult(result, ignoredFlags);
        queueQ(result, 13u, statusDi);
        return true;
    }
    case drakengard::VuLowerOpId::Waitq:
        return true;
    case drakengard::VuLowerOpId::Mtir:
    {
        uint32_t value = 0u;
        std::memcpy(&value, &m_state.vf[plan.src1][plan.destMask & 3u], sizeof(value));
        const uint8_t dst = plan.dst & 0xFu;
        if (dst != 0u)
            m_state.vi[dst] = static_cast<int32_t>(static_cast<int16_t>(value & 0xFFFFu));
        return true;
    }
    case drakengard::VuLowerOpId::Rnext:
    case drakengard::VuLowerOpId::Rget:
    {
        if (plan.lowerOpId == drakengard::VuLowerOpId::Rnext)
        {
            const uint32_t x = (m_state.r >> 4) & 1u;
            const uint32_t y = (m_state.r >> 22) & 1u;
            m_state.r = ((m_state.r << 1) ^ x ^ y) & 0x007FFFFFu;
            m_state.r |= 0x3F800000u;
        }
        float value = 0.0f;
        std::memcpy(&value, &m_state.r, sizeof(value));
        const float result[4] = {value, value, value, value};
        applyDest(m_state.vf[plan.dst], result, plan.destMask);
        return true;
    }
    case drakengard::VuLowerOpId::Rinit:
    {
        uint32_t value = 0u;
        std::memcpy(&value, &m_state.vf[plan.src1][plan.destMask & 3u], sizeof(value));
        m_state.r = 0x3F800000u | (value & 0x007FFFFFu);
        return true;
    }
    case drakengard::VuLowerOpId::Rxor:
    {
        uint32_t value = 0u;
        std::memcpy(&value, &m_state.vf[plan.src1][plan.destMask & 3u], sizeof(value));
        m_state.r = 0x3F800000u | ((m_state.r ^ value) & 0x007FFFFFu);
        return true;
    }
    case drakengard::VuLowerOpId::Xtop:
    case drakengard::VuLowerOpId::Xitop:
    {
        const uint8_t dst = plan.dst & 0xFu;
        if (dst != 0u)
            m_state.vi[dst] = static_cast<int32_t>(
                (plan.lowerOpId == drakengard::VuLowerOpId::Xtop ? m_state.top : m_state.itop) & 0x3FFu);
        return true;
    }
    case drakengard::VuLowerOpId::B:
        setBranch(target());
        return true;
    case drakengard::VuLowerOpId::Bal:
        if ((plan.dst & 0xFu) != 0u)
            m_state.vi[plan.dst & 0xFu] = static_cast<int32_t>((m_state.pc + 16u) / 8u);
        setBranch(target());
        return true;
    case drakengard::VuLowerOpId::Jr:
        setBranch((static_cast<uint32_t>(static_cast<uint16_t>(readBranchVi(plan.src1 & 0xFu))) * 8u) & microAddressMask());
        return true;
    case drakengard::VuLowerOpId::Jalr:
    {
        const uint32_t branchTarget = (static_cast<uint32_t>(static_cast<uint16_t>(readBranchVi(plan.src1 & 0xFu))) * 8u) & microAddressMask();
        if ((plan.dst & 0xFu) != 0u)
            m_state.vi[plan.dst & 0xFu] = static_cast<int32_t>((m_state.pc + 16u) / 8u);
        setBranch(branchTarget);
        return true;
    }
    case drakengard::VuLowerOpId::Ibeq:
    case drakengard::VuLowerOpId::Ibne:
    {
        const bool equal = static_cast<int16_t>(readBranchVi(plan.src1 & 0xFu)) ==
                           static_cast<int16_t>(readBranchVi(plan.src2));
        if (equal == (plan.lowerOpId == drakengard::VuLowerOpId::Ibeq))
            setBranch(target());
        return true;
    }
    case drakengard::VuLowerOpId::Ibltz:
    case drakengard::VuLowerOpId::Ibgtz:
    case drakengard::VuLowerOpId::Iblez:
    case drakengard::VuLowerOpId::Ibgez:
    {
        const int16_t value = static_cast<int16_t>(readBranchVi(plan.src1 & 0xFu));
        const bool take = plan.lowerOpId == drakengard::VuLowerOpId::Ibltz ? value < 0 :
                          plan.lowerOpId == drakengard::VuLowerOpId::Ibgtz ? value > 0 :
                          plan.lowerOpId == drakengard::VuLowerOpId::Iblez ? value <= 0 : value >= 0;
        if (take)
            setBranch(target());
        return true;
    }
    case drakengard::VuLowerOpId::Xgkick:
        startXgkick(static_cast<uint32_t>(static_cast<uint16_t>(m_state.vi[plan.src1 & 0xFu])));
        return true;
    default:
        return false;
    }
}

void VU1Interpreter::run(uint8_t *vuCode, uint32_t codeSize,]=]
        "VU1 planned execution functions")
    set(${variable} "${source}" PARENT_SCOPE)
endfunction()

function(drakengard_adapt_vu_decode_profile variable)
    set(source "${${variable}}")
    drakengard_replace_pinned(source
        [=[    const uint32_t pairCount = std::min<uint32_t>(codeSize / 8u, kMaxDecodedPairs);
    for (uint32_t i = 0; i < pairCount; ++i)
        m_decodedCodeCache[i] = decodeInstructionPair(vuCode, i * 8u);]=]
        [=[    const uint32_t pairCount = std::min<uint32_t>(codeSize / 8u, kMaxDecodedPairs);
    const bool comparable = m_decodedCodeCacheValid && m_cachedVuCode == vuCode &&
        m_cachedMemory == memory && m_cachedCodeSize == codeSize;
    drakengard::VuDecodeRebuildScope profile(m_unit == Unit::VU1 && drakengard::vuDecodeProfiling(), pairCount);
    if (profile.enabled && !comparable)
        profile.cold = pairCount;
    bool planCacheChanged = !comparable;
    const bool buildFastBlocks = drakengard::vuFastBlockEnabled();
    for (uint32_t i = 0; i < pairCount; ++i)
    {
        if (comparable && !drakengard::vuPairChanged(vuCode + i * 8u,
                m_decodedCodeCache[i].lower, m_decodedCodeCache[i].upper))
            continue;
        planCacheChanged = true;
        if (profile.enabled && comparable)
            ++profile.changed;
        m_decodedCodeCache[i] = decodeInstructionPair(vuCode, i * 8u);
        const DecodedInstructionPair &decoded = m_decodedCodeCache[i];
        m_execPlanCache[i] = drakengard::makePairExecPlan(
            decoded.lower, decoded.upper, decoded.iBit, decoded.upperVfShadowReg != 0u,
            decoded.lowerUsage.delaysNextBranchRead,
            decoded.lowerUsage.reserved || decoded.upperUsage.reserved,
            decoded.lowerUsage.viWrite,
            decoded.eBit || decoded.mBit || decoded.dBit || decoded.tBit ||
                decoded.upperUsage.waitFlags != 0u || decoded.lowerUsage.waitFlags != 0u);
        auto &plan = m_execPlanCache[i];
        if (buildFastBlocks && (plan.flags & drakengard::VuPlanFastLinear) != 0u &&
            drakengard::vuUpperFastBlockOp(plan.upperOpId) &&
            drakengard::vuLowerFastBlockOp(plan.lowerOpId) &&
            (plan.upperOpId != drakengard::VuUpperOpId::Fmac ||
             drakengard::vuFastBlockFmacEnabled()))
            plan.flags |= drakengard::VuPlanFastBlock;
    }
    if (planCacheChanged && buildFastBlocks)
    {
        if (!m_fastBlockLengthCache)
            m_fastBlockLengthCache = std::make_unique<uint8_t[]>(kMaxDecodedPairs);
        for (uint32_t i = 0; i < pairCount; ++i)
        {
            m_fastBlockLengthCache[i] = 0u;
            if ((m_execPlanCache[i].flags & drakengard::VuPlanFastBlock) == 0u)
                continue;
            std::array<uint8_t, 32> priorVfWrites{};
            uint16_t priorViWrites = 0u;
            uint8_t priorAccWrites = 0u;
            uint8_t length = 0u;
            uint32_t lengthLimit = 16u;
            for (uint32_t offset = 0; offset < 16u && i + offset < pairCount; ++offset)
            {
                const DecodedInstructionPair &candidate = m_decodedCodeCache[i + offset];
                const drakengard::PairExecPlan &candidatePlan = m_execPlanCache[i + offset];
                if ((candidatePlan.flags & drakengard::VuPlanFastBlock) == 0u)
                    break;
                bool hazard = (candidate.upperUsage.viRead & priorViWrites) != 0u ||
                              (candidate.lowerUsage.viRead & priorViWrites) != 0u ||
                              (candidate.upperUsage.accRead & priorAccWrites) != 0u ||
                              (candidate.lowerUsage.accRead & priorAccWrites) != 0u;
                for (uint32_t read = 0; !hazard && read < candidate.upperUsage.vfReadCount; ++read)
                {
                    const VfAccess &access = candidate.upperUsage.vfRead[read];
                    hazard = (priorVfWrites[access.reg] & access.lanes) != 0u;
                }
                for (uint32_t read = 0; !hazard && read < candidate.lowerUsage.vfReadCount; ++read)
                {
                    const VfAccess &access = candidate.lowerUsage.vfRead[read];
                    hazard = (priorVfWrites[access.reg] & access.lanes) != 0u;
                }
                if (hazard)
                    break;
                const VfAccess &upperWrite = candidate.upperUsage.vfWrite;
                const VfAccess &lowerWrite = candidate.lowerUsage.vfWrite;
                if (upperWrite.reg != 0u && upperWrite.lanes != 0u)
                    priorVfWrites[upperWrite.reg] |= upperWrite.lanes;
                if (lowerWrite.reg != 0u && lowerWrite.lanes != 0u)
                    priorVfWrites[lowerWrite.reg] |= lowerWrite.lanes;
                priorViWrites |= candidate.lowerUsage.viWrite & 0xFFFEu;
                priorAccWrites |= candidate.upperUsage.accWrite;
                ++length;
                if (candidatePlan.upperOpId == drakengard::VuUpperOpId::Fmac)
                    lengthLimit = std::min<uint32_t>(lengthLimit, offset + kFmacLatency - 1u);
                if (length >= lengthLimit)
                    break;
            }
            m_fastBlockLengthCache[i] = length;
        }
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
    drakengard_replace_pinned(upper
        [=[        float bc = vt[op & 3];
        for (int c = 0; c < 4; c++)
            result[c] = (vs[c] > bc) ? vs[c] : bc;]=]
        [=[        for (int c = 0; c < 4; c++)
            result[c] = drakengard::vuMaxRaw(m_state.vf[fs][c], m_state.vf[ft][op & 3]);]=]
        "upper VU raw MAXbc")
    drakengard_replace_pinned(upper
        [=[        float bc = vt[op & 3];
        for (int c = 0; c < 4; c++)
            result[c] = (vs[c] < bc) ? vs[c] : bc;]=]
        [=[        for (int c = 0; c < 4; c++)
            result[c] = drakengard::vuMiniRaw(m_state.vf[fs][c], m_state.vf[ft][op & 3]);]=]
        "upper VU raw MINIbc")
    drakengard_replace_pinned(upper
        "            result[c] = (vs[c] > i) ? vs[c] : i;"
        "            result[c] = drakengard::vuMaxRaw(m_state.vf[fs][c], m_state.i);"
        "upper VU raw MAXi")
    drakengard_replace_pinned(upper
        "            result[c] = (vs[c] < i) ? vs[c] : i;"
        "            result[c] = drakengard::vuMiniRaw(m_state.vf[fs][c], m_state.i);"
        "upper VU raw MINIi")
    drakengard_replace_pinned(upper
        "            result[c] = (vs[c] > vt[c]) ? vs[c] : vt[c];"
        "            result[c] = drakengard::vuMaxRaw(m_state.vf[fs][c], m_state.vf[ft][c]);"
        "upper VU raw MAX")
    drakengard_replace_pinned(upper
        "            result[c] = (vs[c] < vt[c]) ? vs[c] : vt[c];"
        "            result[c] = drakengard::vuMiniRaw(m_state.vf[fs][c], m_state.vf[ft][c]);"
        "upper VU raw MINI")
    drakengard_replace_pinned(upper
        "                result[c] = std::fabs(vs[c]);"
        "                result[c] = drakengard::vuAbsRaw(m_state.vf[fs][c]);"
        "upper VU raw ABS")
    file(CONFIGURE OUTPUT "${output}" CONTENT "#include \"vu_upper_operands.h\"\n${upper}" @ONLY)
endfunction()
