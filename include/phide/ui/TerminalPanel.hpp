#pragma once

#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <string>
#include <vector>
#include <memory>
#include <atomic>
#include <thread>
#include <mutex>
#include <functional>
#include <optional>
#include <windows.h>
#include <filesystem>
#include "phide/app/AppConfig.hpp"
#include "phide/ui/Theme.hpp"
#include "phide/ui/LucideIcons.hpp"
#include "phide/dev/DevWorkflowEngines.hpp"
#include "phide/dev/DapClient.hpp"

namespace phide::ui {

/**
 * @brief Shell type for integrated terminal tab.
 */
enum class TerminalShellType {
    PowerShell,
    Cmd,
    GitBash,
    Node,
    Python,
    LiveServer,
    DebugConsole,
    Custom
};

/**
 * @brief Debug execution toolbar actions (Continue, Step Over, Step Into, Step Out, Restart, Stop).
 */
enum class DebugAction {
    None,
    Continue,  ///< Continue execution (F5)
    Pause,     ///< Pause running target (F6)
    StepOver,  ///< Step over next instruction (F10)
    StepInto,  ///< Step into function call (F11)
    StepOut,   ///< Step out of current function (Shift+F11)
    Restart,   ///< Restart debug session (Ctrl+Shift+F5)
    Stop       ///< Stop debugging session (Shift+F5)
};

/**
 * @brief Identifies the active debugger engine backend.
 */
enum class DebugBackend {
    None,
    Node,
    Pdb
};

/**
 * @brief Bounding box and target for clickable hyperlinks (e.g. http://localhost:5500).
 */
struct TerminalUrlHit {
    std::wstring url;
    D2D1_RECT_F bounds{};
};

struct TerminalProblemHit {
    std::wstring filePath;
    int line1Based = 1;
    int col1Based = 1;
    D2D1_RECT_F bounds{};
};

/**
 * @struct TerminalProfileDef
 * @brief Represents a detected installed shell runtime on the user's PC.
 */
struct TerminalProfileDef {
    std::wstring name;
    TerminalShellType type;
    std::wstring exePath;
    std::wstring args;
    bool isAvailable = false;
};

/**
 * @brief Automatically detects available shells installed on user's machine (cmd, powershell, git bash, node, python).
 */
inline std::vector<TerminalProfileDef> DetectAvailableShells() {
    std::vector<TerminalProfileDef> profiles;

    // 1. Windows PowerShell
    wchar_t sysDir[MAX_PATH] = { 0 };
    GetSystemDirectoryW(sysDir, MAX_PATH);
    std::wstring psPath = std::wstring(sysDir) + L"\\WindowsPowerShell\\v1.0\\powershell.exe";
    bool hasPs = std::filesystem::exists(psPath) || (SearchPathW(NULL, L"powershell.exe", NULL, 0, NULL, NULL) > 0);
    profiles.push_back({ L"Windows PowerShell", TerminalShellType::PowerShell, hasPs ? psPath : L"powershell.exe", L"-NoLogo", hasPs });

    // 2. Command Prompt
    std::wstring cmdPath = std::wstring(sysDir) + L"\\cmd.exe";
    bool hasCmd = std::filesystem::exists(cmdPath) || (SearchPathW(NULL, L"cmd.exe", NULL, 0, NULL, NULL) > 0);
    profiles.push_back({ L"Command Prompt", TerminalShellType::Cmd, hasCmd ? cmdPath : L"cmd.exe", L"/K", hasCmd });

    // 3. Git Bash (auto-detected from Program Files or PATH)
    std::vector<std::wstring> bashCandidates = {
        L"C:\\Program Files\\Git\\bin\\bash.exe",
        L"C:\\Program Files (x86)\\Git\\bin\\bash.exe",
        L"C:\\Program Files\\Git\\usr\\bin\\bash.exe"
    };
    std::wstring bashPath;
    bool hasBash = false;
    for (const auto& cand : bashCandidates) {
        if (std::filesystem::exists(cand)) {
            bashPath = cand;
            hasBash = true;
            break;
        }
    }
    if (!hasBash && SearchPathW(NULL, L"bash.exe", NULL, 0, NULL, NULL) > 0) {
        bashPath = L"bash.exe";
        hasBash = true;
    }
    if (hasBash) {
        profiles.push_back({ L"Git Bash", TerminalShellType::GitBash, bashPath, L"--login -i", true });
    }

    // 4. Node.js Terminal (auto-detected from Program Files or PATH)
    std::vector<std::wstring> nodeCandidates = {
        L"C:\\Program Files\\nodejs\\node.exe",
        L"C:\\Program Files (x86)\\nodejs\\node.exe"
    };
    std::wstring nodePath;
    bool hasNode = false;
    for (const auto& cand : nodeCandidates) {
        if (std::filesystem::exists(cand)) {
            nodePath = cand;
            hasNode = true;
            break;
        }
    }
    if (!hasNode && SearchPathW(NULL, L"node.exe", NULL, 0, NULL, NULL) > 0) {
        nodePath = L"node.exe";
        hasNode = true;
    }
    if (hasNode) {
        profiles.push_back({ L"Node.js", TerminalShellType::Node, nodePath, L"", true });
    }

    // 5. Python Terminal (if installed)
    if (SearchPathW(NULL, L"python.exe", NULL, 0, NULL, NULL) > 0 || SearchPathW(NULL, L"py.exe", NULL, 0, NULL, NULL) > 0) {
        profiles.push_back({ L"Python", TerminalShellType::Python, L"python.exe", L"-i", true });
    }

    // 6. Windows Subsystem for Linux (WSL)
    std::wstring wslPath = std::wstring(sysDir) + L"\\wsl.exe";
    if (std::filesystem::exists(wslPath) || SearchPathW(NULL, L"wsl.exe", NULL, 0, NULL, NULL) > 0) {
        profiles.push_back({ L"WSL (Linux Shell)", TerminalShellType::Custom,
                             std::filesystem::exists(wslPath) ? wslPath : L"wsl.exe", L"", true });
    }

    // 7. PowerShell 7 (pwsh)
    wchar_t pwshBuf[MAX_PATH] = {};
    if (SearchPathW(NULL, L"pwsh.exe", NULL, MAX_PATH, pwshBuf, NULL) > 0) {
        profiles.push_back({ L"PowerShell 7 (pwsh)", TerminalShellType::Custom, pwshBuf, L"-NoLogo", true });
    }

    return profiles;
}

/**
 * @brief Represents a single colored segment in a terminal output line.
 */
struct TerminalSpan {
    std::wstring text;
    D2D1_COLOR_F color;
    bool bold = false;
};

/**
 * @brief Formatted terminal line with colored spans.
 */
struct TerminalLine {
    std::vector<TerminalSpan> spans;
    std::wstring rawText;
    bool hasProblemMatch = false;
    std::wstring problemFile;
    int problemLine1 = 1;
    int problemCol1 = 1;
    size_t problemLinkStart = 0;
    size_t problemLinkLen = 0;
};

/**
 * @brief Terminal buffer text position (0-based line and column).
 */
struct TerminalPos {
    int line = 0;
    int col = 0;
    bool operator==(const TerminalPos& o) const noexcept { return line == o.line && col == o.col; }
    bool operator<(const TerminalPos& o) const noexcept {
        if (line != o.line) return line < o.line;
        return col < o.col;
    }
    bool operator<=(const TerminalPos& o) const noexcept {
        return *this < o || *this == o;
    }
};

/**
 * @brief Interactive text selection in terminal panel.
 */
struct TerminalSelection {
    bool active = false;
    TerminalPos start{};
    TerminalPos end{};

