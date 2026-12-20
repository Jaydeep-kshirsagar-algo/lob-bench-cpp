#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <deque>
#include <map>
#include <random>
#include <unordered_map>
#include <vector>

enum class Side : uint8_t { Buy, Sell };

struct OrderEvent {
    uint64_t id;
    Side side;
    int32_t price;
    uint32_t qty;
    bool is_cancel;
};

struct LatencyStats {
    double throughput_ops = 0.0;
    uint64_t p50_ns = 0;
    uint64_t p95_ns = 0;
    uint64_t p99_ns = 0;
    uint64_t p999_ns = 0;
    uint64_t trades = 0;
};

inline LatencyStats compute_stats(std::vector<uint64_t>& samples, uint64_t total_ns, uint64_t trades) {
    LatencyStats s;
    s.trades = trades;
    if (samples.empty()) return s;
    std::sort(samples.begin(), samples.end());
    const size_t n = samples.size();
    s.p50_ns = samples[n * 50 / 100];
    s.p95_ns = samples[n * 95 / 100];
    s.p99_ns = samples[n * 99 / 100];
    s.p999_ns = samples[n * 999 / 1000];
    s.throughput_ops = (static_cast<double>(n) * 1e9) / static_cast<double>(total_ns);
    return s;
}

class StlOrderBook {
    struct Node {
        uint64_t id;
        uint32_t qty;
    };

    std::map<int32_t, std::deque<Node>, std::greater<int32_t>> bids_;
    std::map<int32_t, std::deque<Node>> asks_;
    std::unordered_map<uint64_t, std::pair<Side, int32_t>> index_;
    uint64_t trades_ = 0;

public:
    void add(uint64_t id, Side side, int32_t price, uint32_t qty) {
        if (side == Side::Buy) {
            while (qty > 0 && !asks_.empty() && asks_.begin()->first <= price) {
                auto& q = asks_.begin()->second;
                while (qty > 0 && !q.empty()) {
                    uint32_t fill = std::min(qty, q.front().qty);
                    qty -= fill;
                    q.front().qty -= fill;
                    trades_++;
                    if (q.front().qty == 0) {
                        index_.erase(q.front().id);
                        q.pop_front();
                    }
                }
                if (q.empty()) asks_.erase(asks_.begin());
            }
            if (qty > 0) {
                bids_[price].push_back({id, qty});
                index_[id] = {side, price};
            }
        } else {
            while (qty > 0 && !bids_.empty() && bids_.begin()->first >= price) {
                auto& q = bids_.begin()->second;
                while (qty > 0 && !q.empty()) {
                    uint32_t fill = std::min(qty, q.front().qty);
                    qty -= fill;
                    q.front().qty -= fill;
                    trades_++;
                    if (q.front().qty == 0) {
                        index_.erase(q.front().id);
                        q.pop_front();
                    }
                }
                if (q.empty()) bids_.erase(bids_.begin());
            }
            if (qty > 0) {
                asks_[price].push_back({id, qty});
                index_[id] = {side, price};
            }
        }
    }

    void cancel(uint64_t id) {
        auto it = index_.find(id);
        if (it == index_.end()) return;
        auto [side, price] = it->second;
        index_.erase(it);
        if (side == Side::Buy) {
            auto lit = bids_.find(price);
            if (lit == bids_.end()) return;
            auto& q = lit->second;
            for (auto oit = q.begin(); oit != q.end(); ++oit) {
                if (oit->id == id) {
                    q.erase(oit);
                    break;
                }
            }
            if (q.empty()) bids_.erase(lit);
        } else {
            auto lit = asks_.find(price);
            if (lit == asks_.end()) return;
            auto& q = lit->second;
            for (auto oit = q.begin(); oit != q.end(); ++oit) {
                if (oit->id == id) {
                    q.erase(oit);
                    break;
                }
            }
            if (q.empty()) asks_.erase(lit);
        }
    }

    uint64_t trades() const { return trades_; }
};

class PoolOrderBook {
    static constexpr int32_t MAX_TICKS = 4096;
    static constexpr uint32_t NULL_IDX = UINT32_MAX;

    struct PoolNode {
        uint64_t id = 0;
        uint32_t qty = 0;
        int32_t price = 0;
        Side side = Side::Buy;
        uint32_t prev = NULL_IDX;
        uint32_t next = NULL_IDX;
        bool active = false;
    };

    struct Level {
        uint32_t head = NULL_IDX;
        uint32_t tail = NULL_IDX;
    };

    std::vector<PoolNode> pool_;
    std::vector<uint32_t> free_list_;
    std::vector<Level> bid_levels_;
    std::vector<Level> ask_levels_;
    std::vector<uint32_t> id_to_node_;
    int32_t best_bid_ = -1;
    int32_t best_ask_ = MAX_TICKS;
    uint64_t trades_ = 0;

    uint32_t alloc_node() {
        if (!free_list_.empty()) {
            uint32_t idx = free_list_.back();
            free_list_.pop_back();
            return idx;
        }
        uint32_t idx = static_cast<uint32_t>(pool_.size());
        pool_.emplace_back();
        return idx;
    }

    void free_node(uint32_t idx) {
        pool_[idx].active = false;
        free_list_.push_back(idx);
    }

