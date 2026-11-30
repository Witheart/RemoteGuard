#include "logic.h"

#include <algorithm>
#include <cwctype>

namespace rg {

namespace {

wchar_t ToLowerW(wchar_t ch) {
    return static_cast<wchar_t>(std::towlower(ch));
}

std::wstring TrimWhitespace(const std::wstring& s) {
    size_t start = 0;
    while (start < s.size() && std::iswspace(s[start])) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && std::iswspace(s[end - 1])) {
        --end;
    }
    return s.substr(start, end - start);
}

std::wstring StripTrailingSlashes(std::wstring s) {
    while (s.size() > 3 && (s.back() == L'\\' || s.back() == L'/')) {
        s.pop_back();
    }
    if (s.size() == 2 && s[1] == L':') {
        return s;
    }
    while (!s.empty() && (s.back() == L'\\' || s.back() == L'/') && !(s.size() == 3 && s[1] == L':')) {
        s.pop_back();
    }
    return s;
}

}  // namespace

DebounceState::DebounceState(int clearThreshold)
    : clearThreshold_(std::max(1, clearThreshold)) {}

bool DebounceState::Update(bool rawActive) {
    if (rawActive) {
        active_ = true;
        consecutiveMisses_ = 0;
        return active_;
    }

    if (!active_) {
        consecutiveMisses_ = 0;
        return false;
    }

    ++consecutiveMisses_;
    if (consecutiveMisses_ >= clearThreshold_) {
        active_ = false;
        consecutiveMisses_ = 0;
    }
    return active_;
}

void DebounceState::Reset() {
    active_ = false;
    consecutiveMisses_ = 0;
}

void SunloginLogParser::FeedChunk(const std::string& chunk) {
    if (chunk.empty()) {
        return;
    }

    pendingLine_.append(chunk);

    size_t start = 0;
    while (true) {
        size_t newlinePos = pendingLine_.find('\n', start);
        if (newlinePos == std::string::npos) {
            break;
        }
        std::string line = pendingLine_.substr(start, newlinePos - start);
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        ProcessLine(line);
        start = newlinePos + 1;
    }

    if (start > 0) {
        pendingLine_.erase(0, start);
    }

    // Check incomplete trailing line as well in case the log writer hasn't flushed '\n' yet,
    // without erasing pendingLine_ so a split token across reads still completes cleanly.
    if (!pendingLine_.empty()) {
        ProcessLine(pendingLine_);
    }

    // Prevent unbounded growth on unusually long lines without newlines.
    if (pendingLine_.size() > 4096) {
        pendingLine_.erase(0, pendingLine_.size() - 512);
    }
}

void SunloginLogParser::ProcessLine(const std::string& line) {
    static const char kTrueToken[] = "currentlyControlled=true";
    static const char kFalseToken[] = "currentlyControlled=false";

    size_t posTrue = line.rfind(kTrueToken);
    size_t posFalse = line.rfind(kFalseToken);

    if (posTrue == std::string::npos && posFalse == std::string::npos) {
        return;
    }
    if (posTrue != std::string::npos && (posFalse == std::string::npos || posTrue > posFalse)) {
        controlled_ = true;
    } else {
        controlled_ = false;
    }
}

void SunloginLogParser::Reset() {
    controlled_ = false;
    pendingLine_.clear();
}

bool StartsWithInsensitive(const std::wstring& value, const std::wstring& prefix) {
    if (value.size() < prefix.size()) {
        return false;
    }
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (ToLowerW(value[i]) != ToLowerW(prefix[i])) {
            return false;
        }
    }
    return true;
}

bool EndsWithInsensitive(const std::wstring& value, const std::wstring& suffix) {
    if (value.size() < suffix.size()) {
        return false;
    }
    size_t offset = value.size() - suffix.size();
    for (size_t i = 0; i < suffix.size(); ++i) {
        if (ToLowerW(value[offset + i]) != ToLowerW(suffix[i])) {
            return false;
        }
    }
    return true;
}

std::wstring ExtractExeDirectoryFromImagePath(const std::wstring& imagePath) {
    std::wstring trimmed = TrimWhitespace(imagePath);
    if (trimmed.empty()) {
        return L"";
    }

    std::wstring exePath;
    if (trimmed.front() == L'"') {
        size_t closeQuote = trimmed.find(L'"', 1);
        if (closeQuote == std::wstring::npos) {
            exePath = trimmed.substr(1);
        } else {
            exePath = trimmed.substr(1, closeQuote - 1);
        }
    } else {
        // Handle unquoted paths, including paths that may contain spaces before `.exe`.
        std::wstring lower = trimmed;
        std::transform(lower.begin(), lower.end(), lower.begin(), ToLowerW);
        size_t exePos = lower.find(L".exe");
        if (exePos != std::wstring::npos) {
            size_t endPos = exePos + 4;
            if (endPos == trimmed.size() || std::iswspace(trimmed[endPos])) {
                exePath = trimmed.substr(0, endPos);
            }
        }
        if (exePath.empty()) {
            size_t spacePos = trimmed.find(L' ');
            exePath = (spacePos == std::wstring::npos) ? trimmed : trimmed.substr(0, spacePos);
        }
    }

    size_t slashPos = exePath.find_last_of(L"\\/");
    if (slashPos == std::wstring::npos) {
        return L"";
    }
    return StripTrailingSlashes(exePath.substr(0, slashPos));
}

std::wstring NormalizeSunloginRootDir(const std::wstring& exeDir) {
    std::wstring dir = StripTrailingSlashes(TrimWhitespace(exeDir));
    if (dir.empty()) {
        return L"";
    }
    if (EndsWithInsensitive(dir, L"\\flutter") || EndsWithInsensitive(dir, L"/flutter")) {
        dir = dir.substr(0, dir.size() - 8);
    } else if (EndsWithInsensitive(dir, L"\\agent") || EndsWithInsensitive(dir, L"/agent")) {
        dir = dir.substr(0, dir.size() - 6);
    }
    return StripTrailingSlashes(dir);
}

bool IsToDeskSessionLogFilename(const std::wstring& filename) {
    return StartsWithInsensitive(filename, L"session") && EndsWithInsensitive(filename, L".xlog");
}

bool IsRemoteControlWindowTitle(const std::wstring& title) {
    if (title.empty()) {
        return false;
    }
    if (title.find(L"正在被") != std::wstring::npos ||
        title.find(L"被控") != std::wstring::npos ||
        title.find(L"远程控制中") != std::wstring::npos) {
        return true;
    }

    std::wstring lower = title;
    std::transform(lower.begin(), lower.end(), lower.begin(), ToLowerW);
    return lower.find(L"remote control") != std::wstring::npos ||
           lower.find(L"being controlled") != std::wstring::npos;
}

int ClampOpacityPercent(int opacity) {
    if (opacity < 10) return 10;
    if (opacity > 95) return 95;
    return opacity;
}

bool NeedsAutoStartPathUpdate(const std::wstring& registeredValue, const std::wstring& currentExePath) {
    std::wstring trimmedReg = TrimWhitespace(registeredValue);
    std::wstring trimmedExe = TrimWhitespace(currentExePath);
    if (trimmedReg.empty() || trimmedExe.empty()) {
        return false;
    }

    std::wstring expected = L"\"" + trimmedExe + L"\"";
    if (trimmedReg.size() != expected.size()) {
        return true;
    }
    for (size_t i = 0; i < expected.size(); ++i) {
        if (ToLowerW(trimmedReg[i]) != ToLowerW(expected[i])) {
            return true;
        }
    }
    return false;
}

}  // namespace rg
