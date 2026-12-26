if(BUILD_TESTING AND WIN32)
    add_test_executable(windows_clwb_emulation_tests ${LIBS_INCLUDE_DIR}/tests/WindowsClwbEmulation.cpp)
    add_dependencies(windows_clwb_emulation_tests libc)
    configure_host_test_executable(windows_clwb_emulation_tests)
    add_test(NAME windows_clwb_emulation COMMAND windows_clwb_emulation_tests $<TARGET_FILE:libc>)
    set_tests_properties(windows_clwb_emulation PROPERTIES TIMEOUT 20
        ENVIRONMENT "APS5_TRACE_CLWB=1"
        PASS_REGULAR_EXPRESSION "\\[clwb\\] #1 clwb \\(4 bytes\\)[^~]*\\[clwb\\] #2 clwb \\(10 bytes\\)[^~]*windows_clwb_emulation: ok"
        FAIL_REGULAR_EXPRESSION "FATAL|FAIL")
endif()
