# Serial Terminal
Serial Terminal talks to a microcontroller through a **USB-to-serial converter** (CH340, CP210x, FTDI, PL2303) or a **USB CDC device** such as a Raspberry Pi Pico. It shows what arrives as text or hex dump and sends lines, text or bytes. This native program is a rewrite of the [browser tool](https://wagiminator.github.io/apps/serial-terminal/) in C++: no browser and no Web Serial needed.

- The USB serial ports are listed with the name of the converter; any other port (e.g. `/dev/ttyS0` or `COM1`) can be typed.
- Any baud rate from 50 to 4,000,000, 7 or 8 data bits, parity none/even/odd, 1 or 2 stop bits, RTS/CTS flow control; changes apply to the open port.
- Text view (UTF-8): CR, LF and CR+LF start a new line, other control characters are shown by name (e.g. `<BEL>`), ANSI colour codes are removed.
- Hex dump with 16 bytes and their characters per line.
- Timestamps with milliseconds, sent data in a different colour (or hidden).
- Send line with history (`↑`/`↓`), line ending none, LF, CR or CR+LF, or hex bytes like `01 A0 FF`.
- DTR and RTS lines and a reset pulse for Arduino-style and ESP32 boards.
- Framing, parity, break and overrun errors are shown where the driver reports them; an unplugged device is noticed.
- Select and copy lines, save the content as text file, RX and TX counters, light and dark theme.

![serialterminal_main.png](documentation/serialterminal_main.png)

# Installation
| System | Package | How |
|:-|:-|:-|
| Windows 10/11 | [SerialTerminal-1.0.0-x64-setup.exe](binaries/SerialTerminal-1.0.0-x64-setup.exe) | Run the installer. It installs for the current user without admin rights and adds "Serial Terminal" to the start menu folder "PC-Tools". Remove it in Settings → Apps. |
| Windows 10/11 | [SerialTerminal-1.0.0-x64-portable.zip](binaries/SerialTerminal-1.0.0-x64-portable.zip) | Unpack anywhere and start `serialterminal.exe`. Settings are kept in `SerialTerminal-Data` next to it as long as `portable.txt` is there. |
| Linux | [SerialTerminal-1.0.0-x86_64.AppImage](binaries/SerialTerminal-1.0.0-x86_64.AppImage) | Make it executable (`chmod +x SerialTerminal-1.0.0-x86_64.AppImage`) and start it. Needs glibc 2.39 or newer (Ubuntu 24.04, Debian 13, Fedora 40 and later). |
| Linux | `SerialTerminal-1.0.0-x86_64.flatpak` | Run `flatpak install --user SerialTerminal-1.0.0-x86_64.flatpak`, then start it from the menu (Development) or with `flatpak run io.github.wagiminator.SerialTerminal`. Built by the GitHub Actions workflow, or locally with `sources/packaging/flatpak/build-flatpak.sh`. |
| macOS 11+ | `SerialTerminal-1.0.0-macos-arm64.zip` | Unpack and move "Serial Terminal" into Applications. The app is not notarized, so open it the first time with right click → Open. Built by the GitHub Actions workflow. |

Windows SmartScreen warns about the unsigned installer ("More info" → "Run anyway").

## Hardware and drivers
- **Drivers:** CH340, CP210x, FTDI and CDC devices usually work without installing anything on current Windows, macOS and Linux versions; otherwise install the manufacturer's driver.
- **Linux:** the user must be in the group `dialout` (`sudo usermod -aG dialout $USER`, then log in again). This is also needed for the AppImage and the Flatpak.
- A port can only be used by one program at a time: close other terminals and serial monitors first.

# Usage
| Area | What it does |
|:-|:-|
| Sidebar | port, baud rate, data bits, parity, stop bits, flow control, Connect, DTR, RTS and the reset pulse; text or hex view, timestamps and sent data |
| Toolbar | the received and sent bytes, Copy, Save and Clear |
| Terminal | the received data; sent data in blue, messages in grey, errors in red |
| Send line | text or hex bytes, the line ending and Send |

Keys: `Enter` sends, `↑`/`↓` bring back earlier lines, `Ctrl+C` copies the selected lines (click or drag over them, `Shift` extends), `Ctrl+L` clears, `Ctrl+S` saves the content.

- The terminal follows the newest line; scroll up to read older ones, *↓ Newest* jumps back.
- The view keeps the last 10,000 lines; switching between text and hex view redraws the last 256 KB.
- The reset pulse pulls RTS for 100 ms with DTR off, the way ESP32 boards and Arduinos are reset by their programmers.

![serialterminal_hex.png](documentation/serialterminal_hex.png)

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
./build/serialterminal
```

On Linux, SDL3 needs the usual development packages: `sudo apt install build-essential cmake ninja-build git pkg-config libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxkbcommon-dev libxtst-dev libxfixes-dev libwayland-dev wayland-protocols libdecor-0-dev libegl-dev libgl-dev libasound2-dev libpulse-dev libpipewire-0.3-dev libudev-dev libdbus-1-dev`.

The packages are built by the scripts in `sources/packaging/ci/` (`linux.sh`: AppImage and Flatpak, `windows.sh`: setup and portable zip with MinGW-w64, `macos.sh`: app bundle). The GitHub Actions workflow of the repository runs them for all three systems: Actions → build → Run workflow → enter `PC_SerialTerminal`.

# License
![license.png](https://i.creativecommons.org/l/by-sa/3.0/88x31.png)

This work is licensed under Creative Commons Attribution-ShareAlike 3.0 Unported License. (http://creativecommons.org/licenses/by-sa/3.0/)

Third-party parts keep their own licenses: Dear ImGui, miniz, stb (MIT / public domain, in `sources/third_party`), SDL3 (zlib), the fonts Chivo (OFL) and DejaVu (free license, in `sources/data/fonts`).
