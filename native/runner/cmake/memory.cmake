# Included by overlay.cmake inside drakengard_configure_runner.
# Route reviewed EE register accesses through the strict IOP/firmware devices.
# Keep diagnostics and the original fallback for accesses those devices do not own.
file(READ "${CMAKE_SOURCE_DIR}/ps2xRuntime/src/lib/ps2_memory.cpp" memory_original)
include("${CMAKE_CURRENT_LIST_DIR}/gif_image2.cmake")
drakengard_enable_gif_image2_memory(memory_original)
include("${REPO_ROOT}/native/runner/cmake/spr.cmake")
set(spr_write_entry "bool PS2Memory::writeIORegister(uint32_t address, uint32_t value)\n{")
set(spr_read_entry "uint32_t PS2Memory::readIORegister(uint32_t address)\n{")
string(REPLACE "${spr_write_entry}"
    "${spr_write_entry}\n    diagnoseEeSprDma(address,value,true,m_ioRegisters);"
    memory_spr_write "${memory_original}")
string(REPLACE "${spr_read_entry}"
    "${spr_read_entry}\n    diagnoseEeSprDma(address,0,false,m_ioRegisters);"
    memory_spr_read "${memory_spr_write}")
if(memory_spr_write STREQUAL memory_original OR memory_spr_read STREQUAL memory_spr_write)
    message(FATAL_ERROR "Pinned scratchpad DMA observation entry changed")
endif()
set(memory_original "#include \"ee_spr_diagnostic.h\"\n${memory_spr_read}")
set(empty_gif_anchor "            if (tryProcessScratchpadDma(channelBase, value))")
string(REPLACE "${empty_gif_anchor}"
    "            if (channelBase==0x1000a000u) {\n                if (auto empty=inspectEmptyGifChain({m_rdram,PS2_RAM_SIZE},value,m_ioRegisters[channelBase+0x30])) {\n                    m_ioRegisters[channelBase]=(value&0xffffu)|(empty->tag&0xffff0000u);\n                    m_ioRegisters[channelBase+0x10]=empty->madr;\n                    m_ioRegisters[channelBase+0x20]=0;\n                    m_ioRegisters[channelBase+0x30]=empty->tadr;\n                    completeDmacChannel(channelBase,2u);\n                    if (static const bool verbose=std::getenv(\"DRAKENGARD_VERBOSE_LOG\")!=nullptr; verbose) std::cerr << \"[empty-gif-chain-complete] tags=\" << empty->retired << \" tadr=0x\" << std::hex << empty->tadr << std::dec << '\\n';\n                    return true;\n                }\n            }\n${empty_gif_anchor}"
    memory_empty_gif "${memory_original}")
if(memory_empty_gif STREQUAL memory_original)
    message(FATAL_ERROR "Pinned graphics DMA start contract changed")
endif()
set(memory_original "${memory_empty_gif}")
include("${REPO_ROOT}/native/runner/cmake/ipu.cmake")
set(memory_entry "bool PS2Memory::writeIORegister(uint32_t address, uint32_t value)\n{")
string(REPLACE "${memory_entry}"
    "${memory_entry}\n    diagnoseEeSifRegisterWrite(address, value);\n    diagnoseEeIpuWrite(address, value);\n    if (drakengard::eeIpuWrite(address, value)) return true;\n    if (drakengard::eeIntcWrite(address, value)) return true;\n    if (address == 0x1000c400u && (value & 0x100u) && drakengard::strictIopActive()) { const auto control = readIORegister(0x1000e000u); if (static const bool verbose=std::getenv(\"DRAKENGARD_VERBOSE_LOG\")!=nullptr; verbose) std::cerr << \"[strict-ee-dmac] d_ctrl=0x\" << std::hex << control << std::dec << '\\n'; if (!(control & 1u)) throw drakengard::StrictDeviceError(\"EE SIF1 DMA requires actual guest DMAE enable\"); }\n    if (drakengard::firmwareDmaWrite(address, value)) { if (drakengard::takeFirmwareDmaCompletion()) completeDmacChannel(0x1000c400u, 6u); return true; }\n    if (drakengard::cooperativeSifWrite(address, value)) return true;"
    memory_traced "${memory_original}")
