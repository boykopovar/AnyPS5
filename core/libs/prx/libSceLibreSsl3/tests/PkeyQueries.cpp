#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void* APS5_VABI HeapAllocate(std::size_t size) { return std::malloc(size == 0 ? 1 : size); }
void APS5_VABI HeapRelease(void* pointer) { std::free(pointer); }
void* APS5_VABI HeapCallocate(std::size_t count, std::size_t size) { return std::calloc(count == 0 ? 1 : count, size == 0 ? 1 : size); }
void* APS5_VABI HeapReallocate(void* pointer, std::size_t size) { return std::realloc(pointer, size == 0 ? 1 : size); }
void* APS5_VABI UnexpectedAlign(std::size_t, std::size_t) { std::abort(); }
void* APS5_VABI UnexpectedRealign(void*, std::size_t, std::size_t) { std::abort(); }
int APS5_VABI UnexpectedPosixAlign(void**, std::size_t, std::size_t) { std::abort(); }

using MethodBytes = std::array<unsigned char, 184>;

int checks = 0;
int cases = 0;
int queryCalls = 0;
int parameterCalls = 0;
int publicCalls = 0;
int queryResult = 0;
int parameterResult = 0;
int publicResult = 0;
const LibreSsl3EvpPkey* expectedFirst;
const LibreSsl3EvpPkey* expectedSecond;
const void* replacementMethod;

void Require(bool condition, const char* message) {
    ++checks;
    if (!condition) {
        std::fprintf(stderr, "%s\n", message);
        std::abort();
    }
}

template<class TCallback>
void SetCallback(MethodBytes& method, std::size_t offset, TCallback callback) {
    std::memcpy(method.data() + offset, &callback, sizeof(callback));
}

int APS5_VABI Query(const LibreSsl3EvpPkey* key) {
    Require(key == expectedFirst, "query key identity");
    ++queryCalls;
    return queryResult;
}

int APS5_VABI CompareParameters(const LibreSsl3EvpPkey* first, const LibreSsl3EvpPkey* second) {
    Require(first == expectedFirst && second == expectedSecond, "parameter operands");
    ++parameterCalls;
    if (replacementMethod)
        const_cast<LibreSsl3EvpPkey*>(first)->method = replacementMethod;
    return parameterResult;
}

int APS5_VABI ComparePublic(const LibreSsl3EvpPkey* first, const LibreSsl3EvpPkey* second) {
    Require(first == expectedFirst && second == expectedSecond, "public operands");
    ++publicCalls;
    return publicResult;
}

int APS5_VABI WrongQuery(const LibreSsl3EvpPkey*) {
    Require(false, "query dispatched neighboring callback");
    return 0;
}

int APS5_VABI WrongComparison(const LibreSsl3EvpPkey*, const LibreSsl3EvpPkey*) {
    Require(false, "comparison dispatched neighboring callback");
    return 0;
}

int APS5_VABI ThrowQuery(const LibreSsl3EvpPkey*) {
    throw std::runtime_error("query callback failure");
}

int APS5_VABI ThrowComparison(const LibreSsl3EvpPkey*, const LibreSsl3EvpPkey*) {
    throw std::runtime_error("comparison callback failure");
}

template<class TException, class TAction>
void RequireThrows(TAction action) {
    bool caught = false;
    try {
        action();
    } catch (const TException&) {
        caught = true;
    }
    Require(caught, "required exception missing");
}

template<class TObject>
auto Snapshot(const TObject& object) {
    std::array<unsigned char, sizeof(TObject)> bytes;
    std::memcpy(bytes.data(), &object, bytes.size());
    return bytes;
}

constexpr std::array Results{std::numeric_limits<int>::min(), -7, -2, -1, 0, 1, 2, 128, 256, 4096, std::numeric_limits<int>::max()};

