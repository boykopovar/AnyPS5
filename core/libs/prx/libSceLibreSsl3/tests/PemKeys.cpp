#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl3/include/AesCcm.hpp"
#include "prx/libSceLibreSsl3/include/PkeyState.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libSceLibreSsl/include/Bio.hpp"
#include "prx/libSceLibreSsl/include/Ec.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <limits>
#include <random>
#include <source_location>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr int RsaType = 6;
constexpr int EcType = 408;
constexpr int Secp256r1 = 415;
constexpr int Secp384r1 = 715;
constexpr int PointConversionUncompressed = 4;
constexpr int BioCommandMemPointer = 3;

constexpr int PemLibrary = 9;
constexpr int PemBadBase64Decode = 100;
constexpr int PemBadDecrypt = 101;
constexpr int PemBadEndLine = 102;
constexpr int PemBadIvChars = 103;
constexpr int PemBadPasswordRead = 104;
constexpr int PemNoStartLine = 108;
constexpr int PemProblemsGettingPassword = 109;
constexpr int PemReadKey = 111;
constexpr int PemUnsupportedEncryption = 114;
constexpr int ErrorReasonAsn1Library = 13;
constexpr int PemNotDekInfo = 105;
constexpr int PemNotEncrypted = 106;
constexpr int PemNotProcType = 107;
constexpr int Asn1DataIsWrong = 109;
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
constexpr int Asn1TooSmall = 224;
constexpr int Asn1WrongTag = 168;
constexpr int Asn1SequenceLengthMismatch = 148;
constexpr int EvpLibrary = 6;
constexpr int EvpBadDecrypt = 100;
constexpr int EvpUnsupportedCipher = 107;
constexpr int EvpWrongFinalBlockLength = 109;
constexpr int EvpDecodeError = 114;
constexpr int EvpKeygenFailure = 120;
constexpr int EvpUnknownPbeAlgorithm = 121;
constexpr int EvpCipherParameterError = 122;
constexpr int EvpUnsupportedKeyLength = 123;
constexpr int EvpUnsupportedKeyDerivationFunction = 124;
constexpr int EvpUnsupportedPrf = 125;
constexpr int EvpUnsupportedSaltType = 126;
constexpr int EvpRExpectingAnRsaKey = 127;
constexpr int EvpNoCipherSet = 131;
constexpr int EvpUnsupportedNumberOfRounds = 135;
constexpr int EvpUnknownDigest = 161;
constexpr int Pkcs12Library = 35;
constexpr int Pkcs12DecodeError = 101;
constexpr int Pkcs12EncryptError = 103;
constexpr int Pkcs12AlgorCipherInitError = 115;
constexpr int Pkcs12CipherFinalError = 116;
constexpr int Pkcs12PbeCryptError = 117;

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
    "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\n"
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

constexpr char RsaTraditionalAes128Pem[] =
    "-----BEGIN RSA PRIVATE KEY-----\n"
    "Proc-Type: 4,ENCRYPTED\n"
    "DEK-Info: AES-128-CBC,6A40E1C335BF59834B06224AF8F6EA64\n"
    "\n"
    "Wc50pCouMMl13X1zqdvLmVSbEh6ys4HOnWAkM40FyIf6BeUV2jb4YrC4r39uoKvr\n"
    "IJ7eY3ddbrPeTcan65yg6z84yyBCA7Lggrt7KQuYSaj+nCGJLdZ1wjwSRHWaOY4D\n"
    "y3zrxICTpqQBfB4j+hKydiylqnXYKMDK9SNehfm61Da5CnH7DMJd3zqXmcCLl4Gu\n"
    "SVp3YnOsZ+znpM5qZ1BPwwY7W3rZbTajHdu6MaJwNgP8QrWTB/EA7frb5TzRcTLc\n"
    "ncrsceTPETW5wvs3d7jiEZJi1s0ZMV+g5NywMLOiEokUNzI5p/U9RbI0BAuwSNws\n"
    "uLOqP4plM7kkmshMaCcOzGwmS6K6iG2GCzJDTzTrv1DYxnwcFe6auPQ5mjHBSgS4\n"
    "M8dOk0eis6xtsRAsp55KUsKzN1EYFQ8DzM0vSUafIah1KQzRCE9XPJoqQN2Udyvi\n"
    "KzIROoqsl/GWe7tU3WzaX6+6gZHzGlWUNCiBwUF8cv3ej8Pn2IpTjBs1fX4xy4sj\n"
    "16hilt9sWrpveq7+CCHmR9am8Jvg1zc58sybbR0JFKnB1yxxJV1JIXSD7gloLFEc\n"
    "1a2R6ufdZ9Y9iXS3hrORkHgXqZHAx0yrrLcwXyVJseIttIvh9y8rBAYP50x8bscW\n"
    "xF1LpUDOH6llyBcSLEJ1PIe+VyolLV8baIx4xbLSP8ynawdQML5uj5aXdEbHVaQQ\n"
    "nmm+khI8VjYIk1jyTQ+yGesJ9HMoqWXXper18XzatRYVDPElE4EgIPYhJmndv2hM\n"
    "NcR+OJZECJHV6tMF0uhPXqnOCypMZDH3j+THZS3PJWZLza3tHtuEKuowq5vRMtGC\n"
    "3MsQv/40xzXrLj50nT1MOnWTR7wHjObZzzGbcCE0wkqkJqjjNEIxc2TDnoRnsAvp\n"
    "n2zlBoeOThQOkxGHH5gHVsQBXi769Kp5KuRws2uY7wwBDG9+J+F0NajX9GFtaO4h\n"
    "r9Z885whShqTS6WC+khjYT63srlATVFbMrc44xWAgkkVrYgXcM0opKpj4AAnmIZk\n"
    "NJP5h9C6U/l8bYgowpRo+xozEjdfWZ/N0giyZV9b/xKcsyel+TiA4xlOZYB0CpMW\n"
    "Ym8INpC02GOXunEJ2RzvuORRE1Rb3CnioeYrqBbupSrj12H1FsQiEa0gKDES29rD\n"
    "BBIqjPkRONmh/TIpaxNyQGChfpXaS7Fwhn8gDR0H0fTDSQ+bPOnTDGOqRnQtopN3\n"
    "3qUX5s4oHsGpoqTe3BymErdelD/8rxv0AXrPjNnMuNHGusSoRdGm4Ta8BsHaC+Xh\n"
    "ZaGYh4YRP/bd2UBtY7rygkKvFKvF7dPpFqQfAK9rwLwRY2KYNCoKOBKAlcTNNsNI\n"
    "zTJyvJMLJtBUuerrZihNgpByasDkadVA/SXF7ND+k4QDz43hYcQVHbtnRi5l05+v\n"
    "XS626VcuccN/WwvmAjhn9zy3GfsQFoUwhtCP4SglQ5G+HH6WRVdktpf8hTwGn8UI\n"
    "nLVCrZ0consqEb11AfTLFw5Ha02vaZjbhG/AnZSXrJ9kE0IPv/ZaROtpP3/uWu/n\n"
    "2ax7z2ot8cNd3cK6cQyEfYLYDbVAdYeK49D4cN9pBkZvbHDgU9gr+ZcEi1786K/M\n"
    "-----END RSA PRIVATE KEY-----\n";

constexpr char Ec256TraditionalAes192Pem[] =
    "-----BEGIN EC PRIVATE KEY-----\n"
    "Proc-Type: 4,ENCRYPTED\n"
    "DEK-Info: AES-192-CBC,B5C4FAD5BC888EE4D5F127CEA0A35931\n"
    "\n"
    "CAHzX26avYBUIb5rpHMGa0ppcqYo9u5f1NZthiQwbq7M4a/+3EVZndc8Kggmb53i\n"
    "cNH0nGQtpWsAX/BLjwA1TpSvPPuXDro1AjB8/gu17ZgldsD728S024jZpi81+8RF\n"
    "g3Va9JK2O6pMrKrUcyKmaMS3OWSkSKZKPXMi5B75FuM=\n"
    "-----END EC PRIVATE KEY-----\n";

constexpr char RsaTraditionalAes256Pem[] =
    "-----BEGIN RSA PRIVATE KEY-----\n"
    "Proc-Type: 4,ENCRYPTED\n"
    "DEK-Info: AES-256-CBC,43963D40468C87C29011A4615FABD9E6\n"
    "\n"
    "C/Ajzn2MHaizQOeneX4tAhAk/IxDIUZizmZ2MUm+NaiZFpKvVE/3MJcLtg8UOQcT\n"
    "f84RFoOAnu7DmzefYEMMKxbQvRn9Gm7MWj7KXNKJVpKxoeAZZ1qNuGOjOLEFLMl2\n"
    "B9OsnP5YcxMkntF3Wot34qrOQm6mOSStmUvN5d3kfLK5sHdL/zaq8Qt9EbX7kMPQ\n"
    "RJnKXVmvkWQsTShEbmAV4vwCFIoi1oj/y+nrSHXBQJPWW8yY0xJzFZr/kfUc8E9t\n"
    "2ViaVpo2Qe8kLthmpHL1MAo9OJEDPRSDBsy8Hmd3QL3Pkyz4FB+qyIR9QHGV0xAG\n"
    "/oz+8W610aDEi8oAl8O10V5xCtVZU078RFTUDtslfEnAGTp/vWA/VezeyK+/eF0t\n"
    "jyS/edZjKhcdBET+gc9jzEQ7geSCviDEkmEwfkFyV8FRryEOf4TfeyrpVrfUp+cM\n"
    "eOeXD2sHtTsYqvO0Q3nG3ecAJBJXy/OXX9aTTvTKu81q28HNvmIIxP67u4+GrFvY\n"
    "TBNtdM9iAjm0oExS0TQFZcAcmZDcrXyauxlJInW/P3aKBCm9snGyrSYfGQv0UYcI\n"
    "3Eu85JMj6fitTAogjST0kh/IIyhk2Gi3lzN0yUEiHnK8uOkOmmQHOhI9CpjsweOS\n"
    "D940+ym3cGsZK8jIaA2JPjaY+tor/9j34RSI5arAoUsyyc+F2enfBH1DGNzOh7mv\n"
    "ICokO9/QQHMMQaGnx/sabuxiN5xYqquNYgJt12AFrtr2v6Yzc5CsufSjmG/fUKrH\n"
    "tOw1UbuptqeJfcHDkYz3LQiqEPJTJBjdIClRHWy1x8QWQojkYy6FC1jNv8LVHt7W\n"
    "j31R0CQ+2ThnWyE6YOr6N2crPotLpP4R6A6TxjiUoMjrr+iAHUMMaDUeditz8mqh\n"
    "B6tZknrjLAp+tEyXwt+4129u/h2ldu27mzlTedemsltp0b218OBRLRaRFWKLLTq4\n"
    "caUWlOG/Yjy+xSUYZWdqUtGEh1vL8LnJqTblECcyXkS6918Vm3doAajIVRmi1OK7\n"
    "p850R7hvgWONMFkuswx4PVtnBM74ODlYfgm484w38BX+CM62zbPC0ZDpxFBCTUnd\n"
    "zlahK+23xDAUJgNLeGgs9wBcDY6yWcEzwNA9ytKSHd6AERAwaQSeUv8ZKKDOW+UI\n"
    "9HfT4nbY5BWZU57WmP8CJjDDcOsxOt3d/M/NVR7iQas3jkxmDZFgDoUTDRz8BR0K\n"
    "NtOJ+1n5IF4TPYfBj7nVdSmoZkOjtclaubQlv/DDxN3MhW4wytmFpLFxIkV/kJRT\n"
    "0f5/5BBiVAMWTxpYR5tnunjPogHVUuja2hwTOqZqvThhb1lyD0HccOkQn+UiXusY\n"
    "u1Gj11/MACgitS4iHCHdHI1joZ+XqnF0F4JMhNNa6Pvr+fAR+BkU5xlzNQtEX/dD\n"
    "aN2dOZhFWMiOYVfQG7KhzmSaTj7jZVcQzMa0db4nm7MpD+jeo6X1lguPXKlgbcpd\n"
    "wpIVL7L+60ym/QkQ00a7b0iBaL3ki94PsfrkwxaqdaWf2gU0Iyu7gW0NSkZDDoue\n"
    "+IykTAc8uX4d374k95CxM/yL968ZQcE2StHCOyDOaM6g1ZYzW0xF1cPd4njCsc9J\n"
    "-----END RSA PRIVATE KEY-----\n";

constexpr char Ec384TraditionalDes3Pem[] =
    "-----BEGIN EC PRIVATE KEY-----\n"
    "Proc-Type: 4,ENCRYPTED\n"
    "DEK-Info: DES-EDE3-CBC,BAFFB33649BDDEFE\n"
    "\n"
    "1I2eNZ2H/qIdMYynzfFmwxqjvgavJpszitITJ3oNUlZWWtg5aEj1PPiMGOssDyfd\n"
    "EKhahM7aR+O5hIZkOUfDE28GpH28CvIsMCJRY36HqnxZMaRpJkHwKm1u9LjAWsfh\n"
    "HylMiFrKBp+L6sp54AGJ17gvxYWPcFlm2XK6IdGm+lu3joL1Bq+OXhzjJMvBFEgN\n"
    "ShvbnjiJuf2XE29qUAbmhr2/aI60wnnZ\n"
    "-----END EC PRIVATE KEY-----\n";

