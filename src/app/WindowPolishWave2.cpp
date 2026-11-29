/**
 * @file WindowPolishWave2.cpp
 * @brief Full end-to-end native Direct2D / Win32 implementation for Wave 2 IDE Craftsmanship:
 *        #2 MRU Ctrl+Tab Switcher Card, #4 Split Sync Scroll & Pane Swap,
 *        #5 Diff Center-Divider Hunk Stage/Revert & Context Expansion,
 *        #6 Two-Commit Async Diff Comparison, #8 CSS var(--token) Live Index & Jump,
 *        #9 .http Request CodeLens connected to ApiTesterView + WinHTTP,
 *        #12 Floating Inline Regex Quick-Test Lab (Alt+R).
 */

#include "phide/app/Window.hpp"
#include "phide/editor/IdePolishWave2Engines.hpp"
#include "phide/git/GitWorkflowEngine.hpp"
#include <algorithm>
#include <cstdio>
#include <sstream>
#include <thread>

namespace phide::app {

namespace {

[[nodiscard]] bool Wave2InRectF(POINT pt, const D2D1_RECT_F& rc) noexcept {
    return rc.right > rc.left && rc.bottom > rc.top &&
           static_cast<float>(pt.x) >= rc.left && static_cast<float>(pt.x) <= rc.right &&
           static_cast<float>(pt.y) >= rc.top && static_cast<float>(pt.y) <= rc.bottom;
}

[[nodiscard]] std::wstring Wave2NormalizeKey(std::wstring s) {
    for (auto& c : s) {
        if (c == L'/') c = L'\\';
        c = static_cast<wchar_t>(towlower(c));
    }
    return s;
}

[[nodiscard]] std::wstring Wave2DocKey(const editor::OpenDocument& doc) {
    if (!doc.filePath.empty()) return L"f:" + Wave2NormalizeKey(doc.filePath);
    if (doc.isSpecialView && !doc.viewType.empty()) return L"s:" + doc.viewType;
    return L"n:" + doc.fileName;
}

struct PendingHttpBlockExecResult {
    std::wstring docKey;
    size_t bufferLine = 0;
    bool openInTester = false;
    std::wstring methodStr;
    std::wstring resolvedUrl;
    std::vector<std::pair<std::wstring, std::wstring>> headers;
    std::wstring body;
    ui::ApiResponseData response;
};

void DrawWave2TextClipped(ID2D1RenderTarget* pRT, IDWriteFactory* pDWrite, IDWriteTextFormat* fmt,
                          const std::wstring& txt, const D2D1_RECT_F& rc, ID2D1Brush* brush,
                          bool alignCenter = false) {
    if (!pRT || !fmt || !brush || txt.empty() || rc.right <= rc.left || rc.bottom <= rc.top) return;
    const float w = (std::max)(1.0f, rc.right - rc.left);
    const float h = (std::max)(1.0f, rc.bottom - rc.top);
    if (pDWrite) {
        Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
        if (SUCCEEDED(pDWrite->CreateTextLayout(txt.c_str(), static_cast<UINT32>(txt.size()), fmt, w, h, &layout)) && layout) {
            layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            layout->SetTextAlignment(alignCenter ? DWRITE_TEXT_ALIGNMENT_CENTER : DWRITE_TEXT_ALIGNMENT_LEADING);
            layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            DWRITE_TRIMMING trim{ DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
            Microsoft::WRL::ComPtr<IDWriteInlineObject> ellip;
            if (SUCCEEDED(pDWrite->CreateEllipsisTrimmingSign(fmt, &ellip))) {
                layout->SetTrimming(&trim, ellip.Get());
            }
            pRT->DrawTextLayout(D2D1::Point2F(rc.left, rc.top), layout.Get(), brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
            return;
        }
    }
    pRT->DrawText(txt.c_str(), static_cast<UINT32>(txt.size()), fmt, rc, brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

} // namespace

// =============================================================================
// #2 Visual Ctrl+Tab MRU Switcher Card
// =============================================================================

void Window::RecordTabMru(const editor::OpenDocument& doc) {
    const std::wstring key = Wave2DocKey(doc);
    if (key.empty()) return;
    m_mruTabOrder.erase(std::remove(m_mruTabOrder.begin(), m_mruTabOrder.end(), key), m_mruTabOrder.end());
    m_mruTabOrder.insert(m_mruTabOrder.begin(), key);
    if (m_mruTabOrder.size() > 64) m_mruTabOrder.resize(64);
}

void Window::OpenMruSwitcher(bool reverse) {
    if (!m_showMruSwitcher) {
        m_mruLeftItems.clear();
        m_mruRightItems.clear();

        // Collect all open documents across editor groups ordered by MRU recency
        std::vector<MruSwitcherEntry> allOpen;
        for (int g = 0; g < static_cast<int>(m_editorGroups.size()); ++g) {
            for (int d = 0; d < static_cast<int>(m_editorGroups[g].docs.size()); ++d) {
                const auto& doc = m_editorGroups[g].docs[d];
                MruSwitcherEntry e;
                e.isSpecialView = doc.isSpecialView;
                e.groupIdx = g;
                e.docIdx = d;
                e.filePath = doc.filePath;
                e.specialViewType = doc.viewType;
                e.title = doc.fileName.empty() ? L"Untitled" : doc.fileName;
                e.subtitle = doc.filePath;
                allOpen.push_back(std::move(e));
            }
        }

        // Order by m_mruTabOrder first
        std::vector<bool> used(allOpen.size(), false);
        for (const auto& mruKey : m_mruTabOrder) {
            for (size_t i = 0; i < allOpen.size(); ++i) {
                if (used[i]) continue;
                const auto& doc = m_editorGroups[allOpen[i].groupIdx].docs[allOpen[i].docIdx];
                if (Wave2DocKey(doc) == mruKey) {
                    m_mruLeftItems.push_back(allOpen[i]);
                    used[i] = true;
                    break;
                }
            }
        }
        for (size_t i = 0; i < allOpen.size(); ++i) {
            if (!used[i]) m_mruLeftItems.push_back(allOpen[i]);
        }

        // Right column: Quick workbench views
        static const struct { const wchar_t* view; const wchar_t* title; const wchar_t* sub; } kViews[] = {
            { L"graph",         L"Project Graph View",    L"Dependencies & Imports" },
            { L"api",           L"API Tester",            L"HTTP Requests & Env" },
            { L"terminal",      L"Terminal Panel",        L"Integrated Shell" },
            { L"erd",           L"Database ER Diagram",   L"Tables & Relations" },
            { L"sql_console",   L"SQL Query Console",     L"Run Database Queries" },
            { L"test_explorer", L"Test Explorer",         L"Unit & Integration Tests" },
            { L"settings",      L"Settings",              L"Editor Preferences" }
        };
        for (const auto& kv : kViews) {
            MruSwitcherEntry re;
            re.isSpecialView = true;
            re.specialViewType = kv.view;
            re.title = kv.title;
            re.subtitle = kv.sub;
            m_mruRightItems.push_back(std::move(re));
        }

        m_showMruSwitcher = true;
        m_mruFocusRightCol = m_mruLeftItems.empty();
        if (!m_mruLeftItems.empty()) {
            m_mruLeftIdx = (m_mruLeftItems.size() > 1 && !reverse) ? 1 : 0;
            if (reverse && m_mruLeftItems.size() > 1) m_mruLeftIdx = m_mruLeftItems.size() - 1;
        } else {
            m_mruLeftIdx = 0;
        }
        m_mruRightIdx = 0;
    } else {
        auto& list = m_mruFocusRightCol ? m_mruRightItems : m_mruLeftItems;
        size_t& idx = m_mruFocusRightCol ? m_mruRightIdx : m_mruLeftIdx;
        if (!list.empty()) {
            if (reverse) {
                idx = (idx == 0) ? (list.size() - 1) : (idx - 1);
            } else {
                idx = (idx + 1) % list.size();
            }
        }
    }
    if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
}

void Window::CommitMruSwitcher() {
    if (!m_showMruSwitcher) return;
    m_showMruSwitcher = false;

    const auto& list = m_mruFocusRightCol ? m_mruRightItems : m_mruLeftItems;
    const size_t idx = m_mruFocusRightCol ? m_mruRightIdx : m_mruLeftIdx;
    if (idx < list.size()) {
        const auto& chosen = list[idx];
        if (!m_mruFocusRightCol && chosen.groupIdx >= 0 && chosen.groupIdx < static_cast<int>(m_editorGroups.size()) &&
            chosen.docIdx >= 0 && chosen.docIdx < static_cast<int>(m_editorGroups[chosen.groupIdx].docs.size())) {
            m_focusedGroupIdx = chosen.groupIdx;
            m_editorGroups[chosen.groupIdx].activeDocIdx = chosen.docIdx;
            RecordTabMru(m_editorGroups[chosen.groupIdx].docs[chosen.docIdx]);
            RefreshActiveDocOutlineAndBreadcrumbs();
        } else if (chosen.isSpecialView && !chosen.specialViewType.empty()) {
            OpenSpecialView(chosen.specialViewType, chosen.title);
        }
    }
    if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
}

// =============================================================================
// #4 Split-Editor Lock Scroll & Swap Panes
// =============================================================================

void Window::ToggleSplitLockScroll() {
    m_splitLockScroll = !m_splitLockScroll;
    m_editor.SetSplitLockScroll(m_splitLockScroll);
    if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
}

void Window::SwapSplitPanes() {
    if (m_editorGroups.size() >= 2) {
        int gA = (m_focusedGroupIdx >= 0 && m_focusedGroupIdx < static_cast<int>(m_editorGroups.size())) ? m_focusedGroupIdx : 0;
        int gB = (gA + 1) % static_cast<int>(m_editorGroups.size());
        std::swap(m_editorGroups[gA].docs, m_editorGroups[gB].docs);
        std::swap(m_editorGroups[gA].activeDocIdx, m_editorGroups[gB].activeDocIdx);
        m_focusedGroupIdx = gB;
        UpdateEditorGroupBounds();
        RefreshActiveDocOutlineAndBreadcrumbs();
        if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
    }
}

void Window::SyncSplitScrollFromPane(int srcGroupIdx) {
    if (!m_splitLockScroll || m_isSyncingSplitScroll || m_editorGroups.size() < 2) return;
    if (srcGroupIdx < 0 || srcGroupIdx >= static_cast<int>(m_editorGroups.size())) return;
    const auto& srcGrp = m_editorGroups[srcGroupIdx];
    if (srcGrp.activeDocIdx < 0 || srcGrp.activeDocIdx >= static_cast<int>(srcGrp.docs.size())) return;

    m_isSyncingSplitScroll = true;
    const auto& srcDoc = srcGrp.docs[srcGrp.activeDocIdx];
    const size_t srcTotal = (std::max<size_t>)(1, srcDoc.buffer.GetLineCount());
    for (int g = 0; g < static_cast<int>(m_editorGroups.size()); ++g) {
        if (g == srcGroupIdx) continue;
        auto& dstGrp = m_editorGroups[g];
        if (dstGrp.activeDocIdx < 0 || dstGrp.activeDocIdx >= static_cast<int>(dstGrp.docs.size())) continue;
        auto& dstDoc = dstGrp.docs[dstGrp.activeDocIdx];
        const size_t dstTotal = (std::max<size_t>)(1, dstDoc.buffer.GetLineCount());
        dstDoc.scrollLine = (std::min)(dstTotal - 1, srcDoc.scrollLine);
        dstDoc.smoothScrollOffsetPx = srcDoc.smoothScrollOffsetPx;
        dstDoc.scrollOffsetX = srcDoc.scrollOffsetX;
        (void)srcTotal;
    }
    m_isSyncingSplitScroll = false;
}

// =============================================================================
// #5 Diff Center-Divider Stage / Revert Hunk & Hidden Lines Expansion
// =============================================================================

void Window::StageDiffHunkByIdx(int groupIdx, size_t hunkIdx) {
    if (groupIdx < 0 || groupIdx >= static_cast<int>(m_editorGroups.size())) return;
    auto& grp = m_editorGroups[groupIdx];
    if (grp.activeDocIdx < 0 || grp.activeDocIdx >= static_cast<int>(grp.docs.size())) return;
    auto& doc = grp.docs[grp.activeDocIdx];
    if (!doc.isDiffView || doc.isMultiFileDiff || hunkIdx >= doc.diffHunks.size()) return;
    if (!m_drawer.HasOpenFolder() || !m_drawer.IsGitRepo() || doc.filePath.empty()) return;

    std::error_code relEc;
    auto rel = std::filesystem::relative(doc.filePath, m_drawer.GetOpenFolderPath(), relEc);
    if (relEc || rel.empty()) return;
    std::wstring relPath = rel.wstring();
    for (auto& ch : relPath) { if (ch == L'\\') ch = L'/'; }

    const std::string patch = git::GitWorkflowEngine::BuildUnifiedHunkPatch(
        relPath, doc.diffOriginalBuffer, doc.buffer, doc.diffHunks[hunkIdx]);
    if (!patch.empty()) {
        m_drawer.StageHunkPatchAsync(patch, doc.isDiffStagedMode);
    }
}

void Window::RevertDiffHunkByIdx(int groupIdx, size_t hunkIdx) {
    if (groupIdx < 0 || groupIdx >= static_cast<int>(m_editorGroups.size())) return;
    auto& grp = m_editorGroups[groupIdx];
    if (grp.activeDocIdx < 0 || grp.activeDocIdx >= static_cast<int>(grp.docs.size())) return;
    auto& doc = grp.docs[grp.activeDocIdx];
    if (!doc.isDiffView || doc.isMultiFileDiff || doc.isDiffRightReadOnly || hunkIdx >= doc.diffHunks.size()) return;

    const auto& h = doc.diffHunks[hunkIdx];
    std::vector<std::wstring> origSlice;
    const size_t lMax = doc.diffOriginalBuffer.GetLineCount();
    for (size_t i = 0; i < h.leftCount && (h.leftStart + i) < lMax; ++i) {
        origSlice.push_back(doc.diffOriginalBuffer.GetLine(h.leftStart + i));
    }
    doc.buffer.ReplaceLineSlice(h.rightStart, h.rightCount, origSlice);
    MarkDocumentModified(&doc);
    ComputeDiffHunks(doc);
    if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
}

void Window::HandleMultiDiffHiddenBannerClick(editor::OpenDocument& doc, size_t hitIdx) {
    if (hitIdx >= doc.multiDiffHiddenBannerHits.size()) return;
    doc.expandedMultiDiffHiddenKeys.insert(doc.multiDiffHiddenBannerHits[hitIdx].key);
    if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
}

// =============================================================================
// #6 Git Commit Graph Two-Commit Async Diff Comparison
// =============================================================================

void Window::OpenTwoCommitDiffAsync(const std::wstring& hashA, const std::wstring& hashB) {
    if (hashA.empty() || hashB.empty() || hashA == hashB) return;

    const std::wstring sA = hashA.substr(0, (std::min<size_t>)(7, hashA.size()));
    const std::wstring sB = hashB.substr(0, (std::min<size_t>)(7, hashB.size()));
    const std::wstring pairTag = sA + L".." + sB;

    auto& group = GetActiveGroup();
    for (size_t i = 0; i < group.docs.size(); ++i) {
        if (group.docs[i].isMultiFileDiff && group.docs[i].commitHash == pairTag) {
            group.activeDocIdx = static_cast<int>(i);
            InvalidateRect(m_hwnd, nullptr, FALSE);
            return;
        }
    }

    const uint64_t gen = ++m_commitDiffGenCounter;
    editor::OpenDocument newDoc;
    newDoc.fileName = pairTag + L" (Comparing...)";
    newDoc.diffOriginalTitle = sA;
    newDoc.diffWorkingTitle = sB;
    newDoc.isPreview = false;
    newDoc.isDirty = false;
    newDoc.isSpecialView = false;
    newDoc.isDiffView = true;
    newDoc.isMultiFileDiff = true;
    newDoc.isMultiFileDiffLoading = true;
    newDoc.diffLoadGen = gen;
    newDoc.isDiffLeftReadOnly = true;
    newDoc.isDiffRightReadOnly = true;
    newDoc.commitHash = pairTag;
    newDoc.commitMessage = L"Compare " + sA + L" .. " + sB;

    group.docs.push_back(std::move(newDoc));
    group.activeDocIdx = static_cast<int>(group.docs.size() - 1);
    UpdateDrawerErrorFiles();
    if (m_hwnd) SetTimer(m_hwnd, m_animTimerId, 16, nullptr);
    InvalidateRect(m_hwnd, nullptr, FALSE);

    std::wstring repoDir = m_drawer.GetOpenFolderPath();
    if (repoDir.empty()) repoDir = L".";

    std::thread([this, hwnd = GetMainPostHwnd(), gen, hashA, hashB, pairTag, repoDir]() {
        try {
            if (m_isDestroying.load()) return;
            auto listRes = ui::RunGitCmd(L"diff --name-status " + hashA + L" " + hashB, repoDir);
            std::vector<editor::OpenDocument::MultiFileDiffEntry> entries;
            if (listRes.exitCode == 0) {
                std::wstringstream ss(listRes.output);
                std::wstring row;
                size_t fileCount = 0;
                while (std::getline(ss, row) && fileCount < 80) {
                    while (!row.empty() && (row.back() == L'\r' || row.back() == L'\n')) row.pop_back();
                    if (row.size() < 3) continue;
                    size_t tab1 = row.find(L'\t');
                    if (tab1 == std::wstring::npos) continue;
                    std::wstring st = row.substr(0, 1);
                    std::wstring path = row.substr(tab1 + 1);
                    size_t tab2 = path.find(L'\t');
                    if (tab2 != std::wstring::npos) path = path.substr(tab2 + 1); // rename target
                    if (path.empty()) continue;
                    ++fileCount;

                    std::wstring gitRel = path;
                    for (auto& c : gitRel) { if (c == L'\\') c = L'/'; }

                    editor::OpenDocument::MultiFileDiffEntry entry;
                    entry.filePath = path;
                    size_t sl = path.find_last_of(L"\\/");
                    entry.fileName = (sl != std::wstring::npos) ? path.substr(sl + 1) : path;
                    entry.relDir = (sl != std::wstring::npos) ? path.substr(0, sl) : L"";
                    entry.status = st;

                    if (st != L"A") {
                        auto rA = ui::RunGitCmd(L"show " + hashA + L":\"" + gitRel + L"\"", repoDir);
                        if (rA.exitCode == 0) entry.originalBuffer.SetText(rA.output);
                    }
                    if (st != L"D") {
                        auto rB = ui::RunGitCmd(L"show " + hashB + L":\"" + gitRel + L"\"", repoDir);
                        if (rB.exitCode == 0) entry.workingBuffer.SetText(rB.output);
                    }

                    editor::OpenDocument tempDoc;
                    tempDoc.diffOriginalBuffer = entry.originalBuffer;
                    tempDoc.buffer = entry.workingBuffer;
                    ComputeDiffHunks(tempDoc);
                    entry.addedLines = std::move(tempDoc.diffAddedLines);
                    entry.modifiedLines = std::move(tempDoc.diffModifiedLines);
                    entry.deletedLines = std::move(tempDoc.diffDeletedLines);
                    entry.hunks = std::move(tempDoc.diffHunks);
                    entries.push_back(std::move(entry));
                }
            }

            if (m_isDestroying.load()) return;
            PendingCommitDiffResult pending;
            pending.generation = gen;
            pending.commitHash = pairTag;
            pending.commitMsg = L"Compare Commits";
            pending.entries = std::move(entries);
            {
                std::lock_guard<std::mutex> lk(m_commitDiffMutex);
                m_pendingCommitDiffs.push_back(std::move(pending));
            }
            if (hwnd && IsWindow(hwnd)) {
                PostMessageW(hwnd, WM_USER + 228, 0, 0);
            }
        } catch (...) {}
    }).detach();
}

// =============================================================================
// #8 CSS Custom Property (var(--token)) Async Indexing & Definition Jump
// =============================================================================

void Window::RefreshCssCustomPropertiesAsync() {
    if (!m_drawer.HasOpenFolder()) return;
    std::wstring root = m_drawer.GetOpenFolderPath();
    const uint64_t gen = ++m_cssIndexGen;
    HWND hwnd = GetMainPostHwnd();

    std::thread([this, hwnd, root, gen]() {
        try {
            if (m_isDestroying.load()) return;
            auto rawMap = editor::CssTokenIndexEngine::IndexWorkspace(root);
            if (m_isDestroying.load() || gen != m_cssIndexGen.load()) return;

            std::unordered_map<std::wstring, ui::EditorCanvas::WorkspaceCssVarEntry> converted;
            converted.reserve(rawMap.size());
            for (auto& [k, v] : rawMap) {
                ui::EditorCanvas::WorkspaceCssVarEntry dst;
                dst.lightColor = v.lightColor;
                dst.darkColor = v.darkColor;
                dst.hasDark = v.hasDarkColor;
                dst.rawLight = v.lightRaw;
                dst.rawDark = v.darkRaw;
                dst.defFilePath = v.defFilePath;
                dst.defLine0 = v.defLine0;
                converted.emplace(k, std::move(dst));
            }
            ui::EditorCanvas::SetWorkspaceCssTokens(std::move(converted));
            if (hwnd && IsWindow(hwnd)) {
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        } catch (...) {}
    }).detach();
}

bool Window::TryJumpToCssCustomPropertyAt(const std::wstring& varName) {
    ui::EditorCanvas::WorkspaceCssVarEntry entry;
    if (!ui::EditorCanvas::TryLookupWorkspaceCssToken(varName, entry)) return false;
    if (entry.defFilePath.empty()) return false;
    JumpToFileAndLocation(entry.defFilePath, entry.defLine0, 0);
    return true;
}

// =============================================================================
// #9 .http / .rest CodeLens -> ApiTesterView & Async WinHTTP Execution
// =============================================================================

void Window::ExecuteHttpRequestAtLine(int groupIdx, size_t bufferLine, bool openInTester) {
    if (groupIdx < 0 || groupIdx >= static_cast<int>(m_editorGroups.size())) return;
    auto& grp = m_editorGroups[groupIdx];
    if (grp.activeDocIdx < 0 || grp.activeDocIdx >= static_cast<int>(grp.docs.size())) return;
    auto& doc = grp.docs[grp.activeDocIdx];

    auto requests = editor::HttpFileEngine::ParseBuffer(doc.buffer);
    const editor::ParsedHttpRequest* targetReq = nullptr;
    for (const auto& r : requests) {
        if (r.codeLensLine0 == bufferLine) {
            targetReq = &r;
            break;
        }
    }
    if (!targetReq) return;

    auto envVars = targetReq->fileVars;
    for (const auto& [k, v] : m_editor.GetApiTesterView().BuildEnvironmentVariableMap()) {
        envVars[k] = v;
    }
    const std::wstring resolvedUrl = editor::HttpFileEngine::SubstituteVariables(targetReq->rawUrl, envVars);
    std::vector<std::pair<std::wstring, std::wstring>> resolvedHeaders;
    for (const auto& h : targetReq->headers) {
        resolvedHeaders.emplace_back(h.key, editor::HttpFileEngine::SubstituteVariables(h.value, envVars));
    }
    const std::wstring resolvedBody = editor::HttpFileEngine::SubstituteVariables(targetReq->body, envVars);

    if (openInTester) {
        m_editor.GetApiTesterView().OpenFromHttpBlock(targetReq->method, resolvedUrl, resolvedHeaders, resolvedBody, nullptr);
        OpenSpecialView(L"api", L"API Tester");
    }

    doc.httpInlineResults[bufferLine] = { 0, 0.0, false, true, L"Sending..." };
    if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);

    auto reqCopy = m_editor.GetApiTesterView().BuildSessionFromHttpBlock(
        targetReq->method, resolvedUrl, resolvedHeaders, resolvedBody);
    const std::wstring dKey = Wave2DocKey(doc);
    HWND hwnd = GetMainPostHwnd();
    const std::wstring methodCopy = targetReq->method;

    std::thread([this, hwnd, dKey, bufferLine, openInTester, methodCopy, resolvedUrl, resolvedHeaders, resolvedBody, reqCopy]() mutable {
        ui::ApiResponseData resp = m_editor.GetApiTesterView().ExecuteExternalSessionBlocking(reqCopy);
        auto* payload = new PendingHttpBlockExecResult();
        payload->docKey = std::move(dKey);
        payload->bufferLine = bufferLine;
        payload->openInTester = openInTester;
        payload->methodStr = std::move(methodCopy);
        payload->resolvedUrl = std::move(resolvedUrl);
        payload->headers = std::move(resolvedHeaders);
        payload->body = std::move(resolvedBody);
        payload->response = std::move(resp);
        if (!hwnd || !IsWindow(hwnd) || !PostMessageW(hwnd, WM_USER + 246, 0, reinterpret_cast<LPARAM>(payload))) {
            delete payload;
        }
    }).detach();
}

void Window::CopyHttpRequestAsCurlAtLine(int groupIdx, size_t bufferLine) {
    if (groupIdx < 0 || groupIdx >= static_cast<int>(m_editorGroups.size())) return;
    auto& grp = m_editorGroups[groupIdx];
    if (grp.activeDocIdx < 0 || grp.activeDocIdx >= static_cast<int>(grp.docs.size())) return;
    const auto& doc = grp.docs[grp.activeDocIdx];

    auto requests = editor::HttpFileEngine::ParseBuffer(doc.buffer);
    for (const auto& r : requests) {
        if (r.codeLensLine0 == bufferLine) {
            auto envVars = m_editor.GetApiTesterView().BuildEnvironmentVariableMap();
            const std::wstring curl = editor::HttpFileEngine::BuildCurlCommand(r, envVars);
            CopyTextToSystemClipboard(curl, doc.filePath);
            break;
        }
    }
}

void Window::HandleAsyncHttpBlockComplete(LPARAM lParam) {
    std::unique_ptr<PendingHttpBlockExecResult> pRes(reinterpret_cast<PendingHttpBlockExecResult*>(lParam));
    if (!pRes || m_isDestroying.load()) return;

    wchar_t buf[128]{};
    if (pRes->response.isError || pRes->response.statusCode == 0) {
        swprintf_s(buf, L"ERR · %.0fms", pRes->response.timeMs);
    } else {
        swprintf_s(buf, L"%d %s · %.0fms",
                   pRes->response.statusCode,
                   pRes->response.statusText.c_str(),
                   pRes->response.timeMs);
    }

    for (auto& grp : m_editorGroups) {
        for (auto& d : grp.docs) {
            if (Wave2DocKey(d) == pRes->docKey) {
                auto& badge = d.httpInlineResults[pRes->bufferLine];
                badge.inFlight = false;
                badge.isError = pRes->response.isError;
                badge.statusCode = pRes->response.statusCode;
                badge.timeMs = pRes->response.timeMs;
                badge.summary = buf;
            }
        }
    }

    if (pRes->openInTester) {
        m_editor.GetApiTesterView().OpenFromHttpBlock(
            pRes->methodStr, pRes->resolvedUrl, pRes->headers, pRes->body, &pRes->response);
    }
    if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
}

// =============================================================================
// #12 Floating Inline Regex Quick-Test Pill & Live Evaluation Overlay (Alt+R)
// =============================================================================

void Window::OpenRegexQuickTestAtCaret(const std::wstring& initialPattern, const std::wstring& initialFlags) {
    std::wstring pat = initialPattern;
    std::wstring flg = initialFlags;
    if (pat.empty()) {
        if (const auto* pDoc = GetActiveDoc()) {
            const auto cur = pDoc->buffer.GetCursor();
            if (cur.line < pDoc->buffer.GetLineCount()) {
                auto det = editor::RegexLabEngine::DetectAt(pDoc->buffer.GetLine(cur.line), cur.line, cur.col);
                if (det.valid) {
                    pat = det.pattern;
                    flg = det.flags;
                }
            }
        }
    }
    if (pat.empty() && !m_editor.GetRegexTestPattern().empty()) {
        pat = m_editor.GetRegexTestPattern();
        flg = m_editor.GetRegexTestFlags();
    }
    if (pat.empty()) {
        pat = L"([a-zA-Z0-9._%+-]+)@([a-zA-Z0-9.-]+)\\.[a-zA-Z]{2,}";
        flg = L"gi";
    }
    m_regexPattern = std::move(pat);
    m_regexFlags = std::move(flg);
    m_regexFocusField = 2;
    m_regexEvalResult = editor::RegexLabEngine::Evaluate(m_regexPattern, m_regexFlags, m_regexSampleText);
    m_showRegexTestPopover = true;
    if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
}

bool Window::IsAnyWave2ModalOpen() const noexcept {
    return m_showMruSwitcher || m_showRegexTestPopover;
}

LPCWSTR Window::GetWave2CursorForPoint(POINT clientPt) const noexcept {
    if (m_showMruSwitcher) {
        for (const auto& e : m_mruLeftItems) {
            if (Wave2InRectF(clientPt, e.bounds)) return IDC_HAND;
        }
        for (const auto& e : m_mruRightItems) {
            if (Wave2InRectF(clientPt, e.bounds)) return IDC_HAND;
        }
        if (Wave2InRectF(clientPt, m_rcMruCard)) return IDC_ARROW;
    }
    if (m_showRegexTestPopover) {
        if (Wave2InRectF(clientPt, m_rcRegexCloseBtn) || Wave2InRectF(clientPt, m_rcRegexCopyBtn)) return IDC_HAND;
        if (Wave2InRectF(clientPt, m_rcRegexPatternBox) || Wave2InRectF(clientPt, m_rcRegexFlagsBox) || Wave2InRectF(clientPt, m_rcRegexSampleBox)) {
            return IDC_IBEAM;
        }
        if (Wave2InRectF(clientPt, m_rcRegexCard)) return IDC_ARROW;
    }
    if (Wave2InRectF(clientPt, m_editor.GetRegexTestPillBounds())) return IDC_HAND;
    return nullptr;
}

void Window::RenderWave2Overlays(ID2D1RenderTarget* pRT, float clientW, float clientH) {
    if (!pRT) return;
    auto& theme = m_theme;
    IDWriteFactory* pDWrite = theme.dwriteFactory.Get();
    IDWriteTextFormat* uiFmt = theme.fontMenuItem ? theme.fontMenuItem.Get() : theme.fontCode.Get();
    IDWriteTextFormat* badgeFmt = theme.fontBadge ? theme.fontBadge.Get() : uiFmt;
    IDWriteTextFormat* codeFmt = theme.fontCode ? theme.fontCode.Get() : uiFmt;
    const bool dark = theme.IsDarkMode();

    // -------------------------------------------------------------------------
    // #2 MRU Switcher Card Overlay
    // -------------------------------------------------------------------------
    if (m_showMruSwitcher) {
        const float cardW = (std::min)(clientW - 40.0f, m_config.ScaleF(640.0f));
        const float rowH = m_config.ScaleF(30.0f);
        const size_t maxRows = (std::max<size_t>)(4, (std::min<size_t>)(12, (std::max)(m_mruLeftItems.size(), m_mruRightItems.size())));
        const float cardH = m_config.ScaleF(52.0f) + static_cast<float>(maxRows) * rowH + m_config.ScaleF(16.0f);
        const float cx = (clientW - cardW) * 0.5f;
        const float cy = (std::max)(m_config.ScaleF(56.0f), (clientH - cardH) * 0.32f);
        m_rcMruCard = D2D1::RectF(cx, cy, cx + cardW, cy + cardH);

        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> scrimBr, bgBr, rimBr, hdrBr, selBgBr, titleBr, subBr;
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.34f), &scrimBr);
        pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.11f, 0.13f, 0.17f, 0.98f) : D2D1::ColorF(0.98f, 0.99f, 1.0f, 0.99f), &bgBr);
        pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.28f, 0.34f, 0.45f, 0.85f) : D2D1::ColorF(0.72f, 0.78f, 0.88f, 0.95f), &rimBr);
        pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.56f, 0.65f, 0.78f, 0.90f) : D2D1::ColorF(0.32f, 0.40f, 0.52f, 0.90f), &hdrBr);
        pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.18f, 0.34f, 0.60f, 0.78f) : D2D1::ColorF(0.84f, 0.91f, 0.99f, 0.95f), &selBgBr);
        pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.93f, 0.95f, 0.98f, 1.0f) : D2D1::ColorF(0.10f, 0.12f, 0.16f, 1.0f), &titleBr);
        pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.55f, 0.61f, 0.70f, 0.90f) : D2D1::ColorF(0.42f, 0.48f, 0.56f, 0.90f), &subBr);

        if (scrimBr) pRT->FillRectangle(D2D1::RectF(0.0f, 0.0f, clientW, clientH), scrimBr.Get());
        D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(m_rcMruCard, m_config.ScaleF(10.0f), m_config.ScaleF(10.0f));
        if (bgBr) pRT->FillRoundedRectangle(rrc, bgBr.Get());
        if (rimBr) pRT->DrawRoundedRectangle(rrc, rimBr.Get(), 1.2f);

        const float midX = cx + cardW * 0.58f;
        pRT->DrawLine(D2D1::Point2F(midX, cy + m_config.ScaleF(12.0f)),
                      D2D1::Point2F(midX, m_rcMruCard.bottom - m_config.ScaleF(12.0f)),
                      rimBr.Get(), 1.0f);

        DrawWave2TextClipped(pRT, pDWrite, badgeFmt, L"RECENT EDITORS (Ctrl+Tab)",
                             D2D1::RectF(cx + m_config.ScaleF(16.0f), cy + m_config.ScaleF(12.0f), midX - m_config.ScaleF(10.0f), cy + m_config.ScaleF(32.0f)),
                             hdrBr.Get());
        DrawWave2TextClipped(pRT, pDWrite, badgeFmt, L"WORKBENCH VIEWS (←/→)",
                             D2D1::RectF(midX + m_config.ScaleF(14.0f), cy + m_config.ScaleF(12.0f), m_rcMruCard.right - m_config.ScaleF(14.0f), cy + m_config.ScaleF(32.0f)),
                             hdrBr.Get());

        float ly = cy + m_config.ScaleF(38.0f);
        for (size_t i = 0; i < m_mruLeftItems.size() && i < maxRows; ++i) {
            D2D1_RECT_F rcRow = D2D1::RectF(cx + m_config.ScaleF(10.0f), ly, midX - m_config.ScaleF(10.0f), ly + rowH);
            m_mruLeftItems[i].bounds = rcRow;
            if (!m_mruFocusRightCol && i == m_mruLeftIdx && selBgBr) {
                pRT->FillRoundedRectangle(D2D1::RoundedRect(rcRow, m_config.ScaleF(6.0f), m_config.ScaleF(6.0f)), selBgBr.Get());
            }
            DrawWave2TextClipped(pRT, pDWrite, uiFmt, m_mruLeftItems[i].title,
                                 D2D1::RectF(rcRow.left + m_config.ScaleF(10.0f), rcRow.top, rcRow.right - m_config.ScaleF(10.0f), rcRow.bottom),
                                 titleBr.Get());
            ly += rowH;
        }

        float ry = cy + m_config.ScaleF(38.0f);
        for (size_t i = 0; i < m_mruRightItems.size() && i < maxRows; ++i) {
            D2D1_RECT_F rcRow = D2D1::RectF(midX + m_config.ScaleF(10.0f), ry, m_rcMruCard.right - m_config.ScaleF(10.0f), ry + rowH);
            m_mruRightItems[i].bounds = rcRow;
            if (m_mruFocusRightCol && i == m_mruRightIdx && selBgBr) {
                pRT->FillRoundedRectangle(D2D1::RoundedRect(rcRow, m_config.ScaleF(6.0f), m_config.ScaleF(6.0f)), selBgBr.Get());
            }
            DrawWave2TextClipped(pRT, pDWrite, uiFmt, m_mruRightItems[i].title,
                                 D2D1::RectF(rcRow.left + m_config.ScaleF(10.0f), rcRow.top, rcRow.right - m_config.ScaleF(10.0f), rcRow.bottom),
                                 titleBr.Get());
            ry += rowH;
        }
    }

    // -------------------------------------------------------------------------
    // #12 Regex Quick-Test Popover Overlay
    // -------------------------------------------------------------------------
    if (m_showRegexTestPopover) {
        const float cardW = (std::min)(clientW - 40.0f, m_config.ScaleF(520.0f));
        const float cardH = m_config.ScaleF(250.0f);
        const float cx = (std::min)(clientW - cardW - m_config.ScaleF(16.0f), (std::max)(m_config.ScaleF(16.0f), (clientW - cardW) * 0.5f));
        const float cy = (std::min)(clientH - cardH - m_config.ScaleF(40.0f), m_config.ScaleF(86.0f));
        m_rcRegexCard = D2D1::RectF(cx, cy, cx + cardW, cy + cardH);

        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bgBr, rimBr, inputBgBr, focusRimBr, txtBr, mutBr, greenBr, errBr;
        pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.11f, 0.13f, 0.17f, 0.98f) : D2D1::ColorF(0.98f, 0.99f, 1.0f, 0.99f), &bgBr);
        pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.28f, 0.34f, 0.45f, 0.85f) : D2D1::ColorF(0.72f, 0.78f, 0.88f, 0.95f), &rimBr);
        pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.07f, 0.08f, 0.11f, 1.0f) : D2D1::ColorF(0.93f, 0.95f, 0.98f, 1.0f), &inputBgBr);
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.26f, 0.58f, 0.98f, 0.95f), &focusRimBr);
        pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.92f, 0.94f, 0.98f, 1.0f) : D2D1::ColorF(0.10f, 0.12f, 0.16f, 1.0f), &txtBr);
        pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.56f, 0.62f, 0.70f, 0.92f) : D2D1::ColorF(0.42f, 0.48f, 0.56f, 0.92f), &mutBr);
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.18f, 0.78f, 0.46f, 0.34f), &greenBr);
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.38f, 0.40f, 0.95f), &errBr);

        D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(m_rcRegexCard, m_config.ScaleF(8.0f), m_config.ScaleF(8.0f));
        if (bgBr) pRT->FillRoundedRectangle(rrc, bgBr.Get());
        if (rimBr) pRT->DrawRoundedRectangle(rrc, rimBr.Get(), 1.2f);

        DrawWave2TextClipped(pRT, pDWrite, badgeFmt, L"REGEX QUICK TEST LAB (Alt+R)",
                             D2D1::RectF(cx + m_config.ScaleF(14.0f), cy + m_config.ScaleF(10.0f), cx + cardW - m_config.ScaleF(130.0f), cy + m_config.ScaleF(28.0f)),
                             mutBr.Get());
        m_rcRegexCopyBtn = D2D1::RectF(cx + cardW - m_config.ScaleF(112.0f), cy + m_config.ScaleF(8.0f),
                                        cx + cardW - m_config.ScaleF(36.0f), cy + m_config.ScaleF(28.0f));
        m_rcRegexCloseBtn = D2D1::RectF(cx + cardW - m_config.ScaleF(30.0f), cy + m_config.ScaleF(8.0f),
                                         cx + cardW - m_config.ScaleF(10.0f), cy + m_config.ScaleF(28.0f));
        if (inputBgBr) {
            pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcRegexCopyBtn, 4.0f, 4.0f), inputBgBr.Get());
            pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcRegexCloseBtn, 4.0f, 4.0f), inputBgBr.Get());
        }
        DrawWave2TextClipped(pRT, pDWrite, badgeFmt, L"Copy Pattern", m_rcRegexCopyBtn, txtBr.Get(), true);
        DrawWave2TextClipped(pRT, pDWrite, badgeFmt, L"×", m_rcRegexCloseBtn, txtBr.Get(), true);

        const float padX = m_config.ScaleF(14.0f);
        m_rcRegexPatternBox = D2D1::RectF(cx + padX, cy + m_config.ScaleF(38.0f), cx + cardW - m_config.ScaleF(90.0f), cy + m_config.ScaleF(66.0f));
        m_rcRegexFlagsBox = D2D1::RectF(cx + cardW - m_config.ScaleF(82.0f), cy + m_config.ScaleF(38.0f), cx + cardW - padX, cy + m_config.ScaleF(66.0f));
        if (inputBgBr) {
            pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcRegexPatternBox, 4.0f, 4.0f), inputBgBr.Get());
            pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcRegexFlagsBox, 4.0f, 4.0f), inputBgBr.Get());
        }
        pRT->DrawRoundedRectangle(D2D1::RoundedRect(m_rcRegexPatternBox, 4.0f, 4.0f),
                                  (m_regexFocusField == 0) ? focusRimBr.Get() : rimBr.Get(), 1.0f);
        pRT->DrawRoundedRectangle(D2D1::RoundedRect(m_rcRegexFlagsBox, 4.0f, 4.0f),
                                  (m_regexFocusField == 1) ? focusRimBr.Get() : rimBr.Get(), 1.0f);
        DrawWave2TextClipped(pRT, pDWrite, codeFmt, L"/" + m_regexPattern + L"/",
                             D2D1::RectF(m_rcRegexPatternBox.left + 8.0f, m_rcRegexPatternBox.top, m_rcRegexPatternBox.right - 8.0f, m_rcRegexPatternBox.bottom), txtBr.Get());
        DrawWave2TextClipped(pRT, pDWrite, codeFmt, m_regexFlags.empty() ? L"flags" : m_regexFlags,
                             D2D1::RectF(m_rcRegexFlagsBox.left + 8.0f, m_rcRegexFlagsBox.top, m_rcRegexFlagsBox.right - 8.0f, m_rcRegexFlagsBox.bottom),
                             m_regexFlags.empty() ? mutBr.Get() : txtBr.Get());

        DrawWave2TextClipped(pRT, pDWrite, badgeFmt, L"SAMPLE TEXT (Tab to switch box, type to test live)",
                             D2D1::RectF(cx + padX, cy + m_config.ScaleF(74.0f), cx + cardW - padX, cy + m_config.ScaleF(90.0f)), mutBr.Get());
        m_rcRegexSampleBox = D2D1::RectF(cx + padX, cy + m_config.ScaleF(92.0f), cx + cardW - padX, cy + m_config.ScaleF(128.0f));
        if (inputBgBr) pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcRegexSampleBox, 4.0f, 4.0f), inputBgBr.Get());
        pRT->DrawRoundedRectangle(D2D1::RoundedRect(m_rcRegexSampleBox, 4.0f, 4.0f),
                                  (m_regexFocusField == 2) ? focusRimBr.Get() : rimBr.Get(), 1.0f);

        // Highlight matched spans inside sample text
        if (m_regexEvalResult.validPattern && !m_regexEvalResult.matches.empty() && greenBr) {
            float charW = m_config.ScaleF(7.6f);
            if (pDWrite && codeFmt) {
                Microsoft::WRL::ComPtr<IDWriteTextLayout> mLay;
                if (SUCCEEDED(pDWrite->CreateTextLayout(L"M", 1, codeFmt, 100.0f, 30.0f, &mLay)) && mLay) {
                    DWRITE_TEXT_METRICS tm{};
                    if (SUCCEEDED(mLay->GetMetrics(&tm))) charW = tm.widthIncludingTrailingWhitespace;
                }
            }
            for (const auto& m : m_regexEvalResult.matches) {
                float mx1 = m_rcRegexSampleBox.left + 8.0f + static_cast<float>(m.start) * charW;
                float mx2 = mx1 + static_cast<float>((std::max<size_t>)(1, m.length)) * charW;
                D2D1_RECT_F rcHl = D2D1::RectF(mx1, m_rcRegexSampleBox.top + 5.0f,
                                                (std::min)(m_rcRegexSampleBox.right - 4.0f, mx2), m_rcRegexSampleBox.bottom - 5.0f);
                if (rcHl.right > rcHl.left) pRT->FillRoundedRectangle(D2D1::RoundedRect(rcHl, 3.0f, 3.0f), greenBr.Get());
            }
        }
        DrawWave2TextClipped(pRT, pDWrite, codeFmt, m_regexSampleText,
                             D2D1::RectF(m_rcRegexSampleBox.left + 8.0f, m_rcRegexSampleBox.top, m_rcRegexSampleBox.right - 8.0f, m_rcRegexSampleBox.bottom),
                             txtBr.Get());

        // Summary + Capture Groups ($1..$9)
        std::wstring summary;
        if (!m_regexEvalResult.validPattern) {
            summary = L"Regex Error: " + m_regexEvalResult.errorMessage;
        } else {
            summary = std::to_wstring(m_regexEvalResult.matches.size()) +
                      (m_regexEvalResult.matches.size() == 1 ? L" match" : L" matches");
            if (!m_regexEvalResult.matches.empty()) {
                summary += L"  |  [0]: \"" + m_regexEvalResult.matches[0].fullMatch + L"\"";
                for (size_t gi = 0; gi < m_regexEvalResult.matches[0].groups.size() && gi < 5; ++gi) {
                    summary += L"  $" + std::to_wstring(gi + 1) + L"=\"" + m_regexEvalResult.matches[0].groups[gi] + L"\"";
                }
            }
        }
        DrawWave2TextClipped(pRT, pDWrite, codeFmt, summary,
                             D2D1::RectF(cx + padX, cy + m_config.ScaleF(140.0f), cx + cardW - padX, m_rcRegexCard.bottom - m_config.ScaleF(14.0f)),
                             m_regexEvalResult.validPattern ? txtBr.Get() : errBr.Get());
    }
}

