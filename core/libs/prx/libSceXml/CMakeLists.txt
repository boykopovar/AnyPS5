add_library(libSceXml SHARED EXCLUDE_FROM_ALL
    ${CMAKE_CURRENT_SOURCE_DIR}/Export.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/AttributeList.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Document.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/DocumentBuilder.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/DomReader.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/DomParser.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/Node.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/NodeList.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/SaxParser.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/WritableTree.cpp
)
target_include_directories(libSceXml PRIVATE ${LIBS_INCLUDE_DIR})
configure_windows_unwind(libSceXml)

if(BUILD_TESTING)
    add_test_executable(xml_dom_parser_tests ${LIBS_INCLUDE_DIR}/tests/XmlDomParser.cpp ${CMAKE_CURRENT_SOURCE_DIR}/src/DomParser.cpp)
    target_include_directories(xml_dom_parser_tests PRIVATE ${LIBS_INCLUDE_DIR})
    configure_host_test_executable(xml_dom_parser_tests)
    add_test(NAME xml_dom_parser COMMAND xml_dom_parser_tests)
    add_test_executable(xml_dom_reader_tests ${LIBS_INCLUDE_DIR}/tests/XmlDomReader.cpp ${CMAKE_CURRENT_SOURCE_DIR}/src/DomReader.cpp)
    target_include_directories(xml_dom_reader_tests PRIVATE ${LIBS_INCLUDE_DIR})
    configure_host_test_executable(xml_dom_reader_tests)
    add_test(NAME xml_dom_reader COMMAND xml_dom_reader_tests)
    add_test_executable(guest_xml_document_tests ${LIBS_INCLUDE_DIR}/tests/GuestXmlDocument.cpp)
    target_include_directories(guest_xml_document_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_xml_document_tests PRIVATE libSceXml libkernel libc)
    configure_windows_unwind(guest_xml_document_tests)
    add_test(NAME guest_xml_document COMMAND guest_xml_document_tests)
    set_tests_properties(guest_xml_document PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_xml_document PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceXml>")
    endif()
    add_test_executable(guest_xml_document_builder_tests ${LIBS_INCLUDE_DIR}/tests/GuestXmlDocumentBuilder.cpp)
    target_include_directories(guest_xml_document_builder_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_xml_document_builder_tests PRIVATE libSceXml libkernel libc)
    configure_windows_unwind(guest_xml_document_builder_tests)
    add_test(NAME guest_xml_document_builder COMMAND guest_xml_document_builder_tests)
    set_tests_properties(guest_xml_document_builder PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_xml_document_builder PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceXml>")
    endif()
    add_test_executable(guest_xml_attribute_list_tests ${LIBS_INCLUDE_DIR}/tests/GuestXmlAttributeList.cpp)
    target_include_directories(guest_xml_attribute_list_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_xml_attribute_list_tests PRIVATE libSceXml libkernel libc)
    configure_windows_unwind(guest_xml_attribute_list_tests)
    add_test(NAME guest_xml_attribute_list COMMAND guest_xml_attribute_list_tests)
    set_tests_properties(guest_xml_attribute_list PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_xml_attribute_list PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceXml>")
    endif()
    add_test_executable(guest_xml_node_tests ${LIBS_INCLUDE_DIR}/tests/GuestXmlNode.cpp)
    target_include_directories(guest_xml_node_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_xml_node_tests PRIVATE libSceXml libkernel libc)
    configure_windows_unwind(guest_xml_node_tests)
    add_test(NAME guest_xml_node COMMAND guest_xml_node_tests)
    set_tests_properties(guest_xml_node PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_xml_node PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceXml>")
    endif()
    add_test_executable(guest_xml_node_list_tests ${LIBS_INCLUDE_DIR}/tests/GuestXmlNodeList.cpp)
    target_include_directories(guest_xml_node_list_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_xml_node_list_tests PRIVATE libSceXml libkernel libc)
    configure_windows_unwind(guest_xml_node_list_tests)
    add_test(NAME guest_xml_node_list COMMAND guest_xml_node_list_tests)
    set_tests_properties(guest_xml_node_list PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_xml_node_list PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceXml>")
    endif()
    add_test_executable(guest_xml_node_list_lifetime_tests ${LIBS_INCLUDE_DIR}/tests/GuestXmlNodeListLifetime.cpp ${CMAKE_CURRENT_SOURCE_DIR}/src/NodeList.cpp)
    target_include_directories(guest_xml_node_list_lifetime_tests PRIVATE ${LIBS_INCLUDE_DIR})
    configure_host_test_executable(guest_xml_node_list_lifetime_tests)
    add_test(NAME guest_xml_node_list_lifetime COMMAND guest_xml_node_list_lifetime_tests)
    set_tests_properties(guest_xml_node_list_lifetime PROPERTIES TIMEOUT 20)
    add_test_executable(guest_xml_sax_parser_tests ${LIBS_INCLUDE_DIR}/tests/GuestXmlSaxParser.cpp)
    target_include_directories(guest_xml_sax_parser_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_xml_sax_parser_tests PRIVATE libSceXml libkernel libc)
    configure_windows_unwind(guest_xml_sax_parser_tests)
    add_test(NAME guest_xml_sax_parser COMMAND guest_xml_sax_parser_tests)
    set_tests_properties(guest_xml_sax_parser PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_xml_sax_parser PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceXml>")
    endif()
endif()
