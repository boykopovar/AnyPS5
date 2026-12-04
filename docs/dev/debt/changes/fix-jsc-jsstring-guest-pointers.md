# libSceJsc

## change [JSString ABI and ownership]

- [JSString ABI and ownership](../../../core/libs/prx/libSceJsc/Export.cpp): the console JavaScriptCore version, allocation policy, opaque object layout and thread initialization remain unverified; these host objects cannot be passed to a title-supplied native JavaScriptCore module. The ten names occur in the [PS5 3.20 inventory](https://github.com/DNNDHH/PS5-3.20_Libs/blob/b2a77c09cd71c01f34c790cfbe98c751a13262ad/libSceJsc.c) and follow pinned [JSStringRef.cpp](https://github.com/WebKit/WebKit/blob/f274ef4c03ebace644c46f8ec55746b391acdcc8/Source/JavaScriptCore/API/JSStringRef.cpp). Null, unreadable or unwritable handles passed to retain, release or maximum-size, UTF-8 above `INT32_MAX` bytes and UTF-16 above 2147483635 throw where WebKit faults; unreadable handles in queries/comparisons return 0/false and guest buffers use fault-safe copies.
