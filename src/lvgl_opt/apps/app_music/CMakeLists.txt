cmake_minimum_required(VERSION 3.10)
project(app_music LANGUAGES C CXX)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(LV_PORT_LINUX_DIR "${CMAKE_CURRENT_LIST_DIR}/../../lv_port_linux" CACHE PATH
    "lv_port_linux root")
set(LV_PORT_LINUX_BUILD_DIR "${LV_PORT_LINUX_DIR}/build" CACHE PATH
    "lv_port_linux build directory")
set(LVGL_CONF "${LV_PORT_LINUX_BUILD_DIR}/lvgl/lv_conf_expanded.h")
set(WAYLAND_PROTOCOL_DIR "${LV_PORT_LINUX_BUILD_DIR}/lvgl/wayland-protocols")
set(WAYLAND_XDG_SHELL_SOURCE "${WAYLAND_PROTOCOL_DIR}/wayland_xdg_shell.c")

if(NOT EXISTS "${LVGL_CONF}")
    message(FATAL_ERROR
        "LVGL configuration not found: ${LVGL_CONF}\n"
        "Configure and build lv_port_linux before building this application.")
endif()

if(NOT EXISTS "${WAYLAND_XDG_SHELL_SOURCE}")
    message(FATAL_ERROR
        "Wayland protocol source not found: ${WAYLAND_XDG_SHELL_SOURCE}\n"
        "Configure and build lv_port_linux before building this application.")
endif()

set(LV_BUILD_CONF_PATH "${LVGL_CONF}" CACHE STRING "" FORCE)
add_compile_options(-I${WAYLAND_PROTOCOL_DIR})
add_subdirectory(${LV_PORT_LINUX_DIR}/lvgl ${CMAKE_BINARY_DIR}/lvgl)

find_package(PkgConfig REQUIRED)

# Keep pkg-config inside the Buildroot sysroot during cross compilation. The
# SDK wrapper normally provides these values, but setting them here also
# prevents a host Ubuntu development package from being selected by mistake.
if(CMAKE_CROSSCOMPILING AND CMAKE_SYSROOT)
    set(ENV{PKG_CONFIG_SYSROOT_DIR} "${CMAKE_SYSROOT}")
    set(ENV{PKG_CONFIG_LIBDIR}
        "${CMAKE_SYSROOT}/usr/lib/pkgconfig:${CMAKE_SYSROOT}/usr/share/pkgconfig")
    set(ENV{PKG_CONFIG_PATH} "")
endif()

pkg_check_modules(WAYLAND REQUIRED IMPORTED_TARGET
    wayland-client
    wayland-cursor
    xkbcommon
)
pkg_check_modules(ALSA REQUIRED IMPORTED_TARGET alsa)
find_package(Threads REQUIRED)

message(STATUS "ALSA from target sysroot: ${ALSA_VERSION}")

file(GLOB LV_LINUX_SRC ${LV_PORT_LINUX_DIR}/src/lib/*.c)
list(APPEND LV_LINUX_SRC
    ${LV_PORT_LINUX_DIR}/src/lib/display_backends/wayland.c
    ${LV_PORT_LINUX_DIR}/src/lib/indev_backends/evdev.c
)

add_library(app_music_linux ${LV_LINUX_SRC})
target_link_libraries(app_music_linux PUBLIC
    lvgl::lvgl
    PkgConfig::WAYLAND
)

add_executable(${PROJECT_NAME}
    src/main.c
    src/app_ui.c
    src/music_alsa.c
    ${WAYLAND_XDG_SHELL_SOURCE}
)

target_include_directories(${PROJECT_NAME} PRIVATE
    ${LV_PORT_LINUX_DIR}/lvgl/include
    ${LV_PORT_LINUX_DIR}/lvgl/include/lvgl
    ${LV_PORT_LINUX_DIR}/src/lib
    ${LV_PORT_LINUX_BUILD_DIR}/lvgl
    ${LV_PORT_LINUX_BUILD_DIR}
    ${WAYLAND_PROTOCOL_DIR}
)

target_link_libraries(${PROJECT_NAME} PRIVATE
    app_music_linux
    PkgConfig::ALSA
    Threads::Threads
    m
)

install(TARGETS ${PROJECT_NAME} DESTINATION bin)
install(FILES app-music.desktop DESTINATION share/applications)
install(FILES assets/app-music-256.png
    DESTINATION share/icons/hicolor/256x256/apps
    RENAME app-music.png)
install(FILES assets/Sunny_Steps.wav
    DESTINATION share/app-music/samples)
install(FILES assets/SAMPLE_LICENSE.txt
    DESTINATION share/licenses/app-music)
