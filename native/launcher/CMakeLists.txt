cmake_minimum_required(VERSION 3.21)
project(DrakengardLauncherCore LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
find_package(Qt6 REQUIRED COMPONENTS Core Concurrent Test)
set(CMAKE_AUTOMOC ON)
enable_testing()

set(DRAKENGARD_FINGERPRINT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../work" CACHE PATH
    "Private local fingerprint and companion-file directory")
set(_fingerprint_files
    "${DRAKENGARD_FINGERPRINT_ROOT}/fingerprints.json"
    "${DRAKENGARD_FINGERPRINT_ROOT}/iop-boot-plan-001/boot-plan.bin"
    "${DRAKENGARD_FINGERPRINT_ROOT}/iop-hardware-002/hardware-state.bin"
    "${DRAKENGARD_FINGERPRINT_ROOT}/pcsx2-reference/bios/Europe.mec")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_fingerprint_files})
set(_hash_elf "")
set(_hash_iso "")
set(_hash_bios "")
set(_hash_boot "")
set(_hash_hardware "")
set(_hash_mec "")
if(EXISTS "${DRAKENGARD_FINGERPRINT_ROOT}/fingerprints.json")
  file(READ "${DRAKENGARD_FINGERPRINT_ROOT}/fingerprints.json" _manifest)
  foreach(_key elf iso bios)
    string(JSON _value ERROR_VARIABLE _err GET "${_manifest}" sha256 ${_key})
    string(LENGTH "${_value}" _value_len)
    if(NOT _err AND _value_len EQUAL 64 AND _value MATCHES "^[0-9a-f]+$")
      set(_hash_${_key} "${_value}")
    endif()
  endforeach()
endif()
foreach(_pair IN ITEMS "boot|iop-boot-plan-001/boot-plan.bin"
                       "hardware|iop-hardware-002/hardware-state.bin"
                       "mec|pcsx2-reference/bios/Europe.mec")
  string(REPLACE "|" ";" _parts "${_pair}")
  list(GET _parts 0 _name)
  list(GET _parts 1 _relative)
  set(_path "${DRAKENGARD_FINGERPRINT_ROOT}/${_relative}")
  if(EXISTS "${_path}")
    file(SHA256 "${_path}" _hash_${_name})
  endif()
endforeach()
foreach(_name elf iso bios boot hardware mec)
  if("${_hash_${_name}}" STREQUAL "")
    message(STATUS "Launcher profile fingerprint '${_name}' unavailable; launches will be refused")
  endif()
endforeach()
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/ExpectedHashes.h"
"#pragma once\nnamespace launcher { inline constexpr char ExpectedElf[]=\"${_hash_elf}\"; inline constexpr char ExpectedIso[]=\"${_hash_iso}\"; inline constexpr char ExpectedBios[]=\"${_hash_bios}\"; inline constexpr char ExpectedBootPlan[]=\"${_hash_boot}\"; inline constexpr char ExpectedHardware[]=\"${_hash_hardware}\"; inline constexpr char ExpectedMec[]=\"${_hash_mec}\"; }\n")

add_library(launcher_core GameConfig.cpp Verification.cpp Launcher.cpp)
target_include_directories(launcher_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(launcher_core PUBLIC Qt6::Core Qt6::Concurrent)
foreach(test config verification launcher)
  add_executable(${test}_test tests/${test}_test.cpp)
  target_link_libraries(${test}_test PRIVATE launcher_core Qt6::Test)
  add_test(NAME ${test} COMMAND ${test}_test)
  set_tests_properties(${test} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endforeach()
add_subdirectory(input)
add_test(NAME configure_without_private_fingerprints
  COMMAND "${CMAKE_COMMAND}"
    "-DLAUNCHER_SOURCE=${CMAKE_CURRENT_SOURCE_DIR}"
    "-DLAUNCHER_BINARY=${CMAKE_CURRENT_BINARY_DIR}/no-private-fingerprints"
    "-DNO_PRIVATE_ROOT=${CMAKE_CURRENT_BINARY_DIR}/nonexistent-private-profile"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/configure_without_fingerprints.cmake")
set_tests_properties(configure_without_private_fingerprints PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
