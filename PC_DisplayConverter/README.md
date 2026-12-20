# Display Converter
Display Converter turns pictures, icons, animations and fonts into the bytes a small display needs, as C array or MicroPython: monochrome OLEDs and LCDs, greyscale OLEDs, colour TFTs and e-paper. Fonts also as Adafruit GFX font. This native program is a rewrite of the [browser tool](https://wagiminator.github.io/apps/display-converter/) in C++.

- Presets for SSD1306, SH1106, SSD1309, ST7565, PCD8544, SSD1327, SSD1322, ST7735, ST7789, ILI9341 and e-paper, and the bit orders of Adafruit GFX and u8g2.
- Monochrome with vertical or horizontal bytes, 4-bit greyscale, RGB332, RGB565 and RGB888.
- Dithering (Floyd–Steinberg, Atkinson, Sierra Lite, Bayer) or threshold, brightness, contrast, invert, rotate and mirror.
- Several pictures, tiles of a sprite sheet or the frames of an animated GIF as one array.
- Fixed-width fonts and proportional Adafruit GFX fonts from installed fonts or TTF/OTF files.
- Preview in the colors of the display, pixel editor, reading back C arrays.
- Output as C (with PROGMEM if wanted), MicroPython or binary; copy, save or paste a picture with `Ctrl+V`.
- Light and dark theme.

![displayconverter_main.png](documentation/displayconverter_main.png)

# Installation
| System | Package | How |
|:-|:-|:-|
| Windows 10/11 | [DisplayConverter-1.0.0-x64-setup.exe](binaries/DisplayConverter-1.0.0-x64-setup.exe) | Run the installer. It installs for the current user without admin rights and adds "Display Converter" to the start menu folder "PC-Tools". Remove it in Settings → Apps. |
| Windows 10/11 | [DisplayConverter-1.0.0-x64-portable.zip](binaries/DisplayConverter-1.0.0-x64-portable.zip) | Unpack anywhere and start `displayconverter.exe`. Settings are kept in `DisplayConverter-Data` next to it as long as `portable.txt` is there. |
| Linux | [DisplayConverter-1.0.0-x86_64.AppImage](binaries/DisplayConverter-1.0.0-x86_64.AppImage) | Make it executable (`chmod +x DisplayConverter-1.0.0-x86_64.AppImage`) and start it. Needs glibc 2.39 or newer (Ubuntu 24.04, Debian 13, Fedora 40 and later). |
| Linux | `DisplayConverter-1.0.0-x86_64.flatpak` | Run `flatpak install --user DisplayConverter-1.0.0-x86_64.flatpak`, then start it from the menu (Development) or with `flatpak run io.github.wagiminator.DisplayConverter`. Built by the GitHub Actions workflow, or locally with `sources/packaging/flatpak/build-flatpak.sh`. |
| macOS 11+ | `DisplayConverter-1.0.0-macos-arm64.zip` | Unpack and move "Display Converter" into Applications. The app is not notarized, so open it the first time with right click → Open. Built by the GitHub Actions workflow. |

Windows SmartScreen warns about the unsigned installer ("More info" → "Run anyway").

# Usage
Choose *Picture* or *Font* in the toolbar, open a picture (`Ctrl+O`), paste one (`Ctrl+V`) or choose a font, pick the display preset and adjust the picture in the sidebar. The code appears below the preview; copy it (`Ctrl+Shift+C`) or save it (`Ctrl+S`).

- SSD1306-type displays take vertical bytes (bit 0 at the top, page by page); Adafruit GFX `drawBitmap()` takes horizontal bytes with bit 7 at the left.
- Colour TFTs take RGB565 with the high byte first.
- Mind the licence of a font before you put it into firmware.

![displayconverter_font.png](documentation/displayconverter_font.png)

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
./build/displayconverter
```

On Linux, SDL3 needs the usual development packages: `sudo apt install build-essential cmake ninja-build git pkg-config libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxkbcommon-dev libxtst-dev libxfixes-dev libwayland-dev wayland-protocols libdecor-0-dev libegl-dev libgl-dev libasound2-dev libpulse-dev libpipewire-0.3-dev libudev-dev libdbus-1-dev`.

The packages are built by the scripts in `sources/packaging/ci/` (`linux.sh`: AppImage and Flatpak, `windows.sh`: setup and portable zip with MinGW-w64, `macos.sh`: app bundle). The GitHub Actions workflow of the repository runs them for all three systems: Actions → build → Run workflow → enter `PC_DisplayConverter`.

# License
![license.png](https://i.creativecommons.org/l/by-sa/3.0/88x31.png)

This work is licensed under Creative Commons Attribution-ShareAlike 3.0 Unported License. (http://creativecommons.org/licenses/by-sa/3.0/)

Third-party parts keep their own licenses: Dear ImGui, miniz, stb, NanoSVG (MIT / public domain, in `sources/third_party`), SDL3 (zlib), Blend2D (zlib), the fonts Chivo (OFL) and DejaVu (free license, in `sources/data/fonts`).
