#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <random>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#include "requiredtypes.hpp"
#include "order_book.hpp"
#include "spsc.hpp"

using namespace obook;

// -------- Config / helpers --------
static constexpr size_t SAMPLE_EVERY = 64; // latency sampling rate
template <size_t N>
using Ring = SPSC<Event, N>; // keep N modest on stack (e.g., 1<<13)

// Simple pcg-like 64-bit LCG (deterministic & fast)
struct FastRng
{
    uint64_t s{0x9E3779B97F4A7C15ull};
    uint64_t next()
    {
        s = s * 2862933555777941757ULL + 3037000493ULL;
        return s;
    }
    uint32_t next32() { return uint32_t(next() >> 32); }
    size_t pick(size_t n) { return n ? (size_t)(next() % n) : 0; }
};

// Workload mix (percentages that sum to 100)
struct Mix
{
    int add = 40, mod = 25, trd = 25, can = 10;
};

struct Args
{
    std::string mode = "both"; // direct | spsc | both
    size_t ops = 1'000'000;
    size_t target_live = 20'000; // keep ~this many live orders
    size_t max_live = 30'000;    // cap the live set
    Mix mix{};
    int K = 5;
    size_t snap_every = 10000; // CSV snapshot cadence
    std::string csv;           // if empty => no CSV files
};

// tiny arg parser: --mode=..., --ops=..., --target_live=..., --max_live=..., --mix=A,M,T,C, --K=5, --snap_every=10000, --csv=foo.csv
static Args parse_args(int argc, char **argv)
{
    Args a;
    auto eat_num = [&](const std::string &s, const char *key, size_t &dst)
    {
        std::string k = key;
        if (s.rfind(k, 0) == 0)
        {
            dst = std::stoull(s.substr(k.size()));
            return true;
        }
        return false;
    };
    auto eat_int = [&](const std::string &s, const char *key, int &dst)
    {
        std::string k = key;
        if (s.rfind(k, 0) == 0)
        {
            dst = std::stoi(s.substr(k.size()));
            return true;
        }
        return false;
    };
    auto eat_str = [&](const std::string &s, const char *key, std::string &dst)
    {
        std::string k = key;
        if (s.rfind(k, 0) == 0)
        {
            dst = s.substr(k.size());
            return true;
        }
        return false;
    };
    for (int i = 1; i < argc; ++i)
    {
        std::string s = argv[i];
        if (s == "--mode=direct" || s == "--mode=spsc" || s == "--mode=both")
            a.mode = s.substr(7);
        else if (eat_num(s, "--ops=", a.ops))
        {
        }
        else if (eat_num(s, "--target_live=", a.target_live))
        {
        }
        else if (eat_num(s, "--max_live=", a.max_live))
        {
        }
        else if (eat_int(s, "--K=", a.K))
        {
        }
        else if (eat_num(s, "--snap_every=", a.snap_every))
        {
        }
        else if (eat_str(s, "--csv=", a.csv))
        {
        }
        else if (s.rfind("--mix=", 0) == 0)
        {
            auto rest = s.substr(6); // "A,M,T,C"
            int A = 40, M = 25, T = 25, C = 10;
            sscanf(rest.c_str(), "%d,%d,%d,%d", &A, &M, &T, &C);
            a.mix = Mix{A, M, T, C};
        }
        else
        {
            std::cout << "Unknown arg: " << s << "\n";
        }
    }
    // normalize mix to 100
    int sum = a.mix.add + a.mix.mod + a.mix.trd + a.mix.can;
    if (sum != 100 && sum > 0)
    {
        a.mix.add = (100 * a.mix.add) / sum;
        a.mix.mod = (100 * a.mix.mod) / sum;
        a.mix.trd = (100 * a.mix.trd) / sum;
        a.mix.can = 100 - (a.mix.add + a.mix.mod + a.mix.trd);
    }
    return a;
}

static double pct(const std::vector<double> &xs, double p)
{
    if (xs.empty())
        return 0.0;
    double idx = p * (xs.size() - 1);
    size_t i = (size_t)idx, j = std::min(i + 1, xs.size() - 1);
    double w = idx - i;
    return xs[i] * (1.0 - w) + xs[j] * w;
}
static void print_lat(const char *tag, const std::vector<double> &v)
{
    if (v.empty())
    {
        std::cout << tag << " latency: (no samples)\n";
        return;
    }
    auto d = v;
    std::sort(d.begin(), d.end());
    std::cout << std::fixed << std::setprecision(3)
              << tag << " [us] p50=" << pct(d, 0.50) << " p90=" << pct(d, 0.90)
              << " p99=" << pct(d, 0.99) << " p99.9=" << pct(d, 0.999)
              << " max=" << d.back() << " n=" << d.size() << "\n";
}

