#include "applications/gqrx/tx_transition.h"
#include "applications/gqrx/tx_device_identity.h"
#include "dsp/bounded_sample_queue.h"

#include <algorithm>
#include <atomic>
#include "test_check.h"
#include <chrono>
#include <cstdint>
#include <iostream>
#include <map>
#include <string>
#include <thread>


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
    TEST_CHECK(tx_device_identity::classify({}, reason) == backend::unsupported);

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

static void test_queue()
{
    bounded_sample_queue<int> q(4);
    const int a[] = {1, 2, 3};
    q.push(a, 3);
    TEST_CHECK(q.total_pushed() == 3);
    int out[8] = {};
    TEST_CHECK(q.pop(out, 2) == 2 && out[0] == 1 && out[1] == 2);

    const int b[] = {4, 5, 6, 7};
    q.push(b, 4);
    TEST_CHECK(q.total_pushed() == 7);
    TEST_CHECK(q.size() == 4 && q.dropped() == 1);
    TEST_CHECK(q.pop(out, 8) == 4);
    const int expected[] = {4, 5, 6, 7};
    TEST_CHECK(std::equal(out, out + 4, expected));

    const int oversized[] = {10, 11, 12, 13, 14};
    q.resize(3);
    q.push(oversized, 5);
    TEST_CHECK(q.total_pushed() == 12);
    TEST_CHECK(q.pop(out, 8) == 3);
    const int newest[] = {12, 13, 14};
    TEST_CHECK(std::equal(out, out + 3, newest));
    TEST_CHECK(q.dropped() == 3);
}

static void test_queue_timed_wait()
{
    bounded_sample_queue<int> q(8);
    std::atomic<bool> running(true);
    int value = 0;

    const auto start = std::chrono::steady_clock::now();
    TEST_CHECK(q.wait_pop_for(&value, 1, running, std::chrono::milliseconds(5)) == 0);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    TEST_CHECK(elapsed >= std::chrono::milliseconds(1));
    TEST_CHECK(elapsed < std::chrono::seconds(1));

    const int expected = 42;
    q.push(&expected, 1);
    TEST_CHECK(q.wait_pop_for(&value, 1, running, std::chrono::seconds(1)) == 1);
    TEST_CHECK(value == expected);

    running.store(false);
    TEST_CHECK(q.wait_pop_for(&value, 1, running, std::chrono::seconds(1)) == 0);
}

