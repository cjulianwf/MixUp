#ifndef FS_SHARED_INPUT_H
#define FS_SHARED_INPUT_H

#include "QRetroInputBackend.h"

#include <QMutex>

class QRetroInputJoypad;

/**
 * After derailleur's QRetroInputBackendShared: every game's core uses one of
 * these, all reading the same physical controllers through one hardware
 * backend. So controller 1 is Player 1 in every game, instead of each game
 * working out its own controller order.
 *
 * poll() polls the hardware backend into the shared pads, then copies them into
 * this core's pads. Device queries (names, assignment, rumble, sensors) go to
 * the hardware backend.
 */
class FsSharedInput : public QRetroInputBackend
{
  Q_OBJECT

public:
  FsSharedInput(QRetroInputBackend *device, QRetroInputJoypad *devicePads, unsigned devicePorts,
    QMutex *lock, QObject *parent = nullptr);

  void init(QRetroInputJoypad *joypads, unsigned maxUsers) override;
  void poll() override;

  QString deviceName(unsigned port) const override;
  QVector<QRetroGamepadInfo> connectedGamepads() const override;
  bool assignGamepad(unsigned port, unsigned deviceId) override;
  unsigned assignedDeviceId(unsigned port) const override;
  bool setRumble(unsigned port, retro_rumble_effect effect, uint16_t strength) override;
  bool setSensorState(unsigned port, retro_sensor_action action, unsigned rate) override;
  float getSensorInput(unsigned port, unsigned id) override;
  bool sensorActive(unsigned port, unsigned id) override;

private:
  QRetroInputBackend *m_device = nullptr;
  QRetroInputJoypad *m_devicePads = nullptr;
  unsigned m_devicePorts = 0;
  QMutex *m_lock = nullptr;
  QRetroInputJoypad *m_joypads = nullptr;
  unsigned m_maxUsers = 0;
};

#endif
