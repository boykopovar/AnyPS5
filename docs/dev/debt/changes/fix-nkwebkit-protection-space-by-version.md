# libSceNKWebKit

## add Functional

- [WebCore::ProtectionSpaceBase below 6.00](../../../core/libs/prx/libSceNKWebKit/src/ProtectionSpaceCompare.cpp) (libSceNKWebKit) - not compared with a console module. For a program built below 6.00, `compare`, `isProxy`, `receivesCredentialSecurely` and `isPasswordBased` read the 2020 layout of [ProtectionSpaceBase.h](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WebCore/platform/network/ProtectionSpaceBase.h): the port, a four-byte server type, the realm and a four-byte scheme, followed by a certificate, which has a private key and a password from 4.00 on. Closes when: compared with a console module below 6.00.