static void test_queue_wakeup_and_concurrency()
{
    bounded_sample_queue<std::uint64_t> q(1024);
    std::atomic<bool> running(true);
    std::atomic<std::uint64_t> consumed(0);
    std::atomic<bool> ordering_ok(true);

    std::thread consumer([&]() {
        std::uint64_t last = 0;
        bool have_last = false;
        std::uint64_t out[97];
        while (running.load() || q.size() != 0)
        {
            const std::size_t count = q.wait_pop(out, 97, running);
            for (std::size_t i = 0; i < count; ++i)
            {
                if (have_last && out[i] <= last)
                    ordering_ok.store(false);
                last = out[i];
                have_last = true;
                consumed.fetch_add(1);
            }
        }
    });

    for (std::uint64_t base = 1; base <= 200000; base += 113)
    {
        std::uint64_t batch[113];
        const std::size_t count = static_cast<std::size_t>(
            std::min<std::uint64_t>(113, 200001 - base));
        for (std::size_t i = 0; i < count; ++i)
            batch[i] = base + i;
        q.push(batch, count);
    }

    running.store(false);
    q.wake_all();
    consumer.join();
    TEST_CHECK(ordering_ok.load());
    TEST_CHECK(q.total_pushed() == 200000);
    TEST_CHECK(consumed.load() + q.dropped() == 200000);

    bounded_sample_queue<int> empty(8);
    running.store(true);
    std::atomic<bool> woke(false);
    std::thread waiter([&]() {
        int value = 0;
        TEST_CHECK(empty.wait_pop(&value, 1, running) == 0);
        woke.store(true);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    running.store(false);
    empty.wake_all();
    waiter.join();
    TEST_CHECK(woke.load());
}

struct fake_ops : tx_transition_ops
{
    enum class op { none, stop_rx, release_rx, acquire_tx, start_tx,
                    stop_tx, release_tx, acquire_rx, start_rx };
    op fail_first = op::none;
    op fail_second = op::none;
    bool rx_owned = true, tx_owned = false, rx_running = true, tx_running = false;

    bool pass(op value, std::string &error)
    {
        if (fail_first == value) {
            fail_first = op::none;
            error = "injected primary failure";
            return false;
        }
        if (fail_second == value) {
            fail_second = op::none;
            error = "injected secondary failure";
            return false;
        }
        return true;
    }

    bool stop_rx(std::string &e) override { if (!pass(op::stop_rx,e)) return false; rx_running=false; return true; }
    bool release_rx(std::string &e) override { if (!pass(op::release_rx,e)) return false; if(rx_running){e="RX running";return false;} rx_owned=false; return true; }
    bool acquire_tx(std::string &e) override { if (!pass(op::acquire_tx,e)) return false; if(rx_owned||tx_owned){e="ownership";return false;} tx_owned=true; return true; }
    bool start_tx(std::string &e) override { if (!pass(op::start_tx,e)) return false; if(!tx_owned){e="no TX";return false;} tx_running=true; return true; }
    bool stop_tx(std::string &e) override { if (!pass(op::stop_tx,e)) return false; tx_running=false; return true; }
    bool release_tx(std::string &e) override { if (!pass(op::release_tx,e)) return false; if(tx_running){e="TX running";return false;} tx_owned=false; return true; }
    bool acquire_rx(std::string &e) override { if (!pass(op::acquire_rx,e)) return false; if(rx_owned||tx_owned){e="ownership";return false;} rx_owned=true; return true; }
    bool start_rx(std::string &e) override { if (!pass(op::start_rx,e)) return false; if(!rx_owned){e="no RX";return false;} rx_running=true; return true; }
};

static void invariant(const fake_ops &o)
{
    TEST_CHECK(!(o.rx_owned && o.tx_owned));
    TEST_CHECK(!(o.rx_running && !o.rx_owned));
    TEST_CHECK(!(o.tx_running && !o.tx_owned));
}

static void test_transitions()
{
    fake_ops ok;
    tx_transition transition(ok);
    TEST_CHECK(transition.unkey(1) && transition.current_state() == tx_transition::state::rx);
    for (int i = 0; i < 1000; ++i) {
        TEST_CHECK(transition.key(1));
        TEST_CHECK(transition.current_state() == tx_transition::state::tx);
        invariant(ok);
        TEST_CHECK(transition.unkey(1));
        TEST_CHECK(transition.current_state() == tx_transition::state::rx);
        invariant(ok);
    }

    for (auto failure : {fake_ops::op::stop_rx, fake_ops::op::release_rx}) {
        fake_ops ops; ops.fail_first = failure; tx_transition t(ops);
        TEST_CHECK(!t.key(1) && t.current_state() == tx_transition::state::fault);
        TEST_CHECK(t.owner() == 1);
        invariant(ops);
    }

    {
        fake_ops ops; ops.fail_first = fake_ops::op::acquire_tx; tx_transition t(ops);
        TEST_CHECK(!t.key(1) && t.current_state() == tx_transition::state::rx);
        TEST_CHECK(t.owner() == tx_transition::no_owner);
        TEST_CHECK(ops.rx_owned && ops.rx_running && !ops.tx_owned && !ops.tx_running);
    }
    {
        fake_ops ops; ops.fail_first = fake_ops::op::start_tx; tx_transition t(ops);
        TEST_CHECK(!t.key(1) && t.current_state() == tx_transition::state::rx);
        TEST_CHECK(t.owner() == tx_transition::no_owner);
        TEST_CHECK(ops.rx_owned && ops.rx_running && !ops.tx_owned && !ops.tx_running);
    }
    {
        fake_ops ops; ops.fail_first = fake_ops::op::start_tx; ops.fail_second = fake_ops::op::release_tx; tx_transition t(ops);
        TEST_CHECK(!t.key(1) && t.current_state() == tx_transition::state::fault);
        TEST_CHECK(t.owner() == 1);
        invariant(ops);
    }

    for (auto recovery : {fake_ops::op::acquire_rx, fake_ops::op::start_rx}) {
        fake_ops ops; ops.fail_first = fake_ops::op::acquire_tx; ops.fail_second = recovery; tx_transition t(ops);
        TEST_CHECK(!t.key(1) && t.current_state() == tx_transition::state::fault);
        TEST_CHECK(t.owner() == 1);
        invariant(ops);
    }

    for (auto failure : {fake_ops::op::stop_tx, fake_ops::op::release_tx,
                         fake_ops::op::acquire_rx, fake_ops::op::start_rx}) {
        fake_ops ops; tx_transition t(ops); TEST_CHECK(t.key(1)); ops.fail_first = failure;
        TEST_CHECK(!t.unkey(1) && t.current_state() == tx_transition::state::fault);
        TEST_CHECK(t.owner() == 1);
        invariant(ops);
    }

    {
        fake_ops ops;
        tx_transition t(ops);
        TEST_CHECK(!t.key(tx_transition::no_owner));
        TEST_CHECK(t.owner() == tx_transition::no_owner);
        TEST_CHECK(t.key(101));
        TEST_CHECK(t.owner() == 101);
        TEST_CHECK(t.key(101)); // keyboard auto-repeat / repeated rigctl request
        TEST_CHECK(!t.key(202));
        TEST_CHECK(!t.unkey(202));
        TEST_CHECK(t.current_state() == tx_transition::state::tx);
        TEST_CHECK(t.owner() == 101);
        TEST_CHECK(t.unkey(101));
        TEST_CHECK(t.owner() == tx_transition::no_owner);
        TEST_CHECK(t.unkey(101)); // repeated RX request is idempotent
    }
}

int main()
{
    test_device_identity();
    test_queue();
    test_queue_timed_wait();
    test_queue_wakeup_and_concurrency();
    test_transitions();
    std::cout << "tx foundation tests: PASS\n";
    return 0;
}
