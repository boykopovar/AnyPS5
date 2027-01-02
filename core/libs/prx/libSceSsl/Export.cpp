#include "prx/libSceSsl/include/Ssl.hpp"
#ifdef _WIN32
#include <winsock2.h>
#else
#include <sys/socket.h>
#endif
#include <cerrno>

#include "SslTypes.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libkernel/Socket/include/SocketPoll.hpp"
#include "prx/libkernel/include/Api.hpp"

#include <mbedtls/asn1.h>
#include <mbedtls/base64.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/error.h>
#include <mbedtls/md.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/oid.h>
#include <mbedtls/pem.h>
#include <mbedtls/pk.h>
#include <mbedtls/platform.h>
#include <mbedtls/platform_util.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>

#include "prx/libSceSsl/MbedSocketIo.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

constexpr int ErrorNotFound = static_cast<int>(0x8095f004);
constexpr int ErrorInvalidArg = static_cast<int>(0x8095177a);
constexpr int ErrorInvalidId = static_cast<int>(0x8095f006);
constexpr int ErrorInvalidCert = static_cast<int>(0x8095f00a);

struct ErrnoGuard {
    int saved{errno};
    ~ErrnoGuard() { errno = saved; }
};

template <typename T>
bool CopyGuestIn(T& dst, const void* src) {
    const ErrnoGuard guard;
    return GuestCopyIn_nid_no_patch(&dst, src, sizeof(T));
}

template <typename T>
bool CopyGuestOut(void* dst, const T& src) {
    const ErrnoGuard guard;
    return GuestCopyOut_nid_no_patch(dst, &src, sizeof(T));
}

bool CopyGuestInBytes(void* dst, const void* src, std::size_t bytes) {
    const ErrnoGuard guard;
    return GuestCopyIn_nid_no_patch(dst, src, bytes);
}

bool CopyGuestOutBytes(void* dst, const void* src, std::size_t bytes) {
    const ErrnoGuard guard;
    return GuestCopyOut_nid_no_patch(dst, src, bytes);
}

bool CopyGuestCString(std::string& dst, const char* src, std::size_t maximum) {
    const ErrnoGuard guard;
    return CopyGuestString_nid_no_patch(src, maximum, dst) == 0;
}
constexpr int ErrorCnCheck = static_cast<int>(0x8095f00b);
constexpr int ErrorUnknownCa = static_cast<int>(0x8095f00c);
constexpr int ErrorNotAfterCheck = static_cast<int>(0x8095f00d);
constexpr int ErrorNotBeforeCheck = static_cast<int>(0x8095f00e);
constexpr int ErrorEagain = static_cast<int>(0x8095f00f);
constexpr int ErrorFatalAlert = static_cast<int>(0x8095f010);
constexpr int ErrorBusy = static_cast<int>(0x8095f012);
constexpr int ErrorWantPollIn = static_cast<int>(0x8095f013);
constexpr int ErrorWantPollOut = static_cast<int>(0x8095f014);
constexpr int ErrorSocketClosed = static_cast<int>(0x8095170d);
constexpr int ErrorOutOfMemory = static_cast<int>(0x809517d5);
constexpr int ErrorCallbackCheck = static_cast<int>(0x8095f0fd);
constexpr int ErrorInvalidValue = static_cast<int>(0x8095f007);
constexpr int ErrorBadLength = static_cast<int>(0x80951773);
constexpr int ErrorBadRecord = static_cast<int>(0x80951d55);
constexpr int ErrorNotTls = static_cast<int>(0x80951d78);
constexpr int ErrorNetBadDescriptor = static_cast<int>(0x80410109);
constexpr int ErrorNetPipe = static_cast<int>(0x80410120);
constexpr int ErrorNetReset = static_cast<int>(0x80410136);
constexpr int ErrorKernelInvalid = static_cast<int>(0x80020016);
constexpr std::uint32_t FlagServerVerify = 0x1;
constexpr std::uint32_t DetailChain = 0x2;
constexpr std::uint32_t FlagCnCheck = 0x4;
constexpr std::uint32_t FlagNotAfterCheck = 0x8;
constexpr std::uint32_t FlagNotBeforeCheck = 0x10;
constexpr std::uint32_t FlagKnownCaCheck = 0x20;
constexpr std::uint32_t VerifyOptionMask = 0x3f;
constexpr std::uint32_t DisableVerifyOptionMask = VerifyOptionMask | 0x2000;
constexpr std::uint32_t InitialVerifyOptions = FlagServerVerify | FlagCnCheck | FlagKnownCaCheck;

constexpr std::int64_t TicksPerSecond = 1000000;
constexpr std::int64_t TicksPerMinute = 60 * TicksPerSecond;
constexpr std::int64_t TicksPerHour = 60 * TicksPerMinute;
constexpr std::int64_t TicksPerDay = 24 * TicksPerHour;
constexpr std::int64_t UnixEpochDays = 719162;

std::int64_t DaysFromCivil(std::int64_t year, unsigned month, unsigned day) {
    year -= month <= 2;
    const std::int64_t era = (year >= 0 ? year : year - 399) / 400;
    const auto yearOfEra = static_cast<unsigned>(year - era * 400);
    const unsigned dayOfYear = (153 * (month > 2 ? month - 3 : month + 9) + 2) / 5 + day - 1;
    const unsigned dayOfEra = yearOfEra * 365 + yearOfEra / 4 - yearOfEra / 100 + dayOfYear;
    return era * 146097 + static_cast<std::int64_t>(dayOfEra) - 719468 + UnixEpochDays;
}

std::uint64_t TimeToTick(const mbedtls_x509_time& time) {
    return static_cast<std::uint64_t>(DaysFromCivil(time.year, time.mon, time.day)) * TicksPerDay
        + time.hour * TicksPerHour + time.min * TicksPerMinute + time.sec * TicksPerSecond;
}

struct Pool {
    std::size_t size, current = 0, peak = 0;
    std::mutex mutex;
};

struct alignas(std::max_align_t) Allocation {
    Pool* pool;
    std::size_t size;
};

thread_local Pool* currentPool = nullptr;
thread_local bool currentPoolExhausted = false;

void* PoolCalloc(std::size_t count, std::size_t size) noexcept {
    if (!currentPool) return nullptr;
    if (size && count > std::numeric_limits<std::size_t>::max() / size) {
        currentPoolExhausted = true;
        return nullptr;
    }
    const auto bytes = count * size;
    std::lock_guard lock(currentPool->mutex);
    if (bytes > currentPool->size - currentPool->current || bytes > std::numeric_limits<std::size_t>::max() - sizeof(Allocation)) {
        currentPoolExhausted = true;
        return nullptr;
    }
    auto* allocation = static_cast<Allocation*>(std::calloc(1, sizeof(Allocation) + bytes));
    if (!allocation) {
        currentPoolExhausted = true;
        return nullptr;
    }
    allocation->pool = currentPool;
    allocation->size = bytes;
    currentPool->current += bytes;
    currentPool->peak = std::max(currentPool->peak, currentPool->current);
    return allocation + 1;
}

void PoolFree(void* pointer) noexcept {
    if (!pointer) return;
    auto* allocation = static_cast<Allocation*>(pointer) - 1;
    {
        std::lock_guard lock(allocation->pool->mutex);
        allocation->pool->current -= allocation->size;
    }
    mbedtls_platform_zeroize(pointer, allocation->size);
    std::free(allocation);
}

struct PoolScope {
    Pool* previous;
    bool previousExhausted;
    explicit PoolScope(Pool& pool)
        : previous(std::exchange(currentPool, &pool)), previousExhausted(std::exchange(currentPoolExhausted, false)) {}
    ~PoolScope() {
        currentPool = previous;
        currentPoolExhausted = previousExhausted;
    }
};

struct PoolDeleter {
    void operator()(std::uint8_t* bytes) const { PoolFree(bytes); }
};

using Block = std::unique_ptr<std::uint8_t, PoolDeleter>;

Block Allocate(std::size_t size) {
    Block block(static_cast<std::uint8_t*>(PoolCalloc(1, std::max<std::size_t>(1, size))));
    if (!block) throw std::bad_alloc();
    return block;
}

std::size_t Add(std::size_t left, std::size_t right) {
    if (right > std::numeric_limits<std::size_t>::max() - left) throw std::length_error("SSL allocation size overflow");
    return left + right;
}

void CheckBackend(int error, const char* message) {
    if (error == 0) return;
    if (currentPool && currentPoolExhausted) throw std::bad_alloc();
    throw std::invalid_argument(message);
}

struct CertificateChain;

struct CertificateHandle {
    std::weak_ptr<CertificateChain> owner;
    const mbedtls_x509_crt* certificate;
};

struct CertificateChain {
    mbedtls_x509_crt root;
    std::vector<CertificateHandle*> handles;
    CertificateChain() { mbedtls_x509_crt_init(&root); }
    ~CertificateChain() { mbedtls_x509_crt_free(&root); }
};

Pool systemRootPool{std::numeric_limits<std::size_t>::max() / 2};

