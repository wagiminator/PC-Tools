# Interactive BOM
Interactive BOM puts the bill of materials next to a picture of the board made from its Gerber files, for soldering a board by hand. Choose a line and its parts light up on the board; tick them off as you go. This native program is a rewrite of the [browser tool](https://wagiminator.github.io/apps/interactive-bom/) in C++.

- Gerber files (ZIP or single files), BOM (EasyEDA .tsv, KiCad .csv, JLCPCB .csv) and pick-and-place file (EasyEDA, JLCPCB CPL, KiCad .pos/.csv, Eagle .mnt).
- Projects straight from GitHub: enter owner/repository and choose the board.
- Part positions of the boards of wagiminator's projects come with the program and are found by the EasyEDA id in the Gerber files.
- Teach mode: click each part once on the board when there is no pick-and-place file, and save the result as CPL file.
- Lines in BOM order, small parts first, most parts first or by designator; filter, hide placed lines, progress kept for each board.
- Board view with zoom, top and bottom side, designators and solder mask colors.
- A4 assembly sheet as PDF with the numbered parts and a list to tick, for the workbench without a computer.
- Light and dark theme.

![interactivebom_main.png](documentation/interactivebom_main.png)

# Installation
| System | Package | How |
|:-|:-|:-|
| Windows 10/11 | [InteractiveBOM-1.0.0-x64-setup.exe](binaries/InteractiveBOM-1.0.0-x64-setup.exe) | Run the installer. It installs for the current user without admin rights and adds "Interactive BOM" to the start menu folder "PC-Tools". Remove it in Settings → Apps. |
| Windows 10/11 | [InteractiveBOM-1.0.0-x64-portable.zip](binaries/InteractiveBOM-1.0.0-x64-portable.zip) | Unpack anywhere and start `interactivebom.exe`. Settings are kept in `InteractiveBOM-Data` next to it as long as `portable.txt` is there. |
| Linux | [InteractiveBOM-1.0.0-x86_64.AppImage](binaries/InteractiveBOM-1.0.0-x86_64.AppImage) | Make it executable (`chmod +x InteractiveBOM-1.0.0-x86_64.AppImage`) and start it. Needs glibc 2.39 or newer (Ubuntu 24.04, Debian 13, Fedora 40 and later). |
| Linux | `InteractiveBOM-1.0.0-x86_64.flatpak` | Run `flatpak install --user InteractiveBOM-1.0.0-x86_64.flatpak`, then start it from the menu (Development) or with `flatpak run io.github.wagiminator.InteractiveBOM`. Built by the GitHub Actions workflow, or locally with `sources/packaging/flatpak/build-flatpak.sh`. |
| macOS 11+ | `InteractiveBOM-1.0.0-macos-arm64.zip` | Unpack and move "Interactive BOM" into Applications. The app is not notarized, so open it the first time with right click → Open. Built by the GitHub Actions workflow. |

Windows SmartScreen warns about the unsigned installer ("More info" → "Run anyway").

# Usage
Open the files together (`Ctrl+O`) or drop them on the window, or load a project from GitHub. Choose a line (`N` the next one): its parts light up on the board. Tick it when it is done (`Space`). Click a part on the board to find its line.

Keys: `↑` `↓` choose the line, `Space` ticks it, `N` next line, `T` and `B` switch the side, `+` `−` zoom, `F` fits, `L` designators, `Esc` clears.

Loading from GitHub needs an internet connection; everything else works offline.

![interactivebom_dark.png](documentation/interactivebom_dark.png)

Common to all PC-Tools:
- View › Theme switches between the light and the dark theme or follows the system; View › Text size makes everything larger or smaller; `F11` switches to full screen.
- Settings, window size and recent folders are kept between runs (Windows: `%APPDATA%\wagiminator`, Linux: `~/.local/share/wagiminator`, macOS: `~/Library/Application Support/wagiminator`).
- Help › Quick guide (`F1`) explains the tool inside the program; Help › Browser version opens the browser tool.

# Building from Source
The sources are in [sources](sources/): C++17 with [SDL3](https://libsdl.org), [Dear ImGui](https://github.com/ocornut/imgui), [Blend2D](https://blend2d.com). CMake fetches SDL3, Blend2D from GitHub if they are not installed.

```
cd sources
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/interactivebom
```

On Linux, SDL3 needs the usual development packages: `sudo apt install build-essential cmake ninja-build git pkg-config libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxkbcommon-dev libxtst-dev libxfixes-dev libwayland-dev wayland-protocols libdecor-0-dev libegl-dev libgl-dev libasound2-dev libpulse-dev libpipewire-0.3-dev libudev-dev libdbus-1-dev`.

The packages are built by the scripts in `sources/packaging/ci/` (`linux.sh`: AppImage and Flatpak, `windows.sh`: setup and portable zip with MinGW-w64, `macos.sh`: app bundle). The GitHub Actions workflow of the repository runs them for all three systems: Actions → build → Run workflow → enter `PC_InteractiveBOM`.

# License
![license.png](https://i.creativecommons.org/l/by-sa/3.0/88x31.png)

This work is licensed under Creative Commons Attribution-ShareAlike 3.0 Unported License. (http://creativecommons.org/licenses/by-sa/3.0/)

Third-party parts keep their own licenses: Dear ImGui, miniz, stb (MIT / public domain, in `sources/third_party`), SDL3 (zlib), Blend2D (zlib), the fonts Chivo (OFL) and DejaVu (free license, in `sources/data/fonts`).
