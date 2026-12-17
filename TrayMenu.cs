using System;
using System.Drawing;
using System.Windows.Forms;

namespace Canopy.Dimmer;

internal static class TrayMenu
{
    internal static NotifyIcon Create(string title, Action toggle, Action clear, Action exit)
    {
        var menu = new ContextMenuStrip();
        menu.Items.Add("Open Dimmer", null, (_, _) => toggle());
        menu.Items.Add("Clear dimming", null, (_, _) => clear());
        menu.Items.Add("Exit", null, (_, _) => exit());
        var icon = new NotifyIcon
        {
            Icon = SystemIcons.Application,
            Text = title,
            ContextMenuStrip = menu
        };
        icon.MouseClick += (_, e) => { if (e.Button == MouseButtons.Left) toggle(); };
        icon.Visible = true;
        return icon;
    }

    internal static void Remove(NotifyIcon? icon)
    {
        if (icon is null) return;
        icon.Visible = false;
        icon.ContextMenuStrip?.Dispose();
        icon.Dispose();
    }
}
