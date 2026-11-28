/**
 * @file WindowPolishFeatures.cpp
 * @brief Native Direct2D / Win32 UI overlays, keyboard handlers, and workbench actions for
 *        Phide's 12 non-AI Craftsmanship & Polish features (#1–#12).
 */

#include "phide/app/Window.hpp"
#include "phide/app/LocalTimeline.hpp"
#include <algorithm>
#include <fstream>
#include <sstream>

namespace phide::app {

namespace {

[[nodiscard]] bool InRectF(POINT pt, const D2D1_RECT_F& rc) noexcept {
    return rc.right > rc.left && rc.bottom > rc.top &&
           static_cast<float>(pt.x) >= rc.left && static_cast<float>(pt.x) <= rc.right &&
           static_cast<float>(pt.y) >= rc.top && static_cast<float>(pt.y) <= rc.bottom;
}

[[nodiscard]] std::string WideToUtf8Local(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

[[nodiscard]] std::wstring NormalizePathKeyLocal(std::wstring p) {
    for (auto& c : p) {
        if (c == L'/') c = L'\\';
        c = static_cast<wchar_t>(towlower(c));
    }
    return p;
}

void DrawClippedSingleLine(ID2D1RenderTarget* pRT, IDWriteFactory* pDWrite, IDWriteTextFormat* fmt, const std::wstring& txt,
                           const D2D1_RECT_F& rc, ID2D1Brush* brush, bool alignCenter = false) {
    if (!pRT || !fmt || !brush || txt.empty() || rc.right <= rc.left || rc.bottom <= rc.top) return;
    const float w = (std::max)(1.0f, rc.right - rc.left);
    const float h = (std::max)(1.0f, rc.bottom - rc.top);
    if (pDWrite) {
        Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
        if (SUCCEEDED(pDWrite->CreateTextLayout(
                txt.c_str(), static_cast<UINT32>(txt.length()), fmt, w, h, &layout)) && layout) {
            layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            layout->SetTextAlignment(alignCenter ? DWRITE_TEXT_ALIGNMENT_CENTER : DWRITE_TEXT_ALIGNMENT_LEADING);
            layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            DWRITE_TRIMMING trim{ DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
            Microsoft::WRL::ComPtr<IDWriteInlineObject> ell;
            if (SUCCEEDED(pDWrite->CreateEllipsisTrimmingSign(fmt, &ell))) {
                layout->SetTrimming(&trim, ell.Get());
            }
            pRT->PushAxisAlignedClip(rc, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            pRT->DrawTextLayout(D2D1::Point2F(rc.left, rc.top), layout.Get(), brush);
            pRT->PopAxisAlignedClip();
            return;
        }
    }
    pRT->PushAxisAlignedClip(rc, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    pRT->DrawText(txt.c_str(), static_cast<UINT32>(txt.length()), fmt, rc, brush);
    pRT->PopAxisAlignedClip();
}

void DrawVectorCloseCross(ID2D1RenderTarget* pRT, const D2D1_RECT_F& rc, ID2D1Brush* brush, float arm) {
    if (!pRT || !brush) return;
    float cx = (rc.left + rc.right) * 0.5f;
    float cy = (rc.top + rc.bottom) * 0.5f;
    pRT->DrawLine(D2D1::Point2F(cx - arm, cy - arm), D2D1::Point2F(cx + arm, cy + arm), brush, 1.5f);
    pRT->DrawLine(D2D1::Point2F(cx + arm, cy - arm), D2D1::Point2F(cx - arm, cy + arm), brush, 1.5f);
}

} // namespace

void Window::CopyTextToSystemClipboard(const std::wstring& text, const std::wstring& sourceFilePath) {
    if (text.empty()) return;
    std::wstring winClip;
    winClip.reserve(text.size() + 16);
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == L'\n' && (i == 0 || text[i - 1] != L'\r')) {
            winClip += L"\r\n";
        } else {
            winClip += text[i];
        }
    }
    m_clipboardRing.RecordCopy(winClip, sourceFilePath);
    if (m_hwnd && OpenClipboard(m_hwnd)) {
        EmptyClipboard();
        size_t bytes = (winClip.length() + 1) * sizeof(wchar_t);
        HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes);
        if (hMem) {
            void* pMem = GlobalLock(hMem);
            if (pMem) {
                memcpy(pMem, winClip.c_str(), bytes);
                GlobalUnlock(hMem);
                SetClipboardData(CF_UNICODETEXT, hMem);
            }
        }
        CloseClipboard();
    }
}

// ============================================================================
// #4. Clipboard Ring & Masked Paste History Popover (Ctrl+Alt+V)
// ============================================================================

void Window::OpenClipboardRingPopover() {
    if (m_hwnd && OpenClipboard(m_hwnd)) {
        HANDLE hData = GetClipboardData(CF_UNICODETEXT);
        if (hData) {
            if (const wchar_t* pText = static_cast<const wchar_t*>(GlobalLock(hData))) {
                std::wstring osClip(pText);
                GlobalUnlock(hData);
                if (!osClip.empty() && osClip.size() <= editor::ClipboardRingEngine::kMaxEntryChars) {
                    m_clipboardRing.RecordCopy(osClip, L"");
                }
            }
        }
        CloseClipboard();
    }
    m_clipboardRingFilter.clear();
    m_clipboardRingSelectedIdx = 0;
    m_showClipboardRingPopover = true;
    m_showDevServerPopover = false;
    m_showCreateLinkFilePrompt = false;
    if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
}

void Window::PasteClipboardRingEntry(size_t ringIdx) {
    const auto& entries = m_clipboardRing.GetEntries();
    if (ringIdx >= entries.size()) return;
    std::wstring text = entries[ringIdx].text;
    m_showClipboardRingPopover = false;

    auto* pDoc = GetActiveDoc();
    if (pDoc && !pDoc->isSpecialView && !pDoc->buffer.IsMemoryMappedReadOnly() &&
        !(pDoc->isDiffView && (pDoc->diffActivePane == 0 || pDoc->isDiffRightReadOnly))) {
        pDoc->MultiCursorPaste(text);
        EnsureCursorVisible();
        MarkDocumentModified(pDoc);
        if (pDoc->isDiffView) ComputeDiffHunks(*pDoc);
    }
    if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
}

// ============================================================================
// #9. Multi-File Search & Replace Staging Preview + Atomic Workspace Undo
// ============================================================================

void Window::OpenMultiFileReplacePreview() {
    const std::wstring searchQ = m_drawer.GetSearchQuery();
    if (searchQ.empty()) {
        DoShowReplace();
        return;
    }
    const std::wstring replaceQ = m_drawer.GetReplaceQuery();
    const std::wstring wsRoot = m_drawer.HasOpenFolder()
        ? m_drawer.GetOpenFolderPath()
        : m_workspace.GetRootPath().wstring();

    std::unordered_map<std::wstring, std::wstring> openBuffers;
    for (const auto& grp : m_editorGroups) {
        for (const auto& doc : grp.docs) {
            if (!doc.isSpecialView && !doc.isUnsupportedBinary && !doc.filePath.empty()) {
                openBuffers[NormalizePathKeyLocal(doc.filePath)] = doc.buffer.GetText();
            }
        }
    }

    m_replacePreviewFiles = editor::MultiFileReplaceStagingEngine::BuildPreview(
        wsRoot,
        openBuffers,
        searchQ,
        replaceQ,
        m_drawer.GetMatchCase(),
        m_drawer.GetMatchWholeWord(),
        m_drawer.GetUseRegex());

    m_replacePreviewSelectedFileIdx = 0;
    m_replacePreviewLeftScrollY = 0.0f;
    m_replacePreviewRightScrollY = 0.0f;
    m_showReplacePreviewModal = true;
    if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
}

void Window::ApplyStagedMultiFileReplace() {
    if (!m_showReplacePreviewModal || m_replacePreviewFiles.empty()) {
        m_showReplacePreviewModal = false;
        return;
    }

    std::unordered_map<std::wstring, std::wstring> openBuffers;
    for (const auto& grp : m_editorGroups) {
        for (const auto& doc : grp.docs) {
            if (!doc.isSpecialView && !doc.isUnsupportedBinary && !doc.filePath.empty()) {
                openBuffers[NormalizePathKeyLocal(doc.filePath)] = doc.buffer.GetText();
            }
        }
    }

    editor::WorkspaceReplaceUndoBatch undoBatch;
    auto applied = editor::MultiFileReplaceStagingEngine::ComputeAppliedFileTexts(
        m_replacePreviewFiles, openBuffers, undoBatch);
    if (applied.empty()) {
        m_showReplacePreviewModal = false;
        if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
        return;
    }

    const std::wstring wsRoot = m_drawer.HasOpenFolder()
        ? m_drawer.GetOpenFolderPath()
        : m_workspace.GetRootPath().wstring();

    for (const auto& [targetPath, newText] : applied) {
        const std::wstring normTarget = NormalizePathKeyLocal(targetPath);
        bool updatedOpenDoc = false;
        for (auto& grp : m_editorGroups) {
            for (auto& doc : grp.docs) {
                if (!doc.isSpecialView && !doc.filePath.empty() &&
                    NormalizePathKeyLocal(doc.filePath) == normTarget) {
                    doc.buffer.PushUndo();
                    doc.buffer.SetText(newText);
                    doc.buffer.SaveToFile(doc.filePath);
                    doc.isDirty = false;
                    OnDocumentDiskSaved(doc);
                    RebuildDocumentDiagnostics(doc);
                    if (doc.isDiffView) ComputeDiffHunks(doc);
                    updatedOpenDoc = true;
                }
            }
        }
        if (!updatedOpenDoc) {
            std::string utf8 = WideToUtf8Local(newText);
            if (!wsRoot.empty()) {
                LocalTimeline::CaptureSnapshot(wsRoot, targetPath, utf8);
            }
            editor::Buffer tmpBuf;
            tmpBuf.SetText(newText);
            tmpBuf.SaveToFile(targetPath);
        }
    }

    m_lastWorkspaceReplaceUndo = std::move(undoBatch);
    m_drawer.SetHasWorkspaceReplaceUndo(!m_lastWorkspaceReplaceUndo.Empty());
    m_showReplacePreviewModal = false;
    m_drawer.SetSearchQuery(m_drawer.GetSearchQuery(), true);
    m_drawer.RefreshGitStatusOnly(true);
    RefreshWorkspaceCommentAnnotsAsync();
    if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
}

void Window::UndoLastWorkspaceReplace() {
    if (m_lastWorkspaceReplaceUndo.Empty()) {
        return;
    }

    for (const auto& snap : m_lastWorkspaceReplaceUndo.files) {
        const std::wstring normTarget = NormalizePathKeyLocal(snap.filePath);
        bool restoredOpenDoc = false;
        for (auto& grp : m_editorGroups) {
            for (auto& doc : grp.docs) {
                if (!doc.isSpecialView && !doc.filePath.empty() &&
                    NormalizePathKeyLocal(doc.filePath) == normTarget) {
                    doc.buffer.PushUndo();
                    doc.buffer.SetText(snap.originalText);
                    doc.buffer.SaveToFile(doc.filePath);
                    doc.isDirty = false;
                    OnDocumentDiskSaved(doc);
                    RebuildDocumentDiagnostics(doc);
                    if (doc.isDiffView) ComputeDiffHunks(doc);
                    restoredOpenDoc = true;
                }
            }
        }
        if (!restoredOpenDoc) {
            editor::Buffer tmpBuf;
            tmpBuf.SetText(snap.originalText);
            tmpBuf.SaveToFile(snap.filePath);
        }
    }

    m_lastWorkspaceReplaceUndo = {};
    m_drawer.SetHasWorkspaceReplaceUndo(false);
    if (!m_drawer.GetSearchQuery().empty()) {
        m_drawer.SetSearchQuery(m_drawer.GetSearchQuery(), true);
    }
    m_drawer.RefreshGitStatusOnly(true);
    RefreshWorkspaceCommentAnnotsAsync();
    if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
}

// ============================================================================
// #10. Cross-Tab Paste Import Carry-Over Toast
// ============================================================================

void Window::AcceptPendingPasteImportSuggestion() {
    if (!m_showPasteImportToast || m_pendingPasteImportSuggestion.importLinesToInsert.empty()) {
        m_showPasteImportToast = false;
        return;
    }
    auto* pDoc = GetActiveDoc();
    if (pDoc && !pDoc->isSpecialView && !pDoc->isDiffView && !pDoc->buffer.IsMemoryMappedReadOnly()) {
        const size_t insertLine = (std::min)(m_pendingPasteImportSuggestion.insertAtLine0, pDoc->buffer.GetLineCount());
        const size_t addedCount = m_pendingPasteImportSuggestion.importLinesToInsert.size();
        auto cur = pDoc->buffer.GetCursor();
        pDoc->buffer.PushUndo();
        pDoc->buffer.ReplaceLineSlice(insertLine, 0, m_pendingPasteImportSuggestion.importLinesToInsert);
        if (cur.line >= insertLine) {
            pDoc->buffer.SetCursor(cur.line + addedCount, cur.col);
        }
        MarkDocumentModified(pDoc);
    }
    m_showPasteImportToast = false;
    m_pendingPasteImportSuggestion = {};
    if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
}

// ============================================================================
// #11. Selection-Scoped Local History Scrubber
// ============================================================================

void Window::OpenSelectionHistoryScrubber() {
    auto* pDoc = GetActiveDoc();
    if (!pDoc || pDoc->isSpecialView || pDoc->filePath.empty() || pDoc->buffer.GetLineCount() == 0) return;

    size_t sLine = 0, sCol = 0, eLine = 0, eCol = 0;
    if (pDoc->HasSelection()) {
        pDoc->GetSelectionRange(sLine, sCol, eLine, eCol);
        if (eCol == 0 && eLine > sLine) --eLine;
    } else {
        size_t curL = pDoc->buffer.GetCursor().line;
        sLine = (curL > 6) ? (curL - 6) : 0;
        eLine = (std::min)(pDoc->buffer.GetLineCount() - 1, curL + 6);
    }

    const std::wstring wsRoot = m_drawer.HasOpenFolder()
        ? m_drawer.GetOpenFolderPath()
        : m_workspace.GetRootPath().wstring();

    m_selHistoryFilePath = pDoc->filePath;
    m_selHistoryStartLine0 = sLine;
    m_selHistoryEndLine0 = eLine;
    m_selHistoryEntries = editor::SelectionHistoryEngine::CollectSelectionHistory(
        wsRoot, pDoc->filePath, pDoc->buffer, sLine, eLine);
    m_selHistorySelectedIdx = (m_selHistoryEntries.size() >= 2) ? (m_selHistoryEntries.size() - 2) : 0;
    m_isDraggingSelHistoryScrubber = false;
    m_showSelectionHistoryModal = true;
    if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
}

void Window::RestoreSelectedHistorySlice() {
    if (!m_showSelectionHistoryModal || m_selHistorySelectedIdx >= m_selHistoryEntries.size()) return;
    auto* pDoc = GetActiveDoc();
    if (pDoc && !pDoc->isSpecialView && !pDoc->buffer.IsMemoryMappedReadOnly() &&
        NormalizePathKeyLocal(pDoc->filePath) == NormalizePathKeyLocal(m_selHistoryFilePath)) {
        const auto& chosen = m_selHistoryEntries[m_selHistorySelectedIdx];
        editor::SelectionHistoryEngine::RestoreSelectionSlice(
            pDoc->buffer, m_selHistoryStartLine0, m_selHistoryEndLine0, chosen.sliceLines);
        pDoc->ClearSelection();
        MarkDocumentModified(pDoc);
        EnsureCursorVisible();
    }
    m_showSelectionHistoryModal = false;
    if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
}

// ============================================================================
// #12. Git-Safe Workspace Scratchpads & Named Workbench Layout Presets
// ============================================================================

void Window::CreateAndOpenWorkspaceScratchpad() {
    std::wstring wsRoot = m_drawer.HasOpenFolder()
        ? m_drawer.GetOpenFolderPath()
        : m_workspace.GetRootPath().wstring();
    if (wsRoot.empty()) {
        wchar_t tempBuf[MAX_PATH] = {};
        if (GetTempPathW(MAX_PATH, tempBuf) > 0) {
            wsRoot = (std::filesystem::path(tempBuf) / L"phide_scratch_ws").wstring();
        }
    }

    std::wstring ext = L".tsx";
    if (const auto* pDoc = GetActiveDoc(); pDoc && !pDoc->isSpecialView && !pDoc->fileName.empty()) {
        std::wstring activeExt = std::filesystem::path(pDoc->fileName).extension().wstring();
        if (!activeExt.empty()) ext = activeExt;
    }

    std::wstring created = editor::ScratchpadAndLayoutEngine::CreateNextScratchpadFile(wsRoot, ext);
    if (!created.empty()) {
        OpenFileDocument(created, false);
        if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
    }
}

void Window::CycleActiveScratchpadLanguage() {
    auto* pDoc = GetActiveDoc();
    if (!pDoc || pDoc->isSpecialView || pDoc->filePath.empty()) return;
    if (!editor::ScratchpadAndLayoutEngine::IsScratchpadPath(pDoc->filePath)) {
        CreateAndOpenWorkspaceScratchpad();
        return;
    }

    static const wchar_t* kLangCycle[] = {
        L".ts", L".tsx", L".js", L".py", L".php", L".sql", L".json", L".md", L".css", L".html"
    };
    std::wstring curExt = std::filesystem::path(pDoc->filePath).extension().wstring();
    for (auto& c : curExt) c = static_cast<wchar_t>(towlower(c));

    size_t nextIdx = 0;
    for (size_t i = 0; i < std::size(kLangCycle); ++i) {
        if (curExt == kLangCycle[i]) {
            nextIdx = (i + 1) % std::size(kLangCycle);
            break;
        }
    }

    pDoc->buffer.SaveToFile(pDoc->filePath);
    std::wstring newPath = editor::ScratchpadAndLayoutEngine::SwitchScratchpadExtension(pDoc->filePath, kLangCycle[nextIdx]);
    if (!newPath.empty()) {
        pDoc->filePath = newPath;
        pDoc->fileName = std::filesystem::path(newPath).filename().wstring();
        RebuildDocumentDiagnostics(*pDoc);
        SaveSessionState();
        if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
    }
}

void Window::ApplyWorkbenchLayoutPreset(editor::WorkbenchLayoutPreset preset) {
    const std::wstring wsRoot = m_drawer.HasOpenFolder()
        ? m_drawer.GetOpenFolderPath()
        : m_workspace.GetRootPath().wstring();

    bool drawerOpen = false;
    int railTab = 0;
    int drawerW = m_config.drawerWidth;
    bool bottomOpen = false;
    float bottomH = 260.0f;
    int splitCols = 1;
    bool showMinimap = false;

    if (preset == editor::WorkbenchLayoutPreset::CodeFocus) {
        drawerOpen = false;
        bottomOpen = false;
        splitCols = 1;
        showMinimap = false;
    } else if (preset == editor::WorkbenchLayoutPreset::FullStackSplit) {
        drawerOpen = true;
        railTab = 0;
        bottomOpen = true;
        bottomH = 260.0f;
        splitCols = 2;
        showMinimap = true;
    } else if (preset == editor::WorkbenchLayoutPreset::ReviewDiff) {
        drawerOpen = true;
        railTab = 2;
        drawerW = 240;
        bottomOpen = false;
        splitCols = 2;
        showMinimap = false;
    } else {
        auto saved = editor::ScratchpadAndLayoutEngine::LoadCustomWorkspaceLayout(wsRoot);
        if (!saved.valid) return;
        drawerOpen = saved.drawerOpen;
        drawerW = saved.drawerWidth;
        bottomOpen = saved.bottomOpen;
        bottomH = saved.bottomHeight;
        splitCols = saved.splitGroupCount;
        showMinimap = m_config.showMinimap;
    }

    m_config.zenMode = false;
    m_config.showMinimap = showMinimap;
    m_config.isDrawerOpen = drawerOpen;
    m_config.drawerWidth = drawerW;
    m_config.activeRailTab = railTab;
    m_targetDrawerProgress = drawerOpen ? 1.0f : 0.0f;
    m_drawerAnimProgress = m_targetDrawerProgress;
    m_isDrawerAnimating = false;

    if (railTab == 2 && drawerOpen) {
        m_drawer.OpenSourceControl();
    }

    if (splitCols >= 2) {
        SetEditorSplitLayout(splitCols >= 3
            ? editor::EditorSplitLayout::ThreeColumns
            : editor::EditorSplitLayout::TwoColumns);
    } else {
        SetEditorSplitLayout(editor::EditorSplitLayout::Single);
    }

    if (bottomOpen) {
        m_terminal.SetDockPosition(0);
        m_terminal.SetHeight(m_config.ScaleF(bottomH));
        if (!m_terminal.IsOpen()) {
            m_terminal.Open(wsRoot);
        }
        m_terminalAnimProgress = 1.0f;
        m_targetTerminalProgress = 1.0f;
        m_isTerminalAnimating = false;
    } else if (m_terminal.IsOpen()) {
        m_terminal.Close();
        m_terminalAnimProgress = 0.0f;
        m_targetTerminalProgress = 0.0f;
        m_isTerminalAnimating = false;
        m_isTerminalFocused = false;
    }

    UpdateEditorGroupBounds();
    SaveSessionState();
    if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
}

void Window::SaveCurrentLayoutAsWorkspacePreset() {
    const std::wstring wsRoot = m_drawer.HasOpenFolder()
        ? m_drawer.GetOpenFolderPath()
        : m_workspace.GetRootPath().wstring();
    if (wsRoot.empty()) return;

    editor::SavedLayoutMetrics m;
    m.valid = true;
    m.drawerOpen = m_config.isDrawerOpen;
    m.drawerWidth = m_config.drawerWidth;
    m.bottomOpen = m_terminal.IsOpen();
    m.bottomHeight = m_terminal.GetHeight() / (std::max)(0.5f, m_config.dpiScale);
    m.splitGroupCount = static_cast<int>((std::min<size_t>)(3, (std::max<size_t>)(1, m_editorGroups.size())));

    (void)editor::ScratchpadAndLayoutEngine::SaveCustomWorkspaceLayout(wsRoot, m);
}

// ============================================================================
// Direct2D Polish Overlays & Input Dispatchers
// ============================================================================

bool Window::IsAnyPolishModalOrPopoverOpen() const noexcept {
    return m_showClipboardRingPopover ||
           m_showDevServerPopover ||
           m_showReplacePreviewModal ||
           m_showSelectionHistoryModal ||
           m_showCreateLinkFilePrompt;
}

void Window::RenderIdePolishOverlays(ID2D1RenderTarget* pRT, float clientW, float clientH) {
    if (!pRT) return;

    if (m_showPasteImportToast && GetTickCount64() > m_pasteImportToastExpireTick) {
        m_showPasteImportToast = false;
    }

    IDWriteTextFormat* fmtBody = m_theme.fontBody ? m_theme.fontBody.Get() : m_theme.fontCode.Get();
    IDWriteTextFormat* fmtSmall = m_theme.fontHint ? m_theme.fontHint.Get() : fmtBody;
    IDWriteTextFormat* fmtCode = m_theme.fontCode ? m_theme.fontCode.Get() : fmtBody;
    if (!fmtBody) return;

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> dimBrush, cardBg, cardBorder, accentBrush, rowHover, greenTint, redTint, whiteBrush, darkBrush;
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.46f), &dimBrush);
    pRT->CreateSolidColorBrush(
        m_theme.IsDarkMode() ? D2D1::ColorF(0.10f, 0.11f, 0.14f, 0.98f) : D2D1::ColorF(0.97f, 0.98f, 0.99f, 0.98f),
        &cardBg);
    pRT->CreateSolidColorBrush(
        m_theme.IsDarkMode() ? D2D1::ColorF(0.24f, 0.27f, 0.34f, 0.95f) : D2D1::ColorF(0.78f, 0.81f, 0.86f, 0.95f),
        &cardBorder);
    pRT->CreateSolidColorBrush(
        m_theme.brushBrandAccent ? m_theme.brushBrandAccent->GetColor() : D2D1::ColorF(0.22f, 0.56f, 0.98f, 1.0f),
        &accentBrush);
    pRT->CreateSolidColorBrush(
        m_theme.IsDarkMode() ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.08f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.06f),
        &rowHover);
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.16f, 0.78f, 0.42f, 0.18f), &greenTint);
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.92f, 0.26f, 0.26f, 0.18f), &redTint);
    pRT->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), &whiteBrush);
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.06f, 0.07f, 0.09f, 1.0f), &darkBrush);

    ID2D1Brush* txtPri = m_theme.brushTextPrimary ? m_theme.brushTextPrimary.Get() : whiteBrush.Get();
    ID2D1Brush* txtSec = m_theme.brushTextSecondary ? m_theme.brushTextSecondary.Get() : txtPri;
    ID2D1Brush* txtMut = m_theme.brushTextMuted ? m_theme.brushTextMuted.Get() : txtSec;

    // 1. Cross-Tab Paste Import Carry-Over Toast (#10)
    if (m_showPasteImportToast && !m_pendingPasteImportSuggestion.importLinesToInsert.empty()) {
        std::wstring label = L"Import ";
        for (size_t i = 0; i < m_pendingPasteImportSuggestion.symbolNames.size(); ++i) {
            if (i > 0) label += L", ";
            label += m_pendingPasteImportSuggestion.symbolNames[i];
        }
        label += L"?";

        const float pillW = (std::min)(clientW - m_config.ScaleF(40.0f), m_config.ScaleF(430.0f));
        const float pillH = m_config.ScaleF(36.0f);
        const float pillX = (std::max)(m_config.ScaleF(20.0f), clientW - pillW - m_config.ScaleF(28.0f));
        const float statusBarH = m_config.showStatusBar ? m_config.ScaleF(22.0f) : 0.0f;
        const float pillY = (std::max)(m_config.ScaleF(48.0f), clientH - statusBarH - GetCurrentBottomDockHeight(clientH) - pillH - m_config.ScaleF(54.0f));

        m_rcPasteImportToast = D2D1::RectF(pillX, pillY, pillX + pillW, pillY + pillH);
        D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(m_rcPasteImportToast, m_config.ScaleF(6.0f), m_config.ScaleF(6.0f));
        pRT->FillRoundedRectangle(rrc, cardBg.Get());
        pRT->DrawRoundedRectangle(rrc, accentBrush.Get(), 1.2f);

        const float dismissW = m_config.ScaleF(24.0f);
        const float acceptW = m_config.ScaleF(98.0f);
        m_rcPasteImportDismissBtn = D2D1::RectF(
            m_rcPasteImportToast.right - dismissW - m_config.ScaleF(6.0f),
            pillY + m_config.ScaleF(6.0f),
            m_rcPasteImportToast.right - m_config.ScaleF(6.0f),
            pillY + pillH - m_config.ScaleF(6.0f));
        m_rcPasteImportAcceptBtn = D2D1::RectF(
            m_rcPasteImportDismissBtn.left - acceptW - m_config.ScaleF(6.0f),
            pillY + m_config.ScaleF(6.0f),
            m_rcPasteImportDismissBtn.left - m_config.ScaleF(6.0f),
            pillY + pillH - m_config.ScaleF(6.0f));

        pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcPasteImportAcceptBtn, 4.0f, 4.0f), accentBrush.Get());
        DrawClippedSingleLine(pRT, m_pDWriteFactory.Get(), fmtSmall, L"Add (Alt+Enter)", m_rcPasteImportAcceptBtn, whiteBrush.Get(), true);
        DrawVectorCloseCross(pRT, m_rcPasteImportDismissBtn, txtMut, m_config.ScaleF(4.2f));
        DrawClippedSingleLine(pRT, m_pDWriteFactory.Get(), fmtSmall, label,
                              D2D1::RectF(pillX + m_config.ScaleF(12.0f), pillY,
                                          m_rcPasteImportAcceptBtn.left - m_config.ScaleF(8.0f), pillY + pillH), txtPri);
    } else {
        m_rcPasteImportToast = {};
    }

    // 2. Missing-file "Create <path>" quick prompt card (#3)
    if (m_showCreateLinkFilePrompt && !m_createLinkTargetPath.empty()) {
        const float w = m_config.ScaleF(360.0f);
        const float h = m_config.ScaleF(92.0f);
        float x = (std::clamp)(static_cast<float>(m_createLinkAnchorPt.x), m_config.ScaleF(12.0f), (std::max)(m_config.ScaleF(12.0f), clientW - w - m_config.ScaleF(12.0f)));
        float y = (std::clamp)(static_cast<float>(m_createLinkAnchorPt.y) + m_config.ScaleF(10.0f), m_config.ScaleF(40.0f), (std::max)(m_config.ScaleF(40.0f), clientH - h - m_config.ScaleF(28.0f)));
        m_rcCreateLinkCard = D2D1::RectF(x, y, x + w, y + h);
        D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(m_rcCreateLinkCard, m_config.ScaleF(7.0f), m_config.ScaleF(7.0f));
        pRT->FillRoundedRectangle(rrc, cardBg.Get());
        pRT->DrawRoundedRectangle(rrc, cardBorder.Get(), 1.2f);

        DrawClippedSingleLine(pRT, m_pDWriteFactory.Get(), fmtBody, L"File does not exist yet:",
                              D2D1::RectF(x + m_config.ScaleF(12.0f), y + m_config.ScaleF(8.0f), x + w - m_config.ScaleF(12.0f), y + m_config.ScaleF(28.0f)), txtPri);
        DrawClippedSingleLine(pRT, m_pDWriteFactory.Get(), fmtCode, m_createLinkDisplayPath,
                              D2D1::RectF(x + m_config.ScaleF(12.0f), y + m_config.ScaleF(30.0f), x + w - m_config.ScaleF(12.0f), y + m_config.ScaleF(50.0f)), txtSec);

        const float btnH = m_config.ScaleF(26.0f);
        const float btnY = y + h - btnH - m_config.ScaleF(10.0f);
        m_rcCreateLinkConfirmBtn = D2D1::RectF(x + m_config.ScaleF(12.0f), btnY, x + m_config.ScaleF(132.0f), btnY + btnH);
        m_rcCreateLinkCancelBtn = D2D1::RectF(x + m_config.ScaleF(140.0f), btnY, x + m_config.ScaleF(216.0f), btnY + btnH);
        pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcCreateLinkConfirmBtn, 4.0f, 4.0f), accentBrush.Get());
        pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcCreateLinkCancelBtn, 4.0f, 4.0f), rowHover.Get());
        DrawClippedSingleLine(pRT, m_pDWriteFactory.Get(), fmtSmall, L"Create & Open", m_rcCreateLinkConfirmBtn, whiteBrush.Get(), true);
        DrawClippedSingleLine(pRT, m_pDWriteFactory.Get(), fmtSmall, L"Cancel", m_rcCreateLinkCancelBtn, txtPri, true);
    }

    // 3. Dev-Server Pill Popover: Port Inspector, LAN URL & Vector QR Preview (#7)
    if (m_showDevServerPopover && m_liveServerPillBounds.right > m_liveServerPillBounds.left) {
        auto* pSrv = GetActiveDocLiveServer();
        if (!pSrv && !m_activeLiveServers.empty()) pSrv = &m_activeLiveServers.back();
        if (pSrv) {
            const uint16_t port = static_cast<uint16_t>(pSrv->port > 0 ? pSrv->port : 3000);
            const std::wstring localUrl = !pSrv->customUrl.empty()
                ? pSrv->customUrl
                : (pSrv->server ? pSrv->server->GetLocalUrl(pSrv->fileName) : (L"http://127.0.0.1:" + std::to_wstring(port)));
            const std::wstring lanUrl = editor::DevServerQrAndPortEngine::BuildLanUrl(port, localUrl);
            const uint32_t pid = editor::DevServerQrAndPortEngine::FindListeningPidOnPort(port);

            if (m_cachedDevServerQrUrl != lanUrl || m_cachedDevServerQr.size <= 0) {
                m_cachedDevServerQrUrl = lanUrl;
                m_cachedDevServerQr = editor::DevServerQrAndPortEngine::EncodeQrCode(WideToUtf8Local(lanUrl));
            }

            const float popW = m_config.ScaleF(308.0f);
            const float popH = m_config.ScaleF(346.0f);
            float popX = (std::clamp)(m_liveServerPillBounds.right - popW, m_config.ScaleF(12.0f), (std::max)(m_config.ScaleF(12.0f), clientW - popW - m_config.ScaleF(12.0f)));
            float popY = (std::max)(m_config.ScaleF(42.0f), m_liveServerPillBounds.top - popH - m_config.ScaleF(8.0f));
            m_rcDevServerPopover = D2D1::RectF(popX, popY, popX + popW, popY + popH);
            D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(m_rcDevServerPopover, m_config.ScaleF(8.0f), m_config.ScaleF(8.0f));
            pRT->FillRoundedRectangle(rrc, cardBg.Get());
            pRT->DrawRoundedRectangle(rrc, cardBorder.Get(), 1.2f);

            std::wstring hdr = (pSrv->title.empty() ? L"Dev Server" : pSrv->title) + L" · Port " + std::to_wstring(port);
            if (pid != 0) hdr += L" (PID " + std::to_wstring(pid) + L")";
            DrawClippedSingleLine(pRT, m_pDWriteFactory.Get(), fmtBody, hdr,
                                  D2D1::RectF(popX + m_config.ScaleF(12.0f), popY + m_config.ScaleF(8.0f), popX + popW - m_config.ScaleF(36.0f), popY + m_config.ScaleF(30.0f)), txtPri);
            m_rcDevServerPopoverCloseBtn = D2D1::RectF(popX + popW - m_config.ScaleF(32.0f), popY + m_config.ScaleF(6.0f), popX + popW - m_config.ScaleF(8.0f), popY + m_config.ScaleF(30.0f));
            DrawVectorCloseCross(pRT, m_rcDevServerPopoverCloseBtn, txtMut, m_config.ScaleF(4.5f));

            DrawClippedSingleLine(pRT, m_pDWriteFactory.Get(), fmtSmall, L"LAN: " + lanUrl,
                                  D2D1::RectF(popX + m_config.ScaleF(12.0f), popY + m_config.ScaleF(30.0f), popX + popW - m_config.ScaleF(12.0f), popY + m_config.ScaleF(48.0f)), txtSec);

            const float qrBoxSize = m_config.ScaleF(146.0f);
            const float qrX = popX + (popW - qrBoxSize) * 0.5f;
            const float qrY = popY + m_config.ScaleF(54.0f);
            D2D1_RECT_F rcQrCard = D2D1::RectF(qrX, qrY, qrX + qrBoxSize, qrY + qrBoxSize);
            pRT->FillRoundedRectangle(D2D1::RoundedRect(rcQrCard, m_config.ScaleF(6.0f), m_config.ScaleF(6.0f)), whiteBrush.Get());
            if (m_cachedDevServerQr.size > 0) {
                const float pad = m_config.ScaleF(10.0f);
                const float cell = (qrBoxSize - pad * 2.0f) / static_cast<float>(m_cachedDevServerQr.size);
                for (int r = 0; r < m_cachedDevServerQr.size; ++r) {
                    for (int c = 0; c < m_cachedDevServerQr.size; ++c) {
                        if (m_cachedDevServerQr.Get(c, r)) {
                            D2D1_RECT_F mc = D2D1::RectF(
                                qrX + pad + c * cell,
                                qrY + pad + r * cell,
                                qrX + pad + (c + 1) * cell + 0.35f,
                                qrY + pad + (r + 1) * cell + 0.35f);
                            pRT->FillRectangle(mc, darkBrush.Get());
                        }
                    }
                }
            }

            float btnY = qrY + qrBoxSize + m_config.ScaleF(10.0f);
            const float btnH = m_config.ScaleF(24.0f);
            const float halfW = (popW - m_config.ScaleF(30.0f)) * 0.5f;

            m_rcDevServerOpenBtn = D2D1::RectF(popX + m_config.ScaleF(12.0f), btnY, popX + popW - m_config.ScaleF(12.0f), btnY + btnH);
            pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcDevServerOpenBtn, 4.0f, 4.0f), accentBrush.Get());
            DrawClippedSingleLine(pRT, m_pDWriteFactory.Get(), fmtSmall, L"Open Local URL in Browser", m_rcDevServerOpenBtn, whiteBrush.Get(), true);

            btnY += btnH + m_config.ScaleF(6.0f);
            m_rcDevServerCopyLocalBtn = D2D1::RectF(popX + m_config.ScaleF(12.0f), btnY, popX + m_config.ScaleF(12.0f) + halfW, btnY + btnH);
            m_rcDevServerCopyLanBtn = D2D1::RectF(m_rcDevServerCopyLocalBtn.right + m_config.ScaleF(6.0f), btnY, popX + popW - m_config.ScaleF(12.0f), btnY + btnH);
            pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcDevServerCopyLocalBtn, 4.0f, 4.0f), rowHover.Get());
            pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcDevServerCopyLanBtn, 4.0f, 4.0f), rowHover.Get());
            DrawClippedSingleLine(pRT, m_pDWriteFactory.Get(), fmtSmall, L"Copy Local URL", m_rcDevServerCopyLocalBtn, txtPri, true);
            DrawClippedSingleLine(pRT, m_pDWriteFactory.Get(), fmtSmall, L"Copy LAN URL", m_rcDevServerCopyLanBtn, txtPri, true);

            btnY += btnH + m_config.ScaleF(6.0f);
            m_rcDevServerTermBtn = D2D1::RectF(popX + m_config.ScaleF(12.0f), btnY, popX + m_config.ScaleF(12.0f) + halfW, btnY + btnH);
            m_rcDevServerFreePortBtn = D2D1::RectF(m_rcDevServerTermBtn.right + m_config.ScaleF(6.0f), btnY, popX + popW - m_config.ScaleF(12.0f), btnY + btnH);
            pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcDevServerTermBtn, 4.0f, 4.0f), rowHover.Get());
            pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcDevServerFreePortBtn, 4.0f, 4.0f), redTint.Get());
            DrawClippedSingleLine(pRT, m_pDWriteFactory.Get(), fmtSmall, L"Focus Terminal", m_rcDevServerTermBtn, txtPri, true);
            DrawClippedSingleLine(pRT, m_pDWriteFactory.Get(), fmtSmall, L"Free Port", m_rcDevServerFreePortBtn, txtPri, true);
        } else {
            m_showDevServerPopover = false;
        }
    }

    // 4. Clipboard Ring & Masked Paste History Popover (#4)
    if (m_showClipboardRingPopover) {
        m_clipboardRingRowHits.clear();
        const auto& allEntries = m_clipboardRing.GetEntries();
        auto indices = m_clipboardRing.FilterIndices(m_clipboardRingFilter);
        if (m_clipboardRingSelectedIdx >= indices.size() && !indices.empty()) {
            m_clipboardRingSelectedIdx = indices.size() - 1;
        }

        const float cardW = (std::min)(clientW - m_config.ScaleF(40.0f), m_config.ScaleF(520.0f));
        const float cardH = (std::min)(clientH - m_config.ScaleF(80.0f), m_config.ScaleF(380.0f));
        const float cardX = (clientW - cardW) * 0.5f;
        const float cardY = (std::max)(m_config.ScaleF(54.0f), (clientH - cardH) * 0.32f);
        m_rcClipboardRingCard = D2D1::RectF(cardX, cardY, cardX + cardW, cardY + cardH);

        pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcClipboardRingCard, m_config.ScaleF(8.0f), m_config.ScaleF(8.0f)), cardBg.Get());
        pRT->DrawRoundedRectangle(D2D1::RoundedRect(m_rcClipboardRingCard, m_config.ScaleF(8.0f), m_config.ScaleF(8.0f)), cardBorder.Get(), 1.2f);

        std::wstring hdr = L"Clipboard Ring (1–9 Paste · Enter · Del Remove)";
        if (m_config.enablePrivacyMask) hdr += L" · Mask: ON";
        DrawClippedSingleLine(pRT, m_pDWriteFactory.Get(), fmtBody, hdr,
                              D2D1::RectF(cardX + m_config.ScaleF(14.0f), cardY + m_config.ScaleF(10.0f), cardX + cardW - m_config.ScaleF(36.0f), cardY + m_config.ScaleF(30.0f)), txtPri);
        m_rcClipboardRingCloseBtn = D2D1::RectF(cardX + cardW - m_config.ScaleF(32.0f), cardY + m_config.ScaleF(8.0f), cardX + cardW - m_config.ScaleF(10.0f), cardY + m_config.ScaleF(30.0f));
        DrawVectorCloseCross(pRT, m_rcClipboardRingCloseBtn, txtMut, m_config.ScaleF(5.0f));

        D2D1_RECT_F rcFilter = D2D1::RectF(cardX + m_config.ScaleF(12.0f), cardY + m_config.ScaleF(34.0f), cardX + cardW - m_config.ScaleF(12.0f), cardY + m_config.ScaleF(58.0f));
        pRT->FillRoundedRectangle(D2D1::RoundedRect(rcFilter, 4.0f, 4.0f), rowHover.Get());
        pRT->DrawRoundedRectangle(D2D1::RoundedRect(rcFilter, 4.0f, 4.0f), accentBrush.Get(), 1.0f);
        std::wstring filterTxt = m_clipboardRingFilter.empty() ? L"Type to filter copied snippets..." : m_clipboardRingFilter;
        DrawClippedSingleLine(pRT, m_pDWriteFactory.Get(), fmtSmall, filterTxt,
                              D2D1::RectF(rcFilter.left + m_config.ScaleF(8.0f), rcFilter.top, rcFilter.right - m_config.ScaleF(8.0f), rcFilter.bottom),
                              m_clipboardRingFilter.empty() ? txtMut : txtPri);

        float rowY = rcFilter.bottom + m_config.ScaleF(8.0f);
        const float rowH = m_config.ScaleF(32.0f);
        if (indices.empty()) {
            DrawClippedSingleLine(pRT, m_pDWriteFactory.Get(), fmtSmall, L"No clipboard entries yet — copy or cut code with Ctrl+C / Ctrl+X.",
                                  D2D1::RectF(cardX + m_config.ScaleF(16.0f), rowY + m_config.ScaleF(16.0f), cardX + cardW - m_config.ScaleF(16.0f), rowY + m_config.ScaleF(40.0f)), txtMut);
        } else {
            for (size_t i = 0; i < indices.size(); ++i) {
                if (rowY + rowH > m_rcClipboardRingCard.bottom - m_config.ScaleF(8.0f)) break;
                const size_t ringIdx = indices[i];
                if (ringIdx >= allEntries.size()) continue;
                const auto& item = allEntries[ringIdx];
                D2D1_RECT_F rcRow = D2D1::RectF(cardX + m_config.ScaleF(10.0f), rowY, cardX + cardW - m_config.ScaleF(10.0f), rowY + rowH - m_config.ScaleF(2.0f));
                if (i == m_clipboardRingSelectedIdx) {
                    pRT->FillRoundedRectangle(D2D1::RoundedRect(rcRow, 4.0f, 4.0f), rowHover.Get());
                    pRT->DrawRoundedRectangle(D2D1::RoundedRect(rcRow, 4.0f, 4.0f), accentBrush.Get(), 1.0f);
                }
                D2D1_RECT_F rcPin = D2D1::RectF(rcRow.right - m_config.ScaleF(52.0f), rcRow.top + m_config.ScaleF(4.0f), rcRow.right - m_config.ScaleF(6.0f), rcRow.bottom - m_config.ScaleF(4.0f));
                m_clipboardRingRowHits.push_back({ ringIdx, rcRow, rcPin });

                std::wstring numBadge = (i < 9) ? (std::to_wstring(i + 1) + L". ") : L"   ";
                std::wstring preview = editor::ClipboardRingEngine::BuildDisplayPreview(item, m_config.enablePrivacyMask);
                std::wstring meta = (!item.sourceFileName.empty() ? item.sourceFileName + L" · " : L"") +
                                    std::to_wstring(item.lineCount) + (item.lineCount == 1 ? L" ln" : L" lns");

                DrawClippedSingleLine(pRT, m_pDWriteFactory.Get(), fmtCode, numBadge + preview,
                                      D2D1::RectF(rcRow.left + m_config.ScaleF(8.0f), rcRow.top, rcPin.left - m_config.ScaleF(96.0f), rcRow.bottom), txtPri);
                DrawClippedSingleLine(pRT, m_pDWriteFactory.Get(), fmtSmall, meta,
                                      D2D1::RectF(rcPin.left - m_config.ScaleF(92.0f), rcRow.top, rcPin.left - m_config.ScaleF(4.0f), rcRow.bottom), txtMut);
                DrawClippedSingleLine(pRT, m_pDWriteFactory.Get(), fmtSmall, item.isPinned ? L"[Pinned]" : L"[Pin]", rcPin, item.isPinned ? accentBrush.Get() : txtMut, true);
                rowY += rowH;
            }
        }
    }

    // 5. Multi-File Search & Replace Staging Preview Modal (#9)
    if (m_showReplacePreviewModal) {
        pRT->FillRectangle(D2D1::RectF(0.0f, 0.0f, clientW, clientH), dimBrush.Get());
        m_replacePreviewLeftHits.clear();

        const float modalW = (std::min)(clientW - m_config.ScaleF(60.0f), m_config.ScaleF(860.0f));
        const float modalH = (std::min)(clientH - m_config.ScaleF(60.0f), m_config.ScaleF(520.0f));
        const float mx = (clientW - modalW) * 0.5f;
        const float my = (clientH - modalH) * 0.5f;
        m_rcReplacePreviewModal = D2D1::RectF(mx, my, mx + modalW, my + modalH);

        pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcReplacePreviewModal, m_config.ScaleF(8.0f), m_config.ScaleF(8.0f)), cardBg.Get());
        pRT->DrawRoundedRectangle(D2D1::RoundedRect(m_rcReplacePreviewModal, m_config.ScaleF(8.0f), m_config.ScaleF(8.0f)), cardBorder.Get(), 1.2f);

        size_t selMatches = 0, selFiles = 0;
        for (const auto& f : m_replacePreviewFiles) {
            if (!f.enabled) continue;
            bool anyF = false;
            for (const auto& m : f.matches) {
                if (m.enabled) { ++selMatches; anyF = true; }
            }
            if (anyF) ++selFiles;
        }

        std::wstring title = L"Staged Multi-File Replace Preview — " +
                             std::to_wstring(selMatches) + L" selected across " + std::to_wstring(selFiles) + L" files";
        DrawClippedSingleLine(pRT, m_pDWriteFactory.Get(), fmtBody, title,
                              D2D1::RectF(mx + m_config.ScaleF(16.0f), my + m_config.ScaleF(10.0f), mx + modalW - m_config.ScaleF(180.0f), my + m_config.ScaleF(36.0f)), txtPri);

        m_rcReplacePreviewSelectAllBtn = D2D1::RectF(mx + modalW - m_config.ScaleF(156.0f), my + m_config.ScaleF(10.0f), mx + modalW - m_config.ScaleF(16.0f), my + m_config.ScaleF(34.0f));
        pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcReplacePreviewSelectAllBtn, 4.0f, 4.0f), rowHover.Get());
        DrawClippedSingleLine(pRT, m_pDWriteFactory.Get(), fmtSmall, L"Toggle Select All",
                              m_rcReplacePreviewSelectAllBtn, txtSec, true);

        const float bodyTop = my + m_config.ScaleF(42.0f);
        const float bodyBottom = my + modalH - m_config.ScaleF(46.0f);
        const float splitX = mx + modalW * 0.42f;

        pRT->DrawLine(D2D1::Point2F(mx, bodyTop), D2D1::Point2F(mx + modalW, bodyTop), cardBorder.Get(), 1.0f);
        pRT->DrawLine(D2D1::Point2F(mx, bodyBottom), D2D1::Point2F(mx + modalW, bodyBottom), cardBorder.Get(), 1.0f);
        pRT->DrawLine(D2D1::Point2F(splitX, bodyTop), D2D1::Point2F(splitX, bodyBottom), cardBorder.Get(), 1.0f);

        D2D1_RECT_F rcLeft = D2D1::RectF(mx + m_config.ScaleF(6.0f), bodyTop + m_config.ScaleF(4.0f), splitX - m_config.ScaleF(4.0f), bodyBottom - m_config.ScaleF(4.0f));
        pRT->PushAxisAlignedClip(rcLeft, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        float ly = rcLeft.top - m_replacePreviewLeftScrollY;
        const float itemH = m_config.ScaleF(24.0f);
        for (size_t fi = 0; fi < m_replacePreviewFiles.size(); ++fi) {
            const auto& f = m_replacePreviewFiles[fi];
            D2D1_RECT_F rcFRow = D2D1::RectF(rcLeft.left, ly, rcLeft.right, ly + itemH);
            if (rcFRow.bottom >= rcLeft.top && rcFRow.top <= rcLeft.bottom) {
                if (fi == m_replacePreviewSelectedFileIdx) {
                    pRT->FillRoundedRectangle(D2D1::RoundedRect(rcFRow, 3.0f, 3.0f), rowHover.Get());
                }
                bool allChecked = f.enabled;
                for (const auto& m : f.matches) if (!m.enabled) { allChecked = false; break; }
                D2D1_RECT_F rcChk = D2D1::RectF(rcFRow.left + m_config.ScaleF(4.0f), ly + m_config.ScaleF(3.0f), rcFRow.left + m_config.ScaleF(24.0f), ly + itemH - m_config.ScaleF(3.0f));
                m_replacePreviewLeftHits.push_back({ true, fi, 0, rcChk, rcFRow });
                DrawClippedSingleLine(pRT, m_pDWriteFactory.Get(), fmtSmall, allChecked ? L"[x]" : L"[ ]", rcChk, accentBrush.Get(), true);
                DrawClippedSingleLine(pRT, m_pDWriteFactory.Get(), fmtBody, f.displayPath + L" (" + std::to_wstring(f.matches.size()) + L")",
                                      D2D1::RectF(rcChk.right + m_config.ScaleF(4.0f), ly, rcFRow.right, ly + itemH), txtPri);
            }
            ly += itemH;
            for (size_t mi = 0; mi < f.matches.size(); ++mi) {
                const auto& m = f.matches[mi];
                D2D1_RECT_F rcMRow = D2D1::RectF(rcLeft.left + m_config.ScaleF(14.0f), ly, rcLeft.right, ly + itemH);
                if (rcMRow.bottom >= rcLeft.top && rcMRow.top <= rcLeft.bottom) {
                    D2D1_RECT_F rcChk = D2D1::RectF(rcMRow.left + m_config.ScaleF(4.0f), ly + m_config.ScaleF(3.0f), rcMRow.left + m_config.ScaleF(24.0f), ly + itemH - m_config.ScaleF(3.0f));
                    m_replacePreviewLeftHits.push_back({ false, fi, mi, rcChk, rcMRow });
                    const bool isEff = f.enabled && m.enabled;
                    DrawClippedSingleLine(pRT, m_pDWriteFactory.Get(), fmtSmall, isEff ? L"[x]" : L"[ ]", rcChk, isEff ? accentBrush.Get() : txtMut, true);
                    std::wstring matchedFrag = (m.col0 + m.matchLen <= m.lineText.size()) ? m.lineText.substr(m.col0, m.matchLen) : m.lineText;
                    std::wstring mTxt = L"L" + std::to_wstring(m.line0 + 1) + L": " + matchedFrag + L" -> " + m.expandedReplacement;
                    DrawClippedSingleLine(pRT, m_pDWriteFactory.Get(), fmtCode, mTxt,
                                          D2D1::RectF(rcChk.right + m_config.ScaleF(4.0f), ly, rcMRow.right, ly + itemH), txtSec);
                }
                ly += itemH;
            }
        }
        pRT->PopAxisAlignedClip();

        D2D1_RECT_F rcRight = D2D1::RectF(splitX + m_config.ScaleF(8.0f), bodyTop + m_config.ScaleF(6.0f), mx + modalW - m_config.ScaleF(8.0f), bodyBottom - m_config.ScaleF(6.0f));
        pRT->PushAxisAlignedClip(rcRight, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        if (m_replacePreviewSelectedFileIdx < m_replacePreviewFiles.size()) {
            const auto& sf = m_replacePreviewFiles[m_replacePreviewSelectedFileIdx];
            float ry = rcRight.top - m_replacePreviewRightScrollY;
            const float diffLineH = m_config.ScaleF(22.0f);
            for (const auto& m : sf.matches) {
                if (!sf.enabled || !m.enabled) continue;
                D2D1_RECT_F rcOld = D2D1::RectF(rcRight.left, ry, rcRight.right, ry + diffLineH);
                pRT->FillRectangle(rcOld, redTint.Get());
                DrawClippedSingleLine(pRT, m_pDWriteFactory.Get(), fmtCode, L"- L" + std::to_wstring(m.line0 + 1) + L"  " + m.lineText, rcOld, txtPri);
                ry += diffLineH;

                D2D1_RECT_F rcNew = D2D1::RectF(rcRight.left, ry, rcRight.right, ry + diffLineH);
                pRT->FillRectangle(rcNew, greenTint.Get());
                DrawClippedSingleLine(pRT, m_pDWriteFactory.Get(), fmtCode, L"+ L" + std::to_wstring(m.line0 + 1) + L"  " + m.previewAfterLine, rcNew, txtPri);
                ry += diffLineH + m_config.ScaleF(6.0f);
            }
        } else {
            DrawClippedSingleLine(pRT, m_pDWriteFactory.Get(), fmtSmall, L"No matches found for current Search / Replace query.", rcRight, txtMut);
        }
        pRT->PopAxisAlignedClip();

        const float btnH = m_config.ScaleF(28.0f);
        const float btnY = bodyBottom + m_config.ScaleF(9.0f);
        m_rcReplacePreviewApplyBtn = D2D1::RectF(mx + modalW - m_config.ScaleF(258.0f), btnY, mx + modalW - m_config.ScaleF(98.0f), btnY + btnH);
        m_rcReplacePreviewCancelBtn = D2D1::RectF(mx + modalW - m_config.ScaleF(90.0f), btnY, mx + modalW - m_config.ScaleF(16.0f), btnY + btnH);
        pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcReplacePreviewApplyBtn, 4.0f, 4.0f), accentBrush.Get());
        pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcReplacePreviewCancelBtn, 4.0f, 4.0f), rowHover.Get());
        DrawClippedSingleLine(pRT, m_pDWriteFactory.Get(), fmtSmall, L"Apply Selected (Enter)",
                              m_rcReplacePreviewApplyBtn, whiteBrush.Get(), true);
        DrawClippedSingleLine(pRT, m_pDWriteFactory.Get(), fmtSmall, L"Cancel",
                              m_rcReplacePreviewCancelBtn, txtSec, true);
    }

    // 6. Selection-Scoped Local History Scrubber Modal (#11)
    if (m_showSelectionHistoryModal) {
        pRT->FillRectangle(D2D1::RectF(0.0f, 0.0f, clientW, clientH), dimBrush.Get());
        m_selHistoryNodeHits.clear();

        const float modalW = (std::min)(clientW - m_config.ScaleF(60.0f), m_config.ScaleF(740.0f));
        const float modalH = (std::min)(clientH - m_config.ScaleF(60.0f), m_config.ScaleF(440.0f));
        const float mx = (clientW - modalW) * 0.5f;
        const float my = (clientH - modalH) * 0.5f;
        m_rcSelHistoryModal = D2D1::RectF(mx, my, mx + modalW, my + modalH);

        pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcSelHistoryModal, m_config.ScaleF(8.0f), m_config.ScaleF(8.0f)), cardBg.Get());
        pRT->DrawRoundedRectangle(D2D1::RoundedRect(m_rcSelHistoryModal, m_config.ScaleF(8.0f), m_config.ScaleF(8.0f)), cardBorder.Get(), 1.2f);

        std::wstring fname = std::filesystem::path(m_selHistoryFilePath).filename().wstring();
        std::wstring hdr = L"Selection History Scrubber — " + fname + L" (Lines " +
                           std::to_wstring(m_selHistoryStartLine0 + 1) + L"–" + std::to_wstring(m_selHistoryEndLine0 + 1) + L")";
        DrawClippedSingleLine(pRT, m_pDWriteFactory.Get(), fmtBody, hdr,
                              D2D1::RectF(mx + m_config.ScaleF(16.0f), my + m_config.ScaleF(10.0f), mx + modalW - m_config.ScaleF(42.0f), my + m_config.ScaleF(34.0f)), txtPri);
        m_rcSelHistoryCloseBtn = D2D1::RectF(mx + modalW - m_config.ScaleF(34.0f), my + m_config.ScaleF(10.0f), mx + modalW - m_config.ScaleF(12.0f), my + m_config.ScaleF(32.0f));
        DrawVectorCloseCross(pRT, m_rcSelHistoryCloseBtn, txtMut, m_config.ScaleF(5.0f));

        const float trackLeft = mx + m_config.ScaleF(28.0f);
        const float trackRight = mx + modalW - m_config.ScaleF(28.0f);
        const float trackY = my + m_config.ScaleF(58.0f);
        m_rcSelHistoryTrack = D2D1::RectF(trackLeft, trackY - m_config.ScaleF(14.0f), trackRight, trackY + m_config.ScaleF(14.0f));
        D2D1_RECT_F rcTrackBar = D2D1::RectF(trackLeft, trackY - m_config.ScaleF(2.5f), trackRight, trackY + m_config.ScaleF(2.5f));
        pRT->FillRoundedRectangle(D2D1::RoundedRect(rcTrackBar, m_config.ScaleF(2.5f), m_config.ScaleF(2.5f)), cardBorder.Get());

        const size_t cnt = m_selHistoryEntries.size();
        for (size_t i = 0; i < cnt; ++i) {
            float t = (cnt <= 1) ? 1.0f : static_cast<float>(i) / static_cast<float>(cnt - 1);
            float cx = trackLeft + t * (trackRight - trackLeft);
            const bool isSel = (i == m_selHistorySelectedIdx);
            if (isSel) {
                pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, trackY), m_config.ScaleF(8.5f), m_config.ScaleF(8.5f)), accentBrush.Get());
                pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, trackY), m_config.ScaleF(3.5f), m_config.ScaleF(3.5f)), whiteBrush.Get());
            } else {
                pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, trackY), m_config.ScaleF(4.5f), m_config.ScaleF(4.5f)), txtSec);
            }
            m_selHistoryNodeHits.push_back(D2D1::RectF(cx - m_config.ScaleF(11.0f), trackY - m_config.ScaleF(11.0f),
                                                       cx + m_config.ScaleF(11.0f), trackY + m_config.ScaleF(11.0f)));
        }

        if (m_selHistorySelectedIdx < cnt) {
            const auto& curEntry = m_selHistoryEntries[m_selHistorySelectedIdx];
            std::wstring sub;
            if (cnt <= 1) {
                sub = curEntry.label + L" · 1 revision (no prior saved/Git snapshots for these lines yet)";
            } else {
                sub = curEntry.label + L" · " + curEntry.sourceKind +
                      L" (" + std::to_wstring(m_selHistorySelectedIdx + 1) + L"/" + std::to_wstring(cnt) + L")" +
                      L"   (+" + std::to_wstring(curEntry.addedLines) +
                      L" / -" + std::to_wstring(curEntry.removedLines) + L" vs current)   [Drag Slider or ←/→]";
            }
            DrawClippedSingleLine(pRT, m_pDWriteFactory.Get(), fmtSmall, sub,
                                  D2D1::RectF(mx + m_config.ScaleF(16.0f), trackY + m_config.ScaleF(16.0f), mx + modalW - m_config.ScaleF(16.0f), trackY + m_config.ScaleF(36.0f)), txtSec);

            D2D1_RECT_F rcCode = D2D1::RectF(mx + m_config.ScaleF(14.0f), trackY + m_config.ScaleF(40.0f), mx + modalW - m_config.ScaleF(14.0f), my + modalH - m_config.ScaleF(48.0f));
            pRT->FillRoundedRectangle(D2D1::RoundedRect(rcCode, 5.0f, 5.0f), rowHover.Get());
            pRT->PushAxisAlignedClip(rcCode, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            float cy = rcCode.top + m_config.ScaleF(8.0f);
            const float lh = m_config.ScaleF(20.0f);
            for (size_t li = 0; li < curEntry.sliceLines.size(); ++li) {
                if (cy + lh > rcCode.bottom) break;
                std::wstring num = std::to_wstring(curEntry.startLine0 + li + 1) + L"  ";
                DrawClippedSingleLine(pRT, m_pDWriteFactory.Get(), fmtCode, num + curEntry.sliceLines[li],
                                      D2D1::RectF(rcCode.left + m_config.ScaleF(10.0f), cy, rcCode.right - m_config.ScaleF(8.0f), cy + lh), txtPri);
                cy += lh;
            }
            pRT->PopAxisAlignedClip();
        }

        const float btnH = m_config.ScaleF(28.0f);
        const float btnY = my + modalH - btnH - m_config.ScaleF(10.0f);
        m_rcSelHistoryRestoreBtn = D2D1::RectF(mx + modalW - m_config.ScaleF(184.0f), btnY, mx + modalW - m_config.ScaleF(14.0f), btnY + btnH);
        pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcSelHistoryRestoreBtn, 4.0f, 4.0f), accentBrush.Get());
        DrawClippedSingleLine(pRT, m_pDWriteFactory.Get(), fmtSmall, L"Restore These Lines",
                              m_rcSelHistoryRestoreBtn, whiteBrush.Get(), true);
    }
}

