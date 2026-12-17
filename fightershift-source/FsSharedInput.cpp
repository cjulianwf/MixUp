#include "FsSharedInput.h"

#include "QRetroInput.h"

#include <libretro.h>

/* Same as derailleur's DrInputStore::copyJoypad */
static void fs_copy_joypad(QRetroInputJoypad &dst, QRetroInputJoypad &src)
{
  for (unsigned id = 0; id <= RETRO_DEVICE_ID_JOYPAD_R3; id++)
  {
    dst.setDigitalButton(id, src.digitalButton(id));
    dst.setAnalogButton(id, src.analogButton(id));
  }
  for (unsigned index = 0; index < 2; index++)
  {
    dst.setAnalogStick(
      index, RETRO_DEVICE_ID_ANALOG_X, src.analogStick(index, RETRO_DEVICE_ID_ANALOG_X));
    dst.setAnalogStick(
      index, RETRO_DEVICE_ID_ANALOG_Y, src.analogStick(index, RETRO_DEVICE_ID_ANALOG_Y));
  }
}

FsSharedInput::FsSharedInput(QRetroInputBackend *device, QRetroInputJoypad *devicePads,
  unsigned devicePorts, QMutex *lock, QObject *parent)
  : QRetroInputBackend(parent)
  , m_device(device)
  , m_devicePads(devicePads)
  , m_devicePorts(devicePorts)
  , m_lock(lock)
{
}

void FsSharedInput::init(QRetroInputJoypad *joypads, unsigned maxUsers)
{
  m_joypads = joypads;
  m_maxUsers = maxUsers;
}

void FsSharedInput::poll()
{
  if (!m_device || !m_joypads)
    return;

  QMutexLocker locker(m_lock);
  m_device->poll();
  for (unsigned i = 0; i < m_maxUsers && i < m_devicePorts; i++)
    fs_copy_joypad(m_joypads[i], m_devicePads[i]);
}

/* Device management goes to the one hardware backend */

QString FsSharedInput::deviceName(unsigned port) const
{
  return m_device ? m_device->deviceName(port) : QString();
}

QVector<QRetroGamepadInfo> FsSharedInput::connectedGamepads() const
{
  return m_device ? m_device->connectedGamepads() : QVector<QRetroGamepadInfo>();
}

bool FsSharedInput::assignGamepad(unsigned port, unsigned deviceId)
{
  return m_device && m_device->assignGamepad(port, deviceId);
}

unsigned FsSharedInput::assignedDeviceId(unsigned port) const
{
  return m_device ? m_device->assignedDeviceId(port) : QRETRO_NO_DEVICE;
}

bool FsSharedInput::setRumble(unsigned port, retro_rumble_effect effect, uint16_t strength)
{
  return m_device && m_device->setRumble(port, effect, strength);
}

bool FsSharedInput::setSensorState(unsigned port, retro_sensor_action action, unsigned rate)
{
  return m_device && m_device->setSensorState(port, action, rate);
}

float FsSharedInput::getSensorInput(unsigned port, unsigned id)
{
  return m_device ? m_device->getSensorInput(port, id) : 0.0f;
}

bool FsSharedInput::sensorActive(unsigned port, unsigned id)
{
  return m_device && m_device->sensorActive(port, id);
}