if(memory_traced STREQUAL memory_original)
    message(FATAL_ERROR "Pinned EE memory register-write entry changed")
endif()
set(memory_read "uint32_t PS2Memory::readIORegister(uint32_t address)\n{")
string(REPLACE "${memory_read}"
    "${memory_read}\n    if (auto value = drakengard::eeIpuRead(address)) return *value;\n    if (auto value = drakengard::eeIntcRead(address)) return *value;\n    if (auto value = drakengard::firmwareDmaRead(address)) return *value;\n    if (auto value = drakengard::cooperativeSifRead(address)) return *value;"
    memory_bridged "${memory_traced}")
if(memory_bridged STREQUAL memory_traced)
    message(FATAL_ERROR "Pinned EE memory register-read entry changed")
endif()
set(intc_read64_anchor "    // 64-bit IO read: compose from the two adjacent 32-bit IO register slots")
string(REPLACE "${intc_read64_anchor}"
    "    if (auto value = drakengard::eeIntcRead(physAddr)) return *value;\n\n${intc_read64_anchor}"
    memory_intc64 "${memory_bridged}")
if(memory_intc64 STREQUAL memory_bridged)
    message(FATAL_ERROR "Pinned EE memory 64-bit register-read entry changed")
endif()
set(memory_bridged "${memory_intc64}")
set(memory_file "${CMAKE_BINARY_DIR}/private_traced_Memory.cpp")
set(pending_entry "std::vector<uint32_t> PS2Memory::consumeCompletedDmacCauses()\n{")
string(REPLACE "${pending_entry}"
    "${pending_entry}\n    const auto ipuCauses=drakengard::takeEeIpuDmaCompletions();\n    if (ipuCauses & 8u) completeDmacChannel(0x1000b000u,3u);\n    if (ipuCauses & 16u) completeDmacChannel(0x1000b400u,4u);\n    if (drakengard::takeFirmwareSif0Completion()) { if (static const bool verbose=std::getenv(\"DRAKENGARD_VERBOSE_LOG\")!=nullptr; verbose) std::cerr << \"[strict-ee-sif0-complete] queue actual DMAC cause5\\n\"; completeDmacChannel(0x1000c000u, 5u); }"
    memory_pending "${memory_bridged}")
if(memory_pending STREQUAL memory_bridged)
    message(FATAL_ERROR "Pinned EE DMA completion-consumer entry changed")
endif()
set(dma_fake_read "                uint32_t channelStatus = m_ioRegisters[address] & ~0x100u;\n                m_ioRegisters[address] = channelStatus;\n                return channelStatus;")
string(REPLACE "${dma_fake_read}" "                return m_ioRegisters[address];"
    memory_real_status "${memory_pending}")
if(memory_real_status STREQUAL memory_pending)
    message(FATAL_ERROR "Pinned DMA STR read contract changed")
endif()
include("${CMAKE_CURRENT_LIST_DIR}/pinned_patch.cmake")
drakengard_replace_pinned(memory_real_status
    "                    std::vector<uint8_t> chainBuf;"
    "                    std::vector<uint8_t> chainBuf;\n                    if(channelBase==0x1000a000u) drakengard::beginGsDmaSource(drakengard::gsMetricPath()!=nullptr,tagAddr,chcr);"
    "GIF source chain entry")
drakengard_replace_pinned(memory_real_status
    "                            chainBuf.insert(chainBuf.end(), base2 + src, base2 + src + chunk);"
    "                            if(channelBase==0x1000a000u) drakengard::appendGsDmaSource(chainBuf.size(),src,chunk,scratch);\n                            chainBuf.insert(chainBuf.end(), base2 + src, base2 + src + chunk);"
    "GIF source chain span")
