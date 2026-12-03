#include "applications/gqrx/tx_transition.h"
#include "applications/gqrx/tx_device_identity.h"
#include "applications/gqrx/tx_device_descriptor.h"

#include "test_check.h"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

static void test_device_identity()
{
    using backend = tx_device_identity::backend;
    std::string reason;

    TEST_CHECK(tx_device_identity::classify({{"uhd", ""}, {"serial", "ABC123"}}, reason) == backend::uhd);
    TEST_CHECK(reason.empty());
    TEST_CHECK(tx_device_identity::classify({{"uhd", ""}, {"addr", "192.0.2.10"}}, reason) == backend::uhd);
    TEST_CHECK(tx_device_identity::classify({{"uhd", ""}}, reason) == backend::unsupported);

    TEST_CHECK(tx_device_identity::classify({{"hackrf", "a1b2c3"}}, reason) == backend::hackrf);
    TEST_CHECK(tx_device_identity::classify({{"hackrf", "0"}}, reason) == backend::unsupported);
    TEST_CHECK(tx_device_identity::classify({{"hackrf", "12345"}}, reason) == backend::unsupported);

    TEST_CHECK(tx_device_identity::classify(
        {{"soapy", "2"}, {"driver", "plutosdr"}, {"uri", "usb:1.2.3"}}, reason) == backend::soapy_pluto);
    TEST_CHECK(tx_device_identity::classify(
        {{"soapy", "0"}, {"driver", "PlutoSDR"}, {"hostname", "pluto.local"}}, reason) == backend::soapy_pluto);
    TEST_CHECK(tx_device_identity::classify(
        {{"soapy", "0"}, {"driver", "plutosdr"}}, reason) == backend::unsupported);
    TEST_CHECK(tx_device_identity::classify(
        {{"soapy", "0"}, {"driver", "rtlsdr"}, {"serial", "1"}}, reason) == backend::unsupported);

    TEST_CHECK(tx_device_identity::classify({{"rtl", "0"}}, reason) == backend::unsupported);
    TEST_CHECK(tx_device_identity::classify({{"file", "capture.cfile"}}, reason) == backend::unsupported);
    TEST_CHECK(tx_device_identity::classify(
        {{"uhd", ""}, {"serial", "A"}, {"hackrf", "abcdef"}}, reason) == backend::unsupported);

    // Mixed source backends must fail closed even when only one marker is
    // TX-capable. gr-osmosdr otherwise accepts the recognizable backend and
    // can construct a transmitter unrelated to the active RX device.
    TEST_CHECK(tx_device_identity::classify(
        {{"rtl", "0"}, {"hackrf", "abcdef"}}, reason) == backend::unsupported);
    TEST_CHECK(reason == "device string contains multiple RX backend keys");

    TEST_CHECK(tx_device_identity::classify(
        {{"file", "capture.cfile"}, {"uhd", ""}, {"serial", "ABC123"}},
        reason) == backend::unsupported);
    TEST_CHECK(reason == "device string contains multiple RX backend keys");

    TEST_CHECK(tx_device_identity::classify(
        {{"airspy", "0"}, {"soapy", "0"}, {"driver", "plutosdr"},
         {"uri", "usb:1.2.3"}}, reason) == backend::unsupported);
    TEST_CHECK(reason == "device string contains multiple RX backend keys");

    TEST_CHECK(tx_device_identity::classify(
        {{"netsdr", "192.0.2.20"}, {"uhd", ""}, {"serial", "ABC123"}},
        reason) == backend::unsupported);
    TEST_CHECK(reason == "device string contains multiple RX backend keys");

    TEST_CHECK(tx_device_identity::classify({}, reason) == backend::unsupported);
    TEST_CHECK(reason == "device has no explicit RX backend");

    std::map<std::string, std::string> normalized;
    TEST_CHECK(tx_device_identity::normalize(
        {{"uhd", "0"}, {"serial", "ABC123"}, {"recv_frame_size", "8192"}, {"subdev", "A:0"}},
        normalized, reason) == backend::uhd);
    TEST_CHECK(normalized == (std::map<std::string, std::string>{{"serial", "ABC123"}, {"uhd", ""}}));

    TEST_CHECK(tx_device_identity::normalize(
        {{"hackrf", "abcdef"}, {"buffers", "64"}}, normalized, reason) == backend::hackrf);
    TEST_CHECK(normalized == (std::map<std::string, std::string>{{"hackrf", "abcdef"}}));

    TEST_CHECK(tx_device_identity::normalize(
        {{"soapy", "7"}, {"driver", "PlutoSDR"}, {"uri", "usb:1.2.3"},
         {"hostname", "pluto.local"}, {"label", "PlutoSDR #7"}, {"bufferLength", "32768"}},
        normalized, reason) == backend::soapy_pluto);
    TEST_CHECK(normalized == (std::map<std::string, std::string>{
        {"driver", "plutosdr"}, {"hostname", "pluto.local"}, {"soapy", ""}, {"uri", "usb:1.2.3"}}));

    TEST_CHECK(tx_device_identity::normalize({{"rtl", "0"}}, normalized, reason) == backend::unsupported);
    TEST_CHECK(normalized.empty());
}


