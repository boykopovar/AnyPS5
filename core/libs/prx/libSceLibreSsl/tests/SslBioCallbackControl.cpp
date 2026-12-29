#include "prx/libSceLibreSsl/libSceLibreSsl.hpp"
#include "prx/libSceLibreSsl/include/SslInternal.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace {

using LibreSsl::Bio;
using LibreSsl::BioInfoCallback;
using LibreSsl::BioMethod;

constexpr int SetCallback = 14;
constexpr int GetCallback = 15;
constexpr std::uint64_t UnsupportedMethodError = 0x20fff079;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "failed: %s\n", message);
    std::abort();
}

int allocations = 0;

void* APS5_VABI Allocate(std::size_t size) {
    void* pointer = std::malloc(size ? size : 1);
    if (pointer) ++allocations;
    return pointer;
}

void APS5_VABI Free(void* pointer) {
    if (pointer) --allocations;
    std::free(pointer);
}

void* APS5_VABI AllocateZeroed(std::size_t count, std::size_t size) {
    void* pointer = std::calloc(count ? count : 1, size ? size : 1);
    if (pointer) ++allocations;
    return pointer;
}

void* APS5_VABI Reallocate(void* pointer, std::size_t size) {
    void* moved = std::realloc(pointer, size ? size : 1);
    if (moved && !pointer) ++allocations;
    return moved;
}

void* APS5_VABI Align(std::size_t, std::size_t) { throw std::logic_error("unexpected aligned allocation"); }
void* APS5_VABI Realign(void*, std::size_t, std::size_t) { throw std::logic_error("unexpected aligned reallocation"); }
int APS5_VABI PosixAlign(void**, std::size_t, std::size_t) { throw std::logic_error("unexpected posix_memalign"); }

void InitializeHeap() {
    const std::array<void*, 10> api{reinterpret_cast<void*>(Allocate), reinterpret_cast<void*>(Free), reinterpret_cast<void*>(AllocateZeroed),
        reinterpret_cast<void*>(Reallocate), reinterpret_cast<void*>(Align), reinterpret_cast<void*>(Realign), reinterpret_cast<void*>(PosixAlign)};
    ApplicationHeapRegister_nid_no_patch(api.data());
}

void APS5_VABI FirstInfo(Bio*, int, const char*, int, std::int64_t, std::int64_t) {
    std::abort();
}

void APS5_VABI SecondInfo(Bio*, int, const char*, int, std::int64_t, std::int64_t) {
    std::exit(3);
}

struct MethodCall {
    Bio* bio;
    int command;
    BioInfoCallback callback;
};

struct CallbackCall {
    Bio* bio;
    int operation;
    BioInfoCallback callback;
    int command;
    std::int64_t argument;
    std::int64_t result;
};

int methodCalls = 0;
MethodCall lastMethodCall{};
std::int64_t methodResult = 0;

int callbackCalls = 0;
CallbackCall callbackLog[2]{};
std::int64_t callbackResults[2]{};

std::int64_t APS5_VABI RecordCallbackControl(Bio* bio, int command, BioInfoCallback callback) {
    ++methodCalls;
    lastMethodCall = {bio, command, callback};
    return methodResult;
}

std::int64_t APS5_VABI RecordBioCallback(Bio* bio, int operation, const char* pointer, int command, std::int64_t argument, std::int64_t result) {
    Require(callbackCalls < 2, "the BIO callback runs at most twice per call");
    BioInfoCallback callback = nullptr;
    std::memcpy(&callback, pointer, sizeof(callback));
    callbackLog[callbackCalls] = {bio, operation, callback, command, argument, result};
    return callbackResults[callbackCalls++];
}

const BioMethod ForwardMethod{0x7f, "forward", nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, RecordCallbackControl};

void Reset(std::int64_t result, std::int64_t first, std::int64_t second) {
    methodCalls = 0;
    lastMethodCall = {};
    methodResult = result;
    callbackCalls = 0;
    callbackLog[0] = {};
    callbackLog[1] = {};
    callbackResults[0] = first;
    callbackResults[1] = second;
}

void* StoredInfo(const LibreSslSsl* ssl) {
    void* value = nullptr;
    std::memcpy(&value, reinterpret_cast<const unsigned char*>(ssl->internal) + 96, sizeof(value));
    return value;
}

std::int64_t Control(Bio* bio, int command, BioInfoCallback callback) {
    return BIO_f_ssl_nid_postfix()->callbackControl(bio, command, callback);
}

