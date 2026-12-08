if(BUILD_TESTING AND MINGW)
    add_test_executable(agc_descriptor_heap_message_free_tests
        tests/DescriptorHeapMessages.cpp
        tests/AllocationCounter.cpp
        $<FILTER:$<TARGET_OBJECTS:libSceAgcDriver>,INCLUDE,/Graphics/src/DescriptorHeap\\.cpp\\.>)
    target_include_directories(agc_descriptor_heap_message_free_tests PRIVATE
        $<TARGET_PROPERTY:libSceAgcDriver,INCLUDE_DIRECTORIES>)
    target_link_libraries(agc_descriptor_heap_message_free_tests PRIVATE
        libSceAgcDriver
        libc
        libkernel)
    target_link_options(agc_descriptor_heap_message_free_tests PRIVATE
        LINKER:--wrap=_Znwy
        LINKER:--exclude-symbols=__wrap__Znwy)
    target_compile_definitions(agc_descriptor_heap_message_free_tests PRIVATE APS5_AGC_ALLOCATION_COUNT=1)
    configure_windows_unwind(agc_descriptor_heap_message_free_tests)
    add_test(NAME agc_descriptor_heap_message_free COMMAND agc_descriptor_heap_message_free_tests)
    set_tests_properties(agc_descriptor_heap_message_free PROPERTIES TIMEOUT 20)
    set_tests_properties(agc_descriptor_heap_message_free PROPERTIES ENVIRONMENT_MODIFICATION
        "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
endif()
