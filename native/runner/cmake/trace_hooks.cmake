include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/pinned_patch.cmake")

function(drakengard_instrument_trace_macros variable)
    foreach(width IN ITEMS 1 2 4 8 16)
        math(EXPR bits "${width} * 8")
        drakengard_replace_pinned(${variable}
            ": FAST_READ${bits}(_addr);"
            ": drakengard::trace::traceReadResult(_addr, ${width}u, FAST_READ${bits}(_addr), ctx->pc);"
            "trace READ${bits} macro anchor")
        if(width EQUAL 16)
            set(write_anchor "FAST_WRITE${bits}(_addr, _value);")
            set(write_replacement "drakengard::trace::noteEeWrite(_addr, ${width}u, ctx->pc); FAST_WRITE${bits}(_addr, _value);")
        else()
            set(write_anchor "FAST_WRITE${bits}(_addr, (val));")
            set(write_replacement "drakengard::trace::noteEeWrite(_addr, ${width}u, ctx->pc); FAST_WRITE${bits}(_addr, (val));")
        endif()
        drakengard_replace_pinned(${variable} "${write_anchor}" "${write_replacement}"
            "trace WRITE${bits} macro anchor")
    endforeach()
    set("${variable}" "${${variable}}" PARENT_SCOPE)
endfunction()

function(drakengard_enable_reference_trace repo_root)
    foreach(target IN ITEMS ps2EntryRunner ps2_runtime drakengard_strict_iop drakengard_iop_engine)
        if(TARGET "${target}")
            target_include_directories("${target}" BEFORE PRIVATE "${repo_root}/native/runner")
        endif()
    endforeach()
endfunction()
