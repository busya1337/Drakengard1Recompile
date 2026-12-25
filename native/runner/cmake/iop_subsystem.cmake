include_guard(GLOBAL)

include("${CMAKE_CURRENT_LIST_DIR}/pinned_patch.cmake")

function(drakengard_patch_hle_iop_subsystem_source input_cpp output_cpp)
    file(READ "${input_cpp}" code)
    drakengard_replace_pinned(code
        "#include \"emulator/iop_emulator.h\""
        "#include \"native_iop_ram.h\""
        "IOP emulator include")
    drakengard_replace_pinned(code
        "        detail::IopEmulator emulator;"
        "        drakengard::NativeIopRam ram;"
        "IOP emulator member")
    drakengard_replace_pinned(code "m_impl->emulator.reset();" "m_impl->ram.reset();" "IOP reset")
    drakengard_replace_pinned(code
        "            : host(hostRef),\n              emulator(hostRef)"
        "            : host(hostRef)"
        "IOP constructor initializer")

    set(old "ModuleLoadResult IopSubsystem::loadModule(std::string_view path, const void *arguments, uint32_t argumentSize)\n    {")
    string(FIND "${code}" "${old}" start)
    if(start LESS 0)
        message(FATAL_ERROR "Pinned IOP loadModule entry changed")
    endif()
    string(FIND "${code}" "\n    ModuleLoadResult IopSubsystem::loadModuleBuffer" after)
    if(after LESS 0 OR after LESS_EQUAL start)
        message(FATAL_ERROR "Pinned IOP loadModule boundary changed")
    endif()
    string(SUBSTRING "${code}" 0 ${start} prefix)
    string(SUBSTRING "${code}" ${after} -1 suffix)
    set(code "${prefix}ModuleLoadResult IopSubsystem::loadModule(std::string_view path, const void *arguments, uint32_t argumentSize)\n    {\n        (void)arguments;\n        (void)argumentSize;\n        const ParsedPs2Path parsed = parsePs2Path(path);\n        if (!parsed) return {true, -1, -1};\n        ModuleLoadResult hle = m_impl->moduleManager.loadHle(path);\n        if (hle.moduleId > 0) m_impl->rebuildRoutes();\n        else m_impl->recordLoadOutcome(path, false);\n        return hle;\n    }\n${suffix}")

    # Replace each function body by matching its complete, reviewed original text.
    set(old "        return m_impl->emulator.loadModuleBuffer(guestAddress, arguments, argumentSize);")
    drakengard_replace_pinned(code "${old}" "        (void)guestAddress;\n        (void)arguments;\n        (void)argumentSize;\n        return ModuleLoadResult{false, -1, -1};" "IOP loadModuleBuffer")
    set(old "        if (m_impl->moduleManager.stopHle(moduleId, result))\n        {\n            m_impl->rebuildRoutes();\n            return true;\n        }\n        if (!m_impl->emulator.stopModule(moduleId, result))\n            return false;\n        m_impl->moduleManager.observePhysicalStop(moduleId);\n        m_impl->rebuildRoutes();\n        return true;")
    drakengard_replace_pinned(code "${old}" "        if (!m_impl->moduleManager.stopHle(moduleId, result)) return false;\n        m_impl->rebuildRoutes();\n        return true;" "IOP stopModule")
    drakengard_replace_pinned(code "        m_impl->emulator.runEeCycles(eeCycles);" "        (void)eeCycles;" "IOP runEeCycles")
    drakengard_replace_pinned(code "        if (m_impl->routes.find(sid) != m_impl->routes.end())\n        {\n            return true;\n        }\n        return m_impl->emulator.hasRpcServer(sid);" "        return m_impl->routes.find(sid) != m_impl->routes.end();" "IOP canBindRpc")
    drakengard_replace_pinned(code "        detail::IopService *hle = route != m_impl->routes.end() ? route->second : nullptr;\n\n        RpcResult emulated = m_impl->emulator.handleRpc(request);\n        if (emulated.handled || !hle)\n        {\n            return emulated;\n        }\n        return hle->handleRpc(request);" "        if (route != m_impl->routes.end()) return route->second->handleRpc(request);\n        return RpcResult{};" "IOP handleRpc")
    drakengard_replace_pinned(code "        m_impl->emulator.onSifTransfer(transfer);\n" "" "IOP SIF transfer")
    drakengard_replace_pinned(code "return m_impl->emulator.allocateMemory(size, alignment);" "return m_impl->ram.allocate(size, alignment);" "IOP allocation")
    drakengard_replace_pinned(code "return m_impl->emulator.freeMemory(address);" "return m_impl->ram.freeBlock(address);" "IOP free")
    drakengard_replace_pinned(code "return m_impl->emulator.readMemory(address, destination, size);" "return m_impl->ram.read(address, destination, size);" "IOP read")
    drakengard_replace_pinned(code "return m_impl->emulator.writeMemory(address, source, size);" "return m_impl->ram.write(address, source, size);" "IOP write")
    drakengard_replace_pinned(code "return m_impl->emulator.zeroMemory(address, size);" "return m_impl->ram.zero(address, size);" "IOP zero")
    drakengard_replace_pinned(code "return m_impl->emulator.isMemoryRange(address, size);" "return m_impl->ram.contains(address, size);" "IOP range")
    foreach(field cycles instructions loadedModuleCount threadCount rpcServerCount)
        if(field STREQUAL "cycles")
            set(line "snapshot.emulatorCycles = m_impl->emulator.cycles();")
        elseif(field STREQUAL "instructions")
            set(line "snapshot.emulatorInstructions = m_impl->emulator.instructions();")
        elseif(field STREQUAL "loadedModuleCount")
            set(line "snapshot.emulatorLoadedModules = m_impl->emulator.loadedModuleCount();")
        elseif(field STREQUAL "threadCount")
            set(line "snapshot.emulatorThreads = m_impl->emulator.threadCount();")
        else()
            set(line "snapshot.emulatorRpcServers = m_impl->emulator.rpcServerCount();")
        endif()
        drakengard_replace_pinned(code "${line}" "" "IOP debug snapshot ${field}")
    endforeach()
    string(FIND "${code}" "emulator." residual)
    string(FIND "${code}" "IopEmulator" type_residual)
    if(NOT residual LESS 0 OR NOT type_residual LESS 0)
        message(FATAL_ERROR "Residual IopEmulator reference in native HLE IopSubsystem")
    endif()
    file(CONFIGURE OUTPUT "${output_cpp}" CONTENT "${code}" @ONLY)
