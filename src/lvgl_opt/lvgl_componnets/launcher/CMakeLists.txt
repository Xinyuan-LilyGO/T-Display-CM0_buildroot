cmake_minimum_required(VERSION 3.10)
project(launcher LANGUAGES C CXX)

set(CMAKE_C_STANDARD 99)
set(CMAKE_CXX_STANDARD 17)

# --------------------------------------------------------------------------
# 1. 定位 lv_port_linux (改成你的实际路径)
# --------------------------------------------------------------------------
set(LV_PORT_LINUX_DIR "${CMAKE_CURRENT_LIST_DIR}/../../lv_port_linux" CACHE PATH "lv_port_linux root")
set(LV_PORT_LINUX_BUILD_DIR "${LV_PORT_LINUX_DIR}/build" CACHE PATH "lv_port_linux build dir")
set(WAYLAND_XDG_SHELL_SOURCE
    "${LV_PORT_LINUX_BUILD_DIR}/lvgl/wayland-protocols/wayland_xdg_shell.c")

if(NOT EXISTS ${LV_PORT_LINUX_DIR})
    message(FATAL_ERROR "LV_PORT_LINUX_DIR not found: ${LV_PORT_LINUX_DIR}")
endif()

# --------------------------------------------------------------------------
# 2. 检查 lv_port_linux 是否已配置（生成 lv_conf.h）
# --------------------------------------------------------------------------
if(NOT EXISTS ${LV_PORT_LINUX_BUILD_DIR}/lvgl/lv_conf_expanded.h)
    message(FATAL_ERROR "lv_port_linux 尚未配置，请先执行:\n"
                        "  cd ${LV_PORT_LINUX_DIR}\n"
                        "  cmake -B build -GNinja -DCMAKE_TOOLCHAIN_FILE=cmake/buildroot_cross_compile_setup.cmake -S .")
endif()

if(NOT EXISTS ${WAYLAND_XDG_SHELL_SOURCE})
    message(FATAL_ERROR "Wayland protocol source not found: ${WAYLAND_XDG_SHELL_SOURCE}\n"
                        "Please configure lv_port_linux first to generate it.")
endif()

# --------------------------------------------------------------------------
# 3. 引用 lvgl 子模块，指定 lv_port_linux 生成的配置文件路径
# --------------------------------------------------------------------------
set(LV_BUILD_CONF_PATH "${LV_PORT_LINUX_BUILD_DIR}/lvgl/lv_conf_expanded.h" CACHE STRING "" FORCE)
# 给 lvgl 加 wayland-protocols 头文件路径
add_compile_options(-I${LV_PORT_LINUX_BUILD_DIR}/lvgl/wayland-protocols)
add_subdirectory(${LV_PORT_LINUX_DIR}/lvgl ${CMAKE_BINARY_DIR}/lvgl)

# LV_BUILD_CONF_PATH points at an already-expanded configuration, so LVGL's
# CMake dependency discovery does not see that Wayland is enabled. Resolve the
# libraries explicitly through the cross SDK's pkg-config wrapper.
find_package(PkgConfig REQUIRED)
find_package(Threads REQUIRED)
pkg_check_modules(WAYLAND REQUIRED IMPORTED_TARGET
    wayland-client
    wayland-cursor
    xkbcommon
)

# --------------------------------------------------------------------------
# 4. 自己编译驱动层（从 lv_port_linux/src/lib）
# --------------------------------------------------------------------------
file(GLOB LV_LINUX_SRC ${LV_PORT_LINUX_DIR}/src/lib/*.c)
set(DISPLAY_BACKENDS ${LV_PORT_LINUX_DIR}/src/lib/display_backends)
set(INDEV_BACKENDS   ${LV_PORT_LINUX_DIR}/src/lib/indev_backends)

list(APPEND LV_LINUX_SRC ${DISPLAY_BACKENDS}/wayland.c)
list(APPEND LV_LINUX_SRC ${INDEV_BACKENDS}/evdev.c)

add_library(lvgl_linux ${LV_LINUX_SRC})
target_link_libraries(lvgl_linux PUBLIC
    lvgl::lvgl
    PkgConfig::WAYLAND
)

# --------------------------------------------------------------------------
# 5. launcher 可执行文件
# --------------------------------------------------------------------------
add_executable(${PROJECT_NAME}
    src/main.c
    src/launcher.c
    src/launcher_control.c
    ${WAYLAND_XDG_SHELL_SOURCE}
)

target_include_directories(${PROJECT_NAME} PRIVATE
    ${LV_PORT_LINUX_DIR}/lvgl/include
    ${LV_PORT_LINUX_DIR}/lvgl/include/lvgl
    ${LV_PORT_LINUX_DIR}/src/lib
    ${LV_PORT_LINUX_BUILD_DIR}/lvgl          # lv_conf_expanded.h
    ${LV_PORT_LINUX_BUILD_DIR}               # autoconf.h
    ${LV_PORT_LINUX_BUILD_DIR}/lvgl/wayland-protocols   # wayland_xdg_shell.h
)

target_link_libraries(${PROJECT_NAME} PRIVATE
    lvgl_linux
    Threads::Threads
    m
)

# The executable contains only C sources, but internal ThorVG is C++. Force the
# C++ driver for the final link so libstdc++ is included automatically.
set_target_properties(${PROJECT_NAME} PROPERTIES LINKER_LANGUAGE CXX)

install(TARGETS ${PROJECT_NAME} DESTINATION bin)
