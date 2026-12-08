cmake_minimum_required(VERSION 3.16)
project(touch_gesture VERSION 1.0.0 LANGUAGES C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

add_library(gesture_detector src/gesture_detector.c)
target_include_directories(gesture_detector PUBLIC include)
target_compile_options(gesture_detector PRIVATE -Wall -Wextra -Wpedantic)

add_executable(touch_gesture src/main.c)
target_link_libraries(touch_gesture PRIVATE gesture_detector)
target_compile_options(touch_gesture PRIVATE -Wall -Wextra -Wpedantic)

include(CTest)
if(BUILD_TESTING)
    add_executable(gesture_detector_test tests/test_gesture_detector.c)
    target_link_libraries(gesture_detector_test PRIVATE gesture_detector)
    target_compile_options(gesture_detector_test PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME gesture_detector_test COMMAND gesture_detector_test)
endif()

install(TARGETS touch_gesture RUNTIME DESTINATION bin)