    bool hasSelection() const noexcept {
        return active && !(start == end);
    }
    TerminalPos getStart() const noexcept {
        return (start < end) ? start : end;
    }
    TerminalPos getEnd() const noexcept {
        return (start < end) ? end : start;
    }
    void clear() noexcept {
        active = false;
        start = {};
        end = {};
    }
};

/**
 * @brief Represents a tracked command execution block for Command Decorations (#10).
 */
struct TerminalCommandBlock {
    size_t startLine = 0;
    size_t endLine = 0;
    uint64_t startTick = 0;
    uint64_t endTick = 0;
    int exitCode = 0;
    bool completed = false;
    std::wstring commandText;
    D2D1_RECT_F rowBounds{};
    D2D1_RECT_F copyBtnBounds{};
    D2D1_RECT_F rerunBtnBounds{};
};

/**
 * @brief Represents an interactive terminal tab session.
 */
struct TerminalTab {
    std::wstring title;
    TerminalShellType shellType = TerminalShellType::PowerShell;
    std::wstring workingDir;
    std::wstring associatedFilePath;
    bool isServerTab = false;
    bool canClose = true;
    bool hasError = false;
    bool serverReadyFired = false;
    std::wstring lastErrorText;
    std::wstring serverMonitorBuffer;
    std::wstring detectedServerUrl;
    std::function<void(const std::wstring&, const std::wstring&)> onErrorCallback;
    std::function<void(const std::wstring&, const std::wstring&)> onReadyCallback;
    std::function<void(const std::wstring& filePath, int lineNum, const std::wstring& errorMsg, const std::wstring& token)> onExecutionError;
    std::function<void()> onClearRuntimeErrors;
    std::function<void(const std::wstring& filePath, int lineNum)> onDebugPaused;
    std::function<void()> onDebugResumed;
    std::function<void()> onDebugEnded;
    bool isIdleDebugConsole = false;
    bool hasCustomTitle = false;
    int maxScrollbackLines = 5000;
    DebugBackend debugBackend = DebugBackend::None;
    size_t lastScannedLineIdx = 0;
    bool hadExecutionErrorInCurrentCommand = false;
    std::wstring pendingErrorFile;
    int pendingErrorLine = 0;
    std::wstring pendingErrorToken;
    phide::dev::ProblemMatcherState problemMatcherState;
    std::function<void(const phide::dev::ProblemMatch&)> onProblemMatched;

    HANDLE hProcess = NULL;
    HANDLE hThread = NULL;
    HANDLE hStdinWrite = NULL;
    HANDLE hStdoutRead = NULL;
    HANDLE hStderrRead = NULL;
    void* hPC = nullptr;
    std::mutex ptyMutex;
    DWORD processId = 0;
    std::atomic<int> processExitCode{-1};
    std::atomic<bool> isAlive{false};
    bool isConPty = false;
    std::wstring customCommand;
    size_t conPtyCursorCol = 0;
    size_t conPtyCursorLine = 0;
    size_t conPtyViewportTop = 0;
    short conPtyRows = 36;
    short conPtyCols = 120;
    bool conPtyCursorVisible = true;
    bool conPtyUseAltScreen = false;
    std::vector<TerminalLine> conPtyAltSavedLines;
    size_t conPtyAltSavedViewportTop = 0;
    size_t conPtyAltSavedCursorLine = 0;
    size_t conPtyAltSavedCursorCol = 0;
    D2D1_COLOR_F conPtyCurColor = D2D1::ColorF(0.92f, 0.92f, 0.92f, 1.0f);
    bool conPtyCurBold = false;
    std::string conPtyPendingUtf8;
    std::wstring conPtyPendingEsc;
    ULONGLONG lastCtrlCTick = 0;
    std::thread readerThread;
    std::thread stderrReaderThread;
    std::thread exitWatcherThread;

