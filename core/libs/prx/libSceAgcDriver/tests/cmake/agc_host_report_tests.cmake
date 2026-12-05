add_test_executable(agc_host_report_tests EXCLUDE_FROM_ALL
        tests/HostReport.cpp
        Execution/src/HostReport.cpp
)
target_include_directories(agc_host_report_tests PRIVATE ${LIBS_INCLUDE_DIR} ${agcTextureDetileGeneratedRoot})
set_target_properties(agc_host_report_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(agc_host_report_tests)

if(BUILD_TESTING)
    set_target_properties(agc_host_report_tests PROPERTIES EXCLUDE_FROM_ALL OFF)
    add_test(NAME agc_host_report COMMAND agc_host_report_tests)
    set_tests_properties(agc_host_report PROPERTIES TIMEOUT 20)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        set_tests_properties(agc_host_report PROPERTIES ENVIRONMENT "APS5_BOOT_MANIFEST_SCAN=scan=value")
    endif()
    if(Python3_Interpreter_FOUND)
        add_test(NAME agc_boot_feature_switches_complete COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/env_reference.py
                --header ${agcTextureDetileGeneratedRoot}/prx/libSceAgcDriver/BootFeatureSwitches.hpp
                WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
        set_tests_properties(agc_boot_feature_switches_complete PROPERTIES TIMEOUT 60)
    endif()
    if(MINGW)
        target_link_libraries(agc_host_report_tests PRIVATE libc)
        set_tests_properties(agc_host_report PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
