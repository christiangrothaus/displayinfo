// Target Windows 10 before any header: Node's headers can pull in libuv, which defaults to Vista and hides the display config APIs
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#undef WINVER
#define WINVER 0x0A00

#include <node.h>
#include <node_buffer.h>
#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <cstdio>
#include <string>
#include <vector>

using namespace v8;
using namespace std;

namespace displayinfo {
    // A Windows API that failed, thrown to JS as an Error naming the API and its error code
    struct ApiError {
        const char* api;
        long code;
    };

    struct DisplayHdrInfo {
        bool isHdr;
        // Peak luminance of the display in nits, as reported by its driver
        float maxLuminance;
        // Luminance Windows renders SDR white at in HDR mode ("SDR content brightness"), in nits
        float sdrWhiteLevel;
        // Set when the DisplayConfig API failed, so sdrWhiteLevel is unknown but the DXGI values are still valid
        bool hasSdrWhiteLevelError;
        ApiError sdrWhiteLevelError;
    };

    // DISPLAYCONFIG_SDR_WHITE_LEVEL reports multiples of 80 nits, scaled by 1000
    static const float SDR_WHITE_LEVEL_SCALE = 80.0f / 1000.0f;

    // QueryDisplayConfig fails with ERROR_INSUFFICIENT_BUFFER when the displays change between the two calls
    static const int QUERY_DISPLAY_CONFIG_ATTEMPTS = 2;

    static string FormatApiError(const ApiError& error) {
        char code[16];
        snprintf(code, sizeof(code), "0x%08lX", static_cast<unsigned long>(error.code));
        return string(error.api) + " failed with " + code;
    }

    // A JS Error naming the API and its error code, with the code (as unsigned) in its `code` property
    static Local<Value> CreateApiError(Isolate* isolate, const ApiError& error) {
        Local<Context> context = isolate->GetCurrentContext();
        Local<Value> jsError = Exception::Error(String::NewFromUtf8(isolate, FormatApiError(error).c_str()).ToLocalChecked());
        jsError.As<Object>()->Set(context, String::NewFromUtf8(isolate, "code").ToLocalChecked(),
            Number::New(isolate, static_cast<double>(static_cast<unsigned long>(error.code)))).Check();
        return jsError;
    }

