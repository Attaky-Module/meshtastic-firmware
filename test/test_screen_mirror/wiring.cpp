// Drives the mirror wiring through the real MeshService, Router, modules, PhoneAPI and PacketAPI.
// comms/ and util/ next to this file are unmodified copies of the Device UI packet queue classes.

#include "MeshTypes.h"
#include "TestUtil.h"
#include <unity.h>

#include "SPILock.h"
#include "airtime.h"
#include "main.h"
#include "mesh/Channels.h"
#include "mesh/MeshService.h"
#include "mesh/NodeDB.h"
#include "mesh/PhoneAPI.h"
#include "mesh/RadioInterface.h"
#include "mesh/ReliableRouter.h"
#include "mesh/ScreenMirror.h"
#include "mesh/mesh-pb-constants.h"
#include "modules/AdminModule.h"
#include "modules/PositionModule.h"
#include "modules/RoutingModule.h"

#include "util/SharedQueue.h"

// The native test build has no PacketAPI of its own
#define USE_PACKET_API
#include "mesh/api/PacketAPI.cpp"

#include <string.h>
#include <string>
#include <vector>

extern SharedQueue *sharedQueue;

namespace
{
constexpr uint32_t OTHER_NODE = 0x55667788;
constexpr uint32_t SCREEN_NONCE = 1111; // PacketAPI does not echo it back
constexpr uint32_t PHONE_NONCE = 2222;

class FakeRadio : public RadioInterface
{
  public:
    ~FakeRadio()
    {
        for (auto p : queued)
            packetPool.release(p);
    }
    // Keeps the packet, as a real TX queue does: MeshService still reads it after sending
    ErrorCode send(meshtastic_MeshPacket *p) override
    {
        queued.push_back(p);
        return ERRNO_OK;
    }
    meshtastic_QueueStatus getQueueStatus() override
    {
        meshtastic_QueueStatus qs = meshtastic_QueueStatus_init_zero;
        qs.free = qs.maxlen = 16;
        return qs;
    }
    uint32_t getPacketTime(uint32_t, bool) override { return 10; }

  private:
    std::vector<meshtastic_MeshPacket *> queued;
};

class TestRouter : public ReliableRouter
{
  public:
    TestRouter() { addInterface(std::unique_ptr<RadioInterface>(new FakeRadio())); }
    ~TestRouter()
    {
        delete cryptLock;
        cryptLock = nullptr;
    }
    using ReliableRouter::runOnce;
};

class TestPhone : public PhoneAPI
{
  public:
    TestPhone() { api_type = TYPE_BLE; }
    bool checkIsConnected() override { return true; }

    void send(const meshtastic_ToRadio &msg)
    {
        uint8_t buf[meshtastic_ToRadio_size];
        size_t len = pb_encode_to_bytes(buf, sizeof(buf), &meshtastic_ToRadio_msg, &msg);
        handleToRadio(buf, len);
    }

