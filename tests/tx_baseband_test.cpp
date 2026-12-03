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

std::vector<gr_complex> run_baseband(double output_rate,
                                     tx_modulation mode,
                                     const std::vector<float> &audio)
{
    auto top = gr::make_top_block("tx_baseband_test");
    auto source = gr::blocks::vector_source_f::make(audio, false);
    auto baseband = make_tx_baseband(mode, output_rate);
    auto sink = gr::blocks::vector_sink_c::make();

    top->connect(source, 0, baseband, 0);
    top->connect(baseband, 0, sink, 0);
    top->run();
    return sink->data();
}

std::vector<gr_complex> trim_transient(const std::vector<gr_complex> &samples)
{
    TEST_CHECK(samples.size() >= 4096);
    const std::size_t discard =
        std::min<std::size_t>(8192, samples.size() / 4);
    TEST_CHECK(samples.size() > 2 * discard);
    return std::vector<gr_complex>(
        samples.begin() + discard, samples.end() - discard);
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
    constexpr std::size_t input_count = 9600;
    const auto audio =
        tx_dsp_reference::sine(AUDIO_RATE, 1000.0, 0.5, input_count);
    const auto output =
        run_baseband(output_rate, tx_modulation::usb, audio);

    const double ratio = output_rate / AUDIO_RATE;
    const double expected = static_cast<double>(input_count) * ratio;
    const double count_error =
        std::abs(static_cast<double>(output.size()) - expected);

    // Bound scheduler/filter tail without requiring an implementation-
    // specific exact count. This tolerance is fixed before qualification.
    TEST_CHECK(count_error <= std::max(4096.0, expected * 0.02));

    const auto usable = trim_transient(output);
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

    std::cout << "rate_hz=" << output_rate
              << " output_samples=" << output.size()
              << " expected_samples=" << expected
              << " count_error=" << count_error
              << " sideband_suppression_db=" << sideband
              << " carrier_suppression_db=" << carrier_suppression
              << "\n";
}

} // namespace

int main()
{
    test_invalid_rates();
    for (double rate : {48000.0, 96000.0, 480000.0, 1920000.0, 2400000.0})
        test_rate(rate);

    std::cout << "tx baseband rate conversion tests: PASS\n";
    return 0;
}