constexpr char RsaTraditionalDesPem[] =
    "-----BEGIN RSA PRIVATE KEY-----\n"
    "Proc-Type: 4,ENCRYPTED\n"
    "DEK-Info: DES-CBC,B2D3C7E35709EF13\n"
    "\n"
    "dFgwg972Xwj8v+wSKDMYulIdwfYPat5+sU0Y3H2FNwxfNmsJ5pZ8Okj5iQ8ZwxGj\n"
    "mMy9sqzv4qd1GiX8lX6DrbaUcNAnoWz8miqmNZ2MH/tB20RjXIEwDbQD/PdBPJin\n"
    "su/Ywo6Utuv5FAgR9QwNMOOpP1vKeBwG8hmEwwrLHHWQQJfF/YOky/stpQLn024g\n"
    "evJ3feIJuKqJxR1BlkK4v1j/F8otiTrH0dOmEGN8emsLjxRR3z1nkHvb+0dJD+GS\n"
    "zK/rA3/vKXgFsMUKH5MIAKsMEaeuikK3OBMJUDsmxlxCj1XkQFviRQaXK2Dch/Fg\n"
    "6Nlrt5l8pXK/xDIqUiUjTKt2L5nmBpNF6XfmXEQaYNwTqCkYtnhS2MUa4M8ZfNMX\n"
    "SzCRnbzE2ltu0iyTGbh8BUcS+VFGRTz50wkajW+t05x4W7qfio2V6Culblv4amIX\n"
    "dvoaq/BHNOdjhVn+4Brd55nQrf+cN4cKXlwZiyEO52K7fcS5V6wTFZZYNxqzz7Ot\n"
    "AshSz/ODd2viMvIx1DA9GhkN+zihjpkyRdWkgm2ksOzR10R9jNAJzd7XYQeXVzzh\n"
    "3EvfX4WuZNOZdKoM3st61hst528VeMW7/LEoq1g/GSS/x0loVi8ygkuiT1B1MZlN\n"
    "5W7gtrsYuU/WY3hHrBqDNM1gAm8IR33PBjN1qJfiWfdho+u0fcCApYiZpzGuDKvB\n"
    "s9ETf1dusxtWv4Iv8kYP+9y3N7QP0e2JpgK9KmJ52+GQia7fH9ljnwR2g2LUn6H0\n"
    "6rRBA4C8jX35J7pNTwyZbJqgYVtyHFqQNSt3qEoMMzTng1foQBQkaZ01V0STuYjZ\n"
    "GiSI5XMy/n5KjJp2njT1AtrQTwMRJ2W4ajQ7BKRcIkAkJsRU9vasrOjvchrDjk2J\n"
    "JCLNJHfK2IhCWt/kJwLi9cxPt0DYslFevyyaE5ikrF/3f5xKzL8TC0sibCJye9CL\n"
    "0m6KT7BtDGAYiz37MFz629FlmatR9ZDR4d9FwY4lHo5D/k+JnXA/xA8jUBC3MiFW\n"
    "kxDMZQKezX0xoShBWEmUvkC0+gmGdaoqD8Ep870L+ncwxkB0kqsVT4n30voJZJLd\n"
    "jHllkh/rK/Od1Zz9VkRURPR0XiTD/n01p79+/zluTseGRUdwEVUzQ7hNVNgRrGEk\n"
    "VRQySXvP2ddqyJ0YBzTJVLg18oPL7D2s8l+tSunc8wrvdoTZq0tOjxvfnLPnUf3/\n"
    "LwWCXtdme3W8qqQgJmNsdS3b+SD7KxWJcmXNXkGhTi84YuYMaIVa6p/M07WHC45I\n"
    "cfIcwZ9Eq8uXzi8gmJS2M27xDvPLcmuTL/alHwCqvHoFVjI5jS078adnnnriyAF9\n"
    "mO0iDRy25JFiBbxEQsSCyGqc8iiQg/4/oejgknzKWsPVlmagbiaVRynwnoLtbS7O\n"
    "WlVFd0ykT42FsQcVo9AvVhPaYtdHkWmQCTD9EE5HM7zE16qmXT9egVit4nKOwQIX\n"
    "vxS/7AL1rkyK0PB+x7DfUVuiQ8b3GxS+JTVj/Z+U2hYadNpEa1bqkCNjFgZoXOwc\n"
    "CUbvoqoyszu/5T+HZf7xpR5WkkudWBGJqSbtY0Xo73BP9q/kcgNxnnopAhNnIjQN\n"
    "-----END RSA PRIVATE KEY-----\n";

constexpr char RsaPkcs8Aes128Sha1Pem[] =
    "-----BEGIN ENCRYPTED PRIVATE KEY-----\n"
    "MIIFHzBJBgkqhkiG9w0BBQ0wPDAbBgkqhkiG9w0BBQwwDgQIECEyQ1RldocCAggA\n"
    "MB0GCWCGSAFlAwQBAgQQASNFZ4mrze/+3LqYdlQyEASCBNBOVZE93au2IX5FiaGc\n"
    "wqS3LBSvRRIjp3GNabkjeqFbjshJig4GrCE28l7lA06iyu+9c/VgbrWGJy8fXw1b\n"
    "M3ZUR9tPgrpW00jOYPqWK30wVB4b+lTyUhM5Eqwp7g3jvZy5+dLX6VcNpItiar55\n"
    "DlKbkgGd6b0wNeUW2wSpKiehmvmtwg6sY1eh4MHoa/VGCkJrwZujIhKH8iJnbOy3\n"
    "A8JajvN2NIL15Cw/hgVG6EB2Tx5nYn0AkRp8skkDfVFJER2uaEdvhGcLv9IpyjF4\n"
    "2gZL4p3WY/mo/7jY0dHsugOhC56WrmEe5WcXr0EH9xUMRwpWmG+KW3cWUhZUDZE/\n"
    "VSLRBHzcFnE5Fo5tQd5I1Ubtu4CJh1uyH/uF064ExiBaaqQwSTklil6t6l9QAIzY\n"
    "4MG8oHspaEwxYFCoaz6d5Epf6CrOhGUNGIQEmHjcH7hhDRPIegLZsEdVENxohEL4\n"
    "QUtpyF/W+E23WOJEPH5CzKGyX85ePunOziWqO2bZJOEBSlVWufBxfZdLeVENQKfU\n"
    "B2a4q4QxFd/wgmQXY51nUnG0XCR2nqDtjccn1C/46QKyQZfbHVlDPNxrtRNm4+O9\n"
    "fiI+5x7r5lcaEUTpL2LZQfcP4JkV+v1M8g7bedGNGHxDhlsf8qnOzCgfCT1tbx6a\n"
    "wyqeZ/UWGCr6qcqvkEA+WdsC91a7tXYvf8QQkoRs0v+XElAcTwV9Jv0DxKw3fCFN\n"
    "N0AQwBKOMEwBCtFONm+jQV8GZMx25pLSWx1Xyc5/u2eWDTplO+dlsCPmF/uRm42M\n"
    "jNsWViM+PSSTBo0OHdR/PM8LM15OjNnn+nRLB59CtXrEsZsUPe8QTqiRlFFxh4fo\n"
    "Q96dqlgr/TyuwH13dfDRLjCHwngwSEqF3wxn88ShGch1V4Nbo5V2VAPh59MfokAQ\n"
    "/iHXSrXxng7MRUu+XvuhbxWKCOqaqsKKevbXhUAF8MRlQsPHXcDA4/0JyrIc1pVF\n"
    "tBnqxoNAvWcuxvR6auEmGrAskfr0Dsix6e9x2qV09aRrqTNDDrvtlo7ldIZUBsiY\n"
    "4CerZ2MgujgXr6ScELxozOrbEzT9PvXyj13p25nrov+jLPPM7FUIG2bRvlFKFgU0\n"
    "WMy0YVr//LIqO/1Kkm1qBrTGBYsUGcMdDtRmCsot/eR2ci1hIl91EeV6WSko+p8R\n"
    "xAUroNfZeF3DcklAi0IjnALwY6u+8hapzEtrumSmuResb1NlXW0dGRfs1vMy0Ts9\n"
    "g4IwXSXAOUp8YQB3mZ+QTP1w6lUDAnBiOIE9kd0b3IJNlCmb9Gas0extBko+DgRd\n"
    "fz3W+YqHvqnkEmGCH5QcUYH5tTPRAMbY4EQeE1ofmVz+uYmoYFkdXsC/6fYHRhUz\n"
    "PF//dGLzd0ZhsvImjd3mLz0CPj5i2Bdjirvhm4bGUIoSjH8E2tBqQ8QcmP4/B3/m\n"
    "3/hjqUELDvNU3cr8Rh/1kTZOpiKFovp2qEWhtPxHl4HC+C+XWEp7evodqgUHGqIB\n"
    "Jnseai7Gt8R08zy++EFk4uty/QyHHEGV8zujCF6+cMmzMCR1j+zb0cVQvcWkAy8G\n"
    "sN/O0P0nerK76AnGLrnwZqBNo8x4b59JnoYpcNKpI87remQ0um+HYqr2dFo4sIwB\n"
    "8feZ9dFb1C0BhXvQJTTXbHRHsg==\n"
    "-----END ENCRYPTED PRIVATE KEY-----\n";

constexpr char Ec256Pkcs8Aes192Sha256Pem[] =
    "-----BEGIN ENCRYPTED PRIVATE KEY-----\n"
    "MIHvMFoGCSqGSIb3DQEFDTBNMCwGCSqGSIb3DQEFDDAfBAgQITJDVGV2hwICBAAC\n"
    "ARgwDAYIKoZIhvcNAgkFADAdBglghkgBZQMEARYEEAEjRWeJq83v/ty6mHZUMhAE\n"
    "gZDFtESEGW+kC9laV6IMvGkVSisqei9isUEYKttdNhU3hYp9D4AcpAI58ze1a2r9\n"
    "IlToogoZtYM8Zcl//BXTf8d1Rr2u8rHBaqsh0FrCXtPJ60UN5IfqpgGlVYTNVuX7\n"
    "2GHvJMVWKI2tU1Zu9sGbDl/0zLbDJU3PO9ThscyaESKGItrRKYeKGDVlou+9EdDB\n"
    "fYo=\n"
    "-----END ENCRYPTED PRIVATE KEY-----\n";

constexpr char RsaPkcs8Aes256Sha512Pem[] =
    "-----BEGIN ENCRYPTED PRIVATE KEY-----\n"
    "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\n"
    "-----END ENCRYPTED PRIVATE KEY-----\n";

constexpr char Ec384Pkcs8Des3Sha256Pem[] =
    "-----BEGIN ENCRYPTED PRIVATE KEY-----\n"
    "MIIBEzBOBgkqhkiG9w0BBQ0wQTApBgkqhkiG9w0BBQwwHAQIECEyQ1RldocCAgIA\n"
    "MAwGCCqGSIb3DQIJBQAwFAYIKoZIhvcNAwcECAEjRWeJq83vBIHAd86yJvLFlYCT\n"
    "HTY2ODQawFRziBWWM97Tp9Q0Tw552ZdrVBQUiu+hryMxN7Mv6mLalFauvqv5fytF\n"
    "tZ3RtfzOjYqMWwzZ5YiwPVjHGsXgk3HQcKRuBSfqDMZlukEUcvq65xt6T8YJc8gk\n"
    "y3R6EzdHQ6WvQD+RcuKr4TdOhsirfsucDAUo+gZj8bm5tt/IpVEv4BERH/iEFUVn\n"
    "yYL8NqWUNaHcIjEWcPKsCTZEfiIJ0kywRpgeNagk97av8jWhjQeE\n"
    "-----END ENCRYPTED PRIVATE KEY-----\n";

constexpr char RsaPkcs8Aes128Md5Pem[] =
    "-----BEGIN ENCRYPTED PRIVATE KEY-----\n"
    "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\n"
    "-----END ENCRYPTED PRIVATE KEY-----\n";

