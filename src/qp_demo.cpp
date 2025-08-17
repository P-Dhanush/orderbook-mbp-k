#include <iostream>
#include "order_book.hpp"
#include "requiredtypes.hpp"

using namespace obook;

int main()
{
    OrderBook ob;

    // Add three BUYs at same price, so FIFO is [101,102,103]
    auto add = [&](uint64_t id, int sz)
    {
        Event e{};
        e.type = 'A';
        e.id = id;
        e.side = Side::BUY;
        e.px = 10000;
        e.size = sz;
        ob.add(e);
    };
    add(101, 100);
    add(102, 150);
    add(103, 200);

    auto show = [&](uint64_t id)
    {
        auto a = ob.qty_ahead(id);
        std::cout << "id=" << id << " qty_ahead=" << (a ? std::to_string(*a) : "NA") << "\n";
    };
    show(101); // 0
    show(102); // 100
    show(103); // 250

    // Trade 80 from the head (id=101)
    ob.trade(101, 80);
    show(102); // still 100? -> now 20 actually remain ahead (id=101 size=20)
    show(103); // 170 remain ahead (20 from id=101 + 150 from id=102)

    // Cancel the remaining of id=101
    ob.cancel(101);
    show(102); // 0
    show(103); // 150

    return 0;
}
