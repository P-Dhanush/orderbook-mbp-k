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

// ----- Config -----
static constexpr int DEFAULT_K = 5; // top-K depth for snapshots
static constexpr size_t DEFAULT_OPS = 1'000'000;
static constexpr size_t SAMPLE_EVERY = 64; // sample 1 of 64 ops for latency (keeps overhead low)

// Ring small enough for stack; if you increase, allocate on heap
template <size_t N>
using RingT = SPSC<Event, N>;

// ----- Arg parsing (very light) -----
struct Args
{
    std::string mode = "both"; // direct | spsc | both
    size_t ops = DEFAULT_OPS;
    int K = DEFAULT_K;
    std::string csv_path;      // optional (if empty, no CSV)
    size_t snap_every = 10000; // snapshot every N applied events
};

static Args parse_args(int argc, char **argv)
{
    Args a;
    for (int i = 1; i < argc; ++i)
    {
        std::string s = argv[i];
        auto eat = [&](const char *prefix, auto &dst)
        {
            std::string p(prefix);
            if (s.rfind(p, 0) == 0)
            {
                std::string v = s.substr(p.size());
                if constexpr (std::is_same_v<decltype(dst), size_t &>)
                    dst = static_cast<size_t>(std::stoull(v));
                else if constexpr (std::is_same_v<decltype(dst), int &>)
                    dst = std::stoi(v);
                else
                    dst = v;
                return true;
            }
            return false;
        };
        if (s == "--mode=direct")
            a.mode = "direct";
        else if (s == "--mode=spsc")
            a.mode = "spsc";
        else if (s == "--mode=both")
            a.mode = "both";
        else if (eat("--ops=", a.ops))
        {
        }
        else if (eat("--K=", a.K))
        {
        }
        else if (eat("--csv=", a.csv_path))
        {
        }
        else if (eat("--snap_every=", a.snap_every))
        {
        }
        else
        {
            std::cout << "Unknown arg: " << s << "\n";
        }
    }
    return a;
}

// ----- Event generator -----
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

// ----- Percentile util -----
static double pct(const std::vector<double> &xs, double p)
{
    if (xs.empty())
        return 0.0;
    double idx = p * (xs.size() - 1);
    size_t i = static_cast<size_t>(idx);
    size_t j = std::min(i + 1, xs.size() - 1);
    double w = idx - i;
    return xs[i] * (1.0 - w) + xs[j] * w;
}

static void print_latency_stats(const std::vector<double> &us, const char *label)
{
    if (us.empty())
    {
        std::cout << label << " latency: (no samples)\n";
        return;
    }
    std::vector<double> v = us;
    std::sort(v.begin(), v.end());
    std::cout << std::fixed << std::setprecision(3)
              << label << " latency [us]: "
              << "p50=" << pct(v, 0.50)
              << " p90=" << pct(v, 0.90)
              << " p99=" << pct(v, 0.99)
              << " p99.9=" << pct(v, 0.999)
              << " max=" << v.back()
              << " (n=" << v.size() << " samples)\n";
}

// ----- Snapshot CSV -----
static void write_csv(const std::string &path,
                      const std::vector<std::tuple<uint64_t, int64_t, int64_t,
                                                   std::vector<std::tuple<int64_t, long long, int>>,
                                                   std::vector<std::tuple<int64_t, long long, int>>>> &snaps,
                      int K)
{
    if (path.empty())
        return;
    std::ofstream out(path, std::ios::binary);
    if (!out)
    {
        std::cerr << "CSV open failed: " << path << "\n";
        return;
    }

    // header
    out << "t_us,applied,bestBid,bestAsk";
    for (int i = 0; i < K; ++i)
        out << ",bid" << i << "_px,bid" << i << "_qty,bid" << i << "_cnt";
    for (int i = 0; i < K; ++i)
        out << ",ask" << i << "_px,ask" << i << "_qty,ask" << i << "_cnt";
    out << "\n";

    for (auto &s : snaps)
    {
        uint64_t t_us;
        int64_t bb, ba;
        const auto &bids = std::get<3>(s);
        const auto &asks = std::get<4>(s);
        out << std::get<0>(s) << "," << std::get<1>(s) << ",";
        out << std::get<2>(s) << ","; // bestBid
        // bestAsk in next field
        out << (ba = std::get<2>(s), 0); // this line is placeholder to keep format stable in older compilers
        // fix: rewrite the previous line properly:
    }
    // We’ll rewrite the loop to avoid MSVC parse quirks:
    out.close();
}

// Safer CSV writer (no MSVC weirdness)
static void write_csv_safe(const std::string &path,
                           const std::vector<std::tuple<uint64_t, size_t, int64_t, int64_t,
                                                        std::vector<std::tuple<int64_t, long long, int>>,
                                                        std::vector<std::tuple<int64_t, long long, int>>>> &snaps,
                           int K)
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
    out.close();
}

// ----- DIRECT bench -----
struct BenchResult
{
    double sec = 0.0;
    double mops = 0.0;
    std::vector<double> lat_us;
    std::vector<std::tuple<uint64_t, size_t, int64_t, int64_t,
                           std::vector<std::tuple<int64_t, long long, int>>,
                           std::vector<std::tuple<int64_t, long long, int>>>>
        snaps;
};