    bool receive(meshtastic_FromRadio &out)
    {
        uint8_t buf[meshtastic_FromRadio_size];
        size_t len = getFromRadio(buf);
        if (len == 0)
            return false;
        memset(&out, 0, sizeof(out));
        TEST_ASSERT_TRUE(pb_decode_from_bytes(buf, len, &meshtastic_FromRadio_msg, &out));
        return true;
    }
};

class TestPacketAPI : public PacketAPI
{
  public:
    explicit TestPacketAPI(PacketServer *s) : PacketAPI(s) {}
};

// Counts the "new data" notifications the phone transports get
struct FromNumProbe : public Observer<uint32_t> {
    int count = 0;
    int onNotify(uint32_t) override
    {
        count++;
        return 0;
    }
};

TestRouter *testRouter;
PacketServer *server;
TestPacketAPI *screenApi;
TestPhone *phone;
uint32_t nextRemoteId = 1000;

void startWorld(bool bluetooth, bool wifi = false)
{
    config.bluetooth.enabled = bluetooth;
    config.network.wifi_enabled = wifi;
    strcpy(config.network.wifi_ssid, wifi ? "somewhere" : "");
    config.power.is_power_saving = false;
    config.device.role = meshtastic_Config_DeviceConfig_Role_CLIENT;

    service = new MeshService();
    router = testRouter = new TestRouter();
    server = PacketServer::init();
    screenApi = new TestPacketAPI(server);
    phone = new TestPhone();
}

void runRouter()
{
    testRouter->runOnce();
}

meshtastic_ToRadio wantConfig(uint32_t nonce)
{
    meshtastic_ToRadio msg = meshtastic_ToRadio_init_zero;
    msg.which_payload_variant = meshtastic_ToRadio_want_config_id_tag;
    msg.want_config_id = nonce;
    return msg;
}

meshtastic_ToRadio toRadio(const meshtastic_MeshPacket &p)
{
    meshtastic_ToRadio msg = meshtastic_ToRadio_init_zero;
    msg.which_payload_variant = meshtastic_ToRadio_packet_tag;
    msg.packet = p;
    return msg;
}

meshtastic_MeshPacket textPacket(uint32_t to, const char *text)
{
    meshtastic_MeshPacket p = meshtastic_MeshPacket_init_zero;
    p.to = to;
    p.which_payload_variant = meshtastic_MeshPacket_decoded_tag;
    p.decoded.portnum = meshtastic_PortNum_TEXT_MESSAGE_APP;
    p.decoded.payload.size = strlen(text);
    memcpy(p.decoded.payload.bytes, text, p.decoded.payload.size);
    return p;
}

meshtastic_MeshPacket adminPacket(uint32_t id, const meshtastic_AdminMessage &admin, bool wantResponse)
{
    meshtastic_MeshPacket p = meshtastic_MeshPacket_init_zero;
    p.id = id;
    p.to = nodeDB->getNodeNum();
    p.want_ack = true; // as the screen UI sends it
    p.which_payload_variant = meshtastic_MeshPacket_decoded_tag;
    p.decoded.portnum = meshtastic_PortNum_ADMIN_APP;
    p.decoded.want_response = wantResponse;
    p.decoded.payload.size =
        pb_encode_to_bytes(p.decoded.payload.bytes, sizeof(p.decoded.payload.bytes), &meshtastic_AdminMessage_msg, &admin);
    return p;
}

meshtastic_MeshPacket getDeviceConfig(uint32_t id)
{
    meshtastic_AdminMessage admin = meshtastic_AdminMessage_init_zero;
    admin.which_payload_variant = meshtastic_AdminMessage_get_config_request_tag;
    admin.get_config_request = meshtastic_AdminMessage_ConfigType_DEVICE_CONFIG;
    return adminPacket(id, admin, true);
}

void screenSend(const meshtastic_ToRadio &msg)
{
    sharedQueue->clientSend(DataPacket<meshtastic_ToRadio>(1, msg));
    screenApi->runOnce();
}

std::vector<meshtastic_FromRadio> screenDrain()
{
    std::vector<meshtastic_FromRadio> out;
    while (auto p = sharedQueue->clientReceive())
        out.push_back(static_cast<DataPacket<meshtastic_FromRadio> *>(p.get())->getData());
    return out;
}

std::vector<meshtastic_FromRadio> screenReceive(int rounds = 60)
{
    std::vector<meshtastic_FromRadio> out;
    for (int i = 0; i < rounds; i++) {
        screenApi->runOnce();
        for (auto &msg : screenDrain())
            out.push_back(msg);
    }
    return out;
}

std::vector<meshtastic_MeshPacket> packetsIn(const std::vector<meshtastic_FromRadio> &messages)
{
    std::vector<meshtastic_MeshPacket> out;
    for (auto &msg : messages) {
        if (msg.which_payload_variant == meshtastic_FromRadio_packet_tag)
            out.push_back(msg.packet);
    }
    return out;
}

size_t countOf(const std::vector<meshtastic_FromRadio> &messages, pb_size_t variant)
{
    size_t n = 0;
    for (auto &msg : messages)
        n += msg.which_payload_variant == variant;
    return n;
}

void syncScreen()
{
    screenSend(wantConfig(SCREEN_NONCE));
    screenReceive(200);
    TEST_ASSERT_TRUE(screenApi->isSendingPackets());
}

std::vector<meshtastic_MeshPacket> phoneQueue()
{
    std::vector<meshtastic_MeshPacket> out;
    while (meshtastic_MeshPacket *p = service->getForPhone()) {
        out.push_back(*p);
        service->releaseToPool(p);
    }
    return out;
}

std::vector<meshtastic_QueueStatus> phoneStatusQueue()
{
    std::vector<meshtastic_QueueStatus> out;
    while (meshtastic_QueueStatus *qs = service->getQueueStatusForPhone()) {
        out.push_back(*qs);
        service->releaseQueueStatusToPool(qs);
    }
    return out;
}

void receiveFromMesh(const char *text)
{
    meshtastic_MeshPacket p = textPacket(NODENUM_BROADCAST, text);
    p.from = OTHER_NODE;
    p.id = nextRemoteId++;
    router->enqueueReceivedMessage(packetPool.allocCopy(p));
    runRouter();
}

void assertText(const char *expected, const meshtastic_MeshPacket &p)
{
    TEST_ASSERT_EQUAL_INT(meshtastic_MeshPacket_decoded_tag, p.which_payload_variant);
    TEST_ASSERT_EQUAL_INT(meshtastic_PortNum_TEXT_MESSAGE_APP, p.decoded.portnum);
    TEST_ASSERT_EQUAL_UINT(strlen(expected), p.decoded.payload.size);
    TEST_ASSERT_EQUAL_MEMORY(expected, p.decoded.payload.bytes, p.decoded.payload.size);
}

void setChannelFromPhone(const char *name)
{
    meshtastic_AdminMessage admin = meshtastic_AdminMessage_init_zero;
    admin.which_payload_variant = meshtastic_AdminMessage_set_channel_tag;
    admin.set_channel.index = 1;
    admin.set_channel.role = meshtastic_Channel_Role_SECONDARY;
    admin.set_channel.has_settings = true;
    strcpy(admin.set_channel.settings.name, name);
    admin.set_channel.settings.psk.size = 1;
    admin.set_channel.settings.psk.bytes[0] = 1;
    phone->send(toRadio(adminPacket(4242, admin, false)));
    runRouter();
}

// --- MeshService ---

void test_received_text_goes_to_phone_and_screen()
{
    startWorld(true);
    TEST_ASSERT_NOT_NULL(screenMirror);
    syncScreen();

    receiveFromMesh("hello");

    auto forPhone = phoneQueue();
    TEST_ASSERT_EQUAL_UINT(1, forPhone.size());
    assertText("hello", forPhone[0]);
    auto forScreen = packetsIn(screenReceive());
    TEST_ASSERT_EQUAL_UINT(1, forScreen.size());
    assertText("hello", forScreen[0]);
}

void test_screen_request_and_reply_stay_off_the_phone_queues()
{
    startWorld(true);
    syncScreen();
    FromNumProbe probe;
    probe.observe(&service->fromNumChanged);
    service->loop();
    service->loop();
    phoneStatusQueue(); // loop() reports a free TX queue once after boot
    probe.count = 0;

    screenSend(toRadio(getDeviceConfig(0)));
    runRouter();
    service->loop();

    TEST_ASSERT_EQUAL_UINT(0, phoneQueue().size());
    TEST_ASSERT_EQUAL_UINT(0, phoneStatusQueue().size());
    TEST_ASSERT_EQUAL_INT(0, probe.count);
    // Only the response: a local reply that asked for an ack would add a ROUTING packet about its own id
    auto forScreen = packetsIn(screenReceive());
    TEST_ASSERT_EQUAL_UINT(1, forScreen.size());
    TEST_ASSERT_EQUAL_INT(meshtastic_PortNum_ADMIN_APP, forScreen[0].decoded.portnum);
    TEST_ASSERT_NOT_EQUAL(0, forScreen[0].decoded.request_id);
    TEST_ASSERT_FALSE(forScreen[0].want_ack);
    TEST_ASSERT_EQUAL_UINT(0, phoneQueue().size());
}

void test_routing_ack_for_the_screen_stays_off_the_phone_queues()
{
    startWorld(true);
    syncScreen();
    meshtastic_AdminMessage admin = meshtastic_AdminMessage_init_zero;
    admin.which_payload_variant = meshtastic_AdminMessage_store_ui_config_tag;

    // Answered with a ROUTING packet, as there is nothing else to return
    screenSend(toRadio(adminPacket(31, admin, true)));
    runRouter();

    TEST_ASSERT_EQUAL_UINT(0, phoneQueue().size());
    TEST_ASSERT_EQUAL_UINT(0, phoneStatusQueue().size());
    auto forScreen = packetsIn(screenReceive());
    TEST_ASSERT_EQUAL_UINT(1, forScreen.size());
    TEST_ASSERT_EQUAL_INT(meshtastic_PortNum_ROUTING_APP, forScreen[0].decoded.portnum);
    TEST_ASSERT_NOT_EQUAL(0, forScreen[0].decoded.request_id);
}

void assertConfigReply(pb_size_t variant, const meshtastic_MeshPacket &p)
{
    meshtastic_AdminMessage admin = meshtastic_AdminMessage_init_zero;
    TEST_ASSERT_EQUAL_INT(meshtastic_PortNum_ADMIN_APP, p.decoded.portnum);
    TEST_ASSERT_TRUE(pb_decode_from_bytes(p.decoded.payload.bytes, p.decoded.payload.size, &meshtastic_AdminMessage_msg, &admin));
    TEST_ASSERT_EQUAL_INT(meshtastic_AdminMessage_get_config_response_tag, admin.which_payload_variant);
    TEST_ASSERT_EQUAL_INT(variant, admin.get_config_response.which_payload_variant);
}

// Both ask for something else under the same id, before the router has handled either
void sameIdFromBoth(bool phoneFirst)
{
    startWorld(true);
    syncScreen();
    meshtastic_AdminMessage admin = meshtastic_AdminMessage_init_zero;
    admin.which_payload_variant = meshtastic_AdminMessage_get_config_request_tag;
    admin.get_config_request = meshtastic_AdminMessage_ConfigType_LORA_CONFIG;
    auto fromPhone = toRadio(adminPacket(777, admin, true));

    if (phoneFirst)
        phone->send(fromPhone);
    screenSend(toRadio(getDeviceConfig(777)));
    if (!phoneFirst)
        phone->send(fromPhone);
    auto statuses = phoneStatusQueue();
    TEST_ASSERT_EQUAL_UINT(1, statuses.size());
    TEST_ASSERT_EQUAL_UINT32(777, statuses[0].mesh_packet_id);
    runRouter();

    auto replies = phoneQueue();
    TEST_ASSERT_EQUAL_UINT(1, replies.size());
    TEST_ASSERT_EQUAL_UINT32(777, replies[0].decoded.request_id);
    assertConfigReply(meshtastic_Config_lora_tag, replies[0]);
    auto forScreen = packetsIn(screenReceive());
    TEST_ASSERT_EQUAL_UINT(1, forScreen.size());
    assertConfigReply(meshtastic_Config_device_tag, forScreen[0]);
}

void test_same_id_from_phone_then_screen()
{
    sameIdFromBoth(true);
}

void test_same_id_from_screen_then_phone()
{
    sameIdFromBoth(false);
}

void test_phone_text_reaches_the_screen_from_this_node()
{
    startWorld(true);
    syncScreen();

    phone->send(toRadio(textPacket(OTHER_NODE, "from the phone")));
    runRouter();

    auto forScreen = packetsIn(screenReceive());
    TEST_ASSERT_EQUAL_UINT(1, forScreen.size());
    assertText("from the phone", forScreen[0]);
    TEST_ASSERT_EQUAL_UINT32(nodeDB->getNodeNum(), forScreen[0].from);
    TEST_ASSERT_EQUAL_UINT32(OTHER_NODE, forScreen[0].to);
    TEST_ASSERT_NOT_EQUAL(0, forScreen[0].rx_time);
    TEST_ASSERT_EQUAL_UINT(1, phoneStatusQueue().size());
}

void test_channel_change_is_resent_to_the_screen()
{
    startWorld(true);
    syncScreen();

    setChannelFromPhone("mirrored");

    auto messages = screenReceive();
    TEST_ASSERT_EQUAL_UINT(MAX_NUM_CHANNELS, countOf(messages, meshtastic_FromRadio_channel_tag));
    TEST_ASSERT_EQUAL_STRING("mirrored", messages[1].channel.settings.name);
}

// With no mirror the screen and the phone share the queues, as they always have
void test_without_mirror_the_queues_behave_as_before()
{
    startWorld(false);
    TEST_ASSERT_NULL(screenMirror);

    receiveFromMesh("hello");
    TEST_ASSERT_EQUAL_UINT(1, phoneQueue().size());

    screenSend(toRadio(getDeviceConfig(0)));
    TEST_ASSERT_EQUAL_UINT(1, phoneStatusQueue().size());
    runRouter();
    auto replies = phoneQueue();
    TEST_ASSERT_EQUAL_UINT(1, replies.size());
    TEST_ASSERT_EQUAL_INT(meshtastic_PortNum_ADMIN_APP, replies[0].decoded.portnum);
    TEST_ASSERT_EQUAL_UINT(1, phoneStatusQueue().size());

    phone->send(toRadio(textPacket(OTHER_NODE, "from the phone")));
    runRouter();
    TEST_ASSERT_EQUAL_UINT(0, phoneQueue().size());
}

void test_automatic_sleep_combinations()
{
    for (bool saving : {false, true}) {
        for (bool bluetooth : {false, true}) {
            config.power.is_power_saving = saving;
            config.bluetooth.enabled = bluetooth;
            config.network.wifi_enabled = false;
            TEST_ASSERT_EQUAL(saving && !bluetooth, automaticSleepAllowed());
        }
    }
    // Wi-Fi takes the radio, so this is not Bluetooth mode
    config.power.is_power_saving = config.bluetooth.enabled = config.network.wifi_enabled = true;
    strcpy(config.network.wifi_ssid, "somewhere");
    TEST_ASSERT_TRUE(automaticSleepAllowed());
}

bool trackerAnnouncesSleep(bool bluetooth)
{
    startWorld(bluetooth);
    config.device.role = meshtastic_Config_DeviceConfig_Role_TRACKER;
    config.power.is_power_saving = true;
    config.position.fixed_position = true;
    meshtastic_Position pos = meshtastic_Position_init_zero;
    pos.has_latitude_i = pos.has_longitude_i = true;
    pos.latitude_i = 500000000;
    pos.longitude_i = 100000000;
    nodeDB->setLocalPosition(pos);
    nodeDB->updatePosition(nodeDB->getNodeNum(), pos, RX_SRC_LOCAL);

    positionModule->sendOurPosition(NODENUM_BROADCAST, false, 0);
    runRouter();

    bool announced = false;
    while (meshtastic_ClientNotification *n = service->getClientNotificationForPhone()) {
        announced |= strstr(n->message, "sleeping") != nullptr;
        service->releaseClientNotificationToPool(n);
    }
    config.position.fixed_position = false;
    return announced;
}

void test_tracker_does_not_schedule_sleep_in_bluetooth_mode()
{
    TEST_ASSERT_FALSE(trackerAnnouncesSleep(true));
}

void test_tracker_still_schedules_sleep_without_bluetooth()
{
    TEST_ASSERT_TRUE(trackerAnnouncesSleep(false));
}

void test_no_sleep_between_turning_bluetooth_off_and_the_reboot()
{
    startWorld(true);
    config.power.is_power_saving = true;
    config.bluetooth.enabled = false;
    TEST_ASSERT_FALSE(automaticSleepAllowed());
}

// --- PacketAPI next to the phone ---

void test_screen_and_phone_sync_side_by_side()
{
    startWorld(true);
    phone->send(wantConfig(PHONE_NONCE));
    TEST_ASSERT_TRUE(pauseBluetoothLogging);
    screenSend(wantConfig(SCREEN_NONCE));

    std::vector<meshtastic_FromRadio> forScreen, forPhone;
    meshtastic_FromRadio msg;
    for (int i = 0; i < 200; i++) {
        screenApi->runOnce();
        for (auto &m : screenDrain())
            forScreen.push_back(m);
        if (!phone->isSendingPackets() && phone->receive(msg))
            forPhone.push_back(msg);
        if (!phone->isSendingPackets())
            TEST_ASSERT_TRUE(pauseBluetoothLogging);
    }

    TEST_ASSERT_TRUE(phone->isSendingPackets());
    TEST_ASSERT_TRUE(screenApi->isSendingPackets());
    TEST_ASSERT_EQUAL_INT(meshtastic_FromRadio_config_complete_id_tag, forScreen.back().which_payload_variant);
    TEST_ASSERT_EQUAL_UINT32(PHONE_NONCE, forPhone.back().config_complete_id);
    for (pb_size_t variant : {meshtastic_FromRadio_my_info_tag, meshtastic_FromRadio_metadata_tag,
                              meshtastic_FromRadio_channel_tag, meshtastic_FromRadio_moduleConfig_tag}) {
        TEST_ASSERT_NOT_EQUAL(0, countOf(forPhone, variant));
        TEST_ASSERT_EQUAL_UINT(countOf(forPhone, variant), countOf(forScreen, variant));
    }
    // The screen also got the early bluetooth config
    TEST_ASSERT_EQUAL_UINT(countOf(forPhone, meshtastic_FromRadio_config_tag) + 1,
                           countOf(forScreen, meshtastic_FromRadio_config_tag));

    meshtastic_ToRadio heartbeat = meshtastic_ToRadio_init_zero;
    heartbeat.which_payload_variant = meshtastic_ToRadio_heartbeat_tag;
    phone->send(heartbeat);
    screenApi->runOnce();
    TEST_ASSERT_EQUAL_UINT(0, screenDrain().size());
    TEST_ASSERT_TRUE(phone->receive(msg));
    TEST_ASSERT_EQUAL_INT(meshtastic_FromRadio_queueStatus_tag, msg.which_payload_variant);
}

void assertSync(bool bluetooth, bool wifi, bool expectEarlyConfig)
{
    startWorld(bluetooth, wifi);
    screenSend(wantConfig(SCREEN_NONCE));
    auto messages = screenReceive(200);

    TEST_ASSERT_NOT_EQUAL(0, messages.size());
    bool early = messages[0].which_payload_variant == meshtastic_FromRadio_config_tag &&
                 messages[0].config.which_payload_variant == meshtastic_Config_bluetooth_tag;
    TEST_ASSERT_EQUAL(expectEarlyConfig, early);
    if (early)
        TEST_ASSERT_EQUAL_UINT32(nodeDB->getNodeNum(), messages[0].id);
    TEST_ASSERT_EQUAL_INT(meshtastic_FromRadio_config_complete_id_tag, messages.back().which_payload_variant);
}

void test_sync_with_bluetooth_off()
{
    assertSync(false, false, false);
}

void test_sync_with_bluetooth_only()
{
    assertSync(true, false, true);
}

void test_sync_with_bluetooth_and_wifi()
{
    assertSync(true, true, false);
}

void test_busy_screen_does_not_pile_up_the_sync()
{
    startWorld(true);
    screenSend(wantConfig(SCREEN_NONCE));
    for (int i = 0; i < 100; i++)
        screenApi->runOnce();
    TEST_ASSERT_LESS_OR_EQUAL_UINT(8, sharedQueue->serverQueueSize());
    TEST_ASSERT_FALSE(screenApi->isSendingPackets());

    bool channelsSeen[MAX_NUM_CHANNELS] = {};
    bool complete = false;
    auto messages = screenDrain();
    for (auto &m : screenReceive(200))
        messages.push_back(m);
    for (auto &m : messages) {
        if (m.which_payload_variant == meshtastic_FromRadio_channel_tag)
            channelsSeen[m.channel.index] = true;
        complete |= m.which_payload_variant == meshtastic_FromRadio_config_complete_id_tag;
    }
    for (bool seen : channelsSeen)
        TEST_ASSERT_TRUE(seen);
    TEST_ASSERT_TRUE(complete);
}

void test_busy_screen_leaves_the_backlog_in_the_mirror()
{
    startWorld(true);
    syncScreen();
    const size_t sent = ScreenMirror::RING_SIZE + 50;
    for (size_t i = 0; i < sent; i++) {
        receiveFromMesh(std::to_string(i).c_str());
        screenApi->runOnce();
        phoneQueue();
    }
    const size_t backlog = sharedQueue->serverQueueSize();
    TEST_ASSERT_LESS_OR_EQUAL_UINT(8, backlog);

    auto messages = screenDrain();
    for (auto &m : screenReceive(2 * sent))
        messages.push_back(m);
    auto packets = packetsIn(messages);
    // The oldest waiting ones were dropped, the newest all arrive
    TEST_ASSERT_EQUAL_UINT(backlog + ScreenMirror::RING_SIZE, packets.size());
    for (size_t i = 0; i < ScreenMirror::RING_SIZE; i++)
        assertText(std::to_string(sent - ScreenMirror::RING_SIZE + i).c_str(), packets[backlog + i]);
}

// The sync itself can still fill the transport queue
void test_full_transport_queue_keeps_the_session()
{
    startWorld(true);
    syncScreen();
    FromNumProbe probe;
    probe.observe(&service->fromNumChanged);
    meshtastic_FromRadio filler = meshtastic_FromRadio_init_zero;
    while (server->available())
        server->sendPacket(DataPacket<meshtastic_FromRadio>(1, filler));

    receiveFromMesh("one more");
    service->loop(); // makes every API client check its connection
    TEST_ASSERT_NOT_EQUAL(0, probe.count);
    TEST_ASSERT_TRUE(screenApi->isSendingPackets());

    screenDrain();
    auto forScreen = packetsIn(screenReceive());
    TEST_ASSERT_EQUAL_UINT(1, forScreen.size());
    assertText("one more", forScreen[0]);
}

void test_channel_change_reaches_a_busy_screen_complete()
{
    startWorld(true);
    syncScreen();
    for (int i = 0; i < 20; i++)
        receiveFromMesh("filler");
    for (int i = 0; i < 6; i++)
        screenApi->runOnce();
    phoneQueue();

    setChannelFromPhone("late");
    for (int i = 0; i < 20; i++)
        screenApi->runOnce();

    auto messages = screenDrain();
    for (auto &m : screenReceive())
        messages.push_back(m);
    bool seen[MAX_NUM_CHANNELS] = {};
    for (auto &m : messages) {
        if (m.which_payload_variant == meshtastic_FromRadio_channel_tag)
            seen[m.channel.index] = true;
    }
    for (int i = 0; i < MAX_NUM_CHANNELS; i++)
        TEST_ASSERT_TRUE(seen[i]);
}
} // namespace

