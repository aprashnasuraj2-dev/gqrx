#include "dsp/tx_audio_gate.h"
#include "test_check.h"

#include <gnuradio/blocks/null_source.h>
#include <gnuradio/blocks/vector_sink.h>
#include <gnuradio/blocks/vector_source.h>
#include <gnuradio/top_block.h>

#include <algorithm>
#include <iostream>
#include <vector>

namespace
{

void test_pass_through()
{
    const std::vector<float> input = {1.0f, -0.5f, 0.25f, 0.0f, 0.75f};
    auto top = gr::make_top_block("tx_audio_gate_pass");
    auto source = gr::blocks::vector_source_f::make(input, false);
    auto gate = make_tx_audio_gate(17U);
    auto sink = gr::blocks::vector_sink_f::make();

    top->connect(source, 0, gate, 0);
    top->connect(gate, 0, sink, 0);
    top->run();

    TEST_CHECK(sink->data() == input);
    TEST_CHECK(gate->current_state() == tx_audio_gate::state::active);
    TEST_CHECK(gate->remaining_drain_samples() == 0U);
}

void test_drain_without_consuming_input()
{
    constexpr std::size_t drain = 257U;
    auto top = gr::make_top_block("tx_audio_gate_drain");
    auto source = gr::blocks::null_source::make(sizeof(float));
    auto gate = make_tx_audio_gate(drain);
    auto sink = gr::blocks::vector_sink_f::make();

    TEST_CHECK(gate->request_drain());
    TEST_CHECK(!gate->request_drain());
    TEST_CHECK(gate->current_state() == tx_audio_gate::state::draining);

    top->connect(source, 0, gate, 0);
    top->connect(gate, 0, sink, 0);
    top->run();

    const auto output = sink->data();
    TEST_CHECK(output.size() == drain);
    TEST_CHECK(std::all_of(
        output.begin(), output.end(),
        [](float sample) { return sample == 0.0f; }));
    TEST_CHECK(gate->current_state() == tx_audio_gate::state::done);
    TEST_CHECK(gate->remaining_drain_samples() == 0U);
    TEST_CHECK(!gate->request_drain());
}

void test_zero_length_drain()
{
    auto top = gr::make_top_block("tx_audio_gate_zero_drain");
    auto source = gr::blocks::null_source::make(sizeof(float));
    auto gate = make_tx_audio_gate(0U);
    auto sink = gr::blocks::vector_sink_f::make();

    TEST_CHECK(gate->request_drain());
    top->connect(source, 0, gate, 0);
    top->connect(gate, 0, sink, 0);
    top->run();

    TEST_CHECK(sink->data().empty());
    TEST_CHECK(gate->current_state() == tx_audio_gate::state::done);
}

} // namespace

int main()
{
    test_pass_through();
    test_drain_without_consuming_input();
    test_zero_length_drain();
    std::cout << "tx audio gate tests: PASS\n";
    return 0;
}
