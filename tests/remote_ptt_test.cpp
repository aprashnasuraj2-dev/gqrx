#include "applications/gqrx/remote_control.h"
#include "test_check.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QHostAddress>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>

#include <functional>
#include <string>

namespace
{

bool spin_until(const std::function<bool()> &predicate, int timeout_ms = 2000)
{
    QElapsedTimer timer;
    timer.start();
    while (!predicate() && timer.elapsed() < timeout_ms)
    {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        QThread::msleep(1);
    }
    QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    return predicate();
}

quint16 reserve_port()
{
    QTcpServer probe;
    TEST_CHECK(probe.listen(QHostAddress::LocalHost, 0));
    const quint16 port = probe.serverPort();
    probe.close();
    return port;
}

void connect_client(QTcpSocket &socket, quint16 port)
{
    socket.connectToHost(QHostAddress::LocalHost, port);
    TEST_CHECK(spin_until([&]() {
        return socket.state() == QAbstractSocket::ConnectedState;
    }));
}

QByteArray send_and_read(QTcpSocket &socket,
                         const QByteArray &command,
                         int timeout_ms = 2000)
{
    TEST_CHECK(socket.write(command) == command.size());
    TEST_CHECK(socket.flush());
    TEST_CHECK(spin_until([&]() {
        return socket.bytesAvailable() > 0;
    }, timeout_ms));
    return socket.readAll();
}

void test_deferred_owner_aware_ptt()
{
    RemoteControl remote;
    const quint16 port = reserve_port();
    remote.setPort(port);
    remote.setHosts(QStringList() << "127.0.0.1");
    remote.setTxAvailable(true);
    remote.start_server();

    struct request_state {
        bool seen = false;
        bool keyed = false;
        quint64 request_id = 0U;
        quint64 owner_id = 0U;
    } request;

    quint64 disconnected_owner = 0U;
    double changed_mic_gain = -1.0;
    double changed_rf_power = -1.0;

    QObject::connect(
        &remote,
        &RemoteControl::pttRequested,
        [&](bool keyed, quint64 request_id, quint64 owner_id) {
            request.seen = true;
            request.keyed = keyed;
            request.request_id = request_id;
            request.owner_id = owner_id;
        });
    QObject::connect(
        &remote,
        &RemoteControl::pttOwnerDisconnected,
        [&](quint64 owner_id) {
            disconnected_owner = owner_id;
        });
    QObject::connect(
        &remote,
        &RemoteControl::txMicGainChanged,
        [&](double value) {
            changed_mic_gain = value;
        });
    QObject::connect(
        &remote,
        &RemoteControl::txRfPowerChanged,
        [&](double value) {
            changed_rf_power = value;
        });

    QTcpSocket first;
    QTcpSocket second;
    connect_client(first, port);
    connect_client(second, port);

    // Hamlib RFPOWER and MICGAIN are normalized [0,1] controls. They are
    // writable only while the TX runtime is idle.
    remote.setTxLevels(0.5, 0.25);
    TEST_CHECK(send_and_read(first, "l RFPOWER\n") == QByteArray("0.250\n"));
    TEST_CHECK(send_and_read(first, "l MICGAIN\n") == QByteArray("0.500\n"));
    TEST_CHECK(send_and_read(first, "L RFPOWER 0.700\n") ==
               QByteArray("RPRT 0\n"));
    TEST_CHECK(changed_rf_power == 0.7);
    TEST_CHECK(send_and_read(first, "L MICGAIN 0.600\n") ==
               QByteArray("RPRT 0\n"));
    TEST_CHECK(changed_mic_gain == 0.6);
    TEST_CHECK(send_and_read(first, "L RFPOWER 1.100\n") ==
               QByteArray("RPRT 1\n"));
    TEST_CHECK(send_and_read(first, "L MICGAIN -0.1\n") ==
               QByteArray("RPRT 1\n"));

    // A key request is deferred until the hardware transition reports back.
    TEST_CHECK(first.write("T 1\n") == 4);
    TEST_CHECK(first.flush());
    TEST_CHECK(spin_until([&]() { return request.seen; }));
    TEST_CHECK(request.keyed);
    TEST_CHECK(request.request_id != 0U);
    TEST_CHECK(request.owner_id >= 100U);

    for (int i = 0; i < 20; ++i)
    {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        QThread::msleep(1);
    }
    TEST_CHECK(first.bytesAvailable() == 0);

    const quint64 first_owner = request.owner_id;
    const quint64 key_request = request.request_id;
    remote.completePtt(key_request, true, true, QString());
    TEST_CHECK(spin_until([&]() { return first.bytesAvailable() > 0; }));
    TEST_CHECK(first.readAll() == QByteArray("RPRT 0\n"));
    TEST_CHECK(send_and_read(first, "t\n") == QByteArray("1\n"));
    TEST_CHECK(send_and_read(first, "L RFPOWER 0.400\n") ==
               QByteArray("RPRT 1\n"));
    TEST_CHECK(send_and_read(first, "L MICGAIN 0.400\n") ==
               QByteArray("RPRT 1\n"));
    TEST_CHECK(send_and_read(first, "l RFPOWER\n") == QByteArray("0.700\n"));
    TEST_CHECK(send_and_read(first, "l MICGAIN\n") == QByteArray("0.600\n"));

    // A different client cannot release another client's TX epoch.
    request = request_state();
    TEST_CHECK(send_and_read(second, "T 0\n") == QByteArray("RPRT 1\n"));
    TEST_CHECK(!request.seen);

    // The owning client can release using the Hamlib function form.
    request = request_state();
    TEST_CHECK(first.write("U PTT 0\n") == 8);
    TEST_CHECK(first.flush());
    TEST_CHECK(spin_until([&]() { return request.seen; }));
    TEST_CHECK(!request.keyed);
    TEST_CHECK(request.owner_id == first_owner);
    TEST_CHECK(first.bytesAvailable() == 0);
    remote.completePtt(request.request_id, true, false, QString());
    TEST_CHECK(spin_until([&]() { return first.bytesAvailable() > 0; }));
    TEST_CHECK(first.readAll() == QByteArray("RPRT 0\n"));
    TEST_CHECK(send_and_read(first, "\\get_ptt\n") == QByteArray("0\n"));

    // During receiver ownership suspension only PTT and connection close are
    // accepted; ordinary tuning cannot race the worker-owned handoff.
    remote.setTxSuspended(true);
    TEST_CHECK(send_and_read(first, "F 145100000\n") == QByteArray("RPRT 1\n"));
    TEST_CHECK(send_and_read(first, "t\n") == QByteArray("0\n"));
    remote.setTxSuspended(false);

    // Key again, then prove disconnect reports the owning identity.
    request = request_state();
    TEST_CHECK(first.write("T 1\n") == 4);
    TEST_CHECK(first.flush());
    TEST_CHECK(spin_until([&]() { return request.seen; }));
    TEST_CHECK(request.owner_id == first_owner);
    remote.completePtt(request.request_id, true, true, QString());
    TEST_CHECK(spin_until([&]() { return first.bytesAvailable() > 0; }));
    TEST_CHECK(first.readAll() == QByteArray("RPRT 0\n"));

    first.disconnectFromHost();
    TEST_CHECK(spin_until([&]() {
        return disconnected_owner == first_owner;
    }));

    second.disconnectFromHost();
    spin_until([&]() {
        return second.state() == QAbstractSocket::UnconnectedState;
    });

    // The rigctl q command must synchronously publish PTT-owner loss.
    remote.setTxState(false, false, 0U);
    disconnected_owner = 0U;
    QTcpSocket third;
    connect_client(third, port);
    request = request_state();
    TEST_CHECK(third.write("T 1\n") == 4);
    TEST_CHECK(third.flush());
    TEST_CHECK(spin_until([&]() { return request.seen; }));
    const quint64 third_owner = request.owner_id;
    remote.completePtt(request.request_id, true, true, QString());
    TEST_CHECK(spin_until([&]() { return third.bytesAvailable() > 0; }));
    TEST_CHECK(third.readAll() == QByteArray("RPRT 0\n"));
    TEST_CHECK(third.write("q\n") == 2);
    TEST_CHECK(third.flush());
    TEST_CHECK(spin_until([&]() {
        return disconnected_owner == third_owner;
    }));

    // Server shutdown must provide the same explicit owner-loss signal.
    remote.setTxState(false, false, 0U);
    disconnected_owner = 0U;
    QTcpSocket fourth;
    connect_client(fourth, port);
    request = request_state();
    TEST_CHECK(fourth.write("T 1\n") == 4);
    TEST_CHECK(fourth.flush());
    TEST_CHECK(spin_until([&]() { return request.seen; }));
    const quint64 fourth_owner = request.owner_id;
    remote.completePtt(request.request_id, true, true, QString());
    TEST_CHECK(spin_until([&]() { return fourth.bytesAvailable() > 0; }));
    TEST_CHECK(fourth.readAll() == QByteArray("RPRT 0\n"));
    remote.stop_server();
    TEST_CHECK(spin_until([&]() {
        return disconnected_owner == fourth_owner;
    }));
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    test_deferred_owner_aware_ptt();
    return 0;
}