    std::vector<TerminalLine> lines;
    std::vector<TerminalCommandBlock> commandBlocks;
    void BeginCommandBlock(const std::wstring& cmd);
    void UpdateCommandBlockTracking();
    void UpdateCommandBlockTrackingLocked();
    std::wstring currentInputLine;
    int inputCursorCol = 0;
    float scrollOffsetY = 0.0f;
    int scrollOffsetLines = 0;
    std::vector<std::wstring> commandHistory;
    int historyIndex = -1;
    std::mutex bufferMutex;
    std::function<void()> onOutput;

    // Text selection (hold and drag)
    TerminalSelection selection;
    std::wstring GetSelectedText() const;

    // GitHub CLI Auth Login session state
    bool isGitHubLoginTab = false;
    bool gitHubBrowserOpened = false;
    bool suppressBrowserLaunchForTest = false;
    bool gitHubAuthCompleted = false;
    std::wstring gitHubAuthUser;
    std::wstring gitHubLoginCode;

    // Split Terminal support (Image 4 & 5)
    std::unique_ptr<TerminalTab> splitTab;
    float splitRatio = 0.5f;
    int activeSplitIndex = 0; // 0 = primary left, 1 = splitTab right
    D2D1_RECT_F paneBounds{};
    D2D1_RECT_F splitSplitterBounds{};
    D2D1_RECT_F splitCloseBounds{};

    // Hit-testing bounds
    D2D1_RECT_F tabBounds{};
    D2D1_RECT_F closeBounds{};

    ~TerminalTab();
    void Terminate();
    void SendInput(const std::string& input);
    void AppendOutput(const char* data, size_t length, bool isError = false, bool forceAppend = false);
    void RunGarbageCollection();
};

/**
 * @brief Modern Integrated Terminal Panel docking at bottom of IDE window.
 *
 * Implements interactive terminal execution for PowerShell, Command Prompt, and Git Bash
 * with multi-tab management, shell switching menu, engine options, ANSI coloring,
 * and smooth Direct2D rendering matching PyCharm / VS Code.
 */
class TerminalPanel {
public:
    TerminalPanel();
    ~TerminalPanel();

    void Open(const std::wstring& workingDir);
    void Close() noexcept;
    void Toggle(const std::wstring& workingDir);
    [[nodiscard]] bool IsOpen() const noexcept { return m_isOpen; }
    void SetIsOpen(bool open) noexcept { m_isOpen = open; }

    [[nodiscard]] float GetHeight() const noexcept { return m_height; }
    void SetHeight(float h) noexcept;
    [[nodiscard]] bool IsResizing() const noexcept { return m_isResizing; }

    // Fullscreen / Overlay Mode
    [[nodiscard]] bool IsFullScreen() const noexcept { return m_isFullScreen; }
    void SetFullScreen(bool fs) noexcept { m_isFullScreen = fs; }
    void ToggleFullScreen() noexcept { m_isFullScreen = !m_isFullScreen; }
    [[nodiscard]] float GetFullScreenProgress() const noexcept { return m_fullScreenProgress; }
    void SetFullScreenProgress(float progress) noexcept { m_fullScreenProgress = progress; }
    void SetOnToggleFullScreen(std::function<void(bool)> cb) { m_onToggleFullScreen = std::move(cb); }

    // Tab & Split Management (Images 4 & 5)
    void NewTab(TerminalShellType shell, const std::wstring& workingDir);
    void NewRemoteCommandTab(const std::wstring& title, const std::wstring& commandLine, const std::wstring& workingDir, bool useConPty = true);
    void SplitActiveTab(std::optional<TerminalShellType> shell = std::nullopt);
    void CloseSplitPane(size_t tabIdx);
    void CloseTab(size_t index);
    void CloseAllTabs();
    [[nodiscard]] size_t GetTabCount() const noexcept { return m_tabs.size(); }
    [[nodiscard]] int GetActiveTabIdx() const noexcept { return m_activeTabIdx; }
    void SetActiveTabIdx(int idx) noexcept;
    TerminalTab* GetActiveTab();
    [[nodiscard]] TerminalShellType GetActiveShellType() const noexcept;
    [[nodiscard]] bool IsActiveTabSplit() const noexcept;

    // URL Link Navigation (Ctrl + Click)
    [[nodiscard]] bool HitTestUrl(POINT pt, std::wstring* outUrl = nullptr) const;

