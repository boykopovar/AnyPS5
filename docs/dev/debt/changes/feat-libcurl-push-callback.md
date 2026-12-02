# libcurl

## change [Push ownership]

- [Push ownership](../../../core/libs/prx/libcurl/Export.cpp) - `CURLMOPT_PUSHFUNCTION` and `PUSHDATA` copy the parent easy's callback context onto the pushed handle, releasing it when the guest denies the push or the copy fails. In curl 7.81.0 `http2.c:push_promise`, an accepted pushed handle can be closed internally if `Curl_multi_add_perform` fails, without notifying the adapter. Adopting a libcurl-allocated easy address (`curl_easy_init`, `curl_easy_duphandle`, accepted pushes) first releases any callback state left under that address, so a reused address never inherits another handle's `Curl_mime` callbacks. Entries for addresses libcurl never hands out again are not reclaimed. No title is known to use HTTP/2 server push. Timer callbacks and scalar multi options are adapted. Closes when: native easy-handle destruction notifies the adapter for internally rejected pushes.
