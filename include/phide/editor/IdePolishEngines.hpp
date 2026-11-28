/**
 * @file IdePolishEngines.hpp
 * @brief Deterministic C++20 engines for Phide's non-AI IDE Polish & Craftsmanship features (#1-#12).
 */

#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "phide/editor/Buffer.hpp"

namespace phide::editor {

// =============================================================================
// #2 Live Linked Editing for Paired HTML / JSX / TSX / XML / PHP Tags
// =============================================================================
struct LinkedTagPair {
    bool valid = false;
    size_t openLine = 0;
    size_t openNameCol = 0;
    size_t openNameLen = 0;
    size_t closeLine = 0;
    size_t closeNameCol = 0;
    size_t closeNameLen = 0;
    std::wstring tagName;
};

class LinkedTagEngine {
public:
    [[nodiscard]] static bool SupportsLinkedEditingExt(const std::wstring& extLower) noexcept;
    [[nodiscard]] static bool IsValidTagNameChar(wchar_t ch) noexcept;
    [[nodiscard]] static bool IsValidTagNameString(const std::wstring& s) noexcept;

    /**
     * @brief Finds the matching closing `</tag>` when cursor `(cursorLine, cursorCol)` rests inside an opening `<tag` name.
     *        Scans at most `maxScanLines` forward with zero persistent state.
     */
    [[nodiscard]] static LinkedTagPair FindLinkedPairedTag(
        const Buffer& buffer,
        const std::wstring& extLower,
        size_t cursorLine,
        size_t cursorCol,
        size_t maxScanLines = 220);

    /**
     * @brief Replaces both `<oldName` and `</oldName>` with `newTagName` inside a single atomic Undo step.
     */
    static void ApplyMirroredTagEdit(
        Buffer& buffer,
        const LinkedTagPair& pair,
        const std::wstring& newTagName,
        size_t newCursorOffsetInName);
};

// =============================================================================
// #3 Ctrl+Click Document Links & Rich Inline Asset / Path Hover Cards
// =============================================================================
struct DetectedDocumentLink {
    bool valid = false;
    size_t line = 0;
    size_t startCol = 0; ///< Inclusive start of clickable target inside quotes/parens
    size_t endCol = 0;   ///< Exclusive end of clickable target
    std::wstring rawTarget;
    bool isHttpUrl = false;
};

struct ResolvedDocumentLink {
    bool isHttpUrl = false;
    bool existsOnDisk = false;
    bool isImageOrSvg = false;
    std::wstring resolvedPath;        ///< Existing full path on disk (or HTTP URL)
    std::wstring candidateCreatePath; ///< Full path to create if relative file does not exist yet
    std::wstring displayRelPath;
};

struct ImageAssetPreviewMeta {
    bool valid = false;
    bool isSvg = false;
    uint32_t width = 0;
    uint32_t height = 0;
    uint64_t byteSize = 0;
    std::wstring aspectLabel;   ///< e.g. "16:9" or "1:1"
    std::wstring sizeLabel;     ///< e.g. "24.8 KB"
    std::wstring fullPath;
};

class DocumentLinkAndAssetEngine {
public:
    [[nodiscard]] static DetectedDocumentLink DetectLinkAt(
        const Buffer& buffer,
        size_t line,
        size_t col);

    [[nodiscard]] static ResolvedDocumentLink ResolveTarget(
        const std::wstring& rawTarget,
        const std::wstring& currentFilePath,
        const std::wstring& workspaceRoot);

    [[nodiscard]] static ImageAssetPreviewMeta InspectImageOrSvgFile(
        const std::wstring& fullPath);
};

// =============================================================================
// #4 Clipboard Ring & Masked Paste History Popover (Ctrl+Alt+V)
// =============================================================================
struct ClipboardRingEntry {
    std::wstring text;
    std::wstring sourceFileName;
    size_t lineCount = 1;
    std::wstring timestampLabel;
    bool isPinned = false;
    bool isSensitive = false;
};

class ClipboardRingEngine {
public:
    static constexpr size_t kMaxEntries = 20;
    static constexpr size_t kMaxEntryChars = 16384; // 32 KB UTF-16

    void RecordCopy(const std::wstring& text, const std::wstring& sourceFilePath);
    void TogglePin(size_t index);
    void RemoveAt(size_t index);
    void ClearUnpinned();

