#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <thread>

static void Require(bool value) { if (!value) std::abort(); }

constexpr int Relaxed = 0, Acquire = 2, Release = 3, AcqRel = 4, SeqCst = 5;

static void CheckRemainingTyped() {
    std::uint8_t byte = 0;
    Require(_Atomic_load_1_nid_postfix(&byte, SeqCst) == 0);
    Require(_Atomic_exchange_1_nid_postfix(&byte, 0xa5, SeqCst) == 0 && byte == 0xa5);
    std::uint8_t expectedByte = 0;
    Require(_Atomic_compare_exchange_strong_1_nid_postfix(&byte, &expectedByte, 1, SeqCst, SeqCst) == 0 && expectedByte == 0xa5 && byte == 0xa5);
    Require(_Atomic_compare_exchange_strong_1_nid_postfix(&byte, &expectedByte, 0x3c, SeqCst, SeqCst) == 1 && byte == 0x3c);
    expectedByte = 0;
    Require(_Atomic_compare_exchange_weak_1_nid_postfix(&byte, &expectedByte, 1, SeqCst, Relaxed) == 0 && expectedByte == 0x3c);
    Require(_Atomic_compare_exchange_weak_1_nid_postfix(&byte, &expectedByte, 0x0f, SeqCst, Relaxed) == 1 && byte == 0x0f);
    Require(_Atomic_fetch_sub_1_nid_postfix(&byte, 0x10, SeqCst) == 0x0f && byte == 0xff);
    Require(_Atomic_fetch_and_1_nid_postfix(&byte, 0x3c, Relaxed) == 0xff && byte == 0x3c);
    Require(_Atomic_fetch_xor_1_nid_postfix(&byte, 0xff, AcqRel) == 0x3c && byte == 0xc3);

    std::uint16_t half = 0;
    _Atomic_store_2_nid_postfix(&half, 0x1234, Release);
    Require(half == 0x1234 && _Atomic_exchange_2_nid_postfix(&half, 0xfff0, SeqCst) == 0x1234 && half == 0xfff0);
    Require(_Atomic_fetch_add_2_nid_postfix(&half, 0x20, SeqCst) == 0xfff0 && half == 0x0010);
    Require(_Atomic_fetch_and_2_nid_postfix(&half, 0x0018, SeqCst) == 0x0010 && half == 0x0010);
    Require(_Atomic_fetch_or_2_nid_postfix(&half, 0x0101, SeqCst) == 0x0010 && half == 0x0111);
    Require(_Atomic_fetch_xor_2_nid_postfix(&half, 0x0110, SeqCst) == 0x0111 && half == 0x0001);
    std::uint16_t expectedHalf = 2;
    Require(_Atomic_compare_exchange_weak_2_nid_postfix(&half, &expectedHalf, 9, SeqCst, Relaxed) == 0 && expectedHalf == 1);
    Require(_Atomic_compare_exchange_weak_2_nid_postfix(&half, &expectedHalf, 9, SeqCst, Relaxed) == 1 && half == 9);

    std::uint32_t word = 0;
    _Atomic_store_4_nid_postfix(&word, 0x00ff00ffu, SeqCst);
    Require(word == 0x00ff00ffu && _Atomic_fetch_or_4_nid_postfix(&word, 0xff000000u, SeqCst) == 0x00ff00ffu && word == 0xffff00ffu);
    Require(_Atomic_fetch_xor_4_nid_postfix(&word, 0xffffffffu, SeqCst) == 0xffff00ffu && word == 0x0000ff00u);
    std::uint32_t expectedWord = 0;
    Require(_Atomic_compare_exchange_strong_4_nid_postfix(&word, &expectedWord, 1, SeqCst, SeqCst) == 0 && expectedWord == 0x0000ff00u);
    Require(_Atomic_compare_exchange_strong_4_nid_postfix(&word, &expectedWord, 1, SeqCst, SeqCst) == 1 && word == 1);

    std::uint64_t wide = 0x8000000000000001ull;
    Require(_Atomic_fetch_sub_8_nid_postfix(&wide, 2, SeqCst) == 0x8000000000000001ull && wide == 0x7fffffffffffffffull);
    Require(_Atomic_fetch_and_8_nid_postfix(&wide, 0xffffffff00000000ull, SeqCst) == 0x7fffffffffffffffull && wide == 0x7fffffff00000000ull);
    Require(_Atomic_fetch_or_8_nid_postfix(&wide, 0xffull, SeqCst) == 0x7fffffff00000000ull && wide == 0x7fffffff000000ffull);
    std::uint64_t expectedWide = 0;
    Require(_Atomic_compare_exchange_strong_8_nid_postfix(&wide, &expectedWide, 5, SeqCst, SeqCst) == 0 && expectedWide == 0x7fffffff000000ffull);
    Require(_Atomic_compare_exchange_strong_8_nid_postfix(&wide, &expectedWide, 5, SeqCst, SeqCst) == 1 && wide == 5);

    Require(_Atomic_is_lock_free_1_nid_postfix() == 1 && _Atomic_is_lock_free_2_nid_postfix() == 1 && _Atomic_is_lock_free_8_nid_postfix() == 1);
}

