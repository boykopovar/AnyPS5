#include "prx/libSceLibreSsl/libSceLibreSsl.hpp"
#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/General.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <source_location>
#include <string>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 OPENSSL_init_ssl check failed at line %u\n", location.line());
    std::abort();
}

constexpr std::uint64_t NoLoadConfig = 0x1;
constexpr std::uint64_t LoadConfig = 0x2;
constexpr std::uint64_t DefaultSection = 0x20;
constexpr std::uint64_t NoOperation = 0x80000000;

constexpr const char* FirstObject =
    "openssl_conf = openssl_init\n[openssl_init]\noid_section = new_oids\n[new_oids]\ninitsslfirst = 1.2.3.4.5\n";
constexpr const char* SecondObject =
    "openssl_conf = openssl_init\n[openssl_init]\noid_section = new_oids\n[new_oids]\ninitsslsecond = 1.2.3.4.6\n";
constexpr const char* DirectObject =
    "openssl_conf = openssl_init\n[openssl_init]\noid_section = new_oids\n[new_oids]\ninitssldirect = Direct Init Object, 1.2.3.4.7\n";
constexpr const char* PartialBadObject =
    "openssl_conf = openssl_init\n[openssl_init]\noid_section = new_oids\n[new_oids]\ninitsslgood = 1.2.3.4.8\ninitsslbad = 1.2.x.4\n";
constexpr const char* BadObject =
    "openssl_conf = openssl_init\n[openssl_init]\noid_section = new_oids\n[new_oids]\ninitsslbad = 1.2.x.4\n";

struct CertificateArea {
    std::filesystem::path path;

