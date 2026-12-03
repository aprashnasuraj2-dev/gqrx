/* -*- c++ -*- */
/*
 * Gqrx SDR: Software defined radio receiver powered by GNU Radio and Qt
 *           https://gqrx.dk/
 *
 * This file is part of Gqrx.
 */
#include "applications/gqrx/tx_runtime.h"

#include "applications/gqrx/tx_device_descriptor.h"

#include <chrono>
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

tx_runtime::tx_runtime(tx_rx_session &rx,
                       tx_sink_session &sink,
                       tx_audio_feed &audio)
    : d_rx(rx),
      d_sink(sink),
      d_audio(audio),
      d_graph(),
      d_transition(*this),
      d_settings(),
      d_limits(),
      d_rx_state(),
      d_epoch(),
      d_have_snapshot(false)
{
}

bool tx_runtime::set_settings(const tx_settings &settings,
                              std::string &error)
{
    error.clear();
    if (d_transition.current_state() != tx_transition::state::rx ||
        d_transition.owner() != tx_transition::no_owner)
    {
        error = "TX settings cannot change while PTT owns hardware";
        return false;
    }

    if (!settings.validate(error))
        return false;

    d_settings = settings;
    return true;
}

const tx_settings &tx_runtime::settings() const
{
    return d_settings;
}

bool tx_runtime::set_limits(const limits &value,
                            std::string &error)
{
    error.clear();
    if (d_transition.current_state() != tx_transition::state::rx ||
        d_transition.owner() != tx_transition::no_owner)
    {
        error = "TX runtime limits cannot change while PTT owns hardware";
        return false;
    }

    if (value.audio_capacity_samples == 0U ||
        value.audio_prefill_samples > value.audio_capacity_samples ||
        value.prefill_timeout_ms == 0U)
    {
        error = "TX runtime audio limits are invalid";
        return false;
    }

    d_limits = value;
    return true;
}

const tx_runtime::limits &tx_runtime::runtime_limits() const
{
    return d_limits;
}

bool tx_runtime::key(tx_transition::owner_id owner)
{
    return d_transition.key(owner);
}

bool tx_runtime::unkey(tx_transition::owner_id owner)
{
    return d_transition.unkey(owner);
}

tx_transition::state tx_runtime::state() const
{
    return d_transition.current_state();
}

tx_transition::owner_id tx_runtime::owner() const
{
    return d_transition.owner();
}

const std::string &tx_runtime::last_error() const
{
    return d_transition.last_error();
}

bool tx_runtime::prepare_tx(std::string &error)
{
    error.clear();
    if (d_graph.running() || d_sink.owns_device())
    {
        error = "stale TX ownership exists before PTT preflight";
        return false;
    }

    clear_epoch();
    d_have_snapshot = false;

    if (!d_settings.validate(error))
        return false;

    receiver::input_source_state snapshot;
    if (!d_rx.snapshot(snapshot, error))
        return false;

    // Same-device capability is qualified before RX stops. This makes an
    // unsupported/ambiguous descriptor a side-effect-free key rejection.
    std::string normalized;
    tx_device_identity::backend backend =
        tx_device_identity::backend::unsupported;
    if (!tx_device_descriptor::normalize_for_tx(
            snapshot.descriptor, normalized, backend, error))
        return false;

    d_rx_state = snapshot;
    d_have_snapshot = true;
    return true;
}

bool tx_runtime::stop_rx(std::string &error)
{
    if (!d_have_snapshot)
    {
        error = "RX stop requested without a PTT snapshot";
        return false;
    }

    if (!d_rx_state.was_running)
    {
        error.clear();
        return true;
    }
    return d_rx.stop(error);
}

bool tx_runtime::release_rx(std::string &error)
{
    if (!d_have_snapshot)
    {
        error = "RX release requested without a PTT snapshot";
        return false;
    }
    return d_rx.release(d_rx_state, error);
}

