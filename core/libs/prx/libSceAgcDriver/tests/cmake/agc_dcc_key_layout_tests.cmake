add_test_executable(agc_dcc_key_layout_tests EXCLUDE_FROM_ALL tests/DccKeyLayout.cpp)
target_include_directories(agc_dcc_key_layout_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/core/shader/recompiler ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR})
target_link_libraries(agc_dcc_key_layout_tests PRIVATE libSceAgcDriver libc)
set_target_properties(agc_dcc_key_layout_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(agc_dcc_key_layout_tests)

if(BUILD_TESTING)
    set_target_properties(agc_dcc_key_layout_tests PROPERTIES EXCLUDE_FROM_ALL OFF)
    add_test(NAME agc_dcc_key_layout COMMAND agc_dcc_key_layout_tests)
    if(WIN32)
        set_tests_properties(agc_dcc_key_layout PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
