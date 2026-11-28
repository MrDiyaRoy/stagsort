# stagsort

[![CI](https://github.com/MrDiyaRoy/stagsort/actions/workflows/ci.yml/badge.svg)](https://github.com/MrDiyaRoy/stagsort/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

A fast, single-header **C++17** hybrid sorting library combining **O(1)/linear adaptive structure detection**, **staggered L1/L2 cache-blocked radix sort**, and an **in-place 3-scale block-quicksort fallback** (`stagsort::sort_in_place`).

Designed as a drop-in replacement for `std::sort(first, last)` across integers (`int8`–`uint64`), IEEE-754 floating-point (`float`, `double`), `std::string`, structs, move-only types, and custom comparators.

---

## Highlights

- **Single-header C++17 (zero required dependencies):** Just `#include <stagsort/stagsort.hpp>`.
- **Full native benchmark sweep:** Leads `std::sort`, `pdqsort`, `ska_sort`, and `kxsort` across all **16/16** tested multi-type distributions (`int64_t` `4.0×–24.6×`, `int32_t` `8.6×–21.3×`, `uint64_t` `3.5×`, `double` `3.2×`, `float` `5.8×`, `std::string` `1.37×` vs `std::sort`).
- **Real-world pattern adaptation:** Near-linear speed on sorted, reverse-sorted, nearly-sorted (forward & reverse), organ-pipe (`pipe_organ`), low-cardinality (`<= 64` unique values), and narrow-range integers (`uint32_t` packing for 64-bit integers).
- **Resilient fallbacks:** Automatically detects `NaN`s in floating-point arrays, handles allocation failure (`std::nothrow` OOM) by transparently switching to in-place comparison sorting, and uses `thread_local` slabs rather than large stack frames (verified on `64 KB`-stack POSIX threads).
- **Generic comparison support:** Works cleanly on non-contiguous random-access containers (`std::deque`), move-only elements (`std::unique_ptr`), custom comparators without requiring `operator==` or `operator<`, and C++20 `std::contiguous_iterator` ranges (`std::span`, `std::array`, custom-allocator `std::vector`).

---

## Quick Start

### 1. Copy the Header
Copy [`include/stagsort/stagsort.hpp`](include/stagsort/stagsort.hpp) into your include path:

```cpp
#include <stagsort/stagsort.hpp>
#include <vector>

int main() {
    std::vector<int> a = {42, -7, 13, 0, 99};
    stagsort::sort(a.begin(), a.end());

    // Strict zero-heap-allocation in-place mode (O(log N) stack):
    stagsort::sort_in_place(a.begin(), a.end());
}
```

### 2. CMake (`FetchContent` or `find_package`)

```cmake
include(FetchContent)
FetchContent_Declare(
    stagsort
    GIT_REPOSITORY https://github.com/MrDiyaRoy/stagsort.git
    GIT_TAG        v1.0.0
)
FetchContent_MakeAvailable(stagsort)

target_link_libraries(my_target PRIVATE stagsort::stagsort)
```

Or build and run tests directly:

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

---

## API Overview

```cpp
namespace stagsort {
    template <typename RandomIt>
    void sort(RandomIt first, RandomIt last);

    template <typename RandomIt, typename Compare>
    void sort(RandomIt first, RandomIt last, Compare comp);

    template <typename RandomIt, typename Compare = std::less<>>
    void sort_in_place(RandomIt first, RandomIt last, Compare comp = Compare{});
}
```

- **`stagsort::sort(first, last)`**: Dispatches integral (`8/16/32/64`-bit signed/unsigned) and IEEE-754 `float`/`double` contiguous ranges (`T*`, `std::vector<T>::iterator`, and C++20 `std::contiguous_iterator`) through the adaptive radix engine when using default ascending order (`std::less<>`). All other types, non-contiguous iterators (`std::deque`), `NaN`-containing floats, and custom comparators route to `stagsort::sort_in_place`.
- **`stagsort::sort_in_place(first, last, comp)`**: Strictly in-place (`O(log N)` stack, `0` heap allocations) 3-scale median/ninther block-quicksort with heapsort depth guard and branchless arithmetic swaps.

---

## Benchmarks & Memory Tradeoffs

Measured single-threaded on **Intel Core i7-8750H** (WSL2 Ubuntu 24.04, `g++ 13.3.0 -O3 -march=native -std=c++17`), verified with `std::is_sorted` on every warmup and measured repetition:

| Workload | `n` | `stagsort::sort` | `pdqsort` | `ska_sort` | `kxsort` | `std::sort` | Speedup vs `std::sort` |
|---|---:|---:|---:|---:|---:|---:|---:|
| `int64_t` `random_full64` | 10M | **199.90 ms** | 349.45 ms | 272.49 ms | 325.36 ms | 807.92 ms | **4.04x** |
| `int64_t` `random_u32_range` | 10M | **120.65 ms** | 367.34 ms | 378.64 ms | 425.28 ms | 803.82 ms | **6.66x** |
| `int64_t` `nearly_sorted_local` | 10M | **65.45 ms** | 123.21 ms | 231.50 ms | 184.63 ms | 160.25 ms | **2.45x** |
| `int64_t` `nearly_sorted_global` | 10M | **47.02 ms** | 149.21 ms | 244.78 ms | 266.48 ms | 172.06 ms | **3.66x** |
| `int64_t` `reverse_sorted` | 10M | **14.65 ms** | 28.72 ms | 234.37 ms | 238.69 ms | 116.65 ms | **7.96x** |
| `int64_t` `reverse_nearly_sorted` | 10M | **52.60 ms** | 283.22 ms | 238.07 ms | 273.89 ms | 249.15 ms | **4.74x** |
| `int64_t` `few_unique_63` | 10M | **39.79 ms** | 94.50 ms | 157.99 ms | 191.26 ms | 361.48 ms | **9.08x** |
| `int64_t` `pipe_organ` | 10M | **78.60 ms** | 401.11 ms | 232.53 ms | 358.08 ms | 970.94 ms | **12.35x** |
| `int64_t` `sorted` | 10M | **6.16 ms** | 13.81 ms | 233.53 ms | 189.77 ms | 151.46 ms | **24.59x** |
| `int32_t` `random_i32` | 10M | **88.08 ms** | 375.50 ms | 262.93 ms | 274.29 ms | 761.57 ms | **8.65x** |
| `int32_t` `few_unique_63` | 10M | **29.66 ms** | 81.01 ms | 79.73 ms | 132.38 ms | 297.69 ms | **10.04x** |
| `int32_t` `sorted` | 10M | **6.07 ms** | 12.66 ms | 145.62 ms | 107.58 ms | 129.20 ms | **21.27x** |
| `uint64_t` `random_u64` | 10M | **215.46 ms** | — | 275.46 ms | 322.03 ms | 762.33 ms | **3.54x** |
| `double` `random_double` | 5M | **131.21 ms** | 183.44 ms | — | — | 423.38 ms | **3.23x** |
| `float` `random_float` | 5M | **68.73 ms** | 174.30 ms | — | — | 399.05 ms | **5.81x** |
| `std::string` `random_str` | 300K | **89.02 ms** | 94.41 ms | — | — | 121.83 ms | **1.37x** |

### Peak Memory & Caveats
- **Scratch RAM (`stagsort::sort` vs in-place baselines):** Radix dispatch allocates temporary scratch memory (unlike `pdqsort` and `ska_sort`, which are in-place). Empirically measured delta RSS at `n = 10,000,000` (`76.3 MiB` input):
  - `int64_t` (`stagsort::sort`): **+38.2 MiB (`0.5× N`)** after sign partitioning
  - `double` (`stagsort::sort`): **+105.7 MiB (`~1.39× N`)**
  - Any type (`stagsort::sort_in_place` or OOM fallback): **+0.0 MiB**
- **Single-threaded:** Comparisons above are single-threaded; parallel sorts (e.g., `std::execution::par_unseq`, `ips4o`) scale across multiple cores independently.
- **Stability:** `stagsort::sort` is **not stable** (equivalent to `std::sort`, not `std::stable_sort`).
- **Floating point:** `float` and `double` inputs containing any `NaN` automatically fall back to comparison sorting (`sort_in_place`), avoiding UB/crashes while preserving IEEE-754 ordering on finite/±inf/±0.0 inputs.

---

## Architecture Summary

1. **O(1) & Linear Structural Fast-Paths:** Endpoint/midpoint sampling quickly checks ascending (`sorted`), descending (`reverse`), forward/reverse `nearly_sorted` (outlier-extraction + merge), `pipe_organ` (`try_bitonic_sort`), and low-cardinality `<= 64` distinct keys (`try_small_dict_sort` in an L1 256-slot hash table).
2. **Staggered L1/L2 Radix Core:**
   - **Crossover:** Small unsorted slices (`< 1536` for 64-bit, `< 512` for 32-bit) route directly to comparison sorting to avoid histogram initialization overhead.
   - **Key Packing & Sign Partitioning:** Signed integers undergo a branchless 32-element block sign partition; arrays with uniform high 32 bits pack into `uint32_t` passes.
   - **L2 Bucketing:** Large 64-bit arrays split into `1024` (`n >= 8M`), `512` (`n >= 4M`), or `256` MSB buckets and sort directly out-of-place from bucket buffers into final output with staggered 4-way cacheline histograms (`HistBank`), keeping working sets in L2 cache without stack bloat.
3. **3-Scale Block-Quicksort Fallback:** Adaptive 9-element/5-element/3-element pivot selection, ILP block partitioning (`64/16/8` tiers) for arithmetic types, branching Hoare partitioning for heavy non-arithmetic types (`std::string`), and `std::make_heap`/`std::sort_heap` $O(N \log N)$ depth guard.

---

## License

MIT License — see [`LICENSE`](LICENSE).