tx_transition_ops::acquire_result tx_runtime::acquire_tx(std::string &error)
{
    error.clear();
    if (!d_have_snapshot)
    {
        error = "TX acquisition requested without a PTT snapshot";
        return acquire_result::not_acquired;
    }

    const tx_sink_session::acquire_result sink_result =
        d_sink.acquire(d_rx_state.descriptor, d_settings, error);

    if (sink_result == tx_sink_session::acquire_result::not_acquired)
        return acquire_result::not_acquired;
    if (sink_result != tx_sink_session::acquire_result::acquired)
        return acquire_result::uncertain;

    try
    {
        d_epoch = make_tx_audio_epoch_state(
            d_limits.audio_capacity_samples,
            d_limits.audio_prefill_samples);

        if (!d_graph.build(
                d_settings,
                d_sink.applied().sample_rate,
                d_sink.graph_block(),
                d_epoch,
                error))
        {
            d_graph.release();
            d_sink.release();
            d_epoch.reset();
            if (error.empty())
                error = "TX graph construction failed after sink acquisition";
            return acquire_result::uncertain;
        }

        std::string audio_error;
        if (!d_audio.attach(d_epoch, audio_error))
        {
            d_graph.release();
            d_sink.release();
            d_epoch.reset();
            error = audio_error.empty()
                ? "microphone capture could not attach to the TX epoch"
                : audio_error;
            return acquire_result::uncertain;
        }
    }
    catch (const std::exception &exception)
    {
        d_audio.detach();
        d_graph.release();
        d_sink.release();
        d_epoch.reset();
        error = std::string("TX runtime acquisition threw: ") +
                exception.what();
        return acquire_result::uncertain;
    }
    catch (...)
    {
        d_audio.detach();
        d_graph.release();
        d_sink.release();
        d_epoch.reset();
        error = "TX runtime acquisition threw a non-standard exception";
        return acquire_result::uncertain;
    }

    return acquire_result::acquired;
}

bool tx_runtime::start_tx(std::string &error)
{
    error.clear();
    if (!d_epoch || !d_graph.built())
    {
        error = "TX start requested without a built epoch";
        return false;
    }

    if (!d_epoch->wait_for_prefill(
            std::chrono::milliseconds(d_limits.prefill_timeout_ms)))
    {
        error = "TX microphone prefill timed out";
        return false;
    }

    return d_graph.start(error);
}

bool tx_runtime::stop_tx(std::string &error)
{
    error.clear();
    if (!d_graph.built())
        return true;
    if (!d_graph.running())
        return true;
    return d_graph.finish(error);
}

bool tx_runtime::abort_tx(std::string &error)
{
    error.clear();
    if (!d_graph.built())
        return true;
    return d_graph.abort(error);
}

bool tx_runtime::release_tx(std::string &error)
{
    error.clear();

    // detach() must be a non-blocking epoch pointer swap. The capture backend
    // itself is deliberately outside the RF-off path.
    d_audio.detach();

    if (d_graph.running())
    {
        error = "TX graph is still running during release";
        return false;
    }

    d_graph.release();
    d_sink.release();
    d_epoch.reset();
    return true;
}

tx_transition_ops::acquire_result tx_runtime::acquire_rx(std::string &error)
{
    if (!d_have_snapshot)
    {
        error = "RX reacquisition requested without saved state";
        return acquire_result::uncertain;
    }
    return d_rx.restore(d_rx_state, error);
}

bool tx_runtime::start_rx(std::string &error)
{
    if (!d_have_snapshot)
    {
        error = "RX restart requested without saved state";
        return false;
    }

    bool ok = true;
    if (d_rx_state.was_running)
        ok = d_rx.start(error);
    else
        error.clear();

    if (ok)
    {
        d_have_snapshot = false;
        d_rx_state = receiver::input_source_state();
    }
    return ok;
}

void tx_runtime::clear_epoch()
{
    d_audio.detach();
    if (!d_graph.running())
        d_graph.release();
    d_sink.release();
    d_epoch.reset();
}
