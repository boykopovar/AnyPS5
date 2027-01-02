add_test_executable(agc_host_report_tests EXCLUDE_FROM_ALL
        tests/HostReport.cpp
        ${agcBootFeatureSwitchesHeader}
)
target_include_directories(agc_host_report_tests PRIVATE ${LIBS_INCLUDE_DIR} ${agcTextureDetileGeneratedRoot})
set_target_properties(agc_host_report_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(agc_host_report_tests)

if(APPLE)
    add_library(agc_host_report_test_support SHARED EXCLUDE_FROM_ALL Execution/src/HostReport.cpp)
    target_include_directories(agc_host_report_test_support PRIVATE ${LIBS_INCLUDE_DIR})
    set_target_properties(agc_host_report_test_support PROPERTIES CXX_EXTENSIONS OFF)
    target_link_libraries(agc_host_report_tests PRIVATE agc_host_report_test_support)
else()
    target_sources(agc_host_report_tests PRIVATE Execution/src/HostReport.cpp)
endif()

if(BUILD_TESTING)
    set_target_properties(agc_host_report_tests PROPERTIES EXCLUDE_FROM_ALL OFF)
    add_test(NAME agc_host_report COMMAND agc_host_report_tests)
    set_tests_properties(agc_host_report PROPERTIES TIMEOUT 20)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        set_tests_properties(agc_host_report PROPERTIES ENVIRONMENT "APS5_BOOT_MANIFEST_SCAN=scan=value")
    elseif(APPLE)
        set_tests_properties(agc_host_report PROPERTIES ENVIRONMENT "ANYPS5_SHADER_CACHE_DIR=/host-report-test/private-cache")
    endif()
    if(Python3_Interpreter_FOUND)
        add_test(NAME agc_boot_feature_switches_complete COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/env_reference.py
                --header ${agcTextureDetileGeneratedRoot}/prx/libSceAgcDriver/BootFeatureSwitches.hpp
                WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
        set_tests_properties(agc_boot_feature_switches_complete PROPERTIES TIMEOUT 60)
    endif()
    add_test(NAME agc_boot_manifest_shader_cache COMMAND ${CMAKE_COMMAND}
            -DFIXTURE=$<TARGET_FILE:agc_driver_branch_past_endpgm_tests>
            -DOUTPUT_ROOT=${CMAKE_CURRENT_BINARY_DIR}/boot-manifest-tests
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/BootManifestShaderCache.cmake)
    set_tests_properties(agc_boot_manifest_shader_cache PROPERTIES TIMEOUT 200 SKIP_REGULAR_EXPRESSION "boot manifest shader cache: skipped")
    if(WIN32)
        set_tests_properties(agc_boot_manifest_shader_cache PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    if(MINGW)
        target_link_libraries(agc_host_report_tests PRIVATE libc)
        set_tests_properties(agc_host_report PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
