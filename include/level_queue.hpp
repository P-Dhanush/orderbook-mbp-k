#pragma once
#include <cstdint>
#include <vector>
#include <cassert>

namespace obook
{

    struct QNode
    {
        uint64_t id;
        QNode *prev{nullptr};
        QNode *next{nullptr};
    };

    class NodePool
    {
    public:
        explicit NodePool(size_t cap)
        {
            nodes_.resize(cap);
            for (size_t i = 0; i < cap; i++)
            {
                free_.push_back(&nodes_[i]);
            }
        }

        QNode *alloc(uint64_t id)
        {
            assert(!free_.empty() && "Pool exhausted");
            QNode *n = free_.back();
            free_.pop_back();
            n->id = id;
            n->prev = n->next = nullptr;
            return n;
        }

        void free(QNode *n)
        {
            free_.push_back(n);
        }

        size_t capacity() const { return nodes_.size(); }
        size_t available() const { return free_.size(); }

    private:
        std::vector<QNode> nodes_;
        std::vector<QNode *> free_;
    };

    struct LevelQueue
    {
        QNode *head{nullptr};
        QNode *tail{nullptr};
        int cnt{0};

        // push back
        QNode *push(NodePool &pool, uint64_t id)
        {
            QNode *n = pool.alloc(id);
            if (!tail)
            {
                head = tail = n;
            }
            else
            {
                tail->next = n;
                n->prev = tail;
                tail = n;
            }
            cnt++;
            return n;
        }

        // erase arbitrary node in O(1)
        void erase(NodePool &pool, QNode *n)
        {
            if (n->prev)
                n->prev->next = n->next;
            else
                head = n->next;
            if (n->next)
                n->next->prev = n->prev;
            else
                tail = n->prev;
            cnt--;
            pool.free(n);
        }

        // pop front (simulate queue consumption)
        uint64_t pop_front(NodePool &pool)
        {
            assert(head);
            uint64_t id = head->id;
            erase(pool, head);
            return id;
        }

        bool empty() const { return head == nullptr; }
    };

} // namespace obook