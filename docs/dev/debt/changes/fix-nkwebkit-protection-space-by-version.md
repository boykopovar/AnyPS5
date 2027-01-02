# libSceNKWebKit

## add Functional

- [WebCore::ProtectionSpaceBase below 6.00](../../../core/libs/prx/libSceNKWebKit/src/ProtectionSpaceCompare.cpp) (libSceNKWebKit) - not compared with a console module. For a program built below 6.00, `compare`, `isProxy`, `receivesCredentialSecurely` and `isPasswordBased` read the 610.2.8 layout of [ProtectionSpaceBase.h](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/network/ProtectionSpaceBase.h): the port, a four-byte server type, the realm and a four-byte scheme, followed by a certificate. 610.2.8's certificate has no error text; that field, and from 4.00 on a private key and a password, are taken from `platform/network/curl/CertificateInfo.h` in the WebKit-300, WebKit-400 and WebKit-500 archives [Sony publishes](https://www.playstation.com/en-us/oss/ps5/webkit/). The versions between 3.00 and 4.00 were not read. Closes when: compared with a console module below 6.00.
