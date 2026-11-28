// HybridPowerMon: TrafficMonitor plugin for hybrid-graphics laptops. Shows NVIDIA GPU usage, memory, temperature
// and power without keeping the GPU awake, plus CPU package power and battery charge/discharge power.
//  - Power state (D0/D3) comes from the PnP property DEVPKEY_Device_PowerData, which does not wake the GPU.
//  - Usage and dedicated memory come from Windows performance counters (GPU Engine, GPU Adapter Memory).
//  - Temperature and power come from NVML, queried only while the GPU is already in D0.
//  - CPU package power comes from the Windows Energy Meter counter RAPL_Package0_PKG (no extra driver), battery
//    power from the battery class driver (IOCTL_BATTERY_QUERY_STATUS).
//  - Optional, HP OMEN only (resend_on_wake=1): when the GPU first gets busy after a D3 wake, re-send the HP GPU
//    power setting (HybridPowerMon-omen-resend.ps1). With NVIDIA 577 this lifted a ~60 W cap left after a D3 wake.
// Settings: HybridPowerMon.ini next to the DLL (see ReadSettings).
#define NOMINMAX
#include <windows.h>
#include <initguid.h>
#include <batclass.h>
#include <devpkey.h>
#include <cfgmgr32.h>
#include <setupapi.h>
#include <devguid.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <dxgi.h>
#include <cstdio>
#include <cwchar>
#include <map>
#include <string>
#include <vector>
#include "PluginInterface.h"

#pragma comment(lib, "setupapi.lib")
#pragma comment(lib, "cfgmgr32.lib")
#pragma comment(lib, "pdh.lib")
#pragma comment(lib, "dxgi.lib")

namespace {

// ---- NVML (loaded at runtime from System32) ----
typedef int nvmlReturn_t;
typedef struct nvmlDevice_st* nvmlDevice_t;
typedef nvmlReturn_t (*PFN_nvmlInit)();
typedef nvmlReturn_t (*PFN_nvmlShutdown)();
typedef nvmlReturn_t (*PFN_nvmlDeviceGetHandleByIndex)(unsigned int, nvmlDevice_t*);
typedef nvmlReturn_t (*PFN_nvmlDeviceGetTemperature)(nvmlDevice_t, int, unsigned int*);
typedef nvmlReturn_t (*PFN_nvmlDeviceGetPowerUsage)(nvmlDevice_t, unsigned int*);

struct Nvml {
    HMODULE dll = nullptr;
    PFN_nvmlInit init = nullptr;
    PFN_nvmlShutdown shutdown = nullptr;
    PFN_nvmlDeviceGetHandleByIndex handleByIndex = nullptr;
    PFN_nvmlDeviceGetTemperature temperature = nullptr;
    PFN_nvmlDeviceGetPowerUsage power = nullptr;
    bool open = false;
    nvmlDevice_t device = nullptr;

    bool Load() {
        if (dll) return true;
        wchar_t path[MAX_PATH];
        GetSystemDirectoryW(path, MAX_PATH);
        wcscat_s(path, L"\\nvml.dll");
        dll = LoadLibraryW(path);
        if (!dll) return false;
        init = reinterpret_cast<PFN_nvmlInit>(GetProcAddress(dll, "nvmlInit_v2"));
        shutdown = reinterpret_cast<PFN_nvmlShutdown>(GetProcAddress(dll, "nvmlShutdown"));
        handleByIndex = reinterpret_cast<PFN_nvmlDeviceGetHandleByIndex>(GetProcAddress(dll, "nvmlDeviceGetHandleByIndex_v2"));
        temperature = reinterpret_cast<PFN_nvmlDeviceGetTemperature>(GetProcAddress(dll, "nvmlDeviceGetTemperature"));
        power = reinterpret_cast<PFN_nvmlDeviceGetPowerUsage>(GetProcAddress(dll, "nvmlDeviceGetPowerUsage"));
        if (!init || !shutdown || !handleByIndex || !temperature || !power) { FreeLibrary(dll); dll = nullptr; return false; }
        return true;
    }
    bool Open() {
        if (open) return true;
        if (!Load() || init() != 0) return false;
        if (handleByIndex(0, &device) != 0) { shutdown(); return false; }
        open = true;
        return true;
    }
    void Close() {
        if (open) { shutdown(); open = false; device = nullptr; }
    }
    // Returns false if either read failed (the session is closed so the next read reopens it).
    bool Read(unsigned int& tempC, unsigned int& powerMw) {
        if (!Open()) return false;
        if (temperature(device, 0 /*NVML_TEMPERATURE_GPU*/, &tempC) != 0 || power(device, &powerMw) != 0) { Close(); return false; }
        return true;
    }
};

// ---- Power state of the NVIDIA display device ----
std::wstring FindNvidiaInstanceId() {
    HDEVINFO set = SetupDiGetClassDevsW(&GUID_DEVCLASS_DISPLAY, nullptr, nullptr, DIGCF_PRESENT);
    if (set == INVALID_HANDLE_VALUE) return L"";
    std::wstring result;
    SP_DEVINFO_DATA info{ sizeof(info) };
    for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &info); ++i) {
        wchar_t hwid[1024]{};
        if (SetupDiGetDeviceRegistryPropertyW(set, &info, SPDRP_HARDWAREID, nullptr, reinterpret_cast<BYTE*>(hwid), sizeof(hwid) - 2, nullptr)
            && wcsstr(hwid, L"VEN_10DE")) {
            wchar_t id[MAX_DEVICE_ID_LEN]{};
            if (CM_Get_Device_IDW(info.DevInst, id, MAX_DEVICE_ID_LEN, 0) == CR_SUCCESS) result = id;
            break;
        }
    }
    SetupDiDestroyDeviceInfoList(set);
    return result;
}

