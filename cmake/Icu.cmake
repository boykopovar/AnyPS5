set(ICU_SOURCE_DIR ${CMAKE_SOURCE_DIR}/3rdparty/icu/icu4c/source)

set(ICU_NORMALIZATION_DIR ${CMAKE_CURRENT_BINARY_DIR}/icu-normalization)
set(ICU_NORMALIZATION_SOURCE ${ICU_NORMALIZATION_DIR}/CommonData.cpp)
file(MAKE_DIRECTORY ${ICU_NORMALIZATION_DIR})
set(ICU_NORMALIZATION_DECLARATIONS "")
set(ICU_NORMALIZATION_ENTRIES "")
set(ICU_NORMALIZATION_FILES nfkc.nrm nfkc_cf.nrm uemoji.icu ulayout.icu)
list(LENGTH ICU_NORMALIZATION_FILES ICU_NORMALIZATION_COUNT)
foreach(ICU_NORMALIZATION_FILE IN LISTS ICU_NORMALIZATION_FILES)
    string(MAKE_C_IDENTIFIER ${ICU_NORMALIZATION_FILE} ICU_NORMALIZATION_NAME)
    set(ICU_NORMALIZATION_INPUT ${ICU_SOURCE_DIR}/data/in/${ICU_NORMALIZATION_FILE})
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${ICU_NORMALIZATION_INPUT})
    file(READ ${ICU_NORMALIZATION_INPUT} ICU_NORMALIZATION_HEX HEX)
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," ICU_NORMALIZATION_BYTES "${ICU_NORMALIZATION_HEX}")
    string(APPEND ICU_NORMALIZATION_DECLARATIONS
        "alignas(16) constexpr unsigned char ${ICU_NORMALIZATION_NAME}[]{${ICU_NORMALIZATION_BYTES}};\n")
    string(APPEND ICU_NORMALIZATION_ENTRIES
        "    {U_ICUDATA_NAME \"/${ICU_NORMALIZATION_FILE}\", ${ICU_NORMALIZATION_NAME}},\n")
endforeach()
configure_file(${CMAKE_CURRENT_LIST_DIR}/IcuNormalizationData.cpp.in ${ICU_NORMALIZATION_SOURCE} @ONLY)

file(GLOB ICU_COMMON_SOURCES CONFIGURE_DEPENDS "${ICU_SOURCE_DIR}/common/*.cpp")
list(REMOVE_ITEM ICU_COMMON_SOURCES "${ICU_SOURCE_DIR}/common/wintz.cpp")
add_library(icu_common STATIC EXCLUDE_FROM_ALL
    ${ICU_COMMON_SOURCES}
    ${ICU_NORMALIZATION_SOURCE})
if(WIN32)
    target_sources(icu_common PRIVATE ${ICU_SOURCE_DIR}/common/wintz.cpp)
endif()
target_include_directories(icu_common SYSTEM PUBLIC ${ICU_SOURCE_DIR}/common)
target_compile_definitions(icu_common PUBLIC U_STATIC_IMPLEMENTATION PRIVATE U_COMMON_IMPLEMENTATION UCONFIG_NO_FILE_IO=1 UCONFIG_USE_WINDOWS_LCID_MAPPING_API=0)
target_compile_features(icu_common PUBLIC cxx_std_17)
set_target_properties(icu_common PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
if(MINGW OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(icu_common INTERFACE LINKER:--exclude-libs,libicu_common.a)
endif()

add_library(icu_i18n STATIC EXCLUDE_FROM_ALL
    ${ICU_SOURCE_DIR}/i18n/csdetect.cpp
    ${ICU_SOURCE_DIR}/i18n/csmatch.cpp
    ${ICU_SOURCE_DIR}/i18n/csr2022.cpp
    ${ICU_SOURCE_DIR}/i18n/csrecog.cpp
    ${ICU_SOURCE_DIR}/i18n/csrmbcs.cpp
    ${ICU_SOURCE_DIR}/i18n/csrsbcs.cpp
    ${ICU_SOURCE_DIR}/i18n/csrucode.cpp
    ${ICU_SOURCE_DIR}/i18n/csrutf8.cpp
    ${ICU_SOURCE_DIR}/i18n/inputext.cpp
    ${ICU_SOURCE_DIR}/i18n/ucln_in.cpp
    ${ICU_SOURCE_DIR}/i18n/ucsdet.cpp)
target_include_directories(icu_i18n SYSTEM PUBLIC ${ICU_SOURCE_DIR}/i18n)
target_compile_definitions(icu_i18n PRIVATE U_I18N_IMPLEMENTATION UCONFIG_NO_FILE_IO=1)
target_link_libraries(icu_i18n PUBLIC icu_common)
set_target_properties(icu_i18n PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
if(MINGW OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(icu_i18n INTERFACE LINKER:--exclude-libs,libicu_i18n.a)
endif()

file(GLOB ICU_I18N_SOURCES CONFIGURE_DEPENDS "${ICU_SOURCE_DIR}/i18n/*.cpp")
target_sources(icu_i18n PRIVATE
    ${ICU_I18N_SOURCES}
    ${CMAKE_SOURCE_DIR}/core/libs/prx/libSceIcu/FieldPositionBackend.cpp)
