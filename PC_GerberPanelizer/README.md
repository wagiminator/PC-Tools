# Gerber Panelizer
Gerber Panelizer puts several boards, or many copies of one board, onto a panel: held by tabs with mouse bites or separated by V-score, with a frame, fiducials and tooling holes. The result is a ZIP with Gerber and Excellon files for the board house. This native program is a rewrite of the [browser tool](https://wagiminator.github.io/apps/panelizer/) in C++.

- Gerber RS-274X and X2 from KiCad, EasyEDA, Eagle, Altium and others, with Excellon drill files; inner layers of multilayer boards are kept.
- Several different boards, each with a number of copies and a rotation, arranged in rows and columns.
- Tabs with mouse bites (optionally moved into the board edge) or V-score for rectangular boards.
- Frame on the top and bottom or all round, with fiducials and tooling holes.
- The picture is drawn from the files that go into the ZIP, read back with the parser of the Gerber Viewer.
- A demo board to try it out; light and dark theme.

![gerberpanelizer_main.png](documentation/gerberpanelizer_main.png)

# Installation
| System | Package | How |
|:-|:-|:-|
| Windows 10/11 | [GerberPanelizer-1.0.0-x64-setup.exe](binaries/GerberPanelizer-1.0.0-x64-setup.exe) | Run the installer. It installs for the current user without admin rights and adds "Gerber Panelizer" to the start menu folder "PC-Tools". Remove it in Settings → Apps. |
| Windows 10/11 | [GerberPanelizer-1.0.0-x64-portable.zip](binaries/GerberPanelizer-1.0.0-x64-portable.zip) | Unpack anywhere and start `gerberpanelizer.exe`. Settings are kept in `GerberPanelizer-Data` next to it as long as `portable.txt` is there. |
| Linux | [GerberPanelizer-1.0.0-x86_64.AppImage](binaries/GerberPanelizer-1.0.0-x86_64.AppImage) | Make it executable (`chmod +x GerberPanelizer-1.0.0-x86_64.AppImage`) and start it. Needs glibc 2.39 or newer (Ubuntu 24.04, Debian 13, Fedora 40 and later). |
| Linux | `GerberPanelizer-1.0.0-x86_64.flatpak` | Run `flatpak install --user GerberPanelizer-1.0.0-x86_64.flatpak`, then start it from the menu (Development) or with `flatpak run io.github.wagiminator.GerberPanelizer`. Built by the GitHub Actions workflow, or locally with `sources/packaging/flatpak/build-flatpak.sh`. |
| macOS 11+ | `GerberPanelizer-1.0.0-macos-arm64.zip` | Unpack and move "Gerber Panelizer" into Applications. The app is not notarized, so open it the first time with right click → Open. Built by the GitHub Actions workflow. |

Windows SmartScreen warns about the unsigned installer ("More info" → "Run anyway").

# Usage
1. **Add a board** (a ZIP or the single files) or try the demo board; set copies and rotation.
2. Choose the arrangement, spacing, tabs or V-score and the frame in the sidebar.
3. **Save panel** writes the ZIP for the board house.

Board houses often count each design on a panel and may charge extra for panels made by the customer; check their rules before you order. 2 mm spacing is what most board houses mill.

![gerberpanelizer_dark.png](documentation/gerberpanelizer_dark.png)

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
./build/gerberpanelizer
```

On Linux, SDL3 needs the usual development packages: `sudo apt install build-essential cmake ninja-build git pkg-config libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxkbcommon-dev libxtst-dev libxfixes-dev libwayland-dev wayland-protocols libdecor-0-dev libegl-dev libgl-dev libasound2-dev libpulse-dev libpipewire-0.3-dev libudev-dev libdbus-1-dev`.

The packages are built by the scripts in `sources/packaging/ci/` (`linux.sh`: AppImage and Flatpak, `windows.sh`: setup and portable zip with MinGW-w64, `macos.sh`: app bundle). The GitHub Actions workflow of the repository runs them for all three systems: Actions → build → Run workflow → enter `PC_GerberPanelizer`.

# License
![license.png](https://i.creativecommons.org/l/by-sa/3.0/88x31.png)

This work is licensed under Creative Commons Attribution-ShareAlike 3.0 Unported License. (http://creativecommons.org/licenses/by-sa/3.0/)

Third-party parts keep their own licenses: Dear ImGui, miniz, stb (MIT / public domain, in `sources/third_party`), SDL3 (zlib), Blend2D (zlib), the fonts Chivo (OFL) and DejaVu (free license, in `sources/data/fonts`).
