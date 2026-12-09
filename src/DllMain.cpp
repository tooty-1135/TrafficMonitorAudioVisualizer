#include "Plugin.h"

// 由 AudioVisualizer.def 匯出。回傳全域靜態單例，宿主不會釋放。
extern "C" ITMPlugin* TMPluginGetInstance()
{
    return &av::AudioVisualizerPlugin::Instance();
}

// 不在 DllMain 中做任何初始化（執行緒、GDI+、COM/WinRT 都在 OnInitialize 或第一次需要時才啟動）。
// 本 DLL 靜態連結 CRT，所以也不呼叫 DisableThreadLibraryCalls。
BOOL APIENTRY DllMain(HMODULE, DWORD, LPVOID)
{
    return TRUE;
}
