if(BUILD_TESTING)
    add_test_executable(agc_shader_request_journal_tests tests/ShaderRequestJournal.cpp)
    target_include_directories(agc_shader_request_journal_tests PRIVATE
            ${LIBS_INCLUDE_DIR}
            ${CMAKE_SOURCE_DIR}/core/shader/recompiler
            ${CMAKE_SOURCE_DIR}/core/shader/recompiler/RdnaDecoder/include
            ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR}
            ${ANYPS5_SPIRV_HEADERS_INCLUDE_DIR}
    )
    target_link_libraries(agc_shader_request_journal_tests PRIVATE libSceAgcDriver libc)
    set_target_properties(agc_shader_request_journal_tests PROPERTIES CXX_EXTENSIONS OFF)
    configure_windows_unwind(agc_shader_request_journal_tests)
    add_test(NAME agc_shader_request_journal COMMAND agc_shader_request_journal_tests)
    add_test(NAME agc_shader_request_journal_shutdown_held_lock COMMAND agc_shader_request_journal_tests --shutdown-held-lock)
    set_tests_properties(agc_shader_request_journal PROPERTIES TIMEOUT 30)
    set_tests_properties(agc_shader_request_journal_shutdown_held_lock PROPERTIES TIMEOUT 10)
    if(WIN32)
        set_tests_properties(agc_shader_request_journal agc_shader_request_journal_shutdown_held_lock PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
