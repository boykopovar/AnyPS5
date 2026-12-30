#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libSceLibreSsl/include/SslInternal.hpp"
#include "prx/libSceLibreSsl/include/TlsEngine.hpp"
#include "prx/libSceLibreSsl/tests/FakeSocket.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libkernel/Socket/include/SocketError.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <functional>
#include <mutex>
#include <set>
#include <source_location>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace SslLayout;
using EngineResult = LibreSslTls::Result;
using Tls = LibreSslTls::Connection;

namespace {

constexpr char SelfCertificate[] = R"(-----BEGIN CERTIFICATE-----
MIIBqDCCAU2gAwIBAgIUcIAL8zsBVkq2q4eVQA9fqDeEVPswCgYIKoZIzj0EAwIw
GjEYMBYGA1UEAwwPYW55cHM1LXRscy50ZXN0MCAXDTI2MTAyOTAzNDIwOVoYDzIx
MjYxMDA1MDM0MjA5WjAaMRgwFgYDVQQDDA9hbnlwczUtdGxzLnRlc3QwWTATBgcq
hkjOPQIBBggqhkjOPQMBBwNCAATwzuAAIWkQT3sLDBne7AmvgRxARguPSAAf1h0V
3ZLc0KDO5WssIVOUSQBIu/Uy/OoDlRpO/isEDkpDDnV8MZHTo28wbTAdBgNVHQ4E
FgQUshT1Jeq3beFegTZ9fNlcvrgdG98wHwYDVR0jBBgwFoAUshT1Jeq3beFegTZ9
fNlcvrgdG98wDwYDVR0TAQH/BAUwAwEB/zAaBgNVHREEEzARgg9hbnlwczUtdGxz
LnRlc3QwCgYIKoZIzj0EAwIDSQAwRgIhAMaxIrTkFMsXU/F0v+LNvSLir6M/Qo3D
cK4Cp/9qnAh9AiEAwfJPCDOVIckpQH/8uYEGHr/SVNPgfbJLu8Bk+7ni6ws=
-----END CERTIFICATE-----
)";

constexpr char SelfKey[] = R"(-----BEGIN PRIVATE KEY-----
MIGHAgEAMBMGByqGSM49AgEGCCqGSM49AwEHBG0wawIBAQQg6nsmluo/hg8BqwJE
f0kE9DQCpI3swVzdoKOUIJzLh+ehRANCAATwzuAAIWkQT3sLDBne7AmvgRxARguP
SAAf1h0V3ZLc0KDO5WssIVOUSQBIu/Uy/OoDlRpO/isEDkpDDnV8MZHT
-----END PRIVATE KEY-----
)";

const std::array<unsigned char, 799> ClientIdentityCertificateDer = {
    0x30, 0x82, 0x03, 0x1b, 0x30, 0x82, 0x02, 0x03, 0xa0, 0x03, 0x02, 0x01, 0x02, 0x02, 0x14, 0x43,
    0x80, 0xda, 0x79, 0x3b, 0x85, 0x4e, 0x90, 0x1c, 0xd3, 0x55, 0xbf, 0x33, 0xa7, 0x52, 0x63, 0xe1,
    0x71, 0xfa, 0x72, 0x30, 0x0d, 0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x0b,
    0x05, 0x00, 0x30, 0x1c, 0x31, 0x1a, 0x30, 0x18, 0x06, 0x03, 0x55, 0x04, 0x03, 0x0c, 0x11, 0x61,
    0x6e, 0x79, 0x70, 0x73, 0x35, 0x2d, 0x69, 0x64, 0x65, 0x6e, 0x74, 0x69, 0x74, 0x79, 0x2d, 0x61,
    0x30, 0x20, 0x17, 0x0d, 0x32, 0x36, 0x31, 0x32, 0x30, 0x37, 0x31, 0x33, 0x32, 0x32, 0x33, 0x31,
    0x5a, 0x18, 0x0f, 0x32, 0x30, 0x35, 0x34, 0x30, 0x34, 0x32, 0x33, 0x31, 0x33, 0x32, 0x32, 0x33,
    0x31, 0x5a, 0x30, 0x1c, 0x31, 0x1a, 0x30, 0x18, 0x06, 0x03, 0x55, 0x04, 0x03, 0x0c, 0x11, 0x61,
    0x6e, 0x79, 0x70, 0x73, 0x35, 0x2d, 0x69, 0x64, 0x65, 0x6e, 0x74, 0x69, 0x74, 0x79, 0x2d, 0x61,
    0x30, 0x82, 0x01, 0x22, 0x30, 0x0d, 0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01,
    0x01, 0x05, 0x00, 0x03, 0x82, 0x01, 0x0f, 0x00, 0x30, 0x82, 0x01, 0x0a, 0x02, 0x82, 0x01, 0x01,
    0x00, 0xe5, 0xae, 0x65, 0xa7, 0xfb, 0x14, 0x39, 0xce, 0xd7, 0xef, 0x00, 0xf3, 0x2b, 0xc5, 0xf5,
    0x36, 0xcb, 0x89, 0xa0, 0xde, 0xfd, 0x5a, 0x59, 0xe9, 0x05, 0xb5, 0x1f, 0xa6, 0x73, 0x3e, 0x76,
    0x5b, 0xfb, 0x64, 0xde, 0x00, 0x7e, 0x4f, 0xe9, 0xeb, 0x70, 0x83, 0x68, 0x8a, 0x9b, 0x85, 0xa1,
    0xe5, 0x97, 0xd2, 0x82, 0xd2, 0x21, 0x07, 0xcd, 0x30, 0x08, 0xb6, 0xd6, 0x71, 0x97, 0xa5, 0x72,
    0xe1, 0xd0, 0x57, 0x85, 0xa5, 0x0b, 0xc7, 0x62, 0xa7, 0x46, 0x13, 0x00, 0x0e, 0x9b, 0xc5, 0x0b,
    0xb7, 0xd2, 0x3d, 0xa4, 0x90, 0xb4, 0x93, 0x3b, 0x6a, 0x72, 0x3f, 0xc9, 0x30, 0x65, 0x7d, 0xb8,
    0x76, 0xe1, 0x3a, 0x87, 0x49, 0xef, 0xe7, 0x2d, 0xc5, 0xc1, 0x60, 0x05, 0xa0, 0xfe, 0x6a, 0x95,
    0x55, 0x91, 0x61, 0x3f, 0x0f, 0xec, 0x98, 0x4d, 0x23, 0xa9, 0x05, 0xa3, 0xb0, 0x67, 0x51, 0xb5,
    0xad, 0x63, 0xfb, 0x4d, 0x5e, 0x5c, 0xbf, 0x90, 0x66, 0xd2, 0xc3, 0xbc, 0xda, 0x51, 0x45, 0x5d,
    0xa4, 0x24, 0x2f, 0x37, 0x53, 0x5e, 0xd1, 0x91, 0x55, 0xba, 0x3e, 0x03, 0xf2, 0xfc, 0x57, 0xaa,
    0xd7, 0x71, 0xdb, 0x9b, 0x46, 0xf5, 0x15, 0x20, 0xb2, 0x3d, 0x74, 0x42, 0xe7, 0x02, 0xda, 0x23,
    0xeb, 0xab, 0xa9, 0x5e, 0x5e, 0xcd, 0x11, 0xde, 0xc4, 0x58, 0xa9, 0x33, 0xdf, 0xea, 0xfb, 0x7f,
    0x9c, 0xda, 0x49, 0xfb, 0x1d, 0x17, 0x6c, 0xed, 0x57, 0xe0, 0x2b, 0x0c, 0x1c, 0x57, 0x3f, 0x4d,
    0xf2, 0x05, 0x43, 0x50, 0x58, 0xe4, 0x5c, 0xc9, 0x3e, 0x30, 0xe7, 0x2f, 0x06, 0xa8, 0x09, 0xfc,
    0xca, 0xec, 0x84, 0x72, 0x0e, 0xd5, 0x6c, 0x4b, 0xad, 0xc2, 0xd1, 0xcf, 0x71, 0x2d, 0xb9, 0x94,
    0x6b, 0xfb, 0x33, 0xc2, 0xb6, 0x8c, 0x8e, 0x26, 0xb9, 0x17, 0x80, 0x9a, 0xe7, 0xce, 0x3e, 0x7e,
    0x51, 0x02, 0x03, 0x01, 0x00, 0x01, 0xa3, 0x53, 0x30, 0x51, 0x30, 0x1d, 0x06, 0x03, 0x55, 0x1d,
    0x0e, 0x04, 0x16, 0x04, 0x14, 0x4a, 0x7e, 0xb3, 0xc0, 0x48, 0x0a, 0xad, 0x6a, 0x91, 0x21, 0x6c,
    0xb3, 0x9b, 0x57, 0x2f, 0x08, 0xb1, 0x6d, 0x0e, 0xda, 0x30, 0x1f, 0x06, 0x03, 0x55, 0x1d, 0x23,
    0x04, 0x18, 0x30, 0x16, 0x80, 0x14, 0x4a, 0x7e, 0xb3, 0xc0, 0x48, 0x0a, 0xad, 0x6a, 0x91, 0x21,
    0x6c, 0xb3, 0x9b, 0x57, 0x2f, 0x08, 0xb1, 0x6d, 0x0e, 0xda, 0x30, 0x0f, 0x06, 0x03, 0x55, 0x1d,
    0x13, 0x01, 0x01, 0xff, 0x04, 0x05, 0x30, 0x03, 0x01, 0x01, 0xff, 0x30, 0x0d, 0x06, 0x09, 0x2a,
    0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x0b, 0x05, 0x00, 0x03, 0x82, 0x01, 0x01, 0x00, 0xad,
    0x49, 0x05, 0x7e, 0x87, 0xdf, 0xe2, 0x39, 0xfd, 0xf1, 0x8e, 0x39, 0x9c, 0x4e, 0xe8, 0x15, 0xba,
    0x9c, 0x6f, 0x2c, 0x88, 0x3a, 0x43, 0x4c, 0x88, 0xdc, 0xd8, 0x64, 0xa2, 0x83, 0x48, 0x10, 0xc4,
    0xfe, 0xc3, 0xe3, 0x55, 0xd7, 0x62, 0x23, 0x4c, 0x95, 0x91, 0x74, 0x29, 0x81, 0x4e, 0xd1, 0xd9,
    0x1e, 0x46, 0x98, 0x88, 0xc0, 0x72, 0x2c, 0x7c, 0x8d, 0x37, 0xa0, 0x4a, 0xa0, 0x15, 0x9c, 0x71,
    0xb8, 0xea, 0xf9, 0x98, 0x7a, 0x2a, 0xca, 0x21, 0x88, 0x22, 0x00, 0xe6, 0xeb, 0x13, 0xc0, 0xff,
    0x10, 0x4d, 0x78, 0x75, 0x90, 0x01, 0xee, 0xa7, 0x03, 0xea, 0x37, 0x89, 0x74, 0xa9, 0x54, 0xdb,
    0x18, 0xd1, 0x21, 0x89, 0xed, 0xa7, 0xe8, 0x19, 0x60, 0xc5, 0x23, 0xea, 0x27, 0x0d, 0xf3, 0x26,
    0x8e, 0x45, 0x4b, 0x2a, 0xcf, 0x12, 0x2e, 0x0f, 0x76, 0x28, 0x9d, 0xd1, 0xc6, 0xd1, 0x79, 0xeb,
    0xbb, 0x2e, 0x33, 0x12, 0x4c, 0xf2, 0x19, 0x6a, 0x02, 0xea, 0xf1, 0x1f, 0x22, 0x03, 0x5e, 0x27,
    0xc4, 0x28, 0xff, 0x5f, 0x5d, 0x47, 0x85, 0xa6, 0x04, 0xd5, 0x7b, 0x87, 0x23, 0x19, 0xb1, 0x83,
    0x3c, 0x7c, 0x00, 0xf5, 0x5b, 0x3b, 0x2b, 0xf3, 0x54, 0x05, 0xfa, 0x72, 0x63, 0x78, 0xb0, 0xbc,
    0xb1, 0xaa, 0x4d, 0x9f, 0x84, 0x45, 0x2b, 0xa7, 0x62, 0x33, 0x25, 0x96, 0xaf, 0x48, 0x7c, 0x78,
    0xae, 0xcb, 0x8a, 0xd4, 0x53, 0x2b, 0x63, 0xdf, 0x89, 0xff, 0xb8, 0xd7, 0x02, 0xe8, 0xdd, 0x1c,
    0xb1, 0x43, 0x8a, 0x9e, 0xcc, 0x20, 0xbc, 0x8e, 0x19, 0x62, 0x5b, 0x78, 0x14, 0x0a, 0xf7, 0x03,
    0x16, 0x6a, 0x3d, 0x70, 0x01, 0xb3, 0x91, 0xcf, 0x62, 0x4b, 0x94, 0xab, 0xdc, 0x37, 0x35, 0x1a,
    0x0d, 0xdb, 0x39, 0x25, 0xce, 0x58, 0x00, 0x1d, 0xa8, 0x44, 0x82, 0x39, 0x88, 0xd2, 0x70
};

constexpr char ClientIdentityCertificatePem[] = R"(
-----BEGIN CERTIFICATE-----
MIIDGzCCAgOgAwIBAgIUQ4DaeTuFTpAc01W/M6dSY+Fx+nIwDQYJKoZIhvcNAQEL
BQAwHDEaMBgGA1UEAwwRYW55cHM1LWlkZW50aXR5LWEwIBcNMjYxMjA3MTMyMjMx
WhgPMjA1NDA0MjMxMzIyMzFaMBwxGjAYBgNVBAMMEWFueXBzNS1pZGVudGl0eS1h
MIIBIjANBgkqhkiG9w0BAQEFAAOCAQ8AMIIBCgKCAQEA5a5lp/sUOc7X7wDzK8X1
NsuJoN79WlnpBbUfpnM+dlv7ZN4Afk/p63CDaIqbhaHll9KC0iEHzTAIttZxl6Vy
4dBXhaULx2KnRhMADpvFC7fSPaSQtJM7anI/yTBlfbh24TqHSe/nLcXBYAWg/mqV
VZFhPw/smE0jqQWjsGdRta1j+01eXL+QZtLDvNpRRV2kJC83U17RkVW6PgPy/Feq
13Hbm0b1FSCyPXRC5wLaI+urqV5ezRHexFipM9/q+3+c2kn7HRds7VfgKwwcVz9N
8gVDUFjkXMk+MOcvBqgJ/MrshHIO1WxLrcLRz3EtuZRr+zPCtoyOJrkXgJrnzj5+
UQIDAQABo1MwUTAdBgNVHQ4EFgQUSn6zwEgKrWqRIWyzm1cvCLFtDtowHwYDVR0j
BBgwFoAUSn6zwEgKrWqRIWyzm1cvCLFtDtowDwYDVR0TAQH/BAUwAwEB/zANBgkq
hkiG9w0BAQsFAAOCAQEArUkFfoff4jn98Y45nE7oFbqcbyyIOkNMiNzYZKKDSBDE
/sPjVddiI0yVkXQpgU7R2R5GmIjAcix8jTegSqAVnHG46vmYeirKIYgiAObrE8D/
EE14dZAB7qcD6jeJdKlU2xjRIYntp+gZYMUj6icN8yaORUsqzxIuD3YondHG0Xnr
uy4zEkzyGWoC6vEfIgNeJ8Qo/19dR4WmBNV7hyMZsYM8fAD1Wzsr81QF+nJjeLC8
sapNn4RFK6diMyWWr0h8eK7LitRTK2Pfif+41wLo3RyxQ4qezCC8jhliW3gUCvcD
Fmo9cAGzkc9iS5Sr3Dc1Gg3bOSXOWAAdqESCOYjScA==
-----END CERTIFICATE-----
)";