    // Live Server and Execution
    void OpenLogTab(const std::wstring& logTitle, const std::vector<std::wstring>& logLines);
    void OpenGitLogTab(const std::vector<std::wstring>& logLines);
    void AppendGitLogLines(const std::vector<std::wstring>& newLines);
    void OpenGitHubLoginTab(const std::wstring& workingDir = L"");
    void TriggerGitHubLoginEnter();
    [[nodiscard]] bool IsGitHubLoginActive() const noexcept;
    void SetOnGitHubAuthSuccess(std::function<void(const std::wstring&)> cb) { m_onGitHubAuthSuccess = std::move(cb); }
    void StartLiveServerSession(const std::wstring& localUrl, const std::wstring& networkUrl, const std::wstring& filePath = L"", const std::wstring& fileName = L"");
    void StartServerSession(const std::wstring& serverTitle, const std::wstring& command, const std::wstring& workingDir, const std::wstring& projectRoot);
    void TerminateServerSession(const std::wstring& projectRoot);
    void RunWorkspaceTaskTab(const std::wstring& taskLabel, const std::wstring& command, const std::wstring& workingDir, bool focusTab = true);
    bool StopWorkspaceTaskTab(const std::wstring& taskLabel);
    bool IsWorkspaceTaskRunning(const std::wstring& taskLabel) const;
    DWORD GetWorkspaceTaskExitCode(const std::wstring& taskLabel) const;
    [[nodiscard]] bool HasServerError(const std::wstring& projectRoot = L"") const;
    [[nodiscard]] std::wstring GetServerErrorText(const std::wstring& projectRoot = L"") const;
    [[nodiscard]] TerminalTab* FindServerTab(const std::wstring& projectRoot);
    [[nodiscard]] bool HasActiveServerSession(const std::wstring& projectRoot = L"") const;
    bool CloseTabByAssociatedFile(const std::wstring& filePath);
    void SetOnLiveServerTabClosed(std::function<void(const std::wstring&)> cb) { m_onLiveServerTabClosed = std::move(cb); }
    void SetOnServerError(std::function<void(const std::wstring&, const std::wstring&)> cb) { m_onServerError = std::move(cb); }
    void SetOnExecutionError(std::function<void(const std::wstring&, int, const std::wstring&, const std::wstring&)> cb) {
        m_onExecutionError = std::move(cb);
        for (auto& t : m_tabs) {
            if (t) {
                t->onExecutionError = m_onExecutionError;
                if (t->splitTab) t->splitTab->onExecutionError = m_onExecutionError;
            }
        }
    }
    void SetOnClearRuntimeErrors(std::function<void()> cb) {
        m_onClearRuntimeErrors = std::move(cb);
        for (auto& t : m_tabs) {
            if (t) {
                t->onClearRuntimeErrors = m_onClearRuntimeErrors;
                if (t->splitTab) t->splitTab->onClearRuntimeErrors = m_onClearRuntimeErrors;
            }
        }
    }
    void SetOnServerReady(std::function<void(const std::wstring&, const std::wstring&)> cb) { m_onServerReady = std::move(cb); }
    void SetOnMinimize(std::function<void()> cb) { m_onMinimize = std::move(cb); }
    void SetOnOpenSettings(std::function<void()> cb) { m_onOpenSettings = std::move(cb); }
    void SetOnMoveToPosition(std::function<void(int)> cb) { m_onMoveToPosition = std::move(cb); }
    [[nodiscard]] bool IsDebugConsoleActive() const noexcept {
        if (!m_isOpen || m_activeTabIdx < 0 || m_activeTabIdx >= static_cast<int>(m_tabs.size())) return false;
        const auto& t = m_tabs[m_activeTabIdx];
        return t && t->shellType == TerminalShellType::DebugConsole;
    }
    void SetDebugLauncherCallbacks(
        std::function<void(std::vector<phide::dev::LaunchConfig>& outConfigs, size_t& outSelectedIdx)> fetchConfigs,
        std::function<void(int cfgIdx)> onStartDebug,
        std::function<void()> onOpenLaunchJson
    ) {
        m_fetchLaunchConfigs = std::move(fetchConfigs);
        m_onStartDebug = std::move(onStartDebug);
        m_onOpenLaunchJson = std::move(onOpenLaunchJson);
    }
    [[nodiscard]] bool IsToolbarVisible() const noexcept { return m_showToolbar; }
    void SetToolbarVisible(bool v) noexcept { m_showToolbar = v; }
    [[nodiscard]] const std::vector<D2D1_RECT_F>& GetOptionsItemBounds() const noexcept { return m_optionsItemBounds; }
    [[nodiscard]] const std::vector<D2D1_RECT_F>& GetResizeSubmenuItemBounds() const noexcept { return m_resizeSubmenuItemBounds; }
    [[nodiscard]] D2D1_RECT_F GetOptionsBtnBounds() const noexcept { return m_optionsBtnBounds; }
    void ExecuteCommandLine(const std::wstring& command);
    void ExecuteCommandForFile(const std::wstring& command, const std::wstring& filePath);
    [[nodiscard]] bool IsCommandRunningForFile(const std::wstring& filePath) const;
    bool StopCommandForFile(const std::wstring& filePath);
    void SimulateFileRunForTest(const std::wstring& filePath, bool active);
    void SetOnCommandStateChanged(std::function<void()> cb);
    void SetUseConPtyForShells(bool enabled) noexcept { m_useConPtyForShells = enabled; }
    [[nodiscard]] bool GetUseConPtyForShells() const noexcept { return m_useConPtyForShells; }
    static size_t InterruptForegroundChildProcesses(DWORD rootShellPid);

