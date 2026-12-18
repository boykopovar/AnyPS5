#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <string>

namespace {

void Require(bool condition, const char* what = nullptr, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 X509_print check failed at line %u: %s\n", location.line(), what ? what : "");
    std::abort();
}

int liveBlocks = 0;

void* APS5_VABI Allocate(std::size_t bytes) {
    ++liveBlocks;
    return std::malloc(bytes ? bytes : 1);
}

void APS5_VABI Release(void* block) {
    if (block) --liveBlocks;
    std::free(block);
}

void* APS5_VABI AllocateZeroed(std::size_t count, std::size_t bytes) {
    ++liveBlocks;
    return std::calloc(count ? count : 1, bytes ? bytes : 1);
}

void* APS5_VABI Reallocate(void* block, std::size_t bytes) {
    if (!block) return Allocate(bytes);
    return std::realloc(block, bytes ? bytes : 1);
}
void* APS5_VABI Align(std::size_t, std::size_t) { return nullptr; }
void* APS5_VABI Realign(void*, std::size_t, std::size_t) { return nullptr; }
int APS5_VABI PosixAlign(void**, std::size_t, std::size_t) { return 12; }

void InitializeHeap() {
    void* const api[10] {
        reinterpret_cast<void*>(&Allocate), reinterpret_cast<void*>(&Release), reinterpret_cast<void*>(&AllocateZeroed),
        reinterpret_cast<void*>(&Reallocate), reinterpret_cast<void*>(&Align), reinterpret_cast<void*>(&Realign),
        reinterpret_cast<void*>(&PosixAlign),
    };
    ApplicationHeapRegister_nid_no_patch(api);
}

std::string printed;
int writesBeforeFailure = -1;
const char* shortWriteMatch = nullptr;

int APS5_VABI Write(LibreSsl::Bio*, const char* data, int size) {
    if (writesBeforeFailure == 0) return -1;
    if (writesBeforeFailure > 0) --writesBeforeFailure;
    if (shortWriteMatch && size > 1 &&
        size == static_cast<int>(std::strlen(shortWriteMatch)) &&
        std::memcmp(data, shortWriteMatch, static_cast<std::size_t>(size)) == 0) {
        printed.append(data, 1);
        return 1;
    }
    printed.append(data, static_cast<std::size_t>(size));
    return size;
}

struct Output {
    LibreSsl::BioMethod method {};
    LibreSsl::Bio bio {};

    Output() {
        method.write = &Write;
        bio.method = &method;
        bio.initialized = 1;
    }
};

const unsigned char OidCommonName[] = {0x55, 0x04, 0x03};
const unsigned char OidCountry[] = {0x55, 0x04, 0x06};
const unsigned char OidJurisdictionCountry[] = {0x2b, 0x06, 0x01, 0x04, 0x01, 0x82, 0x37, 0x3c, 0x02, 0x01, 0x03};
const unsigned char OidSha256WithRsa[] = {0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x0b};
const unsigned char CommonNameText[] = "AnyPS5 test";
const unsigned char CountryText[] = "JP";
const unsigned char NotBeforeText[] = "261117200104Z";
const unsigned char NotAfterText[] = "361114200104Z";
const unsigned char SignatureText[] = {
    0x30, 0x45, 0x02, 0x21, 0x00, 0x83, 0x08, 0xa4, 0xa1, 0x7a, 0x2e, 0x64, 0xc3, 0x69, 0x09, 0x5e, 0xfa, 0xfd, 0x74, 0x6f,
};

struct Certificate {
    unsigned char versionBytes[16] {};
    unsigned char serialBytes[16] {};
    unsigned char signatureBytes[24] {};
    unsigned char notBeforeBytes[16] {};
    unsigned char notAfterBytes[16] {};
    unsigned char algorithmBytes[16] {};
    LibreSsl3Asn1String version {};
    LibreSsl3Asn1String serial {};
    LibreSsl3Asn1String signature {};
    LibreSsl3Asn1String notBefore {};
    LibreSsl3Asn1String notAfter {};
    LibreSslAsn1Object commonName {};
    LibreSslAsn1Object country {};
    LibreSslAsn1Object algorithmObject {};
    LibreSsl3X509Algor algorithm {};
    LibreSsl3Certificate certificate {};
    LibreSsl3CertificateInfo info {};
    LibreSsl3X509Validity validity {};
    LibreSslX509Name issuer {};
    LibreSslX509Name subject {};
    LibreSslStack issuerStack {};
    LibreSslStack subjectStack {};
    LibreSslX509NameEntry issuerEntries[1] {};
    LibreSslX509NameEntry subjectEntries[2] {};
    void* issuerPointers[1] {};
    void* subjectPointers[2] {};
    LibreSsl3Asn1String issuerCommonName {};
    LibreSsl3Asn1String subjectCommonName {};
    LibreSsl3Asn1String subjectCountry {};

