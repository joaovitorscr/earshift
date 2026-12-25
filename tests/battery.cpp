#include "../native/battery.h"
#include <cassert>
#include <cstdio>

uint64_t sample(uint8_t flags, uint8_t buds, uint8_t dock) {
    uint8_t data[27] = {7, 25, 1, 0x30, 0x20, flags, buds, dock};
    return battery::proximity(data, sizeof(data));
}

int main() {
    // Manufacturer data may contain another message before proximity pairing.
    uint8_t data[30] = {3, 1, 0, 7, 25, 1, 0x30, 0x20, 1, 0x99, 0x8f};
    for (size_t n = 0; n < sizeof(data); ++n) assert(!battery::proximity(data, n));
    auto packet = battery::proximity(data, sizeof(data));
    assert((packet >> 24) == 0x2030);
    data[3] = 8;
    assert(!battery::proximity(data, sizeof(data)));
    data[3] = 7;
    data[4] = 255;
    assert(!battery::proximity(data, sizeof(data)));

    battery::History h{};
    h.receive(1, packet, 100);
    assert(h.left.percent == 90 && h.right.percent == 90 && !h.dock.available(100));

    // Opposite primary earbuds can advertise simultaneously with mirrored
    // charging bits. The two frames below both report the right bud charging.
    h.receive(1, sample(0x53, 0x99, 0x96), 200);
    h.receive(2, sample(0x33, 0x99, 0xa6), 300);
    assert(!h.ambiguousUntil && h.dock.percent == 60);
    assert(h.right.charging && !h.left.charging && !h.dock.charging);

    h.receive(1, sample(0, 0x0a, 0x4f), 400);
    assert(h.left.percent == 0 && h.right.percent == 100);
    assert(h.dock.percent == 60 && h.dock.seen == 300);
    h.receive(2, sample(0x20, 0x72, 0x59), 500);
    assert(h.left.percent == 20 && h.right.percent == 70);
    assert(h.left.charging && !h.right.charging && h.dock.charging);
    h.receive(2, sample(0x20, 0xbc, 0x0d), 600);
    assert(h.left.seen == 500 && h.right.seen == 500 && h.dock.seen == 500);
    assert(!h.left.fresh(500 + battery::Fresh) && h.left.available(500 + battery::Fresh));
    assert(!h.dock.available(500 + battery::Expiry));

    h.receive(3, sample(0x20, 0x22, 0x03), 700);
    assert(h.ambiguousUntil > 700 && !h.dock.available(700));
    h.receive(3, sample(0x20, 0x22, 0x03), 700 + battery::Conflict);
    assert(h.dock.percent == 30 && h.dock.fresh(700 + battery::Conflict));
    puts("AirPods battery tests passed");
}
