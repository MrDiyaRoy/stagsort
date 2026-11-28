#include <stagsort/stagsort.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <iostream>
#include <limits>
#include <memory>
#if defined(__unix__) || defined(__APPLE__)
#include <pthread.h>
#else
#include <thread>
#endif
#include <string>
#include <vector>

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

namespace {

inline std::uint64_t splitmix64(std::uint64_t& state) noexcept {
    std::uint64_t z = (state += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31U);
}

template <typename T>
void verify_matches_std(std::vector<T> input, const char* label) {
    std::vector<T> expected = input;
    std::sort(expected.begin(), expected.end());

    std::vector<T> actual = input;
    stagsort::sort(actual.begin(), actual.end());
    if (actual != expected) {
        std::cerr << "FAIL sort on " << label << " (n=" << input.size() << ")\n";
        std::abort();
    }

    std::vector<T> actual_ip = std::move(input);
    stagsort::sort_in_place(actual_ip.begin(), actual_ip.end());
    if (actual_ip != expected) {
        std::cerr << "FAIL sort_in_place on " << label << " (n=" << actual_ip.size() << ")\n";
        std::abort();
    }
}

template <typename IntT>
void test_integral_width(const char* name) {
    std::uint64_t st = 0xCAFEBABE12345678ULL ^ sizeof(IntT);
    const std::vector<std::size_t> sizes = {
        0U, 1U, 2U, 3U, 4U, 7U, 8U, 15U, 16U, 17U, 31U, 32U, 33U, 63U, 64U, 65U,
        255U, 256U, 257U, 1023U, 1024U, 1025U, 32767U, 32768U, 32769U, 131072U, 200000U
    };
    for (std::size_t n : sizes) {
        // 1. Uniform full-width random
        {
            std::vector<IntT> v(n);
            for (std::size_t i = 0U; i < n; ++i) {
                v[i] = static_cast<IntT>(splitmix64(st));
            }
            verify_matches_std(v, name);
        }
        // 2. Min/Max + negatives/positives boundary mix
        if (n > 0U) {
            std::vector<IntT> v(n);
            const IntT lo = std::numeric_limits<IntT>::min();
            const IntT hi = std::numeric_limits<IntT>::max();
            for (std::size_t i = 0U; i < n; ++i) {
                const std::uint64_t r = splitmix64(st) & 7ULL;
                if (r == 0ULL) v[i] = lo;
                else if (r == 1ULL) v[i] = hi;
                else if (r == 2ULL) v[i] = static_cast<IntT>(0);
                else if (r == 3ULL) v[i] = static_cast<IntT>(-1);
                else v[i] = static_cast<IntT>(splitmix64(st));
            }
            verify_matches_std(v, "extremes");
        }
        // 3. Reverse nearly sorted (logs descending with swaps)
        if (n >= 256U) {
            std::vector<IntT> v(n);
            for (std::size_t i = 0U; i < n; ++i) {
                v[i] = static_cast<IntT>(std::numeric_limits<IntT>::max() - static_cast<IntT>(i % 120U));
            }
            for (std::size_t k = 0U; k < n / 200U; ++k) {
                const std::size_t a = static_cast<std::size_t>(splitmix64(st) % n);
                const std::size_t b = static_cast<std::size_t>(splitmix64(st) % n);
                std::swap(v[a], v[b]);
            }
            verify_matches_std(v, "reverse_nearly_sorted");
        }
    }

    // 4. Adversarial 64-bit / 32-bit patterns at large scale (300K)
    constexpr std::size_t kBigN = 300000U;
    {
        // Sorted + single tiny trailing element
        std::vector<IntT> v(kBigN);
        for (std::size_t i = 0U; i < kBigN; ++i) v[i] = static_cast<IntT>(i);
        v.back() = std::numeric_limits<IntT>::min();
        verify_matches_std(v, "sorted_trailing_min");

        // Sorted + single huge leading element
        v.front() = std::numeric_limits<IntT>::max();
        verify_matches_std(v, "sorted_leading_max");
    }
    {
        // All equal & 64/65 distinct values (straddles dict bailout threshold)
        std::vector<IntT> v(kBigN, static_cast<IntT>(42));
        verify_matches_std(v, "all_equal");
        for (std::size_t i = 0U; i < kBigN; ++i) v[i] = static_cast<IntT>(i % 63U);
        verify_matches_std(v, "unique_63");
        for (std::size_t i = 0U; i < kBigN; ++i) v[i] = static_cast<IntT>(i % 65U);
        verify_matches_std(v, "unique_65");
    }
    {
        // Sawtooth & V-shape anti-pipe-organ
        std::vector<IntT> v(kBigN);
        for (std::size_t i = 0U; i < kBigN; ++i) v[i] = static_cast<IntT>((i * 37U) % 257U);
        verify_matches_std(v, "sawtooth");
        for (std::size_t i = 0U; i < kBigN / 2U; ++i) v[i] = static_cast<IntT>(kBigN / 2U - i);
        for (std::size_t i = kBigN / 2U; i < kBigN; ++i) v[i] = static_cast<IntT>(i - kBigN / 2U);
        verify_matches_std(v, "v_shape");
    }
    if constexpr (sizeof(IntT) >= 4U) {
        // Skewed high-bucket (>75% share MSB bucket, forces fallback in MSB split)
        std::vector<IntT> v(kBigN);
        for (std::size_t i = 0U; i < kBigN; ++i) {
            if ((i & 7U) == 0U) v[i] = static_cast<IntT>(splitmix64(st));
            else v[i] = static_cast<IntT>(splitmix64(st) & 0xFFFFU);
        }
        verify_matches_std(v, "skewed_msb_fallback");
    }
}

struct StrictlyOrderedOnly {
    int key;
    int seq;
    // Intentionally NO operator== and NO operator< to verify Compare-only compliance!
};

void* small_stack_worker(void* arg) {
    const int tid = *static_cast<const int*>(arg);
    std::uint64_t st = static_cast<std::uint64_t>(0xABCDEFU) + static_cast<std::uint64_t>(tid);
    for (std::size_t n : {std::size_t{500U}, std::size_t{20000U}, std::size_t{150000U}}) {
        std::vector<std::int64_t> a(n), b(n);
        for (std::size_t i = 0U; i < n; ++i) {
            a[i] = static_cast<std::int64_t>(splitmix64(st));
            b[i] = a[i];
        }
        std::sort(b.begin(), b.end());
        stagsort::sort(a.begin(), a.end());
        if (a != b) std::abort();
    }
    return nullptr;
}

void test_generic_containers_and_types() {
    // 1. std::deque (non-contiguous random access iterator!)
    std::deque<std::int64_t> dq;
    std::uint64_t st = 99991ULL;
    for (int i = 0; i < 5000; ++i) dq.push_back(static_cast<std::int64_t>(splitmix64(st)));
    auto dq_ref = dq;
    std::sort(dq_ref.begin(), dq_ref.end());
    stagsort::sort(dq.begin(), dq.end());
    STAGSORT_CHECK(dq == dq_ref);

    // 2. std::array & raw C pointers
    std::array<std::int64_t, 513> arr;
    for (auto& x : arr) x = static_cast<std::int64_t>(splitmix64(st));
    auto arr_ref = arr;
    std::sort(arr_ref.begin(), arr_ref.end());
    stagsort::sort(arr.data(), arr.data() + arr.size());
    STAGSORT_CHECK(arr == arr_ref);

    // 3. std::string + std::greater<>
    std::vector<std::string> vs;
    for (int i = 0; i < 4000; ++i) {
        vs.push_back("k_" + std::to_string(splitmix64(st) % 997ULL) + "_suffix");
    }
    auto vs_ref = vs;
    std::sort(vs_ref.begin(), vs_ref.end(), std::greater<>{});
    stagsort::sort(vs.begin(), vs.end(), std::greater<>{});
    STAGSORT_CHECK(vs == vs_ref);

    // 4. Move-only std::unique_ptr<int> (no copy constructor!)
    std::vector<std::unique_ptr<int>> ptrs;
    std::vector<int> raw_vals;
    for (int i = 0; i < 2000; ++i) {
        int val = static_cast<int>(splitmix64(st) % 1000ULL) - 500;
        raw_vals.push_back(val);
        ptrs.push_back(std::make_unique<int>(val));
    }
    std::sort(raw_vals.begin(), raw_vals.end());
    stagsort::sort(ptrs.begin(), ptrs.end(), [](const auto& a, const auto& b) { return *a < *b; });
    for (std::size_t i = 0U; i < ptrs.size(); ++i) STAGSORT_CHECK(*ptrs[i] == raw_vals[i]);

    // 5. Custom struct without operator== or operator<
    std::vector<StrictlyOrderedOnly> custom;
    for (int i = 0; i < 3000; ++i) {
        custom.push_back({static_cast<int>(splitmix64(st) % 300ULL), i});
    }
    auto custom_cmp = [](const StrictlyOrderedOnly& a, const StrictlyOrderedOnly& b) {
        return a.key < b.key;
    };
    stagsort::sort(custom.begin(), custom.end(), custom_cmp);
    STAGSORT_CHECK(std::is_sorted(custom.begin(), custom.end(), custom_cmp));

    // 6. Floating point doubles & floats (0..200K, -0.0, +0.0, subnormals, +-inf, NaN safety)
    auto test_fp = [&](auto tag) {
        using FloatT = decltype(tag);
        for (std::size_t n : {std::size_t{0U}, std::size_t{1U}, std::size_t{31U}, std::size_t{32U},
                              std::size_t{33U}, std::size_t{256U}, std::size_t{32769U}, std::size_t{200000U}}) {
            std::vector<FloatT> fp;
            fp.reserve(n);
            if (n >= 8U) {
                fp.push_back(static_cast<FloatT>(-0.0));
                fp.push_back(static_cast<FloatT>(+0.0));
                fp.push_back(-std::numeric_limits<FloatT>::infinity());
                fp.push_back(std::numeric_limits<FloatT>::infinity());
                fp.push_back(std::numeric_limits<FloatT>::denorm_min());
                fp.push_back(-std::numeric_limits<FloatT>::denorm_min());
                fp.push_back(static_cast<FloatT>(3.14159));
                fp.push_back(static_cast<FloatT>(-2.71828));
            }
            while (fp.size() < n) {
                fp.push_back(static_cast<FloatT>(static_cast<std::int64_t>(splitmix64(st))) * static_cast<FloatT>(1e-9));
            }
            auto fp_ref = fp;
            std::sort(fp_ref.begin(), fp_ref.end());
            auto fp_ip = fp;
            stagsort::sort(fp.begin(), fp.end());
            stagsort::sort_in_place(fp_ip.begin(), fp_ip.end());
            for (std::size_t i = 0U; i < n; ++i) {
                STAGSORT_CHECK((fp[i] == fp_ref[i]) && "float radix mismatch");
                STAGSORT_CHECK((fp_ip[i] == fp_ref[i]) && "float inplace mismatch");
            }
        }
        // NaN fallback safety: preserves exact count of NaN and non-NaN values without crashing
        std::vector<FloatT> with_nan(500);
        std::size_t expected_nans = 0U;
        for (std::size_t i = 0U; i < with_nan.size(); ++i) {
            if ((i % 73U) == 0U) {
                with_nan[i] = std::numeric_limits<FloatT>::quiet_NaN();
                ++expected_nans;
            } else {
                with_nan[i] = static_cast<FloatT>(500 - static_cast<int>(i));
            }
        }
        stagsort::sort(with_nan.begin(), with_nan.end());
        std::size_t got_nans = 0U;
        for (FloatT v : with_nan) {
            if (!(v == v)) ++got_nans;
        }
        STAGSORT_CHECK(got_nans == expected_nans);
    };
    test_fp(double{});
    test_fp(float{});
}

void test_small_stack_multithread() {
    constexpr int kThreads = 6;
    int ids[kThreads];
#if defined(__unix__) || defined(__APPLE__)
    pthread_t tids[kThreads];
    pthread_attr_t attr;
    STAGSORT_CHECK(pthread_attr_init(&attr) == 0);
    STAGSORT_CHECK(pthread_attr_setstacksize(&attr, 65536U) == 0);
    for (int t = 0; t < kThreads; ++t) {
        ids[t] = t;
        STAGSORT_CHECK(pthread_create(&tids[t], &attr, small_stack_worker, &ids[t]) == 0);
    }
    for (int t = 0; t < kThreads; ++t) {
        STAGSORT_CHECK(pthread_join(tids[t], nullptr) == 0);
    }
    pthread_attr_destroy(&attr);
#else
    std::vector<std::thread> threads;
    for (int t = 0; t < kThreads; ++t) {
        ids[t] = t;
        threads.emplace_back([&ids, t]() { small_stack_worker(&ids[t]); });
    }
    for (auto& th : threads) th.join();
#endif
}

}  // namespace

int main() {
    test_integral_width<std::int8_t>("int8_t");
    test_integral_width<std::uint8_t>("uint8_t");
    test_integral_width<std::int16_t>("int16_t");
    test_integral_width<std::uint16_t>("uint16_t");
    test_integral_width<std::int32_t>("int32_t");
    test_integral_width<std::uint32_t>("uint32_t");
    test_integral_width<std::int64_t>("int64_t");
    test_integral_width<std::uint64_t>("uint64_t");
    test_generic_containers_and_types();
    test_small_stack_multithread();
    std::cout << "ALL ADVERSARIAL, MULTI-TYPE, AND 64KB-STACK THREAD TESTS PASSED\n";
    return 0;
}
