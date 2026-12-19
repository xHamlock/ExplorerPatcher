#pragma once
#include <windows.h>

#ifdef __cplusplus
extern "C"
{
#endif

    // Starts the Sound panel module (the Windhawk mod "Refined Quick Settings and Sound") inside
    // explorer.exe and keeps it injected into ShellHost.exe. x64 only. Safe to call more than once.
    void EP_SoundPanel_Start(HMODULE hSelf);

    // Replaces the gear on the Control Center button with network + volume glyphs.
    void EP_SoundPanel_StartCcButton(void);

#ifdef __cplusplus
}
#endif
