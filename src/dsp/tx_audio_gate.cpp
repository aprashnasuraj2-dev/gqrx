/* -*- c++ -*- */
/*
 * Gqrx SDR: Software defined radio receiver powered by GNU Radio and Qt
 *           https://gqrx.dk/
 *
 * Copyright 2026 Gqrx contributors.
 *
 * Gqrx is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3, or (at your option)
 * any later version.
 */
#include "dsp/tx_audio_gate.h"

#include <gnuradio/io_signature.h>

#include <algorithm>
#include <cstring>

tx_audio_gate_sptr make_tx_audio_gate(std::size_t drain_samples)
{
    return gnuradio::get_initial_sptr(new tx_audio_gate(drain_samples));
}

tx_audio_gate::tx_audio_gate(std::size_t drain_samples)
    : gr::block("tx_audio_gate",
                gr::io_signature::make(1, 1, sizeof(float)),
                gr::io_signature::make(1, 1, sizeof(float))),
      d_drain_samples(drain_samples),
      d_remaining(0U),
      d_state(state::active)
{
}

tx_audio_gate::~tx_audio_gate() = default;

bool tx_audio_gate::request_drain()
{
    state expected = state::active;
    d_remaining.store(d_drain_samples, std::memory_order_relaxed);
    if (!d_state.compare_exchange_strong(
            expected, state::draining,
            std::memory_order_release,
            std::memory_order_acquire))
    {
        d_remaining.store(
            expected == state::draining
                ? d_remaining.load(std::memory_order_relaxed)
                : 0U,
            std::memory_order_relaxed);
        return false;
    }
    return true;
}

tx_audio_gate::state tx_audio_gate::current_state() const
{
    return d_state.load(std::memory_order_acquire);
}

std::size_t tx_audio_gate::drain_samples() const
{
    return d_drain_samples;
}

std::size_t tx_audio_gate::remaining_drain_samples() const
{
    return d_remaining.load(std::memory_order_acquire);
}

void tx_audio_gate::forecast(int noutput_items,
                             gr_vector_int &ninput_items_required)
{
    if (ninput_items_required.empty())
        return;

    const state current = d_state.load(std::memory_order_acquire);
    ninput_items_required[0] =
        current == state::active ? noutput_items : 0;
}

int tx_audio_gate::general_work(
    int noutput_items,
    gr_vector_int &ninput_items,
    gr_vector_const_void_star &input_items,
    gr_vector_void_star &output_items)
{
    const state current = d_state.load(std::memory_order_acquire);

    if (current == state::done)
        return WORK_DONE;

    float *out = static_cast<float *>(output_items[0]);

    if (current == state::draining)
    {
        const std::size_t remaining =
            d_remaining.load(std::memory_order_acquire);
        if (remaining == 0U)
        {
            d_state.store(state::done, std::memory_order_release);
            return WORK_DONE;
        }

        const std::size_t count = std::min<std::size_t>(
            remaining, static_cast<std::size_t>(noutput_items));
        std::fill(out, out + count, 0.0f);

        const std::size_t after = remaining - count;
        d_remaining.store(after, std::memory_order_release);
        if (after == 0U)
            d_state.store(state::done, std::memory_order_release);

        return static_cast<int>(count);
    }

    if (ninput_items.empty() || ninput_items[0] <= 0)
        return 0;

    const int count = std::min(noutput_items, ninput_items[0]);
    const float *in = static_cast<const float *>(input_items[0]);
    std::memcpy(out, in, static_cast<std::size_t>(count) * sizeof(float));
    consume_each(count);
    return count;
}
