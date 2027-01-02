#include "prx/libSceLibreSsl/include/SslInternal.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"

#include <limits>
#include "prx/libSceLibreSsl/include/Error.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include "prx/libc/include/General.hpp"

static_assert(offsetof(LibreSslSslInternal, exData) == 272);
static_assert(sizeof(LibreSslSslInternal) == 432);
static_assert(offsetof(LibreSslSslInternal, rwstate) == 156);
static_assert(offsetof(LibreSslSslInternal, shutdown) == 168);
static_assert(sizeof(LibreSslSsl) == 232);
static_assert(offsetof(LibreSslSsl, rbio) == 16);
static_assert(offsetof(LibreSslSsl, wbio) == 24);
static_assert(offsetof(LibreSslSsl, param) == 64);
static_assert(offsetof(LibreSslSsl, session) == 128);
static_assert(offsetof(LibreSslSsl, ctx) == 152);
static_assert(offsetof(LibreSslSsl, tlsextHostname) == 184);
static_assert(offsetof(LibreSslSsl, verifyResult) == 160);
static_assert(offsetof(LibreSslSsl, internal) == 224);
static_assert(offsetof(LibreSslSslInternal, options) == 8);
static_assert(offsetof(LibreSslSslInternal, mode) == 16);
static_assert(offsetof(LibreSslSslInternal, handshakeFunc) == 56);
static_assert(offsetof(LibreSslSslInternal, msgCallback) == 64);
static_assert(offsetof(LibreSslSslInternal, msgCallbackArg) == 72);
static_assert(offsetof(LibreSslSslInternal, verifyCallback) == 88);
static_assert(offsetof(LibreSslSslInternal, infoCallback) == 96);
static_assert(offsetof(LibreSslSslInternal, readAhead) == 212);
static_assert(offsetof(LibreSslSslInternal, hit) == 216);
static_assert(offsetof(LibreSslSslInternal, tlsextDebugArg) == 112);
static_assert(offsetof(LibreSslSslInternal, aeadReadCtx) == 240);
static_assert(offsetof(LibreSslSslInternal, aeadWriteCtx) == 248);
static_assert(offsetof(LibreSslSslInternal, encWriteCtx) == 256);
static_assert(offsetof(LibreSslSslInternal, writeHash) == 264);
static_assert(offsetof(LibreSslSslInternal, maxCertList) == 296);
static_assert(offsetof(LibreSslSslInternal, state) == 412);
static_assert(offsetof(LibreSslSsl, method) == 8);
static_assert(offsetof(LibreSslSsl, server) == 40);
static_assert(offsetof(LibreSslSsl, s3) == 48);
static_assert(offsetof(LibreSslSsl, d1) == 56);
static_assert(offsetof(LibreSslSsl, verifyMode) == 136);
static_assert(offsetof(LibreSslSsl, maxSendFragment) == 176);
static_assert(offsetof(LibreSslSsl, encReadCtx) == 208);
static_assert(offsetof(LibreSslSsl, readHash) == 216);

