cmake_minimum_required(VERSION 3.21)

# The name of the program is only set here
project(RepoWatch VERSION 0.1.0 LANGUAGES CXX)
string(TOLOWER ${PROJECT_NAME} PROGRAM)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
find_package(Qt6 6.5 REQUIRED COMPONENTS Network Widgets)

add_library(core STATIC
    src/git.cpp src/git.h
    src/diff.cpp src/diff.h
    src/highlight.cpp src/highlight.h
    src/folderwatcher.cpp src/folderwatcher.h
    src/repo.cpp src/repo.h
    src/repomodel.cpp src/repomodel.h
    src/diffview.cpp src/diffview.h
    src/viewer.cpp src/viewer.h
    src/filesearch.cpp src/filesearch.h
    src/agentclient.cpp src/agentclient.h
    src/agents.cpp src/agents.h
    src/askdialog.cpp src/askdialog.h
    src/mainwindow.cpp src/mainwindow.h)
target_include_directories(core PUBLIC src)
target_link_libraries(core PUBLIC Qt6::Network Qt6::Widgets)
target_compile_definitions(core PUBLIC APP_NAME="${PROJECT_NAME}" APP_VERSION="${PROJECT_VERSION}"
    QT_NO_CAST_FROM_ASCII QT_NO_CAST_TO_ASCII)
target_compile_options(core PUBLIC $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)

add_executable(${PROGRAM} WIN32 src/main.cpp)
target_link_libraries(${PROGRAM} PRIVATE core)
install(TARGETS ${PROGRAM})

option(BUILD_TESTING "Build the tests" ON)
if(BUILD_TESTING)
    enable_testing()
    find_package(Qt6 REQUIRED COMPONENTS Test)
    foreach(test git highlight live window agents)
        add_executable(test_${test} tests/test_${test}.cpp tests/temprepo.h)
        target_link_libraries(test_${test} PRIVATE core Qt6::Test)
        add_test(NAME ${test} COMMAND test_${test})
        set_tests_properties(${test} PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)
    endforeach()
    target_compile_definitions(test_agents PRIVATE PROGRAM="$<TARGET_FILE:${PROGRAM}>")
    add_dependencies(test_agents ${PROGRAM})
    add_executable(picture tests/picture.cpp tests/temprepo.h) # Makes doc/window.png
    target_link_libraries(picture PRIVATE core Qt6::Test)
endif()
