#ifndef CORE_LIBS_PRX_LIBSCELIBRESSL_INCLUDE_OCSPRESPONSE_HPP
#define CORE_LIBS_PRX_LIBSCELIBRESSL_INCLUDE_OCSPRESPONSE_HPP

#include "prx/libSceLibreSsl/include/Api.hpp"
#include <cstddef>
#include <cstdint>

extern "C" {

void LibreSslWipe_nid_no_patch(void* pointer, std::size_t size);
void LibreSslAsn1StringFree_nid_no_patch(Asn1String* string);
void LibreSslAsn1ObjectFree_nid_no_patch(LibreSslAsn1Object* object);
void LibreSslAsn1TypeFree_nid_no_patch(void* type);
void LibreSslX509NameFree_nid_no_patch(void* name);
void LibreSslOcspResponseBytesFree_nid_no_patch(LibreSslOcspResponseBytes* bytes);

}

LibreSslStack* LibreSslStackNew_nid_no_patch();
bool LibreSslStackPush_nid_no_patch(LibreSslStack* stack, void* element);

enum class LibreSslExtensionValue {
    GeneralizedTime,
    Null,
    Object,
    CrlId,
    BitString,
    OctetString,
    IA5String,
    Integer,
    Enumerated,
    BasicConstraints,
    AuthorityKeyId,
    GeneralNames,
    ExtendedKeyUsage,
    CertificatePolicies,
    CrlDistributionPoints,
    IssuingDistributionPoint,
    AuthorityInfoAccess,
    PrivateKeyUsagePeriod,
    Sxnet,
    PolicyConstraints,
    PolicyMappings,
    NameConstraints,
    ProxyCertInfo,
    ServiceLocator,
};

struct LibreSslOcspCrlId {
    Asn1String* crlUrl;
    Asn1String* crlNum;
    Asn1String* crlTime;
};

struct LibreSslBasicConstraints {
    int ca;
    Asn1String* pathLength;
};

struct LibreSslAuthorityKeyId {
    Asn1String* keyId;
    LibreSslStack* issuer;
    Asn1String* serial;
};

struct LibreSslNoticeReference {
    Asn1String* organization;
    LibreSslStack* numbers;
};

struct LibreSslUserNotice {
    LibreSslNoticeReference* reference;
    Asn1String* explicitText;
};

struct LibreSslPolicyQualifier {
    LibreSslAsn1Object* qualifierId;
    void* value;
};

struct LibreSslPolicyInfo {
    LibreSslAsn1Object* policyId;
    LibreSslStack* qualifiers;
};

struct LibreSslDistributionPointName {
    int type;
    LibreSslStack* name;
    LibreSslX509Name* dpName;
};

struct LibreSslDistributionPoint {
    LibreSslDistributionPointName* name;
    Asn1String* reasons;
    LibreSslStack* crlIssuer;
    int reasonFlags;
};

struct LibreSslIssuingDistributionPoint {
    LibreSslDistributionPointName* name;
    int onlyUser;
    int onlyCa;
    Asn1String* onlySomeReasons;
    int indirectCrl;
    int onlyAttributes;
};

struct LibreSslAccessDescription {
    LibreSslAsn1Object* method;
    LibreSslGeneralName* location;
};

struct LibreSslPrivateKeyUsagePeriod {
    Asn1String* notBefore;
    Asn1String* notAfter;
};

struct LibreSslSxnetId {
    Asn1String* zone;
    Asn1String* user;
};

struct LibreSslSxnet {
    Asn1String* version;
    LibreSslStack* ids;
};

struct LibreSslPolicyConstraints {
    Asn1String* requireExplicitPolicy;
    Asn1String* inhibitPolicyMapping;
};

struct LibreSslPolicyMapping {
    LibreSslAsn1Object* issuerDomainPolicy;
    LibreSslAsn1Object* subjectDomainPolicy;
};

struct LibreSslGeneralSubtree {
    LibreSslGeneralName* base;
    Asn1String* minimum;
    Asn1String* maximum;
};

struct LibreSslNameConstraints {
    LibreSslStack* permitted;
    LibreSslStack* excluded;
};

struct LibreSslProxyPolicy {
    LibreSslAsn1Object* language;
    Asn1String* policy;
};

struct LibreSslProxyCertInfo {
    Asn1String* pathLength;
    LibreSslProxyPolicy* policy;
};

struct LibreSslServiceLocator {
    LibreSslX509Name* issuer;
    LibreSslStack* locator;
};

void* LibreSslExtensionValueDecode_nid_no_patch(LibreSslExtensionValue type, const unsigned char* data, std::int64_t length);
void LibreSslExtensionValueFree_nid_no_patch(LibreSslExtensionValue type, void* value);

#endif
