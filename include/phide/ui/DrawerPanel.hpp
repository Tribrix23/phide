/**
 * @file DrawerPanel.hpp
 * @brief Slide-out contextual sidebar drawer for project explorer, AI assistant, and git history.
 * 
 * Expands when an icon on the activity rail is clicked, and collapses back to 0 width
 * when toggled off, restoring full canvas width.
 */

#pragma once

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <vector>
#include <list>
#include <string>
#include <set>
#include <map>
#include <unordered_set>
#include <unordered_map>
#include <filesystem>
#include <functional>
#include <mutex>
#include <atomic>
#include <thread>
#include "phide/app/AppConfig.hpp"
#include "phide/ui/Theme.hpp"
#include "phide/ui/TooltipAnim.hpp"
#include "phide/ui/LucideIcons.hpp"
#include "phide/editor/OpenDocument.hpp"
#include "phide/editor/WorkspaceNavigation.hpp"
#include "phide/workspace/IgnoreEngine.hpp"
#include "phide/workspace/WorkspaceConfigEngine.hpp"
#include "phide/ui/RemoteWindowModal.hpp"
#include "phide/git/GitWorkflowEngine.hpp"
#include "phide/dev/DapClient.hpp"

namespace phide::ui {

/**
 * @struct DrawerTreeItem
 * @brief Visual entry in the file tree or perspective list.
 */
struct DrawerTreeItem {
    std::wstring label;
    std::wstring iconGlyph;
    std::wstring fullPath;
    int depth = 0;
    bool isFolder = false;
    bool isExpanded = true;
    bool isNestedParent = false;
    bool isNestedChild = false;
    int nestedCount = 0;
    bool isPinnedHeader = false;
    bool isPinnedFavorite = false;
    D2D1_RECT_F bounds{};
};

/**
 * @struct CourseLessonItem
 * @brief Represents an individual lesson in the Course Explorer sidebar.
 */
struct CourseLessonItem {
    std::wstring id;
    std::wstring title;
    bool isFinished = false;
    bool isCurrent = false;
    bool isTest = false;
    D2D1_RECT_F bounds{};
    D2D1_RECT_F checkBounds{};

    [[nodiscard]] bool IsTest() const noexcept {
        return isTest ||
               title.find(L"Test") != std::wstring::npos ||
               title.find(L"Quiz") != std::wstring::npos ||
               title.find(L"Project") != std::wstring::npos ||
               title.find(L"Exam") != std::wstring::npos ||
               title.find(L"Assessment") != std::wstring::npos ||
               title.find(L"Challenge") != std::wstring::npos;
    }
};

/**
 * @struct CourseModuleItem
 * @brief Represents an expandable module folder in the Course Explorer sidebar.
 * Displays a hollow white box if unfinished, or a complete solid filled green box when all lessons are finished.
 */
struct CourseModuleItem {
    std::wstring id;
    std::wstring title;
    bool isExpanded = true;
    std::vector<CourseLessonItem> lessons;
    D2D1_RECT_F bounds{};
    D2D1_RECT_F boxBounds{};
    D2D1_RECT_F chevronBounds{};

    [[nodiscard]] bool IsAllFinished() const noexcept {
        if (lessons.empty()) return false;
        for (const auto& l : lessons) {
            if (!l.isFinished) return false;
        }
        return true;
    }

    [[nodiscard]] size_t GetFinishedCount() const noexcept {
        size_t cnt = 0;
        for (const auto& l : lessons) {
            if (l.isFinished) cnt++;
        }
        return cnt;
    }
};

/**
 * @struct CourseTreeData
 * @brief Full course curriculum tree for Course Explorer.
 */
struct CourseTreeData {
    std::wstring courseId;
    std::wstring courseTitle;
    std::vector<CourseModuleItem> modules;

    [[nodiscard]] size_t GetTotalLessons() const noexcept {
        size_t total = 0;
        for (const auto& m : modules) total += m.lessons.size();
        return total;
    }

    [[nodiscard]] size_t GetFinishedLessons() const noexcept {
        size_t fin = 0;
        for (const auto& m : modules) fin += m.GetFinishedCount();
        return fin;
    }
};

/**
 * @struct SearchMatch
 * @brief Individual matched occurrence inside a source file.
 */
struct SearchMatch {
    size_t lineIndex = 0;       ///< 0-based buffer line
    std::wstring lineText;      ///< Extracted snippet window around match for sidebar preview
    size_t matchCol = 0;        ///< Column offset relative to snippet lineText
    size_t docMatchCol = 0;     ///< True 0-based character column on the full document line (used for jump & replace)
    size_t matchLen = 0;        ///< Length of match string
    D2D1_RECT_F bounds{};       ///< Clickable row bounding box
    D2D1_RECT_F replaceBtnBounds{0, 0, 0, 0};
    D2D1_RECT_F dismissBtnBounds{0, 0, 0, 0};
};

/**
 * @struct SearchFileGroup
 * @brief Grouping of all matches located inside a single file.
 */
struct SearchFileGroup {
    std::wstring filePath;
    std::wstring fileName;
    std::wstring relDir;
    bool isExpanded = true;
    D2D1_RECT_F headerBounds{};
    D2D1_RECT_F replaceAllBtnBounds{0, 0, 0, 0};
    D2D1_RECT_F dismissBtnBounds{0, 0, 0, 0};
    std::vector<SearchMatch> matches;
};

/**
 * @struct GitChangeItem
 * @brief Represents a modified, untracked, added, or deleted file in working tree.
 */
struct GitChangeItem {
    std::wstring path;
    std::wstring fileName;
    std::wstring relDir;
    std::wstring status; ///< "M", "A", "D", "U", "!" (merge conflict)
    bool isStaged = false;
    bool isConflict = false;
    D2D1_RECT_F bounds{};
    D2D1_RECT_F stageBtnBounds{};
    D2D1_RECT_F discardBtnBounds{};
};

struct GitStashUiItem {
    phide::git::GitStashEntry entry;
    D2D1_RECT_F bounds{};
    D2D1_RECT_F applyBtnBounds{};
    D2D1_RECT_F popBtnBounds{};
    D2D1_RECT_F dropBtnBounds{};
};

struct GitTagUiItem {
    std::wstring name;
    D2D1_RECT_F bounds{};
    D2D1_RECT_F deleteBtnBounds{};
};

struct GitWorktreeUiItem {
    phide::git::GitWorkflowEngine::WorktreeEntry entry;
    D2D1_RECT_F bounds{};
    D2D1_RECT_F removeBtnBounds{};
};

struct GitSubmoduleUiItem {
    phide::git::GitWorkflowEngine::SubmoduleEntry entry;
    D2D1_RECT_F bounds{};
    D2D1_RECT_F updateBtnBounds{};
};

struct GitCmdResult {
    int exitCode = -1;
    std::wstring output;
};

GitCmdResult RunGitCmd(const std::wstring& cmd, const std::wstring& workDir, bool retryOnLock = true);
GitCmdResult RunGitCmdWithEnv(const std::wstring& cmd, const std::wstring& workDir,
                              const std::vector<std::pair<std::wstring, std::wstring>>& extraEnv,
                              bool retryOnLock = true);
GitCmdResult RunGitCmdWithInput(const std::wstring& cmd, const std::wstring& workDir, const std::string& stdinUtf8, bool retryOnLock = true);

/**
 * @struct GitCommitFile
 * @brief Represents a file modified in a specific git commit (Image 3).
 */
struct GitCommitFile {
    std::wstring path;
    std::wstring fileName;
    std::wstring relDir;
    std::wstring status; ///< "M", "A", "D"
    D2D1_RECT_F bounds{};
};


/**
 * @struct GitCommitItem
 * @brief Represents a commit in the git history tree.
 */
struct GitCommitItem {
    std::wstring hash;
    std::wstring parentHash;
    std::wstring message;
    std::wstring author;
    std::wstring relativeTime;
    std::wstring dateFormatted;
    std::wstring statSummary;
    std::wstring refNames;
    bool isHead = false;
    bool isUnpushed = false;
    bool isExpanded = false;
    bool filesLoaded = false;
    int lane = 0;
    int colorIdx = 0;
    std::vector<int> parentLanes;
    std::vector<int> passThroughLanes;
    // Active lanes that continue *below* this commit's header row (and through any expanded file rows).
    // Populated by ComputeGitGraphLanes so continuing branches don't get cut off under expanded commits.
    std::vector<int> postCommitLanes;
    std::vector<GitCommitFile> files;
    D2D1_RECT_F bounds{};
    D2D1_RECT_F chevronBounds{};
    D2D1_RECT_F openChangesBtnBounds{};
    std::wstring authorEmail = L"";
};

/**
 * @class DrawerPanel
 * @brief Renders the expandable sidebar drawer when active.
 */
class DrawerPanel {
public:
    DrawerPanel();
    ~DrawerPanel();

    enum class GitMenuType { None, HeaderViews, ChangesMore, GraphMore, CommitMenu };
    struct GitMenuItemDef {
        int id = 0;
        std::wstring label;
        bool isHeader = false;
        bool isSeparator = false;
        bool isChecked = false;
        D2D1_RECT_F bounds{};
    };

    // --- Source Control (Git) Operations & Interactions (Images 2, 3, 4, 5) ---
    void OpenSourceControl();
    void RefreshGitState(bool async = true, bool showLoading = false);
    void RefreshGitStatusOnly(bool async = true);
    void SetDirtyFiles(const std::vector<std::wstring>& dirtyFilePaths);
    void SetErrorFiles(const std::map<std::wstring, size_t>& errorFiles,
                       const std::map<std::wstring, size_t>& warningFiles = {});
    void StageAllChangesAsync();
    void UnstageAllChangesAsync();
    void DiscardAllChangesAsync();
    bool DiscardAllChanges();
    void StageFileAsync(const std::wstring& relPath);
    void UnstageFileAsync(const std::wstring& relPath);
    void StageFilesBatchAsync(const std::vector<std::wstring>& relPaths, bool stage);
    void SetHideDotfiles(bool hide);
    [[nodiscard]] bool GetHideDotfiles() const noexcept { return m_hideDotfiles; }
    void DiscardFileAsync(const std::wstring& relPath);
    bool DiscardFile(const std::wstring& relPath);
    void CommitChangesAsync(const std::wstring& message, bool bypassGuard = false, int postCommitAction = 0);
    bool TriggerCommitAction(int postCommitAction = 0);
    void UncommitLastCommitAsync();
    void PushCommitsAsync();
    void PullCommitsAsync();
    void FetchAllRemotesAsync();
    void StashChangesAsync();
    void StashChangesWithMessageAsync(const std::wstring& message);
    void ApplyStashAsync(size_t stashIdx);
    void PopStashAsync(size_t stashIdx);
    void DropStashAsync(size_t stashIdx);
    void SyncCommitsAsync();
    void StageHunkPatchAsync(const std::string& patchUtf8, bool reverse = false);
    bool StageHunkPatch(const std::string& patchUtf8, bool reverse = false);
    bool CreateBranch(const std::wstring& branchName);
    void CreateBranchAsync(const std::wstring& branchName);
    bool DeleteBranch(const std::wstring& branchName, bool force = false);
    void DeleteBranchAsync(const std::wstring& branchName, bool force = false);
    bool CreateTag(const std::wstring& tagName, const std::wstring& target = L"");
    void CreateTagAsync(const std::wstring& tagName, const std::wstring& target = L"");
    bool DeleteTag(const std::wstring& tagName);
    void DeleteTagAsync(const std::wstring& tagName);
    void CheckoutTagAsync(const std::wstring& tagName);
    void FetchAllRemotesQuietAsync();
    void SetGitSettings(bool smartCommit, bool confirmSync) noexcept {
        m_gitSmartCommit = smartCommit;
        m_gitConfirmSync = confirmSync;
    }
    [[nodiscard]] std::vector<GitTagUiItem> GetGitTags() const {
        std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
        return m_gitTags;
    }
    void LoadMoreGraphCommits() {
        if (m_gitGraphLimit < 400) {
            m_gitGraphLimit = (std::min)(400, m_gitGraphLimit + 40);
            RefreshGitState(true, true);
        }
    }
    void SetGitGraphFilter(const std::wstring& f) {
        m_gitGraphFilter = f;
        m_gitGraphScrollY = 0.0f;
        RefreshGitState(true, true);
    }
    [[nodiscard]] const std::wstring& GetGitGraphFilter() const noexcept { return m_gitGraphFilter; }
    void CherryPickCommitAsync(const std::wstring& commitHash);
    void CheckoutCommitAsync(const std::wstring& commitHash);
    void RebaseBranchAsync(const std::wstring& targetBranch);
    void AddWorktreeAsync(const std::wstring& spec);
    void RemoveWorktreeAsync(const std::wstring& worktreePath);
    void UpdateSubmodulesAsync(const std::wstring& submodulePath = L"");
    void RunGitBisectActionAsync(const std::wstring& subcmd);
    void OpenInteractiveRebaseModal();
    void OpenBisectStartModal() {
        OpenGitPromptModal(GitPromptKind::BisectStart, L"Git Bisect Start (Good Ref, Bad=HEAD)", L"HEAD~5");
    }
    void OpenAddWorktreeModal() {
        OpenGitPromptModal(GitPromptKind::AddWorktree, L"Add Git Worktree (<path> | <branch>)", L"../wt-feature | feature/wt");
    }
    void RunInteractiveRebaseAsync(const std::wstring& spec);
    [[nodiscard]] bool IsGitBisectActive() const noexcept { return m_gitBisectActive; }
    [[nodiscard]] std::vector<GitWorktreeUiItem> GetGitWorktrees() const {
        std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
        return m_gitWorktrees;
    }
    [[nodiscard]] std::vector<GitSubmoduleUiItem> GetGitSubmodules() const {
        std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
        return m_gitSubmodules;
    }
    void SetOnOpenWorktreeFolder(std::function<void(const std::wstring& path)> cb) { m_onOpenWorktreeFolder = std::move(cb); }
    void SetOnOpenActiveFileHistory(std::function<void()> cb) { m_onOpenActiveFileHistory = std::move(cb); }
    void SetCommitAmend(bool amend) noexcept { m_commitAmend = amend; }
    [[nodiscard]] bool IsCommitAmend() const noexcept { return m_commitAmend; }
    [[nodiscard]] std::vector<GitStashUiItem> GetGitStashes() const {
        std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
        return m_gitStashes;
    }
    void RunGarbageCollection();
    void RunGarbageCollectionAsync();
    void GenerateAiCommitMessage();
    void StopAiCommitMessageGeneration();
    void SetCommitMessage(const std::wstring& msg) {
        std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
        m_commitMessage = msg;
        m_gitCaretPos = m_commitMessage.length();
        ClearGitSelection();
    }
    [[nodiscard]] std::wstring GetCommitMessage() const {
        std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
        return m_commitMessage;
    }
    [[nodiscard]] std::wstring GetGitFileContent(const std::wstring& relPath);
    [[nodiscard]] std::wstring GetGitStagedFileContent(const std::wstring& relPath);
    [[nodiscard]] wchar_t GetCachedGitChangeStatus(const std::wstring& relPath) const;
    [[nodiscard]] std::wstring GetCommitFileContent(const std::wstring& commitHash, const std::wstring& relPath);
    void ComputeGitDiffLines(const std::wstring& relPath, std::set<size_t>& outAdded, std::set<size_t>& outDeleted);
    void ComputeGitBlame(const std::wstring& relPath, std::unordered_map<size_t, editor::OpenDocument::LineBlameInfo>& outBlame);
    bool HitTestGit(POINT pt, const app::AppConfig& config,
                    std::wstring& outOpenFile,
                    std::wstring& outDiscardedFile,
                    bool& outIsDiff,
                    std::wstring& outOpenCommitDiff,
                    std::wstring& outOpenUrl,
                    bool* pOutPromptDiscard = nullptr,
                    std::wstring* pOutDiscardFileName = nullptr,
                    std::wstring* pOutDiscardStatus = nullptr,
                    size_t* pOutDiscardCount = nullptr,
                    bool* pOutPromptEmptyCommit = nullptr,
                    bool* pOutIsStaged = nullptr);
    bool HitTestGit(POINT pt, const app::AppConfig& config, std::wstring& outOpenFile, std::wstring& outDiscardedFile) {
        bool isDiff = false;
        std::wstring dummyCommit;
        std::wstring dummyUrl;
        return HitTestGit(pt, config, outOpenFile, outDiscardedFile, isDiff, dummyCommit, dummyUrl);
    }
    bool HitTestGit(POINT pt, const app::AppConfig& config, std::wstring& outOpenFile) {
        std::wstring dummyDiscard;
        bool isDiff = false;
        std::wstring dummyCommit;
        std::wstring dummyUrl;
        return HitTestGit(pt, config, outOpenFile, dummyDiscard, isDiff, dummyCommit, dummyUrl);
    }
    void LoadCommitFiles(GitCommitItem& ci);
    void LoadCommitFilesAsync(size_t commitIdx, const std::wstring& cHash);
    static void ComputeGitGraphLanes(std::vector<GitCommitItem>& commits);
    /**
     * @brief Computes total vertical pixel height of the Source Control Graph list
     *        including expanded commit file rows and optional "Load More" button.
     */
    [[nodiscard]] float ComputeGitGraphTotalHeight(float scale) const noexcept;
    void SetGitGraphViewportHeightForLayout(float viewportH, float scale = 1.0f) noexcept {
        m_gitGraphViewportH = (std::max)(0.0f, viewportH);
        m_lastGraphScale = (scale > 0.0f) ? scale : 1.0f;
        m_gitGraphMaxScrollY = (std::max)(0.0f, ComputeGitGraphTotalHeight(m_lastGraphScale) - m_gitGraphViewportH);
    }
    [[nodiscard]] float GetGitGraphScrollY() const noexcept { return m_gitGraphScrollY; }
    [[nodiscard]] float GetGitGraphMaxScrollY() const noexcept { return m_gitGraphMaxScrollY; }
    bool HandleGitMouseMove(POINT pt, bool isLButtonDown = false, Theme* pTheme = nullptr, const app::AppConfig* pConfig = nullptr);
    bool HandleGitMouseDown(POINT pt, bool isShift, Theme& theme, const app::AppConfig& config);
    bool HandleGitMouseUp(POINT pt);
    void HandleGitChar(wchar_t ch);
    bool HandleGitKeyDown(WPARAM wParam, HWND hwnd = nullptr);
    size_t HitTestGitCommitMsgPos(POINT pt, Theme& theme, const app::AppConfig& config);