void CheckQueries() {
    Require(EVP_PKEY_size_nid_postfix(nullptr) == 0, "null key size");
    Require(EVP_PKEY_security_bits_nid_postfix(nullptr) == 0, "null key security bits");
    std::array<unsigned char, 32> payload{};
    LibreSsl3EvpPkey key{6, 17, nullptr, payload.data(), -3};
    const auto original = Snapshot(key);
    Require(EVP_PKEY_size_nid_postfix(&key) == 0, "missing size method");
    Require(EVP_PKEY_security_bits_nid_postfix(&key) == -2, "missing security method");
    Require(Snapshot(key) == original, "missing-method queries mutated key");
    MethodBytes method;
    method.fill(0xa5);
    for (std::size_t offset : {88, 104, 120})
        SetCallback(method, offset, WrongQuery);
    key.method = method.data();
    expectedFirst = &key;
    for (int mask = 0; mask != 4; ++mask) {
        SetCallback(method, 96, (mask & 1) ? Query : nullptr);
        SetCallback(method, 112, (mask & 2) ? Query : nullptr);
        for (int result : Results) {
            ++cases;
            queryResult = result;
            const auto before = Snapshot(key);
            const auto methodBefore = method;
            const auto payloadBefore = payload;
            int calls = queryCalls;
            Require(EVP_PKEY_size_nid_postfix(&key) == ((mask & 1) ? result : 0), "size callback result");
            Require(queryCalls == calls + ((mask & 1) != 0), "size callback count");
            calls = queryCalls;
            Require(EVP_PKEY_security_bits_nid_postfix(&key) == ((mask & 2) ? result : -2), "security callback result");
            Require(queryCalls == calls + ((mask & 2) != 0), "security callback count");
            Require(Snapshot(key) == before && method == methodBefore && payload == payloadBefore, "query mutated input");
        }
    }
    SetCallback(method, 96, ThrowQuery);
    SetCallback(method, 112, ThrowQuery);
    RequireThrows<std::runtime_error>([&] { EVP_PKEY_size_nid_postfix(&key); });
    RequireThrows<std::runtime_error>([&] { EVP_PKEY_security_bits_nid_postfix(&key); });
}

void CheckComparison() {
    std::array<unsigned char, 32> firstPayload{};
    std::array<unsigned char, 32> secondPayload{};
    MethodBytes method;
    method.fill(0x5a);
    for (std::size_t offset : {48, 64, 152, 168})
        SetCallback(method, offset, WrongComparison);
    LibreSsl3EvpPkey first{6, 41, method.data(), firstPayload.data(), 1};
    LibreSsl3EvpPkey second{6, 73, nullptr, secondPayload.data(), 0};
    expectedFirst = &first;
    expectedSecond = &second;
    RequireThrows<std::invalid_argument>([&] { EVP_PKEY_cmp_nid_postfix(nullptr, &second); });
    RequireThrows<std::invalid_argument>([&] { EVP_PKEY_cmp_nid_postfix(&first, nullptr); });
    RequireThrows<std::invalid_argument>([&] { EVP_PKEY_cmp_nid_postfix(nullptr, nullptr); });
    for (int mask = 0; mask != 16; ++mask) {
        first.type = (mask & 1) ? 6 : 912;
        first.method = (mask & 2) ? method.data() : nullptr;
        SetCallback(method, 160, (mask & 4) ? CompareParameters : nullptr);
        SetCallback(method, 56, (mask & 8) ? ComparePublic : nullptr);
        for (int parameters : Results) {
            for (int publicKey : Results) {
                ++cases;
                parameterResult = parameters;
                publicResult = publicKey;
                const auto firstBefore = Snapshot(first);
                const auto secondBefore = Snapshot(second);
                const auto methodBefore = method;
                const auto payloadBefore = firstPayload;
                const auto otherPayloadBefore = secondPayload;
                const int parameterBefore = parameterCalls;
                const int publicBefore = publicCalls;
                const bool invokesParameters = (mask & 7) == 7;
                const bool invokesPublic = (mask & 11) == 11 && (!invokesParameters || parameters > 0);
                int expected = -2;
                if (!(mask & 1)) expected = -1;
                else if (invokesParameters && parameters <= 0) expected = parameters;
                else if (invokesPublic) expected = publicKey;
                Require(EVP_PKEY_cmp_nid_postfix(&first, &second) == expected, "comparison result");
                Require(parameterCalls == parameterBefore + invokesParameters, "parameter dispatch count");
                Require(publicCalls == publicBefore + invokesPublic, "public dispatch count");
                Require(Snapshot(first) == firstBefore && Snapshot(second) == secondBefore, "comparison mutated keys");
                Require(method == methodBefore && firstPayload == payloadBefore && secondPayload == otherPayloadBefore, "comparison mutated methods or payloads");
            }
        }
    }
    first.type = second.type;
    first.method = method.data();
    SetCallback(method, 160, ThrowComparison);
    const int calls = publicCalls;
    RequireThrows<std::runtime_error>([&] { EVP_PKEY_cmp_nid_postfix(&first, &second); });
    Require(publicCalls == calls, "public comparison after parameter exception");
    SetCallback(method, 160, static_cast<decltype(&CompareParameters)>(nullptr));
    SetCallback(method, 56, ThrowComparison);
    RequireThrows<std::runtime_error>([&] { EVP_PKEY_cmp_nid_postfix(&first, &second); });
    SetCallback(method, 56, ComparePublic);
    expectedSecond = &first;
    publicResult = -17;
    Require(EVP_PKEY_cmp_nid_postfix(&first, &first) == -17, "self comparison must dispatch");
    expectedSecond = &second;
    MethodBytes nextMethod{};
    SetCallback(nextMethod, 56, ComparePublic);
    SetCallback(method, 56, WrongComparison);
    SetCallback(method, 160, CompareParameters);
    parameterResult = 1;
    publicResult = 29;
    replacementMethod = nextMethod.data();
    Require(EVP_PKEY_cmp_nid_postfix(&first, &second) == 29, "public method refresh after parameter callback");
    replacementMethod = nullptr;
}

