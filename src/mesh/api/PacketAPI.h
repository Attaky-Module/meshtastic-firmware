#pragma once

#include "PhoneAPI.h"
#include "comms/PacketServer.h"
#include "concurrency/OSThread.h"

/**
 * A version of the phone API used for inter task communication based on protobuf packets, e.g.
 * between two tasks running on CPU0 and CPU1, respectively.
 *
 */
class PacketAPI : public PhoneAPI, public concurrency::OSThread
{
  public:
    static PacketAPI *create(PacketServer *_server);
    virtual ~PacketAPI(){};
    virtual int32_t runOnce();
    // Check the current underlying physical queue to see if the client is fetching packets
    bool checkIsConnected() override;

  protected:
    explicit PacketAPI(PacketServer *_server);

    void onNowHasData(uint32_t fromRadioNum) override {}
    void onConnectionChanged(bool connected) override {}

  private:
    bool receivePacket(void);
    bool sendPacket(void);
    bool notifyProgrammingMode(void);
    bool sendBluetoothConfig(void);
    bool pushToScreen(void);
#ifdef MUI_BT_READONLY
    static constexpr size_t MAX_SCREEN_BACKLOG = 8;
    bool sendMirrored(void);

    // Next channel to resend after a change; MAX_NUM_CHANNELS when there is nothing to resend
    uint8_t channelCursor = MAX_NUM_CHANNELS;
#endif

    bool isConnected;
    bool programmingMode;
    PacketServer *server;
    uint8_t txBuf[MAX_TO_FROM_RADIO_SIZE] = {0}; // dummy buf to obey PhoneAPI
};

extern PacketAPI *packetAPI;