    [[nodiscard]] bool HasGitSelection() const noexcept {
        return m_gitSelStart >= 0 && m_gitSelEnd >= 0 && m_gitSelStart != m_gitSelEnd;
    }
    [[nodiscard]] std::pair<size_t, size_t> GetGitSelectionRange() const noexcept {
        if (!HasGitSelection()) return { m_gitCaretPos, m_gitCaretPos };
        size_t s = static_cast<size_t>((std::max)(0, (std::min)(m_gitSelStart, m_gitSelEnd)));
        size_t e = static_cast<size_t>((std::max)(0, (std::max)(m_gitSelStart, m_gitSelEnd)));
        size_t len = m_commitMessage.length();
        return { (std::min)(s, len), (std::min)(e, len) };
    }
    void ClearGitSelection() noexcept {
        m_gitSelStart = -1;
        m_gitSelEnd = -1;
        m_isGitSelecting = false;
    }
    void DeleteGitSelection();
    void CopyGitSelectionToClipboard(HWND hwnd);
    void PasteFromClipboardToGit(HWND hwnd);

    [[nodiscard]] bool HitTestGitSplitter(POINT pt) const noexcept;
    void SetGitSplitY(float y, float minY, float maxY) noexcept;
    [[nodiscard]] float GetGitSplitY() const noexcept { return m_gitSplitY; }
    [[nodiscard]] float GetGitSplitRatio() const noexcept { return m_gitSplitRatio; }
    void SetGitSplitRatio(float r) noexcept { if (r >= 0.10f && r <= 0.90f) m_gitSplitRatio = r; }

    [[nodiscard]] bool IsGitRepo() const noexcept { return m_isGitRepo; }
    void SetGitRepo(bool isRepo) noexcept { m_isGitRepo = isRepo; }
    [[nodiscard]] bool HasGitRemote() const noexcept { return m_hasGitRemote; }
    void SetHasGitRemote(bool hasRemote) noexcept { m_hasGitRemote = hasRemote; }
    static bool IsLocalGitRepoRoot(const std::wstring& dir);
    [[nodiscard]] bool IsGitLoading() const noexcept { return m_isGitLoading.load() || m_isCommitting.load() || m_isSyncing.load() || m_isDiffLoading.load(); }
    void ClearGitLoading() noexcept { m_isGitLoading.store(false); m_isCommitting.store(false); m_isSyncing.store(false); m_isDiffLoading.store(false); }
    void SetDiffLoading(bool loading) noexcept { m_isDiffLoading.store(loading); }
    [[nodiscard]] bool IsDiffLoading() const noexcept { return m_isDiffLoading.load(); }

    void SetOnCompareTwoCommits(std::function<void(const std::wstring&, const std::wstring&)> cb) {
        m_onCompareTwoCommits = std::move(cb);
    }
    [[nodiscard]] bool IsGitGraphFilterFocused() const noexcept { return m_gitGraphFilterFocused; }
    void ClearGitGraphFilterFocus() noexcept { m_gitGraphFilterFocused = false; }
    static std::string GenerateContextAwareGitignore(const std::wstring& rootDir);
    static void EnsureContextAwareGitignore(const std::wstring& rootDir);
    [[nodiscard]] bool IsGitRefreshing() const noexcept { return m_isGitRefreshing.load(); }
    [[nodiscard]] int GetActiveWorkerCount() const noexcept { return m_activeWorkers ? m_activeWorkers->load() : 0; }
    [[nodiscard]] static ULONGLONG GetLastGitCmdTick() noexcept;
    [[nodiscard]] std::recursive_mutex& GetGitMutex() const noexcept { return m_gitMutex; }
    void UpdateGitLoadingAnim(float deltaAngle) noexcept { m_gitAnimAngle += deltaAngle; }
    [[nodiscard]] bool IsGitCommitBoxFocused() const noexcept { return m_focusedGitInput == 1; }
    void SetGitCommitBoxFocus(int focus) noexcept { m_focusedGitInput = focus; }
    void ToggleCaretBlink() noexcept { m_gitCaretVisible = !m_gitCaretVisible; }
    [[nodiscard]] bool IsGitCaretVisible() const noexcept { return m_gitCaretVisible; }
    [[nodiscard]] int GetUnpushedCommitsCount() const noexcept { return m_unpushedCommitsCount; }
    void SetUnpushedCommitsCount(int count) noexcept { m_unpushedCommitsCount = count; }
    [[nodiscard]] int GetHoveredGitChangeIndex() const noexcept { return m_hoveredGitChangeIdx; }
    [[nodiscard]] int GetSelectedCommitIndex() const noexcept { return m_selectedCommitIdx; }
    void SetSelectedCommitIndex(int idx) noexcept {
        m_selectedCommitIdx = idx;
        m_hoveredCommitIdx = idx;
        if (idx >= 0 && idx < static_cast<int>(m_gitCommits.size())) {
            m_commitCardHash = m_gitCommits[idx].hash;
            if (m_gitCommits[idx].statSummary.empty()) {
                LoadCommitFiles(m_gitCommits[idx]);
            }
        }
    }
    [[nodiscard]] const std::vector<GitChangeItem>& GetGitChanges() const noexcept { return m_gitChanges; }
    [[nodiscard]] std::vector<GitChangeItem>& GetGitChangesMutable() noexcept { return m_gitChanges; }
    [[nodiscard]] const std::map<std::wstring, size_t>& GetErrorFiles() const noexcept { return m_errorFiles; }
    [[nodiscard]] const std::vector<GitCommitItem>& GetGitCommits() const noexcept { return m_gitCommits; }
    [[nodiscard]] std::vector<GitCommitItem>& GetGitCommitsMutable() noexcept { return m_gitCommits; }
    [[nodiscard]] bool IsPathGitIgnored(const std::wstring& fullPath, const std::wstring& label) const;
    [[nodiscard]] bool IsPathIgnored(const std::wstring& fullPath, const std::wstring& label, bool isFolder) const;
    [[nodiscard]] const workspace::IgnoreEngine& GetIgnoreEngine() const noexcept { return m_ignoreEngine; }
    workspace::IgnoreEngine& GetIgnoreEngine() noexcept { return m_ignoreEngine; }
    void ReloadIgnoreFiles();
    [[nodiscard]] const std::wstring& GetGitBranch() const noexcept { return m_gitBranch; }
    [[nodiscard]] std::wstring GetGitHeadHash() const {
        std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
        return m_gitHeadHash;
    }
    [[nodiscard]] std::vector<std::pair<std::wstring, bool>> GetGitBranches();
    bool CheckoutGitBranch(const std::wstring& branch, std::wstring& outError);
    [[nodiscard]] const D2D1_RECT_F& GetGitHeaderMoreBounds() const noexcept { return m_gitHeaderMoreBounds; }
    [[nodiscard]] const std::wstring& GetGitTooltipText() const noexcept { return m_gitTooltipText; }
    [[nodiscard]] bool IsGitTooltipVisible() const noexcept { return m_showGitTooltip && !m_gitTooltipText.empty(); }
    void RenderGitTooltip(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float clientW, float clientH);
    void ClearGitTooltip() noexcept {
        m_showGitTooltip = false;
        m_gitTooltipText.clear();
    }
    void ShowGitNotification(const std::wstring& msg, ULONGLONG durationMs = 2500) noexcept {
        m_gitNotificationText = msg;
        m_gitNotificationExpiry = GetTickCount64() + durationMs;
    }
    [[nodiscard]] const std::wstring& GetGitNotificationText() const noexcept { return m_gitNotificationText; }
    [[nodiscard]] bool HasGitNotification() const noexcept {
        return (GetTickCount64() < m_gitNotificationExpiry && !m_gitNotificationText.empty());
    }

    [[nodiscard]] bool HasTooManyChangesToast() const noexcept { return m_showTooManyChangesToast; }
    void SetTooManyChangesToast(bool show, const std::wstring& repoPath = L"") noexcept {
        if (m_dontShowTooManyChanges && show) return;
        m_showTooManyChangesToast = show;
        if (show) m_tooManyChangesRepoPath = repoPath;
    }
    void CloseTooManyChangesToast(bool dontShowAgain = false) noexcept {
        m_showTooManyChangesToast = false;
        if (dontShowAgain) m_dontShowTooManyChanges = true;
    }
    bool HandleToastMouseDown(POINT pt);
    bool HandleToastMouseMove(POINT pt);
    void RenderTooManyChangesToast(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float clientW, float clientH);

    bool IsActionPending(const std::wstring& path) const {
        std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
        auto itAll = m_pendingActionFiles.find(L"*");
        if (itAll != m_pendingActionFiles.end()) {
            if (GetTickCount64() < itAll->second) return true;
        }
        auto it = m_pendingActionFiles.find(path);
        if (it != m_pendingActionFiles.end()) {
            if (GetTickCount64() < it->second) return true;
        }
        return false;
    }
    void SetActionPending(const std::wstring& path, ULONGLONG durationMs = 3000) {
        std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
        m_pendingActionFiles[path] = GetTickCount64() + durationMs;
    }
    void ClearActionPending(const std::wstring& path) {
        std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
        m_pendingActionFiles.erase(path);
    }
    void SetHoveredGitButton(const std::wstring& btn) { m_hoveredGitButton = btn; }
    [[nodiscard]] const std::wstring& GetHoveredGitButton() const noexcept { return m_hoveredGitButton; }
    bool UpdateGitTooltipAnim(ULONGLONG nowMs) noexcept { return m_gitTooltipAnim.Update(nowMs); }
    [[nodiscard]] bool NeedsGitTooltipTimer() const noexcept { return m_gitTooltipAnim.NeedsTimer(); }
    void SetPressedGitButton(const std::wstring& btn) { m_pressedGitButton = btn; }
    [[nodiscard]] const std::wstring& GetPressedGitButton() const noexcept { return m_pressedGitButton; }

