#include "dsp/tx_baseband.h"
#include "test_check.h"
#include "tx_dsp_reference.h"

#include <gnuradio/blocks/vector_sink.h>
#include <gnuradio/blocks/vector_source.h>
#include <gnuradio/top_block.h>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

namespace
{
constexpr double AUDIO_RATE = tx_baseband::modulation_rate;

struct baseband_run
{
    std::vector<gr_complex> samples;
    std::size_t drain_samples;
};

baseband_run run_drained_baseband(double output_rate,
                                  tx_modulation mode,
                                  std::vector<float> audio)
{
    auto top = gr::make_top_block("tx_baseband_test");
    auto baseband = make_tx_baseband(mode, output_rate);
    const std::size_t drain = baseband->drain_input_samples();
    audio.insert(audio.end(), drain, 0.0f);

    auto source = gr::blocks::vector_source_f::make(audio, false);
    auto sink = gr::blocks::vector_sink_c::make();

    top->connect(source, 0, baseband, 0);
    top->connect(baseband, 0, sink, 0);
    top->run();

    baseband_run result;
    result.samples = sink->data();
    result.drain_samples = drain;
    return result;
}

void test_invalid_rates()
{
    for (double rate : {
             0.0,
             -1.0,
             47999.0,
             std::numeric_limits<double>::infinity(),
             std::numeric_limits<double>::quiet_NaN()})
    {
        bool threw = false;
        try
        {
            (void)make_tx_baseband(tx_modulation::usb, rate);
        }
        catch (const std::invalid_argument &)
        {
            threw = true;
        }
        TEST_CHECK(threw);
    }
}

void test_rate(double output_rate)
{
    constexpr std::size_t payload_samples = 9600;
    const auto audio =
        tx_dsp_reference::sine(AUDIO_RATE, 1000.0, 0.5, payload_samples);
    const auto result =
        run_drained_baseband(output_rate, tx_modulation::usb, audio);
    const auto &output = result.samples;

    const double ratio = output_rate / AUDIO_RATE;
    const std::size_t nominal_payload_output =
        static_cast<std::size_t>(
            std::floor(static_cast<double>(payload_samples) * ratio));
    const double nominal_total_output =
        static_cast<double>(payload_samples + result.drain_samples) * ratio;

    // The derived drain must be long enough that the scheduler cannot finish
    // before one full payload-duration of output has been produced.
    TEST_CHECK(output.size() >= nominal_payload_output);
    TEST_CHECK(static_cast<double>(output.size()) <=
               nominal_total_output + 64.0);

    const std::size_t analysis_begin = nominal_payload_output / 4U;
    const std::size_t analysis_end = nominal_payload_output * 3U / 4U;
    TEST_CHECK(output.size() > analysis_end);
    const std::vector<gr_complex> usable(
        output.begin() + analysis_begin,
        output.begin() + analysis_end);

    const double wanted =
        tx_dsp_reference::tone_power(usable, output_rate, 1000.0);
    const double unwanted =
        tx_dsp_reference::tone_power(usable, output_rate, -1000.0);
    const double carrier =
        tx_dsp_reference::tone_power(usable, output_rate, 0.0);
    const double sideband =
        tx_dsp_reference::suppression_db(wanted, unwanted);
    const double carrier_suppression =
        tx_dsp_reference::suppression_db(wanted, carrier);

    TEST_CHECK(sideband >= 40.0);
    TEST_CHECK(carrier_suppression >= 40.0);

    const std::size_t tail_probe =
        std::min<std::size_t>(256U, output.size());
    double tail_peak = 0.0;
    for (std::size_t i = output.size() - tail_probe;
         i < output.size(); ++i)
        tail_peak = std::max(
            tail_peak, static_cast<double>(std::abs(output[i])));
    TEST_CHECK(tail_peak <= 0.001);

    std::cout << "rate_hz=" << output_rate
              << " drain_input_samples=" << result.drain_samples
              << " output_samples=" << output.size()
              << " nominal_payload_output=" << nominal_payload_output
              << " nominal_total_output=" << nominal_total_output
              << " sideband_suppression_db=" << sideband
              << " carrier_suppression_db=" << carrier_suppression
              << " tail_peak=" << tail_peak
              << "\n";
}

} // namespace

int main()
{
    test_invalid_rates();
    for (double rate : {48000.0, 96000.0, 480000.0, 1920000.0, 2400000.0})
        test_rate(rate);

    std::cout << "tx baseband drain/rate tests: PASS\n";
    return 0;
}