constexpr char ClientIdentityKey[] = R"(-----BEGIN PRIVATE KEY-----
MIIEvQIBADANBgkqhkiG9w0BAQEFAASCBKcwggSjAgEAAoIBAQDlrmWn+xQ5ztfv
APMrxfU2y4mg3v1aWekFtR+mcz52W/tk3gB+T+nrcINoipuFoeWX0oLSIQfNMAi2
1nGXpXLh0FeFpQvHYqdGEwAOm8ULt9I9pJC0kztqcj/JMGV9uHbhOodJ7+ctxcFg
BaD+apVVkWE/D+yYTSOpBaOwZ1G1rWP7TV5cv5Bm0sO82lFFXaQkLzdTXtGRVbo+
A/L8V6rXcdubRvUVILI9dELnAtoj66upXl7NEd7EWKkz3+r7f5zaSfsdF2ztV+Ar
DBxXP03yBUNQWORcyT4w5y8GqAn8yuyEcg7VbEutwtHPcS25lGv7M8K2jI4muReA
mufOPn5RAgMBAAECggEALIx8hC3zeNjxUha9k750NvoYij7mJimtRGGir27H7T4f
DyvuLZHDfdqXamYED1HdDesTW71zXW2VKx2B79dz5m+6Ih5mn/g3GKTjzHGTMRgo
67LpLFUoX5ekXpoH/XATgtEO35zsGpkyTjUZSm+S4oNtuMUWb1367jQ9USBhHVsT
m5uofBRBywtlveamZFH6tstZ+29SCr61wxPnPl9r2P9puEBqhR45Ndp9xJpCd6Yn
ZAp7vYmZeQQTPFN2Yn9ZIVEccpjl11FpGTK3a5H8WtBgvr4R9IaJJV5Ih37bPiUb
ujTgtEpxnq3iOWr5XRV9vMHHY2apbp9Cd8Wz5XgohwKBgQD7FAsl51QkKn0sElef
xckWXtk5N5TOu2ERMC4UOQ4uVW2lzhhNBvzomknwZBd39RifDM2he9WvgPr162iP
CXHdaVZ0J6QKsDJ5rdOuf2MfdXjN0u3cCejrVSiGbbzsN050Gr0niloFVgoy2rYI
Z+b3f9X6HmckrvZFYl4cuPaUYwKBgQDqLvqvH9fVvTYrYaOLbPv6aqMzbnb1Ebvl
1BfHiWdO4lEq+8BjfZC5aeUztN/Sey4Oxcr/Ju+TIZ8q/iNss8Ih6KJKS5G5icLC
kEaf9skpXXgY06sKhu0jiwxZCBlzr3eJ8BLVsCrbRRehNy/Bo4GYZ8KtomLMvQ5p
X45AzbmeuwKBgD/t75S8HRmEVBDXrsX4x2XRyr+d3l7xKRsGSIVPrcOwbtXL7zYV
tGnJd1AlPDCIELfWu7kFXfhs//mD8kCRaBO3UZML0OID0SZYU1DYELYe5B6MOZJQ
V6UsLsBjyrnerzQy5rzdpmQ7bydZtwXW5uFYBHTGLv8RKZWrIUlw8x//AoGAYhZP
Va6mvpXD7KO21p1NZXPo64/nL3rAEuGlHCSHKtlMWg6cZI+hYKfkIqYt4YFKp1Fd
V0W9rwi0HFPaDpu0QnOoFipU3TvAYbIAgtvhIfxOY0e1KnGdPfftshTcZEIodZQi
r3JcYP8tiI8O57JOg8FiH0wWyd6d/LDTan1AtCUCgYEAlS58uVuf9ylwd30hdPpX
u8O4h4uEVaiKgrRlfkMAk1DlswuhNd7b6RtWEQ18tBGUAhtm210owNCQltYrhr/n
F0SE6Y0jTWrT300t7+CgKgMzKAvQCzOIBakn5GApNIy8opJ2xCuCWTXIL89dfTVK
J1QeLBBou7ZZa5zALm62mv8=
-----END PRIVATE KEY-----)";

constexpr char AuthorityCertificate[] = R"(-----BEGIN CERTIFICATE-----
MIIBSzCB8qADAgECAgkA+yeZEntfclswCgYIKoZIzj0EAwIwGDEWMBQGA1UEAwwN
YW55cHM1LXRscy1jYTAgFw0yNjEwMjkwNTA4MjJaGA8yMTI2MTAwNTA1MDgyMlow
GDEWMBQGA1UEAwwNYW55cHM1LXRscy1jYTBZMBMGByqGSM49AgEGCCqGSM49AwEH
A0IABH5lltRFsaSEckzx4oQMRtvtvL2jNncTf9KIJTG7a8n99e/IMjKKISh6rBQa
SxgklulgQMZxQotq9MP20zMT7ZujIzAhMA8GA1UdEwEB/wQFMAMBAf8wDgYDVR0P
AQH/BAQDAgEGMAoGCCqGSM49BAMCA0gAMEUCIQDSkm3/JdjK+t7lzIvuzi8lMt8p
R84k3vYpNRD37Ms1CgIgWbON2vkNINUIjObfDnUTW8LSZnT8ClyFQQfAxJYsSmc=
-----END CERTIFICATE-----
)";

constexpr char LeafCertificate[] = R"(-----BEGIN CERTIFICATE-----
MIIBdjCCARygAwIBAgIJAPE6XW11VVeUMAoGCCqGSM49BAMCMBgxFjAUBgNVBAMM
DWFueXBzNS10bHMtY2EwIBcNMjYxMDI5MDUwODIyWhgPMjEyNjEwMDUwNTA4MjJa
MBoxGDAWBgNVBAMMD2FueXBzNS10bHMudGVzdDBZMBMGByqGSM49AgEGCCqGSM49
AwEHA0IABNoHzdJmWfxuAnt7TImT6DimMSxb78GN+btchs7/b+tGBYqSVNR+iXkG
I7bBFPMOktqUAQWueB90h53EYm3JcfqjSzBJMBoGA1UdEQQTMBGCD2FueXBzNS10
bHMudGVzdDAJBgNVHRMEAjAAMAsGA1UdDwQEAwIHgDATBgNVHSUEDDAKBggrBgEF
BQcDATAKBggqhkjOPQQDAgNIADBFAiA9XoJZ6v8EHYmF7r59EcboF438GgXi2HGV
M0IyT1uwZwIhAP15hsx0mdaaeJfNqukvhrqNxU3d7A1k4sy+AmBnlPE0
-----END CERTIFICATE-----
)";

constexpr char LeafKey[] = R"(-----BEGIN PRIVATE KEY-----
MIGHAgEAMBMGByqGSM49AgEGCCqGSM49AwEHBG0wawIBAQQgyWPEZXwkuL1pUq+5
8OSHWs76jvrheLi1HAqxwpX7qi6hRANCAATaB83SZln8bgJ7e0yJk+g4pjEsW+/B
jfm7XIbO/2/rRgWKklTUfol5BiO2wRTzDpLalAEFrngfdIedxGJtyXH6
-----END PRIVATE KEY-----
)";

constexpr char Host[] = "anyps5-tls.test";
constexpr int GuestSocketLevel = 0xffff;
constexpr int GuestNonBlocking = 0x1200;
constexpr int GuestLingerOption = 0x80;
constexpr int GuestSendBuffer = 0x1001;
constexpr int GuestReceiveBuffer = 0x1002;
constexpr int WaitRounds = 5000;
using Clock = std::chrono::steady_clock;
constexpr auto WaitTimeout = std::chrono::seconds(8);
constexpr std::size_t RecordLimit = 16384;
constexpr int CtrlMode = 33;
constexpr int CtrlSetMaxSendFragment = 52;
constexpr int CtrlClearMode = 78;
constexpr int CtrlSetTlsExtHostName = 55;
constexpr unsigned int ErrorLibraryMask = 0xff;

std::mutex heapMutex;
std::set<void*> live;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL SSL I/O check failed at line %u\n", location.line());
    std::abort();
}

void Require(bool condition, const char* message, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL SSL I/O check failed at line %u: %s\n", location.line(), message);
    std::abort();
}

void* APS5_VABI Allocate(std::size_t size) {
    void* pointer = std::malloc(size);
    if (pointer) {
        std::lock_guard<std::mutex> lock(heapMutex);
        live.insert(pointer);
    }
    return pointer;
}

void APS5_VABI Release(void* pointer) {
    if (!pointer) return;
    {
        std::lock_guard<std::mutex> lock(heapMutex);
        Require(live.erase(pointer) == 1);
    }
    std::free(pointer);
}

void* APS5_VABI AllocateZeroed(std::size_t count, std::size_t size) {
    void* pointer = std::calloc(count, size);
    if (pointer) {
        std::lock_guard<std::mutex> lock(heapMutex);
        live.insert(pointer);
    }
    return pointer;
}

void* APS5_VABI Reallocate(void* pointer, std::size_t size) {
    if (pointer) {
        std::lock_guard<std::mutex> lock(heapMutex);
        Require(live.erase(pointer) == 1);
    }
    void* moved = std::realloc(pointer, size);
    if (moved) {
        std::lock_guard<std::mutex> lock(heapMutex);
        live.insert(moved);
    }
    return moved;
}

void* APS5_VABI Align(std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned allocation"); }
void* APS5_VABI Realign(void*, std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned reallocation"); }
int APS5_VABI PosixAlign(void**, std::size_t, std::size_t) { throw std::runtime_error("unexpected posix_memalign"); }

void InitializeHeap() {
    void* const api[10]{reinterpret_cast<void*>(Allocate), reinterpret_cast<void*>(Release), reinterpret_cast<void*>(AllocateZeroed), reinterpret_cast<void*>(Reallocate),
        reinterpret_cast<void*>(Align), reinterpret_cast<void*>(Realign), reinterpret_cast<void*>(PosixAlign)};
    ApplicationHeapRegister_nid_no_patch(api);
}

template <typename TTest>
void Run(TTest test) {
    const std::set<void*> before = live;
    const std::size_t connections = LibreSslConnectionCount_nid_no_patch();
    ERR_clear_error_nid_postfix();
    test();
    Require(live == before);
    Require(LibreSslConnectionCount_nid_no_patch() == connections);
}

template <typename TAction>
void RequireThrows(TAction action, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const std::runtime_error&) {
        return;
    } catch (const std::invalid_argument&) {
        return;
    }
    Require(false, location);
}

template <typename TAction>
void RequireFault(TAction action, const char* function, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const std::runtime_error& error) {
        const std::string message = error.what();
        Require(message.starts_with(function) && message.find("faults on") != std::string::npos, location);
        return;
    }
    Require(false, location);
}

template <typename TAction>
void RequireUnmodelled(TAction action, const char* what, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const std::runtime_error& error) {
        Require(std::string(error.what()).find(what) != std::string::npos, location);
        return;
    }
    Require(false, location);
}

std::atomic<int> bioCallbackCalls{0};

std::int64_t APS5_VABI CountBioCallback(LibreSsl::Bio*, int, const char*, int, std::int64_t, std::int64_t result) {
    ++bioCallbackCalls;
    return result;
}

unsigned int Library(std::uint64_t code) { return static_cast<unsigned int>(code >> 24) & ErrorLibraryMask; }
unsigned int Function(std::uint64_t code) { return static_cast<unsigned int>(code >> 12) & 0xfff; }
unsigned int Reason(std::uint64_t code) { return static_cast<unsigned int>(code) & 0xfff; }

void RequireQueuedError(unsigned int function, unsigned int reason, std::source_location location = std::source_location::current()) {
    const std::uint64_t code = ERR_get_error_nid_postfix();
    Require(code != 0 && Library(code) == 20 && Function(code) == function && Reason(code) == reason, location);
    Require(ERR_get_error_nid_postfix() == 0, location);
}

int WouldBlockCode() {
#ifdef _WIN32
    return GuestSockets::GuestErrorFromHost(WSAEWOULDBLOCK);
#else
    return GuestSockets::GuestErrorFromHost(EAGAIN);
#endif
}

int ResetCode() {
#ifdef _WIN32
    return GuestSockets::GuestErrorFromHost(WSAECONNRESET);
#else
    return GuestSockets::GuestErrorFromHost(ECONNRESET);
#endif
}

void Settle() { std::this_thread::sleep_for(std::chrono::milliseconds(2)); }

template <typename TCall>
EngineResult Retry(TCall call) {
    const auto deadline = Clock::now() + WaitTimeout;
    for (int round = 0; round < WaitRounds && Clock::now() < deadline; ++round) {
        const EngineResult result = call();
        if (result != EngineResult::WantRead && result != EngineResult::WantWrite) return result;
        Settle();
    }
    Require(false, "TLS engine retry timed out");
    return EngineResult::Ssl;
}

template <typename TStep>
void RetryUntil(TStep step, const char* message, std::source_location location = std::source_location::current()) {
    const auto deadline = Clock::now() + WaitTimeout;
    for (int round = 0; round < WaitRounds && Clock::now() < deadline; ++round) {
        if (step()) return;
        Settle();
    }
    Require(false, message, location);
}

EngineResult Handshake(Tls& tls) {
    return Retry([&] { return tls.Handshake(); });
}

std::vector<std::uint8_t> Pattern(std::size_t size, std::uint32_t seed) {
    std::vector<std::uint8_t> data(size);
    std::uint32_t state = seed;
    for (auto& byte : data) {
        state = state * 1664525u + 1013904223u;
        byte = static_cast<std::uint8_t>(state >> 24);
    }
    return data;
}

void WriteAll(Tls& tls, const void* data, std::size_t size) {
    std::size_t transferred = 0;
    Require(Retry([&] { return tls.Write(data, size, transferred); }) == EngineResult::Done);
    Require(transferred == size);
}

