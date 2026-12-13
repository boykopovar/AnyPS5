#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl3/include/PkeyState.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libSceLibreSsl/include/Bio.hpp"
#include "prx/libSceLibreSsl/include/Ec.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <mbedtls/des.h>
#include <mbedtls/md5.h>
#include <algorithm>
#include <array>
#include <initializer_list>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <random>
#include <source_location>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int RsaType = 6;
constexpr int EcType = 408;
constexpr int Secp256r1 = 415;
constexpr int Secp384r1 = 715;
constexpr int PointConversionUncompressed = 4;
constexpr int BioCommandMemPointer = 3;

constexpr int PemLibrary = 9;
constexpr int PemBadBase64Decode = 100;
constexpr int PemBadEndLine = 102;
constexpr int PemNoStartLine = 108;
constexpr int ErrorReasonAsn1Library = 13;
constexpr int PemNotDekInfo = 105;
constexpr int PemBadDecrypt = 101;
constexpr int PemBadIvChars = 103;
constexpr int PemBadPasswordRead = 104;
constexpr int PemUnsupportedEncryption = 114;
constexpr int EvpLibrary = 6;
constexpr int EvpBadDecrypt = 100;
constexpr int EvpWrongFinalBlockLength = 109;
constexpr int Asn1Library = 13;
constexpr int Pkcs12Library = 35;
constexpr int PemAsn1Lib = 13;
constexpr int Asn1DataIsWrong = 109;
constexpr int EvpUnsupportedKeylength = 123;
constexpr int EvpUnsupportedKeyDerivationFunction = 124;
constexpr int EvpUnsupportedPrf = 125;
constexpr int EvpUnsupportedSaltType = 126;
constexpr int EvpUnsupportedNumberOfRounds = 135;
constexpr int EvpDecodeError = 114;
constexpr int EvpKeygenFailure = 120;
constexpr int EvpUnknownPbeAlgorithm = 121;
constexpr int EvpCipherParameterError = 122;
constexpr int Pkcs12DecodeError = 101;
constexpr int Pkcs12AlgorCipherInitError = 115;
constexpr int Pkcs12CipherFinalError = 116;
constexpr int Pkcs12PbeCryptError = 117;
constexpr int PemNotEncrypted = 106;
constexpr int PemNotProcType = 107;
constexpr int Asn1TooLong = 155;
constexpr int EcLibrary = 16;
constexpr int ErrorReasonEcLibrary = 16;
constexpr int RsaLibrary = 4;
constexpr int ErrorReasonRsaLibrary = 4;
constexpr int Asn1NestedAsn1Error = 58;
constexpr int Asn1LengthMismatch = 62;
constexpr int Asn1FieldMissing = 121;
constexpr int Asn1IntegerTooLargeForLong = 128;
constexpr int Asn1TooLarge = 223;
constexpr int Asn1WrongTag = 168;

constexpr char RsaTraditionalPem[] =
    "-----BEGIN RSA PRIVATE KEY-----\n"
    "MIIEpQIBAAKCAQEAnSLmvsiTtm1KhSwaFmn9kbS7r8t2OakfpDVlVsA3/7Jxae/2\n"
    "tHdP3RBXtZstk/mguYOBEVEqZC4W0UZmDOurhu3JeqtVCMjhRMbB/e8VqwoVPVac\n"
    "GCWSYou5Kxg2cguwt83bE+AiDXk9dUyQlqUnAHgZiaKC7vp5DdxnpkucjERjppeL\n"
    "L2/ca694m3D2zsusS10ODTy+d1t6bj9zBH8Ap0bny38wskhER6GGR4LDX81iKHrM\n"
    "Dg7fzcLJB2g0pu0McxIq5VqHsPwpmqMgIEQRHIveWBU24fwKpMEI8fTzjDD0XcA2\n"
    "DFz9c5SfWd77MogCStgl6h9uj78BnFavGLZObQIDAQABAoIBAATZufOzr1OXRhCc\n"
    "TuXYObqQsKZ5ilm3TcG84DbwUgozkOqrPJtPf4icY4i4lIyXzQ1M8OP+9GcJQS0O\n"
    "lkHZ2H6ewnRl64cM5F9CH2TeR3XzJrqw/LqGFmGyXHHnGm8kyzyxPwz7AzIVRv9i\n"
    "8Kely3FpQ6iK+q2zz57M6eopNVjjCyQhYHLKeTUmU/sr2FHku6qEhjYAyL4ZKrtT\n"
    "cy50CTDsrCpYgpgAISSQuO6jlqO1qWFqmcyTWH0RUji353tGmj62CI0Yh1DLfWv+\n"
    "Ip3tDoQl1YFVNItur3XBvVE2wtq33Q4XdHWjBquowiO1dXrxMniBtorsRNs45Wk9\n"
    "all+LGUCgYEA1bvnBN8HddXDcW9XOQmyylpx9PYFR2c4qg79KuffLsPcv0b+eIhb\n"
    "tNDoLUiiyaXYhkBfQUvxuJxclmZaL/T2HyW0jIsbYeZR+IcU/anQouX0LTsv7b6z\n"
    "qnqo+5le8wL6dxLYubcxub8M6ILoRw4DZVEK9/+KxchEQvcUQ3gatQsCgYEAvDXK\n"
    "pWxB7mpzCOF2DoneGFLXAwFTNehJLbMilM9njW7B+Axz8i7k8xfVH+DRYzobsmPe\n"
    "5lq1YNhV9qRUObHTzuRMYBN/gb+uFlB6sjWziGHTl2c2y8chCKqC+RrSe1mq8HQ4\n"
    "RywbaFEC/ogM854Kssdp1eMjbgATh9WfGmWyxWcCgYEArKYDQBkUwqexH5Fr6KQf\n"
    "63tR8ClHLF2CFUTUVnNFAlaum0gyyJSFV7MkyWeSL8cq949KIsnA8XpFBCybj3+V\n"
    "zKU9igXYUaWl81bSqvEgmmWcb2kPF0HjicNZextx6mUugz8TGDmWDk/4kl0kWjlE\n"
    "nvPvI1Ml+wwBsAI8OR/smu8CgYEAoQFjWiBCRrLJtc8qL0XBuQ0k4m0/wd30vCOC\n"
    "ccr7ywH07T258nQrZ8n7iEnK1hffmbvV8zml8DMhVt09MB3wFA05SPdlHJndUzmF\n"
    "vO4zp3gIinzBY5H1sHQtluxbIyqSESFbA4e36oVjCltYuQ96F3aAE3k71d461vjo\n"
    "IqzdQgECgYEArHreTGO4wKEl4AfYmOOJsybL8xW2x557EEL8SOk/mopGYP3VNn5B\n"
    "8BfAK+eqgbjop6fE4PZDp2n37a402b4Upc7JQrInGpZwIlE/9bDTXFQWkS6Zny0A\n"
    "ncQjOJpY2aYydxnb/ujlEuAcSTyGQQIGamn93QrMtvB351dBVJaUJIM=\n"
    "-----END RSA PRIVATE KEY-----\n";

constexpr char RsaPkcs8Pem[] =
    "-----BEGIN PRIVATE KEY-----\n"
    "MIIEvwIBADANBgkqhkiG9w0BAQEFAASCBKkwggSlAgEAAoIBAQCdIua+yJO2bUqF\n"
    "LBoWaf2RtLuvy3Y5qR+kNWVWwDf/snFp7/a0d0/dEFe1my2T+aC5g4ERUSpkLhbR\n"
    "RmYM66uG7cl6q1UIyOFExsH97xWrChU9VpwYJZJii7krGDZyC7C3zdsT4CINeT11\n"
    "TJCWpScAeBmJooLu+nkN3GemS5yMRGOml4svb9xrr3ibcPbOy6xLXQ4NPL53W3pu\n"
    "P3MEfwCnRufLfzCySERHoYZHgsNfzWIoeswODt/NwskHaDSm7QxzEirlWoew/Cma\n"
    "oyAgRBEci95YFTbh/AqkwQjx9POMMPRdwDYMXP1zlJ9Z3vsyiAJK2CXqH26PvwGc\n"
    "Vq8Ytk5tAgMBAAECggEABNm587OvU5dGEJxO5dg5upCwpnmKWbdNwbzgNvBSCjOQ\n"
    "6qs8m09/iJxjiLiUjJfNDUzw4/70ZwlBLQ6WQdnYfp7CdGXrhwzkX0IfZN5HdfMm\n"
    "urD8uoYWYbJccecabyTLPLE/DPsDMhVG/2Lwp6XLcWlDqIr6rbPPnszp6ik1WOML\n"
    "JCFgcsp5NSZT+yvYUeS7qoSGNgDIvhkqu1NzLnQJMOysKliCmAAhJJC47qOWo7Wp\n"
    "YWqZzJNYfRFSOLfne0aaPrYIjRiHUMt9a/4ine0OhCXVgVU0i26vdcG9UTbC2rfd\n"
    "Dhd0daMGq6jCI7V1evEyeIG2iuxE2zjlaT1qWX4sZQKBgQDVu+cE3wd11cNxb1c5\n"
    "CbLKWnH09gVHZziqDv0q598uw9y/Rv54iFu00OgtSKLJpdiGQF9BS/G4nFyWZlov\n"
    "9PYfJbSMixth5lH4hxT9qdCi5fQtOy/tvrOqeqj7mV7zAvp3Eti5tzG5vwzoguhH\n"
    "DgNlUQr3/4rFyERC9xRDeBq1CwKBgQC8NcqlbEHuanMI4XYOid4YUtcDAVM16Ekt\n"
    "syKUz2eNbsH4DHPyLuTzF9Uf4NFjOhuyY97mWrVg2FX2pFQ5sdPO5ExgE3+Bv64W\n"
    "UHqyNbOIYdOXZzbLxyEIqoL5GtJ7WarwdDhHLBtoUQL+iAzzngqyx2nV4yNuABOH\n"
    "1Z8aZbLFZwKBgQCspgNAGRTCp7EfkWvopB/re1HwKUcsXYIVRNRWc0UCVq6bSDLI\n"
    "lIVXsyTJZ5Ivxyr3j0oiycDxekUELJuPf5XMpT2KBdhRpaXzVtKq8SCaZZxvaQ8X\n"
    "QeOJw1l7G3HqZS6DPxMYOZYOT/iSXSRaOUSe8+8jUyX7DAGwAjw5H+ya7wKBgQCh\n"
    "AWNaIEJGssm1zyovRcG5DSTibT/B3fS8I4JxyvvLAfTtPbnydCtnyfuIScrWF9+Z\n"
    "u9XzOaXwMyFW3T0wHfAUDTlI92Ucmd1TOYW87jOneAiKfMFjkfWwdC2W7FsjKpIR\n"
    "IVsDh7fqhWMKW1i5D3oXdoATeTvV3jrW+OgirN1CAQKBgQCset5MY7jAoSXgB9iY\n"
    "44mzJsvzFbbHnnsQQvxI6T+aikZg/dU2fkHwF8Ar56qBuOinp8Tg9kOnafftrjTZ\n"
    "vhSlzslCsicalnAiUT/1sNNcVBaRLpmfLQCdxCM4mljZpjJ3Gdv+6OUS4BxJPIZB\n"
    "AgZqaf3dCsy28HfnV0FUlpQkgw==\n"
    "-----END PRIVATE KEY-----\n";

constexpr char RsaPublicPem[] =
    "-----BEGIN PUBLIC KEY-----\n"
    "MIIBIjANBgkqhkiG9w0BAQEFAAOCAQ8AMIIBCgKCAQEAnSLmvsiTtm1KhSwaFmn9\n"
    "kbS7r8t2OakfpDVlVsA3/7Jxae/2tHdP3RBXtZstk/mguYOBEVEqZC4W0UZmDOur\n"
    "hu3JeqtVCMjhRMbB/e8VqwoVPVacGCWSYou5Kxg2cguwt83bE+AiDXk9dUyQlqUn\n"
    "AHgZiaKC7vp5DdxnpkucjERjppeLL2/ca694m3D2zsusS10ODTy+d1t6bj9zBH8A\n"
    "p0bny38wskhER6GGR4LDX81iKHrMDg7fzcLJB2g0pu0McxIq5VqHsPwpmqMgIEQR\n"
    "HIveWBU24fwKpMEI8fTzjDD0XcA2DFz9c5SfWd77MogCStgl6h9uj78BnFavGLZO\n"
    "bQIDAQAB\n"
    "-----END PUBLIC KEY-----\n";

constexpr char RsaEncryptedPem[] =
    "-----BEGIN ENCRYPTED PRIVATE KEY-----\n"
    "MIIFNTBfBgkqhkiG9w0BBQ0wUjAxBgkqhkiG9w0BBQwwJAQQp51CO2MWeBY6ue67\n"
    "IZb0ogICCAAwDAYIKoZIhvcNAgkFADAdBglghkgBZQMEASoEELZxp7IrkRO0AjPl\n"
    "k0zgylMEggTQwgNlrMH8UnklVVc4ZRoWdDWs7dn26Ol3fAxAX8iyMoiZjBX91DJi\n"
    "B+CrhQpCsLZr3V3uYtCrl6DzyqWaBKeTzMuC5XLVeFF0fuFC55IlGYA5QRD24ghp\n"
    "/DqXGssYDS0a5Sv5Ag6P94IWjX0hcuJkK6QOaavhdn4bmHnin5x1eig0u3ICLyMj\n"
    "bdfWziHfnQT1MTPDfaK/EjkPqFCdJx32V3gYF+eAbabLLz/FBtYTWCjVTlbuPMgz\n"
    "KhQFYokIIihaeeuYxhODLxy93iDFlbxO10tgHdl74kA/ZjEBE1+iHyiZCvHi3KCw\n"
    "Xq2Ykcq7xGLzZxE7HE2VTFJhrAiVEydk8fUTkkS0x7ezuYU0uz6P+L11eXJGPBCz\n"
    "0CvVqSyaAa/rkBpFfWS+lxnybtPJZKJx80q48T9viRqLZvitSoDsqpVARztNMC4X\n"
    "Sejt4sGGOx8Vf9EeMBTD7F8YCXekQWF9PPHVdyAmxrc7Hogkx7BdgL53flVdSKyB\n"
    "BJZI8oG2vdBnYArL1x7akl6CkCNXXvCwoeFHJXvXOO44H801V2443RKhxtsG+f5K\n"
    "syjcve/aHtpFsCii5oiViMqi7ankImmfhqDPBEP/6yE2WZvO6AsOlMZK6GGtaE5A\n"
    "lOQUYiDL/Zbih3dVl9GR4APP9FxWqTbKEF9jrU4nr1a0xaiqV6cb/uubW1+yLoK3\n"
    "tKmJoygT8l0nt7M4mu1Mia0I4GXut4UqygcUTQLfJHXp5uOFw8jLGWrPMADUf+zP\n"
    "is92hCbOElfXI6amxZVcNlOIb9/cj4IVvheu8EKESw5bUQY4FP8ctI5e4U2CZ0pZ\n"
    "mqFUanDbclga8Ap3lPRfspZk4FAevGJ7nILe9qHLstAgIBtEICZDhDPz7lTc/aUi\n"
    "HRg9SEMOS8QFJfkDezwrqx5G3rRoXSu1TsB0KhqALeCQT+EJKzTtETxsRuiLq4da\n"
    "apYHJ0NPZH9US5zz0FG0h2O6vPyk/Cen40DMCaUeM6os3X5g4Fr7EAQ0EyBc8YSd\n"
    "4tulIuZCXQOVSTEVSmujKUsXiDYuHdzgrIs21Kc9A3/rvky2kzpXvaLL8dMGe9oe\n"
    "Dch/kE/HeITR4W1/xu1p+pBPdYrh2aCeiIE110uZysvLZmKOnu/Ze4Jx4q0APffU\n"
    "ByzPMJEv5179ZRpCfJgo8xJIuoEX3EIssfnVtXFiB3wrdRR1GyLtn7z3Qr+v63kX\n"
    "LyuL0Vdy/Q/pGbcW1oytWY41LWHrofpPZMokfU8xeBlWgjqX53edetuDzKmjNCJD\n"
    "0xJFHIuokNwiA7ItXSbIbDj0aXIz19iDJocSA4dtROQiGIaubJC10w9Z2mRh6G9H\n"
    "TlyDd7X4R/0q+KoYGa81yfndIZD5PKE585oVJeOykZGJ00yQ95LkgFqjy8ZWCRFL\n"
    "apTBuIg1UiaeeB2CGBAOg0g2rQHjnz9xlSyMwA8vffGn/8ZrlVikiJOHRMOs61Fa\n"
    "ZADiEDFzDAsp6NErUCCv/GBXQySb/fgUpCLEugytblj17C/XVQSxMCeEaqrIxjZz\n"
    "hyE0Bhj/8PWwbrqnbfF7S5t4Cs30sttsFxuFdhQm2qxSsUpklr0t6ZoicJxVKgrS\n"
    "5hT14VmDF/8tZqsq2mHUfmQ1z7K2cFo0+mmPIECjk/aXjTkJ6h4mou0=\n"
    "-----END ENCRYPTED PRIVATE KEY-----\n";

constexpr char EncryptedHeaderPem[] =
    "-----BEGIN RSA PRIVATE KEY-----\n"
    "Proc-Type: 4,ENCRYPTED\n"
    "DEK-Info: AES-256-CBC,5D92A8FE0AB34C041BEA60A4C16162FC\n"
    "\n"
    "gdF0NqYlgIOCD9E5EYDdckZ7x6fNI9rUzDNpNUGEtKOIRsM6zEJ5WeAgDHykETce\n"
    "-----END RSA PRIVATE KEY-----\n";

constexpr char Ec256TraditionalPem[] =
    "-----BEGIN EC PRIVATE KEY-----\n"
    "MHcCAQEEIOZ0M+PsasxBSfk/jJ+dOU1Bdgox1HuCiVjtl263ICRioAoGCCqGSM49\n"
    "AwEHoUQDQgAEUpDDG/3eJ9WJVuhEq5TaIe2McFF3dNTmAPJ2qztFmM11iKzCDcvm\n"
    "a07gSpW8Nd08VMf3npszrIKJU0Ar/ucVLw==\n"
    "-----END EC PRIVATE KEY-----\n";

constexpr char Ec256Pkcs8Pem[] =
    "-----BEGIN PRIVATE KEY-----\n"
    "MIGHAgEAMBMGByqGSM49AgEGCCqGSM49AwEHBG0wawIBAQQg5nQz4+xqzEFJ+T+M\n"
    "n505TUF2CjHUe4KJWO2XbrcgJGKhRANCAARSkMMb/d4n1YlW6ESrlNoh7YxwUXd0\n"
    "1OYA8narO0WYzXWIrMINy+ZrTuBKlbw13TxUx/eemzOsgolTQCv+5xUv\n"
    "-----END PRIVATE KEY-----\n";

constexpr char Ec256PublicPem[] =
    "-----BEGIN PUBLIC KEY-----\n"
    "MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAEUpDDG/3eJ9WJVuhEq5TaIe2McFF3\n"
    "dNTmAPJ2qztFmM11iKzCDcvma07gSpW8Nd08VMf3npszrIKJU0Ar/ucVLw==\n"
    "-----END PUBLIC KEY-----\n";

