#include "icon.h"
#include <roapi.h>

const wchar_t* pauseMedia() noexcept;
#include <shellapi.h>
#include <dbt.h>
#include <hidsdi.h>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <fstream>
#include <chrono>
#include <ctime>

namespace {
constexpr wchar_t name[] = L"SteelSeries Arctis Nova 7";
constexpr wchar_t appName[] = L"NovaTray";
constexpr wchar_t runKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t runValue[] = L"Nova7Battery";
constexpr UINT trayEvent = WM_APP + 1, updated = WM_APP + 2;
constexpr UINT refresh = 1, startup = 2, quit = 3, pause = 4, lowBattery = 5;
constexpr UINT_PTR refreshTimer = 1, alertTimer = 2;
constexpr wchar_t settings[] = L"Software\\Nova7Battery";
constexpr wchar_t pauseValue[] = L"PauseOffline";

constexpr wchar_t alertValue[] = L"LowBatteryAlert";

bool settingEnabled(const wchar_t* key, bool defaultValue) {
    DWORD value = 0, bytes = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, settings, key, RRF_RT_REG_DWORD, nullptr, &value, &bytes)
        != ERROR_SUCCESS) return defaultValue;
    return value == 1;
}
const UINT explorerRestart = RegisterWindowMessageW(L"TaskbarCreated");

struct Monitor {
    std::mutex lock;
    std::condition_variable wake;
    bool pending = true, stopping = false;
    Battery latest;
    std::thread worker;

    void start(HWND window, bool logging) {
        worker = std::thread([this, window, logging] {
            const HRESULT apartment = RoInitialize(RO_INIT_MULTITHREADED);
            bool online = false, published = false;
            std::unique_lock guard(lock);
            while (!stopping) {
                pending = false;
                guard.unlock();
                Battery reading = query();
                const bool autoPause = settingEnabled(pauseValue, false);
                if (reading.level >= 0) online = true;
                else if (online && reading.state != State::Error) {
                    online = false;
                    if (autoPause) {
                        reading.diagnostic += SUCCEEDED(apartment) ? pauseMedia() : L"Media initialization failed";
                        reading.diagnostic += L"\n";
                    }
                }
                if (logging) {
                    wchar_t folder[MAX_PATH];
                    DWORD size = GetEnvironmentVariableW(L"LOCALAPPDATA", folder, MAX_PATH);
                    if (size && size < MAX_PATH) {
                        std::wofstream log(std::wstring(folder) + L"\\NovaTray.log", std::ios::app);
                        log << std::time(nullptr) << L" " << reading.status() << L"\n" << reading.diagnostic;
                    }
                }
                guard.lock();
                if (reading.state != latest.state || reading.level != latest.level || !published) {
                    latest = std::move(reading);
                    PostMessageW(window, updated, 0, 0);
                    published = true;
                }
                wake.wait_for(guard, std::chrono::seconds(autoPause ? 2 : 60), [this] { return pending || stopping; });
            }
            guard.unlock();
            if (SUCCEEDED(apartment)) RoUninitialize();
        });
    }
    void request() {
        std::lock_guard guard(lock);
        pending = true;
        wake.notify_one();
    }
    ~Monitor() {
        {
            std::lock_guard guard(lock);
            stopping = true;
            wake.notify_one();
        }
        if (worker.joinable()) worker.join();
    }
};

bool autoStart() {
    return RegGetValueW(HKEY_CURRENT_USER, runKey, runValue, RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
}

void toggleStartup(HWND window, bool enabled) {
    LSTATUS result = ERROR_INVALID_DATA;
    if (enabled) {
        result = RegDeleteKeyValueW(HKEY_CURRENT_USER, runKey, runValue);
    } else {
        wchar_t path[MAX_PATH];
        DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);
        if (length && length < MAX_PATH) {
            std::wstring command = L"\"" + std::wstring(path) + L"\"";
            result = RegSetKeyValueW(HKEY_CURRENT_USER, runKey, runValue, REG_SZ, command.c_str(),
                                    static_cast<DWORD>((command.size()+1)*sizeof(wchar_t)));
        }
    }
    if (result != ERROR_SUCCESS) MessageBoxW(window, L"Could not change startup setting.", name, MB_ICONERROR);
}