    // Debug Session Management (Same layout as terminal, fully functional)
    void StartDebugSession(const std::wstring& filePath, const std::wstring& workingDir,
                           const std::vector<size_t>& breakpoints = {},
                           const std::wstring& pythonExe = L"");
    void SyncBreakpoint(const std::wstring& filePath, size_t line0, bool added);
    void ShowDebugConsole();
    void TriggerDebugAction(DebugAction action);
    void StopDebugSession();
    [[nodiscard]] bool IsDebugActive() const noexcept { return m_isDebugActive; }
    [[nodiscard]] DebugBackend GetDebugBackend() const noexcept { return m_debugBackend; }
    [[nodiscard]] static DebugBackend SelectDebugBackendForFile(const std::wstring& filePath) noexcept;
    [[nodiscard]] static std::string GetDebugActionCommand(DebugBackend backend, DebugAction action);
    [[nodiscard]] static std::vector<std::string> BuildBreakpointCommands(DebugBackend backend, const std::wstring& filePath, const std::vector<size_t>& breakpoints);
    [[nodiscard]] static bool ParseDebugPausedLine(const std::wstring& line, DebugBackend backend, std::wstring& outFile, int& outLine1Based);
    [[nodiscard]] DebugAction HitTestDebugButtons(POINT pt) const noexcept;
    void SetOnDebugPaused(std::function<void(const std::wstring&, int)> cb) { m_onDebugPaused = std::move(cb); }
    void SetOnDebugResumed(std::function<void()> cb) { m_onDebugResumed = std::move(cb); }
    void SetOnDebugEnded(std::function<void()> cb) { m_onDebugEnded = std::move(cb); }
    void SetOnProblemMatched(std::function<void(const phide::dev::ProblemMatch&)> cb) {
        m_onProblemMatched = std::move(cb);
        for (auto& t : m_tabs) {
            if (t) {
                t->onProblemMatched = m_onProblemMatched;
                if (t->splitTab) t->splitTab->onProblemMatched = m_onProblemMatched;
            }
        }
    }
    void SetOnOpenProblemLink(std::function<void(const std::wstring& filePath, int line1, int col1)> cb) {
        m_onOpenProblemLink = std::move(cb);
    }
    [[nodiscard]] bool HitTestProblemLink(POINT pt, TerminalProblemHit* outHit = nullptr) const;
    void StartDapDebugSession(const phide::dev::LaunchConfig& cfg,
                              const std::vector<phide::dev::DapBreakpoint>& breakpoints,
                              const std::wstring& pythonExe = L"python.exe");
    void UpdateDapBreakpoints(const std::vector<phide::dev::DapBreakpoint>& bps);
    [[nodiscard]] phide::dev::DapClient& GetDapClient() noexcept { return m_dap; }
    [[nodiscard]] const phide::dev::DapClient& GetDapClient() const noexcept { return m_dap; }
    [[nodiscard]] bool IsDebugPaused() const noexcept {
        return m_useDapBackend ? m_dap.IsPaused() : (m_debugBackend != DebugBackend::None);
    }
    void DiscardDeviceResources();
    void SetBreakpointsSnapshot(const std::vector<phide::dev::DapBreakpoint>& bps);
    [[nodiscard]] const std::vector<phide::dev::DapBreakpoint>& GetBreakpointsSnapshot() const noexcept { return m_activeDapBreakpoints; }
    void SetOnToggleBreakpoint(std::function<void(const std::wstring& filePath, int line1Based, bool enabled)> cb) { m_onToggleBreakpoint = std::move(cb); }
    void SetOnRemoveBreakpoint(std::function<void(const std::wstring& filePath, int line1Based)> cb) { m_onRemoveBreakpoint = std::move(cb); }
    void SetOnJumpToDebugLocation(std::function<void(const std::wstring& filePath, int line1Based)> cb) { m_onJumpToDebugLocation = std::move(cb); }

    // Direct2D Rendering
    void Render(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config,
                float clientW, float clientH, float leftOffset, float animatedHeight = -1.0f);
    void RenderBounds(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config,
                      const D2D1_RECT_F& bounds, float clientH, bool isRightDocked = false);

    [[nodiscard]] float GetRightWidth() const noexcept { return m_rightWidth; }
    void SetRightWidth(float w) noexcept { m_rightWidth = w; }
    [[nodiscard]] int GetDockPosition() const noexcept { return m_dockPosition; }
    void SetDockPosition(int pos) noexcept { m_dockPosition = pos; }

    // Hit-testing & Mouse Event Handling
    void ClearBounds() noexcept {
        m_panelBounds = D2D1::RectF(0, 0, 0, 0);
        m_splitterBounds = D2D1::RectF(0, 0, 0, 0);
        m_headerBounds = D2D1::RectF(0, 0, 0, 0);
        m_textAreaBounds = D2D1::RectF(0, 0, 0, 0);
        m_undockBtnBounds = D2D1::RectF(0, 0, 0, 0);
    }
    [[nodiscard]] bool HitTest(POINT pt) const noexcept;
    [[nodiscard]] bool HitTestSplitter(POINT pt) const noexcept;
    [[nodiscard]] bool HitTestButtons(POINT pt) const noexcept;
    [[nodiscard]] bool HitTestTextArea(POINT pt) const noexcept;
    [[nodiscard]] bool HitTestSplitButton(POINT pt) const noexcept;
    [[nodiscard]] bool HitTestTerminalSplitter(POINT pt) const noexcept;
    [[nodiscard]] const D2D1_RECT_F& GetMinimizeBtnBounds() const noexcept { return m_minimizeBtnBounds; }

    bool OnMouseDown(POINT pt, const app::AppConfig& config, const std::wstring& workingDir);
    bool OnMouseMove(POINT pt, bool isLButtonDown, float clientH);
    void OnMouseUp(POINT pt);
    bool OnMouseWheel(POINT pt, short delta);

    // Keyboard Input Handling
    bool OnChar(wchar_t ch);
    bool OnKeyDown(UINT vk, bool isCtrl, bool isShift);

    // #41 Configurable Scrollback, Copy-on-Selection, Find, Tab Rename & Env/Proxy Injection
    void SetScrollbackLines(int lines) noexcept;
    [[nodiscard]] int GetScrollbackLines() const noexcept { return m_scrollbackLines; }
    void SetCopyOnSelection(bool enabled) noexcept { m_copyOnSelection = enabled; }
    [[nodiscard]] bool GetCopyOnSelection() const noexcept { return m_copyOnSelection; }
    void SetWorkspaceEnvironment(const std::wstring& workspaceDir,
                                   const std::wstring& httpProxy = L"",
                                   const std::wstring& httpsProxy = L"") {
        m_envWorkspaceDir = workspaceDir;
        m_envHttpProxy = httpProxy;
        m_envHttpsProxy = httpsProxy;
    }
    void AddCustomProfile(const TerminalProfileDef& profile);
    void RebuildAvailableProfiles();
    void NewTabFromProfileIndex(size_t profileIdx, const std::wstring& workingDir);
    void OpenFindBar() noexcept {
        m_showFindBar = true;
        m_findFocused = true;
    }
    void CloseFindBar() noexcept {
        m_showFindBar = false;
        m_findFocused = false;
        m_findMatches.clear();
        m_findMatchIdx = -1;
    }
    [[nodiscard]] bool IsFindBarOpen() const noexcept { return m_showFindBar; }
    void SetFindQuery(const std::wstring& q);
    void StepFindMatch(int delta);
    [[nodiscard]] size_t GetFindMatchCount() const noexcept { return m_findMatches.size(); }
    void StartTabRename(int tabIdx);
    void CommitTabRename();
    void CancelTabRename() noexcept { m_renamingTabIdx = -1; m_renameBuffer.clear(); }
    [[nodiscard]] bool IsRenamingTab() const noexcept { return m_renamingTabIdx >= 0; }
    [[nodiscard]] static bool ParseArbitraryFileLineCol(const std::wstring& text,
                                                        const std::wstring& workingDir,
                                                        std::wstring& outFile,
                                                        int& outLine1,
                                                        int& outCol1,
                                                        size_t& outStart,
                                                        size_t& outLen);
    [[nodiscard]] std::vector<wchar_t> BuildTabEnvBlock() const;

