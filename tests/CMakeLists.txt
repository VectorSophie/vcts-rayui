add_library(rayui_testsupport STATIC swr.c sample_ui.c)
target_include_directories(rayui_testsupport PUBLIC .)
target_include_directories(rayui_testsupport SYSTEM PRIVATE ${RAYUI_STB_DIR})
target_link_libraries(rayui_testsupport PUBLIC vcts_rayui_core)
target_compile_definitions(rayui_testsupport PUBLIC RAYUI_FONT_DIR="${RAYUI_FONT_DIR}"
                           RAYUI_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/golden")
rayui_warnings(rayui_testsupport)

add_executable(test_core test_core.c)
target_link_libraries(test_core PRIVATE rayui_testsupport)
rayui_warnings(test_core)
add_test(NAME core COMMAND test_core WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

if(TARGET vcts_rayui_tray AND UNIX AND NOT APPLE AND DBUS_FOUND)
  add_executable(test_tray tray/test_tray.c)
  target_link_libraries(test_tray PRIVATE vcts_rayui_tray)
  rayui_warnings(test_tray)
  add_test(NAME tray_sni COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tray/run_tray_test.sh $<TARGET_FILE:test_tray>
           ${CMAKE_CURRENT_SOURCE_DIR}/tray/mock_host.py WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
  set_tests_properties(tray_sni PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 30)
endif()

if(TARGET vcts_rayui_raylib)
  add_executable(test_gpu test_gpu.c)
  target_link_libraries(test_gpu PRIVATE rayui_testsupport vcts_rayui_raylib)
  rayui_warnings(test_gpu)
  add_test(NAME gpu_matches_reference COMMAND test_gpu WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
  set_tests_properties(gpu_matches_reference PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
endif()
