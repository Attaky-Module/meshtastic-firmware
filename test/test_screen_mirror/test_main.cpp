#include "MeshTypes.h"
#include "TestUtil.h"
#include "mesh/ScreenMirrorCore.h"
#include <unity.h>

static constexpr uint32_t OWN_NODE = 0x11223344;
static constexpr uint32_t OTHER_NODE = 0x55667788;

// wiring.cpp
void runWiringTests();
void stopWiringWorld();

void setUp(void) {}
void tearDown(void)
{
    stopWiringWorld();
}

static meshtastic_MeshPacket replyPacket(meshtastic_PortNum port, uint32_t requestId, uint32_t from = OWN_NODE,
                                         uint32_t to = OWN_NODE)
{
    meshtastic_MeshPacket p = meshtastic_MeshPacket_init_zero;
    p.from = from;
    p.to = to;
    p.which_payload_variant = meshtastic_MeshPacket_decoded_tag;
    p.decoded.portnum = port;
    p.decoded.request_id = requestId;
    return p;
}

// --- MirrorRing ---

void test_ring_without_storage_is_safe()
{
    MirrorRing<int> ring;
    int out = 7;
    TEST_ASSERT_FALSE(ring.ready());
    TEST_ASSERT_FALSE(ring.push(1));
    TEST_ASSERT_FALSE(ring.pop(out));
    TEST_ASSERT_EQUAL_INT(7, out);
    TEST_ASSERT_EQUAL_UINT(0, ring.size());

    ring.begin(nullptr, 4);
    TEST_ASSERT_FALSE(ring.ready());
    TEST_ASSERT_FALSE(ring.push(1));
    TEST_ASSERT_FALSE(ring.pop(out));

    int storage[1];
    ring.begin(storage, 0);
    TEST_ASSERT_FALSE(ring.ready());
    TEST_ASSERT_FALSE(ring.push(1));
    TEST_ASSERT_FALSE(ring.pop(out));
}

void test_ring_empty_pop_fails()
{
    int storage[3];
    MirrorRing<int> ring;
    ring.begin(storage, 3);
    int out = 7;
    TEST_ASSERT_TRUE(ring.ready());
    TEST_ASSERT_FALSE(ring.pop(out));
    TEST_ASSERT_EQUAL_INT(7, out);
}

void test_ring_is_fifo()
{
    int storage[3];
    MirrorRing<int> ring;
    ring.begin(storage, 3);
    TEST_ASSERT_TRUE(ring.push(1));
    TEST_ASSERT_TRUE(ring.push(2));
    TEST_ASSERT_TRUE(ring.push(3));
    TEST_ASSERT_EQUAL_UINT(3, ring.size());

    int out = 0;
    for (int expected = 1; expected <= 3; expected++) {
        TEST_ASSERT_TRUE(ring.pop(out));
        TEST_ASSERT_EQUAL_INT(expected, out);
    }
    TEST_ASSERT_EQUAL_UINT(0, ring.size());
    TEST_ASSERT_FALSE(ring.pop(out));
}

void test_ring_full_drops_oldest()
{
    int storage[3];
    MirrorRing<int> ring;
    ring.begin(storage, 3);
    ring.push(1);
    ring.push(2);
    ring.push(3);
    TEST_ASSERT_FALSE(ring.push(4));
    TEST_ASSERT_EQUAL_UINT(3, ring.size());

    int out = 0;
    for (int expected = 2; expected <= 4; expected++) {
        TEST_ASSERT_TRUE(ring.pop(out));
        TEST_ASSERT_EQUAL_INT(expected, out);
    }
    TEST_ASSERT_FALSE(ring.pop(out));
}

