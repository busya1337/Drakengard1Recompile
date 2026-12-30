cmake_minimum_required(VERSION 3.21)
project(PalVBlankScheduler LANGUAGES CXX)

if(NOT DEFINED DRAKENGARD_PS2RECOMP_ROOT)
    get_filename_component(DRAKENGARD_PS2RECOMP_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../tools/ps2recomp" ABSOLUTE)
endif()
if(NOT EXISTS "${DRAKENGARD_PS2RECOMP_ROOT}/ps2xRuntime/CMakeLists.txt")
    message(FATAL_ERROR "Set DRAKENGARD_PS2RECOMP_ROOT to the pinned PS2Recomp checkout")
endif()
find_program(DRAKENGARD_TEST_GIT git REQUIRED)
execute_process(COMMAND "${DRAKENGARD_TEST_GIT}" -C "${DRAKENGARD_PS2RECOMP_ROOT}" rev-parse HEAD
    OUTPUT_VARIABLE ps2recomp_sha OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE git_result)
if(NOT git_result EQUAL 0 OR NOT ps2recomp_sha STREQUAL "eb8688b2fd191129f103a39543002c005b33409c")
    message(FATAL_ERROR "PAL VBlank fixture requires pinned PS2Recomp eb8688b2fd191129f103a39543002c005b33409c")
endif()

get_filename_component(REPO_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(PS2X_ENABLE_DEBUG_UI OFF CACHE BOOL "" FORCE)
set(PS2X_ENABLE_FFMPEG OFF CACHE BOOL "" FORCE)
set(PS2X_ENABLE_SCCACHE OFF CACHE BOOL "" FORCE)
set(PS2X_ENABLE_RUNTIME_LOGS OFF CACHE BOOL "" FORCE)
set(PS2X_ENABLE_AGRESSIVE_LOGS OFF CACHE BOOL "" FORCE)
set(PS2X_ENABLE_IOP_RPC_TRACE OFF CACHE BOOL "" FORCE)
set(PS2X_ENABLE_RUNNER_UNITY_BUILD OFF CACHE BOOL "" FORCE)
set(PS2X_ENABLE_RUNNER_PCH OFF CACHE BOOL "" FORCE)

add_subdirectory("${DRAKENGARD_PS2RECOMP_ROOT}/ps2xIOP" ps2xIOP)
add_subdirectory("${DRAKENGARD_PS2RECOMP_ROOT}/ps2xRuntime" ps2xRuntime)
target_include_directories(ps2_runtime BEFORE PRIVATE "${CMAKE_CURRENT_LIST_DIR}/stubs")
option(DRAKENGARD_SCHEDULER_TEST_HOOKS "Observe actual VBlank queue insertions and deliveries" ON)
set(DRAKENGARD_SCHEDULER_TEST_ACCESS ON)
include("${REPO_ROOT}/native/runner/cmake/syscalls.cmake")
include("${REPO_ROOT}/native/runner/cmake/scheduler.cmake")

add_executable(pal_vblank_scheduler scheduler_test.cpp test_function_table.cpp)
target_include_directories(pal_vblank_scheduler PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/stubs"
    "${DRAKENGARD_PS2RECOMP_ROOT}/ps2xRuntime/src/lib/Kernel/Syscalls")
target_compile_definitions(pal_vblank_scheduler PRIVATE
    DRAKENGARD_SCHEDULER_TEST_HOOKS=$<BOOL:${DRAKENGARD_SCHEDULER_TEST_HOOKS}>)
target_link_libraries(pal_vblank_scheduler PRIVATE ps2_runtime)
enable_testing()
add_test(NAME pal_vblank_scheduler_real_runtime COMMAND pal_vblank_scheduler)
set_tests_properties(pal_vblank_scheduler_real_runtime PROPERTIES TIMEOUT 10)
if(CMAKE_BUILD_TYPE STREQUAL "Debug" OR CMAKE_CONFIGURATION_TYPES)
    add_test(NAME pal_vblank_scheduler_wrong_thread_assert
        COMMAND pal_vblank_scheduler --check-wrong-thread-assert)
    set_tests_properties(pal_vblank_scheduler_wrong_thread_assert PROPERTIES
        CONFIGURATIONS Debug
        TIMEOUT 10)
endif()
