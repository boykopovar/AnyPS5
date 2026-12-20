#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libSceLibreSsl3/include/Objects.hpp"
#include "prx/libSceLibreSsl/include/ObjectTable.hpp"

#include <stdexcept>

namespace {

int ModuleNid(const LibreSslAsn1Object* object) {
    try {
        return LibreSsl3::ObjectNid(object);
    } catch (const std::overflow_error&) {
        return 0;
    }
}

const char* ModuleShortName(int nid) {
    const LibreSslAsn1Object* object = LibreSsl3::ObjectByNid(nid);
    return object ? object->shortName : nullptr;
}

int ModuleText(char* buffer, int length, const LibreSslAsn1Object* object) {
    return OBJ_obj2txt_nid_postfix(buffer, length, reinterpret_cast<const Asn1Object_nid_no_patch*>(object), 0);
}

constexpr LibreSslObjectNaming ModuleNaming{&ModuleNid, &ModuleShortName, &ModuleText};

} // namespace

extern "C" char* APS5_VABI X509_NAME_oneline_nid_disambig1_nid_postfix(const void* name, char* buffer, int length) {
    return LibreSslX509NameOneline_nid_no_patch(name, buffer, length, &ModuleNaming);
}
