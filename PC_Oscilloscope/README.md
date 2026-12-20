# USB Oscilloscope
USB Oscilloscope turns the cheap two-channel USB oscilloscopes **Hantek 6022BE** and **6022BL** (and their relatives Hantek DSO-6021, Voltcraft DSO-2020 and SainSmart DDS120) into a desktop oscilloscope for Linux, Windows and macOS. The open source firmware is loaded into the oscilloscope automatically when it is plugged in. This native program is a rewrite of the [browser tool](https://wagiminator.github.io/apps/oscilloscope/) in C++: no browser and no WebUSB needed.

- Two channels, up to 30 MS/s with one channel and 15 MS/s with two; the sample rate follows the time base.
- 20 mV to 5 V per division, probe 1:1 or 10:1, DC (and AC on modified scopes and the DDS120).
- Trigger Auto, Normal and Single on either channel, rising or falling edge, pre-trigger from 0 to 100 %; roll mode from 100 ms/div.
- Markers on the screen to drag: zero lines, trigger level and trigger point.
- Automatic measurements of both channels: frequency, period, duty cycle, Vpp, minimum, maximum, mean, RMS and AC RMS.
- Two cursors with time and voltage differences, spectrum (FFT) and XY mode.
- Calibration values from the EEPROM of the scope, plus a zero offset calibration that is kept.
- Export of the screen as CSV or PNG, black or white screen for printing.
- A simulator with test signals for trying everything without hardware.
- Light and dark theme, lean native program.

![oscilloscope_main.png](documentation/oscilloscope_main.png)

# Installation
| System | Package | How |
|:-|:-|:-|
| Windows 10/11 | [Oscilloscope-1.0.0-x64-setup.exe](binaries/Oscilloscope-1.0.0-x64-setup.exe) | Run the installer. It installs for the current user without admin rights and adds "USB Oscilloscope" to the start menu folder "PC-Tools". Remove it in Settings → Apps. |
| Windows 10/11 | [Oscilloscope-1.0.0-x64-portable.zip](binaries/Oscilloscope-1.0.0-x64-portable.zip) | Unpack anywhere and start `oscilloscope.exe`. Settings are kept in `Oscilloscope-Data` next to it as long as `portable.txt` is there. |
| Linux | [Oscilloscope-1.0.0-x86_64.AppImage](binaries/Oscilloscope-1.0.0-x86_64.AppImage) | Make it executable (`chmod +x Oscilloscope-1.0.0-x86_64.AppImage`) and start it. Needs glibc 2.39 or newer (Ubuntu 24.04, Debian 13, Fedora 40 and later). |
| Linux | `Oscilloscope-1.0.0-x86_64.flatpak` | Run `flatpak install --user Oscilloscope-1.0.0-x86_64.flatpak`, then start it from the menu (Development) or with `flatpak run io.github.wagiminator.Oscilloscope`. Built by the GitHub Actions workflow, or locally with `sources/packaging/flatpak/build-flatpak.sh`. |
| macOS 11+ | `Oscilloscope-1.0.0-macos-arm64.zip` | Unpack and move "USB Oscilloscope" into Applications. The app is not notarized, so open it the first time with right click → Open. Built by the GitHub Actions workflow. |

Windows SmartScreen warns about the unsigned installer ("More info" → "Run anyway").

## Hardware and drivers
The scope must be accessible to the program:

- **Windows:** install the WinUSB driver for the scope with [Zadig](https://zadig.akeo.ie/), once before and once after the firmware is loaded (the scope comes back with a new USB ID).
- **Linux:** copy the udev rule [`60-oscilloscope.rules`](sources/packaging/linux/60-oscilloscope.rules) to `/etc/udev/rules.d/` and reload with `sudo udevadm control --reload && sudo udevadm trigger`. This is also needed for the AppImage and the Flatpak.
- **macOS:** needs nothing.

The firmware is the open source firmware of [Hantek6022API](https://github.com/Ho-Ro/Hantek6022API) (GPL), as used by OpenHantek6022; it comes with the program in `data/fw` (see the notes there).

# Usage
| Area | What it does |
|:-|:-|
| Sidebar | device and connection, time base, trigger, both channels (on/off, volts per division, probe, coupling, position) and the display options |
| Screen | the traces with the markers; drag the zero lines (left), the trigger level (right) and the trigger point (top) |
| Toolbar | Run/Stop, Single, Auto set, the screen mode (Y-T, XY, spectrum), cursors, black or white screen, CSV and picture export |
| Table | the measurements of both channels |

Keys: `Space` starts and stops, `Ctrl+S` saves the screen as picture.

- **Auto** shows the signal also without a trigger, **Normal** waits for it, **Single** stops after one trigger.
- **Auto set** chooses time base and ranges for the signals at the inputs.
- **Zero offsets** measures the offsets of all ranges with both inputs connected to ground and keeps them.
- Frequency and duty cycle need at least two periods on the screen.
- Ranges: the input takes ±5 V with a 1:1 probe (±50 V with the probe at 10:1); over range shows a warning at the channel. The analog bandwidth of the 6022BE is about 20 MHz.

![oscilloscope_fft.png](documentation/oscilloscope_fft.png)

Common to all PC-Tools:
- View › Theme switches between the light and the dark theme or follows the system; View › Text size makes everything larger or smaller; `F11` switches to full screen.
- Settings, window size and recent folders are kept between runs (Windows: `%APPDATA%\wagiminator`, Linux: `~/.local/share/wagiminator`, macOS: `~/Library/Application Support/wagiminator`).
- Help › Quick guide (`F1`) explains the tool inside the program; Help › Browser version opens the browser tool.

# Building from Source
The sources are in [sources](sources/): C++17 with [SDL3](https://libsdl.org), [Dear ImGui](https://github.com/ocornut/imgui) and [libusb](https://libusb.info). CMake fetches SDL3 and libusb from GitHub if they are not installed (on Linux the system libusb is used).

```
cd sources
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/oscilloscope
```

On Linux, SDL3 needs the usual development packages: `sudo apt install build-essential cmake ninja-build git pkg-config libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxkbcommon-dev libxtst-dev libxfixes-dev libwayland-dev wayland-protocols libdecor-0-dev libegl-dev libgl-dev libasound2-dev libpulse-dev libpipewire-0.3-dev libudev-dev libdbus-1-dev libusb-1.0-0-dev`.

The packages are built by the scripts in `sources/packaging/ci/` (`linux.sh`: AppImage and Flatpak, `windows.sh`: setup and portable zip with MinGW-w64, `macos.sh`: app bundle). The GitHub Actions workflow of the repository runs them for all three systems: Actions → build → Run workflow → enter `PC_Oscilloscope`.

# License
![license.png](https://i.creativecommons.org/l/by-sa/3.0/88x31.png)

This work is licensed under Creative Commons Attribution-ShareAlike 3.0 Unported License. (http://creativecommons.org/licenses/by-sa/3.0/)

Third-party parts keep their own licenses: Dear ImGui, miniz, stb (MIT / public domain, in `sources/third_party`), SDL3 (zlib), libusb (LGPL 2.1, shipped as a separate library), the fonts Chivo (OFL) and DejaVu (free license, in `sources/data/fonts`); the oscilloscope firmware of Hantek6022API (GPL, in `sources/data/fw`).