    void Wire();
};

void Certificate::Wire() {
    version.data = versionBytes;
    serial.data = serialBytes;
    signature.data = signatureBytes;
    notBefore.data = notBeforeBytes;
    notAfter.data = notAfterBytes;
    algorithmObject.data = algorithmBytes;
    issuerCommonName = LibreSsl3Asn1String {11, 12, const_cast<unsigned char*>(CommonNameText), 0};
    subjectCommonName = LibreSsl3Asn1String {11, 12, const_cast<unsigned char*>(CommonNameText), 0};
    subjectCountry = LibreSsl3Asn1String {2, 12, const_cast<unsigned char*>(CountryText), 0};
    commonName = LibreSslAsn1Object {nullptr, nullptr, 13, 3, OidCommonName, 0};
    country = LibreSslAsn1Object {nullptr, nullptr, 14, 3, OidCountry, 0};
    issuerEntries[0] = LibreSslX509NameEntry {&commonName, &issuerCommonName, 0, 1};
    subjectEntries[0] = LibreSslX509NameEntry {&country, &subjectCountry, 0, 1};
    subjectEntries[1] = LibreSslX509NameEntry {&commonName, &subjectCommonName, 0, 1};
    issuerStack.num = 1;
    issuerStack.data = reinterpret_cast<char**>(issuerPointers);
    issuerPointers[0] = &issuerEntries[0];
    subjectStack.num = 2;
    subjectStack.data = reinterpret_cast<char**>(subjectPointers);
    subjectPointers[0] = &subjectEntries[0];
    subjectPointers[1] = &subjectEntries[1];
    issuer.entries = &issuerStack;
    subject.entries = &subjectStack;
    validity.notBefore = &notBefore;
    validity.notAfter = &notAfter;
    info.version = &version;
    info.serialNumber = &serial;
    info.signature = &algorithm;
    info.issuer = &issuer;
    info.validity = &validity;
    info.subject = &subject;
    info.key = nullptr;
    info.issuerUid = nullptr;
    info.subjectUid = nullptr;
    info.extensions = nullptr;
    algorithm = LibreSsl3X509Algor {&algorithmObject, nullptr};
    certificate.certInfo = &info;
    certificate.sigAlg = &algorithm;
    const LibreSsl3Asn1String* address = &signature;
    std::memcpy(certificate.rest, &address, sizeof(address));
}

const unsigned char VersionTwo[] = {0x02};
const unsigned char SerialValue[] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef};

Certificate MakeCertificate() {
    Certificate value;
    std::memcpy(value.versionBytes, VersionTwo, 1);
    std::memcpy(value.serialBytes, SerialValue, 8);
    std::memcpy(value.signatureBytes, SignatureText, sizeof(SignatureText));
    std::memcpy(value.notBeforeBytes, NotBeforeText, 13);
    std::memcpy(value.notAfterBytes, NotAfterText, 13);
    std::memcpy(value.algorithmBytes, OidSha256WithRsa, 9);
    value.version = LibreSsl3Asn1String {1, 2, value.versionBytes, 0};
    value.serial = LibreSsl3Asn1String {8, 2, value.serialBytes, 0};
    value.signature = LibreSsl3Asn1String {20, 3, value.signatureBytes, 0};
    value.notBefore = LibreSsl3Asn1String {13, 23, value.notBeforeBytes, 0};
    value.notAfter = LibreSsl3Asn1String {13, 23, value.notAfterBytes, 0};
    value.algorithmObject = LibreSslAsn1Object {nullptr, nullptr, 0, 9, value.algorithmBytes, 0};
    value.Wire();
    return value;
}

const char Header[] = "Certificate:\n    Data:\n";
const char VersionLine[] = "        Version: 3 (0x2)\n";
const char SerialLine[] = "        Serial Number: 81985529216486895 (0x123456789abcdef)\n";
const char Body[] =
    "    Signature Algorithm: sha256WithRSAEncryption\n"
    "        Issuer: CN=AnyPS5 test\n"
    "        Validity\n"
    "            Not Before: Nov 17 20:01:04 2026 GMT\n"
    "            Not After : Nov 14 20:01:04 2036 GMT\n"
    "        Subject: C=JP, CN=AnyPS5 test\n";
