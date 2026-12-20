# Gerber Viewer
Gerber Viewer shows the top and bottom side of a printed circuit board from its Gerber and drill files, with the solder mask color, silkscreen and surface finish of your choice. This native program is a rewrite of the [browser tool](https://wagiminator.github.io/apps/gerber-viewer/) in C++.

- Opens a ZIP archive from the board maker export or the single Gerber and drill files; drag and drop works too.
- Layers are recognized from file names and Gerber X2 attributes; the assignment can be corrected.
- Top, bottom or both sides next to each other, seven solder mask colors, white or black silkscreen, HASL, ENIG or copper finish.
- Board size, number of layers and holes, coordinates under the mouse pointer.
- PNG pictures of each side with a transparent background at 300, 600 or 1200 dpi.
- RS-274X with apertures C/R/O/P, aperture macros, arcs, regions, polarity, step and repeat; Excellon drill files with slots.
- Light and dark theme, lean native program drawn with Blend2D.

![gerberviewer_main.png](documentation/gerberviewer_main.png)

# Installation
| System | Package | How |
|:-|:-|:-|
| Windows 10/11 | [GerberViewer-1.0.0-x64-setup.exe](binaries/GerberViewer-1.0.0-x64-setup.exe) | Run the installer. It installs for the current user without admin rights and adds "Gerber Viewer" to the start menu folder "PC-Tools". Remove it in Settings → Apps. |
| Windows 10/11 | [GerberViewer-1.0.0-x64-portable.zip](binaries/GerberViewer-1.0.0-x64-portable.zip) | Unpack anywhere and start `gerberviewer.exe`. Settings are kept in `GerberViewer-Data` next to it as long as `portable.txt` is there. |
| Linux | [GerberViewer-1.0.0-x86_64.AppImage](binaries/GerberViewer-1.0.0-x86_64.AppImage) | Make it executable (`chmod +x GerberViewer-1.0.0-x86_64.AppImage`) and start it. Needs glibc 2.39 or newer (Ubuntu 24.04, Debian 13, Fedora 40 and later). |
| Linux | `GerberViewer-1.0.0-x86_64.flatpak` | Run `flatpak install --user GerberViewer-1.0.0-x86_64.flatpak`, then start it from the menu (Development) or with `flatpak run io.github.wagiminator.GerberViewer`. Built by the GitHub Actions workflow, or locally with `sources/packaging/flatpak/build-flatpak.sh`. |
| macOS 11+ | `GerberViewer-1.0.0-macos-arm64.zip` | Unpack and move "Gerber Viewer" into Applications. The app is not notarized, so open it the first time with right click → Open. Built by the GitHub Actions workflow. |

Windows SmartScreen warns about the unsigned installer ("More info" → "Run anyway").

# Usage
Open the files with File › Open (`Ctrl+O`) or drop them on the window. The mouse wheel zooms, dragging moves the board, a double click fits it into the window. Keys `1`, `2`, `3` choose top, bottom or both sides.

![gerberviewer_bottom.png](documentation/gerberviewer_bottom.png)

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
./build/gerberviewer
```

On Linux, SDL3 needs the usual development packages: `sudo apt install build-essential cmake ninja-build git pkg-config libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxkbcommon-dev libxtst-dev libxfixes-dev libwayland-dev wayland-protocols libdecor-0-dev libegl-dev libgl-dev libasound2-dev libpulse-dev libpipewire-0.3-dev libudev-dev libdbus-1-dev`.

The packages are built by the scripts in `sources/packaging/ci/` (`linux.sh`: AppImage and Flatpak, `windows.sh`: setup and portable zip with MinGW-w64, `macos.sh`: app bundle). The GitHub Actions workflow of the repository runs them for all three systems: Actions → build → Run workflow → enter `PC_GerberViewer`.

# License
![license.png](https://i.creativecommons.org/l/by-sa/3.0/88x31.png)

This work is licensed under Creative Commons Attribution-ShareAlike 3.0 Unported License. (http://creativecommons.org/licenses/by-sa/3.0/)

Third-party parts keep their own licenses: Dear ImGui, miniz, stb (MIT / public domain, in `sources/third_party`), SDL3 (zlib), Blend2D (zlib), the fonts Chivo (OFL) and DejaVu (free license, in `sources/data/fonts`).
