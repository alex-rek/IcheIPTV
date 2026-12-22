cmake_minimum_required(VERSION 3.21)
project(IcheIPTV VERSION 0.3.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Concurrent Gui Network Quick Qml Test)
qt_standard_project_setup(REQUIRES 6.5)

# libmpv: pkg-config on Linux; on Windows MPV_ROOT is an unpacked "mpv-dev" archive with an MSVC import library.
# zlib unpacks .xml.gz guides: the system one on Linux, the copy inside Qt on Windows.
add_library(mpv_dep INTERFACE)
if(WIN32)
    set(MPV_ROOT "" CACHE PATH "Directory of the unpacked mpv-dev archive")
    find_path(MPV_INCLUDE_DIR mpv/client.h HINTS "${MPV_ROOT}/include" REQUIRED)
    find_library(MPV_LIBRARY NAMES mpv libmpv HINTS "${MPV_ROOT}" "${MPV_ROOT}/lib" REQUIRED)
    target_include_directories(mpv_dep INTERFACE "${MPV_INCLUDE_DIR}")
    target_link_libraries(mpv_dep INTERFACE "${MPV_LIBRARY}")
    find_package(Qt6 REQUIRED COMPONENTS ZlibPrivate)
    set(ZLIB_TARGET Qt6::ZlibPrivate)
    add_compile_options(/utf-8 /W3)
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(MPV REQUIRED IMPORTED_TARGET mpv)
    target_link_libraries(mpv_dep INTERFACE PkgConfig::MPV)
    find_package(ZLIB REQUIRED)
    set(ZLIB_TARGET ZLIB::ZLIB)
    add_compile_options(-Wall -Wextra)
endif()

# Parsers without any UI, shared with the tests.
add_library(icheiptv_core STATIC
    src/core/Channel.h
    src/core/TextDecoding.h src/core/TextDecoding.cpp
    src/core/AdultFilter.h src/core/AdultFilter.cpp
    src/core/HlsMaster.h src/core/HlsMaster.cpp
    src/core/M3uParser.h src/core/M3uParser.cpp
    src/core/RutubeTv.h src/core/RutubeTv.cpp
    src/core/SentenceBuilder.h src/core/SentenceBuilder.cpp
    src/core/StreamPage.h src/core/StreamPage.cpp
    src/core/XmltvParser.h src/core/XmltvParser.cpp)
target_include_directories(icheiptv_core PUBLIC src)
target_link_libraries(icheiptv_core PUBLIC Qt6::Core ${ZLIB_TARGET})

option(ICHEIPTV_CONSOLE "Keep the console window on Windows (shows log output)" OFF)
if(WIN32)
    qt_add_executable(icheiptv src/main.cpp packaging/icheiptv.rc)
    if(NOT ICHEIPTV_CONSOLE)
        set_target_properties(icheiptv PROPERTIES WIN32_EXECUTABLE ON)
    endif()
else()
    qt_add_executable(icheiptv src/main.cpp)
endif()

set(QML_NAMES Main Theme Btn Field Logo Keyboard OkHold ExitDialog PinDialog ChannelMenu
    ChannelsView GuideView SourcesView CatalogView SettingsView PlayerOverlay ChannelPanel)
