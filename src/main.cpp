#include "app.h"

#include <shellapi.h>
#include <string>

int APIENTRY wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int)
{
    // The UI thread must be STA so the shell file picker can display.
    ComInit com(COINIT_APARTMENTTHREADED);
    const HRESULT mfStartupHr = MFStartup(MF_VERSION, MFSTARTUP_FULL);
    if (FAILED(mfStartupHr))
    {
        LogLine(L"MFStartup failed: 0x%08X", static_cast<unsigned>(mfStartupHr));
    }

    std::wstring initialPath;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv)
    {
        if (argc > 1 && argv[1] && argv[1][0] != L'\0')
        {
            initialPath = argv[1];
        }
        LocalFree(argv);
    }

    int result = 0;
    {
        App app(hInstance, std::move(initialPath));
        if (!app.Initialize())
        {
            MessageBoxW(nullptr,
                        L"LiteView 初始化失败。\n\n请确认系统为 Windows 10 1809 或更高版本。",
                        L"LiteView", MB_OK | MB_ICONERROR);
            result = 1;
        }
        else
        {
            result = app.Run();
        }
    }
    if (SUCCEEDED(mfStartupHr))
    {
        MFShutdown();
    }
    return result;
}
