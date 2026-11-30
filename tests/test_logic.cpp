#include "../src/detector.h"
#include "../src/logic.h"

#include <windows.h>

#include <cassert>
#include <cstdio>
#include <string>

using namespace rg;

namespace {

int gFailures = 0;

void Check(bool cond, const char* expr, int line) {
    if (!cond) {
        std::fprintf(stderr, "[FAIL] Line %d: %s\n", line, expr);
        ++gFailures;
    }
}

#define EXPECT_TRUE(x) Check((x), #x, __LINE__)
#define EXPECT_FALSE(x) Check(!(x), "!(" #x ")", __LINE__)
#define EXPECT_EQ_W(a, b) Check((a) == (b), #a " == " #b, __LINE__)

void TestDebounceState() {
    DebounceState db(2);
    EXPECT_FALSE(db.IsActive());
    EXPECT_FALSE(db.Update(false));

    // Immediate activation on first positive sample.
    EXPECT_TRUE(db.Update(true));
    EXPECT_TRUE(db.IsActive());

    // One negative sample does not clear yet.
    EXPECT_TRUE(db.Update(false));
    EXPECT_TRUE(db.IsActive());

    // Positive sample resets the miss streak.
    EXPECT_TRUE(db.Update(true));
    EXPECT_TRUE(db.Update(false));
    EXPECT_TRUE(db.IsActive());

    // Second consecutive negative sample clears active state.
    EXPECT_FALSE(db.Update(false));
    EXPECT_FALSE(db.IsActive());

    db.Update(true);
    db.Reset();
    EXPECT_FALSE(db.IsActive());
}

void TestSunloginLogParser() {
    SunloginLogParser parser;
    EXPECT_FALSE(parser.IsControlled());

    parser.FeedChunk("[123] currentlyControlled=false\n");
    EXPECT_FALSE(parser.IsControlled());

    parser.FeedChunk("[123] current icon decision factors: networkOnline=true, currentlyControlled=true\n");
    EXPECT_TRUE(parser.IsControlled());

    // Multiple transitions in a single chunk: last one wins.
    parser.FeedChunk(
        "[123] currentlyControlled=false\n"
        "[123] currentlyControlled=true\n"
        "[123] currentlyControlled=false\n");
    EXPECT_FALSE(parser.IsControlled());

    // Split token across chunk boundaries.
    parser.FeedChunk("[123] status: currentlyControl");
    EXPECT_FALSE(parser.IsControlled());
    parser.FeedChunk("led=true\n");
    EXPECT_TRUE(parser.IsControlled());

    // Unrelated lines keep current state.
    parser.FeedChunk("[123] websocket heartbeat ok\n");
    EXPECT_TRUE(parser.IsControlled());

    parser.Reset();
    EXPECT_FALSE(parser.IsControlled());
}

void TestPathAndFilenameHelpers() {
    EXPECT_EQ_W(
        ExtractExeDirectoryFromImagePath(L"\"C:\\software\\todesk\\ToDesk.exe\" --runservice --launchhide"),
        L"C:\\software\\todesk");
    EXPECT_EQ_W(
        ExtractExeDirectoryFromImagePath(L"C:\\software\\Oray\\AweSun\\OldAweSun.exe --mod=service"),
        L"C:\\software\\Oray\\AweSun");
    EXPECT_EQ_W(
        ExtractExeDirectoryFromImagePath(L"\"C:\\Program Files\\ToDesk\\ToDesk.exe\""),
        L"C:\\Program Files\\ToDesk");

    EXPECT_EQ_W(
        NormalizeSunloginRootDir(L"C:\\software\\Oray\\AweSun\\flutter"),
        L"C:\\software\\Oray\\AweSun");
    EXPECT_EQ_W(
        NormalizeSunloginRootDir(L"C:\\software\\Oray\\AweSun\\agent\\"),
        L"C:\\software\\Oray\\AweSun");
    EXPECT_EQ_W(
        NormalizeSunloginRootDir(L"C:\\software\\Oray\\AweSun"),
        L"C:\\software\\Oray\\AweSun");

    EXPECT_TRUE(IsToDeskSessionLogFilename(L"session_tqxgbq_2026_11_30.xlog"));
    EXPECT_TRUE(IsToDeskSessionLogFilename(L"sessionZRTC_ayjosl_2026_11_30.xlog"));
    EXPECT_TRUE(IsToDeskSessionLogFilename(L"SessionWEBRTC_ssozfp.XLOG"));
    EXPECT_FALSE(IsToDeskSessionLogFilename(L"service_vlvyzh_2026_11_30.xlog"));
    EXPECT_FALSE(IsToDeskSessionLogFilename(L"session_notes.txt"));

    EXPECT_TRUE(IsRemoteControlWindowTitle(L"您的桌面正在被远程控制"));
    EXPECT_TRUE(IsRemoteControlWindowTitle(L"Remote Control Session"));
    EXPECT_FALSE(IsRemoteControlWindowTitle(L"ToDesk"));
}

void TestFileLockProbe() {
    wchar_t tempDir[MAX_PATH]{};
    wchar_t tempFile[MAX_PATH]{};
    DWORD n = GetTempPathW(MAX_PATH, tempDir);
    EXPECT_TRUE(n > 0);
    UINT u = GetTempFileNameW(tempDir, L"rgL", 0, tempFile);
    EXPECT_TRUE(u != 0);

    // Unlocked initially.
    EXPECT_FALSE(IsFileLockedByAnotherProcess(tempFile));

    // Exclusive lock (dwShareMode = 0) simulates ToDesk locking session*.xlog.
    HANDLE hLock = CreateFileW(
        tempFile,
        GENERIC_WRITE | GENERIC_READ,
        0,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    EXPECT_TRUE(hLock != INVALID_HANDLE_VALUE);
    EXPECT_TRUE(IsFileLockedByAnotherProcess(tempFile));

    CloseHandle(hLock);
    EXPECT_FALSE(IsFileLockedByAnotherProcess(tempFile));

    DeleteFileW(tempFile);
}

void TestDetectorLiveEnvironment() {
    RemoteDetector detector;
    DetectionSnapshot snap = detector.Poll();
    // On this PC both ToDesk and AweSun should be discovered cleanly (whether idle or active).
    EXPECT_FALSE(snap.todesk.installDir.empty());
    EXPECT_FALSE(snap.sunlogin.installDir.empty());
}

void TestAutoStartPathSyncHelper() {
    const std::wstring exe = L"C:\\software\\RemoteGuard\\RemoteGuard.exe";

    // Exact quoted match (same case and different case): no update needed.
    EXPECT_FALSE(NeedsAutoStartPathUpdate(L"\"C:\\software\\RemoteGuard\\RemoteGuard.exe\"", exe));
    EXPECT_FALSE(NeedsAutoStartPathUpdate(L"  \"c:\\SOFTWARE\\remoteguard\\RemoteGuard.EXE\"  ", exe));

    // Different directory (executable moved): update needed.
    EXPECT_TRUE(NeedsAutoStartPathUpdate(L"\"F:\\0001_CODE\\antigravity_workspace\\RemoteGuard\\dist\\RemoteGuard.exe\"", exe));

    // Unquoted matching path: normalize to quoted entry.
    EXPECT_TRUE(NeedsAutoStartPathUpdate(L"C:\\software\\RemoteGuard\\RemoteGuard.exe", exe));

    // Empty registered value or empty current path: never trigger update.
    EXPECT_FALSE(NeedsAutoStartPathUpdate(L"", exe));
    EXPECT_FALSE(NeedsAutoStartPathUpdate(L"   ", exe));
    EXPECT_FALSE(NeedsAutoStartPathUpdate(L"\"C:\\software\\RemoteGuard\\RemoteGuard.exe\"", L""));
}

}  // namespace

int main() {
    TestDebounceState();
    TestSunloginLogParser();
    TestPathAndFilenameHelpers();
    TestFileLockProbe();
    TestDetectorLiveEnvironment();
    TestAutoStartPathSyncHelper();

    if (gFailures == 0) {
        std::printf("All RemoteGuard unit tests passed.\n");
        return 0;
    }
    std::fprintf(stderr, "%d test(s) failed.\n", gFailures);
    return 1;
}
