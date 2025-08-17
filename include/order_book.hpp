#pragma once
#include "requiredtypes.hpp"
#include "level_queue.hpp"
#include <unordered_map>
#include <map>
#include <optional>
#include <vector>
#include <tuple>
#include <iterator> // Add this include for std::prev
#include <iostream>

namespace obook
{

    class OrderBook
    {
    public:
        explicit OrderBook(size_t pool_cap = (1u << 20)) : pool_(pool_cap) {}

        bool has(uint64_t id) const { return orders_.find(id) != orders_.end(); }

        void add(const Event &e)
        {
            auto &levels = (e.side == Side::BUY) ? bids_ : asks_;
            auto &agg = (e.side == Side::BUY) ? bidAgg_ : askAgg_;

            Order o;
            o.id = e.id;
            o.px = e.px;
            o.size = e.size;
            o.side = e.side;

            // Queue position at entry
            o.qp_entry = agg[e.px].qty;

            // Append to per-price queue
            QNode *n = levels[e.px].push(pool_, e.id);
            o.node = n;

            // Insert order & update aggregate
            orders_.emplace(e.id, std::move(o));
            auto &a = agg[e.px];
            a.qty += e.size;
            a.cnt += 1;
        }

        void cancel(uint64_t id)
        {
            auto it = orders_.find(id);
            if (it == orders_.end())
                return;
            eraseOrder_(it);
        }

        void modify(uint64_t id, int new_size)
        {
            auto it = orders_.find(id);
            if (it == orders_.end())
                return;
            Order &o = it->second;
            int delta = new_size - o.size;
            o.size = new_size;
            auto &agg = (o.side == Side::BUY) ? bidAgg_ : askAgg_;
            agg[o.px].qty += delta;
            if (o.size <= 0)
                eraseOrder_(it);
        }

        void trade(uint64_t id, int fill)
        {
            auto it = orders_.find(id);
            if (it == orders_.end())
                return;
            Order &o = it->second;
            int use = (fill < o.size) ? fill : o.size;
            auto &agg = (o.side == Side::BUY) ? bidAgg_ : askAgg_;
            agg[o.px].qty -= use;
            o.size -= use;
            if (o.size <= 0)
                eraseOrder_(it);
        }

        // K-depth views
        std::vector<std::tuple<int64_t, long long, int>> topBidsK(int K) const
        {
            std::vector<std::tuple<int64_t, long long, int>> out;
            out.reserve(K);
            for (auto it = bidAgg_.rbegin(); it != bidAgg_.rend() && (int)out.size() < K; ++it)
                out.emplace_back(it->first, it->second.qty, it->second.cnt);
            return out;
        }

        std::vector<std::tuple<int64_t, long long, int>> topAsksK(int K) const
        {
            std::vector<std::tuple<int64_t, long long, int>> out;
            out.reserve(K);
            for (auto it = askAgg_.begin(); it != askAgg_.end() && (int)out.size() < K; ++it)
                out.emplace_back(it->first, it->second.qty, it->second.cnt);
            return out;
        }

        bool check_invariants_dev() const;

        // Returns total quantity ahead of the given order at its price level.
        // std::nullopt if the order id is not live.
        std::optional<long long> qty_ahead(uint64_t id) const;

        size_t live_orders() const { return orders_.size(); }

        void apply(const Event &e)
        {
            switch (e.type)
            {
            case 'A':
                add(e);
                break;
            case 'M':
                modify(e.id, e.size);
                break;
            case 'C':
                cancel(e.id);
                break;
            case 'T':
                trade(e.id, e.size);
                break;
            }
        }

        std::optional<int64_t> bestBid() const
        {
            if (bidAgg_.empty())
                return std::nullopt;
            auto it = bidAgg_.end();
            --it; // Move to last element (highest bid)
            return it->first;
        }

        std::optional<int64_t> bestAsk() const
        {
            if (askAgg_.empty())
                return std::nullopt;
            return askAgg_.begin()->first; // lowest ask
        }

