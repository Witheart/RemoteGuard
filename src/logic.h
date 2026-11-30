#pragma once

#include <string>

namespace rg {

/// Debounces raw boolean signals: activates immediately on true, clears after `clearThreshold` consecutive false values.
class DebounceState {
public:
    explicit DebounceState(int clearThreshold = 2);

    bool Update(bool rawActive);
    void Reset();
    bool IsActive() const { return active_; }

private:
    int clearThreshold_;
    int consecutiveMisses_ = 0;
    bool active_ = false;
};

/// Incrementally parses AweSun / Sunlogin shell log chunks for `currentlyControlled=true|false`.
class SunloginLogParser {
public:
    void FeedChunk(const std::string& chunk);
    void Reset();
    bool IsControlled() const { return controlled_; }

private:
    void ProcessLine(const std::string& line);

    bool controlled_ = false;
    std::string pendingLine_;
};

/// Case-insensitive helper to check if a wide string ends with a suffix.
bool EndsWithInsensitive(const std::wstring& value, const std::wstring& suffix);

/// Case-insensitive helper to check if a wide string starts with a prefix.
bool StartsWithInsensitive(const std::wstring& value, const std::wstring& prefix);

/// Extracts the parent directory of an executable from a Windows service ImagePath or command line.
std::wstring ExtractExeDirectoryFromImagePath(const std::wstring& imagePath);

/// Strips trailing `\flutter` or `\agent` subdirectories to find the AweSun/Sunlogin root directory.
std::wstring NormalizeSunloginRootDir(const std::wstring& exeDir);

/// Returns true if filename matches ToDesk session log pattern `session*.xlog` (excluding `service*.xlog`).
bool IsToDeskSessionLogFilename(const std::wstring& filename);

/// Returns true if a window title indicates an active remote control / being-controlled banner.
bool IsRemoteControlWindowTitle(const std::wstring& title);

/// Clamps opacity to supported range and maps WatermarkSize safely.
int ClampOpacityPercent(int opacity);

/// Returns true if an existing Run registry entry should be updated to the quoted current executable path.
bool NeedsAutoStartPathUpdate(const std::wstring& registeredValue, const std::wstring& currentExePath);

}  // namespace rg
