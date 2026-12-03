/* -*- c++ -*- */
/*
 * Gqrx SDR: Software defined radio receiver powered by GNU Radio and Qt
 *           https://gqrx.dk/
 *
 * This file is part of Gqrx.
 */
#include "applications/gqrx/tx_runtime.h"

#include <exception>

receiver_tx_session::receiver_tx_session(receiver &rx)
    : d_rx(rx)
{
}

bool receiver_tx_session::snapshot(receiver::input_source_state &state,
                                   std::string &error)
{
    return d_rx.snapshot_input_source(state, error);
}

bool receiver_tx_session::stop(std::string &error)
{
    error.clear();
    try
    {
        d_rx.stop();
        return true;
    }
    catch (const std::exception &exception)
    {
        error = std::string("RX stop threw: ") + exception.what();
    }
    catch (...)
    {
        error = "RX stop threw a non-standard exception";
    }
    return false;
}

bool receiver_tx_session::release(const receiver::input_source_state &state,
                                  std::string &error)
{
    return d_rx.release_input_source(state, error);
}

tx_transition_ops::acquire_result receiver_tx_session::restore(
    const receiver::input_source_state &state,
    std::string &error)
{
    switch (d_rx.restore_input_source(state, error))
    {
    case receiver::source_acquire_result::acquired:
        return tx_transition_ops::acquire_result::acquired;
    case receiver::source_acquire_result::not_acquired:
        return tx_transition_ops::acquire_result::not_acquired;
    case receiver::source_acquire_result::uncertain:
        return tx_transition_ops::acquire_result::uncertain;
    }
    return tx_transition_ops::acquire_result::uncertain;
}

bool receiver_tx_session::start(std::string &error)
{
    error.clear();
    try
    {
        d_rx.start();
        return true;
    }
    catch (const std::exception &exception)
    {
        error = std::string("RX start threw: ") + exception.what();
    }
    catch (...)
    {
        error = "RX start threw a non-standard exception";
    }
    return false;
}

