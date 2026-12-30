if(NOT DEFINED REPO_ROOT OR NOT DEFINED TEST_ROOT OR NOT DEFINED TEST_GENERATOR OR
   NOT DEFINED TEST_MAKE_PROGRAM)
    message(FATAL_ERROR "REPO_ROOT, TEST_ROOT, TEST_GENERATOR and TEST_MAKE_PROGRAM are required")
endif()
include("${REPO_ROOT}/native/runner/cmake/mmi_isa.cmake")

string(RANDOM LENGTH 10 ALPHABET 0123456789abcdef nonce)
set(root "${TEST_ROOT}/${nonce}")
file(MAKE_DIRECTORY "${root}/guest" "${root}/kernel")
file(WRITE "${root}/guest/untouched.cpp" "void untouched() {}\n")
file(MAKE_DIRECTORY "${root}/guest_overlay")
file(WRITE "${root}/guest_overlay/mmi.cpp" "void stale_overlay() {}\n")
# Synthetic, already-prepared records exercise CMake source-list wiring only.
file(WRITE "${root}/guest/mmi.cpp" [=[
#include "mmi_isa.h"
void mmi(R5900Context* ctx) {
    // Synthetic opcode/register records; body fingerprints are unit-tested separately.
    // Non-target synthetic horizontal add and unsigned subtract share target intrinsics.
    // 0x9000: 0x7233ad49 phmsbh synthetic
    ctx->pc = 0x9000u;
    ps2_mmi_phmsbh(ctx, 17, 19, 21);
    // 0x9004: 0x72f9df09 pmulth synthetic
    ctx->pc = 0x9004u;
    ps2_mmi_pmulth(ctx, 23, 25, 27);
    // 0x9008: 0x7000b070 pmfhl.uw synthetic
    ctx->pc = 0x9008u;
    SET_GPR_VEC(ctx, 22, ps2_mmi_pmfhl_uw(ctx));
    // 0x900c: 0x7212a2a9 pinteh synthetic
    ctx->pc = 0x900cu;
    SET_GPR_VEC(ctx, 20, ps2_mmi_pinteh(GPR_VEC(ctx, 16), GPR_VEC(ctx, 18)));
    // 0x9010: 0x7000c0f0 pmfhl.lh synthetic
    ctx->pc = 0x9010u;
    SET_GPR_VEC(ctx, 24, ps2_mmi_pmfhl_lh(ctx));
    // 0x9014: 0x70421909 pmaddh synthetic
    ctx->pc = 0x9014u;
    { auto a = GPR_VEC(ctx, 1); auto b = GPR_VEC(ctx, 2);
      SET_GPR_U64(ctx, 3, _mm_madd_epi16(a, b)); }
    // 0x9018: 0x70421948 psubuh synthetic
    ctx->pc = 0x9018u;
    SET_GPR_VEC(ctx, 3, _mm_sub_epi16(GPR_VEC(ctx, 1), GPR_VEC(ctx, 2)));
}
]=])
file(WRITE "${root}/kernel/kernel.cpp" "void kernel() {}\n")
file(READ "${root}/guest/mmi.cpp" original_mmi)

set(guest_sources "${root}/guest/untouched.cpp" "${root}/guest/mmi.cpp")
drakengard_prepare_mmi_isa(guest_sources "${root}/guest_overlay" 1 1 1 1 1)
list(GET guest_sources 0 unchanged_guest)
list(GET guest_sources 1 prepared_guest)
if(NOT unchanged_guest STREQUAL "${root}/guest/untouched.cpp")
    message(FATAL_ERROR "Unchanged guest unit was replaced in the source list")
endif()
if(NOT prepared_guest STREQUAL "${root}/guest/mmi.cpp")
    message(FATAL_ERROR "Already-prepared synthetic guest unit was unnecessarily overlaid")
endif()
file(READ "${root}/guest_overlay/prepared_sources.txt" prepared_manifest)
string(FIND "${prepared_manifest}" "${root}/guest_overlay/mmi.cpp" stale_manifest_entry)
if(stale_manifest_entry GREATER_EQUAL 0 OR NOT EXISTS "${root}/guest_overlay/mmi.cpp")
    message(FATAL_ERROR "Stale overlay was selected or removed instead of ignored")
endif()
file(READ "${prepared_guest}" transformed)
foreach(call IN ITEMS "ps2_mmi_phmsbh(ctx, 17, 19, 21);" "ps2_mmi_pmulth(ctx, 23, 25, 27);" "ps2_mmi_pmfhl_uw(ctx)"
        "ps2_mmi_pmfhl_lh(ctx)" "ps2_mmi_pinteh(GPR_VEC(ctx, 16), GPR_VEC(ctx, 18))")
    string(FIND "${transformed}" "${call}" found)
    if(found LESS 0)
        message(FATAL_ERROR "Prepared guest unit is missing ${call}")
    endif()
endforeach()

set(guest_again "${guest_sources}")
drakengard_prepare_mmi_isa(guest_again "${root}/guest_overlay" 1 1 1 1 1)
if(NOT guest_again STREQUAL guest_sources)
    message(FATAL_ERROR "Repeated guest source-list preparation was not idempotent")
endif()

