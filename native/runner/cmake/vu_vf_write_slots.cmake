include("${CMAKE_CURRENT_LIST_DIR}/pinned_patch.cmake")

function(drakengard_prepare_vu_writeback_header upstream_root header_dir)
    set(original "${upstream_root}/ps2xRuntime/include/runtime/ps2_vu1.h")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${original}")
    file(READ "${original}" header)
    string(FIND "${header}" "    struct PendingStore\n" begin)
    string(FIND "${header}" "    struct XgkickPipeline\n" end)
    if(begin LESS 0 OR end LESS begin)
        message(FATAL_ERROR "Pinned micro VU pending writeback types changed")
    endif()
    string(SUBSTRING "${header}" 0 ${begin} prefix)
    string(SUBSTRING "${header}" ${end} -1 suffix)
    set(header "${prefix}${suffix}")

    drakengard_replace_pinned(header
        "#include <array>\n#include <cstdint>\n"
        "#include <array>\n#include <cstdint>\n#include <memory>\n#include \"vu_exec_plan.h\"\n"
        "micro VU execution plan declaration")
    drakengard_replace_pinned(header
        "    std::array<DecodedInstructionPair, kMaxDecodedPairs> m_decodedCodeCache{};\n"
        "    std::array<DecodedInstructionPair, kMaxDecodedPairs> m_decodedCodeCache{};\n    std::array<drakengard::PairExecPlan, kMaxDecodedPairs> m_execPlanCache{};\n    std::unique_ptr<uint8_t[]> m_fastBlockLengthCache;\n"
        "micro VU execution plan cache")
    drakengard_replace_pinned(header
        [=[    static constexpr uint32_t kMaxPendingStores = 8u;
    static constexpr uint32_t kMaxPendingVfWrites = 16u;
    static constexpr uint32_t kMaxPendingViWrites = 8u;
    static constexpr uint32_t kMaxPendingAccWrites = 8u;
]=]
        "" "micro VU pending writeback capacities")
    drakengard_replace_pinned(header
        [=[    std::array<PendingStore, kMaxPendingStores> m_storePipeline{};
    std::array<PendingVfWrite, kMaxPendingVfWrites> m_vfWritePipeline{};
    std::array<PendingViWrite, kMaxPendingViWrites> m_viWritePipeline{};
    std::array<PendingAccWrite, kMaxPendingAccWrites> m_accWritePipeline{};
]=]
        "" "micro VU pending writeback storage")
    drakengard_replace_pinned(header
        "        uint8_t vfReadCount = 0;\n        uint16_t viRead = 0;\n"
        "        uint8_t vfReadCount = 0;\n        uint8_t waitFlags = 0;\n        uint16_t viRead = 0;\n"
        "micro VU decoded wait flags")
    drakengard_replace_pinned(header
        "    uint8_t suppressedLowerVf = 0;\n"
        "    uint8_t suppressedLowerVf = 0;\n    uint8_t readyFlags = 0;\n"
        "micro VU readiness flags")
    drakengard_replace_pinned(header
        "    };\n\n    struct FlagPipelineEntry\n"
        "    };\n    static_assert(sizeof(DecodedInstructionPair) == 64u);\n\n    struct FlagPipelineEntry\n"
        "micro VU decoded-pair size")
    drakengard_replace_pinned(header
        [=[    std::array<std::array<uint64_t, 4>, 32> m_vfLatestWrite{};
    std::array<uint64_t, 16> m_viLatestWrite{};
    std::array<uint64_t, 4> m_accLatestWrite{};
]=]
        "" "micro VU pending writeback sequence state")
    drakengard_replace_pinned(header
        "    uint64_t m_nextWriteSequence = 0;\n"
        "" "micro VU pending writeback sequence counter")
    drakengard_replace_pinned(header
        "    uint64_t m_cycle = 0;\n"
        "    uint64_t m_cycle = 0;\n    uint64_t m_dataReadyHighWater = 0;\n"
        "micro VU direct writeback timing")
    drakengard_replace_pinned(header
        "    std::array<FlagPipelineEntry, kMaxFlagEntries> m_flagPipeline{};\n"
        "    std::array<FlagPipelineEntry, kMaxFlagEntries> m_flagPipeline{};\n    uint8_t m_flagHead = 0;\n    uint8_t m_flagCount = 0;\n"
        "micro VU flag FIFO occupancy")
    drakengard_replace_pinned(header
        "    std::array<ScalarPipelineEntry, 2> m_efu{};\n"
        "    std::array<ScalarPipelineEntry, 2> m_efu{};\n    uint8_t m_efuSlots = 0;\n"
        "micro VU EFU slot occupancy")
    drakengard_replace_pinned(header
        "    std::array<uint64_t, 4> m_accReady{};\n"
        "    std::array<uint64_t, 4> m_accReady{};\n    std::array<uint64_t, 32> m_vfRegReady{};\n    uint64_t m_accRegReady = 0;\n"
        "micro VU full-register readiness")
    drakengard_replace_pinned(header
        [=[    void queueStore(uint32_t address, const uint32_t words[4], uint8_t laneMask);
    void queueVfWrite(uint8_t reg, uint8_t laneMask, const float value[4], uint32_t latency);
    void queueViWrite(uint8_t reg, int32_t value, uint32_t latency);
    void queueAccWrite(uint8_t laneMask, const float value[4], uint32_t latency);
]=]
        "    void queueStore(uint32_t address, const uint32_t words[4], uint8_t laneMask);\n"
        "micro VU direct store declaration")
    drakengard_replace_pinned(header
        "    void execUpper(uint32_t instr);\n"
        "    bool execUpperPlanned(uint32_t instr, const drakengard::PairExecPlan &plan);\n    bool execLowerPlanned(const drakengard::PairExecPlan &plan, uint8_t *vuData, uint32_t dataSize);\n    void execUpper(uint32_t instr);\n"
        "micro VU planned executor declarations")
    drakengard_replace_pinned(header
        "    void execLower(uint32_t instr, uint8_t *vuData, uint32_t dataSize, GS &gs, PS2Memory *memory, uint32_t upperInstr);\n"
        "    bool execLowerFast(uint32_t instr, uint8_t *vuData, uint32_t dataSize);\n    void execLower(uint32_t instr, uint8_t *vuData, uint32_t dataSize, GS &gs, PS2Memory *memory, uint32_t upperInstr);\n"
        "micro VU fast lower declaration")
    file(CONFIGURE OUTPUT "${header_dir}/runtime/ps2_vu1.h" CONTENT "${header}" @ONLY)