    [[nodiscard]] bool IsGitViewMenuOpen() const noexcept { return m_activeGitMenu == GitMenuType::HeaderViews || m_showGitViewMenu; }
    [[nodiscard]] GitMenuType GetActiveGitMenu() const noexcept { return m_activeGitMenu; }
    void DismissCommitCard() noexcept {
        m_hoveredCommitIdx = -1;
        m_selectedCommitIdx = -1;
        m_commitCardBounds = D2D1::RectF(0, 0, 0, 0);
        m_commitCardCloseBounds = D2D1::RectF(0, 0, 0, 0);
        m_commitCardOpenChangesBounds = D2D1::RectF(0, 0, 0, 0);
        m_commitCardGitHubBounds = D2D1::RectF(0, 0, 0, 0);
        m_commitCardCherryPickBounds = D2D1::RectF(0, 0, 0, 0);
        m_commitCardCheckoutBounds = D2D1::RectF(0, 0, 0, 0);
    }
    [[nodiscard]] bool IsCommitCardVisible() const noexcept {
        return (m_hoveredCommitIdx >= 0);
    }
    [[nodiscard]] const D2D1_RECT_F& GetCommitCardBounds() const noexcept { return m_commitCardBounds; }
    [[nodiscard]] const D2D1_RECT_F& GetCommitCardCloseBounds() const noexcept { return m_commitCardCloseBounds; }
    [[nodiscard]] const D2D1_RECT_F& GetCommitCardOpenChangesBounds() const noexcept { return m_commitCardOpenChangesBounds; }
    [[nodiscard]] const D2D1_RECT_F& GetCommitCardGitHubBounds() const noexcept { return m_commitCardGitHubBounds; }
    [[nodiscard]] const D2D1_RECT_F& GetCommitCardCherryPickBounds() const noexcept { return m_commitCardCherryPickBounds; }
    [[nodiscard]] const D2D1_RECT_F& GetCommitCardCheckoutBounds() const noexcept { return m_commitCardCheckoutBounds; }
    [[nodiscard]] const D2D1_RECT_F& GetGitStageAllBounds() const noexcept { return m_gitStageAllBounds; }
    [[nodiscard]] const D2D1_RECT_F& GetGitDiscardAllBounds() const noexcept { return m_gitDiscardAllBounds; }
    [[nodiscard]] const D2D1_RECT_F& GetGitStashSaveBtnBounds() const noexcept { return m_gitStashSaveBtnBounds; }
    [[nodiscard]] const D2D1_RECT_F& GetGitChangesMoreBounds() const noexcept { return m_gitChangesMoreBounds; }
    [[nodiscard]] const D2D1_RECT_F& GetGitCommitDropdownBounds() const noexcept { return m_gitCommitDropdownBounds; }
    [[nodiscard]] const D2D1_RECT_F& GetGitMenuBounds() const noexcept { return m_gitMenuBounds; }
    [[nodiscard]] const std::vector<GitMenuItemDef>& GetGitMenuItems() const noexcept { return m_gitMenuItems; }
    [[nodiscard]] bool HitTestCommitCard(POINT pt) const noexcept {
        return IsCommitCardVisible() &&
               m_commitCardBounds.right > m_commitCardBounds.left &&
               m_commitCardBounds.bottom > m_commitCardBounds.top &&
               static_cast<float>(pt.x) >= m_commitCardBounds.left &&
               static_cast<float>(pt.x) <= m_commitCardBounds.right &&
               static_cast<float>(pt.y) >= m_commitCardBounds.top &&
               static_cast<float>(pt.y) <= m_commitCardBounds.bottom;
    }
    void SetOnPreCommit(std::function<void()> cb) { m_onPreCommit = std::move(cb); }
    void SetOnPreCommitValidator(std::function<bool(const std::wstring& commitMsg)> cb) { m_onPreCommitValidator = std::move(cb); }
    void SetOnGitStateChanged(std::function<void()> cb) { m_onGitStateChanged = std::move(cb); }
    void SetOnGitError(std::function<void(const std::wstring& cmd, const std::wstring& output, const std::wstring& repoDir)> cb) { m_onGitError = std::move(cb); }

    // --- First-Time Commit / Publish Repository Popup (VS Code Top-Center Modal) ---
    void OpenPublishRepoModal();
    void ClosePublishRepoModal() noexcept { m_isPublishModalOpen = false; }
    [[nodiscard]] bool IsPublishRepoModalOpen() const noexcept { return m_isPublishModalOpen; }
    void RenderPublishRepoModal(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float clientW, float clientH);
    bool HandlePublishRepoMouseMove(POINT pt);
    bool HandlePublishRepoMouseDown(POINT pt);
    bool HandlePublishRepoKeyDown(WPARAM wParam);
    bool HandlePublishRepoChar(wchar_t ch);
    // --- Inline Git Ref/Stash Prompt Modal (#33) ---
    [[nodiscard]] bool IsGitPromptModalOpen() const noexcept { return m_isGitPromptModalOpen; }
    void CloseGitPromptModal() noexcept { m_isGitPromptModalOpen = false; }
    void RenderGitPromptModal(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float clientWidth, float clientHeight);
    bool HandleGitPromptMouseMove(POINT pt);
    bool HandleGitPromptMouseDown(POINT pt);
    bool HandleGitPromptKeyDown(WPARAM wParam);
    bool HandleGitPromptChar(wchar_t ch);
    [[nodiscard]] bool HitTestGitPromptModalButtons(POINT pt) const noexcept {
        float x = static_cast<float>(pt.x);
        float y = static_cast<float>(pt.y);
        auto inR = [&](const D2D1_RECT_F& r) { return r.right > r.left && x >= r.left && x <= r.right && y >= r.top && y <= r.bottom; };
        return inR(m_gitPromptConfirmBounds) || inR(m_gitPromptCancelBounds);
    }
    [[nodiscard]] bool HitTestGitPromptModalInput(POINT pt) const noexcept {
        if (m_gitPromptInputBounds.right <= m_gitPromptInputBounds.left) return false;
        float x = static_cast<float>(pt.x);
        float y = static_cast<float>(pt.y);
        return x >= m_gitPromptInputBounds.left && x <= m_gitPromptInputBounds.right &&
               y >= m_gitPromptInputBounds.top && y <= m_gitPromptInputBounds.bottom;
    }
    void ConfirmPublishRepo(int visibilityChoice, bool bypassGuard = false); // 0 = Private, 1 = Public
    [[nodiscard]] int GetPublishRepoSelectedChoice() const noexcept { return m_publishRepoSelectedChoice; }
    [[nodiscard]] const std::wstring& GetPublishRepoName() const noexcept { return m_publishRepoName; }
    void SetPublishRepoName(const std::wstring& name) { m_publishRepoName = name; }
    [[nodiscard]] const D2D1_RECT_F& GetPublishModalBounds() const noexcept { return m_publishModalBounds; }
    [[nodiscard]] const D2D1_RECT_F& GetPublishInputBounds() const noexcept { return m_publishInputBounds; }
    [[nodiscard]] const D2D1_RECT_F& GetPublishOptionBounds(int idx) const noexcept { return m_publishOptionBounds[idx == 1 ? 1 : 0]; }
    [[nodiscard]] bool HitTestPublishRepoModalButtons(POINT pt) const noexcept {
        float x = static_cast<float>(pt.x);
        float y = static_cast<float>(pt.y);
        for (int i = 0; i < 2; ++i) {
            if (x >= m_publishOptionBounds[i].left && x <= m_publishOptionBounds[i].right &&
                y >= m_publishOptionBounds[i].top && y <= m_publishOptionBounds[i].bottom) {
                return true;
            }
        }
        return false;
    }
    [[nodiscard]] bool HitTestPublishRepoModal(POINT pt) const noexcept {
        float x = static_cast<float>(pt.x);
        float y = static_cast<float>(pt.y);
        return x >= m_publishModalBounds.left && x <= m_publishModalBounds.right &&
               y >= m_publishModalBounds.top && y <= m_publishModalBounds.bottom;
    }
    [[nodiscard]] bool IsPublishedPrivate() const noexcept { return m_publishedVisibility == 0; }
    [[nodiscard]] int GetPublishedVisibility() const noexcept { return m_publishedVisibility; }
    [[nodiscard]] const std::wstring& GetLastPublishedCommitMessage() const noexcept { return m_lastPublishedCommitMsg; }
    [[nodiscard]] const D2D1_RECT_F& GetGitCommitBtnBounds() const noexcept { return m_gitCommitBtnBounds; }
    void SetGitCommitBtnBounds(const D2D1_RECT_F& rc) noexcept { m_gitCommitBtnBounds = rc; }
    [[nodiscard]] const D2D1_RECT_F& GetGitSyncBtnBounds() const noexcept { return m_gitSyncBtnBounds; }
    void SetGitSyncBtnBounds(const D2D1_RECT_F& rc) noexcept { m_gitSyncBtnBounds = rc; }

    // --- GitHub Authentication & "Login to GitHub" Modal ---
    [[nodiscard]] std::wstring GetGitHubRepoUrl() const;
    [[nodiscard]] bool IsGitHubLoggedIn() const noexcept;
    void SetGitHubLoggedIn(bool loggedIn) noexcept { m_isGitHubLoggedIn = loggedIn; m_hasExplicitLoginOverride = true; }
    void CompleteGitHubLogin(const std::wstring& username);
    [[nodiscard]] bool IsGitHubLoginModalOpen() const noexcept { return m_isGitHubLoginModalOpen; }
    void OpenGitHubLoginModal() noexcept { m_isGitHubLoginModalOpen = true; m_gitHubLoginHoveredBtn = -1; }
    void CloseGitHubLoginModal() noexcept { m_isGitHubLoginModalOpen = false; m_gitHubLoginHoveredBtn = -1; }
    void SetOnRequireGitHubLogin(std::function<void()> cb) { m_onRequireGitHubLogin = std::move(cb); }
    [[nodiscard]] const D2D1_RECT_F& GetGitHubLoginModalBounds() const noexcept { return m_gitHubLoginModalBounds; }
    [[nodiscard]] const D2D1_RECT_F& GetGitHubLoginContinueBtnBounds() const noexcept { return m_gitHubLoginContinueBtnBounds; }
    [[nodiscard]] const D2D1_RECT_F& GetGitHubLoginCancelBtnBounds() const noexcept { return m_gitHubLoginCancelBtnBounds; }
    [[nodiscard]] const D2D1_RECT_F& GetGitHubLoginCloseBtnBounds() const noexcept { return m_gitHubLoginCloseBtnBounds; }
    [[nodiscard]] int GetGitHubLoginHoveredBtn() const noexcept { return m_gitHubLoginHoveredBtn; }
    [[nodiscard]] bool HitTestGitHubLoginModalButtons(POINT pt) const noexcept {
        float x = static_cast<float>(pt.x);
        float y = static_cast<float>(pt.y);
        auto inRect = [](const D2D1_RECT_F& r, float px, float py) {
            return px >= r.left && px <= r.right && py >= r.top && py <= r.bottom;
        };
        return inRect(m_gitHubLoginContinueBtnBounds, x, y) ||
               inRect(m_gitHubLoginCancelBtnBounds, x, y) ||
               inRect(m_gitHubLoginCloseBtnBounds, x, y);
    }
    [[nodiscard]] bool HitTestGitHubLoginModal(POINT pt) const noexcept {
        float x = static_cast<float>(pt.x);
        float y = static_cast<float>(pt.y);
        return x >= m_gitHubLoginModalBounds.left && x <= m_gitHubLoginModalBounds.right &&
               y >= m_gitHubLoginModalBounds.top && y <= m_gitHubLoginModalBounds.bottom;
    }
    void RenderGitHubLoginModal(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float clientW, float clientH);
    bool HandleGitHubLoginMouseMove(POINT pt);
    bool HandleGitHubLoginMouseDown(POINT pt);
    bool HandleGitHubLoginKeyDown(WPARAM wParam);

    /**
     * @brief Paints the drawer background, header, and contents with animated width and upper-left curve.
     * @param pRT Active Direct2D render target.
     * @param theme Visual theme.
     * @param config Application configuration.
     * @param clientHeight Height of the client window.
     * @param currentDrawerW Current animated drawer width.
     * @param deferCommitCard True when caller draws RenderCommitCard later unclipped.
     */
    void Render(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float clientHeight, float currentDrawerW, bool deferCommitCard = false, bool roundBottomCorner = true);
    void RenderCommitCard(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float clientHeight, float currentDrawerW);

    /**
     * @brief Performs hit-testing on drawer items.
     * @param pt Mouse point in client coordinates.
     * @param config Application configuration.
     * @return Index of clicked tree item, or -1.
     */
    int HitTest(POINT pt, const app::AppConfig& config) const;

