# libSceXml

## change The `String`, `SimpleData`, `SerializeParameter`, `NodeId` and `Node` value operations and the handle constructors

- [The `String`, `SimpleData`, `SerializeParameter`, `NodeId` and `Node` value operations and the handle constructors](../../../core/libs/prx/libSceXml/Export.cpp) (libSceXml) - follow `libSceXml.sprx` of firmware 13.60, read from disassembly, not measured on a console. `NodeId::operator void*` returns null for every `NodeId`, and the `NodeId` constructor and copies leave its padding bytes untouched. The handle constructors only clear the implementation pointer. The 0-argument `Node::getAttributes()` and `Node::getChildNodes()` overloads and the deleting `MemAllocator` destructor still throw because their return conventions or console semantics are unverified.

## change src/Node.cpp

- [Node](../../../core/libs/prx/libSceXml/src/Node.cpp) (libSceXml) - builds a node handle from a `NodeId` and delegates tree queries (`getNodeType`, `getNodeName`, `getNodeValue`, `getFirstChild`, `getLastChild`, `getNextSibling`, `getParentNode`, `hasChildNodes`, `hasAttributes`, `getChildNodes(NodeList*)`, `getAttributes(NodeList*)`, `getOwnerDocument`) and writable DOM mutations (`appendChild`, `removeChild`, `insertBefore`) to the underlying document generation; behaviour is inferred from `Document` and `WritableTree` semantics and not measured on a console.
  - `Node::getAttributes()` and `Node::getChildNodes()` (0-argument overloads) still throw because their return-by-value ABI prototypes are not yet verified.
