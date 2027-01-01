#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libSceLibreSsl3/include/Objects.hpp"
#include "prx/libSceLibreSsl/include/ObjectTable.hpp"

#include <string>

namespace {

bool ModuleNeedsData(const LibreSslAsn1Object* object) {
    return object && (object->nid == 0 || object->nid >= LibreSsl3::ObjectCount);
}

bool ModuleShortName(const LibreSslAsn1Object* object, std::string& output) {
    return LibreSsl3::CopyObjectShortName(object, output);
}

int ModuleText(char* buffer, int length, const LibreSslAsn1Object* object) {
    return OBJ_obj2txt_nid_postfix(buffer, length, reinterpret_cast<const Asn1Object_nid_no_patch*>(object), 0);
}

constexpr LibreSslObjectNaming ModuleNaming{&ModuleNeedsData, &ModuleShortName, &ModuleText};

} // namespace

extern "C" char* APS5_VABI X509_NAME_oneline_nid_disambig1_nid_postfix(const void* name, char* buffer, int length) {
    return LibreSslX509NameOneline_nid_no_patch(name, buffer, length, &ModuleNaming);
}
