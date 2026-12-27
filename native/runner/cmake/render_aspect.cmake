function(drakengard_require_unique_render_snippet text needle context)
    string(FIND "${text}" "${needle}" first)
    if(first EQUAL -1)
        message(FATAL_ERROR "Unexpected 16:9 render patch in ${context}: ${needle}")
    endif()
    string(LENGTH "${needle}" needle_length)
    math(EXPR after_first "${first}+${needle_length}")
    string(SUBSTRING "${text}" ${after_first} -1 remainder)
    string(FIND "${remainder}" "${needle}" duplicate)
    if(NOT duplicate EQUAL -1)
        message(FATAL_ERROR "Ambiguous render patch in ${context}: ${needle}")
    endif()
endfunction()

function(drakengard_prepare_render_aspect source_variable output_directory)
    file(MAKE_DIRECTORY "${output_directory}")
    set(prepared_sources)
    set(expected_files
        fn_00300FB8_0x300fb8.cpp
        fn_00264820_0x264820.cpp
        fn_0012A020_0x12a020.cpp)
    foreach(name IN LISTS expected_files)
        set(found_source "")
        foreach(source IN LISTS ${source_variable})
            get_filename_component(source_name "${source}" NAME)
            if(source_name STREQUAL name)
                set(found_source "${source}")
                break()
            endif()
        endforeach()
        if(NOT found_source OR NOT EXISTS "${found_source}")
            message(FATAL_ERROR "Missing generated render-aspect unit ${name}")
        endif()
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${found_source}")
        file(READ "${found_source}" source_text)
        if(name STREQUAL "fn_00300FB8_0x300fb8.cpp")
            foreach(needle IN ITEMS
                    "SET_GPR_S32(ctx, 1, (int32_t)((uint32_t)16192 << 16));"
                    "{ uint32_t bits = GPR_U32(ctx, 1); std::memcpy(&ctx->f[30], &bits, sizeof(bits)); }"
                    "ctx->f[24] = FPU_MUL_S(ctx->f[24], ctx->f[30]);")
                drakengard_require_unique_render_snippet("${source_text}" "${needle}" "${name}")
            endforeach()
            string(REPLACE
                "SET_GPR_S32(ctx, 1, (int32_t)((uint32_t)16192 << 16));"
                "if (drakengard::wideAspectEnabled()) SET_GPR_S32(ctx, 1, (int32_t)((uint32_t)16192 << 16));"
                source_text "${source_text}")
            string(REPLACE
                "{ uint32_t bits = GPR_U32(ctx, 1); std::memcpy(&ctx->f[30], &bits, sizeof(bits)); }"
                "if (drakengard::wideAspectEnabled()) { uint32_t bits = GPR_U32(ctx, 1); std::memcpy(&ctx->f[30], &bits, sizeof(bits)); }"
                source_text "${source_text}")
            string(REPLACE
                "ctx->f[24] = FPU_MUL_S(ctx->f[24], ctx->f[30]);"
                "if (drakengard::wideAspectEnabled()) ctx->f[24] = FPU_MUL_S(ctx->f[24], ctx->f[30]);"
                source_text "${source_text}")
        elseif(name STREQUAL "fn_00264820_0x264820.cpp")
            set(needle "SET_GPR_S32(ctx, 1, (int32_t)((uint32_t)17366 << 16));")
            drakengard_require_unique_render_snippet("${source_text}" "${needle}" "${name}")
            string(REPLACE "${needle}"
                "SET_GPR_S32(ctx, 1, (int32_t)((uint32_t)(drakengard::wideAspectEnabled() ? 17366 : 17312) << 16));"
                source_text "${source_text}")
        else()
            set(needle "SET_GPR_S32(ctx, 1, (int32_t)((uint32_t)17494 << 16));")
            drakengard_require_unique_render_snippet("${source_text}" "${needle}" "${name}")
            string(REPLACE "${needle}"
                "SET_GPR_S32(ctx, 1, (int32_t)((uint32_t)(drakengard::wideAspectEnabled() ? 17494 : 17440) << 16));"
                source_text "${source_text}")
        endif()
        set(include_line "#include \"render_settings.h\"")
        string(FIND "${source_text}" "${include_line}" include_at)
        if(include_at EQUAL -1)
            string(PREPEND source_text "${include_line}\n")
        else()
            drakengard_require_unique_render_snippet("${source_text}" "${include_line}" "${name}")
        endif()
        set(destination "${output_directory}/${name}")
        file(WRITE "${destination}" "${source_text}")
        list(APPEND prepared_sources "${destination}")
    endforeach()
    foreach(source IN LISTS ${source_variable})
        get_filename_component(source_name "${source}" NAME)
        if(NOT source_name IN_LIST expected_files)
            list(APPEND prepared_sources "${source}")
        endif()
    endforeach()
    set(${source_variable} "${prepared_sources}" PARENT_SCOPE)
endfunction()
