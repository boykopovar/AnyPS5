#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl/include/Ec.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <source_location>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int Secp256r1 = 415;
constexpr int Secp384r1 = 715;
constexpr std::uint64_t PassedNullParameter = 0x10fff043;
constexpr std::uint64_t EcLibraryFailure = 0x10fff010;
constexpr std::uint64_t D2iFailure = 0x10fff075;
constexpr std::uint64_t GroupByNameFailure = 0x10fff077;
constexpr std::uint64_t ToGroupFailure = 0x10fff07f;
constexpr std::uint64_t UnknownGroup = 0x10fff081;
constexpr std::uint64_t Nested = 0x0dfff03a;
constexpr std::uint64_t BadHeader = 0x0dfff066;
constexpr std::uint64_t NoMatchingChoice = 0x0dfff08f;
constexpr std::uint64_t NullWrongLength = 0x0dfff090;
constexpr std::uint64_t SequenceNotConstructed = 0x0dfff095;
constexpr std::uint64_t TooLong = 0x0dfff09b;
constexpr std::uint64_t InvalidObject = 0x0dfff0d8;
constexpr std::uint64_t NotPrimitive = 0x0dfff0e7;
constexpr std::uint64_t Asn1LengthMismatch = 0x0dfff03e;
constexpr std::uint64_t FieldMissing = 0x0dfff079;
constexpr std::uint64_t IntegerTooLargeForLong = 0x0dfff080;
constexpr std::uint64_t MissingEoc = 0x0dfff089;
constexpr std::uint64_t SequenceLengthMismatch = 0x0dfff094;
constexpr std::uint64_t StringTooShort = 0x0dfff098;
constexpr std::uint64_t UnexpectedEoc = 0x0dfff09f;
constexpr std::uint64_t WrongTag = 0x0dfff0a8;
constexpr std::uint64_t BitsLeft = 0x0dfff0dc;
constexpr std::uint64_t Asn1TooLarge = 0x0dfff0df;
constexpr std::uint64_t EcBnLibrary = 0x10fff003;
constexpr std::uint64_t BufferTooSmall = 0x10fff064;
constexpr std::uint64_t InvalidEncoding = 0x10fff066;
constexpr std::uint64_t InvalidField = 0x10fff067;
constexpr std::uint64_t PointNotOnCurve = 0x10fff06b;
constexpr std::uint64_t InvalidCompressedPoint = 0x10fff06e;
constexpr std::uint64_t InvalidGroupOrder = 0x10fff07a;
constexpr std::uint64_t FieldTooLarge = 0x10fff08f;
constexpr std::uint64_t Gf2mNotSupported = 0x10fff093;
constexpr std::uint64_t UnknownCofactor = 0x10fff0a4;
constexpr std::uint64_t BnDivisionByZero = 0x03fff067;
constexpr std::uint64_t BnNoInverse = 0x03fff06c;
constexpr std::uint64_t BnPIsNotPrime = 0x03fff070;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "requirement failed at line %u\n", static_cast<unsigned>(location.line()));
    std::abort();
}

