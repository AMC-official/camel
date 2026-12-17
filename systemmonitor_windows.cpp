#include "systemmonitor.h"

#include <QStringList>
#include <algorithm>
#include <string>
#include <vector>
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#include <windows.h>
#include <psapi.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <dxgi.h>

namespace {

struct NvmlMemory {
    unsigned long long total;
    unsigned long long free;
    unsigned long long used;
};

using NvmlInit = int (*)();
using NvmlShutdown = int (*)();
using NvmlCount = int (*)(unsigned int *);
using NvmlHandle = int (*)(unsigned int, void **);
using NvmlMemoryInfo = int (*)(void *, NvmlMemory *);
using NvmlName = int (*)(void *, char *, unsigned int);

class WindowsBackend : public SystemMonitorBackend {
public:
    WindowsBackend()
    {
        readCpuTimes(&m_prevIdle, &m_prevKernel, &m_prevUser);
        loadNvml();
    }

    ~WindowsBackend() override
    {
        if (m_nvml)
            m_nvmlShutdown();
        if (m_nvmlModule)
            FreeLibrary(m_nvmlModule);
    }

    QString platformName() const override { return QStringLiteral("Windows"); }

    SystemSample sample() override
    {
        SystemSample s;
        s.platform = platformName();
        s.swapLabel = QStringLiteral("Page file");

        // ---- CPU: GetSystemTimes ----
        ULARGE_INTEGER idle{}, kernel{}, user{};
        if (readCpuTimes(&idle, &kernel, &user)) {
            const ULONGLONG dIdle = idle.QuadPart - m_prevIdle.QuadPart;
            const ULONGLONG dKernel = kernel.QuadPart - m_prevKernel.QuadPart;
            const ULONGLONG dUser = user.QuadPart - m_prevUser.QuadPart;
            const ULONGLONG dTotal = dKernel + dUser;
            if (dTotal > 0) {
                const double pct = 100.0 * static_cast<double>(dTotal - dIdle)
                                   / static_cast<double>(dTotal);
                s.cpu.valid = true;
                s.cpu.percent = std::clamp(pct, 0.0, 100.0);
            }
            m_prevIdle = idle;
            m_prevKernel = kernel;
            m_prevUser = user;
        }

        // ---- RAM: GlobalMemoryStatusEx ----
        MEMORYSTATUSEX ms{};
        ms.dwLength = sizeof(ms);
        if (GlobalMemoryStatusEx(&ms)) {
            s.ram.valid = true;
            s.ram.totalBytes = static_cast<qint64>(ms.ullTotalPhys);
            s.ram.usedBytes = static_cast<qint64>(ms.ullTotalPhys - ms.ullAvailPhys);
            s.ram.availableBytes = static_cast<qint64>(ms.ullAvailPhys);
            s.ram.percent = ms.dwMemoryLoad;
        }

        // ---- Page file / commit charge: GetPerformanceInfo ----
        PERFORMANCE_INFORMATION pi{};
        pi.cb = sizeof(pi);
        if (GetPerformanceInfo(&pi, sizeof(pi)) && pi.CommitLimit > pi.CommitTotal) {
            const qint64 page = static_cast<qint64>(pi.PageSize);
            s.swap.valid = true;
            s.swap.totalBytes = static_cast<qint64>(pi.CommitLimit) * page;
            s.swap.usedBytes = static_cast<qint64>(pi.CommitTotal) * page;
            if (s.swap.totalBytes > 0)
                s.swap.percent = 100.0 * static_cast<double>(s.swap.usedBytes)
                                 / static_cast<double>(s.swap.totalBytes);
        }

        // ---- VRAM: NVML first, then DXGI total + PDH GPU adapter usage ----
        s.gpus = readNvidiaNvml();
        if (s.gpus.isEmpty())
            s.gpus = readDxgiWithPdh();
        if (s.gpus.isEmpty())
            s.notes << QStringLiteral("No supported GPU found");
        return s;
    }

private:
    ULARGE_INTEGER m_prevIdle{}, m_prevKernel{}, m_prevUser{};
    HMODULE m_nvmlModule = nullptr;
    bool m_nvml = false;
    NvmlShutdown m_nvmlShutdown = nullptr;
    NvmlCount m_nvmlCount = nullptr;
    NvmlHandle m_nvmlDeviceHandle = nullptr;
    NvmlMemoryInfo m_nvmlMemoryInfo = nullptr;
    NvmlName m_nvmlName = nullptr;

    static bool readCpuTimes(ULARGE_INTEGER *idle, ULARGE_INTEGER *kernel, ULARGE_INTEGER *user)
    {
        FILETIME i{}, k{}, u{};
        if (!GetSystemTimes(&i, &k, &u))
            return false;
        idle->LowPart = i.dwLowDateTime; idle->HighPart = static_cast<DWORD>(i.dwHighDateTime);
        kernel->LowPart = k.dwLowDateTime; kernel->HighPart = static_cast<DWORD>(k.dwHighDateTime);
        user->LowPart = u.dwLowDateTime; user->HighPart = static_cast<DWORD>(u.dwHighDateTime);
        return true;
    }