const char DumpBlock[] =
    "    Signature Algorithm: sha256WithRSAEncryption\n"
    "         30:45:02:21:00:83:08:a4:a1:7a:2e:64:c3:69:09:5e:fa:fd:\n"
    "         74:6f\n";

std::string Expected() {
    return std::string(Header) + VersionLine + SerialLine + Body + DumpBlock;
}

void CheckPrintedCertificate() {
    Certificate fixture = MakeCertificate();
    fixture.Wire();
    Output output;
    printed.clear();
    Require(X509_print_nid_postfix(&output.bio, &fixture.certificate) == 1, "a certificate prints");
    Require(printed == Expected(), "the printed text matches the literal");
    Require(liveBlocks == 0, "the flat name buffer is released");
}

void CheckModuleNameAttribute() {
    Certificate fixture = MakeCertificate();
    fixture.Wire();
    LibreSslAsn1Object jurisdiction {nullptr, nullptr, 0, 11, OidJurisdictionCountry, 0};
    fixture.subjectEntries[0].object = &jurisdiction;
    Output output;
    printed.clear();
    Require(X509_print_nid_postfix(&output.bio, &fixture.certificate) == 1, "a subject with a module object prints");
    std::string expected = Expected();
    const std::string subject = "Subject: C=JP";
    const std::size_t position = expected.find(subject);
    Require(position != std::string::npos, "the literal has the subject line");
    expected.replace(position, subject.size(), "Subject: jurisdictionCountryName=JP");
    Require(printed == expected, "the subject names jurisdictionCountryName from the module table");
    Require(liveBlocks == 0, "the flat name buffer is released");
}

void CheckNegativeControl() {
    Certificate fixture = MakeCertificate();
    fixture.signatureBytes[0] ^= 0x01;
    fixture.Wire();
    Output output;
    printed.clear();
    Require(X509_print_nid_postfix(&output.bio, &fixture.certificate) == 1, "a perturbed certificate prints");
    std::string perturbed = Expected();
    const std::size_t position = perturbed.find("30:45:02:21");
    Require(position != std::string::npos, "the dump starts with the first signature byte");
    perturbed[position + 1] = '1';
    Require(printed == perturbed, "one printed byte follows one perturbed signature byte");
    Require(printed != Expected(), "a single perturbed byte is detected by the literal comparison");
}

void CheckVersionZeroAndNegativeSerial() {
    Certificate fixture = MakeCertificate();
    fixture.serial.type = 0x102;
    fixture.serial.length = 1;
    fixture.serialBytes[0] = 0x01;
    fixture.Wire();
    fixture.info.version = nullptr;
    Output output;
    printed.clear();
    Require(X509_print_nid_postfix(&output.bio, &fixture.certificate) == 1, "a missing version prints");
    const std::string expected = std::string(Header) + "        Version: 1 (0x0)\n" +
        "        Serial Number: -1 (-0x1)\n" + Body + DumpBlock;
    Require(printed == expected, "a missing version and a negative serial match the literal");
}

void CheckLongSerial() {
    Certificate fixture = MakeCertificate();
    fixture.serial.length = 12;
    for (int index = 0; index < 12; ++index) fixture.serialBytes[index] = static_cast<unsigned char>(0xf0 + index);
    fixture.Wire();
    Output output;
    printed.clear();
    Require(X509_print_nid_postfix(&output.bio, &fixture.certificate) == 1, "a long serial prints");
    const std::string expected = std::string(Header) + VersionLine +
        "        Serial Number:\n            f0:f1:f2:f3:f4:f5:f6:f7:f8:f9:fa:fb\n" + Body + DumpBlock;
    Require(printed == expected, "a serial number above eight bytes prints as a hexadecimal dump");
}

void CheckEmptySignature() {
    Certificate fixture = MakeCertificate();
    fixture.signature.length = 0;
    fixture.Wire();
    Output output;
    printed.clear();
    Require(X509_print_nid_postfix(&output.bio, &fixture.certificate) == 1, "an empty signature prints");
    const std::string expected = std::string(Header) + VersionLine + SerialLine + Body +
        "    Signature Algorithm: sha256WithRSAEncryption\n";
    Require(printed == expected, "an empty signature prints only the algorithm line");
}