    /**
     * @brief Performs hit-testing on the "Open Folder" button shown when no folder is open.
     */
    bool HitTestOpenFolderButton(POINT pt, const app::AppConfig& config) const;
    [[nodiscard]] bool HitTestExplorerNewFileButton(POINT pt) const noexcept;
    [[nodiscard]] bool HitTestExplorerNewFolderButton(POINT pt) const noexcept;
    bool SetHoveredExplorerHeaderBtn(bool hoverNewFile, bool hoverNewFolder) noexcept;
    [[nodiscard]] const D2D1_RECT_F& GetExplorerNewFileBtnBounds() const noexcept { return m_rcExplorerNewFileBtn; }
    [[nodiscard]] const D2D1_RECT_F& GetExplorerNewFolderBtnBounds() const noexcept { return m_rcExplorerNewFolderBtn; }
    [[nodiscard]] const D2D1_RECT_F& GetLastExplorerTooltipBounds() const noexcept { return m_rcExplorerTooltipBounds; }
    bool HitTestExplorerScrollbar(POINT pt);
    bool HandleExplorerScrollbarMouseMove(POINT pt);
    void ReleaseExplorerScrollbarDrag() noexcept { m_isDraggingExplorerScrollbar = false; }
    [[nodiscard]] bool IsDraggingExplorerScrollbar() const noexcept { return m_isDraggingExplorerScrollbar; }
    void SetMouseOverDrawer(bool over) noexcept { m_isMouseOverDrawer = over; }
    [[nodiscard]] bool IsMouseOverDrawer() const noexcept { return m_isMouseOverDrawer; }
    [[nodiscard]] bool IsPointInExplorerScrollbar(POINT pt) const noexcept {
        if (m_rcExplorerScrollTrack.right <= m_rcExplorerScrollTrack.left) return false;
        return (static_cast<float>(pt.x) >= m_rcExplorerScrollTrack.left - 6.0f &&
                static_cast<float>(pt.x) <= m_rcExplorerScrollTrack.right + 2.0f &&
                static_cast<float>(pt.y) >= m_rcExplorerScrollTrack.top &&
                static_cast<float>(pt.y) <= m_rcExplorerScrollTrack.bottom);
    }

    /**
     * @brief Sets the hovered tree item.
     * @param index Hovered item index.
     * @return True if state changed.
     */
    bool SetHoveredIndex(int index);

    /**
     * @brief Sets the hovered state of the "Open Folder" button.
     * @return True if state changed.
     */
    bool SetHoveredOpenFolderBtn(bool hovered);

    /**
     * @brief Gets a pointer to the tree item at the specified index.
     */
    [[nodiscard]] const DrawerTreeItem* GetItem(int index) const {
        if (index >= 0 && index < static_cast<int>(m_visibleItems.size())) {
            return &m_visibleItems[index];
        }
        return nullptr;
    }

    [[nodiscard]] const std::vector<DrawerTreeItem>& GetTreeItems() const noexcept {
        return m_visibleItems;
    }

    [[nodiscard]] std::vector<DrawerTreeItem>& GetVisibleItemsMutable() noexcept {
        return m_visibleItems;
    }

    [[nodiscard]] size_t GetItemCount() const noexcept {
        return m_visibleItems.size();
    }

    void SetExplorerDropTarget(int targetIndex, bool isRoot) noexcept {
        m_explorerDropTargetIndex = targetIndex;
        m_explorerDropTargetIsRoot = isRoot;
        m_isDragHoverActive = (targetIndex >= 0 || isRoot);
    }
    void ClearExplorerDropTarget() noexcept {
        m_explorerDropTargetIndex = -1;
        m_explorerDropTargetIsRoot = false;
        m_isDragHoverActive = false;
    }
    [[nodiscard]] int GetExplorerDropTargetIndex() const noexcept { return m_explorerDropTargetIndex; }
    [[nodiscard]] bool IsExplorerDropTargetRoot() const noexcept { return m_explorerDropTargetIsRoot; }
    [[nodiscard]] bool IsExplorerDragHoverActive() const noexcept { return m_isDragHoverActive; }

    [[nodiscard]] bool HasPythonFiles() const noexcept { return m_hasPythonFiles; }
    [[nodiscard]] bool HasPhpFiles() const noexcept { return m_hasPhpFiles; }
    [[nodiscard]] bool HasNodeFiles() const noexcept { return m_hasNodeFiles; }

    /**
     * @brief Toggles folder open/closed state.
     */
    void ToggleFolder(int index);

    /**
     * @brief Opens a folder and populates the explorer tree with real filesystem contents.
     */
    void OpenFolder(const std::wstring& folderPath, const std::set<std::wstring>* pInitialExpanded = nullptr);

    struct PreparedFolderData {
        std::wstring canonPath;
        std::wstring rootName;
        std::set<std::wstring> expandedDirs;
        std::vector<DrawerTreeItem> visibleItems;
        bool hasPythonFiles = false;
        bool hasPhpFiles = false;
        bool hasNodeFiles = false;
    };

    void BeginAsyncOpenFolder(const std::wstring& folderPath);
    static bool PrepareFolderData(
        const std::wstring& folderPath,
        const std::set<std::wstring>* pInitialExpanded,
        bool hideDotfiles,
        workspace::IgnoreEngine& ignoreEngine,
        PreparedFolderData& outData,
        const std::atomic<bool>* cancelFlag = nullptr);
    void ApplyPreparedFolderData(PreparedFolderData&& data);
    [[nodiscard]] bool IsProjectLoading() const noexcept { return m_isProjectLoading; }
    void UpdateProjectLoadAnim(float deltaDeg = 8.0f) noexcept {
        m_projectLoadSpinnerAngle += deltaDeg;
        if (m_projectLoadSpinnerAngle >= 360.0f) m_projectLoadSpinnerAngle -= 360.0f;
    }

    /**
     * @brief Adds an extra workspace root folder for Multi-Root Workspaces (.phide-workspace).
     */
    bool AddWorkspaceRoot(const std::wstring& folderPath, const std::wstring& explicitName = L"");

    /**
     * @brief Loads a multi-root workspace descriptor into the Explorer tree.
     */
    void SetMultiRootWorkspace(const workspace::MultiRootWorkspace& ws);

    /**
     * @brief Clears additional workspace roots while retaining the primary folder.
     */
    void ClearExtraWorkspaceRoots();

    /**
     * @brief Returns all open workspace root folders (primary + extra multi-root folders).
     */
    [[nodiscard]] std::vector<workspace::WorkspaceFolderEntry> GetAllWorkspaceFolders() const;

    /**
     * @brief Gets the currently expanded directories in the tree.
     */
    [[nodiscard]] const std::set<std::wstring>& GetExpandedDirs() const noexcept { return m_expandedDirs; }

    /**
     * @brief Restores the expanded directories and refreshes visible tree items.
     */
    void SetExpandedDirs(const std::set<std::wstring>& dirs);

    /**
     * @brief Closes the currently opened folder, returning the explorer to the "NO FOLDER OPENED" state.
     */
    void CloseFolder();

    /**
     * @brief Refreshes the tree contents from disk.
     */
    void RefreshTree();

    void ToggleFileNesting();
    [[nodiscard]] bool IsFileNestingEnabled() const noexcept { return m_enableFileNesting; }
    void TogglePinExplorerFile(const std::wstring& filePath);
    [[nodiscard]] bool IsExplorerFilePinned(const std::wstring& filePath) const;
    void LoadPinnedExplorerFiles();
    void SavePinnedExplorerFiles() const;

    /**
     * @brief Handles mouse wheel scrolling across directory tree entries or search results.
     * @param delta Wheel delta from WM_MOUSEWHEEL.
     * @param activeRailTab Current active perspective on the rail (0 = Explorer, 1 = Search).
     * @return True if scroll position changed.
     */
    bool HandleMouseWheel(short delta, int activeRailTab = 0, float mouseY = 0.0f);

    [[nodiscard]] bool HasOpenFolder() const noexcept { return m_hasOpenFolder; }
    [[nodiscard]] const std::wstring& GetOpenFolderPath() const noexcept { return m_openFolderPath; }
    void SetOpenFolderPath(const std::wstring& path) noexcept { 
        m_openFolderPath = path; 
        m_hasOpenFolder = !path.empty();
    }
    [[nodiscard]] const std::wstring& GetRootName() const noexcept { return m_rootName; }

    // --- Course Explorer Mode ---
    void SetCourseExplorerMode(bool enable, const std::wstring& title = L"", const std::wstring& courseId = L"");
    [[nodiscard]] bool IsCourseExplorerMode() const noexcept { return m_isCourseExplorerMode; }
    [[nodiscard]] const std::wstring& GetActiveCourseTitle() const noexcept { return m_activeCourseTitle; }
    [[nodiscard]] const std::wstring& GetActiveCourseId() const noexcept { return m_activeCourseId; }
    [[nodiscard]] const CourseTreeData* GetActiveCourseTree() const noexcept;
    [[nodiscard]] CourseTreeData* GetActiveCourseTreeMutable() noexcept;
    void ToggleCourseModule(size_t moduleIdx);
    void ToggleCourseLesson(size_t moduleIdx, size_t lessonIdx);
    void SetCourseLessonFinished(size_t moduleIdx, size_t lessonIdx, bool finished);
    bool HandleCourseExplorerClick(POINT pt, const app::AppConfig& config);

    // --- Remote Explorer Pane (activeRailTab == 11) ---
    struct RemoteCallbacks {
        std::function<void()> onOpenRemoteWindowPopup;
        std::function<void()> onOpenAddSshHost;
        std::function<void()> onOpenSshConfig;
        std::function<void()> onSetupSshKey;
        std::function<void(const remote::SshHostEntry& host, const std::wstring& initialDir)> onConnectSshTerminal;
        std::function<void(const remote::SshHostEntry& host, const std::wstring& remoteFilePath, const std::wstring& localCachePath)> onOpenRemoteFile;
        std::function<void(const std::wstring& distroName, bool openFolder)> onConnectWsl;
        std::function<void()> onInstallWsl;
        std::function<void(const remote::DevContainerEntry& container)> onAttachContainer;
        std::function<void(const remote::DevContainerEntry& container, const std::wstring& remoteFilePath, const std::wstring& localCachePath)> onOpenContainerFile;
        std::function<void(const std::wstring& title, const std::wstring& content)> onOpenDockerLogsTab;
        std::function<void()> onOpenOrCreateDevContainer;
        std::function<void()> onRemoteTargetsChanged;
        std::function<void()> onRequestRepaint;
    };

    enum class RemoteHitAction {
        None = 0,
        ToggleFilterMenu,
        FilterChoice,
        RefreshTargets,
        OpenRemotePopup,
        ToggleSectionSsh,
        ToggleSectionContainers,
        ToggleSectionWsl,
        AddSshHost,
        OpenSshConfig,
        SetupSshKey,
        SshHostConnectTerminal,
        SshHostBrowseFiles,
        RemoteFileClick,
        RemoteUpDirectory,
        RemoteDisconnect,
        RemoteActiveTerminal,
        AttachContainer,
        ContainerBrowseFiles,
        ContainerStart,
        ContainerStop,
        ContainerRestart,
        ContainerLogs,
        ContainerRemove,
        ComposeUp,
        ComposeDown,
        ComposeLogs,
        ToggleDockerImages,
        ToggleDockerVolumes,
        CreateDevContainer,
        ConnectWslShell,
        OpenWslFolder,
        InstallWsl
    };

    struct RemoteHitZone {
        RemoteHitAction action = RemoteHitAction::None;
        int index = -1;
        D2D1_RECT_F bounds{};
    };

    void OpenRemoteExplorer();
    void RefreshRemoteTargetsAsync();
    void BrowseRemoteSshPathAsync(const remote::SshHostEntry& host, const std::wstring& remotePath);
    void BrowseRemoteContainerPathAsync(const remote::DevContainerEntry& container, const std::wstring& remotePath);
    void DisconnectRemoteSession();
    void SetRemoteCallbacks(RemoteCallbacks cb) { m_remoteCallbacks = std::move(cb); }
    bool HandleRemoteMouseMove(POINT pt);
    bool HandleRemoteLButtonDown(POINT pt, const app::AppConfig& config);

    // --- Run and Debug Left Sidebar (#28) ---
    struct DebugPaneCallbacks {
        std::function<void(phide::dev::DapSessionSnapshot& outSnap,
                           std::vector<phide::dev::DapBreakpoint>& outBps,
                           std::vector<phide::dev::LaunchConfig>& outConfigs,
                           size_t& outSelectedCfg,
                           bool& outIsActive,
                           bool& outIsPaused)> fetchState;
        std::function<void(int cfgIdx)> onStartDebug;           ///< -1 = active document/default
        std::function<void(int dbgActionId)> onDebugAction;     ///< Maps cleanly to ui::DebugAction
        std::function<void()> onOpenLaunchJson;
        std::function<void()> onOpenDebugConsole;
        std::function<void(int frameId)> onSelectStackFrame;
        std::function<void(int varRef)> onExpandVariable;
        std::function<void(const std::wstring& expr)> onAddWatch;
        std::function<void(size_t idx)> onRemoveWatch;
        std::function<void(bool breakOnRaised, bool breakOnUncaught)> onSetExceptions;
        std::function<void(const std::wstring& filePath, int line1Based, bool enabled)> onToggleBreakpoint;
        std::function<void(const std::wstring& filePath, int line1Based)> onRemoveBreakpoint;
        std::function<void(const std::wstring& filePath, int line1Based)> onJumpToLocation;
    };
    void SetDebugPaneCallbacks(DebugPaneCallbacks cb) { m_debugCallbacks = std::move(cb); }
    bool HandleDebugMouseMove(POINT pt);
    bool HandleDebugLButtonDown(POINT pt, const app::AppConfig& config);
    bool HandleDebugChar(wchar_t ch);
    bool HandleDebugKeyDown(WPARAM wParam);
    [[nodiscard]] bool HitTestDebugInteractive(POINT pt, bool* outIsInput = nullptr) const noexcept;
    void ClearDebugFocus() noexcept { m_debugSideWatchFocused = false; }
    [[nodiscard]] bool IsDebugSideWatchFocused() const noexcept { return m_debugSideWatchFocused; }
    void DiscardDeviceResources();
    [[nodiscard]] bool HitTestRemoteInteractive(POINT pt) const noexcept;
    [[nodiscard]] const D2D1_RECT_F& GetRemoteOpenPopupBtnBounds() const noexcept { return m_rcRemoteOpenPopupBtn; }
    [[nodiscard]] const D2D1_RECT_F& GetRemoteFilterBtnBounds() const noexcept { return m_rcRemoteFilterBtn; }
    [[nodiscard]] bool IsRemoteConnected() const noexcept { return m_remoteSessionActive && m_remoteSessionState == RemoteSessionState::Connected; }
    [[nodiscard]] std::wstring GetActiveRemoteBadgeLabel() const;
    void CopyRemoteTargetCache(
        std::vector<remote::SshHostEntry>& outSsh,
        std::vector<remote::WslDistroEntry>& outWsl,
        std::wstring& outWslStatus,
        std::vector<remote::DevContainerEntry>& outContainers,
        std::wstring& outContainerStatus
    ) const;

