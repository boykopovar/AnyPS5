add_test_executable(agc_label_writers_tests EXCLUDE_FROM_ALL tests/LabelWriters.cpp)
target_include_directories(agc_label_writers_tests PRIVATE
        ${LIBS_INCLUDE_DIR}
        ${CMAKE_SOURCE_DIR}/core/shader/recompiler
        ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR}
        ${ANYPS5_SPIRV_HEADERS_INCLUDE_DIR}
)
target_link_libraries(agc_label_writers_tests PRIVATE libSceAgcDriver libc)
set_target_properties(agc_label_writers_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(agc_label_writers_tests)
agc_add_default_test(agc_label_writers_tests)
set_property(TEST agc_label_writers APPEND PROPERTY ENVIRONMENT "APS5_TRACE_FRAME_WAITS=1")
