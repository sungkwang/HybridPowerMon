// Test harness: loads HybridPowerMon.dll like TrafficMonitor does and prints the item values once per second.
// Usage: harness.exe <path-to-dll> <seconds>
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include "PluginInterface.h"

typedef ITMPlugin* (*PFN_GetInstance)();

int wmain(int argc, wchar_t** argv) {
    if (argc < 3) { fwprintf(stderr, L"usage: harness <dll> <seconds>\n"); return 2; }
    HMODULE dll = LoadLibraryW(argv[1]);
    if (!dll) { fwprintf(stderr, L"LoadLibrary failed: %lu\n", GetLastError()); return 1; }
    auto get = reinterpret_cast<PFN_GetInstance>(GetProcAddress(dll, "TMPluginGetInstance"));
    if (!get) { fwprintf(stderr, L"TMPluginGetInstance not exported\n"); return 1; }
    ITMPlugin* plugin = get();
    wprintf(L"plugin: %s %s (API %d)\n", plugin->GetInfo(ITMPlugin::TMI_NAME), plugin->GetInfo(ITMPlugin::TMI_VERSION), plugin->GetAPIVersion());
    const int seconds = _wtoi(argv[2]);
    for (int s = 0; s < seconds; ++s) {
        plugin->DataRequired();
        SYSTEMTIME st; GetLocalTime(&st);
        wprintf(L"%02d:%02d:%02d  %-12s", st.wHour, st.wMinute, st.wSecond, plugin->GetTooltipInfo() + 12);
        for (int i = 0; IPluginItem* item = plugin->GetItem(i); ++i) wprintf(L" | %s", item->GetItemValueText());
        wprintf(L"\n");
        fflush(stdout);
        Sleep(1000);
    }
    return 0;
}