constexpr char RsaPkcs8Pbes1Md5DesPem[] =
    "-----BEGIN ENCRYPTED PRIVATE KEY-----\n"
    "MIIE6TAbBgkqhkiG9w0BBQMwDgQIECEyQ1RldocCAggABIIEyFUoQh9RQpI0vCkO\n"
    "cpqCW9x2X5t7lWZTXskM7I6DToACSepvwG9ITMA+i8yp3B2CcfN8wIXSQjfBwVZK\n"
    "MUxi6u6AGe8SRhlg1aLjJH9Ux0qf5OWvGext84CI5d4o4PTRbXmZZi26cozD0eIV\n"
    "uKnOF/kLVGJ6E7u1YW6Bg6h++4a05vr1n5BJscHcuD2wWhbiuWWJ6fu9hW+KPkcc\n"
    "peezr7OOYw+83cTIANlig0e0xPzCC9SdLlI1CCe047pilhCuSeFUmruSsVV68KPf\n"
    "M33BA5w/H20zM0/xTkM/wfhB741sz93b8L0PUd3p3ZUDgJZXO+iB30j51+vzrwdl\n"
    "+ISoRyKQcv0SNwgXIjtOtOAfeIGZMMUxEvF4yj664PDbKYKk9vZiDMmMCT7pgyro\n"
    "VP/1Y0dimS9MngMgQdKwy618ZZc82U+42gFpeT9wK/ghNhfajP59f/LLNflFNbn7\n"
    "Fb7r6L+qLEWclfoSyu3ygOlVXaFspD/g7bNxZv7roaXZfrqZVNQDuqBG3ZQNsAHm\n"
    "WocOiFRqkpl18sRjlD4fiVYonnukCzQ/rmWtJF8lp0UxuXFNYBrNG6NI1n+osrf4\n"
    "Unwc419x2RrLxyw4M2bPK3ZNLcKlPFN5or8Dngsot6M+QuXlqOIkNXNeQIdjqLPc\n"
    "wBC9CHmyD3uZF6YYqdaCdH6j90h4ROJ4Ois4ZjsgPjEYFKtokhost1OzQaq99iPN\n"
    "5EDqUrjiN4apzsulqpDMDu82mRaccGJHLuwTTDvykdSHRIqj76pGjuBoSeLgC1UN\n"
    "pWE+aZbv0z8Ru4I/JGf2SkYHXKPtm+PvDofmqsw4lnFtneEzIk6eww5mqNyUx4pl\n"
    "jzNKSa9dILexHMce5FL/XZJuI1f3ffpZteDMDOen7BhGKlOSZMrBpi64uMlylBUl\n"
    "cGe853dNZvvDP4oBJPMgGIgtAibEARsB4YpJWywOYFyTI0cJ7xto/QGL4fP/BT3v\n"
    "XQCm7LO7tsryKt02k1jFYnQLFCe9ArEFqTkhrU9hYHJCX1JhXAv1q7GSBBSoYQZQ\n"
    "nbHjDbrii/PbuoHhWvOuAis9MgX3Jrhn4hRQG20DqiUJczyxhE/Fbhf1cpZ2zmBz\n"
    "dt6AUj6XFQVSHo6vWw69WuK+HYsszUUUjf+YB78lYw1G+7iyIof/mRdEZVzBjyEh\n"
    "vYAEjRdjs4edS/+NQAdgCDUO/fxzbDlSrAyu1/nV9cknmaNnOJD95rfnBmKDPwIj\n"
    "oic234530IaWepys/o8VGGm0i/nUA3/qSSdnR/0dCJYQ475Bvyh5oIQ78hwCZIR/\n"
    "o5Ocy9y75td7vx6/VXCwyrg7R6sYRhyTckgfl4z6J+7BhTphn82gYy/r2S16zxXK\n"
    "yuSHIHiSQ+KDjwx+f8M6sSFnPFrKDLYbUjmZWq9Oca2BbWVQzGz2+EkLBcvBujpG\n"
    "aOG7T1ijWKYMfNdVaSPW4VhusTmcFuVNi+n4vJK+ZzR1yt5VvBJQCefEHfwU+VH5\n"
    "WhHQ5lZqg1QKkRitoCw59B83y1unvvW98fBT/8u1Kfp4Qwpj+92fznZ4DXE/k8w5\n"
    "Y5QkZkiDSBdqfliXi4yJwIxLe+63xTnfdBqgiiH2hymqKjQMHi37hmrMC+/IYvIj\n"
    "r6hzQMimmyXi3R9juQ==\n"
    "-----END ENCRYPTED PRIVATE KEY-----\n";

constexpr char Ec256Pkcs8Pkcs12Sha1Des3Pem[] =
    "-----BEGIN ENCRYPTED PRIVATE KEY-----\n"
    "MIGxMBwGCiqGSIb3DQEMAQMwDgQIECEyQ1RldocCAggABIGQ6idpmu4QYEYgCUu6\n"
    "zc3Y5OYEa8aOTDcGLPYs7m8/ok0GvtKyL0fJ7w1Fwve8zRcx159t6T0Km8MpdVPy\n"
    "6x4ph3aJ8yMYhtuSxLmV+qkYQlFCDIhStczo2VvMIc2j47oktFQVNVLGpb6o3zwb\n"
    "9ibmZy3+TuIH79/cTGp/waQOUoopbla4UAG4wjm5Z6QvbGm6\n"
    "-----END ENCRYPTED PRIVATE KEY-----\n";

constexpr char Pkcs8DecryptedEmptySeqPem[] =
    "-----BEGIN ENCRYPTED PRIVATE KEY-----\n"
    "MFwwSAYJKoZIhvcNAQUNMDswGgYJKoZIhvcNAQUMMA0ECBAhMkNUZXaHAgFkMB0G\n"
    "CWCGSAFlAwQBAgQQ2LBORzpvQdlhtvf7/qFAFAQQUJt/nm6DDoGrF46bTGSRyg==\n"
    "-----END ENCRYPTED PRIVATE KEY-----\n";

constexpr char Ec256Pkcs8Aes128Sha224Pem[] =
    "-----BEGIN ENCRYPTED PRIVATE KEY-----\n"
    "MIHsMFcGCSqGSIb3DQEFDTBKMCkGCSqGSIb3DQEFDDAcBAgQITJDVGV2hwICAgAw\n"
    "DAYIKoZIhvcNAggFADAdBglghkgBZQMEAQIEEAEjRWeJq83v/ty6mHZUMhAEgZAw\n"
    "HkWRGkBdwLrCnbR/KsB8p58F7+wvWFFqKnttnjh4ewt9LO0aFqO70Kto+3luvWMO\n"
    "yCF7NDey3gpSmmd/tozz+F6WE3LisADSRXa6LkUxShM2mGtwwn+cwz46dUPiHEnX\n"
    "RZkuYZdDZgIu57EehJvUCgPjzlJRHBiqD2faD/IKR0BDp8rkm5HB56mRTjjU3r4=\n"
    "-----END ENCRYPTED PRIVATE KEY-----\n";

constexpr char RsaPkcs8Aes256Sha384Pem[] =
    "-----BEGIN ENCRYPTED PRIVATE KEY-----\n"
    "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\n"
    "-----END ENCRYPTED PRIVATE KEY-----\n";

constexpr char Ec256Pkcs8DesSha1Pem[] =
    "-----BEGIN ENCRYPTED PRIVATE KEY-----\n"
    "MIHSMD0GCSqGSIb3DQEFDTAwMBsGCSqGSIb3DQEFDDAOBAgQITJDVGV2hwICAgAw\n"
    "EQYFKw4DAgcECAEjRWeJq83vBIGQ57xDaN48x8egtItwfnp+c+l2WiHtxJ5F80dE\n"
    "t2QSPXuDSxWDUuDPRAc4IadAXbQyqo7BykYVixPryuGcaHpgfSyE8fAICSZsmIXn\n"
    "CkKBp4lw2hb0FQyaJjzsVTqS+hEewFghDH/3wD7khd9HNCWdvR3FA5QAO/wy+eb8\n"
    "h+boaBFe6vZu9Qfrjtg7U1i/HTHE\n"
    "-----END ENCRYPTED PRIVATE KEY-----\n";

constexpr char RsaPkcs8Pbes1Sha1DesPem[] =
    "-----BEGIN ENCRYPTED PRIVATE KEY-----\n"
    "MIIE6TAbBgkqhkiG9w0BBQowDgQIECEyQ1RldocCAgQABIIEyCEY1uHaaJD8GKIG\n"
    "q32IFo0zaD+5wtXLX/M2QCzopc2LxkM1iUyzr6yYGd+huuVD21/Amny/xpLfAjER\n"
    "VY6lppr6y5Q+mWMA9kc1sEPsahrj4cR+0c7ofXdDJNvyZ9yZYn3YlFFoMKUemUw3\n"
    "GKsRMg3/nZgH00iU9olpjL+lYfyzfuIzw5GTSdwxIkhl+DrPs7khqjd8MeRJOF2Y\n"
    "pDDNMsnofgtWOThFHietPO49hjHnIJWpKKTjPmEQjosmuk4UD1pNZSP6HaWlKdvu\n"
    "ZKCzfREz3EJSbCR+AeihaifH4h6eabuyrDhEFxAOFLqfJkmShAUarapuHbZR5EHZ\n"
    "hjh4V00CeYV3/X00ckYP9BBKuk1jd4SHX+cCcPvFY7iMO6QVrBaSZ8g7IID/jcan\n"
    "LqSSle4tUhbSDypnrvulebHJ+lFAlEt8FjjItB3diWpLJq65VOQnv+I5hj1bN1yo\n"
    "KWWDT2bdeZkRmm4w3u7t4GFTV0keH1lXrCz5jcbS3nSl9VkSrawUa/aPYsNW/tQb\n"
    "w6PGMeQpMPoLfiNhTICTrFVg8GRonwQS5pTQYlN5tnz+CW5XDX3EXk7TAXcmCOa1\n"
    "VjENiRs1blVRwcI1drecTz4h7Y+NarfU4Ut2vZW1TqYIhFtlhgOGF8qTeJD7Y0Pp\n"
    "Iqko99ftFUClUC/JjquSSKwyyalgBum5sjdfwx/3p63GSsxcsiIIg/9mvFjhlk+h\n"
    "SokrBx3CL3rV4OB72+qLoQ1KwvwLulzYZfbveEfkMSVHjIXDep3nM8njYdlzE+97\n"
    "NYRjJtjNCR0cBK+5bKHhdsDm2cq/7Ss3JC/jkn6vbUvb0O8LLvAQ0CVFhtZrvE7v\n"
    "yQOMv9xRZTTlSlVKpNqZMFvE7Bz/9YW3JWga6KDSinnEkfvUQ9YKkDOr0nBeXQCU\n"
    "WNNJWf1PHK1VJFuqckQcxukEsalFf7mxsZa/qNqgxvb0kEZoYz5GG//tX9tpKufe\n"
    "KFO9D1v1aYuZhvfBkjMFpAwRerJW/DvURW8/4NDEOZhKXEByJNO12KuTRJFpQTYV\n"
    "yp4MqyiFxhccRb4y1TWBU6E3+cyhDA9tifadB5OzyWI5F6HV/iRFuZFa7eEVo/E8\n"
    "ITv9YGlqH+YV1pg8xVr4mx+b6m4f6oumZ5gYBBWFMRCZpS4HrdsTZmoRRH/pivuv\n"
    "GFr+91VyPwhvUE2hm68DtKFSm81+GrXqctdoXDhZXCB6St+zAXvaMwciCXXMTySF\n"
    "QfzbWtvna5uw9AasgkvqOhYPM6ndM1gPx1BzH/D2qwKzqNCxYDykhqkuGt6kCZBo\n"
    "ChcAZEigSfLFl0SxxKLXqABPEuKWgNz0OdtW0JvkMG79RznQa9ZWuMGJPq8awpCw\n"
    "1mf6EhZUzbk0JqANs6tvY1NTMHuIKDCyay5Zf4PCKpsUae73Lv0RAkR8JCV6A+S8\n"
    "JpI122SMsEYepcKgRLKaOLOhj5QjghKpCIOsJWIKpJ8vJt3x2BAlk7GW4h8Lv74X\n"
    "RtT47jrlvsIFXAVZo5NrWgGTZGI2cmYBJ3+CW3daVlwo0y++jKKnNCszbKnmdqJB\n"
    "7kXAt1FmeYCbQLq+SYJwn4FViiu4S4XfEI+ykmWRau2dbMOW9u+HmUrCjuK8qBPx\n"
    "WKjRRjoApb3IniE2XQ==\n"
    "-----END ENCRYPTED PRIVATE KEY-----\n";

int passwordCallbackCalls = 0;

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

int APS5_VABI StringPasswordCallback(char* buffer, int size, int readFlag, void* userData) {
    static_cast<void>(readFlag);
    ++passwordCallbackCalls;
    const auto* password = static_cast<const char*>(userData);
    const std::size_t length = std::strlen(password);
    if (length > static_cast<std::size_t>(size)) return -1;
    std::memcpy(buffer, password, length);
    return static_cast<int>(length);
}

int APS5_VABI EmptyPasswordCallback(char*, int, int, void*) {
    ++passwordCallbackCalls;
    return 0;
}

int APS5_VABI FailingPasswordCallback(char*, int, int, void*) {
    ++passwordCallbackCalls;
    return -1;
}

int APS5_VABI OversizedPasswordCallback(char*, int size, int, void*) {
    ++passwordCallbackCalls;
    return size + 1;
}

std::vector<unsigned char> Pkcs8DerRecord(const std::vector<unsigned char>& der) {
    return EncodePemRecord("ENCRYPTED PRIVATE KEY", der);
}