drakengard_replace_pinned(memory_real_status
    "                        ++tagsProcessed;"
    "                        ++tagsProcessed;\n                        if(channelBase==0x1000a000u) drakengard::markGsDmaTag(currentTagAddr);"
    "GIF source DMA tag")
drakengard_replace_pinned(memory_real_status
    "                            m_pendingGifTransfers.push_back(std::move(pt));"
    "                            drakengard::queueGsDmaSource(pt.chainData.data(),pt.chainData.size());\n                            m_pendingGifTransfers.push_back(std::move(pt));"
    "GIF source queue identity")
include("${CMAKE_CURRENT_LIST_DIR}/caim_vif_trace.cmake")
drakengard_trace_caim_memory(memory_real_status)
include("${CMAKE_CURRENT_LIST_DIR}/gs_cpu_fifo.cmake")
drakengard_fifo_memory(memory_real_status)

# Opt-in asynchronous VIF1/VU1 worker (DRAKENGARD_VIF1_THREAD=1).
file(READ "${CMAKE_SOURCE_DIR}/ps2xRuntime/include/runtime/ps2_memory.h" memory_header)
drakengard_replace_pinned(memory_header
    "#include <mutex>\n\n#include \"gs/ps2_gif_arbiter.h\""
    "#include <mutex>\n\n#include \"${REPO_ROOT}/native/runner/vif1_worker.h\"\n#include \"runtime/gs/ps2_gif_arbiter.h\""
    "PS2Memory VIF1 worker header include")
drakengard_replace_pinned(memory_header
    "    void processPendingTransfers();\n    std::vector<uint32_t> consumeCompletedDmacCauses();\n\n    int pollDmaRegisters();"
    [=[    void processPendingTransfers();
    std::vector<uint32_t> consumeCompletedDmacCauses();

    // Opt-in VIF1/VU1 worker: a channel 1 kick snapshots its source data and
    // runs VIF1 commands and VU1 microprograms on a dedicated thread. Sync
    // points wait for the queued jobs before touching VIF1, VU1 or GS state.
    void setVif1Threaded(bool enabled);
    bool vif1Threaded() const { return m_vif1Threaded.load(std::memory_order_acquire); }
    void waitForVif1(std::source_location location = std::source_location::current()) const;
    bool onVif1Worker() const;
    using Vu0FbrstProvider = std::function<uint32_t()>;
    void setVu0FbrstProvider(Vu0FbrstProvider provider) { m_vu0FbrstProvider = std::move(provider); }
    uint32_t vif1JobVu0Fbrst() const { return m_vif1JobVu0Fbrst; }
    void setVif1CompletionNotifier(std::function<void()> notifier) { m_vif1CompletionNotifier = std::move(notifier); }
    void setVif1WorkerStopBits(uint32_t bits) { m_vif1WorkerStopBits.store(bits, std::memory_order_release); }
    uint32_t vif1VpuStatForEe(uint32_t current);
    uint64_t vif1QueuedCount() const { return m_vif1Worker.queuedCount(); }
    uint64_t vif1DoneCount() const { return m_vif1Worker.doneCount(); }

    int pollDmaRegisters();]=]
    "PS2Memory VIF1 worker API")
drakengard_replace_pinned(memory_header
    "    std::mutex m_completedDmacMutex;\n    std::vector<uint32_t> m_completedDmacCauses;"
    [=[    std::mutex m_completedDmacMutex;
    std::vector<uint32_t> m_completedDmacCauses;

    drakengard::Vif1Worker m_vif1Worker;
    drakengard::Vif1CompletionTracker m_vif1Completion;
    std::atomic<bool> m_vif1Threaded{false};
    std::atomic<uint32_t> m_vif1CompletedKicks{0};
    std::atomic<uint32_t> m_vif1WorkerStopBits{0};
    std::function<uint32_t()> m_vu0FbrstProvider;
    std::function<void()> m_vif1CompletionNotifier;
    uint32_t m_vif1JobVu0Fbrst = 0;]=]
    "PS2Memory VIF1 worker state")
