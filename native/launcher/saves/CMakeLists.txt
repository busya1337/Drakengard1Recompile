cmake_minimum_required(VERSION 3.16)
project(drakengard_saves LANGUAGES CXX)

find_package(Qt6 REQUIRED COMPONENTS Core)

add_library(drakengard_saves STATIC SavesManager.cpp SavesManager.h)
target_compile_features(drakengard_saves PUBLIC cxx_std_20)
target_link_libraries(drakengard_saves PUBLIC Qt6::Core)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    include(CTest)
    if(BUILD_TESTING)
        find_package(Qt6 REQUIRED COMPONENTS Test)
        add_executable(saves_test tests/saves_test.cpp)
        set_target_properties(saves_test PROPERTIES AUTOMOC ON)
        target_link_libraries(saves_test PRIVATE drakengard_saves Qt6::Test)
        add_test(NAME saves_test COMMAND saves_test)
    endif()
endif()
