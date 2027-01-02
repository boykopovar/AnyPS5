#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/NetworkValueAbi.hpp"
#include "ProgramSdkVersion.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <stdexcept>

using NKWebKit::WebCoreAbi::CredentialBase;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "CredentialBase check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

static StringImpl Make(const char* text) {
    return StringImpl{4, static_cast<unsigned>(std::strlen(text)), text, 4};
}

static void TestDefault() {
    alignas(CredentialBase) unsigned char storage[sizeof(CredentialBase)];
    std::memset(storage, 0xAB, sizeof(storage));
    auto* credential = reinterpret_cast<CredentialBase*>(storage);
    _ZN7WebCore14CredentialBaseC1Ev(credential);
    Require(credential->user.impl && credential->user.impl->length == 0);
    Require(credential->password.impl && credential->password.impl->length == 0);
    Require(_ZNK7WebCore14CredentialBase7isEmptyEv(credential));
    Require(!_ZNK7WebCore14CredentialBase11hasPasswordEv(credential));
    Require(_ZNK7WebCore14CredentialBase11persistenceEv(credential) == 0);
    Require(&_ZNK7WebCore14CredentialBase4userEv(credential) == &credential->user);
    Require(&_ZNK7WebCore14CredentialBase8passwordEv(credential) == &credential->password);

    std::memset(storage, 0xCD, sizeof(storage));
    _ZN7WebCore14CredentialBaseC2Ev(credential);
    Require(credential->user.impl && credential->user.impl->length == 0);
    Require(_ZNK7WebCore14CredentialBase11persistenceEv(credential) == 0);
}

static void TestValues() {
    auto user = Make("alice");
    auto password = Make("secret");
    String userString(&user);
    String passwordString(&password);
    user.refCount = password.refCount = 4;

    alignas(CredentialBase) unsigned char storage[sizeof(CredentialBase)];
    auto* credential = reinterpret_cast<CredentialBase*>(storage);
    _ZN7WebCore14CredentialBaseC1ERKN3WTF6StringES4_NS_21CredentialPersistenceE(credential, &userString, &passwordString, 2);
    Require(credential->user.impl == &user && credential->password.impl == &password);
    Require(user.refCount == 6 && password.refCount == 6);
    Require(!_ZNK7WebCore14CredentialBase7isEmptyEv(credential));
    Require(_ZNK7WebCore14CredentialBase11hasPasswordEv(credential));
    Require(_ZNK7WebCore14CredentialBase11persistenceEv(credential) == 2);

    alignas(CredentialBase) unsigned char otherStorage[sizeof(CredentialBase)];
    auto* other = reinterpret_cast<CredentialBase*>(otherStorage);
    _ZN7WebCore14CredentialBaseC2ERKN3WTF6StringES4_NS_21CredentialPersistenceE(other, &userString, &passwordString, 2);
    Require(_ZN7WebCore14CredentialBase7compareERKNS_10CredentialES3_(credential, other));
    Require(_ZN7WebCore14CredentialBase7compareERKNS_10CredentialES3_(credential, credential));

    other->persistence = NKWebKit::WebCoreAbi::CredentialPersistenceForSession;
    Require(!_ZN7WebCore14CredentialBase7compareERKNS_10CredentialES3_(credential, other));
    other->persistence = NKWebKit::WebCoreAbi::CredentialPersistencePermanent;
    Require(_ZN7WebCore14CredentialBase7compareERKNS_10CredentialES3_(credential, other));

    auto differentText = Make("secreT");
    differentText.refCount = 4;
    other->password.impl = &differentText;
    Require(!_ZN7WebCore14CredentialBase7compareERKNS_10CredentialES3_(credential, other));
    other->password.impl = &password;
    auto differentUser = Make("bob");
    differentUser.refCount = 4;
    other->user.impl = &differentUser;
    Require(!_ZN7WebCore14CredentialBase7compareERKNS_10CredentialES3_(credential, other));
    other->user.impl = &user;
    Require(_ZN7WebCore14CredentialBase7compareERKNS_10CredentialES3_(credential, other));
}

