#include <stagsort/stagsort.hpp>

#if __has_include("third_party/pdqsort.h")
#include "third_party/pdqsort.h"
#define STAGSORT_HAS_PDQSORT 1
#endif
#if __has_include("third_party/ska_sort.hpp")
#include "third_party/ska_sort.hpp"
#define STAGSORT_HAS_SKASORT 1
#endif
#if __has_include("third_party/kxsort.h")
#include "third_party/kxsort.h"
#define STAGSORT_HAS_KXSORT 1
#endif

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;

inline std::uint64_t splitmix64(std::uint64_t& state) noexcept {
    std::uint64_t z = (state += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31U);
}

double median_of(std::vector<double> vals) {
    std::sort(vals.begin(), vals.end());
    const std::size_t m = vals.size();
    return (m & 1U) ? vals[m / 2U] : 0.5 * (vals[m / 2U - 1U] + vals[m / 2U]);
}

template <typename Vec, typename SortFn>
double time_algo(const Vec& base, int reps, SortFn fn) {
    {
        Vec work = base;
        fn(work);
        if (!std::is_sorted(work.begin(), work.end())) {
            std::cerr << "SORT VERIFICATION FAILED\n";
            std::abort();
        }
    }
    std::vector<double> times;
    times.reserve(static_cast<std::size_t>(reps));
    for (int r = 0; r < reps; ++r) {
        Vec work = base;
        const auto t0 = Clock::now();
        fn(work);
        const auto t1 = Clock::now();
        if (!std::is_sorted(work.begin(), work.end())) {
            std::cerr << "SORT VERIFICATION FAILED\n";
            std::abort();
        }
        times.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());
    }
    return median_of(std::move(times));
}

void print_row(const std::string& algo, double ms, double std_ms) {
    std::cout << "  " << std::left << std::setw(18) << algo
              << " med=" << std::right << std::setw(8) << std::fixed << std::setprecision(3) << ms
              << " ms  (" << std::setprecision(2) << (std_ms / ms) << "x)\n";
}

std::vector<std::int64_t> make_i64(const std::string& dist, std::size_t n) {
    std::vector<std::int64_t> d(n);
    std::uint64_t st = 0x123456789ABCDEF0ULL ^ (static_cast<std::uint64_t>(n) * 0x9E3779B97F4A7C15ULL);
    if (dist == "random_full64") {
        for (std::size_t i = 0U; i < n; ++i) d[i] = static_cast<std::int64_t>(splitmix64(st));
    } else if (dist == "random_u32_range") {
        for (std::size_t i = 0U; i < n; ++i) {
            d[i] = static_cast<std::int64_t>(static_cast<std::int32_t>(splitmix64(st) & 0xFFFFFFFFULL));
        }
    } else if (dist == "nearly_sorted_local") {
        for (std::size_t i = 0U; i < n; ++i) d[i] = static_cast<std::int64_t>(i);
        for (std::size_t k = 0U; k < std::max<std::size_t>(1U, n / 50U); ++k) {
            const std::size_t a = static_cast<std::size_t>(splitmix64(st) % n);
            std::swap(d[a], d[(a + (splitmix64(st) % 32U)) % n]);
        }
    } else if (dist == "nearly_sorted_global") {
        for (std::size_t i = 0U; i < n; ++i) d[i] = static_cast<std::int64_t>(i);
        for (std::size_t k = 0U; k < std::max<std::size_t>(1U, n / 100U); ++k) {
            std::swap(d[splitmix64(st) % n], d[splitmix64(st) % n]);
        }
    } else if (dist == "reverse_sorted") {
        for (std::size_t i = 0U; i < n; ++i) d[i] = static_cast<std::int64_t>(n - i) - static_cast<std::int64_t>(n / 2U);
    } else if (dist == "reverse_nearly_sorted") {
        for (std::size_t i = 0U; i < n; ++i) d[i] = static_cast<std::int64_t>(n - i);
        for (std::size_t k = 0U; k < std::max<std::size_t>(1U, n / 100U); ++k) {
            std::swap(d[splitmix64(st) % n], d[splitmix64(st) % n]);
        }
    } else if (dist == "few_unique_63") {
        std::int64_t vals[63];
        for (int k = 0; k < 63; ++k) vals[k] = static_cast<std::int64_t>(splitmix64(st));
        for (std::size_t i = 0U; i < n; ++i) d[i] = vals[splitmix64(st) % 63ULL];
    } else if (dist == "pipe_organ") {
        const std::size_t half = n / 2U;
        for (std::size_t i = 0U; i < half; ++i) d[i] = static_cast<std::int64_t>(i);
        for (std::size_t i = half; i < n; ++i) d[i] = static_cast<std::int64_t>(n - i);
    } else {
        for (std::size_t i = 0U; i < n; ++i) d[i] = static_cast<std::int64_t>(i) - static_cast<std::int64_t>(n / 2U);
    }
    return d;
}