struct Tray {
    Monitor monitor;
    NOTIFYICONDATAW icon{};
    HDEVNOTIFY devices = nullptr;
    Battery current;
    int alert = 0;
    int pendingAlert = 0;
    bool ready = false;
    bool lowAlert = settingEnabled(alertValue, true);

    void show(bool add) {
        HWND taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
        UINT dpi = taskbar ? GetDpiForWindow(taskbar) : GetDpiForSystem();
        int size = GetSystemMetricsForDpi(SM_CXSMICON, dpi);
        HICON next = makeIcon(current, size);
        if (!next) return;
        HICON previous = icon.hIcon;
        icon.hIcon = next;
        icon.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        std::wstring tip = std::wstring(name) + L"\n" + (ready ? current.status() : L"Checking battery...");
        wcscpy_s(icon.szTip, tip.c_str());
        if (add || !Shell_NotifyIconW(NIM_MODIFY, &icon)) Shell_NotifyIconW(NIM_ADD, &icon);
        if (previous) DestroyIcon(previous);
    }

    void update() {
        {
            std::lock_guard guard(monitor.lock);
            current = monitor.latest;
        }
        ready = true;
        show(false);
        checkAlert();
    }

    void checkAlert() {
        int severity = 0;
        if (current.state == State::Connected && current.level >= 0 && current.level <= 15)
            severity = current.level <= 10 ? 2 : 1;
        if (current.state == State::Charging || current.level > 15) alert = 0;
        if (severity == 1 && !lowAlert) severity = 0;
        if (pendingAlert) {
            if (pendingAlert == severity) return;
            KillTimer(icon.hWnd, alertTimer);
            pendingAlert = 0;
        }
        if (severity <= alert) return;
        icon.uFlags = NIF_INFO;
        icon.dwInfoFlags = NIIF_WARNING;
        wcscpy_s(icon.szInfoTitle, severity == 2 ? L"Critical battery" : L"Low battery");
        wcscpy_s(icon.szInfo, (std::wstring(name) + L" - " + current.status()).c_str());
        if (Shell_NotifyIconW(NIM_MODIFY, &icon)) {
            alert = severity;
        } else if (SetTimer(icon.hWnd, alertTimer, 30000, nullptr)) {
            pendingAlert = severity;
        }
    }

