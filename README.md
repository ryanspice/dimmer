# Dimmer

[![Windows v1.1.0](https://img.shields.io/badge/Windows-v1.1.0-7454bc)](https://github.com/ryanspice/dimmer/releases/tag/v1.1.0) · **[Download for Windows x64](https://github.com/ryanspice/dimmer/releases/download/v1.1.0/DimmerNative-1.1.0-x64-Setup.exe)** · [All tags](https://github.com/ryanspice/dimmer/tags) · [Source ZIP](https://github.com/ryanspice/dimmer/archive/refs/tags/v1.1.0.zip)

I bought a Surface Book with a broken backlight. The Windows brightness slider moved. The screen stayed bright.

I wanted the slider back and the taskbar to dim with everything else.

From the tray, adjust each monitor, toggle HDR where supported, or use **Extra dim** when 0% is still too bright. On my Book I use **… → Extra dim follows Windows brightness**.

<img src="docs/screenshots/dark.png" width="260" alt="Dark mode with HDR"> <img src="docs/screenshots/light.png" width="260" alt="Light mode"> <img src="docs/screenshots/slim.png" width="260" alt="Slim mode">

Exit Dimmer before upgrading. The installer is unsigned. Choose **Start with Windows** to keep it in the tray.

## Build it on Windows

```powershell
.\native\build.ps1
.\bin\native\DimmerNative.exe
```

[Windows guide](native/README.md) · [macOS and Linux previews](native/desktop/README.md) · [Original WinUI source preview **0.1.0**](Dimmer.csproj)

Thanks to Nelson Pires for [Dimmer](https://www.nelsonpires.com/software/dimmer) and Alexander Frangos for [Twinkle Tray](https://twinkletray.com/).

## More of my projects

- [PocketMic LAN](https://github.com/ryanspice/pocketmic-lan) turns your phone into a mic for your PC.
- [SynergyWebOS](https://github.com/ryanspice/SynergyWebOS) shares your keyboard and mouse with a rooted webOS TV.
- [HomeWebOS](https://github.com/ryanspice/HomeWebOS) is my custom launcher for LG TVs.

If Dimmer made your screen easier on the eyes, you can [buy me a coffee ☕](https://www.buymeacoffee.com/ryanspice).