namespace {

constexpr int TlsextNametypeHostName = 0;
constexpr std::size_t SessionTlsextHostnameOffset = 192;

template <typename TObject, typename TField>
TField ReadGuestField(const TObject* object, TField TObject::* field, const char* function) {
    TField value{};
    const auto* const source = reinterpret_cast<const std::byte*>(object) + (reinterpret_cast<const std::byte*>(&(static_cast<const TObject*>(nullptr)->*field)) - static_cast<const std::byte*>(nullptr));
    const int savedErrno = errno;
    const bool ok = object && GuestCopyIn_nid_no_patch(&value, source, sizeof(value));
    errno = savedErrno;
    if (!ok) GuestFault_nid_no_patch(function);
    return value;
}

template <typename TObject, typename TField>
void WriteGuestField(TObject* object, TField TObject::* field, const std::type_identity_t<TField>& value, const char* function) {
    auto* const destination = reinterpret_cast<std::byte*>(object) + (reinterpret_cast<const std::byte*>(&(static_cast<const TObject*>(nullptr)->*field)) - static_cast<const std::byte*>(nullptr));
    const int savedErrno = errno;
    const bool ok = object && GuestCopyOut_nid_no_patch(destination, &value, sizeof(value));
    errno = savedErrno;
    if (!ok) GuestFault_nid_no_patch(function);
}

LibreSslSslInternal* GuestInternalPointer(const LibreSslSsl* ssl, const char* function) {
    auto* const internal = ReadGuestField(ssl, &LibreSslSsl::internal, function);
    if (!internal) GuestFault_nid_no_patch(function);
    return internal;
}

const LibreSslSsl& Connection(const LibreSslSsl* ssl, const char* function) {
    if (!ssl) GuestFault_nid_no_patch(function);
    return *ssl;
}

const LibreSslSslInternal& Internal(const LibreSslSsl* ssl, const char* function) {
    const LibreSslSsl& connection = Connection(ssl, function);
    if (!connection.internal) GuestFault_nid_no_patch(function);
    return *connection.internal;
}

struct Ssl3StateInternal {
    unsigned char beforeTotalRenegotiations[336];
    int totalRenegotiations;
    int numRenegotiations;
    unsigned char beforeSendConnectionBinding[668];
    int sendConnectionBinding;
    unsigned char beforeAlpnSelected[8];
    const unsigned char* alpnSelected;
    unsigned int alpnSelectedLength;
    unsigned char rest[4];
};

struct Ssl3State {
    std::int64_t flags;
    unsigned char beforeInternal[128];
    Ssl3StateInternal* internal;
};

struct Dtls1StateInternal {
    unsigned char beforeMtu[636];
    std::uint32_t mtu;
};

struct Dtls1State {
    unsigned char beforeInternal[32];
    Dtls1StateInternal* internal;
};

struct SslMethodInternal {
    int version;
    unsigned char beforeAccept[28];
    void* accept;
    void* connect;
    unsigned char rest[112];
};

struct SslMethod {
    unsigned char beforeInternal[40];
    const SslMethodInternal* internal;
};

static_assert(sizeof(Ssl3StateInternal) == 1040);
static_assert(offsetof(Ssl3StateInternal, sendConnectionBinding) == 1012);
static_assert(offsetof(Ssl3StateInternal, totalRenegotiations) == 336);
static_assert(offsetof(Ssl3StateInternal, numRenegotiations) == 340);
static_assert(offsetof(Ssl3State, internal) == 136);
static_assert(offsetof(Ssl3StateInternal, alpnSelected) == 1024);
static_assert(offsetof(Ssl3StateInternal, alpnSelectedLength) == 1032);
static_assert(sizeof(Ssl3State) == 144);
static_assert(offsetof(Dtls1StateInternal, mtu) == 636);
static_assert(sizeof(Dtls1State) == 40);
static_assert(sizeof(SslMethodInternal) == 160);
static_assert(offsetof(SslMethodInternal, accept) == 32);
static_assert(offsetof(SslMethodInternal, connect) == 40);
static_assert(sizeof(SslMethod) == 48);

constexpr int ControlSetMessageCallbackArgument = 16;
constexpr int ControlSetMtu = 17;
constexpr int ControlOptions = 32;
constexpr int ControlMode = 33;
constexpr int ControlGetReadAhead = 40;
constexpr int ControlSetReadAhead = 41;
constexpr int ControlGetMaxCertList = 50;
constexpr int ControlSetMaxCertList = 51;
constexpr int ControlSetMaxSendFragment = 52;
constexpr int ControlGetRenegotiationInfoSupport = 76;
constexpr int ControlClearOptions = 77;
constexpr int ControlClearMode = 78;
constexpr int ControlSetTlsExtHostName = 55;
constexpr int ControlNeedTmpRsa = 1;
constexpr int ControlSetTmpRsa = 2;
constexpr int ControlSetTmpDh = 3;
constexpr int ControlSetTmpEcdh = 4;
constexpr int ControlSetTmpRsaCallback = 5;
constexpr int ControlSetTmpDhCallback = 6;
constexpr int ControlSetTmpEcdhCallback = 7;
constexpr int ControlGetSessionReused = 8;
constexpr int ControlGetClientCertRequest = 9;
constexpr int ControlGetNumRenegotiations = 10;
constexpr int ControlClearNumRenegotiations = 11;
constexpr int ControlGetTotalRenegotiations = 12;
constexpr int ControlGetFlags = 13;
constexpr int ControlSetTlsExtDebugArgument = 57;
constexpr int ControlSetTlsExtStatusType = 65;
constexpr int ControlGetTlsExtStatusExtensions = 66;
constexpr int ControlSetTlsExtStatusExtensions = 67;
constexpr int ControlGetTlsExtStatusIds = 68;
constexpr int ControlSetTlsExtStatusIds = 69;
constexpr int ControlGetTlsExtStatusResponse = 70;
constexpr int ControlSetTlsExtStatusResponse = 71;
constexpr int DtlsControlGetTimeout = 73;
constexpr int DtlsControlListen = 75;
constexpr int ControlSetGroups = 91;
constexpr int ControlSetGroupsList = 92;
constexpr int ControlSetEcdhAuto = 94;
constexpr int ControlGetServerTmpKey = 109;
constexpr int ControlSetDhAuto = 118;
constexpr int ControlSetChain = 88;
constexpr int ControlAddChainCert = 89;
constexpr int ControlGetSharedGroup = 93;
constexpr int ControlGetPeerSignatureNid = 108;
constexpr int ControlGetChainCerts = 115;
constexpr int ControlSetMinProtoVersion = 123;
constexpr int ControlSetMaxProtoVersion = 124;
constexpr int ControlGetTlsExtStatusType = 127;
constexpr int ControlGetMinProtoVersion = 130;
constexpr int ControlGetMaxProtoVersion = 131;
constexpr int ControlGetSignatureNid = 132;
constexpr int Dtls1Version = 0xFEFF;
constexpr int StateConnectBefore = 0x5000;
constexpr int StateAcceptBefore = 0x6000;
constexpr std::int64_t DtlsMinimumMtu = 228;
constexpr std::int64_t MinimumSendFragment = 512;
constexpr std::int64_t MaximumPlainLength = 16384;

LibreSslSsl& Connection(LibreSslSsl* ssl, const char* function) {
    if (!ssl) GuestFault_nid_no_patch(function);
    return *ssl;
}

LibreSslSslInternal& Internal(LibreSslSsl* ssl, const char* function) {
    LibreSslSsl& connection = Connection(ssl, function);
    if (!connection.internal) GuestFault_nid_no_patch(function);
    return *connection.internal;
}

const SslMethodInternal& Method(const LibreSslSsl& connection, const char* function) {
    const auto* method = static_cast<const SslMethod*>(connection.method);
    if (!method || !method->internal) throw std::invalid_argument(std::string(function) + ": null method");
    return *method->internal;
}

const Ssl3StateInternal* Ssl3Internal(const LibreSslSsl& connection, const char* function) {
    const auto* state = static_cast<const Ssl3State*>(connection.s3);
    if (!state) return nullptr;
    if (!state->internal) throw std::invalid_argument(std::string(function) + ": null SSL3 state");
    return state->internal;
}

const Ssl3State& RequiredSsl3(const LibreSslSsl& connection, const char* function) {
    const auto* state = static_cast<const Ssl3State*>(connection.s3);
    if (!state) throw std::invalid_argument(std::string(function) + ": null SSL3 state");
    return *state;
}

Ssl3StateInternal& RequiredSsl3Internal(const LibreSslSsl& connection, const char* function) {
    const Ssl3State& state = RequiredSsl3(connection, function);
    if (!state.internal) throw std::invalid_argument(std::string(function) + ": null SSL3 state");
    return *state.internal;
}

static_assert(offsetof(LibreSslCert, dhTemporaryAuto) == 48 && offsetof(LibreSslCert, ecdhTemporaryAuto) == 72);

std::int64_t SetCertificateAuto(LibreSslSsl* ssl, int LibreSslCert::* field, std::int64_t argument, const char* function) {
    const LibreSslSsl& connection = Connection(ssl, function);
    Method(connection, function);
    auto* const certificate = static_cast<LibreSslCert*>(connection.cert);
    const int value = static_cast<int>(argument);
    const int savedErrno = errno;
    const bool written = certificate && GuestCopyOut_nid_no_patch(&(certificate->*field), &value, sizeof(value));
    errno = savedErrno;
    if (!written) GuestFault_nid_no_patch(function);
    return 1;
}

bool Ssl3ControlNotModelled(int command) {
    switch (command) {
    case ControlSetTmpRsa:
    case ControlSetTmpDh:
    case ControlSetTmpEcdh:
    case ControlSetTmpRsaCallback:
    case ControlSetTmpDhCallback:
    case ControlSetTmpEcdhCallback:
    case ControlSetTlsExtStatusType:
    case ControlGetTlsExtStatusExtensions:
    case ControlSetTlsExtStatusExtensions:
    case ControlGetTlsExtStatusIds:
    case ControlSetTlsExtStatusIds:
    case ControlGetTlsExtStatusResponse:
    case ControlSetTlsExtStatusResponse:
    case ControlSetGroups:
    case ControlSetGroupsList:
    case ControlGetServerTmpKey:
    case ControlSetChain:
    case ControlAddChainCert:
    case ControlGetSharedGroup:
    case ControlGetPeerSignatureNid:
    case ControlGetChainCerts:
    case ControlSetMinProtoVersion:
    case ControlSetMaxProtoVersion:
    case ControlGetTlsExtStatusType:
    case ControlGetMinProtoVersion:
    case ControlGetMaxProtoVersion:
    case ControlGetSignatureNid:
        return true;
    default:
        return false;
    }
}

constexpr int MinimumNodes = 4;
constexpr int CryptoLibrary = 15;
constexpr int AnyFunction = 0xfff;
constexpr int MallocFailure = 65;

LibreSslStack* NewExDataStack() {
    auto* const stack = static_cast<LibreSslStack*>(malloc_nid_postfix(sizeof(LibreSslStack)));
    if (!stack) return nullptr;
    stack->data = static_cast<char**>(malloc_nid_postfix(MinimumNodes * sizeof(char*)));
    if (!stack->data) {
        free_nid_postfix(stack);
        return nullptr;
    }
    for (int index = 0; index < MinimumNodes; ++index) stack->data[index] = nullptr;
    stack->num = 0;
    stack->sorted = 0;
    stack->numAlloc = MinimumNodes;
    stack->comp = nullptr;
    return stack;
}

void ValidateExDataStack(const LibreSslStack* stack, const char* function) {
    if (!stack->data || stack->num < 0 || stack->numAlloc < MinimumNodes || stack->num > stack->numAlloc) {
        NotImplemented_nid_no_patch(function);
    }
}

bool PushExData(LibreSslStack* stack, void* value, const char* function) {
    ValidateExDataStack(stack, function);
    if (stack->numAlloc - stack->num <= 1) {
        if (stack->numAlloc > std::numeric_limits<int>::max() / 2) NotImplemented_nid_no_patch(function);
        auto* const grown = static_cast<char**>(realloc_nid_postfix(stack->data,
            static_cast<std::size_t>(stack->numAlloc) * 2 * sizeof(char*)));
        if (!grown) return false;
        stack->data = grown;
        stack->numAlloc *= 2;
    }
    stack->data[stack->num] = static_cast<char*>(value);
    ++stack->num;
    stack->sorted = 0;
    return true;
}

template <typename T>
T ReadGuest(const T* source, const char* function) {
    T value{};
    const int savedErrno = errno;
    const bool ok = source && GuestCopyIn_nid_no_patch(&value, source, sizeof(T));
    errno = savedErrno;
    if (!ok) GuestFault_nid_no_patch(function);
    return value;
}

template <typename T>
void WriteGuest(T* destination, const T& value, const char* function) {
    const int savedErrno = errno;
    const bool ok = destination && GuestCopyOut_nid_no_patch(destination, &value, sizeof(T));
    errno = savedErrno;
    if (!ok) GuestFault_nid_no_patch(function);
}

}