    void menu(HWND window) {
        HMENU popup = CreatePopupMenu();
        if (!popup) return;
        bool enabled = autoStart();
        AppendMenuW(popup, MF_STRING | MF_GRAYED, 0, ready ? current.status().c_str() : L"Checking battery...");
        AppendMenuW(popup, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(popup, MF_STRING, refresh, L"Refresh now");
        AppendMenuW(popup, MF_STRING | (enabled ? MF_CHECKED : 0), startup, L"Launch at Windows startup");
        bool pauseOnLoss = settingEnabled(pauseValue, false);
        AppendMenuW(popup, MF_STRING | (pauseOnLoss ? MF_CHECKED : 0), pause, L"Pause media when headset goes offline");
        AppendMenuW(popup, MF_STRING | (lowAlert ? MF_CHECKED : 0), lowBattery, L"Low battery alert (15%)");
        AppendMenuW(popup, MF_STRING, quit, L"Exit");
        POINT pos{};
        GetCursorPos(&pos);
        SetForegroundWindow(window);
        int choice = TrackPopupMenu(popup, TPM_RETURNCMD | TPM_RIGHTBUTTON, pos.x, pos.y, 0, window, nullptr);
        DestroyMenu(popup);
        PostMessageW(window, WM_NULL, 0, 0);
        if (choice == refresh) monitor.request();
        if (choice == startup) toggleStartup(window, enabled);
        if (choice == pause || choice == lowBattery) {
            const wchar_t* key = choice == pause ? pauseValue : alertValue;
            DWORD value = choice == pause ? !pauseOnLoss : !lowAlert;
            if (RegSetKeyValueW(HKEY_CURRENT_USER, settings, key, REG_DWORD, &value, sizeof(value)) != ERROR_SUCCESS)
                MessageBoxW(window, L"Could not save setting.", name, MB_ICONERROR);
            else if (choice == pause) monitor.request();
            else {
                lowAlert = value != 0;
                checkAlert();
            }
        }
        if (choice == quit) DestroyWindow(window);
    }
};

LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
    if (message == WM_NCCREATE) {
        auto create = reinterpret_cast<CREATESTRUCTW*>(l);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    auto tray = reinterpret_cast<Tray*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!tray) return DefWindowProcW(window, message, w, l);
    if (message == explorerRestart) tray->show(true);
    switch (message) {
    case WM_CREATE: {
        tray->icon.cbSize = sizeof(tray->icon);
        tray->icon.hWnd = window;
        tray->icon.uID = 1;
        tray->icon.uCallbackMessage = trayEvent;
        tray->show(true);
        DEV_BROADCAST_DEVICEINTERFACE_W filter{};
        filter.dbcc_size = sizeof(filter);
        filter.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
        HidD_GetHidGuid(&filter.dbcc_classguid);
        tray->devices = RegisterDeviceNotificationW(window, &filter, DEVICE_NOTIFY_WINDOW_HANDLE);
        break;
    }
    case WM_DEVICECHANGE:
        if (w == DBT_DEVICEARRIVAL || w == DBT_DEVICEREMOVECOMPLETE) {
            KillTimer(window, refreshTimer);
            SetTimer(window, refreshTimer, 500, nullptr);
        }
        break;
    case WM_POWERBROADCAST:
        if (w == PBT_APMRESUMEAUTOMATIC) SetTimer(window, refreshTimer, 1500, nullptr);
        return TRUE;
    case WM_TIMER:
        if (w == refreshTimer) {
            KillTimer(window, refreshTimer);
            tray->monitor.request();
        } else if (w == alertTimer && tray->pendingAlert) {
            KillTimer(window, alertTimer);
            tray->pendingAlert = 0;
            tray->checkAlert();
        }
        break;
    case WM_DPICHANGED:
    case WM_DISPLAYCHANGE:
        tray->show(false);
        break;
    case updated:
        tray->update();
        break;
    case trayEvent:
        if (l == WM_RBUTTONUP || l == WM_LBUTTONUP) tray->menu(window);
        break;
    case WM_DESTROY:
        KillTimer(window, refreshTimer);
        KillTimer(window, alertTimer);
        if (tray->devices) UnregisterDeviceNotification(tray->devices);
        Shell_NotifyIconW(NIM_DELETE, &tray->icon);
        if (tray->icon.hIcon) DestroyIcon(tray->icon.hIcon);
        PostQuitMessage(0);
        break;
    default: return DefWindowProcW(window, message, w, l);
    }
    return 0;
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    HANDLE mutex = CreateMutexW(nullptr, FALSE, L"Local\\Nova7BatteryMonitor-1038-22A1");
    if (!mutex) return 1;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(mutex);
        return 0;
    }
    WNDCLASSW cls{};
    cls.hInstance = instance;
    cls.lpszClassName = L"Nova7BatteryMonitor";
    cls.lpfnWndProc = procedure;
    Tray tray;
    HWND window = RegisterClassW(&cls) ? CreateWindowW(cls.lpszClassName, appName, WS_OVERLAPPED,
        0, 0, 0, 0, nullptr, nullptr, instance, &tray) : nullptr;
    if (window) {
        int count = 0;
        auto args = CommandLineToArgvW(GetCommandLineW(), &count);
        bool logging = args && count == 2 && wcscmp(args[1], L"--log") == 0;
        LocalFree(args);
        tray.monitor.start(window, logging);
        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) DispatchMessageW(&msg);
        if (IsWindow(window)) DestroyWindow(window);
    }
    CloseHandle(mutex);
    return window ? 0 : 1;
}
