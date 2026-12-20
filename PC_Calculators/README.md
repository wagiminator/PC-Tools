# Electronics Calculators
Electronics Calculators are small calculators for building boards: regulators and chargers, resistors and LEDs, the timers and serial ports of microcontrollers, traces and DC/DC converters. This native program is a rewrite of the [browser tool](https://wagiminator.github.io/apps/calculators/) in C++.

- Feedback dividers of adjustable regulators (MT3608 and others) with the nearest standard resistor pairs.
- Charge current resistors of Li-ion chargers, heat of linear regulators, battery runtime.
- LED series resistors and LED driver currents, voltage dividers, resistor combinations.
- Resistor color codes (4, 5 and 6 bands) and SMD resistor codes (3 digits, 4 digits, EIA-96).
- Timer and PWM frequencies, cycles and time, UART baud rates of AVR, CH32 and CH55x microcontrollers.
- Trace width, via current, clearance and DC/DC converter values.
- Values typed like 4k7, 4.7k, 4R7, 100n or 2u2; all values are kept between runs.
- Light and dark theme.

![calculators_main.png](documentation/calculators_main.png)

# Installation
| System | Package | How |
|:-|:-|:-|
| Windows 10/11 | [Calculators-1.0.0-x64-setup.exe](binaries/Calculators-1.0.0-x64-setup.exe) | Run the installer. It installs for the current user without admin rights and adds "Electronics Calculators" to the start menu folder "PC-Tools". Remove it in Settings → Apps. |
| Windows 10/11 | [Calculators-1.0.0-x64-portable.zip](binaries/Calculators-1.0.0-x64-portable.zip) | Unpack anywhere and start `calculators.exe`. Settings are kept in `Calculators-Data` next to it as long as `portable.txt` is there. |
| Linux | [Calculators-1.0.0-x86_64.AppImage](binaries/Calculators-1.0.0-x86_64.AppImage) | Make it executable (`chmod +x Calculators-1.0.0-x86_64.AppImage`) and start it. Needs glibc 2.39 or newer (Ubuntu 24.04, Debian 13, Fedora 40 and later). |
| Linux | `Calculators-1.0.0-x86_64.flatpak` | Run `flatpak install --user Calculators-1.0.0-x86_64.flatpak`, then start it from the menu (Development) or with `flatpak run io.github.wagiminator.Calculators`. Built by the GitHub Actions workflow, or locally with `sources/packaging/flatpak/build-flatpak.sh`. |
| macOS 11+ | `Calculators-1.0.0-macos-arm64.zip` | Unpack and move "Electronics Calculators" into Applications. The app is not notarized, so open it the first time with right click → Open. Built by the GitHub Actions workflow. |

Windows SmartScreen warns about the unsigned installer ("More info" → "Run anyway").

# Usage
Choose a calculator on the left and type the values; the results follow at once. In the tables of resistor pairs, a click on a row puts the pair into the check fields. The results are calculated values for the design; check the limits in the datasheet of the part.

![calculators_dark.png](documentation/calculators_dark.png)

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
./build/calculators
```

On Linux, SDL3 needs the usual development packages: `sudo apt install build-essential cmake ninja-build git pkg-config libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxkbcommon-dev libxtst-dev libxfixes-dev libwayland-dev wayland-protocols libdecor-0-dev libegl-dev libgl-dev libasound2-dev libpulse-dev libpipewire-0.3-dev libudev-dev libdbus-1-dev`.

The packages are built by the scripts in `sources/packaging/ci/` (`linux.sh`: AppImage and Flatpak, `windows.sh`: setup and portable zip with MinGW-w64, `macos.sh`: app bundle). The GitHub Actions workflow of the repository runs them for all three systems: Actions → build → Run workflow → enter `PC_Calculators`.

# License
![license.png](https://i.creativecommons.org/l/by-sa/3.0/88x31.png)

This work is licensed under Creative Commons Attribution-ShareAlike 3.0 Unported License. (http://creativecommons.org/licenses/by-sa/3.0/)

Third-party parts keep their own licenses: Dear ImGui, miniz, stb (MIT / public domain, in `sources/third_party`), SDL3 (zlib), the fonts Chivo (OFL) and DejaVu (free license, in `sources/data/fonts`).