template <class TFunction>
bool ThrowsInvalidArgument(TFunction function, const char* expectedMessage = nullptr) {
    try {
        function();
    } catch (const std::invalid_argument& error) {
        return !expectedMessage || std::strstr(error.what(), expectedMessage) != nullptr;
    }
    return false;
}

template <class TFunction>
bool ThrowsRuntimeError(TFunction function, const char* expectedMessage = nullptr) {
    try {
        function();
    } catch (const std::runtime_error& error) {
        return !expectedMessage || std::strstr(error.what(), expectedMessage) != nullptr;
    }
    return false;
}

void TestSetCallback(Bio* sslBio, LibreSslSsl* ssl, Bio* forward) {
    Require(StoredInfo(ssl) == nullptr, "a new SSL has no info callback");
    ssl->rbio = nullptr;
    Reset(7, 1, 1);
    Require(Control(sslBio, SetCallback, FirstInfo) == 1, "setting the info callback without a read BIO returns 1");
    Require(StoredInfo(ssl) == reinterpret_cast<void*>(FirstInfo), "the info callback is stored at offset 96 of the internal state");
    ssl->rbio = forward;
    forward->callback = RecordBioCallback;
    Require(Control(sslBio, SetCallback, SecondInfo) == 1, "setting the info callback returns 1");
    Require(StoredInfo(ssl) == reinterpret_cast<void*>(SecondInfo), "setting replaces the info callback");
    Require(methodCalls == 0 && callbackCalls == 0, "setting the info callback does not reach the read BIO");
    Require(Control(sslBio, SetCallback, nullptr) == 1 && StoredInfo(ssl) == nullptr, "a null callback clears the info callback");
    forward->callback = nullptr;
    LibreSslSslInternal* internal = ssl->internal;
    ssl->internal = nullptr;
    Require(ThrowsInvalidArgument([&] { Control(sslBio, SetCallback, FirstInfo); }), "setting through an SSL without internal state throws");
    Require(Control(sslBio, GetCallback, FirstInfo) == 7 && methodCalls == 1, "forwarding does not read the internal state");
    ssl->internal = internal;
    ssl->rbio = nullptr;
}

void TestForwarding(Bio* sslBio, LibreSslSsl* ssl, Bio* forward) {
    ssl->rbio = forward;
    for (const int command : {GetCallback, 1, 99, -1}) {
        Reset(command * 3 + 5, 1, 1);
        Require(Control(sslBio, command, SecondInfo) == command * 3 + 5, "the read BIO method result is returned");
        Require(methodCalls == 1 && lastMethodCall.bio == forward && lastMethodCall.command == command && lastMethodCall.callback == SecondInfo,
            "other commands reach the read BIO method with the same arguments");
    }
    Require(StoredInfo(ssl) == nullptr, "forwarded commands leave the info callback alone");
    ssl->rbio = nullptr;
    Reset(7, 1, 1);
    Require(Control(sslBio, GetCallback, SecondInfo) == 0 && Control(sslBio, 99, SecondInfo) == 0 && methodCalls == 0, "a missing read BIO returns 0");
}

void TestUnsupportedReadBio(Bio* sslBio, LibreSslSsl* ssl) {
    Bio* memory = BIO_new_nid_postfix(BIO_s_mem_nid_postfix());
    Require(memory != nullptr, "memory BIO");
    ssl->rbio = memory;
    ERR_clear_error_nid_postfix();
    Require(Control(sslBio, GetCallback, FirstInfo) == -2, "a read BIO without callback control returns -2");
    Require(ERR_get_error_nid_postfix() == UnsupportedMethodError && ERR_get_error_nid_postfix() == 0, "a read BIO without callback control queues UNSUPPORTED_METHOD");
    ssl->rbio = nullptr;
    Require(BIO_free_nid_postfix(memory) == 1, "free memory BIO");
}

