cmake_minimum_required(VERSION 3.21)
project(kurakami VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Qml Quick QuickControls2 DBus Sql Multimedia Test)

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB kurakami_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM kurakami_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(kurakami_core STATIC ${kurakami_sources})
target_include_directories(kurakami_core PUBLIC src)
target_link_libraries(kurakami_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus Qt6::Sql Qt6::Multimedia)
target_compile_options(kurakami_core PUBLIC -Wall -Wextra)
# The lrclib user agent, and where the speech-recognition scripts are found
# when running from the build tree.
target_compile_definitions(kurakami_core PRIVATE KURAKAMI_VERSION="${PROJECT_VERSION}" KURAKAMI_SOURCE_DIR="${CMAKE_SOURCE_DIR}")

add_executable(kurakami src/main.cpp src/resources.qrc)
target_link_libraries(kurakami PRIVATE kurakami_core)
target_compile_definitions(kurakami PRIVATE KURAKAMI_VERSION="${PROJECT_VERSION}")

# One test program per tests/*_tests.cpp; they load the real Main.qml, so
# they carry the resources too.
enable_testing()
file(GLOB kurakami_test_sources CONFIGURE_DEPENDS tests/*_tests.cpp)
foreach(test_source ${kurakami_test_sources})
  get_filename_component(test_name ${test_source} NAME_WE)
  add_executable(${test_name} ${test_source} tests/testutil.h src/resources.qrc)
  target_include_directories(${test_name} PRIVATE tests)
  target_compile_definitions(${test_name} PRIVATE TEST_DATA="${CMAKE_SOURCE_DIR}/tests/data")
  target_link_libraries(${test_name} PRIVATE kurakami_core Qt6::Test)
  add_test(NAME ${test_name} COMMAND ${test_name})
  set_tests_properties(${test_name} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;KURAOKE_MPV_OPTS=--ao=null")
endforeach()

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS kurakami RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/kurakami.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/kurakami.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(PROGRAMS share/kurakami/setup-whisper DESTINATION ${CMAKE_INSTALL_DATADIR}/kurakami)
install(FILES share/kurakami/whisper_words.py DESTINATION ${CMAKE_INSTALL_DATADIR}/kurakami)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/kurakami)
