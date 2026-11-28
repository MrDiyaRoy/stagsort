#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iostream>
#include <iterator>
#include <memory>
#include <new>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#if __cplusplus >= 202002L
#include <span>
#endif

// Simulate Windows <windows.h> without NOMINMAX after STL headers (as in Windows builds)
#define min(a, b) (((a) < (b)) ? (a) : (b))
#define max(a, b) (((a) > (b)) ? (a) : (b))

#include "stagsort/stagsort.hpp"

#if defined(_MSC_VER)
#define STAGSORT_CHECK(expr)                                                  \
    __pragma(warning(push))                                                   \
    __pragma(warning(disable: 4127))                                          \
    do {                                                                      \
        if (!(expr)) {                                                        \
            std::cerr << "CHECK FAILED: " #expr " (" << __LINE__ << ")\n";    \
            std::abort();                                                     \
        }                                                                     \
    } while (0)                                                               \
    __pragma(warning(pop))
#else
#define STAGSORT_CHECK(expr)                                                  \
    do {                                                                      \
        if (!(expr)) {                                                        \
            std::cerr << "CHECK FAILED: " #expr " (" << __LINE__ << ")\n";    \
            std::abort();                                                     \
        }                                                                     \
    } while (0)
#endif

// Controlled global nothrow allocation failure injector (disabled under TSan runtime interceptors)
#if defined(__clang__)
#if __has_feature(thread_sanitizer)
#define STAGSORT_TSAN_ACTIVE 1
#endif
#elif defined(__SANITIZE_THREAD__)
#define STAGSORT_TSAN_ACTIVE 1
#endif

namespace {
std::atomic<int> g_oom_mode{0};  // 0 = normal, 1 = fail all nothrow, 2 = fail after N calls
std::atomic<int> g_oom_allow_count{0};

#if !defined(STAGSORT_TSAN_ACTIVE)
bool should_fail_nothrow() noexcept {
    const int mode = g_oom_mode.load(std::memory_order_relaxed);
    if (mode == 0) return false;
    if (mode == 1) return true;
    const int rem = g_oom_allow_count.fetch_sub(1, std::memory_order_relaxed);
    return rem <= 0;
}
#endif
}  // namespace

#if !defined(STAGSORT_TSAN_ACTIVE)
void* operator new(std::size_t sz, const std::nothrow_t&) noexcept {
    if (should_fail_nothrow()) return nullptr;
    try {
        return ::operator new(sz);
    } catch (...) {
        return nullptr;
    }
}

void* operator new[](std::size_t sz, const std::nothrow_t&) noexcept {
    if (should_fail_nothrow()) return nullptr;
    try {
        return ::operator new[](sz);
    } catch (...) {
        return nullptr;
    }
}
#endif