constexpr char Ec384TraditionalPem[] =
    "-----BEGIN EC PRIVATE KEY-----\n"
    "MIGkAgEBBDB+L65HRJai1swlPMbKL/9g0g5AUI5O0xR9p3RdmWe5uSAxlKhcJzgB\n"
    "tZaKrsD/kIOgBwYFK4EEACKhZANiAASxbuwhNc9XvYhcTA+B4wzhuMEYWt0QiQvL\n"
    "EGG6BSkMj7v4EYCxJMfyNsp8oG+wVdA21ZhTl0HFImjTw27GZbd+ILM9Ll7BRmfI\n"
    "zGsBjgjQehRAfaYCz7mg+RSzoYzxkG0=\n"
    "-----END EC PRIVATE KEY-----\n";

constexpr char Ec384Pkcs8Pem[] =
    "-----BEGIN PRIVATE KEY-----\n"
    "MIG2AgEAMBAGByqGSM49AgEGBSuBBAAiBIGeMIGbAgEBBDB+L65HRJai1swlPMbK\n"
    "L/9g0g5AUI5O0xR9p3RdmWe5uSAxlKhcJzgBtZaKrsD/kIOhZANiAASxbuwhNc9X\n"
    "vYhcTA+B4wzhuMEYWt0QiQvLEGG6BSkMj7v4EYCxJMfyNsp8oG+wVdA21ZhTl0HF\n"
    "ImjTw27GZbd+ILM9Ll7BRmfIzGsBjgjQehRAfaYCz7mg+RSzoYzxkG0=\n"
    "-----END PRIVATE KEY-----\n";

constexpr char Ec384PublicPem[] =
    "-----BEGIN PUBLIC KEY-----\n"
    "MHYwEAYHKoZIzj0CAQYFK4EEACIDYgAEsW7sITXPV72IXEwPgeMM4bjBGFrdEIkL\n"
    "yxBhugUpDI+7+BGAsSTH8jbKfKBvsFXQNtWYU5dBxSJo08NuxmW3fiCzPS5ewUZn\n"
    "yMxrAY4I0HoUQH2mAs+5oPkUs6GM8ZBt\n"
    "-----END PUBLIC KEY-----\n";

constexpr char Ec256Pkcs8InRsaLabelPem[] =
    "-----BEGIN RSA PRIVATE KEY-----\n"
    "MIGHAgEAMBMGByqGSM49AgEGCCqGSM49AwEHBG0wawIBAQQg5nQz4+xqzEFJ+T+M\n"
    "n505TUF2CjHUe4KJWO2XbrcgJGKhRANCAARSkMMb/d4n1YlW6ESrlNoh7YxwUXd0\n"
    "1OYA8narO0WYzXWIrMINy+ZrTuBKlbw13TxUx/eemzOsgolTQCv+5xUv\n"
    "-----END RSA PRIVATE KEY-----\n";

constexpr char RsaPkcs8InEcLabelPem[] =
    "-----BEGIN EC PRIVATE KEY-----\n"
    "MIIEvwIBADANBgkqhkiG9w0BAQEFAASCBKkwggSlAgEAAoIBAQCdIua+yJO2bUqF\n"
    "LBoWaf2RtLuvy3Y5qR+kNWVWwDf/snFp7/a0d0/dEFe1my2T+aC5g4ERUSpkLhbR\n"
    "RmYM66uG7cl6q1UIyOFExsH97xWrChU9VpwYJZJii7krGDZyC7C3zdsT4CINeT11\n"
    "TJCWpScAeBmJooLu+nkN3GemS5yMRGOml4svb9xrr3ibcPbOy6xLXQ4NPL53W3pu\n"
    "P3MEfwCnRufLfzCySERHoYZHgsNfzWIoeswODt/NwskHaDSm7QxzEirlWoew/Cma\n"
    "oyAgRBEci95YFTbh/AqkwQjx9POMMPRdwDYMXP1zlJ9Z3vsyiAJK2CXqH26PvwGc\n"
    "Vq8Ytk5tAgMBAAECggEABNm587OvU5dGEJxO5dg5upCwpnmKWbdNwbzgNvBSCjOQ\n"
    "6qs8m09/iJxjiLiUjJfNDUzw4/70ZwlBLQ6WQdnYfp7CdGXrhwzkX0IfZN5HdfMm\n"
    "urD8uoYWYbJccecabyTLPLE/DPsDMhVG/2Lwp6XLcWlDqIr6rbPPnszp6ik1WOML\n"
    "JCFgcsp5NSZT+yvYUeS7qoSGNgDIvhkqu1NzLnQJMOysKliCmAAhJJC47qOWo7Wp\n"
    "YWqZzJNYfRFSOLfne0aaPrYIjRiHUMt9a/4ine0OhCXVgVU0i26vdcG9UTbC2rfd\n"
    "Dhd0daMGq6jCI7V1evEyeIG2iuxE2zjlaT1qWX4sZQKBgQDVu+cE3wd11cNxb1c5\n"
    "CbLKWnH09gVHZziqDv0q598uw9y/Rv54iFu00OgtSKLJpdiGQF9BS/G4nFyWZlov\n"
    "9PYfJbSMixth5lH4hxT9qdCi5fQtOy/tvrOqeqj7mV7zAvp3Eti5tzG5vwzoguhH\n"
    "DgNlUQr3/4rFyERC9xRDeBq1CwKBgQC8NcqlbEHuanMI4XYOid4YUtcDAVM16Ekt\n"
    "syKUz2eNbsH4DHPyLuTzF9Uf4NFjOhuyY97mWrVg2FX2pFQ5sdPO5ExgE3+Bv64W\n"
    "UHqyNbOIYdOXZzbLxyEIqoL5GtJ7WarwdDhHLBtoUQL+iAzzngqyx2nV4yNuABOH\n"
    "1Z8aZbLFZwKBgQCspgNAGRTCp7EfkWvopB/re1HwKUcsXYIVRNRWc0UCVq6bSDLI\n"
    "lIVXsyTJZ5Ivxyr3j0oiycDxekUELJuPf5XMpT2KBdhRpaXzVtKq8SCaZZxvaQ8X\n"
    "QeOJw1l7G3HqZS6DPxMYOZYOT/iSXSRaOUSe8+8jUyX7DAGwAjw5H+ya7wKBgQCh\n"
    "AWNaIEJGssm1zyovRcG5DSTibT/B3fS8I4JxyvvLAfTtPbnydCtnyfuIScrWF9+Z\n"
    "u9XzOaXwMyFW3T0wHfAUDTlI92Ucmd1TOYW87jOneAiKfMFjkfWwdC2W7FsjKpIR\n"
    "IVsDh7fqhWMKW1i5D3oXdoATeTvV3jrW+OgirN1CAQKBgQCset5MY7jAoSXgB9iY\n"
    "44mzJsvzFbbHnnsQQvxI6T+aikZg/dU2fkHwF8Ar56qBuOinp8Tg9kOnafftrjTZ\n"
    "vhSlzslCsicalnAiUT/1sNNcVBaRLpmfLQCdxCM4mljZpjJ3Gdv+6OUS4BxJPIZB\n"
    "AgZqaf3dCsy28HfnV0FUlpQkgw==\n"
    "-----END EC PRIVATE KEY-----\n";

constexpr char CertificatePem[] =
    "-----BEGIN CERTIFICATE-----\n"
    "QUJDREVG\n"
    "-----END CERTIFICATE-----\n";

constexpr char RsaPublicKeyLabelPem[] =
    "-----BEGIN RSA PUBLIC KEY-----\n"
    "QUJDREVG\n"
    "-----END RSA PUBLIC KEY-----\n";

constexpr char RsaPssPrivateKeyLabelPem[] =
    "-----BEGIN RSA-PSS PRIVATE KEY-----\n"
    "QUJDREVG\n"
    "-----END RSA-PSS PRIVATE KEY-----\n";

constexpr char UnknownPrivateKeyLabelPem[] =
    "-----BEGIN FOO PRIVATE KEY-----\n"
    "QUJDREVG\n"
    "-----END FOO PRIVATE KEY-----\n";

constexpr char Ed25519PrivateKeyLabelPem[] =
    "-----BEGIN ED25519 PRIVATE KEY-----\n"
    "QUJDREVG\n"
    "-----END ED25519 PRIVATE KEY-----\n";

constexpr char DsaPrivateKeyLabelPem[] =
    "-----BEGIN DSA PRIVATE KEY-----\n"
    "QUJDREVG\n"
    "-----END DSA PRIVATE KEY-----\n";

constexpr char CorruptEcPrivateKeyPem[] =
    "-----BEGIN EC PRIVATE KEY-----\n"
    "QUJDREVG\n"
    "-----END EC PRIVATE KEY-----\n";

constexpr char UnknownHeaderPem[] =
    "-----BEGIN RSA PRIVATE KEY-----\n"
    "Foo: bar\n"
    "\n"
    "QUJDREVG\n"
    "-----END RSA PRIVATE KEY-----\n";

constexpr char MicOnlyHeaderPem[] =
    "-----BEGIN RSA PRIVATE KEY-----\n"
    "Proc-Type: 4,MIC-ONLY\n"
    "\n"
    "QUJDREVG\n"
    "-----END RSA PRIVATE KEY-----\n";

constexpr char MissingDekInfoPem[] =
    "-----BEGIN RSA PRIVATE KEY-----\n"
    "Proc-Type: 4,ENCRYPTED\n"
    "\n"
    "QUJDREVG\n"
    "-----END RSA PRIVATE KEY-----\n";

constexpr char WrongVersionHeaderPem[] =
    "-----BEGIN RSA PRIVATE KEY-----\n"
    "Proc-Type: 5,ENCRYPTED\n"
    "\n"
    "QUJDREVG\n"
    "-----END RSA PRIVATE KEY-----\n";

constexpr char MissingCommaHeaderPem[] =
    "-----BEGIN RSA PRIVATE KEY-----\n"
    "Proc-Type: 4;ENCRYPTED\n"
    "\n"
    "QUJDREVG\n"
    "-----END RSA PRIVATE KEY-----\n";

constexpr char EmptyRecordPem[] =
    "-----BEGIN PRIVATE KEY-----\n"
    "-----END PRIVATE KEY-----\n";

constexpr char GarbagePkcs8RecordPem[] =
    "-----BEGIN PRIVATE KEY-----\n"
    "QUJDREVG\n"
    "-----END PRIVATE KEY-----\n";

constexpr const char* EncryptedEc256Pems[] = {
    "-----BEGIN EC PRIVATE KEY-----\n"
    "Proc-Type: 4,ENCRYPTED\n"
    "DEK-Info: AES-128-CBC,63098F04841E8104E0C2DEF8F7251E01\n"
    "\n"
    "qQFjG03tHbPGSmgFepm6G/uwKd1XxfGF1IpEGitJm+kAfljegvYd2GHq6R9d/kAj\n"
    "67IFQ7E28F9jpt1mBYGjucf4SOTsdiwaL0czp8q8GnH30M4lidWCwZAaA+igwpgQ\n"
    "A6T3WHlW314ZJWLV6q4+F6+8/eyZwSk3etVZhnfp8Ug=\n"
    "-----END EC PRIVATE KEY-----\n",
    "-----BEGIN EC PRIVATE KEY-----\n"
    "Proc-Type: 4,ENCRYPTED\n"
    "DEK-Info: AES-192-CBC,BE4A71D8C179871A220B4466C3AACA38\n"
    "\n"
    "Td49eKFZSzHia+G4MpfN/L2hAjrluC+lBx45HVDLnDLdY8nL8ZJGFN2XryzQBUWG\n"
    "mBpKpnw3KQHpIjvwuDuovF3BZp6zPyWznTTV9GRH6lFz1O3CgIUbz9MXOOb5bcf4\n"
    "mjrC+/7JTs1fqnIrQHfQF/NKeAVHnNorvkbFVkkaRKc=\n"
    "-----END EC PRIVATE KEY-----\n",
    "-----BEGIN EC PRIVATE KEY-----\n"
    "Proc-Type: 4,ENCRYPTED\n"
    "DEK-Info: AES-256-CBC,41AE88FD5BDFAF0F1C0E9122656C9D1D\n"
    "\n"
    "qvRJplbMfsMoZ9UhfUUs+gh44+apLFl5mGaxhzdL3X+tt/B1rZBd5ICbCXYQC2u3\n"
    "UjF5Vn2wP/eETNPu7dUocMpxoEcNChc5SxdD+HJOwpN0NgO59WrxfVG38cg+LiCe\n"
    "lrBDSJ9UsXePeAheVZyWTtCc7MH3V4rRJAIayYohicM=\n"
    "-----END EC PRIVATE KEY-----\n",
    "-----BEGIN EC PRIVATE KEY-----\n"
    "Proc-Type: 4,ENCRYPTED\n"
    "DEK-Info: AES-128-CFB,F91D0D3AAD394390BEAB63E03CC6C776\n"
    "\n"
    "AuZWE0VW+Qu403bjbTTDKpXw25pvnmeSD6IWCNWObEb7kwPtxhMe1mU4QP2Kwb2r\n"
    "6X2JTqJJgPTwRSMSIvXPINyzQb0Ea3ZKq+IK4Yhkm/8WayAK2OK/VDywGT2KDmBU\n"
    "XTMiJByQGmnuuFjkcrj9iQqerrk8RQLdxA==\n"
    "-----END EC PRIVATE KEY-----\n",
    "-----BEGIN EC PRIVATE KEY-----\n"
    "Proc-Type: 4,ENCRYPTED\n"
    "DEK-Info: AES-256-CFB8,45484333ACED1B40230B7B98233F25E2\n"
    "\n"
    "2lkm6zhXdawep1hKBER7/yDaxJ+99btUIcVXbICGI55US2PMLkZhMn33OtAP9yRl\n"
    "iXUp4oFUmBNzkZyTYlHj3rFDowdPzaCgzEoAzs3flG094vB1Kk1E0ChZnQ7CHi6p\n"
    "DLBXnDLs1uKF5vqoJSMBQSsZNWrjjP4qAg==\n"
    "-----END EC PRIVATE KEY-----\n",
    "-----BEGIN EC PRIVATE KEY-----\n"
    "Proc-Type: 4,ENCRYPTED\n"
    "DEK-Info: AES-192-OFB,A05A24A2161DDB0B5D0C137AD88B48CC\n"
    "\n"
    "jleSOflESTYGZ3aE80q2q2J2ruZP0vGGNgViSKp9DTCDmuamOAOH/DZbwNAwgeUP\n"
    "BPcIENg7hIP3Z0DuHjNdGosg3Glpv5DEIB+uExwtcnRvD1CLUlwL/IzuZOFFgP80\n"
    "961a3Bm86R3EDI/eCJthdHBDRRmfWeqvlg==\n"
    "-----END EC PRIVATE KEY-----\n",
    "-----BEGIN EC PRIVATE KEY-----\n"
    "Proc-Type: 4,ENCRYPTED\n"
    "DEK-Info: AES-256-CTR,D0B2143F0DD5F6F81DA4105D6C0A6EC9\n"
    "\n"
    "lQT82LF5pNKklggfxt+ErP8K+lmcEzml+YaJlDmklVyMxXQD9TRjG9f9TcrsEUqE\n"
    "bo+mxw0aQJLqg8bkRy55RDF4i69E2T4LSaY6pS2yXfzQcNXlx8UOlZtgilFlM5di\n"
    "Uv8F4IsZBCtrzRbaOZvzOUAYZ+nq83VZ+g==\n"
    "-----END EC PRIVATE KEY-----\n",
    "-----BEGIN EC PRIVATE KEY-----\n"
    "Proc-Type: 4,ENCRYPTED\n"
    "DEK-Info: DES-EDE3-CBC,4794A12BF9A6A6FA\n"
    "\n"
    "3DUeXe89Tnqedh629142DAo5u79MdYLfevqq1aSeotmdRn+4uly0oR1FX+PpSVUA\n"
    "7frN71Iu3LLwV/Kbx4MqSFp7/Me2EcCH9ES8FkpKNaTAVtDL9gMcxNoZHXrkcASE\n"
    "7gyPncJpBT8rUQUYlGyy7vZPyeqE6J4FDEjQLo+7Fcc=\n"
    "-----END EC PRIVATE KEY-----\n",
    "-----BEGIN EC PRIVATE KEY-----\n"
    "Proc-Type: 4,ENCRYPTED\n"
    "DEK-Info: DES-EDE-CBC,16A2D9F0546DD1EF\n"
    "\n"
    "juBor9V/eDefq5p7WE3NbvPTb38m5J1RuLsbZzwBfO6eOmi8QBaZITkYgZnALL5b\n"
    "mRKwMOYx0Oxnu5JmPAiFBtSuVfxbzpdnEFXRVck735+OfianXltCs3nxD5fwAS8V\n"
    "zfJbrG2zyAJVXow3HfQnbomubiC2mif1g6osYM4O7Oc=\n"
    "-----END EC PRIVATE KEY-----\n",
};

constexpr char Pkcs8Aes128Sha1Pem[] =
    "-----BEGIN ENCRYPTED PRIVATE KEY-----\n"
    "MIHmMFEGCSqGSIb3DQEFDTBEMCMGCSqGSIb3DQEFDDAWBBCWkq/9K3Gt6LJXmnK0\n"
    "Ha+oAgID6DAdBglghkgBZQMEAQIEENw/BlaJdXjM1nbtOvUrft4EgZBCnu1mtU6P\n"
    "cxhLRABaBF233kZ7ye/RMgtLDvmTaqw0U074+b0ClrYQslkVygQ4v8zlvTiw8pqP\n"
    "MbhFRCWY6KN9jVqYzcI3JeU6W54/ATfEQcdut9IfEs1hr4Lu26acCTQuQd78D1vS\n"
    "v28mQcb6GgReWZaNR6r0nodtSQkbM27qaVUvjHoHfYjnGxptiT89JxI=\n"
    "-----END ENCRYPTED PRIVATE KEY-----\n";

constexpr char Pkcs8Aes192Sha512Pem[] =
    "-----BEGIN ENCRYPTED PRIVATE KEY-----\n"
    "MIH0MF8GCSqGSIb3DQEFDTBSMDEGCSqGSIb3DQEFDDAkBBAxDy5EIH+RW1eKo2bO\n"
    "M+DsAgID6DAMBggqhkiG9w0CCwUAMB0GCWCGSAFlAwQBFgQQ1orwp8We5tjmcQaQ\n"
    "19rnsgSBkIHdhXqsTUfHHV7/qxQS0Q3WC7Y+7mydfxQ206YD1SvZR0kgkKwBj7io\n"
    "+5pshe+SUEUn5g3hgMJQYxtzTbG30td0C0M+NI7i2zFTKCf04EU8C4lPqZw6Tgw5\n"
    "XXrKRbpVx6QXAfLK1rIZQHYRGqBawWUQtIrWU8W3YajaToDRjGmV/IYKdSsxhBKB\n"
    "lKbkdCrAuQ==\n"
    "-----END ENCRYPTED PRIVATE KEY-----\n";

constexpr char Pkcs8Aes256Sha256Pem[] =
    "-----BEGIN ENCRYPTED PRIVATE KEY-----\n"
    "MIH0MF8GCSqGSIb3DQEFDTBSMDEGCSqGSIb3DQEFDDAkBBAkEbCR46ode4vBPs0o\n"
    "YcWBAgID6DAMBggqhkiG9w0CCQUAMB0GCWCGSAFlAwQBKgQQlclcCLa4MB8JjKrU\n"
    "VI0oqQSBkDuJT7qYEZkpHDbbUfI4w8Yp5kOIsMkGLw7bV+QwNfMBqyZQtnfEG34n\n"
    "MoDEDs2gPJXbSek14y4kUIR3kfNrkQ/cCeYC5XAF+pgSP6bENrIPHDN7iF+jBg6K\n"
    "P5sJBr/5jdbjErRDx0cMo+zvVAaO4LEOAJAqnVyg9/4SHVfy0l4aGyx7N+jYy9o7\n"
    "/0v4hIWzNA==\n"
    "-----END ENCRYPTED PRIVATE KEY-----\n";