    // --- Search Pane Interactions (Image 2) ---
    /**
     * @brief Dispatches mouse click inside the Code Search sidebar pane.
     * @param pt Mouse coordinate in client space.
     * @param config Application metrics.
     * @param outJumpFile Returns path of file clicked in search results.
     * @param outJumpLine Returns 0-based line to jump to.
     * @return True if a UI element was handled.
     */
    bool HitTestSearch(POINT pt, const app::AppConfig& config, std::wstring& outJumpFile, size_t& outJumpLine,
                       size_t& outMatchCol, size_t& outMatchLen);
    bool HitTestSearch(POINT pt, const app::AppConfig& config, std::wstring& outJumpFile, size_t& outJumpLine) {
        size_t c = 0, l = 0;
        return HitTestSearch(pt, config, outJumpFile, outJumpLine, c, l);
    }

    /**
     * @brief Handles character typed into the active search or replace input box.
     */
    void HandleSearchChar(wchar_t ch);

    /**
     * @brief Handles special key navigation, selection (Ctrl+A), clipboard, and actions in the active search box.
     */
    void HandleSearchKeyDown(WPARAM wParam, HWND hwnd = nullptr, int forceModifiers = -1);

    [[nodiscard]] bool HasSearchSelection() const noexcept {
        return m_searchSelStart >= 0 && m_searchSelEnd >= 0 && m_searchSelStart != m_searchSelEnd;
    }
    [[nodiscard]] std::pair<size_t, size_t> GetSearchSelectionRange() const noexcept {
        if (!HasSearchSelection()) return { 0, 0 };
        size_t a = static_cast<size_t>(m_searchSelStart);
        size_t b = static_cast<size_t>(m_searchSelEnd);
        return (a < b) ? std::make_pair(a, b) : std::make_pair(b, a);
    }
    [[nodiscard]] size_t GetSearchCaretPos() const noexcept { return m_searchCaretPos; }

    /**
     * @brief Schedules a throttled workspace search.
     * Executes immediately if minimum interval has elapsed, otherwise marks pending.
     */
    void TriggerSearchThrottled(ULONGLONG nowMs = 0);

    /**
     * @brief Polls throttled search timer (called on animation / timer loop).
     * @param nowMs Current monotonic millisecond timestamp.
     * @return True if a pending search was executed and UI needs repaint.
     */
    bool PollSearchThrottle(ULONGLONG nowMs);

    [[nodiscard]] bool IsSearchFocused() const noexcept { return m_focusedSearchInput > 0; }
    void SetSearchFocus(int inputId) noexcept {
        if (m_focusedSearchInput != inputId) {
            m_focusedSearchInput = inputId;
            OnSearchInputFocusChanged(inputId);
        }
    }

    /**
     * @brief Sets search query programmatically and runs search.
     */
    void SetSearchQuery(const std::wstring& q, bool async = true) {
        m_searchQuery = q;
        if (m_focusedSearchInput == 1) {
            m_searchCaretPos = m_searchQuery.length();
            ClearSearchSelection();
        }
        ExecuteSearch(async);
    }
    [[nodiscard]] const std::wstring& GetSearchQuery() const noexcept { return m_searchQuery; }
    [[nodiscard]] const std::vector<SearchFileGroup>& GetSearchGroups() const noexcept { return m_searchGroups; }
    [[nodiscard]] size_t GetTotalMatches() const noexcept { return m_totalMatches; }
    void SetReplaceQuery(const std::wstring& rq) {
        m_replaceQuery = rq;
        if (m_focusedSearchInput == 2) { m_searchCaretPos = m_replaceQuery.length(); ClearSearchSelection(); }
    }
    [[nodiscard]] const std::wstring& GetReplaceQuery() const noexcept { return m_replaceQuery; }
    void ExecuteReplaceSingleMatch(const std::wstring& filePath, const SearchMatch& match);
    void ExecuteReplaceInFile(const std::wstring& filePath);
    void DismissSearchMatch(size_t groupIdx, size_t matchIdx);
    void DismissSearchGroup(size_t groupIdx);
    void SetOnRefreshOpenDocs(std::function<void()> cb) { m_onRefreshOpenDocs = cb; }
    void SetOnFilesReplaced(std::function<void(const std::vector<std::wstring>&)> cb) { m_onFilesReplaced = cb; }
    void SetOnOpenReplaceStagingPreview(std::function<void()> cb) { m_onOpenReplaceStagingPreview = std::move(cb); }
    void SetOnUndoWorkspaceReplace(std::function<void()> cb) { m_onUndoWorkspaceReplace = std::move(cb); }
    void SetHasWorkspaceReplaceUndo(bool hasUndo) noexcept { m_hasWorkspaceReplaceUndo = hasUndo; }
    void SetOpenDocSnapshots(std::vector<phide::editor::OpenDocContentSnapshot> snapshots) {
        m_openDocSnapshots = std::move(snapshots);
    }
    void SetOnApplyOpenDocReplace(std::function<bool(
        const std::wstring& filePath,
        const std::wstring& searchQ,
        const std::wstring& replaceQ,
        bool matchCase,
        bool matchWord,
        bool useRegex,
        bool preserveCase,
        int targetLine)> cb) {
        m_onApplyOpenDocReplace = std::move(cb);
    }
    [[nodiscard]] int GetHoveredIndex() const noexcept { return m_hoveredIndex; }
    [[nodiscard]] bool GetMatchCase() const noexcept { return m_matchCase; }
    void SetMatchCase(bool val) noexcept { m_matchCase = val; }
    [[nodiscard]] bool GetMatchWholeWord() const noexcept { return m_matchWholeWord; }
    void SetMatchWholeWord(bool val) noexcept { m_matchWholeWord = val; }
    [[nodiscard]] bool GetUseRegex() const noexcept { return m_useRegex; }
    void SetUseRegex(bool val) noexcept { m_useRegex = val; }
    [[nodiscard]] bool GetPreserveCase() const noexcept { return m_preserveCase; }
    void SetPreserveCase(bool val) noexcept { m_preserveCase = val; }
    [[nodiscard]] bool IsReplaceOpen() const noexcept { return m_isReplaceOpen; }
    void SetReplaceOpen(bool open) noexcept { m_isReplaceOpen = open; }
    [[nodiscard]] bool IsReplaceAllConfirmPending() const noexcept { return m_replaceAllConfirmPending; }
    [[nodiscard]] const std::wstring& GetReplaceAllPreviewSample() const noexcept { return m_replaceAllPreviewSample; }
    void ConfirmReplaceAll() { ExecuteReplaceAll(true); }
    void CancelReplaceAllConfirm() noexcept {
        m_replaceAllConfirmPending = false;
        m_replaceAllPreviewFiles = 0;
        m_replaceAllPreviewMatches = 0;
        m_replaceAllPreviewSample.clear();
    }

    // --- Explorer Document Symbol Outline (#15) ---
    void SetOutlineSymbols(const std::wstring& filePath, std::vector<phide::editor::DocumentSymbol> symbols) {
        m_outlineFilePath = filePath;
        m_outlineSymbols = std::move(symbols);
        m_outlineScrollIdx = 0;
        m_outlineItemRects.clear();
    }
    void SetOutlineExpanded(bool expanded) noexcept { m_outlineExpanded = expanded; }
    [[nodiscard]] bool IsOutlineExpanded() const noexcept { return m_outlineExpanded; }
    [[nodiscard]] const std::vector<phide::editor::DocumentSymbol>& GetOutlineSymbols() const noexcept { return m_outlineSymbols; }
    void SetOnOutlineJump(std::function<void(size_t line0Based, size_t col0Based)> cb) { m_onOutlineJump = std::move(cb); }
    bool HitTestOutline(POINT pt, const app::AppConfig& config, bool toggleOnly = false);
    bool ScrollOutline(int delta);
    [[nodiscard]] size_t GetScrollIndex() const noexcept { return m_scrollIndex; }
    [[nodiscard]] size_t GetOutlineScrollIdx() const noexcept { return m_outlineScrollIdx; }

    [[nodiscard]] bool IsSearchDetailsOpen() const noexcept { return m_isSearchDetailsOpen; }
    void SetSearchDetailsOpen(bool open) noexcept { m_isSearchDetailsOpen = open; }
    [[nodiscard]] bool GetSearchOnlyOpenEditors() const noexcept { return m_searchOnlyOpenEditors; }
    [[nodiscard]] bool IsSearchOnlyOpenEditors() const noexcept { return m_searchOnlyOpenEditors; }
    void SetSearchOnlyOpenEditors(bool openOnly) noexcept { m_searchOnlyOpenEditors = openOnly; }
    [[nodiscard]] bool GetUseExcludeSettings() const noexcept { return m_useExcludeSettings; }
    void SetUseExcludeSettings(bool useExclude) noexcept { m_useExcludeSettings = useExclude; }
    [[nodiscard]] const std::wstring& GetFilesToInclude() const noexcept { return m_filesToInclude; }
    void SetFilesToInclude(const std::wstring& inc) {
        m_filesToInclude = inc;
        if (m_focusedSearchInput == 3) { m_searchCaretPos = m_filesToInclude.length(); ClearSearchSelection(); }
    }
    [[nodiscard]] const std::wstring& GetFilesToExclude() const noexcept { return m_filesToExclude; }
    void SetFilesToExclude(const std::wstring& exc) {
        m_filesToExclude = exc;
        if (m_focusedSearchInput == 4) { m_searchCaretPos = m_filesToExclude.length(); ClearSearchSelection(); }
    }
    void SetOpenDocPaths(const std::vector<std::wstring>& paths) { m_openDocPaths = paths; }
    [[nodiscard]] const std::vector<std::wstring>& GetOpenDocPaths() const noexcept { return m_openDocPaths; }
    [[nodiscard]] int GetSearchFocus() const noexcept { return m_focusedSearchInput; }

    [[nodiscard]] bool HitTestSearchButtons(POINT pt) const noexcept {
        auto inRect = [](POINT p, const D2D1_RECT_F& rc) {
            return p.x >= rc.left && p.x <= rc.right && p.y >= rc.top && p.y <= rc.bottom;
        };
        if (inRect(pt, m_rcToggleReplaceChevron) || inRect(pt, m_rcMatchCaseBtn) ||
            inRect(pt, m_rcMatchWholeWordBtn) || inRect(pt, m_rcUseRegexBtn) ||
            inRect(pt, m_rcPreserveCaseBtn) || inRect(pt, m_rcReplaceAllBtn) ||
            inRect(pt, m_rcReplacePreviewBtn) || inRect(pt, m_rcUndoWorkspaceReplaceBtn) ||
            inRect(pt, m_rcRefreshSearchBtn) || inRect(pt, m_rcToggleSearchDetailsBtn) ||
            inRect(pt, m_rcOpenEditorsOnlyBtn) || inRect(pt, m_rcUseExcludeSettingsBtn) ||
            (m_replaceAllConfirmPending && (inRect(pt, m_rcReplaceConfirmBtn) || inRect(pt, m_rcReplaceCancelBtn)))) {
            return true;
        }
        for (const auto& grp : m_searchGroups) {
            if (inRect(pt, grp.headerBounds) || inRect(pt, grp.replaceAllBtnBounds) || inRect(pt, grp.dismissBtnBounds)) {
                return true;
            }
            for (const auto& m : grp.matches) {
                if (inRect(pt, m.replaceBtnBounds) || inRect(pt, m.dismissBtnBounds)) {
                    return true;
                }
            }
        }
        return false;
    }

    [[nodiscard]] bool HitTestSearchInputs(POINT pt) const noexcept {
        auto inRect = [](POINT p, const D2D1_RECT_F& rc) {
            return p.x >= rc.left && p.x <= rc.right && p.y >= rc.top && p.y <= rc.bottom;
        };
        return inRect(pt, m_rcSearchBox) || inRect(pt, m_rcReplaceBox) ||
               inRect(pt, m_rcFilesToIncludeBox) || inRect(pt, m_rcFilesToExcludeBox);
    }

    [[nodiscard]] bool HitTestGitInputs(POINT pt) const noexcept {
        auto inRect = [](POINT p, const D2D1_RECT_F& rc) {
            return rc.right > rc.left && rc.bottom > rc.top &&
                   static_cast<float>(p.x) >= rc.left && static_cast<float>(p.x) <= rc.right &&
                   static_cast<float>(p.y) >= rc.top && static_cast<float>(p.y) <= rc.bottom;
        };
        return inRect(pt, m_gitMsgBoxBounds);
    }

