#include <iostream>
#include <cstdint>
#include "requiredtypes.hpp"
#include "order_book.hpp"

using namespace obook;

static void print_side(const char *name,
                       const std::vector<std::tuple<int64_t, long long, int>> &rows)
{
    std::cout << name << ":\n";
    for (auto &t : rows)
    {
        auto [px, qty, cnt] = t;
        std::cout << "  px=" << px << " (" << ticks_to_price(px)
                  << "), qty=" << qty << ", cnt=" << cnt << "\n";
    }
}

// C++17-friendly factory for an "add" event
static inline Event MakeAdd(uint64_t seq, uint64_t id, Side side, int64_t px, int size, uint64_t ts = 0)
{
    Event e{};
    e.ts = ts;
    e.seq = seq;
    e.type = 'A';
    e.id = id;
    e.side = side;
    e.px = px;
    e.size = size;
    return e;
}

int main()
{
    OrderBook ob;

    // Add 3 bids at two prices
    ob.add(MakeAdd(/*seq=*/1, /*id=*/1, Side::BUY, int64_t{10000}, 100));
    ob.add(MakeAdd(/*seq=*/2, /*id=*/2, Side::BUY, int64_t{10000}, 200));
    ob.add(MakeAdd(/*seq=*/3, /*id=*/3, Side::BUY, int64_t{9990}, 150));

    // Add 2 asks
    ob.add(MakeAdd(/*seq=*/4, /*id=*/10, Side::SELL, int64_t{10020}, 120));
    ob.add(MakeAdd(/*seq=*/5, /*id=*/11, Side::SELL, int64_t{10030}, 130));

    std::cout << "bestBid=" << (ob.bestBid().has_value() ? std::to_string(*ob.bestBid()) : "NA") << "\n";
    std::cout << "bestAsk=" << (ob.bestAsk().has_value() ? std::to_string(*ob.bestAsk()) : "NA") << "\n";

    print_side("BIDS", ob.topBidsK(3));
    print_side("ASKS", ob.topAsksK(3));

    // Trade part of order id=2 (reduce qty by 50)
    ob.trade(2, 50);
    print_side("BIDS after trade id=2 qty=50", ob.topBidsK(3));

    // Cancel id=1 entirely
    ob.cancel(1);
    print_side("BIDS after cancel id=1", ob.topBidsK(3));

    // Modify id=10 to larger size
    ob.modify(10, 200);
    print_side("ASKS after modify id=10 -> size=200", ob.topAsksK(3));

    std::cout << "live_orders=" << ob.live_orders() << "\n";
    return 0;
}