void ReadExact(Tls& tls, std::uint8_t* out, std::size_t size) {
    std::size_t total = 0;
    while (total < size) {
        std::size_t transferred = 0;
        Require(Retry([&] { return tls.Read(out + total, size - total, transferred, false); }) == EngineResult::Done);
        Require(transferred > 0 && transferred <= RecordLimit && transferred <= size - total);
        total += transferred;
    }
}

std::array<std::uint8_t, 16> Loopback(std::uint16_t port) {
    return {16, 2, static_cast<std::uint8_t>(port >> 8), static_cast<std::uint8_t>(port), 127, 0, 0, 1};
}

struct Listener {
    int fd = -1;
    std::uint16_t port = 0;

    explicit Listener(int receiveBuffer = 0) {
        fd = socket_nid_postfix(2, 1, 6);
        Require(fd >= 0);
        if (receiveBuffer > 0)
            Require(setsockopt_nid_postfix(fd, GuestSocketLevel, GuestReceiveBuffer, &receiveBuffer, sizeof(receiveBuffer)) == 0);
        const auto any = Loopback(0);
        Require(bind_nid_postfix(fd, any.data(), static_cast<std::uint32_t>(any.size())) == 0);
        Require(listen_nid_postfix(fd, 4) == 0);
        std::array<std::uint8_t, 16> bound{};
        std::uint32_t length = static_cast<std::uint32_t>(bound.size());
        Require(getsockname_nid_postfix(fd, bound.data(), &length) == 0 && length == bound.size());
        port = static_cast<std::uint16_t>((bound[2] << 8) | bound[3]);
        Require(port != 0);
    }

    ~Listener() { close_nid_postfix(fd); }
};

int ConnectTo(std::uint16_t port, int sendBuffer = 0) {
    const int fd = socket_nid_postfix(2, 1, 6);
    Require(fd >= 0);
    if (sendBuffer > 0)
        Require(setsockopt_nid_postfix(fd, GuestSocketLevel, GuestSendBuffer, &sendBuffer, sizeof(sendBuffer)) == 0);
    const auto address = Loopback(port);
    Require(connect_nid_postfix(fd, address.data(), static_cast<std::uint32_t>(address.size())) == 0);
    return fd;
}

void MakeNonBlocking(int fd) {
    const int enabled = 1;
    Require(setsockopt_nid_postfix(fd, GuestSocketLevel, GuestNonBlocking, &enabled, sizeof(enabled)) == 0);
}

void ResetOnClose(int fd) {
    struct Linger {
        std::int32_t enabled;
        std::int32_t seconds;
    } linger{1, 0};
    Require(setsockopt_nid_postfix(fd, GuestSocketLevel, GuestLingerOption, &linger, sizeof(linger)) == 0);
}

using FakeSocketSupport::FakeDescriptor;
using FakeSocketSupport::GuestReceiveTimeout;
using FakeSocketSupport::GuestSendTimeout;
using FakeSocketSupport::InstallFake;
using FakeSocketSupport::RemoveFake;
using FakeSocketSupport::SetSocketTimeout;

constexpr int GuestInterruptedCode = 4;
constexpr int GuestBadDescriptorCode = 9;

long ElapsedMilliseconds(Clock::time_point since) {
    return static_cast<long>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - since).count());
}

struct Gate {
    std::atomic<bool> open{false};

    void Open() { open = true; }

    void Wait() const {
        const auto deadline = Clock::now() + WaitTimeout;
        for (int round = 0; round < WaitRounds && !open && Clock::now() < deadline; ++round) Settle();
        Require(open, "gate wait timed out");
    }
};

struct Asn1Type {
    std::int32_t type;
    std::int32_t padding;
    const void* value;
};

struct X509Algor {
    const LibreSslAsn1Object* algorithm;
    const Asn1Type* parameter;
};

struct DerElement {
    unsigned char tag;
    std::vector<unsigned char> bytes;
    std::vector<unsigned char> content;
};

DerElement ParseElement(const unsigned char* bytes, std::size_t offset, std::size_t end, const char* message) {
    Require(end - offset >= 2, message);
    std::size_t header = 2;
    std::size_t length = bytes[offset + 1];
    if ((length & 0x80) != 0) {
        const std::size_t count = length & 0x7f;
        Require(count == 2 && end - offset >= 4, message);
        length = (static_cast<std::size_t>(bytes[offset + 2]) << 8) | bytes[offset + 3];
        header = 4;
    }
    Require(header + length <= end - offset, message);
    DerElement element;
    element.tag = bytes[offset];
    element.bytes.assign(bytes + offset, bytes + offset + header + length);
    element.content.assign(bytes + offset + header, bytes + offset + header + length);
    return element;
}

struct IdentityFixture {
    LibreSslX509 x509 {};
    LibreSslX509CertInfo info {};
    X509Algor algor {};
    Asn1Type parameter {};
    LibreSslAsn1Object algorithm {};
    Asn1String signature {};
    std::vector<unsigned char> tbs;
    std::vector<unsigned char> oid;
    std::vector<unsigned char> signatureBytes;

    IdentityFixture() {
        const DerElement outer = ParseElement(ClientIdentityCertificateDer.data(), 0, ClientIdentityCertificateDer.size(),
            "the fixture certificate is one sequence");
        Require(outer.tag == 0x30 && outer.bytes.size() == ClientIdentityCertificateDer.size(),
            "the fixture certificate is one sequence");
        const DerElement tbsElement = ParseElement(outer.content.data(), 0, outer.content.size(), "the fixture TBSCertificate");
        const DerElement algorElement = ParseElement(outer.content.data(), tbsElement.bytes.size(), outer.content.size(),
            "the fixture signature algorithm");
        const DerElement sigElement = ParseElement(outer.content.data(), tbsElement.bytes.size() + algorElement.bytes.size(),
            outer.content.size(), "the fixture signature");
        Require(tbsElement.tag == 0x30, "the fixture TBSCertificate is a sequence");
        Require(algorElement.tag == 0x30, "the fixture signature algorithm is a sequence");
        Require(sigElement.tag == 0x03, "the fixture signature is a bit string");
        Require(tbsElement.bytes.size() + algorElement.bytes.size() + sigElement.bytes.size() == outer.content.size(),
            "the fixture certificate has only the three top-level elements");
        Require(!sigElement.content.empty() && sigElement.content[0] == 0x00, "the fixture signature has no unused bits");
        const DerElement oidElement = ParseElement(algorElement.content.data(), 0, algorElement.content.size(),
            "the fixture algorithm object");
        const DerElement nullParameter = ParseElement(algorElement.content.data(), oidElement.bytes.size(),
            algorElement.content.size(), "the fixture algorithm parameter");
        Require(oidElement.tag == 0x06 && nullParameter.tag == 0x05 && nullParameter.content.empty(),
            "the fixture algorithm identifier is an object with a null parameter");
        Require(oidElement.content.size() == 9, "the fixture signature algorithm object is SHA-256 with RSA");

        tbs = tbsElement.bytes;
        oid = oidElement.content;
        signatureBytes.assign(sigElement.content.begin() + 1, sigElement.content.end());
        info.enc.enc = tbs.data();
        info.enc.len = static_cast<std::int64_t>(tbs.size());
        algorithm.length = static_cast<std::int32_t>(oid.size());
        algorithm.data = oid.data();
        parameter.type = 5;
        algor.algorithm = &algorithm;
        algor.parameter = &parameter;
        signature.length = static_cast<std::int32_t>(signatureBytes.size());
        signature.type = 3;
        signature.data = signatureBytes.data();
        x509.certificateInfo = &info;
        x509.signatureAlgorithm = &algor;
        x509.signature = &signature;
        x509.valid = 1;
        x509.references = 2;
    }
};

void* LoadIdentityKey() {
    auto* bio = BIO_new_mem_buf_nid_postfix(ClientIdentityKey, static_cast<int>(std::strlen(ClientIdentityKey)));
    Require(bio != nullptr, "identity key BIO");
    void* key = PEM_read_bio_PrivateKey_nid_postfix(bio, nullptr, nullptr, nullptr);
    BIO_free_nid_postfix(bio);
    Require(key != nullptr, "identity key");
    return key;
}

struct Scenario {
    const char* certificate = SelfCertificate;
    const char* key = SelfKey;
    bool handshake = true;
    const char* clientTrust = nullptr;
    bool requireClientCertificate = false;
    std::function<void(Tls&, int)> server = [](Tls&, int) {};
    int serverReceiveBuffer = 0;
    int clientSendBuffer = 0;
};

void Serve(const Scenario& scenario, const std::function<void(int)>& client) {
    Listener listener(scenario.serverReceiveBuffer);
    std::atomic<bool> serverDone{false};
    std::thread serving([&] {
        try {
            const int fd = accept_nid_postfix(listener.fd, nullptr, nullptr);
            Require(fd >= 0);
            {
                Tls tls(true);
                tls.SetSocket(fd);
                tls.UseCertificate(reinterpret_cast<const unsigned char*>(scenario.certificate), std::strlen(scenario.certificate),
                    reinterpret_cast<const unsigned char*>(scenario.key), std::strlen(scenario.key));
                if (scenario.clientTrust)
                    tls.TrustCertificates(reinterpret_cast<const unsigned char*>(scenario.clientTrust), std::strlen(scenario.clientTrust));
                if (scenario.requireClientCertificate)
                    tls.SetVerifyMode(LibreSslTls::SslVerifyPeer | LibreSslTls::SslVerifyFailIfNoPeerCert);
                if (scenario.handshake) {
                    Require(Handshake(tls) == EngineResult::Done);
                    Require(tls.PeerServerName() == Host);
                }
                scenario.server(tls, fd);
            }
            close_nid_postfix(fd);
            serverDone = true;
        } catch (const std::exception& error) {
            std::fprintf(stderr, "LibreSSL SSL I/O server thread: %s\n", error.what());
            std::abort();
        }
    });
    const int fd = ConnectTo(listener.port, scenario.clientSendBuffer);
    client(fd);
    close_nid_postfix(fd);
    RetryUntil([&] { return serverDone.load(); }, "server thread timed out");
    serving.join();
}

struct Client {
    LibreSslCtx* ctx;
    LibreSslSsl* ssl;

    explicit Client(int fd, const LibreSslMethod* method = TLS_client_method_nid_postfix()) {
        ctx = SSL_CTX_new_nid_postfix(method);
        Require(ctx != nullptr);
        ssl = SSL_new_nid_postfix(ctx);
        Require(ssl != nullptr);
        Require(SSL_set_fd_nid_postfix(ssl, fd) == 1);
    }

    ~Client() {
        SSL_free_nid_postfix(ssl);
        SSL_CTX_free_nid_postfix(ctx);
    }

    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;

    void NameHost() {
        char name[sizeof(Host)];
        std::memcpy(name, Host, sizeof(Host));
        Require(SSL_ctrl_nid_postfix(ssl, CtrlSetTlsExtHostName, 0, name) == 1);
        std::memset(name, 0, sizeof(name));
    }

    void Connect() {
        NameHost();
        Require(SSL_connect_nid_postfix(ssl) == 1);
    }

    LibreSsl::Bio& Bio() { return *static_cast<LibreSsl::Bio*>(ssl->rbio); }
};

void WriteSsl(LibreSslSsl* ssl, const std::vector<std::uint8_t>& data) {
    Require(SSL_write_nid_postfix(ssl, data.data(), static_cast<int>(data.size())) == static_cast<int>(data.size()));
}

void ReadSsl(LibreSslSsl* ssl, std::uint8_t* out, std::size_t size) {
    std::size_t total = 0;
    while (total < size) {
        const int count = SSL_read_nid_postfix(ssl, out + total, static_cast<int>(size - total));
        Require(count > 0 && static_cast<std::size_t>(count) <= RecordLimit && static_cast<std::size_t>(count) <= size - total);
        total += static_cast<std::size_t>(count);
    }
}

void TestHandshakeRecordsVerifyResult() {
    Scenario scenario;
    scenario.server = [](Tls&, int) {};
    Serve(scenario, [](int fd) {
        Client client(fd);
        Require(SSL_get_verify_result_nid_postfix(client.ssl) == 0);
        Require(client.ssl->internal->state == (StateBefore | StateConnect) && client.ssl->internal->handshakeFunc == nullptr);
        client.Connect();
        Require(SSL_get_error_nid_postfix(client.ssl, 1) == SslErrorNone);
        Require(SSL_get_verify_result_nid_postfix(client.ssl) == VerifyErrorDepthZeroSelfSigned);
        Require(client.ssl->internal->state == StateOk && client.ssl->internal->rwstate == RwNothing);
        Require(client.ssl->internal->handshakeFunc != nullptr && client.ssl->server == 0);
        Require(SSL_get_shutdown_nid_postfix(client.ssl) == 0 && SSL_want_nid_postfix(client.ssl) == RwNothing);
        Require(ERR_peek_error_nid_postfix() == 0);
        Require(client.Bio().bytesRead > 0 && client.Bio().bytesWritten > 0);
        Require(client.Bio().flags == 0);
        Require(client.ssl->tlsextHostname != nullptr && std::strcmp(client.ssl->tlsextHostname, Host) == 0);
    });
}

void TestHandshakeRecordsHelloRandoms() {
    Tls unstarted(false);
    const LibreSslTls::HelloRandoms none{};
    Require(unstarted.Randoms().client == none.client && unstarted.Randoms().server == none.server);
    LibreSslTls::HelloRandoms serverView;
    Gate captured;
    Scenario scenario;
    scenario.server = [&](Tls& tls, int) {
        serverView = tls.Randoms();
        captured.Open();
    };
    Serve(scenario, [&](int fd) {
        Client client(fd);
        const auto* state = static_cast<const unsigned char*>(client.ssl->s3);
        const std::array<unsigned char, Ssl3Size> zero{};
        Require(std::memcmp(state, zero.data(), Ssl3InternalPointer) == 0, "SSL3 state starts empty");
        client.Connect();
        captured.Wait();
        const auto& clientRandom = serverView.client;
        const auto& serverRandom = serverView.server;
        Require(std::memcmp(state + Ssl3ClientRandom, clientRandom.data(), clientRandom.size()) == 0, "client random at offset 40");
        Require(std::memcmp(state + Ssl3ServerRandom, serverRandom.data(), serverRandom.size()) == 0, "server random at offset 8");
        Require(std::memcmp(clientRandom.data(), zero.data(), clientRandom.size()) != 0, "client random is set");
        Require(std::memcmp(serverRandom.data(), zero.data(), serverRandom.size()) != 0, "server random is set");
        Require(clientRandom != serverRandom, "the randoms differ");
        Require(std::memcmp(state, zero.data(), Ssl3ServerRandom) == 0, "flags stay clear");
        Require(std::memcmp(state + Ssl3ClientRandom + clientRandom.size(), zero.data(),
                            Ssl3InternalPointer - Ssl3ClientRandom - clientRandom.size()) == 0, "the rest of SSL3 state stays clear");
    });
}

