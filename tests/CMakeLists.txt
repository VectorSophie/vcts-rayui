add_library(rayui_testsupport STATIC swr.c sample_ui.c)
target_include_directories(rayui_testsupport PUBLIC . PRIVATE ${RAYUI_STB_DIR})
target_link_libraries(rayui_testsupport PUBLIC vcts_rayui_core)
target_compile_definitions(rayui_testsupport PUBLIC RAYUI_FONT_DIR="${RAYUI_FONT_DIR}"
                           RAYUI_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/golden")
rayui_warnings(rayui_testsupport)

add_executable(test_core test_core.c)
target_link_libraries(test_core PRIVATE rayui_testsupport)
rayui_warnings(test_core)
add_test(NAME core COMMAND test_core WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
