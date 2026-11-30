#pragma once

#include "logic.h"
#include "types.h"

#include <cstdint>
#include <string>

namespace rg {

/// Probes whether `path` is exclusively locked (or held without read sharing) by another process.
bool IsFileLockedByAnotherProcess(const std::wstring& path);

/// Polls ToDesk, 向日葵 (AweSun/Sunlogin), and Windows RDP remote-control states.
class RemoteDetector {
public:
    RemoteDetector();

    DetectionSnapshot Poll();
    const DetectionSnapshot& LastSnapshot() const { return lastSnapshot_; }

    /// Formats a human-readable diagnostics summary for the tray diagnostics dialog.
    std::wstring BuildDiagnosticsReport(bool excludeFromCaptureSupported) const;

private:
    struct ProcessEntry {
        uint32_t pid = 0;
        std::wstring exeNameLower;
        std::wstring fullPath;
    };

    struct WindowEntry {
        uint32_t pid = 0;
        std::wstring title;
        std::wstring className;
    };

    void PollToDesk(const std::vector<ProcessEntry>& procs, const std::vector<WindowEntry>& windows, ProviderDetection& out);
    void PollSunlogin(const std::vector<ProcessEntry>& procs, const std::vector<WindowEntry>& windows, ProviderDetection& out);
    void PollRdp(ProviderDetection& out);

    DebounceState todeskDebounce_{2};
    DebounceState sunloginDebounce_{2};
    DebounceState rdpDebounce_{2};

    std::wstring trackedSunloginLogPath_;
    uint64_t trackedSunloginOffset_ = 0;
    SunloginLogParser sunloginParser_;

    DetectionSnapshot lastSnapshot_;
};

}  // namespace rg
