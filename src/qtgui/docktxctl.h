/* -*- c++ -*- */
/*
 * Gqrx SDR: Software defined radio receiver powered by GNU Radio and Qt
 *           https://gqrx.dk/
 */
#ifndef DOCKTXCTL_H
#define DOCKTXCTL_H

#include <QDockWidget>
#include <QSettings>
#include <QString>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSlider;

class DockTxCtl : public QDockWidget
{
    Q_OBJECT

public:
    explicit DockTxCtl(QWidget *parent = nullptr);

    void readSettings(QSettings *settings);
    void saveSettings(QSettings *settings) const;

    bool txEnabled() const;
    void setTxEnabled(bool enabled);
    int mode() const;
    static int txModeForRxDemod(int rx_mode);
    double micGain() const;
    double txGain() const;
    QString audioDevice() const;

    void setCapability(bool supported, const QString &reason);
    void setBusy(bool busy);
    void setActive(bool active);
    void setStatus(const QString &status);

signals:
    void pttRequested(bool keyed);
    void enabledChanged(bool enabled);
    void micGainChanged(double value);

public slots:
    void togglePtt();
    void setMicGain(double value);

private:
    void refreshControls();

    bool d_supported;
    bool d_busy;
    bool d_active;
    QString d_capability_reason;

    QCheckBox *d_enabled;
    QComboBox *d_mode;
    QSlider *d_mic_gain;
    QSlider *d_tx_gain;
    QLineEdit *d_audio_device;
    QPushButton *d_ptt;
    QLabel *d_status;
};

#endif // DOCKTXCTL_H