file(WRITE "${root}/guest/mmi.cpp" "void removed_mmi() {}\n")
set(guest_removed_sources "${root}/guest/untouched.cpp" "${root}/guest/mmi.cpp")
drakengard_prepare_mmi_isa(guest_removed_sources "${root}/guest_overlay" 0 0 0 0 0)
list(GET guest_removed_sources 1 removed_guest)
file(READ "${root}/guest_overlay/prepared_sources.txt" removed_manifest)
string(FIND "${removed_manifest}" "${root}/guest_overlay/mmi.cpp" removed_stale_entry)
if(NOT removed_guest STREQUAL "${root}/guest/mmi.cpp" OR
   removed_stale_entry GREATER_EQUAL 0 OR NOT EXISTS "${root}/guest_overlay/mmi.cpp")
    message(FATAL_ERROR "Removed current unit reused or deleted its stale overlay")
endif()

string(REPLACE "void mmi(" "void changed_mmi(" changed_mmi "${original_mmi}")
file(WRITE "${root}/guest/mmi.cpp" "${changed_mmi}")
set(guest_changed_sources "${root}/guest/untouched.cpp" "${root}/guest/mmi.cpp")
drakengard_prepare_mmi_isa(guest_changed_sources "${root}/guest_overlay" 1 1 1 1 1)
list(GET guest_changed_sources 1 changed_guest)
file(READ "${changed_guest}" changed_guest_text)
string(FIND "${changed_guest_text}" "void changed_mmi(" changed_found)
file(READ "${root}/guest_overlay/prepared_sources.txt" changed_manifest)
string(FIND "${changed_manifest}" "${root}/guest_overlay/mmi.cpp" changed_stale_entry)
if(NOT changed_guest STREQUAL "${root}/guest/mmi.cpp" OR changed_found LESS 0 OR
   changed_stale_entry GREATER_EQUAL 0 OR NOT EXISTS "${root}/guest_overlay/mmi.cpp")
    message(FATAL_ERROR "Changed current unit reused or deleted its stale overlay")
endif()

set(kernel_sources "${root}/kernel/kernel.cpp")
drakengard_prepare_mmi_isa(kernel_sources "${root}/kernel_overlay" 0 0 0 0 0)
if(NOT kernel_sources STREQUAL "${root}/kernel/kernel.cpp")
    message(FATAL_ERROR "Unchanged kernel unit was replaced in the source list")
endif()
set(kernel_again "${kernel_sources}")
drakengard_prepare_mmi_isa(kernel_again "${root}/kernel_overlay" 0 0 0 0 0)
if(NOT kernel_again STREQUAL kernel_sources)
    message(FATAL_ERROR "Repeated kernel source-list preparation was not idempotent")
endif()

file(READ "${REPO_ROOT}/native/bootstrap_smoke/CMakeLists.txt" bootstrap_cmake)
string(REPLACE "\r\n" "\n" bootstrap_cmake "${bootstrap_cmake}")
string(REPLACE "\n" "\r\n" bootstrap_crlf "${bootstrap_cmake}")
file(WRITE "${root}/bootstrap-crlf.cmake" "${bootstrap_crlf}")
file(READ "${root}/bootstrap-crlf.cmake" bootstrap_cmake)
string(REPLACE "\r\n" "\n" bootstrap_cmake "${bootstrap_cmake}")
string(FIND "${bootstrap_cmake}" "file(GLOB mmi_lift_candidates LIST_DIRECTORIES true" private_start)
string(FIND "${bootstrap_cmake}"
    "message(STATUS \"Private EE MMI production-binding test skipped (local generated inputs, headers, or clang++ unavailable)\")\nendif()"
    private_end)
if(private_start LESS 0 OR private_end LESS private_start)
    message(FATAL_ERROR "Private MMI production test is not conditionally registered")
endif()
string(LENGTH
    "message(STATUS \"Private EE MMI production-binding test skipped (local generated inputs, headers, or clang++ unavailable)\")\nendif()"
    private_end_length)
math(EXPR private_length "${private_end} + ${private_end_length} - ${private_start}")
string(SUBSTRING "${bootstrap_cmake}" ${private_start} ${private_length} private_registration)
set(public_root "${root}/public_without_private_inputs")
file(MAKE_DIRECTORY "${public_root}/native/bootstrap_smoke")
file(WRITE "${public_root}/native/bootstrap_smoke/CMakeLists.txt"
    "cmake_minimum_required(VERSION 3.21)\nproject(MmiPublicFixture NONE)\nfind_package(Python3 REQUIRED COMPONENTS Interpreter)\nenable_testing()\n${private_registration}\nif(TEST ee_mmi_isa_production_bindings)\n    message(FATAL_ERROR \"Private production binding test registered without private inputs\")\nendif()\n")
execute_process(COMMAND "${CMAKE_COMMAND}" -S "${public_root}/native/bootstrap_smoke"
    -B "${public_root}/build" -G "${TEST_GENERATOR}"
    "-DCMAKE_MAKE_PROGRAM=${TEST_MAKE_PROGRAM}" RESULT_VARIABLE public_result
    OUTPUT_VARIABLE public_output ERROR_VARIABLE public_error)
if(NOT public_result EQUAL 0)
    message(FATAL_ERROR "Clean public MMI fixture failed: ${public_output}${public_error}")
endif()
