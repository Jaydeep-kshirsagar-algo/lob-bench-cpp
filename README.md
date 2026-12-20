# lob-bench-cpp

C++17 Limit Order Book benchmark comparing a standard STL design (`std::map` + `std::deque` + `std::unordered_map`) against a pre-allocated pool allocator with intrusive linked lists and flat tick-level arrays on identical order streams.

## Benchmark Results (200,000 Events, `-O3`)

Both implementations produce the exact same `131,883` trades on a deterministic seeded stream (25% cancels, 75% limit/crossing orders).

| Engine | Throughput (ops/s) | p50 (ns) | p95 (ns) | p99 (ns) | p99.9 (ns) | Trades |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: |
| STL (`std::map` + `std::deque`) | 8,268,786 | 71 | 180 | 270 | 471 | 131,883 |
| Pool + Flat Array | 12,312,803 | 40 | 70 | 100 | 141 | 131,883 |

### Key Takeaways
- **Throughput:** ~1.49x higher (`+48.9%`)
- **Median Latency (p50):** 44% lower (`71 ns` → `40 ns`)
- **Tail Latency (p99.9):** 70% lower (`471 ns` → `141 ns`)

## Build & Run

```bash
g++ -std=c++17 -O3 -Wall -Wextra main.cpp -o lob_bench
./lob_bench
```