    [[nodiscard]] const std::vector<ClipboardRingEntry>& GetEntries() const noexcept { return m_entries; }
    [[nodiscard]] std::vector<size_t> FilterIndices(const std::wstring& query) const;
    [[nodiscard]] static std::wstring BuildDisplayPreview(const ClipboardRingEntry& entry, bool privacyMaskEnabled);
    [[nodiscard]] static bool LooksSensitiveText(const std::wstring& text, const std::wstring& sourceFilePath);

private:
    std::vector<ClipboardRingEntry> m_entries;
};

// =============================================================================
// #5 Smart Tab Disambiguation & Framework Route Jumper
// =============================================================================
struct DiscoveredWebRoute {
    std::wstring method;      ///< "PAGE", "GET", "POST", "PUT", "DELETE", "PATCH", "ANY"
    std::wstring urlPath;     ///< e.g. "/faculty/dashboard" or "/api/auth/login"
    std::wstring filePath;
    std::wstring displayFile;
    size_t line0 = 0;
    std::wstring framework;   ///< "Next.js", "FastAPI", "Flask", "Express", "Laravel", "PHP"
    bool isApiRoute = false;
};

class TabAndRoutePolishEngine {
public:
    /**
     * @brief Computes minimal parent-directory suffixes (`"faculty/login"`) ONLY for indices whose
     *        filename appears 2+ times in `filePathsAndNames` (empty string when unique).
     */
    [[nodiscard]] static std::vector<std::wstring> ComputeTabDisambiguations(
        const std::vector<std::pair<std::wstring, std::wstring>>& filePathsAndNames,
        const std::wstring& workspaceRoot = L"");

    /**
     * @brief Discovers web pages and API routes across Next.js App/Pages Router, FastAPI/Flask, Express, and PHP/Laravel.
     */
    [[nodiscard]] static std::vector<DiscoveredWebRoute> DiscoverWorkspaceRoutes(
        const std::wstring& workspaceRoot);
};

// =============================================================================
// #6 package.json / composer.json / pyproject.toml Inline Script Lenses & Badges
// =============================================================================
struct ManifestScriptEntry {
    size_t line0 = 0;
    std::wstring name;
    std::wstring command;
    std::wstring runCommandLine; ///< Full shell command e.g. `npm run dev` or `composer test`
};

struct ManifestDependencyBadge {
    size_t line0 = 0;
    std::wstring packageName;
    std::wstring declaredRange;
    std::wstring installedVersion; ///< Empty if missing on disk
    bool isInstalled = false;
};

struct ManifestAnalysisResult {
    bool isSupportedManifest = false;
    std::wstring installCommandLine; ///< e.g. `npm install` or `composer install`
    std::vector<ManifestScriptEntry> scripts;
    std::vector<ManifestDependencyBadge> dependencies;
};

class ManifestLensEngine {
public:
    [[nodiscard]] static bool IsManifestFileName(const std::wstring& filePath);
    [[nodiscard]] static ManifestAnalysisResult AnalyzeManifest(
        const std::wstring& filePath,
        const std::wstring& workspaceRoot,
        const Buffer& buffer);
};

// =============================================================================
// #7 Dev-Server Pill Popover: Port Inspector, LAN URL & Vector QR Code
// =============================================================================
struct QrCodeMatrix {
    int size = 0; ///< Module dimension (21, 25, 29, 33)
    std::vector<uint8_t> modules; ///< Row-major `size * size` (1 = dark, 0 = light)
    [[nodiscard]] bool Get(int x, int y) const noexcept {
        return (x >= 0 && y >= 0 && x < size && y < size) ? (modules[static_cast<size_t>(y * size + x)] != 0) : false;
    }
};

class DevServerQrAndPortEngine {
public:
    /** @brief Encodes `text` (up to 78 UTF-8 bytes) into a standard ISO/IEC 18004 QR Code (ECC Level L). */
    [[nodiscard]] static QrCodeMatrix EncodeQrCode(const std::string& text);

    /** @brief Resolves the machine's active private LAN IPv4 address (e.g. `192.168.1.42`), or `127.0.0.1` fallback. */
    [[nodiscard]] static std::wstring DetectLocalLanIpv4();

    /** @brief Builds `http://<lanIp>:<port><path>` from a localhost URL or port. */
    [[nodiscard]] static std::wstring BuildLanUrl(uint16_t port, const std::wstring& localUrl = L"");

    /** @brief Finds the PID currently listening on TCP `port` (0 if none). */
    [[nodiscard]] static uint32_t FindListeningPidOnPort(uint16_t port);

    /** @brief Terminates a stuck non-system listener holding TCP `port`. Returns true if freed. */
    [[nodiscard]] static bool FreeListeningPort(uint16_t port);
};

// =============================================================================
// #9 Multi-File Search & Replace Staging Preview + Atomic Workspace Undo
// =============================================================================
struct StagedReplaceMatch {
    size_t line0 = 0;
    size_t col0 = 0;
    size_t matchLen = 0;
    std::wstring lineText;
    std::wstring expandedReplacement;
    std::wstring previewAfterLine;
    bool enabled = true;
};

struct StagedReplaceFile {
    std::wstring filePath;
    std::wstring displayPath;
    bool enabled = true;
    std::vector<StagedReplaceMatch> matches;
};

struct WorkspaceReplaceUndoSnapshot {
    std::wstring filePath;
    std::wstring originalText;
    bool wasOpenInTab = false;
};

struct WorkspaceReplaceUndoBatch {
    std::wstring summaryLabel;
    std::vector<WorkspaceReplaceUndoSnapshot> files;
    [[nodiscard]] bool Empty() const noexcept { return files.empty(); }
};

class MultiFileReplaceStagingEngine {
public:
    [[nodiscard]] static std::vector<StagedReplaceFile> BuildPreview(
        const std::wstring& workspaceRoot,
        const std::unordered_map<std::wstring, std::wstring>& openBufferTextsByNormPath,
        const std::wstring& searchQuery,
        const std::wstring& replaceQuery,
        bool matchCase,
        bool wholeWord,
        bool useRegex);