    void loadNvml()
    {
        m_nvmlModule = LoadLibraryW(L"nvml.dll");
        if (!m_nvmlModule) {
            wchar_t path[MAX_PATH] = {};
            if (GetSystemDirectoryW(path, MAX_PATH)) {
                std::wstring full = std::wstring(path) + L"\\nvml.dll";
                m_nvmlModule = LoadLibraryW(full.c_str());
            }
        }
        if (!m_nvmlModule)
            return;
        auto init = reinterpret_cast<NvmlInit>(GetProcAddress(m_nvmlModule, "nvmlInit_v2"));
        m_nvmlShutdown = reinterpret_cast<NvmlShutdown>(GetProcAddress(m_nvmlModule, "nvmlShutdown"));
        m_nvmlCount = reinterpret_cast<NvmlCount>(GetProcAddress(m_nvmlModule, "nvmlDeviceGetCount_v2"));
        m_nvmlDeviceHandle = reinterpret_cast<NvmlHandle>(GetProcAddress(m_nvmlModule, "nvmlDeviceGetHandleByIndex_v2"));
        m_nvmlMemoryInfo = reinterpret_cast<NvmlMemoryInfo>(GetProcAddress(m_nvmlModule, "nvmlDeviceGetMemoryInfo"));
        m_nvmlName = reinterpret_cast<NvmlName>(GetProcAddress(m_nvmlModule, "nvmlDeviceGetName"));
        if (!init || !m_nvmlCount || !m_nvmlDeviceHandle || !m_nvmlMemoryInfo)
            return;
        m_nvml = (init() == 0);
    }

    QVector<GpuStats> readNvidiaNvml()
    {
        QVector<GpuStats> out;
        if (!m_nvml)
            return out;
        unsigned int count = 0;
        if (m_nvmlCount(&count) != 0)
            return out;
        for (unsigned int i = 0; i < count; ++i) {
            void *dev = nullptr;
            if (m_nvmlDeviceHandle(i, &dev) != 0 || !dev)
                continue;
            NvmlMemory mem{};
            if (m_nvmlMemoryInfo(dev, &mem) != 0 || mem.total == 0)
                continue;
            GpuStats g;
            g.usedBytes = static_cast<qint64>(mem.used);
            g.totalBytes = static_cast<qint64>(mem.total);
            g.percent = 100.0 * static_cast<double>(g.usedBytes) / static_cast<double>(g.totalBytes);
            char name[128] = {};
            if (m_nvmlName && m_nvmlName(dev, name, sizeof(name)) == 0 && name[0])
                g.name = QString::fromLocal8Bit(name);
            else
                g.name = QStringLiteral("NVIDIA GPU %1").arg(i);
            out.append(g);
        }
        return out;
    }

    static qint64 sumPdhCounter(const wchar_t *path)
    {
        PDH_HQUERY query = nullptr;
        PDH_HCOUNTER counter = nullptr;
        if (PdhOpenQueryW(nullptr, 0, &query) != ERROR_SUCCESS)
            return -1;
        if (PdhAddEnglishCounterW(query, path, 0, &counter) != ERROR_SUCCESS) {
            PdhCloseQuery(query);
            return -1;
        }
        PdhCollectQueryData(query);
        Sleep(120);
        PdhCollectQueryData(query);
        DWORD size = 0;
        DWORD count = 0;
        PDH_STATUS st = PdhGetFormattedCounterArrayW(counter, PDH_FMT_LARGE, &size, &count, nullptr);
        if (st != PDH_MORE_DATA || size == 0) {
            PdhCloseQuery(query);
            return -1;
        }
        std::vector<BYTE> buf(size);
        auto *items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W *>(buf.data());
        st = PdhGetFormattedCounterArrayW(counter, PDH_FMT_LARGE, &size, &count, items);
        qint64 total = 0;
        if (st == ERROR_SUCCESS) {
            for (DWORD i = 0; i < count; ++i) {
                if (items[i].FmtValue.CStatus == PDH_CSTATUS_VALID_DATA
                    || items[i].FmtValue.CStatus == PDH_CSTATUS_NEW_DATA)
                    total += static_cast<qint64>(items[i].FmtValue.largeValue);
            }
        } else {
            total = -1;
        }
        PdhCloseQuery(query);
        return total;
    }

    static QVector<GpuStats> readDxgiWithPdh()
    {
        QVector<GpuStats> out;
        IDXGIFactory1 *factory = nullptr;
        if (FAILED(CreateDXGIFactory1(IID_IDXGIFactory1,
                                      reinterpret_cast<void **>(&factory))) || !factory)
            return out;
        QStringList names;
        qint64 totalBytes = 0;
        for (UINT i = 0;; ++i) {
            IDXGIAdapter1 *adapter = nullptr;
            if (factory->EnumAdapters1(i, &adapter) == DXGI_ERROR_NOT_FOUND)
                break;
            if (!adapter)
                continue;
            DXGI_ADAPTER_DESC1 desc{};
            if (SUCCEEDED(adapter->GetDesc1(&desc))) {
                if (!(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)
                    && desc.DedicatedVideoMemory > 0) {
                    totalBytes += static_cast<qint64>(desc.DedicatedVideoMemory);
                    names << QString::fromWCharArray(desc.Description);
                }
            }
            adapter->Release();
        }
        factory->Release();
        if (totalBytes <= 0)
            return out;
        const qint64 used = sumPdhCounter(L"\\GPU Adapter Memory(*)\\Dedicated Usage");
        GpuStats g;
        g.name = names.join(QStringLiteral(", "));
        g.totalBytes = totalBytes;
        if (used >= 0) {
            g.usedBytes = qBound<qint64>(0, used, totalBytes);
            g.usedKnown = true;
            g.percent = 100.0 * static_cast<double>(g.usedBytes) / static_cast<double>(totalBytes);
        } else {
            // DXGI reports the total dedicated VRAM. If Windows GPU counters
            // are unavailable, do not invent a used value.
            g.usedKnown = false;
            g.usedBytes = -1;
            g.percent = -1.0;
        }
        out.append(g);
        return out;
    }
};

} // namespace

SystemMonitorBackend *createSystemMonitorBackend()
{
    return new WindowsBackend();
}
