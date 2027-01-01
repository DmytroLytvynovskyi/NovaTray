# NovaTray - SteelSeries Arctis Nova 7 Battery Monitor

![NovaTray icons at actual size and 6x zoom, showing connected, mid battery, low battery, charging and offline states](tray-preview.png)

Run **build\Release\NovaTray.exe** on Windows 10 (version 1809 or later) or Windows 11 x64. The app uses the 2.4 GHz USB receiver with VID 1038 and PID 22A1. Windows may put the icon in the overflow area. Drag it onto the taskbar to keep it visible.

Click the icon for the current status, **Refresh now**, **Launch at Windows startup** and **Exit**. Startup is opt-in. The toggle stores the quoted executable path in the current user's Run key under `Nova7Battery`. Disable it before moving the executable, then enable it from the new location.

The number is green above 50%, yellow from 21% through 50%, and red at 20% or below. An orange underline indicates charging. A gray X indicates a missing receiver or offline headset. An amber X indicates a communication error. Hover for details. Windows controls notification delivery.

The worker polls on launch and every 60 seconds after a query finishes, or every two seconds with auto-pause enabled. HID arrivals, removals and resume trigger an extra check after a short delay. A headset power change can take up to a poll interval to appear. The tray menu lets you turn **Low battery alert (15%)** on or off. It is enabled by default and the choice is saved per user. The low alert fires at 15% or below during discharge. The critical alert at 10% or below stays enabled independently. Each alert fires once per discharge period. Charging or recovery above 15% resets the alerts. The alert history resets on restart.

## Pause on disconnect

Enable **Pause media when headset goes offline** in the tray menu. The setting is off by default and persists under HKCU\Software\Nova7Battery. When a connected headset goes offline or its receiver disappears, the worker sends one pause request to the current Windows media session if it is playing and supports pause. Playback stays paused after reconnection. Starting offline and communication errors do not trigger a pause.

With auto-pause enabled, the monitor checks for headset power-off every two seconds. A disconnect shorter than the polling interval can be missed. Receiver removal normally triggers a check within a second. Windows selects the current session independently of audio output, so the player may be using a different device. Players without Windows media controls are skipped.

## Build

Install Visual Studio 2022 with Desktop development with C++, a Windows 10 or 11 SDK with C++/WinRT headers and CMake 3.20 or newer. From this folder in PowerShell run

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --target Nova7
.\build\Release\NovaTray.exe
```

Distribute only NovaTray.exe. The C++ runtime is linked statically. The app uses Windows system libraries and runs as the current user.

## Diagnostics

Exit the running instance before starting with `--log`. The app appends Unix timestamps, status, report bytes and I/O errors to `%LOCALAPPDATA%\NovaTray.log` until it exits. The file has no size limit. A separate console target performs a single query and returns 0 for a valid level or 1 otherwise.

```powershell
.\build\Release\NovaTray.exe --log
Get-Content "$env:LOCALAPPDATA\NovaTray.log" -Tail 3
cmake --build build --config Release --target query
.\build\Release\query.exe
```

## Protocol

Protocol reference from [HeadsetControl](https://github.com/Sapd/HeadsetControl/tree/8607b295be4866fd8b7c1dc2993a82a1eef2d780) by Sapd and contributors, licensed under GPLv3. See [Nova 7](https://github.com/Sapd/HeadsetControl/blob/8607b295be4866fd8b7c1dc2993a82a1eef2d780/lib/devices/steelseries_arctis_nova_7.hpp) and [SteelSeries protocol](https://github.com/Sapd/HeadsetControl/blob/8607b295be4866fd8b7c1dc2993a82a1eef2d780/lib/devices/protocols/steelseries_protocol.hpp). This implementation uses the protocol facts with independent Windows code. HeadsetControl is used separately for comparison only.

SetupAPI enumerates present HID collections. The monitor selects MI_03 and verifies the IDs and HID usage page FFC0, usage 0001. It opens a shared overlapped handle for each query. The sole output report is `00 B0` padded with zeros to the descriptor's output length. The tested receiver reports 65 bytes in each direction. Read and write each have a one-second timeout followed by cancellation and completion cleanup.

Offsets below include the Windows report ID. HeadsetControl's input starts one byte later.

| Offset | Meaning |
| --- | --- |
| 0 | Report ID 00 |
| 1 | Status response B0 |
| 3 | Unsigned percentage 0 to 100 |
| 4 | 00 offline, 01 or 02 charging, other nonzero values connected |

A short response, wrong header or out-of-range online level produces a communication error. The first matching receiver is used. Other Nova variants can use different interfaces or discrete battery levels.

## Hardware verification

The connected receiver returned `00 B0 03 41 03 64 01` followed by zeros. The console and tray reported 65% connected, matching HeadsetControl 4.4.0 with BATTERY_AVAILABLE. The tray icon was registered and a duplicate launch exited.

The tray log confirmed a 60-second refresh. Local checks exercised icon creation from 96 to 240 DPI and alert transitions using simulated levels. Sleep and Explorer restart require separate live checks.

With the headset powered on and charging, the receiver returned 00 B0 03 43 01 64 00 followed by zeros. The console and tray log reported 67% charging, matching HeadsetControl 4.4.0 with BATTERY_CHARGING.

With the headset powered off and the receiver attached, the reply started with 00 B0 02 43 00. The receiver retained the old 67% value, but status 00 takes precedence. The monitor reported Headset offline and HeadsetControl reported BATTERY_UNAVAILABLE.


With the receiver unplugged, Windows listed no matching HID device and the console and tray reported Receiver disconnected. After reinsertion the running monitor detected the receiver and reported Headset offline until the headset powered on. The console and HeadsetControl then agreed on 67% connected.

The same tray process recovered automatically on the next 60-second poll and displayed a green 67.



With auto-pause enabled, powering off the headset during YouTube Music playback in Brave triggered one successful pause. Subsequent offline polls did not repeat the command.
