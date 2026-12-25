#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Devices.Bluetooth.Advertisement.h>
#include <winrt/Windows.Storage.Streams.h>
#include "battery.h"

using namespace winrt::Windows::Devices::Bluetooth::Advertisement;

namespace {
// Constructed and stopped on the COM worker. Callbacks post only values
// to the window thread, which owns the readings and their timestamps.
BluetoothLEAdvertisementWatcher watcher{nullptr};
}

void stopBattery() noexcept {
    if (!watcher) return;
    try { watcher.Stop(); } catch (...) {}
    watcher = nullptr;
    winrt::uninit_apartment();
}

bool startBattery(HWND target, UINT update, UINT unavailable) noexcept {
    try {
        if (watcher && watcher.Status() == BluetoothLEAdvertisementWatcherStatus::Started) return true;
        stopBattery();
        winrt::init_apartment();
        try {
            watcher = BluetoothLEAdvertisementWatcher();
        } catch (...) {
            winrt::uninit_apartment();
            return false;
        }
        watcher.ScanningMode(BluetoothLEScanningMode::Passive);
        watcher.Received([target, update](auto const &, BluetoothLEAdvertisementReceivedEventArgs const &event) {
            if (event.RawSignalStrengthInDBm() < -80) return;
            for (const auto &section : event.Advertisement().ManufacturerData()) {
                if (section.CompanyId() != 0x004c) continue;
                auto data = section.Data();
                auto packet = battery::proximity(data.data(), data.Length());
                if (packet) PostMessageW(target, update, packet, event.BluetoothAddress());
            }
        });
        watcher.Stopped([target, unavailable](auto const &, auto const &event) {
            if (event.Error() != winrt::Windows::Devices::Bluetooth::BluetoothError::Success)
                PostMessageW(target, unavailable, 0, 0);
        });
        watcher.Start();
        // Start can return before the adapter has finished starting.
        // The Stopped event reports asynchronous failures.
        return watcher.Status() != BluetoothLEAdvertisementWatcherStatus::Aborted;
    } catch (...) {
        stopBattery();
        return false;
    }
}
