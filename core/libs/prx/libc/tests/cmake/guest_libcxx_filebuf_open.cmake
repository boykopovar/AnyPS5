if(TARGET file_streams_tests)
    add_test(NAME guest_libcxx_filebuf_open COMMAND file_streams_tests libcxx_filebuf_open.tmp --libcxx-filebuf-open)
    set_tests_properties(guest_libcxx_filebuf_open PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_libcxx_filebuf_open PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel>")
    endif()
endif()
