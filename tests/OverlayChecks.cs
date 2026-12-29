using System;
using System.Collections.Generic;
using System.Drawing;
using System.Linq;
using System.Runtime.InteropServices;
using System.Windows.Forms;

namespace Canopy.Dimmer;

// Observe this test thread's own production DimLayer windows only. No resolution,
// hardware brightness, taskbar setting or third-party window is changed.
internal static partial class OverlayChecks
{
    private const int Passive = 0x00080000 | 0x20 | 0x08000000 | 0x80;
    private static void Require(bool pass, string message)
    {
        if (!pass) throw new InvalidOperationException(message);
    }

    private static Dictionary<IntPtr, Rectangle> Inspect()
    {
        var windows = new Dictionary<IntPtr, Rectangle>();
        EnumThreadWindows(GetCurrentThreadId(), (window, _) =>
        {
            if ((GetWindowLongW(window, -20) & Passive) == Passive && IsWindowVisible(window) &&
                GetWindowRect(window, out var r))
                windows.Add(window, Rectangle.FromLTRB(r.Left, r.Top, r.Right, r.Bottom));
            return true;
        }, IntPtr.Zero);
        return windows;
    }

    private static void VerifyBounds(Dictionary<IntPtr, Rectangle> windows)
    {
        var screens = Screen.AllScreens;
        Require(screens.Length > 0 && screens.Length == windows.Count, "Unexpected layer count");
        foreach (var screen in screens)
        {
            Require(windows.Values.Contains(screen.Bounds), "Layer does not cover the complete monitor");
            Console.WriteLine($"Full monitor {screen.Bounds}, work area {screen.WorkingArea}");
        }
        foreach (var window in windows.Keys)
        {
            Require(GetLayeredWindowAttributes(window, out _, out byte opacity, out uint flags) &&
                    (flags & 2) != 0 && opacity == 5, "Incorrect opacity for 2% shade");
        }
    }

    internal static void Run()
    {
        using var layer = new DimLayer();
        Require(Inspect().Count == 0, "Unexpected initial shade");
        int settingsEvents = 0;
        using var sink = new ShellBroadcasts(() => { settingsEvents++; layer.Set(2, IntPtr.Zero); });
        layer.Set(2, IntPtr.Zero);
        var before = Inspect();
        VerifyBounds(before);
        foreach (var (window, bounds) in before)
            Require(SetWindowPos(window, IntPtr.Zero, bounds.X, bounds.Y, bounds.Width / 2, bounds.Height / 2,
                0x0004 | 0x0010 | 0x0200), "Could not inject stale bounds into the test layer");
        var stale = Inspect();
        Require(before.All(x => stale.TryGetValue(x.Key, out var bounds) && bounds.Size != x.Value.Size), "No stale bounds");
        // Only this test sink receives WM_SETTINGCHANGE. No OS setting is written.
        SendMessageW(sink.Handle, 0x001A, IntPtr.Zero, IntPtr.Zero);
        Require(settingsEvents == 1, "The test sink did not process the notification");
        var restored = Inspect();
        VerifyBounds(restored);
        Require(before.All(x => restored.TryGetValue(x.Key, out var value) && value == x.Value),
            "Unexpected replacement or stale layer");
        layer.Set(0, IntPtr.Zero);
        Require(Inspect().Count == 0 && before.Keys.All(h => !IsWindow(h)), "Layer survived clear");
        Console.WriteLine("PASS full bounds, passive style, alpha 5/255, stale bounds repair and destruction.");
    }

    // Optional single A/B/A run. Only our own process counters are sampled.
    // Exclude layer creation and destruction from the steady-state intervals.
    internal static void Sample()
    {
        using var layer = new DimLayer();
        using var self = System.Diagnostics.Process.GetCurrentProcess();
        using var timer = new Timer { Interval = 5000 };
        var counts = new[] { 2, 4, 2 };
        var clock = new System.Diagnostics.Stopwatch();
        int phase = 0, sample = 0;
        long working = 0, privateBytes = 0;
        TimeSpan start = default;
        Exception? failure = null;
        var screen = Screen.AllScreens;
        Require(screen.Length > 0 && Inspect().Count == 0, "Unexpected initial display state");
        void Begin()
        {
            layer.Set(phase == 1 ? 2 : 0, IntPtr.Zero);
            if (phase == 1) VerifyBounds(Inspect());
            else Require(Inspect().Count == 0, "Unexpected shade in the control interval");
            sample = 0;
            working = privateBytes = 0;
            self.Refresh();
            start = self.TotalProcessorTime;
            clock.Restart();
            timer.Start();
        }
        timer.Tick += (_, _) =>
        {
            try
            {
                self.Refresh();
                working += self.WorkingSet64;
                privateBytes += self.PrivateMemorySize64;
                if (++sample < counts[phase]) return;
                timer.Stop();
                clock.Stop();
                double cpu = (self.TotalProcessorTime - start).TotalSeconds;
                double mib = sample * 1048576d;
                Console.WriteLine(FormattableString.Invariant(
                    $"phase={phase} shade={(phase == 1 ? 2 : 0)} elapsed_s={clock.Elapsed.TotalSeconds:F4} cpu_s={cpu:F7} working_MiB={working / mib:F3} private_MiB={privateBytes / mib:F3} samples={sample}"));
                Require(screen.Select(x => x.Bounds).SequenceEqual(Screen.AllScreens.Select(x => x.Bounds)),
                        "Display bounds changed during sampling");
                if (phase == 1) VerifyBounds(Inspect());
                if (++phase == counts.Length) Application.ExitThread();
                else Begin();
            }
            catch (Exception ex)
            {
                failure = ex;
                timer.Stop();
                Application.ExitThread();
            }
        };
        Console.WriteLine($"DesktopChecks PID {self.Id}, AC status {SystemInformation.PowerStatus.PowerLineStatus}");
        _ = self.WorkingSet64;
        _ = self.PrivateMemorySize64;
        Require(Inspect().Count == 0, "Unexpected initial layer");
        Begin();
        try { Application.Run(); }
        finally { timer.Stop(); layer.Set(0, IntPtr.Zero); }
        if (failure != null) throw new InvalidOperationException("Sample failed", failure);
        Require(phase == counts.Length && Inspect().Count == 0, "Incomplete run or uncleared layer");
        Console.WriteLine($"PASS clear, AC status {SystemInformation.PowerStatus.PowerLineStatus}.");
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Rect { public int Left, Top, Right, Bottom; }
    private delegate bool Visit(IntPtr handle, IntPtr state);
    [DllImport("kernel32.dll")] private static extern uint GetCurrentThreadId();
    [DllImport("user32.dll")] private static extern bool EnumThreadWindows(uint id, Visit visit, IntPtr state);
    [DllImport("user32.dll")] private static extern bool IsWindowVisible(IntPtr window);
    [DllImport("user32.dll")] private static extern bool IsWindow(IntPtr window);
    [DllImport("user32.dll")] private static extern bool GetWindowRect(IntPtr window, out Rect bounds);
    [DllImport("user32.dll")] private static extern int GetWindowLongW(IntPtr window, int index);
    [DllImport("user32.dll")] private static extern bool GetLayeredWindowAttributes(IntPtr w, out uint key, out byte alpha, out uint flags);
    [DllImport("user32.dll")] private static extern IntPtr SendMessageW(IntPtr w, uint message, IntPtr a, IntPtr b);
    [DllImport("user32.dll")] private static extern bool SetWindowPos(IntPtr w, IntPtr after, int x, int y, int width, int height, uint flags);
}
