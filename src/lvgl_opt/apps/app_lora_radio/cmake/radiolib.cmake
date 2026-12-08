# Official, unmodified RadioLib 8.0.0, bundled for offline Buildroot builds.
set(RADIOLIB_DIR "${CMAKE_CURRENT_LIST_DIR}/../third_party/RadioLib")
add_subdirectory("${RADIOLIB_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/radiolib" EXCLUDE_FROM_ALL)