static void TestEmptyNormalization() {
    String nullString;
    auto onlyUser = Make("carol");
    String userString(&onlyUser);
    onlyUser.refCount = 4;

    alignas(CredentialBase) unsigned char storage[sizeof(CredentialBase)];
    auto* credential = reinterpret_cast<CredentialBase*>(storage);
    _ZN7WebCore14CredentialBaseC1ERKN3WTF6StringES4_NS_21CredentialPersistenceE(credential, &userString, &nullString, 1);
    Require(credential->password.impl && credential->password.impl->length == 0);
    Require(!_ZNK7WebCore14CredentialBase7isEmptyEv(credential));
    Require(!_ZNK7WebCore14CredentialBase11hasPasswordEv(credential));

    alignas(CredentialBase) unsigned char emptyStorage[sizeof(CredentialBase)];
    auto* empty = reinterpret_cast<CredentialBase*>(emptyStorage);
    _ZN7WebCore14CredentialBaseC1ERKN3WTF6StringES4_NS_21CredentialPersistenceE(empty, &nullString, &nullString, 1);
    Require(empty->user.impl && empty->user.impl->length == 0);
    Require(_ZNK7WebCore14CredentialBase7isEmptyEv(empty));
    Require(!_ZN7WebCore14CredentialBase7compareERKNS_10CredentialES3_(credential, empty));

    alignas(CredentialBase) unsigned char defaultStorage[sizeof(CredentialBase)];
    auto* fresh = reinterpret_cast<CredentialBase*>(defaultStorage);
    _ZN7WebCore14CredentialBaseC1Ev(fresh);
    Require(!_ZN7WebCore14CredentialBase7compareERKNS_10CredentialES3_(fresh, empty));
    empty->persistence = NKWebKit::WebCoreAbi::CredentialPersistenceNone;
    Require(_ZN7WebCore14CredentialBase7compareERKNS_10CredentialES3_(fresh, empty));
}

static bool Same(const NKWebKit::NetworkAbi::CredentialSdk400& a, const NKWebKit::NetworkAbi::CredentialSdk400& b) {
    const auto* left = reinterpret_cast<const CredentialBase*>(&a);
    const auto* right = reinterpret_cast<const CredentialBase*>(&b);
    const bool same = _ZN7WebCore14CredentialBase7compareERKNS_10CredentialES3_(left, right);
    Require(same == _ZN7WebCore14CredentialBase7compareERKNS_10CredentialES3_(right, left));
    return same;
}

