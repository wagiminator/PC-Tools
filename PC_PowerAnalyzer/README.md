# Power Analyzer
Power Analyzer is the control program for the [ATtiny814 Power Analyzer](https://github.com/wagiminator/ATtiny814-Power-Analyzer), an electronic load with two power sensors: live readings, a constant current load and automatic tests of power supplies, DC/DC converters and batteries, with charts that can be compared and saved. This native program is a rewrite of the [browser tool](https://wagiminator.github.io/apps/power-analyzer/) in C++.

- Live readings of voltage, current and power on the load and on the supply side.
- Constant current load that can be switched on and off.
- Automatic tests: load, regulation, efficiency, ripple and battery test, and a long-term multimeter.
- Charts of every test with two axes, measurements that are kept and can be compared in one chart, renamed and deleted.
- CSV export and import (also files of the browser version and the Python program), charts as PNG.
- A simulator that behaves like the firmware with a USB charger, a DC/DC converter and a lithium-ion cell.
- Light and dark theme, lean native program.

![poweranalyzer_main.png](documentation/poweranalyzer_main.png)

# Installation
| System | Package | How |
|:-|:-|:-|
| Windows 10/11 | [PowerAnalyzer-1.0.0-x64-setup.exe](binaries/PowerAnalyzer-1.0.0-x64-setup.exe) | Run the installer. It installs for the current user without admin rights and adds "Power Analyzer" to the start menu folder "PC-Tools". Remove it in Settings → Apps. |
| Windows 10/11 | [PowerAnalyzer-1.0.0-x64-portable.zip](binaries/PowerAnalyzer-1.0.0-x64-portable.zip) | Unpack anywhere and start `poweranalyzer.exe`. Settings are kept in `PowerAnalyzer-Data` next to it as long as `portable.txt` is there. |
| Linux | [PowerAnalyzer-1.0.0-x86_64.AppImage](binaries/PowerAnalyzer-1.0.0-x86_64.AppImage) | Make it executable (`chmod +x PowerAnalyzer-1.0.0-x86_64.AppImage`) and start it. Needs glibc 2.39 or newer (Ubuntu 24.04, Debian 13, Fedora 40 and later). |
| Linux | `PowerAnalyzer-1.0.0-x86_64.flatpak` | Run `flatpak install --user PowerAnalyzer-1.0.0-x86_64.flatpak`, then start it from the menu (Development) or with `flatpak run io.github.wagiminator.PowerAnalyzer`. Built by the GitHub Actions workflow, or locally with `sources/packaging/flatpak/build-flatpak.sh`. |
| macOS 11+ | `PowerAnalyzer-1.0.0-macos-arm64.zip` | Unpack and move "Power Analyzer" into Applications. The app is not notarized, so open it the first time with right click → Open. Built by the GitHub Actions workflow. |

Windows SmartScreen warns about the unsigned installer ("More info" → "Run anyway").

## Hardware and drivers
- Choose the serial port of the analyzer and connect. The CH330N/CH340N needs no driver on current Windows, macOS and Linux versions; on Linux the user must be in the group `dialout` (`sudo usermod -aG dialout $USER`, then log in again). Close other serial monitors first.
- The analyzer takes up to 26 V, 5 A and 25 W on the load and switches it off by itself when the power or the heat sink temperature is too high. Use a good heat sink with a fan.
- All terminals and USB share one ground; a USB isolator between the analyzer and the computer prevents ground loops.

# Usage
1. Connect the analyzer (or start the simulator).
2. Choose a test in the sidebar; the drawing shows how to wire it. Enter the maximum current, the stop voltage or the duration and a label for the chart.
3. **Start test**. Load, efficiency and ripple tests stop by themselves at the maximum current or the stop voltage; the battery test and the multimeter can be stopped at any time (`Esc`).

The measurements are listed under the chart: click one to show it, tick others of the same test to draw them into the same chart. They are kept by the program; save them as CSV to keep them for good.

![poweranalyzer_sim.png](documentation/poweranalyzer_sim.png)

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
./build/poweranalyzer
```

On Linux, SDL3 needs the usual development packages: `sudo apt install build-essential cmake ninja-build git pkg-config libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxkbcommon-dev libxtst-dev libxfixes-dev libwayland-dev wayland-protocols libdecor-0-dev libegl-dev libgl-dev libasound2-dev libpulse-dev libpipewire-0.3-dev libudev-dev libdbus-1-dev`.

The packages are built by the scripts in `sources/packaging/ci/` (`linux.sh`: AppImage and Flatpak, `windows.sh`: setup and portable zip with MinGW-w64, `macos.sh`: app bundle). The GitHub Actions workflow of the repository runs them for all three systems: Actions → build → Run workflow → enter `PC_PowerAnalyzer`.

# License
![license.png](https://i.creativecommons.org/l/by-sa/3.0/88x31.png)

This work is licensed under Creative Commons Attribution-ShareAlike 3.0 Unported License. (http://creativecommons.org/licenses/by-sa/3.0/)

Third-party parts keep their own licenses: Dear ImGui, miniz, stb (MIT / public domain, in `sources/third_party`), SDL3 (zlib), the fonts Chivo (OFL) and DejaVu (free license, in `sources/data/fonts`).