drakengard_replace_pinned(memory_header
    "    void completeDmacChannel(uint32_t channelBase, uint32_t cause);\n    void queueCompletedDmacCause(uint32_t cause);"
    "    void completeDmacChannel(uint32_t channelBase, uint32_t cause);\n    void queueCompletedDmacCause(uint32_t cause);\n    void reapVif1Completion();"
    "PS2Memory VIF1 completion reap declaration")
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/private_headers/runtime")
file(WRITE "${CMAKE_BINARY_DIR}/private_headers/runtime/ps2_memory.h" "${memory_header}")

drakengard_replace_pinned(memory_real_status
    "PS2Memory::~PS2Memory()\n{\n    drakengard::GsCpuDrawFifo::memoryBound(this);"
    "PS2Memory::~PS2Memory()\n{\n    setVif1Threaded(false);\n    m_vif1CompletionNotifier = {};\n    drakengard::GsCpuDrawFifo::memoryBound(this);"
    "VIF1 worker teardown before memory release")
drakengard_replace_pinned(memory_real_status
    "bool PS2Memory::initialize(size_t ramSize)\n{"
    "bool PS2Memory::initialize(size_t ramSize)\n{\n    setVif1Threaded(false);"
    "VIF1 worker stop on memory reinitialization")
drakengard_replace_pinned(memory_real_status
    "    if (const uint8_t *ptr = mapRange(PS2_VU1_CODE_BASE, PS2_VU1_CODE_SIZE, m_vu1Code))\n    {\n        return ptr;\n    }\n    return mapRange(PS2_VU1_DATA_BASE, PS2_VU1_DATA_SIZE, m_vu1Data);"
    "    if (const uint8_t *ptr = mapRange(PS2_VU1_CODE_BASE, PS2_VU1_CODE_SIZE, m_vu1Code))\n    {\n        waitForVif1();\n        return ptr;\n    }\n    if (const uint8_t *ptr = mapRange(PS2_VU1_DATA_BASE, PS2_VU1_DATA_SIZE, m_vu1Data))\n    {\n        waitForVif1();\n        return ptr;\n    }\n    return nullptr;"
    "VIF1 worker wait on VU1 memory access")
drakengard_replace_pinned(memory_real_status
    "    if (isGsPrivReg(address))\n    {\n        uint32_t off = address & 7;"
    "    if (isGsPrivReg(address))\n    {\n        waitForVif1();\n        reapVif1Completion();\n        uint32_t off = address & 7;"
    "VIF1 worker wait on 32-bit GS privileged read")
drakengard_replace_pinned(memory_real_status
    "    if (isGsPrivReg(address))\n    {\n        const uint32_t regOff = (address - PS2_GS_PRIV_REG_BASE) & ~0x7u;\n        if (regOff == kGsCsrRegOffset)\n        {\n            return gs_regs.csr.load();"
    "    if (isGsPrivReg(address))\n    {\n        waitForVif1();\n        reapVif1Completion();\n        const uint32_t regOff = (address - PS2_GS_PRIV_REG_BASE) & ~0x7u;\n        if (regOff == kGsCsrRegOffset)\n        {\n            return gs_regs.csr.load();"
    "VIF1 worker wait on 64-bit GS privileged read")
drakengard_replace_pinned(memory_real_status
    "    if (isGsPrivReg(address))\n    {\n        const uint32_t regOff = (address - PS2_GS_PRIV_REG_BASE) & ~0x7u;\n        if (regOff == kGsCsrRegOffset)\n        {\n            // CSR: bits 0..1 are write-one-to-clear status bits. Done as a single"
    "    if (isGsPrivReg(address))\n    {\n        waitForVif1();\n        reapVif1Completion();\n        const uint32_t regOff = (address - PS2_GS_PRIV_REG_BASE) & ~0x7u;\n        if (regOff == kGsCsrRegOffset)\n        {\n            // CSR: bits 0..1 are write-one-to-clear status bits. Done as a single"
    "VIF1 worker wait on 64-bit GS privileged write")
