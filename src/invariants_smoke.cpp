#include <iostream>
#include <cassert>
#include "order_book.hpp"
#include "pretty.hpp"

using namespace obook;

int main()
{
    OrderBook ob;

    // seed a few events
    auto A = [&](uint64_t id, Side s, double px, int sz)
    {
        Event e{};
        e.type = 'A';
        e.id = id;
        e.side = s;
        e.px = price_to_ticks(px);
        e.size = sz;
        ob.add(e);
    };
    A(1, Side::BUY, 100.00, 100);
    A(2, Side::BUY, 100.00, 200);
    A(3, Side::BUY, 99.90, 150);
    A(10, Side::SELL, 100.20, 120);
    A(11, Side::SELL, 100.30, 130);

    assert(ob.check_invariants_dev());

    ob.trade(2, 50);
    ob.cancel(1);
    ob.modify(10, 200);

    assert(ob.check_invariants_dev());

    print_topk(std::cout, ob, 5);
    std::cout << "invariants_smoke: OK\n";
    return 0;
}