void TestReadBioCallback(Bio* sslBio, LibreSslSsl* ssl, Bio* forward) {
    ssl->rbio = forward;
    forward->callback = RecordBioCallback;
    for (const std::int64_t veto : {0, -5}) {
        Reset(7, veto, 1);
        Require(Control(sslBio, 99, FirstInfo) == veto, "a callback result of at most 0 is returned");
        Require(methodCalls == 0 && callbackCalls == 1, "a vetoing callback skips the method");
        const CallbackCall& before = callbackLog[0];
        Require(before.bio == forward && before.operation == 6 && before.callback == FirstInfo && before.command == 99 && before.argument == 0 && before.result == 1,
            "the callback first sees BIO_CB_CTRL with the callback pointer, command, 0 and 1");
    }
    Reset(7, 2, 42);
    Require(Control(sslBio, GetCallback, SecondInfo) == 42, "the second callback result is returned");
    Require(methodCalls == 1 && lastMethodCall.bio == forward && lastMethodCall.command == GetCallback && lastMethodCall.callback == SecondInfo,
        "the method runs between the callbacks");
    Require(callbackCalls == 2, "the callback runs before and after the method");
    const CallbackCall& after = callbackLog[1];
    Require(after.bio == forward && after.operation == 0x86 && after.callback == SecondInfo && after.command == GetCallback && after.argument == 0 && after.result == 7,
        "the callback then sees BIO_CB_CTRL|BIO_CB_RETURN with the method result");
    forward->callback = nullptr;
    ssl->rbio = nullptr;
}

void TestUnattached() {
    constexpr std::uint64_t UninitializedBio = 0x20fff078;
    const BioMethod* method = BIO_f_ssl_nid_postfix();
    Bio* bio = BIO_new_nid_postfix(method);
    Require(bio != nullptr, "SSL BIO");
    ERR_clear_error_nid_postfix();
    Require(ThrowsInvalidArgument([&] { Control(bio, SetCallback, FirstInfo); }, "SSL BIO callback control: null SSL"),
        "setting the info callback on an unattached SSL BIO throws");
    Require(ThrowsInvalidArgument([&] { Control(bio, GetCallback, FirstInfo); }, "SSL BIO callback control: null SSL"),
        "forwarding from an unattached SSL BIO throws");
    Require(ThrowsInvalidArgument([&] { Control(bio, 99, nullptr); }, "SSL BIO callback control: null SSL"),
        "any other command on an unattached SSL BIO throws");
    Require(BIO_ctrl_nid_postfix(bio, 10, 0, nullptr) == 0 && BIO_ctrl_nid_postfix(bio, 13, 0, nullptr) == 0 &&
        BIO_ctrl_nid_postfix(bio, 11, 0, nullptr) == 0 && BIO_ctrl_nid_postfix(bio, 101, 0, nullptr) == 0,
        "unattached pending, write-pending, flush and state-machine controls return 0");
    Require(ERR_get_error_nid_postfix() == 0, "unattached controls queue no error");
    Require(BIO_write_nid_postfix(bio, "abc", 3) == -2 && bio->bytesWritten == 0,
        "BIO_write on an unattached SSL BIO returns -2");
    Require(ERR_get_error_nid_postfix() == UninitializedBio && ERR_get_error_nid_postfix() == 0,
        "BIO_write on an unattached SSL BIO queues BIO_R_UNINITIALIZED");
    Require(BIO_puts_nid_postfix(bio, "abc") == -2 && bio->bytesWritten == 0,
        "BIO_puts on an unattached SSL BIO returns -2");
    Require(ERR_get_error_nid_postfix() == UninitializedBio && ERR_get_error_nid_postfix() == 0,
        "BIO_puts on an unattached SSL BIO queues BIO_R_UNINITIALIZED");
    Require(method->puts(bio, "abc") == -2 && bio->bytesWritten == 0,
        "direct SSL puts on an unattached SSL BIO returns -2");
    Require(ERR_get_error_nid_postfix() == UninitializedBio && ERR_get_error_nid_postfix() == 0,
        "direct SSL puts on an unattached SSL BIO queues BIO_R_UNINITIALIZED");
    Require(method->read(bio, nullptr, 1) == 0 && method->write(bio, nullptr, 1) == 0,
        "direct SSL read and write with null buffer on an unattached SSL BIO return 0");
    char output[4]{};
    bio->flags = 0xf;
    bio->retryReason = 3;
    Require(ThrowsInvalidArgument([&] { method->read(bio, output, sizeof(output)); }, "SSL BIO: null SSL"),
        "direct SSL read on an unattached SSL BIO throws before invoking SSL_read");
    Require(bio->flags == 0xf && bio->retryReason == 3,
        "direct SSL read on an unattached SSL BIO preserves retry state on throw");
    Require(ThrowsInvalidArgument([&] { method->write(bio, "abc", 3); }, "SSL BIO: null SSL"),
        "direct SSL write on an unattached SSL BIO throws before invoking SSL_write");
    Require(bio->flags == 0xf && bio->retryReason == 3,
        "direct SSL write on an unattached SSL BIO preserves retry state on throw");
    Require(ERR_get_error_nid_postfix() == 0, "direct SSL read and write throws queue no error");
    bio->flags = 0;
    bio->retryReason = 0;
    Require(BIO_free_nid_postfix(bio) == 1, "free unattached SSL BIO");
}