void* APS5_VABI Allocate_nid_no_patch(std::size_t size) { return std::malloc(size ? size : 1); }
void APS5_VABI Free_nid_no_patch(void* pointer) { std::free(pointer); }
void* APS5_VABI Callocate_nid_no_patch(std::size_t count, std::size_t size) { return std::calloc(count ? count : 1, size ? size : 1); }
void* APS5_VABI Reallocate_nid_no_patch(void* pointer, std::size_t size) { return std::realloc(pointer, size ? size : 1); }
void* APS5_VABI UnexpectedAlign_nid_no_patch(std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned allocation"); }
void* APS5_VABI UnexpectedRealign_nid_no_patch(void*, std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned reallocation"); }
int APS5_VABI UnexpectedPosixAlign_nid_no_patch(void**, std::size_t, std::size_t) { throw std::runtime_error("unexpected posix_memalign"); }

std::vector<unsigned char> Hex(const char* text) {
    std::vector<unsigned char> bytes;
    for (std::size_t index = 0; text[index] != '\0'; index += 2) {
        const char pair[3] = {text[index], text[index + 1], '\0'};
        bytes.push_back(static_cast<unsigned char>(std::strtoul(pair, nullptr, 16)));
    }
    return bytes;
}

void RequireErrors(const std::vector<std::uint64_t>& expected, std::source_location location = std::source_location::current()) {
    for (const std::uint64_t error : expected) Require(ERR_get_error_nid_postfix() == error, location);
    Require(ERR_get_error_nid_postfix() == 0, location);
}

std::vector<unsigned char> Tlv(unsigned char identifier, const std::vector<unsigned char>& content) {
    std::vector<unsigned char> encoded{identifier};
    const std::size_t size = content.size();
    if (size >= 0x100) {
        encoded.push_back(0x82);
        encoded.push_back(static_cast<unsigned char>(size >> 8));
    } else if (size >= 0x80) {
        encoded.push_back(0x81);
    }
    encoded.push_back(static_cast<unsigned char>(size & 0xff));
    encoded.insert(encoded.end(), content.begin(), content.end());
    return encoded;
}

std::vector<unsigned char> Cat(std::initializer_list<std::vector<unsigned char>> parts) {
    std::vector<unsigned char> joined;
    for (const std::vector<unsigned char>& part : parts) joined.insert(joined.end(), part.begin(), part.end());
    return joined;
}

constexpr const char* P256Prime = "ffffffff00000001000000000000000000000000ffffffffffffffffffffffff";
constexpr const char* P256A = "ffffffff00000001000000000000000000000000fffffffffffffffffffffffc";
constexpr const char* P256B = "5ac635d8aa3a93e7b3ebbd55769886bc651d06b0cc53b0f63bce3c3e27d2604b";
constexpr const char* P256X = "6b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296";
constexpr const char* P256Y = "4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5";
constexpr const char* P256Order = "ffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632551";

std::string Text(std::initializer_list<const char*> parts) {
    std::string joined;
    for (const char* part : parts) joined += part;
    return joined;
}

std::vector<unsigned char> HexOf(std::initializer_list<const char*> parts) {
    return Hex(Text(parts).c_str());
}

struct ExplicitParameters {
    std::vector<unsigned char> version = Hex("020101");
    std::vector<unsigned char> fieldType = Hex("06072a8648ce3d0101");
    std::vector<unsigned char> field = Tlv(0x02, HexOf({"00", P256Prime}));
    std::vector<unsigned char> a = Tlv(0x04, Hex(P256A));
    std::vector<unsigned char> b = Tlv(0x04, Hex(P256B));
    std::vector<unsigned char> seed = Hex("031500c49d360886e704936a6678e1139d26b7819f7e90");
    std::vector<unsigned char> base = Tlv(0x04, HexOf({"04", P256X, P256Y}));
    std::vector<unsigned char> order = Tlv(0x02, HexOf({"00", P256Order}));
    std::vector<unsigned char> cofactor = Hex("020101");

    std::vector<unsigned char> Content() const {
        return Cat({version, Tlv(0x30, Cat({fieldType, field})), Tlv(0x30, Cat({a, b, seed})), base, order, cofactor});
    }

    std::vector<unsigned char> Encode() const {
        return Tlv(0x30, Content());
    }
};

struct ExplicitCurve {
    int nid;
    const char* der;
};

constexpr ExplicitCurve ExplicitCurves[] = {
    {705,
     "3073020101301a06072a8648ce3d0101020f00db7c2abf62e35e668076bead208b3020040e6127c24c05f38a0aaaf65c"
     "0ef02c040e51def1815db5ed74fcc34c85d709041d044ba30ab5e892b4e1649dd0928643adcd46f5882e3747def36e95"
     "6e97020e36df0aafd8b8d7597ca10520d04b020104"},
    {409,
     "3081c7020101302406072a8648ce3d0101021900fffffffffffffffffffffffffffffffeffffffffffffffff304b0418"
     "fffffffffffffffffffffffffffffffefffffffffffffffc041864210519e59c80e70fa7e9ab72243049feb8deecc146"
     "b9b10315003045ae6fc8422f64ed579528d38120eae12196d5043104188da80eb03090f67cbf20eb43a18800f4ff0afd"
     "82ff101207192b95ffc8da78631011ed6b24cdd573f977a11e794811021900ffffffffffffffffffffffff99def83614"
     "6bc9b1b4d22831020101"},
    {415,
     "3081f7020101302c06072a8648ce3d0101022100ffffffff00000001000000000000000000000000ffffffffffffffff"
     "ffffffff305b0420ffffffff00000001000000000000000000000000fffffffffffffffffffffffc04205ac635d8aa3a"
     "93e7b3ebbd55769886bc651d06b0cc53b0f63bce3c3e27d2604b031500c49d360886e704936a6678e1139d26b7819f7e"
     "900441046b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c2964fe342e2fe1a7f9b8ee7eb4a"
     "7c0f9e162bce33576b315ececbb6406837bf51f5022100ffffffff00000000ffffffffffffffffbce6faada7179e84f3"
     "b9cac2fc632551020101"},
    {711,
     "3081b0020101302406072a8648ce3d0101021900fffffffffffffffffffffffffffffffffffffffeffffee3730340418"
     "000000000000000000000000000000000000000000000000041800000000000000000000000000000000000000000000"
     "0003043104db4ff10ec057e9ae26b07d0280b7f4341da5d1b1eae06c7d9b2f2f6d9c5628a7844163d015be86344082aa"
     "88d95e2f9d021900fffffffffffffffffffffffe26f2fc170f69466a74defd8d020101"},
    {712,
     "3081c8020101302806072a8648ce3d0101021d00fffffffffffffffffffffffffffffffffffffffffffffffeffffe56d"
     "303c041c00000000000000000000000000000000000000000000000000000000041c0000000000000000000000000000"
     "0000000000000000000000000005043904a1455b334df099df30fc28a169a467e9e47075a90f7e650eb6b7a45c7e089f"
     "ed7fba344282cafbd6f7e319f7c0b0bd59e2ca4bdb556d61a5021d010000000000000000000000000001dce8d2ec6184"
     "caf0a971769fb1f7020101"},
    {713,
     "3081df020101302806072a8648ce3d0101021d00ffffffffffffffffffffffffffffffff000000000000000000000001"
     "3053041cfffffffffffffffffffffffffffffffefffffffffffffffffffffffe041cb4050a850c04b3abf54132565044"
     "b0b7d7bfd8ba270b39432355ffb4031500bd71344799d5c7fcdc45b59fa3b9ab8f6a948bc5043904b70e0cbd6bb4bf7f"
     "321390b94a03c1d356c21122343280d6115c1d21bd376388b5f723fb4c22dfe6cd4375a05a07476444d5819985007e34"
     "021d00ffffffffffffffffffffffffffff16a2e0b8f03e13dd29455c5c2a3d020101"},
    {714,
     "3081e0020101302c06072a8648ce3d0101022100fffffffffffffffffffffffffffffffffffffffffffffffffffffffe"
     "fffffc2f3044042000000000000000000000000000000000000000000000000000000000000000000420000000000000"
     "000000000000000000000000000000000000000000000000000704410479be667ef9dcbbac55a06295ce870b07029bfc"
     "db2dce28d959f2815b16f81798483ada7726a3c4655da4fbfc0e1108a8fd17b448a68554199c47d08ffb10d4b8022100"
     "fffffffffffffffffffffffffffffffebaaedce6af48a03bbfd25e8cd0364141020101"},
    {715,
     "30820157020101303c06072a8648ce3d0101023100ffffffffffffffffffffffffffffffffffffffffffffffffffffff"
     "fffffffffeffffffff0000000000000000ffffffff307b0430ffffffffffffffffffffffffffffffffffffffffffffff"
     "fffffffffffffffffeffffffff0000000000000000fffffffc0430b3312fa7e23ee7e4988e056be3f82d19181d9c6efe"
     "8141120314088f5013875ac656398d8a2ed19d2a85c8edd3ec2aef031500a335926aa319a27a1d00896a6773a4827acd"
     "ac73046104aa87ca22be8b05378eb1c71ef320ad746e1d3b628ba79b9859f741e082542a385502f25dbf55296c3a545e"
     "3872760ab73617de4a96262c6f5d9e98bf9292dc29f8f41dbd289a147ce9da3113b5f0b8c00a60b1ce1d7e819d7a431d"
     "7c90ea0e5f023100ffffffffffffffffffffffffffffffffffffffffffffffffc7634d81f4372ddf581a0db248b0a77a"
     "ecec196accc52973020101"},
    {716,
     "308201c3020101304d06072a8648ce3d0101024201ffffffffffffffffffffffffffffffffffffffffffffffffffffff"
     "ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff30819f044201ffffffff"
     "ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff"
     "fffffffffffffffffffffffffc04420051953eb9618e1c9a1f929a21a0b68540eea2da725b99b315f3b8b489918ef109"
     "e156193951ec7e937b1652c0bd3bb1bf073573df883d2c34f1ef451fd46b503f00031500d09e8800291cb85396cc6717"
     "393284aaa0da64ba0481850400c6858e06b70404e9cd9e3ecb662395b4429c648139053fb521f828af606b4d3dbaa14b"
     "5e77efe75928fe1dc127a2ffa8de3348b3c1856a429bf97e7e31c2e5bd66011839296a789a3bc0045c8a5fb42c7d1bd9"
     "98f54449579b446817afbd17273e662c97ee72995ef42640c550b9013fad0761353c7086a272c24088be94769fd16650"
     "024201fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffa51868783bf2f966b7fcc0148"
     "f709a5d03bb5c9b8899c47aebb6fb71e91386409020101"},
    {928,
     "3081e0020101302c06072a8648ce3d0101022100a9fb57dba1eea9bc3e660a909d838d726e3bf623d52620282013481d"
     "1f6e5377304404207d5a0975fc2c3057eef67530417affe7fb8055c126dc5c6ce94a4b44f330b5d9042026dc5c6ce94a"
     "4b44f330b5d9bbd77cbf958416295cf7e1ce6bccdc18ff8c07b60441048bd2aeb9cb7e57cb2c4b482ffc81b7afb9de27"
     "e1e3bd23c23a4453bd9ace3262547ef835c3dac4fd97f8461a14611dc9c27745132ded8e545c1d54c72f046997022100"
     "a9fb57dba1eea9bc3e660a909d838d718c397aa3b561a6f7901e0e82974856a7020101"},
    {932,
     "30820140020101303c06072a8648ce3d01010231008cb91e82a3386d280f5d6f7e50e641df152f7109ed5456b412b1da"
     "197fb71123acd3a729901d1a71874700133107ec53306404307bc382c63d8c150c3c72080ace05afa0c2bea28e4fb227"
     "87139165efba91f90f8aa5814a503ad4eb04a8c7dd22ce2826043004a8c7dd22ce28268b39b55416f0447c2fb77de107"
     "dcd2a62e880ea53eeb62d57cb4390295dbc9943ab78696fa504c110461041d1c64f068cf45ffa2a63a81b7c13f6b8847"
     "a3e77ef14fe3db7fcafe0cbd10e8e826e03436d646aaef87b2e247d4af1e8abe1d7520f9c2a45cb1eb8e95cfd55262b7"
     "0b29feec5864e19c054ff99129280e4646217791811142820341263c53150231008cb91e82a3386d280f5d6f7e50e641"
     "df152f7109ed5456b31f166e6cac0425a7cf3ab6af6b7fc3103b883202e9046565020101"},
    {934,
     "308201a2020101304c06072a8648ce3d0101024100aadd9db8dbe9c48b3fd4e6ae33c9fc07cb308db3b3c9d20ed6639c"
     "ca703308717d4d9b009bc66842aecda12ae6a380e62881ff2f2d82c68528aa6056583a48f330818404407830a3318b60"
     "3b89e2327145ac234cc594cbdd8d3df91610a83441caea9863bc2ded5d5aa8253aa10a2ef1c98b9ac8b57f1117a72bf2"
     "c7b9e7c1ac4d77fc94ca04403df91610a83441caea9863bc2ded5d5aa8253aa10a2ef1c98b9ac8b57f1117a72bf2c7b9"
     "e7c1ac4d77fc94cadc083e67984050b75ebae5dd2809bd638016f7230481810481aee4bdd82ed9645a21322e9c4c6a93"
     "85ed9f70b5d916c1b43b62eef4d0098eff3b1f78e2d0d48d50d1687b93b97d5f7c6d5047406a5e688b352209bcb9f822"
     "7dde385d566332ecc0eabfa9cf7822fdf209f70024a57b1aa000c55b881f8111b2dcde494a5f485e5bca4bd88a2763ae"
     "d1ca2b2fa8f0540678cd1e0f3ad80892024100aadd9db8dbe9c48b3fd4e6ae33c9fc07cb308db3b3c9d20ed6639cca70"
     "330870553e5c414ca92619418661197fac10471db1d381085ddaddb58796829ca90069020101"},
    {415,
     "3081d7020101302c06072a8648ce3d0101022100ffffffff00000001000000000000000000000000ffffffffffffffff"
     "ffffffff305b0420ffffffff00000001000000000000000000000000fffffffffffffffffffffffc04205ac635d8aa3a"
     "93e7b3ebbd55769886bc651d06b0cc53b0f63bce3c3e27d2604b031500c49d360886e704936a6678e1139d26b7819f7e"
     "900421036b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296022100ffffffff00000000ff"
     "ffffffffffffffbce6faada7179e84f3b9cac2fc632551020101"},
    {713,
     "3081c3020101302806072a8648ce3d0101021d00ffffffffffffffffffffffffffffffff000000000000000000000001"
     "3053041cfffffffffffffffffffffffffffffffefffffffffffffffffffffffe041cb4050a850c04b3abf54132565044"
     "b0b7d7bfd8ba270b39432355ffb4031500bd71344799d5c7fcdc45b59fa3b9ab8f6a948bc5041d02b70e0cbd6bb4bf7f"
     "321390b94a03c1d356c21122343280d6115c1d21021d00ffffffffffffffffffffffffffff16a2e0b8f03e13dd29455c"
     "5c2a3d020101"},
    {712,
     "3081ac020101302806072a8648ce3d0101021d00fffffffffffffffffffffffffffffffffffffffffffffffeffffe56d"
     "303c041c00000000000000000000000000000000000000000000000000000000041c0000000000000000000000000000"
     "0000000000000000000000000005041d03a1455b334df099df30fc28a169a467e9e47075a90f7e650eb6b7a45c021d01"
     "0000000000000000000000000001dce8d2ec6184caf0a971769fb1f7020101"},
    {415,
     "3081f7020101302c06072a8648ce3d0101022100ffffffff00000001000000000000000000000000ffffffffffffffff"
     "ffffffff305b0420ffffffff00000001000000000000000000000000fffffffffffffffffffffffc04205ac635d8aa3a"
     "93e7b3ebbd55769886bc651d06b0cc53b0f63bce3c3e27d2604b031500c49d360886e704936a6678e1139d26b7819f7e"
     "900441076b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c2964fe342e2fe1a7f9b8ee7eb4a"
     "7c0f9e162bce33576b315ececbb6406837bf51f5022100ffffffff00000000ffffffffffffffffbce6faada7179e84f3"
     "b9cac2fc632551020101"},
};

constexpr const char* Sect163k1 =
    "3081a1020101302506072a8648ce3d0102301a020200a306092a8648ce3d010203033009020103020106020107302e04"
    "150000000000000000000000000000000000000000010415000000000000000000000000000000000000000001042b04"
    "02fe13c0537bbc11acaa07d793de4e6d5e5c94eee80289070fb05d38ff58321f2e800536d538ccdaa3d9021504000000"
    "000000000000020108a2e0cc0d99f8a5ef020102";

struct Curve {
    int nid;
    int degree;
    const char* der;
};

constexpr Curve Curves[] = {
    {409, 192, "06082a8648ce3d030101"},
    {415, 256, "06082a8648ce3d030107"},
    {711, 192, "06052b8104001f"},
    {712, 224, "06052b81040020"},
    {713, 224, "06052b81040021"},
    {714, 256, "06052b8104000a"},
    {715, 384, "06052b81040022"},
    {716, 521, "06052b81040023"},
    {928, 256, "06092b2403030208010107"},
    {932, 384, "06092b240303020801010b"},
    {934, 512, "06092b240303020801010d"},
    {704, 112, "06052b81040006"},
    {705, 112, "06052b81040007"},
    {706, 128, "06052b8104001c"},
    {707, 128, "06052b8104001d"},
    {708, 160, "06052b81040009"},
    {709, 160, "06052b81040008"},
    {710, 160, "06052b8104001e"},
    {410, 192, "06082a8648ce3d030102"},
    {411, 192, "06082a8648ce3d030103"},
    {412, 239, "06082a8648ce3d030104"},
    {413, 239, "06082a8648ce3d030105"},
    {414, 239, "06082a8648ce3d030106"},
    {739, 112, "0605672b010406"},
    {740, 160, "0605672b010407"},
    {741, 112, "0605672b010408"},
    {742, 160, "0605672b010409"},
    {745, 224, "0605672b01040c"},
    {922, 160, "06092b2403030208010101"},
    {923, 160, "06092b2403030208010102"},
    {924, 192, "06092b2403030208010103"},
    {925, 192, "06092b2403030208010104"},
    {926, 224, "06092b2403030208010105"},
    {927, 224, "06092b2403030208010106"},
    {929, 256, "06092b2403030208010108"},
    {930, 320, "06092b2403030208010109"},
    {931, 320, "06092b240303020801010a"},
    {933, 384, "06092b240303020801010c"},
    {935, 512, "06092b240303020801010e"},
    {936, 256, "060a2a817a01815f65820001"},
};

const std::vector<unsigned char> P256 = Hex("06082a8648ce3d030107");
const std::vector<unsigned char> P384 = Hex("06052b81040022");
const std::vector<unsigned char> P256Point = Hex(
    "0460fed4ba255a9d31c961eb74c6356d68c049b8923b61fa6ce669622e60f29fb6"
    "7903fe1008b8bc99a41ae9e95628bc64f2f1b20c2d7e9f5177a3c294d4462299");

void RequireGroup(const EcKey* key, int nid, std::source_location location = std::source_location::current()) {
    Require(key != nullptr && key->group != nullptr, location);
    Require(key->group->curve.nid == nid, location);
    Require(key->group->asn1Flag == 1, location);
}

void SignsAndVerifies(EcKey* key) {
    Require(EC_KEY_generate_key_nid_postfix(key) == 1);
    Require(EC_KEY_check_key_nid_postfix(key) == 1);
    unsigned char digest[32];
    for (std::size_t index = 0; index < sizeof(digest); ++index) digest[index] = static_cast<unsigned char>(index * 7 + 1);
    std::vector<unsigned char> signature(static_cast<std::size_t>(ECDSA_size_nid_postfix(key)));
    unsigned int length = 0;
    Require(ECDSA_sign_nid_postfix(0, digest, static_cast<int>(sizeof(digest)), signature.data(), &length, key) == 1);
    Require(ECDSA_verify_nid_postfix(0, digest, static_cast<int>(sizeof(digest)), signature.data(), static_cast<int>(length), key) == 1);
    digest[0] ^= 1;
    Require(ECDSA_verify_nid_postfix(0, digest, static_cast<int>(sizeof(digest)), signature.data(), static_cast<int>(length), key) == 0);
}

void DecodesEachNamedCurve() {
    for (const Curve& curve : Curves) {
        ERR_clear_error_nid_postfix();
        const std::vector<unsigned char> der = Hex(curve.der);
        std::vector<unsigned char> buffer = der;
        buffer.push_back(0x05);
        buffer.push_back(0x00);
        const unsigned char* cursor = buffer.data();
        EcKey* key = d2i_ECParameters_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(buffer.size()));
        RequireGroup(key, curve.nid);
        Require(cursor == buffer.data() + der.size());
        Require(EC_GROUP_get_degree_nid_postfix(key->group) == curve.degree);
        Require(key->publicKey == nullptr && key->privateKey == nullptr);
        RequireErrors({});
        SignsAndVerifies(key);
        EC_KEY_free_nid_postfix(key);
    }
}

void ReadsBerHeaders() {
    for (const char* text : {"1f06082a8648ce3d030107", "0681082a8648ce3d030107", "068200082a8648ce3d030107"}) {
        ERR_clear_error_nid_postfix();
        const std::vector<unsigned char> der = Hex(text);
        const unsigned char* cursor = der.data();
        EcKey* key = d2i_ECParameters_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(der.size()));
        RequireGroup(key, Secp256r1);
        Require(cursor == der.data() + der.size());
        RequireErrors({});
        EC_KEY_free_nid_postfix(key);
    }
}

