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
    int onlyUser;
    int onlyCa;
    Asn1String* onlySomeReasons;
    int indirectCrl;
    int onlyAttributes;
};

static_assert(sizeof(IssuingDistPoint) == 32 && offsetof(IssuingDistPoint, onlyCa) == 12 &&
    offsetof(IssuingDistPoint, onlySomeReasons) == 16 && offsetof(IssuingDistPoint, indirectCrl) == 24 &&
    offsetof(IssuingDistPoint, onlyAttributes) == 28);

} // namespace LibreSsl3::Private

void LibreSsl3FreeIssuingDistPoint_nid_no_patch(LibreSsl3::Private::IssuingDistPoint* point);