void TestAttachedControls() {
    constexpr int SetSsl = 109;
    constexpr int GetSsl = 110;
    constexpr int Pending = 10;
    constexpr int Flush = 11;
    constexpr int WritePending = 13;
    constexpr int DoStateMachine = 101;
    constexpr std::uint64_t ConnectionTypeNotSet = 0x1404e090;
    constexpr std::uint64_t Uninitialized = 0x1404e114;

    LibreSslCtx* context = SSL_CTX_new_nid_postfix(TLS_client_method_nid_postfix());
    Require(context != nullptr, "attached SSL context");
    LibreSslSsl* ssl = SSL_new_nid_postfix(context);
    Require(ssl != nullptr, "attached SSL");
    Bio* readBio = BIO_new_nid_postfix(BIO_s_mem_nid_postfix());
    Bio* writeBio = BIO_new_nid_postfix(BIO_s_mem_nid_postfix());
    Require(readBio != nullptr && writeBio != nullptr, "attached memory BIOs");
    ssl->rbio = readBio;
    ssl->wbio = writeBio;
    Bio* sslBio = BIO_new_nid_postfix(BIO_f_ssl_nid_postfix());
    Require(sslBio != nullptr, "attached SSL BIO");

    ERR_clear_error_nid_postfix();
    Require(BIO_ctrl_nid_postfix(sslBio, SetSsl, 1, ssl) == 1, "attaching an SSL returns 1");
    Require(sslBio->initialized == 1 && sslBio->shutdown == 1 && sslBio->next == readBio, "attaching records the SSL and its read BIO");
    Require(readBio->references == 2, "attaching takes a reference on the read BIO");
    void* attached = nullptr;
    Require(BIO_ctrl_nid_postfix(sslBio, GetSsl, 0, &attached) == 1 && attached == ssl, "the attached SSL is returned");
    Require(BIO_ctrl_nid_postfix(sslBio, GetSsl, 0, nullptr) == 0, "get SSL with null output returns 0");
    Require(BIO_ctrl_nid_postfix(sslBio, 3, 0, nullptr) == 0, "info control returns 0");
    Require(BIO_ctrl_nid_postfix(sslBio, 8, 0, nullptr) == 1, "get close returns the shutdown flag");
    Require(BIO_ctrl_nid_postfix(sslBio, 9, 0, nullptr) == 1 && BIO_ctrl_nid_postfix(sslBio, 8, 0, nullptr) == 0,
        "set close clears shutdown");
    Require(BIO_ctrl_nid_postfix(sslBio, 9, 1, nullptr) == 1 && BIO_ctrl_nid_postfix(sslBio, 8, 0, nullptr) == 1,
        "set close restores shutdown");
    Require(ThrowsRuntimeError([&] { BIO_ctrl_nid_postfix(sslBio, 1, 0, nullptr); }), "unsupported attached control throws");
    Require(ThrowsRuntimeError([&] { BIO_ctrl_nid_postfix(sslBio, SetSsl, 1, ssl); }) && sslBio->next == readBio && readBio->references == 2,
        "attaching a second SSL is not implemented and leaves the attachment alone");

    Require(BIO_write_nid_postfix(readBio, "abcde", 5) == 5, "fill the read BIO");
    Require(BIO_write_nid_postfix(writeBio, "xyz", 3) == 3, "fill the write BIO");
    Require(BIO_ctrl_nid_postfix(sslBio, Pending, 0, nullptr) == 5, "pending reports the read BIO without a session");
    Require(BIO_ctrl_nid_postfix(sslBio, WritePending, 0, nullptr) == 0, "write pending reports the write BIO");

    readBio->flags |= 0x9;
    readBio->retryReason = 2;
    sslBio->flags = 0xf;
    Require(BIO_ctrl_nid_postfix(sslBio, Flush, 0, nullptr) == 1, "flush returns the write BIO result");
    Require(sslBio->flags == 0x9 && sslBio->retryReason == 2, "flush copies the read BIO retry flags and reason");

    Require(BIO_ctrl_nid_postfix(sslBio, DoStateMachine, 0, nullptr) == -1, "handshake without a connect state fails");
    Require(sslBio->flags == 0 && sslBio->retryReason == 0, "a failed handshake without a retry leaves no retry state");
    Require(ERR_get_error_nid_postfix() == ConnectionTypeNotSet && ERR_get_error_nid_postfix() == 0, "handshake without a connect state queues CONNECTION_TYPE_NOT_SET");

    char output[4]{};
    sslBio->flags = 0xf;
    sslBio->retryReason = 3;
    Require(BIO_f_ssl_nid_postfix()->read(sslBio, output, 4) == -1, "read before the handshake fails");
    Require(sslBio->flags == 0 && sslBio->retryReason == 0, "a failed read before the handshake clears the retry state");
    Require(ERR_get_error_nid_postfix() == Uninitialized && ERR_get_error_nid_postfix() == 0, "read before the handshake queues UNINITIALIZED");
    sslBio->flags = 0xf;
    sslBio->retryReason = 3;
    Require(BIO_write_nid_postfix(sslBio, "x", 1) == -1, "write before the handshake fails");
    Require(sslBio->flags == 0 && sslBio->retryReason == 0, "a failed write before the handshake clears the retry state");
    Require(ERR_get_error_nid_postfix() == Uninitialized && ERR_get_error_nid_postfix() == 0, "write before the handshake queues UNINITIALIZED");

    Bio* unattachedBio = BIO_new_nid_postfix(BIO_f_ssl_nid_postfix());
    LibreSslSsl* noReadSsl = SSL_new_nid_postfix(context);
    Bio* noReadWrite = BIO_new_nid_postfix(BIO_s_mem_nid_postfix());
    Require(unattachedBio != nullptr && noReadSsl != nullptr && noReadWrite != nullptr, "SSL without a read BIO");
    noReadSsl->wbio = noReadWrite;
    Require(BIO_ctrl_nid_postfix(unattachedBio, SetSsl, 1, noReadSsl) == 1 && unattachedBio->next == nullptr, "attaching an SSL without a read BIO records none");
    Require(ThrowsInvalidArgument([&] { BIO_ctrl_nid_postfix(unattachedBio, Flush, 0, nullptr); }), "flush without a read BIO throws");
    Require(BIO_free_nid_postfix(unattachedBio) == 1, "free the SSL BIO without a read BIO");
    Require(ERR_get_error_nid_postfix() == Uninitialized && ERR_get_error_nid_postfix() == 0, "freeing an SSL without a read BIO queues the shutdown error");

    Require(BIO_free_nid_postfix(sslBio) == 1, "free the attached SSL BIO");
    Require(ERR_get_error_nid_postfix() == Uninitialized && ERR_get_error_nid_postfix() == 0, "freeing an attached SSL queues the shutdown error");
    Require(readBio->references == 1, "BIO_free with BIO_CLOSE releases SSL's reference and keeps next_bio's reference");
    Require(BIO_free_nid_postfix(readBio) == 1, "free the read BIO");

    LibreSslSsl* renegSsl = SSL_new_nid_postfix(context);
    Bio* renegBio = BIO_new_nid_postfix(BIO_f_ssl_nid_postfix());
    Require(renegSsl != nullptr && renegBio != nullptr, "renegotiation SSL BIO");
    SSL_set_connect_state_nid_postfix(renegSsl);
    Require(BIO_ctrl_nid_postfix(renegBio, SetSsl, 1, renegSsl) == 1, "attach renegotiation SSL");
    void* s3Internal = SslLayout::Read<void*>(renegSsl->s3, SslLayout::Ssl3InternalPointer);
    SslLayout::Write<int>(s3Internal, SslLayout::Ssl3InternalRenegotiate, 1);
    Require(ThrowsRuntimeError([&] { BIO_ctrl_nid_postfix(renegBio, DoStateMachine, 0, nullptr); },
        "SSL_do_handshake: pending renegotiation"), "handshake with pending S3I renegotiation throws");
    Require(BIO_free_nid_postfix(renegBio) == 1, "free renegotiation SSL BIO");

    SSL_CTX_free_nid_postfix(context);
}

