# libSceXml

## change [AttributeList and Attr unmeasured results]

- [AttributeList and Attr unmeasured results](../../../core/libs/prx/libSceXml/src/AttributeList.cpp) (libSceXml) - the console's answer is unknown for `addAttribute` on a full or terminated list (here there is no limit, and an uninitialized object returns `0x80850002`, as `terminate` here and the `NodeList` mutators do), for `getAttribute` with a missing name or an index past the end (here an empty string with a null buffer), for `isAvailable` and `getLength` before `initialize` (here false and 0), for an empty name or value (here a null buffer, so set-but-empty and absent look alike), and for `operator=` from an empty `Attr` over a live one (here it throws, as `Document` assignment does).
