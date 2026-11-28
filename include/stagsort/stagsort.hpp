#pragma once

// MSVC uses __restrict; GCC/Clang use __restrict__.
#if defined(_MSC_VER) && !defined(__restrict__)
#define __restrict__ __restrict
#endif

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <iterator>
#include <memory>
#include <new>
#include <type_traits>
#include <utility>
#include <vector>

namespace stagsort {
namespace detail {

// ---------------------------------------------------------------------------
// Generic comparison engine (3-scale median/ninther block-quicksort)
// - Arbitrary RandomIt & Compare, move-only safe, O(log N) stack, zero heap
// ---------------------------------------------------------------------------

template <typename RandomIt, typename Compare>
inline void comp_cond_swap(RandomIt a, RandomIt b, Compare& comp) {
    using ValueT = typename std::iterator_traits<RandomIt>::value_type;
    if constexpr (std::is_arithmetic_v<ValueT>) {
        const ValueT va = *a;
        const ValueT vb = *b;
        const bool sw = comp(vb, va);
        *a = sw ? vb : va;
        *b = sw ? va : vb;
    } else {
        if (comp(*b, *a)) {
            std::iter_swap(a, b);
        }
    }
}

template <typename RandomIt, typename Compare>
inline void comp_sort3(RandomIt a, RandomIt b, RandomIt c, Compare& comp) {
    comp_cond_swap(a, b, comp);
    comp_cond_swap(b, c, comp);
    comp_cond_swap(a, b, comp);
}

template <typename RandomIt, typename Compare>
inline void comp_sort5_mid(RandomIt i0, RandomIt i1, RandomIt i2, RandomIt i3, RandomIt i4, Compare& comp) {
    comp_cond_swap(i0, i1, comp);
    comp_cond_swap(i3, i4, comp);
    comp_cond_swap(i0, i3, comp);
    comp_cond_swap(i1, i4, comp);
    comp_sort3(i1, i2, i3, comp);
}

template <typename RandomIt, typename Compare>
inline void insertion_sort_range(RandomIt first, RandomIt last, Compare& comp) {
    if (first == last) return;
    for (RandomIt cur = first + 1; cur < last; ++cur) {
        auto val = std::move(*cur);
        RandomIt pos = cur;
        if (comp(val, *first)) {
            while (pos > first) {
                RandomIt prev = pos - 1;
                *pos = std::move(*prev);
                pos = prev;
            }
            *first = std::move(val);
        } else {
            RandomIt prev = pos - 1;
            while (comp(val, *prev)) {
                *pos = std::move(*prev);
                pos = prev;
                --prev;
            }
            *pos = std::move(val);
        }
    }
}

template <typename RandomIt, typename Compare>
inline void unguarded_insertion_sort_range(RandomIt first, RandomIt last, Compare& comp) {
    if (first == last) return;
    for (RandomIt cur = first + 1; cur < last; ++cur) {
        auto val = std::move(*cur);
        RandomIt pos = cur;
        RandomIt prev = pos - 1;
        while (comp(val, *prev)) {
            *pos = std::move(*prev);
            pos = prev;
            --prev;
        }
        *pos = std::move(val);
    }
}

template <typename RandomIt, typename Compare>
inline bool partial_insertion_sort(RandomIt first, RandomIt last, Compare& comp) {
    if (last - first <= 1) return true;
    std::size_t limit = 0U;
    for (RandomIt cur = first + 1; cur < last; ++cur) {
        auto tmp = std::move(*cur);
        RandomIt pos = cur;
        while (pos > first) {
            RandomIt prev = pos - 1;
            if (!comp(tmp, *prev)) break;
            *pos = std::move(*prev);
            pos = prev;
        }
        *pos = std::move(tmp);
        limit += static_cast<std::size_t>(cur - pos);
        if (limit > 16U) return false;
    }
    return true;
}

template <typename RandomIt, typename Compare>
inline void choose_pivot(RandomIt first, RandomIt last, Compare& comp) {
    const auto n = static_cast<std::size_t>(last - first);
    const auto mid_off = n >> 1U;
    RandomIt mid = first + static_cast<std::ptrdiff_t>(mid_off);
    if (n > 64U) {
        const auto s = static_cast<std::ptrdiff_t>(n >> 3U);
        comp_sort3(first, first + s, first + 2 * s, comp);
        comp_sort3(mid - s, mid, mid + s, comp);
        comp_sort3(last - 1 - 2 * s, last - 1 - s, last - 1, comp);
        comp_sort3(first + s, mid, last - 1 - s, comp);
    } else if (n > 32U) {
        const auto s = static_cast<std::ptrdiff_t>(n >> 2U);
        comp_sort5_mid(first, first + s, mid, last - 1 - s, last - 1, comp);
    } else {
        comp_sort3(first, mid, last - 1, comp);
    }
    std::iter_swap(first, mid);
}

template <std::size_t kBlock, typename RandomIt, typename Compare>
inline std::pair<RandomIt, bool> block_partition_ilp(RandomIt first, RandomIt last, Compare& comp) {
    using ValueT = typename std::iterator_traits<RandomIt>::value_type;
    ValueT pivot(std::move(*first));
    std::uint8_t buf_l[kBlock + 1U];
    std::uint8_t buf_r[kBlock + 1U];
    std::size_t num_l = 0U, num_r = 0U, start_l = 0U, start_r = 0U;
    RandomIt l = first + 1;
    RandomIt r = last - 1;
    bool any_swap = false;

    while (r >= l && static_cast<std::size_t>(r - l + 1) >= 2U * kBlock) {
        if (num_l == 0U) {
            start_l = 0U;
            for (std::size_t i = 0U; i < kBlock; i += 4U) {
                const auto off = static_cast<std::ptrdiff_t>(i);
                buf_l[num_l] = static_cast<std::uint8_t>(i);
                num_l += static_cast<std::size_t>(!comp(l[off], pivot));
                buf_l[num_l] = static_cast<std::uint8_t>(i + 1U);
                num_l += static_cast<std::size_t>(!comp(l[off + 1], pivot));
                buf_l[num_l] = static_cast<std::uint8_t>(i + 2U);
                num_l += static_cast<std::size_t>(!comp(l[off + 2], pivot));
                buf_l[num_l] = static_cast<std::uint8_t>(i + 3U);
                num_l += static_cast<std::size_t>(!comp(l[off + 3], pivot));
            }
        }
        if (num_r == 0U) {
            start_r = 0U;
            for (std::size_t i = 0U; i < kBlock; i += 4U) {
                const auto off = static_cast<std::ptrdiff_t>(i);
                buf_r[num_r] = static_cast<std::uint8_t>(i);
                num_r += static_cast<std::size_t>(!comp(pivot, r[-off]));
                buf_r[num_r] = static_cast<std::uint8_t>(i + 1U);
                num_r += static_cast<std::size_t>(!comp(pivot, r[-(off + 1)]));
                buf_r[num_r] = static_cast<std::uint8_t>(i + 2U);
                num_r += static_cast<std::size_t>(!comp(pivot, r[-(off + 2)]));
                buf_r[num_r] = static_cast<std::uint8_t>(i + 3U);
                num_r += static_cast<std::size_t>(!comp(pivot, r[-(off + 3)]));
            }
        }
        const std::size_t swaps = (num_l < num_r) ? num_l : num_r;
        if (swaps > 0U) {
            any_swap = true;
            ValueT tmp(std::move(l[static_cast<std::ptrdiff_t>(buf_l[start_l])]));
            l[static_cast<std::ptrdiff_t>(buf_l[start_l])] =
                std::move(r[-static_cast<std::ptrdiff_t>(buf_r[start_r])]);
            for (std::size_t k = 1U; k < swaps; ++k) {
                r[-static_cast<std::ptrdiff_t>(buf_r[start_r + k - 1U])] =
                    std::move(l[static_cast<std::ptrdiff_t>(buf_l[start_l + k])]);
                l[static_cast<std::ptrdiff_t>(buf_l[start_l + k])] =
                    std::move(r[-static_cast<std::ptrdiff_t>(buf_r[start_r + k])]);
            }
            r[-static_cast<std::ptrdiff_t>(buf_r[start_r + swaps - 1U])] = std::move(tmp);
        }
        num_l -= swaps;
        num_r -= swaps;
        start_l += swaps;
        start_r += swaps;
        if (num_l == 0U) l += static_cast<std::ptrdiff_t>(kBlock);
        if (num_r == 0U) r -= static_cast<std::ptrdiff_t>(kBlock);
    }

    RandomIt i = l;
    RandomIt j = r;
    for (;;) {
        while (i <= j && comp(*i, pivot)) ++i;
        while (i <= j && comp(pivot, *j)) --j;
        if (i >= j) break;
        any_swap = true;
        std::iter_swap(i++, j--);
    }
    *first = std::move(*j);
    *j = std::move(pivot);
    return {j, any_swap};
}

template <typename RandomIt, typename Compare>
inline std::pair<RandomIt, bool> partition_right_branching(RandomIt begin, RandomIt end, Compare& comp) {
    using ValueT = typename std::iterator_traits<RandomIt>::value_type;
    ValueT pivot(std::move(*begin));
    RandomIt first = begin;
    RandomIt last = end;
    while (comp(*++first, pivot)) {}
    if (first - 1 == begin) {
        while (first < last && !comp(*--last, pivot)) {}
    } else {
        while (!comp(*--last, pivot)) {}
    }
    const bool already_partitioned = (first >= last);
    while (first < last) {
        std::iter_swap(first, last);
        while (comp(*++first, pivot)) {}
        while (!comp(*--last, pivot)) {}
    }
    RandomIt pivot_pos = first - 1;
    *begin = std::move(*pivot_pos);
    *pivot_pos = std::move(pivot);
    return {pivot_pos, !already_partitioned};
}

template <typename RandomIt, typename Compare>
inline RandomIt partition_left(RandomIt first, RandomIt last, Compare& comp) {
    using ValueT = typename std::iterator_traits<RandomIt>::value_type;
    ValueT pivot(std::move(*first));
    RandomIt i = first;
    RandomIt j = last;
    for (;;) {
        do { ++i; } while (i < last && !comp(pivot, *i));
        do { --j; } while (j > first && comp(pivot, *j));
        if (i >= j) break;
        std::iter_swap(i, j);
    }
    *first = std::move(*j);
    *j = std::move(pivot);
    return j;
}

template <typename RandomIt, typename Compare>
void block_qsort_loop(RandomIt first, RandomIt last, int depth, bool leftmost, Compare& comp) {
    using ValueT = typename std::iterator_traits<RandomIt>::value_type;
    while (static_cast<std::size_t>(last - first) > 24U) {
        if (depth-- <= 0) {
            std::make_heap(first, last, comp);
            std::sort_heap(first, last, comp);
            return;
        }
        choose_pivot(first, last, comp);
        if (!leftmost && !comp(*(first - 1), *first)) {
            RandomIt p = partition_left(first, last, comp);
            first = p + 1;
            continue;
        }
        const auto span = static_cast<std::size_t>(last - first);
        std::pair<RandomIt, bool> res;
        if constexpr (std::is_arithmetic_v<ValueT>) {
            res = (span >= 256U)
                ? block_partition_ilp<64U>(first, last, comp)
                : ((span >= 64U) ? block_partition_ilp<16U>(first, last, comp)
                                 : block_partition_ilp<8U>(first, last, comp));
        } else {
            res = partition_right_branching(first, last, comp);
        }
        RandomIt p = res.first;
        if (!res.second) {
            const bool l_done = partial_insertion_sort(first, p, comp);
            const bool r_done = partial_insertion_sort(p + 1, last, comp);
            if (l_done && r_done) return;
            if (l_done) {
                first = p + 1;
                leftmost = false;
                continue;
            }
            if (r_done) {
                last = p;
                continue;
            }
        }
        if ((p - first) < (last - (p + 1))) {
            block_qsort_loop(first, p, depth, leftmost, comp);
            first = p + 1;
            leftmost = false;
        } else {
            block_qsort_loop(p + 1, last, depth, false, comp);
            last = p;
        }
    }
    if (leftmost) insertion_sort_range(first, last, comp);
    else unguarded_insertion_sort_range(first, last, comp);
}

template <typename RandomIt, typename Compare>
inline void block_qsort_sort(RandomIt first, RandomIt last, Compare comp) {
    const auto diff = last - first;
    if (diff <= 1) return;
    const auto n = static_cast<std::size_t>(diff);
    if (n <= 24U) {
        insertion_sort_range(first, last, comp);
        return;
    }
    int depth = 0;
    for (std::size_t m = n; m > 1U; m >>= 1U) ++depth;
    block_qsort_loop(first, last, 2 * depth, true, comp);
}

// ---------------------------------------------------------------------------
// Thread-safe, small-stack scratch manager (stack frame < 24 KB total)
// ---------------------------------------------------------------------------

constexpr std::size_t kSmallStackElemCap = 1024U;
constexpr std::size_t kMediumTlsElemCap = 32768U;

struct MediumScratch {
    std::uint64_t stack_buf[kSmallStackElemCap];
    std::unique_ptr<std::uint64_t[]> heap_buf;
    bool* tls_lock = nullptr;
    std::uint64_t* ptr = nullptr;

