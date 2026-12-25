#include "../native/playback.h"
#include <cassert>
#include <cstdio>

int main() {
    playback::Arrival pods;
    playback::Route media{L"Headphones"}, system{L"Headphones"};
    int calls = 0;
    auto restore = [&](const std::wstring &id) {
        ++calls;
        assert(id == L"Headphones");
        return true;
    };
    pods.observe(false, true, 1);
    pods.observe(true, false, 100);
    media.update(1, L"Headphones", nullptr, 100, restore);
    media.update(1, L"", nullptr, 105, restore);
    pods.observe(true, false, 125);
    media.update(1, L"Pods", &pods, 150, restore);
    system.update(0, L"Pods", &pods, 200, restore);
    assert(calls == 2 && media.previous == L"Headphones" && system.previous == L"Headphones");
    assert(!pods.takeover(2, 200));

    // A subsequent manual selection wins, even inside the arrival window.
    media.update(1, L"Pods", &pods, 250, restore);
    assert(calls == 2 && media.previous == L"Pods");
    for (bool requested : {true, false}) {
        pods.observe(false, false, 300);
        media.update(1, L"Headphones", nullptr, 300, restore);
        pods.observe(true, requested, 400);
        media.update(1, L"Pods", &pods, requested ? 401 : 3000, restore);
        assert(calls == 2 && media.previous == L"Pods");
    }

    // The old endpoint has gone away or Windows refused the change.
    pods.observe(false, false, 4000);
    pods.observe(true, false, 4050);
    system.update(0, L"Pods", &pods, 4100, [&](auto) { ++calls; return false; });
    system.update(0, L"Pods", &pods, 4200, restore);
    assert(calls == 3 && system.previous == L"Pods");
    playback::Route empty;
    empty.update(1, L"Pods", &pods, 4200, restore);
    assert(calls == 3);
    puts("Playback tests passed");
}