void TestEncryptedRejected() {
    passwordCallbackCalls = 0;
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(BytesOf(RsaEncryptedPem), nullptr, CountingPasswordCallback, nullptr) == nullptr);
    ExpectErrorSequence({{EvpLibrary, EvpBadDecrypt}, {Pkcs12Library, Pkcs12CipherFinalError},
        {Pkcs12Library, Pkcs12PbeCryptError}, {PemLibrary, ErrorReasonAsn1Library}});
    Require(passwordCallbackCalls == 1);

    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(BytesOf(EncryptedHeaderPem), nullptr, CountingPasswordCallback, nullptr) == nullptr);
    ExpectErrorSequence({{EvpLibrary, EvpBadDecrypt}, {PemLibrary, PemBadDecrypt}});
    Require(passwordCallbackCalls == 2);

    auto* key = KeyFromPkcs8Der(BodyBytes(BytesOf(RsaPkcs8Pem)));
    const LibreSslEvpCipher* unsupportedCipher = EVP_aes_128_ccm_nid_postfix();
    Require(unsupportedCipher != nullptr);
    bool thrown = false;
    try {
        WrittenPrivateBytes(key, reinterpret_cast<const LibreSsl3EvpCipher*>(unsupportedCipher));
    } catch (const std::runtime_error&) {
        thrown = true;
    }
    Require(thrown);

    const std::string unimplementedDek =
        "-----BEGIN RSA PRIVATE KEY-----\n"
        "Proc-Type: 4,ENCRYPTED\n"
        "DEK-Info: BF-CBC,0123456789ABCDEF\n"
        "\n"
        "QUJDREVGR0hJSktMTU5PUA==\n"
        "-----END RSA PRIVATE KEY-----\n";
    thrown = false;
    try {
        ReadPrivateKey(BytesOf(unimplementedDek.c_str()), nullptr, CountingPasswordCallback, nullptr);
    } catch (const std::runtime_error&) {
        thrown = true;
    }
    Require(thrown);

    const std::string rc2Dek =
        "-----BEGIN RSA PRIVATE KEY-----\n"
        "Proc-Type: 4,ENCRYPTED\n"
        "DEK-Info: RC2-64-CBC,0123456789ABCDEF\n"
        "\n"
        "QUJDREVGR0hJSktMTU5PUA==\n"
        "-----END RSA PRIVATE KEY-----\n";
    thrown = false;
    try {
        ReadPrivateKey(BytesOf(rc2Dek.c_str()), nullptr, CountingPasswordCallback, nullptr);
    } catch (const std::runtime_error&) {
        thrown = true;
    }
    Require(thrown);

    const std::string aesCtrDek =
        "-----BEGIN RSA PRIVATE KEY-----\n"
        "Proc-Type: 4,ENCRYPTED\n"
        "DEK-Info: AES-128-CTR,0123456789ABCDEF0123456789ABCDEF\n"
        "\n"
        "QUJDREVGR0hJSktMTU5PUA==\n"
        "-----END RSA PRIVATE KEY-----\n";
    thrown = false;
    try {
        ReadPrivateKey(BytesOf(aesCtrDek.c_str()), nullptr, CountingPasswordCallback, nullptr);
    } catch (const std::runtime_error&) {
        thrown = true;
    }
    Require(thrown);

    const std::vector<unsigned char> pbeMd2DesDer{
        0x30, 0x15,
          0x30, 0x0d,
            0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x01,
            0x05, 0x00,
          0x04, 0x04, 1, 2, 3, 4,
    };
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(Pkcs8DerRecord(pbeMd2DesDer), nullptr, StringPasswordCallback,
        const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{EvpLibrary, EvpUnknownDigest}, {Pkcs12Library, Pkcs12AlgorCipherInitError},
        {Pkcs12Library, Pkcs12PbeCryptError}, {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> pbeMd2Rc2Der{
        0x30, 0x15,
          0x30, 0x0d,
            0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x04,
            0x05, 0x00,
          0x04, 0x04, 1, 2, 3, 4,
    };
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(Pkcs8DerRecord(pbeMd2Rc2Der), nullptr, StringPasswordCallback,
        const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{EvpLibrary, EvpUnknownDigest}, {Pkcs12Library, Pkcs12AlgorCipherInitError},
        {Pkcs12Library, Pkcs12PbeCryptError}, {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> pbkdf2OuterDer{
        0x30, 0x1e,
          0x30, 0x16,
            0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0c,
            0x30, 0x09, 0x04, 0x02, 1, 2, 0x02, 0x03, 0x00, 0x00, 0x01,
          0x04, 0x04, 1, 2, 3, 4,
    };
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(Pkcs8DerRecord(pbkdf2OuterDer), nullptr, StringPasswordCallback,
        const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{EvpLibrary, EvpNoCipherSet}, {EvpLibrary, EvpKeygenFailure},
        {Pkcs12Library, Pkcs12AlgorCipherInitError}, {Pkcs12Library, Pkcs12PbeCryptError},
        {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> pbeMd5Rc2Der{
        0x30, 0x15,
          0x30, 0x0d,
            0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x06,
            0x05, 0x00,
          0x04, 0x04, 1, 2, 3, 4,
    };
    thrown = false;
    try {
        ReadPrivateKey(Pkcs8DerRecord(pbeMd5Rc2Der), nullptr, StringPasswordCallback,
            const_cast<char*>("secret"));
    } catch (const std::runtime_error&) {
        thrown = true;
    }
    Require(thrown);

    const std::vector<unsigned char> pbes2AesCtrDer{
        0x30, 0x41,
          0x30, 0x37,
            0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0d,
            0x30, 0x2a,
              0x30, 0x15,
                0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0c,
                0x30, 0x08, 0x04, 0x02, 1, 2, 0x02, 0x02, 0x08, 0x00,
              0x30, 0x11,
                0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x01, 0x06,
                0x04, 0x04, 1, 2, 3, 4,
          0x04, 0x06, 1, 2, 3, 4, 5, 6,
    };
    thrown = false;
    try {
        ReadPrivateKey(Pkcs8DerRecord(pbes2AesCtrDer), nullptr, StringPasswordCallback,
            const_cast<char*>("secret"));
    } catch (const std::runtime_error&) {
        thrown = true;
    }
    Require(thrown);

    EVP_PKEY_free_nid_disambig1_nid_postfix(key);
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

void TestEncryptedTraditionalKeys() {
    auto* rsaReference = KeyFromPkcs8Der(BodyBytes(BytesOf(RsaPkcs8Pem)));
    auto* ec256Reference = KeyFromPkcs8Der(BodyBytes(BytesOf(Ec256Pkcs8Pem)));
    auto* ec384Reference = KeyFromPkcs8Der(BodyBytes(BytesOf(Ec384Pkcs8Pem)));

    struct TraditionalCase {
        const char* pem;
        const char* password;
        int keyType;
        int curve;
        const LibreSsl3EvpPkey* reference;
    };
    const std::array<TraditionalCase, 5> cases{{
        {RsaTraditionalAes128Pem, "secret-aes128", RsaType, 0, rsaReference},
        {Ec256TraditionalAes192Pem, "secret-aes192", EcType, Secp256r1, ec256Reference},
        {RsaTraditionalAes256Pem, "secret-aes256", RsaType, 0, rsaReference},
        {Ec384TraditionalDes3Pem, "secret-des3", EcType, Secp384r1, ec384Reference},
        {RsaTraditionalDesPem, "secret-des", RsaType, 0, rsaReference},
    }};

    for (const auto& entry : cases) {
        ERR_clear_error_nid_postfix();
        passwordCallbackCalls = 0;
        auto* byCallback = ReadPrivateKey(
            BytesOf(entry.pem), nullptr, StringPasswordCallback, const_cast<char*>(entry.password));
        Require(byCallback != nullptr && byCallback->type == entry.keyType);
        Require(passwordCallbackCalls == 1);
        ExpectEmptyQueue();
        if (entry.keyType == RsaType) {
            CompareRsa(static_cast<const LibreSsl3Rsa*>(byCallback->key),
                static_cast<const LibreSsl3Rsa*>(entry.reference->key), true);
        } else {
            CompareEc(static_cast<const EcKey*>(byCallback->key),
                static_cast<const EcKey*>(entry.reference->key), entry.curve, true);
        }
        EVP_PKEY_free_nid_disambig1_nid_postfix(byCallback);

        ERR_clear_error_nid_postfix();
        auto* byUserData = ReadPrivateKey(BytesOf(entry.pem), nullptr, nullptr, const_cast<char*>(entry.password));
        Require(byUserData != nullptr && byUserData->type == entry.keyType);
        ExpectEmptyQueue();
        if (entry.keyType == RsaType) {
            CompareRsa(static_cast<const LibreSsl3Rsa*>(byUserData->key),
                static_cast<const LibreSsl3Rsa*>(entry.reference->key), true);
        } else {
            CompareEc(static_cast<const EcKey*>(byUserData->key),
                static_cast<const EcKey*>(entry.reference->key), entry.curve, true);
        }
        EVP_PKEY_free_nid_disambig1_nid_postfix(byUserData);
    }

    std::string aliasPem(RsaTraditionalAes128Pem);
    const std::size_t dekPos = aliasPem.find("AES-128-CBC");
    Require(dekPos != std::string::npos);
    aliasPem.replace(dekPos, 11, "AES128");
    ERR_clear_error_nid_postfix();
    auto* aliasKey = ReadPrivateKey(BytesOf(aliasPem.c_str()), nullptr, nullptr, const_cast<char*>("secret-aes128"));
    Require(aliasKey != nullptr && aliasKey->type == RsaType);
    CompareRsa(static_cast<const LibreSsl3Rsa*>(aliasKey->key),
        static_cast<const LibreSsl3Rsa*>(rsaReference->key), true);
    ExpectEmptyQueue();
    EVP_PKEY_free_nid_disambig1_nid_postfix(aliasKey);

    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(BytesOf(RsaTraditionalAes128Pem), nullptr, nullptr, const_cast<char*>("wrong")) == nullptr);
    ExpectErrorSequence({{EvpLibrary, EvpBadDecrypt}, {PemLibrary, PemBadDecrypt}});

    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(BytesOf(RsaTraditionalAes128Pem), nullptr, EmptyPasswordCallback, nullptr) == nullptr);
    ExpectErrorSequence({{PemLibrary, PemBadPasswordRead}});

    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(BytesOf(RsaTraditionalAes128Pem), nullptr, FailingPasswordCallback, nullptr) == nullptr);
    ExpectErrorSequence({{PemLibrary, PemBadPasswordRead}});

    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(BytesOf(RsaTraditionalAes128Pem), nullptr, OversizedPasswordCallback, nullptr) == nullptr);
    ExpectErrorSequence({{PemLibrary, PemBadPasswordRead}});

    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(BytesOf(RsaTraditionalAes128Pem), nullptr, nullptr, const_cast<char*>("")) == nullptr);
    ExpectErrorSequence({{PemLibrary, PemBadPasswordRead}});

    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(BytesOf(RsaTraditionalAes128Pem), nullptr, nullptr, nullptr) == nullptr);
    ExpectErrorSequence({{PemLibrary, PemProblemsGettingPassword}, {PemLibrary, PemBadPasswordRead}});

    std::string corruptedPad(RsaTraditionalAes128Pem);
    const std::size_t endLine = corruptedPad.rfind("\n-----END RSA PRIVATE KEY-----");
    Require(endLine != std::string::npos && endLine > 4);
    corruptedPad[endLine - 2] = (corruptedPad[endLine - 2] == 'A') ? 'B' : 'A';
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(BytesOf(corruptedPad.c_str()), nullptr, nullptr,
        const_cast<char*>("secret-aes128")) == nullptr);
    ExpectErrorSequence({{EvpLibrary, EvpBadDecrypt}, {PemLibrary, PemBadDecrypt}});

    const char* shortBlockPem =
        "-----BEGIN RSA PRIVATE KEY-----\n"
        "Proc-Type: 4,ENCRYPTED\n"
        "DEK-Info: AES-128-CBC,5D92A8FE0AB34C041BEA60A4C16162FC\n"
        "\n"
        "QUJDREVG\n"
        "-----END RSA PRIVATE KEY-----\n";
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(BytesOf(shortBlockPem), nullptr, nullptr, const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{EvpLibrary, EvpWrongFinalBlockLength}, {PemLibrary, PemBadDecrypt}});

    const char* unknownDekPem =
        "-----BEGIN RSA PRIVATE KEY-----\n"
        "Proc-Type: 4,ENCRYPTED\n"
        "DEK-Info: FOOBAR-CBC,5D92A8FE0AB34C041BEA60A4C16162FC\n"
        "\n"
        "gdF0NqYlgIOCD9E5EYDdckZ7x6fNI9rUzDNpNUGEtKOIRsM6zEJ5WeAgDHykETce\n"
        "-----END RSA PRIVATE KEY-----\n";
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(BytesOf(unknownDekPem), nullptr, nullptr, const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{PemLibrary, PemUnsupportedEncryption}});

    const char* lowercaseDekPem =
        "-----BEGIN RSA PRIVATE KEY-----\n"
        "Proc-Type: 4,ENCRYPTED\n"
        "DEK-Info: aes-128-cbc,5D92A8FE0AB34C041BEA60A4C16162FC\n"
        "\n"
        "gdF0NqYlgIOCD9E5EYDdckZ7x6fNI9rUzDNpNUGEtKOIRsM6zEJ5WeAgDHykETce\n"
        "-----END RSA PRIVATE KEY-----\n";
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(BytesOf(lowercaseDekPem), nullptr, nullptr, const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{PemLibrary, PemUnsupportedEncryption}});

    const char* shortIvPem =
        "-----BEGIN RSA PRIVATE KEY-----\n"
        "Proc-Type: 4,ENCRYPTED\n"
        "DEK-Info: AES-128-CBC,5D92A8FE0AB34C04\n"
        "\n"
        "gdF0NqYlgIOCD9E5EYDdckZ7x6fNI9rUzDNpNUGEtKOIRsM6zEJ5WeAgDHykETce\n"
        "-----END RSA PRIVATE KEY-----\n";
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(BytesOf(shortIvPem), nullptr, nullptr, const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{PemLibrary, PemBadIvChars}});

    const char* badIvCharsPem =
        "-----BEGIN RSA PRIVATE KEY-----\n"
        "Proc-Type: 4,ENCRYPTED\n"
        "DEK-Info: AES-128-CBC,ZZ92A8FE0AB34C041BEA60A4C16162FC\n"
        "\n"
        "gdF0NqYlgIOCD9E5EYDdckZ7x6fNI9rUzDNpNUGEtKOIRsM6zEJ5WeAgDHykETce\n"
        "-----END RSA PRIVATE KEY-----\n";
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(BytesOf(badIvCharsPem), nullptr, nullptr, const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{PemLibrary, PemBadIvChars}});

    std::string lowerIvPem(RsaTraditionalAes128Pem);
    const std::size_t ivOffset = lowerIvPem.find("6A40E1C335BF59834B06224AF8F6EA64");
    Require(ivOffset != std::string::npos);
    lowerIvPem.replace(ivOffset, 32, "6a40e1c335bf59834b06224af8f6ea64");
    ERR_clear_error_nid_postfix();
    auto* lowerIvKey = ReadPrivateKey(std::vector<unsigned char>(lowerIvPem.begin(), lowerIvPem.end()), nullptr,
        nullptr, const_cast<char*>("secret-aes128"));
    Require(lowerIvKey != nullptr && lowerIvKey->type == RsaType);
    CompareRsa(static_cast<const LibreSsl3Rsa*>(lowerIvKey->key),
        static_cast<const LibreSsl3Rsa*>(rsaReference->key), true);
    ExpectEmptyQueue();
    EVP_PKEY_free_nid_disambig1_nid_postfix(lowerIvKey);

    EVP_PKEY_free_nid_disambig1_nid_postfix(ec384Reference);
    EVP_PKEY_free_nid_disambig1_nid_postfix(ec256Reference);
    EVP_PKEY_free_nid_disambig1_nid_postfix(rsaReference);
}