constexpr char Pkcs8Aes256Sha224Pem[] =
    "-----BEGIN ENCRYPTED PRIVATE KEY-----\n"
    "MIH0MF8GCSqGSIb3DQEFDTBSMDEGCSqGSIb3DQEFDDAkBBDesRLukD2lMOBcojBU\n"
    "WxHwAgID6DAMBggqhkiG9w0CCAUAMB0GCWCGSAFlAwQBKgQQICD4Ib+4NQDmrAEH\n"
    "gDp7jQSBkI9GW+IF0CDY9DWUbv35etAA3OAmW3HMmB2AiwBSDtfdBOvXicg9zjJU\n"
    "sKo20dn9KXFVzRZLp1rtHl1CkqM0VdtjxVdkp3Bet4c4lrqSCAT/3c97ltw1j9AC\n"
    "m/SA/4fHM2SnewWuo2tuHMhuwPI7A3t+xlpHVXRjQmGTew6v1XvqsfNmeKdv3no5\n"
    "pWD94bT/eQ==\n"
    "-----END ENCRYPTED PRIVATE KEY-----\n";

constexpr char Pkcs8DesEde3Sha384Pem[] =
    "-----BEGIN ENCRYPTED PRIVATE KEY-----\n"
    "MIHrMFYGCSqGSIb3DQEFDTBJMDEGCSqGSIb3DQEFDDAkBBDMOzoABpJ+kV4sZEnp\n"
    "1WV7AgID6DAMBggqhkiG9w0CCgUAMBQGCCqGSIb3DQMHBAh+GPKNhdnumgSBkG1V\n"
    "HZfquJTUioa6F5Z0TeM8H/vhYilPNYS/aQmR0ApIVsR19/ENzcbCfe+ySmd2F/Gx\n"
    "Gh1t4PHoBvPvj16iPTJRFNeOVIpgqFoOREa0vlDQI1g9Wqlk0dQ5Rx5D1bO4MWnB\n"
    "uavKFUtg5VoV762IenP0fylfKWnnuEVvMYlNnZAF3V4ZgHPV3zib0Ea+3xrAAg==\n"
    "-----END ENCRYPTED PRIVATE KEY-----\n";

constexpr char Pkcs8Aes128Md5Pem[] =
    "-----BEGIN ENCRYPTED PRIVATE KEY-----\n"
    "MIH0MF8GCSqGSIb3DQEFDTBSMDEGCSqGSIb3DQEFDDAkBBDBhxNMxZLopsrYF5G5\n"
    "cbGzAgID6DAMBggqhkiG9w0CBgUAMB0GCWCGSAFlAwQBAgQQVNSqNXQXPi4Xvyc+\n"
    "ZpeE7gSBkGrzQYU4/Zl+q5ti/AJp2NE/xdLOtNQoUAbORe59T4WPKHtZ9dhlR+kY\n"
    "GsQzZBwdkKaDeNvMrIckAOp+0ar4bEmjqUOxAUU5ulSJU9AkUYLbWyI59dw5UeSw\n"
    "i0pmeEbuh14V6T9gsRwwqSbI/T9hsmDCTPvHIzPvHlUXJCqJAqjBHDe8l8YCVVAZ\n"
    "TiSMH5wktg==\n"
    "-----END ENCRYPTED PRIVATE KEY-----\n";

constexpr char Pkcs8Pkcs12TripleDesPem[] =
    "-----BEGIN ENCRYPTED PRIVATE KEY-----\n"
    "MIGxMBwGCiqGSIb3DQEMAQMwDgQIYEiQyYD6BD0CAggABIGQEgdmdmBGiwYGGDAb\n"
    "vKRXzf7A0qldUpORt4gLPWMto/+6/5ZIaovPkXtYpKrFR/adN5SB52q7URyxu5bG\n"
    "HEiXnvaO2d/JDnLS+LeaOkdkKxyddxiVmVBJCXF4lQJCyqXIQDPrAuYv6GgsIH3S\n"
    "cOIpJ1PKX13+smt1JcxCKoR2BeAod/fmJHeVxBfSbDqPN0mT\n"
    "-----END ENCRYPTED PRIVATE KEY-----\n";

constexpr char Pkcs8KeyLengthPem[] =
    "-----BEGIN ENCRYPTED PRIVATE KEY-----\n"
    "MIH3MGIGCSqGSIb3DQEFDTBVMDQGCSqGSIb3DQEFDDAnBBAf2q9VlVjMmFEQay7t\n"
    "vrcJAgIIAAIBIDAMBggqhkiG9w0CCQUAMB0GCWCGSAFlAwQBKgQQdEi+w+XPpU7o\n"
    "Gj1kAlJrdgSBkOTuEQhlYwHGcyCCBdndNmYfmuGK6mTlBILI3un5LXHwEl8bKOFM\n"
    "an9ddMGnDqpq4hmbUXfavzu0lHSkdpoAWgs8cXUruOY4rUzkgpD6kuYMXPbnAJiB\n"
    "IIjXmwPf1XPV2cgks3r4N+JIY22QyMHIZQnHHuDi8FJ3/ga6Aequr7fCK78yZYOH\n"
    "vI4hQpFKgLm5yQ==\n"
    "-----END ENCRYPTED PRIVATE KEY-----\n";

constexpr char Pkcs8HugeKeyLengthPem[] =
    "-----BEGIN ENCRYPTED PRIVATE KEY-----\n"
    "MIH/MGoGCSqGSIb3DQEFDTBdMDwGCSqGSIb3DQEFDDAvBBAf2q9VlVjMmFEQay7t\n"
    "vrcJAgIIAAIJAQAAAAAAAAAgMAwGCCqGSIb3DQIJBQAwHQYJYIZIAWUDBAEqBBB0\n"
    "SL7D5c+lTugaPWQCUmt2BIGQ5O4RCGVjAcZzIIIF2d02Zh+a4YrqZOUEgsje6fkt\n"
    "cfASXxso4Uxqf110wacOqmriGZtRd9q/O7SUdKR2mgBaCzxxdSu45jitTOSCkPqS\n"
    "5gxc9ucAmIEgiNebA9/Vc9XZyCSzevg34khjbZDIwchlCcce4OLwUnf+BroB6q6v\n"
    "t8IrvzJlg4e8jiFCkUqAubnJ\n"
    "-----END ENCRYPTED PRIVATE KEY-----\n";

constexpr char Pkcs8WrongKeyLengthPem[] =
    "-----BEGIN ENCRYPTED PRIVATE KEY-----\n"
    "MIH3MGIGCSqGSIb3DQEFDTBVMDQGCSqGSIb3DQEFDDAnBBAf2q9VlVjMmFEQay7t\n"
    "vrcJAgIIAAIBEDAMBggqhkiG9w0CCQUAMB0GCWCGSAFlAwQBKgQQdEi+w+XPpU7o\n"
    "Gj1kAlJrdgSBkOTuEQhlYwHGcyCCBdndNmYfmuGK6mTlBILI3un5LXHwEl8bKOFM\n"
    "an9ddMGnDqpq4hmbUXfavzu0lHSkdpoAWgs8cXUruOY4rUzkgpD6kuYMXPbnAJiB\n"
    "IIjXmwPf1XPV2cgks3r4N+JIY22QyMHIZQnHHuDi8FJ3/ga6Aequr7fCK78yZYOH\n"
    "vI4hQpFKgLm5yQ==\n"
    "-----END ENCRYPTED PRIVATE KEY-----\n";

constexpr char Pkcs8UnknownPbePem[] =
    "-----BEGIN ENCRYPTED PRIVATE KEY-----\n"
    "MIHuMFkGAyoDBDBSMDEGCSqGSIb3DQEFDDAkBBAf2q9VlVjMmFEQay7tvrcJAgII\n"
    "ADAMBggqhkiG9w0CCQUAMB0GCWCGSAFlAwQBKgQQdEi+w+XPpU7oGj1kAlJrdgSB\n"
    "kOTuEQhlYwHGcyCCBdndNmYfmuGK6mTlBILI3un5LXHwEl8bKOFMan9ddMGnDqpq\n"
    "4hmbUXfavzu0lHSkdpoAWgs8cXUruOY4rUzkgpD6kuYMXPbnAJiBIIjXmwPf1XPV\n"
    "2cgks3r4N+JIY22QyMHIZQnHHuDi8FJ3/ga6Aequr7fCK78yZYOHvI4hQpFKgLm5\n"
    "yQ==\n"
    "-----END ENCRYPTED PRIVATE KEY-----\n";

constexpr char Pkcs8UnknownPrfPem[] =
    "-----BEGIN ENCRYPTED PRIVATE KEY-----\n"
    "MIH0MF8GCSqGSIb3DQEFDTBSMDEGCSqGSIb3DQEFDDAkBBAf2q9VlVjMmFEQay7t\n"
    "vrcJAgIIADAMBggqhkiG9w0CIAUAMB0GCWCGSAFlAwQBKgQQdEi+w+XPpU7oGj1k\n"
    "AlJrdgSBkOTuEQhlYwHGcyCCBdndNmYfmuGK6mTlBILI3un5LXHwEl8bKOFMan9d\n"
    "dMGnDqpq4hmbUXfavzu0lHSkdpoAWgs8cXUruOY4rUzkgpD6kuYMXPbnAJiBIIjX\n"
    "mwPf1XPV2cgks3r4N+JIY22QyMHIZQnHHuDi8FJ3/ga6Aequr7fCK78yZYOHvI4h\n"
    "QpFKgLm5yQ==\n"
    "-----END ENCRYPTED PRIVATE KEY-----\n";

constexpr char Pkcs8ZeroIterationsPem[] =
    "-----BEGIN ENCRYPTED PRIVATE KEY-----\n"
    "MIHzMF4GCSqGSIb3DQEFDTBRMDAGCSqGSIb3DQEFDDAjBBAf2q9VlVjMmFEQay7t\n"
    "vrcJAgEAMAwGCCqGSIb3DQIJBQAwHQYJYIZIAWUDBAEqBBB0SL7D5c+lTugaPWQC\n"
    "Umt2BIGQ5O4RCGVjAcZzIIIF2d02Zh+a4YrqZOUEgsje6fktcfASXxso4Uxqf110\n"
    "wacOqmriGZtRd9q/O7SUdKR2mgBaCzxxdSu45jitTOSCkPqS5gxc9ucAmIEgiNeb\n"
    "A9/Vc9XZyCSzevg34khjbZDIwchlCcce4OLwUnf+BroB6q6vt8IrvzJlg4e8jiFC\n"
    "kUqAubnJ\n"
    "-----END ENCRYPTED PRIVATE KEY-----\n";

constexpr char Pkcs8ShortIvPem[] =
    "-----BEGIN ENCRYPTED PRIVATE KEY-----\n"
    "MIHzMF4GCSqGSIb3DQEFDTBRMDEGCSqGSIb3DQEFDDAkBBAf2q9VlVjMmFEQay7t\n"
    "vrcJAgIIADAMBggqhkiG9w0CCQUAMBwGCWCGSAFlAwQBKgQPdEi+w+XPpU7oGj1k\n"
    "AlJrBIGQ5O4RCGVjAcZzIIIF2d02Zh+a4YrqZOUEgsje6fktcfASXxso4Uxqf110\n"
    "wacOqmriGZtRd9q/O7SUdKR2mgBaCzxxdSu45jitTOSCkPqS5gxc9ucAmIEgiNeb\n"
    "A9/Vc9XZyCSzevg34khjbZDIwchlCcce4OLwUnf+BroB6q6vt8IrvzJlg4e8jiFC\n"
    "kUqAubnJ\n"
    "-----END ENCRYPTED PRIVATE KEY-----\n";

constexpr char Pkcs8NullIvPem[] =
    "-----BEGIN ENCRYPTED PRIVATE KEY-----\n"
    "MIHkME8GCSqGSIb3DQEFDTBCMDEGCSqGSIb3DQEFDDAkBBAf2q9VlVjMmFEQay7t\n"
    "vrcJAgIIADAMBggqhkiG9w0CCQUAMA0GCWCGSAFlAwQBKgUABIGQ5O4RCGVjAcZz\n"
    "IIIF2d02Zh+a4YrqZOUEgsje6fktcfASXxso4Uxqf110wacOqmriGZtRd9q/O7SU\n"
    "dKR2mgBaCzxxdSu45jitTOSCkPqS5gxc9ucAmIEgiNebA9/Vc9XZyCSzevg34khj\n"
    "bZDIwchlCcce4OLwUnf+BroB6q6vt8IrvzJlg4e8jiFCkUqAubnJ\n"
    "-----END ENCRYPTED PRIVATE KEY-----\n";

constexpr char Pkcs8UnknownKdfPem[] =
    "-----BEGIN ENCRYPTED PRIVATE KEY-----\n"
    "MIH0MF8GCSqGSIb3DQEFDTBSMDEGCSqGSIb3DQEFDjAkBBAf2q9VlVjMmFEQay7t\n"
    "vrcJAgIIADAMBggqhkiG9w0CCQUAMB0GCWCGSAFlAwQBKgQQdEi+w+XPpU7oGj1k\n"
    "AlJrdgSBkOTuEQhlYwHGcyCCBdndNmYfmuGK6mTlBILI3un5LXHwEl8bKOFMan9d\n"
    "dMGnDqpq4hmbUXfavzu0lHSkdpoAWgs8cXUruOY4rUzkgpD6kuYMXPbnAJiBIIjX\n"
    "mwPf1XPV2cgks3r4N+JIY22QyMHIZQnHHuDi8FJ3/ga6Aequr7fCK78yZYOHvI4h\n"
    "QpFKgLm5yQ==\n"
    "-----END ENCRYPTED PRIVATE KEY-----\n";

constexpr char Pkcs8NullParametersPem[] =
    "-----BEGIN ENCRYPTED PRIVATE KEY-----\n"
    "MIGiMA0GCSqGSIb3DQEFDQUABIGQ5O4RCGVjAcZzIIIF2d02Zh+a4YrqZOUEgsje\n"
    "6fktcfASXxso4Uxqf110wacOqmriGZtRd9q/O7SUdKR2mgBaCzxxdSu45jitTOSC\n"
    "kPqS5gxc9ucAmIEgiNebA9/Vc9XZyCSzevg34khjbZDIwchlCcce4OLwUnf+BroB\n"
    "6q6vt8IrvzJlg4e8jiFCkUqAubnJ\n"
    "-----END ENCRYPTED PRIVATE KEY-----\n";

constexpr char Pkcs8OtherSaltPem[] =
    "-----BEGIN ENCRYPTED PRIVATE KEY-----\n"
    "MIHoMFMGCSqGSIb3DQEFDTBGMCUGCSqGSIb3DQEFDDAYMAQGAioDAgIIADAMBggq\n"
    "hkiG9w0CCQUAMB0GCWCGSAFlAwQBKgQQdEi+w+XPpU7oGj1kAlJrdgSBkOTuEQhl\n"
    "YwHGcyCCBdndNmYfmuGK6mTlBILI3un5LXHwEl8bKOFMan9ddMGnDqpq4hmbUXfa\n"
    "vzu0lHSkdpoAWgs8cXUruOY4rUzkgpD6kuYMXPbnAJiBIIjXmwPf1XPV2cgks3r4\n"
    "N+JIY22QyMHIZQnHHuDi8FJ3/ga6Aequr7fCK78yZYOHvI4hQpFKgLm5yQ==\n"
    "-----END ENCRYPTED PRIVATE KEY-----\n";

constexpr char Pkcs8TruncatedPem[] =
    "-----BEGIN ENCRYPTED PRIVATE KEY-----\n"
    "MIHzMF8GCSqGSIb3DQEFDTBSMDEGCSqGSIb3DQEFDDAkBBAf2q9VlVjMmFEQay7t\n"
    "vrcJAgIIADAMBggqhkiG9w0CCQUAMB0GCWCGSAFlAwQBKgQQdEi+w+XPpU7oGj1k\n"
    "AlJrdgSBj+TuEQhlYwHGcyCCBdndNmYfmuGK6mTlBILI3un5LXHwEl8bKOFMan9d\n"
    "dMGnDqpq4hmbUXfavzu0lHSkdpoAWgs8cXUruOY4rUzkgpD6kuYMXPbnAJiBIIjX\n"
    "mwPf1XPV2cgks3r4N+JIY22QyMHIZQnHHuDi8FJ3/ga6Aequr7fCK78yZYOHvI4h\n"
    "QpFKgLm5\n"
    "-----END ENCRYPTED PRIVATE KEY-----\n";

int passwordCallbackCalls = 0;
int passwordCallbackSize = 0;
int passwordCallbackFlag = -1;
void* passwordCallbackData = nullptr;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "requirement failed at line %u\n", static_cast<unsigned>(location.line()));
    std::abort();
}

int APS5_VABI CountingPasswordCallback(char* buffer, int size, int readFlag, void* userData) {
    static_cast<void>(buffer);
    static_cast<void>(readFlag);
    static_cast<void>(userData);
    ++passwordCallbackCalls;
    return size;
}

int APS5_VABI SecretPasswordCallback(char* buffer, int size, int readFlag, void* userData) {
    ++passwordCallbackCalls;
    passwordCallbackSize = size;
    passwordCallbackFlag = readFlag;
    passwordCallbackData = userData;
    const char* text = userData != nullptr ? static_cast<const char*>(userData) : "secret";
    const int length = static_cast<int>(std::strlen(text));
    std::memcpy(buffer, text, static_cast<std::size_t>(length));
    return length;
}

int APS5_VABI EmptyPasswordCallback(char*, int, int, void*) {
    ++passwordCallbackCalls;
    return 0;
}

std::vector<unsigned char> BytesOf(const char* text) {
    return std::vector<unsigned char>(text, text + std::strlen(text));
}

std::vector<unsigned char> BodyBytes(const std::vector<unsigned char>& pem) {
    const std::string text(pem.begin(), pem.end());
    const std::size_t begin = text.find("-----\n");
    Require(begin != std::string::npos);
    const std::size_t end = text.find("-----END", begin + 6);
    Require(end != std::string::npos);
    const std::string alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::vector<unsigned char> bytes;
    unsigned int accumulator = 0;
    int group = 0;
    for (std::size_t index = begin + 6; index < end; ++index) {
        const char character = text[index];
        if (character == '\n' || character == '\r' || character == ' ' || character == '\t') continue;
        if (character == '=') break;
        const std::size_t value = alphabet.find(character);
        Require(value != std::string::npos);
        accumulator = accumulator << 6 | static_cast<unsigned int>(value);
        ++group;
        if (group == 4) {
            bytes.push_back(static_cast<unsigned char>((accumulator >> 16) & 0xff));
            bytes.push_back(static_cast<unsigned char>((accumulator >> 8) & 0xff));
            bytes.push_back(static_cast<unsigned char>(accumulator & 0xff));
            accumulator = 0;
            group = 0;
        }
    }
    Require(group != 1);
    if (group == 2) bytes.push_back(static_cast<unsigned char>((accumulator >> 4) & 0xff));
    if (group == 3) {
        bytes.push_back(static_cast<unsigned char>((accumulator >> 10) & 0xff));
        bytes.push_back(static_cast<unsigned char>((accumulator >> 2) & 0xff));
    }
    return bytes;
}