std::string SystemCaListPath() {
    const char* const word = sceKernelGetFsSandboxRandomWord();
    if (word == nullptr) throw std::runtime_error("SSL: the sandbox word for the system CA list is not available");
    return std::string("/") + word + "/common/cert/CA_LIST.cer";
}

std::string ReadSystemCaList(const std::string& path) {
    const int descriptor = sceKernelOpen(path.c_str(), 0, 0);
    if (descriptor < 0) throw std::runtime_error("SSL: cannot open the system CA list " + path);
    std::string text;
    std::array<char, 16384> buffer{};
    for (;;) {
        const auto count = sceKernelRead(descriptor, buffer.data(), buffer.size());
        if (count < 0) {
            sceKernelClose(descriptor);
            throw std::runtime_error("SSL: reading the system CA list failed");
        }
        if (count == 0) break;
        text.append(buffer.data(), static_cast<std::size_t>(count));
    }
    sceKernelClose(descriptor);
    return text;
}

const mbedtls_x509_crt* SystemRoots() {
    static const std::unique_ptr<CertificateChain> roots = [] {
        const auto path = SystemCaListPath();
        const auto text = ReadSystemCaList(path);
        if (text.empty()) throw std::runtime_error("SSL: the system CA list " + path + " is empty");
        auto chain = std::make_unique<CertificateChain>();
        PoolScope scope(systemRootPool);
        const int result = mbedtls_x509_crt_parse(&chain->root, reinterpret_cast<const unsigned char*>(text.c_str()), text.size() + 1);
        if (result < 0 && currentPoolExhausted) throw std::bad_alloc();
        if (result < 0 || !chain->root.raw.p) throw std::runtime_error("SSL: the system CA list " + path + " has no certificate");
        return chain;
    }();
    return &roots->root;
}

struct PrivateKey {
    mbedtls_pk_context key;
    PrivateKey() { mbedtls_pk_init(&key); }
    ~PrivateKey() { mbedtls_pk_free(&key); }
};

struct Random {
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context drbg;
    Random() {
        mbedtls_entropy_init(&entropy);
        mbedtls_ctr_drbg_init(&drbg);
    }
    ~Random() {
        mbedtls_ctr_drbg_free(&drbg);
        mbedtls_entropy_free(&entropy);
    }
    void Seed() {
        CheckBackend(mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &entropy, nullptr, 0), "SSL random generator initialization failed");
    }
};

struct EncodedPrivateKey {
    Block bytes;
    std::size_t size;
};

struct Identity {
    std::shared_ptr<CertificateChain> chain;
    std::shared_ptr<EncodedPrivateKey> key;
};

struct Snapshot {
    Block data;
    std::vector<std::shared_ptr<CertificateChain>> certificates;
    std::size_t count;
};

struct CertNameEntry {
    std::string oid;
    std::string value;
};

struct CertName {
    void* certificate = nullptr;
    bool subject = false;
    std::weak_ptr<CertificateChain> owner;
    std::vector<CertNameEntry> entries;
};

struct Context {
    Pool pool;
    std::vector<std::shared_ptr<CertificateChain>> authorities;
    std::shared_ptr<Identity> identity;
    std::vector<std::unique_ptr<CertificateHandle>> certificateHandles;
    std::vector<std::pair<void*, Snapshot>> caLists;
    std::vector<std::pair<void*, Snapshot>> caCerts;
    std::vector<std::pair<void*, std::unique_ptr<CertName>>> certNames;
    explicit Context(std::size_t size) : pool{size, 0, 0, {}} {}
};

template <typename K, typename V>
class FlatMap {
public:
    bool empty() const noexcept { return entries.empty(); }
    std::size_t size() const noexcept { return entries.size(); }

    V* find(const std::type_identity_t<K>& key) noexcept {
        for (auto& entry : entries) {
            if (entry.first == key) return &entry.second;
        }
        return nullptr;
    }

    const V* find(const std::type_identity_t<K>& key) const noexcept {
        for (const auto& entry : entries) {
            if (entry.first == key) return &entry.second;
        }
        return nullptr;
    }

    bool contains(const std::type_identity_t<K>& key) const noexcept {
        return find(key) != nullptr;
    }

    V& at(const std::type_identity_t<K>& key) {
        if (auto* found = find(key)) return *found;
        throw std::out_of_range("FlatMap::at");
    }

    const V& at(const std::type_identity_t<K>& key) const {
        if (const auto* found = find(key)) return *found;
        throw std::out_of_range("FlatMap::at");
    }

    template <typename... Args>
    void emplace(K key, Args&&... args) {
        if (find(key) != nullptr) return;
        entries.emplace_back(std::piecewise_construct, std::forward_as_tuple(std::move(key)),
                             std::forward_as_tuple(std::forward<Args>(args)...));
    }

    bool erase(const std::type_identity_t<K>& key) noexcept {
        for (std::size_t i = 0; i < entries.size(); ++i) {
            if (entries[i].first == key) {
                if (i + 1 != entries.size()) entries[i] = std::move(entries.back());
                entries.pop_back();
                return true;
            }
        }
        return false;
    }

    template <typename Pred>
    void erase_if(Pred pred) {
        std::erase_if(entries, pred);
    }

private:
    std::vector<std::pair<K, V>> entries;
};

template <typename K, typename V>
V* FindEntry(std::vector<std::pair<K, V>>& entries, const std::type_identity_t<K>& key) noexcept {
    for (auto& entry : entries) {
        if (entry.first == key) return &entry.second;
    }
    return nullptr;
}

template <typename K, typename V>
bool EraseEntry(std::vector<std::pair<K, V>>& entries, const std::type_identity_t<K>& key) noexcept {
    for (std::size_t i = 0; i < entries.size(); ++i) {
        if (entries[i].first == key) {
            if (i + 1 != entries.size()) entries[i] = std::move(entries.back());
            entries.pop_back();
            return true;
        }
    }
    return false;
}
enum class Operation { Connect, Read, Write, Close };

struct SavedSession;

struct VerifyRecord {
    std::atomic<int> error{0};
    std::atomic<std::uint32_t> detail{0};
    std::atomic<bool> accepted{false};
};

struct Session {
    int contextHandle;
    std::shared_ptr<Context> context;
    std::shared_ptr<Identity> identity;
    std::shared_ptr<CertificateChain> peer;
    std::vector<void*> peerHandles;
    std::shared_ptr<void> socketOwner;
    std::uintptr_t socket;
    std::mutex mutex;
    int hostError = 0;
    bool singleTransfer = false;
    std::uint32_t verifyOptions = 0;
    std::vector<std::string> alpnStrings;
    std::vector<const char*> alpnList;
    std::string alpnSelected;
    Block peekBuffer;
    std::size_t peekOffset = 0;
    std::size_t peekSize = 0;
    std::size_t queuedWrite = 0;
    bool handshaken = false;
    bool verifying = false;
    bool verified = false;
    bool closed = false;
    bool ended = false;
    bool reset = false;
    bool gone = false;
    int verifyResult = 0;
    bool callbackRejected = false;
    unsigned int failedOptions = 0;
    std::shared_ptr<SavedSession> offered;
    std::shared_ptr<VerifyRecord> record = std::make_shared<VerifyRecord>();
    Random random;
    PrivateKey privateKey;
    mbedtls_x509_crt authorities;
    mbedtls_x509_crt* linkedSystemRoots = nullptr;
    mbedtls_ssl_config config;
    mbedtls_ssl_context ssl;

    Session(int handle, std::shared_ptr<Context> owner, std::shared_ptr<void> socketHolder, std::uintptr_t native)
        : contextHandle(handle), context(std::move(owner)), identity(context->identity), socketOwner(std::move(socketHolder)), socket(native) {
        mbedtls_x509_crt_init(&authorities);
        mbedtls_ssl_config_init(&config);
        mbedtls_ssl_init(&ssl);
    }

    ~Session() {
        PoolScope scope(context->pool);
        mbedtls_ssl_free(&ssl);
        mbedtls_ssl_config_free(&config);
        if (linkedSystemRoots) linkedSystemRoots->next = nullptr;
        mbedtls_x509_crt_free(&authorities);
    }

