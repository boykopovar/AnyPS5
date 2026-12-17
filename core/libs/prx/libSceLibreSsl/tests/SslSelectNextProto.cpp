#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace {

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "failed: %s\n", message);
    std::abort();
}

long allocations = 0;

void* APS5_VABI Allocate(std::size_t size) { void* p = std::malloc(size ? size : 1); if (p) ++allocations; return p; }
void APS5_VABI Release(void* pointer) { if (pointer) --allocations; std::free(pointer); }
void* APS5_VABI Callocate(std::size_t count, std::size_t size) { void* p = std::calloc(count ? count : 1, size ? size : 1); if (p) ++allocations; return p; }
void* APS5_VABI Reallocate(void* pointer, std::size_t size) { if (!pointer) return Allocate(size); return std::realloc(pointer, size); }
void* APS5_VABI Align(std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned allocation"); }
void* APS5_VABI Realign(void*, std::size_t) { throw std::runtime_error("unexpected aligned reallocation"); }
int APS5_VABI PosixAlign(void**, std::size_t, std::size_t) { throw std::runtime_error("unexpected posix_memalign"); }

void RegisterHeap() {
    std::array<void*, 10> api{reinterpret_cast<void*>(Allocate), reinterpret_cast<void*>(Release),
        reinterpret_cast<void*>(Callocate), reinterpret_cast<void*>(Reallocate), reinterpret_cast<void*>(Align),
        reinterpret_cast<void*>(Realign), reinterpret_cast<void*>(PosixAlign)};
    ApplicationHeapRegister_nid_no_patch(api.data());
}

const std::array<unsigned char, 12> ClientList = {0x02, 'h', '2', 0x08, 'h', 't', 't', 'p', '/', '1', '.', '1'};
const std::array<unsigned char, 12> ServerBoth = {0x08, 'h', 't', 't', 'p', '/', '1', '.', '1', 0x02, 'h', '2'};
const std::array<unsigned char, 9> ServerHttp11 = {0x08, 'h', 't', 't', 'p', '/', '1', '.', '1'};
const std::array<unsigned char, 3> ClientH2 = {0x02, 'h', '2'};

void Run() {
    const long baseline = allocations;
    unsigned char* output = nullptr;
    unsigned char outputLength = 0;

    {
        const int result = SSL_select_next_proto_nid_postfix(&output, &outputLength, ClientList.data(), ClientList.size(),
                                                             ServerBoth.data(), ServerBoth.size());
        Require(result == 1, "a supported protocol is negotiated");
        Require(outputLength == 2, "the negotiated protocol length");
        Require(output == ClientList.data() + 1, "the negotiated protocol points into the client list");
        Require(std::memcmp(output, "h2", 2) == 0, "the first client protocol wins over the server order");
    }

    {
        const int result = SSL_select_next_proto_nid_postfix(&output, &outputLength, ClientList.data(), ClientList.size(),
                                                             ServerHttp11.data(), ServerHttp11.size());
        Require(result == 1, "the second client protocol can be negotiated");
        Require(outputLength == 8, "the negotiated http/1.1 length");
        Require(output == ClientList.data() + 4, "the negotiated protocol points at the second client entry");
        Require(std::memcmp(output, "http/1.1", 8) == 0, "http/1.1 is selected");
    }

    {
        const int result = SSL_select_next_proto_nid_postfix(&output, &outputLength, ClientH2.data(), ClientH2.size(),
                                                             ServerHttp11.data(), ServerHttp11.size());
        Require(result == 2, "no overlap is reported");
        Require(outputLength == 8, "the first server entry length is reported");
        Require(output == ServerHttp11.data() + 1, "the first server entry is reported");
        Require(std::memcmp(output, "http/1.1", 8) == 0, "the reported fallback is the server's first entry");
    }

    {
        const int result = SSL_select_next_proto_nid_postfix(&output, &outputLength, ServerBoth.data(), 0,
                                                             ServerHttp11.data(), ServerHttp11.size());
        Require(result == 2, "an empty client list has no overlap");
        Require(outputLength == 8, "the server's first entry length is reported for an empty client list");
        Require(output == ServerHttp11.data() + 1, "the server's first entry is reported for an empty client list");
    }

    Require(allocations == baseline, "the selection checks allocate nothing");
}

}

int main() {
    RegisterHeap();
    try {
        Run();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "SSL_select_next_proto tests threw: %s\n", error.what());
        return 1;
    }
    std::puts("libSceLibreSsl SSL_select_next_proto tests passed");
    return 0;
}
