/* -*- c++ -*- */
/*
 * Gqrx SDR: Software defined radio receiver powered by GNU Radio and Qt
 *           https://gqrx.dk/
 *
 * This file is part of Gqrx.
 *
 * Gqrx is free software: you can redistribute it and/or modify it under the
 * terms of the GNU General Public License as published by the Free Software
 * Foundation, either version 3 of the License, or (at your option) any later
 * version.
 */
#ifndef BOUNDED_SAMPLE_QUEUE_H
#define BOUNDED_SAMPLE_QUEUE_H

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <stdexcept>
#include <vector>

/**
 * A thread-safe fixed-capacity FIFO intended for stream hand-off.
 *
 * On overflow, the oldest samples are discarded so a producer can never be
 * blocked indefinitely by a stopped or slower consumer. This is deliberate for
 * live radio data: recent samples are more useful than stale samples after a
 * graph reconfiguration.
 */
template <typename T>
class bounded_sample_queue
{
public:
    explicit bounded_sample_queue(std::size_t capacity) :
        d_storage(capacity),
        d_head(0),
        d_size(0),
        d_dropped(0),
        d_total_pushed(0)
    {
        if (capacity == 0)
            throw std::invalid_argument("bounded_sample_queue capacity must be non-zero");
    }

    std::size_t capacity() const
    {
        std::lock_guard<std::mutex> lock(d_mutex);
        return d_storage.size();
    }

    std::size_t size() const
    {
        std::lock_guard<std::mutex> lock(d_mutex);
        return d_size;
    }

    std::uint64_t dropped() const
    {
        std::lock_guard<std::mutex> lock(d_mutex);
        return d_dropped;
    }

    std::uint64_t total_pushed() const
    {
        std::lock_guard<std::mutex> lock(d_mutex);
        return d_total_pushed;
    }

    void clear()
    {
        {
            std::lock_guard<std::mutex> lock(d_mutex);
            d_head = 0;
            d_size = 0;
        }
        d_condition.notify_all();
    }

    void resize(std::size_t capacity)
    {
        if (capacity == 0)
            throw std::invalid_argument("bounded_sample_queue capacity must be non-zero");

        {
            std::lock_guard<std::mutex> lock(d_mutex);
            const std::size_t keep = std::min(d_size, capacity);
            const std::size_t discard = d_size - keep;
            std::vector<T> next(capacity);

            const std::size_t first = d_size - keep;
            for (std::size_t i = 0; i < keep; ++i)
                next[i] = d_storage[(d_head + first + i) % d_storage.size()];

            d_dropped += discard;
            d_storage.swap(next);
            d_head = 0;
            d_size = keep;
        }
        d_condition.notify_all();
    }

    void push(const T *items, std::size_t count)
    {
        if (!items && count != 0)
            throw std::invalid_argument("bounded_sample_queue null input");
        if (count == 0)
            return;

        {
            std::lock_guard<std::mutex> lock(d_mutex);
            const std::size_t cap = d_storage.size();
            d_total_pushed += count;

            if (count >= cap)
            {
                d_dropped += d_size + (count - cap);
                items += count - cap;
                count = cap;
                d_head = 0;
                d_size = 0;
            }
            else if (d_size + count > cap)
            {
                const std::size_t discard = d_size + count - cap;
                d_head = (d_head + discard) % cap;
                d_size -= discard;
                d_dropped += discard;
            }

            const std::size_t tail = (d_head + d_size) % cap;
            const std::size_t first = std::min(count, cap - tail);
            std::copy(items, items + first, d_storage.begin() + tail);
            std::copy(items + first, items + count, d_storage.begin());
            d_size += count;
        }
        d_condition.notify_all();
    }

    std::size_t pop(T *items, std::size_t max_count)
    {
        if (!items && max_count != 0)
            throw std::invalid_argument("bounded_sample_queue null output");
        if (max_count == 0)
            return 0;

        std::lock_guard<std::mutex> lock(d_mutex);
        return pop_locked(items, max_count);
    }

    std::size_t wait_pop(T *items,
                         std::size_t max_count,
                         const std::atomic<bool> &running)
    {
        if (!items && max_count != 0)
            throw std::invalid_argument("bounded_sample_queue null output");
        if (max_count == 0)
            return 0;

        std::unique_lock<std::mutex> lock(d_mutex);
        d_condition.wait(lock, [&]() { return d_size != 0 || !running.load(); });
        if (d_size == 0)
            return 0;
        return pop_locked(items, max_count);
    }

    template <class Rep, class Period>
    std::size_t wait_pop_for(T *items,
                             std::size_t max_count,
                             const std::atomic<bool> &running,
                             const std::chrono::duration<Rep, Period> &timeout)
    {
        if (!items && max_count != 0)
            throw std::invalid_argument("bounded_sample_queue null output");
        if (max_count == 0)
            return 0;

        std::unique_lock<std::mutex> lock(d_mutex);
        d_condition.wait_for(lock, timeout,
                             [&]() { return d_size != 0 || !running.load(); });
        if (d_size == 0)
            return 0;
        return pop_locked(items, max_count);
    }

    void wake_all()
    {
        d_condition.notify_all();
    }

private:
    std::size_t pop_locked(T *items, std::size_t max_count)
    {
        const std::size_t count = std::min(max_count, d_size);
        const std::size_t cap = d_storage.size();
        const std::size_t first = std::min(count, cap - d_head);
        std::copy(d_storage.begin() + d_head,
                  d_storage.begin() + d_head + first,
                  items);
        std::copy(d_storage.begin(),
                  d_storage.begin() + (count - first),
                  items + first);
        d_head = (d_head + count) % cap;
        d_size -= count;
        return count;
    }

    mutable std::mutex d_mutex;
    std::condition_variable d_condition;
    std::vector<T> d_storage;
    std::size_t d_head;
    std::size_t d_size;
    std::uint64_t d_dropped;
    std::uint64_t d_total_pushed;
};

#endif // BOUNDED_SAMPLE_QUEUE_H
