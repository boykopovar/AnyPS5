# libSceXml

## change 45 of the 184 `sce::Xml` exports

- 6 of the 184 `sce::Xml` exports in [Export.cpp](../../../core/libs/prx/libSceXml/Export.cpp) are stubs, 2 of the additional exports below among them. Its 183 functions are in the PS5 3.20 `libSceXml` export inventory from [PS5-3.20_Libs](https://github.com/DNNDHH/PS5-3.20_Libs) and are named after the mangled symbol the [verified NID name database](https://github.com/zecoxao/sce_symbols/blob/2883963a0a514ba6e77407a08ef4730a65e88254/aerolib.csv) gives for their NID, and the NID of that name matches. The prototypes and behavior of the 6 stubs are not established; they use the existing no-parameter import-resolution convention and throw through `NotImplemented_nid_no_patch`. The declarations do not claim an ABI or behavior.

## add Functional

- [Sax::Parser](../../../core/libs/prx/libSceXml/src/SaxParser.cpp) (libSceXml) - read from the disassembly of `libSceXml.sprx` 13.60 and compared with that module run under x86-64 emulation on about 1700 inputs, with no difference where this parser does not throw; no console comparison. `setDocumentHandler` before `initialize` returns without a result in the module and throws here. The handler slots are named from their arguments, not from the module: 0x10 start of document, 0x18 start of element, 0x20 character data, 0x28 end of element, 0x30 end of document, 0x38 a node with a kind (5 document type, 7 processing instruction, 9 CDATA, 0xb comment, the string ending in its terminator), 0x40 an unknown reference (kind 5, the name between `&` and `;`), 0x48 error. Closes when: compared with the console.
