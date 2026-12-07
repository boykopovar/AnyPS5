# relinker

## change [call-site analysis]

- Registry [call-site analysis](../../../core/relinker/relinker/src/analysis/CallSiteResolver.cpp) does not classify instructions with `F0` or FS/GS prefixes, or `8B` loads without REX.W, so missing call sites do not establish that an import is unused.