extern "C" {

void* APS5_VABI SSL_get_SSL_CTX_nid_postfix(const LibreSslSsl* ssl) {
    return ReadGuestField(ssl, &LibreSslSsl::ctx, __func__);
}

void* APS5_VABI SSL_get_rbio_nid_postfix(const LibreSslSsl* ssl) {
    return ReadGuestField(ssl, &LibreSslSsl::rbio, __func__);
}

void* APS5_VABI SSL_get_wbio_nid_postfix(const LibreSslSsl* ssl) {
    return ReadGuestField(ssl, &LibreSslSsl::wbio, __func__);
}

int APS5_VABI SSL_version_nid_postfix(const LibreSslSsl* ssl) {
    return ReadGuestField(ssl, &LibreSslSsl::version, __func__);
}

int APS5_VABI SSL_check_private_key_nid_postfix(const LibreSslSsl* ssl) {
    if (!ssl) {
        LibreSslPutError_nid_no_patch(20, 0xfff, 67);
        return 0;
    }
    NotImplemented_nid_no_patch(__func__);
}

std::int64_t APS5_VABI SSL_get_verify_result_nid_postfix(const LibreSslSsl* ssl) {
    if (!ssl) GuestFault_nid_no_patch(__func__);
    std::int64_t verifyResult = 0;
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(
        &verifyResult, reinterpret_cast<const unsigned char*>(ssl) + offsetof(LibreSslSsl, verifyResult),
        sizeof(verifyResult));
    errno = savedErrno;
    if (!copied) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    return verifyResult;
}

int APS5_VABI SSL_get_shutdown_nid_postfix(const LibreSslSsl* ssl) {
    return ReadGuestField(GuestInternalPointer(ssl, __func__), &LibreSslSslInternal::shutdown, __func__);
}

int APS5_VABI SSL_want_nid_postfix(const LibreSslSsl* ssl) {
    return ReadGuestField(GuestInternalPointer(ssl, __func__), &LibreSslSslInternal::rwstate, __func__);
}

void APS5_VABI SSL_set_verify_nid_postfix(LibreSslSsl* ssl, int mode, void* callback) {
    if (!ssl) GuestFault_nid_no_patch(__func__);
    if (!GuestWritable_nid_no_patch(reinterpret_cast<std::byte*>(ssl) + offsetof(LibreSslSsl, verifyMode), sizeof(mode))) GuestFault_nid_no_patch(__func__);
    if (callback) {
        LibreSslSslInternal* const internal = GuestInternalPointer(ssl, __func__);
        WriteGuestField(internal, &LibreSslSslInternal::verifyCallback, callback, __func__);
    }
    WriteGuestField(ssl, &LibreSslSsl::verifyMode, mode, __func__);
}

void APS5_VABI SSL_get0_alpn_selected_nid_postfix(const LibreSslSsl* ssl, const unsigned char** data, unsigned int* length) {
    if (!data || !length) throw std::invalid_argument(std::string(__func__) + ": null output");
    const auto* const s3 = static_cast<const Ssl3State*>(ReadGuestField(ssl, &LibreSslSsl::s3, __func__));
    const Ssl3StateInternal* state = nullptr;
    if (s3) {
        state = ReadGuestField(s3, &Ssl3State::internal, __func__);
        if (!state) throw std::invalid_argument(std::string(__func__) + ": null SSL3 state");
    }
    const unsigned char* const selected = state ? ReadGuestField(state, &Ssl3StateInternal::alpnSelected, __func__) : nullptr;
    const unsigned int selectedLength = state ? ReadGuestField(state, &Ssl3StateInternal::alpnSelectedLength, __func__) : 0;
    const int savedErrno = errno;
    const bool written = GuestWritable_nid_no_patch(data, sizeof(*data)) && GuestWritable_nid_no_patch(length, sizeof(*length))
        && GuestCopyOut_nid_no_patch(data, &selected, sizeof(selected)) && GuestCopyOut_nid_no_patch(length, &selectedLength, sizeof(selectedLength));
    errno = savedErrno;
    if (!written) throw std::invalid_argument(std::string(__func__) + ": unwritable output");
}

void APS5_VABI SSL_set_connect_state_nid_postfix(LibreSslSsl* ssl) {
    LibreSslSsl& connection = Connection(ssl, __func__);
    LibreSslSslInternal& internal = Internal(ssl, __func__);
    const SslMethodInternal& method = Method(connection, __func__);
    connection.server = 0;
    internal.shutdown = 0;
    internal.state = StateConnectBefore;
    internal.handshakeFunc = method.connect;
    LibreSslClearCipherState_nid_no_patch(connection, internal, __func__);
}

void APS5_VABI SSL_set_accept_state_nid_postfix(LibreSslSsl* ssl) {
    LibreSslSsl& connection = Connection(ssl, __func__);
    LibreSslSslInternal& internal = Internal(ssl, __func__);
    const SslMethodInternal& method = Method(connection, __func__);
    connection.server = 1;
    internal.shutdown = 0;
    internal.state = StateAcceptBefore;
    internal.handshakeFunc = method.accept;
    LibreSslClearCipherState_nid_no_patch(connection, internal, __func__);
}

std::int64_t APS5_VABI SSL_ctrl_nid_postfix(LibreSslSsl* ssl, int command, std::int64_t argument, void* pointer) {
    switch (command) {
    case ControlGetReadAhead:
        return Internal(ssl, __func__).readAhead;
    case ControlSetReadAhead: {
        LibreSslSslInternal& internal = Internal(ssl, __func__);
        const int previous = internal.readAhead;
        internal.readAhead = static_cast<int>(argument);
        return previous;
    }
    case ControlSetMessageCallbackArgument:
        Internal(ssl, __func__).msgCallbackArg = pointer;
        return 1;
    case ControlOptions:
        return static_cast<std::int64_t>(Internal(ssl, __func__).options |= static_cast<std::uint64_t>(argument));
    case ControlClearOptions:
        return static_cast<std::int64_t>(Internal(ssl, __func__).options &= ~static_cast<std::uint64_t>(argument));
    case ControlMode:
        return static_cast<std::int64_t>(Internal(ssl, __func__).mode |= static_cast<std::uint64_t>(argument));
    case ControlClearMode:
        return static_cast<std::int64_t>(Internal(ssl, __func__).mode &= ~static_cast<std::uint64_t>(argument));
    case ControlGetMaxCertList:
        return Internal(ssl, __func__).maxCertList;
    case ControlSetMaxCertList: {
        LibreSslSslInternal& internal = Internal(ssl, __func__);
        const std::int64_t previous = internal.maxCertList;
        internal.maxCertList = argument;
        return previous;
    }
    case ControlSetMtu: {
        if (argument < DtlsMinimumMtu) return 0;
        const LibreSslSsl& connection = Connection(ssl, __func__);
        if (Method(connection, __func__).version != Dtls1Version) return 0;
        const auto* state = static_cast<const Dtls1State*>(connection.d1);
        if (!state || !state->internal) throw std::invalid_argument(std::string(__func__) + ": null DTLS state");
        state->internal->mtu = static_cast<std::uint32_t>(argument);
        return argument;
    }
    case ControlSetMaxSendFragment:
        if (argument < MinimumSendFragment || argument > MaximumPlainLength) return 0;
        Connection(ssl, __func__).maxSendFragment = static_cast<unsigned int>(argument);
        return 1;
    case ControlGetRenegotiationInfoSupport: {
        const Ssl3StateInternal* state = Ssl3Internal(Connection(ssl, __func__), __func__);
        return state ? state->sendConnectionBinding : 0;
    }
    case ControlSetTlsExtHostName:
        return LibreSslSetTlsExtHostName_nid_no_patch(Connection(ssl, __func__), argument, pointer);
    case ControlNeedTmpRsa:
    case ControlGetClientCertRequest:
        Method(Connection(ssl, __func__), __func__);
        return 0;
    case ControlGetSessionReused:
        Method(Connection(ssl, __func__), __func__);
        return Internal(ssl, __func__).hit;
    case ControlGetNumRenegotiations:
    case ControlClearNumRenegotiations:
    case ControlGetTotalRenegotiations: {
        const LibreSslSsl& connection = Connection(ssl, __func__);
        Method(connection, __func__);
        Ssl3StateInternal& state = RequiredSsl3Internal(connection, __func__);
        if (command == ControlGetTotalRenegotiations) return state.totalRenegotiations;
        const int count = state.numRenegotiations;
        if (command == ControlClearNumRenegotiations) state.numRenegotiations = 0;
        return count;
    }
    case ControlGetFlags: {
        const LibreSslSsl& connection = Connection(ssl, __func__);
        Method(connection, __func__);
        return static_cast<int>(RequiredSsl3(connection, __func__).flags);
    }
    case ControlSetDhAuto:
        return SetCertificateAuto(ssl, &LibreSslCert::dhTemporaryAuto, argument, __func__);
    case ControlSetEcdhAuto:
        return SetCertificateAuto(ssl, &LibreSslCert::ecdhTemporaryAuto, argument, __func__);
    case ControlSetTlsExtDebugArgument:
        Method(Connection(ssl, __func__), __func__);
        Internal(ssl, __func__).tlsextDebugArg = pointer;
        return 1;
    default: {
        const SslMethodInternal& method = Method(Connection(ssl, __func__), __func__);
        const bool dtlsCommand = method.version == Dtls1Version && command >= DtlsControlGetTimeout && command <= DtlsControlListen;
        if (dtlsCommand || Ssl3ControlNotModelled(command))
            NotImplemented_nid_no_patch(("SSL_ctrl: command " + std::to_string(command)).c_str());
        return 0;
    }
    }
}

int APS5_VABI SSL_set_ex_data_nid_postfix(LibreSslSsl* ssl, int index, void* value) {
    LibreSslSslInternal* const internal = GuestInternalPointer(ssl, __func__);
    auto* const stackSlot = reinterpret_cast<void**>(reinterpret_cast<std::byte*>(internal) + offsetof(LibreSslSslInternal, exData) + offsetof(LibreSslExData, stack));
    auto* stack = static_cast<LibreSslStack*>(ReadGuest(stackSlot, __func__));
    if (!stack) {
        stack = NewExDataStack();
        if (!stack) {
            LibreSslPutError_nid_no_patch(CryptoLibrary, AnyFunction, MallocFailure);
            return 0;
        }
        void* const stackPtr = stack;
        WriteGuest(stackSlot, stackPtr, __func__);
    } else {
        ValidateExDataStack(stack, __func__);
    }
    while (ReadGuest(&stack->num, __func__) <= index) {
        if (!PushExData(stack, nullptr, __func__)) {
            LibreSslPutError_nid_no_patch(CryptoLibrary, AnyFunction, MallocFailure);
            return 0;
        }
    }
    if (index >= 0 && index < ReadGuest(&stack->num, __func__)) {
        char** const data = ReadGuest(&stack->data, __func__);
        char* const entry = static_cast<char*>(value);
        WriteGuest(data + index, entry, __func__);
    }
    return 1;
}

void* APS5_VABI SSL_get_ex_data_nid_postfix(const LibreSslSsl* ssl, int index) {
    const LibreSslSslInternal* const internal = GuestInternalPointer(ssl, __func__);
    const auto* const stackSlot = reinterpret_cast<void* const*>(reinterpret_cast<const std::byte*>(internal) + offsetof(LibreSslSslInternal, exData) + offsetof(LibreSslExData, stack));
    const auto* const stack = static_cast<const LibreSslStack*>(ReadGuest(stackSlot, __func__));
    if (!stack || index >= sk_num_nid_postfix(stack)) return nullptr;
    return sk_value_nid_postfix(stack, index);
}

void* APS5_VABI SSL_get0_param_nid_postfix(const LibreSslSsl* ssl) {
    return ReadGuestField(ssl, &LibreSslSsl::param, __func__);
}

const char* APS5_VABI SSL_get_servername_nid_postfix(const LibreSslSsl* ssl, int type) {
    if (type != TlsextNametypeHostName) return nullptr;
    const auto* const session = static_cast<const unsigned char*>(ReadGuestField(ssl, &LibreSslSsl::session, __func__));
    const char* const tlsextHostname = ReadGuestField(ssl, &LibreSslSsl::tlsextHostname, __func__);
    if (session && !tlsextHostname) {
        const char* hostname = nullptr;
        const int savedErrno = errno;
        const bool ok = GuestCopyIn_nid_no_patch(&hostname, session + SessionTlsextHostnameOffset, sizeof(hostname));
        errno = savedErrno;
        if (!ok) GuestFault_nid_no_patch(__func__);
        return hostname;
    }
    return tlsextHostname;
}

}