static void CheckTyped() {
    std::uint8_t byte = 0;
    _Atomic_store_1_nid_postfix(&byte, 7, SeqCst);

    Require(byte == 7 && _Atomic_fetch_add_1_nid_postfix(&byte, 250, Relaxed) == 7 && byte == 1);
    Require(_Atomic_fetch_or_1_nid_postfix(&byte, 0x80, AcqRel) == 1 && byte == 0x81);
    std::uint16_t half = 5;
    Require(_Atomic_load_2_nid_postfix(&half, Release) == 5 && _Atomic_fetch_sub_2_nid_postfix(&half, 6, SeqCst) == 5 && half == 0xffff);
    std::uint16_t expectedHalf = 1;
    Require(_Atomic_compare_exchange_strong_2_nid_postfix(&half, &expectedHalf, 2, SeqCst, Relaxed) == 0 && expectedHalf == 0xffff);
    Require(_Atomic_compare_exchange_strong_2_nid_postfix(&half, &expectedHalf, 2, SeqCst, Relaxed) == 1 && half == 2);
    std::uint32_t word = 0xff0f;
    Require(_Atomic_fetch_and_4_nid_postfix(&word, 0xf0ff, Acquire) == 0xff0f && word == 0xf00f);
    Require(_Atomic_exchange_4_nid_postfix(&word, 9, 6) == 0xf00f && word == 9);
    std::uint64_t wide = 0;
    _Atomic_store_8_nid_postfix(&wide, 0x123456789ull, Release);

    Require(_Atomic_load_8_nid_postfix(&wide, Acquire) == 0x123456789ull);
    Require(_Atomic_load_8_nid_postfix(&wide, Release) == 0 && _Atomic_load_8_nid_postfix(&wide, AcqRel) == 0);
    Require(_Atomic_fetch_add_8_nid_postfix(&wide, 1, SeqCst) == 0x123456789ull && wide == 0x12345678aull);
    Require(_Atomic_fetch_add_8_nid_postfix(&wide, 1, 6) == 0 && wide == 0x12345678aull);
    Require(_Atomic_exchange_8_nid_postfix(&wide, 1, 7) == 0 && wide == 0x12345678aull);
    Require(_Atomic_fetch_xor_8_nid_postfix(&wide, 0xf, Relaxed) == 0x12345678aull && wide == 0x123456785ull);
    std::uint64_t expectedWide = 0x123456785ull;
    Require(_Atomic_compare_exchange_weak_8_nid_postfix(&wide, &expectedWide, 3, SeqCst, SeqCst) == 1 && wide == 3);
    Require(_Atomic_is_lock_free_4_nid_postfix() == 1);
}

static void CheckFlagsAndFences() {
    unsigned char flag = 0;
    Require(_Atomic_flag_test_and_set_nid_postfix(&flag, SeqCst) == 0 && flag == 1);
    Require(_Atomic_flag_test_and_set_nid_postfix(&flag, Relaxed) == 1);
    _Atomic_flag_clear_nid_postfix(&flag, Release);

    Require(flag == 0);
    _Atomic_thread_fence_nid_postfix(SeqCst);
    _Atomic_signal_fence_nid_postfix(SeqCst);

}

struct Wide {
    std::uint64_t parts[3];
};

static void CheckGeneric() {
    unsigned char lock = 0;
    Wide target{{1, 2, 3}}, source{{4, 5, 6}}, expected{{1, 2, 3}};
    _Atomic_copy_nid_postfix(&lock, sizeof(Wide), &target, &source, SeqCst);

    Require(std::memcmp(&target, &source, sizeof(Wide)) == 0 && lock == 0);
    Wide other{{7, 8, 9}};
    _Atomic_exchange_nid_postfix(&lock, sizeof(Wide), &target, &other, SeqCst);

    Require(target.parts[0] == 7 && other.parts[0] == 4 && lock == 0);
    const Wide desired{{10, 11, 12}};
    Require(_Atomic_compare_exchange_strong_nid_postfix(&lock, sizeof(Wide), &target, &expected, &desired, SeqCst, SeqCst) == 0);
    Require(std::memcmp(&expected, &target, sizeof(Wide)) == 0 && lock == 0);
    Require(_Atomic_compare_exchange_weak_nid_postfix(&lock, sizeof(Wide), &target, &expected, &desired, SeqCst, SeqCst) == 1);
    Require(std::memcmp(&target, &desired, sizeof(Wide)) == 0 && lock == 0);
}

