include(ExternalProject)
if(NOT Python3_EXECUTABLE)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
endif()
set(ANYPS5_ICU_HOST_C_COMPILER "" CACHE FILEPATH "Native C compiler for ICU data tools when cross compiling")
set(ANYPS5_ICU_HOST_CXX_COMPILER "" CACHE FILEPATH "Native C++ compiler for ICU data tools when cross compiling")
set(icu_host_compilers)
if(CMAKE_CROSSCOMPILING)
    if(NOT ANYPS5_ICU_HOST_C_COMPILER OR NOT ANYPS5_ICU_HOST_CXX_COMPILER)
        message(FATAL_ERROR "Set ANYPS5_ICU_HOST_C_COMPILER and ANYPS5_ICU_HOST_CXX_COMPILER to native compilers")
    endif()
    list(APPEND icu_host_compilers
        -DCMAKE_C_COMPILER=${ANYPS5_ICU_HOST_C_COMPILER}
        -DCMAKE_CXX_COMPILER=${ANYPS5_ICU_HOST_CXX_COMPILER})
else()
    list(APPEND icu_host_compilers -DCMAKE_C_COMPILER=${CMAKE_C_COMPILER} -DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER})
endif()
set(icu_repo_root "${CMAKE_SOURCE_DIR}/3rdparty/icu")
set(icu_git_entry "${icu_repo_root}/.git")
if(EXISTS "${icu_git_entry}")
    if(IS_DIRECTORY "${icu_git_entry}")
        set(icu_git_dir "${icu_git_entry}")
    else()
        file(READ "${icu_git_entry}" icu_git_pointer)
        string(REGEX REPLACE "^gitdir:[ \t]*([^\r\n]+).*$" "\\1" icu_git_dir "${icu_git_pointer}")
        if(NOT IS_ABSOLUTE "${icu_git_dir}")
            get_filename_component(icu_git_dir "${icu_repo_root}/${icu_git_dir}" ABSOLUTE)
        endif()
    endif()
    set(icu_git_head "${icu_git_dir}/HEAD")
    if(EXISTS "${icu_git_head}")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${icu_git_head}")
        file(READ "${icu_git_head}" icu_head_content)
        if(icu_head_content MATCHES "^ref:[ \t]*([^\r\n]+)")
            set(icu_head_ref "${icu_git_dir}/${CMAKE_MATCH_1}")
            if(EXISTS "${icu_head_ref}")
                set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${icu_head_ref}")
            endif()
        endif()
    endif()
endif()
set(icu_host_dir ${CMAKE_BINARY_DIR}/icu-host)
set(icu_host_outputs)
foreach(tool genbrk gendict genrb gencnval icupkg genccode)
    if(CMAKE_HOST_WIN32)
        set(icu_host_${tool} ${icu_host_dir}/bin/${tool}/host/${tool}.exe)
    else()
        set(icu_host_${tool} ${icu_host_dir}/bin/${tool})
    endif()
    list(APPEND icu_host_outputs ${icu_host_${tool}})
endforeach()
set(icu_host_source_lists)
set(icu_host_inputs
    "${CMAKE_SOURCE_DIR}/cmake/icu-host/CMakeLists.txt"
    "${ICU_SOURCE_DIR}/stubdata/stubdata.cpp"
    "${ICU_SOURCE_DIR}/stubdata/stubdata.h")
foreach(icu_host_subdir common i18n tools/toolutil tools/genbrk tools/gendict tools/genrb tools/gencnval tools/icupkg tools/genccode)
    set(icu_host_list "${ICU_SOURCE_DIR}/${icu_host_subdir}/sources.txt")
    list(APPEND icu_host_source_lists "${icu_host_list}")
    file(STRINGS "${icu_host_list}" icu_host_names)
    list(TRANSFORM icu_host_names PREPEND "${ICU_SOURCE_DIR}/${icu_host_subdir}/")
    list(APPEND icu_host_inputs ${icu_host_names})
    file(GLOB_RECURSE icu_host_headers "${ICU_SOURCE_DIR}/${icu_host_subdir}/*.h" "${ICU_SOURCE_DIR}/${icu_host_subdir}/*.hpp")
    list(APPEND icu_host_inputs ${icu_host_headers})
endforeach()
list(APPEND icu_host_inputs ${icu_host_source_lists})
list(REMOVE_DUPLICATES icu_host_inputs)
list(SORT icu_host_inputs)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_SOURCE_DIR}/cmake/icu-host/CMakeLists.txt"
    ${icu_host_source_lists})
