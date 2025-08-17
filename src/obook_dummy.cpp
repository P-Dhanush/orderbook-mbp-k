#include "requiredtypes.hpp"
#include "spsc.hpp"
#include "level_queue.hpp"
#include "order_book.hpp"
#include <cassert>
#include <iostream>

namespace obook
{

    void test_level_queue()
    {
        std::cout << "Testing LevelQueue...\n";

        NodePool pool(100);
        LevelQueue queue;

        // Push 3 nodes
        auto n1 = queue.push(pool, 1001);
        auto n2 = queue.push(pool, 1002);
        auto n3 = queue.push(pool, 1003);

        assert(queue.cnt == 3);
        assert(!queue.empty());

        // Erase middle node
        queue.erase(pool, n2);
        assert(queue.cnt == 2);

        // Check FIFO order preserved
        assert(queue.pop_front(pool) == 1001);
        assert(queue.pop_front(pool) == 1003);
        assert(queue.empty());

        std::cout << "LevelQueue tests passed!\n";
    }

    void test_spsc()
    {
        std::cout << "Testing SPSC...\n";

        SPSC<int, 8> ring;

        // Test push/pop
        assert(ring.push(42));
        assert(ring.push(43));

        int val;
        assert(ring.pop(val) && val == 42);
        assert(ring.pop(val) && val == 43);
        assert(!ring.pop(val)); // empty

        std::cout << "SPSC tests passed!\n";
    }

    void test_orderbook()
    {
        std::cout << "Testing OrderBook...\n";

        OrderBook ob(1000); // or just OrderBook ob; if you add a default arg to the ctor

        // Add a BUY order
        Event add{};
        add.ts = 1723795200000000000ULL;
        add.seq = 1;
        add.type = 'A';
        add.id = 1001;
        add.side = Side::BUY;
        add.px = price_to_ticks(100.25);
        add.size = 500;

        ob.add(add);
        assert(ob.live_orders() == 1);

        // ✅ optional check the right way
        auto bb = ob.bestBid();
        assert(bb.has_value());
        assert(*bb == add.px);

        // Modify, trade, cancel
        ob.modify(1001, 300);
        ob.trade(1001, 100);
        ob.cancel(1001);

        assert(ob.live_orders() == 0);
        assert(!ob.bestBid().has_value()); // also fine: assert(!ob.bestBid());

        std::cout << "OrderBook tests passed!\n";
    }

} // namespace obook

int main()
{
    using namespace obook;

    test_level_queue();
    test_spsc();
    test_orderbook();

    std::cout << "All tests passed!\n";
    return 0;
}