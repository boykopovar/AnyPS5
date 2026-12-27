# libSceNKWebKit

## add Functional

- [WebCore::ProtectionSpaceBase below 6.00](../../../core/libs/prx/libSceNKWebKit/src/ProtectionSpaceCompare.cpp) (libSceNKWebKit) - not compared with a console module. For a program built below 6.00, `compare`, `isProxy`, `receivesCredentialSecurely` and `isPasswordBased` read the 610.2.8 layout of [ProtectionSpaceBase.h](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/network/ProtectionSpaceBase.h): the port, a four-byte server type, the realm and a four-byte scheme, followed by a certificate, which has a private key and a password from the 4.00 package on; the source of the versions between 3.00 and 4.00 was not read. Closes when: compared with a console module below 6.00.
