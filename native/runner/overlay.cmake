# Inject original host glue and locally generated guest code without changing upstream.
option(DRAKENGARD_ENABLE_EE_TRACE_PROBES
    "Inject opt-in EE actor and body trace probes (requires the verified local PAL inputs)" OFF)

function(drakengard_configure_runner)
    if(NOT TARGET ps2EntryRunner OR NOT TARGET ps2_runtime)
        message(FATAL_ERROR "Enable pinned PS2Recomp runtime targets first")
    endif()
    get_filename_component(REPO_ROOT "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../.." ABSOLUTE)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${REPO_ROOT}/config/Drakengard.ini")
    file(READ "${REPO_ROOT}/config/Drakengard.ini" DRAKENGARD_DEFAULT_CONFIG)
    configure_file("${REPO_ROOT}/native/config/DefaultConfigText.h.in"
        "${CMAKE_BINARY_DIR}/DrakengardDefaultConfig.h" @ONLY)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${REPO_ROOT}/config/profile.json"
        "${REPO_ROOT}/scripts/local_fingerprints.py")
    execute_process(COMMAND "${Python3_EXECUTABLE}"
        "${REPO_ROOT}/scripts/local_fingerprints.py" header RESULT_VARIABLE fingerprint_result)
    if(NOT fingerprint_result EQUAL 0)
        message(FATAL_ERROR "Enroll and review local fingerprints before configuring the runner")
    endif()
    set(GENERATED_DIR "${REPO_ROOT}/generated/lift-011")
    if(NOT EXISTS "${GENERATED_DIR}/register_functions.cpp")
        message(FATAL_ERROR "Run the verified local lift first")
    endif()
    get_target_property(runner_sources ps2EntryRunner SOURCES)
    list(FILTER runner_sources EXCLUDE REGEX "main[.]cpp$")
    # Replace the default empty registration TU, keeping unity grouping stable.
    list(TRANSFORM runner_sources REPLACE ".*register_functions[.]cpp$"
        "${REPO_ROOT}/native/runner/verify_input.cpp")
    set_property(TARGET ps2EntryRunner PROPERTY SOURCES "${runner_sources}")
    include("${REPO_ROOT}/native/runner/cmake/signed_branches.cmake")
    include("${REPO_ROOT}/native/runner/cmake/mmi_isa.cmake")
    include("${REPO_ROOT}/native/runner/cmake/vu0_registers.cmake")
    file(GLOB guest_sources CONFIGURE_DEPENDS "${GENERATED_DIR}/*.cpp")
    drakengard_prepare_vu0_registers(guest_sources "${GENERATED_DIR}" "${CMAKE_BINARY_DIR}/guest_vu0")
    drakengard_prepare_mmi_isa(guest_sources "${CMAKE_BINARY_DIR}/guest_mmi" 8 3 6 1 12)
    if(DRAKENGARD_ENABLE_EE_TRACE_PROBES)
        include("${REPO_ROOT}/native/runner/cmake/player_probe.cmake")
        drakengard_prepare_player_probe(guest_sources)
    endif()
    include("${REPO_ROOT}/native/runner/cmake/test_menu.cmake")
    drakengard_prepare_test_menu(guest_sources "${REPO_ROOT}")
    include("${REPO_ROOT}/native/runner/cmake/direct_input.cmake")
    drakengard_prepare_direct_input(guest_sources)
    include("${REPO_ROOT}/native/runner/cmake/mouse_camera.cmake")
    drakengard_prepare_mouse_camera(guest_sources)
    if(DRAKENGARD_ENABLE_EE_TRACE_PROBES)
        # Optional trace probes require the upstream Ghidra boundaries.
        include("${REPO_ROOT}/native/runner/cmake/body_probe.cmake")
        drakengard_prepare_body_probe(guest_sources)
    endif()

    drakengard_correct_signed_branches(guest_sources "${CMAKE_BINARY_DIR}/guest_branches")
    if(MSVC)
        foreach(guest_unit IN LISTS guest_sources)
            if(guest_unit MATCHES "/fn_001FA3C4_0x1fa3c4[.]cpp$")
                # This generated function takes much longer with MSVC's /Ob2.
                # Compile it separately so other translated functions keep their flags.
                set_property(SOURCE "${guest_unit}" TARGET_DIRECTORY ps2EntryRunner
                    APPEND PROPERTY COMPILE_OPTIONS /Ob0)
                set_source_files_properties("${guest_unit}" TARGET_DIRECTORY ps2EntryRunner
                    PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
            endif()
        endforeach()
    endif()
    target_sources(ps2EntryRunner PRIVATE
        "${REPO_ROOT}/native/runner/main.cpp"
        "${REPO_ROOT}/native/runner/sampling_profiler.cpp"
        "${REPO_ROOT}/native/runner/host_pad_input.cpp"
        "${REPO_ROOT}/native/config/IniFile.cpp"
        "${REPO_ROOT}/native/config/DrakengardConfig.cpp"
        "${REPO_ROOT}/native/config/ConfigManager.cpp"
        "${REPO_ROOT}/native/config/ActionBindings.cpp"
        "${REPO_ROOT}/native/controls/ControlSettings.cpp"
        "${REPO_ROOT}/native/controls/ControlMapper.cpp"
        "${REPO_ROOT}/native/runner/host_audio_output.cpp"
        "${REPO_ROOT}/native/runner/test_menu.cpp"
        "${REPO_ROOT}/native/runner/window_presentation.cpp"
        "${REPO_ROOT}/native/runner/direct_input.cpp"
        "${REPO_ROOT}/native/runner/game_input.cpp"
        "${REPO_ROOT}/native/runner/pad_control_file.cpp"
        "${REPO_ROOT}/native/runner/host_arrow_input.cpp" ${guest_sources})
    if(WIN32)
        target_sources(ps2EntryRunner PRIVATE "${REPO_ROOT}/native/runner/window_presentation_wgl.cpp")
        target_link_libraries(ps2EntryRunner PRIVATE opengl32 gdi32 user32)
        set_source_files_properties("${REPO_ROOT}/native/runner/window_presentation_wgl.cpp"
            TARGET_DIRECTORY ps2EntryRunner PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
    else()
        target_sources(ps2EntryRunner PRIVATE "${REPO_ROOT}/native/runner/window_presentation_glx.cpp")
        set_source_files_properties("${REPO_ROOT}/native/runner/window_presentation_glx.cpp"
            TARGET_DIRECTORY ps2EntryRunner PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
    endif()
    # Keep raylib declarations out of the WinAPI input/control unity units.
    set_source_files_properties("${REPO_ROOT}/native/runner/host_pad_input.cpp"
        "${REPO_ROOT}/native/runner/host_audio_output.cpp"
        "${REPO_ROOT}/native/runner/host_arrow_input.cpp"
        "${REPO_ROOT}/native/runner/pad_control_file.cpp"
        "${REPO_ROOT}/native/runner/test_menu.cpp"
        "${REPO_ROOT}/native/runner/direct_input.cpp"
        "${REPO_ROOT}/native/runner/sampling_profiler.cpp"
        "${REPO_ROOT}/native/runner/game_input.cpp"
        "${REPO_ROOT}/native/runner/window_presentation.cpp"
        TARGET_DIRECTORY ps2EntryRunner PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${REPO_ROOT}/scripts/prepare_kernel.py"
        "${REPO_ROOT}/scripts/reference_state.py")
    set(kernel_units "${CMAKE_BINARY_DIR}/kernel_translation_ru")
    execute_process(COMMAND "${Python3_EXECUTABLE}" "${REPO_ROOT}/scripts/prepare_kernel.py"
        "${kernel_units}" RESULT_VARIABLE kernel_result)
    if(NOT kernel_result EQUAL 0)
        message(FATAL_ERROR "Prepare verified kernel image and lift first")
    endif()
    file(GLOB kernel_sources CONFIGURE_DEPENDS "${kernel_units}/*.cpp")
    drakengard_prepare_mmi_isa(kernel_sources "${CMAKE_BINARY_DIR}/kernel_mmi" 0 0 0 0 0)
    drakengard_correct_signed_branches(kernel_sources "${CMAKE_BINARY_DIR}/kernel_branches")
    target_sources(ps2EntryRunner PRIVATE ${kernel_sources}
        "${REPO_ROOT}/native/runner/kernel_functions.cpp"
        "${REPO_ROOT}/native/runner/sif_channel.cpp"
        "${REPO_ROOT}/native/runner/fileio_rpc.cpp"
        "${REPO_ROOT}/native/runner/iso_media.cpp"
        "${REPO_ROOT}/native/runner/cdvd_rpc.cpp"
        "${REPO_ROOT}/native/runner/sif_transport.cpp")
    target_sources(ps2EntryRunner PRIVATE "${REPO_ROOT}/native/runner/iop_bridge.cpp")
    include("${REPO_ROOT}/native/runner/cmake/iop_subsystem.cmake")
    drakengard_configure_hle_iop_subsystem("${REPO_ROOT}")
    include("${REPO_ROOT}/native/runner/cmake/trace_hooks.cmake")
    drakengard_enable_reference_trace("${REPO_ROOT}")
    set_source_files_properties("${REPO_ROOT}/native/runner/sif_transport.cpp"
        TARGET_DIRECTORY ps2EntryRunner PROPERTIES
        INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/ps2xRuntime/src/lib")
    target_include_directories(ps2EntryRunner PRIVATE "${kernel_units}")
    target_include_directories(ps2EntryRunner PRIVATE "${GENERATED_DIR}")
    target_include_directories(ps2EntryRunner PRIVATE "${REPO_ROOT}/native/controls")
    target_include_directories(ps2EntryRunner PRIVATE "${REPO_ROOT}/native/runner")
    target_include_directories(ps2EntryRunner PRIVATE "${REPO_ROOT}/native/config" "${CMAKE_BINARY_DIR}")
    target_compile_features(ps2EntryRunner PRIVATE cxx_std_20)
    set_target_properties(ps2EntryRunner PROPERTIES
        UNITY_BUILD ON UNITY_BUILD_BATCH_SIZE 16 INTERPROCEDURAL_OPTIMIZATION_RELEASE OFF)
    if(NOT WIN32)
        # Clang ThinLTO archives need a matching LTO linker; the runner itself is
        # not linked with LTO, so keep the Linux runtime archive regular objects.
        set_property(TARGET ps2_runtime PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE OFF)
    endif()
    if(MSVC)
        get_target_property(runner_link_options ps2EntryRunner LINK_OPTIONS)
        list(FILTER runner_link_options EXCLUDE REGEX "^/FORCE(:.*)?$")
        set_property(TARGET ps2EntryRunner PROPERTY LINK_OPTIONS "${runner_link_options}")
        target_compile_options(ps2EntryRunner PRIVATE /Od /bigobj /MP4 /arch:AVX2 /fp:precise)
        target_link_options(ps2EntryRunner PRIVATE /STACK:8388608)
        target_compile_options(ps2_runtime PRIVATE /arch:AVX2 /fp:precise)
    endif()
    if(WIN32)
        target_link_libraries(ps2EntryRunner PRIVATE bcrypt)
    else()
        find_package(OpenSSL 3 REQUIRED)
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(DRAKENGARD_GL REQUIRED IMPORTED_TARGET gl x11)
        target_link_libraries(ps2_runtime PUBLIC PkgConfig::DRAKENGARD_GL)
        target_link_libraries(ps2EntryRunner PRIVATE OpenSSL::Crypto PkgConfig::DRAKENGARD_GL ${CMAKE_DL_LIBS})
    endif()

    # Reviewed upstream adaptations, grouped by the runtime contract they change.
    include("${REPO_ROOT}/native/runner/cmake/syscalls.cmake")
    include("${REPO_ROOT}/native/runner/cmake/dispatch.cmake")
    include("${REPO_ROOT}/native/runner/cmake/sif.cmake")
    include("${REPO_ROOT}/native/runner/cmake/memory.cmake")
    include("${REPO_ROOT}/native/runner/cmake/scheduler.cmake")
    include("${REPO_ROOT}/native/runner/cmake/graphics.cmake")
    include("${REPO_ROOT}/native/runner/cmake/vu_micro.cmake")
    include("${REPO_ROOT}/native/runner/cmake/vu_upper.cmake")
    include("${REPO_ROOT}/native/runner/cmake/vu_lower.cmake")
    set(vu_core "${CMAKE_BINARY_DIR}/private_vf0_VuCore.cpp")
    set(vu_upper "${CMAKE_BINARY_DIR}/private_VuUpper.cpp")
    set(vu_lower "${CMAKE_BINARY_DIR}/private_VuLower.cpp")
    set(vu_headers "${CMAKE_BINARY_DIR}/private_headers")
    set(vu_header "${vu_headers}/runtime/ps2_vu1.h")
    drakengard_prepare_micro_vf0("${CMAKE_SOURCE_DIR}" "${vu_core}" "${vu_headers}")
    drakengard_prepare_vu_upper("${CMAKE_SOURCE_DIR}" "${vu_upper}")
    drakengard_prepare_vu_lower("${CMAKE_SOURCE_DIR}" "${vu_lower}")
    # PS2Runtime embeds the VU instances and GS frontend. Load the same
    # declarations even when upstream headers include their neighboring
    # originals by quoted path.
    set(embedded_headers "${vu_header}" "${gs_frontend_header}")
    foreach(embedded_header IN LISTS embedded_headers)
        if(MSVC)
            target_compile_options(ps2_runtime PUBLIC "$<$<COMPILE_LANGUAGE:CXX>:/FI${embedded_header}>")
        else()
            target_compile_options(ps2_runtime PUBLIC "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include \"${embedded_header}\">")
        endif()
    endforeach()
    get_target_property(embedded_runner_pch ps2EntryRunner PRECOMPILE_HEADERS)
    if(embedded_runner_pch)
        list(PREPEND embedded_runner_pch ${embedded_headers})
        set_property(TARGET ps2EntryRunner PROPERTY PRECOMPILE_HEADERS "${embedded_runner_pch}")
    endif()
    get_target_property(vu_sources ps2_runtime SOURCES)
    list(FILTER vu_sources EXCLUDE REGEX "/ps2_vu1_(core|upper|lower)[.]cpp$")
    set_property(TARGET ps2_runtime PROPERTY SOURCES "${vu_sources}")
    target_sources(ps2_runtime PRIVATE "${vu_core}" "${vu_upper}" "${vu_lower}")
    set_source_files_properties("${vu_core}" "${vu_upper}" "${vu_lower}" TARGET_DIRECTORY ps2_runtime PROPERTIES
        INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/ps2xRuntime/src/lib/vu")
    include("${REPO_ROOT}/native/runner/cmake/write_watch.cmake")
    if(MINGW AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        foreach(hot IN ITEMS
                "${CMAKE_BINARY_DIR}/private_scanout_GsCpuBackend.cpp"
                "${CMAKE_BINARY_DIR}/private_sampled_GsFrontend.cpp"
                "${CMAKE_BINARY_DIR}/private_extended_Runtime.cpp"
                "${CMAKE_BINARY_DIR}/private_traced_Memory.cpp"
                "${CMAKE_BINARY_DIR}/private_vf0_VuCore.cpp"
                "${CMAKE_BINARY_DIR}/private_VuUpper.cpp"
                "${vu_lower}"
                "${CMAKE_BINARY_DIR}/private_observed_Vif1.cpp"
                "${CMAKE_BINARY_DIR}/private_cooperative_Scheduler.cpp"
                "${CMAKE_BINARY_DIR}/private_observed_GifArbiter.cpp")
            set_property(SOURCE "${hot}" TARGET_DIRECTORY ps2_runtime
                         APPEND PROPERTY COMPILE_OPTIONS "$<$<CONFIG:Release>:-O3>")
        endforeach()
    endif()
endfunction()
cmake_language(DEFER CALL drakengard_configure_runner)