static void test_device_descriptor()
{
    using backend = tx_device_identity::backend;
    std::string descriptor;
    std::string reason;
    backend selected = backend::unsupported;

    TEST_CHECK(tx_device_descriptor::normalize_for_tx(
        "uhd=0,serial=ABC123,recv_frame_size=8192",
        descriptor, selected, reason));
    TEST_CHECK(selected == backend::uhd);
    TEST_CHECK(descriptor == "serial=ABC123,uhd");
    TEST_CHECK(reason.empty());

    TEST_CHECK(tx_device_descriptor::normalize_for_tx(
        "uhd=0,serial='ABC 123',recv_frame_size=8192",
        descriptor, selected, reason));
    TEST_CHECK(selected == backend::uhd);
    TEST_CHECK(descriptor == "serial='ABC 123',uhd");

    TEST_CHECK(tx_device_descriptor::normalize_for_tx(
        "hackrf=abcdef,buffers=64",
        descriptor, selected, reason));
    TEST_CHECK(selected == backend::hackrf);
    TEST_CHECK(descriptor == "hackrf=abcdef");

    TEST_CHECK(tx_device_descriptor::normalize_for_tx(
        "soapy=7,driver=PlutoSDR,uri=usb:1.2.3,label='Pluto SDR',bufferLength=32768",
        descriptor, selected, reason));
    TEST_CHECK(selected == backend::soapy_pluto);
    TEST_CHECK(descriptor == "driver=plutosdr,soapy,uri=usb:1.2.3");

    for (const std::string &invalid : {
             std::string(),
             std::string("rtl=0"),
             std::string("hackrf=0"),
             std::string("soapy=0,driver=plutosdr"),
             std::string("rtl=0,hackrf=abcdef"),
             std::string("file=capture.cfile,uhd=0,serial=ABC123")})
    {
        descriptor = "stale";
        selected = backend::uhd;
        TEST_CHECK(!tx_device_descriptor::normalize_for_tx(
            invalid, descriptor, selected, reason));
        TEST_CHECK(descriptor.empty());
        TEST_CHECK(selected == backend::unsupported);
        TEST_CHECK(!reason.empty());
    }
}

struct fake_ops : tx_transition_ops
{
    enum class op {
        none,
        stop_rx,
        release_rx,
        acquire_tx,
        start_tx,
        stop_tx,
        release_tx,
        acquire_rx,
        start_rx
    };

    op fail_first = op::none;
    op fail_second = op::none;
    op throw_first = op::none;
    op throw_after_effect = op::none;
    op uncertain_first = op::none;

    bool rx_owned = true;
    bool tx_owned = false;
    bool rx_running = true;
    bool tx_running = false;
    std::vector<op> calls;

