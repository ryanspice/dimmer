# Dimmer desktop builds

The Windows tray application includes hardware controls, HDR on supported paths, automation and per-display shades. See the [Windows guide](../README.md) for the standalone build, controls and test modes. [Tray recovery and local logs](../README.md#tray-recovery-and-logs) are available on Windows starting with 1.1.1. The native Windows target uses Win32 with GDI+ and DWM. Target Windows 10 22H2 or Windows 11 x64 with a current Windows SDK. HDR features depend on the display driver and OS build.

The macOS and Linux previews provide software dimming across all screens, Pause, Resume and Clear. Both start at zero, cap dimming at 75%, leave mouse input available underneath the shade, and recreate overlays when screens change. Quitting removes the shades. Hardware brightness, Windows brightness following, HDR, saved presets, per-display settings and the Windows appearance menu are Windows-only.

## macOS 11 or later

Use Xcode command line tools and CMake 3.20 or later. The AppKit menu bar sun opens the slider. Use Quit Dimmer to exit.

    cmake -S native -B bin/mac -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0
    cmake --build bin/mac
    ctest --test-dir bin/mac --output-on-failure
    open bin/mac/DimmerNative.app

The macOS check exercises the shared level and pause logic. Verify menu tracking, Spaces, full-screen transitions and monitor changes on macOS. The local app bundle is not a notarized distribution.

## Linux

Use CMake 3.20 or later, a C++20 compiler, pkg-config and GTK 3.22+ development headers including X11. X11 needs an active compositor and RGBA visual. For Wayland, install gtk-layer-shell development files (0.6+) before configuring and use a compositor supporting the layer-shell protocol. Unsupported Wayland sessions exit with a diagnostic. XWayland cannot reliably shade native Wayland clients.

    cmake -S native -B bin/linux -DCMAKE_BUILD_TYPE=Release
    cmake --build bin/linux
    xvfb-run -a ctest --test-dir bin/linux --output-on-failure
    bin/linux/DimmerNative

The Linux application uses a GTK control window. Close it to exit. The X11 test verifies click-through configuration and controls without applying a visible shade. Verify compositing, hotplug and stacking on the intended desktop.

## Windows with CMake

    cmake -S native -B bin/cmake-win -A x64
    cmake --build bin/cmake-win --config Release
    ./native/test.ps1 -Transparent -Binary bin/cmake-win/Release/DimmerNative.exe