    explicit MediumScratch(std::size_t u64_needed) noexcept {
        if (u64_needed <= kSmallStackElemCap) {
            ptr = stack_buf;
            return;
        }
        if (u64_needed <= kMediumTlsElemCap) {
            thread_local std::unique_ptr<std::uint64_t[]> tls_buf;
            thread_local bool tls_busy = false;
            if (!tls_busy) {
                if (!tls_buf) {
                    tls_buf.reset(new (std::nothrow) std::uint64_t[kMediumTlsElemCap]);
                }
                if (tls_buf) {
                    tls_busy = true;
                    tls_lock = &tls_busy;
                    ptr = tls_buf.get();
                    return;
                }
            }
        }
        heap_buf.reset(new (std::nothrow) std::uint64_t[u64_needed]);
        ptr = heap_buf.get();
    }

    ~MediumScratch() {
        if (tls_lock != nullptr) *tls_lock = false;
    }

    MediumScratch(const MediumScratch&) = delete;
    MediumScratch& operator=(const MediumScratch&) = delete;
};

// ---------------------------------------------------------------------------
// Shared integer primitives & adaptive helpers (c2_gen6_all8_fast_sorted)
// ---------------------------------------------------------------------------

template <typename CountT>
struct alignas(64) HistBank {
    CountT p[4U][256U]{};
    CountT pad[32U]{};
};

using HistBank16 = HistBank<std::uint16_t>;

template <typename IntT>
inline void small_insertion_int(IntT* a, std::size_t n) noexcept {
    if (n <= 1U) return;
    std::size_t min_idx = 0U;
    for (std::size_t i = 1U; i < n; ++i) {
        if (a[i] < a[min_idx]) min_idx = i;
    }
    std::swap(a[0], a[min_idx]);
    for (std::size_t i = 2U; i < n; ++i) {
        const IntT key = a[i];
        std::size_t j = i;
        while (key < a[j - 1U]) {
            a[j] = a[j - 1U];
            --j;
        }
        a[j] = key;
    }
}

template <typename SignedT>
inline std::size_t branchless_sign_partition32(SignedT* a, std::size_t n) noexcept {
    using UnsignedT = std::make_unsigned_t<SignedT>;
    constexpr unsigned kSignShift = static_cast<unsigned>(sizeof(SignedT) * 8U - 1U);
    constexpr std::size_t kBlock = 32U;
    std::uint8_t buf_l[kBlock];
    std::uint8_t buf_r[kBlock];
    std::size_t num_l = 0U, num_r = 0U, start_l = 0U, start_r = 0U;
    std::size_t l = 0U, r = n;
    while (r > l && (r - l) >= 2U * kBlock) {
        if (num_l == 0U) {
            start_l = 0U;
            for (std::size_t i = 0U; i < kBlock; i += 4U) {
                buf_l[num_l] = static_cast<std::uint8_t>(i);
                num_l += static_cast<std::size_t>((static_cast<UnsignedT>(a[l + i]) >> kSignShift) == 0U);
                buf_l[num_l] = static_cast<std::uint8_t>(i + 1U);
                num_l += static_cast<std::size_t>((static_cast<UnsignedT>(a[l + i + 1U]) >> kSignShift) == 0U);
                buf_l[num_l] = static_cast<std::uint8_t>(i + 2U);
                num_l += static_cast<std::size_t>((static_cast<UnsignedT>(a[l + i + 2U]) >> kSignShift) == 0U);
                buf_l[num_l] = static_cast<std::uint8_t>(i + 3U);
                num_l += static_cast<std::size_t>((static_cast<UnsignedT>(a[l + i + 3U]) >> kSignShift) == 0U);
            }
        }
        if (num_r == 0U) {
            start_r = 0U;
            const std::size_t br = r - 1U;
            for (std::size_t i = 0U; i < kBlock; i += 4U) {
                buf_r[num_r] = static_cast<std::uint8_t>(i);
                num_r += static_cast<std::size_t>((static_cast<UnsignedT>(a[br - i]) >> kSignShift) != 0U);
                buf_r[num_r] = static_cast<std::uint8_t>(i + 1U);
                num_r += static_cast<std::size_t>((static_cast<UnsignedT>(a[br - (i + 1U)]) >> kSignShift) != 0U);
                buf_r[num_r] = static_cast<std::uint8_t>(i + 2U);
                num_r += static_cast<std::size_t>((static_cast<UnsignedT>(a[br - (i + 2U)]) >> kSignShift) != 0U);
                buf_r[num_r] = static_cast<std::uint8_t>(i + 3U);
                num_r += static_cast<std::size_t>((static_cast<UnsignedT>(a[br - (i + 3U)]) >> kSignShift) != 0U);
            }
        }
        const std::size_t swaps = (num_l < num_r) ? num_l : num_r;
        const std::size_t br = r - 1U;
        for (std::size_t k = 0U; k < swaps; ++k) {
            std::swap(a[l + buf_l[start_l + k]], a[br - buf_r[start_r + k]]);
        }
        num_l -= swaps;
        num_r -= swaps;
        start_l += swaps;
        start_r += swaps;
        if (num_l == 0U) l += kBlock;
        if (num_r == 0U) r -= kBlock;
    }
    std::size_t i = l, j = r;
    for (;;) {
        while (i < j && a[i] < 0) ++i;
        while (i < j && a[j - 1U] >= 0) --j;
        if (i >= j) return i;
        std::swap(a[i], a[j - 1U]);
        ++i;
        --j;
    }
}

template <typename CountT>
inline void scatter_u32(const std::uint32_t* __restrict__ src,
                        std::uint32_t* __restrict__ dst,
                        std::size_t n,
                        CountT* __restrict__ h,
                        unsigned shift) noexcept {
    CountT sum = 0U;
    for (std::size_t c = 0U; c < 256U; ++c) {
        const CountT cnt = h[c];
        h[c] = sum;
        sum = static_cast<CountT>(sum + cnt);
    }
    std::size_t i = 0U;
    for (; i + 7U < n; i += 8U) {
        const std::uint32_t v0 = src[i], v1 = src[i + 1U], v2 = src[i + 2U], v3 = src[i + 3U];
        const std::uint32_t v4 = src[i + 4U], v5 = src[i + 5U], v6 = src[i + 6U], v7 = src[i + 7U];
        dst[h[(v0 >> shift) & 0xFFU]++] = v0;
        dst[h[(v1 >> shift) & 0xFFU]++] = v1;
        dst[h[(v2 >> shift) & 0xFFU]++] = v2;
        dst[h[(v3 >> shift) & 0xFFU]++] = v3;
        dst[h[(v4 >> shift) & 0xFFU]++] = v4;
        dst[h[(v5 >> shift) & 0xFFU]++] = v5;
        dst[h[(v6 >> shift) & 0xFFU]++] = v6;
        dst[h[(v7 >> shift) & 0xFFU]++] = v7;
    }
    for (; i < n; ++i) {
        const std::uint32_t v0 = src[i];
        dst[h[(v0 >> shift) & 0xFFU]++] = v0;
    }
}

template <typename CountT, typename Out64T>
inline void scatter_u32_to_64(const std::uint32_t* __restrict__ src,
                              Out64T* __restrict__ dst,
                              std::size_t n,
                              CountT* __restrict__ h,
                              unsigned shift,
                              std::uint64_t hi_prefix) noexcept {
    CountT sum = 0U;
    for (std::size_t c = 0U; c < 256U; ++c) {
        const CountT cnt = h[c];
        h[c] = sum;
        sum = static_cast<CountT>(sum + cnt);
    }
    std::size_t i = 0U;
    for (; i + 7U < n; i += 8U) {
        const std::uint32_t v0 = src[i], v1 = src[i + 1U], v2 = src[i + 2U], v3 = src[i + 3U];
        const std::uint32_t v4 = src[i + 4U], v5 = src[i + 5U], v6 = src[i + 6U], v7 = src[i + 7U];
        dst[h[(v0 >> shift) & 0xFFU]++] = static_cast<Out64T>(hi_prefix | v0);
        dst[h[(v1 >> shift) & 0xFFU]++] = static_cast<Out64T>(hi_prefix | v1);
        dst[h[(v2 >> shift) & 0xFFU]++] = static_cast<Out64T>(hi_prefix | v2);
        dst[h[(v3 >> shift) & 0xFFU]++] = static_cast<Out64T>(hi_prefix | v3);
        dst[h[(v4 >> shift) & 0xFFU]++] = static_cast<Out64T>(hi_prefix | v4);
        dst[h[(v5 >> shift) & 0xFFU]++] = static_cast<Out64T>(hi_prefix | v5);
        dst[h[(v6 >> shift) & 0xFFU]++] = static_cast<Out64T>(hi_prefix | v6);
        dst[h[(v7 >> shift) & 0xFFU]++] = static_cast<Out64T>(hi_prefix | v7);
    }
    for (; i < n; ++i) {
        const std::uint32_t v0 = src[i];
        dst[h[(v0 >> shift) & 0xFFU]++] = static_cast<Out64T>(hi_prefix | v0);
    }
}

template <typename CountT>
inline void scatter_u64_pass(const std::uint64_t* __restrict__ src,
                             std::uint64_t* __restrict__ dst,
                             std::size_t n,
                             CountT* __restrict__ h,
                             unsigned shift) noexcept {
    CountT sum = 0U;
    for (std::size_t c = 0U; c < 256U; ++c) {
        const CountT cnt = h[c];
        h[c] = sum;
        sum = static_cast<CountT>(sum + cnt);
    }
    std::size_t i = 0U;
    for (; i + 7U < n; i += 8U) {
        const std::uint64_t v0 = src[i], v1 = src[i + 1U], v2 = src[i + 2U], v3 = src[i + 3U];
        const std::uint64_t v4 = src[i + 4U], v5 = src[i + 5U], v6 = src[i + 6U], v7 = src[i + 7U];
        dst[h[static_cast<std::size_t>((v0 >> shift) & 0xFFU)]++] = v0;
        dst[h[static_cast<std::size_t>((v1 >> shift) & 0xFFU)]++] = v1;
        dst[h[static_cast<std::size_t>((v2 >> shift) & 0xFFU)]++] = v2;
        dst[h[static_cast<std::size_t>((v3 >> shift) & 0xFFU)]++] = v3;
        dst[h[static_cast<std::size_t>((v4 >> shift) & 0xFFU)]++] = v4;
        dst[h[static_cast<std::size_t>((v5 >> shift) & 0xFFU)]++] = v5;
        dst[h[static_cast<std::size_t>((v6 >> shift) & 0xFFU)]++] = v6;
        dst[h[static_cast<std::size_t>((v7 >> shift) & 0xFFU)]++] = v7;
    }
    for (; i < n; ++i) {
        const std::uint64_t v0 = src[i];
        dst[h[static_cast<std::size_t>((v0 >> shift) & 0xFFU)]++] = v0;
    }
}

// ---------------------------------------------------------------------------
// 64-bit radix core (safe for both unsigned uint64_t & monotonic negative int64_t)
// ---------------------------------------------------------------------------

#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
inline void lsd64_hi16(std::uint64_t* a,
                       std::size_t n,
                       std::uint64_t diff,
                       HistBank16& b0,
                       std::uint64_t* scratch) noexcept {
    std::uint64_t* src = a;
    std::uint64_t* dst = scratch;
    for (int p = 0; p < 4; ++p) {
        const unsigned shift = static_cast<unsigned>(p * 8);
        if (((diff >> shift) & 0xFFULL) == 0ULL) continue;
        scatter_u64_pass(src, dst, n, b0.p[static_cast<std::size_t>(p)], shift);
        std::swap(src, dst);
    }
    HistBank16 h0, h1, h2, h3;
    std::size_t k = 0U;
    for (; k + 3U < n; k += 4U) {
        const std::uint64_t x0 = src[k], x1 = src[k + 1U], x2 = src[k + 2U], x3 = src[k + 3U];
        h0.p[0][static_cast<std::size_t>((x0 >> 32U) & 0xFFU)]++;
        h0.p[1][static_cast<std::size_t>((x0 >> 40U) & 0xFFU)]++;
        h0.p[2][static_cast<std::size_t>((x0 >> 48U) & 0xFFU)]++;
        h0.p[3][static_cast<std::size_t>((x0 >> 56U) & 0xFFU)]++;
        h1.p[0][static_cast<std::size_t>((x1 >> 32U) & 0xFFU)]++;
        h1.p[1][static_cast<std::size_t>((x1 >> 40U) & 0xFFU)]++;
        h1.p[2][static_cast<std::size_t>((x1 >> 48U) & 0xFFU)]++;
        h1.p[3][static_cast<std::size_t>((x1 >> 56U) & 0xFFU)]++;
        h2.p[0][static_cast<std::size_t>((x2 >> 32U) & 0xFFU)]++;
        h2.p[1][static_cast<std::size_t>((x2 >> 40U) & 0xFFU)]++;
        h2.p[2][static_cast<std::size_t>((x2 >> 48U) & 0xFFU)]++;
        h2.p[3][static_cast<std::size_t>((x2 >> 56U) & 0xFFU)]++;
        h3.p[0][static_cast<std::size_t>((x3 >> 32U) & 0xFFU)]++;
        h3.p[1][static_cast<std::size_t>((x3 >> 40U) & 0xFFU)]++;
        h3.p[2][static_cast<std::size_t>((x3 >> 48U) & 0xFFU)]++;
        h3.p[3][static_cast<std::size_t>((x3 >> 56U) & 0xFFU)]++;
    }
    for (; k < n; ++k) {
        const std::uint64_t x0 = src[k];
        h0.p[0][static_cast<std::size_t>((x0 >> 32U) & 0xFFU)]++;
        h0.p[1][static_cast<std::size_t>((x0 >> 40U) & 0xFFU)]++;
        h0.p[2][static_cast<std::size_t>((x0 >> 48U) & 0xFFU)]++;
        h0.p[3][static_cast<std::size_t>((x0 >> 56U) & 0xFFU)]++;
    }
    for (std::size_t p = 0U; p < 4U; ++p) {
        for (std::size_t c = 0U; c < 256U; ++c) {
            h0.p[p][c] = static_cast<std::uint16_t>(h0.p[p][c] + h1.p[p][c] + h2.p[p][c] + h3.p[p][c]);
        }
    }
    for (int p = 0; p < 4; ++p) {
        const unsigned shift = static_cast<unsigned>((p + 4) * 8);
        if (((diff >> shift) & 0xFFULL) == 0ULL) continue;
        scatter_u64_pass(src, dst, n, h0.p[static_cast<std::size_t>(p)], shift);
        std::swap(src, dst);
    }
    if (src != a) std::copy(src, src + n, a);
}

inline void run64_small32k_with_scratch(std::uint64_t* a, std::size_t n, std::uint64_t* scratch_u64) noexcept {
    if (n <= 32U) {
        // NOTE: Caller already handled signed vs unsigned monotonicity before calling radix core.
        // Unsigned ordering on a[] matches within-sign-group order, EXCEPT this helper takes u64* directly:
        // Insertion sort on signed domain is done by caller when needed.
        small_insertion_int(a, n);
        return;
    }
    HistBank16 b0, b1, b2, b3;
    std::uint32_t* buf0 = reinterpret_cast<std::uint32_t*>(scratch_u64);
    const std::uint64_t u0 = a[0];
    std::uint64_t diff = 0ULL;
    std::size_t i = 0U;
    for (; i + 3U < n; i += 4U) {
        const std::uint64_t x0 = a[i], x1 = a[i + 1U], x2 = a[i + 2U], x3 = a[i + 3U];
        buf0[i] = static_cast<std::uint32_t>(x0);
        buf0[i + 1U] = static_cast<std::uint32_t>(x1);
        buf0[i + 2U] = static_cast<std::uint32_t>(x2);
        buf0[i + 3U] = static_cast<std::uint32_t>(x3);
        diff |= (x0 ^ u0) | (x1 ^ u0) | (x2 ^ u0) | (x3 ^ u0);
        b0.p[0][static_cast<std::size_t>(x0 & 0xFFU)]++;
        b0.p[1][static_cast<std::size_t>((x0 >> 8U) & 0xFFU)]++;
        b0.p[2][static_cast<std::size_t>((x0 >> 16U) & 0xFFU)]++;
        b0.p[3][static_cast<std::size_t>((x0 >> 24U) & 0xFFU)]++;
        b1.p[0][static_cast<std::size_t>(x1 & 0xFFU)]++;
        b1.p[1][static_cast<std::size_t>((x1 >> 8U) & 0xFFU)]++;
        b1.p[2][static_cast<std::size_t>((x1 >> 16U) & 0xFFU)]++;
        b1.p[3][static_cast<std::size_t>((x1 >> 24U) & 0xFFU)]++;
        b2.p[0][static_cast<std::size_t>(x2 & 0xFFU)]++;
        b2.p[1][static_cast<std::size_t>((x2 >> 8U) & 0xFFU)]++;
        b2.p[2][static_cast<std::size_t>((x2 >> 16U) & 0xFFU)]++;
        b2.p[3][static_cast<std::size_t>((x2 >> 24U) & 0xFFU)]++;
        b3.p[0][static_cast<std::size_t>(x3 & 0xFFU)]++;
        b3.p[1][static_cast<std::size_t>((x3 >> 8U) & 0xFFU)]++;
        b3.p[2][static_cast<std::size_t>((x3 >> 16U) & 0xFFU)]++;
        b3.p[3][static_cast<std::size_t>((x3 >> 24U) & 0xFFU)]++;
    }
    for (; i < n; ++i) {
        const std::uint64_t x0 = a[i];
        buf0[i] = static_cast<std::uint32_t>(x0);
        diff |= (x0 ^ u0);
        b0.p[0][static_cast<std::size_t>(x0 & 0xFFU)]++;
        b0.p[1][static_cast<std::size_t>((x0 >> 8U) & 0xFFU)]++;
        b0.p[2][static_cast<std::size_t>((x0 >> 16U) & 0xFFU)]++;
        b0.p[3][static_cast<std::size_t>((x0 >> 24U) & 0xFFU)]++;
    }
    if (diff == 0ULL) return;
    for (std::size_t p = 0U; p < 4U; ++p) {
        for (std::size_t c = 0U; c < 256U; ++c) {
            b0.p[p][c] = static_cast<std::uint16_t>(b0.p[p][c] + b1.p[p][c] + b2.p[p][c] + b3.p[p][c]);
        }
    }
    if ((diff >> 32U) != 0ULL) {
        lsd64_hi16(a, n, diff, b0, scratch_u64);
        return;
    }
    int last_p = 0;
    for (int p = 3; p >= 0; --p) {
        if (((diff >> (p * 8)) & 0xFFULL) != 0ULL) {
            last_p = p;
            break;
        }
    }
    std::uint32_t* u_src = buf0;
    std::uint32_t* u_dst = buf0 + n;
    for (int p = 0; p < last_p; ++p) {
        const unsigned shift = static_cast<unsigned>(p * 8);
        if (((diff >> shift) & 0xFFULL) == 0ULL) continue;
        scatter_u32(u_src, u_dst, n, b0.p[static_cast<std::size_t>(p)], shift);
        std::swap(u_src, u_dst);
    }
    const std::uint64_t hi_prefix = u0 & 0xFFFFFFFF00000000ULL;
    scatter_u32_to_64(u_src, a, n, b0.p[static_cast<std::size_t>(last_p)],
                      static_cast<unsigned>(last_p * 8), hi_prefix);
}

template <typename CountT>
inline void run64_heap_lsd_flat(std::uint64_t* a, std::size_t n, std::uint64_t* scratch_u64) noexcept {
    HistBank<CountT> b0, b1, b2, b3;
    const std::uint64_t u0 = a[0];
    std::uint64_t diff = 0ULL;
    std::size_t i = 0U;
    for (; i + 3U < n; i += 4U) {
        const std::uint64_t x0 = a[i], x1 = a[i + 1U], x2 = a[i + 2U], x3 = a[i + 3U];
        diff |= (x0 ^ u0) | (x1 ^ u0) | (x2 ^ u0) | (x3 ^ u0);
        b0.p[0][static_cast<std::size_t>(x0 & 0xFFU)]++;
        b0.p[1][static_cast<std::size_t>((x0 >> 8U) & 0xFFU)]++;
        b0.p[2][static_cast<std::size_t>((x0 >> 16U) & 0xFFU)]++;
        b0.p[3][static_cast<std::size_t>((x0 >> 24U) & 0xFFU)]++;
        b1.p[0][static_cast<std::size_t>(x1 & 0xFFU)]++;
        b1.p[1][static_cast<std::size_t>((x1 >> 8U) & 0xFFU)]++;
        b1.p[2][static_cast<std::size_t>((x1 >> 16U) & 0xFFU)]++;
        b1.p[3][static_cast<std::size_t>((x1 >> 24U) & 0xFFU)]++;
        b2.p[0][static_cast<std::size_t>(x2 & 0xFFU)]++;
        b2.p[1][static_cast<std::size_t>((x2 >> 8U) & 0xFFU)]++;
        b2.p[2][static_cast<std::size_t>((x2 >> 16U) & 0xFFU)]++;
        b2.p[3][static_cast<std::size_t>((x2 >> 24U) & 0xFFU)]++;
        b3.p[0][static_cast<std::size_t>(x3 & 0xFFU)]++;
        b3.p[1][static_cast<std::size_t>((x3 >> 8U) & 0xFFU)]++;
        b3.p[2][static_cast<std::size_t>((x3 >> 16U) & 0xFFU)]++;
        b3.p[3][static_cast<std::size_t>((x3 >> 24U) & 0xFFU)]++;
    }
    for (; i < n; ++i) {
        const std::uint64_t x0 = a[i];
        diff |= (x0 ^ u0);
        b0.p[0][static_cast<std::size_t>(x0 & 0xFFU)]++;
        b0.p[1][static_cast<std::size_t>((x0 >> 8U) & 0xFFU)]++;
        b0.p[2][static_cast<std::size_t>((x0 >> 16U) & 0xFFU)]++;
        b0.p[3][static_cast<std::size_t>((x0 >> 24U) & 0xFFU)]++;
    }
    if (diff == 0ULL) return;
    for (std::size_t p = 0U; p < 4U; ++p) {
        for (std::size_t c = 0U; c < 256U; ++c) {
            b0.p[p][c] = static_cast<CountT>(b0.p[p][c] + b1.p[p][c] + b2.p[p][c] + b3.p[p][c]);
        }
    }
    if ((diff >> 32U) == 0ULL) {
        std::uint32_t* u_src = reinterpret_cast<std::uint32_t*>(scratch_u64);
        std::uint32_t* u_dst = u_src + n;
        std::size_t k = 0U;
        for (; k + 3U < n; k += 4U) {
            u_src[k] = static_cast<std::uint32_t>(a[k]);
            u_src[k + 1U] = static_cast<std::uint32_t>(a[k + 1U]);
            u_src[k + 2U] = static_cast<std::uint32_t>(a[k + 2U]);
            u_src[k + 3U] = static_cast<std::uint32_t>(a[k + 3U]);
        }
        for (; k < n; ++k) u_src[k] = static_cast<std::uint32_t>(a[k]);
        int last_p = 0;
        for (int p = 3; p >= 0; --p) {
            if (((diff >> (p * 8)) & 0xFFULL) != 0ULL) {
                last_p = p;
                break;
            }
        }
        for (int p = 0; p < last_p; ++p) {
            const unsigned shift = static_cast<unsigned>(p * 8);
            if (((diff >> shift) & 0xFFULL) == 0ULL) continue;
            scatter_u32(u_src, u_dst, n, b0.p[static_cast<std::size_t>(p)], shift);
            std::swap(u_src, u_dst);
        }
        const std::uint64_t hi_prefix = u0 & 0xFFFFFFFF00000000ULL;
        scatter_u32_to_64(u_src, a, n, b0.p[static_cast<std::size_t>(last_p)],
                          static_cast<unsigned>(last_p * 8), hi_prefix);
        return;
    }
    std::uint64_t* src = a;
    std::uint64_t* dst = scratch_u64;
    for (int p = 0; p < 4; ++p) {
        const unsigned shift = static_cast<unsigned>(p * 8);
        if (((diff >> shift) & 0xFFULL) == 0ULL) continue;
        scatter_u64_pass(src, dst, n, b0.p[static_cast<std::size_t>(p)], shift);
        std::swap(src, dst);
    }
    HistBank<CountT> h0;
    for (std::size_t k = 0U; k < n; ++k) {
        const std::uint64_t u = src[k];
        h0.p[0][static_cast<std::size_t>((u >> 32U) & 0xFFU)]++;
        h0.p[1][static_cast<std::size_t>((u >> 40U) & 0xFFU)]++;
        h0.p[2][static_cast<std::size_t>((u >> 48U) & 0xFFU)]++;
        h0.p[3][static_cast<std::size_t>((u >> 56U) & 0xFFU)]++;
    }
    for (int p = 0; p < 4; ++p) {
        const unsigned shift = static_cast<unsigned>((p + 4) * 8);
        if (((diff >> shift) & 0xFFULL) == 0ULL) continue;
        scatter_u64_pass(src, dst, n, h0.p[static_cast<std::size_t>(p)], shift);
        std::swap(src, dst);
    }
    if (src != a) std::copy(src, src + n, a);
}

inline void run64_heap_large(std::uint64_t* a, std::size_t n, std::uint64_t* scratch_u64) noexcept {
    if (n >= 131072U) {
        const std::uint64_t u0 = a[0];
        std::uint64_t diff = 0ULL;
        const std::size_t step = n >> 6U;
        for (std::size_t k = 0U; k < n; k += step) diff |= (a[k] ^ u0);
        for (std::size_t k = 1U; k < 16U; ++k) diff |= (a[k] ^ u0);
        if ((diff >> 32U) != 0ULL) {
            int top_bit = 63;
            while (top_bit > 32 && (((diff >> top_bit) & 1ULL) == 0ULL)) --top_bit;
            if (n >= 4000000U && top_bit >= 40) {
                const unsigned top_shift = static_cast<unsigned>(top_bit - 8);
                std::size_t counts[512U]{};
                for (std::size_t k = 0U; k < n; ++k) {
                    ++counts[(a[k] >> top_shift) & 0x1FFU];
                }
                std::size_t max_b = 0U;
                for (std::size_t c = 0U; c < 512U; ++c) {
                    if (counts[c] > max_b) max_b = counts[c];
                }
                if (max_b < (n >> 2U)) {
                    std::size_t off[512U];
                    std::size_t cur[512U];
                    std::size_t sum = 0U;
                    for (std::size_t c = 0U; c < 512U; ++c) {
                        off[c] = sum;
                        cur[c] = sum;
                        sum += counts[c];
                    }
                    for (std::size_t j = 0U; j < n; ++j) {
                        const std::uint64_t v = a[j];
                        scratch_u64[cur[(v >> top_shift) & 0x1FFU]++] = v;
                    }
                    for (std::size_t c = 0U; c < 512U; ++c) {
                        const std::size_t cnt = counts[c];
                        if (cnt == 0U) continue;
                        std::uint64_t* sub_a = a + off[c];
                        std::uint64_t* sub_s = scratch_u64 + off[c];
                        std::copy(sub_s, sub_s + cnt, sub_a);
                        if (cnt <= 1U) continue;
                        if (cnt <= 32768U) {
                            // sub_s has cnt uint64_t's = 2*cnt uint32_t's — L2-warm, zero stack bloat!
                            run64_small32k_with_scratch(sub_a, cnt, sub_s);
                        } else if (cnt <= 0xFFFFFFFFULL) {
                            run64_heap_lsd_flat<std::uint32_t>(sub_a, cnt, sub_s);
                        } else {
                            run64_heap_lsd_flat<std::size_t>(sub_a, cnt, sub_s);
                        }
                    }
                    return;
                }
            }
            int top_p = 7;
            while (top_p > 4 && (((diff >> (top_p * 8)) & 0xFFULL) == 0ULL)) --top_p;
            const unsigned top_shift = static_cast<unsigned>(top_p * 8);
            std::size_t c0[256U]{}, c1[256U]{}, c2[256U]{}, c3[256U]{};
            std::size_t k = 0U;
            for (; k + 3U < n; k += 4U) {
                ++c0[(a[k] >> top_shift) & 0xFFU];
                ++c1[(a[k + 1U] >> top_shift) & 0xFFU];
                ++c2[(a[k + 2U] >> top_shift) & 0xFFU];
                ++c3[(a[k + 3U] >> top_shift) & 0xFFU];
            }
            for (; k < n; ++k) ++c0[(a[k] >> top_shift) & 0xFFU];
            std::size_t max_b = 0U;
            for (std::size_t c = 0U; c < 256U; ++c) {
                c0[c] += c1[c] + c2[c] + c3[c];
                if (c0[c] > max_b) max_b = c0[c];
            }
            if (max_b < (n >> 2U)) {
                std::size_t off[256U];
                std::size_t cur[256U];
                std::size_t sum = 0U;
                for (std::size_t c = 0U; c < 256U; ++c) {
                    off[c] = sum;
                    cur[c] = sum;
                    sum += c0[c];
                }
                for (std::size_t j = 0U; j < n; ++j) {
                    const std::uint64_t v = a[j];
                    scratch_u64[cur[(v >> top_shift) & 0xFFU]++] = v;
                }
                for (std::size_t c = 0U; c < 256U; ++c) {
                    const std::size_t cnt = c0[c];
                    if (cnt == 0U) continue;
                    std::uint64_t* sub_a = a + off[c];
                    std::uint64_t* sub_s = scratch_u64 + off[c];
                    std::copy(sub_s, sub_s + cnt, sub_a);
                    if (cnt <= 1U) continue;
                    if (cnt <= 32768U) {
                        run64_small32k_with_scratch(sub_a, cnt, sub_s);
                    } else if (cnt <= 0xFFFFFFFFULL) {
                        run64_heap_lsd_flat<std::uint32_t>(sub_a, cnt, sub_s);
                    } else {
                        run64_heap_lsd_flat<std::size_t>(sub_a, cnt, sub_s);
                    }
                }
                return;
            }
        }
    }
    if (n <= 0xFFFFFFFFULL) {
        run64_heap_lsd_flat<std::uint32_t>(a, n, scratch_u64);
    } else {
        run64_heap_lsd_flat<std::size_t>(a, n, scratch_u64);
    }
}

// Templated 64-bit radix helper operating directly on ValueT while reading unsigned bits:

template <typename Int64T, typename CountT>
inline void scatter_i64_pass(const Int64T* __restrict__ src,
                             Int64T* __restrict__ dst,
                             std::size_t n,
                             CountT* __restrict__ h,
                             unsigned shift) noexcept {
    CountT sum = 0U;
    for (std::size_t c = 0U; c < 256U; ++c) {
        const CountT cnt = h[c];
        h[c] = sum;
        sum = static_cast<CountT>(sum + cnt);
    }
    std::size_t i = 0U;
    for (; i + 7U < n; i += 8U) {
        const Int64T v0 = src[i], v1 = src[i + 1U], v2 = src[i + 2U], v3 = src[i + 3U];
        const Int64T v4 = src[i + 4U], v5 = src[i + 5U], v6 = src[i + 6U], v7 = src[i + 7U];
        dst[h[static_cast<std::size_t>((static_cast<std::uint64_t>(v0) >> shift) & 0xFFU)]++] = v0;
        dst[h[static_cast<std::size_t>((static_cast<std::uint64_t>(v1) >> shift) & 0xFFU)]++] = v1;
        dst[h[static_cast<std::size_t>((static_cast<std::uint64_t>(v2) >> shift) & 0xFFU)]++] = v2;
        dst[h[static_cast<std::size_t>((static_cast<std::uint64_t>(v3) >> shift) & 0xFFU)]++] = v3;
        dst[h[static_cast<std::size_t>((static_cast<std::uint64_t>(v4) >> shift) & 0xFFU)]++] = v4;
        dst[h[static_cast<std::size_t>((static_cast<std::uint64_t>(v5) >> shift) & 0xFFU)]++] = v5;
        dst[h[static_cast<std::size_t>((static_cast<std::uint64_t>(v6) >> shift) & 0xFFU)]++] = v6;
        dst[h[static_cast<std::size_t>((static_cast<std::uint64_t>(v7) >> shift) & 0xFFU)]++] = v7;
    }
    for (; i < n; ++i) {
        const Int64T v0 = src[i];
        dst[h[static_cast<std::size_t>((static_cast<std::uint64_t>(v0) >> shift) & 0xFFU)]++] = v0;
    }
}

template <typename Int64T>
#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
inline void lsd64_hi16_t(Int64T* in_src,
                         Int64T* out_scratch,
                         std::size_t n,
                         std::uint64_t diff,
                         HistBank16& b0,
                         Int64T* final_target) noexcept {
    Int64T* src = in_src;
    Int64T* dst = out_scratch;
    for (int p = 0; p < 4; ++p) {
        const unsigned shift = static_cast<unsigned>(p * 8);
        if (((diff >> shift) & 0xFFULL) == 0ULL) continue;
        scatter_i64_pass(src, dst, n, b0.p[static_cast<std::size_t>(p)], shift);
        std::swap(src, dst);
    }
    HistBank16 h0, h1, h2, h3;
    std::size_t k = 0U;
    for (; k + 3U < n; k += 4U) {
        const std::uint64_t x0 = static_cast<std::uint64_t>(src[k]);
        const std::uint64_t x1 = static_cast<std::uint64_t>(src[k + 1U]);
        const std::uint64_t x2 = static_cast<std::uint64_t>(src[k + 2U]);
        const std::uint64_t x3 = static_cast<std::uint64_t>(src[k + 3U]);
        h0.p[0][static_cast<std::size_t>((x0 >> 32U) & 0xFFU)]++;
        h0.p[1][static_cast<std::size_t>((x0 >> 40U) & 0xFFU)]++;
        h0.p[2][static_cast<std::size_t>((x0 >> 48U) & 0xFFU)]++;
        h0.p[3][static_cast<std::size_t>((x0 >> 56U) & 0xFFU)]++;
        h1.p[0][static_cast<std::size_t>((x1 >> 32U) & 0xFFU)]++;
        h1.p[1][static_cast<std::size_t>((x1 >> 40U) & 0xFFU)]++;
        h1.p[2][static_cast<std::size_t>((x1 >> 48U) & 0xFFU)]++;
        h1.p[3][static_cast<std::size_t>((x1 >> 56U) & 0xFFU)]++;
        h2.p[0][static_cast<std::size_t>((x2 >> 32U) & 0xFFU)]++;
        h2.p[1][static_cast<std::size_t>((x2 >> 40U) & 0xFFU)]++;
        h2.p[2][static_cast<std::size_t>((x2 >> 48U) & 0xFFU)]++;
        h2.p[3][static_cast<std::size_t>((x2 >> 56U) & 0xFFU)]++;
        h3.p[0][static_cast<std::size_t>((x3 >> 32U) & 0xFFU)]++;
        h3.p[1][static_cast<std::size_t>((x3 >> 40U) & 0xFFU)]++;
        h3.p[2][static_cast<std::size_t>((x3 >> 48U) & 0xFFU)]++;
        h3.p[3][static_cast<std::size_t>((x3 >> 56U) & 0xFFU)]++;
    }
    for (; k < n; ++k) {
        const std::uint64_t x0 = static_cast<std::uint64_t>(src[k]);
        h0.p[0][static_cast<std::size_t>((x0 >> 32U) & 0xFFU)]++;
        h0.p[1][static_cast<std::size_t>((x0 >> 40U) & 0xFFU)]++;
        h0.p[2][static_cast<std::size_t>((x0 >> 48U) & 0xFFU)]++;
        h0.p[3][static_cast<std::size_t>((x0 >> 56U) & 0xFFU)]++;
    }
    for (std::size_t p = 0U; p < 4U; ++p) {
        for (std::size_t c = 0U; c < 256U; ++c) {
            h0.p[p][c] = static_cast<std::uint16_t>(h0.p[p][c] + h1.p[p][c] + h2.p[p][c] + h3.p[p][c]);
        }
    }
    for (int p = 0; p < 4; ++p) {
        const unsigned shift = static_cast<unsigned>((p + 4) * 8);
        if (((diff >> shift) & 0xFFULL) == 0ULL) continue;
        scatter_i64_pass(src, dst, n, h0.p[static_cast<std::size_t>(p)], shift);
        std::swap(src, dst);
    }
    if (src != final_target) std::copy(src, src + n, final_target);
}

template <typename Int64T>
inline void run64_small32k_t(Int64T* a, std::size_t n, std::uint64_t* scratch_u64) noexcept {
    if (n <= 32U) {
        small_insertion_int(a, n);
        return;
    }
    HistBank16 b0, b1, b2, b3;
    std::uint32_t* buf0 = reinterpret_cast<std::uint32_t*>(scratch_u64);
    const std::uint64_t u0 = static_cast<std::uint64_t>(a[0]);
    std::uint64_t diff = 0ULL;
    std::size_t i = 0U;
    for (; i + 3U < n; i += 4U) {
        const std::uint64_t x0 = static_cast<std::uint64_t>(a[i]);
        const std::uint64_t x1 = static_cast<std::uint64_t>(a[i + 1U]);
        const std::uint64_t x2 = static_cast<std::uint64_t>(a[i + 2U]);
        const std::uint64_t x3 = static_cast<std::uint64_t>(a[i + 3U]);
        buf0[i] = static_cast<std::uint32_t>(x0);
        buf0[i + 1U] = static_cast<std::uint32_t>(x1);
        buf0[i + 2U] = static_cast<std::uint32_t>(x2);
        buf0[i + 3U] = static_cast<std::uint32_t>(x3);
        diff |= (x0 ^ u0) | (x1 ^ u0) | (x2 ^ u0) | (x3 ^ u0);
        b0.p[0][static_cast<std::size_t>(x0 & 0xFFU)]++;
        b0.p[1][static_cast<std::size_t>((x0 >> 8U) & 0xFFU)]++;
        b0.p[2][static_cast<std::size_t>((x0 >> 16U) & 0xFFU)]++;
        b0.p[3][static_cast<std::size_t>((x0 >> 24U) & 0xFFU)]++;
        b1.p[0][static_cast<std::size_t>(x1 & 0xFFU)]++;
        b1.p[1][static_cast<std::size_t>((x1 >> 8U) & 0xFFU)]++;
        b1.p[2][static_cast<std::size_t>((x1 >> 16U) & 0xFFU)]++;
        b1.p[3][static_cast<std::size_t>((x1 >> 24U) & 0xFFU)]++;
        b2.p[0][static_cast<std::size_t>(x2 & 0xFFU)]++;
        b2.p[1][static_cast<std::size_t>((x2 >> 8U) & 0xFFU)]++;
        b2.p[2][static_cast<std::size_t>((x2 >> 16U) & 0xFFU)]++;
        b2.p[3][static_cast<std::size_t>((x2 >> 24U) & 0xFFU)]++;
        b3.p[0][static_cast<std::size_t>(x3 & 0xFFU)]++;
        b3.p[1][static_cast<std::size_t>((x3 >> 8U) & 0xFFU)]++;
        b3.p[2][static_cast<std::size_t>((x3 >> 16U) & 0xFFU)]++;
        b3.p[3][static_cast<std::size_t>((x3 >> 24U) & 0xFFU)]++;
    }
    for (; i < n; ++i) {
        const std::uint64_t x0 = static_cast<std::uint64_t>(a[i]);
        buf0[i] = static_cast<std::uint32_t>(x0);
        diff |= (x0 ^ u0);
        b0.p[0][static_cast<std::size_t>(x0 & 0xFFU)]++;
        b0.p[1][static_cast<std::size_t>((x0 >> 8U) & 0xFFU)]++;
        b0.p[2][static_cast<std::size_t>((x0 >> 16U) & 0xFFU)]++;
        b0.p[3][static_cast<std::size_t>((x0 >> 24U) & 0xFFU)]++;
    }
    if (diff == 0ULL) return;
    for (std::size_t p = 0U; p < 4U; ++p) {
        for (std::size_t c = 0U; c < 256U; ++c) {
            b0.p[p][c] = static_cast<std::uint16_t>(b0.p[p][c] + b1.p[p][c] + b2.p[p][c] + b3.p[p][c]);
        }
    }
    if ((diff >> 32U) != 0ULL) {
        lsd64_hi16_t(a, reinterpret_cast<Int64T*>(scratch_u64), n, diff, b0, a);
        return;
    }
    int last_p = 0;
    for (int p = 3; p >= 0; --p) {
        if (((diff >> (p * 8)) & 0xFFULL) != 0ULL) {
            last_p = p;
            break;
        }
    }
    std::uint32_t* u_src = buf0;
    std::uint32_t* u_dst = buf0 + n;
    for (int p = 0; p < last_p; ++p) {
        const unsigned shift = static_cast<unsigned>(p * 8);
        if (((diff >> shift) & 0xFFULL) == 0ULL) continue;
        scatter_u32(u_src, u_dst, n, b0.p[static_cast<std::size_t>(p)], shift);
        std::swap(u_src, u_dst);
    }
    const std::uint64_t hi_prefix = u0 & 0xFFFFFFFF00000000ULL;
    scatter_u32_to_64(u_src, a, n, b0.p[static_cast<std::size_t>(last_p)],
                      static_cast<unsigned>(last_p * 8), hi_prefix);
}

template <typename Int64T>
inline void run64_subbucket_small32k_t(Int64T* sub_s, Int64T* sub_a, std::size_t n) noexcept {
    if (n <= 32U) {
        std::copy(sub_s, sub_s + n, sub_a);
        small_insertion_int(sub_a, n);
        return;
    }
    HistBank16 b0, b1, b2, b3;
    const std::uint64_t u0 = static_cast<std::uint64_t>(sub_s[0]);
    std::uint64_t diff = 0ULL;
    std::size_t i = 0U;
    for (; i + 3U < n; i += 4U) {
        const std::uint64_t x0 = static_cast<std::uint64_t>(sub_s[i]);
        const std::uint64_t x1 = static_cast<std::uint64_t>(sub_s[i + 1U]);
        const std::uint64_t x2 = static_cast<std::uint64_t>(sub_s[i + 2U]);
        const std::uint64_t x3 = static_cast<std::uint64_t>(sub_s[i + 3U]);
        diff |= (x0 ^ u0) | (x1 ^ u0) | (x2 ^ u0) | (x3 ^ u0);
        b0.p[0][static_cast<std::size_t>(x0 & 0xFFU)]++;
        b0.p[1][static_cast<std::size_t>((x0 >> 8U) & 0xFFU)]++;
        b0.p[2][static_cast<std::size_t>((x0 >> 16U) & 0xFFU)]++;
        b0.p[3][static_cast<std::size_t>((x0 >> 24U) & 0xFFU)]++;
        b1.p[0][static_cast<std::size_t>(x1 & 0xFFU)]++;
        b1.p[1][static_cast<std::size_t>((x1 >> 8U) & 0xFFU)]++;
        b1.p[2][static_cast<std::size_t>((x1 >> 16U) & 0xFFU)]++;
        b1.p[3][static_cast<std::size_t>((x1 >> 24U) & 0xFFU)]++;
        b2.p[0][static_cast<std::size_t>(x2 & 0xFFU)]++;
        b2.p[1][static_cast<std::size_t>((x2 >> 8U) & 0xFFU)]++;
        b2.p[2][static_cast<std::size_t>((x2 >> 16U) & 0xFFU)]++;
        b2.p[3][static_cast<std::size_t>((x2 >> 24U) & 0xFFU)]++;
        b3.p[0][static_cast<std::size_t>(x3 & 0xFFU)]++;
        b3.p[1][static_cast<std::size_t>((x3 >> 8U) & 0xFFU)]++;
        b3.p[2][static_cast<std::size_t>((x3 >> 16U) & 0xFFU)]++;
        b3.p[3][static_cast<std::size_t>((x3 >> 24U) & 0xFFU)]++;
    }
    for (; i < n; ++i) {
        const std::uint64_t x0 = static_cast<std::uint64_t>(sub_s[i]);
        diff |= (x0 ^ u0);
        b0.p[0][static_cast<std::size_t>(x0 & 0xFFU)]++;
        b0.p[1][static_cast<std::size_t>((x0 >> 8U) & 0xFFU)]++;
        b0.p[2][static_cast<std::size_t>((x0 >> 16U) & 0xFFU)]++;
        b0.p[3][static_cast<std::size_t>((x0 >> 24U) & 0xFFU)]++;
    }
    if (diff == 0ULL) {
        std::fill_n(sub_a, n, static_cast<Int64T>(u0));
        return;
    }
    for (std::size_t p = 0U; p < 4U; ++p) {
        for (std::size_t c = 0U; c < 256U; ++c) {
            b0.p[p][c] = static_cast<std::uint16_t>(b0.p[p][c] + b1.p[p][c] + b2.p[p][c] + b3.p[p][c]);
        }
    }
    if ((diff >> 32U) != 0ULL) {
        lsd64_hi16_t(sub_s, sub_a, n, diff, b0, sub_a);
        return;
    }
    std::uint32_t* u_src = reinterpret_cast<std::uint32_t*>(sub_s);
    for (std::size_t k = 0U; k < n; ++k) u_src[k] = static_cast<std::uint32_t>(sub_s[k]);
    int last_p = 0;
    for (int p = 3; p >= 0; --p) {
        if (((diff >> (p * 8)) & 0xFFULL) != 0ULL) {
            last_p = p;
            break;
        }
    }
    std::uint32_t* u_dst = u_src + n;
    for (int p = 0; p < last_p; ++p) {
        const unsigned shift = static_cast<unsigned>(p * 8);
        if (((diff >> shift) & 0xFFULL) == 0ULL) continue;
        scatter_u32(u_src, u_dst, n, b0.p[static_cast<std::size_t>(p)], shift);
        std::swap(u_src, u_dst);
    }
    const std::uint64_t hi_prefix = u0 & 0xFFFFFFFF00000000ULL;
    scatter_u32_to_64(u_src, sub_a, n, b0.p[static_cast<std::size_t>(last_p)],
                      static_cast<unsigned>(last_p * 8), hi_prefix);
}

template <typename Int64T, typename CountT>
#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
inline std::uint64_t hist64_low32_t(const Int64T* __restrict__ in_src,
                                    std::size_t n,
                                    std::uint64_t u0,
                                    HistBank<CountT>& b0) noexcept {
    HistBank<CountT> b1, b2, b3;
    std::uint64_t diff = 0ULL;
    std::size_t i = 0U;
    for (; i + 3U < n; i += 4U) {
        const std::uint64_t x0 = static_cast<std::uint64_t>(in_src[i]);
        const std::uint64_t x1 = static_cast<std::uint64_t>(in_src[i + 1U]);
        const std::uint64_t x2 = static_cast<std::uint64_t>(in_src[i + 2U]);
        const std::uint64_t x3 = static_cast<std::uint64_t>(in_src[i + 3U]);
        diff |= (x0 ^ u0) | (x1 ^ u0) | (x2 ^ u0) | (x3 ^ u0);
        b0.p[0][static_cast<std::size_t>(x0 & 0xFFU)]++;
        b0.p[1][static_cast<std::size_t>((x0 >> 8U) & 0xFFU)]++;
        b0.p[2][static_cast<std::size_t>((x0 >> 16U) & 0xFFU)]++;
        b0.p[3][static_cast<std::size_t>((x0 >> 24U) & 0xFFU)]++;
        b1.p[0][static_cast<std::size_t>(x1 & 0xFFU)]++;
        b1.p[1][static_cast<std::size_t>((x1 >> 8U) & 0xFFU)]++;
        b1.p[2][static_cast<std::size_t>((x1 >> 16U) & 0xFFU)]++;
        b1.p[3][static_cast<std::size_t>((x1 >> 24U) & 0xFFU)]++;
        b2.p[0][static_cast<std::size_t>(x2 & 0xFFU)]++;
        b2.p[1][static_cast<std::size_t>((x2 >> 8U) & 0xFFU)]++;
        b2.p[2][static_cast<std::size_t>((x2 >> 16U) & 0xFFU)]++;
        b2.p[3][static_cast<std::size_t>((x2 >> 24U) & 0xFFU)]++;
        b3.p[0][static_cast<std::size_t>(x3 & 0xFFU)]++;
        b3.p[1][static_cast<std::size_t>((x3 >> 8U) & 0xFFU)]++;
        b3.p[2][static_cast<std::size_t>((x3 >> 16U) & 0xFFU)]++;
        b3.p[3][static_cast<std::size_t>((x3 >> 24U) & 0xFFU)]++;
    }
    for (; i < n; ++i) {
        const std::uint64_t x0 = static_cast<std::uint64_t>(in_src[i]);
        diff |= (x0 ^ u0);
        b0.p[0][static_cast<std::size_t>(x0 & 0xFFU)]++;
        b0.p[1][static_cast<std::size_t>((x0 >> 8U) & 0xFFU)]++;
        b0.p[2][static_cast<std::size_t>((x0 >> 16U) & 0xFFU)]++;
        b0.p[3][static_cast<std::size_t>((x0 >> 24U) & 0xFFU)]++;
    }
    for (std::size_t p = 0U; p < 4U; ++p) {
        for (std::size_t c = 0U; c < 256U; ++c) {
            b0.p[p][c] = static_cast<CountT>(b0.p[p][c] + b1.p[p][c] + b2.p[p][c] + b3.p[p][c]);
        }
    }
    return diff;
}

template <typename Int64T, typename CountT>
#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
inline void run64_heap_lsd_flat_t(Int64T* in_src,
                                  Int64T* out_scratch,
                                  std::size_t n,
                                  Int64T* final_target) noexcept {
    HistBank<CountT> b0;
    const std::uint64_t u0 = static_cast<std::uint64_t>(in_src[0]);
    const std::uint64_t diff = hist64_low32_t(in_src, n, u0, b0);
    if (diff == 0ULL) {
        if (in_src != final_target) std::fill_n(final_target, n, static_cast<Int64T>(u0));
        return;
    }
    if ((diff >> 32U) == 0ULL) {
        std::uint32_t* u_src = reinterpret_cast<std::uint32_t*>(out_scratch);
        std::uint32_t* u_dst = u_src + n;
        if (in_src != final_target) {
            u_src = reinterpret_cast<std::uint32_t*>(in_src);
            u_dst = u_src + n;
            for (std::size_t k = 0U; k < n; ++k) u_src[k] = static_cast<std::uint32_t>(in_src[k]);
        } else {
            std::size_t k = 0U;
            for (; k + 3U < n; k += 4U) {
                u_src[k] = static_cast<std::uint32_t>(in_src[k]);
                u_src[k + 1U] = static_cast<std::uint32_t>(in_src[k + 1U]);
                u_src[k + 2U] = static_cast<std::uint32_t>(in_src[k + 2U]);
                u_src[k + 3U] = static_cast<std::uint32_t>(in_src[k + 3U]);
            }
            for (; k < n; ++k) u_src[k] = static_cast<std::uint32_t>(in_src[k]);
        }
        int last_p = 0;
        for (int p = 3; p >= 0; --p) {
            if (((diff >> (p * 8)) & 0xFFULL) != 0ULL) {
                last_p = p;
                break;
            }
        }
        for (int p = 0; p < last_p; ++p) {
            const unsigned shift = static_cast<unsigned>(p * 8);
            if (((diff >> shift) & 0xFFULL) == 0ULL) continue;
            scatter_u32(u_src, u_dst, n, b0.p[static_cast<std::size_t>(p)], shift);
            std::swap(u_src, u_dst);
        }
        const std::uint64_t hi_prefix = u0 & 0xFFFFFFFF00000000ULL;
        scatter_u32_to_64(u_src, final_target, n, b0.p[static_cast<std::size_t>(last_p)],
                          static_cast<unsigned>(last_p * 8), hi_prefix);
        return;
    }
    Int64T* src = in_src;
    Int64T* dst = out_scratch;
    for (int p = 0; p < 4; ++p) {
        const unsigned shift = static_cast<unsigned>(p * 8);
        if (((diff >> shift) & 0xFFULL) == 0ULL) continue;
        scatter_i64_pass(src, dst, n, b0.p[static_cast<std::size_t>(p)], shift);
        std::swap(src, dst);
    }
    std::memset(b0.p, 0, sizeof(b0.p));
    for (std::size_t k = 0U; k < n; ++k) {
        const std::uint64_t u = static_cast<std::uint64_t>(src[k]);
        b0.p[0][static_cast<std::size_t>((u >> 32U) & 0xFFU)]++;
        b0.p[1][static_cast<std::size_t>((u >> 40U) & 0xFFU)]++;
        b0.p[2][static_cast<std::size_t>((u >> 48U) & 0xFFU)]++;
        b0.p[3][static_cast<std::size_t>((u >> 56U) & 0xFFU)]++;
    }
    for (int p = 0; p < 4; ++p) {
        const unsigned shift = static_cast<unsigned>((p + 4) * 8);
        if (((diff >> shift) & 0xFFULL) == 0ULL) continue;
        scatter_i64_pass(src, dst, n, b0.p[static_cast<std::size_t>(p)], shift);
        std::swap(src, dst);
    }
    if (src != final_target) std::copy(src, src + n, final_target);
}

template <typename Int64T>
#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
inline bool msb64_split_and_sort_t(Int64T* a,
                                   std::size_t n,
                                   std::uint64_t* scratch_u64,
                                   unsigned top_shift,
                                   std::size_t num_buckets) noexcept {
    const std::uint64_t mask = static_cast<std::uint64_t>(num_buckets - 1U);
    std::uint32_t counts[1024U]{};
    for (std::size_t k = 0U; k < n; ++k) {
        ++counts[(static_cast<std::uint64_t>(a[k]) >> top_shift) & mask];
    }
    std::uint32_t max_b = 0U;
    for (std::size_t c = 0U; c < num_buckets; ++c) {
        if (counts[c] > max_b) max_b = counts[c];
    }
    if (max_b >= static_cast<std::uint32_t>(n >> 2U)) return false;

    Int64T* scratch = reinterpret_cast<Int64T*>(scratch_u64);
    std::uint32_t off[1024U];
    std::uint32_t cur[1024U];
    std::uint32_t sum = 0U;
    for (std::size_t c = 0U; c < num_buckets; ++c) {
        off[c] = sum;
        cur[c] = sum;
        sum += counts[c];
    }
    for (std::size_t j = 0U; j < n; ++j) {
        const Int64T v = a[j];
        scratch[cur[(static_cast<std::uint64_t>(v) >> top_shift) & mask]++] = v;
    }
    for (std::size_t c = 0U; c < num_buckets; ++c) {
        const std::size_t cnt = counts[c];
        if (cnt == 0U) continue;
        Int64T* sub_a = a + off[c];
        Int64T* sub_s = scratch + off[c];
        if (cnt <= 32768U) {
            run64_subbucket_small32k_t(sub_s, sub_a, cnt);
        } else {
            run64_heap_lsd_flat_t<Int64T, std::uint32_t>(sub_s, sub_a, cnt, sub_a);
        }
    }
    return true;
}

template <typename Int64T>
inline void run64_heap_large_t(Int64T* a, std::size_t n, std::uint64_t* scratch_u64) noexcept {
    if (n >= 131072U && n <= 0xFFFFFFFFULL) {
        const std::uint64_t u0 = static_cast<std::uint64_t>(a[0]);
        std::uint64_t diff = 0ULL;
        const std::size_t step = n >> 6U;
        for (std::size_t k = 0U; k < n; k += step) diff |= (static_cast<std::uint64_t>(a[k]) ^ u0);
        for (std::size_t k = 1U; k < 16U; ++k) diff |= (static_cast<std::uint64_t>(a[k]) ^ u0);
        if ((diff >> 32U) != 0ULL) {
            int top_bit = 63;
            while (top_bit > 32 && (((diff >> top_bit) & 1ULL) == 0ULL)) --top_bit;
            if (n >= 8000000U && top_bit >= 42) {
                if (msb64_split_and_sort_t(a, n, scratch_u64, static_cast<unsigned>(top_bit - 9), 1024U)) return;
            }
            if (n >= 4000000U && top_bit >= 40) {
                if (msb64_split_and_sort_t(a, n, scratch_u64, static_cast<unsigned>(top_bit - 8), 512U)) return;
            }
            int top_p = 7;
            while (top_p > 4 && (((diff >> (top_p * 8)) & 0xFFULL) == 0ULL)) --top_p;
            if (msb64_split_and_sort_t(a, n, scratch_u64, static_cast<unsigned>(top_p * 8), 256U)) return;
        }
    }
    Int64T* scratch = reinterpret_cast<Int64T*>(scratch_u64);
    if (n <= 0xFFFFFFFFULL) {
        run64_heap_lsd_flat_t<Int64T, std::uint32_t>(a, scratch, n, a);
    } else {
        run64_heap_lsd_flat_t<Int64T, std::size_t>(a, scratch, n, a);
    }
}

template <typename Int64T>
#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
inline void radix64_medium_t(Int64T* d,
                             std::size_t seg_start,
                             std::size_t seg_len,
                             std::size_t second_start,
                             std::size_t second_len,
                             std::size_t scratch_n) {
    MediumScratch scratch(scratch_n);
    if (!scratch.ptr) {
        if (seg_len > 1U) block_qsort_sort(d + seg_start, d + seg_start + seg_len, std::less<>{});
        if (second_len > 1U) block_qsort_sort(d + second_start, d + second_start + second_len, std::less<>{});
        return;
    }
    if (seg_len > 1U) run64_small32k_t(d + seg_start, seg_len, scratch.ptr);
    if (second_len > 1U) run64_small32k_t(d + second_start, second_len, scratch.ptr);
}

template <typename Int64T>
inline void radix64_core(Int64T* d, std::size_t n) {
    if (n <= 32U) {
        small_insertion_int(d, n);
        return;
    }
    std::size_t seg_start = 0U;
    std::size_t seg_len = n;
    std::size_t second_start = 0U;
    std::size_t second_len = 0U;

    if constexpr (std::is_signed_v<Int64T>) {
        const std::size_t neg_end = branchless_sign_partition32(d, n);
        const std::size_t pos_len = n - neg_end;
        seg_start = 0U;
        seg_len = neg_end;
        second_start = neg_end;
        second_len = pos_len;
    }
    const std::size_t scratch_n = (seg_len > second_len) ? seg_len : second_len;
    if (scratch_n <= 1U) return;

    if (scratch_n <= 32768U) {
        radix64_medium_t(d, seg_start, seg_len, second_start, second_len, scratch_n);
    } else {
        std::unique_ptr<std::uint64_t[]> heap_buf(new (std::nothrow) std::uint64_t[scratch_n]);
        if (!heap_buf) {
            if (seg_len > 1U) block_qsort_sort(d + seg_start, d + seg_start + seg_len, std::less<>{});
            if (second_len > 1U) block_qsort_sort(d + second_start, d + second_start + second_len, std::less<>{});
            return;
        }
        if (seg_len > 1U) {
            if (seg_len <= 32768U) run64_small32k_t(d + seg_start, seg_len, heap_buf.get());
            else run64_heap_large_t(d + seg_start, seg_len, heap_buf.get());
        }
        if (second_len > 1U) {
            if (second_len <= 32768U) run64_small32k_t(d + second_start, second_len, heap_buf.get());
            else run64_heap_large_t(d + second_start, second_len, heap_buf.get());
        }
    }
}

// ---------------------------------------------------------------------------
// Native 32-bit radix core (2x cache density vs 64-bit)
// ---------------------------------------------------------------------------

template <typename Int32T, typename CountT>
inline void scatter_i32_pass(const Int32T* __restrict__ src,
                             Int32T* __restrict__ dst,
                             std::size_t n,
                             CountT* __restrict__ h,
                             unsigned shift) noexcept {
    CountT sum = 0U;
    for (std::size_t c = 0U; c < 256U; ++c) {
        const CountT cnt = h[c];
        h[c] = sum;
        sum = static_cast<CountT>(sum + cnt);
    }
    std::size_t i = 0U;
    for (; i + 7U < n; i += 8U) {
        const Int32T v0 = src[i], v1 = src[i + 1U], v2 = src[i + 2U], v3 = src[i + 3U];
        const Int32T v4 = src[i + 4U], v5 = src[i + 5U], v6 = src[i + 6U], v7 = src[i + 7U];
        dst[h[(static_cast<std::uint32_t>(v0) >> shift) & 0xFFU]++] = v0;
        dst[h[(static_cast<std::uint32_t>(v1) >> shift) & 0xFFU]++] = v1;
        dst[h[(static_cast<std::uint32_t>(v2) >> shift) & 0xFFU]++] = v2;
        dst[h[(static_cast<std::uint32_t>(v3) >> shift) & 0xFFU]++] = v3;
        dst[h[(static_cast<std::uint32_t>(v4) >> shift) & 0xFFU]++] = v4;
        dst[h[(static_cast<std::uint32_t>(v5) >> shift) & 0xFFU]++] = v5;
        dst[h[(static_cast<std::uint32_t>(v6) >> shift) & 0xFFU]++] = v6;
        dst[h[(static_cast<std::uint32_t>(v7) >> shift) & 0xFFU]++] = v7;
    }
    for (; i < n; ++i) {
        const Int32T v0 = src[i];
        dst[h[(static_cast<std::uint32_t>(v0) >> shift) & 0xFFU]++] = v0;
    }
}

template <typename Int32T, typename CountT>
inline void run32_lsd_flat_t(Int32T* a, std::size_t n, Int32T* scratch) noexcept {
    if (n <= 32U) {
        small_insertion_int(a, n);
        return;
    }
    HistBank<CountT> b0, b1, b2, b3;
    const std::uint32_t u0 = static_cast<std::uint32_t>(a[0]);
    std::uint32_t diff = 0U;
    std::size_t i = 0U;
    for (; i + 3U < n; i += 4U) {
        const std::uint32_t x0 = static_cast<std::uint32_t>(a[i]);
        const std::uint32_t x1 = static_cast<std::uint32_t>(a[i + 1U]);
        const std::uint32_t x2 = static_cast<std::uint32_t>(a[i + 2U]);
        const std::uint32_t x3 = static_cast<std::uint32_t>(a[i + 3U]);
        diff |= (x0 ^ u0) | (x1 ^ u0) | (x2 ^ u0) | (x3 ^ u0);
        b0.p[0][x0 & 0xFFU]++; b0.p[1][(x0 >> 8U) & 0xFFU]++;
        b0.p[2][(x0 >> 16U) & 0xFFU]++; b0.p[3][(x0 >> 24U) & 0xFFU]++;
        b1.p[0][x1 & 0xFFU]++; b1.p[1][(x1 >> 8U) & 0xFFU]++;
        b1.p[2][(x1 >> 16U) & 0xFFU]++; b1.p[3][(x1 >> 24U) & 0xFFU]++;
        b2.p[0][x2 & 0xFFU]++; b2.p[1][(x2 >> 8U) & 0xFFU]++;
        b2.p[2][(x2 >> 16U) & 0xFFU]++; b2.p[3][(x2 >> 24U) & 0xFFU]++;
        b3.p[0][x3 & 0xFFU]++; b3.p[1][(x3 >> 8U) & 0xFFU]++;
        b3.p[2][(x3 >> 16U) & 0xFFU]++; b3.p[3][(x3 >> 24U) & 0xFFU]++;
    }
    for (; i < n; ++i) {
        const std::uint32_t x0 = static_cast<std::uint32_t>(a[i]);
        diff |= (x0 ^ u0);
        b0.p[0][x0 & 0xFFU]++; b0.p[1][(x0 >> 8U) & 0xFFU]++;
        b0.p[2][(x0 >> 16U) & 0xFFU]++; b0.p[3][(x0 >> 24U) & 0xFFU]++;
    }
    if (diff == 0U) return;
    for (std::size_t p = 0U; p < 4U; ++p) {
        for (std::size_t c = 0U; c < 256U; ++c) {
            b0.p[p][c] = static_cast<CountT>(b0.p[p][c] + b1.p[p][c] + b2.p[p][c] + b3.p[p][c]);
        }
    }
    Int32T* src = a;
    Int32T* dst = scratch;
    for (int p = 0; p < 4; ++p) {
        const unsigned shift = static_cast<unsigned>(p * 8);
        if (((diff >> shift) & 0xFFU) == 0U) continue;
        scatter_i32_pass(src, dst, n, b0.p[static_cast<std::size_t>(p)], shift);
        std::swap(src, dst);
    }
    if (src != a) std::copy(src, src + n, a);
}

template <typename Int32T>
inline void run32_heap_large_t(Int32T* a, std::size_t n, Int32T* scratch) noexcept {
    if (n >= 131072U) {
        const std::uint32_t u0 = static_cast<std::uint32_t>(a[0]);
        std::uint32_t diff = 0U;
        const std::size_t step = n >> 6U;
        for (std::size_t k = 0U; k < n; k += step) diff |= (static_cast<std::uint32_t>(a[k]) ^ u0);
        for (std::size_t k = 1U; k < 16U; ++k) diff |= (static_cast<std::uint32_t>(a[k]) ^ u0);
        if ((diff >> 16U) != 0U) {
            int top_p = 3;
            while (top_p > 1 && (((diff >> (top_p * 8)) & 0xFFU) == 0U)) --top_p;
            const unsigned top_shift = static_cast<unsigned>(top_p * 8);
            std::size_t c0[256U]{}, c1[256U]{}, c2[256U]{}, c3[256U]{};
            std::size_t k = 0U;
            for (; k + 3U < n; k += 4U) {
                ++c0[(static_cast<std::uint32_t>(a[k]) >> top_shift) & 0xFFU];
                ++c1[(static_cast<std::uint32_t>(a[k + 1U]) >> top_shift) & 0xFFU];
                ++c2[(static_cast<std::uint32_t>(a[k + 2U]) >> top_shift) & 0xFFU];
                ++c3[(static_cast<std::uint32_t>(a[k + 3U]) >> top_shift) & 0xFFU];
            }
            for (; k < n; ++k) ++c0[(static_cast<std::uint32_t>(a[k]) >> top_shift) & 0xFFU];
            std::size_t max_b = 0U;
            for (std::size_t c = 0U; c < 256U; ++c) {
                c0[c] += c1[c] + c2[c] + c3[c];
                if (c0[c] > max_b) max_b = c0[c];
            }
            if (max_b < (n >> 2U)) {
                std::size_t off[256U];
                std::size_t cur[256U];
                std::size_t sum = 0U;
                for (std::size_t c = 0U; c < 256U; ++c) {
                    off[c] = sum;
                    cur[c] = sum;
                    sum += c0[c];
                }
                for (std::size_t j = 0U; j < n; ++j) {
                    const Int32T v = a[j];
                    scratch[cur[(static_cast<std::uint32_t>(v) >> top_shift) & 0xFFU]++] = v;
                }
                for (std::size_t c = 0U; c < 256U; ++c) {
                    const std::size_t cnt = c0[c];
                    if (cnt == 0U) continue;
                    Int32T* sub_a = a + off[c];
                    Int32T* sub_s = scratch + off[c];
                    std::copy(sub_s, sub_s + cnt, sub_a);
                    if (cnt <= 1U) continue;
                    if (cnt <= 32768U) {
                        run32_lsd_flat_t<Int32T, std::uint16_t>(sub_a, cnt, sub_s);
                    } else if (cnt <= 0xFFFFFFFFULL) {
                        run32_lsd_flat_t<Int32T, std::uint32_t>(sub_a, cnt, sub_s);
                    } else {
                        run32_lsd_flat_t<Int32T, std::size_t>(sub_a, cnt, sub_s);
                    }
                }
                return;
            }
        }
    }
    if (n <= 0xFFFFFFFFULL) {
        run32_lsd_flat_t<Int32T, std::uint32_t>(a, n, scratch);
    } else {
        run32_lsd_flat_t<Int32T, std::size_t>(a, n, scratch);
    }
}

template <typename Int32T>
inline void radix32_core(Int32T* d, std::size_t n) {
    if (n <= 32U) {
        small_insertion_int(d, n);
        return;
    }
    std::size_t seg_start = 0U, seg_len = n, second_start = 0U, second_len = 0U;
    if constexpr (std::is_signed_v<Int32T>) {
        const std::size_t neg_end = branchless_sign_partition32(d, n);
        seg_len = neg_end;
        second_start = neg_end;
        second_len = n - neg_end;
    }
    const std::size_t scratch_n = (seg_len > second_len) ? seg_len : second_len;
    if (scratch_n <= 1U) return;

    if (scratch_n <= 32768U) {
        MediumScratch scratch((scratch_n + 1U) >> 1U);
        if (!scratch.ptr) {
            if (seg_len > 1U) block_qsort_sort(d + seg_start, d + seg_start + seg_len, std::less<>{});
            if (second_len > 1U) block_qsort_sort(d + second_start, d + second_start + second_len, std::less<>{});
            return;
        }
        Int32T* s32 = reinterpret_cast<Int32T*>(scratch.ptr);
        if (seg_len > 1U) run32_lsd_flat_t<Int32T, std::uint16_t>(d + seg_start, seg_len, s32);
        if (second_len > 1U) run32_lsd_flat_t<Int32T, std::uint16_t>(d + second_start, second_len, s32);
    } else {
        std::unique_ptr<Int32T[]> heap_buf(new (std::nothrow) Int32T[scratch_n]);
        if (!heap_buf) {
            if (seg_len > 1U) block_qsort_sort(d + seg_start, d + seg_start + seg_len, std::less<>{});
            if (second_len > 1U) block_qsort_sort(d + second_start, d + second_start + second_len, std::less<>{});
            return;
        }
        if (seg_len > 1U) {
            if (seg_len <= 32768U) run32_lsd_flat_t<Int32T, std::uint16_t>(d + seg_start, seg_len, heap_buf.get());
            else run32_heap_large_t(d + seg_start, seg_len, heap_buf.get());
        }
        if (second_len > 1U) {
            if (second_len <= 32768U) run32_lsd_flat_t<Int32T, std::uint16_t>(d + second_start, second_len, heap_buf.get());
            else run32_heap_large_t(d + second_start, second_len, heap_buf.get());
        }
    }
}

// ---------------------------------------------------------------------------
// 8-bit and 16-bit integer counting/radix sorts
// ---------------------------------------------------------------------------

template <typename Int8T>
inline void sort_8bit(Int8T* d, std::size_t n) noexcept {
    if (n <= 64U) {
        small_insertion_int(d, n);
        return;
    }
    std::size_t counts[256U]{};
    constexpr std::uint8_t kFlip = std::is_signed_v<Int8T> ? 0x80U : 0U;
    for (std::size_t i = 0U; i < n; ++i) {
        ++counts[static_cast<std::uint8_t>(d[i]) ^ kFlip];
    }
    std::size_t off = 0U;
    for (std::size_t b = 0U; b < 256U; ++b) {
        const std::size_t cnt = counts[b];
        if (cnt == 0U) continue;
        const Int8T val = static_cast<Int8T>(static_cast<std::uint8_t>(b) ^ kFlip);
        std::fill_n(d + off, cnt, val);
        off += cnt;
    }
}

template <typename Int16T>
inline void sort_16bit(Int16T* d, std::size_t n) {
    if (n <= 64U) {
        small_insertion_int(d, n);
        return;
    }
    std::unique_ptr<Int16T[]> scratch(new (std::nothrow) Int16T[n]);
    if (!scratch) {
        block_qsort_sort(d, d + n, std::less<>{});
        return;
    }
    constexpr std::uint16_t kFlip = std::is_signed_v<Int16T> ? 0x8000U : 0U;
    std::size_t c0[256U]{}, c1[256U]{};
    const std::uint16_t u0 = static_cast<std::uint16_t>(d[0]) ^ kFlip;
    std::uint16_t diff = 0U;
    for (std::size_t i = 0U; i < n; ++i) {
        const std::uint16_t u = static_cast<std::uint16_t>(d[i]) ^ kFlip;
        diff |= (u ^ u0);
        ++c0[u & 0xFFU];
        ++c1[(u >> 8U) & 0xFFU];
    }
    if (diff == 0U) return;
    Int16T* src = d;
    Int16T* dst = scratch.get();
    if ((diff & 0xFFU) != 0U) {
        std::size_t sum = 0U;
        for (std::size_t c = 0U; c < 256U; ++c) {
            const std::size_t cnt = c0[c];
            c0[c] = sum;
            sum += cnt;
        }
        for (std::size_t i = 0U; i < n; ++i) {
            const Int16T v = src[i];
            const std::uint16_t u = static_cast<std::uint16_t>(v) ^ kFlip;
            dst[c0[u & 0xFFU]++] = v;
        }
        std::swap(src, dst);
    }
    if ((diff >> 8U) != 0U) {
        std::size_t sum = 0U;
        for (std::size_t c = 0U; c < 256U; ++c) {
            const std::size_t cnt = c1[c];
            c1[c] = sum;
            sum += cnt;
        }
        for (std::size_t i = 0U; i < n; ++i) {
            const Int16T v = src[i];
            const std::uint16_t u = static_cast<std::uint16_t>(v) ^ kFlip;
            dst[c1[(u >> 8U) & 0xFFU]++] = v;
        }
        std::swap(src, dst);
    }
    if (src != d) std::copy(src, src + n, d);
}

// ---------------------------------------------------------------------------
// Width-generic radix dispatcher + adaptive structural fast paths
// ---------------------------------------------------------------------------

template <typename IntT>
inline void dispatch_radix_core(IntT* d, std::size_t n) {
    if constexpr (sizeof(IntT) == 8U) {
        radix64_core(d, n);
    } else if constexpr (sizeof(IntT) == 4U) {
        radix32_core(d, n);
    } else if constexpr (sizeof(IntT) == 2U) {
        sort_16bit(d, n);
    } else if constexpr (sizeof(IntT) == 1U) {
        sort_8bit(d, n);
    } else {
        block_qsort_sort(d, d + n, std::less<>{});
    }
}

template <typename IntT>
struct DictSlot {
    IntT key;
    std::size_t cnt;
    bool used;
};

template <typename IntT>
#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
inline bool try_small_dict_sort(IntT* d, std::size_t n) noexcept {
    // 256-slot open addressing (up to 64 distinct values in L1 cache)
    DictSlot<IntT> table[256U]{};
    std::size_t active[64U];
    std::size_t distinct = 0U;
    for (std::size_t i = 0U; i < n; ++i) {
        const IntT v = d[i];
        const std::uint64_t u = static_cast<std::uint64_t>(v);
        std::size_t idx = static_cast<std::size_t>(((u ^ (u >> 30U)) * 0xBF58476D1CE4E5B9ULL) >> 56U);
        while (table[idx].used && table[idx].key != v) idx = (idx + 1U) & 255U;
        if (!table[idx].used) {
            if (distinct == 64U) return false;
            table[idx].key = v;
            table[idx].cnt = 1U;
            table[idx].used = true;
            active[distinct++] = idx;
        } else {
            ++table[idx].cnt;
        }
    }
    std::pair<IntT, std::size_t> items[64U];
    for (std::size_t k = 0U; k < distinct; ++k) items[k] = {table[active[k]].key, table[active[k]].cnt};
    std::sort(items, items + distinct, [](const auto& a, const auto& b) { return a.first < b.first; });
    std::size_t off = 0U;
    for (std::size_t k = 0U; k < distinct; ++k) {
        std::fill_n(d + off, items[k].second, items[k].first);
        off += items[k].second;
    }
    return true;
}

template <typename IntT>
#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
inline bool try_bitonic_sort(IntT* d, std::size_t n) noexcept {
    std::size_t peak = 1U;
    while (peak < n && d[peak - 1U] <= d[peak]) ++peak;
    if (peak == n) return true;
    std::size_t dec = peak;
    while (dec < n && d[dec - 1U] >= d[dec]) ++dec;
    if (dec != n) return false;
    std::reverse(d + peak, d + n);
    std::unique_ptr<IntT[]> buf(new (std::nothrow) IntT[n]);
    if (!buf) return false;
    std::merge(d, d + peak, d + peak, d + n, buf.get());
    std::copy(buf.get(), buf.get() + n, d);
    return true;
}

template <typename IntT>
#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
inline bool try_outlier_merge_sort_from(IntT* d, std::size_t n, std::size_t kw) {
    while (kw < n && d[kw - 1U] <= d[kw]) ++kw;
    if (kw == n) return true;
    const std::size_t max_out = n >> 3U;
    std::vector<IntT> out;
    try {
        const std::size_t cap_hint = (max_out + 1U < 4096U) ? (max_out + 1U) : std::size_t{4096U};
        out.reserve(cap_hint);
        for (std::size_t i = kw; i < n; ++i) {
            const IntT x = d[i];
            if (kw == 0U || x >= d[kw - 1U]) {
                d[kw++] = x;
                continue;
            }
            if (out.size() == max_out) {
                std::copy(out.begin(), out.end(), d + kw);
                return false;
            }
            if (kw >= 2U && x >= d[kw - 2U]) {
                out.push_back(d[kw - 1U]);
                d[kw - 1U] = x;
            } else {
                const std::size_t look = (n - i - 1U < 5U) ? (n - i - 1U) : 5U;
                std::size_t below = 0U;
                for (std::size_t off = 1U; off <= look; ++off) {
                    below += static_cast<std::size_t>(d[i + off] < d[kw - 1U]);
                }
                if (look >= 3U && below >= 3U) {
                    IntT win[6U];
                    win[0] = x;
                    for (std::size_t off = 1U; off <= look; ++off) win[off] = d[i + off];
                    small_insertion_int(win, look + 1U);
                    const IntT floor_v = win[(look + 1U) >> 1U];
                    const std::size_t min_kw = (kw > 8U) ? (kw - 8U) : 0U;
                    if (d[min_kw] <= floor_v || min_kw == 0U) {
                        while (kw > min_kw && d[kw - 1U] > floor_v && out.size() < max_out) {
                            out.push_back(d[--kw]);
                        }
                        if (kw > min_kw && d[kw - 1U] > floor_v) {
                            std::copy(out.begin(), out.end(), d + kw);
                            return false;
                        }
                        if (kw == 0U || x >= d[kw - 1U]) d[kw++] = x;
                        else out.push_back(x);
                    } else {
                        out.push_back(x);
                    }
                } else if (kw == 1U && i + 1U < n && d[i + 1U] >= x) {
                    out.push_back(d[0]);
                    d[0] = x;
                } else {
                    out.push_back(x);
                }
            }
        }
    } catch (const std::bad_alloc&) {
        if (!out.empty()) std::copy(out.begin(), out.end(), d + kw);
        return false;
    }
    if (out.empty()) return true;
    dispatch_radix_core(out.data(), out.size());
    std::size_t a_i = kw, b_i = out.size(), w = n;
    while (b_i > 0U) {
        if (a_i > 0U && d[a_i - 1U] > out[b_i - 1U]) d[--w] = d[--a_i];
        else d[--w] = out[--b_i];
    }
    return true;
}

template <typename IntT>
inline void adaptive_integer_sort(IntT* d, std::size_t n) {
    if (n <= 32U) {
        small_insertion_int(d, n);
        return;
    }
    if constexpr (sizeof(IntT) == 1U) {
        sort_8bit(d, n);
        return;
    }
    const std::size_t mid = n >> 1U;
    if (d[0] <= d[1] && d[1] <= d[mid] && d[mid] <= d[n - 1U]) {
        std::size_t s = 1U;
        while (s < n && d[s - 1U] <= d[s]) ++s;
        if (s == n) return;
        if (n >= 256U) {
            std::size_t inv = 0U;
            const std::size_t step = n >> 6U;
            for (std::size_t p = step; p < n; p += step) inv += static_cast<std::size_t>(d[p - 1U] > d[p]);
            if (inv <= 12U && try_outlier_merge_sort_from(d, n, s)) return;
        }
    } else if (d[0] >= d[1] && d[1] >= d[mid] && d[mid] >= d[n - 1U]) {
        std::size_t r = 1U;
        while (r < n && d[r - 1U] >= d[r]) ++r;
        if (r == n) {
            std::reverse(d, d + n);
            return;
        }
        if (n >= 256U) {
            std::size_t inv_desc = 0U;
            const std::size_t step = n >> 6U;
            for (std::size_t p = step; p < n && inv_desc <= 12U; p += step) {
                inv_desc += static_cast<std::size_t>(d[p - 1U] < d[p]);
            }
            if (inv_desc <= 12U) {
                std::reverse(d, d + n);
                if (try_outlier_merge_sort_from(d, n, 1U)) return;
            }
        }
    } else if (n >= 256U && d[0] > d[mid] && d[mid] > d[n - 1U]) {
        std::size_t inv_desc = 0U;
        const std::size_t step = n >> 6U;
        for (std::size_t p = step; p < n && inv_desc <= 12U; p += step) {
            inv_desc += static_cast<std::size_t>(d[p - 1U] < d[p]);
        }
        if (inv_desc <= 12U) {
            std::reverse(d, d + n);
            if (try_outlier_merge_sort_from(d, n, 1U)) return;
        }
    }
    if (n >= 256U) {
        const std::size_t q1 = n >> 2U;
        const std::size_t q3 = n - 1U - q1;
        if (d[0] <= d[q1] && d[q1] <= d[mid] && d[mid] >= d[q3] && d[q3] >= d[n - 1U]) {
            if (try_bitonic_sort(d, n)) return;
        }
        std::size_t inv = 0U;
        const std::size_t step = n >> 6U;
        for (std::size_t p = step; p < n; p += step) inv += static_cast<std::size_t>(d[p - 1U] > d[p]);
        if (inv <= 12U && try_outlier_merge_sort_from(d, n, 1U)) return;

        IntT samp[64U];
        for (std::size_t k = 0U; k < 64U; ++k) samp[k] = d[k * step];
        small_insertion_int(samp, 64U);
        std::size_t uniq = 1U;
        for (std::size_t k = 1U; k < 64U; ++k) uniq += static_cast<std::size_t>(samp[k] != samp[k - 1U]);
        if (uniq <= 48U && try_small_dict_sort(d, n)) return;
    }
    dispatch_radix_core(d, n);
}

template <typename FloatT>
inline void adaptive_float_sort(FloatT* d, std::size_t n) {
    static_assert(std::is_same_v<FloatT, float> || std::is_same_v<FloatT, double>,
                  "IEEE-754 float radix requires float or double");
    if (n <= 32U) {
        block_qsort_sort(d, d + n, std::less<>{});
        return;
    }
    const std::size_t mid = n >> 1U;
    if (d[0] <= d[1] && d[1] <= d[mid] && d[mid] <= d[n - 1U]) {
        std::size_t s = 1U;
        while (s < n && d[s - 1U] <= d[s]) ++s;
        if (s == n) return;
    } else if (d[0] >= d[1] && d[1] >= d[mid] && d[mid] >= d[n - 1U]) {
        std::size_t r = 1U;
        while (r < n && d[r - 1U] >= d[r]) ++r;
        if (r == n) {
            std::reverse(d, d + n);
            return;
        }
    }

    using UIntT = std::conditional_t<sizeof(FloatT) == 8U, std::uint64_t, std::uint32_t>;
    using SIntT = std::make_signed_t<UIntT>;
    constexpr unsigned kSignShift = static_cast<unsigned>(sizeof(UIntT) * 8U - 1U);
    constexpr UIntT kSignBit = UIntT{1U} << kSignShift;

    auto flip_to_uint = [&](FloatT v) noexcept -> UIntT {
        UIntT u = 0U;
        std::memcpy(&u, &v, sizeof(u));
        const UIntT mask = static_cast<UIntT>(-static_cast<SIntT>(u >> kSignShift)) | kSignBit;
        return u ^ mask;
    };
    auto unflip_to_float = [&](UIntT u) noexcept -> FloatT {
        const UIntT inv_mask = static_cast<UIntT>((u >> kSignShift) - UIntT{1U}) | kSignBit;
        const UIntT orig = u ^ inv_mask;
        FloatT v{};
        std::memcpy(&v, &orig, sizeof(v));
        return v;
    };

    // Read-only NaN & value-range scan BEFORE modifying caller memory or allocating
    const UIntT u0 = flip_to_uint(d[0]);
    UIntT diff = 0U;
    for (std::size_t i = 0U; i < n; ++i) {
        const FloatT v = d[i];
        if (!(v == v)) {
            block_qsort_sort(d, d + n, std::less<>{});
            return;
        }
        diff |= (flip_to_uint(v) ^ u0);
    }
    if (diff == 0U) return;

    // Peak 1x-N single heap buffer path for >= 131072 elements via MSB bucketing + TLS 32K sort
    if (n >= 131072U && n <= 0xFFFFFFFFULL) {
        const unsigned top_byte_threshold = (sizeof(UIntT) == 8U) ? 32U : 16U;
        if ((diff >> top_byte_threshold) != 0U) {
            int top_bit = static_cast<int>(kSignShift);
            while (top_bit > static_cast<int>(top_byte_threshold) &&
                   (((diff >> static_cast<unsigned>(top_bit)) & UIntT{1U}) == 0U)) {
                --top_bit;
            }
            const bool use_1024 = (sizeof(UIntT) == 8U) && (n >= 8000000U) && (top_bit >= 42);
            const bool use_512 = !use_1024 && (sizeof(UIntT) == 8U) && (top_bit >= 40);
            const std::size_t num_buckets = use_1024 ? 1024U : (use_512 ? 512U : 256U);
            const unsigned bucket_bits = use_1024 ? 10U : (use_512 ? 9U : 8U);
            const unsigned top_shift = (use_1024 || use_512)
                ? static_cast<unsigned>(top_bit + 1 - static_cast<int>(bucket_bits))
                : static_cast<unsigned>((top_bit / 8) * 8);
            const UIntT mask = static_cast<UIntT>(num_buckets - 1U);

            std::uint32_t counts[1024U]{};
            for (std::size_t i = 0U; i < n; ++i) {
                ++counts[(flip_to_uint(d[i]) >> top_shift) & mask];
            }
            std::uint32_t max_b = 0U;
            for (std::size_t c = 0U; c < num_buckets; ++c) {
                if (counts[c] > max_b) max_b = counts[c];
            }
            if (max_b < static_cast<std::uint32_t>(n >> 2U)) {
                std::unique_ptr<UIntT[]> work(new (std::nothrow) UIntT[n]);
                if (!work) {
                    block_qsort_sort(d, d + n, std::less<>{});
                    return;
                }
                std::uint32_t off[1024U];
                std::uint32_t cur[1024U];
                std::uint32_t sum = 0U;
                for (std::size_t c = 0U; c < num_buckets; ++c) {
                    off[c] = sum;
                    cur[c] = sum;
                    sum += counts[c];
                }
                for (std::size_t i = 0U; i < n; ++i) {
                    const UIntT u = flip_to_uint(d[i]);
                    work[cur[(u >> top_shift) & mask]++] = u;
                }
                for (std::size_t c = 0U; c < num_buckets; ++c) {
                    const std::size_t cnt = counts[c];
                    if (cnt == 0U) continue;
                    UIntT* sub_u = work.get() + off[c];
                    FloatT* sub_d = d + off[c];
                    if (cnt <= 32U) {
                        small_insertion_int(sub_u, cnt);
                    } else if (cnt <= 32768U) {
                        const std::size_t u64_need = (sizeof(UIntT) == 8U) ? cnt : ((cnt + 1U) >> 1U);
                        MediumScratch scratch(u64_need);
                        if (!scratch.ptr) {
                            block_qsort_sort(sub_u, sub_u + cnt, std::less<>{});
                        } else if constexpr (sizeof(UIntT) == 8U) {
                            run64_small32k_t(sub_u, cnt, scratch.ptr);
                        } else {
                            run32_lsd_flat_t<UIntT, std::uint16_t>(
                                sub_u, cnt, reinterpret_cast<UIntT*>(scratch.ptr));
                        }
                    } else {
                        adaptive_integer_sort(sub_u, cnt);
                    }
                    for (std::size_t i = 0U; i < cnt; ++i) {
                        sub_d[i] = unflip_to_float(sub_u[i]);
                    }
                }
                return;
            }
        }
    }

    // Fallback for small/medium (<=131071) or narrow-exponent floats
    std::unique_ptr<UIntT[]> work(new (std::nothrow) UIntT[n]);
    if (!work) {
        block_qsort_sort(d, d + n, std::less<>{});
        return;
    }
    for (std::size_t i = 0U; i < n; ++i) work[i] = flip_to_uint(d[i]);
    adaptive_integer_sort(work.get(), n);
    for (std::size_t i = 0U; i < n; ++i) d[i] = unflip_to_float(work[i]);
}

template <typename Compare, typename ValT>
inline constexpr bool is_default_less_v =
    std::is_same_v<std::decay_t<Compare>, std::less<ValT>> ||
    std::is_same_v<std::decay_t<Compare>, std::less<void>>;

template <typename It, typename ValT>
inline constexpr bool is_contiguous_fast_iter_v =
#if defined(__cpp_lib_concepts) && __cpp_lib_concepts >= 202002L
    !std::is_same_v<ValT, bool> && std::contiguous_iterator<std::decay_t<It>>;
#else
    !std::is_same_v<ValT, bool> &&
    (std::is_pointer_v<std::decay_t<It>> ||
     std::is_same_v<std::decay_t<It>, typename std::vector<ValT>::iterator>);
#endif

}  // namespace detail

// ---------------------------------------------------------------------------
// Public C++17 API
// ---------------------------------------------------------------------------

template <typename RandomIt, typename Compare>
inline void sort(RandomIt first, RandomIt last, Compare comp) {
    const auto diff = last - first;
    if (diff <= 1) return;
    using ValT = typename std::iterator_traits<RandomIt>::value_type;
    if constexpr (std::is_integral_v<ValT> &&
                  !std::is_same_v<ValT, bool> &&
                  detail::is_contiguous_fast_iter_v<RandomIt, ValT> &&
                  detail::is_default_less_v<Compare, ValT>) {
        detail::adaptive_integer_sort(std::addressof(*first), static_cast<std::size_t>(diff));
    } else if constexpr ((std::is_same_v<ValT, float> || std::is_same_v<ValT, double>) &&
                         detail::is_contiguous_fast_iter_v<RandomIt, ValT> &&
                         detail::is_default_less_v<Compare, ValT>) {
        detail::adaptive_float_sort(std::addressof(*first), static_cast<std::size_t>(diff));
    } else {
        detail::block_qsort_sort(first, last, std::move(comp));
    }
}

template <typename RandomIt>
inline void sort(RandomIt first, RandomIt last) {
    ::stagsort::sort(first, last, std::less<>{});
}

template <typename RandomIt, typename Compare = std::less<>>
inline void sort_in_place(RandomIt first, RandomIt last, Compare comp = Compare{}) {
    detail::block_qsort_sort(first, last, std::move(comp));
}

}  // namespace stagsort
