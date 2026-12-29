using System;
using System.Diagnostics;
using System.Drawing;
using System.Runtime.InteropServices;
using System.Windows.Forms;

namespace Canopy.Dimmer;

// Interactive checks are opt-in. The target and shade are owned by this process.
// No synthetic input, display-mode changes, or manipulation of other windows.
internal static class DesktopChecks
{
    [STAThread]
    private static int Main(string[] args)
    {
        ApplicationConfiguration.Initialize();
        try
        {
            switch (args)
            {
                case ["--startup"]: CheckStartup(); break;
                case ["--pixels"]: OverlayChecks.Pixels(); break;
                case ["--bounds"]: OverlayChecks.Run(); break;
                case ["--sample"]: OverlayChecks.Sample(); break;
                case ["--input"]: return CheckInput();
                case ["--tray", var pid] when int.TryParse(pid, out int id):
                    using (var process = Process.GetProcessById(id))
                    {
                        Require(process.ProcessName == "Dimmer" &&
                                process.SessionId == Process.GetCurrentProcess().SessionId, "Unexpected process");
                        Require(TrayRegistered(id), "Shell did not return a Dimmer notification icon");
                    }
                    break;
                default: Console.Error.WriteLine("Use --startup, --tray <Dimmer PID>, --pixels, --bounds, --sample or --input"); return 2;
            }
            return 0;
        }
        catch (Exception e) { Console.Error.WriteLine(e); return 1; }
    }

    private static void Require(bool ok, string why)
    {
        if (!ok) throw new InvalidOperationException(why);
    }

    private static void CheckStartup()
    {
        static COMException Missing() => new("Injected missing factory", unchecked((int)0x80040111));
        int calls = 0;
        Startup.Run(enter => enter(), false, () => calls++);
        Require(calls == 0, "Basic controls on normal startup");
        Startup.Run(_ => throw Missing(), true, () => calls++);
        Require(calls == 0 && Environment.ExitCode == 4, "Hidden probe concealed failure");
        Environment.ExitCode = 0;
        bool propagated = false;
        try { Startup.Run(enter => { enter(); throw Missing(); }, false, () => calls++); }
        catch (COMException) { propagated = true; }
        Require(propagated && calls == 0, "Late failure swallowed");
        propagated = false;
        try { Startup.Run(_ => throw new COMException("Unrelated", unchecked((int)0x80004005)), false, () => calls++); }
        catch (COMException) { propagated = true; }
        Require(propagated && calls == 0, "Unrelated failure swallowed");
        static COMException Unregistered() => new("Injected unregistered class", unchecked((int)0x80040154));
        Startup.Run(_ => throw Unregistered(), true, () => calls++);
        Require(calls == 0 && Environment.ExitCode == 4, "Hidden probe concealed unregistered class");
        Environment.ExitCode = 0;
        propagated = false;
        try { Startup.Run(enter => { enter(); throw Unregistered(); }, false, () => calls++); }
        catch (COMException) { propagated = true; }
        Require(propagated && calls == 0, "Late unregistered class failure swallowed");
        int fallback = 0;
        Startup.Run(_ => throw Unregistered(), false, () => fallback++);
        Require(fallback == 1, "Unregistered startup class missed basic tray recovery");
        Console.WriteLine("PASS missing activation class fallback, hidden verification and late errors.");
        Startup.Run(_ => throw Missing(), false, () =>
        {
            calls++;
            using var basic = new BasicTray();
            using var timer = new Timer { Interval = 1500 };
            bool registered = false;
            timer.Tick += (_, _) =>
            {
                timer.Stop();
                registered = TrayRegistered(Environment.ProcessId);
                basic.ExitThread();
            };
            timer.Start();
            Application.Run(basic);
            Require(registered, "Basic tray icon missing");
        });
        Require(calls == 1, "Incorrect recovery count");
        Require(!TrayRegistered(Environment.ProcessId), "Basic tray left registered");
        Console.WriteLine("PASS startup, hidden failure, late/unrelated errors, injected recovery and shutdown.");
    }

    private static bool TrayRegistered(int pid)
    {
        bool found = false;
        // Dimmer creates a single Forms.NotifyIcon. .NET 8 assigns the first icon ID 1.
        EnumWindows((hwnd, _) =>
        {
            GetWindowThreadProcessId(hwnd, out uint owner);
            if (owner != pid) return true;
            var key = new IconKey { Size = Marshal.SizeOf<IconKey>(), Window = hwnd, Id = 1 };
            int hr = Shell_NotifyIconGetRect(ref key, out var r);
            if (hr < 0 || r.Right <= r.Left || r.Bottom <= r.Top) return true;
            Console.WriteLine($"Shell tray PID {pid}: {r.Left},{r.Top} to {r.Right},{r.Bottom}, HRESULT {hr}");
            found = true;
            return false;
        }, IntPtr.Zero);
        return found;
    }

    private static int CheckInput()
    {
        using var form = new Form
        {
            Text = "Dimmer input check", StartPosition = FormStartPosition.CenterScreen,
            ClientSize = new Size(390, 110), FormBorderStyle = FormBorderStyle.FixedToolWindow,
            TopMost = true, ShowInTaskbar = true
        };
        var button = new Button { Text = "Click through the 2% test shade", Dock = DockStyle.Fill };
        form.Controls.Add(button);
        using var shade = new DimLayer();
        using var timeout = new Timer { Interval = 45000 };
        bool hit = false, clicked = false;
        IntPtr before = IntPtr.Zero;
        Point center = default;
        form.Shown += (_, _) =>
        {
            center = button.PointToScreen(new Point(button.Width / 2, button.Height / 2));
            before = WindowFromPoint(center);
            if (before != button.Handle) { Console.Error.WriteLine("Button obscured at baseline"); form.Close(); return; }
            timeout.Start();
            shade.Set(2, IntPtr.Zero);
            hit = WindowFromPoint(center) == before;
            Console.WriteLine($"Native hit-test through shade: {hit}. Displays: {Screen.AllScreens.Length}.");
        };
        button.Click += (_, _) =>
        {
            clicked = hit && WindowFromPoint(center) == before;
            form.Close();
        };
        timeout.Tick += (_, _) => form.Close();
        form.FormClosing += (_, _) =>
        {
            timeout.Stop();
            shade.Dispose();
            Console.WriteLine($"Button click through shade: {clicked}. Target after clear: {WindowFromPoint(center) == before}.");
        };
        Application.Run(form);
        return clicked ? 0 : 1;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct IconKey { public int Size; public IntPtr Window; public uint Id; public Guid Guid; }
    [StructLayout(LayoutKind.Sequential)]
    private struct Rect { public int Left, Top, Right, Bottom; }
    private delegate bool Visit(IntPtr handle, IntPtr state);
    [DllImport("user32.dll")] private static extern bool EnumWindows(Visit visit, IntPtr state);
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint pid);
    [DllImport("user32.dll")] private static extern IntPtr WindowFromPoint(Point point);
    [DllImport("shell32.dll")] private static extern int Shell_NotifyIconGetRect(ref IconKey key, out Rect rect);
}
