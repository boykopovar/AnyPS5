add_test_executable(agc_buffer_pool_tests EXCLUDE_FROM_ALL tests/BufferPool.cpp)
target_sources(agc_buffer_pool_tests PRIVATE Graphics/src/BufferPool.cpp Graphics/src/Resources.cpp tests/AllocationFailure.cpp)
target_include_directories(agc_buffer_pool_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/core/shader/recompiler ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR})
target_link_libraries(agc_buffer_pool_tests PRIVATE libSceAgcDriver libc)
set_target_properties(agc_buffer_pool_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(agc_buffer_pool_tests)

if(BUILD_TESTING)
    set_target_properties(agc_buffer_pool_tests PROPERTIES EXCLUDE_FROM_ALL OFF)
    add_test(NAME agc_buffer_pool COMMAND agc_buffer_pool_tests)
    set_tests_properties(agc_buffer_pool PROPERTIES ENVIRONMENT "APS5_DEVICE_RECOVERY_PAUSE_MS=500;APS5_POOL_RETAINED_FLOOR_MIB=0;APS5_POOL_RELEASE_HYSTERESIS_MS=0")
    add_test(NAME agc_memory_accounting COMMAND agc_buffer_pool_tests --memory-accounting)
    set_tests_properties(agc_memory_accounting PROPERTIES ENVIRONMENT "APS5_TRACE_MEMORY_BUDGET=1;APS5_POOL_RETAINED_FLOOR_MIB=0;APS5_POOL_RELEASE_HYSTERESIS_MS=0" TIMEOUT 30)
    add_test(NAME agc_memory_accounting_budget_cap COMMAND agc_buffer_pool_tests --memory-accounting-budget-cap)
    set_tests_properties(agc_memory_accounting_budget_cap PROPERTIES ENVIRONMENT "APS5_TRACE_MEMORY_BUDGET=1"
        PASS_REGULAR_EXPRESSION "cap=1073741824 selected=1073741824" TIMEOUT 30)
    add_test(NAME agc_memory_accounting_budget_floor COMMAND agc_buffer_pool_tests --memory-accounting-budget-floor)
    set_tests_properties(agc_memory_accounting_budget_floor PROPERTIES ENVIRONMENT "APS5_TRACE_MEMORY_BUDGET=1"
        PASS_REGULAR_EXPRESSION "cap=536870912 selected=536870912" TIMEOUT 30)
    set_tests_properties(agc_memory_accounting_budget_cap agc_memory_accounting_budget_floor PROPERTIES
        FAIL_REGULAR_EXPRESSION "FAIL:")
    add_test(NAME agc_buffer_pool_small_device_shared COMMAND agc_buffer_pool_tests --small-device-retention)
    set_tests_properties(agc_buffer_pool_small_device_shared PROPERTIES ENVIRONMENT
        "APS5_STAGING_POOL_MIB=256;APS5_BUFFER_POOL_SHARED=1;APS5_POOL_RETAINED_FLOOR_MIB=0;APS5_POOL_RELEASE_HYSTERESIS_MS=0")
    add_test(NAME agc_buffer_pool_small_device_no_staging COMMAND agc_buffer_pool_tests --small-device-retention)
    set_tests_properties(agc_buffer_pool_small_device_no_staging PROPERTIES ENVIRONMENT
        "APS5_STAGING_POOL_MIB=0")
    add_test(NAME agc_buffer_pool_host_image_budget COMMAND agc_buffer_pool_tests --host-image-budget)
    set_tests_properties(agc_buffer_pool_host_image_budget PROPERTIES ENVIRONMENT "APS5_HOST_IMAGE_POOL_MIB=16")
    add_test(NAME agc_buffer_pool_host_image_no_staging COMMAND agc_buffer_pool_tests --host-image-no-staging)
    set_tests_properties(agc_buffer_pool_host_image_no_staging PROPERTIES ENVIRONMENT "APS5_STAGING_POOL_MIB=0")
    add_test(NAME agc_memory_accounting_budget_snapshot COMMAND agc_buffer_pool_tests --memory-accounting-budget-snapshot)
    set_tests_properties(agc_memory_accounting_budget_snapshot PROPERTIES ENVIRONMENT "APS5_TRACE_MEMORY_BUDGET=1"
        PASS_REGULAR_EXPRESSION "storage heap=2 sampled_live=1073741824 storage_cached=2147483648 reserved=8321499136 available=2415919104 cap=5368709120 selected=2415919104"
        FAIL_REGULAR_EXPRESSION "FAIL:" TIMEOUT 30)
    if(WIN32)
        add_test(NAME agc_buffer_pool_retained_floor COMMAND agc_buffer_pool_tests --retained-floor)
        set_tests_properties(agc_buffer_pool_retained_floor PROPERTIES ENVIRONMENT "APS5_POOL_RETAINED_FLOOR_MIB=4;APS5_POOL_RELEASE_HYSTERESIS_MS=0")
        add_test(NAME agc_buffer_pool_retained_floor_override COMMAND agc_buffer_pool_tests --retained-floor)
        set_tests_properties(agc_buffer_pool_retained_floor_override PROPERTIES ENVIRONMENT "APS5_POOL_RETAINED_FLOOR_MIB=10;APS5_POOL_RELEASE_HYSTERESIS_MS=0")
        add_test(NAME agc_buffer_pool_retained_floor_default COMMAND agc_buffer_pool_tests --retained-floor)
        set_tests_properties(agc_buffer_pool_retained_floor_default PROPERTIES ENVIRONMENT "APS5_POOL_RELEASE_HYSTERESIS_MS=0")
        add_test(NAME agc_buffer_pool_retained_floor_clamp COMMAND agc_buffer_pool_tests --retained-floor)
        set_tests_properties(agc_buffer_pool_retained_floor_clamp PROPERTIES ENVIRONMENT "APS5_POOL_RETAINED_FLOOR_MIB=17592186044416;APS5_POOL_RELEASE_HYSTERESIS_MS=0")
        add_test(NAME agc_buffer_pool_release_hysteresis COMMAND agc_buffer_pool_tests --release-hysteresis)
        set_tests_properties(agc_buffer_pool_release_hysteresis PROPERTIES ENVIRONMENT "APS5_STAGING_POOL_MIB=64;APS5_POOL_RETAINED_FLOOR_MIB=0;APS5_POOL_RELEASE_HYSTERESIS_MS=60000")
        add_test(NAME agc_buffer_pool_release_hysteresis_expiry COMMAND agc_buffer_pool_tests --release-hysteresis-expiry)
        set_tests_properties(agc_buffer_pool_release_hysteresis_expiry PROPERTIES ENVIRONMENT "APS5_STAGING_POOL_MIB=64;APS5_POOL_RETAINED_FLOOR_MIB=0;APS5_POOL_RELEASE_HYSTERESIS_MS=100")
        set_tests_properties(agc_buffer_pool_retained_floor agc_buffer_pool_retained_floor_override agc_buffer_pool_retained_floor_default agc_buffer_pool_retained_floor_clamp agc_buffer_pool_release_hysteresis agc_buffer_pool_release_hysteresis_expiry PROPERTIES TIMEOUT 30 ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        set_tests_properties(agc_memory_accounting agc_memory_accounting_budget_cap agc_memory_accounting_budget_floor agc_memory_accounting_budget_snapshot agc_buffer_pool agc_buffer_pool_small_device_shared agc_buffer_pool_small_device_no_staging PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
