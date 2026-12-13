#pragma once

#include "SceTypes.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include <cstddef>
#include <cstdint>

extern "C" {

void APS5_VABI _ZNSt10moneypunctIcLb0EEC1EPKcm_nid_postfix(GuestLocale::MpunctFacet<char>* self, const char* name, std::size_t refs);
void APS5_VABI _ZNSt10moneypunctIcLb0EEC1ERKSt8_Locinfomb_nid_postfix(GuestLocale::MpunctFacet<char>* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t refs, bool isDefault);
void APS5_VABI _ZNSt10moneypunctIcLb0EEC1Em_nid_postfix(GuestLocale::MpunctFacet<char>* self, std::size_t refs);
void APS5_VABI _ZNSt10moneypunctIcLb0EEC2EPKcm_nid_postfix(GuestLocale::MpunctFacet<char>* self, const char* name, std::size_t refs);
void APS5_VABI _ZNSt10moneypunctIcLb0EEC2ERKSt8_Locinfomb_nid_postfix(GuestLocale::MpunctFacet<char>* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t refs, bool isDefault);
void APS5_VABI _ZNSt10moneypunctIcLb0EEC2Em_nid_postfix(GuestLocale::MpunctFacet<char>* self, std::size_t refs);
void APS5_VABI _ZNSt10moneypunctIcLb0EED0Ev_nid_postfix(GuestLocale::MpunctFacet<char>* self);
void APS5_VABI _ZNSt10moneypunctIcLb0EED1Ev_nid_postfix(GuestLocale::MpunctFacet<char>* self);
void APS5_VABI _ZNSt10moneypunctIcLb0EED2Ev_nid_postfix(GuestLocale::MpunctFacet<char>* self);

void APS5_VABI _ZNSt10moneypunctIcLb1EEC1EPKcm_nid_postfix(GuestLocale::MpunctFacet<char>* self, const char* name, std::size_t refs);
void APS5_VABI _ZNSt10moneypunctIcLb1EEC1ERKSt8_Locinfomb_nid_postfix(GuestLocale::MpunctFacet<char>* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t refs, bool isDefault);
void APS5_VABI _ZNSt10moneypunctIcLb1EEC1Em_nid_postfix(GuestLocale::MpunctFacet<char>* self, std::size_t refs);
void APS5_VABI _ZNSt10moneypunctIcLb1EEC2EPKcm_nid_postfix(GuestLocale::MpunctFacet<char>* self, const char* name, std::size_t refs);
void APS5_VABI _ZNSt10moneypunctIcLb1EEC2ERKSt8_Locinfomb_nid_postfix(GuestLocale::MpunctFacet<char>* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t refs, bool isDefault);
void APS5_VABI _ZNSt10moneypunctIcLb1EEC2Em_nid_postfix(GuestLocale::MpunctFacet<char>* self, std::size_t refs);
void APS5_VABI _ZNSt10moneypunctIcLb1EED0Ev_nid_postfix(GuestLocale::MpunctFacet<char>* self);
void APS5_VABI _ZNSt10moneypunctIcLb1EED1Ev_nid_postfix(GuestLocale::MpunctFacet<char>* self);
void APS5_VABI _ZNSt10moneypunctIcLb1EED2Ev_nid_postfix(GuestLocale::MpunctFacet<char>* self);

void APS5_VABI _ZNSt10moneypunctIwLb0EEC1EPKcm_nid_postfix(GuestLocale::MpunctFacet<std::uint16_t>* self, const char* name, std::size_t refs);
void APS5_VABI _ZNSt10moneypunctIwLb0EEC1ERKSt8_Locinfomb_nid_postfix(GuestLocale::MpunctFacet<std::uint16_t>* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t refs, bool isDefault);
void APS5_VABI _ZNSt10moneypunctIwLb0EEC1Em_nid_postfix(GuestLocale::MpunctFacet<std::uint16_t>* self, std::size_t refs);

void APS5_VABI _ZNSt10moneypunctIwLb1EEC2ERKSt8_Locinfomb_nid_postfix(GuestLocale::MpunctFacet<std::uint16_t>* self, const GuestLocale::LocinfoStorage* locinfo, std::size_t refs, bool isDefault);
void APS5_VABI _ZNSt10moneypunctIwLb1EED0Ev_nid_postfix(GuestLocale::MpunctFacet<std::uint16_t>* self);

void APS5_VABI _ZNSt7_MpunctIcEC2Emb_nid_postfix(GuestLocale::MpunctFacet<char>* self, std::size_t refs, bool international);
void APS5_VABI _ZNSt7_MpunctIcED0Ev_nid_postfix(GuestLocale::MpunctFacet<char>* self);

void APS5_VABI _ZNSt7_MpunctIwEC2Emb_nid_postfix(GuestLocale::MpunctFacet<std::uint16_t>* self, std::size_t refs, bool international);
void APS5_VABI _ZNSt7_MpunctIwED0Ev_nid_postfix(GuestLocale::MpunctFacet<std::uint16_t>* self);

}
