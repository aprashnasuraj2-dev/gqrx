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
#ifndef TX_AUDIO_GATE_H
#define TX_AUDIO_GATE_H

#include <gnuradio/block.h>

#include <atomic>
#include <cstddef>

class tx_audio_gate;

#if GNURADIO_VERSION < 0x030900
typedef boost::shared_ptr<tx_audio_gate> tx_audio_gate_sptr;
#else
typedef std::shared_ptr<tx_audio_gate> tx_audio_gate_sptr;
#endif

tx_audio_gate_sptr make_tx_audio_gate(std::size_t drain_samples);

class tx_audio_gate : public gr::block
{
    friend tx_audio_gate_sptr make_tx_audio_gate(std::size_t);

public:
    enum class state {
        active,
        draining,
        done
    };

    ~tx_audio_gate() override;

    bool request_drain();
    state current_state() const;
    std::size_t drain_samples() const;
    std::size_t remaining_drain_samples() const;

    void forecast(int noutput_items,
                  gr_vector_int &ninput_items_required) override;

    int general_work(int noutput_items,
                     gr_vector_int &ninput_items,
                     gr_vector_const_void_star &input_items,
                     gr_vector_void_star &output_items) override;

protected:
    explicit tx_audio_gate(std::size_t drain_samples);

private:
    const std::size_t d_drain_samples;
    std::atomic<bool> d_drain_requested;
    std::atomic<std::size_t> d_remaining;
    std::atomic<state> d_state;
};

#endif // TX_AUDIO_GATE_H