// Returns 0 for D0 ... 3 for D3, or -1 if unknown.
int ReadDeviceState(const std::wstring& instanceId) {
    if (instanceId.empty()) return -1;
    DEVINST dn{};
    if (CM_Locate_DevNodeW(&dn, const_cast<wchar_t*>(instanceId.c_str()), CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS) return -1;
    BYTE buf[64]{};
    ULONG size = sizeof(buf);
    DEVPROPTYPE type{};
    if (CM_Get_DevNode_PropertyW(dn, &DEVPKEY_Device_PowerData, &type, buf, &size, 0) != CR_SUCCESS || size < 8) return -1;
    int mostRecent = *reinterpret_cast<int*>(buf + 4);  // CM_POWER_DATA.PD_MostRecentPowerState: 1 = D0 ... 4 = D3
    return mostRecent - 1;
}

// ---- Battery charge/discharge rate through the battery class driver ----
struct Battery {
    HANDLE handle = INVALID_HANDLE_VALUE;
    ULONG tag = 0;

    bool Open() {
        if (handle != INVALID_HANDLE_VALUE) return true;
        HDEVINFO set = SetupDiGetClassDevsW(&GUID_DEVICE_BATTERY, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
        if (set == INVALID_HANDLE_VALUE) return false;
        SP_DEVICE_INTERFACE_DATA ifd{ sizeof(ifd) };
        if (SetupDiEnumDeviceInterfaces(set, nullptr, &GUID_DEVICE_BATTERY, 0, &ifd)) {
            DWORD need = 0;
            SetupDiGetDeviceInterfaceDetailW(set, &ifd, nullptr, 0, &need, nullptr);
            std::vector<BYTE> buf(need);
            auto detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(buf.data());
            detail->cbSize = sizeof(*detail);
            if (need && SetupDiGetDeviceInterfaceDetailW(set, &ifd, detail, need, nullptr, nullptr))
                handle = CreateFileW(detail->DevicePath, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                     nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        }
        SetupDiDestroyDeviceInfoList(set);
        if (handle == INVALID_HANDLE_VALUE) return false;
        ULONG wait = 0;
        DWORD got = 0;
        if (!DeviceIoControl(handle, IOCTL_BATTERY_QUERY_TAG, &wait, sizeof(wait), &tag, sizeof(tag), &got, nullptr) || !tag) {
            Close();
            return false;
        }
        return true;
    }
    void Close() {
        if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle);
        handle = INVALID_HANDLE_VALUE;
        tag = 0;
    }
    // Rate in watts: positive while charging, negative while discharging. False if unavailable.
    bool ReadRate(double& watts) {
        if (!Open()) return false;
        BATTERY_WAIT_STATUS in{};
        in.BatteryTag = tag;
        BATTERY_STATUS st{};
        DWORD got = 0;
        if (!DeviceIoControl(handle, IOCTL_BATTERY_QUERY_STATUS, &in, sizeof(in), &st, sizeof(st), &got, nullptr)) {
            Close();  // the tag changes when the battery state is reset; reopen next time
            return false;
        }
        if (st.Rate == static_cast<LONG>(BATTERY_UNKNOWN_RATE)) return false;
        watts = st.Rate / 1000.0;
        return true;
    }
};

// LUID of the NVIDIA adapter, formatted the way performance counter instances name it.
std::wstring FindNvidiaLuidTag() {
    IDXGIFactory1* factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory)))) return L"";
    std::wstring tag;
    IDXGIAdapter1* adapter = nullptr;
    for (UINT i = 0; factory->EnumAdapters1(i, &adapter) != DXGI_ERROR_NOT_FOUND; ++i) {
        DXGI_ADAPTER_DESC1 desc{};
        adapter->GetDesc1(&desc);
        adapter->Release();
        if (desc.VendorId == 0x10DE) {
            wchar_t buf[64];
            swprintf_s(buf, L"luid_0x%08x_0x%08x", static_cast<unsigned>(desc.AdapterLuid.HighPart), static_cast<unsigned>(desc.AdapterLuid.LowPart));
            tag = buf;
            break;
        }
    }
    factory->Release();
    return tag;
}

