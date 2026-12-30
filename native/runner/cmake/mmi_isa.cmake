function(_drakengard_validate_mmi_inventory kind original_directory output_directory prepared_sources)
    get_filename_component(repo_root "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../../.." ABSOLUTE)
    set(inventory_script "${repo_root}/scripts/mmi_isa_inventory.py")
    set(dependencies
        "${inventory_script}"
        "${repo_root}/scripts/intake.py"
        "${repo_root}/scripts/lift.py"
        "${repo_root}/scripts/local_fingerprints.py"
        "${repo_root}/config/profile.json"
        "${repo_root}/native/runner/mmi_isa.h"
        "${repo_root}/tools/ps2recomp/ps2xRecomp/src/lib/elf_parser.cpp")

    file(GLOB_RECURSE original_units CONFIGURE_DEPENDS
        "${original_directory}/*.cpp" "${original_directory}/*.h")
    list(APPEND dependencies ${original_units} ${prepared_sources})
    if(kind STREQUAL "guest")
        list(APPEND dependencies
            "${repo_root}/work/local_input/boot.elf"
            "${repo_root}/work/wide.elf"
            "${repo_root}/work/functions-rus.csv"
            "${repo_root}/scripts/translate_pal.py"
            "${repo_root}/scripts/pal_delay_slots.py"
            "${repo_root}/scripts/prepare_vu0_registers.py")
        file(GLOB probe_helpers CONFIGURE_DEPENDS
            "${repo_root}/native/runner/cmake/*probe.cmake")
        list(APPEND dependencies ${probe_helpers})
        set(staged_directories "${CMAKE_BINARY_DIR}/guest_vu0")
        set(staged_manifest "${output_directory}/inventory-sources.txt")
    else()
        list(APPEND dependencies
            "${repo_root}/work/kernel-image-002/kernel.elf"
            "${repo_root}/work/kernel-image-002/functions-005.csv"
            "${repo_root}/work/kernel-image-002/provenance.json"
            "${repo_root}/scripts/prepare_kernel.py"
            "${repo_root}/scripts/kernel_image.py")
        set(staged_directories "${CMAKE_BINARY_DIR}/kernel_translation_ru")
        set(staged_manifest "${output_directory}/inventory-sources.txt")
    endif()
    foreach(staged_directory IN LISTS staged_directories)
        if(EXISTS "${staged_directory}")
            file(GLOB_RECURSE staged_units CONFIGURE_DEPENDS
                "${staged_directory}/*.cpp" "${staged_directory}/*.h")
            list(APPEND dependencies ${staged_units})
        endif()
    endforeach()
    get_property(configure_dependencies DIRECTORY PROPERTY CMAKE_CONFIGURE_DEPENDS)
    list(APPEND configure_dependencies ${dependencies})
    list(REMOVE_DUPLICATES configure_dependencies)
    set_property(DIRECTORY PROPERTY CMAKE_CONFIGURE_DEPENDS "${configure_dependencies}")

    file(WRITE "${staged_manifest}" "")
    foreach(source IN LISTS prepared_sources)
        file(APPEND "${staged_manifest}" "${source}\n")
    endforeach()
    execute_process(COMMAND "${Python3_EXECUTABLE}" "${inventory_script}"
        "${kind}" "${repo_root}" "${staged_manifest}"
        RESULT_VARIABLE inventory_result OUTPUT_QUIET ERROR_QUIET)
    if(NOT inventory_result EQUAL 0)
        message(FATAL_ERROR "MMI inventory validation failed")
    endif()
endfunction()

function(drakengard_prepare_mmi_isa source_variable output_directory expected_mul expected_phmsbh expected_uw expected_lh expected_pin)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(mmi_prepare_script
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../../../scripts/mmi_isa_prepare.py")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${mmi_prepare_script}")
    file(MAKE_DIRECTORY "${output_directory}")
    set(manifest "${output_directory}/sources.txt")
    set(result_manifest "${output_directory}/prepared_sources.txt")
    file(WRITE "${manifest}" "")
    foreach(source IN LISTS ${source_variable})
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
        get_filename_component(name "${source}" NAME)
        set(destination "${output_directory}/${name}")
        file(APPEND "${manifest}" "${source}|${destination}\n")
    endforeach()
    execute_process(COMMAND "${Python3_EXECUTABLE}"
        "${mmi_prepare_script}" "${manifest}" "${result_manifest}"
        "${expected_mul}" "${expected_phmsbh}" "${expected_uw}" "${expected_lh}" "${expected_pin}"
        RESULT_VARIABLE result OUTPUT_QUIET ERROR_QUIET)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "Failed to prepare MMI ISA source list")
    endif()
    file(STRINGS "${result_manifest}" prepared_sources)
    if(source_variable STREQUAL "guest_sources" AND DEFINED GENERATED_DIR)
        _drakengard_validate_mmi_inventory(
            guest "${GENERATED_DIR}" "${output_directory}" "${prepared_sources}")
    elseif(source_variable STREQUAL "kernel_sources" AND DEFINED kernel_units)
        get_filename_component(repo_root "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../../.." ABSOLUTE)
        _drakengard_validate_mmi_inventory(
            kernel "${repo_root}/generated/kernel-005" "${output_directory}" "${prepared_sources}")
    elseif(DEFINED GENERATED_DIR OR DEFINED kernel_units)
        message(FATAL_ERROR "Unexpected MMI inventory source set")
    endif()
    set(${source_variable} "${prepared_sources}" PARENT_SCOPE)
endfunction()
