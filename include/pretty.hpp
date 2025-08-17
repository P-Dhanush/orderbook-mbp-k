#pragma once
#include <iostream>
#include <iomanip>
#include <algorithm>
#include "order_book.hpp"

namespace obook
{

    inline void print_topk(std::ostream &os, const OrderBook &ob, int K)
    {
        auto bids = ob.topBidsK(K);
        auto asks = ob.topAsksK(K);
        std::size_t rows = std::max(bids.size(), asks.size());

        os << "        B I D S                     A S K S\n";
        os << "  price(ticks)   qty   cnt   |   price(ticks)   qty   cnt\n";

        for (std::size_t i = 0; i < rows; ++i)
        {
            if (i < bids.size())
            {
                auto [px, qty, cnt] = bids[i];
                os << std::setw(12) << px << "  "
                   << std::setw(6) << qty << "  "
                   << std::setw(3) << cnt << "   |   ";
            }
            else
            {
                os << "                         |   ";
            }

            if (i < asks.size())
            {
                auto [px, qty, cnt] = asks[i];
                os << std::setw(12) << px << "  "
                   << std::setw(6) << qty << "  "
                   << std::setw(3) << cnt;
            }
            os << "\n";
        }
    }

} // namespace obook
