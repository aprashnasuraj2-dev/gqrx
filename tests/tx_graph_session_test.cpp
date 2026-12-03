#include "applications/gqrx/tx_graph_session.h"
#include "test_check.h"

#include <gnuradio/blocks/vector_sink_c.h>
#include <gnuradio/gr_complex.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <string>
#include <vector>

static tx_settings base_settings()
{
    tx_settings settings;
    settings.modulation = tx_settings::mode::nfm;
    settings.frequency_hz = 145000000.0;
    settings.sample_rate = 96000.0;
    settings.audio_rate = 48000.0;
    settings.tx_gain = 0.25;
    settings.mic_gain = 0.5;
    settings.nfm_deviation_hz = 2500.0;
    return settings;
}

static std::vector<float> audio(double hz, std::size_t count)
{
    const double pi = 3.141592653589793238462643383279502884;
    std::vector<float> values(count);
    for (std::size_t i = 0; i < count; ++i)
        values[i] = 0.25f * std::sin(
            static_cast<float>(2.0 * pi * hz * i / 48000.0));
    return values;
}

static std::vector<gr_complex> render(const std::vector<float> &input)
{
    tx_graph_session graph;
    const auto state = make_tx_audio_epoch_state(8192U, 32U);
    TEST_CHECK(state->push(input.data(), input.size()) == input.size());
    TEST_CHECK(state->wait_for_prefill(std::chrono::milliseconds(0)));

    const auto sink = gr::blocks::vector_sink_c::make();
    std::string error;
    TEST_CHECK(graph.build(base_settings(), 96000.0, sink, state, error));
    TEST_CHECK(error.empty());
    TEST_CHECK(graph.built());
    TEST_CHECK(graph.drain_input_samples() > 0U);

    // Make the software graph finite before starting it. A vector sink does
    // not pace the scheduler like real hardware and would otherwise consume
    // underflow silence as fast as the CPU can produce it.
    TEST_CHECK(state->request_drain(graph.drain_input_samples()));

    TEST_CHECK(graph.start(error));
    TEST_CHECK(graph.running());
    TEST_CHECK(graph.finish(error));
    TEST_CHECK(!graph.running());
    TEST_CHECK(state->current_phase() == tx_audio_epoch_state::phase::drained);

    const std::vector<gr_complex> out = sink->data();
    TEST_CHECK(!out.empty());

    graph.release();
    TEST_CHECK(!graph.built());
    return out;
}

static void test_build_contract()
{
    tx_graph_session graph;
    std::string error;
    const auto state = make_tx_audio_epoch_state(1024U, 1U);
    const auto sink = gr::blocks::vector_sink_c::make();

    tx_settings settings = base_settings();
    settings.audio_rate = 44100.0;
    TEST_CHECK(!graph.build(settings, 96000.0, sink, state, error));
    TEST_CHECK(error.find("48 kHz") != std::string::npos);

    settings = base_settings();
    TEST_CHECK(!graph.build(settings, 0.0, sink, state, error));
    TEST_CHECK(error.find("output rate") != std::string::npos);

    TEST_CHECK(!graph.build(settings, 96000.0, gr::basic_block_sptr(), state, error));
    TEST_CHECK(error.find("sink") != std::string::npos);
}

static void test_epoch_isolation()
{
    const std::vector<float> first_audio = audio(700.0, 512U);
    const std::vector<float> second_audio = audio(1300.0, 512U);

    const std::vector<gr_complex> first = render(first_audio);
    const std::vector<gr_complex> second_after_first = render(second_audio);
    const std::vector<gr_complex> second_fresh = render(second_audio);

    TEST_CHECK(!first.empty());
    TEST_CHECK(second_after_first.size() == second_fresh.size());

    double max_error = 0.0;
    for (std::size_t i = 0; i < second_fresh.size(); ++i)
        max_error = std::max(
            max_error,
            static_cast<double>(std::abs(second_after_first[i] - second_fresh[i])));

    TEST_CHECK(max_error < 1.0e-6);
}

int main()
{
    test_build_contract();
    test_epoch_isolation();
    std::cout << "tx graph session tests: PASS\n";
    return 0;
}
