#pragma once

// Kept free of Arduino and FreeRTOS so it can be tested on the host. Callers do their own locking.

#include "mesh/generated/meshtastic/mesh.pb.h"
#include "mesh/generated/meshtastic/portnums.pb.h"
#include <stddef.h>
#include <stdint.h>

enum class MirrorRoute : uint8_t { PhoneOnly, ScreenOnly, Both };

inline MirrorRoute mirrorRoute(bool decoded, meshtastic_PortNum port, bool repliesToScreen)
{
    if (!decoded)
        return MirrorRoute::PhoneOnly;
    if (repliesToScreen)
        return MirrorRoute::ScreenOnly;
    switch (port) {
    // The screen UI takes any ADMIN response for its own config, including a remote node's answer to the phone
    case meshtastic_PortNum_ADMIN_APP:
    case meshtastic_PortNum_ROUTING_APP:
    case meshtastic_PortNum_TRACEROUTE_APP:
    case meshtastic_PortNum_STORE_FORWARD_APP:
        return MirrorRoute::PhoneOnly;
    default:
        return MirrorRoute::Both;
    }
}

template <typename T> class MirrorRing
{
  public:
    void begin(T *storage, size_t capacity)
    {
        items = storage;
        cap = storage ? capacity : 0;
        head = 0;
        count = 0;
    }

    bool ready() const { return cap != 0; }

    // Drops the oldest entry when full; returns false if it dropped one or has no storage
    bool push(const T &v)
    {
        if (!ready())
            return false;
        bool dropped = count == cap;
        if (dropped) {
            head = (head + 1) % cap;
            count--;
        }
        items[(head + count) % cap] = v;
        count++;
        return !dropped;
    }

    bool pop(T &out)
    {
        if (count == 0)
            return false;
        out = items[head];
        head = (head + 1) % cap;
        count--;
        return true;
    }

    size_t size() const { return count; }

  private:
    T *items = nullptr;
    size_t cap = 0;
    size_t head = 0;
    size_t count = 0;
};

// The last 16 local requests sent by the screen
class PendingRequests
{
  public:
    void add(uint32_t id)
    {
        if (id == 0)
            return;
        ids[next] = id;
        next = (next + 1) % CAPACITY;
    }

    // The phone used the same id: the phone wins
    void forget(uint32_t id)
    {
        for (uint32_t &entry : ids) {
            if (entry == id)
                entry = 0;
        }
    }

    bool isRequest(uint32_t id) const
    {
        if (id == 0)
            return false;
        for (uint32_t entry : ids) {
            if (entry == id)
                return true;
        }
        return false;
    }

    bool isReply(const meshtastic_MeshPacket &p, uint32_t ownNode) const
    {
        if (p.which_payload_variant != meshtastic_MeshPacket_decoded_tag)
            return false;
        if (p.decoded.portnum != meshtastic_PortNum_ADMIN_APP && p.decoded.portnum != meshtastic_PortNum_ROUTING_APP)
            return false;
        if ((p.from != 0 && p.from != ownNode) || (p.to != 0 && p.to != ownNode))
            return false;
        return isRequest(p.decoded.request_id);
    }

    // Only for packets isReply() accepted. A ROUTING ack may come before the ADMIN response, so it keeps the entry.
    void complete(const meshtastic_MeshPacket &p)
    {
        if (p.which_payload_variant == meshtastic_MeshPacket_decoded_tag && p.decoded.portnum == meshtastic_PortNum_ADMIN_APP)
            forget(p.decoded.request_id);
    }

  private:
    static constexpr size_t CAPACITY = 16;
    uint32_t ids[CAPACITY] = {};
    size_t next = 0;
};
