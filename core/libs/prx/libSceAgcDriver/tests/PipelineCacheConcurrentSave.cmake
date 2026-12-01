file(REAL_PATH "${TEST_ROOT}" testRoot)
string(RANDOM LENGTH 16 ALPHABET 0123456789abcdef suffix)
set(directory "${testRoot}/pipeline-cache-concurrent-${suffix}")
file(MAKE_DIRECTORY "${directory}")
execute_process(
    COMMAND "${TEST_EXE}" save-first
    COMMAND "${TEST_EXE}" save-second
    WORKING_DIRECTORY "${directory}"
    RESULTS_VARIABLE results OUTPUT_VARIABLE output ERROR_VARIABLE errors TIMEOUT 20
)
file(REAL_PATH "${directory}" resolved)
cmake_path(IS_PREFIX testRoot "${resolved}" NORMALIZE owned)
if(NOT owned OR resolved STREQUAL testRoot)
    message(FATAL_ERROR "Unexpected test cache path ${resolved}")
endif()
file(REMOVE_RECURSE "${resolved}")
if(NOT results STREQUAL "0;0")
    message(FATAL_ERROR "Concurrent pipeline cache test failed (${results})
${output}
${errors}")
endif()
message(STATUS "${output}")
