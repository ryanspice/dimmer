using System;
using System.Runtime.InteropServices;
using System.Threading;
using Microsoft.UI.Dispatching;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.Win32;
using Windows.Graphics;
using Forms = System.Windows.Forms;

namespace Canopy.Dimmer;

internal static class Program
{
    [STAThread]
    private static void Main(string[] args)
    {
        using var owner = new Mutex(true, @"Local\Canopy.Dimmer", out bool first);
        if (!first) return;
        WinRT.ComWrappersSupport.InitializeComWrappers();
        Application.Start(initialization =>
        {
            SynchronizationContext.SetSynchronizationContext(
                new DispatcherQueueSynchronizationContext(DispatcherQueue.GetForCurrentThread()));
            _ = new App(Array.Exists(args, value => value == "--verify-hidden"));
        });
    }
}

public partial class App : Application
{
    private readonly DimLayer layer = new();
    private Window? panel;
    private DispatcherQueue? queue;
    private Forms.NotifyIcon? tray;
    private Slider? slider;
    private TextBlock? status;
    private int shade;
    private bool closing;
    private bool locked;
    private ShellBroadcasts? shell;

    private readonly bool verifyHidden;

    public App(bool verifyHidden)
    {
        this.verifyHidden = verifyHidden;
        InitializeComponent();
    }

    protected override void OnLaunched(LaunchActivatedEventArgs args)
    {
        queue = DispatcherQueue.GetForCurrentThread();
        if (verifyHidden)
        {
            // No screen dimming, activation, tray icon, settings changes, or visible window.
            try
            {
                panel = CreatePanel();
                if (panel.AppWindow.IsVisible || !DimLayer.ProbeHidden()) Environment.ExitCode = 2;
            }
            catch (Exception) { Environment.ExitCode = 2; }
            finally
            {
                closing = true;
                panel?.Close();
                Exit();
            }
            return;
        }
        tray = new Forms.NotifyIcon { Icon = System.Drawing.SystemIcons.Application, Text = "Canopy Dimmer", Visible = true };
        var menu = new Forms.ContextMenuStrip();
        menu.Items.Add("Open Dimmer", null, (_, _) => queue.TryEnqueue(Toggle));
        menu.Items.Add("Clear dimming", null, (_, _) => queue.TryEnqueue(Reset));
        menu.Items.Add("Exit", null, (_, _) => queue.TryEnqueue(Shutdown));
        tray.ContextMenuStrip = menu;
        tray.MouseClick += (_, e) =>
        {
            if (e.Button == Forms.MouseButtons.Left) queue.TryEnqueue(Toggle);
        };
        shell = new ShellBroadcasts(RefreshDisplay);
        SystemEvents.DisplaySettingsChanged += DisplayChanged;
        SystemEvents.PowerModeChanged += PowerChanged;
        SystemEvents.SessionSwitch += SessionChanged;
    }

    private void Toggle()
    {
        if (closing) return;
        if (panel?.AppWindow.IsVisible == true) { panel.AppWindow.Hide(); return; }
        panel ??= CreatePanel();
        MovePanel();
        panel.AppWindow.Show();
        panel.Activate();
        UpdateLayer();
    }

    private Window CreatePanel()
    {
        var window = new Window { Title = "Canopy Dimmer", SystemBackdrop = new MicaBackdrop() };
        var presenter = OverlappedPresenter.Create();
        presenter.SetBorderAndTitleBar(true, false);
        presenter.IsResizable = presenter.IsMaximizable = presenter.IsMinimizable = false;
        presenter.IsAlwaysOnTop = true;
        window.AppWindow.SetPresenter(presenter);
        window.AppWindow.IsShownInSwitchers = false;
        window.AppWindow.Closing += (_, e) =>
        {
            if (closing) return;
            e.Cancel = true;
            window.AppWindow.Hide();
        };
        var body = new StackPanel { Padding = new Thickness(16), Spacing = 8 };
        body.Children.Add(new TextBlock { Text = "Display dimming", FontSize = 23 });
        slider = new Slider { Header = "Dimming", Minimum = 0, Maximum = 75, StepFrequency = 1, Value = shade };
        status = new TextBlock { Text = shade == 0 ? "Off" : shade + "%", TextWrapping = TextWrapping.Wrap };
        body.Children.Add(slider);
        body.Children.Add(status);
        slider.ValueChanged += (_, e) => { shade = (int)e.NewValue; UpdateLayer(); };
        var off = new Button { Content = "Turn off" };
        off.Click += (_, _) => Reset();
        body.Children.Add(off);
        window.Content = body;
        return window;
    }