    [[nodiscard]] bool HitTestGitButtons(POINT pt) const noexcept {
        auto inRect = [](POINT p, const D2D1_RECT_F& rc) {
            return rc.right > rc.left && rc.bottom > rc.top &&
                   static_cast<float>(p.x) >= rc.left && static_cast<float>(p.x) <= rc.right &&
                   static_cast<float>(p.y) >= rc.top && static_cast<float>(p.y) <= rc.bottom;
        };
        if (m_activeGitMenu != GitMenuType::None && inRect(pt, m_gitMenuBounds)) {
            for (const auto& mi : m_gitMenuItems) {
                if (!mi.isHeader && !mi.isSeparator && inRect(pt, mi.bounds)) return true;
            }
            return false;
        }
        if (IsCommitCardVisible()) {
            if (inRect(pt, m_commitCardCloseBounds) ||
                inRect(pt, m_commitCardOpenChangesBounds) ||
                inRect(pt, m_commitCardCherryPickBounds) ||
                inRect(pt, m_commitCardCheckoutBounds) ||
                inRect(pt, m_commitCardGitHubBounds)) {
                return true;
            }
            if (HitTestCommitCard(pt)) return false;
        }
        for (const auto& item : m_gitChanges) {
            if (inRect(pt, item.bounds) || inRect(pt, item.discardBtnBounds) || inRect(pt, item.stageBtnBounds)) return true;
        }
        if (m_stashesExpanded) {
            for (const auto& st : m_gitStashes) {
                if (inRect(pt, st.applyBtnBounds) || inRect(pt, st.popBtnBounds) || inRect(pt, st.dropBtnBounds)) return true;
            }
        }
        if (m_tagsExpanded) {
            for (const auto& tg : m_gitTags) {
                if (inRect(pt, tg.bounds) || inRect(pt, tg.deleteBtnBounds)) return true;
            }
        }
        if (m_worktreesExpanded) {
            for (const auto& wt : m_gitWorktrees) {
                if (inRect(pt, wt.bounds) || inRect(pt, wt.removeBtnBounds)) return true;
            }
        }
        if (m_submodulesExpanded) {
            for (const auto& sm : m_gitSubmodules) {
                if (inRect(pt, sm.bounds) || inRect(pt, sm.updateBtnBounds)) return true;
            }
        }
        for (const auto& ci : m_gitCommits) {
            if (inRect(pt, ci.bounds) || inRect(pt, ci.openChangesBtnBounds)) return true;
            if (ci.isExpanded) {
                for (const auto& cf : ci.files) {
                    if (inRect(pt, cf.bounds)) return true;
                }
            }
        }
        bool loading = IsGitLoading();
        bool hitAction = (!loading && (inRect(pt, m_gitCommitBtnBounds) || inRect(pt, m_gitSyncBtnBounds) ||
                                       inRect(pt, m_gitCommitDropdownBounds) || inRect(pt, m_gitGraphPushBounds)));
        return hitAction ||
               inRect(pt, m_gitGenerateAiBounds) || inRect(pt, m_gitAmendToggleBounds) ||
               inRect(pt, m_gitStageAllBounds) || inRect(pt, m_gitDiscardAllBounds) ||
               inRect(pt, m_gitChangesChevronBounds) ||
               inRect(pt, m_gitChangesMoreBounds) || inRect(pt, m_gitHeaderMoreBounds) ||
               inRect(pt, m_gitStagedChevronBounds) ||
               inRect(pt, m_gitUnstageAllBounds) || inRect(pt, m_gitStagedMoreBounds) ||
               inRect(pt, m_gitStashesHeaderBounds) || inRect(pt, m_gitStashSaveBtnBounds) ||
               inRect(pt, m_gitTagsHeaderBounds) || inRect(pt, m_gitTagCreateBtnBounds) ||
               inRect(pt, m_gitWorktreesHeaderBounds) || inRect(pt, m_gitWorktreeCreateBtnBounds) ||
               inRect(pt, m_gitSubmodulesHeaderBounds) || inRect(pt, m_gitSubmoduleSyncBtnBounds) ||
               inRect(pt, m_gitGraphChevronBounds) ||
               inRect(pt, m_gitGraphAutoBounds) || inRect(pt, m_gitGraphBullseyeBounds) ||
               inRect(pt, m_gitGraphSplitBounds) || inRect(pt, m_gitGraphMergeBounds) ||
               inRect(pt, m_gitGraphRefreshBounds) || inRect(pt, m_gitGraphMoreBounds) ||
               inRect(pt, m_gitGraphLoadMoreBounds);
    }
    [[nodiscard]] bool IsCommitting() const noexcept { return m_isCommitting.load(); }
    [[nodiscard]] bool IsSyncing() const noexcept { return m_isSyncing.load(); }
    [[nodiscard]] bool IsCommitEditMsgOpen() const noexcept { return m_isCommitEditMsgOpen; }
    void SetCommitEditMsgOpen(bool open) noexcept { m_isCommitEditMsgOpen = open; }

    // --- Inline Tree Item Rename ---
    /**
     * @brief Initiates inline rename mode on a tree item by its visible index.
     */
    void StartInlineRename(int itemIdx);

    /**
     * @brief Initiates inline rename mode on a tree item matching full filesystem path.
     */
    void StartInlineRenameByPath(const std::wstring& fullPath);

    /**
     * @brief Checks if the explorer tree is currently in inline rename mode.
     */
    [[nodiscard]] bool IsRenaming() const noexcept { return m_isRenaming; }

    /**
     * @brief Cancels inline rename mode without saving changes.
     */
    void CancelInlineRename();

    /**
     * @brief Commits inline rename, updating filesystem and returning affected paths.
     */
    bool CommitInlineRename(std::wstring& outOldPath, std::wstring& outNewPath);
    [[nodiscard]] const std::wstring& GetLastRenameError() const noexcept { return m_lastRenameError; }

    /**
     * @brief Inspects proposed inline rename paths without touching the filesystem.
     */
    bool GetProposedInlineRename(std::wstring& outOldPath, std::wstring& outNewPath) const;

    /**
     * @brief Handles character typed during inline rename.
     */
    void HandleRenameChar(wchar_t ch);

    /**
     * @brief Handles special key during inline rename (Enter to commit, Escape to cancel).
     */
    void HandleRenameKeyDown(WPARAM wParam);

    /**
     * @brief Gets current inline rename input box bounding rect for hit-testing outside clicks.
     */
    [[nodiscard]] const D2D1_RECT_F& GetRenameBox() const noexcept { return m_rcRenameBox; }

    // --- Inline Tree Item Create (Images 2 & 3: VS Code style new file / new folder) ---
    void StartInlineCreate(const std::wstring& parentPath, bool isFolder);
    [[nodiscard]] bool IsCreating() const noexcept { return m_isCreating; }
    [[nodiscard]] bool IsCreatingFolder() const noexcept { return m_createIsFolder; }
    void CancelInlineCreate();
    bool CommitInlineCreate(std::wstring& outCreatedPath);
    void HandleCreateChar(wchar_t ch);
    void HandleCreateKeyDown(WPARAM wParam);
    [[nodiscard]] const D2D1_RECT_F& GetCreateBox() const noexcept { return m_rcCreateBox; }
    [[nodiscard]] const D2D1_RECT_F& GetCreatePill() const noexcept { return m_rcCreatePill; }
    [[nodiscard]] const std::wstring& GetCreateParentDir() const noexcept { return m_createParentDir; }
    [[nodiscard]] const std::wstring& GetCreateText() const noexcept { return m_createText; }

    /**
     * @brief Sets canonical path of the currently active editor document to synchronize explorer selection (Images 2 & 3).
     */
    void SetActiveFilePath(const std::wstring& path) noexcept { m_activeFilePath = path; }
    [[nodiscard]] const std::wstring& GetActiveFilePath() const noexcept { return m_activeFilePath; }

    // --- Explorer Multi-Select (Ctrl+Click, Shift+Click, Ctrl+A, Batch Move/Delete) ---
    void ClearSelection() noexcept;
    void SetSingleSelection(const std::wstring& path);
    bool ToggleSelection(const std::wstring& path);
    void SelectRangeTo(int targetIdx);
    void SelectAllExplorerItems();
    void SetSelectionAnchor(const std::wstring& path);
    void ReplaceSelectedPaths(const std::vector<std::wstring>& paths);
    void RemoveSelectedPath(const std::wstring& path);
    [[nodiscard]] bool IsPathSelected(const std::wstring& path) const;
    [[nodiscard]] const std::vector<std::wstring>& GetSelectedPaths() const noexcept { return m_selectedPaths; }
    [[nodiscard]] size_t GetSelectedCount() const noexcept { return m_selectedPaths.size(); }
    [[nodiscard]] std::vector<std::wstring> GetTopLevelSelectedPaths() const;

    // --- Search Tooltips ---
    /**
     * @brief Handles mouse movement over Code Search buttons to update floating tooltips.
     * @return True if tooltip state changed and requires repaint.
     */
    bool HandleSearchMouseMove(POINT pt);

    /**
     * @brief Manually clears previous search results and trims vector capacities (manual garbage collection).
     */
    void ClearSearchResults();

    /**
     * @brief Fetches next batch of search results incrementally as user scrolls down.
     */
    void FetchNextSearchBatch();

    [[nodiscard]] bool HasMoreSearchResults() const noexcept { return m_searchHasMore; }
    [[nodiscard]] bool IsSearching() const noexcept { return m_isSearching.load() || m_isFetchingMore.load(); }

    /**
     * @brief Launches recursive workspace search on a background worker thread.
     */
    void LaunchAsyncSearch();

    /**
     * @brief Executes recursive workspace file search matching current search query.
     * @param async If true, runs on a background worker thread; otherwise runs synchronously.
     */
    void ExecuteSearch(bool async = true);

    /**
     * @brief Replaces all matched occurrences across the workspace with the replace query.
     * @param skipConfirm When false, opens inline diff-preview confirmation bar before modifying files.
     */
    void ExecuteReplaceAll(bool skipConfirm = true);

    // --- Extensions Perspective (Activity Rail Item 3) ---
    struct ExtensionEntry {
        std::wstring id;
        std::wstring displayName;
        std::wstring publisherDisplayName;
        std::wstring description;
        std::wstring version;
        std::wstring installsFormatted;
        float rating = 4.5f;
        std::wstring iconPath;
        bool isInstalled = true;
        bool isEnabled = true;
        D2D1_RECT_F bounds{};
        D2D1_RECT_F gearBounds{};
        Microsoft::WRL::ComPtr<ID2D1Bitmap> pIconBitmap;
    };

    void SetOnOpenExtensionDetail(std::function<void(const std::wstring& extId)> cb) {
        m_onOpenExtensionDetail = std::move(cb);
    }
    void SetOnOpenActivityHeatmap(std::function<void()> cb) {
        m_onOpenActivityHeatmap = std::move(cb);
    }
    void SetOnGitCommitSucceeded(std::function<void()> cb) {
        m_onGitCommitSucceeded = std::move(cb);
    }
    bool HitTestExtensions(POINT pt, const app::AppConfig& config, std::wstring& outExtId);
    bool HandleExtensionsWheel(short delta);
    void UpdateExtensionsHover(POINT pt);
    [[nodiscard]] const std::vector<ExtensionEntry>& GetExtensionEntries() const noexcept { return m_extensionEntries; }

private:
    void RenderExplorerPane(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float clientHeight, float currentDrawerW);
    void RenderExplorerOutline(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float topY, float clientHeight, float currentDrawerW);
    void RenderSearchPane(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float clientHeight, float currentDrawerW);
    void RenderSourceControlPane(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float clientHeight, float currentDrawerW);
    void DrawButtonSpinner(ID2D1RenderTarget* pRT, const D2D1_RECT_F& btnBounds, const std::wstring& labelText, Theme& theme, const app::AppConfig& config);
    void RenderExtensionsPane(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float clientHeight, float currentDrawerW);
    void InitExtensionEntries();

    std::vector<ExtensionEntry> m_extensionEntries;
    std::wstring m_extensionsSearchQuery;
    float m_extensionsScrollY = 0.0f;
    int m_hoveredExtensionIdx = -1;
    bool m_extensionsInitialized = false;
    std::function<void(const std::wstring& extId)> m_onOpenExtensionDetail;
    std::function<void()> m_onOpenActivityHeatmap;
    std::function<void()> m_onGitCommitSucceeded;
    std::function<void(const std::wstring& path)> m_onOpenWorktreeFolder;
    std::function<void()> m_onOpenActiveFileHistory;

    // --- Git / Source Control State (Images 2, 3, 4, 5) ---
    workspace::IgnoreEngine m_ignoreEngine;
    bool m_isGitRepo = false;
    bool m_hasGitRemote = false;
    bool m_gitSyncMode = false;
    std::wstring m_gitBranch;
    std::wstring m_gitHeadHash;
    std::vector<GitChangeItem> m_gitChanges;
    std::unordered_set<std::wstring> m_gitIgnoredSet;
    std::vector<GitCommitItem> m_gitCommits;
    std::vector<std::wstring> m_dirtyFilePaths;
    std::map<std::wstring, size_t> m_errorFiles;
    std::map<std::wstring, size_t> m_warningFiles;
    std::atomic<bool> m_isGitLoading{false};
    std::atomic<bool> m_isDiffLoading{false};
    std::atomic<bool> m_isGitRefreshing{false};
    std::atomic<bool> m_gitRefreshQueued{false};
    std::atomic<bool> m_isCommitting{false};
    std::atomic<bool> m_isSyncing{false};
    bool m_isCommitEditMsgOpen = false;
    bool m_gitCommitBtnPressed = false;
    std::unordered_map<std::wstring, ULONGLONG> m_pendingActionFiles;
    std::wstring m_hoveredGitButton;
    TooltipAnimState m_gitTooltipAnim;
    std::wstring m_pressedGitButton;
    float m_gitAnimAngle = 0.0f;
    mutable std::recursive_mutex m_gitMutex;

    bool m_showChangesSection = true;
    bool m_showGraphSection = true;
    bool m_stagedExpanded = true;
    bool m_changesExpanded = true;
    bool m_graphExpanded = true;
    bool m_gitAutoRefresh = true;

    std::wstring m_commitMessage;
    size_t m_gitCaretPos = 0;
    int m_gitSelStart = -1;
    int m_gitSelEnd = -1;
    bool m_isGitSelecting = false;
    float m_gitMsgScrollY = 0.0f;
    float m_gitMsgBoxCalculatedHeight = 28.0f;
    int m_focusedGitInput = 0; // 0 = none, 1 = commit message input box
    bool m_gitCaretVisible = true;
    int m_unpushedCommitsCount = 0;
    std::set<std::wstring> m_expandedCommitHashes;

    // Hit-testing bounds
    D2D1_RECT_F m_gitHeaderMoreBounds{};
    D2D1_RECT_F m_gitStagedHeaderBounds{};
    D2D1_RECT_F m_gitStagedChevronBounds{};
    D2D1_RECT_F m_gitUnstageAllBounds{};
    D2D1_RECT_F m_gitStagedMoreBounds{};

    D2D1_RECT_F m_gitChangesHeaderBounds{};
    D2D1_RECT_F m_gitChangesChevronBounds{};
    D2D1_RECT_F m_gitStageAllBounds{};
    D2D1_RECT_F m_gitDiscardAllBounds{};
    D2D1_RECT_F m_gitChangesMoreBounds{};