template <typename Vec>
void bench_group(const std::string& label, const Vec& base, int reps) {
    std::cout << "\n[" << label << " | n=" << base.size() << "]\n";
    const double ms_std = time_algo(base, reps, [](auto& v) { std::sort(v.begin(), v.end()); });
    print_row("std::sort", ms_std, ms_std);
#ifdef STAGSORT_HAS_PDQSORT
    print_row("pdqsort", time_algo(base, reps, [](auto& v) { pdqsort(v.begin(), v.end()); }), ms_std);
#endif
#ifdef STAGSORT_HAS_SKASORT
    if constexpr (std::is_integral_v<typename Vec::value_type>) {
        print_row("ska_sort", time_algo(base, reps, [](auto& v) { ska_sort(v.begin(), v.end()); }), ms_std);
    }
#endif
#ifdef STAGSORT_HAS_KXSORT
    if constexpr (std::is_integral_v<typename Vec::value_type>) {
        print_row("kxsort", time_algo(base, reps, [](auto& v) { kx::radix_sort(v.begin(), v.end()); }), ms_std);
    }
#endif
    print_row("stagsort::in_place", time_algo(base, reps, [](auto& v) { stagsort::sort_in_place(v.begin(), v.end()); }), ms_std);
    print_row("stagsort::sort", time_algo(base, reps, [](auto& v) { stagsort::sort(v.begin(), v.end()); }), ms_std);
}

}  // namespace

int main() {
    for (const std::string& dist : {
             std::string("random_full64"), std::string("random_u32_range"),
             std::string("nearly_sorted_local"), std::string("nearly_sorted_global"),
             std::string("reverse_sorted"), std::string("reverse_nearly_sorted"),
             std::string("few_unique_63"), std::string("pipe_organ"), std::string("sorted")}) {
        bench_group("int64_t | " + dist, make_i64(dist, 2000000U), 5);
    }

    {
        std::vector<std::int32_t> v32(2000000U);
        std::uint64_t st = 0x9988776655443322ULL;
        for (auto& x : v32) x = static_cast<std::int32_t>(splitmix64(st) & 0xFFFFFFFFULL);
        bench_group("int32_t | random_i32", v32, 5);
    }
    {
        std::vector<double> vd(2000000U);
        std::uint64_t st = 0x3344556677889900ULL;
        for (auto& x : vd) x = static_cast<double>(static_cast<std::int64_t>(splitmix64(st))) * 1e-6;
        bench_group("double | random_double", vd, 5);
    }
    {
        std::vector<float> vf(2000000U);
        std::uint64_t st = 0xAABBCCDDEEFF0011ULL;
        for (auto& x : vf) x = static_cast<float>(static_cast<std::int32_t>(splitmix64(st) & 0xFFFFFFFFULL)) * 1e-3f;
        bench_group("float | random_float", vf, 5);
    }
    {
        std::vector<std::string> vs;
        vs.reserve(200000U);
        std::uint64_t st = 0x777788889999AAAAULL;
        for (std::size_t i = 0U; i < 200000U; ++i) {
            vs.push_back("item_" + std::to_string(splitmix64(st)) + "_tail");
        }
        bench_group("std::string | random_str", vs, 5);
    }
    return 0;
}