void TestChainShapes() {
    Scenario withAuthority;
    const std::string chain = std::string(LeafCertificate) + AuthorityCertificate;
    withAuthority.certificate = chain.c_str();
    withAuthority.key = LeafKey;
    Serve(withAuthority, [](int fd) {
        Client client(fd);
        client.Connect();
        Require(SSL_get_verify_result_nid_postfix(client.ssl) == VerifyErrorSelfSignedInChain);
    });
    Scenario leafOnly;
    leafOnly.certificate = LeafCertificate;
    leafOnly.key = LeafKey;
    Serve(leafOnly, [](int fd) {
        Client client(fd);
        client.Connect();
        Require(SSL_get_verify_result_nid_postfix(client.ssl) == VerifyErrorUnableToGetIssuerLocally);
    });
}

void TestEchoBothWays() {
    const auto payload = Pattern(65536, 7);
    const auto reply = Pattern(65536, 11);
    Scenario scenario;
    scenario.server = [&](Tls& tls, int) {
        std::vector<std::uint8_t> received(payload.size());
        ReadExact(tls, received.data(), received.size());
        Require(received == payload);
        WriteAll(tls, reply.data(), reply.size());
    };
    Serve(scenario, [&](int fd) {
        Client client(fd);
        client.Connect();
        const std::uint64_t written = client.Bio().bytesWritten;
        WriteSsl(client.ssl, payload);
        Require(client.Bio().bytesWritten >= written + payload.size());
        std::vector<std::uint8_t> received(reply.size());
        ReadSsl(client.ssl, received.data(), received.size());
        Require(received == reply);
        Require(SSL_pending_nid_postfix(client.ssl) == 0);
        Require(SSL_get_error_nid_postfix(client.ssl, 1) == SslErrorNone);
        std::uint8_t byte = 0;
        Require(SSL_read_nid_postfix(client.ssl, &byte, -1) == -1);
        RequireQueuedError(76, ErrorInternalError);
        Require(SSL_write_nid_postfix(client.ssl, &byte, -1) == -1);
        RequireQueuedError(76, ErrorInternalError);
    });
}

void TestHandshakeOverNewSocketBio() {
    const auto payload = Pattern(4096, 13);
    Scenario scenario;
    scenario.server = [&](Tls& tls, int) {
        std::vector<std::uint8_t> received(payload.size());
        ReadExact(tls, received.data(), received.size());
        WriteAll(tls, received.data(), received.size());
    };
    Serve(scenario, [&](int fd) {
        Client client(fd);
        auto* bio = BIO_new_socket_nid_postfix(fd, 0);
        Require(bio != nullptr);
        SSL_set_bio_nid_postfix(client.ssl, bio, bio);
        Require(SSL_get_fd_nid_postfix(client.ssl) == fd);
        client.Connect();
        bioCallbackCalls = 0;
        bio->callback = CountBioCallback;
        RequireUnmodelled([&] { SSL_write_nid_postfix(client.ssl, "x", 1); }, "a BIO callback is set");
        bio->callback = nullptr;
        Require(bioCallbackCalls == 0);
        WriteSsl(client.ssl, payload);
        std::vector<std::uint8_t> received(payload.size());
        ReadSsl(client.ssl, received.data(), received.size());
        Require(received == payload && &client.Bio() == bio);
    });
}

void TestBioCallbackStopsBeforeTransport() {
    Listener listener;
    const int fd = ConnectTo(listener.port);
    const int peer = accept_nid_postfix(listener.fd, nullptr, nullptr);
    Require(peer >= 0);
    MakeNonBlocking(fd);
    MakeNonBlocking(peer);
    bioCallbackCalls = 0;
    {
        Client client(fd);
        client.NameHost();
        client.Bio().callback = CountBioCallback;
        RequireUnmodelled([&] { SSL_connect_nid_postfix(client.ssl); }, "a BIO callback is set");
        client.Bio().callback = nullptr;
        auto* bio = BIO_new_socket_nid_postfix(fd, 0);
        Require(bio != nullptr);
        bio->callback = CountBioCallback;
        SSL_set_bio_nid_postfix(client.ssl, bio, bio);
        Require(SSL_get_fd_nid_postfix(client.ssl) == fd);
        RequireUnmodelled([&] { SSL_connect_nid_postfix(client.ssl); }, "a BIO callback is set");
        bio->callback = nullptr;
    }
    Require(bioCallbackCalls == 0);
    std::uint8_t byte = 0;
    Require(recv_nid_postfix(peer, &byte, 1, 0) == -1 && *__error_nid_postfix() == WouldBlockCode(), "no byte reached the peer");
    close_nid_postfix(peer);
    close_nid_postfix(fd);
}

void TestFilterBioStopsBeforeTransport() {
    constexpr int SetSsl = 109;
    Listener listener;
    const int fd = ConnectTo(listener.port);
    const int peer = accept_nid_postfix(listener.fd, nullptr, nullptr);
    Require(peer >= 0);
    MakeNonBlocking(fd);
    MakeNonBlocking(peer);
    for (const bool newSocketBio : {false, true}) {
        Client inner(fd);
        if (newSocketBio) {
            auto* bio = BIO_new_socket_nid_postfix(fd, 0);
            Require(bio != nullptr);
            SSL_set_bio_nid_postfix(inner.ssl, bio, bio);
        }
        auto* filter = BIO_new_nid_postfix(BIO_f_ssl_nid_postfix());
        Require(filter != nullptr);
        Require(BIO_ctrl_nid_postfix(filter, SetSsl, 0, inner.ssl) == 1 && filter->next == inner.ssl->rbio);
        Client outer(fd);
        SSL_set_bio_nid_postfix(outer.ssl, filter, filter);
        outer.NameHost();
        Require(SSL_get_fd_nid_postfix(outer.ssl) == fd);
        RequireUnmodelled([&] { SSL_connect_nid_postfix(outer.ssl); }, "a filter BIO is in front of the socket");
    }
    std::uint8_t byte = 0;
    Require(recv_nid_postfix(peer, &byte, 1, 0) == -1 && *__error_nid_postfix() == WouldBlockCode(), "no byte reached the peer");
    close_nid_postfix(peer);
    close_nid_postfix(fd);
}

void TestPeekPendingAndPartialRead() {
    const auto data = Pattern(100, 3);
    Scenario scenario;
    scenario.server = [&](Tls& tls, int) {
        WriteAll(tls, data.data(), data.size());
        std::uint8_t byte = 0;
        std::size_t transferred = 0;
        Require(Retry([&] { return tls.Read(&byte, 1, transferred, false); }) == EngineResult::Done);
    };
    Serve(scenario, [&](int fd) {
        Client client(fd);
        client.Connect();
        std::vector<std::uint8_t> peeked(16);
        Require(SSL_peek_nid_postfix(client.ssl, peeked.data(), 16) == 16);
        Require(std::equal(peeked.begin(), peeked.end(), data.begin()));
        Require(SSL_pending_nid_postfix(client.ssl) == 100);
        std::vector<std::uint8_t> wide(200);
        Require(SSL_peek_nid_postfix(client.ssl, wide.data(), 200) == 100);
        Require(std::equal(data.begin(), data.end(), wide.begin()));
        std::vector<std::uint8_t> head(16);
        Require(SSL_read_nid_postfix(client.ssl, head.data(), 16) == 16);
        Require(head == peeked);
        Require(SSL_pending_nid_postfix(client.ssl) == 84);
        Require(SSL_read_nid_postfix(client.ssl, head.data(), 0) == 0);
        Require(SSL_get_error_nid_postfix(client.ssl, 0) == SslErrorSyscall);
        Require(SSL_pending_nid_postfix(client.ssl) == 84);
        std::vector<std::uint8_t> tail(84);
        Require(SSL_read_nid_postfix(client.ssl, tail.data(), 84) == 84);
        Require(std::equal(tail.begin(), tail.end(), data.begin() + 16));
        Require(SSL_pending_nid_postfix(client.ssl) == 0);
        const std::uint8_t byte = 1;
        Require(SSL_write_nid_postfix(client.ssl, &byte, 0) == 0);
        Require(SSL_get_error_nid_postfix(client.ssl, 0) == SslErrorSyscall);
        Require(SSL_write_nid_postfix(client.ssl, &byte, 1) == 1);
    });
}

void TestNonBlockingHandshakeAndRead() {
    const auto data = Pattern(32, 5);
    Gate waited;
    Gate gate;
    Scenario scenario;
    scenario.handshake = false;
    scenario.server = [&](Tls& tls, int) {
        waited.Wait();
        Require(Handshake(tls) == EngineResult::Done);
        Require(tls.PeerServerName() == Host);
        gate.Wait();
        WriteAll(tls, data.data(), data.size());
        std::uint8_t byte = 0;
        std::size_t transferred = 0;
        Require(Retry([&] { return tls.Read(&byte, 1, transferred, false); }) == EngineResult::Done);
    };
    Serve(scenario, [&](int fd) {
        MakeNonBlocking(fd);
        Client client(fd);
        client.NameHost();
        int waits = 0;
        for (int round = 0;; ++round) {
            Require(round < WaitRounds);
            const int result = SSL_connect_nid_postfix(client.ssl);
            if (result == 1) break;
            Require(result == -1);
            const int error = SSL_get_error_nid_postfix(client.ssl, result);
            Require(error == SslErrorWantRead || error == SslErrorWantWrite);
            Require(SSL_want_nid_postfix(client.ssl) == (error == SslErrorWantRead ? RwReading : RwWriting));
            Require((client.Bio().flags & BioFlagShouldRetry) != 0);
            Require(client.ssl->internal->state != StateOk && (client.ssl->internal->state & StateInit) != 0);
            if (++waits == 1) waited.Open();
            Settle();
        }
        Require(waits > 0);
        Require(SSL_get_verify_result_nid_postfix(client.ssl) == VerifyErrorDepthZeroSelfSigned);
        std::uint8_t buffer[64];
        const int result = SSL_read_nid_postfix(client.ssl, buffer, sizeof(buffer));
        Require(result == -1);
        Require(SSL_get_error_nid_postfix(client.ssl, result) == SslErrorWantRead);
        Require(SSL_want_nid_postfix(client.ssl) == RwReading && (client.Bio().flags & (BioFlagRead | BioFlagShouldRetry)) == (BioFlagRead | BioFlagShouldRetry));
        Require(*__error_nid_postfix() == WouldBlockCode());
        Require(ERR_peek_error_nid_postfix() == 0);
        gate.Open();
        int count = -1;
        for (int round = 0; round < WaitRounds && count < 0; ++round) {
            count = SSL_read_nid_postfix(client.ssl, buffer, sizeof(buffer));
            if (count < 0) {
                Require(SSL_get_error_nid_postfix(client.ssl, count) == SslErrorWantRead);
                Settle();
            }
        }
        Require(count == static_cast<int>(data.size()) && std::equal(data.begin(), data.end(), buffer));
        Require(SSL_want_nid_postfix(client.ssl) == RwNothing && client.Bio().flags == 0);
        const std::uint8_t byte = 1;
        Require(SSL_write_nid_postfix(client.ssl, &byte, 1) == 1);
    });
}

void FillSendBuffer(Client& client, const std::vector<std::uint8_t>& chunk, std::size_t& total) {
    for (int round = 0; round < 4096; ++round) {
        const int result = SSL_write_nid_postfix(client.ssl, chunk.data(), static_cast<int>(chunk.size()));
        if (result > 0) {
            Require(result == static_cast<int>(chunk.size()));
            total += chunk.size();
            continue;
        }
        Require(result == -1);
        Require(SSL_get_error_nid_postfix(client.ssl, result) == SslErrorWantWrite);
        Require(SSL_want_nid_postfix(client.ssl) == RwWriting && (client.Bio().flags & (BioFlagWrite | BioFlagShouldRetry)) == (BioFlagWrite | BioFlagShouldRetry));
        return;
    }
    Require(false);
}

void DrainUntilClose(Tls& tls, std::atomic<std::uint64_t>& received) {
    std::vector<std::uint8_t> buffer(RecordLimit);
    for (;;) {
        std::size_t transferred = 0;
        const EngineResult result = Retry([&] { return tls.Read(buffer.data(), buffer.size(), transferred, false); });
        if (result == EngineResult::ZeroReturn) break;
        Require(result == EngineResult::Done);
        received += transferred;
    }
}

void FinishWrites(Client& client) {
    int result = -1;
    for (int round = 0; round < WaitRounds && result != 1; ++round) {
        result = SSL_shutdown_nid_postfix(client.ssl);
        Require(result >= -1 && result <= 1);
        if (result != 1) Settle();
    }
    Require(result == 1);
}

void TestWantWriteRetryRules() {
    const auto chunk = Pattern(65536, 9);
    for (const bool moving : {false, true}) {
        Gate gate;
        std::atomic<std::uint64_t> received{0};
        std::size_t total = 0;
        Scenario scenario;
        scenario.server = [&](Tls& tls, int) {
            gate.Wait();
            DrainUntilClose(tls, received);
            bool complete = false;
            Require(Retry([&] { return tls.Shutdown(complete); }) == EngineResult::Done);
        };
        Serve(scenario, [&](int fd) {
            MakeNonBlocking(fd);
            Client client(fd);
            client.NameHost();
            for (int round = 0; SSL_connect_nid_postfix(client.ssl) != 1; ++round) {
                Require(round < WaitRounds);
                Settle();
            }
            if (moving) Require(SSL_ctrl_nid_postfix(client.ssl, CtrlMode, 2, nullptr) == 2);
            FillSendBuffer(client, chunk, total);
            auto moved = chunk;
            const int elsewhere = SSL_write_nid_postfix(client.ssl, moved.data(), static_cast<int>(moved.size()));
            if (moving) {
                Require(elsewhere == -1 && SSL_get_error_nid_postfix(client.ssl, elsewhere) == SslErrorWantWrite);
            } else {
                Require(elsewhere == -1 && SSL_get_error_nid_postfix(client.ssl, elsewhere) == SslErrorSsl);
                RequireQueuedError(76, ReasonBadWriteRetry);
            }
            const int shorter = SSL_write_nid_postfix(client.ssl, chunk.data(), 10);
            Require(shorter == -1 && SSL_get_error_nid_postfix(client.ssl, shorter) == SslErrorSsl);
            RequireQueuedError(76, ReasonBadWriteRetry);
            gate.Open();
            const std::vector<std::uint8_t>& retry = moving ? moved : chunk;
            int result = -1;
            for (int round = 0; round < WaitRounds && result < 0; ++round) {
                result = SSL_write_nid_postfix(client.ssl, retry.data(), static_cast<int>(retry.size()));
                if (result < 0) {
                    Require(SSL_get_error_nid_postfix(client.ssl, result) == SslErrorWantWrite);
                    Settle();
                }
            }
            Require(result == static_cast<int>(chunk.size()));
            total += chunk.size();
            FinishWrites(client);
            Require(SSL_get_shutdown_nid_postfix(client.ssl) == (ShutdownSent | ShutdownReceived));
            const std::uint64_t sent = client.Bio().bytesWritten;
            Require(sent > total);
            gate.Open();
        });
        Require(received == total);
    }
}

