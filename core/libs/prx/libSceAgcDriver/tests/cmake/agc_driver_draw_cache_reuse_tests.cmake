if(BUILD_TESTING)
    agc_add_draw_pipeline_test(agc_driver_draw_cache_reuse)
    foreach(mode IN ITEMS reference enabled)
        set(name agc_driver_uniform_indirect_records_${mode})
        add_test(NAME ${name} COMMAND agc_driver_draw_cache_reuse_tests uniform-records)
        set_tests_properties(${name} PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_GPL=1;APS5_PROFILE_DRAW=1" SKIP_RETURN_CODE 77 TIMEOUT 30)
        if(mode STREQUAL "enabled")
            set_property(TEST ${name} APPEND PROPERTY ENVIRONMENT "APS5_UNIFORM_INDIRECT_RECORDS=1")
        endif()
        if(WIN32)
            set_tests_properties(${name} PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endforeach()
    agc_add_draw_pipeline_test(agc_driver_draw_data_hit_user_words)
    add_test(NAME agc_driver_draw_cache_reuse_off COMMAND agc_driver_draw_cache_reuse_tests)
    set_tests_properties(agc_driver_draw_cache_reuse_off PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_GPL=1" SKIP_RETURN_CODE 77)
    add_test(NAME agc_driver_draw_cache_reuse_verify COMMAND agc_driver_draw_cache_reuse_tests)
    set_tests_properties(agc_driver_draw_cache_reuse_verify PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_VERIFY_DRAW_DATA_HITS=1" SKIP_RETURN_CODE 77)
    add_test(NAME agc_driver_draw_cache_reuse_entry_verify COMMAND agc_driver_draw_cache_reuse_tests)
    set_tests_properties(agc_driver_draw_cache_reuse_entry_verify PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_VERIFY_DRAW_ENTRIES=1" SKIP_RETURN_CODE 77 FAIL_REGULAR_EXPRESSION "FATAL:")
    if(WIN32)
        set_tests_properties(agc_driver_draw_cache_reuse_entry_verify PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_driver_draw_cache_reuse_inline COMMAND agc_driver_draw_cache_reuse_tests)
    set_tests_properties(agc_driver_draw_cache_reuse_inline PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_PIPELINED_DRAWS=0;APS5_VERIFY_DRAW_RECIPE=1;APS5_VERIFY_REGISTER_KEYS=1" SKIP_RETURN_CODE 77)
    add_test(NAME agc_driver_draw_cache_reuse_indirect COMMAND agc_driver_draw_cache_reuse_tests)
    set_tests_properties(agc_driver_draw_cache_reuse_indirect PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_DRAW_CACHE_INDIRECT=1;APS5_PROFILE_DRAW=1" SKIP_RETURN_CODE 77)
    add_test(NAME agc_driver_draw_cache_reuse_push_word COMMAND agc_driver_draw_cache_reuse_tests)
    set_tests_properties(agc_driver_draw_cache_reuse_push_word PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_DRAW_CACHE_INDIRECT=1;APS5_DRAW_CACHE_PUSH_WORD=1;APS5_PROFILE_DRAW=1" SKIP_RETURN_CODE 77)
    add_test(NAME agc_driver_draw_cache_reuse_push_word_verify COMMAND agc_driver_draw_cache_reuse_tests)
    set_tests_properties(agc_driver_draw_cache_reuse_push_word_verify PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_DRAW_CACHE_INDIRECT=1;APS5_DRAW_CACHE_PUSH_WORD=1;APS5_VERIFY_DRAW_PUSH_WORD=1;APS5_PROFILE_DRAW=1" SKIP_RETURN_CODE 77)
    set_tests_properties(agc_driver_draw_cache_reuse agc_driver_draw_cache_reuse_off agc_driver_draw_cache_reuse_verify agc_driver_draw_cache_reuse_inline agc_driver_draw_cache_reuse_indirect agc_driver_draw_cache_reuse_push_word agc_driver_draw_cache_reuse_push_word_verify PROPERTIES FAIL_REGULAR_EXPRESSION "FATAL:")
    set_property(TEST agc_driver_draw_cache_reuse agc_driver_draw_cache_reuse_off APPEND PROPERTY ENVIRONMENT "APS5_VERIFY_DRAW_RECIPE=1" "APS5_VERIFY_REGISTER_KEYS=1")
    add_test(NAME agc_driver_draw_cache_reuse_pass_attachments_verify COMMAND agc_driver_draw_cache_reuse_tests)
    set_tests_properties(agc_driver_draw_cache_reuse_pass_attachments_verify PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_DRAW_PIPELINE=1;APS5_PIPELINED_DRAWS=32;APS5_PIPELINE_DISPATCH=1;APS5_VERIFY_PASS_ATTACHMENTS=1" SKIP_RETURN_CODE 77 FAIL_REGULAR_EXPRESSION "FATAL:;differ from the full lookup")
    add_test(NAME agc_driver_draw_data_hit_user_words_verify COMMAND agc_driver_draw_data_hit_user_words_tests)
    set_tests_properties(agc_driver_draw_data_hit_user_words_verify PROPERTIES ENVIRONMENT "APS5_VERIFY_DRAW_DATA_HITS=1" SKIP_RETURN_CODE 77)
    add_test(NAME agc_driver_draw_data_hit_user_words_refresh COMMAND agc_driver_draw_data_hit_user_words_tests)
    set_tests_properties(agc_driver_draw_data_hit_user_words_refresh PROPERTIES ENVIRONMENT "APS5_DRAW_PIPELINE=1" SKIP_RETURN_CODE 77)
    add_test(NAME agc_driver_draw_data_hit_user_words_table_keep COMMAND agc_driver_draw_data_hit_user_words_tests)
    set_tests_properties(agc_driver_draw_data_hit_user_words_table_keep PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_DRAW_PIPELINE=1;APS5_PIPELINED_DRAWS=32;APS5_PIPELINE_DISPATCH=1;APS5_DRAW_TABLE_SNAPSHOT=1" SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_property(TEST
        agc_driver_draw_cache_reuse
        agc_driver_draw_cache_reuse_draw_pipeline
        agc_driver_draw_cache_reuse_plan_verify
        agc_driver_draw_cache_reuse_off
        agc_driver_draw_cache_reuse_verify
        agc_driver_draw_cache_reuse_entry_verify
        agc_driver_draw_cache_reuse_inline
        agc_driver_draw_cache_reuse_indirect
        agc_driver_draw_cache_reuse_push_word
        agc_driver_draw_cache_reuse_push_word_verify
        agc_driver_draw_cache_reuse_pass_attachments_verify
        agc_driver_draw_data_hit_user_words
        agc_driver_draw_data_hit_user_words_draw_pipeline
        agc_driver_draw_data_hit_user_words_plan_verify
        agc_driver_draw_data_hit_user_words_verify
        agc_driver_draw_data_hit_user_words_refresh
        agc_driver_draw_data_hit_user_words_table_keep
        APPEND PROPERTY ENVIRONMENT "APS5_DRAW_STAGE_REPLAY=0")
    foreach(mode IN ITEMS live verify)
        set(name agc_driver_draw_stage_replay_${mode})
        add_test(NAME ${name} COMMAND agc_driver_draw_data_hit_user_words_tests --stage-replay)
        set_tests_properties(${name} PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_GPL=1;APS5_TRACE_DRAW_CACHE=1"
            SKIP_RETURN_CODE 77 TIMEOUT 30 FAIL_REGULAR_EXPRESSION "FATAL:")
        if(mode STREQUAL "verify")
            set_property(TEST ${name} APPEND PROPERTY ENVIRONMENT "APS5_DRAW_STAGE_REPLAY=1;APS5_VERIFY_DRAW_DATA_HITS=1")
        endif()
        if(WIN32)
            set_tests_properties(${name} PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endforeach()
    if(WIN32)
        set_tests_properties(agc_driver_draw_cache_reuse_off agc_driver_draw_cache_reuse_verify agc_driver_draw_cache_reuse_inline agc_driver_draw_cache_reuse_indirect agc_driver_draw_cache_reuse_push_word agc_driver_draw_cache_reuse_push_word_verify agc_driver_draw_cache_reuse_pass_attachments_verify agc_driver_draw_data_hit_user_words_verify agc_driver_draw_data_hit_user_words_refresh agc_driver_draw_data_hit_user_words_table_keep PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

if(BUILD_TESTING)
    foreach(dumpMode graphics filtered disabled)
        set(dumpTest agc_driver_graphics_dump_${dumpMode})
        add_test(NAME ${dumpTest} COMMAND agc_driver_draw_cache_reuse_tests --dump-${dumpMode})
        set_tests_properties(${dumpTest} PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77)
        if(NOT dumpMode STREQUAL "disabled")
            set_property(TEST ${dumpTest} APPEND PROPERTY ENVIRONMENT "APS5_DUMP_GRAPHICS_SHADERS=1")
        endif()
        if(WIN32)
            set_tests_properties(${dumpTest} PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endforeach()
endif()
