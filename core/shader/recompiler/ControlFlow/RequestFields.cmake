function(add_request_fields target directory)
    file(GLOB sources CONFIGURE_DEPENDS "${directory}/*.cpp")
    set(ids)
    foreach(source IN LISTS sources)
        get_filename_component(name "${source}" NAME_WE)
        if(NOT name MATCHES "^Field([1-9][0-9]*)[A-Z][A-Za-z0-9]*$")
            message(FATAL_ERROR "A request field file is named Field<id><Name>.cpp: ${source}")
        endif()
        set(id "${CMAKE_MATCH_1}")
        if(id IN_LIST ids)
            message(FATAL_ERROR "Two request fields use id ${id}: ${source} and ${name_${id}}.cpp")
        endif()
        list(APPEND ids "${id}")
        set(name_${id} "${name}")
    endforeach()
    list(SORT ids COMPARE NATURAL)
    set(declarations)
    set(entries)
    foreach(id IN LISTS ids)
        string(APPEND declarations "extern const RequestField ${name_${id}};\n")
        string(APPEND entries "        RequestFieldEntry{${id}u, &${name_${id}}},\n")
    endforeach()
    list(LENGTH ids count)
    set(table "${CMAKE_CURRENT_BINARY_DIR}/${target}_generated/RequestFieldTable.cpp")
    file(CONFIGURE OUTPUT "${table}" CONTENT "#include \"ControlFlow/RequestFields.hpp\"
#include <array>

namespace ShaderRecompiler {

${declarations}
std::span<const RequestFieldEntry> RequestFields() {
    static constexpr std::array<RequestFieldEntry, ${count}> fields{
${entries}    };
    return fields;
}

}
" @ONLY)
    target_sources(${target} PRIVATE ${sources} "${table}")
endfunction()
