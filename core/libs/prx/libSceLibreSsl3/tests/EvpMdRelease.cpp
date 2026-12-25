#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <source_location>
#include <unordered_set>

namespace {

constexpr int HmacKeyType = 855;
constexpr std::uint64_t KeepKeyContext = 0x400;

std::unordered_set<void*> live;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 digest context release check failed at line %u\n", location.line());
    std::abort();
}

void* APS5_VABI HeapAllocate(std::size_t size) {
    void* result = std::malloc(size ? size : 1);
    Require(result != nullptr);
    live.insert(result);
    return result;
}

void APS5_VABI HeapRelease(void* pointer) {
    if (!pointer) return;
    Require(live.erase(pointer) == 1);
    std::free(pointer);
}

void* APS5_VABI HeapCallocate(std::size_t count, std::size_t size) {
    void* result = std::calloc(count ? count : 1, size ? size : 1);
    Require(result != nullptr);
    live.insert(result);
    return result;
}

void* APS5_VABI HeapReallocate(void*, std::size_t) { std::abort(); }
void* APS5_VABI UnexpectedAlign(std::size_t, std::size_t) { std::abort(); }
void* APS5_VABI UnexpectedRealign(void*, std::size_t, std::size_t) { std::abort(); }
int APS5_VABI UnexpectedPosixAlign(void**, std::size_t, std::size_t) { std::abort(); }

const LibreSsl3::DigestMethod* Sha1() {
    return reinterpret_cast<const LibreSsl3::DigestMethod*>(EVP_sha1_nid_postfix());
}

void StartSigning(LibreSsl3::DigestContext* context, LibreSsl3EvpPkey* key) {
    Require(EVP_DigestSignInit_nid_postfix(context, nullptr, Sha1(), nullptr, key) == 1);
    Require(context->keyContext != nullptr);
}

void* cleanupKeyContext = nullptr;

int APS5_VABI RecordCleanup(LibreSsl3::DigestContext* context) {
    cleanupKeyContext = context->keyContext;
    return 1;
}

void RequireCleared(const LibreSsl3::DigestContext& context) {
    const LibreSsl3::DigestContext zero{};
    Require(std::memcmp(&context, &zero, sizeof(context)) == 0);
}

}

int main() {
    std::array<void*, 10> heapApi{
        reinterpret_cast<void*>(HeapAllocate),
        reinterpret_cast<void*>(HeapRelease),
        reinterpret_cast<void*>(HeapCallocate),
        reinterpret_cast<void*>(HeapReallocate),
        reinterpret_cast<void*>(UnexpectedAlign),
        reinterpret_cast<void*>(UnexpectedRealign),
        reinterpret_cast<void*>(UnexpectedPosixAlign),
    };
    ApplicationHeapRegister_nid_no_patch(heapApi.data());
    const std::array<unsigned char, 4> secret{1, 2, 3, 4};
    auto* key = EVP_PKEY_new_mac_key_nid_postfix(HmacKeyType, nullptr, secret.data(), secret.size());
    Require(key != nullptr);
    const std::size_t baseline = live.size();

    LibreSsl3::DigestContext context{};
    Require(EVP_DigestInit_nid_postfix(&context, Sha1()) == 1);
    Require(context.data != nullptr);
    Require(EVP_MD_CTX_cleanup_nid_disambig1_nid_postfix(&context) == 1);
    RequireCleared(context);
    Require(live.size() == baseline);

    StartSigning(&context, key);
    Require(EVP_MD_CTX_cleanup_nid_disambig1_nid_postfix(&context) == 1);
    RequireCleared(context);
    Require(live.size() == baseline);
    Require(EVP_MD_CTX_cleanup_nid_disambig1_nid_postfix(&context) == 1);
    Require(EVP_MD_CTX_cleanup_nid_disambig1_nid_postfix(nullptr) == 1);

    auto* heapContext = EVP_MD_CTX_new_nid_postfix();
    StartSigning(heapContext, key);
    EVP_MD_CTX_destroy_nid_disambig1_nid_postfix(heapContext);
    Require(live.size() == baseline);
    EVP_MD_CTX_destroy_nid_disambig1_nid_postfix(nullptr);

    LibreSsl3::DigestMethod recording = *Sha1();
    recording.cleanup = RecordCleanup;
    StartSigning(&context, key);
    context.digest = &recording;
    void* const used = context.keyContext;
    Require(EVP_MD_CTX_cleanup_nid_disambig1_nid_postfix(&context) == 1);
    Require(cleanupKeyContext == used && !live.contains(used) && live.size() == baseline);

    static const LibreSsl3::DigestContext readOnly{nullptr, nullptr, KeepKeyContext, nullptr, nullptr, nullptr};
    bool rejected = false;
    try {
        EVP_MD_CTX_destroy_nid_disambig1_nid_postfix(const_cast<LibreSsl3::DigestContext*>(&readOnly));
    } catch (const std::exception&) {
        rejected = true;
    }
    Require(rejected);

    StartSigning(&context, key);
    auto* kept = static_cast<LibreSsl3PkeyContext*>(context.keyContext);
    context.flags |= KeepKeyContext;
    Require(EVP_MD_CTX_cleanup_nid_disambig1_nid_postfix(&context) == 1);
    RequireCleared(context);
    Require(live.contains(kept));
    EVP_PKEY_CTX_free_nid_postfix(kept);
    Require(live.size() == baseline);

    EVP_PKEY_free_nid_disambig1_nid_postfix(key);
    return 0;
}
