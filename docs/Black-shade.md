# Verifying black software dimming

Spice-PC, Windows build 26300, 17 December 2026. A user reported that the dimmer looked gray. The earlier checks established tray registration, alpha, geometry and input routing. They never measured the colour of the window. Both the WinUI and basic controls use the same `DimLayer`, mapping a slider from 0 to 75 to one constant alpha per monitor.

The original `STATIC` with `SS_BLACKRECT` at `0c0f3c3` painted a colour consistent with the PC's RGB (105, 105, 105) system dark-shadow colour. A 50% overlay raised black pixels to 53. The fix gives a native popup its own window class with a stock `BLACK_BRUSH` and the default Windows procedure. Its layered, click-through, no-activation, tool-window and topmost behaviour is unchanged. No frame capture or repaint loop runs inside Dimmer.

## Test

Build `tests/DesktopChecks.csproj` in Release mode. Run `tests\bin\Release\net8.0-windows\DesktopChecks.exe --pixels` on one unlocked display. The test briefly shows five solid swatches. It verifies that the hit target belongs to the test before and after reading a single centre pixel of each swatch. No screenshots are saved. A 1% layer is created and clipped to the patch window before testing 25% and 50%. Closing the patch clears its shade. Use `--bounds` separately to exercise full coverage, resize repair and destruction.

The probe uses `DwmFlush` and [BitBlt with CAPTUREBLT](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-bitblt). To check that the window compositor is included, a separate translucent magenta test window must turn white into (255,128,255) and black into (127,0,127) within three channel levels. The test verifies restoration before drawing Dimmer. Both calibrations matched. A first placement near the screen edge failed the ownership check before measurement. The test now puts its swatches in the centre and explicitly orders its own windows.

| Source patch | Old 25% | Old 50% | Fixed 25% | Fixed 50% |
| --- | --- | --- | --- | --- |
| White (255,255,255) | 217,217,217 | 180,180,180 | 191,191,191 | 127,127,127 |
| Gray (128,128,128) | 122,122,122 | 117,117,117 | 96,96,96 | 64,64,64 |
| Black (0,0,0) | 26,26,26 | 53,53,53 | 0,0,0 | 0,0,0 |
| Warm (224,128,64) | 194,122,74 | 165,117,85 | 168,96,48 | 112,64,32 |
| Cool (48,96,192) | 62,98,170 | 77,101,149 | 36,72,144 | 24,48,96 |

Alpha was 64/255 and 128/255. Every fixed channel matched black compositing within two levels, monotonically decreased or stayed black, and returned to its original value after clear. Hit-testing continued to return the test surface and foreground focus stayed put. The separate 2% geometry check covered 3840 × 2160 including the 48-pixel taskbar strip and repaired stale bounds. A simulated early WinUI failure registered and cleared the recovery icon.

These are compositor samples from a standalone test built against production code on Spice-PC. They do not establish physical panel luminance, energy use, human acceptance, or the result on a second machine. Neither running installation was replaced for this measurement.