// CSV: t_us, applied, bestBid, bestAsk, topK bids/asks
using Snap = std::tuple<uint64_t, size_t, int64_t, int64_t,
                        std::vector<std::tuple<int64_t, long long, int>>,
                        std::vector<std::tuple<int64_t, long long, int>>>;

static void write_csv(const std::string &path, const std::vector<Snap> &snaps, int K)
{
    if (path.empty())
        return;
    std::ofstream out(path, std::ios::binary);
    if (!out)
    {
        std::cerr << "CSV open failed: " << path << "\n";
        return;
    }

    out << "t_us,applied,bestBid,bestAsk";
    for (int i = 0; i < K; ++i)
        out << ",bid" << i << "_px,bid" << i << "_qty,bid" << i << "_cnt";
    for (int i = 0; i < K; ++i)
        out << ",ask" << i << "_px,ask" << i << "_qty,ask" << i << "_cnt";
    out << "\n";
    for (auto &s : snaps)
    {
        uint64_t t_us;
        size_t applied;
        int64_t bb, ba;
        const auto &bids = std::get<4>(s);
        const auto &asks = std::get<5>(s);
        t_us = std::get<0>(s);
        applied = std::get<1>(s);
        bb = std::get<2>(s);
        ba = std::get<3>(s);
        out << t_us << "," << applied << "," << bb << "," << ba;
        for (int i = 0; i < K; ++i)
        {
            if (i < (int)bids.size())
            {
                auto [px, qty, cnt] = bids[i];
                out << "," << px << "," << qty << "," << cnt;
            }
            else
                out << ",,,";
        }
        for (int i = 0; i < K; ++i)
        {
            if (i < (int)asks.size())
            {
                auto [px, qty, cnt] = asks[i];
                out << "," << px << "," << qty << "," << cnt;
            }
            else
                out << ",,,";
        }
        out << "\n";
    }
}

// ---------- Workload helpers ----------
struct Gen
{
    FastRng rng;
    std::uniform_real_distribution<double> dpx{99.50, 100.50};
    std::uniform_int_distribution<int> dsz{10, 500};
    Event make_add(uint64_t id, Side side)
    {
        Event e{};
        e.type = 'A';
        e.id = id;
        e.side = side;
        e.px = price_to_ticks(dpx(*(std::mt19937 *)nullptr)); // unused path
        return e;
    }
};

// Generate an ADD event (we’ll fill fields manually to avoid std::random cost in hot loop)
static inline Event gen_add(FastRng &R, uint64_t id)
{
    // cheap deterministic “random” without <random> overhead
    uint64_t r = R.next();
    Side side = (r & 1) ? Side::BUY : Side::SELL;
    // price in ticks around 100.00
    int64_t px = 10000 + (int64_t)((int)(r >> 8) % 101) - 50; // [-50, +50]
    int sz = 10 + (int)((r >> 32) % 491);                     // [10,500]
    Event e{};
    e.type = 'A';
    e.id = id;
    e.side = side;
    e.px = px;
    e.size = sz;
    return e;
}

struct Results
{
    double sec = 0.0, mops = 0.0;
    // combined latency & per-op
    std::vector<double> lat_all, lat_A, lat_M, lat_T, lat_C;
    std::vector<Snap> snaps;
    size_t applied = 0;
};