bool Window::HandleWave2MouseDown(POINT clientPt) {
    if (m_showMruSwitcher) {
        for (size_t i = 0; i < m_mruLeftItems.size(); ++i) {
            if (Wave2InRectF(clientPt, m_mruLeftItems[i].bounds)) {
                m_mruFocusRightCol = false;
                m_mruLeftIdx = i;
                CommitMruSwitcher();
                return true;
            }
        }
        for (size_t i = 0; i < m_mruRightItems.size(); ++i) {
            if (Wave2InRectF(clientPt, m_mruRightItems[i].bounds)) {
                m_mruFocusRightCol = true;
                m_mruRightIdx = i;
                CommitMruSwitcher();
                return true;
            }
        }
        m_showMruSwitcher = false;
        if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
        return true;
    }

    if (m_showRegexTestPopover) {
        if (Wave2InRectF(clientPt, m_rcRegexCloseBtn) || !Wave2InRectF(clientPt, m_rcRegexCard)) {
            m_showRegexTestPopover = false;
            if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
            return true;
        }
        if (Wave2InRectF(clientPt, m_rcRegexCopyBtn)) {
            CopyTextToSystemClipboard(L"/" + m_regexPattern + L"/" + m_regexFlags);
            return true;
        }
        if (Wave2InRectF(clientPt, m_rcRegexPatternBox)) { m_regexFocusField = 0; InvalidateRect(m_hwnd, nullptr, FALSE); return true; }
        if (Wave2InRectF(clientPt, m_rcRegexFlagsBox))   { m_regexFocusField = 1; InvalidateRect(m_hwnd, nullptr, FALSE); return true; }
        if (Wave2InRectF(clientPt, m_rcRegexSampleBox))  { m_regexFocusField = 2; InvalidateRect(m_hwnd, nullptr, FALSE); return true; }
        return true;
    }

    if (Wave2InRectF(clientPt, m_editor.GetRegexTestPillBounds())) {
        OpenRegexQuickTestAtCaret(m_editor.GetRegexTestPattern(), m_editor.GetRegexTestFlags());
        return true;
    }

    return false;
}

