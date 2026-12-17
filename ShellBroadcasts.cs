using System;
using System.Runtime.InteropServices;
using Forms = System.Windows.Forms;

namespace Canopy.Dimmer;

// Explorer broadcasts TaskbarCreated to top-level windows, not HWND_MESSAGE listeners.
// This sink has no UI and receives no scheduled messages from the app.
internal sealed class ShellBroadcasts : Forms.NativeWindow, IDisposable
{
    private readonly int taskbarCreated = RegisterWindowMessage("TaskbarCreated");
    private readonly Action refresh;

    internal ShellBroadcasts(Action refresh)
    {
        this.refresh = refresh;
        CreateHandle(new Forms.CreateParams
        {
            Caption = "Canopy Dimmer display notifications",
            Style = unchecked((int)0x80000000),
            ExStyle = 0x08000080 // no-activate, tool window; kept hidden
        });
    }

    protected override void WndProc(ref Forms.Message message)
    {
        if (message.Msg == 0x001A || (taskbarCreated != 0 && message.Msg == taskbarCreated))
            refresh();
        base.WndProc(ref message);
    }

    public void Dispose() => DestroyHandle();

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern int RegisterWindowMessage(string message);
}