endfunction()

function(drakengard_patch_hle_mcserv_source input_cpp output_cpp)
    file(READ "${input_cpp}" code)
    drakengard_replace_pinned(code
        "#include \"../iop_service.h\""
        "#include \"iop_service.h\""
        "mcserv IOP service include")
    drakengard_replace_pinned(code
        "#include \"../rpc_reply.h\""
        "#include \"rpc_reply.h\""
        "mcserv RPC reply include")
    drakengard_replace_pinned(code
        "constexpr uint32_t kMcservVersion = 0x0205u;"
        "constexpr uint32_t kMcservVersion = 0x020au;"
        "mcserv version")
    drakengard_replace_pinned(code
        "constexpr uint32_t kMcmanVersion = 0x0206u;"
        "constexpr uint32_t kMcmanVersion = 0x020eu;"
        "mcman version")
    drakengard_replace_pinned(code
        "            ChangePriority,\n            Unknown,"
        "            ChangePriority,\n            GetSlotMax,\n            Unknown,"
        "mcserv GetSlotMax operation")
    drakengard_replace_pinned(code
        "            case 0x14u:\n                return Operation::ChangePriority;"
        "            case 0x14u:\n                return Operation::ChangePriority;\n            case 0x15u:\n                return Operation::GetSlotMax;"
        "mcserv GetSlotMax decode")
    drakengard_replace_pinned(code
        "                case Operation::ChangePriority:\n                    return kSucceeded;\n                default:"
        "                case Operation::ChangePriority:\n                    return kSucceeded;\n                case Operation::GetSlotMax:\n                    return 1;\n                default:"
        "mcserv GetSlotMax descriptor")
    string(FIND "${code}" "0x0205u" old_mcserv)
    string(FIND "${code}" "0x0206u" old_mcman)
    if(NOT old_mcserv LESS 0 OR NOT old_mcman LESS 0)
        message(FATAL_ERROR "Old pinned memory-card handshake version remains")
    endif()
    file(CONFIGURE OUTPUT "${output_cpp}" CONTENT "${code}" @ONLY)
endfunction()

function(drakengard_configure_hle_iop_subsystem repo_root)
    if(NOT TARGET ps2_iop)
        message(FATAL_ERROR "HLE IOP overlay requires target ps2_iop")
    endif()
    get_target_property(iop_target_dir ps2_iop SOURCE_DIR)
    drakengard_patch_hle_iop_subsystem_source(
        "${iop_target_dir}/src/iop_subsystem.cpp"
        "${CMAKE_BINARY_DIR}/private_hle_IopSubsystem.cpp")
    drakengard_patch_hle_mcserv_source(
        "${iop_target_dir}/src/modules/mcserv.cpp"
        "${CMAKE_BINARY_DIR}/private_hle_Mcserv.cpp")
    get_target_property(iop_sources ps2_iop SOURCES)
    set(replaced "")
    set(found_subsystem FALSE)
    set(found_mcserv FALSE)
    foreach(source IN LISTS iop_sources)
        file(TO_CMAKE_PATH "${source}" normalized)
        if(normalized MATCHES "/iop_subsystem[.]cpp$")
            list(APPEND replaced "${CMAKE_BINARY_DIR}/private_hle_IopSubsystem.cpp")
            set(found_subsystem TRUE)
        elseif(normalized MATCHES "/modules/mcserv[.]cpp$")
            list(APPEND replaced "${CMAKE_BINARY_DIR}/private_hle_Mcserv.cpp")
            set(found_mcserv TRUE)
        else()
            list(APPEND replaced "${source}")
        endif()
    endforeach()
    if(NOT found_subsystem OR NOT found_mcserv)
        message(FATAL_ERROR "Could not replace ps2_iop IOP subsystem and mcserv sources")
    endif()
    set_property(TARGET ps2_iop PROPERTY SOURCES "${replaced}")
    target_include_directories(ps2_iop PRIVATE "${repo_root}/native/runner")
endfunction()
