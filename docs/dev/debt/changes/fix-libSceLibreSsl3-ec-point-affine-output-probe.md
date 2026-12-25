# libSceLibreSsl3

## add Functional

- [EC_POINT_get_affine_coordinates_GFp](../../../core/libs/prx/libSceLibreSsl3/src/EcPointAffine.cpp) (libSceLibreSsl3) - the console's handling of an unwritable output Bignum is not measured. A non-null output whose record or allocated limbs are unwritable calls `GuestFault_nid_no_patch` before any write, because LibreSSL 4.0.0 writes the record and the limbs, or reads and clears the old limbs when it grows them, without a check. The probe covers every allocated limb, which libSceLibreSsl's `BN_bin2bn` clears, where LibreSSL writes only the limbs of the coordinate. A null output remains a no-op. Closes when: compared with the console.