std::vector<unsigned char> EncodePemRecord(const std::string& label, const std::vector<unsigned char>& der) {
    constexpr char Alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string text = "-----BEGIN " + label + "-----\n";
    std::size_t col = 0;
    for (std::size_t i = 0; i < der.size(); i += 3) {
        const unsigned int b0 = der[i];
        const unsigned int b1 = (i + 1 < der.size()) ? der[i + 1] : 0;
        const unsigned int b2 = (i + 2 < der.size()) ? der[i + 2] : 0;
        const unsigned int triple = (b0 << 16) | (b1 << 8) | b2;
        text.push_back(Alphabet[(triple >> 18) & 0x3f]);
        text.push_back(Alphabet[(triple >> 12) & 0x3f]);
        text.push_back((i + 1 < der.size()) ? Alphabet[(triple >> 6) & 0x3f] : '=');
        text.push_back((i + 2 < der.size()) ? Alphabet[triple & 0x3f] : '=');
        col += 4;
        if (col == 64 && i + 3 < der.size()) {
            text.push_back('\n');
            col = 0;
        }
    }
    text += "\n-----END " + label + "-----\n";
    return std::vector<unsigned char>(text.begin(), text.end());
}

void ExpectErrorCode(int expectedLibrary, int expectedReason,
    std::source_location location = std::source_location::current()) {
    const std::uint64_t code = ERR_get_error_nid_postfix();
    Require(code != 0, location);
    const int library = static_cast<int>((code >> 24) & 0xff);
    const int reason = static_cast<int>(code & 0xfff);
    Require(library == expectedLibrary && reason == expectedReason, location);
}

void ExpectLastError(int expectedLibrary, int expectedReason,
    std::source_location location = std::source_location::current()) {
    std::uint64_t last = 0;
    std::uint64_t code = ERR_get_error_nid_postfix();
    Require(code != 0, location);
    while (code != 0) {
        last = code;
        code = ERR_get_error_nid_postfix();
    }
    const int library = static_cast<int>((last >> 24) & 0xff);
    const int reason = static_cast<int>(last & 0xfff);
    Require(library == expectedLibrary && reason == expectedReason, location);
}

void ExpectErrorSequence(const std::vector<std::pair<int, int>>& expected,
    std::source_location location = std::source_location::current()) {
    for (const auto& [expectedLibrary, expectedReason] : expected) ExpectErrorCode(expectedLibrary, expectedReason, location);
    Require(ERR_get_error_nid_postfix() == 0, location);
}

void ExpectEmptyQueue(std::source_location location = std::source_location::current()) {
    Require(ERR_get_error_nid_postfix() == 0, location);
}

LibreSsl::Bio* MemoryBio(const std::vector<unsigned char>& bytes) {
    auto* bio = BIO_new_mem_buf_nid_postfix(bytes.data(), static_cast<int>(bytes.size()));
    Require(bio != nullptr);
    return bio;
}

LibreSsl3EvpPkey* ReadPrivateKey(const std::vector<unsigned char>& pem, LibreSsl3EvpPkey** slot,
    LibreSslPemPasswordCallback callback, void* userData) {
    LibreSsl::Bio* bio = MemoryBio(pem);
    auto* key = PEM_read_bio_PrivateKey_nid_disambig1_nid_postfix(bio, slot, callback, userData);
    BIO_free_nid_postfix(bio);
    return key;
}

LibreSsl3EvpPkey* ReadPublicKey(const std::vector<unsigned char>& pem, LibreSsl3EvpPkey** slot) {
    LibreSsl::Bio* bio = MemoryBio(pem);
    auto* key = PEM_read_bio_PUBKEY_nid_postfix(bio, slot, nullptr, nullptr);
    BIO_free_nid_postfix(bio);
    return key;
}

std::vector<unsigned char> WrittenPrivateBytes(LibreSsl3EvpPkey* key, const LibreSsl3EvpCipher* cipher) {
    auto* bio = BIO_new_nid_postfix(BIO_s_mem_nid_postfix());
    Require(bio != nullptr);
    Require(PEM_write_bio_PrivateKey_nid_postfix(bio, key, cipher, nullptr, 0, nullptr, nullptr) == 1);
    char* pointer = nullptr;
    const std::int64_t length = BIO_ctrl_nid_postfix(bio, BioCommandMemPointer, 0, &pointer);
    Require(length > 0 && pointer != nullptr);
    std::vector<unsigned char> written(pointer, pointer + length);
    BIO_free_nid_postfix(bio);
    return written;
}

LibreSsl3EvpPkey* KeyFromPkcs8Der(const std::vector<unsigned char>& der) {
    const unsigned char* cursor = der.data();
    auto* info = d2i_PKCS8_PRIV_KEY_INFO_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(der.size()));
    Require(info != nullptr);
    Require(cursor == der.data() + der.size());
    auto* key = EVP_PKCS82PKEY_nid_postfix(info);
    Require(key != nullptr);
    PKCS8_PRIV_KEY_INFO_free_nid_postfix(info);
    return key;
}

LibreSsl3EvpPkey* KeyFromDerThroughBio(const std::vector<unsigned char>& der) {
    LibreSsl::Bio* bio = MemoryBio(der);
    auto* key = d2i_PrivateKey_bio_nid_postfix(bio, nullptr);
    Require(key != nullptr);
    BIO_free_nid_postfix(bio);
    return key;
}

LibreSsl3EvpPkey* KeyFromSpkiDer(const std::vector<unsigned char>& der) {
    const unsigned char* cursor = der.data();
    auto* key = d2i_PUBKEY_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(der.size()));
    Require(key != nullptr);
    Require(cursor == der.data() + der.size());
    return key;
}

void CompareBignums(const void* first, const void* second,
    std::source_location location = std::source_location::current()) {
    Require(first != nullptr && second != nullptr, location);
    const auto* left = static_cast<const Bignum*>(first);
    const auto* right = static_cast<const Bignum*>(second);
    Require(BN_is_negative_nid_postfix(left) == BN_is_negative_nid_postfix(right), location);
    const int leftBits = BN_num_bits_nid_postfix(left);
    const int rightBits = BN_num_bits_nid_postfix(right);
    Require(leftBits >= 0 && leftBits == rightBits, location);
    const std::size_t byteCount = static_cast<std::size_t>((leftBits + 7) / 8);
    std::vector<unsigned char> leftBytes(byteCount);
    std::vector<unsigned char> rightBytes(byteCount);
    if (byteCount > 0) {
        Require(BN_bn2bin_nid_postfix(left, leftBytes.data()) == static_cast<int>(byteCount), location);
        Require(BN_bn2bin_nid_postfix(right, rightBytes.data()) == static_cast<int>(byteCount), location);
    }
    Require(std::memcmp(leftBytes.data(), rightBytes.data(), byteCount) == 0, location);
}

void CompareRsa(const LibreSsl3Rsa* first, const LibreSsl3Rsa* second, bool privateComponents,
    std::source_location location = std::source_location::current()) {
    Require(first != nullptr && second != nullptr, location);
    const void* firstModulus = nullptr;
    const void* firstPublic = nullptr;
    const void* firstPrivate = nullptr;
    const void* secondModulus = nullptr;
    const void* secondPublic = nullptr;
    const void* secondPrivate = nullptr;
    RSA_get0_key_nid_postfix(first, &firstModulus, &firstPublic, &firstPrivate);
    RSA_get0_key_nid_postfix(second, &secondModulus, &secondPublic, &secondPrivate);
    CompareBignums(firstModulus, secondModulus, location);
    CompareBignums(firstPublic, secondPublic, location);
    if (!privateComponents) {
        Require(firstPrivate == nullptr && secondPrivate == nullptr, location);
        return;
    }
    CompareBignums(firstPrivate, secondPrivate, location);
    const void* firstP = nullptr;
    const void* firstQ = nullptr;
    const void* secondP = nullptr;
    const void* secondQ = nullptr;
    RSA_get0_factors_nid_postfix(first, &firstP, &firstQ);
    RSA_get0_factors_nid_postfix(second, &secondP, &secondQ);
    CompareBignums(firstP, secondP, location);
    CompareBignums(firstQ, secondQ, location);
    const void* firstDmp1 = nullptr;
    const void* firstDmq1 = nullptr;
    const void* firstIqmp = nullptr;
    const void* secondDmp1 = nullptr;
    const void* secondDmq1 = nullptr;
    const void* secondIqmp = nullptr;
    RSA_get0_crt_params_nid_postfix(first, &firstDmp1, &firstDmq1, &firstIqmp);
    RSA_get0_crt_params_nid_postfix(second, &secondDmp1, &secondDmq1, &secondIqmp);
    CompareBignums(firstDmp1, secondDmp1, location);
    CompareBignums(firstDmq1, secondDmq1, location);
    CompareBignums(firstIqmp, secondIqmp, location);
}

std::vector<unsigned char> PublicPointBytes(const EcKey* ec) {
    const EcGroup* group = EC_KEY_get0_group_nid_postfix(ec);
    const EcPoint* point = EC_KEY_get0_public_key_nid_postfix(ec);
    Require(group != nullptr && point != nullptr);
    std::vector<unsigned char> out(1 + 2 * 66);
    const std::size_t size = EC_POINT_point2oct_nid_postfix(
        group, point, PointConversionUncompressed, out.data(), out.size(), nullptr);
    Require(size != 0);
    out.resize(size);
    return out;
}

void ComparePublicRsa(const LibreSsl3Rsa* first, const LibreSsl3Rsa* second,
    std::source_location location = std::source_location::current()) {
    Require(first != nullptr && second != nullptr, location);
    const void* firstModulus = nullptr;
    const void* firstPublic = nullptr;
    const void* secondModulus = nullptr;
    const void* secondPublic = nullptr;
    RSA_get0_key_nid_postfix(first, &firstModulus, &firstPublic, nullptr);
    RSA_get0_key_nid_postfix(second, &secondModulus, &secondPublic, nullptr);
    CompareBignums(firstModulus, secondModulus, location);
    CompareBignums(firstPublic, secondPublic, location);
}

void CompareEc(const EcKey* first, const EcKey* second, int curve, bool privateScalar,
    std::source_location location = std::source_location::current()) {
    Require(first != nullptr && second != nullptr, location);
    Require(first->group != nullptr && second->group != nullptr, location);
    Require(first->group->curve.nid == curve, location);
    Require(second->group->curve.nid == curve, location);
    Require(PublicPointBytes(first) == PublicPointBytes(second), location);
    if (!privateScalar) return;
    Require(first->privateKey != nullptr && second->privateKey != nullptr, location);
    Require(mbedtls_mpi_cmp_mpi(&first->privateKey->value, &second->privateKey->value) == 0, location);
}

void TestRsaPrivateFormats() {
    const std::vector<unsigned char> pkcs8 = BytesOf(RsaPkcs8Pem);
    const std::vector<unsigned char> traditional = BytesOf(RsaTraditionalPem);
    auto* reference = KeyFromPkcs8Der(BodyBytes(pkcs8));
    Require(reference->type == RsaType);

    auto* pkcs8Key = ReadPrivateKey(pkcs8, nullptr, nullptr, nullptr);
    Require(pkcs8Key != nullptr && pkcs8Key->type == RsaType);
    CompareRsa(static_cast<const LibreSsl3Rsa*>(pkcs8Key->key), static_cast<const LibreSsl3Rsa*>(reference->key), true);

    auto* traditionalKey = ReadPrivateKey(traditional, nullptr, nullptr, nullptr);
    Require(traditionalKey != nullptr && traditionalKey->type == RsaType);
    CompareRsa(static_cast<const LibreSsl3Rsa*>(traditionalKey->key), static_cast<const LibreSsl3Rsa*>(reference->key),
        true);

    auto* derKey = KeyFromDerThroughBio(BodyBytes(traditional));
    Require(derKey->type == RsaType);
    CompareRsa(static_cast<const LibreSsl3Rsa*>(derKey->key), static_cast<const LibreSsl3Rsa*>(traditionalKey->key),
        true);

    const std::vector<unsigned char> written = WrittenPrivateBytes(traditionalKey, nullptr);
    Require(written == pkcs8);
    auto* roundTrip = ReadPrivateKey(written, nullptr, nullptr, nullptr);
    Require(roundTrip != nullptr && roundTrip->type == RsaType);
    CompareRsa(static_cast<const LibreSsl3Rsa*>(roundTrip->key), static_cast<const LibreSsl3Rsa*>(reference->key),
        true);

    EVP_PKEY_free_nid_disambig1_nid_postfix(roundTrip);
    EVP_PKEY_free_nid_disambig1_nid_postfix(derKey);
    EVP_PKEY_free_nid_disambig1_nid_postfix(traditionalKey);
    EVP_PKEY_free_nid_disambig1_nid_postfix(pkcs8Key);
    EVP_PKEY_free_nid_disambig1_nid_postfix(reference);
}

void TestRsaPublicKey() {
    const std::vector<unsigned char> publicPem = BytesOf(RsaPublicPem);
    auto* privateKey = KeyFromPkcs8Der(BodyBytes(BytesOf(RsaPkcs8Pem)));
    auto* spkiKey = KeyFromSpkiDer(BodyBytes(publicPem));

    auto* key = ReadPublicKey(publicPem, nullptr);
    Require(key != nullptr && key->type == RsaType);
    CompareRsa(static_cast<const LibreSsl3Rsa*>(key->key), static_cast<const LibreSsl3Rsa*>(spkiKey->key), false);
    ComparePublicRsa(static_cast<const LibreSsl3Rsa*>(key->key), static_cast<const LibreSsl3Rsa*>(privateKey->key));
    EVP_PKEY_free_nid_disambig1_nid_postfix(key);

    auto* slot = privateKey;
    auto* replaced = ReadPublicKey(publicPem, &slot);
    Require(replaced != nullptr && slot == replaced && replaced != privateKey);
    CompareRsa(static_cast<const LibreSsl3Rsa*>(replaced->key), static_cast<const LibreSsl3Rsa*>(spkiKey->key), false);
    EVP_PKEY_free_nid_disambig1_nid_postfix(replaced);
    EVP_PKEY_free_nid_disambig1_nid_postfix(spkiKey);
}

void TestEcPrivateFormats(int curve, const char* pkcs8Text, const char* traditionalText) {
    const std::vector<unsigned char> pkcs8 = BytesOf(pkcs8Text);
    const std::vector<unsigned char> traditional = BytesOf(traditionalText);
    auto* reference = KeyFromPkcs8Der(BodyBytes(pkcs8));
    Require(reference->type == EcType);

    auto* pkcs8Key = ReadPrivateKey(pkcs8, nullptr, nullptr, nullptr);
    Require(pkcs8Key != nullptr && pkcs8Key->type == EcType);
    CompareEc(static_cast<const EcKey*>(pkcs8Key->key), static_cast<const EcKey*>(reference->key), curve, true);

    auto* traditionalKey = ReadPrivateKey(traditional, nullptr, nullptr, nullptr);
    Require(traditionalKey != nullptr && traditionalKey->type == EcType);
    CompareEc(static_cast<const EcKey*>(traditionalKey->key), static_cast<const EcKey*>(reference->key), curve, true);

    const std::vector<unsigned char> written = WrittenPrivateBytes(traditionalKey, nullptr);
    Require(written == pkcs8);
    auto* roundTrip = ReadPrivateKey(written, nullptr, nullptr, nullptr);
    Require(roundTrip != nullptr && roundTrip->type == EcType);
    CompareEc(static_cast<const EcKey*>(roundTrip->key), static_cast<const EcKey*>(reference->key), curve, true);

    EVP_PKEY_free_nid_disambig1_nid_postfix(roundTrip);
    EVP_PKEY_free_nid_disambig1_nid_postfix(traditionalKey);
    EVP_PKEY_free_nid_disambig1_nid_postfix(pkcs8Key);
    EVP_PKEY_free_nid_disambig1_nid_postfix(reference);
}

void TestEcPublicKey(int curve, const char* publicText, const char* pkcs8Text) {
    auto* privateKey = KeyFromPkcs8Der(BodyBytes(BytesOf(pkcs8Text)));
    auto* key = ReadPublicKey(BytesOf(publicText), nullptr);
    Require(key != nullptr && key->type == EcType);
    CompareEc(static_cast<const EcKey*>(key->key), static_cast<const EcKey*>(privateKey->key), curve, false);
    EVP_PKEY_free_nid_disambig1_nid_postfix(key);
    EVP_PKEY_free_nid_disambig1_nid_postfix(privateKey);
}

void TestConsecutiveRecords() {
    std::vector<unsigned char> combined = BytesOf(RsaPublicPem);
    const std::vector<unsigned char> second = BytesOf(Ec256PublicPem);
    combined.insert(combined.end(), second.begin(), second.end());
    LibreSsl::Bio* bio = MemoryBio(combined);
    auto* first = PEM_read_bio_PUBKEY_nid_postfix(bio, nullptr, nullptr, nullptr);
    Require(first != nullptr && first->type == RsaType);
    auto* next = PEM_read_bio_PUBKEY_nid_postfix(bio, nullptr, nullptr, nullptr);
    Require(next != nullptr && next->type == EcType);
    auto* reference = KeyFromSpkiDer(BodyBytes(second));
    CompareEc(static_cast<const EcKey*>(next->key), static_cast<const EcKey*>(reference->key), Secp256r1, false);
    auto* third = PEM_read_bio_PUBKEY_nid_postfix(bio, nullptr, nullptr, nullptr);
    Require(third == nullptr);
    ExpectErrorCode(PemLibrary, PemNoStartLine);
    BIO_free_nid_postfix(bio);
    EVP_PKEY_free_nid_disambig1_nid_postfix(reference);
    EVP_PKEY_free_nid_disambig1_nid_postfix(next);
    EVP_PKEY_free_nid_disambig1_nid_postfix(first);
}

void TestTextBeforeBegin() {
    std::vector<unsigned char> prefixed = BytesOf("read failure\nunexpected diagnostic text\n");
    const std::vector<unsigned char> record = BytesOf(Ec256Pkcs8Pem);
    prefixed.insert(prefixed.end(), record.begin(), record.end());
    auto* key = ReadPrivateKey(prefixed, nullptr, nullptr, nullptr);
    Require(key != nullptr && key->type == EcType);
    EVP_PKEY_free_nid_disambig1_nid_postfix(key);

    std::vector<unsigned char> skipped = BytesOf(RsaPublicKeyLabelPem);
    skipped.insert(skipped.end(), record.begin(), record.end());
    auto* afterMismatch = ReadPrivateKey(skipped, nullptr, nullptr, nullptr);
    Require(afterMismatch != nullptr && afterMismatch->type == EcType);
    EVP_PKEY_free_nid_disambig1_nid_postfix(afterMismatch);
}

