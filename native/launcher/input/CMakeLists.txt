if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.21)
    project(DrakengardLauncherGamepad LANGUAGES CXX)
    enable_testing()
endif()

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Test)
set(CMAKE_AUTOMOC ON)

if(WIN32)
    set(gamepad_platform GamepadInputWin.cpp)
else()
    set(gamepad_platform GamepadInputLinux.cpp)
endif()

add_library(drakengard_launcher_gamepad STATIC
    GamepadInput.h GamepadInput.cpp GamepadBackend_p.h
    GamepadMapper.h GamepadMapper.cpp RawGamepadMapper.h RawGamepadMapper.cpp ${gamepad_platform})
target_compile_features(drakengard_launcher_gamepad PUBLIC cxx_std_20)
target_include_directories(drakengard_launcher_gamepad PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(drakengard_launcher_gamepad PUBLIC Qt6::Core)

add_executable(test_gamepad_mapper tests/test_gamepad_mapper.cpp)
target_compile_features(test_gamepad_mapper PRIVATE cxx_std_20)
target_link_libraries(test_gamepad_mapper PRIVATE drakengard_launcher_gamepad Qt6::Test)
add_test(NAME gamepad_mapper COMMAND test_gamepad_mapper)
