cmake_minimum_required(VERSION 3.21)
project(Vu1Replay LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

get_filename_component(REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)
get_filename_component(vu_root "${REPO_ROOT}/tools/ps2recomp" ABSOLUTE)
if(NOT EXISTS "${vu_root}/ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp")
    message(FATAL_ERROR "Pinned PS2Recomp VU sources are missing at ${vu_root}")
endif()

include("${REPO_ROOT}/native/runner/cmake/vu_micro.cmake")
include("${REPO_ROOT}/native/runner/cmake/vu_upper.cmake")
include("${REPO_ROOT}/native/runner/cmake/vu_lower.cmake")

set(vu_headers "${CMAKE_CURRENT_BINARY_DIR}/private_headers")
file(MAKE_DIRECTORY "${vu_headers}/runtime")
set(vu_core "${CMAKE_CURRENT_BINARY_DIR}/private_vf0_VuCore.cpp")
set(vu_upper "${CMAKE_CURRENT_BINARY_DIR}/private_VuUpper.cpp")
set(vu_lower "${CMAKE_CURRENT_BINARY_DIR}/private_VuLower.cpp")
drakengard_prepare_micro_vf0("${vu_root}" "${vu_core}" "${vu_headers}")
drakengard_prepare_vu_upper("${vu_root}" "${vu_upper}")
drakengard_prepare_vu_lower("${vu_root}" "${vu_lower}")

find_package(Threads REQUIRED)

add_executable(vu1_replay vu1_replay.cpp "${vu_core}" "${vu_upper}" "${vu_lower}")
target_include_directories(vu1_replay BEFORE PRIVATE
    "${vu_headers}" "${REPO_ROOT}/native/runner")
target_include_directories(vu1_replay PRIVATE
    "${vu_root}/ps2xRuntime/include" "${vu_root}/ps2xRuntime/src/lib/vu")
target_link_libraries(vu1_replay PRIVATE Threads::Threads)
if(MSVC)
    target_compile_options(vu1_replay PRIVATE /O2 /fp:precise)
else()
    target_compile_options(vu1_replay PRIVATE -O2 -ffp-contract=off)
endif()

enable_testing()
add_test(NAME vu1_replay_synthetic_self_test
    COMMAND "$<TARGET_FILE:vu1_replay>" --self-test
        "${CMAKE_CURRENT_BINARY_DIR}/vu1_replay_self_test")
set_tests_properties(vu1_replay_synthetic_self_test PROPERTIES TIMEOUT 30)
