using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using Forms = System.Windows.Forms;

namespace Canopy.Dimmer;

// Keep composition passive: one static black surface per monitor, no capture, polling, or paint loop.
internal sealed class DimLayer : IDisposable
{
    private const uint Passive = 0x00080000 | 0x00000020 | 0x08000000 | 0x00000080; // layered, click-through, no activate, tool window
    // SS_BLACKRECT uses a system shade (observed RGB 105/105/105), which
    // brightens black pixels. The default window procedure fills the client area
    // with this class's explicit BLACK_BRUSH on creation, exposure and resize.
    private const uint Popup = 0x80000000;
    private static readonly Lazy<string> BlackSurface = new(RegisterBlackSurface);

    private static string RegisterBlackSurface()
    {
        const string name = "Canopy.Dimmer.BlackSurface.v1";
        const int BlackBrush = 4;
        var windowClass = new WindowClass
        {
            Style = 0x0001 | 0x0002, // CS_VREDRAW | CS_HREDRAW
            WindowProc = NativeLibrary.GetExport(GetModuleHandle("user32.dll"), "DefWindowProcW"),
            Instance = GetModuleHandle(null),
            Background = GetStockObject(BlackBrush),
            ClassName = name
        };
        if (windowClass.Background == IntPtr.Zero || RegisterClass(ref windowClass) == 0)
            throw new System.ComponentModel.Win32Exception();
        // Class registration and the stock brush both live for the process lifetime.
        return name;
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct WindowClass
    {
        public uint Style;
        public IntPtr WindowProc;
        public int ClassExtra, WindowExtra;
        public IntPtr Instance, Icon, Cursor, Background, MenuName;
        public string ClassName;
    }

    [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern ushort RegisterClass(ref WindowClass windowClass);
    [DllImport("gdi32.dll")] private static extern IntPtr GetStockObject(int index);

    private const uint ShowWithoutActivation = 0x0010 | 0x0040 | 0x0200;
    private static readonly IntPtr TopMost = new(-1);
    private readonly Dictionary<string, IntPtr> windows = new(StringComparer.OrdinalIgnoreCase);

    internal void Set(int shadePercent, IntPtr flyout)
    {
        if (shadePercent <= 0) { Dispose(); return; }
        byte opacity = (byte)Math.Round(Math.Clamp(shadePercent, 0, 75) * 255 / 100d);
        var active = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        try
        {
            foreach (var screen in Forms.Screen.AllScreens)
            {
                active.Add(screen.DeviceName);
                if (!windows.TryGetValue(screen.DeviceName, out var layer))
                {
                    layer = CreateWindowEx(Passive, BlackSurface.Value, "", Popup,
                        0, 0, 1, 1, IntPtr.Zero, IntPtr.Zero, GetModuleHandle(null), IntPtr.Zero);
                    if (layer == IntPtr.Zero) throw new System.ComponentModel.Win32Exception();
                    windows.Add(screen.DeviceName, layer);
                }
                var rect = screen.Bounds; // include the taskbar; WorkingArea is only for controls.
                if (!SetLayeredWindowAttributes(layer, 0, opacity, 2) ||
                    !SetWindowPos(layer, TopMost, rect.X, rect.Y, rect.Width, rect.Height, ShowWithoutActivation))
                    throw new System.ComponentModel.Win32Exception();
            }
            foreach (string name in new List<string>(windows.Keys))
                if (!active.Contains(name)) { DestroyWindow(windows[name]); windows.Remove(name); }
            if (flyout != IntPtr.Zero)
                SetWindowPos(flyout, TopMost, 0, 0, 0, 0, 0x1 | 0x2 | 0x10 | 0x200);
        }
        catch { Dispose(); throw; }
    }

    internal static bool ProbeHidden()
    {
        var window = CreateWindowEx(Passive, BlackSurface.Value, "", Popup,
            0, 0, 1, 1, IntPtr.Zero, IntPtr.Zero, GetModuleHandle(null), IntPtr.Zero);
        if (window == IntPtr.Zero) return false;
        try { return SetLayeredWindowAttributes(window, 0, 32, 2) && !IsWindowVisible(window); }
        finally { DestroyWindow(window); }
    }

    [DllImport("user32.dll")]
    private static extern bool IsWindowVisible(IntPtr handle);

    public void Dispose()
    {
        foreach (var handle in windows.Values) DestroyWindow(handle);
        windows.Clear();
    }

    [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern IntPtr CreateWindowEx(uint extended, string className, string name, uint style, int x, int y, int width, int height, IntPtr parent, IntPtr menu, IntPtr instance, IntPtr param);
    [DllImport("user32.dll", SetLastError = true)]
    private static extern bool SetWindowPos(IntPtr handle, IntPtr after, int x, int y, int width, int height, uint flags);
    [DllImport("user32.dll", SetLastError = true)]
    private static extern bool SetLayeredWindowAttributes(IntPtr handle, uint key, byte alpha, uint flags);
    [DllImport("user32.dll")]
    private static extern bool DestroyWindow(IntPtr handle);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)]
    private static extern IntPtr GetModuleHandle(string? name);
}
