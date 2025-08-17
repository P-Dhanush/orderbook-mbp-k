#pragma once
#include <atomic>
#include <cstddef>
#include <array>

namespace obook
{

    template <typename T, size_t N>
    class SPSC
    {
        static_assert((N & (N - 1)) == 0, "N must be power of 2");

    public:
        bool push(const T &v)
        {
            size_t w = w_.load(std::memory_order_relaxed);
            size_t next = (w + 1) & mask_;
            if (next == r_.load(std::memory_order_acquire))
                return false; // full
            buf_[w] = v;
            w_.store(next, std::memory_order_release);
            return true;
        }

        bool pop(T &out)
        {
            size_t r = r_.load(std::memory_order_relaxed);
            if (r == w_.load(std::memory_order_acquire))
                return false; // empty
            out = buf_[r];
            r_.store((r + 1) & mask_, std::memory_order_release);
            return true;
        }

        bool empty() const
        {
            return r_.load(std::memory_order_relaxed) == w_.load(std::memory_order_acquire);
        }

        size_t size() const
        {
            size_t w = w_.load(std::memory_order_relaxed);
            size_t r = r_.load(std::memory_order_relaxed);
            return (w - r) & mask_;
        }

    private:
        static constexpr size_t mask_ = N - 1;
        alignas(64) std::array<T, N> buf_{};
        alignas(64) std::atomic<size_t> w_{0};
        alignas(64) std::atomic<size_t> r_{0};
    };

} // namespace obook