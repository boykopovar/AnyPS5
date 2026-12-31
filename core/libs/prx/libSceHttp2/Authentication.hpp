#pragma once

#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace Http2 {

struct Challenge {
    int type = 0;
    std::string realm, nonce, opaque, algorithm;
    bool hasOpaque = false;
    bool quality = false;
    bool stale = false;
};

struct Credentials {
    std::string username, password;
    bool operator==(const Credentials&) const = default;
};

class AuthCache {
public:
    std::optional<Credentials> Find(const std::string& origin, const std::string& realm);
    void Store(const std::string& origin, const std::string& realm, Credentials credentials);
    void Erase(const std::string& origin, const std::string& realm, const Credentials& refused);
    void Clear();
private:
    std::mutex mutex;
    std::map<std::pair<std::string, std::string>, Credentials> entries;
};

std::optional<Challenge> SelectChallenge(const std::vector<std::string>& fields);
std::string Authorization(const Challenge& challenge, const Credentials& credentials, const std::string& method, const std::string& target);

}