    void Configure(const std::string& host, const std::string& alpn, std::uint32_t options, const mbedtls_x509_crt* systemRoots = nullptr) {
        verifyOptions = options;
        random.Seed();
        for (const auto& chain : context->authorities)
            for (const auto* entry = &chain->root; entry; entry = entry->next)
                CheckBackend(mbedtls_x509_crt_parse_der(&authorities, entry->raw.p, entry->raw.len), "SSL CA certificate copy failed");
        auto* trusted = &authorities;
        if (systemRoots && !authorities.raw.p) {
            trusted = const_cast<mbedtls_x509_crt*>(systemRoots);
        } else if (systemRoots) {
            linkedSystemRoots = &authorities;
            while (linkedSystemRoots->next) linkedSystemRoots = linkedSystemRoots->next;
            linkedSystemRoots->next = const_cast<mbedtls_x509_crt*>(systemRoots);
        }
        CheckBackend(mbedtls_ssl_config_defaults(&config, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT),
            "SSL client configuration failed");
        mbedtls_ssl_conf_authmode(&config, MBEDTLS_SSL_VERIFY_OPTIONAL);
        mbedtls_ssl_conf_min_tls_version(&config, MBEDTLS_SSL_VERSION_TLS1_2);
        mbedtls_ssl_conf_ca_chain(&config, trusted, nullptr);
        mbedtls_ssl_conf_rng(&config, mbedtls_ctr_drbg_random, &random.drbg);
        if (identity) {
            if (!identity->chain || !identity->key) throw std::logic_error("Incomplete SSL client identity is not supported");
            const auto& encoded = *identity->key;
            auto bytes = Allocate(Add(encoded.size, 1));
            std::memcpy(bytes.get(), encoded.bytes.get(), encoded.size);
            std::size_t first = 0;
            while (first < encoded.size && (bytes.get()[first] == ' ' || bytes.get()[first] == '\r' || bytes.get()[first] == '\n' || bytes.get()[first] == '\t')) ++first;
            const auto size = first < encoded.size && bytes.get()[first] == '-' ? Add(encoded.size, 1) : encoded.size;
            CheckBackend(mbedtls_pk_parse_key(&privateKey.key, bytes.get(), size, nullptr, 0, mbedtls_ctr_drbg_random, &random.drbg), "Invalid SSL private key");
            CheckBackend(mbedtls_pk_check_pair(&identity->chain->root.pk, &privateKey.key, mbedtls_ctr_drbg_random, &random.drbg), "SSL client certificate and private key do not match");
            CheckBackend(mbedtls_ssl_conf_own_cert(&config, &identity->chain->root, &privateKey.key), "SSL client certificate setup failed");
        }
        for (std::size_t start = 0; start <= alpn.size();) {
            const auto end = alpn.find(',', start);
            const auto protocol = alpn.substr(start, end == std::string::npos ? std::string::npos : end - start);
            if (!protocol.empty()) alpnStrings.push_back(protocol);
            if (end == std::string::npos) break;
            start = end + 1;
        }
        if (!alpnStrings.empty()) {
            for (const auto& protocol : alpnStrings) alpnList.push_back(protocol.c_str());
            alpnList.push_back(nullptr);
            CheckBackend(mbedtls_ssl_conf_alpn_protocols(&config, alpnList.data()), "SSL ALPN list rejected");
        }
        CheckBackend(mbedtls_ssl_setup(&ssl, &config), "SSL connection setup failed");
        CheckBackend(mbedtls_ssl_set_hostname(&ssl, host.c_str()), "SSL host name setup failed");
        mbedtls_ssl_set_bio(&ssl, this, Send, Receive, nullptr);
    }

    static int Send(void* argument, const unsigned char* buffer, std::size_t length) {
        auto& session = *static_cast<Session*>(argument);
        return MbedSocketIo::Send(session.socketOwner, session.socket, session.hostError, buffer, length);
    }

    static int Receive(void* argument, unsigned char* buffer, std::size_t length) {
        auto& session = *static_cast<Session*>(argument);
        return MbedSocketIo::Receive(session.socketOwner, session.socket, session.hostError, buffer, length);
    }

    void Verify() {
        const auto flags = mbedtls_ssl_get_verify_result(&ssl);
        failedOptions = 0;
        if (!(verifyOptions & FlagServerVerify)) return;
        constexpr std::uint32_t optional =
            MBEDTLS_X509_BADCERT_NOT_TRUSTED | MBEDTLS_X509_BADCERT_CN_MISMATCH | MBEDTLS_X509_BADCERT_EXPIRED | MBEDTLS_X509_BADCERT_FUTURE;
        if ((verifyOptions & FlagKnownCaCheck) && (flags & ~optional)) failedOptions |= DetailChain;
        if ((verifyOptions & FlagKnownCaCheck) && (flags & MBEDTLS_X509_BADCERT_NOT_TRUSTED)) failedOptions |= FlagKnownCaCheck;
        if ((verifyOptions & FlagCnCheck) && (flags & MBEDTLS_X509_BADCERT_CN_MISMATCH)) failedOptions |= FlagCnCheck;
        if ((verifyOptions & FlagNotAfterCheck) && (flags & MBEDTLS_X509_BADCERT_EXPIRED)) failedOptions |= FlagNotAfterCheck;
        if ((verifyOptions & FlagNotBeforeCheck) && (flags & MBEDTLS_X509_BADCERT_FUTURE)) failedOptions |= FlagNotBeforeCheck;
    }

    int Code(int result, Operation operation) {
        switch (result) {
            case MBEDTLS_ERR_SSL_WANT_READ: return singleTransfer ? ErrorEagain : ErrorWantPollIn;
            case MBEDTLS_ERR_SSL_WANT_WRITE: return singleTransfer ? ErrorEagain : ErrorWantPollOut;
            case MBEDTLS_ERR_NET_CONN_RESET:
                reset = true;
                if (operation == Operation::Write) return ErrorNetPipe;
                return ErrorNetReset;
            case MBEDTLS_ERR_SSL_CONN_EOF: return operation == Operation::Connect ? ErrorSocketClosed : 0;
            case MBEDTLS_ERR_SSL_INVALID_RECORD: return operation == Operation::Connect ? ErrorNotTls : 0;
            case MBEDTLS_ERR_SSL_FATAL_ALERT_MESSAGE: return ErrorFatalAlert;
            case MBEDTLS_ERR_SSL_INVALID_MAC: return operation == Operation::Read ? ErrorBadRecord : 0;
            default: return 0;
        }
    }

    [[noreturn]] void Fail(const char* function, int error) const {
        if (currentPoolExhausted || error == MBEDTLS_ERR_SSL_ALLOC_FAILED) throw std::bad_alloc();
        char text[160];
        mbedtls_strerror(error, text, sizeof(text));
        auto message = std::string(function) + ": " + text;
        if (hostError) message += ", host socket error " + std::to_string(hostError);
        if (error == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED) {
            char detail[512];
            if (mbedtls_x509_crt_verify_info(detail, sizeof(detail), "", mbedtls_ssl_get_verify_result(&ssl)) > 0) message += ", " + std::string(detail);
        }
        throw std::runtime_error(message + "; the console's error code is unknown");
    }
};

struct SavedSession {
    std::shared_ptr<Context> context;
    mbedtls_ssl_session data;
    explicit SavedSession(std::shared_ptr<Context> owner) : context(std::move(owner)) { mbedtls_ssl_session_init(&data); }
    ~SavedSession() {
        PoolScope scope(context->pool);
        mbedtls_ssl_session_free(&data);
    }
};

constexpr int SslVersionSsl30 = 2;
constexpr int SslVersionTls12 = 5;

struct SslConnection {
    int context;
    int socket;
    std::string host;
    SslVerifyCallback verifyCallback;
    void* verifyArgument;
    std::uint32_t verifyOptions = InitialVerifyOptions;
    int minimumVersion = SslVersionTls12;
    std::string alpn;
    std::shared_ptr<Session> session;
    bool systemRoots = false;
    std::shared_ptr<SavedSession> resume;
    bool resumeOffered = false;
    bool singleTransfer = false;
    std::shared_ptr<VerifyRecord> record = std::make_shared<VerifyRecord>();
};

struct Runtime {
    std::mutex mutex;
    FlatMap<int, std::shared_ptr<Context>> contexts;
    FlatMap<int, SslConnection> connections;
    unsigned nextHandle = 1;
    Runtime() {
        if (mbedtls_platform_set_calloc_free(PoolCalloc, PoolFree) != 0)
            throw std::runtime_error("SSL allocator initialization failed");
    }
};

Runtime& State() {
    static auto* runtime = new Runtime;
    return *runtime;
}

Context& GetContext(int handle) {
    const auto* found = State().contexts.find(handle);
    if (!found) throw std::invalid_argument("Invalid SSL context");
    return *found->get();
}

SslConnection* FindConnectionEntry(int sslConnectionId) {
    return State().connections.find(sslConnectionId);
}

SslConnection* FindConnection(int sslConnectionId) {
    auto* connection = FindConnectionEntry(sslConnectionId);
    if (!connection) return nullptr;
    if (!State().contexts.contains(connection->context)) return nullptr;
    return connection;
}

SslConnection& RequireConnection(const char* function, int sslConnectionId) {
    auto* connection = FindConnection(sslConnectionId);
    if (!connection) throw std::invalid_argument(std::string(function) + ": unknown connection");
    return *connection;
}

std::uint32_t CompiledSdkVersion() {
    const auto* parameters = static_cast<const std::byte*>(ApplicationProcessParameters_nid_no_patch());
    std::uint32_t sdkVersion;
    std::memcpy(&sdkVersion, parameters + 16, sizeof(sdkVersion));
    return sdkVersion;
}

