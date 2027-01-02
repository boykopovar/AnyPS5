#pragma once

#include <cstddef>
#include <cstring>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

class GuestPages {
public:
    GuestPages() {
#ifdef _WIN32
        SYSTEM_INFO info;
        GetSystemInfo(&info);
        m_size = info.dwPageSize;
        m_pages = static_cast<unsigned char*>(VirtualAlloc(nullptr, 2 * m_size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        if (!m_pages) throw std::runtime_error("VirtualAlloc failed");
#else
        m_size = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        void* const pages = mmap(nullptr, 2 * m_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (pages == MAP_FAILED) throw std::runtime_error("mmap failed");
        m_pages = static_cast<unsigned char*>(pages);
#endif
        std::memset(m_pages, 0xAA, 2 * m_size);
        Protect(m_pages + m_size, false);
    }
    GuestPages(const GuestPages&) = delete;
    GuestPages& operator=(const GuestPages&) = delete;
    ~GuestPages() {
#ifdef _WIN32
        VirtualFree(m_pages, 0, MEM_RELEASE);
#else
        munmap(m_pages, 2 * m_size);
#endif
    }

    unsigned char* LastBytes(std::size_t size) { return m_pages + m_size - size; }
    void MakeReadOnly() { Protect(m_pages, true); }
    void MakeOnlySecondPageWritable() {
        Protect(m_pages, false);
#ifdef _WIN32
        DWORD previous = 0;
        if (!VirtualProtect(m_pages + m_size, m_size, PAGE_READWRITE, &previous)) throw std::runtime_error("VirtualProtect failed");
#else
        if (mprotect(m_pages + m_size, m_size, PROT_READ | PROT_WRITE)) throw std::runtime_error("mprotect failed");
#endif
    }

private:
    void Protect(unsigned char* page, bool isReadable) {
#ifdef _WIN32
        DWORD previous = 0;
        if (!VirtualProtect(page, m_size, isReadable ? PAGE_READONLY : PAGE_NOACCESS, &previous)) throw std::runtime_error("VirtualProtect failed");
#else
        if (mprotect(page, m_size, isReadable ? PROT_READ : PROT_NONE)) throw std::runtime_error("mprotect failed");
#endif
    }

    std::size_t m_size{0};
    unsigned char* m_pages{nullptr};
};
