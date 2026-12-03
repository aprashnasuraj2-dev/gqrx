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
#ifndef TX_TRANSITION_H
#define TX_TRANSITION_H

#include <cstdint>
#include <string>

/** Operations that transfer exclusive ownership between RX and TX. */
class tx_transition_ops
{
public:
    virtual ~tx_transition_ops() {}

    virtual bool stop_rx(std::string &error) = 0;
    virtual bool release_rx(std::string &error) = 0;
    virtual bool acquire_tx(std::string &error) = 0;
    virtual bool start_tx(std::string &error) = 0;
    virtual bool stop_tx(std::string &error) = 0;
    virtual bool release_tx(std::string &error) = 0;
    virtual bool acquire_rx(std::string &error) = 0;
    virtual bool start_rx(std::string &error) = 0;
};

/**
 * Fail-closed RX/TX ownership transition controller.
 *
 * An operation failure is treated as state uncertainty unless the controller
 * can prove that TX was never started and RX was successfully reacquired.
 * FAULT is deliberately sticky; recovery is a higher-level operation that must
 * first establish the physical device state rather than merely changing an
 * enum value.
 */
class tx_transition
{
public:
    enum class state {
        rx,
        switching_to_tx,
        tx,
        switching_to_rx,
        fault
    };

    typedef std::uint64_t owner_id;
    static constexpr owner_id no_owner = 0;

    explicit tx_transition(tx_transition_ops &ops) :
        d_ops(ops),
        d_state(state::rx),
        d_owner(no_owner)
    {
    }

    state current_state() const { return d_state; }
    owner_id owner() const { return d_owner; }
    const std::string &last_error() const { return d_error; }

    bool key(owner_id owner)
    {
        if (owner == no_owner)
            return reject("PTT requester has no owner identity");
        if (d_state == state::tx && d_owner == owner)
            return true;
        if (d_state != state::rx || d_owner != no_owner)
            return reject("PTT requested while transmitter is owned or unavailable");

        d_owner = owner;
        d_state = state::switching_to_tx;
        d_error.clear();
        std::string error;

        if (!d_ops.stop_rx(error))
            return enter_fault("stop RX failed; RX state is uncertain: " + error);

        if (!d_ops.release_rx(error))
            return enter_fault("release RX failed; hardware ownership is uncertain: " + error);

        if (!d_ops.acquire_tx(error))
            return recover_rx("acquire TX failed: " + error);

        if (!d_ops.start_tx(error))
        {
            const std::string primary = "start TX failed: " + error;
            std::string cleanup_error;
            if (!d_ops.stop_tx(cleanup_error))
                return enter_fault(primary + "; TX stop during cleanup failed: " + cleanup_error);
            if (!d_ops.release_tx(cleanup_error))
                return enter_fault(primary + "; TX release during cleanup failed: " + cleanup_error);
            return recover_rx(primary);
        }

        d_state = state::tx;
        return true;
    }

    bool unkey(owner_id owner)
    {
        if (owner == no_owner)
            return reject("PTT release has no owner identity");
        if (d_state == state::rx && d_owner == no_owner)
            return true;
        if (d_state != state::tx || d_owner != owner)
            return reject("PTT release requested by non-owner or outside TX state");

        d_state = state::switching_to_rx;
        d_error.clear();
        std::string error;

        if (!d_ops.stop_tx(error))
            return enter_fault("stop TX failed; RF state is uncertain: " + error);
        if (!d_ops.release_tx(error))
            return enter_fault("release TX failed; hardware ownership is uncertain: " + error);
        if (!d_ops.acquire_rx(error))
            return enter_fault("acquire RX failed after TX release: " + error);
        if (!d_ops.start_rx(error))
            return enter_fault("start RX failed after TX release: " + error);

        d_state = state::rx;
        d_owner = no_owner;
        return true;
    }

private:
    bool recover_rx(const std::string &primary)
    {
        std::string error;
        if (!d_ops.acquire_rx(error))
            return enter_fault(primary + "; RX reacquire failed: " + error);
        if (!d_ops.start_rx(error))
            return enter_fault(primary + "; RX restart failed: " + error);

        d_error = primary;
        d_state = state::rx;
        d_owner = no_owner;
        return false;
    }

    bool reject(const std::string &error)
    {
        d_error = error;
        return false;
    }

    bool enter_fault(const std::string &error)
    {
        d_error = error;
        d_state = state::fault;
        return false;
    }

    tx_transition_ops &d_ops;
    state d_state;
    owner_id d_owner;
    std::string d_error;
};

#endif // TX_TRANSITION_H
