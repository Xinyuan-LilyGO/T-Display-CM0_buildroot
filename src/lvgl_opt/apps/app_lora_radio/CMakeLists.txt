cmake_minimum_required(VERSION 3.13)
project(app_lora_radio LANGUAGES C CXX)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 20)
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

set(LV_BUILD_CONF_PATH "${LVGL_CONF}" CACHE STRING "" FORCE)
add_compile_options(-I${WAYLAND_PROTOCOL_DIR})
add_subdirectory(${LV_PORT_LINUX_DIR}/lvgl ${CMAKE_BINARY_DIR}/lvgl EXCLUDE_FROM_ALL)
find_package(PkgConfig REQUIRED)
# Keep pkg-config inside the Buildroot sysroot during cross compilation.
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
find_package(Threads REQUIRED)

file(GLOB LV_LINUX_SRC ${LV_PORT_LINUX_DIR}/src/lib/*.c)
list(APPEND LV_LINUX_SRC
    ${LV_PORT_LINUX_DIR}/src/lib/display_backends/wayland.c
    ${LV_PORT_LINUX_DIR}/src/lib/indev_backends/evdev.c)
add_library(app_lora_radio_linux ${LV_LINUX_SRC})
target_link_libraries(app_lora_radio_linux PUBLIC lvgl::lvgl PkgConfig::WAYLAND)

include(cmake/radiolib.cmake)

add_executable(${PROJECT_NAME}
    src/main.c
    src/app_shutdown.c
    src/display_guard.c
    src/app_ui.c
    src/lora_backend.cpp
    src/linux_radio_hal.cpp
    ${WAYLAND_XDG_SHELL_SOURCE})
target_include_directories(${PROJECT_NAME} PRIVATE
    ${LV_PORT_LINUX_DIR}/lvgl/include
    ${LV_PORT_LINUX_DIR}/lvgl/include/lvgl
    ${LV_PORT_LINUX_DIR}/src/lib
    ${LV_PORT_LINUX_BUILD_DIR}/lvgl
    ${LV_PORT_LINUX_BUILD_DIR}
    ${WAYLAND_PROTOCOL_DIR})
target_link_libraries(${PROJECT_NAME} PRIVATE app_lora_radio_linux RadioLib Threads::Threads m)
set_target_properties(${PROJECT_NAME} PROPERTIES LINKER_LANGUAGE CXX)

install(TARGETS ${PROJECT_NAME} DESTINATION bin COMPONENT lora_radio_app)
install(FILES app-lora-radio.desktop DESTINATION share/applications COMPONENT lora_radio_app)
install(FILES assets/app-lora-radio-256.png
    DESTINATION share/icons/hicolor/256x256/apps
    RENAME app-lora-radio.png COMPONENT lora_radio_app)
install(FILES third_party/RadioLib/license.txt
    DESTINATION share/licenses/app-lora-radio RENAME RadioLib.txt COMPONENT lora_radio_app)
