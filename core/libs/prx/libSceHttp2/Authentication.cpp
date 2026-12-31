#include "Authentication.hpp"

#include <mbedtls/base64.h>
#include <mbedtls/md.h>

#include <algorithm>
#include <array>
#include <random>
#include <stdexcept>
#include <string_view>

namespace Http2 {
namespace {

constexpr int Basic = 0;
constexpr int Digest = 1;

struct Parameter {
    std::string name, value;
};

struct Scheme {
    std::string name;
    std::vector<Parameter> parameters;

    const std::string* Find(std::string_view name) const {
        const auto found = std::find_if(parameters.begin(), parameters.end(), [&](const auto& parameter) { return parameter.name == name; });
        return found == parameters.end() ? nullptr : &found->value;
    }
};

std::string Lower(std::string_view text) {
    std::string result(text);
    for (auto& c : result) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return result;
}

bool IsToken(char c) {
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c != '\0' && std::string_view("!#$%&'*+-.^_`|~").find(c) != std::string_view::npos);
}

class Reader {
public:
    explicit Reader(std::string_view text) : text(text) {}
    bool Done() const { return text.empty(); }
    void Skip(std::string_view characters) { text.remove_prefix(std::min(text.find_first_not_of(characters), text.size())); }
    bool Take(char c) {
        if (!text.starts_with(c)) return false;
        text.remove_prefix(1);
        return true;
    }
    std::string_view Token() {
        const auto end = static_cast<std::size_t>(std::find_if_not(text.begin(), text.end(), IsToken) - text.begin());
        const auto token = text.substr(0, end);
        text.remove_prefix(end);
        return token;
    }
    std::string Value() {
        if (!Take('"')) return std::string(Token());
        std::string value;
        while (!text.empty() && !Take('"')) {
            if (text.front() == '\\' && text.size() > 1) text.remove_prefix(1);
            value += text.front();
            text.remove_prefix(1);
        }
        return value;
    }
    void SkipElement() { text.remove_prefix(std::min(text.find(','), text.size())); }
private:
    std::string_view text;
};

std::vector<Scheme> Parse(std::string_view field) {
    std::vector<Scheme> schemes;
    for (Reader reader(field); reader.Skip(" \t,"), !reader.Done();) {
        const auto token = reader.Token();
        if (token.empty()) {
            reader.SkipElement();
            continue;
        }
        reader.Skip(" \t");
        if (!reader.Take('=')) {
            schemes.push_back({Lower(token), {}});
            continue;
        }
        reader.Skip(" \t");
        auto value = reader.Value();
        if (!schemes.empty()) schemes.back().parameters.push_back({Lower(token), std::move(value)});
        reader.Skip("=");
    }
    return schemes;
}

mbedtls_md_type_t Hash(std::string_view algorithm) {
    if (algorithm.empty() || algorithm == "md5" || algorithm == "md5-sess") return MBEDTLS_MD_MD5;
    if (algorithm == "sha-256" || algorithm == "sha-256-sess") return MBEDTLS_MD_SHA256;
    return MBEDTLS_MD_NONE;
}

std::string Hex(mbedtls_md_type_t type, const std::string& text) {
    const auto* info = mbedtls_md_info_from_type(type);
    std::array<unsigned char, MBEDTLS_MD_MAX_SIZE> digest{};
    if (!info || mbedtls_md(info, reinterpret_cast<const unsigned char*>(text.data()), text.size(), digest.data()) != 0)
        throw std::runtime_error("sceHttp2: authentication digest failed");
    std::string result;
    for (std::size_t i = 0; i < mbedtls_md_get_size(info); ++i) {
        result += "0123456789abcdef"[digest[i] >> 4];
        result += "0123456789abcdef"[digest[i] & 15];
    }
    return result;
}

std::string Quoted(std::string_view text) {
    std::string result = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\') result += '\\';
        result += c;
    }
    return result + "\"";
}

std::string ClientNonce() {
    std::random_device random;
    std::string result;
    for (int i = 0; i < 32; ++i) result += "0123456789abcdef"[random() & 15];
    return result;
}

std::string BasicValue(const Credentials& credentials) {
    const std::string text = credentials.username + ":" + credentials.password;
    std::string encoded(text.size() / 3 * 4 + 5, '\0');
    std::size_t size = 0;
    if (mbedtls_base64_encode(reinterpret_cast<unsigned char*>(encoded.data()), encoded.size(), &size, reinterpret_cast<const unsigned char*>(text.data()), text.size()) != 0)
        throw std::runtime_error("sceHttp2: authentication encoding failed");
    encoded.resize(size);
    return "Basic " + encoded;
}

