#pragma once
// #pragma message("using obook/requiredtypes.hpp")
#include <cstdint>
#include <string_view>
#include <ostream>
#include <cmath>

namespace obook
{
    // Price scale (e.g., paise for INR)
    inline constexpr int32_t kDefaultPriceScale = 100;

    inline int64_t price_to_ticks(double price, int32_t scale = kDefaultPriceScale)
    {
        return static_cast<int64_t>(std::llround(price * static_cast<double>(scale)));
    }

    inline double ticks_to_price(int64_t ticks, int32_t scale = kDefaultPriceScale)
    {
        return static_cast<double>(ticks) / static_cast<double>(scale);
    }

    enum class Side : uint8_t
    {
        BUY = 0,
        SELL = 1,
        NONE = 2
    };

    inline std::string_view to_string(Side s)
    {
        switch (s)
        {
        case Side::BUY:
            return "BUY";
        case Side::SELL:
            return "SELL";
        default:
            return "NONE";
        }
    }

    // Simple feed event for dev/replay paths
    struct Event
    {
        uint64_t ts{0};  // ns since epoch
        uint64_t seq{0}; // feed sequence
        char type{0};    // 'A'|'M'|'C'|'T'
        uint64_t id{0};  // order id
        Side side{Side::NONE};
        int64_t px{0}; // integer ticks
        int size{0};   // quantity

        bool is_add() const { return type == 'A'; }
        bool is_modify() const { return type == 'M'; }
        bool is_cancel() const { return type == 'C'; }
        bool is_trade() const { return type == 'T'; }
    };

    inline std::ostream &operator<<(std::ostream &os, const Event &e)
    {
        os << "Event{ts=" << e.ts
           << ", seq=" << e.seq
           << ", type=" << e.type
           << ", id=" << e.id
           << ", side=" << to_string(e.side)
           << ", px_ticks=" << e.px
           << " (" << ticks_to_price(e.px) << ")"
           << ", size=" << e.size
           << "}";
        return os;
    }

    // Aggregates for price level
    struct Agg
    {
        long long qty{0};
        int cnt{0};
    };

    // Forward declaration for node
    struct QNode;

    // Order structure
    struct Order
    {
        uint64_t id;
        int64_t px;
        int size;
        Side side;
        QNode *node{nullptr};
        long long qp_entry{0}; // queue position at entry (qty ahead)
    };
} // namespace obook