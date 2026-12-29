using System;
using System.Runtime.InteropServices;

namespace Canopy.Dimmer;

internal static class Startup
{
    // The WinUI activation factory can fail before the application callback is entered.
    // Never start a second message loop after a partially initialized XAML application.
    internal static void Run(Action<Action> startWinUI, bool verifyHidden, Action startBasic)
    {
        const int ClassNotAvailable = unchecked((int)0x80040111);
        const int ClassNotRegistered = unchecked((int)0x80040154);
        bool entered = false;
        try
        {
            startWinUI(() => entered = true);
        }
        catch (COMException error) when (!entered && error.HResult is ClassNotAvailable or ClassNotRegistered)
        {
            if (verifyHidden) Environment.ExitCode = 4;
            else startBasic();
        }
    }
}
