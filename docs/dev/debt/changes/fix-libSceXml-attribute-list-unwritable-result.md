# libSceXml

## add Attribute containers

- [AttributeList and Attr unwritable results](../../../core/libs/prx/libSceXml/src/AttributeList.cpp) (libSceXml) - both `getAttribute` forms, `getName` and `getValue` copy the `XmlString` result out with `GuestCopyOut_nid_no_patch` and throw `std::logic_error` when the guest result is not writable, including the empty result of a missing name, an index past the end or an uninitialized object. The console's answer for an unwritable result is not measured, so this is a host safety fallback, as `NodeList`, `Node` and `Document` already do for their own results. The `Document` string reads and `Node::getNodeName`/`getNodeValue` still write their result without a probe.