bool ContainsNoCase(const wchar_t* text, const std::wstring& needle) {
    std::wstring a(text), b(needle);
    for (auto& c : a) c = towlower(c);
    for (auto& c : b) c = towlower(c);
    return a.find(b) != std::wstring::npos;
}

// ---- Display items ----
class Item : public IPluginItem {
public:
    Item(const wchar_t* name, const wchar_t* id, const wchar_t* sample) : name_(name), id_(id), sample_(sample) {}
    const wchar_t* GetItemName() const override { return name_; }
    const wchar_t* GetItemId() const override { return id_; }
    const wchar_t* GetItemLableText() const override { return L""; }
    const wchar_t* GetItemValueText() const override { return value_; }
    const wchar_t* GetItemValueSampleText() const override { return sample_; }
    void Set(const wchar_t* text) { wcsncpy_s(value_, text, _TRUNCATE); }
private:
    const wchar_t* name_;
    const wchar_t* id_;
    const wchar_t* sample_;
    wchar_t value_[32] = L"--";
};

class Plugin : public ITMPlugin {
public:
    Plugin()
        : usage_(L"NVIDIA GPU usage (HybridPowerMon)", L"HybridPM_Usage", L"100 %"),
          temp_(L"NVIDIA GPU temperature (HybridPowerMon)", L"HybridPM_Temp", L"100 °C"),
          memory_(L"NVIDIA GPU memory used (HybridPowerMon)", L"HybridPM_Memory", L"10.0 GB"),
          power_(L"NVIDIA GPU power (HybridPowerMon)", L"HybridPM_Power", L"100.00 W"),
          cpuPower_(L"CPU package power (Energy Meter)", L"HybridPM_CpuPower", L"100.0 W"),
          battery_(L"Battery power (+ charge, - discharge)", L"HybridPM_Battery", L"-100.0 W") {}

    IPluginItem* GetItem(int index) override {
        switch (index) {
        case 0: return &usage_;
        case 1: return &temp_;
        case 2: return &memory_;
        case 3: return &power_;
        case 4: return &cpuPower_;
        case 5: return &battery_;
        default: return nullptr;
        }
    }

    const wchar_t* GetInfo(PluginInfoIndex index) override {
        switch (index) {
        case TMI_NAME: return L"HybridPowerMon";
        case TMI_DESCRIPTION: return L"NVIDIA GPU usage, memory, temperature and power that let a hybrid laptop GPU sleep (D3), plus CPU package and battery power.";
        case TMI_AUTHOR: return L"sungkwang";
        case TMI_COPYRIGHT: return L"MIT License";
        case TMI_VERSION: return L"1.0.0";
        case TMI_URL: return L"https://github.com/sungkwang/HybridPowerMon";
        default: return L"";
        }
    }

    const wchar_t* GetTooltipInfo() override { return tooltip_; }