drakengard_replace_pinned(memory_real_status
    "    if (!scratch && physAddr == 0x10005000u) // VIF1_FIFO\n    {\n        alignas(16) uint8_t fifoData[16];"
    "    if (!scratch && physAddr == 0x10005000u) // VIF1_FIFO\n    {\n        waitForVif1();\n        reapVif1Completion();\n        alignas(16) uint8_t fifoData[16];"
    "VIF1 worker wait on VIF1 FIFO store")
drakengard_replace_pinned(memory_real_status
    "bool PS2Memory::writeIORegister(uint32_t address, uint32_t value)\n{\n    diagnoseEeSifRegisterWrite(address, value);"
    "bool PS2Memory::writeIORegister(uint32_t address, uint32_t value)\n{\n    if (m_vif1Threaded.load(std::memory_order_acquire))\n    {\n        const bool vifRegister = (address >= 0x10003C00u && address < 0x10003E00u);\n        const bool gifRegister = (address >= 0x10003000u && address < 0x10003100u);\n        const bool vif1Channel = (address >= 0x10009000u && address < 0x10009100u);\n        if (vifRegister || gifRegister || vif1Channel || isGsPrivReg(address))\n            { waitForVif1(); reapVif1Completion(); }\n    }\n    diagnoseEeSifRegisterWrite(address, value);"
    "VIF1 worker wait on VIF1/GIF register writes")
drakengard_replace_pinned(memory_real_status
    "uint32_t PS2Memory::readIORegister(uint32_t address)\n{\n    if (auto value = drakengard::eeIpuRead(address)) return *value;"
    "uint32_t PS2Memory::readIORegister(uint32_t address)\n{\n    if (m_vif1Threaded.load(std::memory_order_acquire))\n    {\n        if (address == 0x1000E010u)\n        {\n            reapVif1Completion();\n        }\n        else if ((address >= 0x10003C00u && address < 0x10003E00u) ||\n                 (address >= 0x10003000u && address < 0x10003100u) ||\n                 (address >= 0x10009000u && address < 0x10009100u) ||\n                 isGsPrivReg(address))\n        {\n            waitForVif1();\n            reapVif1Completion();\n        }\n    }\n    if (auto value = drakengard::eeIpuRead(address)) return *value;"
    "VIF1 worker wait on VIF1/GIF register reads and D_STAT reap")
drakengard_replace_pinned(memory_real_status
    "    // 64-bit IO read: compose from the two adjacent 32-bit IO register slots\n    // to avoid any side-effects from read32 handlers.\n    if (isIoRegister(address))\n    {\n        uint32_t lo = m_ioRegisters.count(address) ? m_ioRegisters[address] : 0u;"
    "    // 64-bit IO read: compose from the two adjacent 32-bit IO register slots\n    // to avoid any side-effects from read32 handlers.\n    if (isIoRegister(address))\n    {\n        if (m_vif1Threaded.load(std::memory_order_acquire))\n        {\n            if ((address >= 0x10003C00u && address < 0x10003E00u) ||\n                (address >= 0x10003000u && address < 0x10003100u) ||\n                (address >= 0x10009000u && address < 0x10009100u))\n                waitForVif1();\n            reapVif1Completion();\n        }\n        uint32_t lo = m_ioRegisters.count(address) ? m_ioRegisters[address] : 0u;"
    "VIF1 worker wait on 64-bit IO register reads")
drakengard_replace_pinned(memory_real_status
    "bool PS2Memory::tryProcessScratchpadDma(uint32_t channelBase, uint32_t chcr)\n{\n    static constexpr uint32_t kSprFromChannel = 0x1000D000u;"
    "bool PS2Memory::tryProcessScratchpadDma(uint32_t channelBase, uint32_t chcr)\n{\n    if (m_vif1Threaded.load(std::memory_order_acquire))\n    {\n        const auto madrIt = m_ioRegisters.find(channelBase + 0x10u);\n        const uint32_t madr = madrIt == m_ioRegisters.end() ? 0u : madrIt->second;\n        if (madr >= PS2_VU1_CODE_BASE && madr < PS2_VU1_DATA_BASE + PS2_VU1_DATA_SIZE)\n        {\n            waitForVif1();\n            reapVif1Completion();\n        }\n    }\n    static constexpr uint32_t kSprFromChannel = 0x1000D000u;"
    "VIF1 worker wait on SPR DMA touching VU1 memory")
