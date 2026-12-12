# libcurl

## change [`curl_formadd`]

- [`curl_formadd`](../../../core/libs/prx/libcurl/Export.cpp) - the guest node layout is the unverified LP64 mirror of curl 7.81.0's `struct curl_httppost`. On LLP64 hosts a `CURLFORM_NAMELENGTH` or `BUFFERLENGTH` value that does not fit a host `long` throws `std::out_of_range`. Options go to curl 7.81.0's [FormAdd](https://github.com/curl/curl/blob/801bd5138ce31aa0d906fa4e2eabfc599d74e793/lib/formdata.c#L203-L690) on an empty list, allocating through the guest heap of the Allocator entry; added nodes are copied into guest nodes and linked as `AddHttpPost` does. A null `CURLFORM_ARRAY` returns an earlier option's error or `CURL_FORMADD_NULL`. An unreadable array entry, and once a node is added a null or unreadable `last_post` or an unwritable link, call `GuestFault_nid_no_patch`.