    void DataRequired() override {
        if (!initialized_) Initialize();
        const ULONGLONG now = GetTickCount64();
        const int state = ReadDeviceState(instanceId_);

        double usage = 0, memoryGb = 0;
        ReadCounters(usage, memoryGb);
        wchar_t buf[32];
        swprintf_s(buf, L"%d %%", static_cast<int>(usage + 0.5));
        usage_.Set(buf);
        swprintf_s(buf, L"%.1f GB", memoryGb);
        memory_.Set(buf);

        PDH_FMT_COUNTERVALUE cpu{};
        if (cpuPowerCounter_ && PdhGetFormattedCounterValue(cpuPowerCounter_, PDH_FMT_DOUBLE, nullptr, &cpu) == ERROR_SUCCESS
            && (cpu.CStatus == ERROR_SUCCESS || cpu.CStatus == PDH_CSTATUS_NEW_DATA)) {
            swprintf_s(buf, L"%.1f W", cpu.doubleValue / 1000.0);  // counter is in milliwatts
            cpuPower_.Set(buf);
        } else {
            cpuPower_.Set(L"-- W");
        }
        double batteryW = 0;
        if (battery_reader_.ReadRate(batteryW)) {
            swprintf_s(buf, batteryW > 0.05 ? L"+%.1f W" : L"%.1f W", batteryW);
            battery_.Set(buf);
        } else {
            battery_.Set(L"-- W");
        }

        MaybeResend(state, usage);

        bool queried = false;
        if (state == 0) {
            const int interval = usage >= 1.0 ? busyInterval_ : idleInterval_;
            const bool due = lastNvml_ == 0 || (interval > 0 && now - lastNvml_ >= static_cast<ULONGLONG>(interval) * 1000);
            if (due) {
                unsigned int t = 0, mw = 0;
                queried = true;
                lastNvml_ = now;
                if (nvml_.Read(t, mw)) { tempC_ = static_cast<int>(t); powerW_ = mw / 1000.0; haveNvml_ = true; }
                if (!keepNvmlOpen_) nvml_.Close();
            }
        } else {
            // Asleep (or unknown): never touch NVML. Do not close the session here either: nvmlShutdown wakes the GPU
            // from D3 (D0 again ~1 s after every D3). The session is closed right after each read instead.
            lastNvml_ = 0;
            haveNvml_ = false;
        }

        if (state == 0 && haveNvml_) {
            swprintf_s(buf, L"%d °C", tempC_);
            temp_.Set(buf);
            swprintf_s(buf, L"%.2f W", powerW_);
            power_.Set(buf);
        } else {
            temp_.Set(L"-- °C");
            power_.Set(L"0 W");
        }
        swprintf_s(tooltip_, L"NVIDIA GPU: %s", state == 0 ? L"awake (D0)" : state == 3 ? L"asleep (D3)" : state < 0 ? L"unknown" : L"low power");
        if (log_) Log(state, usage, memoryGb, queried);
    }

private:
    // HP OMEN with NVIDIA 577: after a D3 wake the GPU stayed capped near 60 W until the HP GPU power setting was
    // re-sent (fixed in 621.40 with NVPCF 620.67). Off by default. Re-send it once,
    // when the GPU first gets busy after a wake (or after startup). Brief idle wakes (driver housekeeping every
    // 20-30 s) then cost nothing; each re-send starts PowerShell (~0.3 s CPU) and dips GPU power for about 1 s.
    void MaybeResend(int state, double usage) {
        if (!resendOnWake_) return;
        if (state != 0) { resendPending_ = true; return; }
        if (resendPending_ && usage >= resendUsage_) {
            resendPending_ = false;
            RunResend(L"busy-after-wake");
        }
    }