template<class TAction>
void Rejects(TAction action, const char* message) {
    errno = EINVAL;
    bool rejected = false;
    try {
        action();
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    Require(rejected && errno == EINVAL, message);
}

std::vector<unsigned char> FromHex(const char* text) {
    const auto nibble = [](char c) {
        return static_cast<unsigned char>(c >= 'a' ? c - 'a' + 10 : c >= 'A' ? c - 'A' + 10 : c - '0');
    };
    std::vector<unsigned char> bytes;
    for (std::size_t i = 0; text[i] != 0; i += 2)
        bytes.push_back(static_cast<unsigned char>((nibble(text[i]) << 4) | nibble(text[i + 1])));
    return bytes;
}

void CheckEcQueries() {
    struct Vector { const char* spki; int bits; int security; int size; };
    for (const Vector& vector : {
             Vector {"304e301006072a8648ce3d020106052b81040021033a0004b70e0cbd6bb4bf7f321390b94a03c1d356c21122343280d6115c1d21bd376388b5f723fb4c22dfe6cd4375a05a07476444d5819985007e34", 224, 112, 64},
             Vector {"3059301306072a8648ce3d020106082a8648ce3d030107034200042e5af3d5f0aa64e34ea5379e970d618dbaf910fb101fa1b087340df7c9b046a4649333ae32cba4b12aedaecef6a450ec6f2c6807b7c20a497bec0d55a6075410", 256, 128, 72},
             Vector {"30819b301006072a8648ce3d020106052b81040023038186000400c6858e06b70404e9cd9e3ecb662395b4429c648139053fb521f828af606b4d3dbaa14b5e77efe75928fe1dc127a2ffa8de3348b3c1856a429bf97e7e31c2e5bd66011839296a789a3bc0045c8a5fb42c7d1bd998f54449579b446817afbd17273e662c97ee72995ef42640c550b9013fad0761353c7086a272c24088be94769fd16650", 521, 256, 141},
        }) {
        const std::vector<unsigned char> spki = FromHex(vector.spki);
        const unsigned char* cursor = spki.data();
        LibreSsl3EvpPkey* key = d2i_PUBKEY_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(spki.size()));
        Require(key != nullptr && cursor == spki.data() + spki.size(), "EC public key decode");
        Require(key->type == 408 && key->method == nullptr, "EC public key has no ASN.1 method");
        Require(EVP_PKEY_size_nid_postfix(key) == vector.size, "EC key size");
        Require(EVP_PKEY_bits_nid_postfix(key) == vector.bits, "EC key bits");
        Require(EVP_PKEY_security_bits_nid_postfix(key) == vector.security, "EC security bits");
        EVP_PKEY_free_nid_disambig1_nid_postfix(key);
    }
    LibreSsl3EcKey unreadableEc{};
    unreadableEc.group = reinterpret_cast<void*>(std::uintptr_t{0x10});
    LibreSsl3EvpPkey unreadableKey{408, 1, nullptr, &unreadableEc, 0};
    Rejects([&] { EVP_PKEY_size_nid_postfix(&unreadableKey); }, "unreadable EC group size");
    Rejects([&] { EVP_PKEY_bits_nid_postfix(&unreadableKey); }, "unreadable EC group bits");
    Rejects([&] { EVP_PKEY_security_bits_nid_postfix(&unreadableKey); }, "unreadable EC group security bits");
    int dummyCmac = 0;
    LibreSsl3EvpPkey* cmacKey = EVP_PKEY_new_nid_disambig1_nid_postfix();
    Require(cmacKey != nullptr, "CMAC pkey allocation");
    Require(EVP_PKEY_assign_nid_postfix(cmacKey, 894, &dummyCmac) == 1, "CMAC assign");
    Require(EVP_PKEY_size_nid_postfix(cmacKey) == 32, "CMAC key size");
    cmacKey->key = nullptr;
    EVP_PKEY_free_nid_disambig1_nid_postfix(cmacKey);
}

