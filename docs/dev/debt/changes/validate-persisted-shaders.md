# shader

## add Functional

- [Persisted shader provenance](../../../core/shader/recompiler/ShaderDiskCache.cpp) - cache checksums and journal identities detect corruption and mismatches. They cannot establish who generated an artifact. SPIRV-Tools checks standalone Vulkan module rules before imported SPIR-V reaches the driver. Device features, descriptor metadata, and equivalence to recompiling the guest shader need separate evidence. The local writable cache remains trusted. Closes when: imported artifacts have authenticated provenance or equivalent host-side verification. Labels: code.