void stopWiringWorld()
{
    if (!service)
        return;
    delete screenApi;
    delete phone;
    delete screenMirror;
    screenMirror = nullptr;
    runRouter();
    phoneQueue();
    phoneStatusQueue();
    delete testRouter;
    delete service;
    delete server;
    delete sharedQueue;
    router = testRouter = nullptr;
    service = nullptr;
    sharedQueue = nullptr;
}

void runWiringTests()
{
    initSPI();
    nodeDB = new NodeDB();
    channels.onConfigChanged();
    airTime = new AirTime();
    // The order production creates them in: RoutingModule must be last
    adminModule = new AdminModule();
    positionModule = new PositionModule();
    routingModule = new RoutingModule();

    RUN_TEST(test_received_text_goes_to_phone_and_screen);
    RUN_TEST(test_screen_request_and_reply_stay_off_the_phone_queues);
    RUN_TEST(test_routing_ack_for_the_screen_stays_off_the_phone_queues);
    RUN_TEST(test_same_id_from_phone_then_screen);
    RUN_TEST(test_same_id_from_screen_then_phone);
    RUN_TEST(test_phone_text_reaches_the_screen_from_this_node);
    RUN_TEST(test_channel_change_is_resent_to_the_screen);
    RUN_TEST(test_without_mirror_the_queues_behave_as_before);
    RUN_TEST(test_automatic_sleep_combinations);
    RUN_TEST(test_tracker_does_not_schedule_sleep_in_bluetooth_mode);
    RUN_TEST(test_tracker_still_schedules_sleep_without_bluetooth);
    RUN_TEST(test_no_sleep_between_turning_bluetooth_off_and_the_reboot);
    RUN_TEST(test_screen_and_phone_sync_side_by_side);
    RUN_TEST(test_sync_with_bluetooth_off);
    RUN_TEST(test_sync_with_bluetooth_only);
    RUN_TEST(test_sync_with_bluetooth_and_wifi);
    RUN_TEST(test_busy_screen_does_not_pile_up_the_sync);
    RUN_TEST(test_busy_screen_leaves_the_backlog_in_the_mirror);
    RUN_TEST(test_full_transport_queue_keeps_the_session);
    RUN_TEST(test_channel_change_reaches_a_busy_screen_complete);
}