void CheckNullArguments() {
    Certificate fixture = MakeCertificate();
    fixture.Wire();
    Output output;
    printed.clear();
    Require(X509_print_nid_postfix(nullptr, &fixture.certificate) == 0, "a null BIO returns 0");
    Require(printed.empty(), "a null BIO prints nothing");
    Require(X509_print_nid_postfix(&output.bio, nullptr) == 0, "a null certificate returns 0");
    Require(printed.empty(), "a null certificate prints nothing");
    Require(X509_print_nid_postfix(nullptr, nullptr) == 0, "two null arguments return 0");
}

void CheckFailedWrites() {
    Certificate fixture = MakeCertificate();
    fixture.Wire();
    Output output;
    printed.clear();
    writesBeforeFailure = 0;
    Require(X509_print_nid_postfix(&output.bio, &fixture.certificate) == 0, "a failed first write returns 0");
    Require(printed.empty(), "a failed first write prints nothing");
    writesBeforeFailure = 4;
    Require(X509_print_nid_postfix(&output.bio, &fixture.certificate) == 0, "a failed later write returns 0");
    Require(!printed.empty() && printed != Expected(), "a failed later write stops before the literal");
    writesBeforeFailure = -1;
}

void CheckPrintExDynamicExtensionHeading() {
    OBJ_cleanup_nid_postfix();
    OBJ_cleanup_nid_disambig1_nid_postfix();
    ERR_clear_error_nid_postfix();

    const int moduleNid = OBJ_create_nid_disambig1_nid_postfix(
        "1.3.6.1.4.1.99999.1", "aps5-mod-ext", "AnyPS5 Module Extension");
    Require(moduleNid >= 1056, "module OBJ_create assigns dynamic NID");
    const int shortOnlyNid = OBJ_create_nid_disambig1_nid_postfix(
        "1.3.6.1.4.1.99999.2", "aps5-mod-short", nullptr);
    Require(shortOnlyNid == moduleNid + 1, "short-name-only OBJ_create assigns next dynamic NID");
    const int namelessNid = OBJ_create_nid_disambig1_nid_postfix(
        "1.3.6.1.4.1.99999.3", nullptr, nullptr);
    Require(namelessNid == shortOnlyNid + 1, "nameless OBJ_create assigns next dynamic NID");

    int parentNid = 0;
    for (int index = 1; index < moduleNid; ++index) {
        const std::string fillerOid = "1.3.6.1.4.1.99998." + std::to_string(index);
        const int created = OBJ_create_nid_postfix(fillerOid.c_str(), nullptr, nullptr);
        Require(created > 0 && created < moduleNid, "parent OBJ_create advances below module NID");
        if (created + 1 == moduleNid) {
            parentNid = OBJ_create_nid_postfix(
                "1.3.6.1.4.1.99998.999", "aps5-par-ext", "AnyPS5 Parent Extension");
            break;
        }
    }
    Require(parentNid == moduleNid, "module and parent OIDs share numeric dynamic NID");
    const int parentShortNid = OBJ_create_nid_postfix(
        "1.3.6.1.4.1.99998.1000", "aps5-par-short", "AnyPS5 Parent Short");
    Require(parentShortNid == shortOnlyNid, "parent OID shares short-only dynamic NID");
    const int parentNamelessNid = OBJ_create_nid_postfix(
        "1.3.6.1.4.1.99998.1001", "aps5-par-nameless", "AnyPS5 Parent Nameless");
    Require(parentNamelessNid == namelessNid, "parent OID shares nameless dynamic NID");
    {
        const char* const moduleShort = OBJ_nid2sn_nid_disambig1_nid_postfix(moduleNid);
        const char* const parentShort = OBJ_nid2sn_nid_postfix(parentNid);
        Require(moduleShort != nullptr && std::strcmp(moduleShort, "aps5-mod-ext") == 0, "module short name matches");
        Require(parentShort != nullptr && std::strcmp(parentShort, "aps5-par-ext") == 0, "parent short name matches");
    }

    Certificate fixture = MakeCertificate();
    fixture.Wire();
    fixture.issuerStack.numAlloc = 1;
    fixture.subjectStack.numAlloc = 2;

    const auto attachExtension = [&](int nid, const char* value, const char* label) {
        LibreSsl3X509Extension* const extension = X509V3_EXT_conf_nid_nid_postfix(nullptr, nullptr, nid, value);
        Require(extension != nullptr, label);
        Require(X509_add_ext_nid_postfix(&fixture.certificate, extension, -1) == 1, label);
        X509_EXTENSION_free_nid_postfix(extension);
    };
    attachExtension(366, "critical,DER:de:ad:be:ef", "static OCSP Nonce extension builds and attaches");
    attachExtension(moduleNid, "DER:61:62:63", "dynamic module extension builds and attaches");
    attachExtension(shortOnlyNid, "DER:64:65:66", "short-name-only dynamic extension builds and attaches");
    attachExtension(namelessNid, "DER:67:68:69", "nameless dynamic extension builds and attaches");

    constexpr std::uint64_t NoPubkeyFlag = 1ULL << 7;
    Output output;
    printed.clear();
    Require(X509_print_ex_nid_disambig1_nid_postfix(&output.bio, &fixture.certificate, 0, NoPubkeyFlag) == 1,
        "X509_print_ex prints certificate with dynamic module extensions");
    const std::string expected = std::string(Header) + VersionLine + SerialLine + Body +
        "        X509v3 extensions:\n"
        "            OCSP Nonce: critical\n"
        "                DEADBEEF\n"
        "            AnyPS5 Module Extension: \n"
        "                abc\n"
        "            aps5-mod-short: \n"
        "                def\n"
        "            1.3.6.1.4.1.99999.3: \n"
        "                ghi\n" +
        DumpBlock;
    Require(printed == expected, "dynamic extension headings print module long name, short name, and numeric OID");
    Require(printed.find("AnyPS5 Parent") == std::string::npos, "parent long names are not printed");
    Require(printed.find("aps5-par-") == std::string::npos, "parent short names are not printed");

    shortWriteMatch = "AnyPS5 Module Extension";
    printed.clear();
    Require(X509_print_ex_nid_disambig1_nid_postfix(&output.bio, &fixture.certificate, 0, NoPubkeyFlag) == 0,
        "short write on dynamic extension heading fails");
    shortWriteMatch = nullptr;

    OBJ_cleanup_nid_disambig1_nid_postfix();
    printed.clear();
    Require(X509_print_ex_nid_disambig1_nid_postfix(&output.bio, &fixture.certificate, 0, NoPubkeyFlag) == 1,
        "X509_print_ex prints owned extension copies after module OBJ_cleanup");
    const std::string expectedAfterCleanup = std::string(Header) + VersionLine + SerialLine + Body +
        "        X509v3 extensions:\n"
        "            OCSP Nonce: critical\n"
        "                DEADBEEF\n"
        "            1.3.6.1.4.1.99999.1: \n"
        "                abc\n"
        "            1.3.6.1.4.1.99999.2: \n"
        "                def\n"
        "            1.3.6.1.4.1.99999.3: \n"
        "                ghi\n" +
        DumpBlock;
    Require(printed == expectedAfterCleanup, "cleaned dynamic extensions fall back to numeric OIDs");
    Require(printed.find("AnyPS5 Module Extension") == std::string::npos, "cleaned module long name is not printed");
    Require(printed.find("aps5-mod-") == std::string::npos, "cleaned module short names are not printed");
    Require(printed.find("AnyPS5 Parent") == std::string::npos, "parent long names remain excluded after cleanup");
    Require(printed.find("aps5-par-") == std::string::npos, "parent short names remain excluded after cleanup");

    auto* const stack = reinterpret_cast<LibreSslStack*>(const_cast<LibreSsl3Stack*>(fixture.info.extensions));
    for (int index = 0; index < stack->num; ++index)
        X509_EXTENSION_free_nid_postfix(stack->data[index]);
    sk_free_nid_postfix(stack);
    fixture.info.extensions = nullptr;

    OBJ_cleanup_nid_postfix();
    ERR_clear_error_nid_postfix();
    Require(liveBlocks == 0, "dynamic extension test releases all guest allocations");
}