void FillsOrReusesTheCallersKey() {
    ERR_clear_error_nid_postfix();
    EcKey* filled = nullptr;
    const unsigned char* cursor = P256.data();
    EcKey* result = d2i_ECParameters_nid_postfix(&filled, &cursor, static_cast<std::int64_t>(P256.size()));
    Require(result != nullptr && filled == result);
    RequireGroup(filled, Secp256r1);
    EC_KEY_free_nid_postfix(filled);

    EcKey* key = EC_KEY_new_by_curve_name_nid_postfix(Secp384r1);
    Require(key != nullptr);
    EcKey* const original = key;
    cursor = P256.data();
    Require(d2i_ECParameters_nid_postfix(&key, &cursor, static_cast<std::int64_t>(P256.size())) == original);
    Require(key == original);
    RequireGroup(key, Secp256r1);
    cursor = P256Point.data();
    Require(o2i_ECPublicKey_nid_postfix(&key, &cursor, static_cast<std::int64_t>(P256Point.size())) == key);
    Require(EC_KEY_check_key_nid_postfix(key) == 1);
    RequireErrors({});
    EC_KEY_free_nid_postfix(key);

    key = EC_KEY_new_nid_postfix();
    Require(key != nullptr && key->group == nullptr);
    cursor = P384.data();
    Require(d2i_ECParameters_nid_postfix(&key, &cursor, static_cast<std::int64_t>(P384.size())) == key);
    RequireGroup(key, Secp384r1);
    SignsAndVerifies(key);
    RequireErrors({});
    EC_KEY_free_nid_postfix(key);
}

