#pragma once

#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"

#include <cstddef>

namespace LibreSsl3::Private {

struct AccessDescription {
    Asn1Object_nid_no_patch* method;
    LibreSslGeneralName* location;
};

static_assert(sizeof(AccessDescription) == 16 && offsetof(AccessDescription, location) == 8);

struct DistPointName {
    int type;
    union {
        LibreSslStack* fullname;
        LibreSslStack* relativename;
    } name;
    LibreSslX509Name* dpname;
};

static_assert(sizeof(DistPointName) == 24 && offsetof(DistPointName, name) == 8 && offsetof(DistPointName, dpname) == 16);

struct DistPoint {
    DistPointName* distpoint;
    Asn1String* reasons;
    LibreSslStack* crlIssuer;
    int dpReasons;
};

static_assert(sizeof(DistPoint) == 32 && offsetof(DistPoint, reasons) == 8 && offsetof(DistPoint, crlIssuer) == 16 &&
    offsetof(DistPoint, dpReasons) == 24);

struct IssuingDistPoint {
    DistPointName* distpoint;
    int onlyuser;
    int onlyCA;
    Asn1String* onlysomereasons;
    int indirectCRL;
    int onlyattr;
};

static_assert(sizeof(IssuingDistPoint) == 32 && offsetof(IssuingDistPoint, onlyuser) == 8 &&
    offsetof(IssuingDistPoint, onlyCA) == 12 && offsetof(IssuingDistPoint, onlysomereasons) == 16 &&
    offsetof(IssuingDistPoint, indirectCRL) == 24 && offsetof(IssuingDistPoint, onlyattr) == 28);

void FreeIssuingDistPoint(void* value);

} // namespace LibreSsl3::Private