void RequireUsable(const char* function, const Session& session) {
    if (session.verifyResult != 0 && !session.callbackRejected)
        throw std::logic_error(std::string(function) + ": the connection failed verification; the console's behaviour is unknown");
}

void RegisterPeer(Session& session) {
    const auto* certificate = mbedtls_ssl_get_peer_cert(&session.ssl);
    if (!certificate || session.peer) return;
    auto chain = std::make_shared<CertificateChain>();
    for (const auto* entry = certificate; entry && entry->raw.p; entry = entry->next)
        CheckBackend(mbedtls_x509_crt_parse_der(&chain->root, entry->raw.p, entry->raw.len), "SSL peer certificate copy failed");
    std::lock_guard lock(State().mutex);
    std::vector<void*> peerHandles;
    for (const auto* entry = &chain->root; entry && entry->raw.p; entry = entry->next) {
        auto handle = std::make_unique<CertificateHandle>(CertificateHandle{chain, entry});
        peerHandles.push_back(handle.get());
        chain->handles.push_back(handle.get());
        session.context->certificateHandles.push_back(std::move(handle));
    }
    session.peerHandles = std::move(peerHandles);
    session.peer = std::move(chain);
}

struct Input {
    Block bytes;
    std::size_t size;
};

Input CopyInput(const SceSsl::Data& data) {
    if (!data.ptr || !data.size) throw std::invalid_argument("Empty SSL certificate/key data");
    auto bytes = Allocate(Add(data.size, 1));
    if (!CopyGuestInBytes(bytes.get(), data.ptr, data.size)) throw std::invalid_argument("Invalid SSL certificate/key pointer");
    auto size = data.size;
    std::size_t first = 0;
    while (first < size && (bytes.get()[first] == ' ' || bytes.get()[first] == '\r' || bytes.get()[first] == '\n' || bytes.get()[first] == '\t')) ++first;
    const bool pem = first < size && bytes.get()[first] == '-';
    if (pem) {
        if (bytes.get()[size - 1] != 0) ++size;
        if (std::memchr(bytes.get(), 0, size - 1)) throw std::invalid_argument("Embedded null in SSL PEM data");
    } else {
        auto* position = bytes.get();
        std::size_t length = 0;
        CheckBackend(mbedtls_asn1_get_tag(&position, bytes.get() + size, &length, MBEDTLS_ASN1_CONSTRUCTED | MBEDTLS_ASN1_SEQUENCE),
            "Invalid SSL DER sequence");
        if (length != static_cast<std::size_t>(bytes.get() + size - position)) throw std::invalid_argument("Trailing SSL DER data");
    }
    return {std::move(bytes), size};
}

std::shared_ptr<CertificateChain> ParseCertificate(const SceSsl::Data& data) {
    auto chain = std::make_shared<CertificateChain>();
    const auto input = CopyInput(data);
    CheckBackend(mbedtls_x509_crt_parse(&chain->root, input.bytes.get(), input.size), "Invalid SSL certificate chain");
    return chain;
}

std::size_t CertificateCount(const Context& context) {
    std::size_t count = 0;
    for (const auto& chain : context.authorities) count = Add(count, chain->handles.size());
    return count;
}

const mbedtls_x509_crt* RequireCertificate(const char* function, int sslCtxId, void* cert) {
    if (!cert) throw std::invalid_argument(std::string(function) + ": null certificate");
    auto& context = GetContext(sslCtxId);
    for (const auto& handle : context.certificateHandles) {
        if (handle.get() == cert) {
            if (handle->owner.expired() || !handle->certificate) {
                throw std::invalid_argument(std::string(function) + ": expired certificate");
            }
            return handle->certificate;
        }
    }
    throw std::invalid_argument(std::string(function) + ": unknown certificate");
}

const char* LongAttributeName(const char* shortName) {
    static constexpr std::pair<const char*, const char*> names[] = {
        {"CN", "commonName"}, {"C", "countryName"}, {"L", "localityName"}, {"ST", "stateOrProvinceName"},
        {"O", "organizationName"}, {"OU", "organizationalUnitName"}, {"SN", "surname"}, {"GN", "givenName"},
        {"DC", "domainComponent"}, {"uid", "userId"},
    };
    for (const auto& [name, longName] : names)
        if (std::strcmp(shortName, name) == 0) return longName;
    return shortName;
}

void* ExtractCertName(const char* function, int sslCtxId, void* sslCert, bool subject) {
    std::lock_guard lock(State().mutex);
    if (!sslCert || !State().contexts.contains(sslCtxId)) return nullptr;
    auto& context = GetContext(sslCtxId);
    const auto* crt = RequireCertificate(function, sslCtxId, sslCert);
    for (const auto& [handle, stored] : context.certNames) {
        if (stored->certificate == sslCert && stored->subject == subject) return handle;
    }
    const auto* name = subject ? &crt->subject : &crt->issuer;
    auto certName = std::make_unique<CertName>();
    certName->certificate = sslCert;
    certName->subject = subject;
    certName->owner = static_cast<CertificateHandle*>(sslCert)->owner;
    for (const auto* node = name; node; node = node->next) {
        if (!node->oid.p || node->oid.len == 0) continue;
        std::string oid;
        const char* shortName = nullptr;
        if (mbedtls_oid_get_attr_short_name(&node->oid, &shortName) == 0 && shortName) {
            oid = LongAttributeName(shortName);
        } else {
            char numeric[64] = {};
            if (mbedtls_oid_get_numeric_string(numeric, sizeof(numeric), &node->oid) > 0) {
                oid = numeric;
            }
        }
        std::string value;
        if (node->val.p && node->val.len > 0) {
            value.assign(reinterpret_cast<const char*>(node->val.p), node->val.len);
        }
        certName->entries.push_back({std::move(oid), std::move(value)});
    }
    auto* handle = certName.get();
    context.certNames.emplace_back(handle, std::move(certName));
    return handle;
}

}