void Fails(const std::vector<unsigned char>& der, std::int64_t size, std::size_t consumed, const std::vector<std::uint64_t>& errors, std::source_location location) {
    const unsigned char* const start = der.empty() ? P256.data() : der.data();
    ERR_clear_error_nid_postfix();
    const unsigned char* cursor = start;
    Require(d2i_ECParameters_nid_postfix(nullptr, &cursor, size) == nullptr, location);
    Require(cursor == start + consumed, location);
    RequireErrors(errors, location);

    EcKey* none = nullptr;
    cursor = start;
    Require(d2i_ECParameters_nid_postfix(&none, &cursor, size) == nullptr, location);
    Require(none == nullptr && cursor == start + consumed, location);
    RequireErrors(errors, location);

    EcKey* key = EC_KEY_new_by_curve_name_nid_postfix(Secp384r1);
    Require(key != nullptr, location);
    EcKey* const original = key;
    const EcGroup* const group = key->group;
    cursor = start;
    Require(d2i_ECParameters_nid_postfix(&key, &cursor, size) == nullptr, location);
    Require(key == original && key->group == group && key->group->curve.nid == Secp384r1, location);
    Require(cursor == start + consumed, location);
    RequireErrors(errors, location);
    SignsAndVerifies(key);
    EC_KEY_free_nid_postfix(key);
}

void Fails(const char* text, std::size_t consumed, const std::vector<std::uint64_t>& errors, std::source_location location = std::source_location::current()) {
    const std::vector<unsigned char> der = Hex(text);
    Fails(der, static_cast<std::int64_t>(der.size()), consumed, errors, location);
}

void RejectsCurvesItCannotName() {
    Fails("06032a0304", 5, {GroupByNameFailure, ToGroupFailure, EcLibraryFailure});
    Fails("0609608648016503040201", 11, {UnknownGroup, GroupByNameFailure, ToGroupFailure, EcLibraryFailure});
    Fails("06052b81040001", 7, {UnknownGroup, GroupByNameFailure, ToGroupFailure, EcLibraryFailure});
    Fails("0500", 2, {ToGroupFailure, EcLibraryFailure});
    Fails("058100", 3, {ToGroupFailure, EcLibraryFailure});
}

void RejectsMalformedDer() {
    const std::initializer_list<std::uint64_t> badHeader = {BadHeader, Nested, Nested, Nested, D2iFailure, EcLibraryFailure};
    const std::initializer_list<std::uint64_t> tooLong = {TooLong, Nested, Nested, Nested, D2iFailure, EcLibraryFailure};
    Fails("", 0, badHeader);
    Fails("1f", 0, badHeader);
    Fails("1f86", 0, badHeader);
    Fails("06", 0, badHeader);
    Fails("068000", 0, badHeader);
    Fails("06ff", 0, badHeader);
    Fails((std::string("06ff") + std::string(254, '0')).c_str(), 0, badHeader);
    Fails("0684000000", 0, badHeader);
    Fails("30", 0, badHeader);
    Fails("06082a8648", 0, tooLong);
    Fails("300500", 0, tooLong);
    Fails("0201000500", 0, {NoMatchingChoice, D2iFailure, EcLibraryFailure});
    Fails("a0030500", 0, {NoMatchingChoice, D2iFailure, EcLibraryFailure});
    Fails("86012a", 0, {NoMatchingChoice, D2iFailure, EcLibraryFailure});
    Fails("2600", 0, {NotPrimitive, Nested, Nested, D2iFailure, EcLibraryFailure});
    Fails("26800000", 0, {NotPrimitive, Nested, Nested, D2iFailure, EcLibraryFailure});
    Fails("2500", 0, {NotPrimitive, Nested, Nested, D2iFailure, EcLibraryFailure});
    Fails("0600", 0, {InvalidObject, Nested, Nested, D2iFailure, EcLibraryFailure});
    Fails("06028001", 0, {InvalidObject, Nested, Nested, D2iFailure, EcLibraryFailure});
    Fails("060181", 0, {InvalidObject, Nested, Nested, D2iFailure, EcLibraryFailure});
    Fails("050100", 0, {NullWrongLength, Nested, Nested, D2iFailure, EcLibraryFailure});
    Fails("1000", 0, {SequenceNotConstructed, Nested, Nested, D2iFailure, EcLibraryFailure});
    Fails(P256, -1, 0, {D2iFailure, EcLibraryFailure}, std::source_location::current());
    Fails(P256, std::int64_t{std::numeric_limits<std::int32_t>::max()} + 1, 0, {D2iFailure, EcLibraryFailure}, std::source_location::current());
    Fails(P256, std::numeric_limits<std::int64_t>::max(), 0, {D2iFailure, EcLibraryFailure}, std::source_location::current());
}

void RejectsOversizedLengthFields() {
    for (int count = 1; count <= 126; ++count) {
        for (const unsigned char fill : {static_cast<unsigned char>(0xff), static_cast<unsigned char>(0x7f)}) {
            std::vector<unsigned char> der{0x06, static_cast<unsigned char>(0x80 | count)};
            der.insert(der.end(), static_cast<std::size_t>(count), fill);
            der.resize(der.size() + 16, 0);
            ERR_clear_error_nid_postfix();
            const unsigned char* cursor = der.data();
            Require(d2i_ECParameters_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(der.size())) == nullptr && cursor == der.data());
        }
    }
}

void BoundsWhatItCopies() {
    std::vector<unsigned char> padded = P256;
    padded.resize(5000, 0);
    ERR_clear_error_nid_postfix();
    const unsigned char* cursor = padded.data();
    EcKey* key = d2i_ECParameters_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(padded.size()));
    Require(key != nullptr && cursor == padded.data() + P256.size());
    RequireGroup(key, Secp256r1);
    EC_KEY_free_nid_postfix(key);
}

