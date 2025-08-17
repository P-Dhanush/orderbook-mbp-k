#include <iostream>
#include <vector>
#include "requiredtypes.hpp"
#include "level_queue.hpp"
#include "spsc.hpp"

using namespace obook;

static void print_queue(const LevelQueue &q)
{
    const QNode *cur = q.head;
    std::cout << "[";
    bool first = true;
    while (cur)
    {
        if (!first)
            std::cout << " -> ";
        std::cout << cur->id;
        first = false;
        cur = cur->next;
    }
    std::cout << "] (cnt=" << q.cnt << ")\n";
}

int main()
{
    NodePool pool(/*cap*/ 16);
    LevelQueue q;

    // Create 3 orders and push to queue (FIFO)
    std::vector<obook::Order> orders;
    for (uint64_t i = 1; i <= 3; ++i)
    {
        obook::Order o{};
        o.id = i;
        o.side = (i % 2 ? Side::BUY : Side::SELL);
        o.px = 10000 + static_cast<int64_t>(i); // ticks
        o.size = 100 * static_cast<int>(i);

        // push and keep the intrusive node pointer
        o.node = q.push(pool, o.id);
        orders.push_back(o);
    }

    std::cout << "after push: ";
    print_queue(q);

    // Erase the middle (id=2) via saved node pointer
    q.erase(pool, orders[1].node);
    std::cout << "after erase(id=2): ";
    print_queue(q);

    // Pop front
    uint64_t popped = q.pop_front(pool);
    std::cout << "pop_front -> id=" << popped << "\n";
    std::cout << "after pop_front: ";
    print_queue(q);

    // Push another one (id=4)
    obook::Order o4{};
    o4.id = 4;
    o4.side = Side::BUY;
    o4.px = 10010;
    o4.size = 250;
    o4.node = q.push(pool, o4.id);
    std::cout << "after push(id=4): ";
    print_queue(q);

    // sanity: pool availability
    std::cout << "pool available=" << pool.available()
              << " / capacity=" << pool.capacity() << "\n";

    return 0;
}
