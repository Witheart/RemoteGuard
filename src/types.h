#pragma once

#include <string>
#include <vector>

namespace rg {

enum class WatermarkSize {
    Small = 0,
    Medium = 1,
    Large = 2,
    ExtraLarge = 3
};

struct AppConfig {
    int opacityPercent = 45;
    WatermarkSize size = WatermarkSize::Large;
    bool excludeFromCapture = true;
    bool autoStart = false;
};

struct ProviderDetection {
    std::wstring name;
    bool active = false;
    bool rawActive = false;
    std::wstring installDir;
    std::wstring signalDetail;
    std::wstring serviceName;
};

struct DetectionSnapshot {
    ProviderDetection todesk;
    ProviderDetection sunlogin;
    ProviderDetection rdp;
    std::vector<std::wstring> visibleRemoteWindows;

    bool AnyActive() const {
        return todesk.active || sunlogin.active || rdp.active;
    }

    std::wstring ActiveProvidersText() const {
        std::wstring result;
        auto append = [&](const ProviderDetection& p) {
            if (!p.active) return;
            if (!result.empty()) result += L" / ";
            result += p.name;
        };
        append(todesk);
        append(sunlogin);
        append(rdp);
        return result;
    }
};

}  // namespace rg