void TestEncryptedPkcs8Keys() {
    auto* rsaReference = KeyFromPkcs8Der(BodyBytes(BytesOf(RsaPkcs8Pem)));
    auto* ec256Reference = KeyFromPkcs8Der(BodyBytes(BytesOf(Ec256Pkcs8Pem)));
    auto* ec384Reference = KeyFromPkcs8Der(BodyBytes(BytesOf(Ec384Pkcs8Pem)));

    struct Pkcs8Case {
        const char* pem;
        const char* password;
        int keyType;
        int curve;
        const LibreSsl3EvpPkey* reference;
    };
    const std::array<Pkcs8Case, 11> cases{{
        {RsaPkcs8Aes128Sha1Pem, "secret-p8-1", RsaType, 0, rsaReference},
        {Ec256Pkcs8Aes192Sha256Pem, "secret-p8-2", EcType, Secp256r1, ec256Reference},
        {RsaPkcs8Aes256Sha512Pem, "secret-p8-3", RsaType, 0, rsaReference},
        {Ec384Pkcs8Des3Sha256Pem, "secret-p8-4", EcType, Secp384r1, ec384Reference},
        {RsaPkcs8Aes128Md5Pem, "secret-p8-5", RsaType, 0, rsaReference},
        {Ec256Pkcs8Aes128Sha224Pem, "secret-p8-224", EcType, Secp256r1, ec256Reference},
        {RsaPkcs8Aes256Sha384Pem, "secret-p8-384", RsaType, 0, rsaReference},
        {Ec256Pkcs8DesSha1Pem, "secret-p8-des", EcType, Secp256r1, ec256Reference},
        {RsaPkcs8Pbes1Md5DesPem, "secret-pbes1", RsaType, 0, rsaReference},
        {RsaPkcs8Pbes1Sha1DesPem, "secret-pbes1-sha1", RsaType, 0, rsaReference},
        {Ec256Pkcs8Pkcs12Sha1Des3Pem, "secret-p12", EcType, Secp256r1, ec256Reference},
    }};

    for (const auto& entry : cases) {
        ERR_clear_error_nid_postfix();
        auto* byCallback = ReadPrivateKey(
            BytesOf(entry.pem), nullptr, StringPasswordCallback, const_cast<char*>(entry.password));
        Require(byCallback != nullptr && byCallback->type == entry.keyType);
        ExpectEmptyQueue();
        if (entry.keyType == RsaType) {
            CompareRsa(static_cast<const LibreSsl3Rsa*>(byCallback->key),
                static_cast<const LibreSsl3Rsa*>(entry.reference->key), true);
        } else {
            CompareEc(static_cast<const EcKey*>(byCallback->key),
                static_cast<const EcKey*>(entry.reference->key), entry.curve, true);
        }
        EVP_PKEY_free_nid_disambig1_nid_postfix(byCallback);

        ERR_clear_error_nid_postfix();
        auto* byUserData = ReadPrivateKey(BytesOf(entry.pem), nullptr, nullptr, const_cast<char*>(entry.password));
        Require(byUserData != nullptr && byUserData->type == entry.keyType);
        ExpectEmptyQueue();
        EVP_PKEY_free_nid_disambig1_nid_postfix(byUserData);
    }

    {
        GuestPemFileFixture rsaFile(RsaPkcs8Aes128Sha1Pem);
        ERR_clear_error_nid_postfix();
        LibreSsl3Rsa* rsa = PEM_read_RSAPrivateKey_nid_disambig1_nid_postfix(
            rsaFile.Get(), nullptr, nullptr, const_cast<char*>("secret-p8-1"));
        Require(rsa != nullptr);
        CompareRsa(rsa, static_cast<const LibreSsl3Rsa*>(rsaReference->key), true);
        ExpectEmptyQueue();
        RSA_free_nid_disambig1_nid_postfix(rsa);
        rsaFile.CloseAndVerify();

        GuestPemFileFixture ecFile(Ec256Pkcs8Aes192Sha256Pem);
        ERR_clear_error_nid_postfix();
        Require(PEM_read_RSAPrivateKey_nid_disambig1_nid_postfix(
            ecFile.Get(), nullptr, nullptr, const_cast<char*>("secret-p8-2")) == nullptr);
        ExpectErrorSequence({{EvpLibrary, EvpRExpectingAnRsaKey}});
        ecFile.CloseAndVerify();
    }

    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(BytesOf(RsaPkcs8Aes128Sha1Pem), nullptr, nullptr, const_cast<char*>("wrong")) == nullptr);
    ExpectErrorSequence({{EvpLibrary, EvpBadDecrypt}, {Pkcs12Library, Pkcs12CipherFinalError},
        {Pkcs12Library, Pkcs12PbeCryptError}, {PemLibrary, ErrorReasonAsn1Library}});

    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(BytesOf(RsaPkcs8Aes128Sha1Pem), nullptr, EmptyPasswordCallback, nullptr) == nullptr);
    ExpectErrorSequence({{PemLibrary, PemBadPasswordRead}});

    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(BytesOf(RsaPkcs8Aes128Sha1Pem), nullptr, FailingPasswordCallback, nullptr) == nullptr);
    ExpectErrorSequence({{PemLibrary, PemBadPasswordRead}});

    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(BytesOf(RsaPkcs8Aes128Sha1Pem), nullptr, nullptr, nullptr) == nullptr);
    ExpectErrorSequence({{PemLibrary, PemProblemsGettingPassword}, {PemLibrary, PemBadPasswordRead}});

    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(BytesOf(Pkcs8DecryptedEmptySeqPem), nullptr, nullptr,
        const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{ErrorReasonAsn1Library, Asn1FieldMissing}, {Pkcs12Library, Pkcs12DecodeError},
        {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> unknownPbeDer{
        0x30, 0x11,
          0x30, 0x07,
            0x06, 0x03, 0x2a, 0x03, 0x04,
            0x05, 0x00,
          0x04, 0x06, 1, 2, 3, 4, 5, 6,
    };
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(Pkcs8DerRecord(unknownPbeDer), nullptr, nullptr, const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{EvpLibrary, EvpUnknownPbeAlgorithm}, {Pkcs12Library, Pkcs12AlgorCipherInitError},
        {Pkcs12Library, Pkcs12PbeCryptError}, {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> unknownKdfDer{
        0x30, 0x26,
          0x30, 0x1c,
            0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0d,
            0x30, 0x0f,
              0x30, 0x05, 0x06, 0x03, 0x2a, 0x03, 0x04,
              0x30, 0x06, 0x06, 0x04, 0x2a, 0x03, 0x04, 0x05,
          0x04, 0x06, 1, 2, 3, 4, 5, 6,
    };
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(Pkcs8DerRecord(unknownKdfDer), nullptr, nullptr, const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{EvpLibrary, EvpUnsupportedKeyDerivationFunction}, {EvpLibrary, EvpKeygenFailure},
        {Pkcs12Library, Pkcs12AlgorCipherInitError}, {Pkcs12Library, Pkcs12PbeCryptError},
        {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> unknownCipherDer{
        0x30, 0x2c,
          0x30, 0x22,
            0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0d,
            0x30, 0x15,
              0x30, 0x0b, 0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0c,
              0x30, 0x06, 0x06, 0x04, 0x2a, 0x03, 0x04, 0x05,
          0x04, 0x06, 1, 2, 3, 4, 5, 6,
    };
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(Pkcs8DerRecord(unknownCipherDer), nullptr, nullptr, const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{EvpLibrary, EvpUnsupportedCipher}, {EvpLibrary, EvpKeygenFailure},
        {Pkcs12Library, Pkcs12AlgorCipherInitError}, {Pkcs12Library, Pkcs12PbeCryptError},
        {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> ivWrongLenFixed{
        0x30, 0x41,
          0x30, 0x37,
            0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0d,
            0x30, 0x2a,
              0x30, 0x15,
                0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0c,
                0x30, 0x08, 0x04, 0x02, 1, 2, 0x02, 0x02, 0x08, 0x00,
              0x30, 0x11,
                0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x01, 0x02,
                0x04, 0x04, 1, 2, 3, 4,
          0x04, 0x06, 1, 2, 3, 4, 5, 6,
    };
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(Pkcs8DerRecord(ivWrongLenFixed), nullptr, nullptr,
        const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{EvpLibrary, EvpCipherParameterError}, {EvpLibrary, EvpKeygenFailure},
        {Pkcs12Library, Pkcs12AlgorCipherInitError}, {Pkcs12Library, Pkcs12PbeCryptError},
        {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> ivWrongTypeNull{
        0x30, 0x3d,
          0x30, 0x33,
            0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0d,
            0x30, 0x26,
              0x30, 0x15,
                0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0c,
                0x30, 0x08, 0x04, 0x02, 1, 2, 0x02, 0x02, 0x08, 0x00,
              0x30, 0x0d,
                0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x01, 0x02,
                0x05, 0x00,
          0x04, 0x06, 1, 2, 3, 4, 5, 6,
    };
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(Pkcs8DerRecord(ivWrongTypeNull), nullptr, nullptr,
        const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{ErrorReasonAsn1Library, Asn1DataIsWrong}, {EvpLibrary, EvpCipherParameterError},
        {EvpLibrary, EvpKeygenFailure}, {Pkcs12Library, Pkcs12AlgorCipherInitError},
        {Pkcs12Library, Pkcs12PbeCryptError}, {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> keyLenMismatch{
        0x30, 0x50,
          0x30, 0x46,
            0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0d,
            0x30, 0x39,
              0x30, 0x18,
                0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0c,
                0x30, 0x0b, 0x04, 0x02, 1, 2, 0x02, 0x02, 0x08, 0x00, 0x02, 0x01, 0x20,
              0x30, 0x1d,
                0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x01, 0x02,
                0x04, 0x10, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,
          0x04, 0x06, 1, 2, 3, 4, 5, 6,
    };
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(Pkcs8DerRecord(keyLenMismatch), nullptr, nullptr,
        const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{EvpLibrary, EvpUnsupportedKeyLength}, {EvpLibrary, EvpKeygenFailure},
        {Pkcs12Library, Pkcs12AlgorCipherInitError}, {Pkcs12Library, Pkcs12PbeCryptError},
        {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> unknownPrf{
        0x30, 0x58,
          0x30, 0x4e,
            0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0d,
            0x30, 0x41,
              0x30, 0x20,
                0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0c,
                0x30, 0x13,
                  0x04, 0x02, 1, 2,
                  0x02, 0x02, 0x08, 0x00,
                  0x30, 0x09, 0x06, 0x05, 0x2b, 0x0e, 0x03, 0x02, 0x1a, 0x05, 0x00,
              0x30, 0x1d,
                0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x01, 0x02,
                0x04, 0x10, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,
          0x04, 0x06, 1, 2, 3, 4, 5, 6,
    };
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(Pkcs8DerRecord(unknownPrf), nullptr, nullptr, const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{EvpLibrary, EvpUnsupportedPrf}, {EvpLibrary, EvpKeygenFailure},
        {Pkcs12Library, Pkcs12AlgorCipherInitError}, {Pkcs12Library, Pkcs12PbeCryptError},
        {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> badSaltType{
        0x30, 0x4b,
          0x30, 0x41,
            0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0d,
            0x30, 0x34,
              0x30, 0x13,
                0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0c,
                0x30, 0x06, 0x05, 0x00, 0x02, 0x02, 0x08, 0x00,
              0x30, 0x1d,
                0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x01, 0x02,
                0x04, 0x10, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,
          0x04, 0x06, 1, 2, 3, 4, 5, 6,
    };
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(Pkcs8DerRecord(badSaltType), nullptr, nullptr, const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{EvpLibrary, EvpUnsupportedSaltType}, {EvpLibrary, EvpKeygenFailure},
        {Pkcs12Library, Pkcs12AlgorCipherInitError}, {Pkcs12Library, Pkcs12PbeCryptError},
        {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> zeroRounds{
        0x30, 0x4c,
          0x30, 0x42,
            0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0d,
            0x30, 0x35,
              0x30, 0x14,
                0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0c,
                0x30, 0x07, 0x04, 0x02, 1, 2, 0x02, 0x01, 0x00,
              0x30, 0x1d,
                0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x01, 0x02,
                0x04, 0x10, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,
          0x04, 0x06, 1, 2, 3, 4, 5, 6,
    };
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(Pkcs8DerRecord(zeroRounds), nullptr, nullptr, const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{EvpLibrary, EvpUnsupportedNumberOfRounds}, {EvpLibrary, EvpKeygenFailure},
        {Pkcs12Library, Pkcs12AlgorCipherInitError}, {Pkcs12Library, Pkcs12PbeCryptError},
        {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> negativeRounds{
        0x30, 0x4c,
          0x30, 0x42,
            0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0d,
            0x30, 0x35,
              0x30, 0x14,
                0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0c,
                0x30, 0x07, 0x04, 0x02, 1, 2, 0x02, 0x01, 0xff,
              0x30, 0x1d,
                0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x01, 0x02,
                0x04, 0x10, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,
          0x04, 0x06, 1, 2, 3, 4, 5, 6,
    };
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(Pkcs8DerRecord(negativeRounds), nullptr, nullptr, const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{EvpLibrary, EvpUnsupportedNumberOfRounds}, {EvpLibrary, EvpKeygenFailure},
        {Pkcs12Library, Pkcs12AlgorCipherInitError}, {Pkcs12Library, Pkcs12PbeCryptError},
        {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> keyLenShort{
        0x30, 0x50,
          0x30, 0x46,
            0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0d,
            0x30, 0x39,
              0x30, 0x18,
                0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0c,
                0x30, 0x0b, 0x04, 0x02, 1, 2, 0x02, 0x02, 0x08, 0x00, 0x02, 0x01, 0x08,
              0x30, 0x1d,
                0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x01, 0x02,
                0x04, 0x10, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,
          0x04, 0x06, 1, 2, 3, 4, 5, 6,
    };
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(Pkcs8DerRecord(keyLenShort), nullptr, nullptr, const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{EvpLibrary, EvpUnsupportedKeyLength}, {EvpLibrary, EvpKeygenFailure},
        {Pkcs12Library, Pkcs12AlgorCipherInitError}, {Pkcs12Library, Pkcs12PbeCryptError},
        {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> pbes1Neg{
        0x30, 0x24,
          0x30, 0x1a,
            0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x03,
            0x30, 0x0d,
              0x04, 0x08, 1, 2, 3, 4, 5, 6, 7, 8,
              0x02, 0x01, 0xff,
          0x04, 0x06, 1, 2, 3, 4, 5, 6,
    };
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(Pkcs8DerRecord(pbes1Neg), nullptr, nullptr, const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{EvpLibrary, EvpUnsupportedNumberOfRounds}, {EvpLibrary, EvpKeygenFailure},
        {Pkcs12Library, Pkcs12AlgorCipherInitError}, {Pkcs12Library, Pkcs12PbeCryptError},
        {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> pkcs12Neg{
        0x30, 0x25,
          0x30, 0x1b,
            0x06, 0x0a, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x0c, 0x01, 0x03,
            0x30, 0x0d,
              0x04, 0x08, 1, 2, 3, 4, 5, 6, 7, 8,
              0x02, 0x01, 0xff,
          0x04, 0x06, 1, 2, 3, 4, 5, 6,
    };
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(Pkcs8DerRecord(pkcs12Neg), nullptr, nullptr, const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{Pkcs12Library, Pkcs12DecodeError}, {EvpLibrary, EvpKeygenFailure},
        {Pkcs12Library, Pkcs12AlgorCipherInitError}, {Pkcs12Library, Pkcs12PbeCryptError},
        {PemLibrary, ErrorReasonAsn1Library}});

    const char encryptedPublicKeyPem[] =
        "-----BEGIN PUBLIC KEY-----\n"
        "Proc-Type: 4,ENCRYPTED\n"
        "DEK-Info: AES-128-CBC,AF0679A550D2E19C58CAC150651C3162\n"
        "\n"
        "beI8Fma5GpS79pG/77DP0mOZHmM1B2tdgfuXpIFuknsY8tzbzZv+g11KO7kRvm3y\n"
        "NooBUVg4F2QheaxFj2EGO+ZUCBOKSHrYZwbnb6FsQ5t3ZTf0hFUkWZIykpagveV1\n"
        "OpfpgxA4YftbeIezAlpF+A9S3rB3GYK0mKxspvnD8KQjNXmDsf1l+YopgtLJTlxH\n"
        "bK7fR3eeFxIvIJFarBHi+CFEOVAjjqkkRPCnUdfZ+/U=\n"
        "-----END PUBLIC KEY-----\n";
    {
        const std::vector<unsigned char> encryptedPublicBytes = BytesOf(encryptedPublicKeyPem);
        LibreSsl::Bio* bio = MemoryBio(encryptedPublicBytes);
        ERR_clear_error_nid_postfix();
        auto* pubByCb = PEM_read_bio_PUBKEY_nid_postfix(bio, nullptr, StringPasswordCallback,
            const_cast<char*>("pub-secret"));
        BIO_free_nid_postfix(bio);
        Require(pubByCb != nullptr && pubByCb->type == RsaType);
        ExpectEmptyQueue();
        EVP_PKEY_free_nid_disambig1_nid_postfix(pubByCb);

        LibreSsl::Bio* bioUser = MemoryBio(encryptedPublicBytes);
        ERR_clear_error_nid_postfix();
        auto* pubByUser = PEM_read_bio_PUBKEY_nid_postfix(bioUser, nullptr, nullptr,
            const_cast<char*>("pub-secret"));
        BIO_free_nid_postfix(bioUser);
        Require(pubByUser != nullptr && pubByUser->type == RsaType);
        ExpectEmptyQueue();
        EVP_PKEY_free_nid_disambig1_nid_postfix(pubByUser);

        LibreSsl::Bio* bioWrong = MemoryBio(encryptedPublicBytes);
        ERR_clear_error_nid_postfix();
        Require(PEM_read_bio_PUBKEY_nid_postfix(bioWrong, nullptr, StringPasswordCallback,
            const_cast<char*>("wrong")) == nullptr);
        BIO_free_nid_postfix(bioWrong);
        ExpectErrorSequence({{EvpLibrary, EvpBadDecrypt}, {PemLibrary, PemBadDecrypt}});
    }

    const std::vector<unsigned char> wrongFinalBlockFixed{
        0x30, 0x55,
          0x30, 0x43,
            0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0d,
            0x30, 0x36,
              0x30, 0x15,
                0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0c,
                0x30, 0x08, 0x04, 0x02, 1, 2, 0x02, 0x02, 0x08, 0x00,
              0x30, 0x1d,
                0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x01, 0x02,
                0x04, 0x10, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,
          0x04, 0x0e, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14,
    };
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(Pkcs8DerRecord(wrongFinalBlockFixed), nullptr, nullptr,
        const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{EvpLibrary, EvpWrongFinalBlockLength}, {Pkcs12Library, Pkcs12CipherFinalError},
        {Pkcs12Library, Pkcs12PbeCryptError}, {PemLibrary, ErrorReasonAsn1Library}});

    {
        auto* slot = KeyFromPkcs8Der(BodyBytes(BytesOf(Ec256Pkcs8Pem)));
        Require(slot != nullptr);
        auto* original = slot;
        ERR_clear_error_nid_postfix();
        auto* replaced = ReadPrivateKey(BytesOf(RsaPkcs8Aes128Sha1Pem), &slot, nullptr,
            const_cast<char*>("secret-p8-1"));
        Require(replaced != nullptr && slot == replaced && replaced != original && replaced->type == RsaType);
        CompareRsa(static_cast<const LibreSsl3Rsa*>(replaced->key),
            static_cast<const LibreSsl3Rsa*>(rsaReference->key), true);
        ExpectEmptyQueue();
        EVP_PKEY_free_nid_disambig1_nid_postfix(replaced);
    }

    {
        std::string oversizedPassword(1030, 'a');
        ERR_clear_error_nid_postfix();
        Require(ReadPrivateKey(BytesOf(RsaPkcs8Aes128Sha1Pem), nullptr, nullptr,
            const_cast<char*>(oversizedPassword.c_str())) == nullptr);
        ExpectErrorSequence({{EvpLibrary, EvpBadDecrypt}, {Pkcs12Library, Pkcs12CipherFinalError},
            {Pkcs12Library, Pkcs12PbeCryptError}, {PemLibrary, ErrorReasonAsn1Library}});
    }

    const std::vector<unsigned char> keyLenAndPrfDer{
        0x30, 0x5b,
          0x30, 0x51,
            0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0d,
            0x30, 0x44,
              0x30, 0x23,
                0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0c,
                0x30, 0x16,
                  0x04, 0x02, 1, 2,
                  0x02, 0x02, 0x08, 0x00,
                  0x02, 0x01, 0x20,
                  0x30, 0x09, 0x06, 0x05, 0x2b, 0x0e, 0x03, 0x02, 0x1a, 0x05, 0x00,
              0x30, 0x1d,
                0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x01, 0x02,
                0x04, 0x10, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,
          0x04, 0x06, 1, 2, 3, 4, 5, 6,
    };
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(Pkcs8DerRecord(keyLenAndPrfDer), nullptr, nullptr,
        const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{EvpLibrary, EvpUnsupportedKeyLength}, {EvpLibrary, EvpKeygenFailure},
        {Pkcs12Library, Pkcs12AlgorCipherInitError}, {Pkcs12Library, Pkcs12PbeCryptError},
        {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> pbes1U32Rounds{
        0x30, 0x28,
          0x30, 0x1e,
            0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x03,
            0x30, 0x11,
              0x04, 0x08, 1, 2, 3, 4, 5, 6, 7, 8,
              0x02, 0x05, 0x00, 0x80, 0x00, 0x00, 0x00,
          0x04, 0x06, 1, 2, 3, 4, 5, 6,
    };
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(Pkcs8DerRecord(pbes1U32Rounds), nullptr, nullptr,
        const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{EvpLibrary, EvpUnsupportedNumberOfRounds}, {EvpLibrary, EvpKeygenFailure},
        {Pkcs12Library, Pkcs12AlgorCipherInitError}, {Pkcs12Library, Pkcs12PbeCryptError},
        {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> pkcs12U32Rounds{
        0x30, 0x29,
          0x30, 0x1f,
            0x06, 0x0a, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x0c, 0x01, 0x03,
            0x30, 0x11,
              0x04, 0x08, 1, 2, 3, 4, 5, 6, 7, 8,
              0x02, 0x05, 0x00, 0x80, 0x00, 0x00, 0x00,
          0x04, 0x06, 1, 2, 3, 4, 5, 6,
    };
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(Pkcs8DerRecord(pkcs12U32Rounds), nullptr, nullptr,
        const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{Pkcs12Library, Pkcs12DecodeError}, {EvpLibrary, EvpKeygenFailure},
        {Pkcs12Library, Pkcs12AlgorCipherInitError}, {Pkcs12Library, Pkcs12PbeCryptError},
        {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> nonMinimalPbes1{
        0x30, 0x25,
          0x30, 0x1b,
            0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x03,
            0x30, 0x0e,
              0x04, 0x08, 1, 2, 3, 4, 5, 6, 7, 8,
              0x02, 0x02, 0x00, 0x01,
          0x04, 0x06, 1, 2, 3, 4, 5, 6,
    };
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(Pkcs8DerRecord(nonMinimalPbes1), nullptr, nullptr,
        const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{ErrorReasonAsn1Library, Asn1LengthMismatch}, {ErrorReasonAsn1Library, Asn1NestedAsn1Error},
        {EvpLibrary, EvpDecodeError}, {EvpLibrary, EvpKeygenFailure},
        {Pkcs12Library, Pkcs12AlgorCipherInitError}, {Pkcs12Library, Pkcs12PbeCryptError},
        {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> nonMinimalNegPbes2{
        0x30, 0x4d,
          0x30, 0x43,
            0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0d,
            0x30, 0x36,
              0x30, 0x15,
                0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0c,
                0x30, 0x08, 0x04, 0x02, 1, 2, 0x02, 0x02, 0xff, 0x80,
              0x30, 0x1d,
                0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x01, 0x02,
                0x04, 0x10, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,
          0x04, 0x06, 1, 2, 3, 4, 5, 6,
    };
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(Pkcs8DerRecord(nonMinimalNegPbes2), nullptr, nullptr,
        const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{ErrorReasonAsn1Library, Asn1LengthMismatch}, {ErrorReasonAsn1Library, Asn1NestedAsn1Error},
        {EvpLibrary, EvpDecodeError}, {EvpLibrary, EvpKeygenFailure},
        {Pkcs12Library, Pkcs12AlgorCipherInitError}, {Pkcs12Library, Pkcs12PbeCryptError},
        {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> nineByteKeyLength{
        0x30, 0x58,
          0x30, 0x4e,
            0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0d,
            0x30, 0x41,
              0x30, 0x20,
                0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0c,
                0x30, 0x13, 0x04, 0x02, 1, 2, 0x02, 0x02, 0x08, 0x00,
                0x02, 0x09, 1, 0, 0, 0, 0, 0, 0, 0, 0,
              0x30, 0x1d,
                0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x01, 0x02,
                0x04, 0x10, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,
          0x04, 0x06, 1, 2, 3, 4, 5, 6,
    };
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(Pkcs8DerRecord(nineByteKeyLength), nullptr, nullptr,
        const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{ErrorReasonAsn1Library, Asn1TooLarge}, {EvpLibrary, EvpUnsupportedKeyLength},
        {EvpLibrary, EvpKeygenFailure}, {Pkcs12Library, Pkcs12AlgorCipherInitError},
        {Pkcs12Library, Pkcs12PbeCryptError}, {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> ivAbsentPbes2{
        0x30, 0x3b,
          0x30, 0x31,
            0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0d,
            0x30, 0x24,
              0x30, 0x15,
                0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0c,
                0x30, 0x08, 0x04, 0x02, 1, 2, 0x02, 0x02, 0x08, 0x00,
              0x30, 0x0b,
                0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x01, 0x02,
          0x04, 0x06, 1, 2, 3, 4, 5, 6,
    };
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(Pkcs8DerRecord(ivAbsentPbes2), nullptr, nullptr,
        const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{EvpLibrary, EvpWrongFinalBlockLength}, {Pkcs12Library, Pkcs12CipherFinalError},
        {Pkcs12Library, Pkcs12PbeCryptError}, {PemLibrary, ErrorReasonAsn1Library}});

    {
        std::vector<unsigned char> trailingSig = BodyBytes(BytesOf(RsaPkcs8Aes128Sha1Pem));
        trailingSig.push_back(0x00);
        ERR_clear_error_nid_postfix();
        auto* trailingKey = ReadPrivateKey(Pkcs8DerRecord(trailingSig), nullptr, nullptr,
            const_cast<char*>("secret-p8-1"));
        Require(trailingKey != nullptr && trailingKey->type == RsaType);
        CompareRsa(static_cast<const LibreSsl3Rsa*>(trailingKey->key),
            static_cast<const LibreSsl3Rsa*>(rsaReference->key), true);
        ExpectEmptyQueue();
        EVP_PKEY_free_nid_disambig1_nid_postfix(trailingKey);
    }

    {
        const std::vector<unsigned char> indefX509Sig{0x30, 0x80, 0x04, 0x02, 1, 2, 0x00, 0x00};
        bool thrown = false;
        try {
            ReadPrivateKey(Pkcs8DerRecord(indefX509Sig), nullptr, nullptr, const_cast<char*>("secret"));
        } catch (const std::runtime_error&) {
            thrown = true;
        }
        Require(thrown);
    }

    const std::vector<unsigned char> x509OuterNotSeq{0x04, 0x02, 1, 2};
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(Pkcs8DerRecord(x509OuterNotSeq), nullptr, nullptr,
        const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{ErrorReasonAsn1Library, Asn1WrongTag}, {ErrorReasonAsn1Library, Asn1NestedAsn1Error},
        {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> x509MissingDigest{
        0x30, 0x0f,
          0x30, 0x0d,
            0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x03,
            0x05, 0x00,
    };
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(Pkcs8DerRecord(x509MissingDigest), nullptr, nullptr,
        const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{ErrorReasonAsn1Library, Asn1FieldMissing}, {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> x509WrongDigestTag{
        0x30, 0x11,
          0x30, 0x0d,
            0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x03,
            0x05, 0x00,
          0x05, 0x00,
    };
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(Pkcs8DerRecord(x509WrongDigestTag), nullptr, nullptr,
        const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{ErrorReasonAsn1Library, Asn1WrongTag}, {ErrorReasonAsn1Library, Asn1NestedAsn1Error},
        {ErrorReasonAsn1Library, Asn1NestedAsn1Error}, {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> x509TrailingInner{
        0x30, 0x15,
          0x30, 0x0d,
            0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x03,
            0x05, 0x00,
          0x04, 0x02, 1, 2,
          0x05, 0x00,
    };
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(Pkcs8DerRecord(x509TrailingInner), nullptr, nullptr,
        const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{ErrorReasonAsn1Library, Asn1SequenceLengthMismatch}, {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> zeroLenIterPbes2{
        0x30, 0x4b,
          0x30, 0x41,
            0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0d,
            0x30, 0x34,
              0x30, 0x13,
                0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0c,
                0x30, 0x06, 0x04, 0x02, 1, 2, 0x02, 0x00,
              0x30, 0x1d,
                0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x01, 0x02,
                0x04, 0x10, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,
          0x04, 0x06, 1, 2, 3, 4, 5, 6,
    };
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(Pkcs8DerRecord(zeroLenIterPbes2), nullptr, nullptr,
        const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{ErrorReasonAsn1Library, Asn1LengthMismatch}, {ErrorReasonAsn1Library, Asn1NestedAsn1Error},
        {EvpLibrary, EvpDecodeError}, {EvpLibrary, EvpKeygenFailure},
        {Pkcs12Library, Pkcs12AlgorCipherInitError}, {Pkcs12Library, Pkcs12PbeCryptError},
        {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> zeroLenIterPkcs12{
        0x30, 0x24,
          0x30, 0x1a,
            0x06, 0x0a, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x0c, 0x01, 0x03,
            0x30, 0x0c, 0x04, 0x08, 1, 2, 3, 4, 5, 6, 7, 8, 0x02, 0x00,
          0x04, 0x06, 1, 2, 3, 4, 5, 6,
    };
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(Pkcs8DerRecord(zeroLenIterPkcs12), nullptr, nullptr,
        const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{ErrorReasonAsn1Library, Asn1LengthMismatch}, {ErrorReasonAsn1Library, Asn1NestedAsn1Error},
        {Pkcs12Library, Pkcs12DecodeError}, {EvpLibrary, EvpKeygenFailure},
        {Pkcs12Library, Pkcs12AlgorCipherInitError}, {Pkcs12Library, Pkcs12PbeCryptError},
        {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> negSmallKeyLength{
        0x30, 0x58,
          0x30, 0x4e,
            0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0d,
            0x30, 0x41,
              0x30, 0x20,
                0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0c,
                0x30, 0x13, 0x04, 0x02, 1, 2, 0x02, 0x02, 0x08, 0x00,
                0x02, 0x09, 0xff, 0x7f, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
              0x30, 0x1d,
                0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x01, 0x02,
                0x04, 0x10, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,
          0x04, 0x06, 1, 2, 3, 4, 5, 6,
    };
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(Pkcs8DerRecord(negSmallKeyLength), nullptr, nullptr,
        const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{ErrorReasonAsn1Library, Asn1TooSmall}, {EvpLibrary, EvpUnsupportedKeyLength},
        {EvpLibrary, EvpKeygenFailure}, {Pkcs12Library, Pkcs12AlgorCipherInitError},
        {Pkcs12Library, Pkcs12PbeCryptError}, {PemLibrary, ErrorReasonAsn1Library}});

    const std::vector<unsigned char> x509BadAlgor{
        0x30, 0x08,
          0x04, 0x02, 0x01, 0x02,
          0x04, 0x02, 0x03, 0x04,
    };
    ERR_clear_error_nid_postfix();
    Require(ReadPrivateKey(Pkcs8DerRecord(x509BadAlgor), nullptr, nullptr,
        const_cast<char*>("secret")) == nullptr);
    ExpectErrorSequence({{ErrorReasonAsn1Library, Asn1WrongTag}, {ErrorReasonAsn1Library, Asn1NestedAsn1Error},
        {ErrorReasonAsn1Library, Asn1NestedAsn1Error}, {PemLibrary, ErrorReasonAsn1Library}});

    EVP_PKEY_free_nid_disambig1_nid_postfix(ec384Reference);
    EVP_PKEY_free_nid_disambig1_nid_postfix(ec256Reference);
    EVP_PKEY_free_nid_disambig1_nid_postfix(rsaReference);
}

void VerifyWrittenPbkdf2Der(const std::vector<unsigned char>& pem, unsigned char expectedCipherLastByte) {
    const std::string text(pem.begin(), pem.end());
    Require(text.rfind("-----BEGIN ENCRYPTED PRIVATE KEY-----\n", 0) == 0);
    Require(text.find("\n-----END ENCRYPTED PRIVATE KEY-----\n") != std::string::npos);

    const std::vector<unsigned char> der = BodyBytes(pem);
    auto readTlv = [](const unsigned char*& p, const unsigned char* end, unsigned char expectedTag,
                       std::size_t& outLen) -> const unsigned char* {
        Require(p < end && *p == expectedTag);
        ++p;
        Require(p < end);
        const unsigned char first = *p++;
        if ((first & 0x80) == 0) {
            outLen = first;
        } else {
            const std::size_t count = first & 0x7f;
            Require(count > 0 && count <= 4 && static_cast<std::size_t>(end - p) >= count);
            outLen = 0;
            for (std::size_t i = 0; i < count; ++i) outLen = (outLen << 8) | *p++;
        }
        Require(static_cast<std::size_t>(end - p) >= outLen);
        const unsigned char* content = p;
        p += outLen;
        return content;
    };

    const unsigned char* p = der.data();
    const unsigned char* end = der.data() + der.size();
    std::size_t sigLen = 0;
    const unsigned char* sigBody = readTlv(p, end, 0x30, sigLen);
    Require(p == end);
    const unsigned char* sigEnd = sigBody + sigLen;

    std::size_t algLen = 0;
    const unsigned char* algBody = readTlv(sigBody, sigEnd, 0x30, algLen);
    std::size_t encLen = 0;
    const unsigned char* encBody = readTlv(sigBody, sigEnd, 0x04, encLen);
    static_cast<void>(encBody);
    Require(sigBody == sigEnd && encLen >= 16 && (encLen % 16) == 0);

    const unsigned char* algEnd = algBody + algLen;
    std::size_t oidLen = 0;
    const unsigned char* pbes2Oid = readTlv(algBody, algEnd, 0x06, oidLen);
    constexpr std::array<unsigned char, 9> ExpectedPbes2{0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0d};
    Require(oidLen == ExpectedPbes2.size() && std::memcmp(pbes2Oid, ExpectedPbes2.data(), oidLen) == 0);

    std::size_t pbe2Len = 0;
    const unsigned char* pbe2Body = readTlv(algBody, algEnd, 0x30, pbe2Len);
    Require(algBody == algEnd);
    const unsigned char* pbe2End = pbe2Body + pbe2Len;

    std::size_t kdfLen = 0;
    const unsigned char* kdfBody = readTlv(pbe2Body, pbe2End, 0x30, kdfLen);
    const unsigned char* kdfEnd = kdfBody + kdfLen;
    std::size_t kdfOidLen = 0;
    const unsigned char* pbkdf2Oid = readTlv(kdfBody, kdfEnd, 0x06, kdfOidLen);
    constexpr std::array<unsigned char, 9> ExpectedPbkdf2{0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0c};
    Require(kdfOidLen == ExpectedPbkdf2.size() && std::memcmp(pbkdf2Oid, ExpectedPbkdf2.data(), kdfOidLen) == 0);

    std::size_t pbkdf2ParamLen = 0;
    const unsigned char* pbkdf2Param = readTlv(kdfBody, kdfEnd, 0x30, pbkdf2ParamLen);
    Require(kdfBody == kdfEnd);
    const unsigned char* pbkdf2End = pbkdf2Param + pbkdf2ParamLen;
    std::size_t saltLen = 0;
    const unsigned char* saltBytes = readTlv(pbkdf2Param, pbkdf2End, 0x04, saltLen);
    static_cast<void>(saltBytes);
    Require(saltLen == 8);
    std::size_t iterLen = 0;
    const unsigned char* iterBytes = readTlv(pbkdf2Param, pbkdf2End, 0x02, iterLen);
    Require(pbkdf2Param == pbkdf2End && iterLen == 2 && iterBytes[0] == 0x08 && iterBytes[1] == 0x00);

    std::size_t schemeLen = 0;
    const unsigned char* schemeBody = readTlv(pbe2Body, pbe2End, 0x30, schemeLen);
    Require(pbe2Body == pbe2End);
    const unsigned char* schemeEnd = schemeBody + schemeLen;
    std::size_t schemeOidLen = 0;
    const unsigned char* cipherOid = readTlv(schemeBody, schemeEnd, 0x06, schemeOidLen);
    constexpr std::array<unsigned char, 8> AesOidPrefix{0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x01};
    Require(schemeOidLen == 9 && std::memcmp(cipherOid, AesOidPrefix.data(), AesOidPrefix.size()) == 0
        && cipherOid[8] == expectedCipherLastByte);
    std::size_t ivLen = 0;
    const unsigned char* ivBytes = readTlv(schemeBody, schemeEnd, 0x04, ivLen);
    static_cast<void>(ivBytes);
    Require(schemeBody == schemeEnd && ivLen == 16);
}

void TestEncryptedWriteRoundTrip() {
    auto* rsaReference = KeyFromPkcs8Der(BodyBytes(BytesOf(RsaPkcs8Pem)));
    auto* ecReference = KeyFromPkcs8Der(BodyBytes(BytesOf(Ec256Pkcs8Pem)));

    struct WriteCipherCase {
        const void* cipher;
        unsigned char oidLastByte;
    };
    const std::array<WriteCipherCase, 3> ciphers{{
        {EVP_aes_128_cbc_nid_postfix(), 0x02},
        {EVP_aes_192_cbc_nid_postfix(), 0x16},
        {EVP_aes_256_cbc_nid_postfix(), 0x2a},
    }};
    for (const auto& entry : ciphers) {
        Require(entry.cipher != nullptr);
        auto* bio = BIO_new_nid_postfix(BIO_s_mem_nid_postfix());
        Require(bio != nullptr);
        ERR_clear_error_nid_postfix();
        Require(PEM_write_bio_PrivateKey_nid_postfix(bio, rsaReference,
            static_cast<const LibreSsl3EvpCipher*>(entry.cipher),
            reinterpret_cast<unsigned char*>(const_cast<char*>("write-pass")), 10, nullptr, nullptr) == 1);
        ExpectEmptyQueue();
        char* pointer = nullptr;
        const std::int64_t length = BIO_ctrl_nid_postfix(bio, BioCommandMemPointer, 0, &pointer);
        Require(length > 0 && pointer != nullptr);
        const std::vector<unsigned char> pem(pointer, pointer + length);
        BIO_free_nid_postfix(bio);

        VerifyWrittenPbkdf2Der(pem, entry.oidLastByte);

        auto* readBack = ReadPrivateKey(pem, nullptr, nullptr, const_cast<char*>("write-pass"));
        Require(readBack != nullptr && readBack->type == RsaType);
        CompareRsa(static_cast<const LibreSsl3Rsa*>(readBack->key),
            static_cast<const LibreSsl3Rsa*>(rsaReference->key), true);
        ExpectEmptyQueue();
        EVP_PKEY_free_nid_disambig1_nid_postfix(readBack);
    }

    {
        auto* bio = BIO_new_nid_postfix(BIO_s_mem_nid_postfix());
        Require(bio != nullptr);
        ERR_clear_error_nid_postfix();
        Require(PEM_write_bio_PrivateKey_nid_postfix(bio, ecReference,
            reinterpret_cast<const LibreSsl3EvpCipher*>(EVP_aes_128_cbc_nid_postfix()),
            reinterpret_cast<unsigned char*>(const_cast<char*>("ignored")), 0, nullptr, nullptr) == 1);
        ExpectEmptyQueue();
        char* pointer = nullptr;
        const std::int64_t length = BIO_ctrl_nid_postfix(bio, BioCommandMemPointer, 0, &pointer);
        Require(length > 0 && pointer != nullptr);
        const std::vector<unsigned char> pem(pointer, pointer + length);
        BIO_free_nid_postfix(bio);
        VerifyWrittenPbkdf2Der(pem, 0x02);
        auto* zeroCbRead = ReadPrivateKey(pem, nullptr, EmptyPasswordCallback, nullptr);
        Require(zeroCbRead == nullptr);
        ExpectErrorSequence({{PemLibrary, PemBadPasswordRead}});
    }

    {
        auto* bio = BIO_new_nid_postfix(BIO_s_mem_nid_postfix());
        Require(bio != nullptr);
        ERR_clear_error_nid_postfix();
        Require(PEM_write_bio_PrivateKey_nid_postfix(bio, rsaReference,
            reinterpret_cast<const LibreSsl3EvpCipher*>(EVP_aes_192_cbc_nid_postfix()),
            reinterpret_cast<unsigned char*>(const_cast<char*>("write-neg1")), -1, nullptr, nullptr) == 1);
        ExpectEmptyQueue();
        char* pointer = nullptr;
        const std::int64_t length = BIO_ctrl_nid_postfix(bio, BioCommandMemPointer, 0, &pointer);
        Require(length > 0 && pointer != nullptr);
        const std::vector<unsigned char> pem(pointer, pointer + length);
        BIO_free_nid_postfix(bio);
        auto* readBack = ReadPrivateKey(pem, nullptr, nullptr, const_cast<char*>("write-neg1"));
        Require(readBack != nullptr && readBack->type == RsaType);
        CompareRsa(static_cast<const LibreSsl3Rsa*>(readBack->key),
            static_cast<const LibreSsl3Rsa*>(rsaReference->key), true);
        ExpectEmptyQueue();
        EVP_PKEY_free_nid_disambig1_nid_postfix(readBack);
    }

    {
        auto* bio = BIO_new_nid_postfix(BIO_s_mem_nid_postfix());
        Require(bio != nullptr);
        ERR_clear_error_nid_postfix();
        Require(PEM_write_bio_PrivateKey_nid_postfix(bio, rsaReference,
            reinterpret_cast<const LibreSsl3EvpCipher*>(EVP_aes_128_cbc_nid_postfix()),
            reinterpret_cast<unsigned char*>(const_cast<char*>("pass")), -2, nullptr, nullptr) == 0);
        ExpectErrorSequence({{EvpLibrary, EvpKeygenFailure}, {Pkcs12Library, Pkcs12AlgorCipherInitError},
            {Pkcs12Library, Pkcs12EncryptError}, {Pkcs12Library, Pkcs12EncryptError}});

        bool threw = false;
        try {
            PEM_write_bio_PrivateKey_nid_postfix(bio, rsaReference,
                reinterpret_cast<const LibreSsl3EvpCipher*>(EVP_aes_128_cbc_nid_postfix()),
                reinterpret_cast<unsigned char*>(std::numeric_limits<std::uintptr_t>::max() - 16), 64,
                nullptr, nullptr);
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        Require(threw);
        BIO_free_nid_postfix(bio);
    }

    {
        auto* bio = BIO_new_nid_postfix(BIO_s_mem_nid_postfix());
        Require(bio != nullptr);
        ERR_clear_error_nid_postfix();
        Require(PEM_write_bio_PrivateKey_nid_postfix(bio, rsaReference,
            reinterpret_cast<const LibreSsl3EvpCipher*>(EVP_aes_256_cbc_nid_postfix()), nullptr, 0, nullptr,
            const_cast<char*>("user-write-pass")) == 1);
        ExpectEmptyQueue();
        char* pointer = nullptr;
        const std::int64_t length = BIO_ctrl_nid_postfix(bio, BioCommandMemPointer, 0, &pointer);
        Require(length > 0 && pointer != nullptr);
        const std::vector<unsigned char> pem(pointer, pointer + length);
        BIO_free_nid_postfix(bio);
        auto* readBack = ReadPrivateKey(pem, nullptr, nullptr, const_cast<char*>("user-write-pass"));
        Require(readBack != nullptr && readBack->type == RsaType);
        CompareRsa(static_cast<const LibreSsl3Rsa*>(readBack->key),
            static_cast<const LibreSsl3Rsa*>(rsaReference->key), true);
        ExpectEmptyQueue();
        EVP_PKEY_free_nid_disambig1_nid_postfix(readBack);
    }

    {
        auto* bio = BIO_new_nid_postfix(BIO_s_mem_nid_postfix());
        Require(bio != nullptr);
        ERR_clear_error_nid_postfix();
        Require(PEM_write_bio_PrivateKey_nid_postfix(bio, ecReference,
            reinterpret_cast<const LibreSsl3EvpCipher*>(EVP_aes_256_cbc_nid_postfix()), nullptr, 0,
            StringPasswordCallback, const_cast<char*>("ec-write-pass")) == 1);
        ExpectEmptyQueue();
        char* pointer = nullptr;
        const std::int64_t length = BIO_ctrl_nid_postfix(bio, BioCommandMemPointer, 0, &pointer);
        Require(length > 0 && pointer != nullptr);
        const std::vector<unsigned char> pem(pointer, pointer + length);
        BIO_free_nid_postfix(bio);

        auto* readBack = ReadPrivateKey(pem, nullptr, nullptr, const_cast<char*>("ec-write-pass"));
        Require(readBack != nullptr && readBack->type == EcType);
        CompareEc(static_cast<const EcKey*>(readBack->key),
            static_cast<const EcKey*>(ecReference->key), Secp256r1, true);
        ExpectEmptyQueue();
        EVP_PKEY_free_nid_disambig1_nid_postfix(readBack);
    }

    {
        auto* bio = BIO_new_nid_postfix(BIO_s_mem_nid_postfix());
        Require(bio != nullptr);
        ERR_clear_error_nid_postfix();
        Require(PEM_write_bio_PrivateKey_nid_postfix(bio, rsaReference,
            reinterpret_cast<const LibreSsl3EvpCipher*>(EVP_aes_256_cbc_nid_postfix()), nullptr, 0,
            nullptr, nullptr) == 0);
        ExpectErrorSequence({{PemLibrary, PemProblemsGettingPassword}, {PemLibrary, PemReadKey}});

        ERR_clear_error_nid_postfix();
        Require(PEM_write_bio_PrivateKey_nid_postfix(bio, rsaReference,
            reinterpret_cast<const LibreSsl3EvpCipher*>(EVP_aes_256_cbc_nid_postfix()), nullptr, 0,
            EmptyPasswordCallback, nullptr) == 0);
        ExpectErrorSequence({{PemLibrary, PemReadKey}});
        BIO_free_nid_postfix(bio);
    }

    EVP_PKEY_free_nid_disambig1_nid_postfix(ecReference);
    EVP_PKEY_free_nid_disambig1_nid_postfix(rsaReference);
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

int APS5_VABI CountingRsaFilePasswordCallback(char*, int, int, void* userData) {
    auto* count = static_cast<int*>(userData);
    ++(*count);
    return 0;
}

void TestRsaPrivateFile() {
    constexpr int EvpLibrary = 6;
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
        Require(slot == preserved);
        Require(preserved->references == 2);
        ExpectErrorSequence({{PemLibrary, PemBadPasswordRead}});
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
    constexpr int EvpLibrary = 6;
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

void* APS5_VABI HeapAllocate(std::size_t size) { return std::malloc(size == 0 ? 1 : size); }
void APS5_VABI HeapFree(void* pointer) { std::free(pointer); }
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
        reinterpret_cast<void*>(HeapFree),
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
    TestEncryptedRejected();
    TestEncryptedTraditionalKeys();
    TestEncryptedPkcs8Keys();
    TestEncryptedWriteRoundTrip();
    TestHeaders();
    TestLabels();
    TestCorruptTraditionalEc();
    TestErrors();
    TestPkcs8InTraditionalLabelFallback();
    TestNormalTraditionalCleanQueue();
    TestTraditionalDerValidationAndContext();
    TestRsaPrivateFile();
    TestRsaPrivateFileSequential();
    return 0;
}
