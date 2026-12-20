# Solder Paste Stencil
Solder Paste Stencil makes a solder paste stencil to print yourself from the Gerber files of a board: the paste openings in a thin plate, a frame that holds the board in place and pins that go into its holes. As STL for the 3D printer, or as SVG for a laser cutter or cutting plotter. This native program is a rewrite of the [browser tool](https://wagiminator.github.io/apps/stencil/) in C++.

- Openings from the paste layer of the Gerber files, smoothed to what the printer can make; openings narrower than 0.25 mm are pointed out.
- Top or bottom side (the bottom stencil is mirrored).
- Plate thickness, opening shrink or growth, frame with a pocket in the shape of the board, pins in chosen holes.
- View from above and a 3D view of the stencil as it is printed.
- STL (lying as it is printed) and SVG at 1:1 in millimetres.
- A demo board to try it out; light and dark theme.

![pastestencil_main.png](documentation/pastestencil_main.png)

# Installation
| System | Package | How |
|:-|:-|:-|
| Windows 10/11 | [PasteStencil-1.0.0-x64-setup.exe](binaries/PasteStencil-1.0.0-x64-setup.exe) | Run the installer. It installs for the current user without admin rights and adds "Solder Paste Stencil" to the start menu folder "PC-Tools". Remove it in Settings → Apps. |
| Windows 10/11 | [PasteStencil-1.0.0-x64-portable.zip](binaries/PasteStencil-1.0.0-x64-portable.zip) | Unpack anywhere and start `pastestencil.exe`. Settings are kept in `PasteStencil-Data` next to it as long as `portable.txt` is there. |
| Linux | [PasteStencil-1.0.0-x86_64.AppImage](binaries/PasteStencil-1.0.0-x86_64.AppImage) | Make it executable (`chmod +x PasteStencil-1.0.0-x86_64.AppImage`) and start it. Needs glibc 2.39 or newer (Ubuntu 24.04, Debian 13, Fedora 40 and later). |
| Linux | `PasteStencil-1.0.0-x86_64.flatpak` | Run `flatpak install --user PasteStencil-1.0.0-x86_64.flatpak`, then start it from the menu (Development) or with `flatpak run io.github.wagiminator.PasteStencil`. Built by the GitHub Actions workflow, or locally with `sources/packaging/flatpak/build-flatpak.sh`. |
| macOS 11+ | `PasteStencil-1.0.0-macos-arm64.zip` | Unpack and move "Solder Paste Stencil" into Applications. The app is not notarized, so open it the first time with right click → Open. Built by the GitHub Actions workflow. |

Windows SmartScreen warns about the unsigned installer ("More info" → "Run anyway").

# Usage
Open the Gerber files (a ZIP or the single files) or try the demo board. Set the plate, openings, frame and pins in the sidebar; click holes in the view from above to add or remove pins. Save as STL or SVG.

- A resin printer gives the finest openings (down to about 0.3 mm); with a filament printer, a thin nozzle and a plate of two layers, pitches from about 0.8 mm work.
- Thickness: 0.10 to 0.15 mm for fine pitch, up to 0.2 mm for larger parts.
- Pins need holes without paste.

![pastestencil_dark.png](documentation/pastestencil_dark.png)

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
./build/pastestencil
```

On Linux, SDL3 needs the usual development packages: `sudo apt install build-essential cmake ninja-build git pkg-config libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxkbcommon-dev libxtst-dev libxfixes-dev libwayland-dev wayland-protocols libdecor-0-dev libegl-dev libgl-dev libasound2-dev libpulse-dev libpipewire-0.3-dev libudev-dev libdbus-1-dev`.

The packages are built by the scripts in `sources/packaging/ci/` (`linux.sh`: AppImage and Flatpak, `windows.sh`: setup and portable zip with MinGW-w64, `macos.sh`: app bundle). The GitHub Actions workflow of the repository runs them for all three systems: Actions → build → Run workflow → enter `PC_PasteStencil`.

# License
![license.png](https://i.creativecommons.org/l/by-sa/3.0/88x31.png)

This work is licensed under Creative Commons Attribution-ShareAlike 3.0 Unported License. (http://creativecommons.org/licenses/by-sa/3.0/)

Third-party parts keep their own licenses: Dear ImGui, miniz, stb (MIT / public domain, in `sources/third_party`), SDL3 (zlib), Blend2D (zlib), the fonts Chivo (OFL) and DejaVu (free license, in `sources/data/fonts`).
