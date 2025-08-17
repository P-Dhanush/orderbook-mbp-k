// #include <iostream>
// #include <thread>
// #include <atomic>
// #include <vector>
// #include <random>
// #include <chrono>
// #include "order_book.hpp"
// #include "spsc.hpp"

// using namespace obook;
// using Ring = SPSC<Event, 1 << 16>; // 65536

// struct Gen
// {
//     std::mt19937_64 rng{123456789};
//     std::uniform_real_distribution<double> d_px{99.50, 100.50};
//     std::uniform_int_distribution<int> d_sz{10, 500};
//     std::bernoulli_distribution d_side{0.5};
//     uint64_t next_id{1};
//     Event make_add()
//     {
//         Event e{};
//         e.type = 'A';
//         e.id = next_id++;
//         e.side = d_side(rng) ? Side::BUY : Side::SELL;
//         e.px = price_to_ticks(d_px(rng));
//         e.size = d_sz(rng);
//         return e;
//     }
// };

// int main(int argc, char **argv)
// {
//     std::size_t N = (argc > 1 ? std::stoull(argv[1]) : 500000);

//     Ring ring;
//     std::atomic<bool> done{false};
//     OrderBook ob;

//     auto t0 = std::chrono::high_resolution_clock::now();

//     std::thread producer([&]
//                          {
//         Gen gen;
//         for (std::size_t i = 0; i < N; ++i) {
//             Event e = gen.make_add();
//             while (!ring.push(e)) std::this_thread::yield();
//         }
//         done.store(true, std::memory_order_release); });

//     std::thread consumer([&]
//                          {
//         Event e{};
//         while (!done.load(std::memory_order_acquire) || !ring.empty()) {
//             if (ring.pop(e)) {
//                 ob.add(e);
//             } else {
//                 std::this_thread::yield();
//             }
//         } });

//     producer.join();
//     consumer.join();

//     auto t1 = std::chrono::high_resolution_clock::now();
//     double sec = std::chrono::duration<double>(t1 - t0).count();
//     double mops = (double)N / sec / 1e6;

//     auto bb = ob.bestBid(), ba = ob.bestAsk();
//     bool ok = ob.check_invariants_dev();

//     std::cout << "SPSC roundtrip  ops=" << N
//               << "  time_s=" << sec
//               << "  throughput(Mops/s)=" << mops
//               << "  bestBid=" << (bb ? std::to_string(*bb) : "NA")
//               << "  bestAsk=" << (ba ? std::to_string(*ba) : "NA")
//               << "  invariants=" << (ok ? "OK" : "FAIL")
//               << "\n";
//     return ok ? 0 : 1;
// }

#include <iostream>
#include <thread>
#include <atomic>
#include <vector>
#include <random>
#include <chrono>
#include <exception>

#include "order_book.hpp"
#include "spsc.hpp"

using namespace obook;
using Ring = SPSC<Event, 1 << 16>; // 65536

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
try
{
    std::size_t N = (argc > 1 ? std::stoull(argv[1]) : 500000);

    std::cout << "[spsc_bench] starting, N=" << N << std::endl;

    // Ring ring;
    auto ring = std::make_unique<Ring>(); // heap, not stack
    std::atomic<bool> done{false};
    OrderBook ob;

    auto t0 = std::chrono::high_resolution_clock::now();

    std::thread producer([&]
                         {
        Gen gen;
        for (std::size_t i = 0; i < N; ++i) {
            Event e = gen.make_add();
            while (!ring->push(e)) std::this_thread::yield();
        }
        done.store(true, std::memory_order_release); });

    std::thread consumer([&]
                         {
        Event e{};
        while (!done.load(std::memory_order_acquire) || !ring->empty()) {
            if (ring->pop(e)) ob.add(e);
            else std::this_thread::yield();
        } });

    producer.join();
    consumer.join();

    auto t1 = std::chrono::high_resolution_clock::now();
    double sec = std::chrono::duration<double>(t1 - t0).count();
    double mops = (double)N / sec / 1e6;

    auto bb = ob.bestBid(), ba = ob.bestAsk();
    bool ok = ob.check_invariants_dev();

    std::cout << "[spsc_bench] ops=" << N
              << "  time_s=" << sec
              << "  throughput(Mops/s)=" << mops
              << "  bestBid=" << (bb ? std::to_string(*bb) : "NA")
              << "  bestAsk=" << (ba ? std::to_string(*ba) : "NA")
              << "  invariants=" << (ok ? "OK" : "FAIL")
              << std::endl;

    return ok ? 0 : 1;
}
catch (const std::exception &e)
{
    std::cerr << "[spsc_bench] exception: " << e.what() << std::endl;
    return 2;
}
catch (...)
{
    std::cerr << "[spsc_bench] unknown exception" << std::endl;
    return 3;
}