    private:
        void eraseOrder_(std::unordered_map<uint64_t, Order>::iterator it)
        {
            Order &o = it->second;
            auto &levels = (o.side == Side::BUY) ? bids_ : asks_;
            auto &agg = (o.side == Side::BUY) ? bidAgg_ : askAgg_;

            auto lvl = levels.find(o.px);
            if (lvl != levels.end())
            {
                lvl->second.erase(pool_, o.node);
                if (lvl->second.empty())
                    levels.erase(lvl);
            }
            auto a = agg.find(o.px);
            if (a != agg.end())
            {
                a->second.qty -= o.size;
                a->second.cnt -= 1;
                if (a->second.cnt == 0)
                    agg.erase(a);
            }
            orders_.erase(it);
        }

        NodePool pool_;
        std::unordered_map<uint64_t, Order> orders_;
        std::map<int64_t, LevelQueue> bids_, asks_;
        std::map<int64_t, Agg> bidAgg_, askAgg_;
    };

    inline std::optional<long long> OrderBook::qty_ahead(uint64_t id) const
    {
        auto it = orders_.find(id);
        if (it == orders_.end())
            return std::nullopt;

        const Order &o = it->second;
        const auto &qmap = (o.side == Side::BUY) ? bids_ : asks_;
        auto qIt = qmap.find(o.px);
        if (qIt == qmap.end())
            return 0; // shouldn't happen if order is live, but safe

        long long sum = 0;
        const QNode *cur = qIt->second.head;
        while (cur && cur != o.node)
        {
            auto oit = orders_.find(cur->id);
            if (oit != orders_.end())
                sum += (long long)oit->second.size;
            cur = cur->next;
        }
        return sum;
    }

    inline bool obook::OrderBook::check_invariants_dev() const
    {
        auto check_side = [&](const std::map<int64_t, LevelQueue> &qmap,
                              const std::map<int64_t, Agg> &agg,
                              Side side) -> bool
        {
            bool ok = true;

            // a) every price in qmap must exist in agg with matching totals
            for (const auto &[px, q] : qmap)
            {
                long long qty = 0;
                int cnt = 0;

                const QNode *cur = q.head;
                while (cur)
                {
                    auto it = orders_.find(cur->id);
                    if (it == orders_.end())
                    {
                        std::cerr << "invariant: id " << cur->id << " present in queue px="
                                  << px << " but missing in orders_\n";
                        ok = false;
                    }
                    else
                    {
                        const Order &o = it->second;
                        if (o.px != px)
                        {
                            std::cerr << "invariant: id " << o.id << " px mismatch. queue=" << px
                                      << " order=" << o.px << "\n";
                            ok = false;
                        }
                        if (o.side != side)
                        {
                            std::cerr << "invariant: id " << o.id << " side mismatch.\n";
                            ok = false;
                        }
                        qty += o.size;
                        cnt += 1;
                    }
                    cur = cur->next;
                }

                auto ait = agg.find(px);
                if (ait == agg.end())
                {
                    std::cerr << "invariant: price " << px << " exists in queue but not in agg\n";
                    ok = false;
                }
                else
                {
                    if (ait->second.qty != qty || ait->second.cnt != cnt)
                    {
                        std::cerr << "invariant: agg mismatch at px=" << px
                                  << " agg(qty=" << ait->second.qty << ",cnt=" << ait->second.cnt
                                  << ") vs queue(qty=" << qty << ",cnt=" << cnt << ")\n";
                        ok = false;
                    }
                }
            }

            // b) every price in agg must exist in qmap
            for (const auto &[px, a] : agg)
            {
                if (qmap.find(px) == qmap.end())
                {
                    std::cerr << "invariant: price " << px << " exists in agg but not in queue\n";
                    ok = false;
                }
                if (a.cnt < 0 || a.qty < 0)
                {
                    std::cerr << "invariant: negative agg at px=" << px << "\n";
                    ok = false;
                }
            }
            return ok;
        };

        bool ok = true;
        ok &= check_side(bids_, bidAgg_, Side::BUY);
        ok &= check_side(asks_, askAgg_, Side::SELL);

        // c) Sum of counts across both sides == orders_.size()
        std::size_t sum_cnt = 0;
        for (const auto &[px, a] : bidAgg_)
            sum_cnt += static_cast<std::size_t>(a.cnt);
        for (const auto &[px, a] : askAgg_)
            sum_cnt += static_cast<std::size_t>(a.cnt);
        if (sum_cnt != orders_.size())
        {
            std::cerr << "invariant: orders_.size()=" << orders_.size()
                      << " but sum(cnt) across sides=" << sum_cnt << "\n";
            ok = false;
        }

        return ok;
    }

} // namespace obook