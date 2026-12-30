if(NOT DEFINED REPO_ROOT OR NOT DEFINED TEST_ROOT OR NOT DEFINED TEST_GENERATOR OR
   NOT DEFINED TEST_MAKE_PROGRAM)
    message(FATAL_ERROR "REPO_ROOT, TEST_ROOT, TEST_GENERATOR and TEST_MAKE_PROGRAM are required")
endif()

string(RANDOM LENGTH 10 ALPHABET 0123456789abcdef nonce)
set(root "${TEST_ROOT}/${nonce}")
set(build "${root}/build")
file(MAKE_DIRECTORY "${root}")
file(WRITE "${root}/guest.cpp" [=[
#include "mmi_isa.h"
void guest(R5900Context* ctx) {
    // 0x40: 0x700018f0 pmfhl.lh $v1
    ctx->pc = 0x40u;
    SET_GPR_VEC(ctx, 3, ps2_mmi_pmfhl_lh(ctx));
}
]=])
file(WRITE "${root}/kernel.cpp" "void kernel() {}\n")
file(WRITE "${root}/CMakeLists.txt" [=[
cmake_minimum_required(VERSION 3.21)
project(MmiConfigureDependencyFixture NONE)
include("${REPO_ROOT}/native/runner/cmake/mmi_isa.cmake")

file(APPEND "${CMAKE_BINARY_DIR}/configure-events.txt" "configured\n")
set(guest_sources "${CMAKE_CURRENT_SOURCE_DIR}/guest.cpp")
drakengard_prepare_mmi_isa(guest_sources "${CMAKE_BINARY_DIR}/guest_overlay"
    0 0 "${TEST_GUEST_UW}" "${TEST_GUEST_LH}" 0)

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/kernel.cpp" kernel_text)
set(kernel_uw 0)
set(kernel_lh 0)
if(kernel_text MATCHES "pmfhl[.]uw")
    set(kernel_uw 1)
elseif(kernel_text MATCHES "pmfhl[.]lh")
    set(kernel_lh 1)
endif()
set(kernel_sources "${CMAKE_CURRENT_SOURCE_DIR}/kernel.cpp")
drakengard_prepare_mmi_isa(kernel_sources "${CMAKE_BINARY_DIR}/kernel_overlay"
    0 0 "${kernel_uw}" "${kernel_lh}" 0)

file(WRITE "${CMAKE_BINARY_DIR}/prepared-sources.txt"
    "${guest_sources}\n${kernel_sources}\n")
add_custom_target(regen_fixture COMMAND "${CMAKE_COMMAND}" -E echo "fixture built")
]=])

execute_process(COMMAND "${CMAKE_COMMAND}" -S "${root}" -B "${build}" -G "${TEST_GENERATOR}"
    "-DCMAKE_MAKE_PROGRAM=${TEST_MAKE_PROGRAM}" "-DREPO_ROOT=${REPO_ROOT}"
    -DTEST_GUEST_UW=0 -DTEST_GUEST_LH=1
    RESULT_VARIABLE configure_result OUTPUT_VARIABLE configure_output ERROR_VARIABLE configure_error)
if(NOT configure_result EQUAL 0)
    message(FATAL_ERROR "Initial synthetic MMI configure failed: ${configure_output}${configure_error}")
endif()

function(assert_state guest_rd kernel_kind expected_configures)
    file(STRINGS "${build}/prepared-sources.txt" paths)
    list(GET paths 0 guest_path)
    list(GET paths 1 kernel_path)
    if(NOT guest_path STREQUAL "${root}/guest.cpp")
        message(FATAL_ERROR "Already-prepared guest source was unnecessarily overlaid: ${guest_path}")
    endif()
    file(READ "${guest_path}" guest_text)
    if(guest_rd EQUAL 3)
        set(guest_call "SET_GPR_VEC(ctx, 3, ps2_mmi_pmfhl_lh(ctx));")
    else()
        set(guest_call "SET_GPR_VEC(ctx, 4, ps2_mmi_pmfhl_lh(ctx));")
    endif()
    string(FIND "${guest_text}" "${guest_call}" guest_found)
    if(guest_found LESS 0)
        message(FATAL_ERROR "Guest overlay is stale or missing its transformed call")
    endif()

    if(NOT kernel_path STREQUAL "${root}/kernel.cpp" OR
       EXISTS "${build}/kernel_overlay/kernel.cpp")
        message(FATAL_ERROR "Already-prepared kernel source was unexpectedly overlaid")
    endif()
    if(NOT kernel_kind STREQUAL "untouched")
        file(READ "${kernel_path}" kernel_prepared)
        string(FIND "${kernel_prepared}" "SET_GPR_VEC(ctx, 7, ps2_mmi_pmfhl_uw(ctx));" kernel_found)
        if(kernel_found LESS 0)
            message(FATAL_ERROR "Kernel overlay is stale or missing its transformed call")
        endif()
    endif()

    file(STRINGS "${build}/configure-events.txt" configure_events)
    list(LENGTH configure_events configure_count)
    if(NOT configure_count EQUAL expected_configures)
        message(FATAL_ERROR "Input edit did not trigger CMake regeneration: expected ${expected_configures}, saw ${configure_count}")
    endif()
endfunction()

assert_state(3 "untouched" 1)
execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep 1)
file(WRITE "${root}/guest.cpp" [=[
#include "mmi_isa.h"
void guest(R5900Context* ctx) {
    // 0x40: 0x700020f0 pmfhl.lh $a0
    ctx->pc = 0x40u;
    SET_GPR_VEC(ctx, 4, ps2_mmi_pmfhl_lh(ctx));
}
]=])
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${build}" --target regen_fixture
    RESULT_VARIABLE guest_build_result OUTPUT_VARIABLE guest_build_output ERROR_VARIABLE guest_build_error)
if(NOT guest_build_result EQUAL 0)
    message(FATAL_ERROR "Guest source edit did not rebuild: ${guest_build_output}${guest_build_error}")
endif()
assert_state(4 "untouched" 2)

execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep 1)
file(WRITE "${root}/kernel.cpp" [=[
#include "mmi_isa.h"
void kernel(R5900Context* ctx) {
    // 0x80: 0x70003870 pmfhl.uw $a3
    ctx->pc = 0x80u;
    SET_GPR_VEC(ctx, 7, ps2_mmi_pmfhl_uw(ctx));
}
]=])
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${build}" --target regen_fixture
    RESULT_VARIABLE kernel_build_result OUTPUT_VARIABLE kernel_build_output ERROR_VARIABLE kernel_build_error)
if(NOT kernel_build_result EQUAL 0)
    message(FATAL_ERROR "Changed unprepared kernel did not rebuild: ${kernel_build_output}${kernel_build_error}")
endif()
assert_state(4 "uw" 3)
