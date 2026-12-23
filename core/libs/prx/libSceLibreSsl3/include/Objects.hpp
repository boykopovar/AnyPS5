#pragma once

#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"
#include <string>
#include <string_view>
#include <vector>

namespace LibreSsl3 {

inline constexpr int ObjectCount = 1056;

const LibreSslAsn1Object& ObjectAt(int nid);
const LibreSslAsn1Object* ObjectByNid(int nid);
Asn1Object_nid_no_patch* ObjectFromText(const char* text, int noName);
bool EncodeRegisteredObjectText(std::string_view text, std::vector<unsigned char>& content);
int ObjectNid(const LibreSslAsn1Object* object);
int ShortNameNid(const char* name);
int LongNameNid(const char* name);
bool CopyRegisteredObjectEncoding(std::string_view name, bool longName, std::vector<unsigned char>& output);
bool CopyObjectName(const LibreSslAsn1Object* object, std::string& output);
bool CopyObjectShortName(const LibreSslAsn1Object* object, std::string& output);
Asn1Object_nid_no_patch* DuplicateRegisteredObject(int nid);
int CompareObjects(const LibreSslAsn1Object* first, const LibreSslAsn1Object* second);

inline constexpr bool IsNamedCurve(int nid) {
    return (nid >= 409 && nid <= 415) || (nid >= 704 && nid <= 716) || (nid >= 739 && nid <= 742) || nid == 745 ||
        (nid >= 922 && nid <= 936);
}

} // namespace LibreSsl3