    static bool GetSdrWhiteLevel(const wchar_t* gdiDeviceName, float& sdrWhiteLevel) {
        vector<DISPLAYCONFIG_PATH_INFO> paths;
        vector<DISPLAYCONFIG_MODE_INFO> modes;
        UINT32 pathCount = 0;
        LONG result = ERROR_SUCCESS;
        for (int attempt = 0; attempt < QUERY_DISPLAY_CONFIG_ATTEMPTS; attempt++) {
            UINT32 modeCount = 0;
            result = GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount);
            if (result != ERROR_SUCCESS) throw ApiError{ "GetDisplayConfigBufferSizes", result };

            paths.resize(pathCount);
            modes.resize(modeCount);
            result = QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount, modes.data(), NULL);
            if (result != ERROR_INSUFFICIENT_BUFFER) break;
        }
        if (result != ERROR_SUCCESS) throw ApiError{ "QueryDisplayConfig", result };

        for (UINT32 i = 0; i < pathCount; i++) {
            DISPLAYCONFIG_SOURCE_DEVICE_NAME source = {};
            source.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
            source.header.size = sizeof(source);
            source.header.adapterId = paths[i].sourceInfo.adapterId;
            source.header.id = paths[i].sourceInfo.id;
            if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS) continue;
            if (wcscmp(source.viewGdiDeviceName, gdiDeviceName) != 0) continue;

            DISPLAYCONFIG_SDR_WHITE_LEVEL whiteLevel = {};
            whiteLevel.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SDR_WHITE_LEVEL;
            whiteLevel.header.size = sizeof(whiteLevel);
            whiteLevel.header.adapterId = paths[i].targetInfo.adapterId;
            whiteLevel.header.id = paths[i].targetInfo.id;
            result = DisplayConfigGetDeviceInfo(&whiteLevel.header);
            if (result != ERROR_SUCCESS) throw ApiError{ "DisplayConfigGetDeviceInfo(SDR_WHITE_LEVEL)", result };

            sdrWhiteLevel = whiteLevel.SDRWhiteLevel * SDR_WHITE_LEVEL_SCALE;
            return true;
        }

        return false;
    }

    static bool GetMonitorHdrInfo(HMONITOR monitor, DisplayHdrInfo& info) {
        using Microsoft::WRL::ComPtr;

        // A new factory each time, an existing one doesn't see display changes made after it was created
        ComPtr<IDXGIFactory1> factory;
        HRESULT factoryResult = CreateDXGIFactory1(IID_PPV_ARGS(&factory));
        if (FAILED(factoryResult)) throw ApiError{ "CreateDXGIFactory1", factoryResult };

        ComPtr<IDXGIAdapter1> adapter;
        for (UINT adapterIndex = 0; factory->EnumAdapters1(adapterIndex, &adapter) != DXGI_ERROR_NOT_FOUND; adapterIndex++) {
            ComPtr<IDXGIOutput> output;
            for (UINT outputIndex = 0; adapter->EnumOutputs(outputIndex, &output) != DXGI_ERROR_NOT_FOUND; outputIndex++) {
                ComPtr<IDXGIOutput6> output6;
                DXGI_OUTPUT_DESC1 desc;
                if (FAILED(output.As(&output6)) || FAILED(output6->GetDesc1(&desc)) || desc.Monitor != monitor) continue;

                info.isHdr = desc.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
                info.maxLuminance = desc.MaxLuminance;
                try {
                    return GetSdrWhiteLevel(desc.DeviceName, info.sdrWhiteLevel);
                }
                catch (const ApiError& error) {
                    // The DisplayConfig API fails while displays sleep or change, over Remote Desktop and on drivers
                    // without the SDR white level; the DXGI values are still valid, so return them without it
                    info.hasSdrWhiteLevelError = true;
                    info.sdrWhiteLevelError = error;
                    return true;
                }
            }
        }

        return false;
    }

    // getDisplayHdrInfo(windowHandle: Buffer) => { isHdr, maxLuminance, sdrWhiteLevel?, sdrWhiteLevelError? } | undefined
    // Reports the display the window is on, undefined when Windows doesn't report it. When only the DisplayConfig
    // API fails, sdrWhiteLevel is left out and sdrWhiteLevelError holds the Error it would have thrown.
    static void GetDisplayHdrInfo(const FunctionCallbackInfo<Value>& info) {
        Isolate* isolate = info.GetIsolate();

        if (info.Length() < 1 || !node::Buffer::HasInstance(info[0]) || node::Buffer::Length(info[0]) < sizeof(HWND)) {
            isolate->ThrowException(Exception::TypeError(
                String::NewFromUtf8(isolate, "Expected a native window handle").ToLocalChecked()));
            return;
        }

        HWND window = *reinterpret_cast<HWND*>(node::Buffer::Data(info[0]));
        HMONITOR monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);

        DisplayHdrInfo hdrInfo = {};
        bool hasInfo = false;
        try {
            hasInfo = monitor != NULL && GetMonitorHdrInfo(monitor, hdrInfo);
        }
        catch (const ApiError& error) {
            isolate->ThrowException(CreateApiError(isolate, error));
            return;
        }

        // No DXGI output or display path matches the monitor, e.g. over Remote Desktop
        if (!hasInfo) {
            info.GetReturnValue().SetUndefined();
            return;
        }

        Local<Context> context = isolate->GetCurrentContext();
        Local<Object> result = Object::New(isolate);
        result->Set(context, String::NewFromUtf8(isolate, "isHdr").ToLocalChecked(), Boolean::New(isolate, hdrInfo.isHdr)).Check();
        result->Set(context, String::NewFromUtf8(isolate, "maxLuminance").ToLocalChecked(), Number::New(isolate, hdrInfo.maxLuminance)).Check();
        if (hdrInfo.hasSdrWhiteLevelError) {
            result->Set(context, String::NewFromUtf8(isolate, "sdrWhiteLevelError").ToLocalChecked(), CreateApiError(isolate, hdrInfo.sdrWhiteLevelError)).Check();
        }
        else {
            result->Set(context, String::NewFromUtf8(isolate, "sdrWhiteLevel").ToLocalChecked(), Number::New(isolate, hdrInfo.sdrWhiteLevel)).Check();
        }
        info.GetReturnValue().Set(result);
    }

    // isExclusiveFullscreenOnWindowDisplay(windowHandle: Buffer) => boolean
    // True while a Direct3D app runs in exclusive fullscreen in the foreground on the display the window is on,
    // which covers even always-on-top windows. Borderless fullscreen reports QUNS_BUSY instead and doesn't count.
    static void IsExclusiveFullscreenOnWindowDisplay(const FunctionCallbackInfo<Value>& info) {
        Isolate* isolate = info.GetIsolate();

        if (info.Length() < 1 || !node::Buffer::HasInstance(info[0]) || node::Buffer::Length(info[0]) < sizeof(HWND)) {
            isolate->ThrowException(Exception::TypeError(
                String::NewFromUtf8(isolate, "Expected a native window handle").ToLocalChecked()));
            return;
        }

        QUERY_USER_NOTIFICATION_STATE state;
        HRESULT result = SHQueryUserNotificationState(&state);
        if (FAILED(result)) {
            isolate->ThrowException(Exception::Error(
                String::NewFromUtf8(isolate, FormatApiError(ApiError{ "SHQueryUserNotificationState", result }).c_str()).ToLocalChecked()));
            return;
        }

        bool isExclusiveFullscreen = false;
        if (state == QUNS_RUNNING_D3D_FULL_SCREEN) {
            HWND window = *reinterpret_cast<HWND*>(node::Buffer::Data(info[0]));
            HWND foreground = GetForegroundWindow();
            // Without a foreground window (e.g. while it changes) the display can't be compared, so assume it matches
            isExclusiveFullscreen = foreground == NULL ||
                MonitorFromWindow(foreground, MONITOR_DEFAULTTONEAREST) == MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
        }

        info.GetReturnValue().Set(Boolean::New(isolate, isExclusiveFullscreen));
    }

    // The desktop and its wallpaper windows also fill the display while nothing else is focused
    static bool IsShellDesktopWindow(HWND window) {
        if (window == GetShellWindow() || window == GetDesktopWindow()) return true;

        wchar_t className[16];
        if (GetClassNameW(window, className, ARRAYSIZE(className)) == 0) return false;
        return wcscmp(className, L"Progman") == 0 || wcscmp(className, L"WorkerW") == 0;
    }

    // A captionless, not maximized window that covers its whole monitor: exclusive or borderless fullscreen.
    // Maximized windows are excluded because with an auto-hidden taskbar they cover the monitor too.
    static bool FillsMonitor(HWND window, HMONITOR monitor) {
        if (IsZoomed(window) || IsIconic(window)) return false;
        if ((GetWindowLongPtrW(window, GWL_STYLE) & WS_CAPTION) == WS_CAPTION) return false;

        MONITORINFO monitorInfo = {};
        monitorInfo.cbSize = sizeof(monitorInfo);
        RECT windowRect;
        if (!GetMonitorInfoW(monitor, &monitorInfo) || !GetWindowRect(window, &windowRect)) return false;

        const RECT& monitorRect = monitorInfo.rcMonitor;
        return windowRect.left <= monitorRect.left && windowRect.top <= monitorRect.top &&
            windowRect.right >= monitorRect.right && windowRect.bottom >= monitorRect.bottom;
    }

    // File name of the process's executable (no path), from a snapshot of the system's process list.
    // Never open a handle to the process (OpenProcess): it is usually a game, and anti-cheats (Easy Anti-Cheat,
    // BattlEye, Vanguard) watch for outside processes opening handles to it, which is how memory-reading cheats start.
    // The snapshot only lists processes, like Task Manager, and touches none of them. Empty if the process has exited.
    static wstring GetProcessFileName(DWORD processId) {
        HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snapshot == INVALID_HANDLE_VALUE) throw ApiError{ "CreateToolhelp32Snapshot", static_cast<long>(GetLastError()) };

        PROCESSENTRY32W entry = {};
        entry.dwSize = sizeof(entry);
        wstring fileName;
        for (BOOL found = Process32FirstW(snapshot, &entry); found; found = Process32NextW(snapshot, &entry)) {
            if (entry.th32ProcessID == processId) {
                fileName = entry.szExeFile;
                break;
            }
        }
        CloseHandle(snapshot);
        return fileName;
    }

    // getForegroundFullscreenApp(windowHandle: Buffer) => { processName, isExclusiveFullscreen } | undefined
    // The foreground app when it fills the display the window is on, in exclusive or borderless fullscreen, which is
    // how games run. Undefined for windowed apps, the desktop, other displays and this process's own windows.
    static void GetForegroundFullscreenApp(const FunctionCallbackInfo<Value>& info) {
        Isolate* isolate = info.GetIsolate();

        if (info.Length() < 1 || !node::Buffer::HasInstance(info[0]) || node::Buffer::Length(info[0]) < sizeof(HWND)) {
            isolate->ThrowException(Exception::TypeError(
                String::NewFromUtf8(isolate, "Expected a native window handle").ToLocalChecked()));
            return;
        }

        HWND window = *reinterpret_cast<HWND*>(node::Buffer::Data(info[0]));
        HWND foreground = GetForegroundWindow();
        HMONITOR monitor = foreground == NULL ? NULL : MonitorFromWindow(foreground, MONITOR_DEFAULTTONULL);
        DWORD processId = 0;
        if (foreground != NULL) GetWindowThreadProcessId(foreground, &processId);

        if (monitor == NULL || processId == 0 || processId == GetCurrentProcessId() || IsShellDesktopWindow(foreground) ||
            monitor != MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST) || !FillsMonitor(foreground, monitor)) {
            info.GetReturnValue().SetUndefined();
            return;
        }

        wstring processName;
        try {
            processName = GetProcessFileName(processId);
        }
        catch (const ApiError& error) {
            isolate->ThrowException(Exception::Error(
                String::NewFromUtf8(isolate, FormatApiError(error).c_str()).ToLocalChecked()));
            return;
        }
        // The process exited between reading the foreground window and the snapshot
        if (processName.empty()) {
            info.GetReturnValue().SetUndefined();
            return;
        }

        QUERY_USER_NOTIFICATION_STATE state;
        bool isExclusiveFullscreen = SUCCEEDED(SHQueryUserNotificationState(&state)) && state == QUNS_RUNNING_D3D_FULL_SCREEN;

        Local<Context> context = isolate->GetCurrentContext();
        Local<Object> result = Object::New(isolate);
        result->Set(context, String::NewFromUtf8(isolate, "processName").ToLocalChecked(),
            String::NewFromTwoByte(isolate, reinterpret_cast<const uint16_t*>(processName.c_str()),
                NewStringType::kNormal, static_cast<int>(processName.length())).ToLocalChecked()).Check();
        result->Set(context, String::NewFromUtf8(isolate, "isExclusiveFullscreen").ToLocalChecked(),
            Boolean::New(isolate, isExclusiveFullscreen)).Check();
        info.GetReturnValue().Set(result);
    }

    // Stateless, so it is safe to load in multiple contexts
    NODE_MODULE_INIT(/* exports, module, context */) {
        Isolate* isolate = Isolate::GetCurrent();

        exports->Set(context,
            String::NewFromUtf8(isolate, "getDisplayHdrInfo").ToLocalChecked(),
            FunctionTemplate::New(isolate, GetDisplayHdrInfo)
            ->GetFunction(context).ToLocalChecked()).FromJust();

        exports->Set(context,
            String::NewFromUtf8(isolate, "isExclusiveFullscreenOnWindowDisplay").ToLocalChecked(),
            FunctionTemplate::New(isolate, IsExclusiveFullscreenOnWindowDisplay)
            ->GetFunction(context).ToLocalChecked()).FromJust();

        exports->Set(context,
            String::NewFromUtf8(isolate, "getForegroundFullscreenApp").ToLocalChecked(),
            FunctionTemplate::New(isolate, GetForegroundFullscreenApp)
            ->GetFunction(context).ToLocalChecked()).FromJust();
    }
}