void RejectsCallerPointersThatCannotBeWritten() {
#ifdef _WIN32
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    const std::size_t page = info.dwPageSize;
    void* base = VirtualAlloc(nullptr, page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    Require(base != nullptr);
#else
    const std::size_t page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    void* base = mmap(nullptr, page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(base != MAP_FAILED);
#endif
    EcKey* existing = EC_KEY_new_by_curve_name_nid_postfix(Secp384r1);
    Require(existing != nullptr);
    const EcGroup* const group = existing->group;
    auto* keySlot = static_cast<EcKey**>(base);
    auto* cursorSlot = reinterpret_cast<const unsigned char**>(reinterpret_cast<unsigned char*>(base) + sizeof(EcKey*));
    *keySlot = existing;
    *cursorSlot = P256.data();
#ifdef _WIN32
    DWORD previous;
    Require(VirtualProtect(base, page, PAGE_READONLY, &previous));
#else
    Require(mprotect(base, page, PROT_READ) == 0);
#endif
    const unsigned char* cursor = P256.data();
    bool threw = false;
    try {
        d2i_ECParameters_nid_postfix(keySlot, &cursor, static_cast<std::int64_t>(P256.size()));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw && cursor == P256.data() && *keySlot == existing && existing->group == group);
    EcKey* none = nullptr;
    threw = false;
    try {
        d2i_ECParameters_nid_postfix(&none, cursorSlot, static_cast<std::int64_t>(P256.size()));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw && none == nullptr && *cursorSlot == P256.data());
    EcKey* kept = existing;
    threw = false;
    try {
        d2i_ECParameters_nid_postfix(&kept, cursorSlot, static_cast<std::int64_t>(P256.size()));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw && kept == existing && existing->group == group && *cursorSlot == P256.data());
    EC_KEY_free_nid_postfix(existing);
#ifdef _WIN32
    VirtualFree(base, 0, MEM_RELEASE);
#else
    munmap(base, page);
#endif
}

void ReadsOnlyTheBytesTheEncodingNeeds() {
#ifdef _WIN32
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    const std::size_t page = info.dwPageSize;
    auto* base = static_cast<unsigned char*>(VirtualAlloc(nullptr, 2 * page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(base != nullptr);
    DWORD previous;
    Require(VirtualProtect(base + page, page, PAGE_NOACCESS, &previous));
#else
    const std::size_t page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    auto* base = static_cast<unsigned char*>(mmap(nullptr, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(base != MAP_FAILED);
    Require(mprotect(base + page, page, PROT_NONE) == 0);
#endif
    for (const char* text : {"06082a8648ce3d030107", "0681082a8648ce3d030107", "068200082a8648ce3d030107", "1f06082a8648ce3d030107"}) {
        const std::vector<unsigned char> der = Hex(text);
        unsigned char* const end = base + page - der.size();
        std::memcpy(end, der.data(), der.size());
        for (const std::int64_t length : {std::int64_t{4096}, std::int64_t{5000}, std::int64_t{std::numeric_limits<std::int32_t>::max()}}) {
            const unsigned char* cursor = end;
            ERR_clear_error_nid_postfix();
            EcKey* key = d2i_ECParameters_nid_postfix(nullptr, &cursor, length);
            RequireGroup(key, Secp256r1);
            Require(cursor == end + der.size());
            EC_KEY_free_nid_postfix(key);
        }
    }
    for (const char* text : {"0680", "06ff"}) {
        const std::vector<unsigned char> invalid = Hex(text);
        unsigned char* const end = base + page - invalid.size();
        std::memcpy(end, invalid.data(), invalid.size());
        const unsigned char* cursor = end;
        ERR_clear_error_nid_postfix();
        Require(d2i_ECParameters_nid_postfix(nullptr, &cursor, 4096) == nullptr && cursor == end);
    }
#ifdef _WIN32
    VirtualFree(base, 0, MEM_RELEASE);
#else
    munmap(base, 2 * page);
#endif
}

void RejectsARangeThatWrapsTheAddressSpace() {
    EcKey* key = EC_KEY_new_by_curve_name_nid_postfix(Secp384r1);
    Require(key != nullptr);
    EcKey* const original = key;
    const EcGroup* const group = key->group;
    const unsigned char* const top = reinterpret_cast<const unsigned char*>(std::numeric_limits<std::uintptr_t>::max() - 4);
    const unsigned char* cursor = top;
    bool threw = false;
    try {
        d2i_ECParameters_nid_postfix(&key, &cursor, 8);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw && cursor == top && key == original && key->group == group);
    EC_KEY_free_nid_postfix(key);
}

void RejectsANullInput() {
    ERR_clear_error_nid_postfix();
    Require(d2i_ECParameters_nid_postfix(nullptr, nullptr, 10) == nullptr);
    RequireErrors({PassedNullParameter});
    EcKey* key = EC_KEY_new_by_curve_name_nid_postfix(Secp384r1);
    Require(key != nullptr);
    EcKey* const original = key;
    const unsigned char* cursor = nullptr;
    Require(d2i_ECParameters_nid_postfix(&key, &cursor, 10) == nullptr);
    Require(key == original && key->group->curve.nid == Secp384r1 && cursor == nullptr);
    RequireErrors({PassedNullParameter});
    EC_KEY_free_nid_postfix(key);
}

void RequireExplicitGroup(const EcKey* key, int nid, std::source_location location = std::source_location::current()) {
    Require(key != nullptr && key->group != nullptr, location);
    Require(key->group->curve.nid == nid, location);
    Require(key->group->asn1Flag == 0, location);
}

void Decodes(const std::vector<unsigned char>& der, int nid, std::source_location location = std::source_location::current()) {
    std::vector<unsigned char> buffer = der;
    buffer.push_back(0x05);
    buffer.push_back(0x00);
    ERR_clear_error_nid_postfix();
    const unsigned char* cursor = buffer.data();
    EcKey* key = d2i_ECParameters_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(buffer.size()));
    RequireExplicitGroup(key, nid, location);
    Require(cursor == buffer.data() + der.size(), location);
    Require(key->publicKey == nullptr && key->privateKey == nullptr, location);
    RequireErrors({}, location);
    EcGroup* named = EC_GROUP_new_by_curve_name_nid_postfix(nid);
    Require(named != nullptr && EC_GROUP_cmp_nid_postfix(key->group, named, nullptr) == 0, location);
    EC_GROUP_free_nid_postfix(named);
    SignsAndVerifies(key);
    EC_KEY_free_nid_postfix(key);

    EcKey* reused = EC_KEY_new_by_curve_name_nid_postfix(Secp384r1);
    Require(reused != nullptr && EC_KEY_generate_key_nid_postfix(reused) == 1, location);
    EcKey* const original = reused;
    cursor = buffer.data();
    Require(d2i_ECParameters_nid_postfix(&reused, &cursor, static_cast<std::int64_t>(buffer.size())) == original, location);
    Require(reused == original && cursor == buffer.data() + der.size(), location);
    RequireExplicitGroup(reused, nid, location);
    RequireErrors({}, location);
    SignsAndVerifies(reused);
    EC_KEY_free_nid_postfix(reused);
}

void DecodesEachExplicitCurve() {
    for (const ExplicitCurve& curve : ExplicitCurves) Decodes(Hex(curve.der), curve.nid);
}

void AcceptsEquivalentEncodings() {
    const ExplicitParameters standard;
    Require(standard.Encode() == Hex(ExplicitCurves[2].der));

    ExplicitParameters parameters;
    parameters.seed.clear();
    Decodes(parameters.Encode(), Secp256r1);

    parameters = standard;
    parameters.cofactor.clear();
    Decodes(parameters.Encode(), Secp256r1);

    parameters.cofactor = Hex("020100");
    Decodes(parameters.Encode(), Secp256r1);

    for (const char* version : {"020100", "020103", "0200", "02810101", "02088000000000000000"}) {
        parameters = standard;
        parameters.version = Hex(version);
        Decodes(parameters.Encode(), Secp256r1);
    }

    parameters = standard;
    parameters.b = Tlv(0x04, Hex("015ac635d7aa3a93e8b3ebbd55769886bc651d06b1cc53b0f63bce3c3e27d2604a"));
    parameters.a = Tlv(0x04, HexOf({"0000", P256A}));
    Decodes(parameters.Encode(), Secp256r1);

    parameters = standard;
    const std::vector<unsigned char> point = HexOf({"04", P256X, P256Y});
    parameters.base = Cat({Hex("2480"), Tlv(0x04, {point.begin(), point.begin() + 20}), Tlv(0x04, {point.begin() + 20, point.end()}), Hex("0000")});
    Decodes(parameters.Encode(), Secp256r1);

    parameters = standard;
    Decodes(Cat({Hex("3080"), parameters.Content(), Hex("0000")}), Secp256r1);
}

void RejectsExplicit(const ExplicitParameters& parameters, std::vector<std::uint64_t> errors, std::source_location location = std::source_location::current()) {
    const std::vector<unsigned char> der = parameters.Encode();
    errors.insert(errors.end(), {EcLibraryFailure, ToGroupFailure, EcLibraryFailure});
    Fails(der, static_cast<std::int64_t>(der.size()), der.size(), errors, location);
}

void RejectsExplicitDer(const ExplicitParameters& parameters, std::vector<std::uint64_t> errors, std::source_location location = std::source_location::current()) {
    const std::vector<unsigned char> der = parameters.Encode();
    errors.insert(errors.end(), {D2iFailure, EcLibraryFailure});
    Fails(der, static_cast<std::int64_t>(der.size()), 0, errors, location);
}

void RejectsInvalidFields() {
    const ExplicitParameters standard;
    const std::vector<unsigned char> binary = Hex(Sect163k1);
    Fails(binary, static_cast<std::int64_t>(binary.size()), binary.size(), {Gf2mNotSupported, EcLibraryFailure, ToGroupFailure, EcLibraryFailure}, std::source_location::current());

    ExplicitParameters parameters = standard;
    parameters.fieldType = Hex("06072a8648ce3d0102");
    parameters.field = Tlv(0x30, Cat({Hex("020200a3"), Hex("06022a03"), Hex("0500")}));
    RejectsExplicit(parameters, {Gf2mNotSupported});

    parameters = standard;
    parameters.fieldType = Hex("06022a03");
    RejectsExplicit(parameters, {InvalidField});
    parameters.field = Hex("0500");
    RejectsExplicit(parameters, {InvalidField});
    parameters.field = Hex("1603616263");
    RejectsExplicit(parameters, {InvalidField});
    parameters.field = Tlv(0x30, Hex("020101"));
    RejectsExplicit(parameters, {InvalidField});

    parameters = standard;
    for (const char* prime : {"020100", "0201ff", "0202ff00"}) {
        parameters.field = Hex(prime);
        RejectsExplicit(parameters, {InvalidField});
    }

    std::vector<unsigned char> large(83, 0xff);
    large[0] = 0x20;
    parameters.field = Tlv(0x02, large);
    RejectsExplicit(parameters, {FieldTooLarge});
    large[0] = 0x10;
    parameters.field = Tlv(0x02, large);
    RejectsExplicit(parameters, {InvalidEncoding, EcLibraryFailure});

    parameters.field = Tlv(0x02, Hex("00ffffffff00000001000000000000000000000000fffffffffffffffffffffffe"));
    RejectsExplicit(parameters, {BnNoInverse, EcBnLibrary, EcLibraryFailure});
    parameters.field = Tlv(0x02, Hex("00ffffffff00000001000000000000000000000001000000000000000000000000"));
    RejectsExplicit(parameters, {BnDivisionByZero, EcBnLibrary, EcLibraryFailure});
    for (const char* prime : {"020101", "020103"}) {
        parameters.field = Hex(prime);
        RejectsExplicit(parameters, {InvalidField, EcLibraryFailure});
    }
}

void RejectsInvalidBasePoints() {
    const ExplicitParameters standard;
    ExplicitParameters parameters = standard;
    parameters.base = Hex("0400");
    RejectsExplicit(parameters, {BufferTooSmall, EcLibraryFailure});

    for (const std::string& base : {Text({"05", P256X, P256Y}), Text({"04", P256X, P256Y, "00"}), Text({"04", P256X}),
             std::string("0000"), std::string("01"), Text({"03", P256X, P256Y}), Text({"06", P256X, P256Y}), Text({"04", P256Prime, P256Y}),
             Text({"04", P256X, P256Prime}), Text({"02", P256Prime})}) {
        parameters.base = Tlv(0x04, Hex(base.c_str()));
        RejectsExplicit(parameters, {InvalidEncoding, EcLibraryFailure});
    }

    std::vector<unsigned char> offCurve = HexOf({"04", P256X, P256Y});
    offCurve.back() ^= 1;
    parameters.base = Tlv(0x04, offCurve);
    RejectsExplicit(parameters, {PointNotOnCurve, EcLibraryFailure});

    parameters.base = Tlv(0x04, HexOf({"02", "0000000000000000000000000000000000000000000000000000000000000001"}));
    RejectsExplicit(parameters, {InvalidCompressedPoint, EcLibraryFailure});

    parameters = standard;
    parameters.b = Tlv(0x04, Hex("5ac635d8aa3a93e7b3ebbd55769886bc651d06b0cc53b0f63bce3c3e27d2604c"));
    RejectsExplicit(parameters, {PointNotOnCurve, EcLibraryFailure});
}

void ClearsTheQueueForACompressedBase() {
    ExplicitParameters parameters;
    parameters.base = Tlv(0x04, HexOf({"03", P256X}));
    const std::vector<unsigned char> valid = parameters.Encode();
    parameters.base = Tlv(0x04, HexOf({"02", "0000000000000000000000000000000000000000000000000000000000000001"}));
    const std::vector<unsigned char> invalid = parameters.Encode();

    ERR_clear_error_nid_postfix();
    Require(d2i_ECParameters_nid_postfix(nullptr, nullptr, 10) == nullptr);
    const unsigned char* cursor = valid.data();
    EcKey* key = d2i_ECParameters_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(valid.size()));
    RequireExplicitGroup(key, Secp256r1);
    RequireErrors({});
    EC_KEY_free_nid_postfix(key);

    Require(d2i_ECParameters_nid_postfix(nullptr, nullptr, 10) == nullptr);
    cursor = invalid.data();
    Require(d2i_ECParameters_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(invalid.size())) == nullptr);
    Require(cursor == invalid.data() + invalid.size());
    RequireErrors({InvalidCompressedPoint, EcLibraryFailure, EcLibraryFailure, ToGroupFailure, EcLibraryFailure});

    Require(d2i_ECParameters_nid_postfix(nullptr, nullptr, 10) == nullptr);
    parameters.base = Tlv(0x04, Hex("04"));
    const std::vector<unsigned char> uncompressed = parameters.Encode();
    cursor = uncompressed.data();
    Require(d2i_ECParameters_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(uncompressed.size())) == nullptr);
    RequireErrors({PassedNullParameter, InvalidEncoding, EcLibraryFailure, EcLibraryFailure, ToGroupFailure, EcLibraryFailure});
}

void RejectsInvalidOrdersAndCofactors() {
    const ExplicitParameters standard;
    ExplicitParameters parameters = standard;
    for (const char* order : {"020100", "0201ff"}) {
        parameters.order = Hex(order);
        RejectsExplicit(parameters, {InvalidGroupOrder});
    }
    parameters.order = Tlv(0x02, HexOf({"02", "ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff"}));
    RejectsExplicit(parameters, {InvalidGroupOrder});
    parameters.order = Hex("020101");
    RejectsExplicit(parameters, {InvalidGroupOrder, EcLibraryFailure});

    parameters = standard;
    parameters.cofactor = Hex("0201ff");
    RejectsExplicit(parameters, {UnknownCofactor, EcLibraryFailure});
    parameters.cofactor = Tlv(0x02, HexOf({"02", "ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff"}));
    RejectsExplicit(parameters, {InvalidGroupOrder, EcLibraryFailure});
}

void RejectsMalformedExplicitDer() {
    const ExplicitParameters standard;
    ExplicitParameters parameters = standard;
    parameters.version = Hex("040101");
    RejectsExplicitDer(parameters, {WrongTag, Nested, Nested, Nested, Nested});
    parameters.version = Hex("02020001");
    RejectsExplicitDer(parameters, {Asn1LengthMismatch, Nested, Nested, Nested});
    parameters.version = Hex("02047fffffff");
    RejectsExplicitDer(parameters, {IntegerTooLargeForLong, Nested, Nested, Nested});
    parameters.version = Hex("0209010000000000000000");
    RejectsExplicitDer(parameters, {Asn1TooLarge, Nested, Nested, Nested});
    parameters.version = Hex("2203020101");
    RejectsExplicitDer(parameters, {NotPrimitive, Nested, Nested, Nested});

    parameters = standard;
    parameters.fieldType = Hex("0500");
    RejectsExplicitDer(parameters, {WrongTag, Nested, Nested, Nested, Nested, Nested});
    parameters.fieldType = Hex("060180");
    RejectsExplicitDer(parameters, {InvalidObject, Nested, Nested, Nested, Nested});
    parameters.field = Hex("02020001");
    parameters.fieldType = standard.fieldType;
    RejectsExplicitDer(parameters, {Asn1LengthMismatch, Nested, Nested, Nested, Nested});
    parameters.field.clear();
    RejectsExplicitDer(parameters, {FieldMissing, Nested, Nested, Nested});

    parameters = standard;
    parameters.fieldType = Hex("06072a8648ce3d0102");
    parameters.field = Tlv(0x30, Cat({Hex("020200a3"), Hex("06092a8648ce3d01020303"), Tlv(0x30, Hex("020103020106"))}));
    RejectsExplicitDer(parameters, {FieldMissing, Nested, Nested, Nested, Nested, Nested});

    parameters = standard;
    parameters.a = Hex("020100");
    RejectsExplicitDer(parameters, {WrongTag, Nested, Nested, Nested, Nested, Nested});
    parameters = standard;
    parameters.seed = Hex("03020800");
    RejectsExplicitDer(parameters, {BitsLeft, Nested, Nested, Nested, Nested});
    parameters.seed = Hex("0300");
    RejectsExplicitDer(parameters, {StringTooShort, Nested, Nested, Nested, Nested});

    parameters = standard;
    parameters.cofactor = Hex("040101");
    RejectsExplicitDer(parameters, {WrongTag, Nested, Nested, Nested, Nested});
    parameters.cofactor = Hex("020101020101");
    RejectsExplicitDer(parameters, {SequenceLengthMismatch, Nested, Nested});
    parameters.cofactor.clear();
    parameters.order.clear();
    RejectsExplicitDer(parameters, {FieldMissing, Nested, Nested});

    parameters = standard;
    parameters.version = Hex("0201010000");
    RejectsExplicitDer(parameters, {UnexpectedEoc, Nested, Nested});

    parameters = standard;
    const std::vector<unsigned char> point = HexOf({"04", P256X, P256Y});
    parameters.base = Tlv(0x24, Tlv(0x04, point));
    RejectsExplicitDer(parameters, {FieldMissing, Nested, Nested});

    const std::vector<unsigned char> unterminated = Cat({Hex("3080"), standard.Content()});
    Fails(unterminated, static_cast<std::int64_t>(unterminated.size()), 0, {MissingEoc, Nested, Nested, D2iFailure, EcLibraryFailure}, std::source_location::current());
}

EcKey* DecodeCustom(const std::vector<unsigned char>& der, std::source_location location = std::source_location::current()) {
    const unsigned char* cursor = der.data();
    EcKey* key = d2i_ECParameters_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(der.size()));
    Require(key != nullptr && key->group != nullptr, location);
    Require(cursor == der.data() + der.size(), location);
    Require(key->group->curve.nid == 0 && key->group->curve.serial != 0 && key->group->asn1Flag == 0, location);
    Require(ERR_get_error_nid_postfix() == 0, location);
    return key;
}

void DecodesCurvesThatMatchNoNamedCurve() {
    EcGroup* p256 = EC_GROUP_new_by_curve_name_nid_postfix(415);
    Require(p256 != nullptr);
    const ExplicitParameters standard;
    ExplicitParameters parameters = standard;
    parameters.base = Tlv(0x04, Hex(
        "047cf27b188d034f7e8a52380304b51ac3c08969e277f21b35a60b48fc47669978"
        "07775510db8ed040293d9ac69f7430dbba7dade63ce982299e04b79d227873d1"));
    EcKey* otherBase = DecodeCustom(parameters.Encode());
    Require(EC_GROUP_cmp_nid_postfix(otherBase->group, p256, nullptr) == 1);
    Require(EC_GROUP_cmp_nid_postfix(p256, otherBase->group, nullptr) == 1);
    Require(EC_GROUP_get_degree_nid_postfix(otherBase->group) == 256);
    EC_KEY_free_nid_postfix(otherBase);

    parameters = standard;
    parameters.base = Tlv(0x04, Hex("00"));
    EcKey* infinity = DecodeCustom(parameters.Encode());
    Require(mbedtls_ecp_is_zero(&infinity->group->group.G) == 1);
    EC_KEY_free_nid_postfix(infinity);

    parameters = standard;
    parameters.cofactor = Hex("020102");
    EcKey* cofactorTwo = DecodeCustom(parameters.Encode());
    Require(mbedtls_mpi_cmp_int(&cofactorTwo->group->cofactor, 2) == 0);
    Require(EC_GROUP_cmp_nid_postfix(cofactorTwo->group, p256, nullptr) == 1);
    EC_KEY_free_nid_postfix(cofactorTwo);

    parameters = standard;
    parameters.order = Tlv(0x02, Hex("13"));
    parameters.cofactor = {};
    EcKey* unknownCofactor = DecodeCustom(parameters.Encode());
    Require(mbedtls_mpi_cmp_int(&unknownCofactor->group->cofactor, 0) == 0);
    Require(EC_GROUP_cmp_nid_postfix(unknownCofactor->group, unknownCofactor->group, nullptr) == -1);
    EC_KEY_free_nid_postfix(unknownCofactor);

    parameters = standard;
    parameters.order = Tlv(0x02, Hex("00ffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc63254f"));
    EcKey* otherOrder = DecodeCustom(parameters.Encode());
    Require(EC_GROUP_cmp_nid_postfix(otherOrder->group, p256, nullptr) == 1);
    EC_KEY_free_nid_postfix(otherOrder);

    parameters = standard;
    parameters.b = Tlv(0x04, Hex("fa8cbb9ea66f931ed1bb93ea6eb7c2e8bcb96d5fa2b66e93d33abd0e97510436"));
    parameters.base = Tlv(0x04, HexOf({"04", P256X, "4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f6"}));
    EcKey* uncompressed = DecodeCustom(parameters.Encode());
    parameters.base = Tlv(0x04, HexOf({"02", P256X}));
    EcKey* compressed = DecodeCustom(parameters.Encode());
    Require(uncompressed->group->curve == compressed->group->curve);
    Require(EC_GROUP_cmp_nid_postfix(uncompressed->group, compressed->group, nullptr) == 0);
    EcKey* copy = EC_KEY_new_nid_postfix();
    Require(copy != nullptr && EC_KEY_set_group_nid_postfix(copy, compressed->group) == 1);
    Require(copy->group->curve == compressed->group->curve);
    Require(EC_GROUP_cmp_nid_postfix(copy->group, compressed->group, nullptr) == 0);
    EC_KEY_free_nid_postfix(copy);
    EC_KEY_free_nid_postfix(uncompressed);
    EC_KEY_free_nid_postfix(compressed);

    parameters = standard;
    parameters.fieldType = Hex("06022a03");
    parameters.field = Hex("170d3234303130313030303030305a");
    const std::vector<unsigned char> unknownField = parameters.Encode();
    const unsigned char* cursor = unknownField.data();
    Require(d2i_ECParameters_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(unknownField.size())) == nullptr);
    Require(ERR_get_error_nid_postfix() != 0);
    while (ERR_get_error_nid_postfix() != 0) {}

    parameters.field = Hex("170d3234313333313030303030305a");
    const std::vector<unsigned char> badTime = parameters.Encode();
    cursor = badTime.data();
    Require(d2i_ECParameters_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(badTime.size())) == nullptr);
    Require((ERR_get_error_nid_postfix() & 0xfff) == 132);
    while (ERR_get_error_nid_postfix() != 0) {}
    EC_GROUP_free_nid_postfix(p256);
}