drakengard_replace_pinned(memory_real_status
    "void PS2Memory::processPendingTransfers()\n{\n    const bool hadGif = !m_pendingGifTransfers.empty();"
    "void PS2Memory::processPendingTransfers()\n{\n    const bool vif1Threaded = m_vif1Threaded.load(std::memory_order_acquire) && m_vif1Worker.running();\n    const bool hadGif = !m_pendingGifTransfers.empty();\n    if (hadGif && vif1Threaded)\n    {\n        waitForVif1();\n        reapVif1Completion();\n    }"
    "VIF1 worker PATH3 drain before worker queue")
drakengard_replace_pinned(memory_real_status
    "    m_pendingGifTransfers.clear();\n\n    const bool hadVif0 = !m_pendingVif0Transfers.empty();"
    "    m_pendingGifTransfers.clear();\n\n    if (m_gifArbiter && vif1Threaded && hadGif)\n        m_gifArbiter->drain();\n\n    const bool hadVif0 = !m_pendingVif0Transfers.empty();"
    "VIF1 worker PATH3 drain before queueing VIF1")
drakengard_replace_pinned(memory_real_status
    "    const bool hadVif1 = !m_pendingVif1Transfers.empty();\n    for (auto &p : m_pendingVif1Transfers)\n    {"
    "    const bool hadVif1 = !m_pendingVif1Transfers.empty();\n    std::vector<std::vector<uint8_t>> vif1Jobs;\n    const uint32_t vif1Vu0Fbrst = (vif1Threaded && hadVif1 && m_vu0FbrstProvider) ? m_vu0FbrstProvider() : 0u;\n    for (auto &p : m_pendingVif1Transfers)\n    {\n        if (vif1Threaded)\n        {\n            std::vector<uint8_t> data;\n            if (!p.chainData.empty())\n            {\n                data = std::move(p.chainData);\n            }\n            else if (p.qwc > 0)\n            {\n                uint32_t srcPhys = 0u;\n                const uint64_t bytes64 = static_cast<uint64_t>(p.qwc) * 16ull;\n                const uint32_t sizeBytes = (bytes64 > 0xFFFFFFFFull) ? 0xFFFFFFFFu : static_cast<uint32_t>(bytes64);\n                try\n                {\n                    srcPhys = translateAddress(p.srcAddr);\n                }\n                catch (const std::exception &)\n                {\n                    continue;\n                }\n                data = p.fromScratchpad\n                    ? drakengard::vif1SnapshotTransfer(m_scratchpad, PS2_SCRATCHPAD_SIZE, srcPhys, sizeBytes)\n                    : drakengard::vif1SnapshotTransfer(m_rdram, PS2_RAM_SIZE, srcPhys, sizeBytes);\n            }\n            if (!data.empty())\n                vif1Jobs.push_back(std::move(data));\n            continue;\n        }"
    "VIF1 worker source snapshot at kick")
