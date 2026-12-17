using System;
using System.ComponentModel;
using System.Drawing;
using System.Linq;
using System.Runtime.InteropServices;
using System.Windows.Forms;

namespace Canopy.Dimmer;

// Only the centre pixel of each test-owned solid swatch is read. The probe
// calibration independently verifies whether the capture includes layered windows.
internal static partial class OverlayChecks
{
    private static readonly Color[] Swatches =
        { Color.White, Color.Gray, Color.Black, Color.FromArgb(224, 128, 64), Color.FromArgb(48, 96, 192) };
    private sealed class PatchWindow : Form
    {
        private readonly bool reference;
        internal PatchWindow(Rectangle bounds, bool reference)
        {
            this.reference = reference;
            Text = "Dimmer colour check";
            FormBorderStyle = FormBorderStyle.None;
            StartPosition = FormStartPosition.Manual;
            ShowInTaskbar = false;
            AutoScaleMode = AutoScaleMode.None;
            TopMost = true;
            Bounds = bounds;
            if (reference) { BackColor = Color.Magenta; Opacity = 0.5; }
        }
        protected override bool ShowWithoutActivation => true;
        protected override CreateParams CreateParams
        {
            get
            {
                var p = base.CreateParams;
                p.ExStyle |= 0x08000080;
                if (reference) p.ExStyle |= 0x00080020;
                return p;
            }
        }
        protected override void OnPaint(PaintEventArgs e)
        {
            if (reference) { e.Graphics.Clear(Color.Magenta); return; }
            for (int i = 0; i < Swatches.Length; i++)
            {
                using var brush = new SolidBrush(Swatches[i]);
                e.Graphics.FillRectangle(brush, i * 54, 0, 54, 54);
            }
        }
    }

    private static Color ReadSwatch(Form target, int index)
    {
        var point = target.PointToScreen(new Point(index * 54 + 27, 27));
        var hit = WindowFromPoint(point);
        Require(hit == target.Handle, $"Swatch {index} blocked. Null target={hit == IntPtr.Zero}, point={point}, patch={target.Bounds}, active={target.Visible}. No pixel read.");
        using var single = new Bitmap(1, 1, System.Drawing.Imaging.PixelFormat.Format24bppRgb);
        using (var graphics = Graphics.FromImage(single))
        {
            var dc = graphics.GetHdc();
            var source = GetDC(IntPtr.Zero);
            try
            {
                const uint SourceCopyWithLayers = 0x00CC0020 | 0x40000000;
                if (source == IntPtr.Zero || !BitBlt(dc, 0, 0, 1, 1, source, point.X, point.Y, SourceCopyWithLayers))
                    throw new Win32Exception();
            }
            finally
            {
                if (source != IntPtr.Zero) ReleaseDC(IntPtr.Zero, source);
                graphics.ReleaseHdc(dc);
            }
        }
        Require(WindowFromPoint(point) == target.Handle, "Target changed during sample.");
        return single.GetPixel(0, 0);
    }

    private static bool Near(Color actual, Color expected, int tolerance = 2) =>
        Math.Abs(actual.R - expected.R) <= tolerance && Math.Abs(actual.G - expected.G) <= tolerance &&
        Math.Abs(actual.B - expected.B) <= tolerance;

    private static Color Blend(Color original, Color paint, int alpha)
    {
        int Channel(int a, int b) => (int)Math.Round((a * (255 - alpha) + b * alpha) / 255d);
        return Color.FromArgb(Channel(original.R, paint.R), Channel(original.G, paint.G), Channel(original.B, paint.B));
    }

    // Clip the original process-owned shade to our swatches before using higher
    // levels. No external HWND is changed. The separate bounds check covers geometry.
    private static IntPtr Clip(DimLayer layer, Rectangle patch, Rectangle screen)
    {
        layer.Set(1, IntPtr.Zero);
        var pair = Inspect().Single();
        Require(pair.Value == screen, "Expected a full monitor layer");
        var box = new Rectangle(patch.Left - screen.Left, patch.Top - screen.Top, patch.Width, patch.Height);
        var region = CreateRectRgn(box.Left, box.Top, box.Right, box.Bottom);
        Require(region != IntPtr.Zero, "No test region");
        if (SetWindowRgn(pair.Key, region, true) == 0)
        {
            DeleteObject(region);
            throw new InvalidOperationException("Could not clip shade to test window");
        }
        return pair.Key;
    }

