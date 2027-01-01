#include "battery.h"
#include <windows.h>
#include <setupapi.h>
#include <shlwapi.h>
#pragma comment(lib, "shlwapi.lib")
#include <cwchar>
#include <hidsdi.h>
#include <vector>

std::wstring Battery::status() const {
    switch (state) {
    case State::Missing: return L"Receiver disconnected";
    case State::Offline: return L"Headset offline";
    case State::Error: return L"Communication error";
    case State::Charging: return std::to_wstring(level) + L"% - Charging";
    case State::Connected: return std::to_wstring(level) + L"% - Connected";
    }
    return {};
}

namespace {
struct Handle {
    HANDLE value;
    ~Handle() { if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value); }
};
struct Devices {
    HDEVINFO value;
    ~Devices() { if (value != INVALID_HANDLE_VALUE) SetupDiDestroyDeviceInfoList(value); }
};

DWORD transfer(HANDLE device, bool write, std::vector<BYTE>& data, DWORD& count) {
    Handle event{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    if (!event.value) return GetLastError();
    OVERLAPPED operation{};
    operation.hEvent = event.value;
    DWORD size = static_cast<DWORD>(data.size());
    BOOL ok = write ? WriteFile(device, data.data(), size, &count, &operation)
                    : ReadFile(device, data.data(), size, &count, &operation);
    if (ok) return 0;
    DWORD error = GetLastError();
    if (error != ERROR_IO_PENDING) return error;
    if (WaitForSingleObject(event.value, 1000) != WAIT_OBJECT_0) {
        CancelIoEx(device, &operation);
        // Keep the buffer and OVERLAPPED alive until cancellation completes.
        GetOverlappedResult(device, &operation, &count, TRUE);
        return ERROR_TIMEOUT;
    }
    return GetOverlappedResult(device, &operation, &count, FALSE) ? 0 : GetLastError();
}
}

Battery query() {
    Battery result;
    GUID guid;
    HidD_GetHidGuid(&guid);
    Devices devices{SetupDiGetClassDevsW(&guid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE)};
    if (devices.value == INVALID_HANDLE_VALUE) {
        result.state = State::Error;
        return result;
    }
    SP_DEVICE_INTERFACE_DATA entry{};
    entry.cbSize = sizeof(entry);
    for (DWORD i = 0; SetupDiEnumDeviceInterfaces(devices.value, nullptr, &guid, i, &entry); ++i) {
        DWORD bytes = 0;
        SetupDiGetDeviceInterfaceDetailW(devices.value, &entry, nullptr, 0, &bytes, nullptr);
        if (!bytes || GetLastError() != ERROR_INSUFFICIENT_BUFFER) {
            result.state = State::Error;
            continue;
        }
        std::vector<BYTE> storage(bytes);
        auto detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(storage.data());
        detail->cbSize = sizeof(*detail);
        if (!SetupDiGetDeviceInterfaceDetailW(devices.value, &entry, detail, bytes, nullptr, nullptr)) {
            result.state = State::Error;
            continue;
        }
        std::wstring path = detail->DevicePath;
        if (!StrStrIW(path.c_str(), L"vid_1038&pid_22a1&mi_03")) continue;
        result.state = State::Error;
        Handle device{CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                  nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr)};
        if (device.value == INVALID_HANDLE_VALUE) {
            result.diagnostic = L"Open error " + std::to_wstring(GetLastError()) + L"\n";
            continue;
        }
        HIDD_ATTRIBUTES ids{};
        ids.Size = sizeof(ids);
        if (!HidD_GetAttributes(device.value, &ids) || ids.VendorID != 0x1038 || ids.ProductID != 0x22a1) continue;
        PHIDP_PREPARSED_DATA descriptor;
        if (!HidD_GetPreparsedData(device.value, &descriptor)) continue;
        HIDP_CAPS caps{};
        auto rc = HidP_GetCaps(descriptor, &caps);
        HidD_FreePreparsedData(descriptor);
        if (rc != HIDP_STATUS_SUCCESS || caps.UsagePage != 0xffc0 || caps.Usage != 1 ||
            caps.OutputReportByteLength < 2 || caps.InputReportByteLength < 5) continue;
        result.diagnostic = L"1038:22a1 MI_03 FFC0:1 input/output " +
            std::to_wstring(caps.InputReportByteLength) + L"/" + std::to_wstring(caps.OutputReportByteLength) + L"\n";
        std::vector<BYTE> output(caps.OutputReportByteLength);
        output[1] = 0xb0;
        std::vector<BYTE> input(caps.InputReportByteLength);
        DWORD count = 0;
        DWORD error = transfer(device.value, true, output, count);
        if (!error && count == output.size()) error = transfer(device.value, false, input, count);
        else if (!error) error = ERROR_WRITE_FAULT;
        if (error) {
            result.diagnostic += L"I/O error " + std::to_wstring(error) + L"\n";
            return result;
        }
        for (DWORD n = 0; n < count; ++n) {
            wchar_t hex[4];
            swprintf_s(hex, L"%02X ", input[n]);
            result.diagnostic += hex;
        }
        result.diagnostic += L"\n";
        if (count < 5 || input[0] != 0 || input[1] != 0xb0) return result;
        if (!input[4]) result.state = State::Offline;
        else if (input[3] <= 100) {
            result.level = input[3];
            result.state = input[4] <= 2 ? State::Charging : State::Connected;
        }
        return result;
    }
    if (GetLastError() != ERROR_NO_MORE_ITEMS) result.state = State::Error;
    return result;
}
