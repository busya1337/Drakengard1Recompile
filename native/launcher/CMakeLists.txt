cmake_minimum_required(VERSION 3.21)
project(DrakengardLauncher VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
find_package(Qt6 REQUIRED COMPONENTS Core Concurrent Test Gui Qml Quick QuickControls2)
set(CMAKE_AUTOMOC ON)
enable_testing()
set(BUILD_TESTING ON)
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../controls" "${CMAKE_CURRENT_BINARY_DIR}/controls")
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../config" "${CMAKE_CURRENT_BINARY_DIR}/config")
add_subdirectory(saves)
add_executable(saves_test saves/tests/saves_test.cpp)
set_target_properties(saves_test PROPERTIES AUTOMOC ON)
target_link_libraries(saves_test PRIVATE drakengard_saves Qt6::Test)
add_test(NAME saves_test COMMAND saves_test)

set(DRAKENGARD_PROFILE_MANIFEST "${CMAKE_CURRENT_SOURCE_DIR}/../../config/profile.json" CACHE FILEPATH
    "Reviewed public launcher profile manifest")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${DRAKENGARD_PROFILE_MANIFEST}")
if(NOT EXISTS "${DRAKENGARD_PROFILE_MANIFEST}")
  message(FATAL_ERROR "Profile manifest not found: ${DRAKENGARD_PROFILE_MANIFEST}")
endif()
file(READ "${DRAKENGARD_PROFILE_MANIFEST}" _manifest)
string(JSON _schema ERROR_VARIABLE _json_error GET "${_manifest}" schema)
if(_json_error OR NOT "${_schema}" STREQUAL "1")
  message(FATAL_ERROR "Profile manifest must contain schema 1")
endif()
string(JSON _profile ERROR_VARIABLE _json_error GET "${_manifest}" profile)
if(_json_error OR NOT "${_profile}" STREQUAL "SLES-52322-1.01")
  message(FATAL_ERROR "Profile manifest must name SLES-52322-1.01")
endif()
foreach(_name elf iso bios boot_plan hardware_state mec)
  string(JSON _value ERROR_VARIABLE _json_error GET "${_manifest}" sha256 "${_name}")
  string(LENGTH "${_value}" _value_len)
  if(_json_error OR NOT _value_len EQUAL 64 OR NOT _value MATCHES "^[0-9a-f]+$")
    message(FATAL_ERROR "Profile manifest has missing or invalid sha256.${_name}")
  endif()
  set(_hash_${_name} "${_value}")
endforeach()
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/ExpectedHashes.h"
"#pragma once\nnamespace launcher { inline constexpr char ExpectedElf[]=\"${_hash_elf}\"; inline constexpr char ExpectedIso[]=\"${_hash_iso}\"; inline constexpr char ExpectedBios[]=\"${_hash_bios}\"; inline constexpr char ExpectedBootPlan[]=\"${_hash_boot_plan}\"; inline constexpr char ExpectedHardware[]=\"${_hash_hardware_state}\"; inline constexpr char ExpectedMec[]=\"${_hash_mec}\"; }\n")

add_library(launcher_core GameConfig.cpp Verification.cpp Launcher.cpp)
target_include_directories(launcher_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(launcher_core PUBLIC Qt6::Core Qt6::Concurrent drakengard_config)
add_executable(launcher_config_test tests/config_test.cpp)
target_link_libraries(launcher_config_test PRIVATE launcher_core Qt6::Test)
add_test(NAME launcher_config_test COMMAND launcher_config_test)
set_tests_properties(launcher_config_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
foreach(test verification launcher)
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
add_test(NAME configure_profile_manifest
  COMMAND "${CMAKE_COMMAND}"
    "-DLAUNCHER_SOURCE=${CMAKE_CURRENT_SOURCE_DIR}"
    "-DLAUNCHER_BINARY=${CMAKE_CURRENT_BINARY_DIR}/profile-manifest-test"
    "-DVALID_MANIFEST=${CMAKE_CURRENT_SOURCE_DIR}/../../config/profile.json"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/configure_profile_manifest.cmake")
set_tests_properties(configure_profile_manifest PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