std::int64_t APS5_VABI CountReadBioFree(Bio* bio, int operation, const char*, int, std::int64_t, std::int64_t result) {
    if (operation == 1 && bio->callbackArgument) {
        ++(*reinterpret_cast<int*>(bio->callbackArgument));
    }
    return result;
}

void APS5_VABI CountSslFree(void*, void* pointer, LibreSslExData*, int, std::int64_t, void*) {
    if (pointer) {
        ++(*static_cast<int*>(pointer));
    }
}

struct TrackedSslAttachment {
    LibreSslSsl* ssl = nullptr;
    Bio* readBio = nullptr;
    Bio* sslBio = nullptr;
    int sslFreed = 0;
    int readFreed = 0;
};

void AttachTrackedReadBio(LibreSslCtx* context, int closeFlag, int sslFreeIndex, TrackedSslAttachment& attachment) {
    constexpr int SetSsl = 109;
    attachment.ssl = SSL_new_nid_postfix(context);
    attachment.readBio = BIO_new_nid_postfix(BIO_s_mem_nid_postfix());
    attachment.sslBio = BIO_new_nid_postfix(BIO_f_ssl_nid_postfix());
    Require(attachment.ssl != nullptr && attachment.readBio != nullptr && attachment.sslBio != nullptr, "tracked SSL BIO attachment");
    attachment.readBio->callback = CountReadBioFree;
    attachment.readBio->callbackArgument = reinterpret_cast<char*>(&attachment.readFreed);
    Require(SSL_set_ex_data_nid_postfix(attachment.ssl, sslFreeIndex, &attachment.sslFreed) == 1, "attach SSL ex_data counter");
    attachment.ssl->rbio = attachment.readBio;
    Require(attachment.readBio->references == 1 && attachment.sslFreed == 0 && attachment.readFreed == 0, "initial read BIO reference count is 1");
    Require(BIO_ctrl_nid_postfix(attachment.sslBio, SetSsl, closeFlag, attachment.ssl) == 1, "BIO_set_ssl returns 1");
    Require(attachment.sslBio->shutdown == closeFlag && attachment.sslBio->initialized == 1 && attachment.sslBio->next == attachment.readBio,
        "BIO_set_ssl records shutdown, init and next");
    Require(attachment.readBio->references == 2 && attachment.sslFreed == 0 && attachment.readFreed == 0,
        "BIO_set_ssl increments the read BIO reference count to 2");
}

