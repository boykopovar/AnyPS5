# libSceLibreSsl3

## add Functional

- [EC_POINT_get_affine_coordinates_GFp](../../../core/libs/prx/libSceLibreSsl3/src/EcPointAffine.cpp) (libSceLibreSsl3) - the console's handling of an unwritable output Bignum is not measured. Both output records and the limbs that libSceLibreSsl's `BN_bin2bn` writes are probed with `GuestWritable_nid_no_patch` before any write, and an unwritable non-null output throws `NotImplemented_nid_no_patch` following the sibling `Coordinate` and `ECDSA_SIG_get0` precedent instead of faulting the host. A null output remains a no-op. Closes when: compared with the console.