void TestPartialWriteMode() {
    const auto data = Pattern(40000, 13);
    std::atomic<std::uint64_t> received{0};
    Scenario scenario;
    scenario.server = [&](Tls& tls, int) {
        DrainUntilClose(tls, received);
        bool complete = false;
        Require(Retry([&] { return tls.Shutdown(complete); }) == EngineResult::Done);
    };
    Serve(scenario, [&](int fd) {
        Client client(fd);
        client.Connect();
        Require(SSL_ctrl_nid_postfix(client.ssl, CtrlMode, 1, nullptr) == 1);
        Require(SSL_write_nid_postfix(client.ssl, data.data(), static_cast<int>(data.size())) == 16384);
        Require(SSL_write_nid_postfix(client.ssl, data.data() + 16384, 100) == 100);
        Require(SSL_ctrl_nid_postfix(client.ssl, CtrlSetMaxSendFragment, 4096, nullptr) == 1);
        Require(SSL_write_nid_postfix(client.ssl, data.data(), static_cast<int>(data.size())) == 4096);
        Require(SSL_ctrl_nid_postfix(client.ssl, CtrlClearMode, 1, nullptr) == 0);
        Require(SSL_write_nid_postfix(client.ssl, data.data(), static_cast<int>(data.size())) == static_cast<int>(data.size()));
        Require(SSL_shutdown_nid_postfix(client.ssl) == 0);
        Require(SSL_shutdown_nid_postfix(client.ssl) == 1);
    });
    Require(received == 16384 + 100 + 4096 + 40000);
}

void TestPeerCloseNotify() {
    const auto data = Pattern(3, 21);
    Scenario scenario;
    scenario.server = [&](Tls& tls, int) {
        WriteAll(tls, data.data(), data.size());
        bool complete = false;
        Require(Retry([&] { return tls.Shutdown(complete); }) == EngineResult::Done);
        Require(!complete);
    };
    Serve(scenario, [&](int fd) {
        Client client(fd);
        client.Connect();
        std::uint8_t buffer[16];
        Require(SSL_read_nid_postfix(client.ssl, buffer, sizeof(buffer)) == 3 && std::equal(data.begin(), data.end(), buffer));
        Require(SSL_get_shutdown_nid_postfix(client.ssl) == 0);
        Require(SSL_read_nid_postfix(client.ssl, buffer, sizeof(buffer)) == 0);
        Require(SSL_get_error_nid_postfix(client.ssl, 0) == SslErrorZeroReturn);
        Require(SSL_get_shutdown_nid_postfix(client.ssl) == ShutdownReceived);
        Require(SSL_read_nid_postfix(client.ssl, buffer, sizeof(buffer)) == 0);
        Require(SSL_get_error_nid_postfix(client.ssl, 0) == SslErrorZeroReturn);
        Require(SSL_peek_nid_postfix(client.ssl, buffer, sizeof(buffer)) == 0);
        Require(SSL_want_nid_postfix(client.ssl) == RwNothing);
    });
}

void TestShutdownSequence() {
    Scenario scenario;
    scenario.server = [&](Tls& tls, int) {
        std::uint8_t byte = 0;
        std::size_t transferred = 0;
        Require(Retry([&] { return tls.Read(&byte, 1, transferred, false); }) == EngineResult::ZeroReturn);
        bool complete = false;
        Require(Retry([&] { return tls.Shutdown(complete); }) == EngineResult::Done);
        Require(complete);
    };
    Serve(scenario, [&](int fd) {
        Client client(fd);
        client.Connect();
        Require(SSL_shutdown_nid_postfix(client.ssl) == 0);
        Require(SSL_get_shutdown_nid_postfix(client.ssl) == ShutdownSent);
        const std::uint8_t byte = 1;
        Require(SSL_write_nid_postfix(client.ssl, &byte, 1) == -1);
        Require(SSL_get_error_nid_postfix(client.ssl, -1) == SslErrorSsl);
        RequireQueuedError(76, ReasonProtocolIsShutdown);
        Require(SSL_shutdown_nid_postfix(client.ssl) == 1);
        Require(SSL_get_shutdown_nid_postfix(client.ssl) == (ShutdownSent | ShutdownReceived));
        std::uint8_t buffer[4];
        Require(SSL_read_nid_postfix(client.ssl, buffer, sizeof(buffer)) == 0);
        Require(SSL_get_error_nid_postfix(client.ssl, 0) == SslErrorZeroReturn);
    });
}

void TestQuietShutdown() {
    Scenario scenario;
    scenario.server = [](Tls& tls, int) {
        std::uint8_t byte = 0;
        std::size_t transferred = 0;
        Require(Retry([&] { return tls.Read(&byte, 1, transferred, false); }) == EngineResult::Syscall);
        Require(!tls.ReceivedShutdown());
    };
    Serve(scenario, [](int fd) {
        Client client(fd);
        client.Connect();
        Write<int>(client.ssl->internal, InternalQuietShutdown, 1);
        Require(SSL_shutdown_nid_postfix(client.ssl) == 1);
        Require(SSL_get_shutdown_nid_postfix(client.ssl) == (ShutdownSent | ShutdownReceived));
        std::uint8_t byte = 0;
        Require(SSL_write_nid_postfix(client.ssl, &byte, 1) == -1);
        RequireQueuedError(76, ReasonProtocolIsShutdown);
    });
}

void TestAbruptClose() {
    Scenario plain;
    Serve(plain, [](int fd) {
        Client client(fd);
        client.Connect();
        std::uint8_t buffer[8];
        Require(SSL_read_nid_postfix(client.ssl, buffer, sizeof(buffer)) == 0);
        Require(SSL_get_error_nid_postfix(client.ssl, 0) == SslErrorSyscall);
        Require(*__error_nid_postfix() == 0);
        Require(SSL_get_shutdown_nid_postfix(client.ssl) == 0);
        Require(SSL_want_nid_postfix(client.ssl) == RwReading && client.Bio().flags == 0);
    });
    Gate connected;
    Scenario reset;
    reset.server = [&](Tls&, int fd) {
        connected.Wait();
        ResetOnClose(fd);
    };
    Serve(reset, [&](int fd) {
        Client client(fd);
        client.Connect();
        connected.Open();
        std::uint8_t buffer[8];
        const int result = SSL_read_nid_postfix(client.ssl, buffer, sizeof(buffer));
        Require(result == -1);
        Require(SSL_get_error_nid_postfix(client.ssl, result) == SslErrorSyscall);
        Require(*__error_nid_postfix() == ResetCode());
        Require(SSL_get_shutdown_nid_postfix(client.ssl) == 0);
    });
}

void TestVerifyPeerRejectsUntrustedCertificate() {
    Scenario scenario;
    scenario.handshake = false;
    scenario.server = [](Tls& tls, int) { Require(Handshake(tls) != EngineResult::Done); };
    Serve(scenario, [](int fd) {
        Client client(fd);
        client.NameHost();
        SSL_set_verify_nid_postfix(client.ssl, 1, nullptr);
        Require(SSL_connect_nid_postfix(client.ssl) == -1);
        Require(SSL_get_error_nid_postfix(client.ssl, -1) == SslErrorSsl);
        RequireQueuedError(7, ReasonCertificateVerifyFailed);
        Require(SSL_get_verify_result_nid_postfix(client.ssl) == VerifyErrorDepthZeroSelfSigned);
        Require(client.ssl->internal->state == StateConnectCertB && SSL_want_nid_postfix(client.ssl) == RwNothing);
        Require(SSL_shutdown_nid_postfix(client.ssl) == 1);
    });
}

void TestUninitializedAndInvalidCalls() {
    LibreSslCtx* ctx = SSL_CTX_new_nid_postfix(TLS_client_method_nid_postfix());
    LibreSslSsl* ssl = SSL_new_nid_postfix(ctx);
    std::uint8_t buffer[8] = {};
    Require(SSL_read_nid_postfix(ssl, buffer, sizeof(buffer)) == -1);
    Require(SSL_get_error_nid_postfix(ssl, -1) == SslErrorSsl);
    RequireQueuedError(78, ReasonUninitialized);
    Require(SSL_peek_nid_postfix(ssl, buffer, sizeof(buffer)) == -1);
    RequireQueuedError(78, ReasonUninitialized);
    Require(SSL_write_nid_postfix(ssl, buffer, sizeof(buffer)) == -1);
    RequireQueuedError(78, ReasonUninitialized);
    Require(SSL_shutdown_nid_postfix(ssl) == -1);
    RequireQueuedError(78, ReasonUninitialized);
    Require(SSL_pending_nid_postfix(ssl) == 0);
    Require(SSL_get_error_nid_postfix(ssl, 1) == SslErrorNone);
    Require(SSL_get_error_nid_postfix(ssl, -1) == SslErrorSyscall);
    Require(SSL_get_error_nid_postfix(ssl, 0) == SslErrorSyscall);

    ssl->internal->rwstate = RwX509Lookup;
    Require(SSL_get_error_nid_postfix(ssl, -1) == SslErrorWantX509Lookup);
    ssl->internal->rwstate = RwNothing;
    LibreSsl::Bio bio{};
    void* const savedRead = ssl->rbio;
    void* const savedWrite = ssl->wbio;
    ssl->rbio = &bio;
    ssl->wbio = &bio;
    ssl->internal->rwstate = RwReading;
    bio.flags = BioFlagWrite;
    Require(SSL_get_error_nid_postfix(ssl, -1) == SslErrorWantWrite);
    bio.flags = BioFlagIoSpecial;
    bio.retryReason = BioRetryConnect;
    Require(SSL_get_error_nid_postfix(ssl, -1) == SslErrorWantConnect);
    bio.retryReason = BioRetryAccept;
    Require(SSL_get_error_nid_postfix(ssl, -1) == SslErrorWantAccept);
    bio.retryReason = 1;
    Require(SSL_get_error_nid_postfix(ssl, -1) == SslErrorSyscall);
    bio.flags = 0;
    ssl->internal->rwstate = RwWriting;
    Require(SSL_get_error_nid_postfix(ssl, -1) == SslErrorSyscall);
    bio.flags = BioFlagRead;
    Require(SSL_get_error_nid_postfix(ssl, -1) == SslErrorWantRead);
    bio.flags = BioFlagIoSpecial;
    bio.retryReason = BioRetryAccept;
    Require(SSL_get_error_nid_postfix(ssl, -1) == SslErrorWantAccept);
    bio.flags = BioFlagRead;
    Require(SSL_get_error_nid_postfix(ssl, 0) == SslErrorSyscall);
    Require(SSL_get_error_nid_postfix(ssl, 3) == SslErrorNone);
    ssl->rbio = nullptr;
    ssl->internal->rwstate = RwReading;
    RequireFault([&] { SSL_get_error_nid_postfix(ssl, -1); }, "SSL_get_error_nid_postfix");
    ssl->wbio = reinterpret_cast<void*>(std::uintptr_t{0x10});
    ssl->internal->rwstate = RwWriting;
    RequireFault([&] { SSL_get_error_nid_postfix(ssl, -1); }, "SSL_get_error_nid_postfix");
    ssl->internal->rwstate = RwNothing;
    ssl->rbio = savedRead;
    ssl->wbio = savedWrite;
    LibreSslSslInternal* const savedInternal = ssl->internal;
    ssl->internal = nullptr;
    RequireFault([&] { SSL_connect_nid_postfix(ssl); }, "SSL_connect_nid_postfix");
    RequireFault([&] { SSL_accept_nid_postfix(ssl); }, "SSL_accept_nid_postfix");
    RequireFault([&] { SSL_read_nid_postfix(ssl, buffer, 1); }, "SSL_read_nid_postfix");
    RequireFault([&] { SSL_peek_nid_postfix(ssl, buffer, 1); }, "SSL_peek_nid_postfix");
    RequireFault([&] { SSL_write_nid_postfix(ssl, buffer, 1); }, "SSL_write_nid_postfix");
    RequireFault([&] { SSL_shutdown_nid_postfix(ssl); }, "SSL_shutdown_nid_postfix");
    RequireFault([&] { SSL_get_error_nid_postfix(ssl, -1); }, "SSL_get_error_nid_postfix");
    ssl->internal = savedInternal;

    LibreSslPutError_nid_no_patch(ErrorLibrarySys, 1, 2);
    Require(SSL_get_error_nid_postfix(ssl, -1) == SslErrorSyscall);
    ERR_clear_error_nid_postfix();
    LibreSslPutError_nid_no_patch(ErrorLibrarySsl, 1, 2);
    Require(SSL_get_error_nid_postfix(ssl, 0) == SslErrorSsl);
    Require(SSL_get_error_nid_postfix(ssl, 1) == SslErrorNone);
    ERR_clear_error_nid_postfix();

    RequireFault([&] { SSL_connect_nid_postfix(nullptr); }, "SSL_connect_nid_postfix");
    RequireFault([&] { SSL_accept_nid_postfix(nullptr); }, "SSL_accept_nid_postfix");
    RequireFault([&] { SSL_read_nid_postfix(nullptr, buffer, 1); }, "SSL_read_nid_postfix");
    RequireFault([&] { SSL_peek_nid_postfix(nullptr, buffer, 1); }, "SSL_peek_nid_postfix");
    RequireFault([&] { SSL_write_nid_postfix(nullptr, buffer, 1); }, "SSL_write_nid_postfix");
    RequireFault([&] { SSL_shutdown_nid_postfix(nullptr); }, "SSL_shutdown_nid_postfix");
    RequireFault([&] { SSL_pending_nid_postfix(nullptr); }, "SSL_pending_nid_postfix");
    RequireFault([&] { SSL_pending_nid_postfix(reinterpret_cast<const LibreSslSsl*>(0x10)); }, "SSL_pending_nid_postfix");
    RequireFault([&] { SSL_get_error_nid_postfix(nullptr, 0); }, "SSL_get_error_nid_postfix");
    RequireFault([&] { SSL_get_error_nid_postfix(reinterpret_cast<const LibreSslSsl*>(0x10), 0); }, "SSL_get_error_nid_postfix");
    Require(SSL_get_error_nid_postfix(nullptr, 1) == SslErrorNone);
    RequireThrows([&] { SSL_ctrl_nid_postfix(nullptr, CtrlSetTlsExtHostName, 0, nullptr); });

    LibreSslCtx* serverContext = SSL_CTX_new_nid_postfix(SSLv23_server_method_nid_postfix());
    LibreSslSsl* serverSsl = SSL_new_nid_postfix(serverContext);
    Require(SSL_connect_nid_postfix(serverSsl) == 0);
    RequireQueuedError(78, ErrorShouldNotHaveBeenCalled);
    Require(serverSsl->server == 0 && serverSsl->internal->handshakeFunc != nullptr);
    Require(SSL_accept_nid_postfix(ssl) == 0);
    RequireQueuedError(80, ErrorShouldNotHaveBeenCalled);
    Require(ssl->server == 1 && ssl->internal->state == (StateAccept | StateBefore));
    SSL_free_nid_postfix(serverSsl);
    SSL_CTX_free_nid_postfix(serverContext);

    SSL_free_nid_postfix(ssl);
    SSL_CTX_free_nid_postfix(ctx);
}