extern "C" {

int APS5_VABI sceSslInit_nid_postfix(std::uint64_t poolSize) {
    if (poolSize == 0) return ErrorKernelInvalid;
    auto& state = State();
    std::lock_guard lock(state.mutex);
    if (state.nextHandle > static_cast<unsigned>(std::numeric_limits<int>::max())) throw std::overflow_error("SSL context handles exhausted");
    const auto handle = static_cast<int>(state.nextHandle);
    state.contexts.emplace(handle, std::make_shared<Context>(poolSize));
    ++state.nextHandle;
    return handle;
}

int APS5_VABI sceSslTerm_nid_postfix(int sslCtxId) {
    auto& state = State();
    std::lock_guard lock(state.mutex);
    if (!state.contexts.contains(sslCtxId)) return ErrorInvalidId;
    state.connections.erase_if([sslCtxId](const auto& entry) { return entry.second.context == sslCtxId; });
    state.contexts.erase(sslCtxId);
    return 0;
}

int APS5_VABI sceSslGetMemoryPoolStats(int sslCtxId, SceSsl::MemoryPoolStats* stats) {
    if (!stats) return ErrorInvalidValue;
    auto& state = State();
    std::lock_guard lock(state.mutex);
    const auto* found = state.contexts.find(sslCtxId);
    if (!found) {
        SceSsl::MemoryPoolStats zeroStats{};
        std::memset(&zeroStats, 0, sizeof(zeroStats));
        if (!CopyGuestOut(stats, zeroStats)) return ErrorInvalidValue;
        return ErrorInvalidId;
    }
    auto& pool = (*found)->pool;
    std::lock_guard poolLock(pool.mutex);
    SceSsl::MemoryPoolStats localStats{};
    std::memset(&localStats, 0, sizeof(localStats));
    localStats.poolSize = pool.size;
    localStats.maxInuseSize = pool.peak;
    localStats.currentInuseSize = pool.current;
    if (!CopyGuestOut(stats, localStats)) return ErrorInvalidValue;
    return 0;
}

int APS5_VABI sceSslLoadCert(int sslCtxId, int caCertNum, SceSsl::Data** caList, SceSsl::Data* cert, SceSsl::Data* privateKey) {
    auto& state = State();
    std::lock_guard lock(state.mutex);
    const auto* found = state.contexts.find(sslCtxId);
    if (!found) return ErrorInvalidId;
    auto& context = *(*found);
    PoolScope scope(context.pool);
    std::vector<std::shared_ptr<CertificateChain>> authorities;
    std::vector<std::unique_ptr<CertificateHandle>> handles;
    for (int index = 0; caList && index < caCertNum; ++index) {
        SceSsl::Data* entryPtr = nullptr;
        if (!CopyGuestIn(entryPtr, caList + index) || !entryPtr) throw std::invalid_argument("Missing SSL certificate descriptor");
        SceSsl::Data entryData{};
        if (!CopyGuestIn(entryData, entryPtr)) throw std::invalid_argument("Invalid SSL certificate descriptor");
        auto chain = ParseCertificate(entryData);
        for (auto* entry = &chain->root; entry; entry = entry->next) {
            auto handle = std::make_unique<CertificateHandle>(CertificateHandle{chain, entry});
            chain->handles.push_back(handle.get());
            handles.push_back(std::move(handle));
        }
        authorities.push_back(std::move(chain));
    }
    std::shared_ptr<Identity> identity = context.identity;
    bool replaceIdentity = false;
    if (cert) {
        SceSsl::Data localCert{};
        if (!CopyGuestIn(localCert, cert)) return ErrorInvalidValue;
        if (!localCert.ptr) return static_cast<int>(0x80951771);
        identity = std::make_shared<Identity>();
        identity->chain = ParseCertificate(localCert);
        replaceIdentity = true;
    }
    if (privateKey) {
        SceSsl::Data localKey{};
        if (!CopyGuestIn(localKey, privateKey)) return ErrorInvalidValue;
        if (!localKey.ptr) return static_cast<int>(0x80951771);
        auto bytes = Allocate(localKey.size);
        if (localKey.size != 0 && !CopyGuestInBytes(bytes.get(), localKey.ptr, localKey.size)) return ErrorInvalidValue;
        auto encoded = std::make_shared<EncodedPrivateKey>(EncodedPrivateKey{std::move(bytes), localKey.size});
        if (!replaceIdentity) identity = identity ? std::make_shared<Identity>(*identity) : std::make_shared<Identity>();
        identity->key = std::move(encoded);
        replaceIdentity = true;
    }
    context.authorities.reserve(Add(context.authorities.size(), authorities.size()));
    context.certificateHandles.reserve(Add(context.certificateHandles.size(), handles.size()));
    for (auto& chain : authorities) context.authorities.push_back(std::move(chain));
    for (auto& handle : handles) context.certificateHandles.push_back(std::move(handle));
    if (replaceIdentity) context.identity = std::move(identity);
    return 0;
}

int APS5_VABI sceSslUnloadCert(int sslCtxId) {
    auto& state = State();
    std::lock_guard lock(state.mutex);
    const auto* found = state.contexts.find(sslCtxId);
    if (!found) {
        return ApplicationCompiledSdkVersion() < 0x07500000 ? 0 : ErrorInvalidId;
    }
    auto& context = *(*found);
    context.authorities.clear();
    context.identity.reset();
    return 0;
}

int APS5_VABI sceSslGetCaList(int sslCtxId, SceSsl::CaList* output) {
    if (!output) return ErrorInvalidValue;
    auto& state = State();
    std::lock_guard lock(state.mutex);
    const auto* found = state.contexts.find(sslCtxId);
    if (!found) return ErrorInvalidId;
    auto& context = *(*found);
    PoolScope scope(context.pool);
    const auto count = CertificateCount(context);
    if (!count) {
        SceSsl::CaList empty{};
        std::memset(&empty, 0, sizeof(empty));
        if (!CopyGuestOut(output, empty)) return ErrorInvalidValue;
        return ErrorNotFound;
    }
    if (count > static_cast<std::size_t>(std::numeric_limits<int>::max())) throw std::length_error("Too many SSL authorities");
    Snapshot snapshot{Allocate(count * sizeof(void*)), context.authorities, count};
    auto** pointers = reinterpret_cast<void**>(snapshot.data.get());
    std::size_t index = 0;
    for (const auto& chain : snapshot.certificates) for (auto* handle : chain->handles) pointers[index++] = handle;
    context.caLists.emplace_back(pointers, std::move(snapshot));
    SceSsl::CaList result{};
    std::memset(&result, 0, sizeof(result));
    result.certs = pointers;
    result.num = static_cast<int>(count);
    if (!CopyGuestOut(output, result)) {
        EraseEntry(context.caLists, pointers);
        return ErrorInvalidValue;
    }
    return 0;
}

int APS5_VABI sceSslFreeCaList(int sslCtxId, SceSsl::CaList* list) {
    if (!list) return ErrorInvalidArg;
    SceSsl::CaList local{};
    if (!CopyGuestIn(local, list)) return ErrorInvalidArg;
    auto& state = State();
    std::lock_guard lock(state.mutex);
    auto& context = GetContext(sslCtxId);
    if (!local.certs && local.num == 0) return 0;
    const auto* found = FindEntry(context.caLists, local.certs);
    if (!found || local.num < 0 || static_cast<std::size_t>(local.num) != found->count)
        throw std::invalid_argument("Invalid SSL CA list allocation");
    EraseEntry(context.caLists, local.certs);
    SceSsl::CaList empty{};
    std::memset(&empty, 0, sizeof(empty));
    if (!CopyGuestOut(list, empty)) return ErrorInvalidArg;
    return 0;
}

int APS5_VABI sceSslGetCaCerts(int sslCtxId, SceSsl::CaCerts* output) {
    auto& state = State();
    std::lock_guard lock(state.mutex);
    const auto* found = state.contexts.find(sslCtxId);
    if (!found) return ErrorInvalidId;
    if (!output) return ErrorInvalidValue;
    auto& context = *(*found);
    PoolScope scope(context.pool);
    const auto count = CertificateCount(context);
    if (!count) {
        const SceSsl::CaCerts empty{};
        if (!CopyGuestOut(output, empty)) return ErrorInvalidValue;
        return ErrorNotFound;
    }
    if (count > std::numeric_limits<std::size_t>::max() / sizeof(SceSsl::Data)) throw std::length_error("Too many SSL authorities");
    auto total = count * sizeof(SceSsl::Data);
    for (const auto& chain : context.authorities)
        for (auto* entry = &chain->root; entry; entry = entry->next) total = Add(total, entry->raw.len);
    Snapshot snapshot{Allocate(total), {}, count};
    auto* data = reinterpret_cast<SceSsl::Data*>(snapshot.data.get());
    auto* next = snapshot.data.get() + count * sizeof(SceSsl::Data);
    std::size_t index = 0;
    for (const auto& chain : context.authorities) {
        for (auto* entry = &chain->root; entry; entry = entry->next) {
            data[index++] = {next, entry->raw.len};
            std::memcpy(next, entry->raw.p, entry->raw.len);
            next += entry->raw.len;
        }
    }
    context.caCerts.emplace_back(data, std::move(snapshot));
    const SceSsl::CaCerts result{data, count, data};
    if (!CopyGuestOut(output, result)) {
        EraseEntry(context.caCerts, data);
        return ErrorInvalidValue;
    }
    return 0;
}

int APS5_VABI sceSslFreeCaCerts(int sslCtxId, SceSsl::CaCerts* certificates) {
    if (!certificates) return ErrorInvalidArg;
    SceSsl::CaCerts local{};
    if (!CopyGuestIn(local, certificates)) return ErrorInvalidArg;
    auto& state = State();
    std::lock_guard lock(state.mutex);
    const auto* found = state.contexts.find(sslCtxId);
    if (found) {
        auto& snapshots = (*found)->caCerts;
        const auto* allocation = FindEntry(snapshots, local.pool);
        if (allocation) {
            if (local.certs != local.pool || local.num != allocation->count)
                throw std::invalid_argument("Invalid SSL CA certificate allocation");
            EraseEntry(snapshots, local.pool);
        }
    }
    const SceSsl::CaCerts empty{};
    if (!CopyGuestOut(certificates, empty)) return ErrorInvalidArg;
    return 0;
}

}

namespace {

int CreateConnection(int sslCtxId, int sockId, const char* host, bool singleTransfer) {
    if (!host) return ErrorInvalidValue;
    std::lock_guard lock(State().mutex);
    if (!State().contexts.contains(sslCtxId)) return ErrorInvalidId;
    std::string copiedHost;
    if (!CopyGuestCString(copiedHost, host, 65536u)) return ErrorInvalidValue;
    auto& state = State();
    if (state.nextHandle > static_cast<unsigned>(std::numeric_limits<int>::max())) throw std::overflow_error("SSL connection handles exhausted");
    const auto id = static_cast<int>(state.nextHandle);
    state.connections.emplace(id, SslConnection{sslCtxId, sockId, std::move(copiedHost), nullptr, nullptr});
    state.connections.at(id).singleTransfer = singleTransfer;
    ++state.nextHandle;
    return id;
}

}

extern "C" {

int APS5_VABI sceSslCreateConnection(int sslCtxId, int sockId, const char* host) {
    return CreateConnection(sslCtxId, sockId, host, false);
}

int SslTrustSystemRoots_nid_no_patch(int sslConnectionId) {
    SystemRoots();
    std::lock_guard lock(State().mutex);
    auto* connection = FindConnection(sslConnectionId);
    if (!connection) return ErrorInvalidId;
    if (connection->session) throw std::logic_error("SslTrustSystemRoots_nid_no_patch: the connection has already started");
    connection->systemRoots = true;
    return 0;
}

int APS5_VABI sceSslDeleteConnection(int sslConnectionId) {
    std::shared_ptr<Session> session;
    std::lock_guard lock(State().mutex);
    auto* connection = FindConnection(sslConnectionId);
    if (!connection) return ErrorInvalidId;
    session = std::move(connection->session);
    State().connections.erase(sslConnectionId);
    return 0;
}

int APS5_VABI sceSslSetVerifyCallback(int sslConnectionId, SslVerifyCallback cbfunc, void* userArg) {
    std::lock_guard lock(State().mutex);
    auto* connection = FindConnection(sslConnectionId);
    if (!connection) return ErrorInvalidId;
    connection->verifyCallback = cbfunc;
    connection->verifyArgument = userArg;
    return 0;
}

}

