cmake_minimum_required(VERSION 3.21)
project(DrakengardLauncher VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
find_package(Qt6 REQUIRED COMPONENTS Core Concurrent Test Gui Qml Quick QuickControls2)
set(CMAKE_AUTOMOC ON)
enable_testing()
set(BUILD_TESTING ON)
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../controls" "${CMAKE_CURRENT_BINARY_DIR}/controls")
add_subdirectory(saves)
add_executable(saves_test saves/tests/saves_test.cpp)
set_target_properties(saves_test PROPERTIES AUTOMOC ON)
target_link_libraries(saves_test PRIVATE drakengard_saves Qt6::Test)
add_test(NAME saves_test COMMAND saves_test)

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

qt_add_executable(DrakengardLauncher main.cpp LauncherController.cpp LauncherController.h)
target_link_libraries(DrakengardLauncher PRIVATE launcher_core drakengard_launcher_gamepad
  drakengard_controls drakengard_saves Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2)
set_source_files_properties(qml/Main.qml PROPERTIES QT_RESOURCE_ALIAS Main.qml)
qt_add_qml_module(DrakengardLauncher URI DrakengardLauncher VERSION 0.1 RESOURCE_PREFIX "/qt/qml"
  QML_FILES qml/Main.qml qml/GButton.qml qml/GPanel.qml
           qml/FileStatusRow.qml qml/FilePathRow.qml qml/SavesPage.qml)
set_target_properties(DrakengardLauncher PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/bin")
if(WIN32)
  set_target_properties(DrakengardLauncher PROPERTIES WIN32_EXECUTABLE TRUE)
endif()

add_executable(ui_smoke_test tests/ui_smoke_test.cpp LauncherController.cpp LauncherController.h)
target_link_libraries(ui_smoke_test PRIVATE launcher_core drakengard_launcher_gamepad drakengard_controls drakengard_saves Qt6::Test Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2)
target_compile_definitions(ui_smoke_test PRIVATE QML_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/qml")
add_test(NAME ui_smoke_test COMMAND ui_smoke_test -o ui_smoke_test.txt,txt)
set_tests_properties(ui_smoke_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")
add_test(NAME configure_without_private_fingerprints
  COMMAND "${CMAKE_COMMAND}"
    "-DLAUNCHER_SOURCE=${CMAKE_CURRENT_SOURCE_DIR}"
    "-DLAUNCHER_BINARY=${CMAKE_CURRENT_BINARY_DIR}/no-private-fingerprints"
    "-DNO_PRIVATE_ROOT=${CMAKE_CURRENT_BINARY_DIR}/nonexistent-private-profile"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/configure_without_fingerprints.cmake")
set_tests_properties(configure_without_private_fingerprints PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