void CheckPrintExDecodedExtensionHeading() {
    OBJ_cleanup_nid_postfix();
    OBJ_cleanup_nid_disambig1_nid_postfix();
    ERR_clear_error_nid_postfix();

    const int moduleNid = OBJ_create_nid_disambig1_nid_postfix(
        "1.3.6.1.4.1.99999.1", "aps5-mod-ext", "AnyPS5 Module Extension");
    Require(moduleNid >= 1056, "module OBJ_create assigns dynamic NID for decoded check");
    const int shortOnlyNid = OBJ_create_nid_disambig1_nid_postfix(
        "1.3.6.1.4.1.99999.2", "aps5-mod-short", nullptr);
    Require(shortOnlyNid == moduleNid + 1, "short-name-only OBJ_create assigns next dynamic NID");
    const int namelessNid = OBJ_create_nid_disambig1_nid_postfix(
        "1.3.6.1.4.1.99999.3", nullptr, nullptr);
    Require(namelessNid == shortOnlyNid + 1, "nameless OBJ_create assigns next dynamic NID");

    Certificate fixture = MakeCertificate();
    fixture.Wire();
    fixture.issuerStack.numAlloc = 1;
    fixture.subjectStack.numAlloc = 2;

    const auto attachDecodedExtension = [&](const char* oid, const char* value, const char* label) {
        LibreSsl3X509Extension* const extension = X509V3_EXT_conf_nid_nid_postfix(nullptr, nullptr, 366, value);
        Require(extension != nullptr, label);
        Asn1Object_nid_no_patch* const decoded = OBJ_txt2obj_nid_postfix(oid, 1);
        Require(decoded != nullptr && decoded->nid == 0 && !decoded->shortName && !decoded->longName, label);
        extension->object = reinterpret_cast<const LibreSslAsn1Object*>(decoded);
        Require(X509_add_ext_nid_postfix(&fixture.certificate, extension, -1) == 1, label);
        extension->object = nullptr;
        ASN1_OBJECT_free_nid_postfix(decoded);
        X509_EXTENSION_free_nid_postfix(extension);
    };
    attachDecodedExtension("1.3.6.1.5.5.7.48.1.2", "critical,DER:de:ad:be:ef", "decoded static OCSP Nonce attaches");
    attachDecodedExtension("1.3.6.1.4.1.11129.2.4.2", "DER:6a:6b:6c", "decoded static CT Precertificate SCTs attaches");
    attachDecodedExtension("1.3.6.1.4.1.99999.1", "DER:61:62:63", "decoded registered long-name OID attaches");
    attachDecodedExtension("1.3.6.1.4.1.99999.2", "DER:64:65:66", "decoded registered short-name OID attaches");
    attachDecodedExtension("1.3.6.1.4.1.99999.3", "DER:67:68:69", "decoded registered nameless OID attaches");
    attachDecodedExtension("1.3.6.1.4.1.99999.5", "DER:6d:6e:6f", "decoded unregistered OID attaches");

    constexpr std::uint64_t NoPubkeyFlag = 1ULL << 7;
    Output output;
    printed.clear();
    Require(X509_print_ex_nid_disambig1_nid_postfix(&output.bio, &fixture.certificate, 0, NoPubkeyFlag) == 1,
        "X509_print_ex prints decoded extensions with nid 0");
    const std::string expected = std::string(Header) + VersionLine + SerialLine + Body +
        "        X509v3 extensions:\n"
        "            OCSP Nonce: critical\n"
        "                DEADBEEF\n"
        "            CT Precertificate SCTs: \n"
        "                jkl\n"
        "            AnyPS5 Module Extension: \n"
        "                abc\n"
        "            aps5-mod-short: \n"
        "                def\n"
        "            1.3.6.1.4.1.99999.3: \n"
        "                ghi\n"
        "            1.3.6.1.4.1.99999.5: \n"
        "                mno\n" +
        DumpBlock;
    Require(printed == expected,
        "decoded extension headings print static, module-local, and dotted OIDs for nid 0");

    OBJ_cleanup_nid_disambig1_nid_postfix();

    auto* const stack = reinterpret_cast<LibreSslStack*>(const_cast<LibreSsl3Stack*>(fixture.info.extensions));
    for (int index = 0; index < stack->num; ++index)
        X509_EXTENSION_free_nid_postfix(stack->data[index]);
    sk_free_nid_postfix(stack);
    fixture.info.extensions = nullptr;

    ERR_clear_error_nid_postfix();
    Require(liveBlocks == 0, "decoded extension test releases all guest allocations");
}

}

int main() {
    InitializeHeap();
    CheckPrintedCertificate();
    CheckModuleNameAttribute();
    CheckNegativeControl();
    CheckVersionZeroAndNegativeSerial();
    CheckLongSerial();
    CheckEmptySignature();
    CheckNullArguments();
    CheckFailedWrites();
    CheckPrintExDynamicExtensionHeading();
    CheckPrintExDecodedExtensionHeading();
    Require(liveBlocks == 0, "every guest allocation is released");
    std::printf("X509_print checks passed\n");
    return 0;
}
