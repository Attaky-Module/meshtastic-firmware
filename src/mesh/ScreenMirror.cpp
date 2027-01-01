#include "ScreenMirror.h"

#ifdef MUI_BT_READONLY

#include "concurrency/LockGuard.h"
#include <stdlib.h>
#ifdef ARCH_ESP32
#include <esp_heap_caps.h>
#endif

ScreenMirror *screenMirror = nullptr;

void ScreenMirror::createIfEnabled()
{
    if (!screenMirror && modeEnabled())
        screenMirror = new ScreenMirror();
}

ScreenMirror::ScreenMirror()
{
    // No internal RAM fallback: Bluetooth and the UI need what is left of it
#ifdef ARCH_ESP32
    storage = static_cast<meshtastic_MeshPacket *>(heap_caps_malloc(RING_SIZE * sizeof(*storage), MALLOC_CAP_SPIRAM));
#else
    storage = static_cast<meshtastic_MeshPacket *>(malloc(RING_SIZE * sizeof(*storage)));
#endif
    if (!storage)
        LOG_ERROR("No PSRAM for the screen mirror, the screen will not get new packets");
    ring.begin(storage, RING_SIZE);
}

ScreenMirror::~ScreenMirror()
{
    free(storage);
}

void ScreenMirror::noteScreenRequest(uint32_t id)
{
    concurrency::LockGuard guard(&lock);
    pending.add(id);
}

void ScreenMirror::notePhoneRequest(uint32_t id)
{
    concurrency::LockGuard guard(&lock);
    pending.forget(id);
}

bool ScreenMirror::suppressesStatus(const meshtastic_MeshPacket &p)
{
    concurrency::LockGuard guard(&lock);
    return pending.isRequest(p.id) || pending.isReply(p, nodeDB->getNodeNum());
}

MirrorRoute ScreenMirror::offer(const meshtastic_MeshPacket &p)
{
    concurrency::LockGuard guard(&lock);
    bool decoded = p.which_payload_variant == meshtastic_MeshPacket_decoded_tag;
    bool reply = pending.isReply(p, nodeDB->getNodeNum());
    MirrorRoute route = mirrorRoute(decoded, decoded ? p.decoded.portnum : meshtastic_PortNum_UNKNOWN_APP, reply);
    if (route != MirrorRoute::PhoneOnly)
        push(p);
    if (reply)
        pending.complete(p);
    return route;
}

void ScreenMirror::offerSentText(const meshtastic_MeshPacket &p)
{
    meshtastic_MeshPacket copy = p;
    copy.from = nodeDB->getNodeNum();

    concurrency::LockGuard guard(&lock);
    push(copy);
}

void ScreenMirror::push(const meshtastic_MeshPacket &p)
{
    if (ring.ready() && !ring.push(p))
        LOG_DEBUG("Screen mirror full, dropped the oldest packet");
}

bool ScreenMirror::pop(meshtastic_MeshPacket &out)
{
    concurrency::LockGuard guard(&lock);
    return ring.pop(out);
}

void ScreenMirror::markChannelsChanged()
{
    concurrency::LockGuard guard(&lock);
    channelsChanged = true;
}

bool ScreenMirror::takeChannelsChanged()
{
    concurrency::LockGuard guard(&lock);
    bool changed = channelsChanged;
    channelsChanged = false;
    return changed;
}

#endif
