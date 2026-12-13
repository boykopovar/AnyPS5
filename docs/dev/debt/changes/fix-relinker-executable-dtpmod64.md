# relinker

## add Functional

- An executable's own `R_X86_64_DTPMOD64` (symbol 0, addend 0) is the module word its TLS resolver reads: the address of the module's PE `_tls_index` (`imageBase + tlsIndex`) in Windows output, as the [guest module writer](../../../core/relinker/elfpatcher/src/windows/WindowsGuestModuleWriter.cpp) writes it, and the address of the image's `tlv_descriptor` in macOS output, which [Aps5GuestTlsGetAddr_nid_no_patch](../../../core/libs/prx/libkernel/Pthread/src/GuestTlsMacOs.cpp) reads. A Windows slot inside the `PT_TLS` template or crossing it still throws, because [WindowsTlsBuilder](../../../core/relinker/elfpatcher/src/windows/WindowsTlsBuilder.cpp) copies the template into `.gtls` before the slot could be written; macOS keeps the template in place, so an executable's slot there resolves. PPSA24263's `telescope23.prx` failed on this relocation (#11591); the title was not retested.