void CheckGuestPointers() {
    const auto* const unmappedKey = reinterpret_cast<const LibreSsl3EvpPkey*>(std::uintptr_t{0x10});
    LibreSsl3EvpPkey key{};
    key.type = 6;
    Rejects([&] { EVP_PKEY_size_nid_postfix(unmappedKey); }, "size of an unmapped key did not reject");
    Rejects([&] { EVP_PKEY_security_bits_nid_postfix(unmappedKey); }, "security bits of an unmapped key did not reject");
    Rejects([&] { EVP_PKEY_cmp_nid_postfix(unmappedKey, &key); }, "comparison with an unmapped first key did not reject");
    Rejects([&] { EVP_PKEY_cmp_nid_postfix(&key, unmappedKey); }, "comparison with an unmapped second key did not reject");
    key.method = reinterpret_cast<const void*>(std::uintptr_t{0x10});
    const auto before = Snapshot(key);
    Rejects([&] { EVP_PKEY_size_nid_postfix(&key); }, "size through an unmapped method did not reject");
    Rejects([&] { EVP_PKEY_security_bits_nid_postfix(&key); }, "security bits through an unmapped method did not reject");
    Rejects([&] { EVP_PKEY_cmp_nid_postfix(&key, &key); }, "comparison through an unmapped method did not reject");
    Require(Snapshot(key) == before, "rejected query mutated the key");
}

} // namespace

int main() {
    std::array<void*, 10> heapApi{
        reinterpret_cast<void*>(HeapAllocate), reinterpret_cast<void*>(HeapRelease),
        reinterpret_cast<void*>(HeapCallocate), reinterpret_cast<void*>(HeapReallocate),
        reinterpret_cast<void*>(UnexpectedAlign), reinterpret_cast<void*>(UnexpectedRealign),
        reinterpret_cast<void*>(UnexpectedPosixAlign),
    };
    ApplicationHeapRegister_nid_no_patch(heapApi.data());
    CheckQueries();
    CheckComparison();
    CheckEcQueries();
    CheckGuestPointers();
    std::printf("PKEY queries: %d matrix cases, %d checks\n", cases, checks);
    return 0;
}