// ----- DIRECT mixed bench -----
static Results bench_direct(const Args &a)
{
    OrderBook ob;
    Results r;
    r.lat_all.reserve(a.ops / SAMPLE_EVERY + 8);
    r.lat_A.reserve(a.ops / (SAMPLE_EVERY * 2) + 8);

    std::vector<uint64_t> live;
    live.reserve(a.max_live);
    FastRng R;
    uint64_t next_id = 1;

    auto t0 = std::chrono::steady_clock::now();

    for (size_t i = 0; i < a.ops; ++i)
    {
        bool need_add = live.size() < a.target_live;
        int roll = (int)(R.next32() % 100);

        char op = 'A';
        if (need_add)
            op = 'A';
        else if (roll < a.mix.add)
            op = 'A';
        else if (roll < a.mix.add + a.mix.mod)
            op = 'M';
        else if (roll < a.mix.add + a.mix.mod + a.mix.trd)
            op = 'T';
        else
            op = 'C';

        auto tstart = std::chrono::steady_clock::now();

        if (op == 'A' && live.size() < a.max_live)
        {
            Event e = gen_add(R, next_id++);
            ob.add(e);
            live.push_back(e.id);
            if ((i % SAMPLE_EVERY) == 0)
                r.lat_A.push_back(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - tstart).count());
        }
        else if (!live.empty() && op == 'M')
        {
            size_t idx = R.pick(live.size());
            uint64_t id = live[idx];
            int new_size = 10 + (int)(R.next32() % 500);
            ob.modify(id, new_size);
            // (modify may erase if new_size<=0 in your impl; we keep >0)
            if ((i % SAMPLE_EVERY) == 0)
                r.lat_M.push_back(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - tstart).count());
        }
        else if (!live.empty() && op == 'T')
        {
            size_t idx = R.pick(live.size());
            uint64_t id = live[idx];
            int fill = 1 + (int)(R.next32() % 50);
            ob.trade(id, fill);
            if (!ob.has(id))
            {
                live[idx] = live.back();
                live.pop_back();
            }
            if ((i % SAMPLE_EVERY) == 0)
                r.lat_T.push_back(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - tstart).count());
        }
        else if (!live.empty())
        { // cancel
            size_t idx = R.pick(live.size());
            uint64_t id = live[idx];
            ob.cancel(id);
            live[idx] = live.back();
            live.pop_back();
            if ((i % SAMPLE_EVERY) == 0)
                r.lat_C.push_back(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - tstart).count());
        }

        if ((i % SAMPLE_EVERY) == 0)
        {
            r.lat_all.push_back(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - tstart).count());
        }

        ++r.applied;

        if (!a.csv.empty() && (r.applied % a.snap_every) == 0)
        {
            auto bb = ob.bestBid(), ba = ob.bestAsk();
            uint64_t t_us = (uint64_t)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
            r.snaps.emplace_back(t_us, r.applied, bb ? *bb : -1, ba ? *ba : -1, ob.topBidsK(a.K), ob.topAsksK(a.K));
        }

        // periodic compaction in case of drifts
        if ((i & 0xFFF) == 0 && !live.empty())
        {
            std::vector<uint64_t> keep;
            keep.reserve(live.size());
            for (auto id : live)
                if (ob.has(id))
                    keep.push_back(id);
            live.swap(keep);
        }
    }

    auto t1 = std::chrono::steady_clock::now();
    r.sec = std::chrono::duration<double>(t1 - t0).count();
    r.mops = (double)a.ops / r.sec / 1e6;
    return r;
}