namespace {

int DetailCode(std::uint32_t detail) {
    if (detail & DetailChain) return ErrorInvalidCert;
    if (detail & FlagCnCheck) return ErrorCnCheck;
    if (detail & FlagKnownCaCheck) return ErrorUnknownCa;
    if (detail & FlagNotAfterCheck) return ErrorNotAfterCheck;
    if (detail & FlagNotBeforeCheck) return ErrorNotBeforeCheck;
    return ErrorCallbackCheck;
}

int Decide(Session& session, std::unique_lock<std::mutex>& sessionLock, SslVerifyCallback callback, void* argument) {
    auto& record = *session.record;
    const auto detail = record.detail.load();
    session.callbackRejected = false;
    if (callback && (session.verifyOptions & FlagServerVerify) && !(record.accepted && detail == 0)) {
        session.verifying = true;
        sessionLock.unlock();
        int decision;
        try {
            decision = callback(session.contextHandle, detail, session.peerHandles.data(), static_cast<int>(session.peerHandles.size()), argument);
        } catch (const std::bad_alloc&) {
            sessionLock.lock();
            session.verifying = false;
            throw;
        }
        sessionLock.lock();
        session.verifying = false;
        if (decision >= 0) {
            record.accepted = true;
            return 0;
        }
        session.callbackRejected = true;
        if (decision != -1 || CompiledSdkVersion() < 0x07500000) return decision;
    } else if (detail == 0) {
        return 0;
    }
    record.error = ErrorInvalidCert;
    return DetailCode(detail);
}

bool Resumed(const Session& session) {
    const auto* negotiated = session.ssl.MBEDTLS_PRIVATE(session);
    if (!session.offered || !negotiated) return false;
    const auto& master = session.offered->data.MBEDTLS_PRIVATE(master);
    return std::memcmp(negotiated->MBEDTLS_PRIVATE(master), master, sizeof(master)) == 0;
}

int Establish(const char* function, int sslConnectionId, std::shared_ptr<Session>& session) {
    SslVerifyCallback callback = nullptr;
    void* callbackArgument = nullptr;
    {
        auto& state = State();
        std::lock_guard lock(state.mutex);
        auto* connection = FindConnection(sslConnectionId);
        if (!connection) return ErrorInvalidId;
        if (!connection->session) {
            auto context = state.contexts.at(connection->context);
            std::shared_ptr<void> owner;
            std::uintptr_t native = 0;
            if (!KernelLookupSocketNative_nid_no_patch(connection->socket, &owner, &native)) return ErrorNetBadDescriptor;
            PoolScope scope(context->pool);
            session = std::make_shared<Session>(connection->context, std::move(context), std::move(owner), native);
            session->singleTransfer = connection->singleTransfer;
            session->record = connection->record;
            session->Configure(connection->host, connection->alpn, connection->verifyOptions, connection->systemRoots ? SystemRoots() : nullptr);
            if (connection->resume) {
                CheckBackend(mbedtls_ssl_set_session(&session->ssl, &connection->resume->data), "SSL session resumption setup failed");
                session->offered = connection->resume;
            }
            connection->resumeOffered = true;
            connection->session = session;
        } else {
            session = connection->session;
        }
        callback = connection->verifyCallback;
        callbackArgument = connection->verifyArgument;
    }
    std::unique_lock sessionLock(session->mutex);
    if (session->verifying) throw std::logic_error(std::string(function) + ": the verify callback is running");
    if (session->verified) {
        if (session->callbackRejected && callback) session->verifyResult = Decide(*session, sessionLock, callback, callbackArgument);
        return session->verifyResult;
    }
    if (session->gone) return 0;
    {
        PoolScope scope(session->context->pool);
        if (!session->handshaken) {
            const int result = mbedtls_ssl_handshake(&session->ssl);
            if (result == MBEDTLS_ERR_SSL_WANT_READ || result == MBEDTLS_ERR_SSL_WANT_WRITE) return session->Code(result, Operation::Connect);
            if (result == MBEDTLS_ERR_SSL_FATAL_ALERT_MESSAGE) {
                session->gone = true;
                return ErrorFatalAlert;
            }
            if (result != 0) {
                {
                    std::lock_guard lock(State().mutex);
                    auto* found = FindConnectionEntry(sslConnectionId);
                    if (found && found->session == session) found->session.reset();
                }
                if (const int failure = session->Code(result, Operation::Connect)) return failure;
                session->Fail(function, result);
            }
            session->handshaken = true;
            const char* selected = mbedtls_ssl_get_alpn_protocol(&session->ssl);
            session->alpnSelected = selected ? selected : "";
            if (Resumed(*session)) {
                session->verified = true;
                return 0;
            }
        }
        session->Verify();
        session->record->detail |= session->failedOptions;
        if (callback) RegisterPeer(*session);
    }
    session->verifyResult = Decide(*session, sessionLock, callback, callbackArgument);
    session->verified = true;
    if (session->verifyResult != 0 && !session->callbackRejected) {
        PoolScope scope(session->context->pool);
        mbedtls_ssl_close_notify(&session->ssl);
        session->closed = true;
    }
    return session->verifyResult;
}

}