    // Text Selection (Hold and drag)
    [[nodiscard]] bool HasSelection() const noexcept;
    [[nodiscard]] std::wstring GetSelectedText() const;
    void ClearSelection() noexcept;
    [[nodiscard]] bool IsSelecting() const noexcept { return m_isSelecting; }

    void RunGarbageCollection();

    void SetWorkingDir(const std::wstring& dir);
    [[nodiscard]] const std::wstring& GetDefaultWorkingDir() const noexcept { return m_defaultWorkingDir; }
    void SetOutputCallback(std::function<void()> cb) {
        m_outputCallback = std::move(cb);
        for (auto& tab : m_tabs) {
            if (tab) {
                tab->onOutput = m_outputCallback;
                if (tab->splitTab) tab->splitTab->onOutput = m_outputCallback;
            }
        }
    }

    /**
     * @brief Tokenizes and colors terminal command lines (e.g. cd, git, npm, flags, strings).
     */
    static std::vector<TerminalSpan> TokenizeCommandLine(const std::wstring& cmdLine);
    static std::vector<TerminalSpan> FormatTerminalLine(const TerminalLine& line, bool isError, const std::wstring& workingDir = L"");
    static std::vector<TerminalSpan> TokenizeCommandLineWithLinuxRules(const std::wstring& text, const std::wstring& workingDir = L"");

    // Menus & Profiles
    [[nodiscard]] const std::vector<TerminalProfileDef>& GetAvailableProfiles() const noexcept { return m_availableProfiles; }
    [[nodiscard]] bool IsShellMenuOpen() const noexcept { return m_showShellMenu; }
    [[nodiscard]] bool IsOptionsMenuOpen() const noexcept { return m_showOptionsMenu; }
    [[nodiscard]] bool HasOpenMenu() const noexcept {
        return m_showShellMenu || m_showOptionsMenu || m_showEngineSubmenu ||
               m_showViewModeSubmenu || m_showMoveToSubmenu || m_showResizeSubmenu;
    }
    [[nodiscard]] bool HitTestMenuArea(POINT pt) const noexcept;
    void CloseMenus() noexcept {
        m_showShellMenu = false;
        m_showOptionsMenu = false;
        m_showEngineSubmenu = false;
        m_showViewModeSubmenu = false;
        m_showMoveToSubmenu = false;
        m_showResizeSubmenu = false;
        m_hoveredOptionsMenuItem = -1;
        m_hoveredEngineSubmenuItem = -1;
        m_hoveredViewModeSubmenuItem = -1;
        m_hoveredMoveToSubmenuItem = -1;
        m_hoveredResizeSubmenuItem = -1;
    }

private:
    // Text selection state (hold and drag)
    bool m_isSelecting = false;
    TerminalPos m_selectionAnchor{};
    TerminalPos PointToTerminalPos(POINT pt, const app::AppConfig& config, const TerminalTab& tab, float clientH) const;
    float m_uiScale = 1.0f;

    void StartShellProcess(TerminalTab& tab);
    void RenderHeader(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config,
                      float x, float y, float w, float h, float cornerRadius = 0.0f);
    void RenderContent(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config,
                       float x, float y, float w, float h);
    void RenderSinglePane(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config,
                          TerminalTab* tab, const D2D1_RECT_F& bounds, bool isFocused);
    void RenderShellMenu(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config);
    void RenderOptionsMenu(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float clientH = 0.0f);

    bool m_isOpen = false;
    float m_height = 360.0f; // Taller default height matching Image 1
    bool m_isResizing = false;
    float m_dragStartY = 0.0f;
    float m_heightStart = 0.0f;

    std::vector<std::unique_ptr<TerminalTab>> m_tabs;
    mutable std::recursive_mutex m_tabsMutex;
    std::vector<TerminalProfileDef> m_availableProfiles;
    std::function<void()> m_outputCallback;
    bool m_useConPtyForShells = false;
    int m_activeTabIdx = 0;
    int m_hoveredTabIdx = -1;
    int m_hoveredCloseIdx = -1;
    std::wstring m_defaultWorkingDir;

    // Header buttons
    D2D1_RECT_F m_panelBounds{};
    D2D1_RECT_F m_splitterBounds{};
    D2D1_RECT_F m_headerBounds{};
    D2D1_RECT_F m_textAreaBounds{};

    D2D1_RECT_F m_newTabBtnBounds{};
    D2D1_RECT_F m_shellDropdownBtnBounds{};
    D2D1_RECT_F m_splitBtnBounds{};
    D2D1_RECT_F m_optionsBtnBounds{};
    D2D1_RECT_F m_undockBtnBounds{};
    D2D1_RECT_F m_fullScreenBtnBounds{};
    D2D1_RECT_F m_minimizeBtnBounds{};

    bool m_hoverNewTab = false;
    bool m_hoverShellDropdown = false;
    bool m_hoverSplitBtn = false;
    bool m_hoverOptions = false;
    bool m_hoverUndock = false;
    bool m_hoverFullScreen = false;
    bool m_hoverMinimize = false;
    bool m_isFullScreen = false;