namespace {

inline std::uint64_t splitmix64(std::uint64_t& state) noexcept {
    std::uint64_t z = (state += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31U);
}

template <typename T>
void check_oom_patterns(std::size_t n) {
    std::uint64_t st = 0x1122334455667788ULL ^ n ^ sizeof(T);
    std::vector<T> base(n);
    for (std::size_t i = 0; i < n; ++i) {
        if constexpr (std::is_floating_point_v<T>) {
            base[i] = static_cast<T>(static_cast<std::int64_t>(splitmix64(st))) * static_cast<T>(1e-9);
        } else {
            base[i] = static_cast<T>(splitmix64(st));
        }
    }
    std::vector<T> expected = base;
    std::sort(expected.begin(), expected.end());

    // Fail ALL nothrow allocations -> forces fallback to in-place block_qsort
    g_oom_mode.store(1);
    {
        std::vector<T> work = base;
        stagsort::sort(work.begin(), work.end());
        STAGSORT_CHECK(work == expected);
    }
    // Fail mid-operation (allow 1st allocation e.g. outer work, fail bucket/tls scratch)
    g_oom_allow_count.store(1);
    g_oom_mode.store(2);
    {
        std::vector<T> work = base;
        stagsort::sort(work.begin(), work.end());
        STAGSORT_CHECK(work == expected);
    }
    g_oom_mode.store(0);
}

template <typename T>
struct CustomAlloc {
    using value_type = T;
    CustomAlloc() = default;
    template <typename U>
    constexpr CustomAlloc(const CustomAlloc<U>&) noexcept {}
    T* allocate(std::size_t n) { return std::allocator<T>{}.allocate(n); }
    void deallocate(T* p, std::size_t n) { std::allocator<T>{}.deallocate(p, n); }
    friend bool operator==(const CustomAlloc&, const CustomAlloc&) noexcept { return true; }
    friend bool operator!=(const CustomAlloc&, const CustomAlloc&) noexcept { return false; }
};

void test_cpp20_and_macro_safety() {
    // Macro test ensures min/max macros didn't break compilation
    STAGSORT_CHECK(min(3, 5) == 3 && max(3, 5) == 5);

#if __cplusplus >= 202002L
    std::uint64_t st = 0xCAFE1234ULL;
    std::vector<std::int64_t, CustomAlloc<std::int64_t>> cv(5000);
    for (auto& x : cv) x = static_cast<std::int64_t>(splitmix64(st));
    std::vector<std::int64_t> ref(cv.begin(), cv.end());
    std::sort(ref.begin(), ref.end());
    stagsort::sort(cv.begin(), cv.end());
    STAGSORT_CHECK(std::equal(cv.begin(), cv.end(), ref.begin()));

    std::array<double, 1500> arr{};
    for (auto& x : arr) x = static_cast<double>(static_cast<std::int64_t>(splitmix64(st))) * 1e-7;
    auto arr_ref = arr;
    std::sort(arr_ref.begin(), arr_ref.end());
    std::span<double> sp(arr);
    stagsort::sort(sp.begin(), sp.end());  // exercises C++20 std::contiguous_iterator
    STAGSORT_CHECK(arr == arr_ref);
#endif
}

void test_tsan_concurrency() {
    std::vector<std::thread> threads;
    for (int t = 0; t < 6; ++t) {
        threads.emplace_back([t]() {
            std::uint64_t st = static_cast<std::uint64_t>(0x55550000U) + static_cast<std::uint64_t>(t);
            for (int iter = 0; iter < 4; ++iter) {
                std::vector<std::int64_t> v64(25000);
                for (auto& x : v64) x = static_cast<std::int64_t>(splitmix64(st));
                auto r64 = v64;
                std::sort(r64.begin(), r64.end());
                stagsort::sort(v64.begin(), v64.end());
                STAGSORT_CHECK(v64 == r64);

                std::vector<double> vd(20000);
                for (auto& x : vd) x = static_cast<double>(static_cast<std::int64_t>(splitmix64(st))) * 1e-8;
                auto rd = vd;
                std::sort(rd.begin(), rd.end());
                stagsort::sort(vd.begin(), vd.end());
                STAGSORT_CHECK(vd == rd);

                std::vector<std::string> vs;
                vs.reserve(1000);
                for (int i = 0; i < 1000; ++i) vs.push_back("t" + std::to_string(splitmix64(st) % 991ULL));
                auto rs = vs;
                std::sort(rs.begin(), rs.end());
                stagsort::sort(vs.begin(), vs.end());
                STAGSORT_CHECK(vs == rs);
            }
        });
    }
    for (auto& th : threads) th.join();
}

}  // namespace

int main() {
    for (std::size_t n : {std::size_t{500U}, std::size_t{20000U}, std::size_t{160000U}}) {
        check_oom_patterns<std::int64_t>(n);
        check_oom_patterns<std::uint64_t>(n);
        check_oom_patterns<std::int32_t>(n);
        check_oom_patterns<std::int16_t>(n);
        check_oom_patterns<double>(n);
        check_oom_patterns<float>(n);
    }
    test_cpp20_and_macro_safety();
    test_tsan_concurrency();
    std::cout << "ALL OOM-INJECTION, WINDOWS-MACRO, CPP20, AND CONCURRENCY CHECKS PASSED\n";
    return 0;
}