void TestReadBioLifecycle() {
    constexpr std::uint64_t Uninitialized = 0x1404e114;
    constexpr int BioNoClose = 0;
    constexpr int BioClose = 1;

    LibreSslCtx* context = SSL_CTX_new_nid_postfix(TLS_client_method_nid_postfix());
    Require(context != nullptr, "lifecycle SSL context");
    const int sslFreeIndex = SSL_get_ex_new_index_nid_postfix(0, nullptr, nullptr, nullptr, CountSslFree);
    Require(sslFreeIndex >= 0, "SSL ex_data free index");

    {
        TrackedSslAttachment closeSingle{};
        AttachTrackedReadBio(context, BioClose, sslFreeIndex, closeSingle);
        ERR_clear_error_nid_postfix();
        Require(BIO_free_nid_postfix(closeSingle.sslBio) == 1, "BIO_free on BIO_CLOSE SSL BIO returns 1");
        Require(ERR_get_error_nid_postfix() == Uninitialized && ERR_get_error_nid_postfix() == 0,
            "BIO_free on BIO_CLOSE SSL BIO queues shutdown error");
        Require(closeSingle.sslFreed == 1 && closeSingle.readFreed == 0 && closeSingle.readBio->references == 1,
            "BIO_free with BIO_CLOSE frees SSL and leaves the next_bio reference on the read BIO");
        Require(BIO_free_nid_postfix(closeSingle.readBio) == 1 && closeSingle.readFreed == 1,
            "BIO_free on the read BIO frees it after BIO_CLOSE BIO_free");
    }

    {
        TrackedSslAttachment noCloseSingle{};
        AttachTrackedReadBio(context, BioNoClose, sslFreeIndex, noCloseSingle);
        ERR_clear_error_nid_postfix();
        Require(BIO_free_nid_postfix(noCloseSingle.sslBio) == 1, "BIO_free on BIO_NOCLOSE SSL BIO returns 1");
        Require(ERR_get_error_nid_postfix() == Uninitialized && ERR_get_error_nid_postfix() == 0,
            "BIO_free on BIO_NOCLOSE SSL BIO shuts down SSL");
        Require(noCloseSingle.sslFreed == 0 && noCloseSingle.readFreed == 0 && noCloseSingle.readBio->references == 2,
            "BIO_free with BIO_NOCLOSE keeps SSL alive and preserves both read BIO references");
        SSL_free_nid_postfix(noCloseSingle.ssl);
        Require(noCloseSingle.sslFreed == 1 && noCloseSingle.readFreed == 0 && noCloseSingle.readBio->references == 1,
            "SSL_free after BIO_NOCLOSE BIO_free drops SSL's reference and keeps the filter's reference");
        Require(BIO_free_nid_postfix(noCloseSingle.readBio) == 1 && noCloseSingle.readFreed == 1,
            "BIO_free on the read BIO frees it after BIO_NOCLOSE teardown");
    }

    {
        TrackedSslAttachment closeChain{};
        AttachTrackedReadBio(context, BioClose, sslFreeIndex, closeChain);
        ERR_clear_error_nid_postfix();
        LibreSslFreeBioChain_nid_no_patch(closeChain.sslBio);
        Require(ERR_get_error_nid_postfix() == Uninitialized && ERR_get_error_nid_postfix() == 0,
            "BIO_free_all on BIO_CLOSE SSL BIO shuts down SSL");
        Require(closeChain.sslFreed == 1 && closeChain.readFreed == 1,
            "BIO_free_all with BIO_CLOSE frees both SSL and the chained read BIO");
    }

    {
        TrackedSslAttachment noCloseChain{};
        AttachTrackedReadBio(context, BioNoClose, sslFreeIndex, noCloseChain);
        ERR_clear_error_nid_postfix();
        LibreSslFreeBioChain_nid_no_patch(noCloseChain.sslBio);
        Require(ERR_get_error_nid_postfix() == Uninitialized && ERR_get_error_nid_postfix() == 0,
            "BIO_free_all on BIO_NOCLOSE SSL BIO shuts down SSL");
        Require(noCloseChain.sslFreed == 0 && noCloseChain.readFreed == 0 && noCloseChain.readBio->references == 1,
            "BIO_free_all with BIO_NOCLOSE drops the filter's reference and leaves SSL holding the read BIO");
        SSL_free_nid_postfix(noCloseChain.ssl);
        Require(noCloseChain.sslFreed == 1 && noCloseChain.readFreed == 1,
            "SSL_free after BIO_NOCLOSE BIO_free_all frees SSL and the read BIO");
    }

    SSL_CTX_free_nid_postfix(context);
}