void RejectsCompressedBasesOverACompositeField() {
    ExplicitParameters parameters;
    parameters.field = Tlv(0x02, Hex("21"));
    parameters.a = Tlv(0x04, Hex("01"));
    parameters.b = Tlv(0x04, Hex("01"));
    parameters.seed = {};
    parameters.base = Tlv(0x04, Hex("0203"));
    parameters.order = Tlv(0x02, Hex("07"));
    const std::vector<unsigned char> der = parameters.Encode();
    const unsigned char* cursor = der.data();
    Require(d2i_ECParameters_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(der.size())) == nullptr);
    RequireErrors({BnPIsNotPrime, EcBnLibrary, EcLibraryFailure, EcLibraryFailure, ToGroupFailure, EcLibraryFailure});

    parameters.base = Tlv(0x04, Hex("0208"));
    const std::vector<unsigned char> notSquare = parameters.Encode();
    cursor = notSquare.data();
    Require(d2i_ECParameters_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(notSquare.size())) == nullptr);
    RequireErrors({InvalidCompressedPoint, EcLibraryFailure, EcLibraryFailure, ToGroupFailure, EcLibraryFailure});
}

void UsesAnEvenOrderCurve() {
    ExplicitParameters parameters;
    parameters.order = Tlv(0x02, Hex("01fffffffe00000001ffffffffffffffff79cdf55b4e2f3d09e7739585f8c64aa2"));
    EcKey* key = DecodeCustom(parameters.Encode());
    Require(EC_KEY_generate_key_nid_postfix(key) == 1);
    Require(EC_KEY_check_key_nid_postfix(key) == 1);
    unsigned char digest[32];
    for (unsigned index = 0; index < sizeof(digest); ++index) digest[index] = static_cast<unsigned char>(index * 7 + 1);
    std::vector<unsigned char> signature(static_cast<std::size_t>(ECDSA_size_nid_postfix(key)));
    int verified = 0;
    unsigned int length = 0;
    for (int attempt = 0; attempt < 64 && verified != 1; ++attempt) {
        digest[sizeof(digest) - 1] = static_cast<unsigned char>(attempt);
        Require(ECDSA_sign_nid_postfix(0, digest, sizeof(digest), signature.data(), &length, key) == 1);
        verified = ECDSA_verify_nid_postfix(0, digest, sizeof(digest), signature.data(), static_cast<int>(length), key);
        Require(verified == 1 || verified == -1);
        while (ERR_get_error_nid_postfix() != 0) {}
    }
    Require(verified == 1);
    digest[0] ^= 1;
    Require(ECDSA_verify_nid_postfix(0, digest, sizeof(digest), signature.data(), static_cast<int>(length), key) == 0);
    digest[0] ^= 1;
    Require(ERR_get_error_nid_postfix() == 0);

    EcKey* peer = DecodeCustom(parameters.Encode());
    Require(peer->group->curve == key->group->curve);
    Require(EC_KEY_generate_key_nid_postfix(peer) == 1);
    unsigned char first[32];
    unsigned char second[32];
    Require(ECDH_compute_key_nid_postfix(first, sizeof(first), peer->publicKey, key, nullptr) == 32);
    Require(ECDH_compute_key_nid_postfix(second, sizeof(second), key->publicKey, peer, nullptr) == 32);
    Require(std::memcmp(first, second, sizeof(first)) == 0);
    EC_KEY_free_nid_postfix(peer);
    EC_KEY_free_nid_postfix(key);
}