    D2D1_RECT_F m_gitMsgBoxBounds{};
    D2D1_RECT_F m_gitGenerateAiBounds{};
    std::atomic<bool> m_isGeneratingCommitMsg{false};
    std::atomic<bool> m_cancelCommitMsgGen{false};
    std::atomic<uint64_t> m_commitGenToken{0};
    size_t m_commitGenVariant = 0;
    D2D1_RECT_F m_gitAmendToggleBounds{};
    D2D1_RECT_F m_gitCommitBtnBounds{};
    D2D1_RECT_F m_gitSyncBtnBounds{};
    D2D1_RECT_F m_gitCommitDropdownBounds{};

    // Stashes & Tags Section State (#33, #34)
    bool m_commitAmend = false;
    bool m_gitSmartCommit = true;
    bool m_gitConfirmSync = false;
    bool m_showStashesSection = true;
    bool m_stashesExpanded = false;
    std::vector<GitStashUiItem> m_gitStashes;
    D2D1_RECT_F m_gitStashesHeaderBounds{};
    D2D1_RECT_F m_gitStashSaveBtnBounds{};
    int m_hoveredGitStashIdx = -1;

    bool m_showTagsSection = true;
    bool m_tagsExpanded = false;
    std::vector<GitTagUiItem> m_gitTags;
    D2D1_RECT_F m_gitTagsHeaderBounds{};
    D2D1_RECT_F m_gitTagCreateBtnBounds{};
    int m_hoveredGitTagIdx = -1;

    // #40 Worktrees, Submodules & Bisect State (capped cleanly at 64 each)
    bool m_showWorktreesSection = true;
    bool m_worktreesExpanded = false;
    std::vector<GitWorktreeUiItem> m_gitWorktrees;
    D2D1_RECT_F m_gitWorktreesHeaderBounds{};
    D2D1_RECT_F m_gitWorktreeCreateBtnBounds{};

    bool m_showSubmodulesSection = true;
    bool m_submodulesExpanded = false;
    std::vector<GitSubmoduleUiItem> m_gitSubmodules;
    D2D1_RECT_F m_gitSubmodulesHeaderBounds{};
    D2D1_RECT_F m_gitSubmoduleSyncBtnBounds{};

    bool m_gitBisectActive = false;

    // Inline Git Ref/Stash/Confirm Prompt Modal (Create/Delete Branch/Tag, Rebase, Stash w/ message, Filter, Confirm Sync)
    enum class GitPromptKind {
        None,
        CreateBranch,
        DeleteBranch,
        CreateTag,
        DeleteTag,
        RebaseOnto,
        StashMessage,
        GraphFilter,
        AddWorktree,
        InteractiveRebase,
        BisectStart,
        ConfirmPush,
        ConfirmPull,
        ConfirmSync,
        ConfirmCommitAndPush,
        ConfirmCommitAndSync
    };
    bool m_isGitPromptModalOpen = false;
    GitPromptKind m_gitPromptKind = GitPromptKind::None;
    std::wstring m_gitPromptTitle;
    std::wstring m_gitPromptValue;
    D2D1_RECT_F m_gitPromptModalBounds{};
    D2D1_RECT_F m_gitPromptInputBounds{};
    D2D1_RECT_F m_gitPromptConfirmBounds{};
    D2D1_RECT_F m_gitPromptCancelBounds{};
    int m_gitPromptHoveredBtn = 0; // 0 = none, 1 = Cancel, 2 = Confirm
    void OpenGitPromptModal(GitPromptKind kind, const std::wstring& title, const std::wstring& initial = L"");
    void ConfirmGitPromptModal();
    void ConfirmOrRunSyncAction(GitPromptKind kind);

    D2D1_RECT_F m_gitGraphHeaderBounds{};
    D2D1_RECT_F m_gitGraphChevronBounds{};
    D2D1_RECT_F m_gitGraphAutoBounds{};
    D2D1_RECT_F m_gitGraphBullseyeBounds{};
    D2D1_RECT_F m_gitGraphSplitBounds{};
    D2D1_RECT_F m_gitGraphMergeBounds{};
    D2D1_RECT_F m_gitGraphPushBounds{};
    D2D1_RECT_F m_gitGraphRefreshBounds{};
    D2D1_RECT_F m_gitGraphMoreBounds{};
    int m_gitGraphLimit = 40;
    bool m_gitGraphAllBranches = true;
    std::wstring m_gitGraphFilter;
    D2D1_RECT_F m_gitGraphLoadMoreBounds{};

    // Outgoing Changes root node state in Git Graph (media_1793189109205_99e33179.png)
    bool m_gitGraphOutgoingExpanded = true;
    D2D1_RECT_F m_gitGraphOutgoingBounds{};
    D2D1_RECT_F m_gitGraphOutgoingChevronBounds{};
    D2D1_RECT_F m_gitGraphOutgoingStageAllBounds{};
    bool m_hoveredGitGraphOutgoing = false;

    // Commit Card Popup state (Image 5)
    int m_hoveredCommitIdx = -1;
    int m_selectedCommitIdx = -1;
    D2D1_RECT_F m_commitCardBounds{};
    D2D1_RECT_F m_commitCardCloseBounds{};
    D2D1_RECT_F m_commitCardOpenChangesBounds{};
    D2D1_RECT_F m_commitCardGitHubBounds{};
    D2D1_RECT_F m_commitCardCherryPickBounds{};
    D2D1_RECT_F m_commitCardCheckoutBounds{};
    std::wstring m_commitCardHash;
    mutable std::wstring m_cachedGitHubRepoUrl;
    mutable bool m_gitHubRepoUrlCached = false;
    static constexpr size_t kMaxCachedAvatars = 48;
    std::unordered_map<std::wstring, Microsoft::WRL::ComPtr<ID2D1Bitmap>> m_avatarBitmaps;
    std::list<std::wstring> m_avatarLruOrder;
    Microsoft::WRL::ComPtr<IWICImagingFactory> m_wicFactory;
    std::set<std::wstring> m_downloadingAvatars;
    std::set<std::wstring> m_checkedAvatars;
    ID2D1Bitmap* GetOrFetchAvatar(ID2D1RenderTarget* pRT, Theme& theme, const GitCommitItem& ci);
    std::unordered_map<std::wstring, Microsoft::WRL::ComPtr<ID2D1Bitmap>> m_assetBitmaps;
    ID2D1Bitmap* GetAssetBitmap(ID2D1RenderTarget* pRT, const std::wstring& filename);
    std::function<void()> m_onPreCommit;
    std::function<bool(const std::wstring&)> m_onPreCommitValidator;
    std::function<void()> m_onGitStateChanged;
    std::function<void(const std::wstring& cmd, const std::wstring& output, const std::wstring& repoDir)> m_onGitError;

    // Tooltip state
    std::wstring m_gitTooltipText;
    D2D1_RECT_F m_gitTooltipTarget{};
    bool m_showGitTooltip = false;

    // Visual notification state (per user request: visual feedback for discard action)
    std::wstring m_gitNotificationText;
    ULONGLONG m_gitNotificationExpiry = 0;

    // Too Many Changes Toast Notification State (Image 3)
    bool m_showTooManyChangesToast = false;
    bool m_dontShowTooManyChanges = false;
    std::wstring m_tooManyChangesRepoPath;
    D2D1_RECT_F m_toastBounds{};
    D2D1_RECT_F m_toastOkBounds{};
    D2D1_RECT_F m_toastDontShowBounds{};
    D2D1_RECT_F m_toastCloseBounds{};
    bool m_isToastOkHovered = false;
    bool m_isToastDontShowHovered = false;
    bool m_isToastCloseHovered = false;

    // Multi-menu state (Header Views, Changes More, Graph More)
    GitMenuType m_activeGitMenu = GitMenuType::None;
    D2D1_RECT_F m_gitMenuBounds{};
    std::vector<GitMenuItemDef> m_gitMenuItems;
    int m_hoveredGitMenuItem = -1;

    // Draggable Splitter between Changes and Graph (Image 2 & 3)
    float m_gitSplitY = 380.0f;
    float m_gitSplitRatio = 0.50f; ///< Persistent relative split ratio between Changes & Graph (centered default)
    D2D1_RECT_F m_gitSplitterBounds{};

    // View popup menu (Image 3: Repositories, ✓ Changes, ✓ Graph)
    bool m_showGitViewMenu = false;
    D2D1_RECT_F m_gitViewMenuBounds{};
    D2D1_RECT_F m_gitViewMenuChangesBounds{};
    D2D1_RECT_F m_gitViewMenuGraphBounds{};

    // First-Time Commit / Publish Repository Popup state
    bool m_isPublishModalOpen = false;
    std::wstring m_publishRepoName;
    int m_publishRepoSelectedChoice = 0; // 0 = Private, 1 = Public
    int m_publishRepoHoveredChoice = -1;
    int m_publishedVisibility = -1; // -1 = Not published yet, 0 = Private, 1 = Public
    std::wstring m_lastPublishedCommitMsg;
    D2D1_RECT_F m_publishModalBounds{};
    D2D1_RECT_F m_publishInputBounds{};
    D2D1_RECT_F m_publishOptionBounds[2]{};

    // GitHub Authentication & "Login to GitHub" Flat Modal state
    bool m_isGitHubLoggedIn = false;
    bool m_hasExplicitLoginOverride = false;
    bool m_isGitHubLoginModalOpen = false;
    int m_gitHubLoginHoveredBtn = -1; // 0 = Cancel, 1 = Continue, 2 = Close 'X'
    D2D1_RECT_F m_gitHubLoginModalBounds{};
    D2D1_RECT_F m_gitHubLoginContinueBtnBounds{};
    D2D1_RECT_F m_gitHubLoginCancelBtnBounds{};
    D2D1_RECT_F m_gitHubLoginCloseBtnBounds{};
    std::function<void()> m_onRequireGitHubLogin;

    // Smooth vertical pixel scroll offset and maximum scroll range for the Source Control Graph list.
    float m_gitGraphScrollY = 0.0f;
    float m_gitGraphMaxScrollY = 0.0f;
    float m_gitGraphViewportH = 0.0f;
    float m_lastGraphScale = 1.0f;
    D2D1_RECT_F m_gitGraphScrollbarTrack{};
    D2D1_RECT_F m_gitGraphScrollbarThumb{};
    size_t m_gitChangesScrollIdx = 0;
    int m_hoveredGitChangeIdx = -1;
    int m_hoveredGitCommitIdx = -1;

    // #6 Git Graph Live Filter Bar & Two-Commit Compare
    bool m_gitGraphFilterOpen = false;
    bool m_gitGraphFilterFocused = false;
    std::wstring m_gitGraphFilterQuery;
    D2D1_RECT_F m_gitGraphFilterToggleBounds{};
    D2D1_RECT_F m_gitGraphFilterInputBounds{};
    std::function<void(const std::wstring&, const std::wstring&)> m_onCompareTwoCommits;

    void DetectProjectLanguages();
    void RebuildVisibleItems();
    void AddDirectoryChildren(const std::wstring& dirPath, int depth);
    static void DetectProjectLanguagesForPath(const std::wstring& rootPath, bool& outPy, bool& outPhp, bool& outNode);
    static void AddDirectoryChildrenInto(
        const std::wstring& dirPath, int depth,
        const std::set<std::wstring>& expandedDirs,
        bool hasPy, bool hasPhp, bool hasNode, bool hideDotfiles,
        std::vector<DrawerTreeItem>& outItems,
        bool enableFileNesting = true,
        const std::set<std::wstring>* expandedNestedParents = nullptr);
    static void PopulateTreeItemsInto(
        const std::wstring& openFolderPath,
        const std::vector<workspace::WorkspaceFolderEntry>& extraRoots,
        const std::set<std::wstring>& expandedDirs,
        bool hasPy, bool hasPhp, bool hasNode, bool hideDotfiles,
        std::vector<DrawerTreeItem>& outItems,
        bool enableFileNesting = true,
        const std::set<std::wstring>* expandedNestedParents = nullptr,
        const std::vector<std::wstring>* pinnedFiles = nullptr,
        bool pinnedSectionExpanded = true);
    static std::wstring GetIconForFile(const std::wstring& filename, bool isDir, bool isExpanded);

    bool m_hasOpenFolder = false;
    bool m_isProjectLoading = false;
    float m_projectLoadSpinnerAngle = 0.0f;
    std::wstring m_openFolderPath;
    std::vector<workspace::WorkspaceFolderEntry> m_extraWorkspaceRoots;
    std::wstring m_activeWorkspaceFilePath;
    std::wstring m_rootName;

    bool m_hasPythonFiles = false;
    bool m_hasPhpFiles = false;
    bool m_hasNodeFiles = false;
    bool m_hideDotfiles = false;

    // Course Explorer Mode State
    bool m_isCourseExplorerMode = false;
    std::wstring m_activeCourseTitle;
    std::wstring m_activeCourseId;
    std::map<std::wstring, CourseTreeData> m_courseTrees;
    size_t m_courseScrollIndex = 0;
    int m_hoveredCourseModule = -1;
    int m_hoveredCourseLesson = -1;

    void InitializeCourseCurriculum(const std::wstring& courseId, const std::wstring& courseTitle);

    std::set<std::wstring> m_expandedDirs;
    bool m_enableFileNesting = true;
    bool m_pinnedSectionExpanded = true;
    std::set<std::wstring> m_expandedNestedParents;
    std::vector<std::wstring> m_pinnedExplorerFiles;
    std::vector<DrawerTreeItem> m_visibleItems;
    size_t m_scrollIndex = 0;           ///< Vertical scroll index for tree items
    size_t m_lastExplorerVisibleSlots = 0; ///< Last rendered Explorer tree slot capacity
    bool m_isDraggingExplorerScrollbar = false;
    float m_dragScrollStartY = 0.0f;
    size_t m_dragScrollStartIndex = 0;
    D2D1_RECT_F m_rcExplorerScrollTrack = { 0.0f, 0.0f, 0.0f, 0.0f };
    D2D1_RECT_F m_rcExplorerScrollThumb = { 0.0f, 0.0f, 0.0f, 0.0f };
    bool m_isExplorerScrollHovered = false;
    bool m_isMouseOverDrawer = false;