string(REPLACE ";" "\n" icu_host_inputs_text "${icu_host_inputs}")
set(icu_host_inputs_file "${CMAKE_BINARY_DIR}/icu-host-inputs.lst")
file(CONFIGURE OUTPUT "${icu_host_inputs_file}" CONTENT "${icu_host_inputs_text}\n")
ExternalProject_Add(icu_host_tools
    SOURCE_DIR ${CMAKE_SOURCE_DIR}/cmake/icu-host
    BINARY_DIR ${icu_host_dir}
    CMAKE_ARGS ${icu_host_compilers}
        -DICU_SOURCE_DIR=${ICU_SOURCE_DIR}
        -DCMAKE_BUILD_TYPE=Release
        -DCMAKE_C_COMPILER_LAUNCHER=${CMAKE_C_COMPILER_LAUNCHER}
        -DCMAKE_CXX_COMPILER_LAUNCHER=${CMAKE_CXX_COMPILER_LAUNCHER}
    BUILD_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --config Release --parallel 6
    INSTALL_COMMAND ""
    BUILD_BYPRODUCTS ${icu_host_outputs}
    EXCLUDE_FROM_ALL TRUE)
ExternalProject_Add_StepDependencies(icu_host_tools configure
    "${CMAKE_SOURCE_DIR}/cmake/icu-host/CMakeLists.txt"
    "${icu_host_inputs_file}"
    ${icu_host_source_lists})
ExternalProject_Add_StepDependencies(icu_host_tools build
    "${icu_host_inputs_file}"
    ${icu_host_inputs})
set(icu_data_dir ${CMAKE_BINARY_DIR}/icu-data)
file(MAKE_DIRECTORY ${icu_data_dir})
file(RELATIVE_PATH icu_data_source ${icu_data_dir} ${ICU_SOURCE_DIR}/data)
file(RELATIVE_PATH icu_data_tools ${icu_data_dir} ${icu_host_dir}/bin)
foreach(path IN ITEMS "${icu_data_source}" "${icu_data_tools}")
    if(path MATCHES " ")
        message(FATAL_ERROR "ICU's data builder passes ${path} to a shell without quoting it; use a build directory whose path to ${ICU_SOURCE_DIR} has no spaces")
    endif()
endforeach()
file(GLOB_RECURSE icu_data_inputs ${ICU_SOURCE_DIR}/data/* ${ICU_SOURCE_DIR}/python/*.py)
list(SORT icu_data_inputs)
string(REPLACE ";" "\n" icu_data_inputs_text "${icu_data_inputs}")
set(icu_data_inputs_file "${icu_data_dir}/inputs.lst")
file(CONFIGURE OUTPUT "${icu_data_inputs_file}" CONTENT "${icu_data_inputs_text}\n")
if(CMAKE_HOST_WIN32)
    set(icu_data_mode windows-exec)
else()
    set(icu_data_mode unix-exec)
endif()
add_custom_command(OUTPUT ${icu_data_dir}/icudt78l_dat.c
    COMMAND ${CMAKE_COMMAND} -E make_directory ${icu_data_dir}/icudt78l ${icu_data_dir}/tmp
    COMMAND ${CMAKE_COMMAND} -E time ${CMAKE_COMMAND} -E env PYTHONPATH=${ICU_SOURCE_DIR}/python
        ${Python3_EXECUTABLE} -B -m icutools.databuilder
        --mode=${icu_data_mode} --tool_cfg=host --tool_dir=${icu_data_tools}
        --src_dir=${icu_data_source} --out_dir=./icudt78l --tmp_dir=./tmp
        --filter_file=${CMAKE_SOURCE_DIR}/cmake/IcuDataFilter.json --verbose
    COMMAND ${icu_host_icupkg} -tl -a ${icu_data_dir}/tmp/icudata.lst
        -s ${icu_data_dir}/icudt78l new ${icu_data_dir}/icudt78l.dat
    COMMAND ${icu_host_genccode} -e icudt78 -d ${icu_data_dir} ${icu_data_dir}/icudt78l.dat
    DEPENDS icu_host_tools ${icu_host_outputs} ${icu_data_inputs_file} ${icu_data_inputs} ${CMAKE_SOURCE_DIR}/cmake/IcuDataFilter.json
    WORKING_DIRECTORY ${icu_data_dir}
    VERBATIM)
get_target_property(icu_common_sources icu_common SOURCES)
list(REMOVE_ITEM icu_common_sources ${ICU_SOURCE_DIR}/stubdata/stubdata.cpp ${ICU_NORMALIZATION_SOURCE})
file(STRINGS ${ICU_SOURCE_DIR}/common/sources.txt icu_all_common)
list(TRANSFORM icu_all_common PREPEND ${ICU_SOURCE_DIR}/common/)
list(APPEND icu_common_sources ${icu_all_common})
list(REMOVE_DUPLICATES icu_common_sources)
set_property(TARGET icu_common PROPERTY SOURCES ${icu_common_sources})
set_property(TARGET icu_common PROPERTY C_VISIBILITY_PRESET hidden)
target_sources(icu_common PRIVATE ${icu_data_dir}/icudt78l_dat.c)
find_package(Threads REQUIRED)
target_link_libraries(icu_common PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