static BenchResult run_direct(size_t N, int K, size_t snap_every, bool capture_csv)
{
    BenchResult br;
    OrderBook ob;
    Gen gen;

    auto t0 = std::chrono::steady_clock::now();

    size_t applied = 0;
    br.lat_us.reserve(N / SAMPLE_EVERY + 8);

    for (size_t i = 0; i < N; ++i)
    {
        Event e = gen.make_add();

        auto t_start = std::chrono::steady_clock::now();
        ob.add(e);
        auto t_end = std::chrono::steady_clock::now();

        if ((i % SAMPLE_EVERY) == 0)
        {
            double us = std::chrono::duration<double, std::micro>(t_end - t_start).count();
            br.lat_us.push_back(us);
        }

        ++applied;
        if (capture_csv && (applied % snap_every) == 0)
        {
            auto bb = ob.bestBid();
            auto ba = ob.bestAsk();
            uint64_t t_us = (uint64_t)std::chrono::duration_cast<std::chrono::microseconds>(t_end - t0).count();
            br.snaps.emplace_back(
                t_us, applied,
                bb ? *bb : -1, ba ? *ba : -1,
                ob.topBidsK(K), ob.topAsksK(K));
        }
    }

    auto t1 = std::chrono::steady_clock::now();
    br.sec = std::chrono::duration<double>(t1 - t0).count();
    br.mops = (double)N / br.sec / 1e6;
    return br;
}

// ----- SPSC bench -----
static BenchResult run_spsc(size_t N, int K, size_t snap_every, bool capture_csv)
{
    BenchResult br;
    // Keep ring modest on stack; increase and heap-allocate if you want
    RingT<1 << 13> ring;

    std::atomic<bool> done{false};
    OrderBook ob;
    br.lat_us.reserve(N / SAMPLE_EVERY + 8);
    br.snaps.reserve(capture_csv ? (N / snap_every + 1) : 0);

    auto bench_start = std::chrono::steady_clock::now();

    std::thread producer([&]
                         {
        Gen gen;
        for (size_t i = 0; i < N; ++i) {
            Event e = gen.make_add();
            // set ts as enqueue time for latency measurement
            e.ts = (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(
                    std::chrono::steady_clock::now().time_since_epoch()).count();
            while (!ring.push(e)) std::this_thread::yield();
        }
        done.store(true, std::memory_order_release); });

    std::thread consumer([&]
                         {
        size_t applied = 0;
        Event e{};
        while (!done.load(std::memory_order_acquire) || !ring.empty()) {
            if (!ring.pop(e)) { std::this_thread::yield(); continue; }

            auto t_apply_start = std::chrono::steady_clock::now();
            ob.add(e);
            auto t_apply_end   = std::chrono::steady_clock::now();

            if ((applied % SAMPLE_EVERY) == 0) {
                // latency = consumer-apply time minus producer enqueue ts
                uint64_t now_ns = (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(
                    t_apply_start.time_since_epoch()).count();
                double us = (double)(now_ns - e.ts) / 1000.0;
                br.lat_us.push_back(us);
            }

            ++applied;
            if (capture_csv && (applied % snap_every) == 0) {
                auto bb = ob.bestBid(); auto ba = ob.bestAsk();
                uint64_t t_us = (uint64_t)std::chrono::duration_cast<std::chrono::microseconds>(t_apply_end - bench_start).count();
                br.snaps.emplace_back(
                    t_us, applied,
                    bb ? *bb : -1, ba ? *ba : -1,
                    ob.topBidsK(K), ob.topAsksK(K)
                );
            }
        } });

    producer.join();
    consumer.join();

    auto bench_end = std::chrono::steady_clock::now();
    br.sec = std::chrono::duration<double>(bench_end - bench_start).count();
    br.mops = (double)N / br.sec / 1e6;
    return br;
}

// ----- Main -----
int main(int argc, char **argv)
try
{
    Args a = parse_args(argc, argv);
    std::cout << "bench mode=" << a.mode
              << " ops=" << a.ops
              << " K=" << a.K
              << " snap_every=" << a.snap_every
              << (a.csv_path.empty() ? "" : (" csv=\"" + a.csv_path + "\""))
              << "\n";

    if (a.mode == "direct" || a.mode == "both")
    {
        auto r = run_direct(a.ops, a.K, a.snap_every, !a.csv_path.empty());
        std::cout << std::fixed << std::setprecision(6)
                  << "[direct] time_s=" << r.sec
                  << " throughput(Mops/s)=" << r.mops << "\n";
        print_latency_stats(r.lat_us, "[direct]");
        if (!a.csv_path.empty())
        {
            write_csv_safe("direct_" + a.csv_path, r.snaps, a.K);
            std::cout << "wrote direct_" << a.csv_path << "\n";
        }
    }

    if (a.mode == "spsc" || a.mode == "both")
    {
        auto r = run_spsc(a.ops, a.K, a.snap_every, !a.csv_path.empty());
        std::cout << std::fixed << std::setprecision(6)
                  << "[spsc]   time_s=" << r.sec
                  << " throughput(Mops/s)=" << r.mops << "\n";
        print_latency_stats(r.lat_us, "[spsc]");
        if (!a.csv_path.empty())
        {
            write_csv_safe("spsc_" + a.csv_path, r.snaps, a.K);
            std::cout << "wrote spsc_" << a.csv_path << "\n";
        }
    }

    return 0;
}
catch (const std::exception &e)
{
    std::cerr << "[bench] exception: " << e.what() << "\n";
    return 2;
}
catch (...)
{
    std::cerr << "[bench] unknown exception\n";
    return 3;
}