void TestOutputReplacement() {
    const std::vector<unsigned char> firstRecord = BytesOf(Ec256Pkcs8Pem);
    const std::vector<unsigned char> secondRecord = BytesOf(Ec384Pkcs8Pem);
    auto* slot = KeyFromPkcs8Der(BodyBytes(firstRecord));
    auto* read = ReadPrivateKey(secondRecord, &slot, nullptr, nullptr);
    Require(read != nullptr && slot == read);
    CompareEc(static_cast<const EcKey*>(slot->key), static_cast<const EcKey*>(read->key), Secp384r1, true);

    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(BytesOf(GarbagePkcs8RecordPem), &slot, nullptr, nullptr) == nullptr);
    ExpectLastError(PemLibrary, ErrorReasonAsn1Library);
    Require(slot == read);
    CompareEc(static_cast<const EcKey*>(slot->key), static_cast<const EcKey*>(read->key), Secp384r1, true);

    auto* publicKeySlot = KeyFromPkcs8Der(BodyBytes(firstRecord));
    const LibreSsl3EvpPkey* previous = publicKeySlot;
    Require(ReadPublicKey(BytesOf(Ec256PublicPem), &publicKeySlot) != nullptr);
    Require(publicKeySlot != nullptr && publicKeySlot != previous);
    EVP_PKEY_free_nid_disambig1_nid_postfix(publicKeySlot);
    EVP_PKEY_free_nid_disambig1_nid_postfix(slot);
}

void TestPasswordCallbackNotCalled() {
    passwordCallbackCalls = 0;
    char userData = 0;
    auto* privateRead = ReadPrivateKey(BytesOf(RsaPkcs8Pem), nullptr, CountingPasswordCallback, &userData);
    Require(privateRead != nullptr);
    auto* publicRead = ReadPublicKey(BytesOf(RsaPublicPem), nullptr);
    Require(publicRead != nullptr);
    const std::vector<unsigned char> ecRecord = BytesOf(Ec256Pkcs8Pem);
    LibreSsl::Bio* bio = MemoryBio(ecRecord);
    auto* ecRead = PEM_read_bio_PrivateKey_nid_disambig1_nid_postfix(bio, nullptr, CountingPasswordCallback, &userData);
    Require(ecRead != nullptr);
    BIO_free_nid_postfix(bio);
    Require(passwordCallbackCalls == 0);
    EVP_PKEY_free_nid_disambig1_nid_postfix(ecRead);
    EVP_PKEY_free_nid_disambig1_nid_postfix(publicRead);
    EVP_PKEY_free_nid_disambig1_nid_postfix(privateRead);
}

std::vector<unsigned char> WrittenEncryptedBytes(LibreSsl3EvpPkey* key, const LibreSsl3EvpCipher* cipher, const char* keyString,
    int keyLength, LibreSslPemPasswordCallback callback, void* userData, int expected = 1) {
    auto* bio = BIO_new_nid_postfix(BIO_s_mem_nid_postfix());
    Require(bio != nullptr);
    auto* bytes = reinterpret_cast<unsigned char*>(const_cast<char*>(keyString));
    Require(PEM_write_bio_PrivateKey_nid_postfix(bio, key, cipher, bytes, keyLength, callback, userData) == expected);
    char* pointer = nullptr;
    const std::int64_t length = BIO_ctrl_nid_postfix(bio, BioCommandMemPointer, 0, &pointer);
    std::vector<unsigned char> written;
    if (length > 0) written.assign(pointer, pointer + length);
    BIO_free_nid_postfix(bio);
    return written;
}

bool Contains(const std::vector<unsigned char>& data, std::initializer_list<unsigned char> needle) {
    return std::search(data.begin(), data.end(), needle.begin(), needle.end()) != data.end();
}

void RequireEncryptedRoundTrip(LibreSsl3EvpPkey* key, const LibreSsl3EvpCipher* cipher, std::size_t ivLength,
    std::initializer_list<unsigned char> cipherOid) {
    const std::vector<unsigned char> plain = WrittenPrivateBytes(key, nullptr);
    ERR_clear_error_nid_postfix();
    const std::vector<unsigned char> written = WrittenEncryptedBytes(key, cipher, "secret", 6, nullptr, nullptr);
    const std::string text(written.begin(), written.end());
    Require(text.rfind("-----BEGIN ENCRYPTED PRIVATE KEY-----\n", 0) == 0);
    Require(text.find("Proc-Type") == std::string::npos);
    Require(text.size() > 36 && text.compare(text.size() - 36, 36, "-----END ENCRYPTED PRIVATE KEY-----\n") == 0);
    const std::vector<unsigned char> der = BodyBytes(written);
    Require(Contains(der, {0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0d}));
    Require(Contains(der, {0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0c, 0x30, 0x0e, 0x04, 0x08}));
    Require(Contains(der, {0x02, 0x02, 0x08, 0x00}));
    Require(!Contains(der, {0x06, 0x08, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x02}));
    Require(Contains(der, cipherOid));
    std::vector<unsigned char> ivHeader(cipherOid);
    ivHeader.push_back(0x04);
    ivHeader.push_back(static_cast<unsigned char>(ivLength));
    Require(std::search(der.begin(), der.end(), ivHeader.begin(), ivHeader.end()) != der.end());
    ExpectEmptyQueue();
    passwordCallbackCalls = 0;
    auto* decoded = ReadPrivateKey(written, nullptr, SecretPasswordCallback, nullptr);
    Require(decoded != nullptr && passwordCallbackCalls == 1);
    Require(WrittenPrivateBytes(decoded, nullptr) == plain);
    EVP_PKEY_free_nid_disambig1_nid_postfix(decoded);
    char wrong[] = "wrong";
    Require(ReadPrivateKey(written, nullptr, nullptr, wrong) == nullptr);
    ERR_clear_error_nid_postfix();
    Require(WrittenEncryptedBytes(key, cipher, "secret", 6, nullptr, nullptr) != written);
}

void TestEncryptedWrite() {
    auto* key = KeyFromPkcs8Der(BodyBytes(BytesOf(RsaPkcs8Pem)));
    const auto* aes128 = reinterpret_cast<const LibreSsl3EvpCipher*>(EVP_aes_128_cbc_nid_postfix());
    const auto* aes192 = reinterpret_cast<const LibreSsl3EvpCipher*>(EVP_aes_192_cbc_nid_postfix());
    const auto* aes256 = reinterpret_cast<const LibreSsl3EvpCipher*>(EVP_aes_256_cbc_nid_postfix());
    RequireEncryptedRoundTrip(key, aes128, 16, {0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x01, 0x02});
    RequireEncryptedRoundTrip(key, aes192, 16, {0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x01, 0x16});
    RequireEncryptedRoundTrip(key, aes256, 16, {0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x01, 0x2a});
    LibreSsl3EvpCipher des = *aes128;
    des.nid = 31;
    RequireEncryptedRoundTrip(key, &des, 8, {0x06, 0x05, 0x2b, 0x0e, 0x03, 0x02, 0x07});
    des.nid = 44;
    RequireEncryptedRoundTrip(key, &des, 8, {0x06, 0x08, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x03, 0x07});

    passwordCallbackCalls = 0;
    std::vector<unsigned char> written = WrittenEncryptedBytes(key, aes256, nullptr, 0, SecretPasswordCallback, nullptr);
    Require(passwordCallbackCalls == 1 && passwordCallbackSize == 1024 && passwordCallbackFlag == 1);
    char secret[] = "secret";
    auto* decoded = ReadPrivateKey(written, nullptr, nullptr, secret);
    Require(decoded != nullptr);
    EVP_PKEY_free_nid_disambig1_nid_postfix(decoded);

    char other[] = "other";
    written = WrittenEncryptedBytes(key, aes256, nullptr, 0, nullptr, other);
    Require(ReadPrivateKey(written, nullptr, nullptr, secret) == nullptr);
    ERR_clear_error_nid_postfix();
    decoded = ReadPrivateKey(written, nullptr, nullptr, other);
    Require(decoded != nullptr);
    EVP_PKEY_free_nid_disambig1_nid_postfix(decoded);

    written = WrittenEncryptedBytes(key, aes256, "secret", -1, nullptr, nullptr);
    decoded = ReadPrivateKey(written, nullptr, nullptr, secret);
    Require(decoded != nullptr);
    EVP_PKEY_free_nid_disambig1_nid_postfix(decoded);

    written = WrittenEncryptedBytes(key, aes256, "secretXYZ", 6, nullptr, nullptr);
    decoded = ReadPrivateKey(written, nullptr, nullptr, secret);
    Require(decoded != nullptr);
    EVP_PKEY_free_nid_disambig1_nid_postfix(decoded);

    passwordCallbackCalls = 0;
    ERR_clear_error_nid_postfix();
    Require(WrittenEncryptedBytes(key, aes256, nullptr, 0, EmptyPasswordCallback, nullptr, 0).empty());
    Require(passwordCallbackCalls == 1);
    ExpectErrorSequence({{PemLibrary, 111}});

    for (const auto* unsupported : {reinterpret_cast<const LibreSsl3EvpCipher*>(EVP_aes_256_gcm_nid_postfix()),
             reinterpret_cast<const LibreSsl3EvpCipher*>(EVP_aes_128_gcm_nid_postfix())}) {
        bool thrown = false;
        try {
            WrittenEncryptedBytes(key, unsupported, "secret", 6, nullptr, nullptr);
        } catch (const std::runtime_error&) {
            thrown = true;
        }
        Require(thrown);
    }
    bool thrown = false;
    try {
        WrittenEncryptedBytes(key, aes256, nullptr, 0, nullptr, nullptr);
    } catch (const std::runtime_error&) {
        thrown = true;
    }
    Require(thrown);
    EVP_PKEY_free_nid_disambig1_nid_postfix(key);
}

std::string EncryptedRecord(const char* dekInfo, const std::string& body) {
    return std::string("-----BEGIN EC PRIVATE KEY-----\nProc-Type: 4,ENCRYPTED\nDEK-Info: ") + dekInfo + "\n\n" + body +
        "-----END EC PRIVATE KEY-----\n";
}

void RequireThrowsRead(const std::string& record, LibreSslPemPasswordCallback callback, void* userData) {
    bool thrown = false;
    try {
        ReadPrivateKey(BytesOf(record.c_str()), nullptr, callback, userData);
    } catch (const std::runtime_error&) {
        thrown = true;
    }
    Require(thrown);
}

std::string DesCbcRecord(const char* password) {
    const std::vector<unsigned char> plain = BodyBytes(BytesOf(Ec256TraditionalPem));
    const unsigned char salt[8] {0x10, 0x32, 0x54, 0x76, 0x98, 0xba, 0xdc, 0xfe};
    unsigned char key[16] {};
    mbedtls_md5_context md5;
    mbedtls_md5_init(&md5);
    Require(mbedtls_md5_starts(&md5) == 0);
    Require(mbedtls_md5_update(&md5, reinterpret_cast<const unsigned char*>(password), std::strlen(password)) == 0);
    Require(mbedtls_md5_update(&md5, salt, sizeof(salt)) == 0);
    Require(mbedtls_md5_finish(&md5, key) == 0);
    mbedtls_md5_free(&md5);
    std::vector<unsigned char> data = plain;
    const std::size_t padding = 8 - data.size() % 8;
    data.insert(data.end(), padding, static_cast<unsigned char>(padding));
    unsigned char iv[8];
    std::memcpy(iv, salt, sizeof(iv));
    mbedtls_des_context des;
    mbedtls_des_init(&des);
    Require(mbedtls_des_setkey_enc(&des, key) == 0);
    Require(mbedtls_des_crypt_cbc(&des, MBEDTLS_DES_ENCRYPT, data.size(), iv, data.data(), data.data()) == 0);
    mbedtls_des_free(&des);
    const std::vector<unsigned char> pem = EncodePemRecord("EC PRIVATE KEY", data);
    std::string text(pem.begin(), pem.end());
    const std::size_t bodyStart = text.find('\n') + 1;
    return text.substr(0, bodyStart) + "Proc-Type: 4,ENCRYPTED\nDEK-Info: DES-CBC,1032547698BADCFE\n\n" + text.substr(bodyStart);
}

void TestEncryptedTraditional() {
    auto* plain = ReadPrivateKey(BytesOf(Ec256TraditionalPem), nullptr, nullptr, nullptr);
    Require(plain != nullptr);
    const auto* plainEc = static_cast<const EcKey*>(plain->key);
    char secret[] = "secret";
    std::vector<std::string> records(std::begin(EncryptedEc256Pems), std::end(EncryptedEc256Pems));
    records.push_back(DesCbcRecord("secret"));
    for (const std::string& record : records) {
        passwordCallbackCalls = 0;
        ERR_clear_error_nid_postfix();
        auto* key = ReadPrivateKey(BytesOf(record.c_str()), nullptr, SecretPasswordCallback, nullptr);
        Require(key != nullptr && passwordCallbackCalls == 1 && passwordCallbackSize == 1024 && passwordCallbackFlag == 0 &&
            passwordCallbackData == nullptr);
        CompareEc(static_cast<const EcKey*>(key->key), plainEc, 415, true);
        ExpectEmptyQueue();
        EVP_PKEY_free_nid_disambig1_nid_postfix(key);

        key = ReadPrivateKey(BytesOf(record.c_str()), nullptr, nullptr, secret);
        Require(key != nullptr);
        CompareEc(static_cast<const EcKey*>(key->key), plainEc, 415, true);
        EVP_PKEY_free_nid_disambig1_nid_postfix(key);
    }

    char longer[] = "secretsecret";
    for (const char* record : {EncryptedEc256Pems[0], EncryptedEc256Pems[7]}) {
        ERR_clear_error_nid_postfix();
        Require(ReadPrivateKey(BytesOf(record), nullptr, SecretPasswordCallback, longer) == nullptr);
        ExpectErrorSequence({{EvpLibrary, EvpBadDecrypt}, {PemLibrary, PemBadDecrypt}});
    }

    passwordCallbackCalls = 0;
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(BytesOf(EncryptedEc256Pems[0]), nullptr, EmptyPasswordCallback, nullptr) == nullptr);
    Require(passwordCallbackCalls == 1);
    ExpectErrorSequence({{PemLibrary, PemBadPasswordRead}});

    char empty[] = "";
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(BytesOf(EncryptedEc256Pems[0]), nullptr, nullptr, empty) == nullptr);
    ExpectErrorSequence({{PemLibrary, PemBadPasswordRead}});

    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(BytesOf(EncryptedRecord("AES-128-CBC,00112233445566778899AABBCCDDEEFF", "QUJDREVG\n").c_str()), nullptr,
        SecretPasswordCallback, nullptr) == nullptr);
    ExpectErrorSequence({{EvpLibrary, EvpWrongFinalBlockLength}, {PemLibrary, PemBadDecrypt}});

    passwordCallbackCalls = 0;
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(BytesOf(EncryptedRecord("FOO-CBC,0011", "QUJDREVG\n").c_str()), nullptr, SecretPasswordCallback, nullptr) ==
        nullptr);
    ExpectErrorSequence({{PemLibrary, PemUnsupportedEncryption}});
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(BytesOf(EncryptedRecord("AES-128-CBC,00112233445566778899AABBCCDDEEFG", "QUJDREVG\n").c_str()), nullptr,
        SecretPasswordCallback, nullptr) == nullptr);
    ExpectErrorSequence({{PemLibrary, PemBadIvChars}});
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(BytesOf(EncryptedRecord("AES-128-CBC,0011", "QUJDREVG\n").c_str()), nullptr, SecretPasswordCallback,
        nullptr) == nullptr);
    ExpectErrorSequence({{PemLibrary, PemBadIvChars}});
    Require(passwordCallbackCalls == 0);

    RequireThrowsRead(EncryptedRecord("DES-EDE3-CFB,0011223344556677", "QUJDREVG\n"), SecretPasswordCallback, nullptr);
    RequireThrowsRead(EncryptedEc256Pems[0], nullptr, nullptr);
    EVP_PKEY_free_nid_disambig1_nid_postfix(plain);
}

void ExpectPkcs8Failure(const char* record, const std::vector<std::pair<int, int>>& errors,
    std::source_location location = std::source_location::current()) {
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(BytesOf(record), nullptr, SecretPasswordCallback, nullptr) == nullptr, location);
    ExpectErrorSequence(errors, location);
}

void ExpectPkcs8KeygenFailure(const char* record, std::vector<std::pair<int, int>> errors,
    std::source_location location = std::source_location::current()) {
    errors.insert(errors.end(), {{EvpLibrary, EvpKeygenFailure}, {Pkcs12Library, Pkcs12AlgorCipherInitError},
                                    {Pkcs12Library, Pkcs12PbeCryptError}, {PemLibrary, PemAsn1Lib}});
    ExpectPkcs8Failure(record, errors, location);
}

void TestEncryptedPkcs8() {
    auto* plain = ReadPrivateKey(BytesOf(Ec256TraditionalPem), nullptr, nullptr, nullptr);
    Require(plain != nullptr);
    const auto* plainEc = static_cast<const EcKey*>(plain->key);
    char secret[] = "secret";
    for (const char* record : {Pkcs8Aes128Sha1Pem, Pkcs8Aes192Sha512Pem, Pkcs8Aes256Sha256Pem, Pkcs8Aes256Sha224Pem,
             Pkcs8DesEde3Sha384Pem, Pkcs8Aes128Md5Pem, Pkcs8KeyLengthPem}) {
        passwordCallbackCalls = 0;
        ERR_clear_error_nid_postfix();
        LibreSsl3EvpPkey* slot = nullptr;
        auto* key = ReadPrivateKey(BytesOf(record), &slot, SecretPasswordCallback, nullptr);
        Require(key != nullptr && slot == key && passwordCallbackCalls == 1 && passwordCallbackSize == 1024 &&
            passwordCallbackFlag == 0);
        CompareEc(static_cast<const EcKey*>(key->key), plainEc, 415, true);
        ExpectEmptyQueue();
        EVP_PKEY_free_nid_disambig1_nid_postfix(key);
        key = ReadPrivateKey(BytesOf(record), nullptr, nullptr, secret);
        Require(key != nullptr);
        CompareEc(static_cast<const EcKey*>(key->key), plainEc, 415, true);
        EVP_PKEY_free_nid_disambig1_nid_postfix(key);
    }

    char wrong[] = "wrong";
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(BytesOf(Pkcs8Aes256Sha256Pem), nullptr, nullptr, wrong) == nullptr);
    ExpectErrorSequence({{EvpLibrary, EvpBadDecrypt}, {Pkcs12Library, Pkcs12CipherFinalError}, {Pkcs12Library, Pkcs12PbeCryptError},
        {PemLibrary, PemAsn1Lib}});
    ExpectPkcs8Failure(Pkcs8TruncatedPem, {{EvpLibrary, EvpWrongFinalBlockLength}, {Pkcs12Library, Pkcs12CipherFinalError},
                                              {Pkcs12Library, Pkcs12PbeCryptError}, {PemLibrary, PemAsn1Lib}});
    ExpectPkcs8Failure(Pkcs8UnknownPbePem, {{EvpLibrary, EvpUnknownPbeAlgorithm}, {Pkcs12Library, Pkcs12AlgorCipherInitError},
                                               {Pkcs12Library, Pkcs12PbeCryptError}, {PemLibrary, PemAsn1Lib}});
    ExpectPkcs8KeygenFailure(Pkcs8WrongKeyLengthPem, {{EvpLibrary, EvpUnsupportedKeylength}});
    ExpectPkcs8KeygenFailure(Pkcs8HugeKeyLengthPem, {{EvpLibrary, EvpUnsupportedKeylength}});
    ExpectPkcs8KeygenFailure(Pkcs8UnknownPrfPem, {{EvpLibrary, EvpUnsupportedPrf}});
    ExpectPkcs8KeygenFailure(Pkcs8ZeroIterationsPem, {{EvpLibrary, EvpUnsupportedNumberOfRounds}});
    ExpectPkcs8KeygenFailure(Pkcs8ShortIvPem, {{EvpLibrary, EvpCipherParameterError}});
    ExpectPkcs8KeygenFailure(Pkcs8NullIvPem, {{Asn1Library, Asn1DataIsWrong}, {EvpLibrary, EvpCipherParameterError}});
    ExpectPkcs8KeygenFailure(Pkcs8UnknownKdfPem, {{EvpLibrary, EvpUnsupportedKeyDerivationFunction}});
    ExpectPkcs8KeygenFailure(Pkcs8NullParametersPem, {{EvpLibrary, EvpDecodeError}});
    ExpectPkcs8KeygenFailure(Pkcs8OtherSaltPem, {{EvpLibrary, EvpUnsupportedSaltType}});

    passwordCallbackCalls = 0;
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(BytesOf(Pkcs8Aes256Sha256Pem), nullptr, EmptyPasswordCallback, nullptr) == nullptr);
    Require(passwordCallbackCalls == 1);
    ExpectErrorSequence({{PemLibrary, PemBadPasswordRead}});

    passwordCallbackCalls = 0;
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(BytesOf("-----BEGIN ENCRYPTED PRIVATE KEY-----\nAgEB\n-----END ENCRYPTED PRIVATE KEY-----\n"), nullptr,
                SecretPasswordCallback, nullptr) == nullptr);
    Require(passwordCallbackCalls == 0);
    std::uint64_t last = 0;
    for (std::uint64_t code = ERR_get_error_nid_postfix(); code != 0; code = ERR_get_error_nid_postfix()) last = code;
    Require(((last >> 24) & 0xff) == static_cast<std::uint64_t>(PemLibrary) && (last & 0xfff) == static_cast<std::uint64_t>(PemAsn1Lib));

    RequireThrowsRead(Pkcs8Pkcs12TripleDesPem, SecretPasswordCallback, nullptr);
    RequireThrowsRead(Pkcs8Aes256Sha256Pem, nullptr, nullptr);
    EVP_PKEY_free_nid_disambig1_nid_postfix(plain);
}

