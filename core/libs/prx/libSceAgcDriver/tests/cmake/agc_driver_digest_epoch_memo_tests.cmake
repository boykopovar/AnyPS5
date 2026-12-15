if(BUILD_TESTING AND TARGET agc_driver_digest_epoch_memo_tests)
    set(agcDigestMemoEnvironment
        "APS5_DIGEST_EPOCH_MEMO=unset:"
        "APS5_VERIFY_DIGEST_EPOCH_MEMO=unset:"
        "APS5_VERIFY_DIGEST_ALIAS_MEMO=unset:"
        "APS5_NO_DIGEST_ALIAS_MEMO=unset:")
    if(WIN32)
        list(APPEND agcDigestMemoEnvironment "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    set_tests_properties(agc_driver_digest_epoch_memo PROPERTIES ENVIRONMENT_MODIFICATION "${agcDigestMemoEnvironment}")
    set(agcDigestMemoModes on verify)
    if(WIN32)
        list(APPEND agcDigestMemoModes alias_verify)
    endif()
    foreach(agcDigestMemoMode IN LISTS agcDigestMemoModes)
        set(agcDigestMemoArgument ${agcDigestMemoMode})
        if(agcDigestMemoMode STREQUAL "on")
            set(agcDigestMemoSwitch "APS5_DIGEST_EPOCH_MEMO=set:1")
        elseif(agcDigestMemoMode STREQUAL "alias_verify")
            set(agcDigestMemoArgument on)
            set(agcDigestMemoSwitch "APS5_DIGEST_EPOCH_MEMO=set:1;APS5_VERIFY_DIGEST_ALIAS_MEMO=set:1")
        else()
            set(agcDigestMemoSwitch "APS5_VERIFY_DIGEST_EPOCH_MEMO=set:1")
        endif()
        add_test(NAME agc_driver_digest_epoch_memo_${agcDigestMemoMode} COMMAND agc_driver_digest_epoch_memo_tests --mode ${agcDigestMemoArgument})
        set_tests_properties(agc_driver_digest_epoch_memo_${agcDigestMemoMode} PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1"
            ENVIRONMENT_MODIFICATION "${agcDigestMemoEnvironment};${agcDigestMemoSwitch}"
            SKIP_RETURN_CODE 77 TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    endforeach()
endif()
