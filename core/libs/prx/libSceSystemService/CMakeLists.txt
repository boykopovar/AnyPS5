add_library(system_service_host_locale INTERFACE)
if(APPLE)
    target_link_libraries(system_service_host_locale INTERFACE "-framework CoreFoundation")
endif()

add_library(libSceSystemService SHARED EXCLUDE_FROM_ALL Export.cpp PendingExports.cpp LoadExec.cpp HostUrlConfirmation.cpp)
if(WIN32)
    target_sources(libSceSystemService PRIVATE HostUrlLauncherWindows.cpp)
    target_link_libraries(libSceSystemService PRIVATE shell32)
else()
    target_sources(libSceSystemService PRIVATE HostUrlLauncherPosix.cpp)
endif()
target_include_directories(libSceSystemService PRIVATE ${LIBS_INCLUDE_DIR} ${ANYPS5_SDL2_INCLUDE_DIR})
target_link_libraries(libSceSystemService PRIVATE libSceAgcDriver libSceUsbStorage libkernel libkernel_sys libc system_service_host_locale SDL2-static)
configure_windows_unwind(libSceSystemService)
if(APPLE)
    target_link_libraries(libSceSystemService PRIVATE "-framework CoreFoundation")
endif()

if(BUILD_TESTING)
    if(WIN32)
        add_test_executable(guest_system_service_path_boundary_tests ${LIBS_INCLUDE_DIR}/tests/GuestSystemServicePathBoundary.cpp)
        target_include_directories(guest_system_service_path_boundary_tests PRIVATE ${LIBS_INCLUDE_DIR})
        target_link_libraries(guest_system_service_path_boundary_tests PRIVATE libSceSystemService libc)
        configure_windows_unwind(guest_system_service_path_boundary_tests)
        add_test(NAME guest_system_service_path_boundary COMMAND guest_system_service_path_boundary_tests)
        set_tests_properties(guest_system_service_path_boundary PROPERTIES TIMEOUT 20)
        set_tests_properties(guest_system_service_path_boundary PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()

    add_library(guest_loadexec_host SHARED ${LIBS_INCLUDE_DIR}/tests/GuestLoadExecHost.cpp)
    target_include_directories(guest_loadexec_host PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_loadexec_host PRIVATE libSceSystemService libc libkernel)
    set_target_properties(guest_loadexec_host PROPERTIES PREFIX "" SUFFIX ".prx" BUILD_RPATH "$ORIGIN")
    configure_windows_unwind(guest_loadexec_host)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_FOUND AND ANYPS5_RELINKER_CLI)
        set(loadexecLibraries $<TARGET_FILE:libSceSystemService> $<TARGET_FILE:libSceAgcDriver> $<TARGET_FILE:libSceUsbStorage> $<TARGET_FILE:libkernel_sys> $<TARGET_FILE:libc> $<TARGET_FILE:libkernel>)
        if(APS5_ENABLE_TRACY)
            list(APPEND loadexecLibraries $<TARGET_FILE:TracyClient>)
        endif()
        add_test(NAME loadexec_arguments COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/core/relinker/relinker/tests/test_loadexec_arguments.py
            $<TARGET_FILE:relinker> $<TARGET_FILE:guest_loadexec_host>
            ${loadexecLibraries} ${CMAKE_CXX_COMPILER})
        set_tests_properties(loadexec_arguments PROPERTIES TIMEOUT 30)
        add_asan_test_options(loadexec_arguments verify_asan_link_order=0)
        set(relinkerTestTemp ${CMAKE_BINARY_DIR}/core/relinker/test-temp)
        file(MAKE_DIRECTORY ${relinkerTestTemp})
        set_property(TEST loadexec_arguments APPEND PROPERTY ENVIRONMENT_MODIFICATION
            "TMPDIR=set:${relinkerTestTemp};TEMP=set:${relinkerTestTemp};TMP=set:${relinkerTestTemp};PYTHONUTF8=set:1")
    endif()
    add_test_executable(guest_system_service_load_exec_arguments_tests ${LIBS_INCLUDE_DIR}/tests/GuestSystemServiceLoadExecArguments.cpp)
    target_include_directories(guest_system_service_load_exec_arguments_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_system_service_load_exec_arguments_tests PRIVATE libSceSystemService libc)
    configure_windows_unwind(guest_system_service_load_exec_arguments_tests)
    add_test(NAME guest_system_service_load_exec_arguments COMMAND guest_system_service_load_exec_arguments_tests)
    set_tests_properties(guest_system_service_load_exec_arguments PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_system_service_load_exec_arguments PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test_executable(guest_system_exit_tests ${LIBS_INCLUDE_DIR}/tests/GuestSystemExit.cpp)
    target_include_directories(guest_system_exit_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_system_exit_tests PRIVATE libSceSystemService libc)
    configure_windows_unwind(guest_system_exit_tests)
    add_test(NAME guest_system_exit_parameters COMMAND guest_system_exit_tests)
    add_test(NAME guest_system_exit COMMAND guest_system_exit_tests --exit)
    add_test(NAME guest_lnc_util_load_exec_exit COMMAND guest_system_exit_tests --lnc-exit)
    add_test(NAME guest_requested_exit COMMAND guest_system_exit_tests --requested-exit-driver)
    add_test(NAME guest_quick_exit COMMAND guest_system_exit_tests --quick-exit)
    add_test(NAME guest_immediate_exit COMMAND guest_system_exit_tests --immediate)
    add_test(NAME guest_immediate_exit_drain COMMAND guest_system_exit_tests --exit-drain-driver)
    set_tests_properties(guest_immediate_exit_drain PROPERTIES TIMEOUT 20)
    add_test(NAME guest_return_from_main COMMAND guest_system_exit_tests --return-from-main)
    add_test(NAME guest_system_relaunch COMMAND guest_system_exit_tests --relaunch-driver)
    add_test(NAME guest_nested_exit COMMAND guest_system_exit_tests --nested-exit-driver)
    add_test(NAME guest_exit_finalizers_before_shutdown COMMAND guest_system_exit_tests --exit-order-driver)
    set_tests_properties(guest_system_exit guest_lnc_util_load_exec_exit guest_requested_exit PROPERTIES
        PASS_REGULAR_EXPRESSION "Guest shutdown completed"
        FAIL_REGULAR_EXPRESSION "Guest exit handler ran|Guest thread resumed during exit")
    set_tests_properties(guest_requested_exit PROPERTIES TIMEOUT 10)
    set_tests_properties(guest_quick_exit PROPERTIES
        PASS_REGULAR_EXPRESSION "Guest quick_exit handlers completed")
    set_tests_properties(guest_system_relaunch PROPERTIES
        PASS_REGULAR_EXPRESSION "Guest relaunch completed" TIMEOUT 30)
    set_tests_properties(guest_nested_exit PROPERTIES
        PASS_REGULAR_EXPRESSION "Guest nested exit completed" TIMEOUT 30)
    set_tests_properties(guest_exit_finalizers_before_shutdown PROPERTIES
        PASS_REGULAR_EXPRESSION "Guest finalizers ran before shutdown" TIMEOUT 30)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" OR APPLE)
        add_test_executable(guest_system_load_exec_standard_error_tests ${LIBS_INCLUDE_DIR}/tests/GuestSystemServiceLoadExecStandardError.cpp)
        target_include_directories(guest_system_load_exec_standard_error_tests PRIVATE ${LIBS_INCLUDE_DIR})
        target_link_libraries(guest_system_load_exec_standard_error_tests PRIVATE libSceSystemService libkernel libc)
        add_test(NAME guest_system_load_exec_standard_error COMMAND guest_system_load_exec_standard_error_tests)
        set_tests_properties(guest_system_load_exec_standard_error PROPERTIES TIMEOUT 20)
        add_test_executable(guest_system_load_exec_secondary_tests ${LIBS_INCLUDE_DIR}/tests/GuestSystemServiceLoadExecSecondary.cpp)
        target_include_directories(guest_system_load_exec_secondary_tests PRIVATE ${LIBS_INCLUDE_DIR})
        target_link_libraries(guest_system_load_exec_secondary_tests PRIVATE libSceSystemService libkernel libc)
        add_test(NAME guest_system_load_exec_secondary COMMAND guest_system_load_exec_secondary_tests)
        set_tests_properties(guest_system_load_exec_secondary PROPERTIES TIMEOUT 20)
    endif()
    if(WIN32)
        set_tests_properties(guest_system_exit guest_lnc_util_load_exec_exit guest_requested_exit guest_system_exit_parameters guest_immediate_exit guest_immediate_exit_drain guest_return_from_main guest_quick_exit guest_system_relaunch guest_nested_exit guest_exit_finalizers_before_shutdown PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test_executable(guest_system_service_tests ${LIBS_INCLUDE_DIR}/tests/GuestSystemService.cpp)
    target_include_directories(guest_system_service_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_system_service_tests PRIVATE libSceSystemService libc)
    configure_windows_unwind(guest_system_service_tests)
    add_test(NAME guest_system_service COMMAND guest_system_service_tests)
    set_tests_properties(guest_system_service PROPERTIES ENVIRONMENT_MODIFICATION "ANYPS5_NOTICE_SKIP_PERSIST=set:0")
    if(WIN32)
        set_property(TEST guest_system_service APPEND PROPERTY ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test_executable(guest_system_service_launch_app_tests ${LIBS_INCLUDE_DIR}/tests/GuestSystemServiceLaunchApp.cpp)
    target_include_directories(guest_system_service_launch_app_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_system_service_launch_app_tests PRIVATE libSceSystemService libkernel libc)
    configure_windows_unwind(guest_system_service_launch_app_tests)
    set(launchAppRun ${CMAKE_CURRENT_BINARY_DIR}/guest_system_service_launch_app)
    file(MAKE_DIRECTORY ${launchAppRun}/app0/sce_sys)
    file(WRITE ${launchAppRun}/app0/sce_sys/param.json
        "{\"titleId\":\"PPSA00000\",\"localizedParameters\":{\"en-US\":{\"titleName\":\"Example\"}}}")
    add_test(NAME guest_system_service_launch_app COMMAND guest_system_service_launch_app_tests WORKING_DIRECTORY ${launchAppRun})
    set_tests_properties(guest_system_service_launch_app PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_system_service_launch_app PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel>")
    endif()
    add_test(NAME guest_system_service_abnormal_termination_without_info COMMAND ${CMAKE_COMMAND}
        -DEXECUTABLE=$<TARGET_FILE:guest_system_service_tests> -P ${LIBS_INCLUDE_DIR}/tests/SystemServiceAbnormalTermination.cmake)
    set_tests_properties(guest_system_service_abnormal_termination_without_info PROPERTIES TIMEOUT 30)
    if(WIN32)
        set_property(TEST guest_system_service_abnormal_termination_without_info APPEND PROPERTY ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test_executable(guest_system_service_ps4_enter_button_tests ${LIBS_INCLUDE_DIR}/tests/GuestSystemServicePs4EnterButton.cpp)
    target_include_directories(guest_system_service_ps4_enter_button_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_system_service_ps4_enter_button_tests PRIVATE libSceSystemService libkernel_sys libkernel libc)
    configure_windows_unwind(guest_system_service_ps4_enter_button_tests)
    add_test(NAME guest_system_service_ps4_enter_button COMMAND guest_system_service_ps4_enter_button_tests)
    if(WIN32)
        set_tests_properties(guest_system_service_ps4_enter_button PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test_executable(guest_system_service_status_tests ${LIBS_INCLUDE_DIR}/tests/GuestSystemServiceStatus.cpp)
    target_include_directories(guest_system_service_status_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_system_service_status_tests PRIVATE libSceSystemService libc)
    configure_windows_unwind(guest_system_service_status_tests)
    foreach(statusMode IN ITEMS suspend sessions shell devices)
        add_test(NAME guest_system_service_status_${statusMode} COMMAND guest_system_service_status_tests ${statusMode})
        if(WIN32)
            set_tests_properties(guest_system_service_status_${statusMode} PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endforeach()
    add_test_executable(guest_system_service_open_url_tests ${LIBS_INCLUDE_DIR}/tests/GuestSystemServiceOpenUrl.cpp)
    target_include_directories(guest_system_service_open_url_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_system_service_open_url_tests PRIVATE libSceSystemService libc)
    configure_windows_unwind(guest_system_service_open_url_tests)
    add_test(NAME guest_system_service_open_url COMMAND guest_system_service_open_url_tests)
    if(WIN32)
        set_tests_properties(guest_system_service_open_url PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test_executable(guest_system_service_open_url_limits_tests ${LIBS_INCLUDE_DIR}/tests/GuestSystemServiceOpenUrlLimits.cpp)
    target_include_directories(guest_system_service_open_url_limits_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_system_service_open_url_limits_tests PRIVATE libSceSystemService libc)
    configure_windows_unwind(guest_system_service_open_url_limits_tests)
    add_test(NAME guest_system_service_open_url_limits COMMAND guest_system_service_open_url_limits_tests)
    if(WIN32)
        set_tests_properties(guest_system_service_open_url_limits PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test_executable(guest_system_service_language_tests ${LIBS_INCLUDE_DIR}/tests/GuestSystemServiceLanguage.cpp)
    target_include_directories(guest_system_service_language_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_system_service_language_tests PRIVATE libSceSystemService libc system_service_host_locale)
    configure_windows_unwind(guest_system_service_language_tests)
    add_test(NAME guest_system_service_language COMMAND guest_system_service_language_tests)
    if(WIN32)
        set_tests_properties(guest_system_service_language PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test_executable(system_service_language_locale_tests ${LIBS_INCLUDE_DIR}/tests/SystemServiceLanguageLocale.cpp)
    target_include_directories(system_service_language_locale_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(system_service_language_locale_tests PRIVATE system_service_host_locale)
    configure_host_test_executable(system_service_language_locale_tests)
    add_test(NAME system_service_language_locale COMMAND system_service_language_locale_tests)
    set_tests_properties(system_service_language_locale PROPERTIES TIMEOUT 20)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_test_executable(guest_system_service_language_auto_tests ${LIBS_INCLUDE_DIR}/tests/GuestSystemServiceLanguageAuto.cpp)
        target_include_directories(guest_system_service_language_auto_tests PRIVATE ${LIBS_INCLUDE_DIR})
        target_link_libraries(guest_system_service_language_auto_tests PRIVATE libSceSystemService libc system_service_host_locale)
        configure_windows_unwind(guest_system_service_language_auto_tests)
        set(languageAutoIndex 0)
        foreach(languageAutoCase IN ITEMS
                "4,-,-,de_DE.UTF-8,-,auto,0"
                "17,-,-,pt_BR.UTF-8,-,AUTO,0"
                "10,-,-,zh_TW.UTF-8,-,Auto,0"
                "11,-,-,zh_CN.UTF-8,-,auto,0"
                "10,-,-,zh_cmn_Hant_TW.UTF-8,-,auto,0"
                "10,-,-,zh_cmn_Hant_TW.UTF-8@latin,-,auto,0"
                "11,-,-,zh-cmn-Hans-TW,-,auto,0"
                "10,-,-,en_US.UTF-8,zh-yue:en,auto,0"
                "20,es_MX.UTF-8,fr_FR.UTF-8,de_DE.UTF-8,-,auto,0"
                "2,-,fr_FR.UTF-8,de_DE.UTF-8,-,auto,0"
                "3,-,-,en_US.UTF-8,es:fr,auto,0"
                "18,-,-,en_GB.UTF-8@euro,-,auto,0"
                "0,-,-,ja_JP.UTF-8,-,auto,0"
                "1,-,-,C,es,auto,1"
                "1,-,-,-,-,auto,1"
                "1,-,-,lt_LT.UTF-8,-,auto,1"
                "30,-,-,lt_LT.UTF-8,lt:uk:fr,auto,0"
                "1,-,-,de_DE.UTF-8,lt:C:fr,auto,1"
                "1,-,-,de_DE.UTF-8,lt:POSIX:fr,auto,1"
                "1,-,-,de_DE.UTF-8,lt:C.UTF-8:fr,auto,1"
                "2,-,-,de_DE.UTF-8,fr:C:de,auto,0"
                "2,-,-,fr_FR.UTF-8,-,-,0"
                "4,-,-,en_US.UTF-8,de,-,0"
                "1,-,-,C,-,-,1")
            string(REPLACE "," ";" languageAutoArguments "${languageAutoCase}")
            add_test(NAME guest_system_service_language_auto_${languageAutoIndex} COMMAND guest_system_service_language_auto_tests ${languageAutoArguments})
            set_tests_properties(guest_system_service_language_auto_${languageAutoIndex} PROPERTIES TIMEOUT 20)
            math(EXPR languageAutoIndex "${languageAutoIndex} + 1")
        endforeach()
    endif()
    add_test_executable(guest_system_service_time_zone_tests ${LIBS_INCLUDE_DIR}/tests/GuestSystemServiceTimeZone.cpp)
    target_include_directories(guest_system_service_time_zone_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_system_service_time_zone_tests PRIVATE libSceSystemService libc)
    configure_windows_unwind(guest_system_service_time_zone_tests)
    add_test(NAME guest_system_service_time_zone COMMAND guest_system_service_time_zone_tests)
    if(WIN32)
        set_tests_properties(guest_system_service_time_zone PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test_executable(system_service_date_time_locale_tests ${LIBS_INCLUDE_DIR}/tests/SystemServiceDateTimeLocale.cpp)
    target_include_directories(system_service_date_time_locale_tests PRIVATE ${LIBS_INCLUDE_DIR})
    configure_host_test_executable(system_service_date_time_locale_tests)
    if(APPLE)
        target_link_libraries(system_service_date_time_locale_tests PRIVATE "-framework CoreFoundation")
    endif()
    add_test(NAME system_service_date_time_locale COMMAND system_service_date_time_locale_tests)
    set_tests_properties(system_service_date_time_locale PROPERTIES TIMEOUT 20)
    add_test_executable(guest_system_service_date_time_format_tests ${LIBS_INCLUDE_DIR}/tests/GuestSystemServiceDateTimeFormat.cpp)
    target_include_directories(guest_system_service_date_time_format_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_system_service_date_time_format_tests PRIVATE libSceSystemService libc)
    configure_windows_unwind(guest_system_service_date_time_format_tests)
    add_test(NAME guest_system_service_date_time_format COMMAND guest_system_service_date_time_format_tests)
    set_tests_properties(guest_system_service_date_time_format PROPERTIES TIMEOUT 20)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        set(dateTimeFormatIndex 0)
        foreach(dateTimeFormatCase IN ITEMS
                "auto,auto,-,-,-,1,1,2"
                "AUTO,Auto,C,-,-,1,1,2"
                "auto,-,-,-,C.UTF-8,1,1,1"
                "-,auto,-,POSIX,de_DE.UTF-8,1,1,1"
                "auto,auto,-,-,no_SUCH_locale.nothing,1,1,2"
                "auto,0,-,-,-,1,0,1"
                "2,auto,-,-,-,2,1,1"
                "1,1,-,-,-,1,1,0"
                "0,0,C,-,-,0,0,0"
                "-,-,-,-,-,1,1,0"
                "auto,x,-,-,-,1,throws,1"
                "x,auto,-,-,-,throws,1,1")
            string(REPLACE "," ";" dateTimeFormatArguments "${dateTimeFormatCase}")
            add_test(NAME guest_system_service_date_time_format_host_${dateTimeFormatIndex} COMMAND guest_system_service_date_time_format_tests ${dateTimeFormatArguments})
            set_tests_properties(guest_system_service_date_time_format_host_${dateTimeFormatIndex} PROPERTIES TIMEOUT 20)
            math(EXPR dateTimeFormatIndex "${dateTimeFormatIndex} + 1")
        endforeach()
    endif()
    if(WIN32)
        set_tests_properties(guest_system_service_date_time_format PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test_executable(guest_system_service_usb_storage_tests ${LIBS_INCLUDE_DIR}/tests/GuestSystemServiceUsbStorage.cpp)
    target_include_directories(guest_system_service_usb_storage_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_system_service_usb_storage_tests PRIVATE libSceSystemService libSceUsbStorage libc)
    configure_windows_unwind(guest_system_service_usb_storage_tests)
    add_test(NAME guest_system_service_usb_storage COMMAND guest_system_service_usb_storage_tests)
    if(WIN32)
        set_tests_properties(guest_system_service_usb_storage PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test_executable(guest_system_service_app_title_id_tests ${LIBS_INCLUDE_DIR}/tests/GuestSystemServiceAppTitleId.cpp)
    target_include_directories(guest_system_service_app_title_id_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_system_service_app_title_id_tests PRIVATE libSceSystemService libkernel libc)
    configure_windows_unwind(guest_system_service_app_title_id_tests)
    foreach(appTitleIdCase IN ITEMS known:PPSA00000 long:PPSA000000 missing:none)
        string(REPLACE ":" ";" appTitleIdCase ${appTitleIdCase})
        list(GET appTitleIdCase 0 appTitleIdName)
        list(GET appTitleIdCase 1 appTitleIdValue)
        set(appTitleIdRun ${CMAKE_CURRENT_BINARY_DIR}/guest_system_service_app_title_id_${appTitleIdName})
        if(appTitleIdName STREQUAL "missing")
            file(MAKE_DIRECTORY ${appTitleIdRun})
        else()
            file(WRITE ${appTitleIdRun}/app0/sce_sys/param.json
                "{\"titleId\":\"${appTitleIdValue}\",\"localizedParameters\":{\"en-US\":{\"titleName\":\"Example\"}}}")
        endif()
        add_test(NAME guest_system_service_app_title_id_${appTitleIdName} COMMAND guest_system_service_app_title_id_tests ${appTitleIdName}
            WORKING_DIRECTORY ${appTitleIdRun})
        set_tests_properties(guest_system_service_app_title_id_${appTitleIdName} PROPERTIES TIMEOUT 20)
        if(WIN32)
            set_tests_properties(guest_system_service_app_title_id_${appTitleIdName} PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel>")
        endif()
    endforeach()
    add_test_executable(guest_system_service_app_category_type_tests ${LIBS_INCLUDE_DIR}/tests/GuestSystemServiceAppCategoryType.cpp)
    target_include_directories(guest_system_service_app_category_type_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_system_service_app_category_type_tests PRIVATE libSceSystemService libkernel libc)
    configure_windows_unwind(guest_system_service_app_category_type_tests)
    foreach(appCategoryTypeCase IN ITEMS known:7 absent:none missing:none)
        string(REPLACE ":" ";" appCategoryTypeCase ${appCategoryTypeCase})
        list(GET appCategoryTypeCase 0 appCategoryTypeName)
        list(GET appCategoryTypeCase 1 appCategoryTypeValue)
        set(appCategoryTypeRun ${CMAKE_CURRENT_BINARY_DIR}/guest_system_service_app_category_type_${appCategoryTypeName})
        if(appCategoryTypeName STREQUAL "missing")
            file(MAKE_DIRECTORY ${appCategoryTypeRun})
        elseif(appCategoryTypeName STREQUAL "absent")
            file(WRITE ${appCategoryTypeRun}/app0/sce_sys/param.json
                "{\"titleId\":\"PPSA00000\",\"localizedParameters\":{\"en-US\":{\"titleName\":\"Example\"}}}")
        else()
            file(WRITE ${appCategoryTypeRun}/app0/sce_sys/param.json
                "{\"titleId\":\"PPSA00000\",\"applicationCategoryType\":${appCategoryTypeValue},\"localizedParameters\":{\"en-US\":{\"titleName\":\"Example\"}}}")
        endif()
        add_test(NAME guest_system_service_app_category_type_${appCategoryTypeName} COMMAND guest_system_service_app_category_type_tests ${appCategoryTypeName}
            WORKING_DIRECTORY ${appCategoryTypeRun})
        set_tests_properties(guest_system_service_app_category_type_${appCategoryTypeName} PROPERTIES TIMEOUT 20)
        if(WIN32)
            set_tests_properties(guest_system_service_app_category_type_${appCategoryTypeName} PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel>")
        endif()
    endforeach()
    add_test_executable(guest_system_service_activation_tests ${LIBS_INCLUDE_DIR}/tests/GuestSystemServiceActivation.cpp)
    target_include_directories(guest_system_service_activation_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_system_service_activation_tests PRIVATE libSceSystemService libc)
    configure_windows_unwind(guest_system_service_activation_tests)
    add_test(NAME guest_system_service_activation COMMAND guest_system_service_activation_tests)
    if(WIN32)
        set_tests_properties(guest_system_service_activation PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test_executable(guest_system_service_accessibility_zoom_lock_tests ${LIBS_INCLUDE_DIR}/tests/GuestSystemServiceAccessibilityZoomLock.cpp)
    target_include_directories(guest_system_service_accessibility_zoom_lock_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_system_service_accessibility_zoom_lock_tests PRIVATE libSceSystemService libc)
    configure_windows_unwind(guest_system_service_accessibility_zoom_lock_tests)
    add_test(NAME guest_system_service_accessibility_zoom_lock COMMAND guest_system_service_accessibility_zoom_lock_tests)
    set_tests_properties(guest_system_service_accessibility_zoom_lock PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_system_service_accessibility_zoom_lock PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test_executable(guest_system_service_game_process_answers_tests ${LIBS_INCLUDE_DIR}/tests/GuestSystemServiceGameProcessAnswers.cpp)
    target_include_directories(guest_system_service_game_process_answers_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_system_service_game_process_answers_tests PRIVATE libSceSystemService libc)
    configure_windows_unwind(guest_system_service_game_process_answers_tests)
    add_test(NAME guest_system_service_game_process_answers COMMAND guest_system_service_game_process_answers_tests)
    set_tests_properties(guest_system_service_game_process_answers PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_system_service_game_process_answers PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test_executable(guest_system_service_ps4_privacy_tests ${LIBS_INCLUDE_DIR}/tests/GuestSystemServicePs4Privacy.cpp)
    target_include_directories(guest_system_service_ps4_privacy_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_system_service_ps4_privacy_tests PRIVATE libSceSystemService libkernel_sys libkernel libc)
    configure_windows_unwind(guest_system_service_ps4_privacy_tests)
    add_test(NAME guest_system_service_ps4_privacy COMMAND guest_system_service_ps4_privacy_tests)
    set_tests_properties(guest_system_service_ps4_privacy PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_system_service_ps4_privacy PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test_executable(guest_system_service_notice_screen_skip_flag_tests ${LIBS_INCLUDE_DIR}/tests/GuestSystemServiceNoticeScreenSkipFlag.cpp)
    target_include_directories(guest_system_service_notice_screen_skip_flag_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_system_service_notice_screen_skip_flag_tests PRIVATE libSceSystemService libkernel libc)
    configure_windows_unwind(guest_system_service_notice_screen_skip_flag_tests)
    add_test(NAME guest_system_service_notice_screen_skip_flag COMMAND guest_system_service_notice_screen_skip_flag_tests process)
    set_tests_properties(guest_system_service_notice_screen_skip_flag PROPERTIES TIMEOUT 20
        ENVIRONMENT_MODIFICATION "ANYPS5_NOTICE_SKIP_PERSIST=set:0")
    set(noticeSkipRun ${CMAKE_CURRENT_BINARY_DIR}/guest_system_service_notice_screen_skip_persist)
    foreach(noticeSkipDirectory IN ITEMS launch empty disabled invalid unwritable)
        file(REMOVE_RECURSE ${noticeSkipRun}_${noticeSkipDirectory})
        file(WRITE ${noticeSkipRun}_${noticeSkipDirectory}/app0/sce_sys/param.json
            "{\"titleId\":\"PPSA00000\",\"localizedParameters\":{\"en-US\":{\"titleName\":\"Example\"}}}")
    endforeach()
    file(WRITE ${noticeSkipRun}_unwritable/anyps5-notice-skip "not a directory")
    add_test(NAME guest_system_service_notice_screen_skip_persist_clean COMMAND ${CMAKE_COMMAND} -E remove_directory ${noticeSkipRun}_launch/anyps5-notice-skip)
    add_test(NAME guest_system_service_notice_screen_skip_persist_clean_empty COMMAND ${CMAKE_COMMAND} -E remove_directory ${noticeSkipRun}_empty/anyps5-notice-skip)
    add_test(NAME guest_system_service_notice_screen_skip_persist_first COMMAND guest_system_service_notice_screen_skip_flag_tests first
        WORKING_DIRECTORY ${noticeSkipRun}_launch)
    add_test(NAME guest_system_service_notice_screen_skip_persist_relaunch COMMAND guest_system_service_notice_screen_skip_flag_tests relaunch
        WORKING_DIRECTORY ${noticeSkipRun}_launch)
    add_test(NAME guest_system_service_notice_screen_skip_persist_disabled_kept COMMAND guest_system_service_notice_screen_skip_flag_tests disabled-kept
        WORKING_DIRECTORY ${noticeSkipRun}_launch)
    add_test(NAME guest_system_service_notice_screen_skip_persist_disabled_fresh COMMAND guest_system_service_notice_screen_skip_flag_tests disabled-fresh
        WORKING_DIRECTORY ${noticeSkipRun}_disabled)
    add_test(NAME guest_system_service_notice_screen_skip_persist_empty COMMAND guest_system_service_notice_screen_skip_flag_tests first
        WORKING_DIRECTORY ${noticeSkipRun}_empty)
    add_test(NAME guest_system_service_notice_screen_skip_persist_invalid COMMAND guest_system_service_notice_screen_skip_flag_tests invalid
        WORKING_DIRECTORY ${noticeSkipRun}_invalid)
    add_test(NAME guest_system_service_notice_screen_skip_persist_unwritable COMMAND guest_system_service_notice_screen_skip_flag_tests unwritable
        WORKING_DIRECTORY ${noticeSkipRun}_unwritable)
    set_tests_properties(guest_system_service_notice_screen_skip_persist_clean PROPERTIES FIXTURES_SETUP noticeSkipClean)
    set_tests_properties(guest_system_service_notice_screen_skip_persist_clean_empty PROPERTIES FIXTURES_SETUP noticeSkipCleanEmpty)
    set_tests_properties(guest_system_service_notice_screen_skip_persist_first PROPERTIES FIXTURES_REQUIRED noticeSkipClean FIXTURES_SETUP noticeSkipFirst)
    set_tests_properties(guest_system_service_notice_screen_skip_persist_relaunch PROPERTIES FIXTURES_REQUIRED noticeSkipFirst FIXTURES_SETUP noticeSkipRelaunch)
    set_tests_properties(guest_system_service_notice_screen_skip_persist_disabled_kept PROPERTIES FIXTURES_REQUIRED noticeSkipRelaunch
        ENVIRONMENT_MODIFICATION "ANYPS5_NOTICE_SKIP_PERSIST=set:0")
    set_tests_properties(guest_system_service_notice_screen_skip_persist_disabled_fresh PROPERTIES
        ENVIRONMENT_MODIFICATION "ANYPS5_NOTICE_SKIP_PERSIST=set:0")
    set_tests_properties(guest_system_service_notice_screen_skip_persist_empty PROPERTIES FIXTURES_REQUIRED noticeSkipCleanEmpty
        ENVIRONMENT_MODIFICATION "ANYPS5_NOTICE_SKIP_PERSIST=set:")
    set_tests_properties(guest_system_service_notice_screen_skip_persist_invalid PROPERTIES
        ENVIRONMENT_MODIFICATION "ANYPS5_NOTICE_SKIP_PERSIST=set:2")
    foreach(noticeSkipTest IN ITEMS persist_first persist_relaunch persist_unwritable)
        set_property(TEST guest_system_service_notice_screen_skip_${noticeSkipTest} APPEND PROPERTY ENVIRONMENT_MODIFICATION "ANYPS5_NOTICE_SKIP_PERSIST=unset:")
    endforeach()
    set_tests_properties(guest_system_service_notice_screen_skip_persist_clean guest_system_service_notice_screen_skip_persist_clean_empty guest_system_service_notice_screen_skip_persist_first
        guest_system_service_notice_screen_skip_persist_relaunch guest_system_service_notice_screen_skip_persist_disabled_kept
        guest_system_service_notice_screen_skip_persist_disabled_fresh guest_system_service_notice_screen_skip_persist_empty
        guest_system_service_notice_screen_skip_persist_invalid guest_system_service_notice_screen_skip_persist_unwritable PROPERTIES TIMEOUT 20)
    if(WIN32)
        foreach(noticeSkipTest IN ITEMS flag persist_first persist_relaunch persist_disabled_kept persist_disabled_fresh persist_empty persist_invalid persist_unwritable)
            set_property(TEST guest_system_service_notice_screen_skip_${noticeSkipTest} APPEND PROPERTY ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel>")
        endforeach()
    endif()
    add_test_executable(guest_system_service_free_size_tests ${LIBS_INCLUDE_DIR}/tests/GuestSystemServiceFreeSize.cpp)
    target_include_directories(guest_system_service_free_size_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_system_service_free_size_tests PRIVATE libSceSystemService libc)
    configure_windows_unwind(guest_system_service_free_size_tests)
    add_test(NAME guest_system_service_free_size COMMAND guest_system_service_free_size_tests)
    set_tests_properties(guest_system_service_free_size PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_system_service_free_size PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test_executable(guest_system_service_ps_button_event_tests ${LIBS_INCLUDE_DIR}/tests/GuestSystemServicePSButtonEvent.cpp)
    target_include_directories(guest_system_service_ps_button_event_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_system_service_ps_button_event_tests PRIVATE libSceSystemService libc)
    configure_windows_unwind(guest_system_service_ps_button_event_tests)
    add_test(NAME guest_system_service_ps_button_event COMMAND guest_system_service_ps_button_event_tests)
    if(WIN32)
        set_tests_properties(guest_system_service_ps_button_event PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test_executable(guest_system_kill_app_tests ${LIBS_INCLUDE_DIR}/tests/GuestSystemKillApp.cpp)
    target_include_directories(guest_system_kill_app_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_system_kill_app_tests PRIVATE libSceSystemService libc)
    configure_windows_unwind(guest_system_kill_app_tests)
    add_test(NAME guest_system_kill_app_parameters COMMAND guest_system_kill_app_tests)
    add_test(NAME guest_system_kill_app COMMAND guest_system_kill_app_tests --kill)
    add_test(NAME guest_system_kill_app_status COMMAND guest_system_kill_app_tests --kill)
    add_test(NAME guest_lnc_util_kill_app COMMAND guest_system_kill_app_tests --lnc-kill)
    add_test(NAME guest_lnc_util_kill_app_with_reason COMMAND guest_system_kill_app_tests --lnc-kill-reason)
    add_test(NAME guest_lnc_util_kill_app_status COMMAND guest_system_kill_app_tests --lnc-kill)
    add_test(NAME guest_lnc_util_kill_app_with_reason_status COMMAND guest_system_kill_app_tests --lnc-kill-reason)
    set_tests_properties(guest_system_kill_app guest_lnc_util_kill_app guest_lnc_util_kill_app_with_reason PROPERTIES
        PASS_REGULAR_EXPRESSION "Guest shutdown and atexit completed")
    if(WIN32)
        set_tests_properties(guest_system_kill_app guest_system_kill_app_status guest_system_kill_app_parameters guest_lnc_util_kill_app guest_lnc_util_kill_app_with_reason guest_lnc_util_kill_app_status guest_lnc_util_kill_app_with_reason_status PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test_executable(guest_system_service_bounds_tests ${LIBS_INCLUDE_DIR}/tests/GuestSystemServiceBounds.cpp)
    target_include_directories(guest_system_service_bounds_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_system_service_bounds_tests PRIVATE libSceSystemService libc)
    configure_windows_unwind(guest_system_service_bounds_tests)
    add_test(NAME guest_system_service_bounds COMMAND guest_system_service_bounds_tests)
    set_tests_properties(guest_system_service_bounds PROPERTIES TIMEOUT 30)
    if(WIN32)
        set_tests_properties(guest_system_service_bounds PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceSystemService>")
    endif()
endif()

target_sources(libSceSystemService PRIVATE InventoryExports.cpp)
target_sources(libSceSystemService PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/AppMessaging.cpp)

if(BUILD_TESTING)
    add_test_executable(guest_system_service_app_messaging_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/GuestSystemServiceAppMessaging.cpp)
    target_include_directories(guest_system_service_app_messaging_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_system_service_app_messaging_tests PRIVATE libSceSystemService libc)
    configure_windows_unwind(guest_system_service_app_messaging_tests)
    add_test(NAME guest_system_service_app_messaging COMMAND guest_system_service_app_messaging_tests)
    set_tests_properties(guest_system_service_app_messaging PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_system_service_app_messaging PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
