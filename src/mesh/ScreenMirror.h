#pragma once

#include "NodeDB.h"
#include "configuration.h"

#ifdef MUI_BT_READONLY

#include "ScreenMirrorCore.h"
#include "concurrency/Lock.h"

/**
 * The on-board screen's own view of the traffic while the phone owns Bluetooth. The screen reads copies from
 * here and never touches the phone's queues.
 */
class ScreenMirror
{
  public:
    /// Lives in PSRAM. Has to cover the time the screen is busy reading its message history.
    static constexpr size_t RING_SIZE = 128;

    /// Bluetooth mode: the same condition the screen UI uses to turn read-only
    static bool modeEnabled()
    {
        return config.bluetooth.enabled && !(config.network.wifi_enabled && config.network.wifi_ssid[0]);
    }

    /// Creates screenMirror if in Bluetooth mode. The choice then holds until reboot.
    static void createIfEnabled();

    ~ScreenMirror();

    void noteScreenRequest(uint32_t id);
    /// Forgets a colliding screen id
    void notePhoneRequest(uint32_t id);
    /// True for a screen request or the reply to one: neither may use the phone's QueueStatus queue
    bool suppressesStatus(const meshtastic_MeshPacket &p);
    /// Copies the packet for the screen when its route includes the screen
    MirrorRoute offer(const meshtastic_MeshPacket &p);
    /// A message the phone sent, shown on the screen as coming from this node
    void offerSentText(const meshtastic_MeshPacket &p);
    bool pop(meshtastic_MeshPacket &out);
    void markChannelsChanged();
    bool takeChannelsChanged();

  private:
    ScreenMirror();
    void push(const meshtastic_MeshPacket &p);

    // The codec2 task also calls MeshService::sendToMesh
    concurrency::Lock lock;
    meshtastic_MeshPacket *storage = nullptr;
    MirrorRing<meshtastic_MeshPacket> ring;
    PendingRequests pending;
    bool channelsChanged = false;
};

extern ScreenMirror *screenMirror;

#endif

/// False keeps the device from putting itself to sleep, which would shut Bluetooth down
inline bool automaticSleepAllowed()
{
#ifdef MUI_BT_READONLY
    // Turning Bluetooth off changes the config seconds before the reboot; screenMirror lasts until then
    if (screenMirror || ScreenMirror::modeEnabled())
        return false;
#endif
    return config.power.is_power_saving;
}
