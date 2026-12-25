<img src="assets/icon.svg" alt="" width="64" height="64">

# Earshift

Connect, disconnect and switch paired Bluetooth headphones from the Windows 11 tray. Earshift runs locally and needs no administrator access or background service.

## Use the panel

Launch **Earshift** from Start or open `dist\Earshift.exe`. Click the Earshift icon in the system tray to reopen the panel. If the icon is hidden, expand the tray next to the clock.

| Control | Action |
| --- | --- |
| Connect / Disconnect | Change one device without touching the other |
| Switch | When one of two headphones is connected, connect the other and then disconnect the original |
| × or click outside the panel | Hide the panel |
| Right-click tray icon → Start with Windows | Turn automatic startup on or off for your account |
| Right-click tray icon → Quit Earshift | Exit the app |

The panel refreshes on opening and after each action. Power on the headphones and keep them nearby. For earbuds, take them out of their case. If the new connection fails, Earshift leaves the original device alone. Windows still controls which output apps use.

## Start with Windows

Right-click the Earshift tray icon and select **Start with Windows**. A check mark means Earshift has created a shortcut in your [Windows Startup folder](https://support.microsoft.com/en-us/windows/experience/startup-boot/configure-startup-applications-in-windows). Select it again to remove the shortcut. The setting is off by default.

At sign-in, Earshift starts in the tray without opening the panel or changing your audio connection. Opening Earshift from Start still shows the panel. If Windows has disabled the shortcut, enable Earshift in **Settings → Apps → Startup**.

## AirPods battery

The tray panel shows **Left**, **Right** and **Case** with separate percentages and charging indicators. Allow a few seconds for the first reading. If the case shows a dash, open the lid near the PC. Some models only report the case with an earbud inside.

Earshift uses the public battery fields in [Apple proximity pairing advertisements](https://github.com/furiousMAC/continuity/blob/master/messages/proximity_pairing.md). These are estimates in 10% steps. A dash means no reading. After 30 seconds without an update, the last percentage turns gray and shows its age. Old readings expire after 24 hours or when Earshift exits.

When Earshift finds a paired AirPods stereo output, it [listens passively](https://learn.microsoft.com/en-us/windows/apps/develop/devices-sensors/ble-beacon) for nearby Bluetooth LE broadcasts, including while the panel is hidden. Readings stay in memory. The app matches the model and checks for conflicting signals. Bluetooth broadcasts cannot uniquely identify your pair, so another nearby pair of the same model can cause missing or incorrect readings. The CLI does not start the battery listener.

## Command line

Use the full name or a unique, case-insensitive fragment. Exact matches take priority. Empty or ambiguous names cause no action.

```powershell
.\dist\earshift-cli.exe list
.\dist\earshift-cli.exe connect AirPods
.\dist\earshift-cli.exe disconnect AirPods
.\dist\earshift-cli.exe toggle UGREEN
.\dist\earshift-cli.exe switch UGREEN
```

Exit codes are `0` for success, `1` for operation errors and `2` for invalid input. The reported time covers the requested state changes after discovery. It measures Windows endpoint status, which may precede audible playback.

## Build and install

Use x64 Windows 11 with [Blood 0.0.22](https://github.com/anomalyco/blood/blob/v0.0.22/docs/windows-bootstrap.md), LLVM (Clang, LLD and llvm-objcopy), Visual Studio C++ Build Tools and a Windows SDK. Blood support for Windows is experimental. This project was tested with LLVM 23.1.7 and SDK 10.0.26100.

```powershell
.\build.ps1            # Test, check, lint and build the two executables
.\build.ps1 -Install   # Also install for this user and add a Start menu shortcut
```

Quit the tray app before reinstalling. The installer copies files to `%LOCALAPPDATA%\Programs\Earshift` and creates `Earshift.lnk` in the user's Start menu Programs folder. Reinstalling preserves your startup preference. To uninstall, turn off **Start with Windows**, quit and delete the Start menu shortcut and the Earshift folder.

For development, run `blood test` or `blood run -- list`. The build script also runs native battery and startup shortcut tests. The automated tests simulate device transitions and use a temporary folder for shortcuts. They leave Bluetooth connections and startup settings unchanged.

## How it works

Blood handles command selection, matching, switch order, timeouts and verification. The C++ interface enumerates active and unplugged Windows Core Audio render endpoints, follows their topology to the classic Bluetooth audio sink filter (A2DP, UUID 0x110B), and sends a [reconnect](https://learn.microsoft.com/en-us/windows-hardware/drivers/audio/ksproperty-oneshot-reconnect) or [disconnect](https://learn.microsoft.com/en-us/windows-hardware/drivers/audio/ksproperty-oneshot-disconnect) request through IKsControl. The window handles input on a separate thread.

A successful request only means the driver accepted it. Earshift checks the endpoint every 80 ms for up to 10 seconds per transition. Actual timing depends on the driver, radio and headphones. Earshift controls stereo audio connections. It does not pair devices, force a default playback device, or manage LE Audio-only devices and separate hands-free links.