    CertificateArea() {
        do {
            path = std::filesystem::temp_directory_path() /
                ("anyps5-libressl3-init-ssl-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        } while (!std::filesystem::create_directory(path));
        AddPathAlias_nid_no_patch("/etc/ssl", path.string().c_str());
    }

    ~CertificateArea() {
        RemovePathAlias_nid_no_patch("/etc/ssl");
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }

    void Write(const char* text) const {
        std::ofstream(path / "openssl.cnf") << text;
    }
};

void QueueEarlierError() {
    Require(ENGINE_by_id_nid_postfix("init-ssl-test") == nullptr);
}

void LoadsOnce(const CertificateArea& area) {
    OBJ_cleanup_nid_postfix();
    OBJ_cleanup_nid_disambig1_nid_postfix();
    ERR_clear_error_nid_postfix();
    const int parentNid = OBJ_create_nid_postfix("1.2.3.4.99", "initsslparent", nullptr);
    Require(parentNid == 956);

    area.Write(FirstObject);
    QueueEarlierError();
    Require(OPENSSL_init_ssl_nid_postfix(LoadConfig | NoOperation, nullptr) == 1);
    Require(ERR_get_error_nid_postfix() == 0);
    Require(OBJ_sn2nid_nid_disambig1_nid_postfix("initsslfirst") == 1056);
    Require(std::strcmp(OBJ_nid2sn_nid_disambig1_nid_postfix(1056), "initsslfirst") == 0);
    Require(OBJ_sn2nid_nid_postfix("initsslfirst") == 0);
    Require(OBJ_sn2nid_nid_postfix("initsslparent") == parentNid);
    Require(OBJ_sn2nid_nid_disambig1_nid_postfix("initsslparent") == 0);

    area.Write(SecondObject);
    QueueEarlierError();
    Require(OPENSSL_init_ssl_nid_postfix(LoadConfig, nullptr) == 1);
    Require(OPENSSL_init_ssl_nid_postfix(NoLoadConfig, nullptr) == 1);
    Require(ERR_get_error_nid_postfix() != 0);
    Require(ERR_get_error_nid_postfix() == 0);
    Require(OBJ_sn2nid_nid_disambig1_nid_postfix("initsslsecond") == 0);
    Require(OBJ_sn2nid_nid_postfix("initsslsecond") == 0);
    Require(OBJ_sn2nid_nid_disambig1_nid_postfix("initsslfirst") == 1056);

    CONF_modules_free_nid_postfix();
    Require(OBJ_sn2nid_nid_disambig1_nid_postfix("initsslfirst") == 0);
    Require(OBJ_sn2nid_nid_postfix("initsslparent") == parentNid);

    OPENSSL_load_builtin_modules_nid_postfix();
    area.Write(DirectObject);
    Require(CONF_modules_load_file_nid_disambig1_nid_postfix("/etc/ssl/openssl.cnf", nullptr, DefaultSection) == 1);
    Require(ERR_get_error_nid_postfix() == 0);
    Require(OBJ_sn2nid_nid_disambig1_nid_postfix("initssldirect") == 1057);
    Require(OBJ_sn2nid_nid_postfix("initssldirect") == 0);
    Require(OBJ_sn2nid_nid_postfix("initsslparent") == parentNid);
    CONF_modules_free_nid_postfix();
    Require(OBJ_sn2nid_nid_disambig1_nid_postfix("initssldirect") == 0);
    Require(OBJ_sn2nid_nid_postfix("initsslparent") == parentNid);

    OPENSSL_load_builtin_modules_nid_postfix();
    area.Write(PartialBadObject);
    Require(CONF_modules_load_file_nid_disambig1_nid_postfix("/etc/ssl/openssl.cnf", nullptr, DefaultSection) == -1);
    Require(ERR_get_error_nid_postfix() != 0);
    ERR_clear_error_nid_postfix();
    Require(OBJ_sn2nid_nid_disambig1_nid_postfix("initsslgood") == 0);
    Require(OBJ_sn2nid_nid_postfix("initsslparent") == parentNid);
    CONF_modules_free_nid_postfix();
    OBJ_cleanup_nid_postfix();
    Require(OBJ_sn2nid_nid_postfix("initsslparent") == 0);
}

void MissingFile() {
    QueueEarlierError();
    Require(OPENSSL_init_ssl_nid_postfix(LoadConfig, nullptr) == 1);
    Require(ERR_get_error_nid_postfix() == 0);
}

void FailedConfiguration(const CertificateArea& area) {
    area.Write(BadObject);
    OPENSSL_init_ssl_nid_postfix(LoadConfig, nullptr);
    std::fprintf(stderr, "OPENSSL_init_ssl returned after a failed configuration\n");
}

void SettledWithoutConfiguration(const CertificateArea& area) {
    area.Write(FirstObject);
    Require(OPENSSL_init_ssl_nid_postfix(0, nullptr) == 1);
    Require(OPENSSL_init_ssl_nid_postfix(NoOperation, nullptr) == 1);
    Require(OPENSSL_init_ssl_nid_postfix(NoLoadConfig | LoadConfig, nullptr) == 1);
    Require(OPENSSL_init_ssl_nid_postfix(LoadConfig, nullptr) == 1);
    Require(OPENSSL_init_ssl_nid_postfix(NoLoadConfig, nullptr) == 1);
    Require(OPENSSL_init_ssl_nid_postfix(0, nullptr) == 1);
    Require(OBJ_sn2nid_nid_disambig1_nid_postfix("initsslfirst") == 0);
    Require(OBJ_sn2nid_nid_postfix("initsslfirst") == 0);
}

}

int main(int argc, char** argv) {
    std::array<void*, 10> api{};
    ApplicationHeapRegister_nid_no_patch(api.data());
    static const CertificateArea area;
    const char* mode = argc > 1 ? argv[1] : "";
    if (std::strcmp(mode, "load") == 0) LoadsOnce(area);
    else if (std::strcmp(mode, "missing") == 0) MissingFile();
    else if (std::strcmp(mode, "failure") == 0) FailedConfiguration(area);
    else SettledWithoutConfiguration(area);
}