bool Window::HandleWave2MouseMove(POINT clientPt, WPARAM /*wParam*/) {
    if (m_showMruSwitcher) {
        for (size_t i = 0; i < m_mruLeftItems.size(); ++i) {
            if (Wave2InRectF(clientPt, m_mruLeftItems[i].bounds)) {
                m_mruFocusRightCol = false;
                m_mruLeftIdx = i;
                if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
                return true;
            }
        }
        for (size_t i = 0; i < m_mruRightItems.size(); ++i) {
            if (Wave2InRectF(clientPt, m_mruRightItems[i].bounds)) {
                m_mruFocusRightCol = true;
                m_mruRightIdx = i;
                if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
                return true;
            }
        }
        return true;
    }
    return false;
}

bool Window::HandleWave2MouseWheel(POINT /*clientPt*/, short /*delta*/) {
    return m_showMruSwitcher || m_showRegexTestPopover;
}

bool Window::HandleWave2KeyDown(WPARAM wParam) {
    if (m_showMruSwitcher) {
        if (wParam == VK_ESCAPE) {
            m_showMruSwitcher = false;
            if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
            return true;
        }
        if (wParam == VK_RETURN) {
            CommitMruSwitcher();
            return true;
        }
        if (wParam == VK_LEFT || wParam == VK_RIGHT) {
            if (!m_mruFocusRightCol && !m_mruRightItems.empty()) m_mruFocusRightCol = true;
            else if (m_mruFocusRightCol && !m_mruLeftItems.empty()) m_mruFocusRightCol = false;
            if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
            return true;
        }
        if (wParam == VK_UP || wParam == VK_DOWN) {
            auto& list = m_mruFocusRightCol ? m_mruRightItems : m_mruLeftItems;
            size_t& idx = m_mruFocusRightCol ? m_mruRightIdx : m_mruLeftIdx;
            if (!list.empty()) {
                if (wParam == VK_UP) idx = (idx == 0) ? (list.size() - 1) : (idx - 1);
                else idx = (idx + 1) % list.size();
            }
            if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
            return true;
        }
        return false;
    }

    if (m_showRegexTestPopover) {
        if (wParam == VK_ESCAPE) {
            m_showRegexTestPopover = false;
            if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
            return true;
        }
        if (wParam == VK_TAB) {
            m_regexFocusField = (m_regexFocusField + 1) % 3;
            if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
            return true;
        }
        if (wParam == VK_BACK) {
            std::wstring* target = (m_regexFocusField == 0) ? &m_regexPattern
                                 : ((m_regexFocusField == 1) ? &m_regexFlags : &m_regexSampleText);
            if (!target->empty()) {
                target->pop_back();
                m_regexEvalResult = editor::RegexLabEngine::Evaluate(m_regexPattern, m_regexFlags, m_regexSampleText);
                if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
            }
            return true;
        }
        return true;
    }

    return false;
}

bool Window::HandleWave2Char(wchar_t ch) {
    if (m_showRegexTestPopover) {
        if (ch >= 32) {
            std::wstring* target = (m_regexFocusField == 0) ? &m_regexPattern
                                 : ((m_regexFocusField == 1) ? &m_regexFlags : &m_regexSampleText);
            target->push_back(ch);
            m_regexEvalResult = editor::RegexLabEngine::Evaluate(m_regexPattern, m_regexFlags, m_regexSampleText);
            if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
        }
        return true;
    }
    return m_showMruSwitcher;
}

} // namespace phide::app
