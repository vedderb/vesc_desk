cmake_minimum_required(VERSION 3.21)

project(vesc_desk LANGUAGES C CXX) # There are no version numbers, see cmake/buildversion.cmake
set(PROGRAM ${PROJECT_NAME}) # Also for its folders and files
set(APP_NAME "VESC Desk")

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
find_package(Qt6 6.8 REQUIRED COMPONENTS Network Pdf Svg Widgets)

# The commit and its date can change without a change of the files here, so they are looked up in each build
add_custom_target(buildversion
    BYPRODUCTS ${CMAKE_BINARY_DIR}/version.cpp
    COMMAND ${CMAKE_COMMAND} -DSOURCE=${CMAKE_SOURCE_DIR} -DOUTPUT=${CMAKE_BINARY_DIR}/version.cpp
            -P ${CMAKE_SOURCE_DIR}/cmake/buildversion.cmake)

# After VESC Tool, which can take over what is made better here
add_library(spelling OBJECT spelling/spelling.cpp spelling/spelling.h spelling/spellcheck.cpp spelling/spellcheck.h)
target_include_directories(spelling PRIVATE src)
target_link_libraries(spelling PRIVATE Qt6::Widgets)
target_compile_definitions(spelling PRIVATE APP_NAME="${APP_NAME}")