static void TestCertificate() {
    using namespace NKWebKit::NetworkAbi;
    const auto forEachProgram = [](const CredentialSdk400& a, const CredentialSdk400& b, bool sameForSdk400) {
        for (const std::uint32_t sdk : {0x04000000u, 0x05500000u}) {
            ProgramSdkVersion::Set(sdk);
            Require(Same(a, b) == sameForSdk400);
        }
        for (const std::uint32_t sdk : {0x03000000u, 0x03ffffffu, 0x06000000u, 0x08600000u, 0x09000000u, 0u}) {
            ProgramSdkVersion::Set(sdk);
            Require(Same(a, b));
        }
    };
    std::uint8_t firstBytes[] = {1, 2, 3};
    std::uint8_t secondBytes[] = {4, 5};
    std::uint8_t otherBytes[] = {4, 6};
    struct Fixture {
        LegacyCertificate chain[2];
        CredentialSdk400 credential;

        ~Fixture() {
            auto& info = credential.certificateInfo.value;
            info.certificateChain.buffer = nullptr;
            info.certificateChain.capacity = info.certificateChain.size = 0;
            for (auto* bytes : {&chain[0], &chain[1], &info.privateKey}) {
                bytes->buffer = nullptr;
                bytes->capacity = bytes->size = 0;
            }
            info.privateKeyPassword.impl = nullptr;
        }
        void Fill(std::uint8_t* first, std::uint8_t* second, StringImpl* password) {
            const auto set = [](LegacyCertificate& bytes, std::uint8_t* data, unsigned size) {
                bytes.buffer = data;
                bytes.capacity = bytes.size = size;
            };
            set(chain[0], first, 3);
            set(chain[1], second, 2);
            credential.certificateInfo.EmplaceEmpty();
            auto& info = credential.certificateInfo.value;
            info.verificationError = 7;
            info.certificateChain.buffer = chain;
            info.certificateChain.capacity = info.certificateChain.size = 2;
            set(info.privateKey, second, 2);
            info.privateKeyPassword.impl = password;
        }
    };
    auto password = Make("key");
    auto samePassword = Make("key");
    auto otherPassword = Make("kex");
    CredentialSdk400 plain;
    Fixture a;
    Fixture b;
    a.Fill(firstBytes, secondBytes, &password);
    forEachProgram(plain, plain, true);
    forEachProgram(plain, a.credential, false);
    CredentialSdk400 withEmptyCertificate;
    withEmptyCertificate.certificateInfo.EmplaceEmpty();
    std::memset(static_cast<void*>(&plain.certificateInfo.value), 0, sizeof(plain.certificateInfo.value));
    forEachProgram(plain, withEmptyCertificate, false);
    forEachProgram(a.credential, a.credential, true);

    b.Fill(firstBytes, secondBytes, &samePassword);
    auto& info = b.credential.certificateInfo.value;
    forEachProgram(a.credential, b.credential, true);
    info.verificationErrorDescription.impl = &otherPassword;
    forEachProgram(a.credential, b.credential, true);
    info.verificationErrorDescription.impl = nullptr;
    info.verificationError = 8;
    forEachProgram(a.credential, b.credential, false);
    info.verificationError = 7;
    info.certificateChain.size = 1;
    forEachProgram(a.credential, b.credential, false);
    info.certificateChain.size = 2;
    b.chain[1].buffer = otherBytes;
    forEachProgram(a.credential, b.credential, false);
    b.chain[1].buffer = secondBytes;
    b.chain[0].size = 2;
    forEachProgram(a.credential, b.credential, false);
    b.chain[0].size = 3;
    info.privateKey.buffer = otherBytes;
    forEachProgram(a.credential, b.credential, false);
    info.privateKey.buffer = secondBytes;
    info.privateKey.size = 1;
    forEachProgram(a.credential, b.credential, false);
    info.privateKey.size = 2;
    info.privateKeyPassword.impl = &otherPassword;
    forEachProgram(a.credential, b.credential, false);
    info.privateKeyPassword.impl = nullptr;
    forEachProgram(a.credential, b.credential, false);
    info.privateKeyPassword.impl = &samePassword;
    forEachProgram(a.credential, b.credential, true);

    b.credential.base.persistence = NKWebKit::WebCoreAbi::CredentialPersistencePermanent;
    for (const std::uint32_t sdk : {0x03000000u, 0x05500000u, 0x08600000u}) {
        ProgramSdkVersion::Set(sdk);
        Require(!Same(a.credential, b.credential));
    }
    info.certificateChain.capacity = 1;
    b.credential.base.persistence = NKWebKit::WebCoreAbi::CredentialPersistenceNone;
    ProgramSdkVersion::Set(0x05500000);
    bool threw = false;
    try {
        Same(a.credential, b.credential);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
    ProgramSdkVersion::Set(0);
}

static void TestNull() {
    bool threw = false;
    try {
        _ZNK7WebCore14CredentialBase4userEv(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    alignas(CredentialBase) unsigned char storage[sizeof(CredentialBase)];
    auto* credential = reinterpret_cast<CredentialBase*>(storage);
    threw = false;
    try {
        _ZN7WebCore14CredentialBaseC1ERKN3WTF6StringES4_NS_21CredentialPersistenceE(credential, nullptr, nullptr, 0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);

    threw = false;
    try {
        _ZN7WebCore14CredentialBaseC1Ev(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

int main() {
    ProgramSdkVersion::Set(0);
    TestDefault();
    TestValues();
    TestEmptyNormalization();
    TestCertificate();
    TestNull();
    return 0;
}