void TestHostnameControl() {
    LibreSslCtx* ctx = SSL_CTX_new_nid_postfix(TLS_client_method_nid_postfix());
    LibreSslSsl* ssl = SSL_new_nid_postfix(ctx);
    Require(ssl->tlsextHostname == nullptr);
    char name[] = "first.example";
    Require(SSL_ctrl_nid_postfix(ssl, CtrlSetTlsExtHostName, 0, name) == 1);
    Require(ssl->tlsextHostname != nullptr && ssl->tlsextHostname != name && std::strcmp(ssl->tlsextHostname, "first.example") == 0);
    name[0] = 'x';
    Require(std::strcmp(ssl->tlsextHostname, "first.example") == 0);
    char second[] = "second.example";
    Require(SSL_ctrl_nid_postfix(ssl, CtrlSetTlsExtHostName, 0, second) == 1);
    Require(std::strcmp(ssl->tlsextHostname, "second.example") == 0);
    std::string longest(255, 'a');
    Require(SSL_ctrl_nid_postfix(ssl, CtrlSetTlsExtHostName, 0, longest.data()) == 1);
    Require(std::strlen(ssl->tlsextHostname) == 255);
    std::string tooLong(256, 'a');
    Require(SSL_ctrl_nid_postfix(ssl, CtrlSetTlsExtHostName, 0, tooLong.data()) == 0);
    Require(ssl->tlsextHostname == nullptr);
    RequireQueuedError(78, ReasonServerNameInvalid);
    Require(SSL_ctrl_nid_postfix(ssl, CtrlSetTlsExtHostName, 0, second) == 1);
    Require(SSL_ctrl_nid_postfix(ssl, CtrlSetTlsExtHostName, 0, nullptr) == 1);
    Require(ssl->tlsextHostname == nullptr);
    Require(SSL_ctrl_nid_postfix(ssl, CtrlSetTlsExtHostName, 0, second) == 1);
    Require(SSL_ctrl_nid_postfix(ssl, CtrlSetTlsExtHostName, 1, second) == 0);
    Require(ssl->tlsextHostname != nullptr && std::strcmp(ssl->tlsextHostname, "second.example") == 0);
    RequireQueuedError(78, ReasonServerNameTypeInvalid);
    SSL_free_nid_postfix(ssl);
    SSL_CTX_free_nid_postfix(ctx);
}

void RunAccepting(const std::function<void(Tls&, Gate&)>& engineClient, const std::function<void(int, Gate&)>& accepting) {
    Listener listener;
    Gate gate;
    std::thread connecting([&] {
        try {
            const int fd = ConnectTo(listener.port);
            {
                Tls tls(false);
                tls.SetSocket(fd);
                engineClient(tls, gate);
            }
            close_nid_postfix(fd);
        } catch (const std::exception& error) {
            std::fprintf(stderr, "LibreSSL SSL I/O client thread: %s\n", error.what());
            std::abort();
        }
    });
    const int fd = accept_nid_postfix(listener.fd, nullptr, nullptr);
    Require(fd >= 0);
    accepting(fd, gate);
    close_nid_postfix(fd);
    connecting.join();
}

void TestAcceptWithoutCertificateFailsLikeLibreSsl() {
    RunAccepting(
        [](Tls& tls, Gate& gate) {
            gate.Wait();
            Require(Handshake(tls) != EngineResult::Done);
            Require(!tls.HandshakeDone());
        },
        [](int fd, Gate& gate) {
            MakeNonBlocking(fd);
            LibreSslCtx* ctx = SSL_CTX_new_nid_postfix(SSLv23_server_method_nid_postfix());
            LibreSslSsl* ssl = SSL_new_nid_postfix(ctx);
            Require(SSL_set_fd_nid_postfix(ssl, fd) == 1);
            Require(SSL_accept_nid_postfix(ssl) == -1);
            Require(SSL_get_error_nid_postfix(ssl, -1) == SslErrorWantRead);
            Require(ssl->server == 1 && ssl->internal->state == StateAcceptHelloA && SSL_want_nid_postfix(ssl) == RwReading);
            gate.Open();
            int result = -1;
            for (int round = 0; round < WaitRounds; ++round) {
                result = SSL_accept_nid_postfix(ssl);
                if (result != -1 || SSL_get_error_nid_postfix(ssl, result) != SslErrorWantRead) break;
                Settle();
            }
            Require(result == -1 && SSL_get_error_nid_postfix(ssl, result) == SslErrorSsl);
            RequireQueuedError(39, ReasonNoSharedCipher);
            Require(ssl->internal->state == StateAcceptHelloC && SSL_want_nid_postfix(ssl) == RwNothing);
            SSL_free_nid_postfix(ssl);
            SSL_CTX_free_nid_postfix(ctx);
        });
}


void TestClientIdentityIsPresentedWhenRequested() {
    Scenario scenario;
    scenario.clientTrust = ClientIdentityCertificatePem;
    scenario.requireClientCertificate = true;
    scenario.server = [](Tls& tls, int) {
        Require(tls.PeerChain() == LibreSslTls::ChainShape::SelfSignedLeaf, "the server saw the client certificate");
    };
    Serve(scenario, [](int fd) {
        IdentityFixture certificate;
        void* key = LoadIdentityKey();
        LibreSslCtx* ctx = SSL_CTX_new_nid_postfix(TLS_client_method_nid_postfix());
        Require(ctx != nullptr);
        Require(SSL_CTX_use_certificate_nid_postfix(ctx, &certificate.x509) == 1, "install the client certificate");
        Require(SSL_CTX_use_PrivateKey_nid_postfix(ctx, key) == 1, "install the client key");
        LibreSslSsl* ssl = SSL_new_nid_postfix(ctx);
        Require(ssl != nullptr);
        Require(SSL_set_fd_nid_postfix(ssl, fd) == 1);
        char name[sizeof(Host)];
        std::memcpy(name, Host, sizeof(Host));
        Require(SSL_ctrl_nid_postfix(ssl, CtrlSetTlsExtHostName, 0, name) == 1);
        Require(SSL_connect_nid_postfix(ssl) == 1, "the handshake presented the installed identity");
        SSL_free_nid_postfix(ssl);
        SSL_CTX_free_nid_postfix(ctx);
        EVP_PKEY_free_nid_postfix(key);
    });
}

void TestRequiredClientCertificateFailsWithoutIdentity() {
    Scenario scenario;
    scenario.handshake = false;
    scenario.clientTrust = ClientIdentityCertificatePem;
    scenario.requireClientCertificate = true;
    scenario.server = [](Tls& tls, int) {
        Require(Handshake(tls) != EngineResult::Done, "a client without an identity must not satisfy a required certificate");
    };
    Serve(scenario, [](int fd) {
        Client client(fd);
        client.NameHost();
        Require(SSL_connect_nid_postfix(client.ssl) == -1, "the required-certificate handshake failed");
    });
}

void TestServerIdentityIsServedFromTheInstalledPair() {
    RunAccepting(
        [](Tls& tls, Gate& gate) {
            tls.TrustCertificates(reinterpret_cast<const unsigned char*>(ClientIdentityCertificatePem), std::strlen(ClientIdentityCertificatePem));
            tls.SetVerifyMode(LibreSslTls::SslVerifyPeer);
            gate.Wait();
            Require(Handshake(tls) == EngineResult::Done, "the client verified the served certificate");
            Require(tls.PeerChain() == LibreSslTls::ChainShape::SelfSignedLeaf, "the client saw the server certificate");
        },
        [](int fd, Gate& gate) {
            MakeNonBlocking(fd);
            IdentityFixture certificate;
            void* key = LoadIdentityKey();
            LibreSslCtx* ctx = SSL_CTX_new_nid_postfix(SSLv23_server_method_nid_postfix());
            Require(ctx != nullptr);
            Require(SSL_CTX_use_certificate_nid_postfix(ctx, &certificate.x509) == 1, "install the server certificate");
            Require(SSL_CTX_use_PrivateKey_nid_postfix(ctx, key) == 1, "install the server key");
            LibreSslSsl* ssl = SSL_new_nid_postfix(ctx);
            Require(ssl != nullptr);
            Require(SSL_set_fd_nid_postfix(ssl, fd) == 1);
            gate.Open();
            int result = -1;
            for (int round = 0; round < WaitRounds; ++round) {
                result = SSL_accept_nid_postfix(ssl);
                if (result != -1 || SSL_get_error_nid_postfix(ssl, result) != SslErrorWantRead) break;
                Settle();
            }
            Require(result == 1, "the accept completed");
            SSL_free_nid_postfix(ssl);
            SSL_CTX_free_nid_postfix(ctx);
            EVP_PKEY_free_nid_postfix(key);
        });
}

void TestHalfInstalledIdentityIsNotModelled() {
    Scenario scenario;
    scenario.handshake = false;
    scenario.server = [](Tls& tls, int) {
        Require(Handshake(tls) != EngineResult::Done, "the peer never completed a handshake");
    };
    Serve(scenario, [](int fd) {
        IdentityFixture certificate;
        LibreSslCtx* ctx = SSL_CTX_new_nid_postfix(TLS_client_method_nid_postfix());
        Require(ctx != nullptr);
        Require(SSL_CTX_use_certificate_nid_postfix(ctx, &certificate.x509) == 1, "install the certificate");
        LibreSslSsl* ssl = SSL_new_nid_postfix(ctx);
        Require(ssl != nullptr);
        Require(SSL_set_fd_nid_postfix(ssl, fd) == 1);
        char name[sizeof(Host)];
        std::memcpy(name, Host, sizeof(Host));
        Require(SSL_ctrl_nid_postfix(ssl, CtrlSetTlsExtHostName, 0, name) == 1);
        RequireThrows([&] { SSL_connect_nid_postfix(ssl); });
        SSL_free_nid_postfix(ssl);
        SSL_CTX_free_nid_postfix(ctx);
    });
    Serve(scenario, [](int fd) {
        void* key = LoadIdentityKey();
        LibreSslCtx* ctx = SSL_CTX_new_nid_postfix(TLS_client_method_nid_postfix());
        Require(ctx != nullptr);
        Require(SSL_CTX_use_PrivateKey_nid_postfix(ctx, key) == 1, "install the key");
        LibreSslSsl* ssl = SSL_new_nid_postfix(ctx);
        Require(ssl != nullptr);
        Require(SSL_set_fd_nid_postfix(ssl, fd) == 1);
        char name[sizeof(Host)];
        std::memcpy(name, Host, sizeof(Host));
        Require(SSL_ctrl_nid_postfix(ssl, CtrlSetTlsExtHostName, 0, name) == 1);
        RequireThrows([&] { SSL_connect_nid_postfix(ssl); });
        SSL_free_nid_postfix(ssl);
        SSL_CTX_free_nid_postfix(ctx);
        EVP_PKEY_free_nid_postfix(key);
    });
}

void TestBlockingSocketWaitsForData() {
    Gate release;
    Scenario scenario;
    scenario.server = [&](Tls& tls, int) {
        release.Wait();
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        WriteAll(tls, "late", 4);
        std::uint8_t byte = 0;
        std::size_t transferred = 0;
        Require(Retry([&] { return tls.Read(&byte, 1, transferred, false); }) == EngineResult::ZeroReturn);
    };
    Serve(scenario, [&](int fd) {
        Client client(fd);
        client.Connect();
        release.Open();
        std::uint8_t buffer[8];
        const auto start = Clock::now();
        Require(SSL_read_nid_postfix(client.ssl, buffer, sizeof(buffer)) == 4 && std::memcmp(buffer, "late", 4) == 0);
        Require(ElapsedMilliseconds(start) >= 150);
        Require(SSL_want_nid_postfix(client.ssl) == RwNothing && client.Bio().flags == 0);
        Require(SSL_shutdown_nid_postfix(client.ssl) == 0);
    });
}

void TestNonBlockingSocketIgnoresTimeouts() {
    Gate release;
    Scenario scenario;
    scenario.server = [&](Tls& tls, int) {
        release.Wait();
        std::uint8_t byte = 0;
        std::size_t transferred = 0;
        Require(Retry([&] { return tls.Read(&byte, 1, transferred, false); }) == EngineResult::Done);
    };
    Serve(scenario, [&](int fd) {
        MakeNonBlocking(fd);
        SetSocketTimeout(fd, GuestReceiveTimeout, 3000);
        SetSocketTimeout(fd, GuestSendTimeout, 3000);
        Client client(fd);
        client.NameHost();
        for (int round = 0; SSL_connect_nid_postfix(client.ssl) != 1; ++round) {
            Require(round < WaitRounds);
            Settle();
        }
        std::uint8_t buffer[8];
        const auto start = Clock::now();
        Require(SSL_read_nid_postfix(client.ssl, buffer, sizeof(buffer)) == -1);
        Require(SSL_get_error_nid_postfix(client.ssl, -1) == SslErrorWantRead && *__error_nid_postfix() == WouldBlockCode());
        Require(ElapsedMilliseconds(start) < 1500);
        release.Open();
        const std::uint8_t byte = 1;
        Require(SSL_write_nid_postfix(client.ssl, &byte, 1) == 1);
    });
}

void TestReceiveTimeout() {
    Gate release;
    Scenario scenario;
    scenario.server = [&](Tls& tls, int) {
        release.Wait();
        WriteAll(tls, "after", 5);
        std::uint8_t byte = 0;
        std::size_t transferred = 0;
        Require(Retry([&] { return tls.Read(&byte, 1, transferred, false); }) == EngineResult::ZeroReturn);
    };
    Serve(scenario, [&](int fd) {
        Client client(fd);
        client.Connect();
        SetSocketTimeout(fd, GuestReceiveTimeout, 250);
        std::uint8_t buffer[8];
        const auto start = Clock::now();
        Require(SSL_read_nid_postfix(client.ssl, buffer, sizeof(buffer)) == -1);
        const long waited = ElapsedMilliseconds(start);
        Require(waited >= 200 && waited < 5000);
        Require(SSL_get_error_nid_postfix(client.ssl, -1) == SslErrorWantRead);
        Require(*__error_nid_postfix() == WouldBlockCode());
        Require(SSL_want_nid_postfix(client.ssl) == RwReading && (client.Bio().flags & (BioFlagRead | BioFlagShouldRetry)) == (BioFlagRead | BioFlagShouldRetry));
        Require(ERR_peek_error_nid_postfix() == 0);
        release.Open();
        int count = -1;
        for (int round = 0; round < WaitRounds && count < 0; ++round) {
            count = SSL_read_nid_postfix(client.ssl, buffer, sizeof(buffer));
            if (count < 0) Require(SSL_get_error_nid_postfix(client.ssl, count) == SslErrorWantRead);
        }
        Require(count == 5 && std::memcmp(buffer, "after", 5) == 0);
        Require(SSL_shutdown_nid_postfix(client.ssl) == 0);
    });
}