    bool allow(op value, std::string &error)
    {
        calls.push_back(value);
        if (throw_first == value)
        {
            throw_first = op::none;
            throw std::runtime_error("injected operation exception");
        }
        if (fail_first == value)
        {
            fail_first = op::none;
            error = "injected primary failure";
            return false;
        }
        if (fail_second == value)
        {
            fail_second = op::none;
            error = "injected secondary failure";
            return false;
        }
        return true;
    }

    bool stop_rx(std::string &error) override
    {
        if (!allow(op::stop_rx, error))
            return false;
        rx_running = false;
        if (throw_after_effect == op::stop_rx)
        {
            throw_after_effect = op::none;
            throw std::runtime_error("injected post-effect exception");
        }
        return true;
    }

    bool release_rx(std::string &error) override
    {
        if (!allow(op::release_rx, error))
            return false;
        if (rx_running)
        {
            error = "RX running";
            return false;
        }
        rx_owned = false;
        if (throw_after_effect == op::release_rx)
        {
            throw_after_effect = op::none;
            throw std::runtime_error("injected post-effect exception");
        }
        return true;
    }

    acquire_result acquire_tx(std::string &error) override
    {
        if (!allow(op::acquire_tx, error))
            return acquire_result::not_acquired;
        if (rx_owned || tx_owned)
        {
            error = "ownership conflict";
            return acquire_result::not_acquired;
        }
        if (uncertain_first == op::acquire_tx)
        {
            uncertain_first = op::none;
            tx_owned = true;
            error = "injected uncertain TX acquisition";
            return acquire_result::uncertain;
        }
        tx_owned = true;
        return acquire_result::acquired;
    }

    bool start_tx(std::string &error) override
    {
        if (!allow(op::start_tx, error))
            return false;
        if (!tx_owned)
        {
            error = "no TX ownership";
            return false;
        }
        tx_running = true;
        if (throw_after_effect == op::start_tx)
        {
            throw_after_effect = op::none;
            throw std::runtime_error("injected post-effect exception");
        }
        return true;
    }

    bool stop_tx(std::string &error) override
    {
        if (!allow(op::stop_tx, error))
            return false;
        tx_running = false;
        if (throw_after_effect == op::stop_tx)
        {
            throw_after_effect = op::none;
            throw std::runtime_error("injected post-effect exception");
        }
        return true;
    }

    bool release_tx(std::string &error) override
    {
        if (!allow(op::release_tx, error))
            return false;
        if (tx_running)
        {
            error = "TX running";
            return false;
        }
        tx_owned = false;
        if (throw_after_effect == op::release_tx)
        {
            throw_after_effect = op::none;
            throw std::runtime_error("injected post-effect exception");
        }
        return true;
    }

    acquire_result acquire_rx(std::string &error) override
    {
        if (!allow(op::acquire_rx, error))
            return acquire_result::not_acquired;
        if (rx_owned || tx_owned)
        {
            error = "ownership conflict";
            return acquire_result::not_acquired;
        }
        if (uncertain_first == op::acquire_rx)
        {
            uncertain_first = op::none;
            rx_owned = true;
            error = "injected uncertain RX acquisition";
            return acquire_result::uncertain;
        }
        rx_owned = true;
        return acquire_result::acquired;
    }

    bool start_rx(std::string &error) override
    {
        if (!allow(op::start_rx, error))
            return false;
        if (!rx_owned)
        {
            error = "no RX ownership";
            return false;
        }
        rx_running = true;
        if (throw_after_effect == op::start_rx)
        {
            throw_after_effect = op::none;
            throw std::runtime_error("injected post-effect exception");
        }
        return true;
    }

    std::size_t count(op value) const
    {
        return static_cast<std::size_t>(std::count(calls.begin(), calls.end(), value));
    }
};

static void invariant(const fake_ops &operations)
{
    TEST_CHECK(!(operations.rx_owned && operations.tx_owned));
    TEST_CHECK(!(operations.rx_running && !operations.rx_owned));
    TEST_CHECK(!(operations.tx_running && !operations.tx_owned));
}

