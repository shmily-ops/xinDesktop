#pragma once
#include "platform/windows/material/material_api.h"
#include <psapi.h>
#include <array>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

namespace lume::remake {
// UI-thread only. No permanent timer, worker, DLL load or per-frame logging.
class LocalProbe {
    struct Sample {
        ULONGLONG at = 0, cpu = 0;
        SIZE_T working = 0, committed = 0;
        DWORD handles = 0;
        std::array<LumeGlassCounters, 32> glass{};
        int count = -1;
    };
    std::vector<Sample> samples_;
    std::filesystem::path output_;
    static ULONGLONG Time(FILETIME t) {
        return (static_cast<ULONGLONG>(t.dwHighDateTime) << 32) | t.dwLowDateTime;
    }
    static Sample Read() {
        Sample s;
        s.at = GetTickCount64();
        const auto process = GetCurrentProcess();
        FILETIME created{}, exited{}, kernel{}, user{};
        if (GetProcessTimes(process, &created, &exited, &kernel, &user)) s.cpu = Time(kernel) + Time(user);
        PROCESS_MEMORY_COUNTERS_EX memory{};
        if (GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory))) {
            s.working = memory.WorkingSetSize;
            s.committed = memory.PrivateUsage;
        }
        GetProcessHandleCount(process, &s.handles);
        HMODULE module{};
        if (GetModuleHandleExW(0, L"LumeGlass.dll", &module)) {
            const auto proc = GetProcAddress(module, "LumeReadGlassCounters");
            LumeGlassCountersFn read = nullptr;
            static_assert(sizeof(read) == sizeof(proc));
            std::memcpy(&read, &proc, sizeof(read));
            if (read) s.count = read(s.glass.data(), static_cast<uint32_t>(s.glass.size()), sizeof(LumeGlassCounters));
            FreeLibrary(module);
        } else s.count = 0;
        return s;
    }
    void Save() const {
        std::ofstream file(output_);
        file << "elapsed_ms,process_cpu_100ns,working_bytes,private_bytes,handles,glass_count,id,scope,requested_material,frames,checks,idle_timeouts,scene_pixels,surface_pixels,frame_ms_buckets\n";
        for (const auto& s : samples_) {
            const auto prefix = [&] {
                file << s.at - samples_.front().at << ',' << s.cpu << ',' << s.working << ','
                     << s.committed << ',' << s.handles << ',' << s.count;
            };
            if (s.count <= 0) { prefix(); file << ",,,,,,,,\n"; }
            for (int i = 0; i < s.count; ++i) {
                const auto& g = s.glass[static_cast<size_t>(i)];
                prefix();
                file << ',' << g.id << ',' << g.scope << ',' << g.requestedMaterial << ',' << g.frames
                     << ',' << g.checks << ',' << g.idleTimeouts << ',' << g.scenePixels << ',' << g.surfacePixels
                     << ",\"le8/" << g.frameMsBuckets[0] << " le16/" << g.frameMsBuckets[1]
                     << " le33/" << g.frameMsBuckets[2] << " le50/" << g.frameMsBuckets[3]
                     << " le100/" << g.frameMsBuckets[4] << " le250/" << g.frameMsBuckets[5]
                     << " le1000/" << g.frameMsBuckets[6] << " gt1000/" << g.frameMsBuckets[7] << "\"\n";
            }
        }
        file.close();
        if (!file) throw std::ios_base::failure("probe write failed");
    }
public:
    static constexpr UINT_PTR Timer = 0x7491;
    void Start(HWND owner, const std::filesystem::path& directory) noexcept {
        if (!samples_.empty() || directory.empty()) return;
        try {
            output_ = directory / (L"render-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()) + L".csv");
            samples_.reserve(32);
            samples_.push_back(Read());
            if (SetTimer(owner, Timer, 1000, nullptr)) { MessageBeep(MB_OK); return; }
        } catch (...) {}
        std::vector<Sample>().swap(samples_);
        MessageBeep(MB_ICONERROR);
    }
    void Tick(HWND owner, bool finish = false) noexcept {
        if (samples_.empty()) return;
        samples_.push_back(Read());
        if (!finish && samples_.size() < 32 && samples_.back().at - samples_.front().at < 30000) return;
        KillTimer(owner, Timer);
        bool saved = true;
        try { Save(); } catch (...) { saved = false; }
        std::vector<Sample>().swap(samples_);
        if (!saved && !finish) MessageBoxW(owner, L"无法保存性能采样文件。", L"Lume Local", MB_ICONWARNING);
    }
};
} // namespace lume::remake