static void CheckConcurrentGeneric() {
    unsigned char lock = 0;
    Wide counter{{0, 0, 0}};
    constexpr int Iterations = 20000;
    auto worker = [&] {
        for (int i = 0; i < Iterations; ++i) {
            Wide expected;
            _Atomic_copy_nid_postfix(&lock, sizeof(Wide), &expected, &counter, SeqCst);

            Wide next;
            do {
                next = Wide{{expected.parts[0] + 1, expected.parts[1] + 2, expected.parts[2] + 3}};
            } while (!_Atomic_compare_exchange_strong_nid_postfix(&lock, sizeof(Wide), &counter, &expected, &next, SeqCst, SeqCst));
        }
    };
    std::thread first(worker);
    std::thread second(worker);
    first.join();
    second.join();
    Require(counter.parts[0] == 2 * Iterations && counter.parts[1] == 4 * Iterations && counter.parts[2] == 6 * Iterations);
}

static void CheckSized() {
    std::uint8_t byte = 0xa5;
    Require(__atomic_load_1_nid_postfix(&byte, Acquire) == 0xa5);
    std::uint16_t half = 0;
    __atomic_store_2_nid_postfix(&half, 0x1234, Release);
    Require(half == 0x1234);
    Require(__atomic_fetch_add_2_nid_postfix(&half, 0xffff, Relaxed) == 0x1234 && half == 0x1233);
    Require(__atomic_fetch_or_2_nid_postfix(&half, 0x8000, SeqCst) == 0x1233 && half == 0x9233);
    std::uint32_t word = 5;
    Require(__atomic_exchange_4_nid_postfix(&word, 9, AcqRel) == 5 && word == 9);
    Require(__atomic_fetch_sub_4_nid_postfix(&word, 10, SeqCst) == 9 && word == 0xffffffffu);
    Require(__atomic_fetch_and_1_nid_postfix(&byte, 0x0f, SeqCst) == 0xa5 && byte == 0x05);
    std::uint8_t expectedByte = 4;
    Require(__atomic_compare_exchange_1_nid_postfix(&byte, &expectedByte, 7, SeqCst, Relaxed) == 0 && expectedByte == 5 && byte == 5);
    Require(__atomic_compare_exchange_1_nid_postfix(&byte, &expectedByte, 7, SeqCst, Relaxed) == 1 && expectedByte == 5 && byte == 7);
    std::uint64_t wide = 0;
    __atomic_store_8_nid_postfix(&wide, 0x0123456789abcdefull, SeqCst);
    Require(__atomic_load_8_nid_postfix(&wide, SeqCst) == 0x0123456789abcdefull);
    Require(__atomic_fetch_xor_8_nid_postfix(&wide, 0xffffffff00000000ull, SeqCst) == 0x0123456789abcdefull && wide == 0xfedcba9889abcdefull);
    std::uint64_t expectedWide = 0xfedcba9889abcdefull;
    Require(__atomic_compare_exchange_8_nid_postfix(&wide, &expectedWide, 1, SeqCst, SeqCst) == 1 && wide == 1);
    Require(__atomic_exchange_8_nid_postfix(&wide, 2, 6) == 1 && wide == 2);
    Require(__atomic_load_8_nid_postfix(&wide, Release) == 2 && __atomic_load_8_nid_postfix(&wide, AcqRel) == 2 && __atomic_load_8_nid_postfix(&wide, -1) == 2);
    Require(__atomic_fetch_add_8_nid_postfix(&wide, 1, 7) == 2 && wide == 3);

    std::uint64_t counter = 0;
    std::thread threads[4];
    for (auto& thread : threads) {
        thread = std::thread([&counter] {
            for (int i = 0; i < 100000; ++i) __atomic_fetch_add_8_nid_postfix(&counter, 1, Relaxed);
        });
    }
    for (auto& thread : threads) thread.join();
    Require(counter == 400000);
}

