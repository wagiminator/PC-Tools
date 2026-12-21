# Hex Editor
Hex Editor looks into firmware files and changes single bytes: **BIN**, **Intel HEX**, **S-record**, **UF2** and **ELF** with its segments, sections and symbols. It searches for bytes or text, reads values with the data inspector, checks CRCs and saves the result in any of these formats, for example an ELF as HEX for the programmer. This native program is a rewrite of the [browser tool](https://wagiminator.github.io/apps/hex-editor/) in C++.

- Intel HEX and S-records with all address records, UF2 (also with family ID), ELF (32 and 64 bit, little and big endian: Arm, RISC-V, AVR, Xtensa, …) and anything else as binary at an address of your choice.
- ELF: the image shows the loadable segments at their load addresses, as `objcopy` writes them for the programmer; the file view shows the ELF file itself. Sections, symbols (click to go there) and symbol names under the cursor.
- Several regions with the gaps between them; untick regions to leave them out when saving.
- Editing in the hex and the text column, undo and redo, fill a selection with a byte pattern, copy and paste as hex or text; changed bytes are marked.
- Search for hex bytes with `??` wildcards or text, forwards and backwards; go to an address or a symbol.
- Data inspector: integers of 8 to 64 bits, float and double, little or big endian, text, and the symbol a pointer points to.
- Checksums of the selection or the whole image: CRC-32, CRC-16/CCITT-FALSE, CRC-16/MODBUS, CRC-8, sums, XOR and SHA-256.
- Append a binary file as a new region (bootloader, data, a second program) and save everything as HEX, BIN, S-record, UF2 or the changed ELF.
- Smooth scrolling also through files of many megabytes, light and dark theme.

![hexeditor_main.png](documentation/hexeditor_main.png)

# Installation
| System | Package | How |
|:-|:-|:-|
| Windows 10/11 | [HexEditor-1.0.0-x64-setup.exe](binaries/HexEditor-1.0.0-x64-setup.exe) | Run the installer. It installs for the current user without admin rights and adds "Hex Editor" to the start menu folder "PC-Tools". Remove it in Settings → Apps. |
| Windows 10/11 | [HexEditor-1.0.0-x64-portable.zip](binaries/HexEditor-1.0.0-x64-portable.zip) | Unpack anywhere and start `hexeditor.exe`. Settings are kept in `HexEditor-Data` next to it as long as `portable.txt` is there. |
| Linux | [HexEditor-1.0.0-x86_64.AppImage](binaries/HexEditor-1.0.0-x86_64.AppImage) | Make it executable (`chmod +x HexEditor-1.0.0-x86_64.AppImage`) and start it. Needs glibc 2.39 or newer (Ubuntu 24.04, Debian 13, Fedora 40 and later). |
| Linux | `HexEditor-1.0.0-x86_64.flatpak` | Run `flatpak install --user HexEditor-1.0.0-x86_64.flatpak`, then start it from the menu (Development) or with `flatpak run io.github.wagiminator.HexEditor`. Built by the GitHub Actions workflow, or locally with `sources/packaging/flatpak/build-flatpak.sh`. |
| macOS 11+ | `HexEditor-1.0.0-macos-arm64.zip` | Unpack and move "Hex Editor" into Applications. The app is not notarized, so open it the first time with right click → Open. Built by the GitHub Actions workflow. |

Windows SmartScreen warns about the unsigned installer ("More info" → "Run anyway").

# Usage
| Area | What it does |
|:-|:-|
| Sidebar | open a file (or drop it on the window), read it as binary at an address, append a binary, the format to save in with its options, the regions and the ELF sections |
| Toolbar | go to an address or symbol, find bytes or text, undo and redo, fill the selection, ELF image or file, bytes per row |
| Hex view | the bytes with addresses, a heading for every region, hex and text column |
| Right column | data inspector, checksums and the symbols of an ELF file |

Click a byte, then type hex digits, or text in the right column (`Tab` switches). `Shift` with the arrow keys or the mouse selects. Keys: `Ctrl+O` open, `Ctrl+S` save, `Ctrl+Z`/`Ctrl+Y` undo and redo, `Ctrl+A` select all, `Ctrl+C`/`Ctrl+V` copy and paste, `Ctrl+G` go to, `Ctrl+F` find, `F3`/`Shift+F3` find the next or previous one.

- Addresses are typed in hex (`0x0800 0000`, `8000000`, `8000000h`) or decimal with `#` (`#1024`).
- Binary files fill the gaps between regions with the chosen byte and start at the lowest address saved.
- UF2 files are written in 256-byte blocks, as the bootloaders of the RP2040 and others want them.
- *ELF (changed)* keeps the ELF file and only changes the edited bytes; it is not offered after a binary was appended.

![hexeditor_dark.png](documentation/hexeditor_dark.png)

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
./build/hexeditor
```

On Linux, SDL3 needs the usual development packages: `sudo apt install build-essential cmake ninja-build git pkg-config libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxkbcommon-dev libxtst-dev libxfixes-dev libwayland-dev wayland-protocols libdecor-0-dev libegl-dev libgl-dev libasound2-dev libpulse-dev libpipewire-0.3-dev libudev-dev libdbus-1-dev`.

The packages are built by the scripts in `sources/packaging/ci/` (`linux.sh`: AppImage and Flatpak, `windows.sh`: setup and portable zip with MinGW-w64, `macos.sh`: app bundle). The GitHub Actions workflow of the repository runs them for all three systems: Actions → build → Run workflow → enter `PC_HexEditor`.

# License
![license.png](https://i.creativecommons.org/l/by-sa/3.0/88x31.png)

This work is licensed under Creative Commons Attribution-ShareAlike 3.0 Unported License. (http://creativecommons.org/licenses/by-sa/3.0/)

Third-party parts keep their own licenses: Dear ImGui, miniz, stb (MIT / public domain, in `sources/third_party`), SDL3 (zlib), the fonts Chivo (OFL) and DejaVu (free license, in `sources/data/fonts`).
