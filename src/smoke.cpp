#include <iostream>
#include "requiredtypes.hpp"

int main()
{
    using namespace obook;

    Event add{};
    add.ts = 1723795200000000000ULL;
    add.seq = 1;
    add.type = 'A';
    add.id = 1001;
    add.side = Side::BUY;
    add.px = price_to_ticks(100.25); // 10025 ticks if scale=100
    add.size = 500;

    std::cout << add << "\n";

    Event mod = add;
    mod.seq = 2;
    mod.type = 'M';
    mod.size = 300;
    std::cout << mod << "\n";

    Event trd = add;
    trd.seq = 3;
    trd.type = 'T';
    trd.size = 200;
    std::cout << trd << "\n";

    Event can = add;
    can.seq = 4;
    can.type = 'C';
    can.size = 0;
    std::cout << can << "\n";

    return 0;
}
