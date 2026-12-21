# PC-Tools
Essential cross-platform tools for designing, programming, and debugging electronics projects on Linux, Windows, and macOS. They are native versions of the browser tools in the section "Electronics & PCB Tools" and of the Hex Editor and the Serial Terminal of the programming tools on [wagiminator.github.io](https://wagiminator.github.io/), rewritten from scratch in C++. Every tool comes with its complete source code and is available as Windows installer, portable Windows version, Linux AppImage, Flatpak and macOS app. The tools are lean: no browser engine, a small window toolkit drawn by the graphics card, and no CPU time while nothing changes on the screen. All of them share one clear layout (settings on the left, the work area on the right, a status line at the bottom), a light and a dark theme, and work offline (only the Interactive BOM goes online, to load projects from GitHub).

# [USB Oscilloscope](PC_Oscilloscope/)
USB Oscilloscope turns the cheap two-channel USB oscilloscopes **Hantek 6022BE** and **6022BL** (and their relatives Hantek DSO-6021, Voltcraft DSO-2020 and SainSmart DDS120) into a desktop oscilloscope for Linux, Windows and macOS. The open source firmware is loaded into the oscilloscope automatically when it is plugged in.

[![oscilloscope_preview.png](PC_Oscilloscope/documentation/oscilloscope_main.png)](PC_Oscilloscope/)

[▶ Open the browser version](https://wagiminator.github.io/apps/oscilloscope/)

Downloads: [Windows installer](PC_Oscilloscope/binaries/Oscilloscope-1.0.0-x64-setup.exe) · [Windows portable](PC_Oscilloscope/binaries/Oscilloscope-1.0.0-x64-portable.zip) · [Linux AppImage](PC_Oscilloscope/binaries/Oscilloscope-1.0.0-x86_64.AppImage) · Flatpak and macOS: see [binaries](PC_Oscilloscope/binaries/)

# [Signal Analyzer](PC_SignalAnalyzer/)
Signal Analyzer is a logic analyzer and simple oscilloscope for cheap hardware: a **Raspberry Pi Pico** with the sigrok-pico firmware, the **CH32X033 board** with its logic analyzer firmware, the small **FX2 logic analyzers** ("24 MHz 8 channel") and the **sound card**. Protocol decoders turn the captured signals into bytes and messages.

[![signalanalyzer_preview.png](PC_SignalAnalyzer/documentation/signalanalyzer_main.png)](PC_SignalAnalyzer/)

[▶ Open the browser version](https://wagiminator.github.io/apps/signal-analyzer/)

Downloads: [Windows installer](PC_SignalAnalyzer/binaries/SignalAnalyzer-1.0.0-x64-setup.exe) · [Windows portable](PC_SignalAnalyzer/binaries/SignalAnalyzer-1.0.0-x64-portable.zip) · [Linux AppImage](PC_SignalAnalyzer/binaries/SignalAnalyzer-1.0.0-x86_64.AppImage) · Flatpak and macOS: see [binaries](PC_SignalAnalyzer/binaries/)

# [Power Analyzer](PC_PowerAnalyzer/)
Power Analyzer is the control program for the [ATtiny814 Power Analyzer](https://github.com/wagiminator/ATtiny814-Power-Analyzer), an electronic load with two power sensors: live readings, a constant current load and automatic tests of power supplies, DC/DC converters and batteries, with charts that can be compared and saved.

[![poweranalyzer_preview.png](PC_PowerAnalyzer/documentation/poweranalyzer_main.png)](PC_PowerAnalyzer/)

[▶ Open the browser version](https://wagiminator.github.io/apps/power-analyzer/)

Downloads: [Windows installer](PC_PowerAnalyzer/binaries/PowerAnalyzer-1.0.0-x64-setup.exe) · [Windows portable](PC_PowerAnalyzer/binaries/PowerAnalyzer-1.0.0-x64-portable.zip) · [Linux AppImage](PC_PowerAnalyzer/binaries/PowerAnalyzer-1.0.0-x86_64.AppImage) · Flatpak and macOS: see [binaries](PC_PowerAnalyzer/binaries/)

# [Power Profiler](PC_PowerProfiler/)
Power Profiler shows the current of a device from nanoamperes to an ampere, 100,000 times a second, with the **Nordic Power Profiler Kit II** (PPK2) on USB. Supply the device or measure in its supply line, watch the current live together with up to eight logic signals, and sum up any stretch: average, peak, charge and energy.

[![powerprofiler_preview.png](PC_PowerProfiler/documentation/powerprofiler_main.png)](PC_PowerProfiler/)

[▶ Open the browser version](https://wagiminator.github.io/apps/power-profiler/)

Downloads: [Windows installer](PC_PowerProfiler/binaries/PowerProfiler-1.0.0-x64-setup.exe) · [Windows portable](PC_PowerProfiler/binaries/PowerProfiler-1.0.0-x64-portable.zip) · [Linux AppImage](PC_PowerProfiler/binaries/PowerProfiler-1.0.0-x86_64.AppImage) · Flatpak and macOS: see [binaries](PC_PowerProfiler/binaries/)

# [Gerber Viewer](PC_GerberViewer/)
Gerber Viewer shows the top and bottom side of a printed circuit board from its Gerber and drill files, with the solder mask color, silkscreen and surface finish of your choice.

[![gerberviewer_preview.png](PC_GerberViewer/documentation/gerberviewer_main.png)](PC_GerberViewer/)

[▶ Open the browser version](https://wagiminator.github.io/apps/gerber-viewer/)

Downloads: [Windows installer](PC_GerberViewer/binaries/GerberViewer-1.0.0-x64-setup.exe) · [Windows portable](PC_GerberViewer/binaries/GerberViewer-1.0.0-x64-portable.zip) · [Linux AppImage](PC_GerberViewer/binaries/GerberViewer-1.0.0-x86_64.AppImage) · Flatpak and macOS: see [binaries](PC_GerberViewer/binaries/)

# [Gerber Panelizer](PC_GerberPanelizer/)
Gerber Panelizer puts several boards, or many copies of one board, onto a panel: held by tabs with mouse bites or separated by V-score, with a frame, fiducials and tooling holes. The result is a ZIP with Gerber and Excellon files for the board house.

[![gerberpanelizer_preview.png](PC_GerberPanelizer/documentation/gerberpanelizer_main.png)](PC_GerberPanelizer/)

[▶ Open the browser version](https://wagiminator.github.io/apps/panelizer/)

Downloads: [Windows installer](PC_GerberPanelizer/binaries/GerberPanelizer-1.0.0-x64-setup.exe) · [Windows portable](PC_GerberPanelizer/binaries/GerberPanelizer-1.0.0-x64-portable.zip) · [Linux AppImage](PC_GerberPanelizer/binaries/GerberPanelizer-1.0.0-x86_64.AppImage) · Flatpak and macOS: see [binaries](PC_GerberPanelizer/binaries/)

# [Interactive BOM](PC_InteractiveBOM/)
Interactive BOM puts the bill of materials next to a picture of the board made from its Gerber files, for soldering a board by hand. Choose a line and its parts light up on the board; tick them off as you go.

[![interactivebom_preview.png](PC_InteractiveBOM/documentation/interactivebom_main.png)](PC_InteractiveBOM/)

[▶ Open the browser version](https://wagiminator.github.io/apps/interactive-bom/)

Downloads: [Windows installer](PC_InteractiveBOM/binaries/InteractiveBOM-1.0.0-x64-setup.exe) · [Windows portable](PC_InteractiveBOM/binaries/InteractiveBOM-1.0.0-x64-portable.zip) · [Linux AppImage](PC_InteractiveBOM/binaries/InteractiveBOM-1.0.0-x86_64.AppImage) · Flatpak and macOS: see [binaries](PC_InteractiveBOM/binaries/)

# [Solder Paste Stencil](PC_PasteStencil/)
Solder Paste Stencil makes a solder paste stencil to print yourself from the Gerber files of a board: the paste openings in a thin plate, a frame that holds the board in place and pins that go into its holes. As STL for the 3D printer, or as SVG for a laser cutter or cutting plotter.

[![pastestencil_preview.png](PC_PasteStencil/documentation/pastestencil_main.png)](PC_PasteStencil/)

[▶ Open the browser version](https://wagiminator.github.io/apps/stencil/)

Downloads: [Windows installer](PC_PasteStencil/binaries/PasteStencil-1.0.0-x64-setup.exe) · [Windows portable](PC_PasteStencil/binaries/PasteStencil-1.0.0-x64-portable.zip) · [Linux AppImage](PC_PasteStencil/binaries/PasteStencil-1.0.0-x86_64.AppImage) · Flatpak and macOS: see [binaries](PC_PasteStencil/binaries/)

# [Display Converter](PC_DisplayConverter/)
Display Converter turns pictures, icons, animations and fonts into the bytes a small display needs, as C array or MicroPython: monochrome OLEDs and LCDs, greyscale OLEDs, colour TFTs and e-paper. Fonts also as Adafruit GFX font.

[![displayconverter_preview.png](PC_DisplayConverter/documentation/displayconverter_main.png)](PC_DisplayConverter/)

[▶ Open the browser version](https://wagiminator.github.io/apps/display-converter/)

Downloads: [Windows installer](PC_DisplayConverter/binaries/DisplayConverter-1.0.0-x64-setup.exe) · [Windows portable](PC_DisplayConverter/binaries/DisplayConverter-1.0.0-x64-portable.zip) · [Linux AppImage](PC_DisplayConverter/binaries/DisplayConverter-1.0.0-x86_64.AppImage) · Flatpak and macOS: see [binaries](PC_DisplayConverter/binaries/)

# [Electronics Calculators](PC_Calculators/)
Electronics Calculators are small calculators for building boards: regulators and chargers, resistors and LEDs, the timers and serial ports of microcontrollers, traces and DC/DC converters.

[![calculators_preview.png](PC_Calculators/documentation/calculators_main.png)](PC_Calculators/)

[▶ Open the browser version](https://wagiminator.github.io/apps/calculators/)

Downloads: [Windows installer](PC_Calculators/binaries/Calculators-1.0.0-x64-setup.exe) · [Windows portable](PC_Calculators/binaries/Calculators-1.0.0-x64-portable.zip) · [Linux AppImage](PC_Calculators/binaries/Calculators-1.0.0-x86_64.AppImage) · Flatpak and macOS: see [binaries](PC_Calculators/binaries/)

# [Hex Editor](PC_HexEditor/)
Hex Editor looks into firmware files and changes single bytes: **BIN**, **Intel HEX**, **S-record**, **UF2** and **ELF** with its segments, sections and symbols. It searches for bytes or text, reads values with the data inspector, checks CRCs and saves the result in any of these formats, for example an ELF as HEX for the programmer.

[![hexeditor_preview.png](PC_HexEditor/documentation/hexeditor_main.png)](PC_HexEditor/)

[▶ Open the browser version](https://wagiminator.github.io/apps/hex-editor/)

Downloads: [Windows installer](PC_HexEditor/binaries/HexEditor-1.0.0-x64-setup.exe) · [Windows portable](PC_HexEditor/binaries/HexEditor-1.0.0-x64-portable.zip) · [Linux AppImage](PC_HexEditor/binaries/HexEditor-1.0.0-x86_64.AppImage) · Flatpak and macOS: see [binaries](PC_HexEditor/binaries/)

# [Serial Terminal](PC_SerialTerminal/)
Serial Terminal talks to a microcontroller through a **USB-to-serial converter** (CH340, CP210x, FTDI, PL2303) or a **USB CDC device** such as a Raspberry Pi Pico. It shows what arrives as text or hex dump and sends lines, text or bytes.

[![serialterminal_preview.png](PC_SerialTerminal/documentation/serialterminal_main.png)](PC_SerialTerminal/)

[▶ Open the browser version](https://wagiminator.github.io/apps/serial-terminal/)

Downloads: [Windows installer](PC_SerialTerminal/binaries/SerialTerminal-1.0.0-x64-setup.exe) · [Windows portable](PC_SerialTerminal/binaries/SerialTerminal-1.0.0-x64-portable.zip) · [Linux AppImage](PC_SerialTerminal/binaries/SerialTerminal-1.0.0-x86_64.AppImage) · Flatpak and macOS: see [binaries](PC_SerialTerminal/binaries/)

# License
![license.png](https://i.creativecommons.org/l/by-sa/3.0/88x31.png)

This work is licensed under Creative Commons Attribution-ShareAlike 3.0 Unported License. (http://creativecommons.org/licenses/by-sa/3.0/)
Third-party parts keep their own licenses; see the README of each tool.