bool Window::HandleIdePolishMouseDown(POINT clientPt) {
    if (m_showPasteImportToast && InRectF(clientPt, m_rcPasteImportToast)) {
        if (InRectF(clientPt, m_rcPasteImportAcceptBtn)) {
            AcceptPendingPasteImportSuggestion();
            return true;
        }
        if (InRectF(clientPt, m_rcPasteImportDismissBtn)) {
            m_showPasteImportToast = false;
            if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
            return true;
        }
        return true;
    }

    if (m_showCreateLinkFilePrompt) {
        if (InRectF(clientPt, m_rcCreateLinkConfirmBtn)) {
            std::wstring pathToCreate = m_createLinkTargetPath;
            m_showCreateLinkFilePrompt = false;
            std::error_code ec;
            std::filesystem::create_directories(std::filesystem::path(pathToCreate).parent_path(), ec);
            {
                std::ofstream ofs(std::filesystem::path(pathToCreate), std::ios::binary);
            }
            m_explorerUndo.PushCreate(pathToCreate, false);
            m_drawer.RefreshTree();
            OpenFileDocument(pathToCreate, false);
            if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
            return true;
        }
        m_showCreateLinkFilePrompt = false;
        if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
        return InRectF(clientPt, m_rcCreateLinkCard);
    }

    if (m_showDevServerPopover) {
        if (InRectF(clientPt, m_rcDevServerPopover)) {
            auto* pSrv = GetActiveDocLiveServer();
            if (!pSrv && !m_activeLiveServers.empty()) pSrv = &m_activeLiveServers.back();
            const uint16_t port = static_cast<uint16_t>((pSrv && pSrv->port > 0) ? pSrv->port : 3000);
            const std::wstring localUrl = (pSrv && !pSrv->customUrl.empty())
                ? pSrv->customUrl
                : ((pSrv && pSrv->server) ? pSrv->server->GetLocalUrl(pSrv->fileName) : (L"http://127.0.0.1:" + std::to_wstring(port)));
            const std::wstring lanUrl = editor::DevServerQrAndPortEngine::BuildLanUrl(port, localUrl);

            if (InRectF(clientPt, m_rcDevServerPopoverCloseBtn)) {
                m_showDevServerPopover = false;
            } else if (InRectF(clientPt, m_rcDevServerOpenBtn)) {
                ShellExecuteW(nullptr, L"open", localUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                m_showDevServerPopover = false;
            } else if (InRectF(clientPt, m_rcDevServerCopyLocalBtn)) {
                CopyTextToSystemClipboard(localUrl);
            } else if (InRectF(clientPt, m_rcDevServerCopyLanBtn)) {
                CopyTextToSystemClipboard(lanUrl);
            } else if (InRectF(clientPt, m_rcDevServerTermBtn)) {
                if (!m_terminal.IsOpen()) {
                    m_terminal.Open(pSrv ? pSrv->rootDir : L"");
                    AnimateTerminalOpen();
                }
                m_isTerminalFocused = true;
                m_showDevServerPopover = false;
            } else if (InRectF(clientPt, m_rcDevServerFreePortBtn)) {
                (void)editor::DevServerQrAndPortEngine::FreeListeningPort(port);
                DoStopServer();
                m_showDevServerPopover = false;
            }
            if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
            return true;
        }
        if (!InRectF(clientPt, m_liveServerPillBounds)) {
            m_showDevServerPopover = false;
            if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
        }
    }

    if (m_showClipboardRingPopover) {
        if (InRectF(clientPt, m_rcClipboardRingCard)) {
            if (InRectF(clientPt, m_rcClipboardRingCloseBtn)) {
                m_showClipboardRingPopover = false;
                if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
                return true;
            }
            for (const auto& hit : m_clipboardRingRowHits) {
                if (InRectF(clientPt, hit.pinBounds)) {
                    m_clipboardRing.TogglePin(hit.ringIdx);
                    if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
                    return true;
                }
                if (InRectF(clientPt, hit.rowBounds)) {
                    PasteClipboardRingEntry(hit.ringIdx);
                    return true;
                }
            }
            return true;
        }
        m_showClipboardRingPopover = false;
        if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
        return false;
    }

    if (m_showReplacePreviewModal) {
        if (InRectF(clientPt, m_rcReplacePreviewApplyBtn)) {
            ApplyStagedMultiFileReplace();
            return true;
        }
        if (InRectF(clientPt, m_rcReplacePreviewCancelBtn) || !InRectF(clientPt, m_rcReplacePreviewModal)) {
            m_showReplacePreviewModal = false;
            if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
            return true;
        }
        if (InRectF(clientPt, m_rcReplacePreviewSelectAllBtn)) {
            bool anyUnchecked = false;
            for (const auto& f : m_replacePreviewFiles) {
                if (!f.enabled) anyUnchecked = true;
                for (const auto& m : f.matches) if (!m.enabled) anyUnchecked = true;
            }
            for (auto& f : m_replacePreviewFiles) {
                f.enabled = anyUnchecked;
                for (auto& m : f.matches) m.enabled = anyUnchecked;
            }
            if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
            return true;
        }
        for (const auto& hit : m_replacePreviewLeftHits) {
            if (InRectF(clientPt, hit.checkBounds)) {
                if (hit.isFileHeader && hit.fileIdx < m_replacePreviewFiles.size()) {
                    auto& f = m_replacePreviewFiles[hit.fileIdx];
                    bool allChecked = f.enabled;
                    for (const auto& m : f.matches) if (!m.enabled) allChecked = false;
                    f.enabled = !allChecked;
                    for (auto& m : f.matches) m.enabled = !allChecked;
                    m_replacePreviewSelectedFileIdx = hit.fileIdx;
                } else if (!hit.isFileHeader && hit.fileIdx < m_replacePreviewFiles.size()) {
                    auto& f = m_replacePreviewFiles[hit.fileIdx];
                    if (hit.matchIdx < f.matches.size()) {
                        f.matches[hit.matchIdx].enabled = !f.matches[hit.matchIdx].enabled;
                        if (f.matches[hit.matchIdx].enabled) f.enabled = true;
                    }
                    m_replacePreviewSelectedFileIdx = hit.fileIdx;
                }
                m_replacePreviewRightScrollY = 0.0f;
                if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
                return true;
            }
            if (InRectF(clientPt, hit.rowBounds)) {
                m_replacePreviewSelectedFileIdx = hit.fileIdx;
                m_replacePreviewRightScrollY = 0.0f;
                if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
                return true;
            }
        }
        return true;
    }

    if (m_showSelectionHistoryModal) {
        if (InRectF(clientPt, m_rcSelHistoryRestoreBtn)) {
            RestoreSelectedHistorySlice();
            return true;
        }
        if (InRectF(clientPt, m_rcSelHistoryCloseBtn) || !InRectF(clientPt, m_rcSelHistoryModal)) {
            m_showSelectionHistoryModal = false;
            m_isDraggingSelHistoryScrubber = false;
            if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
            return true;
        }
        for (size_t i = 0; i < m_selHistoryNodeHits.size(); ++i) {
            if (InRectF(clientPt, m_selHistoryNodeHits[i])) {
                m_selHistorySelectedIdx = i;
                m_isDraggingSelHistoryScrubber = true;
                if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
                return true;
            }
        }
        if (InRectF(clientPt, m_rcSelHistoryTrack) && m_selHistoryEntries.size() > 1) {
            float ratio = (static_cast<float>(clientPt.x) - m_rcSelHistoryTrack.left) /
                          (std::max)(1.0f, m_rcSelHistoryTrack.right - m_rcSelHistoryTrack.left);
            ratio = (std::clamp)(ratio, 0.0f, 1.0f);
            m_selHistorySelectedIdx = static_cast<size_t>(std::llround(ratio * static_cast<float>(m_selHistoryEntries.size() - 1)));
            m_isDraggingSelHistoryScrubber = true;
            if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
            return true;
        }
        return true;
    }

    return false;
}

bool Window::HandleIdePolishMouseMove(POINT clientPt, WPARAM wParam) {
    if (m_showSelectionHistoryModal && m_isDraggingSelHistoryScrubber) {
        if ((wParam & MK_LBUTTON) == 0) {
            m_isDraggingSelHistoryScrubber = false;
            return true;
        }
        if (m_selHistoryEntries.size() > 1 && m_rcSelHistoryTrack.right > m_rcSelHistoryTrack.left) {
            float ratio = (static_cast<float>(clientPt.x) - m_rcSelHistoryTrack.left) /
                          (m_rcSelHistoryTrack.right - m_rcSelHistoryTrack.left);
            ratio = (std::clamp)(ratio, 0.0f, 1.0f);
            m_selHistorySelectedIdx = static_cast<size_t>(std::llround(ratio * static_cast<float>(m_selHistoryEntries.size() - 1)));
            if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
        }
        return true;
    }

    if (!IsAnyPolishModalOrPopoverOpen()) {
        auto* pDoc = GetActiveDoc();
        const bool ctrlHeld = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        if (pDoc && !pDoc->isSpecialView && !pDoc->isDiffView) {
            if (!ctrlHeld) {
                if (pDoc->hasCtrlHoverLink) {
                    pDoc->hasCtrlHoverLink = false;
                    if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
                }
            } else if (m_focusedGroupIdx >= 0 && m_focusedGroupIdx < static_cast<int>(m_editorGroups.size())) {
                const auto& grp = m_editorGroups[m_focusedGroupIdx];
                size_t hLine = 0, hCol = 0;
                if (m_editor.HitTestCodeArea(clientPt, m_config, *pDoc, grp.bounds.left, grp.bounds.bottom, hLine, hCol, true)) {
                    auto link = editor::DocumentLinkAndAssetEngine::DetectLinkAt(pDoc->buffer, hLine, hCol);
                    bool changed = (pDoc->hasCtrlHoverLink != link.valid) ||
                                   (link.valid && (pDoc->ctrlHoverLinkLine != link.line ||
                                                   pDoc->ctrlHoverLinkStartCol != link.startCol ||
                                                   pDoc->ctrlHoverLinkEndCol != link.endCol));
                    pDoc->hasCtrlHoverLink = link.valid;
                    if (link.valid) {
                        pDoc->ctrlHoverLinkLine = link.line;
                        pDoc->ctrlHoverLinkStartCol = link.startCol;
                        pDoc->ctrlHoverLinkEndCol = link.endCol;
                        pDoc->ctrlHoverLinkRaw = link.rawTarget;
                    }
                    if (changed && m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
                } else if (pDoc->hasCtrlHoverLink) {
                    pDoc->hasCtrlHoverLink = false;
                    if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
                }
            }
        }
    }

    return m_showReplacePreviewModal || m_showSelectionHistoryModal;
}

bool Window::HandleIdePolishMouseUp(POINT /*clientPt*/) {
    if (m_isDraggingSelHistoryScrubber) {
        m_isDraggingSelHistoryScrubber = false;
        return true;
    }
    return false;
}

bool Window::HandleIdePolishMouseWheel(POINT clientPt, short delta) {
    if (m_showReplacePreviewModal) {
        float step = -static_cast<float>(delta) * 0.35f;
        float splitX = m_rcReplacePreviewModal.left + (m_rcReplacePreviewModal.right - m_rcReplacePreviewModal.left) * 0.42f;
        if (static_cast<float>(clientPt.x) < splitX) {
            m_replacePreviewLeftScrollY = (std::max)(0.0f, m_replacePreviewLeftScrollY + step);
        } else {
            m_replacePreviewRightScrollY = (std::max)(0.0f, m_replacePreviewRightScrollY + step);
        }
        if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
        return true;
    }
    if (m_showClipboardRingPopover || m_showSelectionHistoryModal) {
        return true;
    }
    return false;
}

bool Window::HandleIdePolishKeyDown(WPARAM wParam) {
    if (m_showPasteImportToast) {
        const bool altDown = (GetKeyState(VK_MENU) & 0x8000) != 0;
        if (wParam == VK_RETURN && altDown) {
            m_suppressNextChar = true;
            AcceptPendingPasteImportSuggestion();
            return true;
        }
        if (wParam == VK_ESCAPE) {
            m_showPasteImportToast = false;
            if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
            return true;
        }
    }

    if (m_showCreateLinkFilePrompt && wParam == VK_ESCAPE) {
        m_showCreateLinkFilePrompt = false;
        if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
        return true;
    }

    if (m_showDevServerPopover && wParam == VK_ESCAPE) {
        m_showDevServerPopover = false;
        if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
        return true;
    }

    if (m_showClipboardRingPopover) {
        auto indices = m_clipboardRing.FilterIndices(m_clipboardRingFilter);
        if (wParam == VK_ESCAPE) {
            m_suppressNextChar = true;
            m_showClipboardRingPopover = false;
            if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
            return true;
        }
        if (wParam == VK_UP) {
            if (!indices.empty() && m_clipboardRingSelectedIdx > 0) --m_clipboardRingSelectedIdx;
            if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
            return true;
        }
        if (wParam == VK_DOWN) {
            if (!indices.empty() && m_clipboardRingSelectedIdx + 1 < indices.size()) ++m_clipboardRingSelectedIdx;
            if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
            return true;
        }
        if (wParam == VK_RETURN) {
            m_suppressNextChar = true;
            if (m_clipboardRingSelectedIdx < indices.size()) {
                PasteClipboardRingEntry(indices[m_clipboardRingSelectedIdx]);
            }
            return true;
        }
        if (wParam == VK_DELETE) {
            if (m_clipboardRingSelectedIdx < indices.size()) {
                m_clipboardRing.RemoveAt(indices[m_clipboardRingSelectedIdx]);
                if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
            }
            return true;
        }
        if (wParam == VK_BACK) {
            if (!m_clipboardRingFilter.empty()) {
                m_clipboardRingFilter.pop_back();
                m_clipboardRingSelectedIdx = 0;
                if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
            }
            return true;
        }
        if (m_clipboardRingFilter.empty() && wParam >= '1' && wParam <= '9') {
            size_t idx = static_cast<size_t>(wParam - '1');
            if (idx < indices.size()) {
                m_suppressNextChar = true;
                PasteClipboardRingEntry(indices[idx]);
                return true;
            }
        }
        return true;
    }

    if (m_showReplacePreviewModal) {
        if (wParam == VK_ESCAPE) {
            m_suppressNextChar = true;
            m_showReplacePreviewModal = false;
            if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
            return true;
        }
        if (wParam == VK_RETURN) {
            m_suppressNextChar = true;
            ApplyStagedMultiFileReplace();
            return true;
        }
        return true;
    }

    if (m_showSelectionHistoryModal) {
        if (wParam == VK_ESCAPE) {
            m_suppressNextChar = true;
            m_showSelectionHistoryModal = false;
            if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
            return true;
        }
        if (wParam == VK_LEFT) {
            if (m_selHistorySelectedIdx > 0) --m_selHistorySelectedIdx;
            if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
            return true;
        }
        if (wParam == VK_RIGHT) {
            if (m_selHistorySelectedIdx + 1 < m_selHistoryEntries.size()) ++m_selHistorySelectedIdx;
            if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
            return true;
        }
        if (wParam == VK_RETURN) {
            m_suppressNextChar = true;
            RestoreSelectedHistorySlice();
            return true;
        }
        return true;
    }

    return false;
}

bool Window::HandleIdePolishChar(wchar_t ch) {
    if (m_showClipboardRingPopover) {
        if (ch >= 32 && ch != 127) {
            m_clipboardRingFilter.push_back(ch);
            m_clipboardRingSelectedIdx = 0;
            if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
        }
        return true;
    }
    if (m_showReplacePreviewModal || m_showSelectionHistoryModal) {
        return true;
    }
    return false;
}

LPCWSTR Window::GetIdePolishCursorForPoint(POINT clientPt) const noexcept {
    if (m_showSelectionHistoryModal) {
        if (InRectF(clientPt, m_rcSelHistoryCloseBtn) ||
            InRectF(clientPt, m_rcSelHistoryRestoreBtn) ||
            InRectF(clientPt, m_rcSelHistoryTrack)) {
            return IDC_HAND;
        }
        for (const auto& rcNode : m_selHistoryNodeHits) {
            if (InRectF(clientPt, rcNode)) return IDC_HAND;
        }
        return IDC_ARROW;
    }
    if (m_showReplacePreviewModal) {
        if (InRectF(clientPt, m_rcReplacePreviewSelectAllBtn) ||
            InRectF(clientPt, m_rcReplacePreviewApplyBtn) ||
            InRectF(clientPt, m_rcReplacePreviewCancelBtn)) {
            return IDC_HAND;
        }
        for (const auto& hit : m_replacePreviewLeftHits) {
            if (InRectF(clientPt, hit.checkBounds) || InRectF(clientPt, hit.rowBounds)) return IDC_HAND;
        }
        return IDC_ARROW;
    }
    if (m_showClipboardRingPopover) {
        if (InRectF(clientPt, m_rcClipboardRingCloseBtn)) return IDC_HAND;
        for (const auto& hit : m_clipboardRingRowHits) {
            if (InRectF(clientPt, hit.pinBounds) || InRectF(clientPt, hit.rowBounds)) return IDC_HAND;
        }
        if (InRectF(clientPt, m_rcClipboardRingCard)) return IDC_ARROW;
        return nullptr;
    }
    if (m_showDevServerPopover) {
        if (InRectF(clientPt, m_rcDevServerPopoverCloseBtn) ||
            InRectF(clientPt, m_rcDevServerOpenBtn) ||
            InRectF(clientPt, m_rcDevServerCopyLocalBtn) ||
            InRectF(clientPt, m_rcDevServerCopyLanBtn) ||
            InRectF(clientPt, m_rcDevServerTermBtn) ||
            InRectF(clientPt, m_rcDevServerFreePortBtn)) {
            return IDC_HAND;
        }
        if (InRectF(clientPt, m_rcDevServerPopover)) return IDC_ARROW;
        return nullptr;
    }
    if (m_showCreateLinkFilePrompt) {
        if (InRectF(clientPt, m_rcCreateLinkConfirmBtn) || InRectF(clientPt, m_rcCreateLinkCancelBtn)) {
            return IDC_HAND;
        }
        if (InRectF(clientPt, m_rcCreateLinkCard)) return IDC_ARROW;
        return nullptr;
    }
    if (m_showPasteImportToast) {
        if (InRectF(clientPt, m_rcPasteImportAcceptBtn) || InRectF(clientPt, m_rcPasteImportDismissBtn)) {
            return IDC_HAND;
        }
        if (InRectF(clientPt, m_rcPasteImportToast)) return IDC_ARROW;
        return nullptr;
    }
    return nullptr;
}

void Window::UpdateCtrlHoverDocumentLink(POINT clientPt, bool forceClear) {
    const bool ctrlHeld = !forceClear && !m_activeFloatingWindow && !IsAnyPolishModalOrPopoverOpen() &&
                          ((GetKeyState(VK_CONTROL) & 0x8000) != 0) &&
                          ((GetKeyState(VK_MENU) & 0x8000) == 0);

    bool needRepaint = false;
    auto clearAll = [&]() {
        for (auto& grp : m_editorGroups) {
            for (auto& doc : grp.docs) {
                if (doc.hasCtrlHoverLink) {
                    doc.hasCtrlHoverLink = false;
                    needRepaint = true;
                }
            }
        }
        if (needRepaint && m_hwnd) {
            InvalidateRect(m_hwnd, nullptr, FALSE);
        }
    };

    if (!ctrlHeld) {
        clearAll();
        return;
    }

    UpdateEditorGroupBounds();
    int gUnder = FindEditorGroupAtPoint(clientPt);
    if (gUnder < 0 || gUnder >= static_cast<int>(m_editorGroups.size())) {
        clearAll();
        return;
    }

    auto& grp = m_editorGroups[gUnder];
    if (grp.activeDocIdx < 0 || grp.activeDocIdx >= static_cast<int>(grp.docs.size())) {
        clearAll();
        return;
    }

    // Clear other docs
    for (int gi = 0; gi < static_cast<int>(m_editorGroups.size()); ++gi) {
        for (int di = 0; di < static_cast<int>(m_editorGroups[gi].docs.size()); ++di) {
            if (gi == gUnder && di == grp.activeDocIdx) continue;
            if (m_editorGroups[gi].docs[di].hasCtrlHoverLink) {
                m_editorGroups[gi].docs[di].hasCtrlHoverLink = false;
                needRepaint = true;
            }
        }
    }

    auto& doc = grp.docs[grp.activeDocIdx];
    if (doc.isSpecialView || doc.isDiffView) {
        if (doc.hasCtrlHoverLink) {
            doc.hasCtrlHoverLink = false;
            needRepaint = true;
        }
        if (needRepaint && m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
        return;
    }

    size_t line = 0, col = 0;
    const float paneCanvasLeft = grp.bounds.left;
    const float paneBottom = grp.bounds.bottom;
    bool hit = m_editor.HitTestCodeArea(clientPt, m_config, doc, paneCanvasLeft, paneBottom, line, col, true);

    bool found = false;
    size_t outLine = 0, outStart = 0, outEnd = 0;
    if (hit && line < doc.buffer.GetLineCount()) {
        auto link = editor::DocumentLinkAndAssetEngine::DetectLinkAt(doc.buffer, line, col);
        if (link.valid) {
            found = true;
            outLine = link.line;
            outStart = link.startCol;
            outEnd = link.endCol;
        } else {
            // Also support bare npm import specifiers like `from "react"` when node_modules/<pkg> exists on disk
            const std::wstring& ln = doc.buffer.GetLine(line);
            if (ln.find(L"import") != std::wstring::npos || ln.find(L"from") != std::wstring::npos || ln.find(L"require(") != std::wstring::npos) {
                for (size_t i = 0; i < ln.size(); ++i) {
                    wchar_t q = ln[i];
                    if (q != L'"' && q != L'\'') continue;
                    size_t j = i + 1;
                    while (j < ln.size() && ln[j] != q) ++j;
                    if (j < ln.size() && col >= i && col <= j && j > i + 1) {
                        std::wstring inner = ln.substr(i + 1, j - i - 1);
                        if (inner.find(L' ') == std::wstring::npos) {
                            std::wstring wsRoot = m_drawer.HasOpenFolder()
                                ? m_drawer.GetOpenFolderPath()
                                : m_workspace.GetRootPath().wstring();
                            auto res = editor::DocumentLinkAndAssetEngine::ResolveTarget(inner, doc.filePath, wsRoot);
                            if (res.existsOnDisk && !res.resolvedPath.empty()) {
                                found = true;
                                outLine = line;
                                outStart = i + 1;
                                outEnd = j;
                            }
                        }
                        break;
                    }
                    i = j;
                }
            }
        }
    }

    if (doc.hasCtrlHoverLink != found ||
        (found && (doc.ctrlHoverLinkLine != outLine || doc.ctrlHoverLinkStartCol != outStart || doc.ctrlHoverLinkEndCol != outEnd))) {
        doc.hasCtrlHoverLink = found;
        doc.ctrlHoverLinkLine = outLine;
        doc.ctrlHoverLinkStartCol = outStart;
        doc.ctrlHoverLinkEndCol = outEnd;
        needRepaint = true;
    }

    if (needRepaint && m_hwnd) {
        InvalidateRect(m_hwnd, nullptr, FALSE);
    }
}

} // namespace phide::app
