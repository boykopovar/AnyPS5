# libcurl

## change [Guest long]

- [Guest long](../../../core/libs/prx/libcurl/Export.cpp) - on LLP64 hosts a LONG easy or multi option past the host long range reaches curl through its `_LARGE` twin (file, post and resume sizes, time value) or as its low 32 bits (HTTP and proxy auth, protocols, TLS version; an IPv6 scope above those is refused with `CURLE_BAD_FUNCTION_ARGUMENT`); other bit masks keep their sign and low 31 bits; an auth, Alt-Svc or other flag mask that would become 0 this way keeps one bit curl ignores; every other option is clamped to the host long, so a timeout in milliseconds above 24.8 days ends early. Chunk callback long return values outside the range throw `std::out_of_range`, and so do `CURLOPT_HTTPPOST` node lengths and flags, while the transfer runs.

## add Functional

- [`CURLOPT_HTTPPOST`](../../../core/libs/prx/libcurl/Export.cpp) - the guest node layout is the unverified LP64 mirror of curl 7.81.0's `struct curl_httppost`. As in curl 7.81.0 the option only stores the list, and every request of a transfer reads the guest nodes again, so nodes appended or changed after the option is set are sent. A `CURLFORM_STREAM` part passes its own pointer to the `CURLOPT_READFUNCTION` of the handle that runs the transfer, or to the guest `fread` when there is none. `CURLFORM_FILE` and `CURLFORM_FILECONTENT` names are guest paths, resolved as for [`curl_mime_filedata`](../../../core/libs/prx/libcurl/Export.cpp); the name `-` still reads the host standard input instead of the guest one. An unreadable node calls `GuestFault_nid_no_patch`. A list that loops back on itself returns `CURLE_BAD_FUNCTION_ARGUMENT` when the transfer runs, where curl 7.81.0 adds parts until memory runs out. None of this was compared with a PS5.
