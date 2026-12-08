# CMP0079 (CMake 3.13) permits adding Wayland dependencies to the LVGL
# target created by add_subdirectory below.
cmake_minimum_required(VERSION 3.13)
project(app_usb_speed LANGUAGES C CXX)

set(CMAKE_C_STANDARD 99)
set(CMAKE_CXX_STANDARD 17)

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

# LVGL can also query pkg-config while being configured. Set the target
# search paths before adding it so host libraries cannot enter a cross build.
if(CMAKE_CROSSCOMPILING AND CMAKE_SYSROOT)
    set(ENV{PKG_CONFIG_SYSROOT_DIR} "${CMAKE_SYSROOT}")
    set(ENV{PKG_CONFIG_LIBDIR}
        "${CMAKE_SYSROOT}/usr/lib/pkgconfig:${CMAKE_SYSROOT}/usr/share/pkgconfig")
    set(ENV{PKG_CONFIG_PATH} "")
endif()
find_package(PkgConfig REQUIRED)
find_package(Threads REQUIRED)
pkg_check_modules(WAYLAND REQUIRED IMPORTED_TARGET
    wayland-client
    wayland-cursor
    xkbcommon
)

set(LV_BUILD_CONF_PATH "${LVGL_CONF}" CACHE STRING "" FORCE)
add_compile_options(-I${WAYLAND_PROTOCOL_DIR})
add_subdirectory(${LV_PORT_LINUX_DIR}/lvgl ${CMAKE_BINARY_DIR}/lvgl)
# When reusing an expanded configuration, LVGL's CMake feature variables may
# be unset. Its Wayland sources still need the SDK's include directories.
target_link_libraries(lvgl PRIVATE PkgConfig::WAYLAND)

file(GLOB LV_LINUX_SRC ${LV_PORT_LINUX_DIR}/src/lib/*.c)
list(APPEND LV_LINUX_SRC
    ${LV_PORT_LINUX_DIR}/src/lib/display_backends/wayland.c
    ${LV_PORT_LINUX_DIR}/src/lib/indev_backends/evdev.c
)

add_library(app_usb_speed_linux ${LV_LINUX_SRC})
target_link_libraries(app_usb_speed_linux PUBLIC
    lvgl::lvgl
    PkgConfig::WAYLAND
)

add_executable(${PROJECT_NAME}
    src/main.c
    src/app_ui.c
    src/usb_speed.c
    src/usb_mounts.c
    src/usb_storage.c
    src/usb_link.c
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
    app_usb_speed_linux
    Threads::Threads
    m
)
set_target_properties(${PROJECT_NAME} PROPERTIES LINKER_LANGUAGE CXX)

install(TARGETS ${PROJECT_NAME} DESTINATION bin)
install(FILES app-usb-speed.desktop DESTINATION share/applications)
install(FILES assets/app-usb-speed-256.png
        DESTINATION share/icons/hicolor/256x256/apps
        RENAME app-usb-speed.png)

