cmake_minimum_required(VERSION 3.10)
project(app_meshtastic LANGUAGES C CXX)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(LV_PORT_LINUX_DIR "${CMAKE_CURRENT_LIST_DIR}/../../lv_port_linux" CACHE PATH "lv_port_linux root")
set(LV_PORT_LINUX_BUILD_DIR "${LV_PORT_LINUX_DIR}/build" CACHE PATH "lv_port_linux build directory")
set(LVGL_CONF "${LV_PORT_LINUX_BUILD_DIR}/lvgl/lv_conf_expanded.h")
set(WAYLAND_PROTOCOL_DIR "${LV_PORT_LINUX_BUILD_DIR}/lvgl/wayland-protocols")
set(WAYLAND_XDG_SHELL_SOURCE "${WAYLAND_PROTOCOL_DIR}/wayland_xdg_shell.c")

if(NOT EXISTS "${LVGL_CONF}")
    message(FATAL_ERROR "LVGL configuration not found: ${LVGL_CONF}")
endif()
if(NOT EXISTS "${WAYLAND_XDG_SHELL_SOURCE}")
    message(FATAL_ERROR "Wayland protocol source not found: ${WAYLAND_XDG_SHELL_SOURCE}")
endif()

# Keep native single-touch input for widgets. Map-only pinch uses an independent
# Wayland touch subscription in map_touch.c, never the global gesture path.
# LVGL and this app must share the same config (input structs differ).
configure_file(cmake/lv_conf_app.h.in "${CMAKE_CURRENT_BINARY_DIR}/lv_conf_app.h" @ONLY)
set(LV_BUILD_CONF_PATH "${CMAKE_CURRENT_BINARY_DIR}/lv_conf_app.h" CACHE STRING "" FORCE)
add_compile_options(-I${WAYLAND_PROTOCOL_DIR})
add_subdirectory(${LV_PORT_LINUX_DIR}/lvgl ${CMAKE_BINARY_DIR}/lvgl EXCLUDE_FROM_ALL)

find_package(PkgConfig REQUIRED)
if(CMAKE_CROSSCOMPILING AND CMAKE_SYSROOT)
    set(ENV{PKG_CONFIG_SYSROOT_DIR} "${CMAKE_SYSROOT}")
    set(ENV{PKG_CONFIG_LIBDIR}
        "${CMAKE_SYSROOT}/usr/lib/pkgconfig:${CMAKE_SYSROOT}/usr/share/pkgconfig")
    set(ENV{PKG_CONFIG_PATH} "")
endif()
pkg_check_modules(WAYLAND REQUIRED IMPORTED_TARGET
    wayland-client wayland-cursor xkbcommon)
find_package(Threads REQUIRED)

file(GLOB LV_LINUX_SRC ${LV_PORT_LINUX_DIR}/src/lib/*.c)
list(APPEND LV_LINUX_SRC
    ${LV_PORT_LINUX_DIR}/src/lib/display_backends/wayland.c
    ${LV_PORT_LINUX_DIR}/src/lib/indev_backends/evdev.c)
add_library(app_meshtastic_linux ${LV_LINUX_SRC})
target_link_libraries(app_meshtastic_linux PUBLIC lvgl::lvgl PkgConfig::WAYLAND)

add_executable(${PROJECT_NAME}
    src/main.c
    src/app_ui.c
    src/map_touch.c
    src/mesh_backend.cpp
    src/map_downloader.cpp
    ${WAYLAND_XDG_SHELL_SOURCE})
target_include_directories(${PROJECT_NAME} PRIVATE
    ${LV_PORT_LINUX_DIR}/lvgl/include
    ${LV_PORT_LINUX_DIR}/lvgl/include/lvgl
    ${LV_PORT_LINUX_DIR}/src/lib
    ${LV_PORT_LINUX_BUILD_DIR}/lvgl
    ${LV_PORT_LINUX_BUILD_DIR}
    ${WAYLAND_PROTOCOL_DIR})
target_compile_options(${PROJECT_NAME} PRIVATE -Wall -Wextra)
target_link_libraries(${PROJECT_NAME} PRIVATE app_meshtastic_linux Threads::Threads m)
if(WIN32)
    target_link_libraries(${PROJECT_NAME} PRIVATE ws2_32)
endif()
set_target_properties(${PROJECT_NAME} PROPERTIES LINKER_LANGUAGE CXX)

install(TARGETS ${PROJECT_NAME} DESTINATION bin COMPONENT meshtastic_app)
install(FILES app-meshtastic.desktop DESTINATION share/applications COMPONENT meshtastic_app)
install(FILES assets/app-meshtastic-256.png
    DESTINATION share/icons/hicolor/256x256/apps
    RENAME app-meshtastic.png COMPONENT meshtastic_app)
install(DIRECTORY assets/world-map/ DESTINATION share/meshtastic/basemap COMPONENT meshtastic_app)
