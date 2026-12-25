#pragma once

#include <cstddef>
#include <cstdint>

namespace battery {
using Time = uint64_t;
constexpr Time Fresh = 30000;
constexpr Time Expiry = 24 * 60 * 60 * 1000;
constexpr Time Conflict = 10000;

struct Cell {
    int percent;
    bool charging;
    Time seen;

    bool available(Time now) const { return seen && now - seen < Expiry; }
    bool fresh(Time now) const { return available(now) && now - seen < Fresh; }

    void update(int level, bool plugged, Time now) {
        // 0xF means absent. Reserved nibbles are not percentages either.
        if (level <= 10) *this = {level * 10, plugged, now};
    }
};

struct History {
    Cell left, right, dock;
    struct Sender {
        uint64_t address;
        Time last;
    };
    Sender senders[2];
    Time ambiguousUntil;

    void receive(uint64_t address, uint64_t packet, Time now) {
        // Both buds can advertise at once. Only competing addresses claiming
        // the same primary side indicate a potential second pair.
        bool leftFirst = (packet & 0x20) != 0;
        Sender &sender = senders[leftFirst ? 0 : 1];
        if (sender.last && address != sender.address && now - sender.last < Conflict) {
            *this = {};
            ambiguousUntil = now + Conflict;
        }
        sender = {address, now};
        if (now < ambiguousUntil) return;
        Cell &primary = leftFirst ? left : right;
        Cell &secondary = leftFirst ? right : left;
        primary.update((packet >> 8) & 15, packet & 0x100000, now);
        secondary.update((packet >> 12) & 15, packet & 0x200000, now);
        dock.update((packet >> 16) & 15, packet & 0x400000, now);
    }
};

// Apple manufacturer data, after Windows removes the company identifier.
// Only pass through the product ID, status and two public battery bytes.
inline uint64_t proximity(const uint8_t *data, size_t size) {
    while (size >= 2) {
        size_t length = data[1] + 2;
        if (length > size) break;
        if (data[0] == 7 && length == 27 && data[2] == 1 && data[4] == 0x20) {
            uint64_t model = data[3] | (data[4] << 8);
            return (model << 24) | (data[7] << 16) | (data[6] << 8) | data[5];
        }
        data += length;
        size -= length;
    }
    return 0;
}
} // namespace battery