void TestErrors() {
    std::vector<unsigned char> damaged = BytesOf(RsaPkcs8Pem);
    std::size_t bodyStart = 0;
    while (damaged[bodyStart] != '\n') ++bodyStart;
    damaged[++bodyStart] = '!';
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(damaged, nullptr, nullptr, nullptr) == nullptr);
    ExpectErrorCode(PemLibrary, PemBadBase64Decode);

    std::string truncated(RsaPkcs8Pem);
    truncated.erase(truncated.rfind("-----END"));
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(std::vector<unsigned char>(truncated.begin(), truncated.end()), nullptr, nullptr, nullptr)
        == nullptr);
    ExpectErrorCode(PemLibrary, PemBadEndLine);

    const std::vector<unsigned char> certificate = BytesOf(CertificatePem);
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(certificate, nullptr, nullptr, nullptr) == nullptr);
    ExpectErrorCode(PemLibrary, PemNoStartLine);
    ERR_clear_error_nid_postfix();
    Require(ReadPublicKey(certificate, nullptr) == nullptr);
    ExpectErrorCode(PemLibrary, PemNoStartLine);

    ERR_clear_error_nid_postfix();
    auto* emptyBio = BIO_new_nid_postfix(BIO_s_mem_nid_postfix());
    Require(emptyBio != nullptr);
    Require(PEM_read_bio_PrivateKey_nid_disambig1_nid_postfix(emptyBio, nullptr, nullptr, nullptr) == nullptr);
    ExpectErrorCode(PemLibrary, PemNoStartLine);
    Require(PEM_read_bio_PUBKEY_nid_postfix(emptyBio, nullptr, nullptr, nullptr) == nullptr);
    ExpectErrorCode(PemLibrary, PemNoStartLine);
    BIO_free_nid_postfix(emptyBio);

    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(BytesOf(EmptyRecordPem), nullptr, nullptr, nullptr) == nullptr);
    ExpectEmptyQueue();

    auto* key = KeyFromPkcs8Der(BodyBytes(BytesOf(Ec256Pkcs8Pem)));
    ERR_clear_error_nid_postfix();
    Require(PEM_write_bio_PrivateKey_nid_postfix(nullptr, key, nullptr, nullptr, 0, nullptr, nullptr) == 0);
    ExpectErrorCode(PemLibrary, 7);
    ERR_clear_error_nid_postfix();
    ExpectEmptyQueue();
    EVP_PKEY_free_nid_disambig1_nid_postfix(key);
}

void ExpectHeaderFailure(const char* record, int reason) {
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(BytesOf(record), nullptr, CountingPasswordCallback, nullptr) == nullptr);
    ExpectErrorCode(PemLibrary, reason);
    ExpectEmptyQueue();
}

void ExpectSilentHeaderFailure(const char* record) {
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(BytesOf(record), nullptr, CountingPasswordCallback, nullptr) == nullptr);
    ExpectEmptyQueue();
}

void TestHeaders() {
    passwordCallbackCalls = 0;
    ExpectHeaderFailure(UnknownHeaderPem, PemNotProcType);
    ExpectHeaderFailure(MicOnlyHeaderPem, PemNotEncrypted);
    ExpectHeaderFailure(MissingDekInfoPem, PemNotDekInfo);
    ExpectSilentHeaderFailure(WrongVersionHeaderPem);
    ExpectSilentHeaderFailure(MissingCommaHeaderPem);
    Require(passwordCallbackCalls == 0);
}

void TestLabels() {
    std::vector<unsigned char> skipped = BytesOf(UnknownPrivateKeyLabelPem);
    for (const char* record : {RsaPssPrivateKeyLabelPem, Ed25519PrivateKeyLabelPem, RsaPublicKeyLabelPem}) {
        const std::vector<unsigned char> bytes = BytesOf(record);
        skipped.insert(skipped.end(), bytes.begin(), bytes.end());
    }
    const std::vector<unsigned char> valid = BytesOf(Ec256Pkcs8Pem);
    skipped.insert(skipped.end(), valid.begin(), valid.end());
    ERR_clear_error_nid_postfix();
    auto* afterSkipped = ReadPrivateKey(skipped, nullptr, nullptr, nullptr);
    Require(afterSkipped != nullptr && afterSkipped->type == EcType);
    ExpectEmptyQueue();
    EVP_PKEY_free_nid_disambig1_nid_postfix(afterSkipped);

    std::string lowered(RsaTraditionalPem);
    for (std::size_t position = lowered.find("RSA PRIVATE KEY"); position != std::string::npos;
         position = lowered.find("RSA PRIVATE KEY", position))
        lowered.replace(position, 3, "rsa");
    auto* loweredKey = ReadPrivateKey(std::vector<unsigned char>(lowered.begin(), lowered.end()), nullptr, nullptr, nullptr);
    Require(loweredKey != nullptr && loweredKey->type == RsaType);
    EVP_PKEY_free_nid_disambig1_nid_postfix(loweredKey);

    std::string mixed(Ec256TraditionalPem);
    for (std::size_t position = mixed.find("EC PRIVATE KEY"); position != std::string::npos;
         position = mixed.find("EC PRIVATE KEY", position))
        mixed.replace(position, 2, "eC");
    auto* mixedKey = ReadPrivateKey(std::vector<unsigned char>(mixed.begin(), mixed.end()), nullptr, nullptr, nullptr);
    Require(mixedKey != nullptr && mixedKey->type == EcType);
    EVP_PKEY_free_nid_disambig1_nid_postfix(mixedKey);

    bool thrown = false;
    try {
        ReadPrivateKey(BytesOf(DsaPrivateKeyLabelPem), nullptr, nullptr, nullptr);
    } catch (const std::runtime_error&) {
        thrown = true;
    }
    Require(thrown);
}

void TestCorruptTraditionalEc() {
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(BytesOf(CorruptEcPrivateKeyPem), nullptr, nullptr, nullptr) == nullptr);
    ExpectErrorSequence({{ErrorReasonAsn1Library, Asn1TooLong}, {EcLibrary, ErrorReasonEcLibrary},
        {ErrorReasonAsn1Library, Asn1TooLong}, {PemLibrary, ErrorReasonAsn1Library}});
}

void TestPkcs8InTraditionalLabelFallback() {
    const std::vector<unsigned char> ecInRsa = BytesOf(Ec256Pkcs8InRsaLabelPem);
    const std::vector<unsigned char> rsaInEc = BytesOf(RsaPkcs8InEcLabelPem);
    auto* ecReference = KeyFromPkcs8Der(BodyBytes(BytesOf(Ec256Pkcs8Pem)));
    auto* rsaReference = KeyFromPkcs8Der(BodyBytes(BytesOf(RsaPkcs8Pem)));
    auto* ecTraditional = ReadPrivateKey(BytesOf(Ec256TraditionalPem), nullptr, nullptr, nullptr);
    auto* rsaTraditional = ReadPrivateKey(BytesOf(RsaTraditionalPem), nullptr, nullptr, nullptr);

    ERR_clear_error_nid_postfix();
    auto* bioEcInRsa1 = MemoryBio(ecInRsa);
    auto* keyEcInRsa1 = PEM_read_bio_PrivateKey_nid_disambig1_nid_postfix(bioEcInRsa1, nullptr, nullptr, nullptr);
    BIO_free_nid_postfix(bioEcInRsa1);
    Require(keyEcInRsa1 != nullptr);
    Require(keyEcInRsa1->type == EcType);
    Require(EVP_PKEY_id_nid_postfix(keyEcInRsa1) == EcType);
    Require(EVP_PKEY_base_id_nid_postfix(keyEcInRsa1) == EcType);
    CompareEc(static_cast<const EcKey*>(keyEcInRsa1->key), static_cast<const EcKey*>(ecReference->key), Secp256r1, true);
    CompareEc(static_cast<const EcKey*>(keyEcInRsa1->key), static_cast<const EcKey*>(ecTraditional->key), Secp256r1, true);
    ExpectErrorSequence({{ErrorReasonAsn1Library, Asn1WrongTag}, {ErrorReasonAsn1Library, Asn1NestedAsn1Error},
        {ErrorReasonAsn1Library, Asn1NestedAsn1Error}, {RsaLibrary, ErrorReasonRsaLibrary}});

    ERR_clear_error_nid_postfix();
    LibreSsl3EvpPkey* slotEcNull = nullptr;
    auto* bioEcInRsaNull = MemoryBio(ecInRsa);
    auto* keyEcInRsaNull = PEM_read_bio_PrivateKey_nid_disambig1_nid_postfix(bioEcInRsaNull, &slotEcNull, nullptr, nullptr);
    BIO_free_nid_postfix(bioEcInRsaNull);
    Require(keyEcInRsaNull != nullptr);
    Require(slotEcNull == keyEcInRsaNull);
    Require(keyEcInRsaNull->type == EcType);
    Require(EVP_PKEY_id_nid_postfix(keyEcInRsaNull) == EcType);
    Require(EVP_PKEY_base_id_nid_postfix(keyEcInRsaNull) == EcType);
    CompareEc(static_cast<const EcKey*>(keyEcInRsaNull->key), static_cast<const EcKey*>(ecReference->key), Secp256r1, true);
    ExpectErrorSequence({{ErrorReasonAsn1Library, Asn1WrongTag}, {ErrorReasonAsn1Library, Asn1NestedAsn1Error},
        {ErrorReasonAsn1Library, Asn1NestedAsn1Error}, {RsaLibrary, ErrorReasonRsaLibrary}});

    ERR_clear_error_nid_postfix();
    auto* rsaPreExisting = KeyFromPkcs8Der(BodyBytes(BytesOf(RsaPkcs8Pem)));
    auto* slotEcReplace = rsaPreExisting;
    auto* bioEcInRsaReplace = MemoryBio(ecInRsa);
    auto* keyEcInRsaReplace = PEM_read_bio_PrivateKey_nid_disambig1_nid_postfix(bioEcInRsaReplace, &slotEcReplace, nullptr, nullptr);
    BIO_free_nid_postfix(bioEcInRsaReplace);
    Require(keyEcInRsaReplace != nullptr);
    Require(slotEcReplace == keyEcInRsaReplace);
    Require(keyEcInRsaReplace->type == EcType);
    Require(EVP_PKEY_id_nid_postfix(keyEcInRsaReplace) == EcType);
    Require(EVP_PKEY_base_id_nid_postfix(keyEcInRsaReplace) == EcType);
    CompareEc(static_cast<const EcKey*>(keyEcInRsaReplace->key), static_cast<const EcKey*>(ecReference->key), Secp256r1, true);
    ExpectErrorSequence({{ErrorReasonAsn1Library, Asn1WrongTag}, {ErrorReasonAsn1Library, Asn1NestedAsn1Error},
        {ErrorReasonAsn1Library, Asn1NestedAsn1Error}, {RsaLibrary, ErrorReasonRsaLibrary}});
    ERR_clear_error_nid_postfix();
    ExpectEmptyQueue();

    ERR_clear_error_nid_postfix();
    auto* bioRsaInEc1 = MemoryBio(rsaInEc);
    auto* keyRsaInEc1 = PEM_read_bio_PrivateKey_nid_disambig1_nid_postfix(bioRsaInEc1, nullptr, nullptr, nullptr);
    BIO_free_nid_postfix(bioRsaInEc1);
    Require(keyRsaInEc1 != nullptr);
    Require(keyRsaInEc1->type == RsaType);
    Require(EVP_PKEY_id_nid_postfix(keyRsaInEc1) == RsaType);
    Require(EVP_PKEY_base_id_nid_postfix(keyRsaInEc1) == RsaType);
    CompareRsa(static_cast<const LibreSsl3Rsa*>(keyRsaInEc1->key), static_cast<const LibreSsl3Rsa*>(rsaReference->key), true);
    CompareRsa(static_cast<const LibreSsl3Rsa*>(keyRsaInEc1->key), static_cast<const LibreSsl3Rsa*>(rsaTraditional->key), true);
    ExpectErrorSequence({{ErrorReasonAsn1Library, Asn1WrongTag}, {ErrorReasonAsn1Library, Asn1NestedAsn1Error},
        {ErrorReasonAsn1Library, Asn1NestedAsn1Error}, {EcLibrary, ErrorReasonEcLibrary}});

    ERR_clear_error_nid_postfix();
    LibreSsl3EvpPkey* slotRsaNull = nullptr;
    auto* bioRsaInEcNull = MemoryBio(rsaInEc);
    auto* keyRsaInEcNull = PEM_read_bio_PrivateKey_nid_disambig1_nid_postfix(bioRsaInEcNull, &slotRsaNull, nullptr, nullptr);
    BIO_free_nid_postfix(bioRsaInEcNull);
    Require(keyRsaInEcNull != nullptr);
    Require(slotRsaNull == keyRsaInEcNull);
    Require(keyRsaInEcNull->type == RsaType);
    Require(EVP_PKEY_id_nid_postfix(keyRsaInEcNull) == RsaType);
    Require(EVP_PKEY_base_id_nid_postfix(keyRsaInEcNull) == RsaType);
    CompareRsa(static_cast<const LibreSsl3Rsa*>(keyRsaInEcNull->key), static_cast<const LibreSsl3Rsa*>(rsaReference->key), true);
    ExpectErrorSequence({{ErrorReasonAsn1Library, Asn1WrongTag}, {ErrorReasonAsn1Library, Asn1NestedAsn1Error},
        {ErrorReasonAsn1Library, Asn1NestedAsn1Error}, {EcLibrary, ErrorReasonEcLibrary}});

    ERR_clear_error_nid_postfix();
    auto* ecPreExisting = KeyFromPkcs8Der(BodyBytes(BytesOf(Ec256Pkcs8Pem)));
    auto* slotRsaReplace = ecPreExisting;
    auto* bioRsaInEcReplace = MemoryBio(rsaInEc);
    auto* keyRsaInEcReplace = PEM_read_bio_PrivateKey_nid_disambig1_nid_postfix(bioRsaInEcReplace, &slotRsaReplace, nullptr, nullptr);
    BIO_free_nid_postfix(bioRsaInEcReplace);
    Require(keyRsaInEcReplace != nullptr);
    Require(slotRsaReplace == keyRsaInEcReplace);
    Require(keyRsaInEcReplace->type == RsaType);
    Require(EVP_PKEY_id_nid_postfix(keyRsaInEcReplace) == RsaType);
    Require(EVP_PKEY_base_id_nid_postfix(keyRsaInEcReplace) == RsaType);
    CompareRsa(static_cast<const LibreSsl3Rsa*>(keyRsaInEcReplace->key), static_cast<const LibreSsl3Rsa*>(rsaReference->key), true);
    ExpectErrorSequence({{ErrorReasonAsn1Library, Asn1WrongTag}, {ErrorReasonAsn1Library, Asn1NestedAsn1Error},
        {ErrorReasonAsn1Library, Asn1NestedAsn1Error}, {EcLibrary, ErrorReasonEcLibrary}});
    ERR_clear_error_nid_postfix();
    ExpectEmptyQueue();

    EVP_PKEY_free_nid_disambig1_nid_postfix(keyEcInRsa1);
    EVP_PKEY_free_nid_disambig1_nid_postfix(keyEcInRsaNull);
    EVP_PKEY_free_nid_disambig1_nid_postfix(keyEcInRsaReplace);
    EVP_PKEY_free_nid_disambig1_nid_postfix(keyRsaInEc1);
    EVP_PKEY_free_nid_disambig1_nid_postfix(keyRsaInEcNull);
    EVP_PKEY_free_nid_disambig1_nid_postfix(keyRsaInEcReplace);
    EVP_PKEY_free_nid_disambig1_nid_postfix(ecTraditional);
    EVP_PKEY_free_nid_disambig1_nid_postfix(rsaTraditional);
    EVP_PKEY_free_nid_disambig1_nid_postfix(ecReference);
    EVP_PKEY_free_nid_disambig1_nid_postfix(rsaReference);
}

