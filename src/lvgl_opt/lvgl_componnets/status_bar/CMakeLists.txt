cmake_minimum_required(VERSION 3.10)
project(lvgl_status_bar LANGUAGES C CXX)

set(CMAKE_C_STANDARD 99)
set(CMAKE_CXX_STANDARD 17)

set(LV_PORT_LINUX_DIR "${CMAKE_CURRENT_LIST_DIR}/../../lv_port_linux" CACHE PATH
    "lv_port_linux root")
set(LV_PORT_LINUX_BUILD_DIR "${LV_PORT_LINUX_DIR}/build" CACHE PATH
    "lv_port_linux build directory")
set(LVGL_CONF "${LV_PORT_LINUX_BUILD_DIR}/lvgl/lv_conf_expanded.h")
set(WAYLAND_PROTOCOL_DIR
    "${LV_PORT_LINUX_BUILD_DIR}/lvgl/wayland-protocols")
set(WAYLAND_XDG_SHELL_SOURCE
    "${WAYLAND_PROTOCOL_DIR}/wayland_xdg_shell.c")

if(NOT EXISTS "${LVGL_CONF}")
    message(FATAL_ERROR
        "LVGL configuration not found: ${LVGL_CONF}\n"
        "Configure lv_port_linux before building the status bar.")
endif()

if(NOT EXISTS "${WAYLAND_XDG_SHELL_SOURCE}")
    message(FATAL_ERROR
        "Wayland protocol source not found: ${WAYLAND_XDG_SHELL_SOURCE}\n"
        "Configure and build lv_port_linux before building the status bar.")
endif()

set(LV_BUILD_CONF_PATH "${LVGL_CONF}" CACHE STRING "" FORCE)
set(CONFIG_LV_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_BUILD_DEMOS OFF CACHE BOOL "" FORCE)
add_compile_options(-I${WAYLAND_PROTOCOL_DIR})
add_subdirectory(${LV_PORT_LINUX_DIR}/lvgl ${CMAKE_BINARY_DIR}/lvgl)

find_package(PkgConfig REQUIRED)
pkg_check_modules(WAYLAND REQUIRED IMPORTED_TARGET
    wayland-client
    wayland-cursor
    xkbcommon
)
find_program(WAYLAND_SCANNER wayland-scanner REQUIRED)

set(DESKTOP_SHELL_XML
    "${CMAKE_CURRENT_LIST_DIR}/protocol/weston-desktop-shell.xml")
set(DESKTOP_SHELL_HEADER
    "${CMAKE_CURRENT_BINARY_DIR}/weston-desktop-shell-client-protocol.h")
set(DESKTOP_SHELL_CODE
    "${CMAKE_CURRENT_BINARY_DIR}/weston-desktop-shell-protocol.c")

add_custom_command(
    OUTPUT "${DESKTOP_SHELL_HEADER}"
    COMMAND ${WAYLAND_SCANNER} client-header
            "${DESKTOP_SHELL_XML}" "${DESKTOP_SHELL_HEADER}"
    DEPENDS "${DESKTOP_SHELL_XML}"
    VERBATIM
)
add_custom_command(
    OUTPUT "${DESKTOP_SHELL_CODE}"
    COMMAND ${WAYLAND_SCANNER} private-code
            "${DESKTOP_SHELL_XML}" "${DESKTOP_SHELL_CODE}"
    DEPENDS "${DESKTOP_SHELL_XML}" "${DESKTOP_SHELL_HEADER}"
    VERBATIM
)

add_executable(${PROJECT_NAME}
    src/main.c
    src/status_bar_ui.c
    src/system_status.c
    src/wayland_panel.c
    "${WAYLAND_XDG_SHELL_SOURCE}"
    "${DESKTOP_SHELL_HEADER}"
    "${DESKTOP_SHELL_CODE}"
)

target_include_directories(${PROJECT_NAME} PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/src"
    "${CMAKE_CURRENT_BINARY_DIR}"
    "${LV_PORT_LINUX_DIR}/lvgl/include"
    "${LV_PORT_LINUX_DIR}/lvgl/include/lvgl"
    "${LV_PORT_LINUX_BUILD_DIR}/lvgl"
    "${LV_PORT_LINUX_BUILD_DIR}"
    "${WAYLAND_PROTOCOL_DIR}"
)

target_compile_definitions(${PROJECT_NAME} PRIVATE _POSIX_C_SOURCE=200809L)
target_link_libraries(${PROJECT_NAME} PRIVATE
    lvgl::lvgl
    PkgConfig::WAYLAND
    m
)

# Internal ThorVG is C++, even though this application is written in C.
set_target_properties(${PROJECT_NAME} PROPERTIES LINKER_LANGUAGE CXX)

install(TARGETS ${PROJECT_NAME} DESTINATION bin)