static void CheckRemainingSized() {
    std::uint8_t byte = 0;
    __atomic_store_1_nid_postfix(&byte, 0xf0, SeqCst);
    Require(byte == 0xf0 && __atomic_exchange_1_nid_postfix(&byte, 0x0f, SeqCst) == 0xf0 && byte == 0x0f);
    Require(__atomic_fetch_add_1_nid_postfix(&byte, 0xf2, SeqCst) == 0x0f && byte == 0x01);
    Require(__atomic_fetch_sub_1_nid_postfix(&byte, 2, SeqCst) == 0x01 && byte == 0xff);
    Require(__atomic_fetch_or_1_nid_postfix(&byte, 0x00, SeqCst) == 0xff && byte == 0xff);
    Require(__atomic_fetch_xor_1_nid_postfix(&byte, 0x5a, SeqCst) == 0xff && byte == 0xa5);

    std::uint16_t half = 0x8001;
    Require(__atomic_load_2_nid_postfix(&half, Acquire) == 0x8001);
    Require(__atomic_exchange_2_nid_postfix(&half, 0x00ff, SeqCst) == 0x8001 && half == 0x00ff);
    Require(__atomic_fetch_sub_2_nid_postfix(&half, 0x0100, SeqCst) == 0x00ff && half == 0xffff);
    Require(__atomic_fetch_and_2_nid_postfix(&half, 0x0ff0, SeqCst) == 0xffff && half == 0x0ff0);
    Require(__atomic_fetch_xor_2_nid_postfix(&half, 0xffff, SeqCst) == 0x0ff0 && half == 0xf00f);

    std::uint32_t word = 0;
    __atomic_store_4_nid_postfix(&word, 0xfffffffeu, Release);
    Require(__atomic_load_4_nid_postfix(&word, Acquire) == 0xfffffffeu);
    Require(__atomic_fetch_add_4_nid_postfix(&word, 3, SeqCst) == 0xfffffffeu && word == 1);
    Require(__atomic_fetch_or_4_nid_postfix(&word, 0x80000000u, SeqCst) == 1 && word == 0x80000001u);
    Require(__atomic_fetch_and_4_nid_postfix(&word, 0x0000ffffu, SeqCst) == 0x80000001u && word == 1);
    Require(__atomic_fetch_xor_4_nid_postfix(&word, 0xffffffffu, SeqCst) == 1 && word == 0xfffffffeu);

    std::uint64_t wide = 0;
    Require(__atomic_fetch_sub_8_nid_postfix(&wide, 1, SeqCst) == 0 && wide == 0xffffffffffffffffull);
    Require(__atomic_fetch_and_8_nid_postfix(&wide, 0x00000000ffffffffull, SeqCst) == 0xffffffffffffffffull && wide == 0x00000000ffffffffull);
    Require(__atomic_fetch_or_8_nid_postfix(&wide, 0xffff000000000000ull, SeqCst) == 0x00000000ffffffffull && wide == 0xffff0000ffffffffull);
}

static void CheckLegacyFetch() {
    std::uint8_t byte = 0xf0;
    Require(_Fetch_and_seq_cst_1_nid_postfix(&byte, 0x3c) == 0xf0 && byte == 0x30);
    Require(_Fetch_or_seq_cst_1_nid_postfix(&byte, 0x0f) == 0x30 && byte == 0x3f);
    Require(_Fetch_xor_seq_cst_1_nid_postfix(&byte, 0xff) == 0x3f && byte == 0xc0);

    std::uint16_t half = 0xf00f;
    Require(_Fetch_and_seq_cst_2_nid_postfix(&half, 0x0ff0) == 0xf00f && half == 0x0000);
    Require(_Fetch_or_seq_cst_2_nid_postfix(&half, 0x1234) == 0x0000 && half == 0x1234);
    Require(_Fetch_xor_seq_cst_2_nid_postfix(&half, 0x1230) == 0x1234 && half == 0x0004);

    std::uint32_t word = 0xffff0000u;
    Require(_Fetch_and_seq_cst_4_nid_postfix(&word, 0x00ffff00u) == 0xffff0000u && word == 0x00ff0000u);
    Require(_Fetch_or_seq_cst_4_nid_postfix(&word, 0x000000ffu) == 0x00ff0000u && word == 0x00ff00ffu);
    Require(_Fetch_xor_seq_cst_4_nid_postfix(&word, 0x00ff00ffu) == 0x00ff00ffu && word == 0);

    std::uint64_t wide = 0xfffffffffffffffeull;
    Require(_Fetch_add_8_nid_postfix(&wide, 3) == 0xfffffffffffffffeull && wide == 1);
    Require(_Fetch_or_8_nid_postfix(&wide, 0x8000000000000000ull) == 1 && wide == 0x8000000000000001ull);
    Require(_Fetch_and_8_nid_postfix(&wide, 0x8000000000000000ull) == 0x8000000000000001ull && wide == 0x8000000000000000ull);
    Require(_Fetch_xor_8_nid_postfix(&wide, 0xffffffffffffffffull) == 0x8000000000000000ull && wide == 0x7fffffffffffffffull);
}