struct TestAeadContext {
    const void* aead;
    void* state;
};

struct TestAeadMethod {
    unsigned char lengths[4];
    void* init;
    void (APS5_VABI* cleanup)(TestAeadContext* context);
    void* seal;
    void* open;
};

int aeadCleanups = 0;

void APS5_VABI CleanupAead(TestAeadContext* context) {
    Require(context->state == &aeadCleanups, "AEAD cleanup receives its context");
    ++aeadCleanups;
}

const TestAeadMethod CleaningAead{{}, nullptr, CleanupAead, nullptr, nullptr};
const TestAeadMethod FaultingAead{{}, nullptr, nullptr, nullptr, nullptr};

void* NewAeadContext(const TestAeadMethod* method) {
    auto* context = static_cast<TestAeadContext*>(AllocateZeroed(1, sizeof(TestAeadContext) + 32));
    context->aead = method;
    context->state = &aeadCleanups;
    return context;
}

void FillCipherState(LibreSslSsl* ssl, const TestAeadMethod* writeMethod) {
    ssl->encReadCtx = EVP_CIPHER_CTX_new_nid_postfix();
    ssl->readHash = EVP_MD_CTX_create_nid_postfix();
    ssl->internal->encWriteCtx = EVP_CIPHER_CTX_new_nid_postfix();
    ssl->internal->writeHash = EVP_MD_CTX_create_nid_postfix();
    ssl->internal->aeadReadCtx = NewAeadContext(&CleaningAead);
    ssl->internal->aeadWriteCtx = writeMethod ? NewAeadContext(writeMethod) : AllocateZeroed(1, sizeof(TestAeadContext));
    Require(ssl->encReadCtx && ssl->readHash && ssl->internal->encWriteCtx && ssl->internal->writeHash, "live cipher state");
}

bool CipherStateCleared(const LibreSslSsl* ssl) {
    return !ssl->encReadCtx && !ssl->readHash && !ssl->internal->encWriteCtx && !ssl->internal->writeHash &&
        !ssl->internal->aeadReadCtx && !ssl->internal->aeadWriteCtx;
}

