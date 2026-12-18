#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl3/include/Pkcs7.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "failed: %s\n", message);
    std::abort();
}

long allocations = 0;

void* APS5_VABI Allocate(std::size_t size) { void* p = std::malloc(size ? size : 1); if (p) ++allocations; return p; }
void APS5_VABI Release(void* pointer) { if (pointer) --allocations; std::free(pointer); }
void* APS5_VABI Callocate(std::size_t count, std::size_t size) { void* p = std::calloc(count ? count : 1, size ? size : 1); if (p) ++allocations; return p; }
void* APS5_VABI Reallocate(void* pointer, std::size_t size) { if (!pointer) return Allocate(size); return std::realloc(pointer, size); }
void* APS5_VABI Align(std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned allocation"); }
void* APS5_VABI Realign(void*, std::size_t) { throw std::runtime_error("unexpected aligned reallocation"); }
int APS5_VABI PosixAlign(void**, std::size_t, std::size_t) { throw std::runtime_error("unexpected posix_memalign"); }

void RegisterHeap() {
    std::array<void*, 10> api{reinterpret_cast<void*>(Allocate), reinterpret_cast<void*>(Release),
        reinterpret_cast<void*>(Callocate), reinterpret_cast<void*>(Reallocate), reinterpret_cast<void*>(Align),
        reinterpret_cast<void*>(Realign), reinterpret_cast<void*>(PosixAlign)};
    ApplicationHeapRegister_nid_no_patch(api.data());
}

std::vector<unsigned char> Hex(const char* text) {
    std::vector<unsigned char> bytes;
    for (; text[0] && text[1]; text += 2) {
        auto digit = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
        bytes.push_back(static_cast<unsigned char>(digit(text[0]) << 4 | digit(text[1])));
    }
    return bytes;
}

const char Certigna[] =
    "308203a830820290a003020102020900fedce3010fc948ff300d06092a864886f70d01010505003034310b3009060355"
    "04061302465231123010060355040a0c094468696d796f7469733111300f06035504030c084365727469676e61301e17"
    "0d3037303632393135313330355a170d3237303632393135313330355a3034310b300906035504061302465231123010"
    "060355040a0c094468696d796f7469733111300f06035504030c084365727469676e6130820122300d06092a864886f7"
    "0d01010105000382010f003082010a0282010100c868f1c9d6d6b3347526821eecb4beea5ce126ed114761e1a27c1678"
    "4021e4609e5ac863e1c4b19692ff186d6923e12b62f7dde2362f9107b948cf0eec79b62ce7344b700825a33c871b19f2"
    "81070f389019d311fe86b4f2d15e1e1e96cd806cce3b3193b6f2a0d0a995127da59acc6bc884568a33a9e722155316f0"
    "cc17ec575fe9a20a9809dee35f9c6fdc48e3850b155aa6ba9fac48e309b2f7f432de5e34be1c785d425bce0e228f4d90"
    "d77d3218b30b2c6abf8e3f141189200e7714b53d940887f7251ed5b26000ec6f2a28256e2a3e186317253f3e442016f6"
    "26c825ae054ab4e7632cf38c16537e5cfb111a08c146629f22b8f1c28d69dcfa3a5806df0203010001a381bc3081b930"
    "0f0603551d130101ff040530030101ff301d0603551d0e041604141aedfe413990b42459be01f252d545f65a39dc1130"
    "640603551d23045d305b80141aedfe413990b42459be01f252d545f65a39dc11a138a4363034310b3009060355040613"
    "02465231123010060355040a0c094468696d796f7469733111300f06035504030c084365727469676e61820900fedce3"
    "010fc948ff300e0603551d0f0101ff040403020106301106096086480186f8420101040403020007300d06092a864886"
    "f70d0101050500038201010085031e9271f642afe1a3619eebf3c00ff2a5d4da95e6d6be68363d7e6e1f4c8aefd10f21"
    "6d5ea55263ce12f8ef2ada6feb37fe1302c7cb3b3e226bda612e7fd4723ddd30e11e4c40198c0fd79cd183307b9859dc"
    "7dc6b90c294ca133a2eb673a6584d396e2ed7645708fb52bdef923d6496e3c14b5c69f351e50d0c18f6a70440262cbae"
    "1d6841a7aa57e853aa07d206f6d514060b9103752c6c72b561959a0d8bb90de7f5df54cddee6d8d609089763e5c12eb0"
    "b74426c026c0af55309e3bd5362a1904f45c1effcf2cb7ffd0fd874011d51123bb48c021a9a4282dfd15f8b04e2bf430"
    "5b21fc119134be41ef7b9d9775ff9795c096582feabb46d7bbe4d92e";

const char AccvRaiz1[] =
    "308207d3308205bba00302010202085ec3b7a6437fa4e0300d06092a864886f70d010105050030423112301006035504"
    "030c09414343565241495a313110300e060355040b0c07504b4941434356310d300b060355040a0c0441434356310b30"
    "09060355040613024553301e170d3131303530353039333733375a170d3330313233313039333733375a304231123010"
    "06035504030c09414343565241495a313110300e060355040b0c07504b4941434356310d300b060355040a0c04414343"
    "56310b300906035504061302455330820222300d06092a864886f70d01010105000382020f003082020a02820201009b"
    "a9abbf614a97af2f97669a745fd0d996fdcfe2e466ef1f1f4733c244a3df9ade1fb554dd157c6935116fbbc80c8e6a18"
    "1ed88fd916bc1048365cf063b3905a5c2437d7a3d6cb0971b9f1017284b07ddb4d80cdfcd36fc9f8dab60e82d24585a8"
    "1b68a83de8f4446cbda1c2cb03be8c3e130084df4a48c0e3220ae8e937a7184cb1090d23567f044dd9178418a5c8da40"
    "9473ebce0e573c03813a9d0aa1574369ac576d799078e5b5b43bd8bc4c8d28a1a7a3a7ba024e25d12aaeedae0322b86b"
    "200f302854957fe0eece0a669dd1402d6e22af9d1ac10519d26fc0f29ff87bb30242fb50a91d2d930f23abc6c10f92ff"
    "d0a215f55309711cff451384e6265ef8e0881c0afc16b6a87306b8f0638402a0c65aece774df70aea38325ead6c79787"
    "93a7c68a8a33976037103e973e6e2915d6a10fd1882c129f6faaa4c642eb41a2e39543d301856d8ebb3bf32336c7fe3b"
    "e0a1250748abc98974ff088f80bfc09665f3eeec4b68bd9d88c331b340f1e8cff638bb9ce4d17fd4e5589b7cfad4f30e"
    "9b7591e4ba522e197ed1f5cd5a19fcba06f6fb52a84b9904ddf8f9b48b50a34e6289f08724fa8342c187fad52d292a5a"
    "717a646ad72760630ddbce49f58d1f90893217f87343b8d25a938661d6e1750aea796676884f71eb0425d60a5a7a93e5"
    "b94b17400fb1b6b9f5de4fdce0b3ac3b117060844a436e9920c029710ac0650203010001a38202cb308202c7307d0608"
    "2b060105050701010471306f304c06082b060105050730028640687474703a2f2f7777772e616363762e65732f66696c"
    "6561646d696e2f4172636869766f732f636572746966696361646f732f7261697a61636376312e637274301f06082b06"
    "0105050730018613687474703a2f2f6f6373702e616363762e6573301d0603551d0e04160414d287b4e3df37279355f6"
    "56ea81e536cc8c1e3fbd300f0603551d130101ff040530030101ff301f0603551d23041830168014d287b4e3df372793"
    "55f656ea81e536cc8c1e3fbd308201730603551d200482016a30820166308201620604551d2000308201583082012206"
    "082b06010505070202308201141e820110004100750074006f0072006900640061006400200064006500200043006500"
    "720074006900660069006300610063006900f3006e00200052006100ed007a0020006400650020006c00610020004100"
    "430043005600200028004100670065006e0063006900610020006400650020005400650063006e006f006c006f006700"
    "ed00610020007900200043006500720074006900660069006300610063006900f3006e00200045006c00650063007400"
    "7200f3006e006900630061002c002000430049004600200051003400360030003100310035003600450029002e002000"
    "430050005300200065006e00200068007400740070003a002f002f007700770077002e0061006300630076002e006500"
    "73303006082b060105050702011624687474703a2f2f7777772e616363762e65732f6c656769736c6163696f6e5f632e"
    "68746d30550603551d1f044e304c304aa048a0468644687474703a2f2f7777772e616363762e65732f66696c6561646d"
    "696e2f4172636869766f732f636572746966696361646f732f7261697a61636376315f6465722e63726c300e0603551d"
    "0f0101ff04040302010630170603551d110410300e810c6163637640616363762e6573300d06092a864886f70d010105"
    "050003820201009731029fe7fd4367484414e42987ed4c2866d08f35da4d61b74a974db5db90e0052e0ec679d0f29769"
    "0fbd0447d9bedbb529da9bd9aea999d5d33c3093f58da1a8fc068d44f4ca16957c33dc628ba837f827d8092d1befc814"
    "2720a96444ff2ed675aa6c4d60401949435463dae2ccba66e54f447a5bd96a812b40d57ff90127582cc8ed48917c3fa6"
    "00cfc429731136de86193e9dee198a1bd5b0ed8e3d9c2ac00dd83d66e33c0dbdd5945ce2e2a7351b0400f63f5a8dea43"
    "bd5f891da9c1b0cc99e24d000adac9275be713905ce4f533a2556ddce0094d2fb1265b27750009c4627729085f9e59ac"
    "b67ead9f54302203c11e7164fef9380a9618dd0214ac23cb061c1ea47d8d0dde2741e8adda15b7b023dd2ba8d3da2587"
    "ede855444d88f4367e849a78acf70e56490ed63325d68450426c20121d2ad5bebcf27081a47060be05b59b9e0444be61"
    "23ace9a5248c1180945aa2a2b949d2c1dcd1a7ed31112c9e19a6eee155e1c0eacf0d84e417b7a27ca5de552506eeccc0"
    "875c40dacc953f55e035c7b884beb45dcd7a830172ee87e65f1daeb585c626dfe6c19ae91e02479f2aa86da95bcfec45"
    "777f98279a325d2ae384eec598662f96201dddd8c327d7b0f9fed97dcdd09f8f0b1458519f2f8bc3382ddee88fd68d87"
    "a4f5564316992cf4a456b434b86137c9c258801ba097a1fc598de911f6d10f4b5534462a8b863b";

const char Entrust[] =
    "3082049130820379a0030201020204456b5054300d06092a864886f70d01010505003081b0310b300906035504061302"
    "555331163014060355040a130d456e74727573742c20496e632e31393037060355040b13307777772e656e7472757374"
    "2e6e65742f43505320697320696e636f72706f7261746564206279207265666572656e6365311f301d060355040b1316"
    "286329203230303620456e74727573742c20496e632e312d302b06035504031324456e747275737420526f6f74204365"
    "7274696669636174696f6e20417574686f72697479301e170d3036313132373230323334325a170d3236313132373230"
    "353334325a3081b0310b300906035504061302555331163014060355040a130d456e74727573742c20496e632e313930"
    "37060355040b13307777772e656e74727573742e6e65742f43505320697320696e636f72706f72617465642062792072"
    "65666572656e6365311f301d060355040b1316286329203230303620456e74727573742c20496e632e312d302b060355"
    "04031324456e747275737420526f6f742043657274696669636174696f6e20417574686f7269747930820122300d0609"
    "2a864886f70d01010105000382010f003082010a0282010100b695b64342fac66d2a6f48df944c395705eec379114168"
    "36edecfe9a018fa13828fcf71046662e4d1e1ab11a4ec6d1c09588b0c9ff318b3303dbb7837b3e20845eedb25628a7f8"
    "e0b9407137c5cb470e972a68c022956215db47d9f5d02bff824bc9ad3ede4cdb9080503f098a8400ec300a3d18cdfbfd"
    "2a599a2395172c459e1f6e43796d0c5c98fe48a7c523475c5efd6ee71eb4f66845d186835ba28a8db1e32980fe257188"
    "adbebc8fac52964baa518de4133119e84e4d9fdbacb36ad5bc395471ca7a7a7f90dd7d1d80d981bb5926c211fee693e2"
    "f780e465fb34370e2980704daf38862e9e7f57af9e17aeeb1ccb28215fb61cd8e7a20422f9d3dad8cb0203010001a381"
    "b03081ad300e0603551d0f0101ff040403020106300f0603551d130101ff040530030101ff302b0603551d1004243022"
    "800f32303036313132373230323334325a810f32303236313132373230353334325a301f0603551d2304183016801468"
    "90e467a4a65380c78666a4f1f74b43fb84bd6d301d0603551d0e041604146890e467a4a65380c78666a4f1f74b43fb84"
    "bd6d301d06092a864886f67d0741000410300e1b0856372e313a342e3003020490300d06092a864886f70d0101050500"
    "038201010093d430b0d703202ad0f963e8910c0520a95f19ca7b724ed4b1dbd096fb545a192c0c08f7b2bc85a89d7f6d"
    "3b52b32adbe7d4848c63f60fcb260191506cf45f14e29374c0139e303a50e3b460c51cf022448d7147acc81ac9e99b9a"
    "006013ff707e5f114d491bb315527bc954dabf9d95af6b9ad89ee9f1e4438de211443abfafbd834273528baabba729cf"
    "f5641c0a4dd1bcaaac9f2ad0ff7f7fda7deab1ed3025c184da34d25b788356ec9c36c326e211f667491d92ab8cfbebff"
    "7aee854aa75080f0a75c4a942e5f05993c5241e0cdb463cf0143ba9c83dc8f603bf35ab4b47baeda0b903875ef811d66"
    "d2f7577036b3bffc28af7125855b13fe1e7f5ab43c";

const char Extensions[] =
    "308207f93082079ea00302010202081234567890abcdef300a06082a8648ce3d040302303f310b300906035504061302"
    "444531143012060355040a0c0b416e795053352054657374311a301806035504030c11416e7950533520457874656e73"
    "696f6e73301e170d3236313231353134333333385a170d3336313231323134333333385a303f310b3009060355040613"
    "02444531143012060355040a0c0b416e795053352054657374311a301806035504030c11416e7950533520457874656e"
    "73696f6e733059301306072a8648ce3d020106082a8648ce3d030107034200040090a18379cb1a48a1761372e99ce9a3"
    "0693c7cab201284a7056d9498e0efbbd0b62fbdb4fddf5791306b79eaa46239dfe27eae817ba188b4eab905567da64e8"
    "a38206823082067e30120603551d130101ff040830060101ff020103300f0603551d0f0101ff0405030307c680303706"
    "03551d250430302e06082b0601050507030106082b0601050507030206082b0601050507030306082b06010505070309"
    "06042a030405301d0603551d0e04160414081f508d05129f956219058ec632c2b1857cff56306e0603551d2304673065"
    "8014081f508d05129f956219058ec632c2b1857cff56a143a441303f310b300906035504061302444531143012060355"
    "040a0c0b416e795053352054657374311a301806035504030c11416e7950533520457874656e73696f6e738208123456"
    "7890abcdef3081d70603551d110481cf3081cc820f7777772e6578616d706c652e6f7267820d2a2e6578616d706c652e"
    "6f7267811161646d696e406578616d706c652e6f7267862068747470733a2f2f7777772e6578616d706c652e6f72672f"
    "706174683f713d318704c0000211871020010db800000000000100000000000188052a03040506a4343032310b300906"
    "03550406130244453110300e060355040a0c07446972204f72673111300f06035504030c08446972204e616d65a02006"
    "0a2b060104018237140203a0120c1075736572406578616d706c652e6f7267304d0603551d1204463044811269737375"
    "6572406578616d706c652e6f7267861a687474703a2f2f6973737565722e6578616d706c652e6f72672f821269737375"
    "65722e6578616d706c652e6f72673081da0603551d200481d23081cf30060604551d20003081b706092b06010401868d"
    "1f013081a9302606082b06010505070201161a687474703a2f2f6370732e6578616d706c652e6f72672f637073302906"
    "082b06010505070201161d687474703a2f2f6370732e6578616d706c652e6f72672f7365636f6e64303b06082b060105"
    "05070202302f30171a0a416e79505335204f726730090201010201020201031a144578706c69636974206e6f74696365"
    "2074657874301706082b06010505070202300b1a094f6e6c792074657874300b06092b06010401868d1f023081920603"
    "551d1f04818a3081873060a021a01f861d687474703a2f2f63726c2e6578616d706c652e6f72672f63612e63726c8103"
    "076880a236a4343032310b30090603550406130244453110300e060355040a0c07446972204f72673111300f06035504"
    "030c08446972204e616d653023a021a01f861d687474703a2f2f63726c322e6578616d706c652e6f72672f622e63726c"
    "307c06082b060105050701010470306e302406082b060105050730018618687474703a2f2f6f6373702e6578616d706c"
    "652e6f72672f302806082b06010505073002861c687474703a2f2f63612e6578616d706c652e6f72672f63612e637274"
    "301c06082b0601050507300582107265706f2e6578616d706c652e6f7267305006082b0601050507010b044430423024"
    "06082b060105050730058618687474703a2f2f7265706f2e6578616d706c652e6f72672f301a06082b06010505073003"
    "810e7473406578616d706c652e6f7267301106096086480186f84201010404030200f7302d06096086480186f842010d"
    "0420161e416e7950533520657874656e73696f6e207072696e74696e672074657374302706096086480186f842010204"
    "1a1618687474703a2f2f626173652e6578616d706c652e6f72672f301a06096086480186f8420103040d160b7265766f"
    "6b652e6367693f302b06096086480186f8420104041e161c687474703a2f2f63612e6578616d706c652e6f72672f7265"
    "766f6b65301906096086480186f8420107040c160a72656e65772e6367693f302b06096086480186f8420108041e161c"
    "687474703a2f2f63612e6578616d706c652e6f72672f706f6c696379302106096086480186f842010c04141612736572"
    "7665722e6578616d706c652e6f7267300f0603551d240408300680010281010530280603551d210421301f300a06032a"
    "030406032a030530110604551d200006092b06010401868d1f073081bd0603551d1e0481b53081b2a04f300e820c2e65"
    "78616d706c652e6f7267300a8708c0000200ffffff003022872020010db8000000000000000000000000ffffffff0000"
    "00000000000000000000300d810b6578616d706c652e6f7267a15f3011820f6261642e6578616d706c652e6f72673036"
    "a4343032310b30090603550406130244453110300e060355040a0c07446972204f72673111300f06035504030c084469"
    "72204e616d65301286102e6261642e6578616d706c652e6f7267300a0603551d360403020107300a06082a8648ce3d04"
    "03020349003046022100b47c97115fb028a1b34b425408502807129c391d1edeb241aa99a4a3742aaf1f022100929041"
    "c59add9f5a568ff7432410aabeb43b8f35d51349c1b5cceeb4d6c6213e";

const char CrlExtensions[] =
    "308203e030820386a003020102020107300a06082a8648ce3d04030230163114301206035504030c0b416e7950533520"
    "4d697363301e170d3236313231353134333333385a170d3336313231323134333333385a30163114301206035504030c"
    "0b416e79505335204d6973633059301306072a8648ce3d020106082a8648ce3d030107034200040090a18379cb1a48a1"
    "761372e99ce9a30693c7cab201284a7056d9498e0efbbd0b62fbdb4fddf5791306b79eaa46239dfe27eae817ba188b4e"
    "ab905567da64e8a38202c3308202bf301a0603551d140413021100ffeeddccbbaa99887766554433221100300a060355"
    "1d1b04030201ff300a0603551d1504030a010130180603551d180411180f32303236313231353132303030305a301006"
    "03551d17040906072a8648ce38020330430603551d1d043c303a82126973737565722e6578616d706c652e6f7267a424"
    "3022310b30090603550406130244453113301106035504030c0a4c6f6361746f72204341302b0603551d100424302280"
    "0f32303236303130313030303030305a810f32303336313233313233353935395a302906052b650104010420301e0201"
    "003019300a02010104057573657241300b02027fff04057573657242302a06082b0601050507010e041e301c02010330"
    "1706082b06010505071500040b706f6c6963792074657874301f06092b06010505073001040412301006092b06010505"
    "0730010106032a0304300f06092b060105050730010504020500301e06092b06010505073001060411180f3230323530"
    "3633303233353935395a307706092b0601050507300107046a30683022310b3009060355040613024445311330110603"
    "5504030c0a4c6f6361746f722043413042302406082b060105050730018618687474703a2f2f6f6373702e6578616d70"
    "6c652e6f72672f301a06082b06010505073002820e63612e6578616d706c652e6f7267301406092b0601050507300102"
    "040704050102030405304206092b060105050730010304353033a0191617687474703a2f2f63726c2e6578616d706c65"
    "2e6f72672fa103020105a211180f32303236313231353030303030305a303a0603551d1c0101ff0430302ea022a02086"
    "1e687474703a2f2f63726c2e6578616d706c652e6f72672f6964702e63726c8101ff830201428401ff30330603551d2e"
    "042c302a3028a022a120300c06035504030c0544656c74613010060355040a0c094672657368204f726781020081300a"
    "06082a8648ce3d04030203480030450221009e431a9374253d386dba186cf2973a8d8503197bb4d256b76a89fce9d530"
    "1131022046192ea86ed6f15c8a9bcaffd7351e67e50cde3b2e5c6262c34653f81efb56d8";

const char CertignaExp[] =
    "        X509v3 extensions:\n"
    "            X509v3 Basic Constraints: critical\n"
    "                CA:TRUE\n"
    "            X509v3 Subject Key Identifier: \n"
    "                1A:ED:FE:41:39:90:B4:24:59:BE:01:F2:52:D5:45:F6:5A:39:DC:11\n"
    "            X509v3 Authority Key Identifier: \n"
    "                keyid:1A:ED:FE:41:39:90:B4:24:59:BE:01:F2:52:D5:45:F6:5A:39:DC:11\n"
    "                DirName:/C=FR/O=Dhimyotis/CN=Certigna\n"
    "                serial:FE:DC:E3:01:0F:C9:48:FF\n"
    "\n"
    "            X509v3 Key Usage: critical\n"
    "                Certificate Sign, CRL Sign\n"
    "            Netscape Cert Type: \n"
    "                SSL CA, S/MIME CA, Object Signing CA\n";

const char AccvRaiz1Exp[] =
    "        X509v3 extensions:\n"
    "            Authority Information Access: \n"
    "                CA Issuers - URI:http://www.accv.es/fileadmin/Archivos/certificados/raizaccv1.crt\n"
    "                OCSP - URI:http://ocsp.accv.es\n"
    "\n"
    "            X509v3 Subject Key Identifier: \n"
    "                D2:87:B4:E3:DF:37:27:93:55:F6:56:EA:81:E5:36:CC:8C:1E:3F:BD\n"
    "            X509v3 Basic Constraints: critical\n"
    "                CA:TRUE\n"
    "            X509v3 Authority Key Identifier: \n"
    "                keyid:D2:87:B4:E3:DF:37:27:93:55:F6:56:EA:81:E5:36:CC:8C:1E:3F:BD\n"
    "\n"
    "            X509v3 Certificate Policies: \n"
    "                Policy: X509v3 Any Policy\n"
    "                  User Notice:\n"
    "                    Explicit Text: \n"
    "                  CPS: http://www.accv.es/legislacion_c.htm\n"
    "\n"
    "            X509v3 CRL Distribution Points: \n"
    "\n"
    "                Full Name:\n"
    "                  URI:http://www.accv.es/fileadmin/Archivos/certificados/raizaccv1_der.crl\n"
    "\n"
    "            X509v3 Key Usage: critical\n"
    "                Certificate Sign, CRL Sign\n"
    "            X509v3 Subject Alternative Name: \n"
    "                email:accv@accv.es\n";

const char EntrustExp[] =
    "        X509v3 extensions:\n"
    "            X509v3 Key Usage: critical\n"
    "                Certificate Sign, CRL Sign\n"
    "            X509v3 Basic Constraints: critical\n"
    "                CA:TRUE\n"
    "            X509v3 Private Key Usage Period: \n"
    "                Not Before: Nov 27 20:23:42 2006 GMT, Not After: Nov 27 20:53:42 2026 GMT\n"
    "            X509v3 Authority Key Identifier: \n"
    "                keyid:68:90:E4:67:A4:A6:53:80:C7:86:66:A4:F1:F7:4B:43:FB:84:BD:6D\n"
    "\n"
    "            X509v3 Subject Key Identifier: \n"
    "                68:90:E4:67:A4:A6:53:80:C7:86:66:A4:F1:F7:4B:43:FB:84:BD:6D\n"
    "            1.2.840.113533.7.65.0: \n"
    "                0...V7.1:4.0....\n";

const char EntrustErr[] =
    "        X509v3 extensions:\n"
    "            X509v3 Key Usage: critical\n"
    "                Certificate Sign, CRL Sign\n"
    "            X509v3 Basic Constraints: critical\n"
    "                CA:TRUE\n"
    "            X509v3 Private Key Usage Period: \n"
    "                Not Before: Nov 27 20:23:42 2006 GMT, Not After: Nov 27 20:53:42 2026 GMT\n"
    "            X509v3 Authority Key Identifier: \n"
    "                keyid:68:90:E4:67:A4:A6:53:80:C7:86:66:A4:F1:F7:4B:43:FB:84:BD:6D\n"
    "\n"
    "            X509v3 Subject Key Identifier: \n"
    "                68:90:E4:67:A4:A6:53:80:C7:86:66:A4:F1:F7:4B:43:FB:84:BD:6D\n"
    "            1.2.840.113533.7.65.0: \n"
    "                <Not Supported>\n";

const char EntrustParse[] =
    "        X509v3 extensions:\n"
    "            X509v3 Key Usage: critical\n"
    "                Certificate Sign, CRL Sign\n"
    "            X509v3 Basic Constraints: critical\n"
    "                CA:TRUE\n"
    "            X509v3 Private Key Usage Period: \n"
    "                Not Before: Nov 27 20:23:42 2006 GMT, Not After: Nov 27 20:53:42 2026 GMT\n"
    "            X509v3 Authority Key Identifier: \n"
    "                keyid:68:90:E4:67:A4:A6:53:80:C7:86:66:A4:F1:F7:4B:43:FB:84:BD:6D\n"
    "\n"
    "            X509v3 Subject Key Identifier: \n"
    "                68:90:E4:67:A4:A6:53:80:C7:86:66:A4:F1:F7:4B:43:FB:84:BD:6D\n"
    "            1.2.840.113533.7.65.0: \n"
    "    0:d=0  hl=2 l=  14 cons: SEQUENCE          \n"
    "    2:d=1  hl=2 l=   8 prim:  GENERALSTRING     \n"
    "      0000 - 56 37 2e 31 3a 34 2e 30-                          V7.1:4.0\n"
    "   12:d=1  hl=2 l=   2 prim:  BIT STRING        \n"
    "      0000 - 04 90                                             ..\n"
    "\n";

const char EntrustDump[] =
    "        X509v3 extensions:\n"
    "            X509v3 Key Usage: critical\n"
    "                Certificate Sign, CRL Sign\n"
    "            X509v3 Basic Constraints: critical\n"
    "                CA:TRUE\n"
    "            X509v3 Private Key Usage Period: \n"
    "                Not Before: Nov 27 20:23:42 2006 GMT, Not After: Nov 27 20:53:42 2026 GMT\n"
    "            X509v3 Authority Key Identifier: \n"
    "                keyid:68:90:E4:67:A4:A6:53:80:C7:86:66:A4:F1:F7:4B:43:FB:84:BD:6D\n"
    "\n"
    "            X509v3 Subject Key Identifier: \n"
    "                68:90:E4:67:A4:A6:53:80:C7:86:66:A4:F1:F7:4B:43:FB:84:BD:6D\n"
    "            1.2.840.113533.7.65.0: \n"
    "                0000 - 30 0e 1b 08 56 37 2e 31-3a 34 2e 30 03   0...V7.1:4.0.\n"
    "                000d - 02 04 90                                 ...\n"
    "\n";

const char ExtensionsExp[] =
    "        X509v3 extensions:\n"
    "            X509v3 Basic Constraints: critical\n"
    "                CA:TRUE, pathlen:3\n"
    "            X509v3 Key Usage: critical\n"
    "                Digital Signature, Non Repudiation, Certificate Sign, CRL Sign, Decipher Only\n"
    "            X509v3 Extended Key Usage: \n"
    "                TLS Web Server Authentication, TLS Web Client Authentication, Code Signing, OCSP Signing, 1.2.3.4.5\n"
    "            X509v3 Subject Key Identifier: \n"
    "                08:1F:50:8D:05:12:9F:95:62:19:05:8E:C6:32:C2:B1:85:7C:FF:56\n"
    "            X509v3 Authority Key Identifier: \n"
    "                keyid:08:1F:50:8D:05:12:9F:95:62:19:05:8E:C6:32:C2:B1:85:7C:FF:56\n"
    "                DirName:/C=DE/O=AnyPS5 Test/CN=AnyPS5 Extensions\n"
    "                serial:12:34:56:78:90:AB:CD:EF\n"
    "\n"
    "            X509v3 Subject Alternative Name: \n"
    "                DNS:www.example.org, DNS:*.example.org, email:admin@example.org, URI:https://www.example.org/path?q=1, IP Address:192.0.2.17, IP Address:2001:DB8:0:0:1:0:0:1, Registered ID:1.2.3.4.5.6, DirName:/C=DE/O=Dir Org/CN=Dir Name, othername:<unsupported>\n"
    "            X509v3 Issuer Alternative Name: \n"
    "                email:issuer@example.org, URI:http://issuer.example.org/, DNS:issuer.example.org\n"
    "            X509v3 Certificate Policies: \n"
    "                Policy: X509v3 Any Policy\n"
    "                Policy: 1.3.6.1.4.1.99999.1\n"
    "                  CPS: http://cps.example.org/cps\n"
    "                  CPS: http://cps.example.org/second\n"
    "                  User Notice:\n"
    "                    Organization: AnyPS5 Org\n"
    "                    Numbers: 1, 2, 3\n"
    "                    Explicit Text: Explicit notice text\n"
    "                  User Notice:\n"
    "                    Explicit Text: Only text\n"
    "                Policy: 1.3.6.1.4.1.99999.2\n"
    "\n"
    "            X509v3 CRL Distribution Points: \n"
    "\n"
    "                Full Name:\n"
    "                  URI:http://crl.example.org/ca.crl\n"
    "                Reasons:\n"
    "                  Key Compromise, CA Compromise, Superseded, AA Compromise\n"
    "                CRL Issuer:\n"
    "                  DirName: C = DE, O = Dir Org, CN = Dir Name\n"
    "\n"
    "                Full Name:\n"
    "                  URI:http://crl2.example.org/b.crl\n"
    "\n"
    "            Authority Information Access: \n"
    "                OCSP - URI:http://ocsp.example.org/\n"
    "                CA Issuers - URI:http://ca.example.org/ca.crt\n"
    "                CA Repository - DNS:repo.example.org\n"
    "\n"
    "            Subject Information Access: \n"
    "                CA Repository - URI:http://repo.example.org/\n"
    "                AD Time Stamping - email:ts@example.org\n"
    "\n"
    "            Netscape Cert Type: \n"
    "                SSL Client, SSL Server, S/MIME, Object Signing, SSL CA, S/MIME CA, Object Signing CA\n"
    "            Netscape Comment: \n"
    "                AnyPS5 extension printing test\n"
    "            Netscape Base Url: \n"
    "                http://base.example.org/\n"
    "            Netscape Revocation Url: \n"
    "                revoke.cgi?\n"
    "            Netscape CA Revocation Url: \n"
    "                http://ca.example.org/revoke\n"
    "            Netscape Renewal Url: \n"
    "                renew.cgi?\n"
    "            Netscape CA Policy Url: \n"
    "                http://ca.example.org/policy\n"
    "            Netscape SSL Server Name: \n"
    "                server.example.org\n"
    "            X509v3 Policy Constraints: \n"
    "                Require Explicit Policy:2, Inhibit Policy Mapping:5\n"
    "            X509v3 Policy Mappings: \n"
    "                1.2.3.4:1.2.3.5, X509v3 Any Policy:1.3.6.1.4.1.99999.7\n"
    "            X509v3 Name Constraints: \n"
    "                Permitted:\n"
    "                  DNS:.example.org\n"
    "                  IP:192.0.2.0/255.255.255.0\n"
    "                  IP:2001:DB8:0:0:0:0:0:0/FFFF:FFFF:0:0:0:0:0:0\n"
    "                  email:example.org\n"
    "                Excluded:\n"
    "                  DNS:bad.example.org\n"
    "                  DirName: C = DE, O = Dir Org, CN = Dir Name\n"
    "                  URI:.bad.example.org\n"
    "\n"
    "            X509v3 Inhibit Any Policy: \n"
    "                7\n";

const char CrlExtensionsExp[] =
    "        X509v3 extensions:\n"
    "            X509v3 CRL Number: \n"
    "                340193404210632335760508365704335069440\n"
    "            X509v3 Delta CRL Indicator: \n"
    "                -1\n"
    "            X509v3 CRL Reason Code: \n"
    "                Key Compromise\n"
    "            Invalidity Date: \n"
    "                Dec 15 12:00:00 2026 GMT\n"
    "            Hold Instruction Code: \n"
    "                Hold Instruction Reject\n"
    "            X509v3 Certificate Issuer: \n"
    "                DNS:issuer.example.org, DirName:/C=DE/CN=Locator CA\n"
    "            X509v3 Private Key Usage Period: \n"
    "                Not Before: Jan  1 00:00:00 2026 GMT, Not After: Dec 31 23:59:59 2036 GMT\n"
    "            Strong Extranet ID: \n"
    "                Version: 1 (0x0)\n"
    "                Zone: 1, User: userA\n"
    "                Zone: 32767, User: userB\n"
    "            Proxy Certificate Information: \n"
    "                Path Length Constraint: 03\n"
    "                Policy Language: Any language\n"
    "                Policy Text: policy text\n"
    "\n"
    "            Acceptable OCSP Responses: \n"
    "                Basic OCSP Response, 1.2.3.4\n"
    "            OCSP No Check: \n"
    "\n"
    "            OCSP Archive Cutoff: \n"
    "                Jun 30 23:59:59 2025 GMT\n"
    "            OCSP Service Locator: \n"
    "                Issuer: C = DE, CN = Locator CA\n"
    "                                OCSP - URI:http://ocsp.example.org/\n"
    "                                CA Issuers - DNS:ca.example.org\n"
    "            OCSP Nonce: \n"
    "                04050102030405\n"
    "            OCSP CRL ID: \n"
    "                crlUrl: http://crl.example.org/\n"
    "                crlNum: 05\n"
    "                crlTime: Dec 15 00:00:00 2026 GMT\n"
    "\n"
    "            X509v3 Issuing Distribution Point: critical\n"
    "                Full Name:\n"
    "                  URI:http://crl.example.org/idp.crl\n"
    "                Only User Certificates\n"
    "                Indirect CRL\n"
    "                Only Some Reasons:\n"
    "                  Key Compromise, Certificate Hold\n"
    "\n"
    "            X509v3 Freshest CRL: \n"
    "\n"
    "                Relative Name:\n"
    "                  CN = Delta + O = Fresh Org\n"
    "                Reasons:\n"
    "                  Unused, Privilege Withdrawn\n"
    "\n";

constexpr std::uint64_t ExtensionsOnly = 0x6ff;
constexpr std::uint64_t ErrorUnknown = 1ULL << 16;
constexpr std::uint64_t ParseUnknown = 2ULL << 16;
constexpr std::uint64_t DumpUnknown = 3ULL << 16;

LibreSsl3Certificate* Decode(const char* hex) {
    const std::vector<unsigned char> der = Hex(hex);
    LibreSsl::Bio* bio = BIO_new_mem_buf_nid_postfix(der.data(), static_cast<int>(der.size()));
    Require(bio != nullptr, "BIO_new_mem_buf");
    LibreSsl3Certificate* certificate = d2i_X509_bio_nid_postfix(bio, nullptr);
    BIO_free_nid_postfix(bio);
    Require(certificate != nullptr, "d2i_X509_bio decodes the certificate");
    return certificate;
}

std::string Take(LibreSsl::Bio* bio) {
    char* data = nullptr;
    const std::int64_t length = BIO_ctrl_nid_postfix(bio, 3, 0, &data);
    std::string text(data ? data : "", data ? static_cast<std::size_t>(length) : 0);
    BIO_ctrl_nid_postfix(bio, 1, 0, nullptr);
    return text;
}

std::string Print(LibreSsl::Bio* bio, LibreSsl3Certificate* certificate, std::uint64_t flags) {
    Require(X509_print_ex_nid_postfix(bio, reinterpret_cast<const LibreSslX509*>(certificate), 0, ExtensionsOnly | flags) == 1,
        "X509_print_ex succeeds");
    return Take(bio);
}

void CheckEachExtension(LibreSsl::Bio* bio, LibreSsl3Certificate* certificate, int unknown) {
    const auto* extensions = reinterpret_cast<const LibreSsl3ExtensionsX509*>(certificate);
    const int count = X509_get_ext_count_nid_postfix(extensions);
    Require(count > 0, "certificate has extensions");
    for (int index = 0; index < count; ++index) {
        void* extension = X509_get_ext_nid_postfix(extensions, index);
        Require(extension != nullptr, "X509_get_ext");
        std::string texts[4];
        int results[4] {};
        for (std::uint64_t mode = 0; mode < 4; ++mode) {
            const long before = allocations;
            results[mode] = X509V3_EXT_print_nid_postfix(bio, extension, mode << 16, 4);
            Require(allocations == before, "X509V3_EXT_print frees what it decodes");
            texts[mode] = Take(bio);
        }
        if (index == unknown) {
            Require(results[0] == 0 && texts[0].empty(), "unknown extension in default mode");
            Require(results[1] == 1 && texts[1] == "    <Not Supported>", "unknown extension with ERROR_UNKNOWN");
            Require(results[2] == 1 && results[3] > 0 && !texts[2].empty() && !texts[3].empty(), "unknown extension parsed and dumped");
        } else {
            for (int mode = 0; mode < 4; ++mode)
                Require(results[mode] == 1 && texts[mode] == texts[0], "standard extension printed the same in every mode");
        }
    }
}

}

