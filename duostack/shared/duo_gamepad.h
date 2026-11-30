#pragma once

#include <QObject>
#include <QSocketNotifier>
#include <QTimer>
#include <QVector>

#include <cstdint>

namespace duoshared {

class DuoGamepad : public QObject {
    Q_OBJECT
public:
    enum class Button {
        South,
        East,
        West,
        North,
        L1,
        R1,
        L2,
        R2,
        Select,
        Start,
        DpadUp,
        DpadDown,
        DpadLeft,
        DpadRight,
    };

    explicit DuoGamepad(QObject *parent = nullptr);
    ~DuoGamepad() override;

    bool isConnected() const { return m_fd >= 0; }
    float leftX() const { return m_lx; }
    float leftY() const { return m_ly; }
    float rightX() const { return m_rx; }
    float rightY() const { return m_ry; }
    int dpadX() const { return m_dpadX; }
    int dpadY() const { return m_dpadY; }

Q_SIGNALS:
    void axesUpdated(float lx, float ly, float rx, float ry, float l2, float r2);
    void dpadChanged(int dx, int dy);
    void buttonPressed(duoshared::DuoGamepad::Button btn);
    void buttonReleased(duoshared::DuoGamepad::Button btn);
    void connectionChanged(bool connected);

private Q_SLOTS:
    void onReadyRead();
    void scanDevice();

private:
    int m_fd = -1;
    QString m_devicePath;
    QSocketNotifier *m_notifier = nullptr;
    QTimer *m_scanTimer = nullptr;

    float m_lx = 0.0f;
    float m_ly = 0.0f;
    float m_rx = 0.0f;
    float m_ry = 0.0f;
    float m_l2 = 0.0f;
    float m_r2 = 0.0f;
    bool m_l2Active = false;
    bool m_r2Active = false;
    int m_dpadX = 0;
    int m_dpadY = 0;
    bool m_receivedNonInitEvent = false;
    bool m_hasAxisMap = false;
    bool m_hasBtnMap = false;
    QVector<uint8_t> m_axisMap;
    QVector<uint16_t> m_btnMap;

    void closeDevice();
};

} // namespace duoshared
