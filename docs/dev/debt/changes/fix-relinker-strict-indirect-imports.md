# relinker

## add Functional

- `unused-filter=2` ([strict NID filter](../../../core/relinker/relinker/src/analysis/UnusedNidFilter/StrictNidFilter.cpp)) drops an `R_X86_64_64` import that unreachable code references directly, even when reachable code also loads it through another address, such as a neighbouring structure field. An `R_X86_64_64` import that no instruction references directly is kept, so unused data imports of this type can remain.