void TestNormalTraditionalCleanQueue() {
    ERR_clear_error_nid_postfix();
    const std::vector<unsigned char> rsaTradBytes = BytesOf(RsaTraditionalPem);
    auto* rsaBio = MemoryBio(rsaTradBytes);
    auto* rsaKey = PEM_read_bio_PrivateKey_nid_disambig1_nid_postfix(rsaBio, nullptr, nullptr, nullptr);
    BIO_free_nid_postfix(rsaBio);
    Require(rsaKey != nullptr);
    Require(rsaKey->type == RsaType);
    Require(EVP_PKEY_id_nid_postfix(rsaKey) == RsaType);
    Require(EVP_PKEY_base_id_nid_postfix(rsaKey) == RsaType);
    ExpectEmptyQueue();

    auto* rsaRef = KeyFromPkcs8Der(BodyBytes(BytesOf(RsaPkcs8Pem)));
    CompareRsa(static_cast<const LibreSsl3Rsa*>(rsaKey->key), static_cast<const LibreSsl3Rsa*>(rsaRef->key), true);

    const void* rsaN = nullptr;
    const void* rsaE = nullptr;
    const void* rsaD = nullptr;
    RSA_get0_key_nid_postfix(static_cast<const LibreSsl3Rsa*>(rsaKey->key), &rsaN, &rsaE, &rsaD);
    Require(rsaN != nullptr && rsaE != nullptr && rsaD != nullptr);
    const void* refN = nullptr;
    const void* refE = nullptr;
    const void* refD = nullptr;
    RSA_get0_key_nid_postfix(static_cast<const LibreSsl3Rsa*>(rsaRef->key), &refN, &refE, &refD);
    CompareBignums(rsaN, refN);
    CompareBignums(rsaE, refE);
    CompareBignums(rsaD, refD);

    LibreSsl3EvpPkey* rsaSlotNull = nullptr;
    auto* rsaBioNull = MemoryBio(rsaTradBytes);
    auto* rsaKeyNull = PEM_read_bio_PrivateKey_nid_disambig1_nid_postfix(rsaBioNull, &rsaSlotNull, nullptr, nullptr);
    BIO_free_nid_postfix(rsaBioNull);
    Require(rsaKeyNull != nullptr);
    Require(rsaSlotNull == rsaKeyNull);
    ExpectEmptyQueue();
    CompareRsa(static_cast<const LibreSsl3Rsa*>(rsaKeyNull->key), static_cast<const LibreSsl3Rsa*>(rsaRef->key), true);

    auto* rsaSlotReplace = rsaKey;
    auto* rsaBioReplace = MemoryBio(rsaTradBytes);
    auto* rsaReplaced = PEM_read_bio_PrivateKey_nid_disambig1_nid_postfix(rsaBioReplace, &rsaSlotReplace, nullptr, nullptr);
    BIO_free_nid_postfix(rsaBioReplace);
    Require(rsaReplaced != nullptr);
    Require(rsaSlotReplace == rsaReplaced);
    ExpectEmptyQueue();
    CompareRsa(static_cast<const LibreSsl3Rsa*>(rsaReplaced->key), static_cast<const LibreSsl3Rsa*>(rsaRef->key), true);

    ERR_clear_error_nid_postfix();
    const std::vector<unsigned char> ecTradBytes = BytesOf(Ec256TraditionalPem);
    auto* ecBio = MemoryBio(ecTradBytes);
    auto* ecKey = PEM_read_bio_PrivateKey_nid_disambig1_nid_postfix(ecBio, nullptr, nullptr, nullptr);
    BIO_free_nid_postfix(ecBio);
    Require(ecKey != nullptr);
    Require(ecKey->type == EcType);
    Require(EVP_PKEY_id_nid_postfix(ecKey) == EcType);
    Require(EVP_PKEY_base_id_nid_postfix(ecKey) == EcType);
    ExpectEmptyQueue();

    auto* ecRef = KeyFromPkcs8Der(BodyBytes(BytesOf(Ec256Pkcs8Pem)));
    CompareEc(static_cast<const EcKey*>(ecKey->key), static_cast<const EcKey*>(ecRef->key), Secp256r1, true);

    const auto* ecKeyStruct = static_cast<const EcKey*>(ecKey->key);
    const auto* ecRefStruct = static_cast<const EcKey*>(ecRef->key);
    Require(ecKeyStruct->group != nullptr && ecRefStruct->group != nullptr);
    Require(ecKeyStruct->group->curve.nid == Secp256r1);
    Require(ecRefStruct->group->curve.nid == Secp256r1);
    Require(ecKeyStruct->privateKey != nullptr && ecRefStruct->privateKey != nullptr);
    Require(mbedtls_mpi_cmp_mpi(&ecKeyStruct->privateKey->value, &ecRefStruct->privateKey->value) == 0);

    LibreSsl3EvpPkey* ecSlotNull = nullptr;
    auto* ecBioNull = MemoryBio(ecTradBytes);
    auto* ecKeyNull = PEM_read_bio_PrivateKey_nid_disambig1_nid_postfix(ecBioNull, &ecSlotNull, nullptr, nullptr);
    BIO_free_nid_postfix(ecBioNull);
    Require(ecKeyNull != nullptr);
    Require(ecSlotNull == ecKeyNull);
    ExpectEmptyQueue();
    CompareEc(static_cast<const EcKey*>(ecKeyNull->key), static_cast<const EcKey*>(ecRef->key), Secp256r1, true);

    auto* ecSlotReplace = ecKey;
    auto* ecBioReplace = MemoryBio(ecTradBytes);
    auto* ecReplaced = PEM_read_bio_PrivateKey_nid_disambig1_nid_postfix(ecBioReplace, &ecSlotReplace, nullptr, nullptr);
    BIO_free_nid_postfix(ecBioReplace);
    Require(ecReplaced != nullptr);
    Require(ecSlotReplace == ecReplaced);
    ExpectEmptyQueue();
    CompareEc(static_cast<const EcKey*>(ecReplaced->key), static_cast<const EcKey*>(ecRef->key), Secp256r1, true);

    ERR_clear_error_nid_postfix();
    ExpectEmptyQueue();

    EVP_PKEY_free_nid_disambig1_nid_postfix(rsaKeyNull);
    EVP_PKEY_free_nid_disambig1_nid_postfix(rsaReplaced);
    EVP_PKEY_free_nid_disambig1_nid_postfix(rsaRef);
    EVP_PKEY_free_nid_disambig1_nid_postfix(ecKeyNull);
    EVP_PKEY_free_nid_disambig1_nid_postfix(ecReplaced);
    EVP_PKEY_free_nid_disambig1_nid_postfix(ecRef);
}