static void test_success_and_arbitration()
{
    fake_ops operations;
    tx_transition transition(operations);

    TEST_CHECK(transition.unkey(1));
    TEST_CHECK(transition.current_state() == tx_transition::state::rx);

    for (int i = 0; i < 1000; ++i)
    {
        TEST_CHECK(transition.key(1));
        TEST_CHECK(transition.current_state() == tx_transition::state::tx);
        invariant(operations);
        TEST_CHECK(transition.unkey(1));
        TEST_CHECK(transition.current_state() == tx_transition::state::rx);
        invariant(operations);
    }

    TEST_CHECK(!transition.key(tx_transition::no_owner));
    TEST_CHECK(transition.owner() == tx_transition::no_owner);
    TEST_CHECK(transition.key(101));
    TEST_CHECK(transition.owner() == 101);
    TEST_CHECK(transition.key(101));
    TEST_CHECK(!transition.key(202));
    TEST_CHECK(!transition.unkey(202));
    TEST_CHECK(transition.current_state() == tx_transition::state::tx);
    TEST_CHECK(transition.owner() == 101);
    TEST_CHECK(transition.unkey(101));
    TEST_CHECK(transition.owner() == tx_transition::no_owner);
    TEST_CHECK(transition.unkey(101));
}

static void test_boolean_failures()
{
    for (auto failure : {fake_ops::op::stop_rx, fake_ops::op::release_rx})
    {
        fake_ops operations;
        operations.fail_first = failure;
        tx_transition transition(operations);
        TEST_CHECK(!transition.key(1));
        TEST_CHECK(transition.current_state() == tx_transition::state::fault);
        TEST_CHECK(transition.owner() == 1);
        invariant(operations);
    }

    {
        fake_ops operations;
        operations.fail_first = fake_ops::op::acquire_tx;
        tx_transition transition(operations);
        TEST_CHECK(!transition.key(1));
        TEST_CHECK(transition.current_state() == tx_transition::state::rx);
        TEST_CHECK(transition.owner() == tx_transition::no_owner);
        TEST_CHECK(operations.rx_owned && operations.rx_running);
        TEST_CHECK(!operations.tx_owned && !operations.tx_running);
    }

    {
        fake_ops operations;
        operations.fail_first = fake_ops::op::start_tx;
        tx_transition transition(operations);
        TEST_CHECK(!transition.key(1));
        TEST_CHECK(transition.current_state() == tx_transition::state::rx);
        TEST_CHECK(transition.owner() == tx_transition::no_owner);
        TEST_CHECK(operations.rx_owned && operations.rx_running);
        TEST_CHECK(!operations.tx_owned && !operations.tx_running);
    }

    {
        fake_ops operations;
        operations.fail_first = fake_ops::op::start_tx;
        operations.fail_second = fake_ops::op::release_tx;
        tx_transition transition(operations);
        TEST_CHECK(!transition.key(1));
        TEST_CHECK(transition.current_state() == tx_transition::state::fault);
        TEST_CHECK(transition.owner() == 1);
        invariant(operations);
    }

    for (auto recovery_failure : {fake_ops::op::acquire_rx, fake_ops::op::start_rx})
    {
        fake_ops operations;
        operations.fail_first = fake_ops::op::acquire_tx;
        operations.fail_second = recovery_failure;
        tx_transition transition(operations);
        TEST_CHECK(!transition.key(1));
        TEST_CHECK(transition.current_state() == tx_transition::state::fault);
        TEST_CHECK(transition.owner() == 1);
        invariant(operations);
    }

    for (auto failure : {fake_ops::op::stop_tx, fake_ops::op::release_tx,
                         fake_ops::op::acquire_rx, fake_ops::op::start_rx})
    {
        fake_ops operations;
        tx_transition transition(operations);
        TEST_CHECK(transition.key(1));
        operations.fail_first = failure;
        TEST_CHECK(!transition.unkey(1));
        TEST_CHECK(transition.current_state() == tx_transition::state::fault);
        TEST_CHECK(transition.owner() == 1);
        invariant(operations);
    }
}