    private void MovePanel()
    {
        if (panel is null) return;
        var taskbar = FindWindow("Shell_TrayWnd", null);
        var screen = taskbar == IntPtr.Zero ? (Forms.Screen.PrimaryScreen ?? Forms.Screen.FromPoint(Forms.Cursor.Position))
                                           : Forms.Screen.FromHandle(taskbar);
        var area = screen.WorkingArea;
        var handle = WinRT.Interop.WindowNative.GetWindowHandle(panel);
        if (Forms.Screen.FromHandle(handle).DeviceName != screen.DeviceName)
            panel.AppWindow.MoveAndResize(new RectInt32(area.Left + area.Width / 2, area.Top + area.Height / 2, 1, 1));
        var scale = Math.Max(1, GetDpiForWindow(handle) / 96d);
        int Dip(int value) => (int)Math.Round(value * scale);
        int pad = Dip(10);
        int width = Math.Min(Dip(340), Math.Max(1, area.Width - 2 * pad));
        int height = Math.Min(Dip(210), Math.Max(1, area.Height - 2 * pad));
        int x = area.Left > screen.Bounds.Left ? area.Left + pad : area.Right - pad - width;
        int y = area.Top > screen.Bounds.Top ? area.Top + pad : area.Bottom - pad - height;
        var w = panel.AppWindow;
        if (w.Position.X != x || w.Position.Y != y || w.Size.Width != width || w.Size.Height != height)
            w.MoveAndResize(new RectInt32(x, y, width, height));
    }

    private void DisplayChanged(object? sender, EventArgs args) => RefreshDisplay();

    private void PowerChanged(object? sender, PowerModeChangedEventArgs args)
    {
        if (args.Mode == PowerModes.Resume) RefreshDisplay();
    }

    private void RefreshDisplay() =>
        queue?.TryEnqueue(() =>
        {
            if (closing || locked) return;
            if (panel?.AppWindow.IsVisible == true) MovePanel();
            UpdateLayer();
        });

    private void SessionChanged(object? sender, SessionSwitchEventArgs args) =>
        queue?.TryEnqueue(() =>
        {
            if (closing) return;
            if (args.Reason == SessionSwitchReason.SessionLock) { locked = true; layer.Dispose(); }
            if (args.Reason == SessionSwitchReason.SessionUnlock) { locked = false; RefreshDisplay(); }
        });

    private void UpdateLayer()
    {
        if (closing || locked) return;
        try
        {
            var handle = panel?.AppWindow.IsVisible == true
                ? WinRT.Interop.WindowNative.GetWindowHandle(panel)
                : IntPtr.Zero;
            layer.Set(shade, handle);
            if (status is not null) status.Text = shade == 0 ? "Off" : shade + "%";
        }
        catch (System.ComponentModel.Win32Exception)
        {
            if (status is not null) status.Text = "Could not dim this display. Dimming was cleared.";
        }
    }

    private void Reset()
    {
        shade = 0;
        if (slider is not null) slider.Value = 0;
        UpdateLayer();
    }

    private void Shutdown()
    {
        closing = true;
        SystemEvents.DisplaySettingsChanged -= DisplayChanged;
        SystemEvents.PowerModeChanged -= PowerChanged;
        SystemEvents.SessionSwitch -= SessionChanged;
        shell?.Dispose();
        layer.Dispose();
        if (tray is not null)
        {
            tray.Visible = false;
            tray.ContextMenuStrip?.Dispose();
            tray.Dispose();
        }
        panel?.Close();
        Exit();
    }

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern IntPtr FindWindow(string className, string? title);
    [DllImport("user32.dll")]
    private static extern uint GetDpiForWindow(IntPtr window);
}
