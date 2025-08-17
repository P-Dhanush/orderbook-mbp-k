#include <iostream>
#include <vector>
#include <random>
#include <chrono>
#include "order_book.hpp"

using namespace obook;

struct Gen
{
    std::mt19937_64 rng{123456789};
    std::uniform_real_distribution<double> d_px{99.50, 100.50};
    std::uniform_int_distribution<int> d_sz{10, 500};
    std::bernoulli_distribution d_side{0.5};
    uint64_t next_id{1};

    Event make_add()
    {
        Event e{};
        e.type = 'A';
        e.id = next_id++;
        e.side = d_side(rng) ? Side::BUY : Side::SELL;
        e.px = price_to_ticks(d_px(rng));
        e.size = d_sz(rng);
        return e;
    }
};

int main(int argc, char **argv)
{
    std::size_t N = (argc > 1 ? std::stoull(argv[1]) : 200000);

    const std::size_t target_live = 20000; // aim to keep this many orders live
    const std::size_t max_live = 30000;    // cap to avoid unbounded growth

    OrderBook ob;
    Gen gen;
    std::vector<uint64_t> live;
    live.reserve(max_live);

    auto t0 = std::chrono::high_resolution_clock::now();

    for (std::size_t i = 0; i < N; ++i)
    {
        // Keep occupancy
        bool need_add = live.size() < target_live;

        // Deterministic cheap mix
        int r = (int)(i % 100);

        if (need_add || (r < 40 && live.size() < max_live))
        {
            // Add (40% when above target; always when below target)
            Event e = gen.make_add();
            ob.add(e);
            live.push_back(e.id);
        }
        else if (!live.empty() && r < 65)
        {
            // Modify (25%)
            std::size_t idx = (i * 48271u) % live.size();
            uint64_t id = live[idx];
            int new_size = 10 + (int)((i * 97u) % 500);
            ob.modify(id, new_size);
        }
        else if (!live.empty() && r < 95)
        {
            // Trade (30%)
            std::size_t idx = (i * 2654435761u) % live.size();
            uint64_t id = live[idx];
            int fill = 1 + (int)((i * 131u) % 50);
            ob.trade(id, fill);
        }
        else if (!live.empty())
        {
            // Cancel (5%)
            std::size_t idx = (i * 11400714819323198485ull) % live.size();
            uint64_t id = live[idx];
            ob.cancel(id);
        }

        // Periodic compaction (keeps O(N) cost rare; fine for a bench)
        if ((i & 0xFFF) == 0 && !live.empty())
        { // every 4096 ops
            std::vector<uint64_t> keep;
            keep.reserve(live.size());
            for (auto id : live)
                if (ob.has(id))
                    keep.push_back(id);
            live.swap(keep);
        }
    }

    auto t1 = std::chrono::high_resolution_clock::now();
    double sec = std::chrono::duration<double>(t1 - t0).count();
    double mops = (double)N / sec / 1e6;

    bool ok = ob.check_invariants_dev();
    auto bb = ob.bestBid(), ba = ob.bestAsk();

    std::cout << "ops=" << N
              << "  time_s=" << sec
              << "  throughput(Mops/s)=" << mops
              << "  bestBid=" << (bb ? std::to_string(*bb) : "NA")
              << "  bestAsk=" << (ba ? std::to_string(*ba) : "NA")
              << "  live~" << live.size()
              << "  invariants=" << (ok ? "OK" : "FAIL")
              << "\n";
    return ok ? 0 : 1;
}