    // Terminal Splitter dragging (Image 5)
    bool m_isSplitDragging = false;
    float m_splitDragStartX = 0.0f;
    float m_splitRatioStart = 0.5f;

    // Shell Dropdown Menu (Image 2)
    bool m_showShellMenu = false;
    D2D1_RECT_F m_shellMenuBounds{};
    int m_hoveredShellMenuItem = -1;

    // Options Menu (Image 4)
    bool m_showOptionsMenu = false;
    D2D1_RECT_F m_optionsMenuBounds{};
    int m_hoveredOptionsMenuItem = -1;
    bool m_showEngineSubmenu = false;
    D2D1_RECT_F m_engineSubmenuBounds{};
    int m_hoveredEngineSubmenuItem = -1;

    bool m_showViewModeSubmenu = false;
    D2D1_RECT_F m_viewModeSubmenuBounds{};
    int m_hoveredViewModeSubmenuItem = -1;

    bool m_showMoveToSubmenu = false;
    D2D1_RECT_F m_moveToSubmenuBounds{};
    int m_hoveredMoveToSubmenuItem = -1;

    bool m_showResizeSubmenu = false;
    D2D1_RECT_F m_resizeSubmenuBounds{};
    int m_hoveredResizeSubmenuItem = -1;

    std::vector<D2D1_RECT_F> m_optionsItemBounds;
    std::vector<D2D1_RECT_F> m_engineSubmenuItemBounds;
    std::vector<D2D1_RECT_F> m_viewModeSubmenuItemBounds;
    std::vector<D2D1_RECT_F> m_moveToSubmenuItemBounds;
    std::vector<D2D1_RECT_F> m_resizeSubmenuItemBounds;

    int m_defaultShellProfile = 0; // 0 = PowerShell, 1 = Cmd, 2 = GitBash, 3 = Node, 4 = Python
    int m_dockPosition = 0;        // 0 = Bottom (Panel), 1 = Editor Area, 2 = Right Side, 3 = Floating Window
    float m_rightWidth = 480.0f;   // Width when docked to Right Side
    float m_widthStart = 480.0f;
    float m_dragStartX = 0.0f;
    int m_engineType = 0;          // 0 = Modern 2026, 1 = Classic PTY
    bool m_showToolbar = true;

    std::function<void()> m_onOpenSettings;
    std::function<void(int)> m_onMoveToPosition;

    // Debugging controls & state
    bool m_isDebugActive = false;
    DebugBackend m_debugBackend = DebugBackend::None;
    std::wstring m_debugTargetFile;
    std::wstring m_debugWorkingDir;
    std::vector<size_t> m_pendingBreakpoints;
    std::wstring m_debugPythonExe;
    std::atomic<bool> m_debugProcessEnded{false};
    std::function<void(const std::wstring&, int)> m_onDebugPaused;
    std::function<void()> m_onDebugResumed;
    std::function<void()> m_onDebugEnded;
    std::function<void(const std::wstring&, int, bool)> m_onToggleBreakpoint;
    std::function<void(const std::wstring&, int)> m_onRemoveBreakpoint;
    std::function<void(const std::wstring&, int)> m_onJumpToDebugLocation;
    D2D1_RECT_F m_debugContinueBounds{};
    D2D1_RECT_F m_debugStepOverBounds{};
    D2D1_RECT_F m_debugStepIntoBounds{};
    D2D1_RECT_F m_debugStepOutBounds{};
    D2D1_RECT_F m_debugRestartBounds{};
    D2D1_RECT_F m_debugStopBounds{};
    D2D1_RECT_F m_debugPauseBounds{};
    struct DebugBpHit {
        std::wstring filePath;
        int line1Based = 1;
        bool currentlyEnabled = true;
        D2D1_RECT_F checkBounds{};
        D2D1_RECT_F rowBounds{};
        D2D1_RECT_F delBounds{};
    };
    std::vector<DebugBpHit> m_debugBpHits;
    std::atomic<bool> m_isDestroying{ false };
    ID2D1RenderTarget* m_pCachedDebugRT = nullptr;
    bool m_cachedDebugDark = true;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_pDbgToolbarBgBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_pDbgStopBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_pDbgRestartBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_pDbgStepBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_pDbgContinueBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_pDbgPauseBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_pDbgDimBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_pDbgBgBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_pDbgSecBgBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_pDbgAccentBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_pDbgGreenBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_pDbgRedBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_pDbgAmberBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_pDbgCyanBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_pDbgBtnBrush;
    void EnsureDebugBrushes(ID2D1RenderTarget* pRT, const Theme& theme);
    DebugAction m_hoveredDebugAction = DebugAction::None;
    LucideIcons m_icons;
    int m_debugConsoleFilterMode = 0; // 0 = All, 1 = Info, 2 = Errors
    D2D1_RECT_F m_dbgFilterAllBounds{};
    D2D1_RECT_F m_dbgFilterInfoBounds{};
    D2D1_RECT_F m_dbgFilterErrorsBounds{};
    D2D1_RECT_F m_dbgFilterInputBounds{};
    bool m_dbgFilterInputFocused = false;
    std::wstring m_dbgFilterQuery;
    D2D1_RECT_F m_dbgEvalBarBounds{};
    D2D1_RECT_F m_clearConsoleBtnBounds{};
    bool m_hoverClearConsole = false;
    mutable std::vector<TerminalUrlHit> m_visibleUrls;
    mutable std::vector<TerminalProblemHit> m_visibleProblemLinks;
    mutable int m_hoveredCmdBlockIdx = -1;
    int m_cmdBlockNavIdx = -1;
    POINT m_lastMousePt{ -1, -1 };
    std::function<void(const phide::dev::ProblemMatch&)> m_onProblemMatched;
    std::function<void(const std::wstring& filePath, int line1, int col1)> m_onOpenProblemLink;

