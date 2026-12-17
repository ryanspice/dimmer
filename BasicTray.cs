using System;
using System.ComponentModel;
using System.Drawing;
using System.Windows.Forms;
using Microsoft.Win32;

namespace Canopy.Dimmer;

// Only used if Windows cannot supply the WinUI application factory at startup.
// Keep control of the shade available with the existing Windows Forms runtime.
internal sealed class BasicTray : ApplicationContext
{
    private readonly DimLayer layer = new();
    private readonly Form panel = new()
    {
        Text = "Dimmer (basic controls)", TopMost = true, ShowInTaskbar = false,
        FormBorderStyle = FormBorderStyle.FixedToolWindow, StartPosition = FormStartPosition.Manual,
        AutoScaleMode = AutoScaleMode.Dpi, AutoScaleDimensions = new SizeF(96, 96),
        ClientSize = new Size(328, 146), Padding = new Padding(12)
    };
    private readonly TrackBar slider = new()
    {
        Minimum = 0, Maximum = 75, TickFrequency = 5, Dock = DockStyle.Top,
        AccessibleName = "Dimming"
    };
    private readonly Label status = new() { Text = "Dimming off", Dock = DockStyle.Top, Height = 32 };
    private readonly NotifyIcon icon;
    private readonly ShellBroadcasts shell;
    private bool locked;
    private bool disposed;

    internal static void Run()
    {
        Application.EnableVisualStyles();
        using var context = new BasicTray();
        Application.Run(context);
    }

    internal BasicTray()
    {
        var off = new Button { Text = "Turn off", Dock = DockStyle.Bottom, Height = 32 };
        panel.Controls.AddRange(new Control[] { off, slider, status });
        panel.FormClosing += (_, e) =>
        {
            if (e.CloseReason != CloseReason.UserClosing) return;
            e.Cancel = true;
            panel.Hide();
        };
        off.Click += (_, _) => Clear();
        slider.ValueChanged += (_, _) => Apply();
        _ = panel.Handle; // marshal display/session events before the first open
        icon = TrayMenu.Create("Dimmer (basic controls)", Toggle, Clear, ExitThread);
        shell = new ShellBroadcasts(RefreshDisplay);
        SystemEvents.DisplaySettingsChanged += DisplayChanged;
        SystemEvents.PowerModeChanged += PowerChanged;
        SystemEvents.SessionSwitch += SessionChanged;
    }

    private void Toggle()
    {
        if (panel.Visible) { panel.Hide(); return; }
        Place();
        panel.Show();
        panel.Activate();
        Apply();
    }

    private void Place()
    {
        var area = (Screen.PrimaryScreen ?? Screen.FromPoint(Cursor.Position)).WorkingArea;
        panel.Location = new Point(Math.Max(area.Left, area.Right - panel.Width - 10),
                                   Math.Max(area.Top, area.Bottom - panel.Height - 10));
    }

    private void Apply()
    {
        if (locked || disposed) return;
        try
        {
            layer.Set(slider.Value, panel.Visible ? panel.Handle : IntPtr.Zero);
            status.Text = slider.Value == 0 ? "Dimming off" : $"Dimming {slider.Value}%";
        }
        catch (Win32Exception) { status.Text = "Display unavailable. Dimming cleared."; }
    }

    private void Clear() { slider.Value = 0; layer.Dispose(); }
    private void DisplayChanged(object? sender, EventArgs e) => RefreshDisplay();
    private void PowerChanged(object sender, PowerModeChangedEventArgs e)
    {
        if (e.Mode == PowerModes.Resume) RefreshDisplay();
    }

    private void Dispatch(Action action)
    {
        if (disposed) return;
        try { panel.BeginInvoke(new Action(() => { if (!disposed) action(); })); }
        catch (InvalidOperationException) when (disposed) { }
    }

    private void RefreshDisplay() => Dispatch(() => { if (panel.Visible) Place(); Apply(); });
    private void SessionChanged(object sender, SessionSwitchEventArgs e) => Dispatch(() =>
    {
        if (e.Reason == SessionSwitchReason.SessionLock) { locked = true; layer.Dispose(); }
        if (e.Reason == SessionSwitchReason.SessionUnlock) { locked = false; Apply(); }
    });

    protected override void Dispose(bool disposing)
    {
        if (disposing && !disposed)
        {
            disposed = true;
            SystemEvents.DisplaySettingsChanged -= DisplayChanged;
            SystemEvents.PowerModeChanged -= PowerChanged;
            SystemEvents.SessionSwitch -= SessionChanged;
            shell.Dispose();
            layer.Dispose();
            TrayMenu.Remove(icon);
            panel.Dispose();
        }
        base.Dispose(disposing);
    }
}