void TestClearCipherState() {
    LibreSslCtx* context = SSL_CTX_new_nid_postfix(TLS_client_method_nid_postfix());
    LibreSslSsl* ssl = SSL_new_nid_postfix(context);
    Require(context != nullptr && ssl != nullptr, "cipher state SSL");
    const int empty = allocations;
    FillCipherState(ssl, nullptr);
    aeadCleanups = 0;
    SSL_set_connect_state_nid_postfix(ssl);
    Require(CipherStateCleared(ssl) && allocations == empty && aeadCleanups == 1, "SSL_set_connect_state frees the cipher, AEAD and hash contexts");
    SSL_set_connect_state_nid_postfix(ssl);
    Require(CipherStateCleared(ssl) && allocations == empty, "SSL_set_connect_state without cipher state");

    FillCipherState(ssl, &FaultingAead);
    Require(ThrowsRuntimeError([&] { SSL_set_connect_state_nid_postfix(ssl); }, "faults on"), "an EVP_AEAD without cleanup faults");
    Require(!ssl->encReadCtx && !ssl->internal->encWriteCtx && !ssl->internal->aeadReadCtx && ssl->internal->aeadWriteCtx, "contexts before the faulting AEAD are released");
    static_cast<TestAeadContext*>(ssl->internal->aeadWriteCtx)->aead = &CleaningAead;
    aeadCleanups = 0;
    SSL_set_connect_state_nid_postfix(ssl);
    Require(CipherStateCleared(ssl) && allocations == empty && aeadCleanups == 1, "SSL_set_connect_state frees the repaired AEAD context");

    FillCipherState(ssl, nullptr);
    ssl->internal->shutdown = 3;
    aeadCleanups = 0;
    SSL_set_accept_state_nid_postfix(ssl);
    Require(CipherStateCleared(ssl) && allocations == empty && aeadCleanups == 1, "SSL_set_accept_state frees the cipher, AEAD and hash contexts");
    Require(ssl->server == 1 && ssl->internal->shutdown == 0 && ssl->internal->state == 0x6000, "SSL_set_accept_state sets the accept state");
    SSL_set_accept_state_nid_postfix(ssl);
    Require(CipherStateCleared(ssl) && allocations == empty && ssl->server == 1, "SSL_set_accept_state without cipher state");

    SSL_set_connect_state_nid_postfix(ssl);
    FillCipherState(ssl, &FaultingAead);
    Require(ThrowsRuntimeError([&] { SSL_set_accept_state_nid_postfix(ssl); }, "faults on"), "SSL_set_accept_state faults on an EVP_AEAD without cleanup");
    Require(!ssl->encReadCtx && !ssl->internal->encWriteCtx && !ssl->internal->aeadReadCtx && ssl->internal->aeadWriteCtx, "SSL_set_accept_state releases contexts before the faulting AEAD");
    Require(ssl->server == 1 && ssl->internal->state == 0x6000, "SSL_set_accept_state sets the state before freeing");
    static_cast<TestAeadContext*>(ssl->internal->aeadWriteCtx)->aead = &CleaningAead;

    aeadCleanups = 0;
    SSL_free_nid_postfix(ssl);
    Require(aeadCleanups == 1, "SSL_free cleans the remaining AEAD context");
    ssl = SSL_new_nid_postfix(context);
    Require(ssl != nullptr, "second cipher state SSL");
    FillCipherState(ssl, &CleaningAead);
    aeadCleanups = 0;
    SSL_free_nid_postfix(ssl);
    Require(aeadCleanups == 2, "SSL_free cleans both AEAD contexts");
    SSL_CTX_free_nid_postfix(context);
}

}

int main() {
    InitializeHeap();
    LibreSslCtx* context = SSL_CTX_new_nid_postfix(TLS_client_method_nid_postfix());
    Require(context != nullptr, "SSL_CTX_new");
    LibreSslSsl* ssl = SSL_new_nid_postfix(context);
    Require(ssl != nullptr && ssl->internal != nullptr && ssl->rbio == nullptr, "SSL_new");
    Bio* sslBio = BIO_new_nid_postfix(BIO_f_ssl_nid_postfix());
    Bio* forward = BIO_new_nid_postfix(&ForwardMethod);
    Require(sslBio != nullptr && forward != nullptr, "BIO_new");
    *static_cast<void**>(sslBio->data) = ssl;

    TestSetCallback(sslBio, ssl, forward);
    TestForwarding(sslBio, ssl, forward);
    TestUnsupportedReadBio(sslBio, ssl);
    TestReadBioCallback(sslBio, ssl, forward);

    *static_cast<void**>(sslBio->data) = nullptr;
    Require(BIO_free_nid_postfix(sslBio) == 1 && BIO_free_nid_postfix(forward) == 1, "BIO_free");
    SSL_free_nid_postfix(ssl);
    SSL_CTX_free_nid_postfix(context);
    TestUnattached();
    TestAttachedControls();
    TestReadBioLifecycle();
    TestClearCipherState();
    Require(allocations == 0, "every allocation is released");
    return 0;
}
