# libSceAgcDriver

## add Functional

- [Compare-ahead before the digest memo](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderResources.cpp) (libSceAgcDriver) - with `APS5_DIGEST_EPOCH_MEMO`, a large image table neither fills nor uses the digest memo: the compare-ahead (`PrecompareLookups`) answers an entry kept as page digests before `EqualsCommittedDigestsOnce` is asked. Leaving such entries out of the compare-ahead while the memo is on would keep the memo useful, but would also stop the skipped lookup (`APS5_NO_TABLE_COMPARE_SKIP`) for them, which needs that compare. Neither side is measured.
