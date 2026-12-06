add_test_executable(agc_gcn_vop3_modifiers_tests EXCLUDE_FROM_ALL tests/GcnVop3Modifiers.cpp)
target_link_libraries(agc_gcn_vop3_modifiers_tests PRIVATE shader_recompiler_agc_driver libc)
set_target_properties(agc_gcn_vop3_modifiers_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(agc_gcn_vop3_modifiers_tests)

if(BUILD_TESTING)
    set_target_properties(agc_gcn_vop3_modifiers_tests PROPERTIES EXCLUDE_FROM_ALL OFF)
    add_test(NAME agc_gcn_vop3_modifiers COMMAND agc_gcn_vop3_modifiers_tests)
    if(WIN32)
        set_tests_properties(agc_gcn_vop3_modifiers PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