std::string DigestValue(const Challenge& challenge, const Credentials& credentials, const std::string& method, const std::string& target) {
    const auto algorithm = Lower(challenge.algorithm);
    const auto hash = Hash(algorithm);
    const auto nonce = ClientNonce();
    auto secret = Hex(hash, credentials.username + ":" + challenge.realm + ":" + credentials.password);
    if (algorithm.ends_with("-sess")) secret = Hex(hash, secret + ":" + challenge.nonce + ":" + nonce);
    const std::string count = "00000001";
    const auto request = Hex(hash, method + ":" + target);
    const auto response = Hex(hash, secret + ":" + challenge.nonce + ":" + (challenge.quality ? count + ":" + nonce + ":auth:" : std::string{}) + request);
    std::string value = "Digest username=" + Quoted(credentials.username) + ", realm=" + Quoted(challenge.realm) + ", nonce=" + Quoted(challenge.nonce) +
        ", uri=" + Quoted(target) + ", response=\"" + response + "\"";
    if (!challenge.algorithm.empty()) value += ", algorithm=" + challenge.algorithm;
    if (challenge.hasOpaque) value += ", opaque=" + Quoted(challenge.opaque);
    if (challenge.quality) value += ", qop=auth, nc=" + count;
    if (challenge.quality || algorithm.ends_with("-sess")) value += ", cnonce=\"" + nonce + "\"";
    return value;
}

std::optional<Challenge> DigestChallenge(const Scheme& scheme) {
    const auto* nonce = scheme.Find("nonce");
    if (!nonce) return std::nullopt;
    Challenge challenge;
    challenge.type = Digest;
    challenge.nonce = *nonce;
    if (const auto* realm = scheme.Find("realm")) challenge.realm = *realm;
    if (const auto* algorithm = scheme.Find("algorithm")) challenge.algorithm = *algorithm;
    if (Hash(Lower(challenge.algorithm)) == MBEDTLS_MD_NONE) return std::nullopt;
    if (const auto* opaque = scheme.Find("opaque")) {
        challenge.opaque = *opaque;
        challenge.hasOpaque = true;
    }
    if (const auto* stale = scheme.Find("stale")) challenge.stale = Lower(*stale) == "true";
    if (const auto* offered = scheme.Find("qop")) {
        for (Reader reader(*offered); reader.Skip(" \t,"), !reader.Done(); reader.SkipElement()) challenge.quality |= Lower(reader.Token()) == "auth";
        if (!challenge.quality) return std::nullopt;
    }
    return challenge;
}

}

std::optional<Credentials> AuthCache::Find(const std::string& origin, const std::string& realm) {
    std::lock_guard lock(mutex);
    const auto found = entries.find({origin, realm});
    return found == entries.end() ? std::nullopt : std::optional(found->second);
}

void AuthCache::Store(const std::string& origin, const std::string& realm, Credentials credentials) {
    std::lock_guard lock(mutex);
    entries.insert_or_assign({origin, realm}, std::move(credentials));
}

void AuthCache::Erase(const std::string& origin, const std::string& realm, const Credentials& refused) {
    std::lock_guard lock(mutex);
    const auto found = entries.find({origin, realm});
    if (found != entries.end() && found->second == refused) entries.erase(found);
}

void AuthCache::Clear() {
    std::lock_guard lock(mutex);
    entries.clear();
}

std::optional<Challenge> SelectChallenge(const std::vector<std::string>& fields) {
    std::optional<Challenge> basic;
    for (const auto& field : fields) {
        for (const auto& scheme : Parse(field)) {
            if (scheme.name == "digest") {
                if (auto digest = DigestChallenge(scheme)) return digest;
            } else if (scheme.name == "basic" && !basic) {
                basic.emplace().type = Basic;
                if (const auto* realm = scheme.Find("realm")) basic->realm = *realm;
            }
        }
    }
    return basic;
}

std::string Authorization(const Challenge& challenge, const Credentials& credentials, const std::string& method, const std::string& target) {
    return challenge.type == Basic ? BasicValue(credentials) : DigestValue(challenge, credentials, method, target);
}

}