void TestSendTimeout() {
    Gate release;
    Scenario scenario;
    scenario.server = [&](Tls&, int) { release.Wait(); };
    Serve(scenario, [&](int fd) {
        Client client(fd);
        client.Connect();
        if (FakeSocketSupport::SendTimeoutIsUnreachable(fd)) {
            release.Open();
            return;
        }
        SetSocketTimeout(fd, GuestSendTimeout, 250);
        const auto chunk = Pattern(100, 9);
        int result = 100;
        long waited = 0;
        for (int round = 0; round < 400000 && result == 100; ++round) {
            const auto start = Clock::now();
            result = SSL_write_nid_postfix(client.ssl, chunk.data(), static_cast<int>(chunk.size()));
            waited = ElapsedMilliseconds(start);
        }
        Require(result == -1);
        Require(waited >= 200 && waited < 5000);
        Require(SSL_get_error_nid_postfix(client.ssl, -1) == SslErrorWantWrite);
        Require(*__error_nid_postfix() == WouldBlockCode());
        Require(SSL_want_nid_postfix(client.ssl) == RwWriting && (client.Bio().flags & (BioFlagWrite | BioFlagShouldRetry)) == (BioFlagWrite | BioFlagShouldRetry));
        release.Open();
    });
}

void TestLargeRecordSendTimeout() {
    Gate release;
    Scenario scenario;
    scenario.server = [&](Tls&, int) { release.Wait(); };
    scenario.serverReceiveBuffer = 4096;
    Serve(scenario, [&](int fd) {
        Client client(fd);
        client.Connect();
        if (FakeSocketSupport::SendTimeoutIsUnreachable(fd)) {
            release.Open();
            return;
        }
        const int small = 4096;
        Require(setsockopt_nid_postfix(fd, GuestSocketLevel, GuestSendBuffer, &small, sizeof(small)) == 0);
        SetSocketTimeout(fd, GuestSendTimeout, 250);
        const auto record = Pattern(RecordLimit, 11);
        const int size = static_cast<int>(record.size());
        int result = size;
        for (int round = 0; round < 4096 && result == size; ++round) {
            const auto start = Clock::now();
            result = SSL_write_nid_postfix(client.ssl, record.data(), size);
            Require(ElapsedMilliseconds(start) < 5000);
        }
        Require(result == -1);
        Require(SSL_get_error_nid_postfix(client.ssl, -1) == SslErrorWantWrite);
        Require(*__error_nid_postfix() == WouldBlockCode());
        release.Open();
    });
}

std::vector<std::uint8_t> ReceiveRecord(int fd) {
    std::vector<std::uint8_t> record;
    std::size_t expected = 5;
    std::array<std::uint8_t, 64> piece{};
    for (int round = 0; round < WaitRounds && record.size() < expected; ++round) {
        const std::int64_t received = recv_nid_postfix(fd, piece.data(), std::min(piece.size(), expected - record.size()), 0);
        if (received > 0)
            record.insert(record.end(), piece.data(), piece.data() + received);
        else
            Settle();
        if (record.size() >= 5) expected = 5 + (static_cast<std::size_t>(record[3]) << 8 | record[4]);
    }
    Require(record.size() == expected);
    return record;
}

void SendAll(int fd, const std::vector<std::uint8_t>& bytes) {
    std::size_t total = 0;
    RetryUntil([&] {
        const std::int64_t count = send_nid_postfix(fd, bytes.data() + total, bytes.size() - total, 0);
        if (count > 0) total += static_cast<std::size_t>(count);
        return total == bytes.size();
    }, "the relay could not send");
}

void Forward(int from, int to) {
    std::array<std::uint8_t, 4096> bytes;
    const std::int64_t count = recv_nid_postfix(from, bytes.data(), bytes.size(), 0);
    if (count > 0) SendAll(to, std::vector<std::uint8_t>(bytes.begin(), bytes.begin() + count));
}

void TestConnectRecordsClientRandomBeforeServerHello() {
    Listener listener;
    const int fd = ConnectTo(listener.port);
    const int peer = accept_nid_postfix(listener.fd, nullptr, nullptr);
    Require(peer >= 0);
    MakeNonBlocking(fd);
    MakeNonBlocking(peer);
    {
        Client client(fd);
        client.NameHost();
        Require(SSL_connect_nid_postfix(client.ssl) == -1 && SSL_get_error_nid_postfix(client.ssl, -1) == SslErrorWantRead);
        const auto hello = ReceiveRecord(peer);
        Require(hello[0] == 22 && hello[5] == 1, "the client sent a ClientHello");
        const auto* state = static_cast<const unsigned char*>(client.ssl->s3);
        const std::array<unsigned char, Ssl3Size> zero{};
        Require(std::memcmp(state + Ssl3ClientRandom, hello.data() + 11, 32) == 0, "client random of the sent ClientHello at offset 40");
        Require(std::memcmp(state + Ssl3ClientRandom, zero.data(), 32) != 0, "client random is set");
        Require(std::memcmp(state, zero.data(), Ssl3ClientRandom) == 0, "server random stays clear before the ServerHello");
    }
    close_nid_postfix(peer);
    close_nid_postfix(fd);
}

void TestEngineRandomsAsHellosPass() {
    for (const bool split : {false, true}) {
        Listener clientSide;
        Listener serverSide;
        const int clientFd = ConnectTo(clientSide.port);
        const int clientPeer = accept_nid_postfix(clientSide.fd, nullptr, nullptr);
        const int serverPeer = ConnectTo(serverSide.port);
        const int serverFd = accept_nid_postfix(serverSide.fd, nullptr, nullptr);
        Require(clientPeer >= 0 && serverFd >= 0);
        for (const int fd : {clientFd, clientPeer, serverPeer, serverFd}) MakeNonBlocking(fd);
        {
            Tls client(false);
            client.SetSocket(clientFd);
            Tls server(true);
            server.SetSocket(serverFd);
            server.UseCertificate(reinterpret_cast<const unsigned char*>(SelfCertificate), std::strlen(SelfCertificate),
                reinterpret_cast<const unsigned char*>(SelfKey), std::strlen(SelfKey));
            const LibreSslTls::HelloRandoms none{};
            const LibreSslTls::HelloRandoms& clientView = client.Randoms();
            const LibreSslTls::HelloRandoms& serverView = server.Randoms();
            Require(client.Handshake() == EngineResult::WantRead);
            auto hello = ReceiveRecord(clientPeer);
            Require(std::memcmp(hello.data() + 11, clientView.client.data(), 32) == 0 && clientView.client != none.client,
                    "the client holds the random of the ClientHello it sent");
            Require(clientView.server == none.server, "the client has no server random before the ServerHello");
            if (split) {
                constexpr std::size_t head = 20;
                const std::size_t rest = hello.size() - 5 - head;
                std::vector<std::uint8_t> records(hello.begin(), hello.begin() + 5 + head);
                records[3] = 0;
                records[4] = static_cast<std::uint8_t>(head);
                records.insert(records.end(), {hello[0], hello[1], hello[2], static_cast<std::uint8_t>(rest >> 8), static_cast<std::uint8_t>(rest)});
                records.insert(records.end(), hello.begin() + 5 + head, hello.end());
                hello = records;
            }
            SendAll(serverPeer, hello);
            RetryUntil([&] { return server.Handshake() == EngineResult::WantRead && server.BytesSent() > 0; }, "the server did not answer the ClientHello");
            Require(serverView.server != none.server, "the server holds the random of the ServerHello it sent");
            Require(serverView.client == (split ? none.client : clientView.client), "the server holds the client random of a ClientHello whose first record holds it");
            EngineResult clientResult = EngineResult::WantRead;
            EngineResult serverResult = EngineResult::WantRead;
            RetryUntil([&] {
                Forward(serverPeer, clientPeer);
                Forward(clientPeer, serverPeer);
                if (clientResult != EngineResult::Done) clientResult = client.Handshake();
                if (serverResult != EngineResult::Done) serverResult = server.Handshake();
                return clientResult == EngineResult::Done && serverResult == EngineResult::Done;
            }, "the relayed handshake did not finish");
            Require(clientView.client == serverView.client && clientView.server == serverView.server, "both sides hold the same randoms after the handshake");
            Require(clientView.client != clientView.server, "the randoms differ");
        }
        for (const int fd : {clientFd, clientPeer, serverPeer, serverFd}) close_nid_postfix(fd);
    }
}

void TestInterruptedTransfer() {
    Gate release;
    Scenario scenario;
    scenario.server = [&](Tls& tls, int) {
        release.Wait();
        WriteAll(tls, "wake", 4);
        std::array<std::uint8_t, 4> ping{};
        ReadExact(tls, ping.data(), ping.size());
        Require(std::memcmp(ping.data(), "ping", 4) == 0);
        std::uint8_t byte = 0;
        std::size_t transferred = 0;
        Require(Retry([&] { return tls.Read(&byte, 1, transferred, false); }) == EngineResult::ZeroReturn);
    };
    Serve(scenario, [&](int fd) {
        const auto fake = InstallFake(fd);
        Client client(fd);
        Require(SSL_set_fd_nid_postfix(client.ssl, FakeDescriptor) == 1 && SSL_get_fd_nid_postfix(client.ssl) == FakeDescriptor);
        client.NameHost();
        fake->failNext = FakeSocketSupport::HostInterruptedCode;
        Require(SSL_connect_nid_postfix(client.ssl) == -1);
        Require(SSL_get_error_nid_postfix(client.ssl, -1) == SslErrorWantWrite && *__error_nid_postfix() == GuestInterruptedCode);
        Require(SSL_want_nid_postfix(client.ssl) == RwWriting && (client.Bio().flags & BioFlagShouldRetry) != 0);
        Require(SSL_connect_nid_postfix(client.ssl) == 1);
        Require(fake->calls > 0 && fake->sendCalls > 0);

        release.Open();
        std::uint8_t buffer[8];
        for (int round = 0; round < WaitRounds; ++round) {
            fake->failNext = FakeSocketSupport::HostInterruptedCode;
            const int result = SSL_read_nid_postfix(client.ssl, buffer, sizeof(buffer));
            Require(result == -1);
            Require(SSL_get_error_nid_postfix(client.ssl, -1) == SslErrorWantRead && *__error_nid_postfix() == GuestInterruptedCode);
            Require(SSL_want_nid_postfix(client.ssl) == RwReading && (client.Bio().flags & BioFlagShouldRetry) != 0);
            Require(ERR_peek_error_nid_postfix() == 0);
            fake->failNext = 0;
            const int count = SSL_read_nid_postfix(client.ssl, buffer, sizeof(buffer));
            if (count == 4) break;
            Require(count == -1 && SSL_get_error_nid_postfix(client.ssl, count) == SslErrorWantRead);
            Settle();
        }
        Require(std::memcmp(buffer, "wake", 4) == 0);

        fake->failNext = FakeSocketSupport::HostInterruptedCode;
        Require(SSL_write_nid_postfix(client.ssl, "ping", 4) == -1);
        Require(SSL_get_error_nid_postfix(client.ssl, -1) == SslErrorWantWrite && *__error_nid_postfix() == GuestInterruptedCode);
        Require(SSL_want_nid_postfix(client.ssl) == RwWriting && (client.Bio().flags & BioFlagShouldRetry) != 0);
        Require(SSL_write_nid_postfix(client.ssl, "ping", 4) == 4);
        Require(SSL_shutdown_nid_postfix(client.ssl) == 0);
        Require(SSL_set_fd_nid_postfix(client.ssl, fd) == 1);
        RemoveFake();
    });
}

void TestClosedDescriptor() {
    Gate closed;
    Scenario scenario;
    scenario.server = [&](Tls& tls, int) {
        closed.Wait();
        std::uint8_t byte = 0;
        std::size_t transferred = 0;
        Require(Retry([&] { return tls.Read(&byte, 1, transferred, false); }) == EngineResult::Syscall && !tls.ReceivedShutdown());
    };
    Serve(scenario, [&](int fd) {
        Client client(fd);
        client.Connect();
        Require(close_nid_postfix(fd) == 0);
        closed.Open();
        std::uint8_t buffer[8];
        Require(SSL_read_nid_postfix(client.ssl, buffer, sizeof(buffer)) == -1);
        Require(SSL_get_error_nid_postfix(client.ssl, -1) == SslErrorSyscall && *__error_nid_postfix() == GuestBadDescriptorCode);
        Require(SSL_want_nid_postfix(client.ssl) == RwReading && client.Bio().flags == 0);
        Require(SSL_write_nid_postfix(client.ssl, "x", 1) == -1);
        Require(SSL_get_error_nid_postfix(client.ssl, -1) == SslErrorSyscall && *__error_nid_postfix() == GuestBadDescriptorCode);
        Require(SSL_want_nid_postfix(client.ssl) == RwWriting);
    });
}

void TestSetFdFollowsTheNewSocket() {
    Gate release;
    Gate checked;
    Scenario scenario;
    scenario.server = [&](Tls& tls, int fd) {
        release.Wait();
        MakeNonBlocking(fd);
        std::uint8_t byte = 0;
        std::size_t transferred = 5;
        Require(tls.Read(&byte, 1, transferred, false) == EngineResult::WantRead && transferred == 0);
        checked.Open();
    };
    Serve(scenario, [&](int first) {
        Listener other;
        const int second = ConnectTo(other.port);
        const int peer = accept_nid_postfix(other.fd, nullptr, nullptr);
        Require(peer >= 0);
        MakeNonBlocking(peer);
        Client client(first);
        client.Connect();
        Require(SSL_set_fd_nid_postfix(client.ssl, second) == 1);
        Require(SSL_get_fd_nid_postfix(client.ssl) == second);
        Require(SSL_write_nid_postfix(client.ssl, "hello", 5) == 5);
        const auto wire = ReceiveRecord(peer);
        Require(wire.size() > 5 && wire[0] == 0x17 && wire[1] == 0x03 && wire[2] == 0x03);
        Require(client.Bio().bytesWritten == wire.size());
        release.Open();
        checked.Wait();

        Require(SSL_set_fd_nid_postfix(client.ssl, -1) == 1 && SSL_get_fd_nid_postfix(client.ssl) == -1);
        std::uint8_t buffer[8];
        Require(SSL_read_nid_postfix(client.ssl, buffer, sizeof(buffer)) == -1);
        Require(SSL_get_error_nid_postfix(client.ssl, -1) == SslErrorSyscall && *__error_nid_postfix() == GuestBadDescriptorCode);
        Require(SSL_set_fd_nid_postfix(client.ssl, first) == 1);
        close_nid_postfix(second);
        close_nid_postfix(peer);
    });
}