    void link_tail(Level& lvl, uint32_t idx) {
        pool_[idx].prev = lvl.tail;
        pool_[idx].next = NULL_IDX;
        if (lvl.tail != NULL_IDX) {
            pool_[lvl.tail].next = idx;
        } else {
            lvl.head = idx;
        }
        lvl.tail = idx;
    }

    void unlink(Level& lvl, uint32_t idx) {
        uint32_t p = pool_[idx].prev;
        uint32_t n = pool_[idx].next;
        if (p != NULL_IDX) pool_[p].next = n;
        else lvl.head = n;
        if (n != NULL_IDX) pool_[n].prev = p;
        else lvl.tail = p;
    }

public:
    explicit PoolOrderBook(size_t max_orders)
        : bid_levels_(MAX_TICKS), ask_levels_(MAX_TICKS), id_to_node_(max_orders + 1, NULL_IDX) {
        pool_.reserve(max_orders);
        free_list_.reserve(max_orders);
    }

    void add(uint64_t id, Side side, int32_t price, uint32_t qty) {
        if (price < 0 || price >= MAX_TICKS) return;
        if (side == Side::Buy) {
            while (qty > 0 && best_ask_ <= price) {
                Level& lvl = ask_levels_[best_ask_];
                while (qty > 0 && lvl.head != NULL_IDX) {
                    uint32_t h = lvl.head;
                    uint32_t fill = std::min(qty, pool_[h].qty);
                    qty -= fill;
                    pool_[h].qty -= fill;
                    trades_++;
                    if (pool_[h].qty == 0) {
                        id_to_node_[pool_[h].id] = NULL_IDX;
                        unlink(lvl, h);
                        free_node(h);
                    }
                }
                while (best_ask_ < MAX_TICKS && ask_levels_[best_ask_].head == NULL_IDX) {
                    best_ask_++;
                }
            }
            if (qty > 0) {
                uint32_t idx = alloc_node();
                pool_[idx] = {id, qty, price, side, NULL_IDX, NULL_IDX, true};
                link_tail(bid_levels_[price], idx);
                id_to_node_[id] = idx;
                if (price > best_bid_) best_bid_ = price;
            }
        } else {
            while (qty > 0 && best_bid_ >= price) {
                Level& lvl = bid_levels_[best_bid_];
                while (qty > 0 && lvl.head != NULL_IDX) {
                    uint32_t h = lvl.head;
                    uint32_t fill = std::min(qty, pool_[h].qty);
                    qty -= fill;
                    pool_[h].qty -= fill;
                    trades_++;
                    if (pool_[h].qty == 0) {
                        id_to_node_[pool_[h].id] = NULL_IDX;
                        unlink(lvl, h);
                        free_node(h);
                    }
                }
                while (best_bid_ >= 0 && bid_levels_[best_bid_].head == NULL_IDX) {
                    best_bid_--;
                }
            }
            if (qty > 0) {
                uint32_t idx = alloc_node();
                pool_[idx] = {id, qty, price, side, NULL_IDX, NULL_IDX, true};
                link_tail(ask_levels_[price], idx);
                id_to_node_[id] = idx;
                if (price < best_ask_) best_ask_ = price;
            }
        }
    }

    void cancel(uint64_t id) {
        if (id >= id_to_node_.size()) return;
        uint32_t idx = id_to_node_[id];
        if (idx == NULL_IDX || !pool_[idx].active) return;
        id_to_node_[id] = NULL_IDX;
        int32_t price = pool_[idx].price;
        if (pool_[idx].side == Side::Buy) {
            unlink(bid_levels_[price], idx);
            if (price == best_bid_ && bid_levels_[best_bid_].head == NULL_IDX) {
                while (best_bid_ >= 0 && bid_levels_[best_bid_].head == NULL_IDX) best_bid_--;
            }
        } else {
            unlink(ask_levels_[price], idx);
            if (price == best_ask_ && ask_levels_[best_ask_].head == NULL_IDX) {
                while (best_ask_ < MAX_TICKS && ask_levels_[best_ask_].head == NULL_IDX) best_ask_++;
            }
        }
        free_node(idx);
    }

    uint64_t trades() const { return trades_; }
};

inline std::vector<OrderEvent> generate_stream(size_t n, uint64_t seed) {
    std::mt19937_64 rng(seed);
    std::uniform_int_distribution<int32_t> price_delta(-8, 8);
    std::uniform_int_distribution<uint32_t> qty_dist(1, 20);
    std::uniform_real_distribution<double> prob(0.0, 1.0);

    std::vector<OrderEvent> events;
    events.reserve(n);
    std::vector<uint64_t> live_ids;
    live_ids.reserve(n);

    int32_t mid = 2048;
    uint64_t next_id = 1;

    for (size_t i = 0; i < n; ++i) {
        if (!live_ids.empty() && prob(rng) < 0.25) {
            size_t pos = rng() % live_ids.size();
            uint64_t cid = live_ids[pos];
            live_ids[pos] = live_ids.back();
            live_ids.pop_back();
            events.push_back({cid, Side::Buy, 0, 0, true});
            continue;
        }
        mid = std::clamp(mid + (rng() % 3 == 0 ? (rng() % 2 ? 1 : -1) : 0), 100, 3900);
        Side side = (rng() % 2 == 0) ? Side::Buy : Side::Sell;
        int32_t price = mid + price_delta(rng);
        uint32_t qty = qty_dist(rng);
        uint64_t id = next_id++;
        live_ids.push_back(id);
        events.push_back({id, side, price, qty, false});
    }
    return events;
}
