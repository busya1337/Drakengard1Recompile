if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(OpenGL QUIET)
    find_package(X11 QUIET)
    if(OpenGL_FOUND AND OpenGL_GLX_FOUND AND X11_FOUND AND
       EXISTS "${vu_root}/ps2xRuntime/include/runtime/gs/gs_backend.h")
        add_executable(gs_progressive_gpu gs_progressive_gpu_tests.cpp)
        target_include_directories(gs_progressive_gpu PRIVATE ../runner
            "${vu_root}/ps2xRuntime/include" "${vu_root}/ps2xRuntime/src/lib/gs"
            ${X11_INCLUDE_DIR})
        target_link_libraries(gs_progressive_gpu PRIVATE OpenGL::GL ${X11_LIBRARIES} ${CMAKE_DL_LIBS})
        add_test(NAME gs_progressive_gpu_shared_texture COMMAND gs_progressive_gpu)
        set_tests_properties(gs_progressive_gpu_shared_texture PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 30)
    endif()
endif()