void TestTraditionalDerValidationAndContext() {
    const std::vector<unsigned char> ec384Pkcs8Der = BodyBytes(BytesOf(Ec384Pkcs8Pem));
    auto* ec384Ref = KeyFromPkcs8Der(ec384Pkcs8Der);
    const std::vector<unsigned char> ec384InRsaPem = EncodePemRecord("RSA PRIVATE KEY", ec384Pkcs8Der);
    ERR_clear_error_nid_postfix();
    auto* ec384FromRsaLabel = ReadPrivateKey(ec384InRsaPem, nullptr, nullptr, nullptr);
    Require(ec384FromRsaLabel != nullptr);
    Require(ec384FromRsaLabel->type == EcType);
    CompareEc(static_cast<const EcKey*>(ec384FromRsaLabel->key), static_cast<const EcKey*>(ec384Ref->key), Secp384r1, true);
    ExpectErrorSequence({{ErrorReasonAsn1Library, Asn1WrongTag}, {ErrorReasonAsn1Library, Asn1NestedAsn1Error},
        {ErrorReasonAsn1Library, Asn1NestedAsn1Error}, {RsaLibrary, ErrorReasonRsaLibrary}});
    EVP_PKEY_free_nid_disambig1_nid_postfix(ec384FromRsaLabel);
    EVP_PKEY_free_nid_disambig1_nid_postfix(ec384Ref);

    auto* preservedSlot = KeyFromPkcs8Der(BodyBytes(BytesOf(Ec256Pkcs8Pem)));
    LibreSsl3EvpPkey* originalSlot = preservedSlot;

    const std::vector<unsigned char> ecVer0WrongKeyTagPem = EncodePemRecord(
        "EC PRIVATE KEY", {0x30, 0x05, 0x02, 0x01, 0x00, 0x05, 0x00});
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(ecVer0WrongKeyTagPem, &preservedSlot, nullptr, nullptr) == nullptr);
    Require(preservedSlot == originalSlot);
    ExpectErrorSequence({{ErrorReasonAsn1Library, Asn1WrongTag}, {ErrorReasonAsn1Library, Asn1NestedAsn1Error},
        {ErrorReasonAsn1Library, Asn1NestedAsn1Error}, {EcLibrary, ErrorReasonEcLibrary},
        {ErrorReasonAsn1Library, Asn1WrongTag}, {ErrorReasonAsn1Library, Asn1NestedAsn1Error},
        {ErrorReasonAsn1Library, Asn1NestedAsn1Error}, {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> ecMissingPrivKeyPem = EncodePemRecord(
        "EC PRIVATE KEY", {0x30, 0x03, 0x02, 0x01, 0x01});
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(ecMissingPrivKeyPem, nullptr, nullptr, nullptr) == nullptr);
    ExpectErrorSequence({{ErrorReasonAsn1Library, Asn1FieldMissing}, {EcLibrary, ErrorReasonEcLibrary},
        {ErrorReasonAsn1Library, Asn1FieldMissing}, {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> rsaWrongModTagPem = EncodePemRecord(
        "RSA PRIVATE KEY", {0x30, 0x05, 0x02, 0x01, 0x00, 0x04, 0x00});
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(rsaWrongModTagPem, &preservedSlot, nullptr, nullptr) == nullptr);
    Require(preservedSlot == originalSlot);
    ExpectErrorSequence({{ErrorReasonAsn1Library, Asn1WrongTag}, {ErrorReasonAsn1Library, Asn1NestedAsn1Error},
        {ErrorReasonAsn1Library, Asn1NestedAsn1Error}, {RsaLibrary, ErrorReasonRsaLibrary},
        {ErrorReasonAsn1Library, Asn1WrongTag}, {ErrorReasonAsn1Library, Asn1NestedAsn1Error},
        {ErrorReasonAsn1Library, Asn1NestedAsn1Error}, {PemLibrary, ErrorReasonAsn1Library}});
    EVP_PKEY_free_nid_disambig1_nid_postfix(preservedSlot);

    const std::vector<unsigned char> rsaVer1WrongModTagPem = EncodePemRecord(
        "RSA PRIVATE KEY", {0x30, 0x05, 0x02, 0x01, 0x01, 0x04, 0x00});
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(rsaVer1WrongModTagPem, nullptr, nullptr, nullptr) == nullptr);
    ExpectErrorSequence({{ErrorReasonAsn1Library, Asn1WrongTag}, {ErrorReasonAsn1Library, Asn1NestedAsn1Error},
        {ErrorReasonAsn1Library, Asn1NestedAsn1Error}, {RsaLibrary, ErrorReasonRsaLibrary},
        {ErrorReasonAsn1Library, Asn1WrongTag}, {ErrorReasonAsn1Library, Asn1NestedAsn1Error},
        {ErrorReasonAsn1Library, Asn1NestedAsn1Error}, {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> rsaWideVersionWrongModTagPem = EncodePemRecord(
        "RSA PRIVATE KEY", {0x30, 0x09, 0x02, 0x05, 0x01, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00});
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(rsaWideVersionWrongModTagPem, nullptr, nullptr, nullptr) == nullptr);
    ExpectErrorSequence({{ErrorReasonAsn1Library, Asn1WrongTag}, {ErrorReasonAsn1Library, Asn1NestedAsn1Error},
        {ErrorReasonAsn1Library, Asn1NestedAsn1Error}, {RsaLibrary, ErrorReasonRsaLibrary},
        {ErrorReasonAsn1Library, Asn1WrongTag}, {ErrorReasonAsn1Library, Asn1NestedAsn1Error},
        {ErrorReasonAsn1Library, Asn1NestedAsn1Error}, {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> rsaLongSentinelPem = EncodePemRecord(
        "RSA PRIVATE KEY", {0x30, 0x08, 0x02, 0x04, 0x7f, 0xff, 0xff, 0xff, 0x04, 0x00});
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(rsaLongSentinelPem, nullptr, nullptr, nullptr) == nullptr);
    ExpectErrorSequence({{ErrorReasonAsn1Library, Asn1IntegerTooLargeForLong}, {ErrorReasonAsn1Library, Asn1NestedAsn1Error},
        {RsaLibrary, ErrorReasonRsaLibrary}, {ErrorReasonAsn1Library, Asn1WrongTag},
        {ErrorReasonAsn1Library, Asn1NestedAsn1Error}, {ErrorReasonAsn1Library, Asn1NestedAsn1Error},
        {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> rsaSignedOverflowPem = EncodePemRecord(
        "RSA PRIVATE KEY", {0x30, 0x0d, 0x02, 0x09, 0x00, 0x80, 0, 0, 0, 0, 0, 0, 0, 0x04, 0x00});
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(rsaSignedOverflowPem, nullptr, nullptr, nullptr) == nullptr);
    ExpectErrorSequence({{ErrorReasonAsn1Library, Asn1TooLarge}, {ErrorReasonAsn1Library, Asn1NestedAsn1Error},
        {RsaLibrary, ErrorReasonRsaLibrary}, {ErrorReasonAsn1Library, Asn1WrongTag},
        {ErrorReasonAsn1Library, Asn1NestedAsn1Error}, {ErrorReasonAsn1Library, Asn1NestedAsn1Error},
        {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> rsaUnsignedOverflowPem = EncodePemRecord(
        "RSA PRIVATE KEY", {0x30, 0x0d, 0x02, 0x09, 0x01, 0, 0, 0, 0, 0, 0, 0, 0, 0x04, 0x00});
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(rsaUnsignedOverflowPem, nullptr, nullptr, nullptr) == nullptr);
    ExpectErrorSequence({{ErrorReasonAsn1Library, Asn1TooLarge}, {ErrorReasonAsn1Library, Asn1NestedAsn1Error},
        {RsaLibrary, ErrorReasonRsaLibrary}, {ErrorReasonAsn1Library, Asn1WrongTag},
        {ErrorReasonAsn1Library, Asn1NestedAsn1Error}, {ErrorReasonAsn1Library, Asn1NestedAsn1Error},
        {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> rsaEmptyModIntPem = EncodePemRecord(
        "RSA PRIVATE KEY", {0x30, 0x05, 0x02, 0x01, 0x00, 0x02, 0x00});
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(rsaEmptyModIntPem, nullptr, nullptr, nullptr) == nullptr);
    ExpectErrorSequence({{ErrorReasonAsn1Library, Asn1LengthMismatch}, {ErrorReasonAsn1Library, Asn1NestedAsn1Error},
        {RsaLibrary, ErrorReasonRsaLibrary}, {ErrorReasonAsn1Library, Asn1WrongTag},
        {ErrorReasonAsn1Library, Asn1NestedAsn1Error}, {ErrorReasonAsn1Library, Asn1NestedAsn1Error},
        {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> rsaMissingModPem = EncodePemRecord(
        "RSA PRIVATE KEY", {0x30, 0x03, 0x02, 0x01, 0x00});
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(rsaMissingModPem, nullptr, nullptr, nullptr) == nullptr);
    ExpectErrorSequence({{ErrorReasonAsn1Library, Asn1FieldMissing}, {RsaLibrary, ErrorReasonRsaLibrary},
        {ErrorReasonAsn1Library, Asn1FieldMissing}, {PemLibrary, ErrorReasonAsn1Library}});
}

class GuestPemFileFixture {
public:
    explicit GuestPemFileFixture(const std::string& content) {
        std::random_device random;
        bool created = false;
        for (int attempt = 0; attempt < 16 && !created; ++attempt) {
            directory = "libressl3-pem-fixture-" + std::to_string(random());
            created = std::filesystem::create_directory(directory);
        }
        Require(created);
        path = directory + "/key.pem";
        FileStream* writer = fopen_nid_postfix(path.c_str(), "wb");
        Require(writer != nullptr);
        if (!content.empty()) {
            const std::size_t written = fwrite_nid_postfix(content.data(), 1, content.size(), writer);
            Require(written == content.size());
        }
        Require(fclose_nid_postfix(writer) == 0);
        stream = fopen_nid_postfix(path.c_str(), "rb");
        Require(stream != nullptr);
    }

    ~GuestPemFileFixture() {
        if (stream != nullptr) fclose_nid_postfix(stream);
        remove_nid_postfix(path.c_str());
        std::error_code error;
        std::filesystem::remove(directory, error);
    }

    FileStream* Get() const { return stream; }

    void CloseAndVerify(std::source_location location = std::source_location::current()) {
        Require(stream != nullptr, location);
        FileStream* target = stream;
        stream = nullptr;
        Require(fclose_nid_postfix(target) == 0, location);
    }

private:
    std::string directory;
    std::string path;
    FileStream* stream = nullptr;
};

int APS5_VABI CountingRsaFilePasswordCallback(char*, int, int, void* userData) {
    auto* count = static_cast<int*>(userData);
    ++(*count);
    return 0;
}

void TestRsaPrivateFile() {
    constexpr int EvpRExpectingAnRsaKey = 127;

    auto* rsaReferencePkey = KeyFromPkcs8Der(BodyBytes(BytesOf(RsaPkcs8Pem)));
    const auto* rsaReference = static_cast<const LibreSsl3Rsa*>(rsaReferencePkey->key);

    {
        ERR_clear_error_nid_postfix();
        std::string payload = RsaTraditionalPem;
        payload += "AFTER_PEM_MARKER\n";
        GuestPemFileFixture file(payload);
        int callbackCount = 0;
        LibreSsl3Rsa* key = PEM_read_RSAPrivateKey_nid_disambig1_nid_postfix(
            file.Get(), nullptr, CountingRsaFilePasswordCallback, &callbackCount);
        Require(key != nullptr);
        Require(callbackCount == 0);
        Require(key->method == nullptr);
        Require(key->references == 1);
        CompareRsa(key, rsaReference, true);
        Require(RSA_check_key_nid_postfix(key) == 1);
        ExpectEmptyQueue();

        char line[64] {};
        Require(fgets_nid_postfix(line, static_cast<int>(sizeof(line)), file.Get()) != nullptr);
        Require(std::strcmp(line, "AFTER_PEM_MARKER\n") == 0);
        file.CloseAndVerify();

        Require(RSA_up_ref_nid_postfix(key) == 1);
        Require(key->references == 2);
        RSA_free_nid_disambig1_nid_postfix(key);
        Require(key->references == 1);
        CompareRsa(key, rsaReference, true);
        RSA_free_nid_disambig1_nid_postfix(key);
    }

    {
        ERR_clear_error_nid_postfix();
        GuestPemFileFixture file(RsaPkcs8Pem);
        LibreSsl3Rsa* slot = nullptr;
        LibreSsl3Rsa* key = PEM_read_RSAPrivateKey_nid_disambig1_nid_postfix(file.Get(), &slot, nullptr, nullptr);
        Require(key != nullptr);
        Require(slot == key);
        Require(key->method == nullptr);
        Require(key->references == 1);
        CompareRsa(key, rsaReference, true);
        Require(RSA_check_key_nid_postfix(key) == 1);
        ExpectEmptyQueue();
        file.CloseAndVerify();
        RSA_free_nid_disambig1_nid_postfix(key);
    }

    LibreSsl3Rsa* preserved = nullptr;
    {
        GuestPemFileFixture seed(RsaPkcs8Pem);
        preserved = PEM_read_RSAPrivateKey_nid_disambig1_nid_postfix(seed.Get(), nullptr, nullptr, nullptr);
        Require(preserved != nullptr);
        seed.CloseAndVerify();
    }
    Require(RSA_up_ref_nid_postfix(preserved) == 1);
    Require(preserved->references == 2);

    {
        ERR_clear_error_nid_postfix();
        GuestPemFileFixture file(RsaTraditionalPem);
        LibreSsl3Rsa* slot = preserved;
        LibreSsl3Rsa* replaced = PEM_read_RSAPrivateKey_nid_disambig1_nid_postfix(file.Get(), &slot, nullptr, nullptr);
        Require(replaced != nullptr);
        Require(slot == replaced);
        Require(replaced != preserved);
        Require(replaced->references == 1);
        Require(preserved->references == 1);
        CompareRsa(replaced, rsaReference, true);
        ExpectEmptyQueue();
        file.CloseAndVerify();

        LibreSsl3Rsa* secondSlot = replaced;
        GuestPemFileFixture secondFile(RsaPkcs8Pem);
        LibreSsl3Rsa* secondReplaced = PEM_read_RSAPrivateKey_nid_disambig1_nid_postfix(
            secondFile.Get(), &secondSlot, nullptr, nullptr);
        Require(secondReplaced != nullptr);
        Require(secondSlot == secondReplaced);
        Require(secondReplaced != replaced);
        Require(secondReplaced->references == 1);
        ExpectEmptyQueue();
        secondFile.CloseAndVerify();
        RSA_free_nid_disambig1_nid_postfix(secondReplaced);
    }

    Require(RSA_up_ref_nid_postfix(preserved) == 1);
    Require(preserved->references == 2);

    {
        ERR_clear_error_nid_postfix();
        GuestPemFileFixture file(Ec256Pkcs8Pem);
        LibreSsl3Rsa* slot = preserved;
        Require(PEM_read_RSAPrivateKey_nid_disambig1_nid_postfix(file.Get(), &slot, nullptr, nullptr) == nullptr);
        Require(slot == preserved);
        Require(preserved->references == 2);
        ExpectErrorCode(EvpLibrary, EvpRExpectingAnRsaKey);
        ExpectEmptyQueue();
        file.CloseAndVerify();
    }

    {
        ERR_clear_error_nid_postfix();
        const std::vector<unsigned char> malformedBytes = EncodePemRecord("RSA PRIVATE KEY", {0x30, 0x03, 0x02, 0x01, 0x00});
        const std::string malformed(reinterpret_cast<const char*>(malformedBytes.data()), malformedBytes.size());
        GuestPemFileFixture file(malformed);
        LibreSsl3Rsa* slot = preserved;
        Require(PEM_read_RSAPrivateKey_nid_disambig1_nid_postfix(file.Get(), &slot, nullptr, nullptr) == nullptr);
        Require(slot == preserved);
        Require(preserved->references == 2);
        ExpectErrorSequence({{ErrorReasonAsn1Library, Asn1FieldMissing}, {RsaLibrary, ErrorReasonRsaLibrary},
            {ErrorReasonAsn1Library, Asn1FieldMissing}, {PemLibrary, ErrorReasonAsn1Library}});
        file.CloseAndVerify();
    }

    {
        ERR_clear_error_nid_postfix();
        GuestPemFileFixture file("not a pem key\n");
        LibreSsl3Rsa* slot = preserved;
        Require(PEM_read_RSAPrivateKey_nid_disambig1_nid_postfix(file.Get(), &slot, nullptr, nullptr) == nullptr);
        Require(slot == preserved);
        Require(preserved->references == 2);
        ExpectErrorCode(PemLibrary, PemNoStartLine);
        ExpectEmptyQueue();
        file.CloseAndVerify();
    }

    {
        ERR_clear_error_nid_postfix();
        GuestPemFileFixture file(RsaEncryptedPem);
        LibreSsl3Rsa* slot = preserved;
        int callbackCount = 0;
        Require(PEM_read_RSAPrivateKey_nid_disambig1_nid_postfix(
                    file.Get(), &slot, CountingRsaFilePasswordCallback, &callbackCount) == nullptr);
        Require(callbackCount == 1);
        ExpectErrorCode(PemLibrary, PemBadPasswordRead);
        ExpectEmptyQueue();
        Require(slot == preserved);
        Require(preserved->references == 2);
        file.CloseAndVerify();
    }

    {
        ERR_clear_error_nid_postfix();
        GuestPemFileFixture file(DsaPrivateKeyLabelPem);
        LibreSsl3Rsa* slot = preserved;
        bool threw = false;
        try {
            PEM_read_RSAPrivateKey_nid_disambig1_nid_postfix(file.Get(), &slot, nullptr, nullptr);
        } catch (const std::runtime_error&) {
            threw = true;
        }
        Require(threw);
        Require(slot == preserved);
        Require(preserved->references == 2);
        file.CloseAndVerify();
    }

    {
        LibreSsl3Rsa* slot = preserved;
        bool threw = false;
        try {
            PEM_read_RSAPrivateKey_nid_disambig1_nid_postfix(nullptr, &slot, nullptr, nullptr);
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        Require(threw);
        Require(slot == preserved);
        Require(preserved->references == 2);
    }

    RSA_free_nid_disambig1_nid_postfix(preserved);
    RSA_free_nid_disambig1_nid_postfix(preserved);
    EVP_PKEY_free_nid_disambig1_nid_postfix(rsaReferencePkey);
}

void TestRsaPrivateFileSequential() {
    constexpr int EvpRExpectingAnRsaKey = 127;

    auto* rsaReferencePkey = KeyFromPkcs8Der(BodyBytes(BytesOf(RsaPkcs8Pem)));
    const auto* rsaReference = static_cast<const LibreSsl3Rsa*>(rsaReferencePkey->key);

    ERR_clear_error_nid_postfix();
    std::string payload = RsaTraditionalPem;
    payload += Ec256Pkcs8Pem;
    payload += RsaPkcs8Pem;
    payload += "AFTER_SEQUENTIAL_MARKER\n";
    GuestPemFileFixture file(payload);

    LibreSsl3Rsa* slot = nullptr;
    LibreSsl3Rsa* first = PEM_read_RSAPrivateKey_nid_disambig1_nid_postfix(file.Get(), &slot, nullptr, nullptr);
    Require(first != nullptr);
    Require(slot == first);
    Require(first->method == nullptr);
    Require(first->references == 1);
    CompareRsa(first, rsaReference, true);
    Require(RSA_check_key_nid_postfix(first) == 1);
    ExpectEmptyQueue();

    Require(RSA_up_ref_nid_postfix(first) == 1);
    Require(first->references == 2);

    Require(PEM_read_RSAPrivateKey_nid_disambig1_nid_postfix(file.Get(), &slot, nullptr, nullptr) == nullptr);
    Require(slot == first);
    Require(first->references == 2);
    CompareRsa(first, rsaReference, true);
    ExpectErrorCode(EvpLibrary, EvpRExpectingAnRsaKey);
    ExpectEmptyQueue();

    LibreSsl3Rsa* third = PEM_read_RSAPrivateKey_nid_disambig1_nid_postfix(file.Get(), &slot, nullptr, nullptr);
    Require(third != nullptr);
    Require(third != first);
    Require(slot == third);
    Require(third->method == nullptr);
    Require(third->references == 1);
    Require(first->references == 1);
    CompareRsa(third, rsaReference, true);
    Require(RSA_check_key_nid_postfix(third) == 1);
    ExpectEmptyQueue();

    char line[64] {};
    Require(fgets_nid_postfix(line, static_cast<int>(sizeof(line)), file.Get()) != nullptr);
    Require(std::strcmp(line, "AFTER_SEQUENTIAL_MARKER\n") == 0);
    file.CloseAndVerify();

    RSA_free_nid_disambig1_nid_postfix(first);
    RSA_free_nid_disambig1_nid_postfix(third);
    EVP_PKEY_free_nid_disambig1_nid_postfix(rsaReferencePkey);
    ExpectEmptyQueue();
}

struct GuardedPage {
    unsigned char* base = nullptr;
    std::size_t pageSize = 0;

    GuardedPage() {
#ifdef _WIN32
        SYSTEM_INFO info {};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 2, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        Require(base != nullptr);
        DWORD previous = 0;
        Require(VirtualProtect(base + pageSize, pageSize, PAGE_NOACCESS, &previous) != 0);
#else
        pageSize = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        void* mapped = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        base = static_cast<unsigned char*>(mapped);
        Require(mprotect(base + pageSize, pageSize, PROT_NONE) == 0);
#endif
    }

    ~GuardedPage() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 2);
#endif
    }

    unsigned char* Guard() const { return base + pageSize; }

    static void Protect(void* address, std::size_t bytes, bool readable, bool writable) {
#ifdef _WIN32
        DWORD mode = PAGE_NOACCESS;
        if (readable && writable) mode = PAGE_READWRITE;
        else if (readable) mode = PAGE_READONLY;
        DWORD previous = 0;
        Require(VirtualProtect(address, bytes, mode, &previous) != 0);
#else
        int mode = PROT_NONE;
        if (readable) mode |= PROT_READ;
        if (writable) mode |= PROT_WRITE;
        Require(mprotect(address, bytes, mode) == 0);
#endif
    }
};

struct WriteHookState {
    std::uintptr_t targetStart = 0;
    std::uintptr_t targetEnd = 0;
    unsigned char* page = nullptr;
    std::size_t pageSize = 0;
    unsigned hits = 0;
};

WriteHookState* activeWriteHook = nullptr;

void TestWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (!activeWriteHook || bytes == 0) return;
    if (address < activeWriteHook->targetEnd && address + bytes > activeWriteHook->targetStart) {
        ++activeWriteHook->hits;
        GuardedPage::Protect(activeWriteHook->page, activeWriteHook->pageSize, true, true);
    }
}

LibreSsl::Bio* BioFromText(const char* text) {
    auto* bio = BIO_new_mem_buf_nid_postfix(text, static_cast<int>(std::strlen(text)));
    Require(bio != nullptr);
    return bio;
}

void TestGuestPointers() {
    GuardedPage guard;
    GuardedPage scratch;
    const auto rejectsKeepingErrno = [](auto call) {
        errno = 73;
        bool caught = false;
        try {
            call();
        } catch (const std::invalid_argument&) {
            caught = true;
        }
        return caught && errno == 73;
    };

    auto* guardBio = reinterpret_cast<LibreSsl::Bio*>(guard.Guard());
    auto* guardPkeySlot = reinterpret_cast<LibreSsl3EvpPkey**>(guard.Guard());
    auto* guardRsaSlot = reinterpret_cast<LibreSsl3Rsa**>(guard.Guard());
    auto* guardPkey = reinterpret_cast<LibreSsl3EvpPkey*>(guard.Guard());

    Require(rejectsKeepingErrno([&] {
        PEM_read_bio_PrivateKey_nid_disambig1_nid_postfix(guardBio, nullptr, nullptr, nullptr);
    }));
    Require(rejectsKeepingErrno([&] {
        PEM_read_bio_PUBKEY_nid_postfix(guardBio, nullptr, nullptr, nullptr);
    }));

    LibreSsl::Bio badMethodBio {};
    badMethodBio.method = reinterpret_cast<LibreSsl::BioMethod*>(guard.Guard());
    badMethodBio.initialized = 1;
    Require(rejectsKeepingErrno([&] {
        PEM_read_bio_PrivateKey_nid_disambig1_nid_postfix(&badMethodBio, nullptr, nullptr, nullptr);
    }));
    Require(rejectsKeepingErrno([&] {
        PEM_read_bio_PUBKEY_nid_postfix(&badMethodBio, nullptr, nullptr, nullptr);
    }));

    {
        auto* bio = BioFromText(RsaPkcs8Pem);
        Require(rejectsKeepingErrno([&] {
            PEM_read_bio_PrivateKey_nid_disambig1_nid_postfix(bio, guardPkeySlot, nullptr, nullptr);
        }));
        BIO_free_nid_postfix(bio);
    }
    {
        auto* bio = BioFromText(RsaTraditionalPem);
        Require(rejectsKeepingErrno([&] {
            PEM_read_bio_PrivateKey_nid_disambig1_nid_postfix(bio, guardPkeySlot, nullptr, nullptr);
        }));
        BIO_free_nid_postfix(bio);
    }
    {
        auto* bio = BioFromText(RsaPublicPem);
        Require(rejectsKeepingErrno([&] {
            PEM_read_bio_PUBKEY_nid_postfix(bio, guardPkeySlot, nullptr, nullptr);
        }));
        BIO_free_nid_postfix(bio);
    }
    {
        GuestPemFileFixture file(RsaPkcs8Pem);
        Require(rejectsKeepingErrno([&] {
            PEM_read_RSAPrivateKey_nid_disambig1_nid_postfix(file.Get(), guardRsaSlot, nullptr, nullptr);
        }));
        file.CloseAndVerify();
    }

    auto* preservedPkey = KeyFromPkcs8Der(BodyBytes(BytesOf(RsaPkcs8Pem)));
    Require(preservedPkey != nullptr);
    Require(EVP_PKEY_up_ref_nid_postfix(preservedPkey) == 1);
    Require(preservedPkey->references == 2);

    auto* preservedRsa = EVP_PKEY_get1_RSA_nid_disambig1_nid_postfix(preservedPkey);
    Require(preservedRsa != nullptr);
    Require(RSA_up_ref_nid_postfix(preservedRsa) == 1);
    const int initialRsaRefs = preservedRsa->references;

    auto** roPkeySlot = reinterpret_cast<LibreSsl3EvpPkey**>(scratch.base);
    *roPkeySlot = preservedPkey;
    auto** roRsaSlot = reinterpret_cast<LibreSsl3Rsa**>(scratch.base + 64);
    *roRsaSlot = preservedRsa;
    GuardedPage::Protect(scratch.base, scratch.pageSize, true, false);

    {
        auto* bio = BioFromText(RsaPkcs8Pem);
        Require(rejectsKeepingErrno([&] {
            PEM_read_bio_PrivateKey_nid_disambig1_nid_postfix(bio, roPkeySlot, nullptr, nullptr);
        }));
        Require(*roPkeySlot == preservedPkey && preservedPkey->references == 2);
        BIO_free_nid_postfix(bio);
    }
    {
        auto* bio = BioFromText(RsaTraditionalPem);
        Require(rejectsKeepingErrno([&] {
            PEM_read_bio_PrivateKey_nid_disambig1_nid_postfix(bio, roPkeySlot, nullptr, nullptr);
        }));
        Require(*roPkeySlot == preservedPkey && preservedPkey->references == 2);
        BIO_free_nid_postfix(bio);
    }
    {
        auto* bio = BioFromText(RsaPublicPem);
        Require(rejectsKeepingErrno([&] {
            PEM_read_bio_PUBKEY_nid_postfix(bio, roPkeySlot, nullptr, nullptr);
        }));
        Require(*roPkeySlot == preservedPkey && preservedPkey->references == 2);
        BIO_free_nid_postfix(bio);
    }
    {
        GuestPemFileFixture file(RsaPkcs8Pem);
        Require(rejectsKeepingErrno([&] {
            PEM_read_RSAPrivateKey_nid_disambig1_nid_postfix(file.Get(), roRsaSlot, nullptr, nullptr);
        }));
        Require(*roRsaSlot == preservedRsa && preservedRsa->references == initialRsaRefs);
        file.CloseAndVerify();
    }

    WriteHookState hookState {
        reinterpret_cast<std::uintptr_t>(roPkeySlot),
        reinterpret_cast<std::uintptr_t>(roPkeySlot) + sizeof(void*),
        scratch.base,
        scratch.pageSize,
        0,
    };
    activeWriteHook = &hookState;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&TestWriteHook);
    {
        auto* bio = BioFromText(RsaPkcs8Pem);
        auto* loaded = PEM_read_bio_PrivateKey_nid_disambig1_nid_postfix(bio, roPkeySlot, nullptr, nullptr);
        Require(loaded != nullptr && *roPkeySlot == loaded && hookState.hits >= 1);
        Require(preservedPkey->references == 1);
        EVP_PKEY_free_nid_disambig1_nid_postfix(loaded);
        BIO_free_nid_postfix(bio);
    }
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    activeWriteHook = nullptr;

    GuardedPage::Protect(scratch.base, scratch.pageSize, true, true);
    *roRsaSlot = preservedRsa;
    GuardedPage::Protect(scratch.base, scratch.pageSize, true, false);
    WriteHookState rsaHookState {
        reinterpret_cast<std::uintptr_t>(roRsaSlot),
        reinterpret_cast<std::uintptr_t>(roRsaSlot) + sizeof(void*),
        scratch.base,
        scratch.pageSize,
        0,
    };
    activeWriteHook = &rsaHookState;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&TestWriteHook);
    {
        GuestPemFileFixture file(RsaPkcs8Pem);
        auto* loaded = PEM_read_RSAPrivateKey_nid_disambig1_nid_postfix(file.Get(), roRsaSlot, nullptr, nullptr);
        Require(loaded != nullptr && *roRsaSlot == loaded && rsaHookState.hits >= 1);
        Require(preservedRsa->references == initialRsaRefs - 1);
        RSA_free_nid_disambig1_nid_postfix(loaded);
        file.CloseAndVerify();
    }
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    activeWriteHook = nullptr;

    {
        auto* outBio = BIO_new_nid_postfix(BIO_s_mem_nid_postfix());
        Require(outBio != nullptr);
        Require(rejectsKeepingErrno([&] {
            PEM_write_bio_PrivateKey_nid_postfix(outBio, guardPkey, nullptr, nullptr, 0, nullptr, nullptr);
        }));
        BIO_free_nid_postfix(outBio);
        Require(rejectsKeepingErrno([&] {
            PEM_write_bio_PrivateKey_nid_postfix(guardBio, preservedPkey, nullptr, nullptr, 0, nullptr, nullptr);
        }));
    }

    RSA_free_nid_disambig1_nid_postfix(preservedRsa);
    EVP_PKEY_free_nid_disambig1_nid_postfix(preservedPkey);
    ExpectEmptyQueue();
}

void* APS5_VABI HeapAllocate(std::size_t size) { return std::malloc(size == 0 ? 1 : size); }
void APS5_VABI TestHeapFree(void* pointer) { std::free(pointer); }
void* APS5_VABI HeapCallocate(std::size_t count, std::size_t size) {
    return std::calloc(count == 0 ? 1 : count, size == 0 ? 1 : size);
}
void* APS5_VABI HeapReallocate(void* pointer, std::size_t size) {
    return std::realloc(pointer, size == 0 ? 1 : size);
}
void* APS5_VABI UnexpectedAlign(std::size_t, std::size_t) { std::abort(); }
void* APS5_VABI UnexpectedRealign(void*, std::size_t, std::size_t) { std::abort(); }
int APS5_VABI UnexpectedPosixAlign(void**, std::size_t, std::size_t) { std::abort(); }

}

int main() {
    std::array<void*, 10> heapApi{
        reinterpret_cast<void*>(HeapAllocate),
        reinterpret_cast<void*>(TestHeapFree),
        reinterpret_cast<void*>(HeapCallocate),
        reinterpret_cast<void*>(HeapReallocate),
        reinterpret_cast<void*>(UnexpectedAlign),
        reinterpret_cast<void*>(UnexpectedRealign),
        reinterpret_cast<void*>(UnexpectedPosixAlign),
    };
    ApplicationHeapRegister_nid_no_patch(heapApi.data());
    TestRsaPrivateFormats();
    TestRsaPublicKey();
    TestEcPrivateFormats(Secp256r1, Ec256Pkcs8Pem, Ec256TraditionalPem);
    TestEcPrivateFormats(Secp384r1, Ec384Pkcs8Pem, Ec384TraditionalPem);
    TestEcPublicKey(Secp256r1, Ec256PublicPem, Ec256Pkcs8Pem);
    TestEcPublicKey(Secp384r1, Ec384PublicPem, Ec384Pkcs8Pem);
    TestConsecutiveRecords();
    TestTextBeforeBegin();
    TestOutputReplacement();
    TestPasswordCallbackNotCalled();
    TestEncryptedWrite();
    TestEncryptedTraditional();
    TestEncryptedPkcs8();
    TestHeaders();
    TestLabels();
    TestCorruptTraditionalEc();
    TestErrors();
    TestPkcs8InTraditionalLabelFallback();
    TestNormalTraditionalCleanQueue();
    TestTraditionalDerValidationAndContext();
    TestRsaPrivateFile();
    TestRsaPrivateFileSequential();
    TestGuestPointers();
    return 0;
}
