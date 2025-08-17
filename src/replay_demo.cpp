#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <atomic>
#include <vector>
#include <chrono>

#include "requiredtypes.hpp"
#include "spsc.hpp"
#include "order_book.hpp"

using namespace obook;

using Ring = SPSC<Event, 1 << 14>; // 16384 slots (power of 2)

static bool parse_line(const std::string &line, Event &out)
{
    // CSV: ts,seq,type,id,side,px,qty
    // type: A/M/C/T ; side: B/S ; px: decimal price (we convert to ticks)
    if (line.empty() || line[0] == '#')
        return false;
    std::istringstream ss(line);
    std::string tok;

    std::string cols[7];
    for (int i = 0; i < 7 && std::getline(ss, tok, ','); ++i)
        cols[i] = tok;
    if (cols[0].empty() || cols[1].empty())
        return false;

    try
    {
        out.ts = std::stoull(cols[0]);
        out.seq = std::stoull(cols[1]);
        out.type = cols[2].empty() ? 0 : cols[2][0];
        out.id = std::stoull(cols[3]);

        char s = cols[4].empty() ? ' ' : cols[4][0];
        out.side = (s == 'B' || s == 'b') ? Side::BUY : (s == 'S' || s == 's' ? Side::SELL : Side::NONE);

        double px = std::stod(cols[5]);
        out.px = price_to_ticks(px);

        out.size = std::stoi(cols[6]);
        return true;
    }
    catch (...)
    {
        return false;
    }
}

int main(int argc, char **argv)
{
    std::ios::sync_with_stdio(false);

    std::string path = (argc > 1) ? argv[1] : "";
    Ring ring;
    std::atomic<bool> done{false};
    OrderBook ob; // default pool size

    // Producer: read CSV and push into ring
    std::thread producer([&]
                         {
        if (path.empty()) {
            // Tiny synthetic burst if no file provided
            std::vector<Event> demo;
            auto pushA = [&](uint64_t id, Side side, double px, int sz){
                Event e{};
                e.ts=0; e.seq=demo.size()+1; e.type='A'; e.id=id; e.side=side; e.px=price_to_ticks(px); e.size=sz;
                demo.push_back(e);
            };
            pushA(1, Side::BUY,  100.00, 100);
            pushA(2, Side::BUY,  100.00, 200);
            pushA(3, Side::BUY,   99.90, 150);
            pushA(10, Side::SELL, 100.20,120);
            pushA(11, Side::SELL, 100.30,130);

            for (auto& e : demo) { while (!ring.push(e)) {} }
        } else {
            std::ifstream fin(path);
            std::string line;
            // skip header if present
            if (std::getline(fin, line)) {
                // detect header by alpha chars
                bool header = false;
                for (char c : line) if (std::isalpha(static_cast<unsigned char>(c))) { header = true; break; }
                if (!header) {
                    Event e{};
                    if (parse_line(line, e)) { while (!ring.push(e)) {} }
                }
            }
            while (std::getline(fin, line)) {
                Event e{};
                if (!parse_line(line, e)) continue;
                while (!ring.push(e)) {} // busy-wait for demo; replace with yield if needed
            }
        }
        done.store(true, std::memory_order_release); });

    // Consumer: pop and apply to OrderBook
    std::thread consumer([&]
                         {
        size_t n = 0;
        Event e{};
        while (!done.load(std::memory_order_acquire) || !ring.empty()) {
            if (!ring.pop(e)) {
                // ring empty, back-off a bit
                std::this_thread::yield();
                continue;
            }
            ob.apply(e);
            if (++n % 5 == 0) {
                auto bb = ob.bestBid();
                auto ba = ob.bestAsk();
                std::cout << "n=" << n
                          << "  bestBid=" << (bb? std::to_string(*bb) : "NA")
                          << "  bestAsk=" << (ba? std::to_string(*ba) : "NA")
                          << "\n";
            }
        }

        // final snapshot
        auto bids = ob.topBidsK(5);
        auto asks = ob.topAsksK(5);
        std::cout << "--- FINAL SNAPSHOT ---\n";
        std::cout << "BIDS:\n";
        for (auto& t : bids) {
            auto [px, qty, cnt] = t;
            std::cout << "  px=" << px << " (" << ticks_to_price(px)
                      << "), qty=" << qty << ", cnt=" << cnt << "\n";
        }
        std::cout << "ASKS:\n";
        for (auto& t : asks) {
            auto [px, qty, cnt] = t;
            std::cout << "  px=" << px << " (" << ticks_to_price(px)
                      << "), qty=" << qty << ", cnt=" << cnt << "\n";
        } });

    producer.join();
    consumer.join();
    return 0;
}
