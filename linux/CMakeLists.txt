cmake_minimum_required(VERSION 3.16)
project(SimpleWebcam VERSION 0.8.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 6.4 REQUIRED COMPONENTS Widgets WebEngineWidgets)
find_package(PkgConfig REQUIRED)
pkg_check_modules(PULSE REQUIRED IMPORTED_TARGET libpulse libpulse-simple)

# Everything except the windows and the program entry: shared with the tests.
add_library(swcore STATIC
  src/log.cpp src/convert.cpp src/pulsectl.cpp src/audio.cpp src/overlay.cpp src/pipeline.cpp
  src/v4l2cam.cpp src/v4l2out.cpp)
target_include_directories(swcore PUBLIC src)
target_compile_definitions(swcore PUBLIC SW_VERSION_STR="${PROJECT_VERSION}")
target_compile_options(swcore PUBLIC -Wall -Wextra)
target_link_libraries(swcore PUBLIC Qt6::Widgets Qt6::WebEngineWidgets PkgConfig::PULSE pthread)

add_executable(simplewebcam src/main.cpp src/mainwindow.cpp src/settingsdialog.cpp res/resources.qrc)
target_link_libraries(simplewebcam PRIVATE swcore)

option(SW_BUILD_TESTS "Build the tests" OFF)
if(SW_BUILD_TESTS)
  add_subdirectory(tests)
endif()

# ---- install (prefix /usr for the package)
include(GNUInstallDirs)
install(TARGETS simplewebcam RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES res/simplewebcam.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES res/simplewebcam.png DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/256x256/apps)
install(FILES res/simplewebcam-48.png DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/48x48/apps RENAME simplewebcam.png)
install(FILES packaging/modprobe-simplewebcam.conf DESTINATION /etc/modprobe.d RENAME simplewebcam.conf)
install(FILES packaging/modules-load-simplewebcam.conf DESTINATION /etc/modules-load.d RENAME simplewebcam.conf)
install(FILES packaging/apparmor-simplewebcam DESTINATION /etc/apparmor.d RENAME simplewebcam)
install(FILES ../LICENSE DESTINATION ${CMAKE_INSTALL_DOCDIR} RENAME copyright)

# ---- .deb package: cmake --build build --target package
set(CPACK_GENERATOR DEB)
set(CPACK_PACKAGE_NAME simplewebcam)
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_PACKAGE_CONTACT "SimpleWebcam <noreply@example.invalid>")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Virtual webcam with an HTML overlay and a virtual microphone")
set(CPACK_PACKAGE_DESCRIPTION "SimpleWebcam adds a virtual camera and a virtual microphone to Linux. The camera shows your webcam with an optional HTML page on top (alerts, chat, titles); the microphone mixes your real microphone with the sound of that page.")
set(CPACK_DEBIAN_PACKAGE_SECTION video)
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "https://github.com/eikira/SimpleWebcam")
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_DEBIAN_PACKAGE_DEPENDS "v4l2loopback-dkms, pulseaudio-utils")
set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "pipewire-pulse | pulseaudio")
set(CPACK_DEBIAN_PACKAGE_CONTROL_EXTRA "${CMAKE_CURRENT_SOURCE_DIR}/packaging/postinst;${CMAKE_CURRENT_SOURCE_DIR}/packaging/postrm")
set(CPACK_DEBIAN_PACKAGE_CONTROL_STRICT_PERMISSION ON)
include(CPack)