    void RunResend(const wchar_t* tag) {
        wchar_t cmd[1024];
        swprintf_s(cmd, L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -File \"%s\" %s", resendScript_.c_str(), tag);
        STARTUPINFOW si{ sizeof(si) };
        PROCESS_INFORMATION pi{};
        if (CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
    }

    void Initialize() {
        initialized_ = true;
        ReadSettings();
        instanceId_ = FindNvidiaInstanceId();
        luidTag_ = FindNvidiaLuidTag();
        if (PdhOpenQueryW(nullptr, 0, &query_) == ERROR_SUCCESS) {
            PdhAddEnglishCounterW(query_, L"\\GPU Engine(*)\\Utilization Percentage", 0, &engineCounter_);
            PdhAddEnglishCounterW(query_, L"\\GPU Adapter Memory(*)\\Dedicated Usage", 0, &memoryCounter_);
            PdhAddEnglishCounterW(query_, L"\\Energy Meter(RAPL_Package0_PKG)\\Power", 0, &cpuPowerCounter_);
            PdhCollectQueryData(query_);
        }
    }

    void ReadSettings() {
        wchar_t dllPath[MAX_PATH]{};
        HMODULE self = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&FindNvidiaLuidTag), &self);
        GetModuleFileNameW(self, dllPath, MAX_PATH);
        std::wstring dir(dllPath);
        dir = dir.substr(0, dir.find_last_of(L"\\/") + 1);
        ini_ = dir + L"HybridPowerMon.ini";
        logPath_ = dir + L"HybridPowerMon.log";
        resendScript_ = dir + L"HybridPowerMon-omen-resend.ps1";
        resendOnWake_ = GetPrivateProfileIntW(L"config", L"resend_on_wake", 0, ini_.c_str()) != 0;
        resendUsage_ = GetPrivateProfileIntW(L"config", L"resend_usage", 5, ini_.c_str());
        busyInterval_ = GetPrivateProfileIntW(L"config", L"nvml_busy_interval", 2, ini_.c_str());
        idleInterval_ = GetPrivateProfileIntW(L"config", L"nvml_idle_interval", 10, ini_.c_str());
        keepNvmlOpen_ = GetPrivateProfileIntW(L"config", L"keep_nvml_open", 0, ini_.c_str()) != 0;
        log_ = GetPrivateProfileIntW(L"config", L"log", 0, ini_.c_str()) != 0;
    }

    void ReadCounters(double& usage, double& memoryGb) {
        if (!query_ || luidTag_.empty() || PdhCollectQueryData(query_) != ERROR_SUCCESS) return;
        // Usage like Task Manager: sum each engine type across processes, report the busiest engine type.
        std::map<std::wstring, double> byEngine;
        ForEachInstance(engineCounter_, [&](const wchar_t* name, double value) {
            if (!ContainsNoCase(name, luidTag_)) return;
            const wchar_t* eng = wcsstr(name, L"engtype_");
            byEngine[eng ? eng : L""] += value;
        });
        for (const auto& kv : byEngine) usage = std::max(usage, kv.second);
        usage = std::min(usage, 100.0);
        ForEachInstance(memoryCounter_, [&](const wchar_t* name, double value) {
            if (ContainsNoCase(name, luidTag_)) memoryGb += value / (1024.0 * 1024.0 * 1024.0);
        });
    }

    template <typename F>
    void ForEachInstance(PDH_HCOUNTER counter, F f) {
        if (!counter) return;
        DWORD bytes = 0, count = 0;
        if (PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &bytes, &count, nullptr) != PDH_MORE_DATA) return;
        std::vector<BYTE> buf(bytes);
        auto items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buf.data());
        if (PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &bytes, &count, items) != ERROR_SUCCESS) return;
        for (DWORD i = 0; i < count; ++i)
            if (items[i].FmtValue.CStatus == ERROR_SUCCESS || items[i].FmtValue.CStatus == PDH_CSTATUS_NEW_DATA)
                f(items[i].szName, items[i].FmtValue.doubleValue);
    }

    void Log(int state, double usage, double memoryGb, bool queried) {
        FILE* f = nullptr;
        if (_wfopen_s(&f, logPath_.c_str(), L"a") != 0 || !f) return;
        SYSTEMTIME st; GetLocalTime(&st);
        fprintf(f, "%02d:%02d:%02d,D%d,%.1f,%.2f,%d,%d,%.2f\n", st.wHour, st.wMinute, st.wSecond, state, usage, memoryGb,
                queried ? 1 : 0, haveNvml_ ? tempC_ : -1, haveNvml_ ? powerW_ : -1.0);
        fclose(f);
    }

    Item usage_, temp_, memory_, power_, cpuPower_, battery_;
    Nvml nvml_;
    Battery battery_reader_;
    bool initialized_ = false;
    std::wstring instanceId_, luidTag_, ini_, logPath_, resendScript_;
    bool resendOnWake_ = false;  // HP OMEN only, see MaybeResend
    bool resendPending_ = true;  // also re-send on the first busy moment after startup
    int resendUsage_ = 5;        // GPU usage (%) that counts as busy
    PDH_HQUERY query_ = nullptr;
    PDH_HCOUNTER engineCounter_ = nullptr, memoryCounter_ = nullptr, cpuPowerCounter_ = nullptr;
    int busyInterval_ = 2, idleInterval_ = 10;
    bool keepNvmlOpen_ = false, log_ = false;  // an open NVML session lets the driver wake the GPU from D3 (battery idle 19.6 W vs 11.7 W)
    ULONGLONG lastNvml_ = 0;
    bool haveNvml_ = false;
    int tempC_ = 0;
    double powerW_ = 0;
    wchar_t tooltip_[64] = L"";
};

Plugin g_plugin;

}  // namespace

extern "C" __declspec(dllexport) ITMPlugin* TMPluginGetInstance() { return &g_plugin; }