set_source_files_properties(qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
set(QML_PATHS)
foreach(name IN LISTS QML_NAMES)
    set_source_files_properties(qml/${name}.qml PROPERTIES QT_RESOURCE_ALIAS ${name}.qml)
    list(APPEND QML_PATHS qml/${name}.qml)
endforeach()
set_source_files_properties(packaging/icheiptv.png PROPERTIES QT_RESOURCE_ALIAS icheiptv.png)
file(GLOB CATALOG_FILES RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" CONFIGURE_DEPENDS catalog/*.json catalog/*.m3u)

qt_add_qml_module(icheiptv
    URI IcheIPTV
    VERSION 1.0
    SOURCES
        src/MpvObject.h src/MpvObject.cpp
        src/Library.h src/Library.cpp
        src/ChannelModel.h src/ChannelModel.cpp
        src/Proxy.h src/Proxy.cpp src/ProxyBridge.h src/ProxyBridge.cpp src/Settings.h
        src/Translator.h src/Translator.cpp
    QML_FILES ${QML_PATHS}
    RESOURCES packaging/icheiptv.png ${CATALOG_FILES})

target_include_directories(icheiptv PRIVATE src)
target_compile_definitions(icheiptv PRIVATE ICHEIPTV_VERSION="${PROJECT_VERSION}")
target_link_libraries(icheiptv PRIVATE icheiptv_core Qt6::Concurrent Qt6::Gui Qt6::Network Qt6::Quick Qt6::Qml mpv_dep)
if(WIN32)
    target_link_libraries(icheiptv PRIVATE crypt32)
endif()

# For checking the interface: ICHEIPTV_SCRIPT="wait 2000;key Down;text abc;shot out.png;quit" drives the program
# in a window that never takes the focus.
option(ICHEIPTV_UI_SCRIPT "Build the scripted UI driver in (never for releases)" OFF)
if(ICHEIPTV_UI_SCRIPT)
    target_sources(icheiptv PRIVATE tests/UiScript.cpp)
    target_compile_definitions(icheiptv PRIVATE ICHEIPTV_UI_SCRIPT)
endif()

enable_testing()
qt_add_executable(tst_parsers tests/tst_parsers.cpp)
target_link_libraries(tst_parsers PRIVATE icheiptv_core Qt6::Test)
add_test(NAME parsers COMMAND tst_parsers)
qt_add_executable(tst_library tests/tst_library.cpp src/Library.h src/Library.cpp src/ChannelModel.h src/ChannelModel.cpp)
target_include_directories(tst_library PRIVATE src)
target_compile_definitions(tst_library PRIVATE ICHEIPTV_VERSION="${PROJECT_VERSION}")
target_link_libraries(tst_library PRIVATE icheiptv_core Qt6::Concurrent Qt6::Network Qt6::Qml Qt6::Test)
add_test(NAME library COMMAND tst_library)

install(TARGETS icheiptv RUNTIME DESTINATION bin)
# The subtitle translator is built separately because it takes long: cmake -P translator/build.cmake
set(TRANSLATOR "${CMAKE_CURRENT_SOURCE_DIR}/vendor/translator/icheiptv-translate${CMAKE_EXECUTABLE_SUFFIX}")
if(EXISTS "${TRANSLATOR}")
    configure_file("${TRANSLATOR}" "${CMAKE_BINARY_DIR}/icheiptv-translate${CMAKE_EXECUTABLE_SUFFIX}" COPYONLY)
    install(PROGRAMS "${TRANSLATOR}" DESTINATION lib/icheiptv)
    install(FILES translator/NOTICE.txt DESTINATION share/doc/icheiptv RENAME translator-notice.txt)
else()
    message(STATUS "No subtitle translator in vendor/translator: this build cannot translate subtitles")
endif()
if(NOT WIN32)
    install(FILES packaging/icheiptv.desktop DESTINATION share/applications)
    install(FILES packaging/icheiptv.png DESTINATION share/icons/hicolor/256x256/apps)
endif()

set(CPACK_PACKAGE_NAME "icheiptv")
set(CPACK_PACKAGE_VENDOR "Artic Fox Apps")
set(CPACK_PACKAGE_CONTACT "Artic Fox Apps")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "IPTV player for TV and desktop")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
# QML modules are loaded at run time, so shlibdeps cannot see them.
set(CPACK_DEBIAN_PACKAGE_DEPENDS "qml6-module-qtquick, qml6-module-qtquick-controls, qml6-module-qtquick-templates, qml6-module-qtquick-window, qml6-module-qtquick-layouts, qml6-module-qtquick-dialogs, qml6-module-qtqml-workerscript")
set(CPACK_DEBIAN_PACKAGE_SECTION "video")
set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "qt6-image-formats-plugins")
include(CPack)
