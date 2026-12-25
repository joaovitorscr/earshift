<img src="assets/icon.svg" alt="" width="64" height="64">

# Earshift

Switch between paired Bluetooth headphones from the Windows 11 system tray or command line. The tray panel also shows battery levels and charging status for each AirPod and the case.

**Earshift connects the new pair first.** If Windows can't confirm the connection, Earshift leaves your current headphones connected.

Earshift runs locally without administrator privileges or a background service. It works with classic Bluetooth stereo audio (A2DP). Pair devices in Windows first. Earshift doesn't manage LE Audio-only devices or separate hands-free connections.

## Download for Windows 11

[Download Earshift for x64 Windows 11](https://github.com/joaovitorscr/earshift/releases/latest/download/Earshift-win-x64.zip). Extract the ZIP to a folder you plan to keep, then open **Earshift.exe**. Leave it running in the tray for battery readings and playback protection. To update a portable copy, quit Earshift from the tray before replacing the files.

## Build from source

On **x64 Windows 11**, install [Blood 0.0.22](https://github.com/anomalyco/blood/blob/v0.0.22/docs/windows-bootstrap.md), LLVM (Clang, LLD and `llvm-objcopy`), Visual Studio C++ Build Tools and a Windows SDK. Windows support in Blood is experimental. Tested with LLVM 23.1.7 and Windows SDK 10.0.26100.

From the repository root, run these commands in PowerShell to try Earshift without installing it.

```powershell
.\build.ps1
.\dist\Earshift.exe
```

To install for your account, run `.\build.ps1 -Install` and open **Earshift** from Start. This builds both executables, copies them and the icon to `%LOCALAPPDATA%\Programs\Earshift`, and adds a Start menu shortcut.

## Use the tray panel

Click the Earshift icon near the clock to open the panel. If the icon is hidden, expand the system tray. Earshift refreshes the device list each time you open the panel and after each action.

| To do this | Use |
| --- | --- |
| Connect or disconnect one pair independently | **Connect** or **Disconnect** next to its name |
| Move from one pair to the other | **Switch** when the panel lists exactly two devices and one is connected |
| Hide the panel and keep Earshift running | **×** or click outside the panel |
| Exit Earshift | Right-click the tray icon and choose **Quit Earshift** |

If a connection times out, check that the headphones are powered on, nearby and available to connect. Take earbuds out of their case. If the device connects but you still hear audio elsewhere, check the output selected in Windows and in the app playing audio.

### Start with Windows

Right-click the tray icon and select **Start with Windows**. At sign-in, Earshift opens quietly in the tray and leaves your connections unchanged. Launching it from Start still opens the panel.

Startup is off by default. A check mark means Earshift created a shortcut in your [Windows Startup folder](https://support.microsoft.com/en-us/windows/experience/startup-boot/configure-startup-applications-in-windows). Select the option again to remove it. If Windows has disabled the shortcut, enable Earshift in **Settings → Apps → Startup**.

### AirPods battery readings

While Earshift is running in the tray, you can open the case to check the battery. If Windows automatically connects paired AirPods and moves media or system sounds to them within 1.5 seconds, Earshift tries to restore the previous output if it is still active. Windows may remember this preference. You may hear a brief interruption before Windows reports the change.

Use **Connect** or **Switch** in Earshift to connect intentionally. The tray also recognizes commands from the bundled CLI. Windows doesn't distinguish a lid opening from a connection made in Bluetooth settings, so Earshift may restore the previous output in either case. You can select the AirPods again after they connect. Calls and app-specific output settings are unchanged. Restoration uses an undocumented Windows interface and may be unavailable on some systems.

Allow a few seconds for **Left**, **Right** and **Case** to appear. Percentages are estimates in 10% steps.

| Display | Meaning |
| --- | --- |
| Dash | No reading available. For the case, open the lid near the PC. Some models need an earbud inside. |
| Gray percentage with an age | No update for 30 seconds. The last reading expires after 24 hours or when you quit Earshift. |

When Earshift finds a paired AirPods stereo output, the tray app [passively listens](https://learn.microsoft.com/en-us/windows/apps/develop/devices-sensors/ble-beacon) for nearby Bluetooth LE broadcasts, even with the panel hidden. It reads the public battery fields in [Apple proximity pairing advertisements](https://github.com/furiousMAC/continuity/blob/master/messages/proximity_pairing.md) and keeps readings in memory. The CLI doesn't start the listener.

Earshift checks the model and looks for conflicting signals. Broadcasts don't uniquely identify your AirPods, so another nearby pair of the same model can cause missing or incorrect readings.

## Command line

Run `list` to find device names and connection states. The examples below use the build folder. For an installed copy, use `%LOCALAPPDATA%\Programs\Earshift\earshift-cli.exe`.

```powershell
.\dist\earshift-cli.exe list
.\dist\earshift-cli.exe connect AirPods
.\dist\earshift-cli.exe disconnect AirPods
.\dist\earshift-cli.exe toggle AirPods
.\dist\earshift-cli.exe switch "HiTune Max5c"
```

Use a full name or a unique fragment. Matching ignores case and prefers an exact match. Quote names with spaces. Empty, unknown or ambiguous names leave connections unchanged.

- `toggle` connects a disconnected device or disconnects a connected one.
- `switch` takes the name of the device you want to **connect**. Once it's connected, Earshift disconnects the previous device. If more than one other output is connected, the command stops without making changes. Use `connect` to leave those outputs alone.

Exit codes are `0` for success, `1` for an operation error and `2` for invalid input. The elapsed time excludes discovery and measures when Windows reports the requested state. Audio may start later.

## Update or uninstall

- **Update** — Quit Earshift from the tray and rerun `.\build.ps1 -Install`. Your startup preference is preserved.
- **Uninstall** — Turn off **Start with Windows**, quit Earshift, then delete the Earshift shortcut from the Start menu Programs folder and the `%LOCALAPPDATA%\Programs\Earshift` folder.

## Development

Run `blood test` for the Blood tests or `blood run -- list` to inspect local outputs. The build script also runs native battery and startup shortcut tests, checks and lints the Blood code, and builds the tray and CLI executables. Tests simulate device transitions and use a temporary folder for shortcuts. They leave Bluetooth connections and startup settings unchanged.

[Blood](control.blood) handles device matching, switch order, timeouts and verification. The [C++ audio layer](native/audio.cpp) enumerates active and unplugged Windows Core Audio render endpoints. It follows their topology to the classic Bluetooth audio sink filter (A2DP, UUID `0x110B`) and sends a [reconnect](https://learn.microsoft.com/en-us/windows-hardware/drivers/audio/ksproperty-oneshot-reconnect) or [disconnect](https://learn.microsoft.com/en-us/windows-hardware/drivers/audio/ksproperty-oneshot-disconnect) request through `IKsControl`.

A successful request means the driver accepted it. Earshift checks the endpoint every 80 ms for up to 10 seconds per transition. The [tray panel](native/panel.cpp) handles input on a separate thread while Earshift waits.