LibreSsl3EvpPkey* EvpFromEc(EcKey* key) {
    auto* evp = EVP_PKEY_new_nid_disambig1_nid_postfix();
    Require(evp != nullptr);
    Require(EVP_PKEY_set1_EC_KEY_nid_postfix(evp, reinterpret_cast<LibreSsl3EcKey*>(key)) == 1);
    EC_KEY_free_nid_postfix(key);
    return evp;
}

void ComparesUnnamedCurves() {
    ExplicitParameters parameters;
    parameters.base = Tlv(0x04, Hex(
        "047cf27b188d034f7e8a52380304b51ac3c08969e277f21b35a60b48fc47669978"
        "07775510db8ed040293d9ac69f7430dbba7dade63ce982299e04b79d227873d1"));
    EcKey* left = DecodeCustom(parameters.Encode());
    EcKey* same = DecodeCustom(parameters.Encode());
    Require(EC_KEY_generate_key_nid_postfix(left) == 1);
    Require(EC_KEY_set_public_key_nid_postfix(same, left->publicKey) == 1);
    unsigned char pointBytes[65];
    const std::size_t pointLength = EC_POINT_point2oct_nid_postfix(left->group, left->publicKey, 4, pointBytes, sizeof(pointBytes), nullptr);
    Require(pointLength == sizeof(pointBytes));
    auto* leftPkey = EvpFromEc(left);
    auto* samePkey = EvpFromEc(same);
    Require(EVP_PKEY_cmp_nid_postfix(leftPkey, samePkey) == 1);
    Require(EVP_PKEY_cmp_nid_postfix(samePkey, leftPkey) == 1);

    ExplicitParameters cofactorParameters = parameters;
    cofactorParameters.cofactor = Hex("020102");
    EcKey* cofactor = DecodeCustom(cofactorParameters.Encode());
    auto* cofactorPoint = EC_POINT_new_nid_postfix(cofactor->group);
    Require(cofactorPoint != nullptr);
    Require(EC_POINT_oct2point_nid_postfix(cofactor->group, cofactorPoint, pointBytes, pointLength, nullptr) == 1);
    Require(EC_KEY_set_public_key_nid_postfix(cofactor, cofactorPoint) == 1);
    EC_POINT_free_nid_postfix(cofactorPoint);
    auto* cofactorPkey = EvpFromEc(cofactor);
    Require(EVP_PKEY_cmp_nid_postfix(leftPkey, cofactorPkey) == 0);
    Require(EVP_PKEY_cmp_nid_postfix(cofactorPkey, leftPkey) == 0);

    EVP_PKEY_free_nid_disambig1_nid_postfix(leftPkey);
    EVP_PKEY_free_nid_disambig1_nid_postfix(samePkey);
    EVP_PKEY_free_nid_disambig1_nid_postfix(cofactorPkey);
}