void ShutdownSsl(LibreSslSsl* ssl, std::source_location location = std::source_location::current()) {
    RetryUntil([&] {
        const int result = SSL_shutdown_nid_postfix(ssl);
        if (result == 1) return true;
        if (result == 0) return false;
        Require(result == -1, "SSL_shutdown returned unexpected status", location);
        const int error = SSL_get_error_nid_postfix(ssl, result);
        Require(error == SslErrorWantRead || error == SslErrorWantWrite, "SSL_shutdown failed", location);
        return false;
    }, "SSL_shutdown timed out", location);
}

struct SslBioClient {
    static constexpr int SetSsl = 109;
    static constexpr int DoStateMachine = 101;
    LibreSslCtx* context = nullptr;
    LibreSslSsl* ssl = nullptr;
    LibreSsl::Bio* sslBio = nullptr;

    explicit SslBioClient(int descriptor) {
        context = SSL_CTX_new_nid_postfix(TLS_client_method_nid_postfix());
        Require(context != nullptr);
        ssl = SSL_new_nid_postfix(context);
        Require(ssl != nullptr && SSL_set_fd_nid_postfix(ssl, descriptor) == 1);
        char name[sizeof(Host)];
        std::memcpy(name, Host, sizeof(Host));
        Require(SSL_ctrl_nid_postfix(ssl, CtrlSetTlsExtHostName, 0, name) == 1);
        std::memset(name, 0, sizeof(name));
        SSL_set_connect_state_nid_postfix(ssl);
        sslBio = BIO_new_nid_postfix(BIO_f_ssl_nid_postfix());
        Require(sslBio != nullptr);
        Require(BIO_ctrl_nid_postfix(sslBio, SetSsl, 1, ssl) == 1 && sslBio->next == ssl->rbio && sslBio->shutdown == 1);
    }

    SslBioClient(const SslBioClient&) = delete;
    SslBioClient& operator=(const SslBioClient&) = delete;

    void CompleteHandshake(bool requireWantRead = false) const {
        RetryUntil([&] {
            const int result = static_cast<int>(BIO_ctrl_nid_postfix(sslBio, DoStateMachine, 0, nullptr));
            if (result == 1) return true;
            Require(result == -1, "BIO_f_ssl handshake returned unexpected status");
            if (requireWantRead)
                Require(sslBio->flags == (BioFlagRead | BioFlagShouldRetry), "BIO_f_ssl handshake did not request read retry");
            else
                Require(sslBio->flags == (BioFlagRead | BioFlagShouldRetry) || sslBio->flags == (BioFlagWrite | BioFlagShouldRetry),
                    "BIO_f_ssl handshake did not set retry flags");
            return false;
        }, "BIO_f_ssl handshake timed out");
        Require(sslBio->flags == 0 && sslBio->retryReason == 0);
    }

    void Release(bool shutdownFirst) {
        LibreSsl::Bio* socketBio = static_cast<LibreSsl::Bio*>(ssl->rbio);
        if (shutdownFirst) ShutdownSsl(ssl);
        Require(BIO_free_nid_postfix(sslBio) == 1);
        Require(socketBio->references == 1 && BIO_free_nid_postfix(socketBio) == 1);
        SSL_CTX_free_nid_postfix(context);
        sslBio = nullptr;
        ssl = nullptr;
        context = nullptr;
    }
};

void TestSslBioLoopback() {
    constexpr int Pending = 10;
    constexpr int Flush = 11;
    constexpr int WritePending = 13;
    constexpr int WantRead = BioFlagRead | BioFlagShouldRetry;
    Gate handshakeGate;
    Gate gate;
    Scenario scenario;
    scenario.handshake = false;
    scenario.server = [&](Tls& tls, int) {
        handshakeGate.Wait();
        Require(Handshake(tls) == EngineResult::Done);
        Require(tls.PeerServerName() == Host);
        std::vector<std::uint8_t> received(5);
        ReadExact(tls, received.data(), received.size());
        Require(std::memcmp(received.data(), "hello", received.size()) == 0);
        WriteAll(tls, "world!", 6);
        gate.Wait();
    };
    Serve(scenario, [&](int fd) {
        MakeNonBlocking(fd);
        SslBioClient client(fd);

        Require(BIO_ctrl_nid_postfix(client.sslBio, SslBioClient::DoStateMachine, 0, nullptr) == -1);
        Require(client.sslBio->flags == WantRead && client.sslBio->retryReason == 0);
        handshakeGate.Open();
        client.CompleteHandshake(true);
        Require(BIO_ctrl_nid_postfix(client.sslBio, SslBioClient::DoStateMachine, 0, nullptr) == 1 && client.sslBio->flags == 0);

        Require(BIO_write_nid_postfix(client.sslBio, "hello", 5) == 5);
        char reply[16]{};
        int count = -1;
        RetryUntil([&] {
            count = BIO_f_ssl_nid_postfix()->read(client.sslBio, reply, 2);
            if (count >= 0) return true;
            Require(client.sslBio->flags == WantRead && client.sslBio->retryReason == 0);
            return false;
        }, "BIO_f_ssl read timed out");
        Require(count == 2 && std::memcmp(reply, "wo", 2) == 0);
        Require(client.sslBio->flags == 0 && client.sslBio->retryReason == 0);
        Require(BIO_ctrl_nid_postfix(client.sslBio, Pending, 0, nullptr) == 4);
        std::memset(reply, 0, sizeof(reply));
        Require(BIO_f_ssl_nid_postfix()->read(client.sslBio, reply, static_cast<int>(sizeof(reply))) == 4);
        Require(std::memcmp(reply, "rld!", 4) == 0);
        Require(client.sslBio->flags == 0 && client.sslBio->retryReason == 0);
        Require(BIO_f_ssl_nid_postfix()->read(client.sslBio, reply, static_cast<int>(sizeof(reply))) == -1);
        Require(client.sslBio->flags == WantRead && client.sslBio->retryReason == 0);
        Require(BIO_ctrl_nid_postfix(client.sslBio, Pending, 0, nullptr) == 0);
        Require(BIO_ctrl_nid_postfix(client.sslBio, WritePending, 0, nullptr) == 0);
        Require(BIO_ctrl_nid_postfix(client.sslBio, Flush, 0, nullptr) == 1 && client.sslBio->flags == WantRead);
        LibreSsl::Bio* socketBio = static_cast<LibreSsl::Bio*>(client.ssl->rbio);
        Require(BIO_ctrl_nid_postfix(socketBio, 8, 0, nullptr) == 0 && BIO_ctrl_nid_postfix(socketBio, 9, 1, nullptr) == 1);
        Require(BIO_ctrl_nid_postfix(socketBio, 8, 0, nullptr) == 1 && BIO_ctrl_nid_postfix(socketBio, 9, 0, nullptr) == 1);
        Require(BIO_ctrl_nid_postfix(socketBio, 8, 0, nullptr) == 0);
        Require(BIO_ctrl_nid_postfix(socketBio, 12, 0, nullptr) == 1 && BIO_ctrl_nid_postfix(socketBio, WritePending, 0, nullptr) == 0);
        client.Release(false);
        gate.Open();
    });
}

void TestSslBioWantWrite() {
    constexpr int WantWrite = BioFlagWrite | BioFlagShouldRetry;
    constexpr std::size_t MaxFillBytes = 8 * 1024 * 1024;
    const auto chunk = Pattern(65536, 17);
    Gate gate;
    std::atomic<std::uint64_t> received{0};
    std::size_t sentTotal = 0;
    Scenario scenario;
    scenario.serverReceiveBuffer = 4096;
    scenario.clientSendBuffer = 4096;
    scenario.server = [&](Tls& tls, int) {
        gate.Wait();
        DrainUntilClose(tls, received);
        bool complete = false;
        Require(Retry([&] { return tls.Shutdown(complete); }) == EngineResult::Done);
    };
    Serve(scenario, [&](int fd) {
        MakeNonBlocking(fd);
        SslBioClient client(fd);
        client.CompleteHandshake();

        const auto fillDeadline = Clock::now() + WaitTimeout;
        int written = 0;
        while (sentTotal < MaxFillBytes && Clock::now() < fillDeadline) {
            written = BIO_write_nid_postfix(client.sslBio, chunk.data(), static_cast<int>(chunk.size()));
            if (written > 0) {
                Require(written == static_cast<int>(chunk.size()) && client.sslBio->flags == 0 && client.sslBio->retryReason == 0);
                sentTotal += chunk.size();
                continue;
            }
            Require(written == -1 && client.sslBio->flags == WantWrite && client.sslBio->retryReason == 0);
            break;
        }
        Require(written == -1, "BIO_write did not hit WantWrite within the byte and time budget");
        gate.Open();
        int retried = -1;
        RetryUntil([&] {
            retried = BIO_write_nid_postfix(client.sslBio, chunk.data(), static_cast<int>(chunk.size()));
            if (retried >= 0) return true;
            Require(client.sslBio->flags == WantWrite && client.sslBio->retryReason == 0);
            return false;
        }, "BIO_write retry after WantWrite timed out");
        Require(retried == static_cast<int>(chunk.size()) && client.sslBio->flags == 0 && client.sslBio->retryReason == 0);
        sentTotal += chunk.size();

        client.Release(true);
    });
    Require(received == sentTotal);
}

int RetryBioPutsFromDifferentFrame(LibreSsl::Bio* sslBio, const char* text) {
    volatile char padding[256]{};
    static_cast<void>(padding[0]);
    return BIO_puts_nid_postfix(sslBio, text);
}

void TestSslBioPutsWantWriteRetry() {
    constexpr int WantWrite = BioFlagWrite | BioFlagShouldRetry;
    const std::string message(256, 'p');
    Scenario scenario;
    scenario.server = [&](Tls& tls, int) {
        std::vector<std::uint8_t> received(message.size());
        ReadExact(tls, received.data(), received.size());
        Require(std::memcmp(received.data(), message.data(), message.size()) == 0);
        std::uint8_t byte = 0;
        std::size_t transferred = 0;
        Require(Retry([&] { return tls.Read(&byte, 1, transferred, false); }) == EngineResult::ZeroReturn);
        bool complete = false;
        Require(Retry([&] { return tls.Shutdown(complete); }) == EngineResult::Done);
        Require(complete);
    };
    Serve(scenario, [&](int fd) {
        MakeNonBlocking(fd);
        const auto fake = InstallFake(fd);
        SslBioClient client(FakeDescriptor);
        client.CompleteHandshake();
        Require(BIO_puts_nid_postfix(client.sslBio, "") == 0 && client.sslBio->flags == 0 && client.sslBio->retryReason == 0);

        fake->failNext = FakeSocketSupport::HostWouldBlockCode;
        Require(BIO_puts_nid_postfix(client.sslBio, message.c_str()) == -1);
        Require(client.sslBio->flags == WantWrite && client.sslBio->retryReason == 0);
        Require(*__error_nid_postfix() == WouldBlockCode());
        Require(ERR_peek_error_nid_postfix() == 0);

        std::vector<std::string> blockers;
        for (int i = 0; i < 16; ++i) blockers.emplace_back(message.size(), 'x');
        int retried = -1;
        RetryUntil([&] {
            retried = RetryBioPutsFromDifferentFrame(client.sslBio, message.c_str());
            if (retried >= 0) return true;
            Require(client.sslBio->flags == WantWrite && client.sslBio->retryReason == 0);
            Require(ERR_peek_error_nid_postfix() == 0);
            return false;
        }, "BIO_puts retry after WantWrite timed out");
        Require(retried == static_cast<int>(message.size()) && client.sslBio->flags == 0 && client.sslBio->retryReason == 0);
        Require(ERR_peek_error_nid_postfix() == 0);
        Require(client.sslBio->bytesWritten == 2 * message.size());

        client.Release(true);
        RemoveFake();
    });
}
}

int main(int argc, char** argv) {
    const std::string group = argc > 1 ? argv[1] : "all";
    const bool all = group == "all";
    const bool handshake = all || group == "handshake";
    const bool data = all || group == "data";
    const bool shutdown = all || group == "shutdown";
    const bool transport = all || group == "transport";
    if (!handshake && !data && !shutdown && !transport) {
        std::fprintf(stderr, "unknown test group %s\n", group.c_str());
        return 2;
    }
    InitializeHeap();
    if (handshake) {
        Run(TestHandshakeRecordsVerifyResult);
        Run(TestHandshakeRecordsHelloRandoms);
        Run(TestConnectRecordsClientRandomBeforeServerHello);
        Run(TestEngineRandomsAsHellosPass);
        Run(TestChainShapes);
        Run(TestVerifyPeerRejectsUntrustedCertificate);
        Run(TestUninitializedAndInvalidCalls);
        Run(TestHostnameControl);
        Run(TestAcceptWithoutCertificateFailsLikeLibreSsl);
        Run(TestClientIdentityIsPresentedWhenRequested);
        Run(TestRequiredClientCertificateFailsWithoutIdentity);
        Run(TestServerIdentityIsServedFromTheInstalledPair);
        Run(TestHalfInstalledIdentityIsNotModelled);
    }
    if (data) {
        Run(TestEchoBothWays);
        Run(TestHandshakeOverNewSocketBio);
        Run(TestBioCallbackStopsBeforeTransport);
        Run(TestFilterBioStopsBeforeTransport);
        Run(TestPeekPendingAndPartialRead);
        Run(TestNonBlockingHandshakeAndRead);
        Run(TestWantWriteRetryRules);
        Run(TestPartialWriteMode);
        Run(TestSslBioLoopback);
        Run(TestSslBioWantWrite);
        Run(TestSslBioPutsWantWriteRetry);
    }
    if (shutdown) {
        Run(TestPeerCloseNotify);
        Run(TestShutdownSequence);
        Run(TestAbruptClose);
        Run(TestQuietShutdown);
    }
    if (transport) {
        Run(TestBlockingSocketWaitsForData);
        Run(TestNonBlockingSocketIgnoresTimeouts);
        Run(TestReceiveTimeout);
        Run(TestSendTimeout);
        Run(TestLargeRecordSendTimeout);
        Run(TestInterruptedTransfer);
        Run(TestClosedDescriptor);
        Run(TestSetFdFollowsTheNewSocket);
    }
    std::puts("LibreSSL SSL I/O tests passed");
    return 0;
}