    // #26/#27 DAP Client + Debug Variables/Watch/Call Stack/Exception Breakpoints UI
    phide::dev::DapClient m_dap;
    bool m_useDapBackend = false;
    phide::dev::LaunchConfig m_activeLaunchConfig{};
    std::vector<phide::dev::DapBreakpoint> m_activeDapBreakpoints;
    struct DebugInspectorStackHit { int frameId = 0; D2D1_RECT_F bounds{}; };
    struct DebugInspectorVarHit { int varRef = 0; D2D1_RECT_F bounds{}; };
    struct DebugInspectorWatchDelHit { size_t index = 0; D2D1_RECT_F bounds{}; };
    D2D1_RECT_F m_debugInspectorBounds{};
    D2D1_RECT_F m_debugWatchInputBounds{};
    D2D1_RECT_F m_debugWatchAddBtnBounds{};
    D2D1_RECT_F m_debugExcRaisedBounds{};
    D2D1_RECT_F m_debugExcUncaughtBounds{};
    bool m_debugWatchInputFocused = false;
    std::wstring m_debugWatchInput;
    float m_debugInspectorScrollY = 0.0f;
    float m_debugInspectorMaxScrollY = 0.0f;
    std::vector<DebugInspectorStackHit> m_debugStackHits;
    std::vector<DebugInspectorVarHit> m_debugVarHits;
    std::vector<DebugInspectorWatchDelHit> m_debugWatchDelHits;
    void RenderDebugInspector(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config,
                              const D2D1_RECT_F& inspectorBounds);
    void RenderDebugActionRail(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config,
                               const D2D1_RECT_F& railBounds);
    std::function<void(std::vector<phide::dev::LaunchConfig>&, size_t&)> m_fetchLaunchConfigs;
    std::function<void(int)> m_onStartDebug;
    std::function<void()> m_onOpenLaunchJson;
    size_t m_selectedLaunchConfigIdx = 0;
    D2D1_RECT_F m_dbgRailBounds{};
    D2D1_RECT_F m_dbgRailStartBounds{};
    D2D1_RECT_F m_dbgRailStopBounds{};
    D2D1_RECT_F m_dbgRailContBounds{};
    D2D1_RECT_F m_dbgRailPauseBounds{};
    D2D1_RECT_F m_dbgRailOverBounds{};
    D2D1_RECT_F m_dbgRailIntoBounds{};
    D2D1_RECT_F m_dbgRailOutBounds{};
    D2D1_RECT_F m_dbgRailConfigBounds{};
    int m_hoveredDbgRailBtn = -1;
    D2D1_RECT_F m_dbgStartBtnBounds{};
    D2D1_RECT_F m_dbgConfigChipBounds{};
    bool m_dbgSecVarsOpen = true;
    bool m_dbgSecWatchOpen = true;
    bool m_dbgSecStackOpen = true;
    bool m_dbgSecBpsOpen = true;
    D2D1_RECT_F m_dbgSecVarsHdrBounds{};
    D2D1_RECT_F m_dbgSecWatchHdrBounds{};
    D2D1_RECT_F m_dbgSecStackHdrBounds{};
    D2D1_RECT_F m_dbgSecBpsHdrBounds{};
    std::function<void(const std::wstring&)> m_onLiveServerTabClosed;
    std::function<void(const std::wstring&, const std::wstring&)> m_onServerError;
    std::function<void(const std::wstring&, int, const std::wstring&, const std::wstring&)> m_onExecutionError;
    std::function<void()> m_onClearRuntimeErrors;
    std::function<void(const std::wstring&, const std::wstring&)> m_onServerReady;
    std::function<void(const std::wstring&)> m_onGitHubAuthSuccess;
    std::function<void()> m_onMinimize;
    std::function<void(bool)> m_onToggleFullScreen;
    float m_fullScreenProgress = 0.0f;

    // #41 Configurable Scrollback, Copy-on-Selection, Find-in-Terminal, Tab Rename & Env Injection
    struct TerminalFindMatch {
        int line = 0;
        size_t col = 0;
        size_t len = 0;
    };
    int m_scrollbackLines = 5000;
    bool m_copyOnSelection = false;
    bool m_showFindBar = false;
    bool m_findFocused = false;
    bool m_findCaseSensitive = false;
    std::wstring m_findQuery;
    std::vector<TerminalFindMatch> m_findMatches;
    int m_findMatchIdx = -1;
    D2D1_RECT_F m_findBarBounds{};
    D2D1_RECT_F m_findInputBounds{};
    D2D1_RECT_F m_findPrevBounds{};
    D2D1_RECT_F m_findNextBounds{};
    D2D1_RECT_F m_findCaseBounds{};
    D2D1_RECT_F m_findCloseBounds{};
    int m_renamingTabIdx = -1;
    std::wstring m_renameBuffer;
    ULONGLONG m_lastTabClickTick = 0;
    int m_lastClickedTabIdx = -1;
    std::wstring m_envWorkspaceDir;
    std::wstring m_envHttpProxy;
    std::wstring m_envHttpsProxy;
    std::vector<TerminalProfileDef> m_customProfiles;

    struct ActiveFileRunEntry {
        uint64_t id = 0;
        std::wstring filePath;
        DWORD rootShellPid = 0;
        bool active = true;
        bool testSimulated = false;
    };
    struct FileRunTrackerState {
        std::mutex mtx;
        std::atomic<bool> destroyed{ false };
        uint64_t nextRunId = 1;
        std::vector<ActiveFileRunEntry> runs;
        std::function<void()> onChanged;
    };
    std::shared_ptr<FileRunTrackerState> m_runTracker = std::make_shared<FileRunTrackerState>();
    TerminalTab* PrepareInteractiveTabForCommand(const std::wstring& preferIdleFromFile = L"");
    void ClearRunsForShellPid(DWORD shellPid);
};

} // namespace phide::ui