void test_ring_keeps_order_across_wrap()
{
    int storage[3];
    MirrorRing<int> ring;
    ring.begin(storage, 3);
    int out = 0;
    int next = 1;
    int expected = 1;
    ring.push(next++);
    ring.push(next++);
    for (int i = 0; i < 10; i++) {
        TEST_ASSERT_TRUE(ring.push(next++));
        TEST_ASSERT_TRUE(ring.pop(out));
        TEST_ASSERT_EQUAL_INT(expected++, out);
    }
    TEST_ASSERT_EQUAL_UINT(2, ring.size());
    TEST_ASSERT_TRUE(ring.pop(out));
    TEST_ASSERT_EQUAL_INT(expected++, out);
    TEST_ASSERT_TRUE(ring.pop(out));
    TEST_ASSERT_EQUAL_INT(expected, out);
}

// --- PendingRequests ---

void test_pending_ignores_zero_id()
{
    PendingRequests pending;
    TEST_ASSERT_FALSE(pending.isRequest(0));
    pending.add(0);
    TEST_ASSERT_FALSE(pending.isRequest(0));
    TEST_ASSERT_FALSE(pending.isReply(replyPacket(meshtastic_PortNum_ADMIN_APP, 0), OWN_NODE));

    // add(0) must not use up a slot
    for (uint32_t id = 1; id <= 16; id++)
        pending.add(id);
    pending.add(0);
    TEST_ASSERT_TRUE(pending.isRequest(1));
}

void test_pending_17th_evicts_first()
{
    PendingRequests pending;
    for (uint32_t id = 1; id <= 16; id++)
        pending.add(id);
    for (uint32_t id = 1; id <= 16; id++)
        TEST_ASSERT_TRUE(pending.isRequest(id));

    pending.add(17);
    TEST_ASSERT_FALSE(pending.isRequest(1));
    for (uint32_t id = 2; id <= 17; id++)
        TEST_ASSERT_TRUE(pending.isRequest(id));
}

void test_pending_reply_must_be_local()
{
    PendingRequests pending;
    pending.add(42);
    TEST_ASSERT_TRUE(pending.isReply(replyPacket(meshtastic_PortNum_ADMIN_APP, 42), OWN_NODE));
    TEST_ASSERT_TRUE(pending.isReply(replyPacket(meshtastic_PortNum_ROUTING_APP, 42), OWN_NODE));
    TEST_ASSERT_TRUE(pending.isReply(replyPacket(meshtastic_PortNum_ADMIN_APP, 42, 0, 0), OWN_NODE));
    TEST_ASSERT_FALSE(pending.isReply(replyPacket(meshtastic_PortNum_ADMIN_APP, 42, OTHER_NODE, OWN_NODE), OWN_NODE));
    TEST_ASSERT_FALSE(pending.isReply(replyPacket(meshtastic_PortNum_ADMIN_APP, 42, OWN_NODE, OTHER_NODE), OWN_NODE));
    TEST_ASSERT_FALSE(pending.isReply(replyPacket(meshtastic_PortNum_ADMIN_APP, 43), OWN_NODE));
}

void test_pending_other_ports_are_not_replies()
{
    PendingRequests pending;
    pending.add(42);
    TEST_ASSERT_FALSE(pending.isReply(replyPacket(meshtastic_PortNum_TEXT_MESSAGE_APP, 42), OWN_NODE));

    meshtastic_MeshPacket encrypted = replyPacket(meshtastic_PortNum_ADMIN_APP, 42);
    encrypted.which_payload_variant = meshtastic_MeshPacket_encrypted_tag;
    TEST_ASSERT_FALSE(pending.isReply(encrypted, OWN_NODE));
}

void test_pending_completes_on_admin_not_routing()
{
    PendingRequests pending;
    pending.add(42);
    pending.add(43);

    pending.complete(replyPacket(meshtastic_PortNum_ROUTING_APP, 42));
    TEST_ASSERT_TRUE(pending.isRequest(42));

    pending.complete(replyPacket(meshtastic_PortNum_ADMIN_APP, 42));
    TEST_ASSERT_FALSE(pending.isRequest(42));
    TEST_ASSERT_TRUE(pending.isRequest(43));
}