# Pseudo terminals are something else on Windows
option(WITH_TERMINAL "Terminals, chats with agents and other computers" ${UNIX})
if(WITH_TERMINAL)
    file(GLOB vterm terminal/libvterm/src/*.c)
    add_library(vterm OBJECT ${vterm})
    target_include_directories(vterm PUBLIC terminal/libvterm/include)
    set_target_properties(vterm PROPERTIES C_STANDARD 99)
    set(terminal $<TARGET_OBJECTS:vterm>
        src/processes.cpp src/processes.h
        src/shell.cpp src/shell.h
        src/codingagents.cpp src/codingagents.h
        src/keptterminals.cpp src/keptterminals.h
        src/terminal.cpp src/terminal.h
        src/boxdrawing.cpp src/boxdrawing.h
        src/jsonrpc.cpp src/jsonrpc.h
        src/agentchat.cpp src/agentchat.h
        src/chatentries.cpp src/chatentries.h
        src/chatpage.cpp src/chatpage.h
        src/chatpanel.cpp src/chatpanel.h
        src/remotechat.cpp src/remotechat.h
        src/filelink.cpp src/filelink.h
        src/computerload.cpp src/computerload.h src/loadpanel.cpp src/loadpanel.h
        src/nearby.cpp src/nearby.h src/computers.cpp src/computers.h
        src/partsplitter.cpp src/partsplitter.h
        src/remotehost.cpp src/remotehost.h
        src/remotelink.cpp src/remotelink.h
        src/remotesource.cpp src/remotesource.h
        src/remotetab.cpp src/remotetab.h
        src/lowerpanel.cpp src/lowerpanel.h
        src/programwindows.cpp src/programwindows.h src/xpra.cpp src/xpra.h
        src/sharedtab.cpp src/sharedtab.h
        src/terminalhelp.cpp src/terminalhelp.h
        src/terminalpanel.cpp src/terminalpanel.h)
endif()

add_library(core STATIC
    $<TARGET_OBJECTS:spelling> spelling/spelling.qrc
    markdown/md4c/md4c.c markdown/md4c/md4c.h
    markdown/markdown.cpp markdown/markdown.h
    ${terminal}
    src/commands.h src/tab.h
    src/pdfpages.cpp src/pdfpages.h src/pictureview.cpp src/pictureview.h src/placelabel.cpp src/placelabel.h
    src/sidesplitter.cpp src/sidesplitter.h
    src/symbols.cpp src/symbols.h
    src/tabbar.cpp src/tabbar.h
    src/pagetab.cpp src/pagetab.h
    src/pageview.cpp src/pageview.h
    src/mainmenu.cpp src/mainmenu.h src/menus.cpp src/menus.h src/tooltips.cpp src/tooltips.h
    src/markdownedit.cpp src/markdownedit.h
    src/git.cpp src/git.h
    src/diff.cpp src/diff.h
    src/highlight.cpp src/highlight.h
    src/folderwatcher.cpp src/folderwatcher.h
    src/repo.cpp src/repo.h
    src/reposource.cpp src/reposource.h
    src/reposet.cpp src/reposet.h
    src/actionlog.cpp src/actionlog.h
    src/config.cpp src/config.h
    src/dialogs.cpp src/dialogs.h
    src/workspace.cpp src/workspace.h
    src/agentserver.cpp src/agentserver.h
    src/startpage.cpp src/startpage.h
    src/repomodel.cpp src/repomodel.h
    src/filesmodel.cpp src/filesmodel.h
    src/filespanel.cpp src/filespanel.h
    src/findbar.cpp src/findbar.h
    src/messagebutton.cpp src/messagebutton.h src/reviewpanel.cpp src/reviewpanel.h
    src/textchanges.cpp src/textchanges.h
    src/diffview.cpp src/diffview.h
    src/diffpanes.cpp src/diffpanes.h
    src/location.cpp src/location.h
    src/listbar.cpp src/listbar.h
    src/fileprogram.cpp src/fileprogram.h
    src/logmodel.cpp src/logmodel.h
    src/logpanel.cpp src/logpanel.h
    src/repobox.cpp src/repobox.h
    src/offerdialog.cpp src/offerdialog.h
    src/browsedialog.cpp src/browsedialog.h
    src/commitdialog.cpp src/commitdialog.h
    src/placespanel.cpp src/placespanel.h
    src/comments.cpp src/comments.h
    src/viewer.cpp src/viewer.h
    src/search.cpp src/search.h
    src/searchdialog.cpp src/searchdialog.h
    src/agentclient.cpp src/agentclient.h
    src/agents.cpp src/agents.h
    src/askdialog.cpp src/askdialog.h
    src/theme.cpp src/theme.h
    src/mainwindow.cpp src/mainwindow.h
    src/programcopy.cpp src/programcopy.h
    src/tools.cpp src/tools.h src/toolsdialog.cpp src/toolsdialog.h
    src/updater.cpp src/updater.h src/updatebar.cpp src/updatebar.h
    res/vesc_desk.qrc
    src/version.h ${CMAKE_BINARY_DIR}/version.cpp)
add_dependencies(core buildversion)
set_source_files_properties(${CMAKE_BINARY_DIR}/version.cpp PROPERTIES SKIP_AUTOMOC ON)
target_include_directories(core PUBLIC src)
target_link_libraries(core PUBLIC Qt6::Network Qt6::Pdf Qt6::Svg Qt6::Widgets)
if(WITH_TERMINAL)
    target_include_directories(core PUBLIC terminal/libvterm/include)
    target_compile_definitions(core PUBLIC HAS_TERMINAL)
endif()
# Only the automatic builds look for newer ones by themselves. The others could replace what somebody is working on.
if(DEFINED ENV{GITHUB_REPOSITORY})
    set(updates UPDATE_REPOSITORY="$ENV{GITHUB_REPOSITORY}" LOOKS_DAILY)
else()
    set(updates UPDATE_REPOSITORY="vedderb/vesc_desk")
endif()
set_source_files_properties(src/updater.cpp PROPERTIES COMPILE_DEFINITIONS "${updates}")
target_compile_definitions(core PUBLIC APP_NAME="${APP_NAME}" PROGRAM_NAME="${PROGRAM}" QT_NO_CAST_FROM_ASCII QT_NO_CAST_TO_ASCII)
target_compile_options(core PUBLIC $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra> $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)

add_executable(${PROGRAM} WIN32 src/main.cpp)
if(WIN32)
    enable_language(RC)
    target_sources(${PROGRAM} PRIVATE res/vesc_desk.rc)
endif()
target_link_libraries(${PROGRAM} PRIVATE core)
if(APPLE)
    target_sources(${PROGRAM} PRIVATE res/vesc_desk.icns)
    set_source_files_properties(res/vesc_desk.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    set_target_properties(${PROGRAM} PROPERTIES MACOSX_BUNDLE ON MACOSX_BUNDLE_BUNDLE_NAME ${APP_NAME}
        MACOSX_BUNDLE_GUI_IDENTIFIER com.vesc-project.vesc-desk MACOSX_BUNDLE_ICON_FILE vesc_desk.icns)
endif()
install(TARGETS ${PROGRAM} BUNDLE DESTINATION . RUNTIME DESTINATION bin)
set(licenses licenses)
if(UNIX AND NOT APPLE)
    set(licenses share/doc/vesc_desk)
endif()
install(FILES LICENSE DESTINATION ${licenses} COMPONENT licenses)
install(FILES markdown/md4c/LICENSE.md DESTINATION ${licenses} RENAME LICENSE-md4c.md COMPONENT licenses)
install(FILES terminal/libvterm/LICENSE DESTINATION ${licenses} RENAME LICENSE-libvterm COMPONENT licenses)
install(FILES spelling/COPYRIGHT DESTINATION ${licenses} RENAME LICENSE-words COMPONENT licenses)
install(FILES res/fonts/LICENSE.txt DESTINATION ${licenses} RENAME LICENSE-fonts.txt COMPONENT licenses)
if(UNIX AND NOT APPLE)
    # The package has the libraries in lib. The older kind of path is also used for the libraries that those need.
    set_target_properties(${PROGRAM} PROPERTIES INSTALL_RPATH "$ORIGIN/../lib")
    target_link_options(${PROGRAM} PRIVATE -Wl,--disable-new-dtags)
    install(FILES res/vesc_desk.desktop DESTINATION share/applications)
    install(FILES res/vesc_desk.png DESTINATION share/icons/hicolor/256x256/apps)
endif()

option(BUILD_TESTING "Build the tests" ON)
if(BUILD_TESTING)
    enable_testing()
    file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/run) # The windows, settings and data of the tests are not those of the user
    find_package(Qt6 REQUIRED COMPONENTS Test)
    if(WIN32)
        set(output -o -,tap) # The usual one is lost there
        set(fonts ";QT_QPA_FONTDIR=C:/Windows/Fonts") # All letters are boxes otherwise
    endif()
    set(tests git log highlight actionlog search reposet live window page agents)
    if(WITH_TERMINAL)
        list(APPEND tests terminal chat remote remoterepos remotechat remotepage remotetabs update)
    endif()
    if(WITH_TERMINAL AND NOT APPLE) # They come from a computer that others can open
        list(APPEND tests programwindows)
    endif()
    foreach(test ${tests})
        add_executable(test_${test} tests/test_${test}.cpp tests/temprepo.h tests/testpdf.h)
        target_link_libraries(test_${test} PRIVATE core Qt6::Test)
        set(names ${test})
        if(test MATCHES "live|^log$|window") # They wait a lot, so their functions run at the same time
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS tests/test_${test}.cpp) # New ones run too
            file(STRINGS tests/test_${test}.cpp lines REGEX "^    void [a-zA-Z]+\\(\\)$")
            list(FILTER lines EXCLUDE REGEX " (init|initTestCase|cleanup)\\(") # Run with each of them
            list(TRANSFORM lines REPLACE "^    void ([a-zA-Z]+)\\(\\)$" "${test}.\\1" OUTPUT_VARIABLE names)
        endif()
        foreach(name ${names})
            string(REGEX MATCH "[^.]+$" function ${name})
            if(function STREQUAL test)
                set(function "")
            endif()
            add_test(NAME ${name} COMMAND test_${test} ${function} ${output})
            set_tests_properties(${name} PROPERTIES ENVIRONMENT
                "QT_QPA_PLATFORM=offscreen;LC_ALL=C.UTF-8;XDG_RUNTIME_DIR=${CMAKE_BINARY_DIR}/run;XDG_CONFIG_HOME=${CMAKE_BINARY_DIR}/run;XDG_DATA_HOME=${CMAKE_BINARY_DIR}/run${fonts}" TIMEOUT 240)
        endforeach()
    endforeach()
    target_compile_definitions(test_agents PRIVATE PROGRAM="$<TARGET_FILE:${PROGRAM}>")
    add_dependencies(test_agents ${PROGRAM})
    add_executable(picture tests/picture.cpp tests/temprepo.h) # Makes the pictures in doc
    target_link_libraries(picture PRIVATE core Qt6::Test)
    if(WITH_TERMINAL)
        add_executable(fakeagent tests/fakeagent.cpp) # Instead of a coding agent
        target_link_libraries(fakeagent PRIVATE Qt6::Core)
        foreach(user test_chat test_remotechat picture)
            target_compile_definitions(${user} PRIVATE FAKE_AGENT="$<TARGET_FILE:fakeagent>")
            add_dependencies(${user} fakeagent)
        endforeach()
        foreach(user test_remote test_remoterepos test_remotechat test_remotepage test_remotetabs test_update picture)
            target_compile_definitions(${user} PRIVATE PROGRAM="$<TARGET_FILE:${PROGRAM}>")
            add_dependencies(${user} ${PROGRAM})
        endforeach()
    endif()
    if(TARGET test_programwindows)
        add_executable(xpra tests/fakexpra.cpp) # Instead of the real one
        target_link_libraries(xpra PRIVATE Qt6::Network)
        set_target_properties(xpra PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/fake)
        target_compile_definitions(test_programwindows PRIVATE FAKE_XPRA="$<TARGET_FILE:xpra>" PROGRAM="$<TARGET_FILE:${PROGRAM}>")
        add_dependencies(test_programwindows xpra ${PROGRAM})
    endif()
endif()