drakengard_replace_pinned(memory_real_status
    "    m_pendingVif1Transfers.clear();\n\n    if (m_gifArbiter)\n        m_gifArbiter->drain();"
    [=[    m_pendingVif1Transfers.clear();

    bool hadVif1Deferred = false;
    if (vif1Threaded && !vif1Jobs.empty())
    {
        hadVif1Deferred = true;
        m_vif1Completion.addJobs(static_cast<uint32_t>(vif1Jobs.size()));
        for (auto &data : vif1Jobs)
        {
            m_vif1Worker.submit([this, data = std::move(data), vif1Vu0Fbrst]() {
                m_vif1JobVu0Fbrst = vif1Vu0Fbrst;
                auto finish = [this]() {
                    if (m_vif1Completion.jobFinished())
                    {
                        m_vif1CompletedKicks.fetch_add(1u, std::memory_order_release);
                        if (m_vif1CompletionNotifier)
                            m_vif1CompletionNotifier();
                    }
                };
                try
                {
                    processVIF1Data(data.data(), static_cast<uint32_t>(data.size()));
                    if (m_gifArbiter)
                        m_gifArbiter->drain();
                }
                catch (...)
                {
                    finish();
                    throw;
                }
                finish();
            });
        }
    }

    if (m_gifArbiter && !vif1Threaded)
        m_gifArbiter->drain();]=]
    "VIF1 worker job queue and deferred completion")
drakengard_replace_pinned(memory_real_status
    "    if (hadVif1)\n    {\n        raiseDStatChannel(1u); // VIF1 channel\n        queueCompletedDmacCause(1u);\n        m_ioRegisters[VIF1_CHANNEL + 0x00] &= ~0x100u;\n        m_ioRegisters[VIF1_CHANNEL + 0x20] = 0;\n    }"
    "    if (hadVif1 && !hadVif1Deferred)\n    {\n        raiseDStatChannel(1u); // VIF1 channel\n        queueCompletedDmacCause(1u);\n        m_ioRegisters[VIF1_CHANNEL + 0x00] &= ~0x100u;\n        m_ioRegisters[VIF1_CHANNEL + 0x20] = 0;\n    }"
    "VIF1 worker deferred channel completion")
drakengard_replace_pinned(memory_real_status
    "    std::lock_guard<std::mutex> lock(m_completedDmacMutex);\n    std::vector<uint32_t> causes;\n    causes.swap(m_completedDmacCauses);"
    "    if (m_vif1Threaded.load(std::memory_order_acquire))\n        reapVif1Completion();\n    std::lock_guard<std::mutex> lock(m_completedDmacMutex);\n    std::vector<uint32_t> causes;\n    causes.swap(m_completedDmacCauses);"
    "VIF1 worker completion reap before DMAC causes")
drakengard_replace_pinned(memory_real_status
    "void PS2Memory::submitGifPacket(GifPathId pathId, const uint8_t *data, uint32_t sizeBytes, bool drainImmediately, bool path2DirectHl)\n{\n    if (!data || sizeBytes < 16)"
    "void PS2Memory::submitGifPacket(GifPathId pathId, const uint8_t *data, uint32_t sizeBytes, bool drainImmediately, bool path2DirectHl)\n{\n    if (m_vif1Threaded.load(std::memory_order_acquire) && !onVif1Worker())\n    {\n        waitForVif1();\n        reapVif1Completion();\n    }\n    if (!data || sizeBytes < 16)"
    "VIF1 worker wait for EE GIF submissions")
drakengard_replace_pinned(memory_real_status
    "void PS2Memory::flushMaskedPath3Packets(bool drainImmediately)\n{\n    if (m_path3Masked || m_path3MaskedFifo.empty())"
    "void PS2Memory::flushMaskedPath3Packets(bool drainImmediately)\n{\n    if (m_vif1Threaded.load(std::memory_order_acquire) && !onVif1Worker())\n    {\n        waitForVif1();\n        reapVif1Completion();\n    }\n    if (m_path3Masked || m_path3MaskedFifo.empty())"
    "VIF1 worker wait for masked PATH3 flush")
drakengard_replace_pinned(memory_real_status
    "bool PS2Memory::tryProcessNativeGifImageUploadChain(GS &gs, uint32_t tadr, uint32_t chcr)\n{"
    "bool PS2Memory::tryProcessNativeGifImageUploadChain(GS &gs, uint32_t tadr, uint32_t chcr)\n{\n    waitForVif1();\n    reapVif1Completion();"
    "VIF1 worker wait for native GIF image upload")