void test_pending_forget_gives_id_to_phone()
{
    PendingRequests pending;
    pending.add(42);
    pending.add(43);
    pending.add(42);
    pending.forget(42);
    TEST_ASSERT_FALSE(pending.isRequest(42));
    TEST_ASSERT_FALSE(pending.isReply(replyPacket(meshtastic_PortNum_ADMIN_APP, 42), OWN_NODE));
    TEST_ASSERT_TRUE(pending.isRequest(43));
}

// --- mirrorRoute ---

static void assertRoute(MirrorRoute expected, MirrorRoute actual)
{
    TEST_ASSERT_EQUAL_INT(static_cast<int>(expected), static_cast<int>(actual));
}

void test_route_ordinary_packets_go_to_both()
{
    assertRoute(MirrorRoute::Both, mirrorRoute(true, meshtastic_PortNum_TEXT_MESSAGE_APP, false));
    assertRoute(MirrorRoute::Both, mirrorRoute(true, meshtastic_PortNum_POSITION_APP, false));
    assertRoute(MirrorRoute::Both, mirrorRoute(true, meshtastic_PortNum_NODEINFO_APP, false));
    assertRoute(MirrorRoute::Both, mirrorRoute(true, meshtastic_PortNum_TELEMETRY_APP, false));
}

void test_route_replies_to_screen_are_screen_only()
{
    assertRoute(MirrorRoute::ScreenOnly, mirrorRoute(true, meshtastic_PortNum_ADMIN_APP, true));
    assertRoute(MirrorRoute::ScreenOnly, mirrorRoute(true, meshtastic_PortNum_ROUTING_APP, true));
}

void test_route_control_ports_are_phone_only()
{
    assertRoute(MirrorRoute::PhoneOnly, mirrorRoute(true, meshtastic_PortNum_ADMIN_APP, false));
    assertRoute(MirrorRoute::PhoneOnly, mirrorRoute(true, meshtastic_PortNum_ROUTING_APP, false));
    assertRoute(MirrorRoute::PhoneOnly, mirrorRoute(true, meshtastic_PortNum_TRACEROUTE_APP, false));
    assertRoute(MirrorRoute::PhoneOnly, mirrorRoute(true, meshtastic_PortNum_STORE_FORWARD_APP, false));
}

void test_route_undecoded_wins_over_everything()
{
    assertRoute(MirrorRoute::PhoneOnly, mirrorRoute(false, meshtastic_PortNum_TEXT_MESSAGE_APP, false));
    assertRoute(MirrorRoute::PhoneOnly, mirrorRoute(false, meshtastic_PortNum_ADMIN_APP, true));
    assertRoute(MirrorRoute::PhoneOnly, mirrorRoute(false, meshtastic_PortNum_TEXT_MESSAGE_APP, true));
}

void setup()
{
    initializeTestEnvironment();
    UNITY_BEGIN();
    RUN_TEST(test_ring_without_storage_is_safe);
    RUN_TEST(test_ring_empty_pop_fails);
    RUN_TEST(test_ring_is_fifo);
    RUN_TEST(test_ring_full_drops_oldest);
    RUN_TEST(test_ring_keeps_order_across_wrap);
    RUN_TEST(test_pending_ignores_zero_id);
    RUN_TEST(test_pending_17th_evicts_first);
    RUN_TEST(test_pending_reply_must_be_local);
    RUN_TEST(test_pending_other_ports_are_not_replies);
    RUN_TEST(test_pending_completes_on_admin_not_routing);
    RUN_TEST(test_pending_forget_gives_id_to_phone);
    RUN_TEST(test_route_ordinary_packets_go_to_both);
    RUN_TEST(test_route_replies_to_screen_are_screen_only);
    RUN_TEST(test_route_control_ports_are_phone_only);
    RUN_TEST(test_route_undecoded_wins_over_everything);
    runWiringTests();
    exit(UNITY_END());
}

void loop() {}