int main() {
    RegisterHeap();
    LibreSsl::Bio* bio = BIO_new_nid_postfix(BIO_s_mem_nid_postfix());
    Require(bio != nullptr, "BIO_new");
    Require(BIO_puts_nid_postfix(bio, "buffer") == 6 && Take(bio) == "buffer", "BIO buffer allocated before counting");
    const struct {
        const char* der;
        const char* text;
        int unknown;
    } certificates[] {
        {Certigna, CertignaExp, -1},
        {AccvRaiz1, AccvRaiz1Exp, -1},
        {Entrust, EntrustExp, 5},
        {Extensions, ExtensionsExp, -1},
        {CrlExtensions, CrlExtensionsExp, -1},
    };
    for (const auto& entry : certificates) {
        const long before = allocations;
        LibreSsl3Certificate* certificate = Decode(entry.der);
        Require(Print(bio, certificate, 0) == entry.text, "X509_print_ex matches openssl x509 -text");
        CheckEachExtension(bio, certificate, entry.unknown);
        FreeCertificate_nid_no_patch(certificate);
        Require(allocations == before, "certificate freed");
    }
    LibreSsl3Certificate* entrust = Decode(Entrust);
    Require(Print(bio, entrust, ErrorUnknown) == EntrustErr, "ext_error");
    Require(Print(bio, entrust, ParseUnknown) == EntrustParse, "ext_parse");
    Require(Print(bio, entrust, DumpUnknown) == EntrustDump, "ext_dump");
    FreeCertificate_nid_no_patch(entrust);
    BIO_free_nid_postfix(bio);
    return 0;
}