static void CheckSharedPtrSpinLock() {
    std::uint64_t protectedValue = 0;
    constexpr int Iterations = 25000;
    std::thread threads[4];
    for (auto& thread : threads) {
        thread = std::thread([&] {
            for (int i = 0; i < Iterations; ++i) {
                _Lock_shared_ptr_spin_lock_nid_postfix();
                ++protectedValue;
                _Unlock_shared_ptr_spin_lock_nid_postfix();
            }
        });
    }
    for (auto& thread : threads) thread.join();
    Require(protectedValue == 4 * Iterations);
}

static void CheckLargeAndOverlappingExchange() {
    unsigned char lock = 0;
    std::uint8_t first[512];
    std::uint8_t second[512];
    for (std::size_t i = 0; i < sizeof(first); ++i) {
        first[i] = static_cast<std::uint8_t>(i & 0xffu);
        second[i] = static_cast<std::uint8_t>((i ^ 0x5au) & 0xffu);
    }
    _Atomic_exchange_nid_postfix(&lock, sizeof(first), first, second, SeqCst);
    Require(lock == 0);
    for (std::size_t i = 0; i < sizeof(first); ++i) {
        Require(first[i] == static_cast<std::uint8_t>((i ^ 0x5au) & 0xffu));
        Require(second[i] == static_cast<std::uint8_t>(i & 0xffu));
    }

    std::uint8_t overlapSmall[16];
    for (std::size_t i = 0; i < sizeof(overlapSmall); ++i) overlapSmall[i] = static_cast<std::uint8_t>(i + 1);
    _Atomic_exchange_nid_postfix(&lock, 8, overlapSmall, overlapSmall + 3, SeqCst);
    Require(lock == 0);
    const std::uint8_t expectedSmall[16] = {4, 5, 6, 7, 8, 9, 10, 11, 3, 1, 2, 12, 13, 14, 15, 16};
    Require(std::memcmp(overlapSmall, expectedSmall, sizeof(overlapSmall)) == 0);

    std::uint8_t overlapLarge[600];
    std::uint8_t overlapRef[600];
    for (std::size_t i = 0; i < sizeof(overlapLarge); ++i) {
        overlapLarge[i] = static_cast<std::uint8_t>((i * 7u + 3u) & 0xffu);
        overlapRef[i] = overlapLarge[i];
    }
    _Atomic_exchange_nid_postfix(&lock, 400, overlapLarge, overlapLarge + 100, SeqCst);
    Require(lock == 0);
    for (std::size_t i = 0; i < 400; ++i) {
        const auto byte = overlapRef[i];
        overlapRef[i] = overlapRef[i + 100];
        overlapRef[i + 100] = byte;
    }
    Require(std::memcmp(overlapLarge, overlapRef, sizeof(overlapLarge)) == 0);
}

static void CheckOrderingVisibility() {
    std::uint64_t payload = 0;
    std::uint64_t published = 0;
    unsigned char flag = 1;
    std::thread producer([&] {
        payload = 0x1122334455667788ull;
        _Atomic_store_8_nid_postfix(&published, 1, Release);
        while (_Atomic_flag_test_and_set_nid_postfix(&flag, Acquire) != 0) {
        }
        payload = 0x99aabbccddeeff00ull;
        _Atomic_flag_clear_nid_postfix(&flag, Release);
    });
    while (_Atomic_load_8_nid_postfix(&published, Acquire) == 0) {
    }
    Require(payload == 0x1122334455667788ull);
    _Atomic_thread_fence_nid_postfix(Acquire);
    _Atomic_flag_clear_nid_postfix(&flag, Release);
    producer.join();
    while (_Atomic_flag_test_and_set_nid_postfix(&flag, Acquire) != 0) {
    }
    Require(payload == 0x99aabbccddeeff00ull);
    _Atomic_flag_clear_nid_postfix(&flag, Relaxed);
}

int main() {
    CheckRemainingTyped();
    CheckTyped();
    CheckSized();
    CheckRemainingSized();
    CheckLegacyFetch();
    CheckFlagsAndFences();
    CheckGeneric();
    CheckConcurrentGeneric();
    CheckSharedPtrSpinLock();
    CheckLargeAndOverlappingExchange();
    CheckOrderingVisibility();
    return 0;
}