static void test_uncertain_acquisition()
{
    {
        fake_ops operations;
        operations.uncertain_first = fake_ops::op::acquire_tx;
        tx_transition transition(operations);
        TEST_CHECK(!transition.key(1));
        TEST_CHECK(transition.current_state() == tx_transition::state::fault);
        TEST_CHECK(transition.owner() == 1);
        TEST_CHECK(operations.tx_owned);
        TEST_CHECK(operations.count(fake_ops::op::acquire_rx) == 0);
        invariant(operations);
    }

    {
        fake_ops operations;
        tx_transition transition(operations);
        TEST_CHECK(transition.key(1));
        operations.uncertain_first = fake_ops::op::acquire_rx;
        TEST_CHECK(!transition.unkey(1));
        TEST_CHECK(transition.current_state() == tx_transition::state::fault);
        TEST_CHECK(transition.owner() == 1);
        invariant(operations);
    }
}

static void test_operation_exceptions()
{
    for (auto operation : {fake_ops::op::stop_rx,
                           fake_ops::op::release_rx,
                           fake_ops::op::acquire_tx})
    {
        fake_ops operations;
        operations.throw_first = operation;
        tx_transition transition(operations);
        TEST_CHECK(!transition.key(1));
        TEST_CHECK(transition.current_state() == tx_transition::state::fault);
        TEST_CHECK(transition.owner() == 1);
        TEST_CHECK(transition.last_error().find("threw") != std::string::npos);
        invariant(operations);
    }

    {
        fake_ops operations;
        operations.throw_after_effect = fake_ops::op::start_tx;
        tx_transition transition(operations);
        TEST_CHECK(!transition.key(1));
        TEST_CHECK(transition.current_state() == tx_transition::state::rx);
        TEST_CHECK(transition.owner() == tx_transition::no_owner);
        TEST_CHECK(operations.count(fake_ops::op::stop_tx) == 1);
        TEST_CHECK(operations.count(fake_ops::op::release_tx) == 1);
        TEST_CHECK(operations.rx_owned && operations.rx_running);
        TEST_CHECK(!operations.tx_owned && !operations.tx_running);
        invariant(operations);
    }

    for (auto cleanup_exception : {fake_ops::op::stop_tx, fake_ops::op::release_tx})
    {
        fake_ops operations;
        operations.fail_first = fake_ops::op::start_tx;
        operations.throw_first = cleanup_exception;
        tx_transition transition(operations);
        TEST_CHECK(!transition.key(1));
        TEST_CHECK(transition.current_state() == tx_transition::state::fault);
        TEST_CHECK(transition.owner() == 1);
        TEST_CHECK(transition.last_error().find("threw") != std::string::npos);
        invariant(operations);
    }

    for (auto recovery_exception : {fake_ops::op::acquire_rx, fake_ops::op::start_rx})
    {
        fake_ops operations;
        operations.fail_first = fake_ops::op::acquire_tx;
        operations.throw_first = recovery_exception;
        tx_transition transition(operations);
        TEST_CHECK(!transition.key(1));
        TEST_CHECK(transition.current_state() == tx_transition::state::fault);
        TEST_CHECK(transition.owner() == 1);
        TEST_CHECK(transition.last_error().find("threw") != std::string::npos);
        invariant(operations);
    }

    for (auto operation : {fake_ops::op::stop_tx,
                           fake_ops::op::release_tx,
                           fake_ops::op::acquire_rx,
                           fake_ops::op::start_rx})
    {
        fake_ops operations;
        tx_transition transition(operations);
        TEST_CHECK(transition.key(1));
        operations.throw_first = operation;
        TEST_CHECK(!transition.unkey(1));
        TEST_CHECK(transition.current_state() == tx_transition::state::fault);
        TEST_CHECK(transition.owner() == 1);
        TEST_CHECK(transition.last_error().find("threw") != std::string::npos);
        invariant(operations);
    }
}

int main()
{
    test_device_identity();
    test_device_descriptor();
    test_success_and_arbitration();
    test_boolean_failures();
    test_uncertain_acquisition();
    test_operation_exceptions();
    std::cout << "tx foundation tests: PASS\n";
    return 0;
}
