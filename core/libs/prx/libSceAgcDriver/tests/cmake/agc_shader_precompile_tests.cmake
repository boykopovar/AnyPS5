if(BUILD_TESTING)
    add_test_executable(agc_shader_precompile_tests tests/ShaderPrecompile.cpp)
    target_include_directories(agc_shader_precompile_tests PRIVATE
            ${LIBS_INCLUDE_DIR}
            ${CMAKE_SOURCE_DIR}/core/shader/recompiler
            ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR}
            ${ANYPS5_SPIRV_HEADERS_INCLUDE_DIR}
    )
    target_link_libraries(agc_shader_precompile_tests PRIVATE libSceAgcDriver libc)
    set_target_properties(agc_shader_precompile_tests PROPERTIES CXX_EXTENSIONS OFF)
    configure_windows_unwind(agc_shader_precompile_tests)
    add_dependencies(agc_shader_precompile_tests agc_shader_precompile)
    add_test(NAME agc_shader_precompile COMMAND agc_shader_precompile_tests $<TARGET_FILE:agc_shader_precompile>)
    set_tests_properties(agc_shader_precompile PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
    if(WIN32)
        set_tests_properties(agc_shader_precompile PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
