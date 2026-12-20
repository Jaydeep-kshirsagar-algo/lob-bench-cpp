#include "lob_bench.hpp"

#include <iomanip>
#include <iostream>

int main() {
    constexpr size_t N = 200000;
    auto events = generate_stream(N, 2026);

    StlOrderBook stl_book;
    std::vector<uint64_t> stl_lat;
    stl_lat.reserve(N);

    auto s0 = std::chrono::steady_clock::now();
    for (const auto& ev : events) {
        auto t0 = std::chrono::steady_clock::now();
        if (ev.is_cancel) stl_book.cancel(ev.id);
        else stl_book.add(ev.id, ev.side, ev.price, ev.qty);
        auto t1 = std::chrono::steady_clock::now();
        stl_lat.push_back(std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
    }
    auto s1 = std::chrono::steady_clock::now();
    auto stl_stats = compute_stats(
        stl_lat,
        std::chrono::duration_cast<std::chrono::nanoseconds>(s1 - s0).count(),
        stl_book.trades());

    PoolOrderBook pool_book(N + 10);
    std::vector<uint64_t> pool_lat;
    pool_lat.reserve(N);

    auto p0 = std::chrono::steady_clock::now();
    for (const auto& ev : events) {
        auto t0 = std::chrono::steady_clock::now();
        if (ev.is_cancel) pool_book.cancel(ev.id);
        else pool_book.add(ev.id, ev.side, ev.price, ev.qty);
        auto t1 = std::chrono::steady_clock::now();
        pool_lat.push_back(std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
    }
    auto p1 = std::chrono::steady_clock::now();
    auto pool_stats = compute_stats(
        pool_lat,
        std::chrono::duration_cast<std::chrono::nanoseconds>(p1 - p0).count(),
        pool_book.trades());

    std::cout << std::fixed << std::setprecision(0);
    std::cout << "Engine      | Throughput (ops/s) | p50 (ns) | p95 (ns) | p99 (ns) | p99.9 (ns) | Trades\n";
    std::cout << "------------|--------------------|----------|----------|----------|------------|-------\n";
    std::cout << "STL         | " << std::setw(18) << stl_stats.throughput_ops
              << " | " << std::setw(8) << stl_stats.p50_ns
              << " | " << std::setw(8) << stl_stats.p95_ns
              << " | " << std::setw(8) << stl_stats.p99_ns
              << " | " << std::setw(10) << stl_stats.p999_ns
              << " | " << stl_stats.trades << "\n";
    std::cout << "Pool+Array  | " << std::setw(18) << pool_stats.throughput_ops
              << " | " << std::setw(8) << pool_stats.p50_ns
              << " | " << std::setw(8) << pool_stats.p95_ns
              << " | " << std::setw(8) << pool_stats.p99_ns
              << " | " << std::setw(10) << pool_stats.p999_ns
              << " | " << pool_stats.trades << "\n";

    return 0;
}