extern "C" {

int APS5_VABI sceSslConnect(int sslConnectionId) {
    std::shared_ptr<Session> session;
    try {
        return Establish(__func__, sslConnectionId, session);
    } catch (const std::bad_alloc&) {
        return ErrorOutOfMemory;
    }
}

int APS5_VABI sceSslRead(int sslConnectionId, void* buf, size_t len, int flags) {
    if (static_cast<unsigned int>(flags) > 3) return ErrorInvalidValue;
    if (!buf && len) throw std::invalid_argument("sceSslRead: null buffer");
    std::shared_ptr<Session> session;
    if (const int code = Establish(__func__, sslConnectionId, session)) {
        if (session) {
            std::lock_guard sessionLock(session->mutex);
            RequireUsable(__func__, *session);
        }
        return code;
    }
    std::lock_guard sessionLock(session->mutex);
    if (session->gone || session->closed) return 0;
    if (session->reset) return ErrorNetReset;
    PoolScope scope(session->context->pool);
    auto* bytes = static_cast<unsigned char*>(buf);
    const auto total = std::min<std::size_t>(len, INT_MAX);
    std::size_t received = 0;
    while (received < total) {
        if (session->peekOffset < session->peekSize) {
            const auto count = std::min(total - received, session->peekSize - session->peekOffset);
            std::memcpy(bytes + received, session->peekBuffer.get() + session->peekOffset, count);
            received += count;
            if (flags == 3) break;
            session->peekOffset += count;
            if (session->peekOffset == session->peekSize) {
                session->peekOffset = 0;
                session->peekSize = 0;
                session->peekBuffer.reset();
            }
            if (flags != 0 || session->singleTransfer) break;
            continue;
        }
        if (session->ended) break;
        if (flags == 3 && !session->peekBuffer) session->peekBuffer = Allocate(MBEDTLS_SSL_IN_CONTENT_LEN);
        const int result = flags == 3
            ? mbedtls_ssl_read(&session->ssl, session->peekBuffer.get(), MBEDTLS_SSL_IN_CONTENT_LEN)
            : mbedtls_ssl_read(&session->ssl, bytes + received, total - received);
        if (result > 0 && flags == 3) {
            session->peekSize = static_cast<std::size_t>(result);
            continue;
        }
        if (result > 0) {
            received += static_cast<std::size_t>(result);
            if (flags != 0 || session->singleTransfer) break;
            continue;
        }
        if (result == 0 || result == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || result == MBEDTLS_ERR_SSL_CONN_EOF) {
            session->ended = result == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY;
            break;
        }
        const int code = session->Code(result, Operation::Read);
        if (code == 0) session->Fail(__func__, result);
        if (received) break;
        return code;
    }
    return static_cast<int>(received);
}

int SslRead_nid_no_patch(int sslConnectionId, void* buffer, std::size_t length, int flags) {
    return sceSslRead(sslConnectionId, buffer, length, flags);
}

int APS5_VABI sceSslWrite(int sslConnectionId, void* buf, size_t len, int flags) {
    if (flags != 0) return ErrorInvalidValue;
    if (!buf && len) throw std::invalid_argument("sceSslWrite: null buffer");
    std::shared_ptr<Session> session;
    if (const int code = Establish(__func__, sslConnectionId, session)) {
        if (session) {
            std::lock_guard sessionLock(session->mutex);
            RequireUsable(__func__, *session);
        }
        return code;
    }
    std::lock_guard sessionLock(session->mutex);
    if (session->gone) return ErrorSocketClosed;
    if (session->closed) throw std::logic_error("sceSslWrite: the connection was closed; the console's behaviour is unknown");
    if (session->reset) return ErrorNetPipe;
    PoolScope scope(session->context->pool);
    const auto* bytes = static_cast<const unsigned char*>(buf);
    const auto total = std::min<std::size_t>(len, INT_MAX);
    std::size_t written = 0;
    while (written < total) {
        const auto offered = total - written;
        const auto length = session->queuedWrite ? std::min(session->queuedWrite, offered) : offered;
        const int result = mbedtls_ssl_write(&session->ssl, bytes + written, length);
        if (result < 0) {
            if (result == MBEDTLS_ERR_SSL_WANT_WRITE && !session->queuedWrite)
                session->queuedWrite = std::min(offered, static_cast<std::size_t>(mbedtls_ssl_get_max_out_record_payload(&session->ssl)));
            const int code = session->Code(result, Operation::Write);
            if (code == 0) session->Fail(__func__, result);
            if (written) break;
            return code;
        }
        session->queuedWrite = 0;
        written += static_cast<std::size_t>(result);
        if (session->singleTransfer) break;
    }
    return static_cast<int>(written);
}

int APS5_VABI sceSslClose(int sslConnectionId) {
    std::shared_ptr<Session> session;
    {
        std::lock_guard lock(State().mutex);
        auto* connection = FindConnection(sslConnectionId);
        if (!connection) return ErrorInvalidId;
        session = connection->session;
    }
    if (!session) return 0;
    std::lock_guard sessionLock(session->mutex);
    if (session->gone || session->closed || !session->handshaken) return 0;
    if (session->reset) return ErrorNetReset;
    PoolScope scope(session->context->pool);
    const int result = mbedtls_ssl_close_notify(&session->ssl);
    if (result == MBEDTLS_ERR_SSL_WANT_WRITE || result == MBEDTLS_ERR_SSL_WANT_READ) return session->Code(result, Operation::Close);
    if (result == MBEDTLS_ERR_NET_CONN_RESET) return session->Code(result, Operation::Close);
    if (result != 0) session->Fail(__func__, result);
    session->closed = true;
    return 0;
}

int APS5_VABI sceSslGetSerialNumber(int sslCtxId, void* sslCert, unsigned char* sboData, std::size_t* sboLen) {
    std::lock_guard lock(State().mutex);
    if (!State().contexts.contains(sslCtxId)) return ErrorInvalidId;
    if (!sslCert) return ErrorInvalidValue;
    const auto* crt = RequireCertificate(__func__, sslCtxId, sslCert);
    if (!sboData) {
        if (sboLen && !CopyGuestOut(sboLen, crt->serial.len)) return ErrorInvalidValue;
        return 0;
    }
    if (!sboLen) throw std::invalid_argument("sceSslGetSerialNumber: output buffer requires a length pointer");
    std::size_t requestedLen = 0;
    if (!CopyGuestIn(requestedLen, sboLen)) return ErrorInvalidValue;
    const auto copyLength = std::min(requestedLen, crt->serial.len);
    if (copyLength != 0 && !CopyGuestOutBytes(sboData, crt->serial.p, copyLength)) return ErrorInvalidValue;
    return 0;
}

int APS5_VABI sceSslFreeSslCertName(int sslCtxId, void* certName) {
    std::lock_guard lock(State().mutex);
    if (!State().contexts.contains(sslCtxId)) return ErrorInvalidId;
    return certName ? 0 : ErrorInvalidValue;
}

int APS5_VABI sceSslEnableVerifyOption(int sslConnectionId, std::uint32_t option) {
    std::lock_guard lock(State().mutex);
    auto* connection = FindConnection(sslConnectionId);
    if (!connection) return ErrorInvalidId;
    if (option & ~VerifyOptionMask) return ErrorInvalidValue;
    connection->verifyOptions |= option;
    return 0;
}

int APS5_VABI sceSslDisableVerifyOption(int sslConnectionId, std::uint32_t option) {
    std::lock_guard lock(State().mutex);
    auto* connection = FindConnection(sslConnectionId);
    if (!connection) return ErrorInvalidId;
    if (option & ~DisableVerifyOptionMask) return ErrorInvalidValue;
    connection->verifyOptions &= ~option;
    return 0;
}

const char* APS5_VABI sceSslGetAlpnSelected(int sslConnectionId) {
    std::shared_ptr<Session> session;
    {
        std::lock_guard lock(State().mutex);
        const auto* connection = FindConnection(sslConnectionId);
        if (!connection) return nullptr;
        session = connection->session;
    }
    if (!session) return nullptr;
    std::lock_guard sessionLock(session->mutex);
    if (!session->handshaken || session->alpnSelected.empty()) return nullptr;
    return session->alpnSelected.c_str();
}

int APS5_VABI sceSslSetAlpn(int sslConnectionId, const char* proto) {
    std::lock_guard lock(State().mutex);
    auto* connection = FindConnection(sslConnectionId);
    if (!connection) return ErrorInvalidId;
    connection->alpn.clear();
    if (!proto) return 0;
    std::string copiedProto;
    if (!CopyGuestCString(copiedProto, proto, 65535u) || copiedProto.size() >= 65535u) return ErrorBadLength;
    const std::size_t length = copiedProto.size();
    std::size_t tokenLength = 0;
    for (std::size_t index = 0; index <= length; ++index) {
        if (index == length || copiedProto[index] == ',') {
            if (tokenLength == 0 || tokenLength > 255) return ErrorBadLength;
            tokenLength = 0;
        } else {
            ++tokenLength;
        }
    }
    connection->alpn = std::move(copiedProto);
    return 0;
}

int APS5_VABI sceSslSetMinSslVersion(int sslConnectionId, int version) {
    std::lock_guard lock(State().mutex);
    auto* connection = FindConnection(sslConnectionId);
    if (!connection) return ErrorInvalidId;
    if (version < SslVersionSsl30 || version > SslVersionTls12) return ErrorInvalidValue;
    connection->minimumVersion = version;
    return 0;
}

void* APS5_VABI sceSslGetIssuerName(int sslCtxId, void* sslCert) {
    return ExtractCertName(__func__, sslCtxId, sslCert, false);
}

int APS5_VABI sceSslGetNameEntryCount(int sslCtxId, void* certName) {
    auto& state = State();
    std::lock_guard lock(state.mutex);
    if (!state.contexts.contains(sslCtxId)) return ErrorInvalidId;
    if (!certName) return ErrorInvalidValue;
    auto& context = GetContext(sslCtxId);
    const auto* found = FindEntry(context.certNames, certName);
    if (!found || (*found)->owner.expired()) throw std::invalid_argument("sceSslGetNameEntryCount: unknown or expired cert name");
    return static_cast<int>((*found)->entries.size());
}

int APS5_VABI sceSslGetNameEntryInfo(int sslCtxId, void* certName, int entryNum, char* oidname, std::size_t maxOidnameLen, char* value, std::size_t maxValueLen, std::size_t* valueLen) {
    auto& state = State();
    std::lock_guard lock(state.mutex);
    if (!state.contexts.contains(sslCtxId)) return ErrorInvalidId;
    if (!certName || !oidname || !value || !valueLen || maxOidnameLen > 65535u) return ErrorInvalidValue;
    auto& context = GetContext(sslCtxId);
    const auto* found = FindEntry(context.certNames, certName);
    if (!found || (*found)->owner.expired()) throw std::invalid_argument("sceSslGetNameEntryInfo: unknown or expired cert name");
    const auto& entries = (*found)->entries;
    if (entryNum < 0 || static_cast<std::size_t>(entryNum) >= entries.size()) return ErrorInvalidValue;
    const auto& entry = entries[static_cast<std::size_t>(entryNum)];
    const auto copyLength = std::min(entry.value.size(), maxValueLen);
    if (copyLength != 0 && !CopyGuestOutBytes(value, entry.value.data(), copyLength)) return ErrorInvalidValue;
    if (!CopyGuestOut(valueLen, copyLength)) return ErrorInvalidValue;
    if (maxOidnameLen != 0) {
        std::vector<char> oidBuffer(maxOidnameLen, 0);
        std::memcpy(oidBuffer.data(), entry.oid.data(), std::min(entry.oid.size(), maxOidnameLen));
        if (!CopyGuestOutBytes(oidname, oidBuffer.data(), maxOidnameLen)) return ErrorInvalidValue;
    }
    return 0;
}

int APS5_VABI sceSslGetNotBefore(int sslCtxId, void* sslCert, SceSsl::RtcTick* begin) {
    std::lock_guard lock(State().mutex);
    if (!State().contexts.contains(sslCtxId)) return ErrorInvalidId;
    if (!sslCert || !begin) return ErrorInvalidValue;
    const auto* crt = RequireCertificate(__func__, sslCtxId, sslCert);
    SceSsl::RtcTick localTick{};
    localTick.tick = TimeToTick(crt->valid_from);
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(begin, &localTick, sizeof(localTick));
    errno = savedErrno;
    if (!copied) return ErrorInvalidValue;
    return 0;
}

int APS5_VABI sceSslGetNotAfter(int sslCtxId, void* sslCert, SceSsl::RtcTick* limit) {
    std::lock_guard lock(State().mutex);
    if (!State().contexts.contains(sslCtxId)) return ErrorInvalidId;
    if (!sslCert || !limit) return ErrorInvalidValue;
    const auto* crt = RequireCertificate(__func__, sslCtxId, sslCert);
    SceSsl::RtcTick localTick{};
    localTick.tick = TimeToTick(crt->valid_to);
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(limit, &localTick, sizeof(localTick));
    errno = savedErrno;
    if (!copied) return ErrorInvalidValue;
    return 0;
}

int APS5_VABI sceSslGetFingerprint(int sslCtxId, void* sslCert, int hashType, unsigned char* fingerprint) {
    std::lock_guard lock(State().mutex);
    if (!State().contexts.contains(sslCtxId)) return ErrorInvalidId;
    if (!sslCert || !fingerprint) return ErrorInvalidValue;
    mbedtls_md_type_t mdType;
    switch (hashType) {
    case 0: mdType = MBEDTLS_MD_MD5; break;
    case 1: mdType = MBEDTLS_MD_SHA1; break;
    case 2: mdType = MBEDTLS_MD_SHA224; break;
    case 3: mdType = MBEDTLS_MD_SHA256; break;
    case 4: mdType = MBEDTLS_MD_SHA384; break;
    case 5: mdType = MBEDTLS_MD_SHA512; break;
    default: return ErrorInvalidArg;
    }
    const auto* info = mbedtls_md_info_from_type(mdType);
    if (!info) return ErrorInvalidArg;
    const auto* crt = RequireCertificate(__func__, sslCtxId, sslCert);
    std::array<unsigned char, MBEDTLS_MD_MAX_SIZE> localDigest{};
    if (mbedtls_md(info, crt->raw.p, crt->raw.len, localDigest.data()) != 0) return ErrorInvalidArg;
    if (!CopyGuestOutBytes(fingerprint, localDigest.data(), mbedtls_md_get_size(info))) return ErrorInvalidValue;
    return 0;
}

int APS5_VABI sceSslGetPem(int sslCtxId, void* sslCert, char* buf, std::size_t* bufLen) {
    if (!sslCert || !bufLen) return ErrorInvalidValue;
    std::lock_guard lock(State().mutex);
    if (!State().contexts.contains(sslCtxId)) return ErrorInvalidId;
    const auto* crt = RequireCertificate(__func__, sslCtxId, sslCert);
    const std::size_t encodedLength = Add(crt->raw.len, 2) / 3 * 4;
    const std::size_t lineCount = Add(encodedLength, 63) / 64;
    const std::size_t required = Add(57, Add(encodedLength, lineCount * 2));
    std::size_t capacity = 0;
    if (!CopyGuestIn(capacity, bufLen)) return ErrorInvalidValue;
    if (buf && capacity != 0) {
        std::vector<char> zeros(capacity, 0);
        if (!CopyGuestOutBytes(buf, zeros.data(), capacity)) return ErrorInvalidValue;
    }
    if (!CopyGuestOut(bufLen, required)) return ErrorInvalidValue;
    if (!buf) return 0;
    if (capacity < required) return static_cast<int>(0x8095f008);
    constexpr char header[] = "-----BEGIN CERTIFICATE-----\r\n";
    constexpr char footer[] = "-----END CERTIFICATE-----\r\n";
    std::string pem(required, '\0');
    std::memcpy(pem.data(), header, sizeof(header) - 1);
    std::size_t offset = sizeof(header) - 1;
    for (std::size_t position = 0; position < crt->raw.len; position += 48) {
        std::size_t written = 0;
        CheckBackend(mbedtls_base64_encode(reinterpret_cast<unsigned char*>(pem.data() + offset), required - offset, &written, crt->raw.p + position, std::min<std::size_t>(48, crt->raw.len - position)), "SSL PEM encoding failed");
        offset += written;
        pem[offset++] = '\r';
        pem[offset++] = '\n';
    }
    std::memcpy(pem.data() + offset, footer, sizeof(footer));
    if (!CopyGuestOutBytes(buf, pem.data(), required)) return ErrorInvalidValue;
    return 0;
}

void* APS5_VABI sceSslGetSubjectName(int sslCtxId, void* sslCert) {
    return ExtractCertName(__func__, sslCtxId, sslCert, true);
}

int APS5_VABI CA_MGMT_extractKeyBlobEx(int, const void* keyBlob, std::uint32_t, void* key) {
    if (key == nullptr || keyBlob == nullptr) return ErrorInvalidArg;
    if (!CopyGuestOut(static_cast<unsigned char*>(key) + 8, keyBlob)) GuestFault_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI CA_MGMT_extractPublicKeyInfo() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI CA_MGMT_freeKeyBlob() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI CRYPTO_initAsymmetricKey(void* key) {
    const std::uint32_t initialized = 1;
    if (!CopyGuestOut(key, initialized)) GuestFault_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI CRYPTO_uninitAsymmetricKey() {
    return 0;
}

int APS5_VABI RSA_verifySignature() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI VLONG_freeVlongQueue() {
    return 0;
}

int APS5_VABI sceSslCheckRecvPending(int sslConnectionId, std::uint8_t* pending) {
    if (!pending) return ErrorInvalidValue;
    const std::uint8_t value = 1;
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(pending, &value, sizeof(value));
    errno = savedErrno;
    if (!copied) GuestFault_nid_no_patch(__func__);
    std::lock_guard lock(State().mutex);
    return FindConnection(sslConnectionId) ? 0 : ErrorInvalidId;
}

int APS5_VABI sceSslCreateSslConnection(int sslCtxId, int sockId, const char* host) {
    return CreateConnection(sslCtxId, sockId, host, true);
}

int APS5_VABI sceSslDeleteSslConnection(int sslConnectionId) {
    return sceSslDeleteConnection(sslConnectionId);
}

int APS5_VABI sceSslDisableOption() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceSslDisableOptionInternal() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceSslDisableOptionInternalInsecure() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceSslEnableOption() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceSslEnableOptionInternal() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceSslGetNanoSSLModuleId(int sslCtxId, int* moduleId) {
    if (moduleId != nullptr && !CopyGuestOut(moduleId, sslCtxId)) GuestFault_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceSslGetPeerCert() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceSslGetSslError(int sslConnectionId, int* errNum, std::uint32_t* detail) {
    if (!errNum || !detail) return ErrorInvalidValue;
    int error;
    std::uint32_t bits;
    {
        std::lock_guard lock(State().mutex);
        const auto* connection = FindConnection(sslConnectionId);
        if (!connection) return ErrorInvalidId;
        error = connection->record->error;
        bits = connection->record->detail;
    }
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(errNum, &error, sizeof(error)) && GuestCopyOut_nid_no_patch(detail, &bits, sizeof(bits));
    errno = savedErrno;
    return copied ? 0 : ErrorInvalidValue;
}

int APS5_VABI sceSslLoadRootCACert() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceSslRecv(int sslConnectionId, void* buf, std::size_t fulllen) {
    return sceSslRead(sslConnectionId, buf, fulllen, 0);
}

int APS5_VABI sceSslReuseConnection(int sslConnectionId, int sockId) {
    std::shared_ptr<Session> session;
    std::shared_ptr<SavedSession> saved;
    bool unverified = false;
    {
        std::lock_guard lock(State().mutex);
        const auto* connection = FindConnection(sslConnectionId);
        if (!connection) return ErrorInvalidId;
        session = connection->session;
        if (session) saved = std::make_shared<SavedSession>(State().contexts.at(connection->context));
    }
    std::unique_lock<std::mutex> sessionLock;
    if (session) {
        sessionLock = std::unique_lock(session->mutex, std::try_to_lock);
        if (!sessionLock.owns_lock() || session->verifying) return ErrorBusy;
        if (!session->handshaken) {
            saved.reset();
        } else if (session->verified && session->verifyResult == 0) {
            PoolScope scope(session->context->pool);
            CheckBackend(mbedtls_ssl_get_session(&session->ssl, &saved->data), "sceSslReuseConnection: the session could not be saved");
        } else {
            saved.reset();
            unverified = true;
        }
    }
    std::lock_guard lock(State().mutex);
    auto* connection = FindConnection(sslConnectionId);
    if (!connection) return ErrorInvalidId;
    if (connection->session != session) return ErrorBusy;
    if (saved) connection->resume = std::move(saved);
    else if (unverified || !connection->resumeOffered) connection->resume.reset();
    connection->resumeOffered = false;
    connection->session.reset();
    connection->socket = sockId;
    return 0;
}

int APS5_VABI sceSslSend(int sslConnectionId, void* msg, std::size_t fulllen) {
    return sceSslWrite(sslConnectionId, msg, fulllen, 0);
}

int APS5_VABI sceSslSetSslVersion() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceSslSetServerName() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

}
