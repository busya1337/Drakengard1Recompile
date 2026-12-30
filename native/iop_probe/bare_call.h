#pragma once
#include "core/iop_memory.h"
#include "core/iop_cpu.h"
#include "imports/iop_imports.h"
#include "iop_data_bus.h"
#include "iop_diagnostics.h"
#include "execution_budget.h"
#include "../runner/reference_trace.h"

struct BareCallResult { uint32_t value{}; uint64_t instructions{}; bool completed{true}; };
struct BareCallState {
    ps2x::iop::detail::IopCpuState cpu;
    const ps2x::iop::detail::IopMemory* memory{};
    uint64_t instructions{}; uint32_t codeBegin{}, codeEnd{}, entry{}, gp{}, argument{};
    IopExecutionBudget budget;
    bool wasRomCode{};
};

// Execute owned RAM code or an explicitly enabled, reviewed ROM code window.
// Unknown imports, hardware,
// exceptions and the instruction budget are explicit blockers, never zero returns.
inline BareCallResult bareCall(ps2x::iop::detail::IopMemory& memory, uint32_t entry,
                              uint32_t gp, uint32_t argument, uint32_t codeBegin, uint32_t codeEnd,
                              const IopDevices& devices = {}, BareCallState* resumed = nullptr,
                              uint32_t sliceInstructions = 8000000) {
    using namespace ps2x::iop::detail;
    IopCpuCore core(memory);
    IopImportRegistry imports(memory);
    IopDataBus bus(memory, devices);
    auto* interrupts = devices.interrupts;
    auto* exceptions = devices.exceptions;
    if (!sliceInstructions || sliceInstructions > 8000000 || (!resumed && sliceInstructions != 8000000))
        throw std::runtime_error("Invalid bounded IOP instruction slice");
    BareCallState local;
    auto& state = resumed ? *resumed : local;
    auto& cpu = state.cpu;
    constexpr uint32_t ReturnBoundary = 0xfffffffcu;
    if (!state.memory) {
        state.memory = &memory; state.codeBegin = codeBegin; state.codeEnd = codeEnd;
        state.entry = entry; state.gp = gp; state.argument = argument;
        cpu.pc = entry; cpu.gpr[4] = argument; cpu.gpr[28] = gp;
        cpu.cop0[15] = 0x1f; // Immutable IOP R3000A revision, pinned PCSX2 reset contract.
        cpu.gpr[29] = IopMemory::RamSize - 4096;
        cpu.gpr[31] = ReturnBoundary;
    } else if (state.memory != &memory || state.codeBegin != codeBegin || state.codeEnd != codeEnd ||
               state.entry != entry || state.gp != gp || state.argument != argument) {
        throw std::runtime_error("IOP resume context changed its memory or call contract");
    }
    struct TracePoll { uint32_t delta; ~TracePoll() { drakengard::trace::pollControl(delta); } } tracePoll{sliceInstructions};
    const uint64_t sliceBegin = state.instructions;
    for (auto& steps = state.instructions; steps < state.budget.deadline() && steps - sliceBegin < sliceInstructions; ++steps) {
        if (cpu.pc == ReturnBoundary) return {cpu.gpr[2], steps};
        if ((state.budget.inReboot() || state.budget.inRuntime()) && steps % 1000000 == 0)
            std::cerr << (state.budget.inRuntime() ? "[iop-runtime-progress] instructions=" : "[iop-reboot-progress] instructions=")
                      << steps << " pc=0x" << std::hex << cpu.pc
                      << " a0=0x" << cpu.gpr[4] << " a1=0x" << cpu.gpr[5] << std::dec << '\n';
        if (interrupts) {
            const bool pending = interrupts->pending(memory);
            if (pending) cpu.cop0[13] |= 0x400u;
            else cpu.cop0[13] &= ~0x400u;
            // Poll at retired instruction boundaries, after any pending load has committed.
            // Branch-delay IRQ entry uses the core's actual BD/EPC handling.
            if (pending && (cpu.cop0[12] & 0x401u) == 0x401u && !cpu.pendingLoad) {
                if (!exceptions || !exceptions->enterInterrupt(memory, cpu, core))
                    interrupts->checkDelivery(memory);
            }
        }
        const uint32_t physical = IopMemory::physicalAddress(cpu.pc);
        const bool vector = exceptions && exceptions->vectorOwns(memory, physical);
        const bool romCode = devices.rom && devices.rom->ownsCode(cpu.pc);
        const bool moduleCode = devices.ramCode && devices.ramCode->allows(memory, cpu.pc);
        if (!romCode && !moduleCode && (((physical < codeBegin || uint64_t(physical) + 4 > codeEnd) && !vector) || (cpu.pc & 3) ||
            !memory.ownsRamRange(physical, 4))) {
            std::cerr << "[bootstrap-execution-blocker] steps=" << steps << " pc=0x" << std::hex << cpu.pc
                      << " physical=0x" << physical << " ra=0x" << cpu.gpr[31]
                      << " a0=0x" << cpu.gpr[4] << " a1=0x" << cpu.gpr[5]
                      << " a2=0x" << cpu.gpr[6] << " a3=0x" << cpu.gpr[7]
                      << " sp=0x" << cpu.gpr[29] << std::dec << '\n';
            throw std::runtime_error("Execution left owned bootstrap code RAM");
        }
        // Fetch uses the core's actual instruction decoder. Undo its temporary
        // backing slot on every exit, including bus/core errors. Nested ROM data
        // staging restores this instruction first, then this scope restores RAM.
        struct FetchRestore {
            IopMemory& memory;
            std::optional<std::pair<uint32_t, uint32_t>> slot;
            ~FetchRestore() { if (slot) memory.write32(slot->first, slot->second); }
        } fetch{memory, {}};
        if (romCode) fetch.slot = devices.rom->stage(memory, cpu.pc, 0x23);
        const bool traceOn = drakengard::trace::active();
        if (!romCode) {
            if (const auto call = imports.decode(cpu.pc)) {
                if (traceOn)
                    drakengard::trace::emit(drakengard::trace::Kind::IopImportUnresolved,
                        memory.read32(cpu.pc), call->ordinal, uint32_t(call->library.size()),
                        call->version, cpu.pc, 0, steps);
                iop_diagnostics::unresolvedImport(memory, cpu, *call, codeBegin, codeEnd);
            }
        }
        const uint32_t instruction = memory.read32(cpu.pc);
        const auto effects = bus.prepare(cpu, instruction, steps);
        const uint32_t pcBefore = cpu.pc;
        const uint32_t previous = pcBefore;
        const uint32_t opcode = instruction >> 26;
        const bool tracedStore = traceOn &&
            (opcode == 0x28 || opcode == 0x29 || opcode == 0x2b || opcode == 0x2e);
        const uint32_t storeAddress = tracedStore ?
            IopMemory::physicalAddress(cpu.gpr[(instruction >> 21) & 31] +
                static_cast<uint32_t>(static_cast<int16_t>(instruction))) : UINT32_MAX;
        uint32_t branchTarget = UINT32_MAX;
        if (traceOn) {
            if (opcode == 2 || opcode == 3)
                branchTarget = ((pcBefore + 4) & 0xf0000000u) | ((instruction & 0x03ffffffu) << 2);
            else if (opcode == 0 && (instruction & 0x3fu) == 9)
                branchTarget = cpu.gpr[(instruction >> 21) & 31];
        }
        const bool running = core.executeInstruction(cpu);
        bus.complete(cpu, effects);
        if (!cpu.exception && running && traceOn) {
            const bool nowRomCode = devices.rom && devices.rom->ownsCode(cpu.pc);
            if (state.wasRomCode && !nowRomCode)
                drakengard::trace::emit(drakengard::trace::Kind::IopBootLastFetch, 0, 0, 0, 0, cpu.pc, 0, steps);
            state.wasRomCode = nowRomCode;
            if (branchTarget != UINT32_MAX) {
                const uint32_t target = IopMemory::physicalAddress(branchTarget);
                if (target < IopMemory::RamSize && memory.ownsRamRange(target, 8)) {
                    auto cached = drakengard::trace::importCache(pcBefore);
                    auto findStub = [&memory](uint32_t slot, drakengard::trace::ImportStubInfo& match) {
                        const uint32_t begin = slot > 0x4000u ? slot - 0x4000u : 0x80u;
                        std::vector<drakengard::trace::ImportStubInfo> stubs;
                        for (uint32_t table = slot & ~3u; table >= begin && table >= 0x80u; table -= 4) {
                            stubs.clear();
                            if (drakengard::trace::readImportTableStubs(
                                    table, IopMemory::RamSize,
                                    [&memory](uint32_t at) { return memory.read32(at); }, stubs)) {
                                const auto found = std::find_if(stubs.begin(), stubs.end(),
                                    [slot](const auto& item) { return item.address == slot; });
                                if (found != stubs.end()) {
                                    match = *found;
                                    drakengard::trace::registerDiscoveredImportTable(table, stubs);
                                    return true;
                                }
                            }
                            if (table < 4) break;
                        }
                        return false;
                    };
                    cached = drakengard::trace::resolveBranchImport(
                        cached, pcBefore, target,
                        [&memory](uint32_t at) { return memory.read32(at); }, findStub);
                    drakengard::trace::cacheImportCall(cached);
                    if (cached.valid == 1)
                        drakengard::trace::emitCounted(drakengard::trace::Kind::IopImportCall,
                            cached.libLo, cached.libHi, cached.ordinal, target, pcBefore, steps);
                }
            }
            if (tracedStore && storeAddress < IopMemory::RamSize) {
                const auto stub = drakengard::trace::knownStub(storeAddress);
                if (stub.used)
                    drakengard::trace::notePatchedStub(stub.libLo, stub.libHi, stub.ordinal,
                                                       stub.address, previous, steps);
            }
        }
        // A retired NOP after a jump to itself leaves the R3000 at the same PC.
        // Consume whole pairs only inside a quiet interval. Leave the next device
        // edge to the regular path, including the first sample and every IRQ.
        if (previous == 0xbba0u && cpu.pc == 0xbb9cu && instruction == 0 &&
            running && !cpu.exception && !cpu.pendingLoad && !cpu.branchPending &&
            !cpu.stopped && !cpu.yielded && state.budget.inRuntime() &&
            devices.timers && devices.voices && interrupts && !interrupts->pending(memory) &&
            memory.read32(cpu.pc) == 0x08002ee7u && memory.read32(previous) == 0 &&
            (!(memory.read32(0x1f8010c8u) & 0x01000000u) ||
                (devices.dma && devices.dma->spuWaitingForSample(0))) &&
            (!(memory.read32(0x1f801508u) & 0x01000000u) ||
                (devices.dma && devices.dma->spuWaitingForSample(1))) &&
            !((memory.read32(0x1f8010b8u) | memory.read32(0x1f801548u) |
               memory.read32(0x1f801558u)) & 0x01000000u)) {
            const auto span = (std::min<uint64_t>)({state.budget.deadline() - steps - 1u,
                sliceInstructions - (steps - sliceBegin) - 1u,
                devices.timers->quietCycles(), devices.voices->quietCycles()}) & ~uint64_t{1};
            if (span) {
                if (devices.timers->advance(static_cast<uint32_t>(span)))
                    throw std::runtime_error("Unexpected IOP timer edge during idle interval");
                steps += span;
                bus.complete(cpu, IopDataBus::Effects{});
            }
        }
        if (!cpu.exception && effects.bootEndRise && state.budget.inReboot() &&
            devices.sif->observedBootEnds() == 2) {
            state.budget.retiredRebootCompletion(steps + 1);
            std::cerr << "[iop-runtime-budget] begin=" << steps + 1 << " deadline=" << state.budget.deadline()
                      << "; actual post-reboot BOOTEND retired\n";
        }
        if (romCode && previous == 0xbfc4a000 && !cpu.exception && running && !cpu.stopped && !cpu.yielded) {
            std::cerr << "[iop-rom-entry] pc=0xbfc4a000 first instruction retired; steps=" << steps << '\n';
            if (state.budget.retiredRebootEntry(steps + 1))
                std::cerr << "[iop-reboot-budget] begin=" << steps << " deadline=" << state.budget.deadline()
                          << "; monotonic counter, single guest reboot phase\n";
            drakengard::trace::emit(drakengard::trace::Kind::IopBootFirstFetch, 0, 0, 0, 0, previous, 0, steps);
        }
        if (interrupts) {
            if (interrupts->pending(memory)) cpu.cop0[13] |= 0x400u;
            else cpu.cop0[13] &= ~0x400u;
            const bool enabled = (cpu.cop0[12] & 0x401u) == 0x401u;
            if (!exceptions) interrupts->checkDelivery(memory, enabled);
        }
        const bool ownedSyscall = cpu.exception && exceptions && exceptions->enterSyscall(memory, cpu, instruction);
        if (!running || (cpu.exception && !ownedSyscall) || cpu.stopped || cpu.yielded) {
            iop_diagnostics::stoppedCpu(memory, cpu, steps, previous, instruction);
        }
    }
    if (cpu.pc == ReturnBoundary) return {cpu.gpr[2], state.instructions};
    if (state.instructions < state.budget.deadline()) return {0, state.instructions, false};
    std::cerr << "[iop-budget-exhausted] phase=" << (state.budget.inRuntime() ? "runtime" : state.budget.inReboot() ? "reboot" : "boot")
              << " instructions=" << state.instructions << " deadline=" << state.budget.deadline() << '\n';
    iop_diagnostics::exhaustedBudget(memory, cpu, devices.cache ? devices.cache->isolatedStores : 0);
}
