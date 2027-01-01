if(TARGET guest_strftime_tests AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_test(NAME guest_strftime_host COMMAND sh -c [=[
        dir=$(mktemp -d) || exit 1
        trap 'rm -rf "$dir"' EXIT
        I18NPATH="$dir" localedef -c -f "$2/numeric-locale/comma.charmap" -i "$2/time-fields.locale" "$dir/xx_TIME"
        test -f "$dir/xx_TIME/LC_TIME" || exit 1
        unset LC_ALL
        LOCPATH="$dir" LC_TIME=xx_TIME "$1" --host-fields
    ]=] guest_strftime_host "$<TARGET_FILE:guest_strftime_tests>" "${LIBS_INCLUDE_DIR}/tests")
    set_tests_properties(guest_strftime_host PROPERTIES TIMEOUT 20)
endif()
