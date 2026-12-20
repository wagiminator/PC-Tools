# Power Profiler
Power Profiler shows the current of a device from nanoamperes to an ampere, 100,000 times a second, with the **Nordic Power Profiler Kit II** (PPK2) on USB. Supply the device or measure in its supply line, watch the current live together with up to eight logic signals, and sum up any stretch: average, peak, charge and energy. This native program is a rewrite of the [browser tool](https://wagiminator.github.io/apps/power-profiler/) in C++.

- Source meter (the PPK2 supplies 0.8 to 5 V at up to 1 A) and ampere meter mode.
- Live chart with linear or logarithmic scale, minimum/maximum band and average line, black or white background.
- Eight logic inputs D0–D7 as lanes under the chart.
- Statistics of the visible part and of any selection: duration, average, minimum, maximum, charge and energy.
- Battery life estimate from the average current.
- Trigger on a current level with pre-trigger, single or repeated.
- Long recordings with fewer samples per second; overview bar of the whole recording.
- Recordings as .pprec (compressed, the format of the browser version) and CSV export.
- A simulator for trying everything without hardware; light and dark theme.

![powerprofiler_main.png](documentation/powerprofiler_main.png)

# Installation
| System | Package | How |
|:-|:-|:-|
| Windows 10/11 | [PowerProfiler-1.0.0-x64-setup.exe](binaries/PowerProfiler-1.0.0-x64-setup.exe) | Run the installer. It installs for the current user without admin rights and adds "Power Profiler" to the start menu folder "PC-Tools". Remove it in Settings → Apps. |
| Windows 10/11 | [PowerProfiler-1.0.0-x64-portable.zip](binaries/PowerProfiler-1.0.0-x64-portable.zip) | Unpack anywhere and start `powerprofiler.exe`. Settings are kept in `PowerProfiler-Data` next to it as long as `portable.txt` is there. |
| Linux | [PowerProfiler-1.0.0-x86_64.AppImage](binaries/PowerProfiler-1.0.0-x86_64.AppImage) | Make it executable (`chmod +x PowerProfiler-1.0.0-x86_64.AppImage`) and start it. Needs glibc 2.39 or newer (Ubuntu 24.04, Debian 13, Fedora 40 and later). |
| Linux | `PowerProfiler-1.0.0-x86_64.flatpak` | Run `flatpak install --user PowerProfiler-1.0.0-x86_64.flatpak`, then start it from the menu (Development) or with `flatpak run io.github.wagiminator.PowerProfiler`. Built by the GitHub Actions workflow, or locally with `sources/packaging/flatpak/build-flatpak.sh`. |
| macOS 11+ | `PowerProfiler-1.0.0-macos-arm64.zip` | Unpack and move "Power Profiler" into Applications. The app is not notarized, so open it the first time with right click → Open. Built by the GitHub Actions workflow. |

Windows SmartScreen warns about the unsigned installer ("More info" → "Run anyway").

## Hardware and drivers
Use the USB connector of the PPK2 marked *DATA/POWER* and choose its serial port. On Linux the user needs access to the serial port: `sudo usermod -aG dialout $USER`, then log in again.

# Usage
- **Source meter:** connect the device to *VOUT* and *GND* of the PPK2, set the supply voltage and switch the power output on. **Ampere meter:** the PPK2 sits in the supply line of the device (*VIN* from the supply, *VOUT* to the device); enter the voltage of that supply for the energy.
- **Start recording**; it stops after the chosen time or with Stop.
- Chart: the wheel zooms (Shift+wheel moves), dragging selects a stretch (or moves the view in *Move* mode, also with the middle button or Alt), a double click zooms into the selection, the bar below moves through the whole recording. Keys `←` `→`, `+` `−`, `F`, `Esc`.
- 100,000 samples per second take 0.5 MB of memory per second. For hours, choose fewer samples per second: each sample is then the average of the 10 µs samples.

![powerprofiler_dark.png](documentation/powerprofiler_dark.png)

Common to all PC-Tools:
- View › Theme switches between the light and the dark theme or follows the system; View › Text size makes everything larger or smaller; `F11` switches to full screen.
- Settings, window size and recent folders are kept between runs (Windows: `%APPDATA%\wagiminator`, Linux: `~/.local/share/wagiminator`, macOS: `~/Library/Application Support/wagiminator`).
- Help › Quick guide (`F1`) explains the tool inside the program; Help › Browser version opens the browser tool.

# Building from Source
The sources are in [sources](sources/): C++17 with [SDL3](https://libsdl.org), [Dear ImGui](https://github.com/ocornut/imgui). CMake fetches SDL3 from GitHub if they are not installed.

```
cd sources
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/powerprofiler
```

On Linux, SDL3 needs the usual development packages: `sudo apt install build-essential cmake ninja-build git pkg-config libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxkbcommon-dev libxtst-dev libxfixes-dev libwayland-dev wayland-protocols libdecor-0-dev libegl-dev libgl-dev libasound2-dev libpulse-dev libpipewire-0.3-dev libudev-dev libdbus-1-dev`.

The packages are built by the scripts in `sources/packaging/ci/` (`linux.sh`: AppImage and Flatpak, `windows.sh`: setup and portable zip with MinGW-w64, `macos.sh`: app bundle). The GitHub Actions workflow of the repository runs them for all three systems: Actions → build → Run workflow → enter `PC_PowerProfiler`.

# License
![license.png](https://i.creativecommons.org/l/by-sa/3.0/88x31.png)

This work is licensed under Creative Commons Attribution-ShareAlike 3.0 Unported License. (http://creativecommons.org/licenses/by-sa/3.0/)

Third-party parts keep their own licenses: Dear ImGui, miniz, stb (MIT / public domain, in `sources/third_party`), SDL3 (zlib), the fonts Chivo (OFL) and DejaVu (free license, in `sources/data/fonts`).
