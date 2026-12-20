# Signal Analyzer
Signal Analyzer is a logic analyzer and simple oscilloscope for cheap hardware: a **Raspberry Pi Pico** with the sigrok-pico firmware, the **CH32X033 board** with its logic analyzer firmware, the small **FX2 logic analyzers** ("24 MHz 8 channel") and the **sound card**. Protocol decoders turn the captured signals into bytes and messages. This native program is a rewrite of the [browser tool](https://wagiminator.github.io/apps/signal-analyzer/) in C++.

- Raspberry Pi Pico: up to 21 digital channels and 3 analog inputs, up to 120 MS/s into its memory, streaming with a trigger.
- CH32X033 board: 8 channels (3.3 V and 5 V logic), up to 4 MS/s into its memory or about 1 MS/s streamed.
- FX2 logic analyzers: 8 or 16 channels up to 24 MS/s; the fx2lafw firmware is loaded automatically.
- Sound card: two analog channels at 44.1 to 192 kHz from the microphone or line input.
- Trigger on edges or levels of digital channels, or on a level of an analog channel, with pre-trigger.
- Decoders for UART, I²C, SPI, 1-Wire, WS2812 (NeoPixel), IR remote controls (NEC, RC-5, Sony SIRC, Samsung) and the C64 serial bus (IEC), with a table of all decoded data and a filter.
- Digital channels from analog ones with threshold and hysteresis, for the decoders.
- Cursors that snap to edges, pulse width, period, frequency and duty cycle under the mouse pointer.
- Files: sigrok sessions (.sr) from and for PulseView and sigrok-cli, VCD and CSV; export of the decoded data as text and of the view as PNG.
- Demos with generated signals of every decoder, light and dark theme, black or white chart.

![signalanalyzer_main.png](documentation/signalanalyzer_main.png)

# Installation
| System | Package | How |
|:-|:-|:-|
| Windows 10/11 | [SignalAnalyzer-1.0.0-x64-setup.exe](binaries/SignalAnalyzer-1.0.0-x64-setup.exe) | Run the installer. It installs for the current user without admin rights and adds "Signal Analyzer" to the start menu folder "PC-Tools". Remove it in Settings → Apps. |
| Windows 10/11 | [SignalAnalyzer-1.0.0-x64-portable.zip](binaries/SignalAnalyzer-1.0.0-x64-portable.zip) | Unpack anywhere and start `signalanalyzer.exe`. Settings are kept in `SignalAnalyzer-Data` next to it as long as `portable.txt` is there. |
| Linux | [SignalAnalyzer-1.0.0-x86_64.AppImage](binaries/SignalAnalyzer-1.0.0-x86_64.AppImage) | Make it executable (`chmod +x SignalAnalyzer-1.0.0-x86_64.AppImage`) and start it. Needs glibc 2.39 or newer (Ubuntu 24.04, Debian 13, Fedora 40 and later). |
| Linux | `SignalAnalyzer-1.0.0-x86_64.flatpak` | Run `flatpak install --user SignalAnalyzer-1.0.0-x86_64.flatpak`, then start it from the menu (Development) or with `flatpak run io.github.wagiminator.SignalAnalyzer`. Built by the GitHub Actions workflow, or locally with `sources/packaging/flatpak/build-flatpak.sh`. |
| macOS 11+ | `SignalAnalyzer-1.0.0-macos-arm64.zip` | Unpack and move "Signal Analyzer" into Applications. The app is not notarized, so open it the first time with right click → Open. Built by the GitHub Actions workflow. |

Windows SmartScreen warns about the unsigned installer ("More info" → "Run anyway").

## Hardware and drivers
- **Raspberry Pi Pico:** hold BOOTSEL, plug it in and copy the [sigrok-pico](https://github.com/pico-coder/sigrok-pico) UF2 file onto it. Inputs are GP2 to GP22 (3.3 V only, use a level shifter for 5 V) and the ADC inputs GP26 to GP28.
- **CH32X033 board:** with its logic analyzer firmware it speaks the protocol of sigrok-pico; choose it under "Pico". Inputs PA0 to PA7, PC3 puts out a 1 kHz test signal.
- **FX2 analyzers:** no memory of their own, so the computer must take the data as fast as it comes; 8 to 12 MS/s is usually safe. On **Windows** install the WinUSB driver with [Zadig](https://zadig.akeo.ie/) once, as for PulseView. On **Linux** copy the udev rule [`60-signalanalyzer.rules`](sources/packaging/linux/60-signalanalyzer.rules) to `/etc/udev/rules.d/` and reload with `sudo udevadm control --reload && sudo udevadm trigger`.
- **Serial ports on Linux:** the user must be in the group `dialout` (`sudo usermod -aG dialout $USER`, then log in again).
- **Sound card:** the input only passes alternating signals of about ±1 V: use a resistor divider and a capacitor in front of it. macOS asks once for access to the microphone.

The fx2lafw firmware (GPL) comes with the program in `data/fw`, see the license there.

# Usage
1. Choose the source in the sidebar (Pico, FX2 or sound card), its port or input, and connect.
2. Set channels, sample rate, number of samples and, if needed, the trigger; press **Capture** (`Space`). **Repeat** captures again and again.
3. Add decoders in the sidebar and choose their channels and options. The decoded data appears as rows under the signals and in the table below.

View: the wheel zooms (Shift+wheel moves), dragging moves, the overview bar jumps; keys `←` `→`, `+` `−`, `F` for everything. A click places cursor A, Shift+click cursor B; both snap to nearby edges. Click a channel name to rename, recolour or hide it, or to make a digital channel from an analog one. A click into the table jumps to that place.

![signalanalyzer_ws2812.png](documentation/signalanalyzer_ws2812.png)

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
./build/signalanalyzer
```

On Linux, SDL3 needs the usual development packages: `sudo apt install build-essential cmake ninja-build git pkg-config libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxkbcommon-dev libxtst-dev libxfixes-dev libwayland-dev wayland-protocols libdecor-0-dev libegl-dev libgl-dev libasound2-dev libpulse-dev libpipewire-0.3-dev libudev-dev libdbus-1-dev libusb-1.0-0-dev`.

The packages are built by the scripts in `sources/packaging/ci/` (`linux.sh`: AppImage and Flatpak, `windows.sh`: setup and portable zip with MinGW-w64, `macos.sh`: app bundle). The GitHub Actions workflow of the repository runs them for all three systems: Actions → build → Run workflow → enter `PC_SignalAnalyzer`.

# License
![license.png](https://i.creativecommons.org/l/by-sa/3.0/88x31.png)

This work is licensed under Creative Commons Attribution-ShareAlike 3.0 Unported License. (http://creativecommons.org/licenses/by-sa/3.0/)

Third-party parts keep their own licenses: Dear ImGui, miniz, stb (MIT / public domain, in `sources/third_party`), SDL3 (zlib), libusb (LGPL 2.1, shipped as a separate library), the fonts Chivo (OFL) and DejaVu (free license, in `sources/data/fonts`); the fx2lafw firmware (GPL, in `sources/data/fw`).