drakengard_replace_pinned(memory_real_status
    "bool PS2Memory::tryProcessNativeGifPackedChain(GS &gs, uint32_t tadr, uint32_t chcr)\n{"
    "bool PS2Memory::tryProcessNativeGifPackedChain(GS &gs, uint32_t tadr, uint32_t chcr)\n{\n    waitForVif1();\n    reapVif1Completion();"
    "VIF1 worker wait for native GIF packed chain")
set(vif1_worker_methods [=[
bool PS2Memory::onVif1Worker() const
{
    return m_vif1Worker.onWorkerThread();
}

void PS2Memory::setVif1Threaded(bool enabled)
{
    const bool current = m_vif1Threaded.load(std::memory_order_acquire);
    if (enabled == current)
    {
        if (!enabled)
        {
            if (m_vif1Worker.running())
                m_vif1Worker.stop();
        }
        return;
    }
    if (!enabled)
    {
        m_vif1Threaded.store(false, std::memory_order_release);
        m_vif1Worker.stop();
        m_vif1Completion.reset();
        m_vif1CompletedKicks.store(0u, std::memory_order_release);
        return;
    }
    m_vif1Completion.reset();
    m_vif1CompletedKicks.store(0u, std::memory_order_release);
    m_vif1Worker.start();
    m_vif1Threaded.store(true, std::memory_order_release);
}

void PS2Memory::waitForVif1(std::source_location location) const
{
    if (!m_vif1Threaded.load(std::memory_order_acquire) || onVif1Worker())
        return;
    m_vif1Worker.waitIdle(location);
}

void PS2Memory::reapVif1Completion()
{
    const uint32_t completed = m_vif1CompletedKicks.exchange(0u, std::memory_order_acq_rel);
    if (completed == 0u)
        return;
    static constexpr uint32_t kVif1Channel = 0x10009000u;
    static constexpr uint32_t kDStat = 0x1000E010u;
    m_ioRegisters[kVif1Channel] &= ~0x100u;
    m_ioRegisters[kVif1Channel + 0x20u] = 0u;
    uint32_t dstat = m_ioRegisters.count(kDStat) ? m_ioRegisters[kDStat] : 0u;
    dstat |= 1u << 1u;
    const uint32_t status = dstat & 0x3FFu;
    const uint32_t mask = (dstat >> 16u) & 0x3FFu;
    if ((status & mask) != 0u)
        dstat |= 1u << 31u;
    else
        dstat &= ~(1u << 31u);
    m_ioRegisters[kDStat] = dstat;
    for (uint32_t i = 0u; i < completed; ++i)
        queueCompletedDmacCause(1u);
}

uint32_t PS2Memory::vif1VpuStatForEe(uint32_t current)
{
    if (!m_vif1Threaded.load(std::memory_order_acquire) || onVif1Worker())
        return current;
    waitForVif1();
    return (current & ~0x0600u) | (m_vif1WorkerStopBits.load(std::memory_order_acquire) & 0x0600u);
}
]=])
string(APPEND memory_real_status "${vif1_worker_methods}")
file(CONFIGURE OUTPUT "${memory_file}"
    CONTENT "#include <cstdlib>\n#include \"caim_vif_trace.h\"\n#include \"gs_production_metrics.h\"\n#include \"strict_device_error.h\"\n#include \"sif_diagnostic.h\"\n#include \"ipu_diagnostic.h\"\n#include \"iop_bridge.h\"\n#include \"empty_gif_chain.h\"\n${memory_real_status}" @ONLY)
set_source_files_properties("${memory_file}" TARGET_DIRECTORY ps2_runtime PROPERTIES
    INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/ps2xRuntime/src/lib")
get_target_property(runtime_sources ps2_runtime SOURCES)
list(FILTER runtime_sources EXCLUDE REGEX "/ps2_memory[.]cpp$")
set_property(TARGET ps2_runtime PROPERTY SOURCES "${runtime_sources}")
target_sources(ps2_runtime PRIVATE "${memory_file}")