    /**
     * @brief Applies all `enabled` file/match replacements, returning updated file contents mapped by full path
     *        and populating `outUndoBatch` with exact pre-replacement contents for 1-click workspace undo.
     */
    [[nodiscard]] static std::unordered_map<std::wstring, std::wstring> ComputeAppliedFileTexts(
        const std::vector<StagedReplaceFile>& stagedFiles,
        const std::unordered_map<std::wstring, std::wstring>& openBufferTextsByNormPath,
        WorkspaceReplaceUndoBatch& outUndoBatch);
};

// =============================================================================
// #10 Smart Shift+Drag Imports & Cross-Tab Auto-Import Carry-Over on Paste
// =============================================================================
struct ExtractedImportSymbol {
    std::wstring localName;     ///< Symbol used in code e.g. `FormEvent` or `authenticateFaculty`
    std::wstring importedName;  ///< Exported name (or `default` / `*`)
    std::wstring moduleSpec;    ///< Raw module specifier e.g. `./lib/auth` or `react`
    bool isDefault = false;
    bool isNamespace = false;
    bool isTypeOnly = false;
};

struct MissingPasteImportSuggestion {
    std::vector<std::wstring> symbolNames;
    std::vector<std::wstring> importLinesToInsert;
    size_t insertAtLine0 = 0;
};

class PasteImportCarryOverEngine {
public:
    [[nodiscard]] static std::vector<ExtractedImportSymbol> ExtractFileImports(
        const std::wstring& filePath,
        const Buffer& buffer);

    [[nodiscard]] static MissingPasteImportSuggestion AnalyzePastedCode(
        const std::wstring& pastedText,
        const std::wstring& sourceFilePath,
        const std::vector<ExtractedImportSymbol>& sourceImports,
        const std::wstring& targetFilePath,
        const Buffer& targetBuffer);

    [[nodiscard]] static std::wstring BuildShiftDropSnippet(
        const std::wstring& targetFilePath,
        const std::wstring& droppedFilePath,
        const Buffer& targetBuffer,
        size_t dropLine,
        size_t dropCol);
};

// =============================================================================
// #11 Selection-Scoped Local History Scrubber ("Time Travel for One Function")
// =============================================================================
struct SelectionHistoryEntry {
    std::wstring label;         ///< e.g. "Saved 14:22:08" or "Git a1b2c3d · Fix auth"
    std::wstring sourceKind;    ///< "Local Save" | "Git Commit" | "Current"
    size_t startLine0 = 0;
    size_t endLine0 = 0;
    int addedLines = 0;
    int removedLines = 0;
    std::vector<std::wstring> sliceLines;
};

class SelectionHistoryEngine {
public:
    [[nodiscard]] static std::vector<SelectionHistoryEntry> CollectSelectionHistory(
        const std::wstring& workspaceRoot,
        const std::wstring& filePath,
        const Buffer& currentBuffer,
        size_t selStartLine0,
        size_t selEndLine0,
        const std::wstring& customTimelineRoot = L"");

    static void RestoreSelectionSlice(
        Buffer& buffer,
        size_t selStartLine0,
        size_t selEndLine0,
        const std::vector<std::wstring>& replacementLines);
};

// =============================================================================
// #12 Persistent Git-Safe Workspace Scratchpads & Named Layout Presets
// =============================================================================
enum class WorkbenchLayoutPreset : int {
    CodeFocus = 0,     ///< Maximize editor (hide sidebar & bottom dock)
    FullStackSplit = 1,///< Explorer + Editor + Bottom Terminal/Problems
    ReviewDiff = 2,    ///< 2-column 50/50 editor split + compact sidebar
    CustomWorkspace = 3///< Per-workspace saved ratios in `.phide/layout_preset.json`
};

struct SavedLayoutMetrics {
    bool valid = false;
    bool drawerOpen = true;
    int drawerWidth = 250;
    bool bottomOpen = false;
    float bottomHeight = 220.0f;
    int splitGroupCount = 1;
};

class ScratchpadAndLayoutEngine {
public:
    [[nodiscard]] static std::wstring EnsureScratchpadDirectory(const std::wstring& workspaceRoot);
    [[nodiscard]] static std::wstring CreateNextScratchpadFile(
        const std::wstring& workspaceRoot,
        const std::wstring& ext = L".tsx");
    [[nodiscard]] static bool IsScratchpadPath(const std::wstring& filePath);
    [[nodiscard]] static std::wstring SwitchScratchpadExtension(
        const std::wstring& scratchFilePath,
        const std::wstring& newExt);

    static bool SaveCustomWorkspaceLayout(const std::wstring& workspaceRoot, const SavedLayoutMetrics& metrics);
    [[nodiscard]] static SavedLayoutMetrics LoadCustomWorkspaceLayout(const std::wstring& workspaceRoot);
};

} // namespace phide::editor