endfunction()

function(drakengard_adapt_vf_write_slots variable)
    set(source "${${variable}}")
    drakengard_replace_pinned(source
        [=[void VU1Interpreter::queueStore(uint32_t address, const uint32_t words[4], uint8_t laneMask)
{
    for (PendingStore &store : m_storePipeline)
    {
        if (!store.valid)
        {
            store.valid = true;
            store.readyCycle = m_cycle + 1u;
            store.address = address;
            store.laneMask = laneMask;
            std::copy(words, words + 4, store.words.begin());
            return;
        }
    }
    reportReservedInstruction(false, 0xFFFFFFFCu);
}
]=]
        [=[void VU1Interpreter::queueStore(uint32_t address, const uint32_t words[4], uint8_t laneMask)
{
    m_dataReadyHighWater = std::max(m_dataReadyHighWater, m_cycle + 1u);
    if (m_activeVuData && address + 16u <= m_activeVuDataSize)
    {
        uint32_t oldWords[4]{};
        std::memcpy(oldWords, m_activeVuData + address, sizeof(oldWords));
        for (uint32_t component = 0; component < 4u; ++component)
        {
            if ((laneMask & laneForComponent(component)) != 0u)
                oldWords[component] = words[component];
        }
        std::memcpy(m_activeVuData + address, oldWords, sizeof(oldWords));
    }
}
]=]
        "micro VU immediate LSU write")

    string(FIND "${source}" "void VU1Interpreter::queueVfWrite(" begin)
    string(FIND "${source}" "void VU1Interpreter::commitReadyPipelines()" end)
    if(begin LESS 0 OR end LESS begin)
        message(FATAL_ERROR "Pinned micro VU delayed register write functions changed")
    endif()
    string(SUBSTRING "${source}" 0 ${begin} prefix)
    string(SUBSTRING "${source}" ${end} -1 suffix)
    set(source "${prefix}${suffix}")
    set(${variable} "${source}" PARENT_SCOPE)
endfunction()

function(drakengard_adapt_pending_write_slots variable)
    set(source "${${variable}}")
    drakengard_replace_pinned(source
        [=[    m_storePipeline = {};
    m_vfWritePipeline = {};
    m_viWritePipeline = {};
    m_accWritePipeline = {};]=]
        "    m_dataReadyHighWater = 0;" "micro VU direct writeback reset")
    drakengard_replace_pinned(source
        [=[    m_vfLatestWrite = {};
    m_viLatestWrite = {};
    m_accLatestWrite = {};
    m_nextWriteSequence = 0;
]=]
        "" "micro VU pending writeback reset state")

    string(FIND "${source}" "    for (PendingStore &store : m_storePipeline)" begin)
    string(FIND "${source}" "\n}\n\nvoid VU1Interpreter::progressXgkick()" end)
    if(begin LESS 0 OR end LESS begin)
        message(FATAL_ERROR "Pinned micro VU pending writeback commit loops changed")
    endif()
    string(SUBSTRING "${source}" 0 ${begin} prefix)
    string(SUBSTRING "${source}" ${end} -1 suffix)
    set(source "${prefix}${suffix}")

    string(FIND "${source}" "bool VU1Interpreter::pipelinesPending() const\n{" begin)
    string(FIND "${source}" "\n}\n\nvoid VU1Interpreter::flushPipelines()" end)
    if(begin LESS 0 OR end LESS begin)
        message(FATAL_ERROR "Pinned micro VU pipeline drain query changed")
    endif()
    string(SUBSTRING "${source}" 0 ${begin} prefix)
    string(SUBSTRING "${source}" ${end} -1 suffix)
    set(source "${prefix}bool VU1Interpreter::pipelinesPending() const\n{\n    return m_fdiv.valid || m_xgkick.active || m_cycle < m_dataReadyHighWater ||\n           m_flagCount != 0u || m_efuSlots != 0u;\n${suffix}")
    set(${variable} "${source}" PARENT_SCOPE)
endfunction()