// ----- SPSC mixed bench -----
// Producer enqueues ops; consumer chooses ids from its own live set for non-add ops to ensure validity.
static Results bench_spsc(const Args &a)
{
    Results r;
    r.lat_all.reserve(a.ops / SAMPLE_EVERY + 8);
    r.lat_A.reserve(a.ops / (SAMPLE_EVERY * 2) + 8);

    Ring<1 << 13> ring; // 8192 on stack (safe)
    std::atomic<bool> done{false};

    auto t0 = std::chrono::steady_clock::now();

    std::thread producer([&]
                         {
        FastRng R;
        uint64_t next_id=1;
        for (size_t i=0;i<a.ops;++i){
            // light policy: skew to adds when unknown, so consumer can build live set
            int roll = (int)(R.next32() % 100);
            char op;
            if (roll < a.mix.add) op='A';
            else if (roll < a.mix.add + a.mix.mod) op='M';
            else if (roll < a.mix.add + a.mix.trd) op='T';
            else op='C';

            Event e{};
            if (op=='A') {
                e = gen_add(R, next_id++);
            } else {
                e.type = op; e.id = 0; // id=0 => consumer will pick a live id
                e.size = (op=='M') ? (10 + (int)(R.next32()%500)) :
                        (op=='T') ? (1 + (int)(R.next32()%50)) : 0;
            }
            // enqueue time for end-to-end latency
            e.ts = (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(
                     std::chrono::steady_clock::now().time_since_epoch()).count();

            while (!ring.push(e)) std::this_thread::yield();
        }
        done.store(true, std::memory_order_release); });

    OrderBook ob;
    std::vector<uint64_t> live;
    live.reserve(a.max_live);
    FastRng RC; // consumer RNG for id selection

    std::thread consumer([&]
                         {
        Event e{};
        while (!done.load(std::memory_order_acquire) || !ring.empty()){
            if (!ring.pop(e)) { std::this_thread::yield(); continue; }

            auto tstart = std::chrono::steady_clock::now();

            if (e.type=='A' && live.size() < a.max_live) {
                ob.add(e);
                live.push_back(e.id);
                if ((r.applied % SAMPLE_EVERY)==0) r.lat_A.push_back(std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-tstart).count());
            } else if (e.type=='M'){
                if (!live.empty()){
                    size_t idx = RC.pick(live.size());
                    ob.modify(live[idx], e.size);
                }
                if ((r.applied % SAMPLE_EVERY)==0) r.lat_M.push_back(std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-tstart).count());
            } else if (e.type=='T'){
                if (!live.empty()){
                    size_t idx = RC.pick(live.size());
                    uint64_t id = live[idx];
                    ob.trade(id, e.size);
                    if (!ob.has(id)) { live[idx]=live.back(); live.pop_back(); }
                }
                if ((r.applied % SAMPLE_EVERY)==0) r.lat_T.push_back(std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-tstart).count());
            } else if (e.type=='C'){
                if (!live.empty()){
                    size_t idx = RC.pick(live.size());
                    ob.cancel(live[idx]);
                    live[idx]=live.back(); live.pop_back();
                }
                if ((r.applied % SAMPLE_EVERY)==0) r.lat_C.push_back(std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-tstart).count());
            }

            if ((r.applied % SAMPLE_EVERY)==0){
                // end-to-end latency (enqueue -> start apply)
                double us = (double)((uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(
                    tstart.time_since_epoch()).count() - e.ts) / 1000.0;
                r.lat_all.push_back(us);
            }

            ++r.applied;

            if (!a.csv.empty() && (r.applied % a.snap_every)==0){
                auto bb=ob.bestBid(), ba=ob.bestAsk();
                uint64_t t_us = (uint64_t)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-t0).count();
                r.snaps.emplace_back(t_us, r.applied, bb?*bb:-1, ba?*ba:-1, ob.topBidsK(a.K), ob.topAsksK(a.K));
            }

            if ( (r.applied & 0xFFF)==0 && !live.empty()){
                std::vector<uint64_t> keep; keep.reserve(live.size());
                for (auto id : live) if (ob.has(id)) keep.push_back(id);
                live.swap(keep);
            }
        } });

    producer.join();
    consumer.join();

    double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    r.sec = sec;
    r.mops = (double)a.ops / sec / 1e6;
    return r;
}

// -------------- main --------------
int main(int argc, char **argv)
try
{
    Args a = parse_args(argc, argv);
    std::cout << "bench_mixed mode=" << a.mode
              << " ops=" << a.ops
              << " mix(A,M,T,C)=" << a.mix.add << "," << a.mix.mod << "," << a.mix.trd << "," << a.mix.can
              << " target_live=" << a.target_live
              << " max_live=" << a.max_live
              << " K=" << a.K
              << (a.csv.empty() ? "" : " csv=" + a.csv)
              << "\n";

    if (a.mode == "direct" || a.mode == "both")
    {
        auto rd = bench_direct(a);
        std::cout << std::fixed << std::setprecision(6)
                  << "[direct] time_s=" << rd.sec << " throughput(Mops/s)=" << rd.mops
                  << " applied=" << rd.applied << "\n";
        print_lat("[direct/all]", rd.lat_all);
        print_lat("[direct/A]", rd.lat_A);
        print_lat("[direct/M]", rd.lat_M);
        print_lat("[direct/T]", rd.lat_T);
        print_lat("[direct/C]", rd.lat_C);
        if (!a.csv.empty())
        {
            write_csv("direct_" + a.csv, rd.snaps, a.K);
            std::cout << "wrote direct_" << a.csv << "\n";
        }
    }

    if (a.mode == "spsc" || a.mode == "both")
    {
        auto rs = bench_spsc(a);
        std::cout << std::fixed << std::setprecision(6)
                  << "[spsc]   time_s=" << rs.sec << " throughput(Mops/s)=" << rs.mops
                  << " applied=" << rs.applied << "\n";
        print_lat("[spsc/e2e]", rs.lat_all);
        print_lat("[spsc/A]", rs.lat_A);
        print_lat("[spsc/M]", rs.lat_M);
        print_lat("[spsc/T]", rs.lat_T);
        print_lat("[spsc/C]", rs.lat_C);
        if (!a.csv.empty())
        {
            write_csv("spsc_" + a.csv, rs.snaps, a.K);
            std::cout << "wrote spsc_" << a.csv << "\n";
        }
    }

    return 0;
}
catch (const std::exception &e)
{
    std::cerr << "[bench_mixed] exception: " << e.what() << "\n";
    return 2;
}
catch (...)
{
    std::cerr << "[bench_mixed] unknown exception\n";
    return 3;
}