    internal static void Pixels()
    {
        Require(Screen.AllScreens.Length == 1 && Inspect().Count == 0, "Pixel probe needs one display and no test shades.");
        var screen = Screen.AllScreens[0];
        var area = screen.WorkingArea;
        var bounds = new Rectangle(area.Left + area.Width / 2 - 135, area.Top + area.Height / 2 - 27, 54 * Swatches.Length, 54);
        Require(area.Contains(bounds), "Test swatches would not fit");
        using var patch = new PatchWindow(bounds, false);
        using var calibration = new PatchWindow(bounds, true);
        using var layer = new DimLayer();
        using var tick = new Timer { Interval = 375 };
        Exception? failed = null;
        Color[]? zero = null, quarter = null, half = null, clear = null;
        IntPtr window = IntPtr.Zero;
        IntPtr foreground = IntPtr.Zero;
        int phase = 0;
        Color[] Read(string name)
        {
            Require(DwmFlush() == 0, "Desktop compositor not available");
            var values = Enumerable.Range(0, Swatches.Length).Select(i => ReadSwatch(patch, i)).ToArray();
            Console.WriteLine(name + "  " + string.Join(" ", values.Select(v => $"({v.R},{v.G},{v.B})")));
            return values;
        }
        void CheckLayer(int alpha)
        {
            Require(GetLayeredWindowAttributes(window, out _, out byte opacity, out uint flags) &&
                flags == 2 && opacity == alpha, "Unexpected layer opacity or keying");
            Require(GetForegroundWindow() == foreground, "Foreground changed during overlay check");
        }
        tick.Tick += (_, _) =>
        {
            tick.Stop();
            try
            {
                switch (phase++)
                {
                    case 0:
                        zero = Read("clear");
                        Require(zero.Select((v, i) => Near(v, Swatches[i])).All(b => b), "Baseline swatches do not match.");
                        calibration.Show();
                        SetWindowPos(calibration.Handle, new IntPtr(-1), bounds.Left, bounds.Top, bounds.Width, bounds.Height, 0x10 | 0x40);
                        calibration.Update();
                        break;
                    case 1:
                        var reference = Read("50% magenta control");
                        Require(reference.Select((v, i) => Near(v, Blend(Swatches[i], Color.Magenta, 127), 3)).All(b => b),
                            "CAPTUREBLT did not reproduce the independent reference layer.");
                        calibration.Hide();
                        break;
                    case 2:
                        var restored = Read("control removed");
                        Require(restored.Select((v, i) => Near(v, zero![i])).All(b => b), "Reference did not clear.");
                        foreground = GetForegroundWindow();
                        window = Clip(layer, patch.Bounds, screen.Bounds);
                        layer.Set(25, IntPtr.Zero);
                        break;
                    case 3:
                        CheckLayer(64);
                        quarter = Read("25% black, alpha 64");
                        layer.Set(50, IntPtr.Zero);
                        break;
                    case 4:
                        CheckLayer(128);
                        half = Read("50% black, alpha 128");
                        layer.Set(0, IntPtr.Zero);
                        break;
                    case 5:
                        clear = Read("shade cleared");
                        Require(!IsWindow(window) && Inspect().Count == 0, "Shade not destroyed");
                        patch.Close();
                        return;
                }
                tick.Start();
            }
            catch (Exception error) { failed = error; layer.Dispose(); calibration.Hide(); patch.Close(); }
        };
        patch.Shown += (_, _) =>
        {
            SetWindowPos(patch.Handle, new IntPtr(-1), bounds.Left, bounds.Top, bounds.Width, bounds.Height, 0x10 | 0x40);
            patch.Update();
            Console.WriteLine($"Test patch {patch.Bounds}, display {screen.Bounds}, DPI {patch.DeviceDpi}");
            tick.Start();
        };
        patch.FormClosing += (_, _) => { tick.Stop(); layer.Dispose(); };
        try { Application.Run(patch); }
        finally { tick.Stop(); layer.Dispose(); }
        if (failed != null) throw new InvalidOperationException("Pixel measurement interrupted", failed);
        if (zero == null || quarter == null || half == null || clear == null)
            throw new InvalidOperationException("Colour check cancelled");
        Require(clear.Select((v, i) => Near(v, zero[i])).All(x => x), "Pixels did not restore.");
        Console.WriteLine("PASS reference, click-through hit tests, no activation and exact clear within tolerance.");
        for (int i = 0; i < zero.Length; i++)
        {
            Require(Near(quarter[i], Blend(zero[i], Color.Black, 64)) && Near(half[i], Blend(zero[i], Color.Black, 128)),
                $"Swatch {i} does not match neutral black compositing");
            Require(zero[i].R >= quarter[i].R && quarter[i].R >= half[i].R &&
                    zero[i].G >= quarter[i].G && quarter[i].G >= half[i].G &&
                    zero[i].B >= quarter[i].B && quarter[i].B >= half[i].B, "Non-monotonic channel");
        }
        Console.WriteLine("PASS neutral black, monotonic channels and no tint within two RGB levels.");
    }

    [DllImport("user32.dll")] private static extern IntPtr WindowFromPoint(Point point);
    [DllImport("user32.dll")] private static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] private static extern IntPtr GetDC(IntPtr window);
    [DllImport("user32.dll")] private static extern int ReleaseDC(IntPtr window, IntPtr dc);
    [DllImport("gdi32.dll", SetLastError = true)] private static extern bool BitBlt(IntPtr dst, int x, int y, int width, int height, IntPtr src, int sx, int sy, uint op);
    [DllImport("gdi32.dll")] private static extern IntPtr CreateRectRgn(int left, int top, int right, int bottom);
    [DllImport("gdi32.dll")] private static extern bool DeleteObject(IntPtr obj);
    [DllImport("user32.dll")] private static extern int SetWindowRgn(IntPtr window, IntPtr region, bool redraw);
    [DllImport("dwmapi.dll")] private static extern int DwmFlush();
}