void ReadsOnlyTheExplicitBytesItNeeds() {
#ifdef _WIN32
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    const std::size_t page = info.dwPageSize;
    auto* base = static_cast<unsigned char*>(VirtualAlloc(nullptr, 2 * page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(base != nullptr);
    DWORD previous;
    Require(VirtualProtect(base + page, page, PAGE_NOACCESS, &previous));
#else
    const std::size_t page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    auto* base = static_cast<unsigned char*>(mmap(nullptr, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(base != MAP_FAILED);
    Require(mprotect(base + page, page, PROT_NONE) == 0);
#endif
    const ExplicitParameters standard;
    const std::vector<unsigned char> point = HexOf({"04", P256X, P256Y});
    ExplicitParameters constructed = standard;
    constructed.base = Cat({Hex("2480"), Tlv(0x04, point), Hex("0000")});
    for (const std::vector<unsigned char>& der : {standard.Encode(), Cat({Hex("3080"), standard.Content(), Hex("0000")}), Cat({Hex("3080"), constructed.Content(), Hex("0000")})}) {
        unsigned char* const end = base + page - der.size();
        std::memcpy(end, der.data(), der.size());
        for (const std::int64_t length : {std::int64_t{4096}, std::int64_t{std::numeric_limits<std::int32_t>::max()}}) {
            const unsigned char* cursor = end;
            ERR_clear_error_nid_postfix();
            EcKey* key = d2i_ECParameters_nid_postfix(nullptr, &cursor, length);
            RequireExplicitGroup(key, Secp256r1);
            Require(cursor == end + der.size());
            EC_KEY_free_nid_postfix(key);
        }
    }
#ifdef _WIN32
    VirtualFree(base, 0, MEM_RELEASE);
#else
    munmap(base, 2 * page);
#endif
}

}

int main() {
    std::array<void*, 10> api{reinterpret_cast<void*>(Allocate_nid_no_patch), reinterpret_cast<void*>(Free_nid_no_patch),
        reinterpret_cast<void*>(Callocate_nid_no_patch), reinterpret_cast<void*>(Reallocate_nid_no_patch),
        reinterpret_cast<void*>(UnexpectedAlign_nid_no_patch), reinterpret_cast<void*>(UnexpectedRealign_nid_no_patch),
        reinterpret_cast<void*>(UnexpectedPosixAlign_nid_no_patch)};
    ApplicationHeapRegister_nid_no_patch(api.data());
    DecodesEachNamedCurve();
    ReadsBerHeaders();
    FillsOrReusesTheCallersKey();
    RejectsCurvesItCannotName();
    RejectsMalformedDer();
    RejectsOversizedLengthFields();
    BoundsWhatItCopies();
    RejectsCallerPointersThatCannotBeWritten();
    ReadsOnlyTheBytesTheEncodingNeeds();
    RejectsARangeThatWrapsTheAddressSpace();
    RejectsANullInput();
    DecodesEachExplicitCurve();
    AcceptsEquivalentEncodings();
    RejectsInvalidFields();
    RejectsInvalidBasePoints();
    ClearsTheQueueForACompressedBase();
    RejectsInvalidOrdersAndCofactors();
    RejectsMalformedExplicitDer();
    DecodesCurvesThatMatchNoNamedCurve();
    RejectsCompressedBasesOverACompositeField();
    UsesAnEvenOrderCurve();
    ComparesUnnamedCurves();
    ReadsOnlyTheExplicitBytesItNeeds();
    std::puts("libSceLibreSsl3 d2i_ECParameters tests passed");
}