    int m_hoveredIndex = -1;
    bool m_hoveredOpenFolderBtn = false;
    D2D1_RECT_F m_rcOpenFolderBtn{};
    bool m_hoveredExplorerNewFileBtn = false;
    bool m_hoveredExplorerNewFolderBtn = false;
    D2D1_RECT_F m_rcExplorerNewFileBtn{};
    D2D1_RECT_F m_rcExplorerNewFolderBtn{};
    D2D1_RECT_F m_rcExplorerTooltipBounds{};

    // Explorer Drag & Drop Destination Target
    int m_explorerDropTargetIndex = -1;
    bool m_explorerDropTargetIsRoot = false;
    bool m_isDragHoverActive = false;

    // Inline Tree Item Rename State
    bool m_isRenaming = false;
    int m_renamingItemIdx = -1;
    std::wstring m_renameText;
    std::wstring m_renameOriginalPath;
    std::wstring m_lastRenameError;
    D2D1_RECT_F m_rcRenameBox{};
    size_t m_renameSelStart = 0;
    size_t m_renameSelEnd = 0;
    size_t m_renameCaretPos = 0;
    std::wstring m_activeFilePath;
    std::vector<std::wstring> m_selectedPaths;
    std::wstring m_selectionAnchorPath;

    // Inline Tree Item Create State (Images 2 & 3: VS Code style new file / new folder)
    bool m_isCreating = false;
    bool m_createIsFolder = false;
    std::wstring m_createParentDir;
    std::wstring m_createText;
    size_t m_createCaretPos = 0;
    D2D1_RECT_F m_rcCreateBox{};
    D2D1_RECT_F m_rcCreatePill{};
    int m_createInsertAfterIdx = -1;
    int m_createDepth = 0;

    // Search Pane State (Image 2)
    std::wstring m_searchQuery;
    std::wstring m_replaceQuery;
    bool m_matchCase = false;
    bool m_matchWholeWord = false;
    bool m_useRegex = false;
    bool m_preserveCase = false;
    bool m_isReplaceOpen = true;
    int m_focusedSearchInput = 1;       ///< 1 = Search, 2 = Replace, 3 = Include, 4 = Exclude, 0 = Unfocused
    size_t m_searchCaretPos = 0;
    int m_searchSelStart = -1;
    int m_searchSelEnd = -1;

    std::wstring* GetFocusedSearchField() noexcept {
        if (m_focusedSearchInput == 1) return &m_searchQuery;
        if (m_focusedSearchInput == 2) return &m_replaceQuery;
        if (m_focusedSearchInput == 3) return &m_filesToInclude;
        if (m_focusedSearchInput == 4) return &m_filesToExclude;
        return nullptr;
    }
    void OnSearchInputFocusChanged(int inputId) noexcept {
        m_focusedSearchInput = inputId;
        m_searchSelStart = -1;
        m_searchSelEnd = -1;
        auto* fld = GetFocusedSearchField();
        m_searchCaretPos = fld ? fld->length() : 0;
    }
    void ClearSearchSelection() noexcept {
        m_searchSelStart = -1;
        m_searchSelEnd = -1;
    }
    bool DeleteSearchSelection() noexcept {
        if (!HasSearchSelection()) return false;
        auto* fld = GetFocusedSearchField();
        if (!fld) { ClearSearchSelection(); return false; }
        auto [selMin, selMax] = GetSearchSelectionRange();
        selMin = (std::min)(selMin, fld->length());
        selMax = (std::min)(selMax, fld->length());
        if (selMax > selMin) {
            fld->erase(selMin, selMax - selMin);
        }
        m_searchCaretPos = selMin;
        ClearSearchSelection();
        return true;
    }
    std::vector<SearchFileGroup> m_searchGroups;
    std::function<void()> m_onRefreshOpenDocs;
    std::function<void(const std::vector<std::wstring>&)> m_onFilesReplaced;
    int m_hoveredSearchGroupIdx = -1;
    int m_hoveredSearchMatchIdx = -1;
    POINT m_searchMousePos{ -1, -1 };
    size_t m_totalMatches = 0;
    size_t m_searchScrollIdx = 0;

    // Search Throttler State (rate-limits searches across intervals, flushes trailing queries)
    ULONGLONG m_lastSearchExecutionTime = 0;
    ULONGLONG m_lastKeystrokeTime = 0;
    ULONGLONG m_throttleIntervalMs = 300;
    bool m_searchPending = false;

    // Asynchronous Search Execution & Garbage Collection
    std::mutex m_searchMutex;
    std::atomic<uint32_t> m_searchGeneration{0};
    std::atomic<bool> m_isSearching{false};
    std::vector<SearchFileGroup> m_pendingSearchGroups;
    size_t m_pendingTotalMatches = 0;
    bool m_hasPendingResults = false;

    // Search Pagination & Incremental Scrolling
    std::vector<std::filesystem::path> m_searchCandidateFiles;
    size_t m_searchCandidateFileIndex = 0;
    bool m_searchHasMore = false;
    std::atomic<bool> m_isFetchingMore{false};
    bool m_isBatchAppend = false;

    // Search Tooltip State
    std::wstring m_searchTooltipText;
    D2D1_RECT_F m_searchTooltipAnchor{};

    D2D1_RECT_F m_rcSearchBox{};
    D2D1_RECT_F m_rcReplaceBox{};
    D2D1_RECT_F m_rcToggleReplaceChevron{};
    D2D1_RECT_F m_rcMatchCaseBtn{};
    D2D1_RECT_F m_rcMatchWholeWordBtn{};
    D2D1_RECT_F m_rcUseRegexBtn{};
    D2D1_RECT_F m_rcPreserveCaseBtn{};
    D2D1_RECT_F m_rcReplaceAllBtn{};
    D2D1_RECT_F m_rcReplacePreviewBtn{};
    D2D1_RECT_F m_rcUndoWorkspaceReplaceBtn{};
    bool m_hasWorkspaceReplaceUndo = false;
    std::function<void()> m_onOpenReplaceStagingPreview;
    std::function<void()> m_onUndoWorkspaceReplace;
    D2D1_RECT_F m_rcRefreshSearchBtn{};

    // Search Details / Include Exclude State (Images 2, 3, 4)
    bool m_isSearchDetailsOpen = false;
    bool m_searchOnlyOpenEditors = false;
    bool m_useExcludeSettings = true;
    std::wstring m_filesToInclude;
    std::wstring m_filesToExclude;
    std::vector<std::wstring> m_openDocPaths;
    std::vector<phide::editor::OpenDocContentSnapshot> m_openDocSnapshots;
    std::function<bool(
        const std::wstring& filePath,
        const std::wstring& searchQ,
        const std::wstring& replaceQ,
        bool matchCase,
        bool matchWord,
        bool useRegex,
        bool preserveCase,
        int targetLine)> m_onApplyOpenDocReplace;

    // Replace All Diff Preview Confirmation State (#12)
    bool m_replaceAllConfirmPending = false;
    size_t m_replaceAllPreviewFiles = 0;
    size_t m_replaceAllPreviewMatches = 0;
    std::wstring m_replaceAllPreviewSample;
    D2D1_RECT_F m_rcReplaceConfirmBtn{};
    D2D1_RECT_F m_rcReplaceCancelBtn{};

    // Explorer Document Symbol Outline State (#15)
    bool m_outlineExpanded = false;
    std::wstring m_outlineFilePath;
    std::vector<phide::editor::DocumentSymbol> m_outlineSymbols;
    size_t m_outlineScrollIdx = 0;
    std::function<void(size_t line0Based, size_t col0Based)> m_onOutlineJump;
    D2D1_RECT_F m_rcOutlineHeader{};
    D2D1_RECT_F m_rcOutlineViewport{};
    std::vector<D2D1_RECT_F> m_outlineItemRects;

    D2D1_RECT_F m_rcToggleSearchDetailsBtn{};
    D2D1_RECT_F m_rcFilesToIncludeBox{};
    D2D1_RECT_F m_rcFilesToExcludeBox{};
    D2D1_RECT_F m_rcOpenEditorsOnlyBtn{};
    D2D1_RECT_F m_rcUseExcludeSettingsBtn{};

    LucideIcons m_icons;

    std::shared_ptr<std::atomic<bool>> m_isAlive = std::make_shared<std::atomic<bool>>(true);
    std::shared_ptr<std::atomic<int>> m_activeWorkers = std::make_shared<std::atomic<int>>(0);

    Microsoft::WRL::ComPtr<ID2D1PathGeometry> m_pDrawerBgGeometry;
    float m_cachedRailW = -1.0f;
    float m_cachedHeaderH = -1.0f;
    float m_cachedDrawerW = -1.0f;
    float m_cachedClientH = -1.0f;
    bool  m_cachedSideBarOnRight = false;
    bool  m_cachedRoundBottomCorner = true;

    // --- Remote Explorer Pane State ---
    void RenderRemotePane(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float clientHeight, float currentDrawerW);
    void EnsureRemoteTextFormats(Theme& theme, const app::AppConfig& config);
    void ToggleRemoteSubdir(size_t idx);

    mutable std::recursive_mutex m_remoteMutex;
    std::vector<remote::SshHostEntry> m_remoteHosts;
    std::vector<remote::WslDistroEntry> m_remoteWslDistros;
    std::wstring m_remoteWslStatus;
    std::vector<remote::DevContainerEntry> m_remoteContainers;
    std::vector<remote::DockerImageEntry> m_dockerImages;
    std::vector<remote::DockerVolumeEntry> m_dockerVolumes;
    std::wstring m_remoteContainerStatus;
    std::atomic<bool> m_remoteIsRefreshing{false};
    bool m_remoteInitialized = false;

    remote::RemoteTargetFilter m_remoteFilter = remote::RemoteTargetFilter::All;
    bool m_remoteFilterDropdownOpen = false;
    bool m_remoteSshExpanded = true;
    bool m_remoteContainersExpanded = true;
    bool m_dockerImagesExpanded = false;
    bool m_dockerVolumesExpanded = false;
    bool m_remoteWslExpanded = true;

    enum class RemoteSessionState {
        Disconnected = 0,
        Connecting = 1,
        AuthRequired = 2,
        Connected = 3,
        Error = 4
    };

    bool m_remoteSessionActive = false;
    bool m_remoteBrowseIsContainer = false;
    RemoteSessionState m_remoteSessionState = RemoteSessionState::Disconnected;
    std::atomic<uint64_t> m_remoteSessionSeq{0};
    remote::SshHostEntry m_remoteActiveHost{};
    remote::DevContainerEntry m_remoteActiveContainer{};
    std::wstring m_remoteCurrentPath;
    std::atomic<bool> m_remoteBrowseLoading{false};
    std::wstring m_remoteBrowseError;
    std::vector<remote::RemoteFileEntry> m_remoteFiles;

    float m_remoteScrollY = 0.0f;
    float m_remoteMaxScrollY = 0.0f;
    int m_hoveredRemoteZoneIdx = -1;
    std::vector<RemoteHitZone> m_remoteHitZones;
    D2D1_RECT_F m_rcRemoteOpenPopupBtn{};
    D2D1_RECT_F m_rcRemoteFilterBtn{};
    D2D1_RECT_F m_rcRemoteFilterMenu{};
    RemoteCallbacks m_remoteCallbacks;

    enum class DrawerActionIcon {
        Check,
        CloudUpload,
        RefreshCw,
        ExternalLink
    };

    void DrawCenteredIconAndText(
        ID2D1RenderTarget* pRT,
        Theme& theme,
        const app::AppConfig& config,
        const D2D1_RECT_F& bounds,
        ID2D1Brush* pBrush,
        DrawerActionIcon icon,
        const std::wstring& text,
        IDWriteTextFormat* pFmtOverride = nullptr
    ) const;

    float m_remoteFmtScale = 0.0f;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> m_fmtRemoteHeader;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> m_fmtRemoteSection;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> m_fmtRemoteBody;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> m_fmtRemoteSmall;

    // --- Left Sidebar Run and Debug Pane State (#28) ---
    void RenderDebugPane(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float clientHeight, float currentDrawerW);
    void EnsureDebugPaneBrushes(ID2D1RenderTarget* pRT, const Theme& theme);
    enum class DebugHitKind {
        None, StartDebug, CycleConfig, OpenLaunchJson, OpenConsole,
        ActContinue, ActPause, ActStepOver, ActStepInto, ActStepOut, ActRestart, ActStop,
        SecVars, SecWatch, SecStack, SecBreakpoints,
        WatchInput, WatchAdd, WatchDel,
        StackFrame, VarExpand,
        ExcRaised, ExcUncaught, BpToggle, BpJump, BpDel
    };
    struct DebugHitZone {
        DebugHitKind kind = DebugHitKind::None;
        int intArg = -1;
        bool boolArg = false;
        std::wstring strArg;
        D2D1_RECT_F bounds{};
    };
    DebugPaneCallbacks m_debugCallbacks;
    std::vector<DebugHitZone> m_debugHitZones;
    int m_hoveredDebugZoneIdx = -1;
    size_t m_selectedLaunchConfigIdx = 0;
    bool m_dbgSecVarsOpen = true;
    bool m_dbgSecWatchOpen = true;
    bool m_dbgSecStackOpen = true;
    bool m_dbgSecBpsOpen = true;
    bool m_debugSideWatchFocused = false;
    std::wstring m_debugSideWatchInput;
    float m_debugScrollY = 0.0f;
    float m_debugMaxScrollY = 0.0f;

    ID2D1RenderTarget* m_pCachedDbgRT = nullptr;
    bool m_cachedDbgDark = true;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_pDbgCardBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_pDbgBtnBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_pDbgBtnHoverBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_pDbgAccentSubtleBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_pDbgGreenBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_pDbgRedBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_pDbgAmberBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_pDbgCyanBrush;
};

} // namespace phide::ui
