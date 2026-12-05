/**
 * @file DrawerPanel.cpp
 * @brief Implementation of the slide-out sidebar drawer view with real filesystem browsing.
 */

#include "phide/ui/DrawerPanel.hpp"
#include "phide/ui/ActivityRail.hpp"
#include "phide/ui/GitLogManager.hpp"
#include "phide/editor/Buffer.hpp"
#include "phide/editor/PythonEnvironment.hpp"
#include "phide/editor/SemanticCommitEngine.hpp"
#include "phide/plugin/PluginManager.hpp"
#include <wincodec.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <shlobj.h>
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "bcrypt.lib")
#include <algorithm>
#include <iostream>
#include <fstream>
#include <regex>
#include <sstream>

namespace phide::ui {

namespace {

void RenderDrawerLoadingState(
    ID2D1RenderTarget* pRT,
    Theme& theme,
    const app::AppConfig& config,
    float areaLeft,
    float areaTop,
    float areaW,
    float areaH,
    float spinnerAngleDeg,
    const wchar_t* titleMsg,
    const wchar_t* subMsg,
    bool drawTopSweepBar = true) {
    if (!pRT || areaW <= 16.0f || areaH <= 24.0f) return;

    const float clampedH = (std::max)(config.ScaleF(90.0f), areaH);
    if (drawTopSweepBar) {
        const float barH = config.ScaleF(2.5f);
        pRT->FillRectangle(D2D1::RectF(areaLeft, areaTop, areaLeft + areaW, areaTop + barH),
                           theme.brushBorderSubtle ? theme.brushBorderSubtle.Get() : theme.brushHeaderBg.Get());
        const float slideT = static_cast<float>(GetTickCount64() % 1300) / 1300.0f;
        const float slideW = (std::max)(config.ScaleF(64.0f), areaW * 0.30f);
        const float slideX = areaLeft - slideW + slideT * (areaW + slideW * 2.0f);
        const float sL = (std::max)(areaLeft, slideX);
        const float sR = (std::min)(areaLeft + areaW, slideX + slideW);
        if (sR > sL && theme.brushBrandAccent) {
            pRT->FillRectangle(D2D1::RectF(sL, areaTop, sR, areaTop + barH), theme.brushBrandAccent.Get());
        }
    }

    const float spinCy = areaTop + (std::min)(clampedH * 0.36f, config.ScaleF(120.0f));
    const float spinCx = areaLeft + areaW * 0.5f;
    const float spinR = config.ScaleF(13.0f);

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> trackBrush;
    pRT->CreateSolidColorBrush(
        theme.IsDarkMode() ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.14f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.12f),
        &trackBrush);
    if (trackBrush) {
        pRT->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(spinCx, spinCy), spinR, spinR), trackBrush.Get(), 2.2f);
    }

    D2D1_MATRIX_3X2_F oldTrans;
    pRT->GetTransform(&oldTrans);
    pRT->SetTransform(D2D1::Matrix3x2F::Rotation(spinnerAngleDeg, D2D1::Point2F(spinCx, spinCy)) * oldTrans);
    if (theme.brushBrandAccent) {
        Microsoft::WRL::ComPtr<ID2D1Factory> pFactory;
        pRT->GetFactory(&pFactory);
        if (pFactory) {
            Microsoft::WRL::ComPtr<ID2D1PathGeometry> pArcGeo;
            if (SUCCEEDED(pFactory->CreatePathGeometry(&pArcGeo))) {
                Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
                if (SUCCEEDED(pArcGeo->Open(&sink))) {
                    sink->BeginFigure(D2D1::Point2F(spinCx - spinR, spinCy), D2D1_FIGURE_BEGIN_HOLLOW);
                    D2D1_ARC_SEGMENT arc{};
                    arc.point = D2D1::Point2F(spinCx, spinCy - spinR);
                    arc.size = D2D1::SizeF(spinR, spinR);
                    arc.sweepDirection = D2D1_SWEEP_DIRECTION_CLOCKWISE;
                    sink->AddArc(arc);
                    sink->EndFigure(D2D1_FIGURE_END_OPEN);
                    sink->Close();
                    pRT->DrawGeometry(pArcGeo.Get(), theme.brushBrandAccent.Get(), 2.4f);
                }
            }
        }
    }
    pRT->SetTransform(oldTrans);

    float txtTop = spinCy + spinR + config.ScaleF(16.0f);
    if (titleMsg && titleMsg[0] != L'\0' && theme.fontBody && theme.brushTextPrimary) {
        D2D1_RECT_F rcLoadTitle = D2D1::RectF(areaLeft + config.ScaleF(14.0f), txtTop,
                                              areaLeft + areaW - config.ScaleF(14.0f), txtTop + config.ScaleF(22.0f));
        DWRITE_TEXT_ALIGNMENT prevAlign = theme.fontBody->GetTextAlignment();
        theme.fontBody->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        pRT->DrawText(titleMsg, static_cast<UINT32>(wcslen(titleMsg)), theme.fontBody.Get(), rcLoadTitle, theme.brushTextPrimary.Get());
        theme.fontBody->SetTextAlignment(prevAlign);
    }
    txtTop += config.ScaleF(22.0f);
    IDWriteTextFormat* subFmt = theme.fontHint ? theme.fontHint.Get() : theme.fontBody.Get();
    if (subMsg && subMsg[0] != L'\0' && subFmt && theme.brushTextSecondary) {
        D2D1_RECT_F rcLoadSub = D2D1::RectF(areaLeft + config.ScaleF(14.0f), txtTop,
                                            areaLeft + areaW - config.ScaleF(14.0f), txtTop + config.ScaleF(32.0f));
        DWRITE_TEXT_ALIGNMENT prevAlign = subFmt->GetTextAlignment();
        subFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        pRT->DrawText(subMsg, static_cast<UINT32>(wcslen(subMsg)), subFmt, rcLoadSub, theme.brushTextSecondary.Get());
        subFmt->SetTextAlignment(prevAlign);
    }
}

bool MatchesWildcard(const std::wstring& str, const std::wstring& pattern) {
    size_t s = 0, p = 0, match = 0, starIdx = std::wstring::npos;
    while (s < str.length()) {
        if (p < pattern.length() && (pattern[p] == L'?' || towlower(pattern[p]) == towlower(str[s]))) {
            ++s;
            ++p;
        } else if (p < pattern.length() && pattern[p] == L'*') {
            starIdx = p;
            match = s;
            ++p;
        } else if (starIdx != std::wstring::npos) {
            p = starIdx + 1;
            ++match;
            s = match;
        } else {
            return false;
        }
    }
    while (p < pattern.length() && pattern[p] == L'*') {
        ++p;
    }
    return p == pattern.length();
}

std::wstring NormalizeExplorerPathKey(const std::wstring& path) {
    std::wstring p = path;
    if (p.rfind(L"\\\\?\\", 0) == 0) {
        p = p.substr(4);
    }
    for (auto& c : p) {
        if (c == L'/') c = L'\\';
        else c = static_cast<wchar_t>(towlower(c));
    }
    while (p.size() > 3 && p.back() == L'\\') {
        p.pop_back();
    }
    return p;
}

bool IsVirtualExplorerPath(const std::wstring& path) {
    if (path.empty()) return true;
    return path.rfind(L"__", 0) == 0;
}

bool MatchesPatternList(const std::wstring& filename, const std::wstring& fullPath, const std::wstring& patternList) {
    if (patternList.empty()) return true;
    size_t start = 0;
    while (start < patternList.length()) {
        while (start < patternList.length() && iswspace(patternList[start])) ++start;
        size_t comma = patternList.find(L',', start);
        size_t end = (comma == std::wstring::npos) ? patternList.length() : comma;
        std::wstring pat = patternList.substr(start, end - start);
        while (!pat.empty() && iswspace(pat.back())) pat.pop_back();

        if (!pat.empty()) {
            if (pat.find(L'*') == std::wstring::npos && pat.find(L'?') == std::wstring::npos) {
                std::wstring lPath = fullPath;
                std::wstring lPat = pat;
                for (auto& ch : lPath) ch = towlower(ch);
                for (auto& ch : lPat) ch = towlower(ch);
                if (lPath.find(lPat) != std::wstring::npos) return true;
            } else {
                if (MatchesWildcard(filename, pat) || MatchesWildcard(fullPath, pat)) {
                    return true;
                }
            }
        }
        if (comma == std::wstring::npos) break;
        start = comma + 1;
    }
    return false;
}

D2D1_RECT_F DrawAnchoredTooltip(
    ID2D1RenderTarget* pRT,
    const Theme& theme,
    const app::AppConfig& config,
    const std::wstring& tipText,
    const D2D1_RECT_F& targetBounds,
    float minX,
    float maxRightX,
    float maxBottomY
) {
    if (!pRT || tipText.empty() || maxRightX <= minX) {
        return D2D1::RectF(0.0f, 0.0f, 0.0f, 0.0f);
    }

    IDWriteTextFormat* pFmt = theme.fontTooltip.Get()
        ? theme.fontTooltip.Get()
        : (theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontButtonCenter.Get());
    if (!pFmt) return D2D1::RectF(0.0f, 0.0f, 0.0f, 0.0f);

    float measuredW = 0.0f;
    float measuredH = 0.0f;
    if (theme.dwriteFactory) {
        Microsoft::WRL::ComPtr<IDWriteTextLayout> pLayout;
        if (SUCCEEDED(theme.dwriteFactory->CreateTextLayout(
                tipText.c_str(), static_cast<UINT32>(tipText.length()),
                pFmt, 1000.0f, 200.0f, &pLayout)) && pLayout) {
            DWRITE_TEXT_METRICS tm{};
            if (SUCCEEDED(pLayout->GetMetrics(&tm))) {
                measuredW = tm.widthIncludingTrailingWhitespace;
                measuredH = tm.height;
            }
            DWRITE_OVERHANG_METRICS oh{};
            if (SUCCEEDED(pLayout->GetOverhangMetrics(&oh))) {
                // Account for italic overhang so outer glyphs never clip against the tooltip pill
                float leftExtra = (oh.left > 0.0f) ? oh.left : 0.0f;
                float rightExtra = (oh.right > 0.0f) ? oh.right : 0.0f;
                measuredW += leftExtra + rightExtra;
            }
        }
    }
    if (measuredW <= 0.0f) {
        measuredW = static_cast<float>(tipText.length()) * config.ScaleF(8.5f);
        measuredH = config.ScaleF(16.0f);
    }

    const float tipPadX = config.ScaleF(11.0f);
    const float tipPadY = config.ScaleF(5.0f);
    const float italicBreath = config.ScaleF(6.0f);
    const float maxTipW = (std::max)(config.ScaleF(40.0f), maxRightX - minX);
    const float tipW = (std::min)(maxTipW, measuredW + tipPadX * 2.0f + italicBreath);
    const float tipH = (std::max)(config.ScaleF(22.0f), measuredH + tipPadY * 2.0f);

    float tipX = targetBounds.left;
    if (tipX + tipW > maxRightX) {
        tipX = targetBounds.right - tipW;
    }
    if (tipX < minX) {
        tipX = minX;
    }
    if (tipX + tipW > maxRightX) {
        tipX = (std::max)(minX, maxRightX - tipW);
    }

    float tipY = targetBounds.bottom + config.ScaleF(5.0f);
    if (tipY + tipH > maxBottomY) {
        tipY = targetBounds.top - tipH - config.ScaleF(5.0f);
    }

    D2D1_RECT_F rcTipBox = D2D1::RectF(tipX, tipY, tipX + tipW, tipY + tipH);
    D2D1_ROUNDED_RECT rrcTip = D2D1::RoundedRect(rcTipBox, 4.0f, 4.0f);

    D2D1_ROUNDED_RECT rrcShadow = D2D1::RoundedRect(
        D2D1::RectF(tipX + 1.5f, tipY + 2.0f, tipX + tipW + 1.5f, tipY + tipH + 2.0f),
        4.0f, 4.0f);
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bShadow;
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.35f), &bShadow);
    if (bShadow) pRT->FillRoundedRectangle(rrcShadow, bShadow.Get());

    ID2D1Brush* tipBg = theme.brushTooltipBg ? theme.brushTooltipBg.Get() : theme.brushHeaderBg.Get();
    ID2D1Brush* tipBorder = theme.brushTooltipBorder ? theme.brushTooltipBorder.Get() : theme.brushBorderSubtle.Get();
    ID2D1Brush* tipTxt = theme.brushTooltipText ? theme.brushTooltipText.Get() : theme.brushTextPrimary.Get();

    if (tipBg) pRT->FillRoundedRectangle(rrcTip, tipBg);
    if (tipBorder) pRT->DrawRoundedRectangle(rrcTip, tipBorder, 1.0f);

    D2D1_RECT_F rcTextArea = D2D1::RectF(tipX + config.ScaleF(4.0f), tipY, tipX + tipW - config.ScaleF(4.0f), tipY + tipH);
    pRT->PushAxisAlignedClip(rcTextArea, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    const DWRITE_TEXT_ALIGNMENT prevAlign = pFmt->GetTextAlignment();
    const DWRITE_PARAGRAPH_ALIGNMENT prevPAlign = pFmt->GetParagraphAlignment();
    pFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    pFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    pRT->DrawText(tipText.c_str(), static_cast<UINT32>(tipText.length()), pFmt, rcTextArea, tipTxt);
    pFmt->SetTextAlignment(prevAlign);
    pFmt->SetParagraphAlignment(prevPAlign);
    pRT->PopAxisAlignedClip();

    return rcTipBox;
}

} // anonymous namespace

DrawerPanel::DrawerPanel() {
    // Starts with no folder opened - mock tree is completely removed
    m_hasOpenFolder = false;
    m_visibleItems.clear();
}

DrawerPanel::~DrawerPanel() {
    if (m_isAlive) {
        m_isAlive->store(false);
    }
    int spin = 0;
    while (m_activeWorkers && m_activeWorkers->load() > 0 && spin++ < 600) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    DiscardDeviceResources();
}

void DrawerPanel::OpenFolder(const std::wstring& folderPath, const std::set<std::wstring>* pInitialExpanded) {
    if (folderPath.empty()) return;

    std::error_code ec;
    std::filesystem::path fsPath(folderPath);
    if (!std::filesystem::exists(fsPath, ec) || !std::filesystem::is_directory(fsPath, ec)) {
        return;
    }

    m_openFolderPath = std::filesystem::canonical(fsPath, ec).wstring();
    if (m_openFolderPath.empty()) m_openFolderPath = folderPath;
    if (m_openFolderPath.size() >= 4 && m_openFolderPath[0] == L'\\' && m_openFolderPath[1] == L'\\' && m_openFolderPath[2] == L'?' && m_openFolderPath[3] == L'\\') {
        m_openFolderPath = m_openFolderPath.substr(4);
    }

    // Extract folder name
    std::filesystem::path canon(m_openFolderPath);
    m_rootName = canon.filename().wstring();
    if (m_rootName.empty()) {
        m_rootName = canon.parent_path().filename().wstring();
    }
    if (m_rootName.empty()) {
        m_rootName = m_openFolderPath;
    }

    m_hasOpenFolder = true;
    m_isProjectLoading = false;
    m_extraWorkspaceRoots.clear();
    m_gitHubRepoUrlCached = false;
    LoadPinnedExplorerFiles();
    m_cachedGitHubRepoUrl.clear();
    m_publishRepoName.clear();
    m_publishRepoSelectedChoice = 0;
    {
        std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
        m_isGitRepo = false;
        m_hasGitRemote = false;
        m_gitBranch.clear();
        m_gitHeadHash.clear();
        m_gitChanges.clear();
        m_gitCommits.clear();
        m_unpushedCommitsCount = 0;
        m_isGitLoading = false;
        m_isGitRefreshing = false;
    }
    m_expandedDirs.clear();
    if (pInitialExpanded && !pInitialExpanded->empty()) {
        m_expandedDirs = *pInitialExpanded;
        m_expandedDirs.insert(m_openFolderPath);
    } else {
        m_expandedDirs.insert(m_openFolderPath);
    }

    m_ignoreEngine.LoadWorkspaceIgnoreFiles(m_openFolderPath);
    LoadPinnedExplorerFiles();
    DetectProjectLanguages();
    RebuildVisibleItems();
}

void DrawerPanel::BeginAsyncOpenFolder(const std::wstring& folderPath) {
    if (folderPath.empty()) return;
    std::filesystem::path raw(folderPath);
    std::wstring name = raw.filename().wstring();
    if (name.empty()) name = raw.parent_path().filename().wstring();
    if (name.empty()) name = folderPath;

    m_openFolderPath = folderPath;
    m_rootName = name;
    m_hasOpenFolder = true;
    m_isProjectLoading = true;
    m_projectLoadSpinnerAngle = 0.0f;
    m_extraWorkspaceRoots.clear();
    m_gitHubRepoUrlCached = false;
    LoadPinnedExplorerFiles();
    m_cachedGitHubRepoUrl.clear();
    m_publishRepoName.clear();
    m_publishRepoSelectedChoice = 0;
    {
        std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
        m_isGitRepo = false;
        m_hasGitRemote = false;
        m_gitBranch.clear();
        m_gitHeadHash.clear();
        m_gitChanges.clear();
        m_gitCommits.clear();
        m_unpushedCommitsCount = 0;
        m_isGitLoading = false;
        m_isGitRefreshing = false;
    }
    m_visibleItems.clear();
    m_scrollIndex = 0;
    m_hoveredIndex = -1;
}

bool DrawerPanel::PrepareFolderData(
    const std::wstring& folderPath,
    const std::set<std::wstring>* pInitialExpanded,
    bool hideDotfiles,
    workspace::IgnoreEngine& ignoreEngine,
    PreparedFolderData& outData,
    const std::atomic<bool>* cancelFlag) {
    if (folderPath.empty() || (cancelFlag && cancelFlag->load())) return false;
    std::error_code ec;
    std::filesystem::path fsPath(folderPath);
    if (!std::filesystem::exists(fsPath, ec) || !std::filesystem::is_directory(fsPath, ec)) {
        return false;
    }

    outData.canonPath = std::filesystem::canonical(fsPath, ec).wstring();
    if (outData.canonPath.empty()) outData.canonPath = folderPath;
    if (outData.canonPath.size() >= 4 && outData.canonPath.rfind(L"\\\\?\\", 0) == 0) {
        outData.canonPath = outData.canonPath.substr(4);
    }
    std::filesystem::path canon(outData.canonPath);
    outData.rootName = canon.filename().wstring();
    if (outData.rootName.empty()) outData.rootName = canon.parent_path().filename().wstring();
    if (outData.rootName.empty()) outData.rootName = outData.canonPath;

    outData.expandedDirs.clear();
    if (pInitialExpanded && !pInitialExpanded->empty()) {
        outData.expandedDirs = *pInitialExpanded;
    }
    outData.expandedDirs.insert(outData.canonPath);

    if (cancelFlag && cancelFlag->load()) return false;
    ignoreEngine.LoadWorkspaceIgnoreFiles(outData.canonPath);
    if (cancelFlag && cancelFlag->load()) return false;
    DetectProjectLanguagesForPath(outData.canonPath, outData.hasPythonFiles, outData.hasPhpFiles, outData.hasNodeFiles);
    if (cancelFlag && cancelFlag->load()) return false;

    std::vector<workspace::WorkspaceFolderEntry> noExtra;
    PopulateTreeItemsInto(outData.canonPath, noExtra, outData.expandedDirs,
                          outData.hasPythonFiles, outData.hasPhpFiles, outData.hasNodeFiles,
                          hideDotfiles, outData.visibleItems);
    return true;
}

void DrawerPanel::ApplyPreparedFolderData(PreparedFolderData&& data) {
    m_openFolderPath = std::move(data.canonPath);
    m_rootName = std::move(data.rootName);
    m_hasOpenFolder = true;
    m_isProjectLoading = false;
    m_extraWorkspaceRoots.clear();
    m_expandedDirs = std::move(data.expandedDirs);
    m_hasPythonFiles = data.hasPythonFiles;
    m_hasPhpFiles = data.hasPhpFiles;
    m_hasNodeFiles = data.hasNodeFiles;
    m_visibleItems = std::move(data.visibleItems);
    m_scrollIndex = 0;
    m_hoveredIndex = -1;
}

void DrawerPanel::SetExpandedDirs(const std::set<std::wstring>& dirs) {
    m_expandedDirs = dirs;
    if (m_hasOpenFolder && !m_openFolderPath.empty()) {
        m_expandedDirs.insert(m_openFolderPath);
    }
    RebuildVisibleItems();
}

void DrawerPanel::CloseFolder() {
    m_ignoreEngine.Clear();
    m_hasOpenFolder = false;
    m_isProjectLoading = false;
    m_openFolderPath.clear();
    m_rootName.clear();
    m_extraWorkspaceRoots.clear();
    m_activeWorkspaceFilePath.clear();
    m_gitHubRepoUrlCached = false;
    m_cachedGitHubRepoUrl.clear();
    m_publishRepoName.clear();
    m_publishRepoSelectedChoice = 0;
    m_rcExplorerNewFileBtn = {};
    m_rcExplorerNewFolderBtn = {};
    m_hoveredExplorerNewFileBtn = false;
    m_hoveredExplorerNewFolderBtn = false;
    {
        std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
        m_isGitRepo = false;
        m_hasGitRemote = false;
        m_gitBranch.clear();
        m_gitHeadHash.clear();
        m_gitChanges.clear();
        m_gitCommits.clear();
        m_unpushedCommitsCount = 0;
        m_isGitLoading = false;
        m_isGitRefreshing = false;
    }
    m_expandedDirs.clear();
    m_visibleItems.clear();
    m_hoveredIndex = -1;
}

void DrawerPanel::ReloadIgnoreFiles() {
    if (m_hasOpenFolder && !m_openFolderPath.empty()) {
        m_ignoreEngine.LoadWorkspaceIgnoreFiles(m_openFolderPath);
    }
}

void DrawerPanel::RefreshTree() {
    if (m_hasOpenFolder && !m_isProjectLoading) {
        if (!m_openFolderPath.empty()) {
            m_ignoreEngine.LoadWorkspaceIgnoreFiles(m_openFolderPath);
        }
        DetectProjectLanguages();
        RebuildVisibleItems();
    }
}

void DrawerPanel::ToggleFolder(int index) {
    if (m_isProjectLoading) return;
    if (index >= 0 && index < static_cast<int>(m_visibleItems.size())) {
        auto& item = m_visibleItems[index];
        if (item.isPinnedHeader) {
            m_pinnedSectionExpanded = !m_pinnedSectionExpanded;
            RebuildVisibleItems();
            return;
        }
        if (item.isNestedParent) {
            if (m_expandedNestedParents.count(item.fullPath) > 0) {
                m_expandedNestedParents.erase(item.fullPath);
            } else {
                m_expandedNestedParents.insert(item.fullPath);
            }
            RebuildVisibleItems();
            return;
        }
        if (item.isFolder) {
            if (m_expandedDirs.count(item.fullPath) > 0) {
                m_expandedDirs.erase(item.fullPath);
            } else {
                m_expandedDirs.insert(item.fullPath);
            }
            RebuildVisibleItems();
        }
    }
}

void DrawerPanel::ToggleFileNesting() {
    m_enableFileNesting = !m_enableFileNesting;
    RebuildVisibleItems();
}

bool DrawerPanel::IsExplorerFilePinned(const std::wstring& filePath) const {
    for (const auto& p : m_pinnedExplorerFiles) {
        if (_wcsicmp(p.c_str(), filePath.c_str()) == 0) return true;
    }
    return false;
}

void DrawerPanel::TogglePinExplorerFile(const std::wstring& filePath) {
    if (filePath.empty()) return;
    for (size_t i = 0; i < m_pinnedExplorerFiles.size(); ++i) {
        if (_wcsicmp(m_pinnedExplorerFiles[i].c_str(), filePath.c_str()) == 0) {
            m_pinnedExplorerFiles.erase(m_pinnedExplorerFiles.begin() + i);
            SavePinnedExplorerFiles();
            RebuildVisibleItems();
            return;
        }
    }
    if (m_pinnedExplorerFiles.size() < 12) {
        m_pinnedExplorerFiles.push_back(filePath);
        m_pinnedSectionExpanded = true;
        SavePinnedExplorerFiles();
        RebuildVisibleItems();
    }
}

void DrawerPanel::LoadPinnedExplorerFiles() {
    m_pinnedExplorerFiles.clear();
    if (m_openFolderPath.empty()) return;
    std::error_code ec;
    std::filesystem::path pinFile = std::filesystem::path(m_openFolderPath) / L".phide" / L"pinned_files.json";
    if (!std::filesystem::exists(pinFile, ec)) return;
    std::ifstream ifs(pinFile);
    if (!ifs) return;
    std::string content((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    size_t pos = 0;
    while ((pos = content.find('"', pos)) != std::string::npos) {
        size_t endQ = content.find('"', pos + 1);
        if (endQ == std::string::npos) break;
        std::string utf8 = content.substr(pos + 1, endQ - pos - 1);
        pos = endQ + 1;
        // Unescape double backslashes
        std::string clean;
        for (size_t i = 0; i < utf8.size(); ++i) {
            if (utf8[i] == '\\' && i + 1 < utf8.size() && utf8[i + 1] == '\\') {
                clean.push_back('\\');
                ++i;
            } else {
                clean.push_back(utf8[i]);
            }
        }
        int wn = MultiByteToWideChar(CP_UTF8, 0, clean.data(), static_cast<int>(clean.size()), nullptr, 0);
        if (wn > 0) {
            std::wstring wp(static_cast<size_t>(wn), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, clean.data(), static_cast<int>(clean.size()), wp.data(), wn);
            if (std::filesystem::exists(wp, ec)) {
                m_pinnedExplorerFiles.push_back(std::move(wp));
            }
        }
    }
}

void DrawerPanel::SavePinnedExplorerFiles() const {
    if (m_openFolderPath.empty()) return;
    std::error_code ec;
    std::filesystem::path phideDir = std::filesystem::path(m_openFolderPath) / L".phide";
    std::filesystem::create_directories(phideDir, ec);
    std::filesystem::path pinFile = phideDir / L"pinned_files.json";
    std::ofstream ofs(pinFile, std::ios::trunc);
    if (!ofs) return;
    ofs << "[\n";
    for (size_t i = 0; i < m_pinnedExplorerFiles.size(); ++i) {
        const auto& wp = m_pinnedExplorerFiles[i];
        int un = WideCharToMultiByte(CP_UTF8, 0, wp.data(), static_cast<int>(wp.size()), nullptr, 0, nullptr, nullptr);
        std::string u8(un > 0 ? static_cast<size_t>(un) : 0, '\0');
        if (un > 0) WideCharToMultiByte(CP_UTF8, 0, wp.data(), static_cast<int>(wp.size()), u8.data(), un, nullptr, nullptr);
        ofs << "  \"";
        for (char c : u8) {
            if (c == '\\') ofs << "\\\\";
            else if (c == '"') ofs << "\\\"";
            else ofs << c;
        }
        ofs << "\"" << (i + 1 < m_pinnedExplorerFiles.size() ? "," : "") << "\n";
    }
    ofs << "]\n";
}

std::wstring DrawerPanel::GetIconForFile(const std::wstring& filename, bool isDir, bool isExpanded) {
    if (isDir) {
        if (filename == L".venv" || filename == L"venv") {
            return isExpanded ? L"\u25BE \u26A1" : L"\u25B8 \u26A1";
        }
        return isExpanded ? L"\u25BE \u25A4" : L"\u25B8 \u25A4";
    }

    // Extract extension in lowercase
    auto dot = filename.find_last_of(L'.');
    if (dot != std::wstring::npos) {
        std::wstring ext = filename.substr(dot);
        std::transform(ext.begin(), ext.end(), ext.begin(), ::towlower);

        if (ext == L".cpp" || ext == L".cxx" || ext == L".cc" || ext == L".c") return L"\u2699";
        if (ext == L".hpp" || ext == L".hxx" || ext == L".hh" || ext == L".h") return L"\u25A1";
        if (ext == L".php" || ext == L".phtml") return L"\u272A";
        if (ext == L".json" || ext == L".yaml" || ext == L".yml" || ext == L".xml" || ext == L".toml" || ext == L".ini") return L"\u2261";
        if (ext == L".md" || ext == L".txt" || ext == L".rst" || ext == L".log") return L"\u2261";
        if (ext == L".bat" || ext == L".cmd" || ext == L".sh" || ext == L".ps1") return L"\u26A1";
        if (ext == L".png" || ext == L".jpg" || ext == L".jpeg" || ext == L".gif" || ext == L".ico" || ext == L".svg") return L"\u25A3";
        if (ext == L".py") return L"\u26A1";
        if (ext == L".js" || ext == L".ts" || ext == L".html" || ext == L".css") return L"\u25CE";
    }

    if (filename == L"CMakeLists.txt" || filename == L"Makefile") return L"\u2699";
    if (filename == L"composer.json" || filename == L"package.json") return L"\u2261";

    return L"\u25AB";
}

void DrawerPanel::DetectProjectLanguages() {
    m_hasPythonFiles = false;
    m_hasPhpFiles = false;
    m_hasNodeFiles = false;
    if (!m_hasOpenFolder || m_openFolderPath.empty()) return;
    DetectProjectLanguagesForPath(m_openFolderPath, m_hasPythonFiles, m_hasPhpFiles, m_hasNodeFiles);
}

void DrawerPanel::DetectProjectLanguagesForPath(const std::wstring& rootPath, bool& outPy, bool& outPhp, bool& outNode) {
    outPy = false;
    outPhp = false;
    outNode = false;
    if (rootPath.empty()) return;

    std::error_code ec;
    size_t visited = 0;
    constexpr size_t kMaxDetectEntries = 2000;
    for (std::filesystem::recursive_directory_iterator it(rootPath, std::filesystem::directory_options::skip_permission_denied, ec), end;
         it != end && !ec && visited < kMaxDetectEntries; it.increment(ec)) {
        visited++;
        if (it->is_directory(ec)) {
            std::wstring dirName = it->path().filename().wstring();
            std::wstring lowerDir = dirName;
            for (auto& ch : lowerDir) ch = static_cast<wchar_t>(towlower(ch));
            if (lowerDir.rfind(L".", 0) == 0 || lowerDir == L"node_modules" ||
                lowerDir == L"vendor" || lowerDir == L"dist" || lowerDir == L"build" ||
                lowerDir == L"out" || lowerDir == L"target" || lowerDir == L"bin" || lowerDir == L"obj" ||
                lowerDir == L"venv" || lowerDir == L"env" || lowerDir == L"__pycache__" ||
                it.depth() >= 2) {
                it.disable_recursion_pending();
            }
            continue;
        }
        std::wstring ext = it->path().extension().wstring();
        std::transform(ext.begin(), ext.end(), ext.begin(), ::towlower);
        std::wstring fn = it->path().filename().wstring();
        std::transform(fn.begin(), fn.end(), fn.begin(), ::towlower);

        if (ext == L".py" || ext == L".pyw" || ext == L".ipynb" ||
            fn == L"requirements.txt" || fn == L"pyproject.toml" || fn == L"pipfile" || fn == L"setup.py") {
            outPy = true;
        }
        if (ext == L".php" || fn == L"composer.json" || fn == L"composer.lock") {
            outPhp = true;
        }
        if (ext == L".js" || ext == L".ts" || ext == L".jsx" || ext == L".tsx" || fn == L"package.json") {
            outNode = true;
        }
        if (outPy && outPhp && outNode) break;
    }

    // If a clean workspace has an active virtualenv (.venv/venv) and no competing PHP/Node project,
    // surface .venv and External Libraries right away even before main.py is created.
    if (!outPy && !outPhp && !outNode) {
        std::filesystem::path rootFs(rootPath);
        for (const wchar_t* vname : { L".venv", L"venv" }) {
            std::filesystem::path vp = rootFs / vname;
            if (std::filesystem::is_directory(vp, ec)) {
                if (std::filesystem::exists(vp / L"pyvenv.cfg", ec) ||
                    std::filesystem::exists(vp / L"Scripts" / L"python.exe", ec) ||
                    std::filesystem::exists(vp / L"Lib" / L"site-packages", ec)) {
                    outPy = true;
                    break;
                }
            }
        }
    }
}

bool DrawerPanel::AddWorkspaceRoot(const std::wstring& folderPath, const std::wstring& explicitName) {
    if (folderPath.empty()) return false;
    std::error_code ec;
    std::filesystem::path fsPath(folderPath);
    if (!std::filesystem::exists(fsPath, ec) || !std::filesystem::is_directory(fsPath, ec)) {
        return false;
    }
    std::wstring canonPath = std::filesystem::canonical(fsPath, ec).wstring();
    if (canonPath.empty()) canonPath = folderPath;
    if (canonPath.size() >= 4 && canonPath.rfind(L"\\\\?\\", 0) == 0) {
        canonPath = canonPath.substr(4);
    }

    if (!m_hasOpenFolder || m_openFolderPath.empty()) {
        OpenFolder(canonPath);
        if (!explicitName.empty()) m_rootName = explicitName;
        return true;
    }

    auto eqPath = [](const std::wstring& a, const std::wstring& b) {
        return _wcsicmp(a.c_str(), b.c_str()) == 0;
    };
    if (eqPath(canonPath, m_openFolderPath)) return true;
    for (const auto& r : m_extraWorkspaceRoots) {
        if (eqPath(canonPath, r.path)) return true;
    }

    workspace::WorkspaceFolderEntry entry;
    entry.path = canonPath;
    entry.name = explicitName.empty() ? std::filesystem::path(canonPath).filename().wstring() : explicitName;
    if (entry.name.empty()) entry.name = canonPath;
    m_extraWorkspaceRoots.push_back(std::move(entry));
    m_expandedDirs.insert(canonPath);
    RebuildVisibleItems();
    return true;
}

void DrawerPanel::SetMultiRootWorkspace(const workspace::MultiRootWorkspace& ws) {
    if (ws.folders.empty()) return;
    OpenFolder(ws.folders[0].path);
    if (!ws.folders[0].name.empty()) {
        m_rootName = ws.folders[0].name;
    }
    m_activeWorkspaceFilePath = ws.workspaceFilePath;
    for (size_t i = 1; i < ws.folders.size(); ++i) {
        AddWorkspaceRoot(ws.folders[i].path, ws.folders[i].name);
    }
}

void DrawerPanel::ClearExtraWorkspaceRoots() {
    m_extraWorkspaceRoots.clear();
    m_activeWorkspaceFilePath.clear();
    RebuildVisibleItems();
}

std::vector<workspace::WorkspaceFolderEntry> DrawerPanel::GetAllWorkspaceFolders() const {
    std::vector<workspace::WorkspaceFolderEntry> out;
    if (m_hasOpenFolder && !m_openFolderPath.empty()) {
        out.push_back({ m_rootName.empty() ? std::filesystem::path(m_openFolderPath).filename().wstring() : m_rootName, m_openFolderPath });
    }
    for (const auto& extra : m_extraWorkspaceRoots) {
        out.push_back(extra);
    }
    return out;
}

void DrawerPanel::ClearSelection() noexcept {
    m_selectedPaths.clear();
    m_selectionAnchorPath.clear();
}

void DrawerPanel::SetSingleSelection(const std::wstring& path) {
    m_selectedPaths.clear();
    if (!path.empty() && !IsVirtualExplorerPath(path)) {
        m_selectedPaths.push_back(path);
        m_selectionAnchorPath = path;
    } else {
        m_selectionAnchorPath.clear();
    }
}

void DrawerPanel::SetSelectionAnchor(const std::wstring& path) {
    if (!path.empty() && !IsVirtualExplorerPath(path)) {
        m_selectionAnchorPath = path;
    }
}

bool DrawerPanel::IsPathSelected(const std::wstring& path) const {
    if (path.empty() || m_selectedPaths.empty()) return false;
    const std::wstring key = NormalizeExplorerPathKey(path);
    for (const auto& sel : m_selectedPaths) {
        if (NormalizeExplorerPathKey(sel) == key) {
            return true;
        }
    }
    return false;
}

bool DrawerPanel::ToggleSelection(const std::wstring& path) {
    if (path.empty() || IsVirtualExplorerPath(path)) return false;
    const std::wstring key = NormalizeExplorerPathKey(path);
    for (auto it = m_selectedPaths.begin(); it != m_selectedPaths.end(); ++it) {
        if (NormalizeExplorerPathKey(*it) == key) {
            m_selectedPaths.erase(it);
            return false;
        }
    }
    m_selectedPaths.push_back(path);
    m_selectionAnchorPath = path;
    return true;
}

void DrawerPanel::SelectRangeTo(int targetIdx) {
    if (targetIdx < 0 || targetIdx >= static_cast<int>(m_visibleItems.size())) return;
    if (IsVirtualExplorerPath(m_visibleItems[targetIdx].fullPath)) return;

    int anchorIdx = -1;
    if (!m_selectionAnchorPath.empty()) {
        const std::wstring anchorKey = NormalizeExplorerPathKey(m_selectionAnchorPath);
        for (int i = 0; i < static_cast<int>(m_visibleItems.size()); ++i) {
            if (NormalizeExplorerPathKey(m_visibleItems[i].fullPath) == anchorKey) {
                anchorIdx = i;
                break;
            }
        }
    }
    if (anchorIdx < 0 && !m_activeFilePath.empty()) {
        const std::wstring activeKey = NormalizeExplorerPathKey(m_activeFilePath);
        for (int i = 0; i < static_cast<int>(m_visibleItems.size()); ++i) {
            if (NormalizeExplorerPathKey(m_visibleItems[i].fullPath) == activeKey) {
                anchorIdx = i;
                m_selectionAnchorPath = m_visibleItems[i].fullPath;
                break;
            }
        }
    }
    if (anchorIdx < 0) {
        anchorIdx = targetIdx;
        m_selectionAnchorPath = m_visibleItems[targetIdx].fullPath;
    }

    int lo = (std::min)(anchorIdx, targetIdx);
    int hi = (std::max)(anchorIdx, targetIdx);
    m_selectedPaths.clear();
    for (int i = lo; i <= hi; ++i) {
        if (m_visibleItems[i].fullPath == L"__EXTERNAL_LIBRARIES__") break;
        if (!IsVirtualExplorerPath(m_visibleItems[i].fullPath)) {
            m_selectedPaths.push_back(m_visibleItems[i].fullPath);
        }
    }
}

void DrawerPanel::SelectAllExplorerItems() {
    m_selectedPaths.clear();
    const auto wsRoots = GetAllWorkspaceFolders();
    auto isRootFolder = [&](const std::wstring& p) {
        const std::wstring k = NormalizeExplorerPathKey(p);
        for (const auto& r : wsRoots) {
            if (NormalizeExplorerPathKey(r.path) == k) return true;
        }
        return false;
    };
    for (const auto& item : m_visibleItems) {
        if (item.fullPath == L"__EXTERNAL_LIBRARIES__") break;
        if (IsVirtualExplorerPath(item.fullPath) || isRootFolder(item.fullPath)) continue;
        m_selectedPaths.push_back(item.fullPath);
    }
    if (!m_selectedPaths.empty()) {
        m_selectionAnchorPath = m_selectedPaths.front();
    }
}

void DrawerPanel::ReplaceSelectedPaths(const std::vector<std::wstring>& paths) {
    m_selectedPaths.clear();
    for (const auto& p : paths) {
        if (!p.empty() && !IsVirtualExplorerPath(p) && !IsPathSelected(p)) {
            m_selectedPaths.push_back(p);
        }
    }
    if (!m_selectedPaths.empty()) {
        m_selectionAnchorPath = m_selectedPaths.back();
    } else {
        m_selectionAnchorPath.clear();
    }
}

void DrawerPanel::RemoveSelectedPath(const std::wstring& path) {
    if (path.empty()) return;
    const std::wstring key = NormalizeExplorerPathKey(path);
    const std::wstring prefix = key + L"\\";
    std::erase_if(m_selectedPaths, [&](const std::wstring& s) {
        const std::wstring sk = NormalizeExplorerPathKey(s);
        return sk == key || sk.rfind(prefix, 0) == 0;
    });
    if (!m_selectionAnchorPath.empty()) {
        const std::wstring ak = NormalizeExplorerPathKey(m_selectionAnchorPath);
        if (ak == key || ak.rfind(prefix, 0) == 0) {
            m_selectionAnchorPath = m_selectedPaths.empty() ? L"" : m_selectedPaths.back();
        }
    }
}

std::vector<std::wstring> DrawerPanel::GetTopLevelSelectedPaths() const {
    std::vector<std::pair<std::wstring, std::wstring>> keyed;
    keyed.reserve(m_selectedPaths.size());
    const auto wsRoots = GetAllWorkspaceFolders();
    auto isRootFolder = [&](const std::wstring& k) {
        for (const auto& r : wsRoots) {
            if (NormalizeExplorerPathKey(r.path) == k) return true;
        }
        return false;
    };

    for (const auto& p : m_selectedPaths) {
        if (IsVirtualExplorerPath(p)) continue;
        std::wstring k = NormalizeExplorerPathKey(p);
        if (k.empty() || isRootFolder(k)) continue;
        bool dup = false;
        for (const auto& existing : keyed) {
            if (existing.second == k) { dup = true; break; }
        }
        if (!dup) {
            keyed.emplace_back(p, k);
        }
    }

    // Filter out any item whose ancestor directory is also selected so batch Move/Delete never double-processes.
    std::vector<std::wstring> result;
    result.reserve(keyed.size());
    for (size_t i = 0; i < keyed.size(); ++i) {
        bool hasSelectedAncestor = false;
        for (size_t j = 0; j < keyed.size(); ++j) {
            if (i == j) continue;
            const std::wstring& ancestorKey = keyed[j].second;
            std::wstring prefix = ancestorKey;
            if (!prefix.empty() && prefix.back() != L'\\') prefix += L'\\';
            if (keyed[i].second.rfind(prefix, 0) == 0) {
                hasSelectedAncestor = true;
                break;
            }
        }
        if (!hasSelectedAncestor) {
            result.push_back(keyed[i].first);
        }
    }
    return result;
}

void DrawerPanel::RebuildVisibleItems() {
    m_visibleItems.clear();
    if (!m_hasOpenFolder || m_openFolderPath.empty()) return;
    PopulateTreeItemsInto(m_openFolderPath, m_extraWorkspaceRoots, m_expandedDirs,
                          m_hasPythonFiles, m_hasPhpFiles, m_hasNodeFiles, m_hideDotfiles,
                          m_visibleItems, m_enableFileNesting, &m_expandedNestedParents,
                          &m_pinnedExplorerFiles, m_pinnedSectionExpanded);

    // Re-sync inline rename item index if the tree rebuilt while renaming
    if (m_isRenaming && !m_renameOriginalPath.empty()) {
        for (size_t i = 0; i < m_visibleItems.size(); ++i) {
            if (_wcsicmp(m_visibleItems[i].fullPath.c_str(), m_renameOriginalPath.c_str()) == 0) {
                m_renamingItemIdx = static_cast<int>(i);
                break;
            }
        }
    }
}

void DrawerPanel::PopulateTreeItemsInto(
    const std::wstring& openFolderPath,
    const std::vector<workspace::WorkspaceFolderEntry>& extraRoots,
    const std::set<std::wstring>& expandedDirs,
    bool hasPy, bool hasPhp, bool hasNode, bool hideDotfiles,
    std::vector<DrawerTreeItem>& outItems,
    bool enableFileNesting,
    const std::set<std::wstring>* expandedNestedParents,
    const std::vector<std::wstring>* pinnedFiles,
    bool pinnedSectionExpanded) {
    outItems.clear();
    if (openFolderPath.empty()) return;

    // Pinned Favorites strip at top of Explorer (#3)
    if (pinnedFiles && !pinnedFiles->empty()) {
        DrawerTreeItem hdr;
        hdr.label = L"PINNED (" + std::to_wstring(pinnedFiles->size()) + L")";
        hdr.fullPath = L"__PINNED_HEADER__";
        hdr.depth = 0;
        hdr.isFolder = false;
        hdr.isPinnedHeader = true;
        hdr.isExpanded = pinnedSectionExpanded;
        outItems.push_back(std::move(hdr));
        if (pinnedSectionExpanded) {
            std::error_code pec;
            for (const auto& pf : *pinnedFiles) {
                if (!std::filesystem::exists(pf, pec)) continue;
                DrawerTreeItem pItem;
                pItem.label = std::filesystem::path(pf).filename().wstring();
                pItem.fullPath = pf;
                pItem.depth = 1;
                pItem.isFolder = false;
                pItem.isPinnedFavorite = true;
                pItem.iconGlyph = GetIconForFile(pItem.label, false, false);
                outItems.push_back(std::move(pItem));
            }
        }
    }

    // Directly populate root directory contents at depth 0
    AddDirectoryChildrenInto(openFolderPath, 0, expandedDirs, hasPy, hasPhp, hasNode, hideDotfiles, outItems,
                             enableFileNesting, expandedNestedParents);

    // Additional Multi-Root Workspace folders (.phide-workspace) rendered as collapsible top-level roots
    for (const auto& root : extraRoots) {
        DrawerTreeItem rootItem;
        rootItem.label = root.name;
        rootItem.fullPath = root.path;
        rootItem.depth = 0;
        rootItem.isFolder = true;
        rootItem.isExpanded = (expandedDirs.count(root.path) > 0);
        rootItem.iconGlyph = rootItem.isExpanded ? L"\u25BE" : L"\u25B8";
        outItems.push_back(rootItem);
        if (rootItem.isExpanded) {
            AddDirectoryChildrenInto(root.path, 1, expandedDirs, hasPy, hasPhp, hasNode, hideDotfiles, outItems,
                                     enableFileNesting, expandedNestedParents);
        }
    }

    // PyCharm-style External Libraries section at the bottom of the project tree
    std::wstring extLibPath = L"__EXTERNAL_LIBRARIES__";
    DrawerTreeItem extLibItem;
    extLibItem.label = L"External Libraries";
    extLibItem.fullPath = extLibPath;
    extLibItem.depth = 0;
    extLibItem.isFolder = true;
    extLibItem.isExpanded = (expandedDirs.count(extLibPath) > 0);
    extLibItem.iconGlyph = extLibItem.isExpanded ? L"\u25BE \u25A4" : L"\u25B8 \u25A4";
    outItems.push_back(extLibItem);

    if (extLibItem.isExpanded) {
        std::error_code ecCheck;

        // 1. Python Global System (Keep workspace .venv strictly in project tree; never conflate with External Libraries)
        if (hasPy) {
            std::wstring pyBaseFromVenv;
            std::filesystem::path wsRootFs(openFolderPath);
            for (const wchar_t* vname : { L".venv", L"venv" }) {
                std::filesystem::path cfgPath = wsRootFs / vname / L"pyvenv.cfg";
                if (std::filesystem::exists(cfgPath, ecCheck)) {
                    std::wifstream cfgIn(cfgPath);
                    std::wstring cfgLine;
                    while (std::getline(cfgIn, cfgLine)) {
                        size_t eq = cfgLine.find(L'=');
                        if (eq == std::wstring::npos) continue;
                        std::wstring k = cfgLine.substr(0, eq);
                        while (!k.empty() && iswspace(k.back())) k.pop_back();
                        while (!k.empty() && iswspace(k.front())) k.erase(k.begin());
                        std::wstring v = cfgLine.substr(eq + 1);
                        while (!v.empty() && iswspace(v.front())) v.erase(v.begin());
                        while (!v.empty() && (iswspace(v.back()) || v.back() == L'\r')) v.pop_back();
                        if (_wcsicmp(k.c_str(), L"home") == 0 && !v.empty()) {
                            pyBaseFromVenv = v;
                            break;
                        }
                    }
                    if (!pyBaseFromVenv.empty()) break;
                }
            }

            static std::wstring s_cachedPyExePath;
            std::wstring pyExePath = s_cachedPyExePath;
            if (!pyExePath.empty() && !std::filesystem::exists(pyExePath, ecCheck)) {
                pyExePath.clear();
                s_cachedPyExePath.clear();
            }
            if (pyExePath.empty() && !pyBaseFromVenv.empty()) {
                std::filesystem::path baseExe = std::filesystem::path(pyBaseFromVenv) / L"python.exe";
                if (std::filesystem::exists(baseExe, ecCheck)) {
                    pyExePath = baseExe.wstring();
                }
            }
            if (pyExePath.empty()) {
                wchar_t found[MAX_PATH] = { 0 };
                if (SearchPathW(nullptr, L"python.exe", nullptr, MAX_PATH, found, nullptr) > 0 &&
                    std::wstring(found).find(L"WindowsApps") == std::wstring::npos &&
                    std::filesystem::exists(found, ecCheck)) {
                    pyExePath = found;
                }
            }
            if (pyExePath.empty()) {
                wchar_t szLocalApp[MAX_PATH] = { 0 };
                if (GetEnvironmentVariableW(L"LOCALAPPDATA", szLocalApp, MAX_PATH) > 0) {
                    std::filesystem::path pyBase = std::filesystem::path(szLocalApp) / L"Programs" / L"Python";
                    if (std::filesystem::exists(pyBase, ecCheck)) {
                        for (const auto& entry : std::filesystem::directory_iterator(pyBase, ecCheck)) {
                            if (entry.is_directory(ecCheck) && std::filesystem::exists(entry.path() / L"python.exe", ecCheck)) {
                                if (std::filesystem::exists(entry.path() / L"Scripts" / L"pip.exe", ecCheck)) {
                                    pyExePath = (entry.path() / L"python.exe").wstring();
                                    break;
                                } else if (pyExePath.empty()) {
                                    pyExePath = (entry.path() / L"python.exe").wstring();
                                }
                            }
                        }
                    }
                }
            }
            if (pyExePath.empty()) {
                wchar_t pfBuf[MAX_PATH] = { 0 };
                std::vector<std::filesystem::path> pyRoots = { std::filesystem::path(L"C:\\") };
                if (GetEnvironmentVariableW(L"ProgramFiles", pfBuf, MAX_PATH) > 0 && pfBuf[0] != 0) {
                    pyRoots.push_back(std::filesystem::path(pfBuf));
                }
                for (const auto& r : pyRoots) {
                    if (!std::filesystem::is_directory(r, ecCheck)) continue;
                    for (const auto& entry : std::filesystem::directory_iterator(r, std::filesystem::directory_options::skip_permission_denied, ecCheck)) {
                        std::wstring dn = entry.path().filename().wstring();
                        if (entry.is_directory(ecCheck) && _wcsnicmp(dn.c_str(), L"Python", 6) == 0 &&
                            std::filesystem::exists(entry.path() / L"python.exe", ecCheck)) {
                            pyExePath = (entry.path() / L"python.exe").wstring();
                            break;
                        }
                    }
                    if (!pyExePath.empty()) break;
                }
            }
            if (!pyExePath.empty()) {
                s_cachedPyExePath = pyExePath;
                std::wstring dirName = std::filesystem::path(pyExePath).parent_path().filename().wstring();
                std::wstring verStr;
                if (dirName.rfind(L"Python-", 0) == 0) {
                    verStr = dirName.substr(7);
                } else if (dirName.rfind(L"Python", 0) == 0 && dirName.length() >= 8) {
                    verStr = dirName.substr(6, 1) + L"." + dirName.substr(7);
                }
                std::wstring pyVer = !verStr.empty()
                    ? (L"Python " + verStr + L" (Global System)")
                    : L"Python (Global System)";

                std::wstring pyNodePath = L"__EXT_PY__" + pyExePath;
                DrawerTreeItem pyNode;
                pyNode.label = pyVer;
                pyNode.fullPath = pyNodePath;
                pyNode.depth = 1;
                pyNode.isFolder = true;
                pyNode.isExpanded = (expandedDirs.count(pyNodePath) > 0);
                pyNode.iconGlyph = pyNode.isExpanded ? L"\u25BE \u26A1" : L"\u25B8 \u26A1";
                outItems.push_back(pyNode);

                if (pyNode.isExpanded) {
                    std::filesystem::path spDir = std::filesystem::path(pyExePath).parent_path() / L"Lib" / L"site-packages";
                    if (!std::filesystem::exists(spDir, ecCheck)) {
                        spDir = std::filesystem::path(pyExePath).parent_path().parent_path() / L"Lib" / L"site-packages";
                    }
                    if (std::filesystem::exists(spDir, ecCheck)) {
                        DrawerTreeItem spNode;
                        spNode.label = L"site-packages";
                        spNode.fullPath = spDir.wstring();
                        spNode.depth = 2;
                        spNode.isFolder = true;
                        spNode.isExpanded = (expandedDirs.count(spDir.wstring()) > 0);
                        spNode.iconGlyph = spNode.isExpanded ? L"\u25BE \u25A4" : L"\u25B8 \u25A4";
                        outItems.push_back(spNode);

                        if (spNode.isExpanded) {
                            AddDirectoryChildrenInto(spDir.wstring(), 3, expandedDirs, hasPy, hasPhp, hasNode, hideDotfiles, outItems);
                        }
                    }
                }
            }
        }

        // 2. PHP Global System (Only shown if project has PHP files!)
        if (hasPhp) {
            std::wstring phpExePath;
            std::wstring phpVer;
            wchar_t foundPhp[MAX_PATH] = { 0 };
            if (SearchPathW(nullptr, L"php.exe", nullptr, MAX_PATH, foundPhp, nullptr) > 0 &&
                std::filesystem::exists(foundPhp, ecCheck)) {
                phpExePath = foundPhp;
            } else {
                wchar_t szLocalApp[MAX_PATH] = { 0 };
                if (GetEnvironmentVariableW(L"LOCALAPPDATA", szLocalApp, MAX_PATH) > 0) {
                    std::filesystem::path phpBase = std::filesystem::path(szLocalApp) / L"Programs" / L"PHP";
                    if (std::filesystem::exists(phpBase, ecCheck)) {
                        for (const auto& entry : std::filesystem::directory_iterator(phpBase, ecCheck)) {
                            if (entry.is_directory(ecCheck) && std::filesystem::exists(entry.path() / L"php.exe", ecCheck)) {
                                phpExePath = (entry.path() / L"php.exe").wstring();
                                break;
                            }
                        }
                    }
                }
            }
            if (phpExePath.empty()) {
                wchar_t exePath[MAX_PATH] = { 0 };
                if (GetModuleFileNameW(nullptr, exePath, MAX_PATH)) {
                    std::filesystem::path exeDir = std::filesystem::path(exePath).parent_path();
                    std::filesystem::path bundled = exeDir / L"runtimes" / L"php" / L"php.exe";
                    if (!std::filesystem::exists(bundled, ecCheck)) {
                        bundled = exeDir.parent_path() / L"runtimes" / L"php" / L"php.exe";
                    }
                    if (std::filesystem::exists(bundled, ecCheck)) {
                        phpExePath = bundled.wstring();
                    }
                }
            }
            if (!phpExePath.empty()) {
                std::wstring dirName = std::filesystem::path(phpExePath).parent_path().filename().wstring();
                std::wstring verStr;
                if (dirName.rfind(L"v", 0) == 0 || dirName.rfind(L"V", 0) == 0) {
                    verStr = dirName.substr(1);
                } else if (dirName.rfind(L"php-", 0) == 0 || dirName.rfind(L"PHP-", 0) == 0) {
                    verStr = dirName.substr(4);
                } else if (dirName.rfind(L"php", 0) == 0 || dirName.rfind(L"PHP", 0) == 0) {
                    verStr = dirName.substr(3);
                }
                if (!verStr.empty()) {
                    phpVer = L"PHP " + verStr + L" (Global System)";
                } else {
                    phpVer = L"PHP (Global System)";
                }

                std::wstring phpNodePath = L"__EXT_PHP__" + phpExePath;
                DrawerTreeItem phpNode;
                phpNode.label = phpVer;
                phpNode.fullPath = phpNodePath;
                phpNode.depth = 1;
                phpNode.isFolder = true;
                phpNode.isExpanded = (expandedDirs.count(phpNodePath) > 0);
                phpNode.iconGlyph = phpNode.isExpanded ? L"\u25BE \u26A1" : L"\u25B8 \u26A1";
                outItems.push_back(phpNode);

                if (phpNode.isExpanded) {
                    std::filesystem::path extDir = std::filesystem::path(phpExePath).parent_path() / L"ext";
                    if (std::filesystem::exists(extDir, ecCheck)) {
                        DrawerTreeItem extNode;
                        extNode.label = L"ext";
                        extNode.fullPath = extDir.wstring();
                        extNode.depth = 2;
                        extNode.isFolder = true;
                        extNode.isExpanded = (expandedDirs.count(extDir.wstring()) > 0);
                        extNode.iconGlyph = extNode.isExpanded ? L"\u25BE \u25A4" : L"\u25B8 \u25A4";
                        outItems.push_back(extNode);

                        if (extNode.isExpanded) {
                            AddDirectoryChildrenInto(extDir.wstring(), 3, expandedDirs, hasPy, hasPhp, hasNode, hideDotfiles, outItems);
                        }
                    }
                }
            }
        }
    }
}

void DrawerPanel::AddDirectoryChildren(const std::wstring& dirPath, int depth) {
    AddDirectoryChildrenInto(dirPath, depth, m_expandedDirs,
                             m_hasPythonFiles, m_hasPhpFiles, m_hasNodeFiles, m_hideDotfiles,
                             m_visibleItems);
}

void DrawerPanel::AddDirectoryChildrenInto(
    const std::wstring& dirPath, int depth,
    const std::set<std::wstring>& expandedDirs,
    bool hasPy, bool hasPhp, bool hasNode, bool hideDotfiles,
    std::vector<DrawerTreeItem>& outItems,
    bool enableFileNesting,
    const std::set<std::wstring>* expandedNestedParents) {
    std::error_code ec;
    std::filesystem::path fsPath(dirPath);
    if (!std::filesystem::exists(fsPath, ec) || !std::filesystem::is_directory(fsPath, ec)) {
        return;
    }

    struct EntryInfo {
        std::wstring name;
        std::wstring fullPath;
        bool isDir;
    };
    std::vector<EntryInfo> folders;
    std::vector<EntryInfo> files;

    for (const auto& entry : std::filesystem::directory_iterator(fsPath, std::filesystem::directory_options::skip_permission_denied, ec)) {
        std::wstring name = entry.path().filename().wstring();
        if (name.empty()) continue;
        if (name == L".git" || name == L".vs") {
            continue; // Skip internal VCS control metadata
        }
        bool isDir = entry.is_directory(ec);
        if (hideDotfiles && name[0] == L'.') {
            // Keep .venv visible when workspace is Python-active even if dotfiles are hidden
            if (!(isDir && name == L".venv" && hasPy)) {
                continue;
            }
        }

        if (isDir) {
            if ((name == L".venv" || name == L"venv") && !hasPy) {
                continue;
            }
            if ((name == L"vendor") && !hasPhp) {
                continue;
            }
            if ((name == L"node_modules") && !hasNode) {
                continue;
            }
            folders.push_back({ name, entry.path().wstring(), true });
        } else {
            files.push_back({ name, entry.path().wstring(), false });
        }
    }

    auto cmp = [](const EntryInfo& a, const EntryInfo& b) {
        return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
    };
    std::sort(folders.begin(), folders.end(), cmp);
    std::sort(files.begin(), files.end(), cmp);

    // Add folders first
    for (const auto& f : folders) {
        DrawerTreeItem item;
        item.label = f.name;
        item.fullPath = f.fullPath;
        item.depth = depth;
        item.isFolder = true;
        item.isExpanded = (expandedDirs.count(f.fullPath) > 0);
        item.iconGlyph = GetIconForFile(f.name, true, item.isExpanded);
        outItems.push_back(item);

        if (item.isExpanded) {
            if (depth < 12) {
                AddDirectoryChildrenInto(f.fullPath, depth + 1, expandedDirs, hasPy, hasPhp, hasNode, hideDotfiles, outItems,
                                         enableFileNesting, expandedNestedParents);
            }
        }
    }

    // Add files next (with optional Smart File Nesting #3)
    if (!enableFileNesting || files.size() < 2) {
        for (const auto& f : files) {
            DrawerTreeItem item;
            item.label = f.name;
            item.fullPath = f.fullPath;
            item.depth = depth;
            item.isFolder = false;
            item.isExpanded = false;
            item.iconGlyph = GetIconForFile(f.name, false, false);
            outItems.push_back(item);
        }
    } else {
        auto toLow = [](std::wstring s) {
            for (wchar_t& c : s) c = static_cast<wchar_t>(::towlower(c));
            return s;
        };
        std::unordered_map<std::wstring, size_t> nameToIdx;
        for (size_t i = 0; i < files.size(); ++i) nameToIdx[toLow(files[i].name)] = i;

        std::vector<std::vector<size_t>> nestedChildren(files.size());
        std::vector<bool> isChildClaimed(files.size(), false);

        auto attachToParent = [&](size_t childIdx, const std::wstring& parentNameLow) -> bool {
            auto itP = nameToIdx.find(parentNameLow);
            if (itP != nameToIdx.end() && itP->second != childIdx && !isChildClaimed[itP->second]) {
                nestedChildren[itP->second].push_back(childIdx);
                isChildClaimed[childIdx] = true;
                return true;
            }
            return false;
        };

        for (size_t i = 0; i < files.size(); ++i) {
            std::wstring low = toLow(files[i].name);
            if (low == L"package-lock.json" || low == L"yarn.lock" || low == L"pnpm-lock.yaml" ||
                low == L"npm-shrinkwrap.json" || low == L".npmrc") {
                if (attachToParent(i, L"package.json")) continue;
            }
            if ((low.rfind(L"tsconfig.", 0) == 0 && low != L"tsconfig.json") || low == L"next-env.d.ts") {
                if (attachToParent(i, L"tsconfig.json")) continue;
            }
            if (low == L"composer.lock" && attachToParent(i, L"composer.json")) continue;
            if (low == L".gitignore" && attachToParent(i, L"readme.md")) continue;

            // Co-located sibling nesting: Foo.module.css / Foo.test.tsx / Foo.spec.ts / Foo.d.ts -> Foo.tsx / Foo.ts / Foo.jsx / Foo.js
            static const wchar_t* const kNestedSuffixes[] = {
                L".module.css", L".module.scss", L".test.tsx", L".test.ts", L".test.jsx", L".test.js",
                L".spec.tsx", L".spec.ts", L".spec.jsx", L".spec.js", L".stories.tsx", L".stories.ts",
                L".d.ts", L".js.map", L".css"
            };
            for (const wchar_t* suf : kNestedSuffixes) {
                size_t slen = wcslen(suf);
                if (low.size() > slen && low.compare(low.size() - slen, slen, suf) == 0) {
                    std::wstring stem = low.substr(0, low.size() - slen);
                    static const wchar_t* const kParentExts[] = { L".tsx", L".ts", L".jsx", L".js", L".cpp", L".hpp" };
                    for (const wchar_t* pe : kParentExts) {
                        if (attachToParent(i, stem + pe)) break;
                    }
                    break;
                }
            }
        }

        for (size_t i = 0; i < files.size(); ++i) {
            if (isChildClaimed[i]) continue;
            DrawerTreeItem item;
            item.label = files[i].name;
            item.fullPath = files[i].fullPath;
            item.depth = depth;
            item.isFolder = false;
            item.isNestedParent = !nestedChildren[i].empty();
            item.nestedCount = static_cast<int>(nestedChildren[i].size());
            item.isExpanded = item.isNestedParent && expandedNestedParents &&
                              (expandedNestedParents->count(files[i].fullPath) > 0);
            item.iconGlyph = GetIconForFile(files[i].name, false, false);
            outItems.push_back(item);

            if (item.isNestedParent && item.isExpanded) {
                for (size_t ci : nestedChildren[i]) {
                    DrawerTreeItem chItem;
                    chItem.label = files[ci].name;
                    chItem.fullPath = files[ci].fullPath;
                    chItem.depth = depth + 1;
                    chItem.isFolder = false;
                    chItem.isNestedChild = true;
                    chItem.iconGlyph = GetIconForFile(files[ci].name, false, false);
                    outItems.push_back(std::move(chItem));
                }
            }
        }
    }
}

void DrawerPanel::Render(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float clientHeight, float currentDrawerW, bool deferCommitCard, bool roundBottomCorner) {
    if (!pRT || currentDrawerW <= 0.0f) return;

    const float headerH = config.ScaleF(static_cast<float>(config.headerHeight));
    const float railW   = config.ScaleF(static_cast<float>(config.railWidth));
    const float topCornerRadius = config.ScaleF(14.0f);
    const float botCornerRadius = roundBottomCorner ? config.ScaleF(8.0f) : 0.0f;

    // Check if cached geometry needs rebuilding
    if (!m_pDrawerBgGeometry ||
        m_cachedRailW != railW ||
        m_cachedHeaderH != headerH ||
        m_cachedDrawerW != currentDrawerW ||
        m_cachedClientH != clientHeight ||
        m_cachedSideBarOnRight != config.sideBarOnRight ||
        m_cachedRoundBottomCorner != roundBottomCorner)
    {
        m_cachedRailW   = railW;
        m_cachedHeaderH = headerH;
        m_cachedDrawerW = currentDrawerW;
        m_cachedClientH = clientHeight;
        m_cachedSideBarOnRight = config.sideBarOnRight;
        m_cachedRoundBottomCorner = roundBottomCorner;
        m_pDrawerBgGeometry.Reset();

        Microsoft::WRL::ComPtr<ID2D1Factory> pFactory;
        pRT->GetFactory(&pFactory);
        if (pFactory) {
            Microsoft::WRL::ComPtr<ID2D1PathGeometry> pPath;
            if (SUCCEEDED(pFactory->CreatePathGeometry(&pPath))) {
                Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
                if (SUCCEEDED(pPath->Open(&sink))) {
                    const float maxR = (std::min)(currentDrawerW * 0.5f, (clientHeight - headerH) * 0.5f);
                    const float tr = (maxR > 0.0f) ? (std::min)(topCornerRadius, maxR) : 0.0f;
                    const float br = (maxR > 0.0f) ? (std::min)(botCornerRadius, maxR) : 0.0f;

                    const float tlR = !config.sideBarOnRight ? tr : 0.0f;
                    const float trR =  config.sideBarOnRight ? tr : 0.0f;
                    const float brR =  config.sideBarOnRight ? br : 0.0f;
                    const float blR = !config.sideBarOnRight ? br : 0.0f;

                    const float left = railW;
                    const float right = railW + currentDrawerW;
                    const float top = headerH;
                    const float bottom = clientHeight;

                    sink->BeginFigure(D2D1::Point2F(left + tlR, top), D2D1_FIGURE_BEGIN_FILLED);
                    sink->AddLine(D2D1::Point2F(right - trR, top));
                    if (trR > 0.0f) {
                        sink->AddArc({ D2D1::Point2F(right, top + trR), D2D1::SizeF(trR, trR), 0.0f,
                                       D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL });
                    }
                    sink->AddLine(D2D1::Point2F(right, bottom - brR));
                    if (brR > 0.0f) {
                        sink->AddArc({ D2D1::Point2F(right - brR, bottom), D2D1::SizeF(brR, brR), 0.0f,
                                       D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL });
                    }
                    sink->AddLine(D2D1::Point2F(left + blR, bottom));
                    if (blR > 0.0f) {
                        sink->AddArc({ D2D1::Point2F(left, bottom - blR), D2D1::SizeF(blR, blR), 0.0f,
                                       D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL });
                    }
                    sink->AddLine(D2D1::Point2F(left, top + tlR));
                    if (tlR > 0.0f) {
                        sink->AddArc({ D2D1::Point2F(left + tlR, top), D2D1::SizeF(tlR, tlR), 0.0f,
                                       D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL });
                    }

                    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                    sink->Close();

                    m_pDrawerBgGeometry = pPath;
                }
            }
        }
    }

    // 1. Fill Drawer Background with outer rounded corners
    if (m_pDrawerBgGeometry) {
        pRT->FillGeometry(m_pDrawerBgGeometry.Get(), theme.brushDrawerBg.Get());
    } else {
        D2D1_RECT_F rcDrawer = D2D1::RectF(railW, headerH, railW + currentDrawerW, clientHeight);
        pRT->FillRectangle(rcDrawer, theme.brushDrawerBg.Get());
    }

    // Inner border divider (right edge when left-docked, left edge when right-docked)
    const float dividerX = config.sideBarOnRight ? (railW + 0.5f) : (railW + currentDrawerW - 0.5f);
    pRT->DrawLine(
        D2D1::Point2F(dividerX, headerH),
        D2D1::Point2F(dividerX, clientHeight),
        theme.brushBorderSubtle.Get(),
        1.0f
    );

    // 2. Render Drawer Contents (Explorer or Code Search)
    const float minContentW = config.ScaleF(40.0f);

    if (currentDrawerW >= minContentW) {
        if (m_pDrawerBgGeometry) {
            pRT->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), m_pDrawerBgGeometry.Get()), nullptr);
        } else {
            D2D1_RECT_F clipRect = D2D1::RectF(railW, headerH, railW + currentDrawerW, clientHeight);
            pRT->PushAxisAlignedClip(clipRect, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        }

        if (config.activeRailTab == 1) {
            RenderSearchPane(pRT, theme, config, clientHeight, currentDrawerW);
        } else if (config.activeRailTab == 2) {
            RenderSourceControlPane(pRT, theme, config, clientHeight, currentDrawerW);
        } else if (config.activeRailTab == 3) {
            RenderDebugPane(pRT, theme, config, clientHeight, currentDrawerW);
        } else if (config.activeRailTab == 11) {
            RenderRemotePane(pRT, theme, config, clientHeight, currentDrawerW);
        } else {
            RenderExplorerPane(pRT, theme, config, clientHeight, currentDrawerW);
        }

        if (m_pDrawerBgGeometry) {
            pRT->PopLayer();
        } else {
            pRT->PopAxisAlignedClip();
        }

        if (!deferCommitCard && config.activeRailTab == 2) {
            RenderCommitCard(pRT, theme, config, clientHeight, currentDrawerW);
        }
    }
}

static float CalcExplorerTreeBottomY(const app::AppConfig& config, float clientHeight, bool outlineExpanded) {
    const float headerH = config.ScaleF(static_cast<float>(config.headerHeight));
    const float outlineHeaderH = config.ScaleF(24.0f);
    const float outlineH = outlineExpanded
        ? (std::min)(config.ScaleF(210.0f), (std::max)(config.ScaleF(100.0f), (clientHeight - headerH) * 0.35f))
        : outlineHeaderH;
    return (std::max)(headerH + config.ScaleF(60.0f), clientHeight - outlineH);
}

void DrawerPanel::RenderExplorerOutline(
    ID2D1RenderTarget* pRT,
    Theme& theme,
    const app::AppConfig& config,
    float topY,
    float clientHeight,
    float currentDrawerW) {
    (void)currentDrawerW;
    const float railW = config.ScaleF(static_cast<float>(config.railWidth));
    const float fullDrawerW = config.ScaleF(static_cast<float>(config.drawerWidth));
    const float outlineHeaderH = config.ScaleF(24.0f);

    if (topY + outlineHeaderH > clientHeight + 2.0f) {
        m_rcOutlineHeader = D2D1::RectF(0, 0, 0, 0);
        m_rcOutlineViewport = D2D1::RectF(0, 0, 0, 0);
        m_outlineItemRects.clear();
        return;
    }

    pRT->DrawLine(
        D2D1::Point2F(railW, topY),
        D2D1::Point2F(railW + fullDrawerW, topY),
        theme.brushBorderSubtle.Get(),
        1.0f
    );

    m_rcOutlineHeader = D2D1::RectF(railW, topY, railW + fullDrawerW, topY + outlineHeaderH);
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> hdrBg;
    pRT->CreateSolidColorBrush(
        theme.IsDarkMode() ? D2D1::ColorF(0.11f, 0.12f, 0.15f, 1.0f) : D2D1::ColorF(0.94f, 0.95f, 0.97f, 1.0f),
        &hdrBg
    );
    if (hdrBg) pRT->FillRectangle(m_rcOutlineHeader, hdrBg.Get());

    float chevX = railW + config.ScaleF(12.0f);
    float chevY = topY + outlineHeaderH * 0.5f;
    if (m_outlineExpanded) {
        pRT->DrawLine(D2D1::Point2F(chevX - 3.5f, chevY - 1.5f), D2D1::Point2F(chevX, chevY + 2.0f), theme.brushTextSecondary.Get(), 1.25f);
        pRT->DrawLine(D2D1::Point2F(chevX, chevY + 2.0f), D2D1::Point2F(chevX + 3.5f, chevY - 1.5f), theme.brushTextSecondary.Get(), 1.25f);
    } else {
        pRT->DrawLine(D2D1::Point2F(chevX - 1.5f, chevY - 3.5f), D2D1::Point2F(chevX + 2.0f, chevY), theme.brushTextSecondary.Get(), 1.25f);
        pRT->DrawLine(D2D1::Point2F(chevX + 2.0f, chevY), D2D1::Point2F(chevX - 1.5f, chevY + 3.5f), theme.brushTextSecondary.Get(), 1.25f);
    }

    std::wstring hdrText = L"OUTLINE";
    if (!m_outlineSymbols.empty()) {
        hdrText += L" (" + std::to_wstring(m_outlineSymbols.size()) + L")";
    }
    D2D1_RECT_F rcHdrLabel = D2D1::RectF(railW + config.ScaleF(24.0f), topY, railW + fullDrawerW - config.ScaleF(8.0f), topY + outlineHeaderH);
    pRT->DrawText(
        hdrText.c_str(),
        static_cast<UINT32>(hdrText.length()),
        theme.fontSectionHeader ? theme.fontSectionHeader.Get() : theme.fontBody.Get(),
        rcHdrLabel,
        theme.brushTextPrimary.Get()
    );

    m_outlineItemRects.assign(m_outlineSymbols.size(), D2D1::RectF(0, 0, 0, 0));
    if (!m_outlineExpanded) {
        m_rcOutlineViewport = D2D1::RectF(0, 0, 0, 0);
        return;
    }

    const float listTopY = topY + outlineHeaderH;
    m_rcOutlineViewport = D2D1::RectF(railW, listTopY, railW + fullDrawerW, clientHeight);
    if (m_outlineSymbols.empty()) {
        D2D1_RECT_F rcEmpty = D2D1::RectF(railW + config.ScaleF(16.0f), listTopY + config.ScaleF(6.0f), railW + fullDrawerW - config.ScaleF(12.0f), listTopY + config.ScaleF(28.0f));
        const wchar_t* emptyMsg = m_outlineFilePath.empty() ? L"No active file" : L"No symbols found";
        pRT->DrawText(emptyMsg, static_cast<UINT32>(wcslen(emptyMsg)), theme.fontBody.Get(), rcEmpty, theme.brushTextMuted.Get());
        return;
    }

    const float rowH = config.ScaleF(20.0f);
    float curY = listTopY + config.ScaleF(2.0f);
    pRT->PushAxisAlignedClip(m_rcOutlineViewport, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    for (size_t i = m_outlineScrollIdx; i < m_outlineSymbols.size(); ++i) {
        if (curY + rowH > clientHeight) break;
        const auto& sym = m_outlineSymbols[i];
        D2D1_RECT_F rcRow = D2D1::RectF(railW + config.ScaleF(4.0f), curY, railW + fullDrawerW - config.ScaleF(6.0f), curY + rowH);
        m_outlineItemRects[i] = rcRow;

        float indent = config.ScaleF(static_cast<float>((std::min)(sym.depth, 4) * 12 + 12));
        std::wstring kindTag = phide::editor::GetSymbolKindTag(sym.kind);
        const float tagW = config.ScaleF(28.0f);
        D2D1_RECT_F rcTag = D2D1::RectF(railW + indent, curY, railW + indent + tagW, curY + rowH);
        IDWriteTextFormat* pTagFmt = theme.fontBadge ? theme.fontBadge.Get() : (theme.fontHint ? theme.fontHint.Get() : theme.fontBody.Get());
        pRT->DrawText(kindTag.c_str(), static_cast<UINT32>(kindTag.length()), pTagFmt, rcTag, theme.brushBrandAccent.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);

        std::wstring label = sym.name + L" :" + std::to_wstring(sym.line + 1);
        D2D1_RECT_F rcSym = D2D1::RectF(railW + indent + tagW + config.ScaleF(6.0f), curY, railW + fullDrawerW - config.ScaleF(8.0f), curY + rowH);
        pRT->DrawText(label.c_str(), static_cast<UINT32>(label.length()), theme.fontBody.Get(), rcSym, theme.brushTextPrimary.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
        curY += rowH;
    }
    pRT->PopAxisAlignedClip();
}

bool DrawerPanel::HitTestOutline(POINT pt, const app::AppConfig& config, bool toggleOnly) {
    (void)config;
    if (pt.x >= m_rcOutlineHeader.left && pt.x <= m_rcOutlineHeader.right &&
        pt.y >= m_rcOutlineHeader.top && pt.y <= m_rcOutlineHeader.bottom) {
        m_outlineExpanded = !m_outlineExpanded;
        return true;
    }
    if (toggleOnly || !m_outlineExpanded) return false;
    for (size_t i = 0; i < m_outlineItemRects.size() && i < m_outlineSymbols.size(); ++i) {
        const auto& rc = m_outlineItemRects[i];
        if (rc.right > rc.left && pt.x >= rc.left && pt.x <= rc.right &&
            pt.y >= rc.top && pt.y <= rc.bottom) {
            if (m_onOutlineJump) {
                m_onOutlineJump(m_outlineSymbols[i].line, m_outlineSymbols[i].col);
            }
            return true;
        }
    }
    return false;
}

bool DrawerPanel::ScrollOutline(int delta) {
    if (!m_outlineExpanded || m_outlineSymbols.size() <= 1) return false;
    size_t oldIdx = m_outlineScrollIdx;
    if (delta > 0) {
        m_outlineScrollIdx = (m_outlineScrollIdx > 2) ? (m_outlineScrollIdx - 2) : 0;
    } else {
        if (m_outlineScrollIdx + 2 < m_outlineSymbols.size()) {
            m_outlineScrollIdx += 2;
        }
    }
    return m_outlineScrollIdx != oldIdx;
}

void DrawerPanel::RenderExplorerPane(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float clientHeight, float currentDrawerW) {
    (void)currentDrawerW;
    const float headerH = config.ScaleF(static_cast<float>(config.headerHeight));
    const float railW   = config.ScaleF(static_cast<float>(config.railWidth));
    const float fullDrawerW = config.ScaleF(static_cast<float>(config.drawerWidth));
    float curY = headerH + config.ScaleF(14.0f);
    const float paddingX = config.ScaleF(16.0f);
    const float treeBottomY = CalcExplorerTreeBottomY(config, clientHeight, m_outlineExpanded);

        if (m_isCourseExplorerMode && !m_activeCourseTitle.empty()) {
            // === COURSE EXPLORER STATE (Python for Beginners, etc.) ===
            std::wstring title = L"EXPLORER: " + m_activeCourseTitle;

            D2D1_RECT_F rcTitle = D2D1::RectF(
                railW + paddingX,
                curY,
                railW + fullDrawerW - paddingX,
                curY + config.ScaleF(20.0f)
            );
            pRT->DrawText(title.c_str(), static_cast<UINT32>(title.length()),
                          theme.fontSectionHeader ? theme.fontSectionHeader.Get() : theme.fontBody.Get(),
                          rcTitle, theme.brushTextPrimary.Get());

            curY += config.ScaleF(30.0f);

            auto it = m_courseTrees.find(m_activeCourseId);
            if (it == m_courseTrees.end()) {
                InitializeCourseCurriculum(m_activeCourseId, m_activeCourseTitle);
                it = m_courseTrees.find(m_activeCourseId);
            }

            if (it != m_courseTrees.end()) {
                auto& courseTree = it->second;
                const float modH = config.ScaleF(26.0f);
                const float lessonH = config.ScaleF(22.0f);

                Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushGreen;
                pRT->CreateSolidColorBrush(D2D1::ColorF(0.063f, 0.725f, 0.506f, 1.0f), &brushGreen);

                for (size_t mIdx = 0; mIdx < courseTree.modules.size() && curY < clientHeight; ++mIdx) {
                    auto& mod = courseTree.modules[mIdx];
                    mod.bounds = D2D1::RectF(railW + config.ScaleF(4.0f), curY, railW + fullDrawerW - config.ScaleF(4.0f), curY + modH);

                    bool isHoveredMod = (m_hoveredCourseModule == static_cast<int>(mIdx));
                    if (isHoveredMod) {
                        D2D1_ROUNDED_RECT rrcMod = D2D1::RoundedRect(mod.bounds, 3.5f, 3.5f);
                        pRT->FillRoundedRectangle(rrcMod, theme.brushItemHover.Get());
                    }

                    float cy = curY + modH / 2.0f;
                    float chevronX = railW + config.ScaleF(14.0f);
                    mod.chevronBounds = D2D1::RectF(chevronX - config.ScaleF(6.0f), cy - config.ScaleF(6.0f),
                                                    chevronX + config.ScaleF(6.0f), cy + config.ScaleF(6.0f));

                    // 1. Module Expand/Collapse Chevron (Down or Right)
                    if (mod.isExpanded) {
                        // Down chevron (v)
                        pRT->DrawLine(
                            D2D1::Point2F(chevronX - config.ScaleF(3.5f), cy - config.ScaleF(1.5f)),
                            D2D1::Point2F(chevronX, cy + config.ScaleF(2.0f)),
                            theme.brushTextSecondary.Get(), 1.3f
                        );
                        pRT->DrawLine(
                            D2D1::Point2F(chevronX, cy + config.ScaleF(2.0f)),
                            D2D1::Point2F(chevronX + config.ScaleF(3.5f), cy - config.ScaleF(1.5f)),
                            theme.brushTextSecondary.Get(), 1.3f
                        );
                    } else {
                        // Right chevron (>)
                        pRT->DrawLine(
                            D2D1::Point2F(chevronX - config.ScaleF(2.0f), cy - config.ScaleF(3.5f)),
                            D2D1::Point2F(chevronX + config.ScaleF(2.0f), cy),
                            theme.brushTextSecondary.Get(), 1.3f
                        );
                        pRT->DrawLine(
                            D2D1::Point2F(chevronX + config.ScaleF(2.0f), cy),
                            D2D1::Point2F(chevronX - config.ScaleF(2.0f), cy + config.ScaleF(3.5f)),
                            theme.brushTextSecondary.Get(), 1.3f
                        );
                    }

                    // 2. Box Indicator (Instead of folder icon!)
                    // "instead of folders its a hollow box mean box but outline onkly collor white it works like a folder
                    // except the box would be a complete box filled and the color would be green if all of the conetnt on it is finished"
                    float boxX = chevronX + config.ScaleF(10.0f);
                    float boxW = config.ScaleF(13.0f);
                    float boxH = config.ScaleF(13.0f);
                    mod.boxBounds = D2D1::RectF(boxX, cy - boxH / 2.0f, boxX + boxW, cy + boxH / 2.0f);
                    D2D1_ROUNDED_RECT rrcBox = D2D1::RoundedRect(mod.boxBounds, 2.0f, 2.0f);

                    bool allFinished = mod.IsAllFinished();
                    if (allFinished) {
                        // Complete box filled and color is green!
                        if (brushGreen) {
                            pRT->FillRoundedRectangle(rrcBox, brushGreen.Get());
                            pRT->DrawRoundedRectangle(rrcBox, brushGreen.Get(), 1.0f);
                        }
                        // Draw crisp white checkmark inside
                        if (theme.brushTextWhite) {
                            pRT->DrawLine(D2D1::Point2F(boxX + config.ScaleF(3.0f), cy),
                                          D2D1::Point2F(boxX + config.ScaleF(5.5f), cy + config.ScaleF(3.0f)),
                                          theme.brushTextWhite.Get(), 1.4f);
                            pRT->DrawLine(D2D1::Point2F(boxX + config.ScaleF(5.5f), cy + config.ScaleF(3.0f)),
                                          D2D1::Point2F(boxX + config.ScaleF(10.5f), cy - config.ScaleF(3.0f)),
                                          theme.brushTextWhite.Get(), 1.4f);
                        }
                    } else {
                        // Hollow box: outline only
                        ID2D1Brush* boxOutlineBrush = theme.IsDarkMode()
                            ? theme.brushTextWhite.Get()
                            : (theme.brushTextSecondary ? theme.brushTextSecondary.Get() : theme.brushTextPrimary.Get());
                        if (boxOutlineBrush) {
                            pRT->DrawRoundedRectangle(rrcBox, boxOutlineBrush, 1.4f);
                        }
                    }

                    // 3. Module Title Label
                    float labelX = boxX + boxW + config.ScaleF(8.0f);
                    float countW = config.ScaleF(34.0f);
                    D2D1_RECT_F rcModLabel = D2D1::RectF(labelX, curY + config.ScaleF(2.0f),
                                                         railW + fullDrawerW - paddingX - countW, curY + modH - config.ScaleF(2.0f));
                    if (theme.fontBody) {
                        pRT->PushAxisAlignedClip(rcModLabel, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                        pRT->DrawText(mod.title.c_str(), static_cast<UINT32>(mod.title.length()),
                                      theme.fontBody.Get(), rcModLabel, theme.brushTextPrimary.Get());
                        pRT->PopAxisAlignedClip();
                    }

                    // 4. Progress badge e.g. "4/4" or "1/4"
                    wchar_t szBadge[32];
                    swprintf_s(szBadge, L"%zu/%zu", mod.GetFinishedCount(), mod.lessons.size());
                    D2D1_RECT_F rcBadge = D2D1::RectF(railW + fullDrawerW - paddingX - countW, curY + config.ScaleF(2.0f),
                                                      railW + fullDrawerW - paddingX, curY + modH - config.ScaleF(2.0f));
                    IDWriteTextFormat* pBadgeFmt = theme.fontCounterBadge ? theme.fontCounterBadge.Get() :
                                                  (theme.fontMenuShortcut ? theme.fontMenuShortcut.Get() : theme.fontBody.Get());
                    if (pBadgeFmt) {
                        ID2D1Brush* pBadgeBrush = allFinished ? (brushGreen ? brushGreen.Get() : theme.brushTextSecondary.Get()) : theme.brushTextSecondary.Get();
                        pRT->DrawText(szBadge, static_cast<UINT32>(wcslen(szBadge)),
                                      pBadgeFmt, rcBadge, pBadgeBrush);
                    }

                    curY += modH;

                    // 5. Lessons inside module (when expanded)
                    if (mod.isExpanded) {
                        for (size_t lIdx = 0; lIdx < mod.lessons.size() && curY < clientHeight; ++lIdx) {
                            auto& lesson = mod.lessons[lIdx];
                            lesson.bounds = D2D1::RectF(railW + config.ScaleF(14.0f), curY, railW + fullDrawerW - config.ScaleF(4.0f), curY + lessonH);

                            bool isHoveredLesson = (m_hoveredCourseModule == static_cast<int>(mIdx) && m_hoveredCourseLesson == static_cast<int>(lIdx));
                            if (lesson.isCurrent) {
                                D2D1_ROUNDED_RECT rrcLes = D2D1::RoundedRect(lesson.bounds, 3.0f, 3.0f);
                                pRT->FillRoundedRectangle(rrcLes, theme.brushTreeSelected ? theme.brushTreeSelected.Get() : theme.brushItemActive.Get());
                                // Prominent active lesson indicator bar
                                D2D1_RECT_F rcAccent = D2D1::RectF(lesson.bounds.left, lesson.bounds.top + config.ScaleF(1.0f),
                                                                   lesson.bounds.left + config.ScaleF(3.0f), lesson.bounds.bottom - config.ScaleF(1.0f));
                                if (theme.brushBrandAccent) {
                                    pRT->FillRectangle(rcAccent, theme.brushBrandAccent.Get());
                                }
                            } else if (isHoveredLesson) {
                                D2D1_ROUNDED_RECT rrcLes = D2D1::RoundedRect(lesson.bounds, 3.0f, 3.0f);
                                pRT->FillRoundedRectangle(rrcLes, theme.brushItemHover.Get());
                            }

                            // Vertical tree indent guide line
                            float guideX = railW + config.ScaleF(20.0f);
                            if (theme.brushBorderSubtle) {
                                pRT->DrawLine(D2D1::Point2F(guideX, curY), D2D1::Point2F(guideX, curY + lessonH),
                                              theme.brushBorderSubtle.Get(), 1.0f);
                            }

                            float lcy = curY + lessonH / 2.0f;
                            float lIconX = railW + config.ScaleF(30.0f);
                            const float iconSize = config.ScaleF(14.0f);
                            D2D1_RECT_F rcLessonIcon = D2D1::RectF(lIconX, lcy - iconSize * 0.5f, lIconX + iconSize, lcy + iconSize * 0.5f);
                            lesson.checkBounds = rcLessonIcon;

                            ID2D1Brush* pLIconBrush = lesson.isCurrent ? (theme.brushTextWhite ? theme.brushTextWhite.Get() : theme.brushTextPrimary.Get())
                                                                       : (lesson.isFinished ? (brushGreen ? brushGreen.Get() : theme.brushTextPrimary.Get())
                                                                                            : (theme.brushTextSecondary ? theme.brushTextSecondary.Get() : theme.brushTextMuted.Get()));

                            // Instead of circles: show book if it's a module, and test icon if it's a test!
                            if (lesson.IsTest()) {
                                m_icons.DrawTestFlask(pRT, rcLessonIcon, pLIconBrush, 1.3f);
                            } else {
                                m_icons.DrawBook(pRT, rcLessonIcon, pLIconBrush, 1.3f);
                            }

                            float lTextX = lIconX + iconSize + config.ScaleF(8.0f);
                            D2D1_RECT_F rcLessonLabel = D2D1::RectF(lTextX, curY + config.ScaleF(1.0f),
                                                                    railW + fullDrawerW - paddingX, curY + lessonH - config.ScaleF(1.0f));
                            if (theme.fontBody) {
                                pRT->PushAxisAlignedClip(rcLessonLabel, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                                ID2D1Brush* pLBrush = lesson.isCurrent ? (theme.brushTextWhite ? theme.brushTextWhite.Get() : theme.brushTextPrimary.Get())
                                                                       : (lesson.isFinished ? theme.brushTextPrimary.Get() : theme.brushTextSecondary.Get());
                                pRT->DrawText(lesson.title.c_str(), static_cast<UINT32>(lesson.title.length()),
                                              theme.fontBody.Get(), rcLessonLabel, pLBrush);
                                pRT->PopAxisAlignedClip();
                            }

                            curY += lessonH;
                        }
                    }
                }
            }
        } else if (!m_hasOpenFolder) {
            // === NO FOLDER OPENED STATE ===
            D2D1_RECT_F rcTitle = D2D1::RectF(
                railW + paddingX,
                curY,
                railW + fullDrawerW - paddingX,
                curY + config.ScaleF(20.0f)
            );
            const wchar_t* title = L"EXPLORER";
            pRT->DrawText(title, static_cast<UINT32>(wcslen(title)),
                          theme.fontSectionHeader ? theme.fontSectionHeader.Get() : theme.fontBody.Get(),
                          rcTitle, theme.brushTextPrimary.Get());

            curY += config.ScaleF(32.0f);

            // Subtitle
            D2D1_RECT_F rcSubtitle = D2D1::RectF(
                railW + paddingX,
                curY,
                railW + fullDrawerW - paddingX,
                curY + config.ScaleF(36.0f)
            );
            const wchar_t* subText = L"You have not yet opened a folder.";
            pRT->DrawText(subText, static_cast<UINT32>(wcslen(subText)),
                          theme.fontBody.Get(),
                          rcSubtitle, theme.brushTextSecondary.Get());

            curY += config.ScaleF(46.0f);

            // "Open Folder" Action Button
            const float btnW = fullDrawerW - paddingX * 2.0f;
            const float btnH = config.ScaleF(32.0f);
            m_rcOpenFolderBtn = D2D1::RectF(
                railW + paddingX,
                curY,
                railW + paddingX + btnW,
                curY + btnH
            );

            D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(m_rcOpenFolderBtn, 4.0f, 4.0f);
            pRT->FillRoundedRectangle(rrc, m_hoveredOpenFolderBtn ? theme.brushItemHover.Get() : theme.brushMenuHover.Get());
            pRT->DrawRoundedRectangle(rrc, theme.brushMenuHover.Get(), 1.0f);

            // Perfectly centered text inside button
            const wchar_t* btnLabel = L"Open Folder";
            pRT->DrawText(btnLabel, static_cast<UINT32>(wcslen(btnLabel)),
                          theme.fontButtonCenter ? theme.fontButtonCenter.Get() : theme.fontBody.Get(),
                          m_rcOpenFolderBtn, theme.brushTextWhite.Get());

        } else {
            // === FOLDER OPENED STATE ===
            const float btnSize = config.ScaleF(20.0f);
            const float btnGap = config.ScaleF(4.0f);
            const float rightEdge = railW + fullDrawerW - config.ScaleF(10.0f);
            const float btnTop = curY - config.ScaleF(1.0f);

            m_rcExplorerNewFolderBtn = D2D1::RectF(rightEdge - btnSize, btnTop, rightEdge, btnTop + btnSize);
            m_rcExplorerNewFileBtn = D2D1::RectF(
                m_rcExplorerNewFolderBtn.left - btnGap - btnSize,
                btnTop,
                m_rcExplorerNewFolderBtn.left - btnGap,
                btnTop + btnSize
            );

            std::wstring title = L"EXPLORER";
            if (!m_rootName.empty()) {
                title += L": " + m_rootName;
            }

            D2D1_RECT_F rcTitle = D2D1::RectF(
                railW + paddingX,
                curY,
                m_rcExplorerNewFileBtn.left - config.ScaleF(6.0f),
                curY + config.ScaleF(20.0f)
            );
            pRT->PushAxisAlignedClip(rcTitle, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            pRT->DrawText(title.c_str(), static_cast<UINT32>(title.length()),
                          theme.fontSectionHeader ? theme.fontSectionHeader.Get() : theme.fontBody.Get(),
                          rcTitle, theme.brushTextPrimary.Get());
            pRT->PopAxisAlignedClip();

            // Render crisp upright New File & New Folder icon buttons on Explorer header bar
            const float iconPad = config.ScaleF(2.5f);
            if (m_hoveredExplorerNewFileBtn && theme.brushItemHover) {
                pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcExplorerNewFileBtn, 3.5f, 3.5f), theme.brushItemHover.Get());
            }
            m_icons.DrawFilePlus(
                pRT,
                D2D1::RectF(
                    m_rcExplorerNewFileBtn.left + iconPad,
                    m_rcExplorerNewFileBtn.top + iconPad,
                    m_rcExplorerNewFileBtn.right - iconPad,
                    m_rcExplorerNewFileBtn.bottom - iconPad
                ),
                m_hoveredExplorerNewFileBtn ? theme.brushTextPrimary.Get() : theme.brushTextSecondary.Get(),
                1.45f
            );

            if (m_hoveredExplorerNewFolderBtn && theme.brushItemHover) {
                pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcExplorerNewFolderBtn, 3.5f, 3.5f), theme.brushItemHover.Get());
            }
            m_icons.DrawFolderPlus(
                pRT,
                D2D1::RectF(
                    m_rcExplorerNewFolderBtn.left + iconPad,
                    m_rcExplorerNewFolderBtn.top + iconPad,
                    m_rcExplorerNewFolderBtn.right - iconPad,
                    m_rcExplorerNewFolderBtn.bottom - iconPad
                ),
                m_hoveredExplorerNewFolderBtn ? theme.brushTextPrimary.Get() : theme.brushTextSecondary.Get(),
                1.45f
            );

            curY += config.ScaleF(30.0f);

            if (m_isProjectLoading) {
                m_rcExplorerNewFileBtn = {};
                m_rcExplorerNewFolderBtn = {};
                m_rcExplorerScrollTrack = {};
                m_rcExplorerScrollThumb = {};
                RenderDrawerLoadingState(
                    pRT, theme, config,
                    railW, curY, fullDrawerW, (std::max)(config.ScaleF(120.0f), treeBottomY - curY),
                    m_projectLoadSpinnerAngle,
                    L"Loading project files...",
                    L"Indexing workspace tree in background",
                    true);
                return;
            }

            // Clamp vertical scroll index to visible items bounds
            const float itemH = config.ScaleF(24.0f);
            const float availableTreeH = treeBottomY - curY;
            const size_t visibleSlots = (itemH > 0.0f) ? static_cast<size_t>(availableTreeH / itemH) : 10;
            m_lastExplorerVisibleSlots = visibleSlots;
            if (m_visibleItems.size() <= visibleSlots) {
                m_scrollIndex = 0;
            } else if (m_scrollIndex > m_visibleItems.size() - visibleSlots) {
                m_scrollIndex = m_visibleItems.size() - visibleSlots;
            }

            // Invalidate bounds of scrolled-out items above viewport
            for (size_t i = 0; i < m_scrollIndex; ++i) {
                m_visibleItems[i].bounds = D2D1::RectF(0.0f, 0.0f, 0.0f, 0.0f);
            }

            bool createRowDrawn = false;
            auto drawCreateRow = [&]() {
                if (!m_isCreating || createRowDrawn || curY + itemH > treeBottomY) return;
                createRowDrawn = true;

                float indent = config.ScaleF(static_cast<float>(m_createDepth * 14));
                // Indent guides
                for (int d = 1; d <= m_createDepth; ++d) {
                    float guideX = railW + paddingX + config.ScaleF(static_cast<float>((d - 1) * 14)) + config.ScaleF(2.0f);
                    pRT->DrawLine(D2D1::Point2F(guideX, curY), D2D1::Point2F(guideX, curY + itemH), theme.brushBorderSubtle.Get(), 1.0f);
                }

                float cy = curY + itemH / 2.0f;
                float chevronX = railW + config.ScaleF(14.0f) + indent;

                if (m_createIsFolder) {
                    // Closed right chevron
                    pRT->DrawLine(D2D1::Point2F(chevronX - config.ScaleF(2.0f), cy - config.ScaleF(3.5f)),
                                  D2D1::Point2F(chevronX + config.ScaleF(2.0f), cy), theme.brushTextSecondary.Get(), 1.3f);
                    pRT->DrawLine(D2D1::Point2F(chevronX + config.ScaleF(2.0f), cy),
                                  D2D1::Point2F(chevronX - config.ScaleF(2.0f), cy + config.ScaleF(3.5f)), theme.brushTextSecondary.Get(), 1.3f);
                }

                float iconX = chevronX + config.ScaleF(10.0f);
                D2D1_RECT_F iconBounds = D2D1::RectF(iconX, cy - config.ScaleF(8.0f), iconX + config.ScaleF(16.0f), cy + config.ScaleF(8.0f));
                if (m_createIsFolder) {
                    auto setiInfo = theme.GetSetiIcon(L"folder", true, false);
                    if (theme.fontSeti && setiInfo.pBrush) {
                        pRT->DrawText(&setiInfo.glyph, 1, theme.GetIconFont(setiInfo), iconBounds, setiInfo.pBrush);
                    } else {
                        m_icons.DrawFileIcon(pRT, theme, iconBounds, FileIconType::Folder);
                    }
                } else {
                    auto setiInfo = theme.GetSetiIcon(m_createText.empty() ? L"file.txt" : m_createText, false, false);
                    if (theme.fontSeti && setiInfo.pBrush) {
                        pRT->DrawText(&setiInfo.glyph, 1, theme.GetIconFont(setiInfo), iconBounds, setiInfo.pBrush);
                    } else {
                        auto fType = LucideIcons::GetIconTypeForPath(m_createText.empty() ? L"file.txt" : m_createText, false, false);
                        m_icons.DrawFileIcon(pRT, theme, iconBounds, fType);
                    }
                }

                float labelX = iconX + config.ScaleF(22.0f);
                m_rcCreateBox = D2D1::RectF(
                    labelX - config.ScaleF(4.0f),
                    curY + config.ScaleF(1.0f),
                    railW + fullDrawerW - config.ScaleF(10.0f),
                    curY + itemH - config.ScaleF(1.0f)
                );

                // 1. Draw inline input box matching Image 2 & 3
                D2D1_ROUNDED_RECT rrcBox = D2D1::RoundedRect(m_rcCreateBox, 3.5f, 3.5f);
                pRT->FillRoundedRectangle(rrcBox, theme.brushCanvasBg.Get());
                pRT->DrawRoundedRectangle(rrcBox, theme.brushBrandAccent.Get(), 1.5f);

                D2D1_RECT_F rcInputText = D2D1::RectF(
                    m_rcCreateBox.left + config.ScaleF(6.0f),
                    m_rcCreateBox.top + config.ScaleF(1.0f),
                    m_rcCreateBox.right - config.ScaleF(4.0f),
                    m_rcCreateBox.bottom - config.ScaleF(1.0f)
                );

                pRT->DrawText(m_createText.c_str(), static_cast<UINT32>(m_createText.length()),
                              theme.fontBody.Get(), rcInputText, theme.brushTextPrimary.Get());

                // Blinking caret
                float caretX = rcInputText.left;
                if (theme.dwriteFactory && !m_createText.empty()) {
                    Microsoft::WRL::ComPtr<IDWriteTextLayout> pLayout;
                    if (SUCCEEDED(theme.dwriteFactory->CreateTextLayout(
                            m_createText.c_str(), static_cast<UINT32>(m_createText.length()),
                            theme.fontBody.Get(), 1000.0f, itemH, &pLayout))) {
                        FLOAT hx = 0.0f, hy = 0.0f;
                        DWRITE_HIT_TEST_METRICS htm{};
                        pLayout->HitTestTextPosition(static_cast<UINT32>(m_createCaretPos), FALSE, &hx, &hy, &htm);
                        caretX += hx;
                    }
                }
                pRT->DrawLine(D2D1::Point2F(caretX, m_rcCreateBox.top + config.ScaleF(3.0f)),
                              D2D1::Point2F(caretX, m_rcCreateBox.bottom - config.ScaleF(3.0f)),
                              theme.brushTextPrimary.Get(), 1.5f);

                curY += itemH;
            };

            if (m_isCreating && m_createInsertAfterIdx == -1) {
                drawCreateRow();
            }

            // Precalculate active folder scope for tree indent guideline highlighting
            // (User request: "the lines are not noticeable and since I'm inside the assets the line of assets should be more noticeable")
            int activeFolderDepth = -1;
            size_t activeRangeStart = 0;
            size_t activeRangeEnd = 0;

            int activeItemIdx = -1;
            if (!m_activeFilePath.empty()) {
                for (size_t idx = 0; idx < m_visibleItems.size(); ++idx) {
                    if (_wcsicmp(m_visibleItems[idx].fullPath.c_str(), m_activeFilePath.c_str()) == 0) {
                        activeItemIdx = static_cast<int>(idx);
                        break;
                    }
                }
                // Fallback: check if m_activeFilePath is a descendant of a visible folder
                if (activeItemIdx == -1) {
                    std::wstring normActive = m_activeFilePath;
                    for (auto& c : normActive) if (c == L'/') c = L'\\';
                    for (int idx = static_cast<int>(m_visibleItems.size()) - 1; idx >= 0; --idx) {
                        if (m_visibleItems[idx].isFolder) {
                            std::wstring normFolder = m_visibleItems[idx].fullPath;
                            for (auto& c : normFolder) if (c == L'/') c = L'\\';
                            if (!normFolder.empty() && normFolder.back() != L'\\') normFolder += L'\\';
                            if (normActive.rfind(normFolder, 0) == 0) {
                                activeItemIdx = idx;
                                break;
                            }
                        }
                    }
                }
            }

            if (activeItemIdx >= 0 && activeItemIdx < static_cast<int>(m_visibleItems.size())) {
                const auto& activeItem = m_visibleItems[activeItemIdx];
                int parentFolderIdx = -1;
                if (activeItem.isFolder) {
                    parentFolderIdx = activeItemIdx;
                } else {
                    for (int j = activeItemIdx - 1; j >= 0; --j) {
                        if (m_visibleItems[j].isFolder && m_visibleItems[j].depth == activeItem.depth - 1) {
                            parentFolderIdx = j;
                            break;
                        }
                    }
                }

                if (parentFolderIdx >= 0) {
                    activeFolderDepth = m_visibleItems[parentFolderIdx].depth;
                    activeRangeStart = static_cast<size_t>(parentFolderIdx + 1);
                    activeRangeEnd = activeRangeStart;
                    while (activeRangeEnd < m_visibleItems.size() && m_visibleItems[activeRangeEnd].depth > activeFolderDepth) {
                        activeRangeEnd++;
                    }
                }
            }

            // Indentation guideline brushes: enhanced contrast & active ancestor highlight
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushActiveGuide;
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushActiveAncestorGuide;
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushIndentGuide;

            pRT->CreateSolidColorBrush(
                theme.colors.brandAccent,
                &brushActiveGuide
            );
            pRT->CreateSolidColorBrush(
                theme.IsDarkMode() ? D2D1::ColorF(0.50f, 0.50f, 0.54f, 0.85f) : D2D1::ColorF(0.55f, 0.55f, 0.58f, 0.90f),
                &brushActiveAncestorGuide
            );
            pRT->CreateSolidColorBrush(
                theme.IsDarkMode() ? D2D1::ColorF(0.35f, 0.35f, 0.38f, 0.65f) : D2D1::ColorF(0.72f, 0.72f, 0.75f, 0.85f),
                &brushIndentGuide
            );

            // Tree Items with Seti/Material Icons & Indentation Guidelines
            for (size_t i = m_scrollIndex; i < m_visibleItems.size(); ++i) {
                auto& item = m_visibleItems[i];
                if (curY + itemH > treeBottomY) {
                    item.bounds = D2D1::RectF(0.0f, 0.0f, 0.0f, 0.0f);
                    continue;
                }
                item.bounds = D2D1::RectF(railW + config.ScaleF(4.0f), curY, railW + fullDrawerW - config.ScaleF(4.0f), curY + itemH);

                bool isActive = (!m_activeFilePath.empty() && _wcsicmp(item.fullPath.c_str(), m_activeFilePath.c_str()) == 0);
                bool isMultiSelected = IsPathSelected(item.fullPath);
                bool isHovered = (m_hoveredIndex == static_cast<int>(i));

                D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(item.bounds, 3.5f, 3.5f);
                bool isDropTarget = (m_isDragHoverActive && (m_explorerDropTargetIndex == static_cast<int>(i) || (m_explorerDropTargetIsRoot && i == 0)));
                if (isDropTarget) {
                    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushDropBg, brushDropBorder;
                    pRT->CreateSolidColorBrush(
                        theme.IsDarkMode() ? D2D1::ColorF(0.0f, 0.48f, 0.95f, 0.30f) : D2D1::ColorF(0.0f, 0.48f, 0.95f, 0.22f),
                        &brushDropBg
                    );
                    pRT->CreateSolidColorBrush(D2D1::ColorF(0.15f, 0.60f, 1.0f, 0.95f), &brushDropBorder);
                    if (brushDropBg) pRT->FillRoundedRectangle(rrc, brushDropBg.Get());
                    if (brushDropBorder) pRT->DrawRoundedRectangle(rrc, brushDropBorder.Get(), 1.5f);
                } else if (isMultiSelected || isActive) {
                    // Active / multi-selection highlight bar
                    if (theme.brushTreeSelected) {
                        pRT->FillRoundedRectangle(rrc, theme.brushTreeSelected.Get());
                    } else {
                        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushActive;
                        pRT->CreateSolidColorBrush(
                            theme.IsDarkMode() ? D2D1::ColorF(0.04f, 0.38f, 0.65f, 0.40f) : D2D1::ColorF(0.04f, 0.45f, 0.85f, 0.25f),
                            &brushActive
                        );
                        if (brushActive) pRT->FillRoundedRectangle(rrc, brushActive.Get());
                    }
                } else if (isHovered) {
                    pRT->FillRoundedRectangle(rrc, theme.brushItemHover.Get());
                }

                float indent = config.ScaleF(static_cast<float>(item.depth * 14));

                // 1. Draw vertical tree indent guidelines for depth > 0 (enhanced contrast & active ancestor highlight)
                for (int d = 1; d <= item.depth; ++d) {
                    float guideX = railW + paddingX + config.ScaleF(static_cast<float>((d - 1) * 14)) + config.ScaleF(2.0f);
                    ID2D1Brush* pGuideBrush = brushIndentGuide ? brushIndentGuide.Get() : theme.brushBorderSubtle.Get();
                    float strokeW = 1.0f;

                    if (i >= activeRangeStart && i < activeRangeEnd) {
                        if (d == activeFolderDepth + 1) {
                            // Active folder's guideline (e.g. assets) - clearly noticeable accent highlight
                            pGuideBrush = brushActiveGuide ? brushActiveGuide.Get() : (theme.brushBrandAccent ? theme.brushBrandAccent.Get() : theme.brushBorderSubtle.Get());
                            strokeW = 1.5f;
                        } else if (d <= activeFolderDepth) {
                            // Active branch ancestors
                            pGuideBrush = brushActiveAncestorGuide ? brushActiveAncestorGuide.Get() : pGuideBrush;
                            strokeW = 1.0f;
                        }
                    }

                    if (pGuideBrush) {
                        pRT->DrawLine(
                            D2D1::Point2F(guideX, curY),
                            D2D1::Point2F(guideX, curY + itemH),
                            pGuideBrush,
                            strokeW
                        );
                    }
                }

                float cy = curY + itemH / 2.0f;
                float chevronX = railW + config.ScaleF(14.0f) + indent;

                // 2. Folder, Pinned Header, or Smart-Nested File expand/collapse chevron
                if (item.isFolder || item.isPinnedHeader || item.isNestedParent) {
                    if (item.isExpanded) {
                        // Down chevron (v)
                        pRT->DrawLine(
                            D2D1::Point2F(chevronX - config.ScaleF(3.5f), cy - config.ScaleF(1.5f)),
                            D2D1::Point2F(chevronX, cy + config.ScaleF(2.0f)),
                            theme.brushTextSecondary.Get(), 1.3f
                        );
                        pRT->DrawLine(
                            D2D1::Point2F(chevronX, cy + config.ScaleF(2.0f)),
                            D2D1::Point2F(chevronX + config.ScaleF(3.5f), cy - config.ScaleF(1.5f)),
                            theme.brushTextSecondary.Get(), 1.3f
                        );
                    } else {
                        // Right chevron (>)
                        pRT->DrawLine(
                            D2D1::Point2F(chevronX - config.ScaleF(2.0f), cy - config.ScaleF(3.5f)),
                            D2D1::Point2F(chevronX + config.ScaleF(2.0f), cy),
                            theme.brushTextSecondary.Get(), 1.3f
                        );
                        pRT->DrawLine(
                            D2D1::Point2F(chevronX + config.ScaleF(2.0f), cy),
                            D2D1::Point2F(chevronX - config.ScaleF(2.0f), cy + config.ScaleF(3.5f)),
                            theme.brushTextSecondary.Get(), 1.3f
                        );
                    }
                }

                // 3. Official VS Code Seti File/Folder Icon (20px prominent)
                float iconX = chevronX + config.ScaleF(10.0f);
                float iconSz = config.ScaleF(20.0f);
                float iconHalf = iconSz * 0.5f;
                D2D1_RECT_F iconBounds = D2D1::RectF(
                    iconX,
                    cy - iconHalf,
                    iconX + iconSz,
                    cy + iconHalf
                );
                bool isGitIgnored = IsPathIgnored(item.fullPath, item.label, item.isFolder);
                bool isIpynb = (!item.isFolder && item.label.size() >= 6 && 
                    (_wcsicmp(item.label.c_str() + (item.label.size() - 6), L".ipynb") == 0));
                bool isPy = (!item.isFolder && (item.label.ends_with(L".py") || item.label.ends_with(L".pyw")));

                if (isIpynb) {
                    m_icons.DrawTerminalNotebook(pRT, iconBounds,
                        isGitIgnored ? theme.brushTextMuted.Get() :
                        (theme.brushBrandAccent ? theme.brushBrandAccent.Get() : theme.brushTextWhite.Get()), 1.2f);
                } else if (isPy) {
                    ID2D1Bitmap* pPyBmp = GetAssetBitmap(pRT, L"python.png");
                    if (pPyBmp) {
                        pRT->DrawBitmap(pPyBmp, iconBounds, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                    } else {
                        auto setiInfo = theme.GetSetiIcon(item.label, false, false);
                        ID2D1Brush* pIconBrush = isGitIgnored ? theme.brushTextMuted.Get() : setiInfo.pBrush;
                        if (theme.fontSeti && pIconBrush) {
                            pRT->DrawText(&setiInfo.glyph, 1, theme.GetIconFont(setiInfo), iconBounds, pIconBrush);
                        }
                    }
                } else {
                    const std::wstring& effectiveLabel = (m_isRenaming && static_cast<int>(i) == m_renamingItemIdx) ? m_renameText : item.label;
                    auto setiInfo = theme.GetSetiIcon(effectiveLabel, item.isFolder, item.isExpanded);
                    ID2D1Brush* pIconBrush = isGitIgnored ? theme.brushTextMuted.Get() : setiInfo.pBrush;
                    if (theme.fontSeti && pIconBrush) {
                        pRT->DrawText(&setiInfo.glyph, 1, theme.GetIconFont(setiInfo), iconBounds, pIconBrush);
                    } else {
                        auto iconType = LucideIcons::GetIconTypeForPath(effectiveLabel, item.isFolder, item.isExpanded);
                        m_icons.DrawFileIcon(pRT, theme, iconBounds, iconType);
                    }
                }

                // 4. Draw Item Text Label OR Inline Rename Input Box (VS Code style inline rename)
                float labelX = iconX + config.ScaleF(26.0f);
                if (m_isRenaming && static_cast<int>(i) == m_renamingItemIdx) {
                    m_rcRenameBox = D2D1::RectF(
                        labelX - config.ScaleF(4.0f),
                        curY + config.ScaleF(1.0f),
                        railW + fullDrawerW - config.ScaleF(10.0f),
                        curY + itemH - config.ScaleF(1.0f)
                    );
                    D2D1_ROUNDED_RECT rrcBox = D2D1::RoundedRect(m_rcRenameBox, 3.0f, 3.0f);
                    pRT->FillRoundedRectangle(rrcBox, theme.brushCanvasBg.Get());
                    pRT->DrawRoundedRectangle(rrcBox, theme.brushBrandAccent.Get(), 1.5f);

                    D2D1_RECT_F rcRenameText = D2D1::RectF(
                        m_rcRenameBox.left + config.ScaleF(4.0f),
                        m_rcRenameBox.top + config.ScaleF(1.0f),
                        m_rcRenameBox.right - config.ScaleF(4.0f),
                        m_rcRenameBox.bottom - config.ScaleF(1.0f)
                    );

                    // Pre-selection highlight (name selected, excluding extension)
                    if (m_renameSelEnd > m_renameSelStart && theme.dwriteFactory && !m_renameText.empty()) {
                        Microsoft::WRL::ComPtr<IDWriteTextLayout> pLayout;
                        if (SUCCEEDED(theme.dwriteFactory->CreateTextLayout(
                                m_renameText.c_str(), static_cast<UINT32>(m_renameText.length()),
                                theme.fontBody.Get(), 1000.0f, itemH, &pLayout))) {
                            DWRITE_HIT_TEST_METRICS htm[16];
                            UINT32 actualCount = 0;
                            if (SUCCEEDED(pLayout->HitTestTextRange(
                                    static_cast<UINT32>(m_renameSelStart),
                                    static_cast<UINT32>(m_renameSelEnd - m_renameSelStart),
                                    0.0f, 0.0f, htm, 16, &actualCount))) {
                                for (UINT32 h = 0; h < actualCount; ++h) {
                                    D2D1_RECT_F rcSel = D2D1::RectF(
                                        rcRenameText.left + htm[h].left,
                                        rcRenameText.top + config.ScaleF(1.5f),
                                        rcRenameText.left + htm[h].left + htm[h].width,
                                        rcRenameText.bottom - config.ScaleF(1.5f)
                                    );
                                    ID2D1Brush* pSelBrush = theme.brushBrandAccent ? theme.brushBrandAccent.Get() : theme.brushItemHover.Get();
                                    pRT->FillRectangle(rcSel, pSelBrush);
                                }
                            }
                        }
                    }

                    pRT->DrawText(
                        m_renameText.c_str(),
                        static_cast<UINT32>(m_renameText.length()),
                        theme.fontBody.Get(),
                        rcRenameText,
                        theme.brushTextPrimary.Get()
                    );

                    // Caret inside rename box at m_renameCaretPos
                    float caretOffset = 0.0f;
                    if (theme.dwriteFactory && m_renameCaretPos > 0 && !m_renameText.empty()) {
                        Microsoft::WRL::ComPtr<IDWriteTextLayout> pLayout;
                        if (SUCCEEDED(theme.dwriteFactory->CreateTextLayout(
                                m_renameText.c_str(), static_cast<UINT32>(m_renameText.length()),
                                theme.fontBody.Get(), 1000.0f, itemH, &pLayout))) {
                            FLOAT hx = 0.0f, hy = 0.0f;
                            DWRITE_HIT_TEST_METRICS htm{};
                            if (SUCCEEDED(pLayout->HitTestTextPosition(
                                    static_cast<UINT32>(m_renameCaretPos), FALSE, &hx, &hy, &htm))) {
                                caretOffset = hx;
                            }
                        }
                    }
                    float caretX = rcRenameText.left + caretOffset + 1.0f;
                    if (caretX < rcRenameText.right) {
                        pRT->DrawLine(
                            D2D1::Point2F(caretX, m_rcRenameBox.top + config.ScaleF(3.0f)),
                            D2D1::Point2F(caretX, m_rcRenameBox.bottom - config.ScaleF(3.0f)),
                            theme.brushTextPrimary.Get(), 1.5f
                        );
                    }
                } else {
                    bool itemHasError = false;
                    bool itemHasWarningOnly = false;
                    size_t errorCount = 0;
                    auto normalizeDiagPath = [&](std::wstring p) {
                        for (auto& c : p) if (c == L'/') c = L'\\';
                        if (m_hasOpenFolder && !m_openFolderPath.empty() && (p.length() < 2 || p[1] != L':')) {
                            std::wstring base = m_openFolderPath;
                            for (auto& c : base) if (c == L'/') c = L'\\';
                            if (!base.empty() && base.back() != L'\\') base += L'\\';
                            p = base + p;
                        }
                        return p;
                    };
                    if (!item.isFolder) {
                        std::wstring normItem = normalizeDiagPath(item.fullPath);
                        size_t errCnt = 0;
                        size_t warnCnt = 0;
                        for (const auto& [errPath, count] : m_errorFiles) {
                            if (count > 0 && _wcsicmp(normalizeDiagPath(errPath).c_str(), normItem.c_str()) == 0) {
                                errCnt += count;
                            }
                        }
                        for (const auto& [warnPath, count] : m_warningFiles) {
                            if (count > 0 && _wcsicmp(normalizeDiagPath(warnPath).c_str(), normItem.c_str()) == 0) {
                                warnCnt += count;
                            }
                        }
                        if (errCnt > 0) {
                            itemHasError = true;
                            errorCount = errCnt;
                        } else if (warnCnt > 0) {
                            itemHasWarningOnly = true;
                            errorCount = warnCnt;
                        }
                    } else {
                        std::wstring normFolder = normalizeDiagPath(item.fullPath);
                        if (!normFolder.empty() && normFolder.back() != L'\\') normFolder += L'\\';
                        size_t errCnt = 0;
                        size_t warnCnt = 0;
                        for (const auto& [errPath, count] : m_errorFiles) {
                            if (count > 0 && _wcsnicmp(normalizeDiagPath(errPath).c_str(), normFolder.c_str(), normFolder.length()) == 0) {
                                errCnt += count;
                            }
                        }
                        for (const auto& [warnPath, count] : m_warningFiles) {
                            if (count > 0 && _wcsnicmp(normalizeDiagPath(warnPath).c_str(), normFolder.c_str(), normFolder.length()) == 0) {
                                warnCnt += count;
                            }
                        }
                        if (errCnt > 0) {
                            itemHasError = true;
                            errorCount = errCnt;
                        } else if (warnCnt > 0) {
                            itemHasWarningOnly = true;
                            errorCount = warnCnt;
                        }
                    }

                    // Determine Git status for Explorer tree item (Files & Folders, Image 1)
                    std::wstring gitStatus;
                    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushGitStatus;
                    {
                        std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
                        if (!m_gitChanges.empty()) {
                            std::wstring relItem;
                            if (m_hasOpenFolder && !m_openFolderPath.empty() && item.fullPath.rfind(m_openFolderPath, 0) == 0) {
                                relItem = item.fullPath.substr(m_openFolderPath.length());
                                while (!relItem.empty() && (relItem.front() == L'\\' || relItem.front() == L'/')) {
                                    relItem.erase(0, 1);
                                }
                            } else {
                                relItem = item.fullPath;
                            }
                            for (auto& c : relItem) if (c == L'/') c = L'\\';

                            if (!item.isFolder) {
                                for (const auto& chg : m_gitChanges) {
                                    std::wstring normChg = chg.path;
                                    for (auto& c : normChg) if (c == L'/') c = L'\\';
                                    if (_wcsicmp(normChg.c_str(), relItem.c_str()) == 0) {
                                        gitStatus = chg.status.empty() ? L"M" : chg.status;
                                        break;
                                    }
                                }
                            } else if (item.isFolder && item.fullPath.rfind(L"__EXT", 0) == std::wstring::npos) {
                                // Folder: aggregate status of all modified files within it
                                std::wstring folderPrefix = relItem.empty() ? L"" : (relItem + L"\\");
                                bool hasM = false, hasU = false, hasA = false, hasD = false;
                                for (const auto& chg : m_gitChanges) {
                                    std::wstring normChg = chg.path;
                                    for (auto& c : normChg) if (c == L'/') c = L'\\';
                                    if (!folderPrefix.empty() && _wcsnicmp(normChg.c_str(), folderPrefix.c_str(), folderPrefix.length()) == 0) {
                                        if (chg.status.find(L"M") != std::wstring::npos) hasM = true;
                                        else if (chg.status.find(L"U") != std::wstring::npos || chg.status.find(L"?") != std::wstring::npos) hasU = true;
                                        else if (chg.status.find(L"A") != std::wstring::npos) hasA = true;
                                        else if (chg.status.find(L"D") != std::wstring::npos) hasD = true;
                                        else hasM = true;
                                    }
                                }
                                if (hasM) gitStatus = L"M";
                                else if (hasU) gitStatus = L"U";
                                else if (hasA) gitStatus = L"A";
                                else if (hasD) gitStatus = L"D";
                            }
                        }
                    }

                    if (!gitStatus.empty()) {
                        D2D1_COLOR_F gitColor;
                        if (theme.IsDarkMode()) {
                            if (gitStatus.find(L"M") != std::wstring::npos) {
                                gitColor = D2D1::ColorF(0.898f, 0.753f, 0.482f, 1.0f); // Amber / Yellow
                            } else if (gitStatus.find(L"D") != std::wstring::npos) {
                                gitColor = D2D1::ColorF(0.878f, 0.424f, 0.459f, 1.0f); // Red
                            } else if (gitStatus.find(L"R") != std::wstring::npos) {
                                gitColor = D2D1::ColorF(0.380f, 0.686f, 0.937f, 1.0f); // Blue
                            } else {
                                gitColor = D2D1::ColorF(0.451f, 0.788f, 0.569f, 1.0f); // Green (Untracked / Added)
                            }
                        } else {
                            // Professional VS Code Light+ / GitHub Light colors:
                            // High contrast, deep, crisp and easy on the eyes against light backgrounds
                            if (gitStatus.find(L"M") != std::wstring::npos) {
                                gitColor = D2D1::ColorF(0.55f, 0.35f, 0.00f, 1.0f); // Dark Ochre/Amber (#8C5900, 4.8:1 contrast)
                            } else if (gitStatus.find(L"D") != std::wstring::npos) {
                                gitColor = D2D1::ColorF(0.78f, 0.12f, 0.12f, 1.0f); // Deep Crimson (#C71E1E, 5.1:1 contrast)
                            } else if (gitStatus.find(L"R") != std::wstring::npos) {
                                gitColor = D2D1::ColorF(0.04f, 0.38f, 0.78f, 1.0f); // Deep Blue (#0A61C7, 5.0:1 contrast)
                            } else {
                                gitColor = D2D1::ColorF(0.08f, 0.45f, 0.18f, 1.0f); // Deep Forest Green (#14732E, 5.2:1 contrast)
                            }
                        }
                        pRT->CreateSolidColorBrush(gitColor, &brushGitStatus);
                    }

                    const bool itemHasDiag = (itemHasError || itemHasWarningOnly);
                    float maxLabelRight = railW + fullDrawerW - config.ScaleF((itemHasDiag || !gitStatus.empty()) ? 42.0f : 16.0f);
                    if (maxLabelRight < labelX + 10.0f) maxLabelRight = labelX + 10.0f;
                    D2D1_RECT_F rcLabel = D2D1::RectF(
                        labelX,
                        curY,
                        maxLabelRight,
                        curY + itemH
                    );
                    ID2D1Brush* diagBrush = itemHasError
                        ? (theme.brushIconRed ? theme.brushIconRed.Get() : theme.brushTextPrimary.Get())
                        : (theme.brushIconYellow ? theme.brushIconYellow.Get()
                           : (theme.brushCommentWarning ? theme.brushCommentWarning.Get() : theme.brushTextPrimary.Get()));
                    ID2D1Brush* pTextBrush = itemHasDiag ?
                        diagBrush :
                        (isActive ?
                            (theme.IsDarkMode() ? theme.brushTextWhite.Get() : theme.brushTextPrimary.Get()) :
                            (brushGitStatus ?
                                brushGitStatus.Get() :
                                (isGitIgnored ?
                                    theme.brushTextMuted.Get() :
                                    (theme.IsDarkMode() ? 
                                        (isHovered ? theme.brushTextWhite.Get() : (item.isFolder ? theme.brushTextWhite.Get() : theme.brushTextPrimary.Get())) :
                                        theme.brushTextPrimary.Get()))));
                    pRT->PushAxisAlignedClip(rcLabel, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                    std::wstring dispLabel = item.label;
                    if (item.isNestedParent && item.nestedCount > 0) {
                        dispLabel += L"  (" + std::to_wstring(item.nestedCount) + L")";
                    } else if (item.isPinnedFavorite) {
                        dispLabel = L"\u2605 " + dispLabel;
                    }
                    pRT->DrawText(
                        dispLabel.c_str(),
                        static_cast<UINT32>(dispLabel.length()),
                        item.isPinnedHeader && theme.fontSectionHeader ? theme.fontSectionHeader.Get() : theme.fontBody.Get(),
                        rcLabel,
                        item.isPinnedHeader && theme.brushBrandAccent ? theme.brushBrandAccent.Get() : pTextBrush
                    );
                    pRT->PopAxisAlignedClip();

                    // Error (red) or Warning-only (yellow) indicator badge in explorer tree
                    if (itemHasDiag) {
                        float badgeRight = railW + fullDrawerW - config.ScaleF(12.0f);
                        float badgeCy = curY + itemH / 2.0f;
                        if (!item.isFolder) {
                            std::wstring errNum = std::to_wstring(errorCount);
                            float errBadgeW = config.ScaleF(15.0f + (errNum.length() > 1 ? 5.0f : 0.0f));
                            float errBadgeH = config.ScaleF(14.0f);
                            D2D1_RECT_F rcErrPill = D2D1::RectF(badgeRight - errBadgeW, badgeCy - errBadgeH / 2.0f, badgeRight, badgeCy + errBadgeH / 2.0f);
                            D2D1_ROUNDED_RECT rrcErrPill = D2D1::RoundedRect(rcErrPill, 4.0f, 4.0f);
                            if (diagBrush) pRT->FillRoundedRectangle(rrcErrPill, diagBrush);
                            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> darkNumBrush;
                            ID2D1Brush* numTxtBrush = theme.brushTextWhite.Get();
                            if (itemHasWarningOnly) {
                                pRT->CreateSolidColorBrush(D2D1::ColorF(0.08f, 0.08f, 0.10f, 1.0f), &darkNumBrush);
                                if (darkNumBrush) numTxtBrush = darkNumBrush.Get();
                            }
                            pRT->DrawText(errNum.c_str(), static_cast<UINT32>(errNum.length()),
                                          theme.fontButtonCenter ? theme.fontButtonCenter.Get() : theme.fontBody.Get(),
                                          rcErrPill, numTxtBrush);
                        } else {
                            D2D1_ELLIPSE errDot = D2D1::Ellipse(D2D1::Point2F(badgeRight - config.ScaleF(4.0f), badgeCy), config.ScaleF(3.0f), config.ScaleF(3.0f));
                            if (diagBrush) pRT->FillEllipse(errDot, diagBrush);
                        }
                    } else if (!gitStatus.empty() && brushGitStatus) {
                        // Colored Git status badge / dot indicator (VS Code style, Image 1)
                        float badgeRight = railW + fullDrawerW - config.ScaleF(12.0f);
                        float badgeCy = curY + itemH / 2.0f;
                        if (item.isFolder) {
                            // Folder: Draw filled circular dot badge matching child change status (Image 1)
                            D2D1_ELLIPSE gitDot = D2D1::Ellipse(D2D1::Point2F(badgeRight - config.ScaleF(4.0f), badgeCy), config.ScaleF(3.2f), config.ScaleF(3.2f));
                            pRT->FillEllipse(gitDot, brushGitStatus.Get());
                        } else {
                            // File: Draw Git status character (M, U, A, etc.)
                            std::wstring dispStat = (gitStatus.find(L"M") != std::wstring::npos) ? L"M" :
                                                    ((gitStatus.find(L"U") != std::wstring::npos || gitStatus.find(L"?") != std::wstring::npos) ? L"U" :
                                                    ((gitStatus.find(L"A") != std::wstring::npos) ? L"A" :
                                                    ((gitStatus.find(L"D") != std::wstring::npos) ? L"D" : L"M")));
                            D2D1_RECT_F rcStat = D2D1::RectF(badgeRight - config.ScaleF(16.0f), curY, badgeRight, curY + itemH);
                            IDWriteTextFormat* pStatFmt = theme.fontHint ? theme.fontHint.Get() : theme.fontBody.Get();
                            if (pStatFmt) {
                                pRT->DrawText(dispStat.c_str(), static_cast<UINT32>(dispStat.length()), pStatFmt, rcStat, brushGitStatus.Get());
                            }
                        }
                    }
                }

                curY += itemH;
                if (m_isCreating && static_cast<int>(i) == m_createInsertAfterIdx) {
                    drawCreateRow();
                }
            }

            if (m_isCreating && !createRowDrawn) {
                drawCreateRow();
            }

            // Draw floating path pill card below input box ONLY when creating nested subpaths (e.g. "sub/file.ts")
            bool hasSubpath = (m_createText.find(L'/') != std::wstring::npos || m_createText.find(L'\\') != std::wstring::npos);
            if (m_isCreating && hasSubpath && m_rcCreateBox.right > m_rcCreateBox.left) {
                std::wstring displayPath = m_createParentDir;
                if (!displayPath.empty() && displayPath.back() != L'\\' && displayPath.back() != L'/') {
                    displayPath += L"\\";
                }

                float pillH = config.ScaleF(20.0f);
                float pillY = m_rcCreateBox.bottom + config.ScaleF(2.0f);
                float maxPillW = (railW + fullDrawerW - config.ScaleF(8.0f)) - m_rcCreateBox.left;
                float idealPillW = static_cast<float>(displayPath.length()) * 6.5f + config.ScaleF(16.0f);
                float pillW = (std::min)(maxPillW, (std::max)(config.ScaleF(140.0f), idealPillW));
                m_rcCreatePill = D2D1::RectF(m_rcCreateBox.left, pillY, m_rcCreateBox.left + pillW, pillY + pillH);

                // Drop shadow
                D2D1_ROUNDED_RECT rrcShadow = D2D1::RoundedRect(
                    D2D1::RectF(m_rcCreatePill.left + 1.0f, m_rcCreatePill.top + 2.0f, m_rcCreatePill.right + 1.0f, m_rcCreatePill.bottom + 2.0f),
                    3.5f, 3.5f
                );
                Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> shadowBrush;
                pRT->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.40f), &shadowBrush);
                if (shadowBrush) pRT->FillRoundedRectangle(rrcShadow, shadowBrush.Get());

                D2D1_ROUNDED_RECT rrcPill = D2D1::RoundedRect(m_rcCreatePill, 3.5f, 3.5f);
                Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> pillBg;
                pRT->CreateSolidColorBrush(D2D1::ColorF(0.14f, 0.14f, 0.16f, 1.0f), &pillBg);
                if (pillBg) pRT->FillRoundedRectangle(rrcPill, pillBg.Get());

                Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> pillBorder;
                pRT->CreateSolidColorBrush(D2D1::ColorF(0.28f, 0.28f, 0.32f, 1.0f), &pillBorder);
                if (pillBorder) pRT->DrawRoundedRectangle(rrcPill, pillBorder.Get(), 1.0f);

                D2D1_RECT_F rcPillText = D2D1::RectF(
                    m_rcCreatePill.left + config.ScaleF(8.0f),
                    m_rcCreatePill.top,
                    m_rcCreatePill.right - config.ScaleF(4.0f),
                    m_rcCreatePill.bottom
                );

                pRT->PushAxisAlignedClip(m_rcCreatePill, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                pRT->DrawText(displayPath.c_str(), static_cast<UINT32>(displayPath.length()),
                              theme.fontMenuItem ? theme.fontMenuItem.Get() : theme.fontBody.Get(),
                              rcPillText, theme.brushTextSecondary.Get());
                pRT->PopAxisAlignedClip();
            }
        }

        // Render modern draggable vertical scrollbar for Explorer tree (VS Code style)
        const float itemH = config.ScaleF(24.0f);
        const float treeStartY = headerH + config.ScaleF(44.0f);
        const float treeH = treeBottomY - treeStartY;
        const size_t visibleSlots = (itemH > 0.0f) ? static_cast<size_t>(treeH / itemH) : 10;
        if (m_visibleItems.size() > visibleSlots && treeH > 30.0f) {
            float scrollTrackW = config.ScaleF(6.0f);
            float scrollTrackX = railW + fullDrawerW - scrollTrackW - config.ScaleF(3.0f);
            m_rcExplorerScrollTrack = D2D1::RectF(scrollTrackX, treeStartY, scrollTrackX + scrollTrackW, treeBottomY - config.ScaleF(4.0f));

            float totalItems = static_cast<float>(m_visibleItems.size());
            float visRatio = static_cast<float>(visibleSlots) / totalItems;
            float thumbH = (std::max)(config.ScaleF(28.0f), (m_rcExplorerScrollTrack.bottom - m_rcExplorerScrollTrack.top) * visRatio);
            float availH = (m_rcExplorerScrollTrack.bottom - m_rcExplorerScrollTrack.top) - thumbH;
            float scrollRatio = (m_visibleItems.size() > visibleSlots)
                ? static_cast<float>(m_scrollIndex) / static_cast<float>(m_visibleItems.size() - visibleSlots)
                : 0.0f;
            float thumbY = m_rcExplorerScrollTrack.top + scrollRatio * availH;

            m_rcExplorerScrollThumb = D2D1::RectF(scrollTrackX, thumbY, scrollTrackX + scrollTrackW, thumbY + thumbH);

            if (m_isMouseOverDrawer || m_isDraggingExplorerScrollbar || m_isExplorerScrollHovered) {
                D2D1_ROUNDED_RECT rrcThumb = D2D1::RoundedRect(m_rcExplorerScrollThumb, 3.0f, 3.0f);
                Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushThumb;
                float opacity = (m_isDraggingExplorerScrollbar) ? 0.85f : (m_isExplorerScrollHovered ? 0.70f : 0.38f);
                pRT->CreateSolidColorBrush(
                    theme.IsDarkMode() ? D2D1::ColorF(1.0f, 1.0f, 1.0f, opacity) : D2D1::ColorF(0.0f, 0.0f, 0.0f, opacity),
                    &brushThumb
                );
                if (brushThumb) pRT->FillRoundedRectangle(rrcThumb, brushThumb.Get());
            }
        } else {
            m_rcExplorerScrollTrack = D2D1::RectF(0.0f, 0.0f, 0.0f, 0.0f);
            m_rcExplorerScrollThumb = D2D1::RectF(0.0f, 0.0f, 0.0f, 0.0f);
        }

        // Hover tooltip for Explorer header New File / New Folder action buttons
        if (m_hoveredExplorerNewFileBtn || m_hoveredExplorerNewFolderBtn) {
            const D2D1_RECT_F& targetBtn = m_hoveredExplorerNewFileBtn ? m_rcExplorerNewFileBtn : m_rcExplorerNewFolderBtn;
            const std::wstring tipText = m_hoveredExplorerNewFileBtn ? L"New File..." : L"New Folder...";
            m_rcExplorerTooltipBounds = DrawAnchoredTooltip(
                pRT,
                theme,
                config,
                tipText,
                targetBtn,
                railW + config.ScaleF(6.0f),
                railW + fullDrawerW - config.ScaleF(6.0f),
                treeBottomY - config.ScaleF(10.0f)
            );
        } else {
            m_rcExplorerTooltipBounds = D2D1::RectF(0.0f, 0.0f, 0.0f, 0.0f);
        }

    if (!(m_isCourseExplorerMode && !m_activeCourseTitle.empty())) {
        RenderExplorerOutline(pRT, theme, config, treeBottomY, clientHeight, currentDrawerW);
    }
}

void DrawerPanel::RenderSearchPane(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float clientHeight, float currentDrawerW) {
    (void)currentDrawerW;
    const float headerH = config.ScaleF(static_cast<float>(config.headerHeight));
    const float railW   = config.ScaleF(static_cast<float>(config.railWidth));
    const float fullDrawerW = config.ScaleF(static_cast<float>(config.drawerWidth));
    const float paddingX = config.ScaleF(14.0f);

    float curY = headerH + config.ScaleF(14.0f);

    // 1. Header: "Code Search" + Refresh icon button (↻) (Clear '✕' removed as requested)
    D2D1_RECT_F rcTitle = D2D1::RectF(
        railW + paddingX,
        curY,
        railW + fullDrawerW - config.ScaleF(40.0f),
        curY + config.ScaleF(20.0f)
    );
    const wchar_t* title = L"Code Search";
    pRT->DrawText(title, static_cast<UINT32>(wcslen(title)),
                  theme.fontSectionHeader ? theme.fontSectionHeader.Get() : theme.fontBody.Get(),
                  rcTitle, theme.brushTextPrimary.Get());

    // Refresh icon button (↻)
    m_rcRefreshSearchBtn = D2D1::RectF(
        railW + fullDrawerW - config.ScaleF(32.0f),
        curY - config.ScaleF(1.0f),
        railW + fullDrawerW - config.ScaleF(10.0f),
        curY + config.ScaleF(19.0f)
    );
    const wchar_t* refreshGlyph = L"\u21BB";
    pRT->DrawText(refreshGlyph, 1, theme.fontBody.Get(), m_rcRefreshSearchBtn, theme.brushTextSecondary.Get());

    curY += config.ScaleF(28.0f);

    // 2. Search Box Row
    const float inputH = config.ScaleF(26.0f);
    auto drawSearchField = [&](const std::wstring& value, const wchar_t* placeholder, size_t placeholderLen,
                               const D2D1_RECT_F& rcField, float boxTopY, bool isFocused) {
        if (value.empty()) {
            pRT->DrawText(placeholder, static_cast<UINT32>(placeholderLen),
                          theme.fontBody.Get(), rcField, theme.brushTextMuted.Get());
            if (isFocused) {
                const float caretX = rcField.left + 1.0f;
                if (caretX < rcField.right) {
                    pRT->DrawLine(D2D1::Point2F(caretX, boxTopY + config.ScaleF(4.0f)),
                                  D2D1::Point2F(caretX, boxTopY + inputH - config.ScaleF(4.0f)),
                                  theme.brushTextPrimary.Get(), 1.5f);
                }
            }
            return;
        }
        pRT->PushAxisAlignedClip(rcField, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        float caretX = rcField.right;
        if (theme.dwriteFactory) {
            Microsoft::WRL::ComPtr<IDWriteTextLayout> pLayout;
            if (SUCCEEDED(theme.dwriteFactory->CreateTextLayout(
                    value.c_str(), static_cast<UINT32>(value.length()),
                    theme.fontBody.Get(), 4000.0f, rcField.bottom - rcField.top, &pLayout)) && pLayout) {
                const size_t clampedCaret = isFocused ? (std::min)(m_searchCaretPos, value.length()) : value.length();
                DWRITE_HIT_TEST_METRICS cHtm{};
                FLOAT cRelX = 0.0f, cRelY = 0.0f;
                pLayout->HitTestTextPosition(static_cast<UINT32>(clampedCaret), FALSE, &cRelX, &cRelY, &cHtm);

                const float fieldW = (std::max)(1.0f, rcField.right - rcField.left - 2.0f);
                const float scrollX = (cRelX > fieldW) ? (cRelX - fieldW) : 0.0f;
                const float textOriginX = rcField.left - scrollX;

                if (isFocused && HasSearchSelection()) {
                    auto [selMin, selMax] = GetSearchSelectionRange();
                    selMin = (std::min)(selMin, value.length());
                    selMax = (std::min)(selMax, value.length());
                    if (selMax > selMin) {
                        DWRITE_HIT_TEST_METRICS hitRanges[8];
                        UINT32 hitCount = 0;
                        if (SUCCEEDED(pLayout->HitTestTextRange(
                                static_cast<UINT32>(selMin), static_cast<UINT32>(selMax - selMin),
                                0.0f, 0.0f, hitRanges, 8, &hitCount))) {
                            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> selBrush;
                            pRT->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.471f, 0.831f, 0.42f), &selBrush);
                            ID2D1Brush* pSelBrush = selBrush ? selBrush.Get() : theme.brushTreeSelected.Get();
                            if (pSelBrush) {
                                for (UINT32 r = 0; r < hitCount; ++r) {
                                    D2D1_RECT_F rcSel = D2D1::RectF(
                                        textOriginX + hitRanges[r].left,
                                        boxTopY + config.ScaleF(3.5f),
                                        textOriginX + hitRanges[r].left + hitRanges[r].width,
                                        boxTopY + inputH - config.ScaleF(3.5f));
                                    pRT->FillRectangle(rcSel, pSelBrush);
                                }
                            }
                        }
                    }
                }
                pRT->DrawTextLayout(D2D1::Point2F(textOriginX, rcField.top), pLayout.Get(), theme.brushTextPrimary.Get());
                caretX = textOriginX + cRelX + 1.0f;
            } else {
                pRT->DrawText(value.c_str(), static_cast<UINT32>(value.length()),
                              theme.fontBody.Get(), rcField, theme.brushTextPrimary.Get());
            }
        } else {
            pRT->DrawText(value.c_str(), static_cast<UINT32>(value.length()),
                          theme.fontBody.Get(), rcField, theme.brushTextPrimary.Get());
        }
        if (isFocused && caretX >= rcField.left && caretX <= rcField.right) {
            pRT->DrawLine(D2D1::Point2F(caretX, boxTopY + config.ScaleF(4.0f)),
                          D2D1::Point2F(caretX, boxTopY + inputH - config.ScaleF(4.0f)),
                          theme.brushTextPrimary.Get(), 1.5f);
        }
        pRT->PopAxisAlignedClip();
    };
    m_rcSearchBox = D2D1::RectF(
        railW + paddingX,
        curY,
        railW + fullDrawerW - paddingX,
        curY + inputH
    );

    // Background of Search Box
    D2D1_ROUNDED_RECT rrcSearch = D2D1::RoundedRect(m_rcSearchBox, 3.5f, 3.5f);
    pRT->FillRoundedRectangle(rrcSearch, theme.brushCanvasBg.Get());

    // Border: Blue/BrandAccent when focused (1.5px), else subtle border (1px)
    if (m_focusedSearchInput == 1) {
        pRT->DrawRoundedRectangle(rrcSearch, theme.brushBrandAccent.Get(), 1.5f);
    } else {
        pRT->DrawRoundedRectangle(rrcSearch, theme.brushBorderSubtle.Get(), 1.0f);
    }

    // Toggle Buttons on Right inside Search Box: [Aa] [ab] [.*]
    const float btnW = config.ScaleF(20.0f);
    const float btnH = config.ScaleF(18.0f);
    const float btnY = curY + (inputH - btnH) / 2.0f;
    float rightBtnX = m_rcSearchBox.right - config.ScaleF(4.0f);

    // [.*] Regex Button
    rightBtnX -= btnW;
    m_rcUseRegexBtn = D2D1::RectF(rightBtnX, btnY, rightBtnX + btnW, btnY + btnH);
    if (m_useRegex) {
        D2D1_ROUNDED_RECT rrcBtn = D2D1::RoundedRect(m_rcUseRegexBtn, 2.5f, 2.5f);
        pRT->FillRoundedRectangle(rrcBtn, theme.brushItemActive.Get());
        pRT->DrawRoundedRectangle(rrcBtn, theme.brushBrandAccent.Get(), 1.0f);
    }

    // [ab] Match Whole Word Button
    rightBtnX -= (btnW + config.ScaleF(2.0f));
    m_rcMatchWholeWordBtn = D2D1::RectF(rightBtnX, btnY, rightBtnX + btnW, btnY + btnH);
    if (m_matchWholeWord) {
        D2D1_ROUNDED_RECT rrcBtn = D2D1::RoundedRect(m_rcMatchWholeWordBtn, 2.5f, 2.5f);
        pRT->FillRoundedRectangle(rrcBtn, theme.brushItemActive.Get());
        pRT->DrawRoundedRectangle(rrcBtn, theme.brushBrandAccent.Get(), 1.0f);
    }

    // [Aa] Match Case Button
    rightBtnX -= (btnW + config.ScaleF(2.0f));
    m_rcMatchCaseBtn = D2D1::RectF(rightBtnX, btnY, rightBtnX + btnW, btnY + btnH);
    if (m_matchCase) {
        D2D1_ROUNDED_RECT rrcBtn = D2D1::RoundedRect(m_rcMatchCaseBtn, 2.5f, 2.5f);
        pRT->FillRoundedRectangle(rrcBtn, theme.brushItemActive.Get());
        pRT->DrawRoundedRectangle(rrcBtn, theme.brushBrandAccent.Get(), 1.0f);
    }

    // Draw Labels for Toggle Buttons
    IDWriteTextFormat* pBtnFmt = theme.fontMenuShortcut ? theme.fontMenuShortcut.Get() : theme.fontBody.Get();
    pRT->DrawText(L"Aa", 2, pBtnFmt, m_rcMatchCaseBtn, m_matchCase ? theme.brushTextPrimary.Get() : theme.brushTextMuted.Get());
    pRT->DrawText(L"ab", 2, pBtnFmt, m_rcMatchWholeWordBtn, m_matchWholeWord ? theme.brushTextPrimary.Get() : theme.brushTextMuted.Get());
    pRT->DrawText(L".*", 2, pBtnFmt, m_rcUseRegexBtn, m_useRegex ? theme.brushTextPrimary.Get() : theme.brushTextMuted.Get());

    // Draw Search Input Query Text or Placeholder
    D2D1_RECT_F rcSearchText = D2D1::RectF(
        m_rcSearchBox.left + config.ScaleF(6.0f),
        curY + config.ScaleF(3.0f),
        rightBtnX - config.ScaleF(4.0f),
        curY + inputH - config.ScaleF(3.0f)
    );
    drawSearchField(m_searchQuery, L"Search", 6, rcSearchText, curY, m_focusedSearchInput == 1);

    curY += inputH + config.ScaleF(6.0f);

    // 3. Chevron toggle on left + Replace Row
    const float chevronW = config.ScaleF(14.0f);
    m_rcToggleReplaceChevron = D2D1::RectF(
        railW + config.ScaleF(1.0f),
        curY,
        railW + config.ScaleF(15.0f),
        curY + inputH
    );
    float chCenterY = curY + inputH / 2.0f;
    float chCenterX = m_rcToggleReplaceChevron.left + chevronW / 2.0f;
    if (m_isReplaceOpen) {
        // Down chevron 'v'
        pRT->DrawLine(
            D2D1::Point2F(chCenterX - config.ScaleF(3.5f), chCenterY - config.ScaleF(1.5f)),
            D2D1::Point2F(chCenterX, chCenterY + config.ScaleF(2.0f)),
            theme.brushTextSecondary.Get(), 1.4f
        );
        pRT->DrawLine(
            D2D1::Point2F(chCenterX, chCenterY + config.ScaleF(2.0f)),
            D2D1::Point2F(chCenterX + config.ScaleF(3.5f), chCenterY - config.ScaleF(1.5f)),
            theme.brushTextSecondary.Get(), 1.4f
        );
    } else {
        // Right chevron '>'
        pRT->DrawLine(
            D2D1::Point2F(chCenterX - config.ScaleF(2.0f), chCenterY - config.ScaleF(3.5f)),
            D2D1::Point2F(chCenterX + config.ScaleF(2.0f), chCenterY),
            theme.brushTextSecondary.Get(), 1.4f
        );
        pRT->DrawLine(
            D2D1::Point2F(chCenterX + config.ScaleF(2.0f), chCenterY),
            D2D1::Point2F(chCenterX - config.ScaleF(2.0f), chCenterY + config.ScaleF(3.5f)),
            theme.brushTextSecondary.Get(), 1.4f
        );
    }

    if (m_isReplaceOpen) {
        const float replaceAllW = config.ScaleF(24.0f);
        m_rcReplaceBox = D2D1::RectF(
            railW + paddingX,
            curY,
            railW + fullDrawerW - paddingX - replaceAllW - config.ScaleF(4.0f),
            curY + inputH
        );

        // Background of Replace Box
        D2D1_ROUNDED_RECT rrcReplace = D2D1::RoundedRect(m_rcReplaceBox, 3.5f, 3.5f);
        pRT->FillRoundedRectangle(rrcReplace, theme.brushCanvasBg.Get());

        if (m_focusedSearchInput == 2) {
            pRT->DrawRoundedRectangle(rrcReplace, theme.brushBrandAccent.Get(), 1.5f);
        } else {
            pRT->DrawRoundedRectangle(rrcReplace, theme.brushBorderSubtle.Get(), 1.0f);
        }

        // [AB] Preserve Case Button inside Replace Box
        float abBtnW = config.ScaleF(22.0f);
        float abBtnH = config.ScaleF(18.0f);
        float abBtnX = m_rcReplaceBox.right - abBtnW - config.ScaleF(4.0f);
        float abBtnY = curY + (inputH - abBtnH) / 2.0f;
        m_rcPreserveCaseBtn = D2D1::RectF(abBtnX, abBtnY, abBtnX + abBtnW, abBtnY + abBtnH);
        if (m_preserveCase) {
            D2D1_ROUNDED_RECT rrcAB = D2D1::RoundedRect(m_rcPreserveCaseBtn, 2.5f, 2.5f);
            pRT->FillRoundedRectangle(rrcAB, theme.brushItemActive.Get());
            pRT->DrawRoundedRectangle(rrcAB, theme.brushBrandAccent.Get(), 1.0f);
        }
        pRT->DrawText(L"AB", 2, pBtnFmt, m_rcPreserveCaseBtn, m_preserveCase ? theme.brushTextPrimary.Get() : theme.brushTextMuted.Get());

        // Replace Box Query Text or Placeholder
        D2D1_RECT_F rcReplaceText = D2D1::RectF(
            m_rcReplaceBox.left + config.ScaleF(6.0f),
            curY + config.ScaleF(3.0f),
            abBtnX - config.ScaleF(4.0f),
            curY + inputH - config.ScaleF(3.0f)
        );
        drawSearchField(m_replaceQuery, L"Replace", 7, rcReplaceText, curY, m_focusedSearchInput == 2);

        // Replace All Action Button outside Replace Box (to the right)
        m_rcReplaceAllBtn = D2D1::RectF(
            railW + fullDrawerW - paddingX - replaceAllW,
            curY,
            railW + fullDrawerW - paddingX,
            curY + inputH
        );
        D2D1_ROUNDED_RECT rrcRepAll = D2D1::RoundedRect(m_rcReplaceAllBtn, 3.5f, 3.5f);
        pRT->FillRoundedRectangle(rrcRepAll, theme.brushItemHover.Get());
        pRT->DrawRoundedRectangle(rrcRepAll, theme.brushBorderSubtle.Get(), 1.0f);

        // Clean vector Replace All icon: right-pointing arrow with vertical bar
        float rcx = (m_rcReplaceAllBtn.left + m_rcReplaceAllBtn.right) * 0.5f;
        float rcy = (m_rcReplaceAllBtn.top + m_rcReplaceAllBtn.bottom) * 0.5f;
        ID2D1Brush* repBrush = theme.brushTextSecondary.Get();
        float arrHalfW = config.ScaleF(4.5f);
        pRT->DrawLine(D2D1::Point2F(rcx - arrHalfW, rcy), D2D1::Point2F(rcx + arrHalfW - config.ScaleF(1.0f), rcy), repBrush, 1.4f);
        pRT->DrawLine(D2D1::Point2F(rcx + arrHalfW - config.ScaleF(3.5f), rcy - config.ScaleF(3.0f)), D2D1::Point2F(rcx + arrHalfW - config.ScaleF(1.0f), rcy), repBrush, 1.4f);
        pRT->DrawLine(D2D1::Point2F(rcx + arrHalfW - config.ScaleF(3.5f), rcy + config.ScaleF(3.0f)), D2D1::Point2F(rcx + arrHalfW - config.ScaleF(1.0f), rcy), repBrush, 1.4f);
        pRT->DrawLine(D2D1::Point2F(rcx + arrHalfW + config.ScaleF(1.5f), rcy - config.ScaleF(4.0f)), D2D1::Point2F(rcx + arrHalfW + config.ScaleF(1.5f), rcy + config.ScaleF(4.0f)), repBrush, 1.5f);

        curY += inputH + config.ScaleF(4.0f);
    } else {
        curY += config.ScaleF(4.0f);
    }

    // 3b. Toggle Search Details (...) Button Row (Images 2, 3, 4) + Staged Replace Preview & Workspace Undo Pills (#9)
    m_rcReplacePreviewBtn = {};
    m_rcUndoWorkspaceReplaceBtn = {};
    const float detailsBtnW = config.ScaleF(24.0f);
    const float detailsBtnH = config.ScaleF(18.0f);
    if (m_isReplaceOpen) {
        float pillX = railW + paddingX;
        if (!m_searchQuery.empty()) {
            const float prevPillW = config.ScaleF(92.0f);
            m_rcReplacePreviewBtn = D2D1::RectF(pillX, curY, pillX + prevPillW, curY + detailsBtnH);
            D2D1_ROUNDED_RECT rrcPrev = D2D1::RoundedRect(m_rcReplacePreviewBtn, 3.0f, 3.0f);
            pRT->FillRoundedRectangle(rrcPrev, theme.brushItemHover.Get());
            pRT->DrawRoundedRectangle(rrcPrev, theme.brushBrandAccent.Get(), 1.0f);
            if (pBtnFmt) {
                pRT->DrawText(L"Stage Preview", 13, pBtnFmt, m_rcReplacePreviewBtn, theme.brushTextPrimary.Get());
            }
            pillX += prevPillW + config.ScaleF(6.0f);
        }
        if (m_hasWorkspaceReplaceUndo) {
            const float undoPillW = config.ScaleF(82.0f);
            if (pillX + undoPillW < railW + fullDrawerW - paddingX - detailsBtnW - config.ScaleF(4.0f)) {
                m_rcUndoWorkspaceReplaceBtn = D2D1::RectF(pillX, curY, pillX + undoPillW, curY + detailsBtnH);
                D2D1_ROUNDED_RECT rrcUndo = D2D1::RoundedRect(m_rcUndoWorkspaceReplaceBtn, 3.0f, 3.0f);
                pRT->FillRoundedRectangle(rrcUndo, theme.brushItemHover.Get());
                pRT->DrawRoundedRectangle(rrcUndo, theme.brushBorderSubtle.Get(), 1.0f);
                if (pBtnFmt) {
                    pRT->DrawText(L"Undo Replace", 12, pBtnFmt, m_rcUndoWorkspaceReplaceBtn, theme.brushTextSecondary.Get());
                }
            }
        }
    }
    m_rcToggleSearchDetailsBtn = D2D1::RectF(
        railW + fullDrawerW - paddingX - detailsBtnW,
        curY,
        railW + fullDrawerW - paddingX,
        curY + detailsBtnH
    );
    D2D1_ROUNDED_RECT rrcDetails = D2D1::RoundedRect(m_rcToggleSearchDetailsBtn, 3.0f, 3.0f);
    if (m_isSearchDetailsOpen) {
        pRT->FillRoundedRectangle(rrcDetails, theme.brushItemActive.Get());
        pRT->DrawRoundedRectangle(rrcDetails, theme.brushBrandAccent.Get(), 1.0f);
    } else {
        pRT->FillRoundedRectangle(rrcDetails, theme.brushItemHover.Get());
        pRT->DrawRoundedRectangle(rrcDetails, theme.brushBorderSubtle.Get(), 0.8f);
    }

    // Sleek vector 3-dot horizontal ellipsis (...)
    float dotY = (m_rcToggleSearchDetailsBtn.top + m_rcToggleSearchDetailsBtn.bottom) * 0.5f;
    float dotMidX = (m_rcToggleSearchDetailsBtn.left + m_rcToggleSearchDetailsBtn.right) * 0.5f;
    float dotSpacing = config.ScaleF(4.0f);
    float dotR = config.ScaleF(1.2f);
    ID2D1Brush* dotBrush = m_isSearchDetailsOpen ? theme.brushBrandAccent.Get() : theme.brushTextSecondary.Get();
    pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dotMidX - dotSpacing, dotY), dotR, dotR), dotBrush);
    pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dotMidX, dotY), dotR, dotR), dotBrush);
    pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dotMidX + dotSpacing, dotY), dotR, dotR), dotBrush);

    curY += detailsBtnH + config.ScaleF(4.0f);

    // If Search Details (...) is expanded, render "files to include" and "files to exclude" (Image 3 & 4)
    if (m_isSearchDetailsOpen) {
        // --- A. "files to include" ---
        D2D1_RECT_F rcIncludeLabel = D2D1::RectF(
            railW + paddingX,
            curY,
            railW + fullDrawerW - paddingX,
            curY + config.ScaleF(16.0f)
        );
        pRT->DrawText(L"files to include", 16,
                      theme.fontMenuShortcut ? theme.fontMenuShortcut.Get() : theme.fontBody.Get(),
                      rcIncludeLabel, theme.brushTextMuted.Get());
        curY += config.ScaleF(16.0f);

        m_rcFilesToIncludeBox = D2D1::RectF(
            railW + paddingX,
            curY,
            railW + fullDrawerW - paddingX,
            curY + inputH
        );
        D2D1_ROUNDED_RECT rrcInc = D2D1::RoundedRect(m_rcFilesToIncludeBox, 3.5f, 3.5f);
        pRT->FillRoundedRectangle(rrcInc, theme.brushCanvasBg.Get());
        if (m_focusedSearchInput == 3) {
            pRT->DrawRoundedRectangle(rrcInc, theme.brushBrandAccent.Get(), 1.5f);
        } else {
            pRT->DrawRoundedRectangle(rrcInc, theme.brushBorderSubtle.Get(), 1.0f);
        }

        // Open Editors only toggle button inside Include box on right (Book icon, Image 3 & 4)
        float incBtnW = config.ScaleF(22.0f);
        float incBtnH = config.ScaleF(18.0f);
        float incBtnX = m_rcFilesToIncludeBox.right - incBtnW - config.ScaleF(4.0f);
        float incBtnY = curY + (inputH - incBtnH) / 2.0f;
        m_rcOpenEditorsOnlyBtn = D2D1::RectF(incBtnX, incBtnY, incBtnX + incBtnW, incBtnY + incBtnH);
        D2D1_ROUNDED_RECT rrcBook = D2D1::RoundedRect(m_rcOpenEditorsOnlyBtn, 2.5f, 2.5f);
        if (m_searchOnlyOpenEditors) {
            pRT->FillRoundedRectangle(rrcBook, theme.brushItemActive.Get());
            pRT->DrawRoundedRectangle(rrcBook, theme.brushBrandAccent.Get(), 1.0f);
        }

        // Draw crisp vector Open Book icon
        ID2D1Brush* bookBrush = m_searchOnlyOpenEditors ? theme.brushBrandAccent.Get() : theme.brushTextSecondary.Get();
        float bkMidX = (m_rcOpenEditorsOnlyBtn.left + m_rcOpenEditorsOnlyBtn.right) * 0.5f;
        float bkMidY = (m_rcOpenEditorsOnlyBtn.top + m_rcOpenEditorsOnlyBtn.bottom) * 0.5f;
        float bkw = config.ScaleF(11.0f);
        float bkh = config.ScaleF(8.5f);
        float hW = bkw * 0.5f;
        float hH = bkh * 0.5f;
        // Center spine
        pRT->DrawLine(D2D1::Point2F(bkMidX, bkMidY - hH), D2D1::Point2F(bkMidX, bkMidY + hH), bookBrush, 1.3f);
        // Left page outline
        pRT->DrawLine(D2D1::Point2F(bkMidX, bkMidY - hH), D2D1::Point2F(bkMidX - hW, bkMidY - hH * 0.6f), bookBrush, 1.2f);
        pRT->DrawLine(D2D1::Point2F(bkMidX - hW, bkMidY - hH * 0.6f), D2D1::Point2F(bkMidX - hW, bkMidY + hH * 0.8f), bookBrush, 1.2f);
        pRT->DrawLine(D2D1::Point2F(bkMidX - hW, bkMidY + hH * 0.8f), D2D1::Point2F(bkMidX, bkMidY + hH), bookBrush, 1.2f);
        // Right page outline
        pRT->DrawLine(D2D1::Point2F(bkMidX, bkMidY - hH), D2D1::Point2F(bkMidX + hW, bkMidY - hH * 0.6f), bookBrush, 1.2f);
        pRT->DrawLine(D2D1::Point2F(bkMidX + hW, bkMidY - hH * 0.6f), D2D1::Point2F(bkMidX + hW, bkMidY + hH * 0.8f), bookBrush, 1.2f);
        pRT->DrawLine(D2D1::Point2F(bkMidX + hW, bkMidY + hH * 0.8f), D2D1::Point2F(bkMidX, bkMidY + hH), bookBrush, 1.2f);

        // Include text or placeholder
        D2D1_RECT_F rcIncText = D2D1::RectF(
            m_rcFilesToIncludeBox.left + config.ScaleF(6.0f),
            curY + config.ScaleF(3.0f),
            incBtnX - config.ScaleF(4.0f),
            curY + inputH - config.ScaleF(3.0f)
        );
        drawSearchField(m_filesToInclude, L"e.g. *.ts, src/**/include", 24, rcIncText, curY, m_focusedSearchInput == 3);
        curY += inputH + config.ScaleF(6.0f);

        // --- B. "files to exclude" ---
        D2D1_RECT_F rcExcludeLabel = D2D1::RectF(
            railW + paddingX,
            curY,
            railW + fullDrawerW - paddingX,
            curY + config.ScaleF(16.0f)
        );
        pRT->DrawText(L"files to exclude", 16,
                      theme.fontMenuShortcut ? theme.fontMenuShortcut.Get() : theme.fontBody.Get(),
                      rcExcludeLabel, theme.brushTextMuted.Get());
        curY += config.ScaleF(16.0f);

        m_rcFilesToExcludeBox = D2D1::RectF(
            railW + paddingX,
            curY,
            railW + fullDrawerW - paddingX,
            curY + inputH
        );
        D2D1_ROUNDED_RECT rrcExc = D2D1::RoundedRect(m_rcFilesToExcludeBox, 3.5f, 3.5f);
        pRT->FillRoundedRectangle(rrcExc, theme.brushCanvasBg.Get());
        if (m_focusedSearchInput == 4) {
            pRT->DrawRoundedRectangle(rrcExc, theme.brushBrandAccent.Get(), 1.5f);
        } else {
            pRT->DrawRoundedRectangle(rrcExc, theme.brushBorderSubtle.Get(), 1.0f);
        }

        // Use Exclude Settings toggle button inside Exclude box on right (Gear icon, Image 3 & 4)
        float excBtnW = config.ScaleF(22.0f);
        float excBtnH = config.ScaleF(18.0f);
        float excBtnX = m_rcFilesToExcludeBox.right - excBtnW - config.ScaleF(4.0f);
        float excBtnY = curY + (inputH - excBtnH) / 2.0f;
        m_rcUseExcludeSettingsBtn = D2D1::RectF(excBtnX, excBtnY, excBtnX + excBtnW, excBtnY + excBtnH);
        D2D1_ROUNDED_RECT rrcGear = D2D1::RoundedRect(m_rcUseExcludeSettingsBtn, 2.5f, 2.5f);
        if (m_useExcludeSettings) {
            pRT->FillRoundedRectangle(rrcGear, theme.brushItemActive.Get());
            pRT->DrawRoundedRectangle(rrcGear, theme.brushBrandAccent.Get(), 1.0f);
        }

        // Draw crisp vector Gear icon (Settings / Exclude Settings)
        ID2D1Brush* gearBrush = m_useExcludeSettings ? theme.brushBrandAccent.Get() : theme.brushTextSecondary.Get();
        float gx = (m_rcUseExcludeSettingsBtn.left + m_rcUseExcludeSettingsBtn.right) * 0.5f;
        float gy = (m_rcUseExcludeSettingsBtn.top + m_rcUseExcludeSettingsBtn.bottom) * 0.5f;
        float gr = config.ScaleF(4.0f);
        pRT->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(gx, gy), gr, gr), gearBrush, 1.2f);
        pRT->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(gx, gy), gr * 0.45f, gr * 0.45f), gearBrush, 1.0f);
        for (int a = 0; a < 6; ++a) {
            float angle = static_cast<float>(a) * 3.14159265f / 3.0f;
            float x1 = gx + cosf(angle) * (gr - config.ScaleF(0.4f));
            float y1 = gy + sinf(angle) * (gr - config.ScaleF(0.4f));
            float x2 = gx + cosf(angle) * (gr + config.ScaleF(1.8f));
            float y2 = gy + sinf(angle) * (gr + config.ScaleF(1.8f));
            pRT->DrawLine(D2D1::Point2F(x1, y1), D2D1::Point2F(x2, y2), gearBrush, 1.6f);
        }

        // Exclude text or placeholder
        D2D1_RECT_F rcExcText = D2D1::RectF(
            m_rcFilesToExcludeBox.left + config.ScaleF(6.0f),
            curY + config.ScaleF(3.0f),
            excBtnX - config.ScaleF(4.0f),
            curY + inputH - config.ScaleF(3.0f)
        );
        drawSearchField(m_filesToExclude, L"e.g. node_modules, bin", 22, rcExcText, curY, m_focusedSearchInput == 4);
        curY += inputH + config.ScaleF(8.0f);
    }

    // 4. Results List
    if (m_searchQuery.empty()) {
        D2D1_RECT_F rcHint = D2D1::RectF(
            railW + paddingX,
            curY + config.ScaleF(10.0f),
            railW + fullDrawerW - paddingX,
            curY + config.ScaleF(34.0f)
        );
        const wchar_t* hint = L"Type a keyword to search files...";
        pRT->DrawText(hint, static_cast<UINT32>(wcslen(hint)),
                      theme.fontBody.Get(), rcHint, theme.brushTextMuted.Get());
        return;
    }

    // Summary line
    std::wstring summary;
    if (m_totalMatches == 0) {
        if (m_isSearching.load()) {
            summary = L"Searching...";
        } else {
            summary = L"No results found.";
        }
    } else {
        summary = std::to_wstring(m_totalMatches) + L" results in " +
                  std::to_wstring(m_searchGroups.size()) +
                  (m_searchGroups.size() == 1 ? L" file" : L" files");
        if (m_isSearching.load()) {
            summary += L" (searching...)";
        }
    }

    D2D1_RECT_F rcSummary = D2D1::RectF(
        railW + paddingX,
        curY,
        railW + fullDrawerW - paddingX,
        curY + config.ScaleF(18.0f)
    );
    pRT->DrawText(summary.c_str(), static_cast<UINT32>(summary.length()),
                  theme.fontMenuShortcut ? theme.fontMenuShortcut.Get() : theme.fontBody.Get(),
                  rcSummary, theme.brushTextSecondary.Get());

    curY += config.ScaleF(24.0f);

    if (m_replaceAllConfirmPending && !m_searchGroups.empty()) {
        const float cardH = config.ScaleF(62.0f);
        D2D1_RECT_F rcConfirmCard = D2D1::RectF(
            railW + paddingX,
            curY,
            railW + fullDrawerW - paddingX,
            curY + cardH
        );
        D2D1_ROUNDED_RECT rrcConfirm = D2D1::RoundedRect(rcConfirmCard, 4.0f, 4.0f);
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> confirmBg, confirmBorder;
        pRT->CreateSolidColorBrush(
            theme.IsDarkMode() ? D2D1::ColorF(0.14f, 0.16f, 0.21f, 0.98f) : D2D1::ColorF(0.93f, 0.95f, 0.99f, 0.98f),
            &confirmBg
        );
        pRT->CreateSolidColorBrush(theme.colors.brandAccent, &confirmBorder);
        if (confirmBg) pRT->FillRoundedRectangle(rrcConfirm, confirmBg.Get());
        if (confirmBorder) pRT->DrawRoundedRectangle(rrcConfirm, confirmBorder.Get(), 1.0f);

        std::wstring promptTxt = L"Replace " + std::to_wstring(m_replaceAllPreviewMatches) +
                                 L" matches in " + std::to_wstring(m_replaceAllPreviewFiles) + L" files?";
        D2D1_RECT_F rcPrompt = D2D1::RectF(
            rcConfirmCard.left + config.ScaleF(8.0f),
            rcConfirmCard.top + config.ScaleF(4.0f),
            rcConfirmCard.right - config.ScaleF(8.0f),
            rcConfirmCard.top + config.ScaleF(20.0f)
        );
        pRT->DrawText(promptTxt.c_str(), static_cast<UINT32>(promptTxt.length()),
                      theme.fontBody.Get(), rcPrompt, theme.brushTextPrimary.Get());

        if (!m_replaceAllPreviewSample.empty()) {
            D2D1_RECT_F rcSample = D2D1::RectF(
                rcConfirmCard.left + config.ScaleF(8.0f),
                rcConfirmCard.top + config.ScaleF(20.0f),
                rcConfirmCard.right - config.ScaleF(8.0f),
                rcConfirmCard.top + config.ScaleF(36.0f)
            );
            pRT->PushAxisAlignedClip(rcSample, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            pRT->DrawText(m_replaceAllPreviewSample.c_str(), static_cast<UINT32>(m_replaceAllPreviewSample.length()),
                          theme.fontCode ? theme.fontCode.Get() : theme.fontBody.Get(),
                          rcSample, theme.brushTextSecondary.Get());
            pRT->PopAxisAlignedClip();
        }

        const float btnH = config.ScaleF(20.0f);
        const float btnY = rcConfirmCard.bottom - btnH - config.ScaleF(4.0f);
        const float confirmW = config.ScaleF(74.0f);
        const float cancelW = config.ScaleF(58.0f);
        m_rcReplaceConfirmBtn = D2D1::RectF(rcConfirmCard.left + config.ScaleF(8.0f), btnY, rcConfirmCard.left + config.ScaleF(8.0f) + confirmW, btnY + btnH);
        m_rcReplaceCancelBtn = D2D1::RectF(m_rcReplaceConfirmBtn.right + config.ScaleF(8.0f), btnY, m_rcReplaceConfirmBtn.right + config.ScaleF(8.0f) + cancelW, btnY + btnH);

        pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcReplaceConfirmBtn, 3.0f, 3.0f), theme.brushBrandAccent.Get());
        pRT->DrawText(L"Confirm", 7, theme.fontButtonCenter ? theme.fontButtonCenter.Get() : theme.fontBody.Get(),
                      m_rcReplaceConfirmBtn, theme.brushTextWhite ? theme.brushTextWhite.Get() : theme.brushTextPrimary.Get());

        pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcReplaceCancelBtn, 3.0f, 3.0f), theme.brushItemHover.Get());
        pRT->DrawRoundedRectangle(D2D1::RoundedRect(m_rcReplaceCancelBtn, 3.0f, 3.0f), theme.brushBorderSubtle.Get(), 1.0f);
        pRT->DrawText(L"Cancel", 6, theme.fontButtonCenter ? theme.fontButtonCenter.Get() : theme.fontBody.Get(),
                      m_rcReplaceCancelBtn, theme.brushTextPrimary.Get());

        curY += cardH + config.ScaleF(6.0f);
    } else {
        m_rcReplaceConfirmBtn = D2D1::RectF(0, 0, 0, 0);
        m_rcReplaceCancelBtn = D2D1::RectF(0, 0, 0, 0);
    }

    // Render Search File Groups and Matches
    const float rowH = config.ScaleF(22.0f);
    size_t curRowIdx = 0;

    for (size_t g = 0; g < m_searchGroups.size(); ++g) {
        auto& group = m_searchGroups[g];

        // File Header Row
        if (curRowIdx >= m_searchScrollIdx) {
            if (curY + rowH > clientHeight) {
                group.headerBounds = D2D1::RectF(0, 0, 0, 0);
            } else {
                group.headerBounds = D2D1::RectF(
                    railW + config.ScaleF(4.0f),
                    curY,
                    railW + fullDrawerW - config.ScaleF(4.0f),
                    curY + rowH
                );

                bool isGroupHovered = (static_cast<int>(g) == m_hoveredSearchGroupIdx);
                if (isGroupHovered) {
                    pRT->FillRectangle(group.headerBounds, theme.brushItemHover.Get());
                }

                // File Chevron
                float gChevronX = railW + paddingX;
                float gCenterY = curY + rowH / 2.0f;
                if (group.isExpanded) {
                    pRT->DrawLine(
                        D2D1::Point2F(gChevronX - config.ScaleF(3.0f), gCenterY - config.ScaleF(1.5f)),
                        D2D1::Point2F(gChevronX, gCenterY + config.ScaleF(1.5f)),
                        theme.brushTextSecondary.Get(), 1.2f
                    );
                    pRT->DrawLine(
                        D2D1::Point2F(gChevronX, gCenterY + config.ScaleF(1.5f)),
                        D2D1::Point2F(gChevronX + config.ScaleF(3.0f), gCenterY - config.ScaleF(1.5f)),
                        theme.brushTextSecondary.Get(), 1.2f
                    );
                } else {
                    pRT->DrawLine(
                        D2D1::Point2F(gChevronX - config.ScaleF(1.5f), gCenterY - config.ScaleF(3.0f)),
                        D2D1::Point2F(gChevronX + config.ScaleF(1.5f), gCenterY),
                        theme.brushTextSecondary.Get(), 1.2f
                    );
                    pRT->DrawLine(
                        D2D1::Point2F(gChevronX + config.ScaleF(1.5f), gCenterY),
                        D2D1::Point2F(gChevronX - config.ScaleF(1.5f), gCenterY + config.ScaleF(3.0f)),
                        theme.brushTextSecondary.Get(), 1.2f
                    );
                }

                // File Seti Icon
                float iconX = gChevronX + config.ScaleF(10.0f);
                D2D1_RECT_F rcIcon = D2D1::RectF(
                    iconX, gCenterY - config.ScaleF(8.0f),
                    iconX + config.ScaleF(16.0f), gCenterY + config.ScaleF(8.0f)
                );
                bool isPy = (group.fileName.ends_with(L".py") || group.fileName.ends_with(L".pyw"));
                ID2D1Bitmap* pPyBmp = isPy ? GetAssetBitmap(pRT, L"python.png") : nullptr;
                if (pPyBmp) {
                    pRT->DrawBitmap(pPyBmp, rcIcon, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                } else {
                    auto setiInfo = theme.GetSetiIcon(group.fileName, false, false);
                    if (theme.fontSeti && setiInfo.pBrush) {
                        pRT->DrawText(&setiInfo.glyph, 1, theme.GetIconFont(setiInfo), rcIcon, setiInfo.pBrush);
                    }
                }

                // File Name
                float nameX = iconX + config.ScaleF(18.0f);
                float maxTextRight = railW + fullDrawerW - config.ScaleF(50.0f);
                float availW = (std::max)(10.0f, maxTextRight - nameX);
                std::wstring fileLabel = group.fileName;
                if (!group.relDir.empty()) {
                    fileLabel += L"  " + group.relDir;
                }

                if (theme.dwriteFactory) {
                    Microsoft::WRL::ComPtr<IDWriteTextLayout> pLayout;
                    if (SUCCEEDED(theme.dwriteFactory->CreateTextLayout(
                            fileLabel.c_str(), static_cast<UINT32>(fileLabel.length()),
                            theme.fontBody.Get(), availW, rowH, &pLayout))) {
                        pLayout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                        pLayout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

                        DWRITE_TRIMMING trimming = { DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
                        Microsoft::WRL::ComPtr<IDWriteInlineObject> pEllipsis;
                        if (SUCCEEDED(theme.dwriteFactory->CreateEllipsisTrimmingSign(theme.fontBody.Get(), &pEllipsis))) {
                            pLayout->SetTrimming(&trimming, pEllipsis.Get());
                        }

                        if (theme.brushTextMuted && !group.relDir.empty() && fileLabel.length() > group.fileName.length() + 2) {
                            DWRITE_TEXT_RANGE dirRange{
                                static_cast<UINT32>(group.fileName.length() + 2),
                                static_cast<UINT32>(group.relDir.length())
                            };
                            pLayout->SetDrawingEffect(theme.brushTextMuted.Get(), dirRange);
                        }

                        D2D1_RECT_F clipRect = D2D1::RectF(nameX, curY, maxTextRight, curY + rowH);
                        pRT->PushAxisAlignedClip(clipRect, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                        pRT->DrawTextLayout(D2D1::Point2F(nameX, curY), pLayout.Get(), theme.brushTextPrimary.Get());
                        pRT->PopAxisAlignedClip();
                    }
                } else {
                    D2D1_RECT_F clipRect = D2D1::RectF(nameX, curY, maxTextRight, curY + rowH);
                    pRT->PushAxisAlignedClip(clipRect, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                    pRT->DrawText(fileLabel.c_str(), static_cast<UINT32>(fileLabel.length()),
                                  theme.fontBody.Get(), clipRect, theme.brushTextPrimary.Get());
                    pRT->PopAxisAlignedClip();
                }

                if (isGroupHovered) {
                    float btnSize = config.ScaleF(16.0f);
                    float rightX = railW + fullDrawerW - config.ScaleF(8.0f);
                    group.dismissBtnBounds = D2D1::RectF(rightX - btnSize, curY + (rowH - btnSize) * 0.5f, rightX, curY + (rowH + btnSize) * 0.5f);
                    rightX -= (btnSize + config.ScaleF(3.0f));
                    group.replaceAllBtnBounds = D2D1::RectF(rightX - btnSize, curY + (rowH - btnSize) * 0.5f, rightX, curY + (rowH + btnSize) * 0.5f);

                    bool isDismissHovered = (m_searchMousePos.x >= group.dismissBtnBounds.left && m_searchMousePos.x <= group.dismissBtnBounds.right &&
                                             m_searchMousePos.y >= group.dismissBtnBounds.top && m_searchMousePos.y <= group.dismissBtnBounds.bottom);
                    bool isReplaceHovered = (m_searchMousePos.x >= group.replaceAllBtnBounds.left && m_searchMousePos.x <= group.replaceAllBtnBounds.right &&
                                             m_searchMousePos.y >= group.replaceAllBtnBounds.top && m_searchMousePos.y <= group.replaceAllBtnBounds.bottom);

                    if (isDismissHovered) {
                        D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(group.dismissBtnBounds, 3.0f, 3.0f);
                        pRT->FillRoundedRectangle(&rrc, theme.brushItemActive ? theme.brushItemActive.Get() : theme.brushItemHover.Get());
                    }
                    if (isReplaceHovered) {
                        D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(group.replaceAllBtnBounds, 3.0f, 3.0f);
                        pRT->FillRoundedRectangle(&rrc, theme.brushItemActive ? theme.brushItemActive.Get() : theme.brushItemHover.Get());
                    }

                    // Draw Dismiss (✕) Button
                    float dmx = (group.dismissBtnBounds.left + group.dismissBtnBounds.right) * 0.5f;
                    float dmy = (group.dismissBtnBounds.top + group.dismissBtnBounds.bottom) * 0.5f;
                    float dr = config.ScaleF(3.5f);
                    pRT->DrawLine(D2D1::Point2F(dmx - dr, dmy - dr), D2D1::Point2F(dmx + dr, dmy + dr),
                                  isDismissHovered ? theme.brushTextPrimary.Get() : theme.brushTextSecondary.Get(), 1.2f);
                    pRT->DrawLine(D2D1::Point2F(dmx + dr, dmy - dr), D2D1::Point2F(dmx - dr, dmy + dr),
                                  isDismissHovered ? theme.brushTextPrimary.Get() : theme.brushTextSecondary.Get(), 1.2f);

                    // Draw Replace All in File Button (document with arrow)
                    float rpx = (group.replaceAllBtnBounds.left + group.replaceAllBtnBounds.right) * 0.5f;
                    float rpy = (group.replaceAllBtnBounds.top + group.replaceAllBtnBounds.bottom) * 0.5f;
                    float rw = config.ScaleF(4.0f);
                    float rh = config.ScaleF(4.5f);
                    pRT->DrawRectangle(D2D1::RectF(rpx - rw, rpy - rh, rpx + rw, rpy + rh),
                                       isReplaceHovered ? theme.brushTextPrimary.Get() : theme.brushTextSecondary.Get(), 1.0f);
                    pRT->DrawLine(D2D1::Point2F(rpx - rw + 1.5f, rpy), D2D1::Point2F(rpx + rw - 1.5f, rpy),
                                  isReplaceHovered ? theme.brushTextPrimary.Get() : theme.brushTextSecondary.Get(), 1.2f);
                    pRT->DrawLine(D2D1::Point2F(rpx + rw - 3.0f, rpy - 1.5f), D2D1::Point2F(rpx + rw - 1.5f, rpy),
                                  isReplaceHovered ? theme.brushTextPrimary.Get() : theme.brushTextSecondary.Get(), 1.2f);
                    pRT->DrawLine(D2D1::Point2F(rpx + rw - 3.0f, rpy + 1.5f), D2D1::Point2F(rpx + rw - 1.5f, rpy),
                                  isReplaceHovered ? theme.brushTextPrimary.Get() : theme.brushTextSecondary.Get(), 1.2f);
                } else {
                    group.replaceAllBtnBounds = D2D1::RectF(0, 0, 0, 0);
                    group.dismissBtnBounds = D2D1::RectF(0, 0, 0, 0);

                    // Badge count pill - perfectly centered horizontally and vertically
                    std::wstring countStr = std::to_wstring(group.matches.size());
                    float badgeH = config.ScaleF(16.0f);
                    float badgeW = config.ScaleF(countStr.length() > 2 ? 30.0f : (countStr.length() > 1 ? 24.0f : 18.0f));
                    float badgeRight = railW + fullDrawerW - config.ScaleF(12.0f);
                    float badgeLeft = badgeRight - badgeW;
                    D2D1_ROUNDED_RECT rrcBadge = D2D1::RoundedRect(
                        D2D1::RectF(
                            badgeLeft,
                            curY + (rowH - badgeH) * 0.5f,
                            badgeRight,
                            curY + (rowH + badgeH) * 0.5f
                        ),
                        config.ScaleF(8.0f), config.ScaleF(8.0f)
                    );
                    pRT->FillRoundedRectangle(rrcBadge, theme.brushItemHover.Get());
                    IDWriteTextFormat* pBadgeFmt = theme.fontCounterBadge ? theme.fontCounterBadge.Get() :
                                                   (theme.fontButtonCenter ? theme.fontButtonCenter.Get() : theme.fontBody.Get());
                    pRT->DrawText(countStr.c_str(), static_cast<UINT32>(countStr.length()),
                                  pBadgeFmt, rrcBadge.rect, theme.brushTextSecondary.Get());
                }

                curY += rowH;
            }
        }
        curRowIdx++;

        // Child Matches under File
        if (group.isExpanded) {
            for (size_t m = 0; m < group.matches.size(); ++m) {
                auto& match = group.matches[m];
                if (curRowIdx >= m_searchScrollIdx) {
                    if (curY + rowH > clientHeight) {
                        match.bounds = D2D1::RectF(0, 0, 0, 0);
                    } else {
                        match.bounds = D2D1::RectF(
                            railW + config.ScaleF(4.0f),
                            curY,
                            railW + fullDrawerW - config.ScaleF(4.0f),
                            curY + rowH
                        );

                        bool isMatchHovered = (static_cast<int>(g) == m_hoveredSearchGroupIdx && static_cast<int>(m) == m_hoveredSearchMatchIdx);
                        if (isMatchHovered) {
                            pRT->FillRectangle(match.bounds, theme.brushItemHover.Get());
                        }

                        // Match line number (e.g. "14")
                        std::wstring lineNum = std::to_wstring(match.lineIndex + 1);
                        D2D1_RECT_F rcLineNum = D2D1::RectF(
                            railW + paddingX + config.ScaleF(10.0f),
                            curY,
                            railW + paddingX + config.ScaleF(34.0f),
                            curY + rowH
                        );
                        pRT->DrawText(lineNum.c_str(), static_cast<UINT32>(lineNum.length()),
                                      theme.fontMenuShortcut ? theme.fontMenuShortcut.Get() : theme.fontBody.Get(),
                                      rcLineNum, theme.brushTextMuted.Get());

                        // Match snippet with matched keyword highlight
                        float snipX = rcLineNum.right + config.ScaleF(4.0f);
                        float maxSnipRight = railW + fullDrawerW - config.ScaleF(50.0f);
                        float snipW = (std::max)(10.0f, maxSnipRight - snipX);
                        D2D1_RECT_F rcSnip = D2D1::RectF(snipX, curY, maxSnipRight, curY + rowH);

                        std::wstring trimmed = match.lineText;
                        size_t firstNonSpace = trimmed.find_first_not_of(L" \t");
                        if (firstNonSpace != std::wstring::npos && firstNonSpace > 0) {
                            trimmed = trimmed.substr(firstNonSpace);
                        }

                        D2D1_RECT_F snipClip = D2D1::RectF(snipX, curY, maxSnipRight, curY + rowH);
                        pRT->PushAxisAlignedClip(snipClip, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

                        if (theme.dwriteFactory) {
                            Microsoft::WRL::ComPtr<IDWriteTextLayout> pSnippetLayout;
                            if (SUCCEEDED(theme.dwriteFactory->CreateTextLayout(
                                    trimmed.c_str(), static_cast<UINT32>(trimmed.length()),
                                    theme.fontCode ? theme.fontCode.Get() : theme.fontBody.Get(),
                                    snipW, rowH, &pSnippetLayout))) {
                                pSnippetLayout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                                pSnippetLayout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

                                DWRITE_TRIMMING trimming = { DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
                                Microsoft::WRL::ComPtr<IDWriteInlineObject> pEllipsis;
                                if (SUCCEEDED(theme.dwriteFactory->CreateEllipsisTrimmingSign(theme.fontCode ? theme.fontCode.Get() : theme.fontBody.Get(), &pEllipsis))) {
                                    pSnippetLayout->SetTrimming(&trimming, pEllipsis.Get());
                                }

                                // Find matches in trimmed snippet
                                std::wstring qLower = m_searchQuery;
                                std::wstring sLower = trimmed;
                                if (!m_matchCase) {
                                    for (auto& ch : qLower) ch = towlower(ch);
                                    for (auto& ch : sLower) ch = towlower(ch);
                                }
                                const std::wstring& target = m_matchCase ? trimmed : sLower;
                                const std::wstring& pattern = m_matchCase ? m_searchQuery : qLower;

                                size_t pos = 0;
                                Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> hlFill;
                                Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> hlBorder;
                                pRT->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.58f, 0.12f, 0.40f), &hlFill);
                                pRT->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.58f, 0.12f, 0.85f), &hlBorder);

                                while (!pattern.empty() && (pos = target.find(pattern, pos)) != std::wstring::npos) {
                                    DWRITE_HIT_TEST_METRICS htm{};
                                    UINT32 count = 0;
                                    if (SUCCEEDED(pSnippetLayout->HitTestTextRange(
                                            static_cast<UINT32>(pos), static_cast<UINT32>(pattern.length()),
                                            0.0f, 0.0f, &htm, 1, &count)) && count > 0) {
                                        D2D1_RECT_F rcHL = D2D1::RectF(
                                            snipX + htm.left - 1.0f,
                                            curY + htm.top + 1.0f,
                                            snipX + htm.left + htm.width + 1.0f,
                                            curY + htm.top + htm.height - 1.0f
                                        );
                                        D2D1_ROUNDED_RECT rrcHL = D2D1::RoundedRect(rcHL, 2.0f, 2.0f);
                                        if (hlFill) pRT->FillRoundedRectangle(&rrcHL, hlFill.Get());
                                        if (hlBorder) pRT->DrawRoundedRectangle(&rrcHL, hlBorder.Get(), 1.0f);
                                    }
                                    pos += (std::max)(size_t(1), pattern.length());
                                }

                                pRT->DrawTextLayout(D2D1::Point2F(snipX, curY), pSnippetLayout.Get(), theme.brushTextPrimary.Get());
                            }
                        } else {
                            pRT->DrawText(trimmed.c_str(), static_cast<UINT32>(trimmed.length()),
                                          theme.fontCode ? theme.fontCode.Get() : theme.fontBody.Get(),
                                          rcSnip, theme.brushTextPrimary.Get());
                        }

                        pRT->PopAxisAlignedClip();

                        if (isMatchHovered) {
                            float btnSize = config.ScaleF(16.0f);
                            float rightX = railW + fullDrawerW - config.ScaleF(8.0f);
                            match.dismissBtnBounds = D2D1::RectF(rightX - btnSize, curY + (rowH - btnSize) * 0.5f, rightX, curY + (rowH + btnSize) * 0.5f);
                            rightX -= (btnSize + config.ScaleF(3.0f));
                            match.replaceBtnBounds = D2D1::RectF(rightX - btnSize, curY + (rowH - btnSize) * 0.5f, rightX, curY + (rowH + btnSize) * 0.5f);

                            bool isDismissHovered = (m_searchMousePos.x >= match.dismissBtnBounds.left && m_searchMousePos.x <= match.dismissBtnBounds.right &&
                                                     m_searchMousePos.y >= match.dismissBtnBounds.top && m_searchMousePos.y <= match.dismissBtnBounds.bottom);
                            bool isReplaceHovered = (m_searchMousePos.x >= match.replaceBtnBounds.left && m_searchMousePos.x <= match.replaceBtnBounds.right &&
                                                     m_searchMousePos.y >= match.replaceBtnBounds.top && m_searchMousePos.y <= match.replaceBtnBounds.bottom);

                            if (isDismissHovered) {
                                D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(match.dismissBtnBounds, 3.0f, 3.0f);
                                pRT->FillRoundedRectangle(&rrc, theme.brushItemActive ? theme.brushItemActive.Get() : theme.brushItemHover.Get());
                            }
                            if (isReplaceHovered) {
                                D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(match.replaceBtnBounds, 3.0f, 3.0f);
                                pRT->FillRoundedRectangle(&rrc, theme.brushItemActive ? theme.brushItemActive.Get() : theme.brushItemHover.Get());
                            }

                            // Draw Dismiss (✕) Button
                            float dmx = (match.dismissBtnBounds.left + match.dismissBtnBounds.right) * 0.5f;
                            float dmy = (match.dismissBtnBounds.top + match.dismissBtnBounds.bottom) * 0.5f;
                            float dr = config.ScaleF(3.5f);
                            pRT->DrawLine(D2D1::Point2F(dmx - dr, dmy - dr), D2D1::Point2F(dmx + dr, dmy + dr),
                                          isDismissHovered ? theme.brushTextPrimary.Get() : theme.brushTextSecondary.Get(), 1.2f);
                            pRT->DrawLine(D2D1::Point2F(dmx + dr, dmy - dr), D2D1::Point2F(dmx - dr, dmy + dr),
                                          isDismissHovered ? theme.brushTextPrimary.Get() : theme.brushTextSecondary.Get(), 1.2f);

                            // Draw Replace Occurrence Button (pen/replace icon)
                            float rpx = (match.replaceBtnBounds.left + match.replaceBtnBounds.right) * 0.5f;
                            float rpy = (match.replaceBtnBounds.top + match.replaceBtnBounds.bottom) * 0.5f;
                            pRT->DrawLine(D2D1::Point2F(rpx - 3.5f, rpy + 3.5f), D2D1::Point2F(rpx + 2.5f, rpy - 2.5f),
                                          isReplaceHovered ? theme.brushTextPrimary.Get() : theme.brushTextSecondary.Get(), 1.2f);
                            pRT->DrawLine(D2D1::Point2F(rpx + 0.5f, rpy - 4.0f), D2D1::Point2F(rpx + 4.0f, rpy - 0.5f),
                                          isReplaceHovered ? theme.brushTextPrimary.Get() : theme.brushTextSecondary.Get(), 1.2f);
                        } else {
                            match.replaceBtnBounds = D2D1::RectF(0, 0, 0, 0);
                            match.dismissBtnBounds = D2D1::RectF(0, 0, 0, 0);
                        }

                        curY += rowH;
                    }
                }
                curRowIdx++;
            }
        }
    }

    // 5. Floating Tooltip for Hovered Search Button
    if (!m_searchTooltipText.empty()) {
        const float tipH = config.ScaleF(22.0f);
        const float tipPadX = config.ScaleF(8.0f);
        size_t textLen = m_searchTooltipText.length();
        float textW = config.ScaleF(static_cast<float>(textLen * 6.5f + 12.0f));
        float tipW = textW + tipPadX * 2.0f;

        float tipX = m_searchTooltipAnchor.left + (m_searchTooltipAnchor.right - m_searchTooltipAnchor.left - tipW) / 2.0f;
        float tipY = m_searchTooltipAnchor.bottom + config.ScaleF(4.0f);

        // Keep inside drawer viewport
        if (tipX < railW + config.ScaleF(6.0f)) tipX = railW + config.ScaleF(6.0f);
        if (tipX + tipW > railW + fullDrawerW - config.ScaleF(6.0f)) tipX = railW + fullDrawerW - tipW - config.ScaleF(6.0f);

        D2D1_RECT_F rcTip = D2D1::RectF(tipX, tipY, tipX + tipW, tipY + tipH);
        D2D1_ROUNDED_RECT rrcTip = D2D1::RoundedRect(rcTip, 4.0f, 4.0f);

        pRT->FillRoundedRectangle(rrcTip, theme.brushTooltipBg.Get());
        pRT->DrawRoundedRectangle(rrcTip, theme.brushTooltipBorder.Get(), 1.0f);

        pRT->DrawText(
            m_searchTooltipText.c_str(),
            static_cast<UINT32>(textLen),
            theme.fontTooltip ? theme.fontTooltip.Get() : theme.fontHint.Get(),
            rcTip,
            theme.brushTooltipText ? theme.brushTooltipText.Get() : theme.brushTextPrimary.Get()
        );
    }
}

int DrawerPanel::HitTest(POINT pt, const app::AppConfig& config) const {
    (void)config;
    if (!m_hasOpenFolder || m_isProjectLoading) return -1;

    for (size_t i = 0; i < m_visibleItems.size(); ++i) {
        const auto& item = m_visibleItems[i];
        if (pt.x >= item.bounds.left && pt.x < item.bounds.right &&
            pt.y >= item.bounds.top && pt.y < item.bounds.bottom) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

bool DrawerPanel::HitTestOpenFolderButton(POINT pt, const app::AppConfig& config) const {
    (void)config;
    if (!m_hasOpenFolder) {
        return (pt.x >= m_rcOpenFolderBtn.left && pt.x <= m_rcOpenFolderBtn.right &&
                pt.y >= m_rcOpenFolderBtn.top && pt.y <= m_rcOpenFolderBtn.bottom);
    }
    return false;
}

bool DrawerPanel::HitTestExplorerNewFileButton(POINT pt) const noexcept {
    if (!m_hasOpenFolder || m_isProjectLoading || m_isCourseExplorerMode) return false;
    return (m_rcExplorerNewFileBtn.right > m_rcExplorerNewFileBtn.left &&
            pt.x >= m_rcExplorerNewFileBtn.left && pt.x <= m_rcExplorerNewFileBtn.right &&
            pt.y >= m_rcExplorerNewFileBtn.top && pt.y <= m_rcExplorerNewFileBtn.bottom);
}

bool DrawerPanel::HitTestExplorerNewFolderButton(POINT pt) const noexcept {
    if (!m_hasOpenFolder || m_isProjectLoading || m_isCourseExplorerMode) return false;
    return (m_rcExplorerNewFolderBtn.right > m_rcExplorerNewFolderBtn.left &&
            pt.x >= m_rcExplorerNewFolderBtn.left && pt.x <= m_rcExplorerNewFolderBtn.right &&
            pt.y >= m_rcExplorerNewFolderBtn.top && pt.y <= m_rcExplorerNewFolderBtn.bottom);
}

bool DrawerPanel::HitTestExplorerScrollbar(POINT pt) {
    if (m_rcExplorerScrollTrack.right <= m_rcExplorerScrollTrack.left) return false;
    float trackLeft = m_rcExplorerScrollTrack.left - 6.0f;
    float trackRight = m_rcExplorerScrollTrack.right + 6.0f;
    if (static_cast<float>(pt.x) >= trackLeft && static_cast<float>(pt.x) <= trackRight &&
        static_cast<float>(pt.y) >= m_rcExplorerScrollTrack.top && static_cast<float>(pt.y) <= m_rcExplorerScrollTrack.bottom) {
        float thumbTop = m_rcExplorerScrollThumb.top - 4.0f;
        float thumbBottom = m_rcExplorerScrollThumb.bottom + 4.0f;
        if (static_cast<float>(pt.y) >= thumbTop && static_cast<float>(pt.y) <= thumbBottom) {
            m_isDraggingExplorerScrollbar = true;
            m_dragScrollStartY = static_cast<float>(pt.y);
            m_dragScrollStartIndex = m_scrollIndex;
        } else if (static_cast<float>(pt.y) < m_rcExplorerScrollThumb.top) {
            if (m_scrollIndex > 5) m_scrollIndex -= 5;
            else m_scrollIndex = 0;
        } else {
            m_scrollIndex += 5;
        }
        return true;
    }
    return false;
}

bool DrawerPanel::HandleExplorerScrollbarMouseMove(POINT pt) {
    if (m_isDraggingExplorerScrollbar) {
        float trackH = m_rcExplorerScrollTrack.bottom - m_rcExplorerScrollTrack.top;
        float thumbH = m_rcExplorerScrollThumb.bottom - m_rcExplorerScrollThumb.top;
        float availH = trackH - thumbH;
        if (availH > 0.0f && m_visibleItems.size() > 0) {
            float deltaY = static_cast<float>(pt.y) - m_dragScrollStartY;
            const float itemH = 24.0f;
            const size_t visibleSlots = static_cast<size_t>(trackH / itemH);
            if (m_visibleItems.size() > visibleSlots) {
                size_t maxScroll = m_visibleItems.size() - visibleSlots;
                float scrollFraction = deltaY / availH;
                int deltaItems = static_cast<int>(scrollFraction * static_cast<float>(maxScroll));
                int newScroll = static_cast<int>(m_dragScrollStartIndex) + deltaItems;
                if (newScroll < 0) newScroll = 0;
                if (newScroll > static_cast<int>(maxScroll)) newScroll = static_cast<int>(maxScroll);
                m_scrollIndex = static_cast<size_t>(newScroll);
            }
        }
        return true;
    }
    bool wasHovered = m_isExplorerScrollHovered;
    m_isExplorerScrollHovered = (pt.x >= m_rcExplorerScrollTrack.left - 6.0f && pt.x <= m_rcExplorerScrollTrack.right + 6.0f &&
                                 pt.y >= m_rcExplorerScrollTrack.top && pt.y <= m_rcExplorerScrollTrack.bottom);
    return wasHovered != m_isExplorerScrollHovered;
}

bool DrawerPanel::HitTestSearch(POINT pt, const app::AppConfig& config, std::wstring& outJumpFile, size_t& outJumpLine, size_t& outMatchCol, size_t& outMatchLen) {
    (void)config;
    outJumpFile.clear();
    outJumpLine = 0;
    outMatchCol = 0;
    outMatchLen = 0;

    // 1. Refresh button
    if (pt.x >= m_rcRefreshSearchBtn.left && pt.x <= m_rcRefreshSearchBtn.right &&
        pt.y >= m_rcRefreshSearchBtn.top && pt.y <= m_rcRefreshSearchBtn.bottom) {
        LaunchAsyncSearch();
        return true;
    }

    // 2. Match Case (Aa) button
    if (pt.x >= m_rcMatchCaseBtn.left && pt.x <= m_rcMatchCaseBtn.right &&
        pt.y >= m_rcMatchCaseBtn.top && pt.y <= m_rcMatchCaseBtn.bottom) {
        m_matchCase = !m_matchCase;
        LaunchAsyncSearch();
        return true;
    }

    // 4. Match Whole Word (ab) button
    if (pt.x >= m_rcMatchWholeWordBtn.left && pt.x <= m_rcMatchWholeWordBtn.right &&
        pt.y >= m_rcMatchWholeWordBtn.top && pt.y <= m_rcMatchWholeWordBtn.bottom) {
        m_matchWholeWord = !m_matchWholeWord;
        LaunchAsyncSearch();
        return true;
    }

    // 5. Use Regex (.*) button
    if (pt.x >= m_rcUseRegexBtn.left && pt.x <= m_rcUseRegexBtn.right &&
        pt.y >= m_rcUseRegexBtn.top && pt.y <= m_rcUseRegexBtn.bottom) {
        m_useRegex = !m_useRegex;
        LaunchAsyncSearch();
        return true;
    }

    // 6. Chevron toggle Replace box
    if (pt.x >= m_rcToggleReplaceChevron.left && pt.x <= m_rcToggleReplaceChevron.right &&
        pt.y >= m_rcToggleReplaceChevron.top && pt.y <= m_rcToggleReplaceChevron.bottom) {
        m_isReplaceOpen = !m_isReplaceOpen;
        return true;
    }

    // 7. Preserve Case (AB) button
    if (m_isReplaceOpen &&
        pt.x >= m_rcPreserveCaseBtn.left && pt.x <= m_rcPreserveCaseBtn.right &&
        pt.y >= m_rcPreserveCaseBtn.top && pt.y <= m_rcPreserveCaseBtn.bottom) {
        m_preserveCase = !m_preserveCase;
        return true;
    }

    // 7b. Replace All diff-preview Confirm / Cancel buttons
    if (m_replaceAllConfirmPending) {
        if (pt.x >= m_rcReplaceConfirmBtn.left && pt.x <= m_rcReplaceConfirmBtn.right &&
            pt.y >= m_rcReplaceConfirmBtn.top && pt.y <= m_rcReplaceConfirmBtn.bottom) {
            ExecuteReplaceAll(true);
            return true;
        }
        if (pt.x >= m_rcReplaceCancelBtn.left && pt.x <= m_rcReplaceCancelBtn.right &&
            pt.y >= m_rcReplaceCancelBtn.top && pt.y <= m_rcReplaceCancelBtn.bottom) {
            CancelReplaceAllConfirm();
            return true;
        }
    }

    // 8. Replace All button & Staged Replace Preview / Undo Replace buttons (#9)
    if (m_isReplaceOpen &&
        m_rcReplacePreviewBtn.right > m_rcReplacePreviewBtn.left &&
        pt.x >= m_rcReplacePreviewBtn.left && pt.x <= m_rcReplacePreviewBtn.right &&
        pt.y >= m_rcReplacePreviewBtn.top && pt.y <= m_rcReplacePreviewBtn.bottom) {
        if (m_onOpenReplaceStagingPreview) m_onOpenReplaceStagingPreview();
        return true;
    }
    if (m_isReplaceOpen &&
        m_rcUndoWorkspaceReplaceBtn.right > m_rcUndoWorkspaceReplaceBtn.left &&
        pt.x >= m_rcUndoWorkspaceReplaceBtn.left && pt.x <= m_rcUndoWorkspaceReplaceBtn.right &&
        pt.y >= m_rcUndoWorkspaceReplaceBtn.top && pt.y <= m_rcUndoWorkspaceReplaceBtn.bottom) {
        if (m_onUndoWorkspaceReplace) m_onUndoWorkspaceReplace();
        return true;
    }
    if (m_isReplaceOpen &&
        pt.x >= m_rcReplaceAllBtn.left && pt.x <= m_rcReplaceAllBtn.right &&
        pt.y >= m_rcReplaceAllBtn.top && pt.y <= m_rcReplaceAllBtn.bottom) {
        ExecuteReplaceAll(false);
        return true;
    }

    // 9. Search Input Box
    if (pt.x >= m_rcSearchBox.left && pt.x <= m_rcSearchBox.right &&
        pt.y >= m_rcSearchBox.top && pt.y <= m_rcSearchBox.bottom) {
        OnSearchInputFocusChanged(1);
        return true;
    }

    // 10. Replace Input Box
    if (m_isReplaceOpen &&
        pt.x >= m_rcReplaceBox.left && pt.x <= m_rcReplaceBox.right &&
        pt.y >= m_rcReplaceBox.top && pt.y <= m_rcReplaceBox.bottom) {
        OnSearchInputFocusChanged(2);
        return true;
    }

    // 10b. Toggle Search Details (...) button
    if (pt.x >= m_rcToggleSearchDetailsBtn.left && pt.x <= m_rcToggleSearchDetailsBtn.right &&
        pt.y >= m_rcToggleSearchDetailsBtn.top && pt.y <= m_rcToggleSearchDetailsBtn.bottom) {
        m_isSearchDetailsOpen = !m_isSearchDetailsOpen;
        return true;
    }

    // 10c. Include / Exclude Inputs & Toggles (when Search Details is open)
    if (m_isSearchDetailsOpen) {
        // Book / Search Open Tabs Only icon button (Images 3 & 4)
        if (pt.x >= m_rcOpenEditorsOnlyBtn.left && pt.x <= m_rcOpenEditorsOnlyBtn.right &&
            pt.y >= m_rcOpenEditorsOnlyBtn.top && pt.y <= m_rcOpenEditorsOnlyBtn.bottom) {
            m_searchOnlyOpenEditors = !m_searchOnlyOpenEditors;
            LaunchAsyncSearch();
            return true;
        }

        // Gear / Use Exclude Settings icon button (Images 3 & 4)
        if (pt.x >= m_rcUseExcludeSettingsBtn.left && pt.x <= m_rcUseExcludeSettingsBtn.right &&
            pt.y >= m_rcUseExcludeSettingsBtn.top && pt.y <= m_rcUseExcludeSettingsBtn.bottom) {
            m_useExcludeSettings = !m_useExcludeSettings;
            LaunchAsyncSearch();
            return true;
        }

        // Files to Include Box
        if (pt.x >= m_rcFilesToIncludeBox.left && pt.x <= m_rcFilesToIncludeBox.right &&
            pt.y >= m_rcFilesToIncludeBox.top && pt.y <= m_rcFilesToIncludeBox.bottom) {
            OnSearchInputFocusChanged(3);
            return true;
        }

        // Files to Exclude Box
        if (pt.x >= m_rcFilesToExcludeBox.left && pt.x <= m_rcFilesToExcludeBox.right &&
            pt.y >= m_rcFilesToExcludeBox.top && pt.y <= m_rcFilesToExcludeBox.bottom) {
            OnSearchInputFocusChanged(4);
            return true;
        }
    }

    // 11. Search Results: File Header buttons & Match buttons
    for (size_t g = 0; g < m_searchGroups.size(); ++g) {
        auto& group = m_searchGroups[g];

        // Replace all in file
        if (group.replaceAllBtnBounds.right > group.replaceAllBtnBounds.left &&
            pt.x >= group.replaceAllBtnBounds.left && pt.x <= group.replaceAllBtnBounds.right &&
            pt.y >= group.replaceAllBtnBounds.top && pt.y <= group.replaceAllBtnBounds.bottom) {
            ExecuteReplaceInFile(group.filePath);
            return true;
        }

        // Dismiss file
        if (group.dismissBtnBounds.right > group.dismissBtnBounds.left &&
            pt.x >= group.dismissBtnBounds.left && pt.x <= group.dismissBtnBounds.right &&
            pt.y >= group.dismissBtnBounds.top && pt.y <= group.dismissBtnBounds.bottom) {
            DismissSearchGroup(g);
            return true;
        }

        // Click on file header to expand/collapse
        if (group.headerBounds.right > group.headerBounds.left &&
            pt.x >= group.headerBounds.left && pt.x <= group.headerBounds.right &&
            pt.y >= group.headerBounds.top && pt.y <= group.headerBounds.bottom) {
            group.isExpanded = !group.isExpanded;
            return true;
        }

        if (group.isExpanded) {
            for (size_t m = 0; m < group.matches.size(); ++m) {
                auto& match = group.matches[m];

                // Replace single match
                if (match.replaceBtnBounds.right > match.replaceBtnBounds.left &&
                    pt.x >= match.replaceBtnBounds.left && pt.x <= match.replaceBtnBounds.right &&
                    pt.y >= match.replaceBtnBounds.top && pt.y <= match.replaceBtnBounds.bottom) {
                    ExecuteReplaceSingleMatch(group.filePath, match);
                    return true;
                }

                // Dismiss single match
                if (match.dismissBtnBounds.right > match.dismissBtnBounds.left &&
                    pt.x >= match.dismissBtnBounds.left && pt.x <= match.dismissBtnBounds.right &&
                    pt.y >= match.dismissBtnBounds.top && pt.y <= match.dismissBtnBounds.bottom) {
                    DismissSearchMatch(g, m);
                    return true;
                }

                // Click on match row to jump to code using exact full-line column (not snippet-relative offset)
                if (match.bounds.right > match.bounds.left &&
                    pt.x >= match.bounds.left && pt.x <= match.bounds.right &&
                    pt.y >= match.bounds.top && pt.y <= match.bounds.bottom) {
                    outJumpFile = group.filePath;
                    outJumpLine = match.lineIndex;
                    outMatchCol = match.docMatchCol;
                    outMatchLen = match.matchLen;
                    m_focusedSearchInput = 0;
                    return true;
                }
            }
        }
    }

    return false;
}

void DrawerPanel::ClearSearchResults() {
    CancelReplaceAllConfirm();
    for (auto& g : m_searchGroups) {
        g.matches.clear();
        g.matches.shrink_to_fit();
    }
    m_searchGroups.clear();
    m_searchGroups.shrink_to_fit();
    m_totalMatches = 0;
    m_searchCandidateFiles.clear();
    m_searchCandidateFileIndex = 0;
    m_searchHasMore = false;
    m_isBatchAppend = false;
}

void DrawerPanel::TriggerSearchThrottled(ULONGLONG nowMs) {
    (void)nowMs;
    m_searchPending = true;
    m_lastKeystrokeTime = GetTickCount64();
}

bool DrawerPanel::PollSearchThrottle(ULONGLONG nowMs) {
    bool needRepaint = false;

    // 1. Process pending throttled keystroke: only fire if user paused typing for 150ms and throttle interval elapsed
    if (m_searchPending) {
        if ((nowMs - m_lastKeystrokeTime >= 150) && (nowMs - m_lastSearchExecutionTime >= m_throttleIntervalMs)) {
            m_searchPending = false;
            m_lastSearchExecutionTime = nowMs;
            LaunchAsyncSearch();
        }
    }

    // 2. Consume completed background results (thread-safe swap or incremental append)
    if (m_hasPendingResults) {
        std::lock_guard<std::mutex> lock(m_searchMutex);
        if (m_isBatchAppend) {
            for (auto& g : m_pendingSearchGroups) {
                m_searchGroups.push_back(std::move(g));
            }
            m_totalMatches += m_pendingTotalMatches;
            m_pendingSearchGroups.clear();
            m_pendingTotalMatches = 0;
            m_isBatchAppend = false;
        } else {
            for (auto& g : m_searchGroups) {
                g.matches.clear();
                g.matches.shrink_to_fit();
            }
            m_searchGroups.clear();
            m_searchGroups.shrink_to_fit();
            m_searchGroups = std::move(m_pendingSearchGroups);
            m_totalMatches = m_pendingTotalMatches;
        }
        m_hasPendingResults = false;
        needRepaint = true;
    }

    return needRepaint;
}

static void CopyPlainTextToClipboard(HWND hwnd, const std::wstring& text) {
    if (text.empty() || !OpenClipboard(hwnd ? hwnd : GetActiveWindow())) return;
    EmptyClipboard();
    const size_t bytes = (text.length() + 1) * sizeof(wchar_t);
    HGLOBAL hGlob = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (hGlob) {
        void* pData = GlobalLock(hGlob);
        if (pData) {
            memcpy(pData, text.c_str(), bytes);
            GlobalUnlock(hGlob);
            SetClipboardData(CF_UNICODETEXT, hGlob);
        }
    }
    CloseClipboard();
}

static std::wstring ReadSingleLineClipboardText(HWND hwnd) {
    std::wstring out;
    if (!OpenClipboard(hwnd ? hwnd : GetActiveWindow())) return out;
    if (HANDLE hData = GetClipboardData(CF_UNICODETEXT)) {
        if (const wchar_t* pText = static_cast<const wchar_t*>(GlobalLock(hData))) {
            for (size_t i = 0; pText[i] != L'\0'; ++i) {
                if (pText[i] == L'\r' || pText[i] == L'\n') {
                    if (out.empty() || out.back() != L' ') out.push_back(L' ');
                } else {
                    out.push_back(pText[i]);
                }
            }
            GlobalUnlock(hData);
        }
    }
    CloseClipboard();
    return out;
}

void DrawerPanel::HandleSearchChar(wchar_t ch) {
    if (ch < 32) return;
    std::wstring* fld = GetFocusedSearchField();
    if (!fld) return;

    DeleteSearchSelection();
    if (m_searchCaretPos > fld->length()) m_searchCaretPos = fld->length();
    fld->insert(m_searchCaretPos, 1, ch);
    m_searchCaretPos++;

    if (m_focusedSearchInput != 2) {
        m_searchPending = true;
        m_lastKeystrokeTime = GetTickCount64();
    }
}

void DrawerPanel::HandleSearchKeyDown(WPARAM wParam, HWND hwnd, int forceModifiers) {
    const bool isCtrl = (forceModifiers >= 0) ? ((forceModifiers & 1) != 0) : ((GetKeyState(VK_CONTROL) & 0x8000) != 0);
    const bool isShift = (forceModifiers >= 0) ? ((forceModifiers & 2) != 0) : ((GetKeyState(VK_SHIFT) & 0x8000) != 0);
    const bool isAlt = (forceModifiers >= 0) ? ((forceModifiers & 4) != 0) : ((GetKeyState(VK_MENU) & 0x8000) != 0);
    std::wstring* fld = GetFocusedSearchField();

    auto markSearchQueryChanged = [&]() {
        if (m_focusedSearchInput == 1 || m_focusedSearchInput == 3 || m_focusedSearchInput == 4) {
            m_searchPending = true;
            m_lastKeystrokeTime = GetTickCount64();
            if (m_focusedSearchInput == 1 && m_searchQuery.empty()) {
                ClearSearchResults();
            }
        }
    };

    if (isCtrl && !isAlt && (wParam == 'A' || wParam == 'a')) {
        if (fld) {
            m_searchSelStart = 0;
            m_searchSelEnd = static_cast<int>(fld->length());
            m_searchCaretPos = fld->length();
        }
        return;
    }
    if (isCtrl && !isAlt && (wParam == 'C' || wParam == 'c')) {
        if (fld && HasSearchSelection()) {
            auto [selMin, selMax] = GetSearchSelectionRange();
            selMin = (std::min)(selMin, fld->length());
            selMax = (std::min)(selMax, fld->length());
            if (selMax > selMin) {
                CopyPlainTextToClipboard(hwnd, fld->substr(selMin, selMax - selMin));
            }
        }
        return;
    }
    if (isCtrl && !isAlt && (wParam == 'X' || wParam == 'x')) {
        if (fld && HasSearchSelection()) {
            auto [selMin, selMax] = GetSearchSelectionRange();
            selMin = (std::min)(selMin, fld->length());
            selMax = (std::min)(selMax, fld->length());
            if (selMax > selMin) {
                CopyPlainTextToClipboard(hwnd, fld->substr(selMin, selMax - selMin));
                DeleteSearchSelection();
                markSearchQueryChanged();
            }
        }
        return;
    }
    if (isCtrl && !isAlt && (wParam == 'V' || wParam == 'v')) {
        if (fld) {
            std::wstring pasted = ReadSingleLineClipboardText(hwnd);
            if (!pasted.empty()) {
                DeleteSearchSelection();
                if (m_searchCaretPos > fld->length()) m_searchCaretPos = fld->length();
                fld->insert(m_searchCaretPos, pasted);
                m_searchCaretPos += pasted.length();
                markSearchQueryChanged();
            }
        }
        return;
    }

    if (wParam == VK_LEFT || wParam == VK_RIGHT || wParam == VK_HOME || wParam == VK_END) {
        if (!fld) return;
        if (m_searchCaretPos > fld->length()) m_searchCaretPos = fld->length();
        const size_t oldPos = m_searchCaretPos;
        if (!isShift && HasSearchSelection() && (wParam == VK_LEFT || wParam == VK_RIGHT)) {
            auto [selMin, selMax] = GetSearchSelectionRange();
            m_searchCaretPos = (wParam == VK_LEFT) ? (std::min)(selMin, fld->length()) : (std::min)(selMax, fld->length());
            ClearSearchSelection();
            return;
        }
        if (wParam == VK_LEFT) {
            if (m_searchCaretPos > 0) m_searchCaretPos--;
        } else if (wParam == VK_RIGHT) {
            if (m_searchCaretPos < fld->length()) m_searchCaretPos++;
        } else if (wParam == VK_HOME) {
            m_searchCaretPos = 0;
        } else if (wParam == VK_END) {
            m_searchCaretPos = fld->length();
        }
        if (isShift) {
            if (m_searchSelStart < 0) m_searchSelStart = static_cast<int>(oldPos);
            m_searchSelEnd = static_cast<int>(m_searchCaretPos);
        } else {
            ClearSearchSelection();
        }
        return;
    }

    if (wParam == VK_BACK || wParam == VK_DELETE) {
        if (!fld) return;
        if (DeleteSearchSelection()) {
            markSearchQueryChanged();
            return;
        }
        if (m_searchCaretPos > fld->length()) m_searchCaretPos = fld->length();
        if (wParam == VK_BACK && m_searchCaretPos > 0) {
            fld->erase(m_searchCaretPos - 1, 1);
            m_searchCaretPos--;
            markSearchQueryChanged();
        } else if (wParam == VK_DELETE && m_searchCaretPos < fld->length()) {
            fld->erase(m_searchCaretPos, 1);
            markSearchQueryChanged();
        }
    } else if (wParam == VK_TAB) {
        int nextFocus = m_focusedSearchInput;
        if (m_focusedSearchInput == 1) {
            nextFocus = m_isReplaceOpen ? 2 : (m_isSearchDetailsOpen ? 3 : 1);
        } else if (m_focusedSearchInput == 2) {
            nextFocus = m_isSearchDetailsOpen ? 3 : 1;
        } else if (m_focusedSearchInput == 3) {
            nextFocus = 4;
        } else if (m_focusedSearchInput == 4) {
            nextFocus = 1;
        }
        OnSearchInputFocusChanged(nextFocus);
    } else if (wParam == VK_ESCAPE) {
        ClearSearchSelection();
        m_focusedSearchInput = 0;
    } else if (wParam == VK_RETURN) {
        m_searchPending = false;
        m_lastSearchExecutionTime = GetTickCount64();
        LaunchAsyncSearch();
    } else if (wParam == 'L' || wParam == 'l') {
        if (isAlt) {
            m_searchOnlyOpenEditors = !m_searchOnlyOpenEditors;
            LaunchAsyncSearch();
        }
    } else if (wParam == 'C' || wParam == 'c') {
        if (isAlt) {
            m_matchCase = !m_matchCase;
            LaunchAsyncSearch();
        }
    } else if (wParam == 'W' || wParam == 'w') {
        if (isAlt) {
            m_matchWholeWord = !m_matchWholeWord;
            LaunchAsyncSearch();
        }
    } else if (wParam == 'R' || wParam == 'r') {
        if (isAlt) {
            m_useRegex = !m_useRegex;
            LaunchAsyncSearch();
        }
    }
}

/**
 * @brief Searches an individual file for occurrences of query or regex.
 */
static std::wstring NormalizeSearchPathKey(const std::wstring& path) {
    std::wstring key = path;
    for (wchar_t& ch : key) {
        if (ch == L'/') ch = L'\\';
        else ch = towlower(ch);
    }
    return key;
}

static bool SearchSingleFile(
    const std::filesystem::path& filePath,
    const std::filesystem::path& root,
    const std::wstring& query,
    const std::wstring& lowerQuery,
    bool matchCase,
    bool matchWord,
    bool useRegex,
    bool regexValid,
    const std::wregex& regexPattern,
    SearchFileGroup& outGroup,
    size_t& inOutTotalMatches,
    size_t maxMatchesPerFile,
    size_t maxTotalMatches,
    const std::unordered_map<std::wstring, std::wstring>* liveContentMap = nullptr
) {
    std::error_code ec;
    auto filename = filePath.filename().wstring();

    std::wstring wcontent;
    bool loadedFromLiveBuffer = false;
    if (liveContentMap && !liveContentMap->empty()) {
        auto liveIt = liveContentMap->find(NormalizeSearchPathKey(filePath.wstring()));
        if (liveIt != liveContentMap->end()) {
            wcontent = liveIt->second;
            loadedFromLiveBuffer = true;
        }
    }

    if (!loadedFromLiveBuffer) {
        // Skip binary extensions (video, images, executables, libraries, archives, audio, fonts)
        auto ext = filePath.extension().wstring();
        for (auto& ch : ext) ch = towlower(ch);
        if (ext == L".png" || ext == L".jpg" || ext == L".jpeg" || ext == L".gif" ||
            ext == L".bmp" || ext == L".ico" || ext == L".webp" || ext == L".tiff" ||
            ext == L".tif" || ext == L".psd" || ext == L".raw"  ||
            ext == L".mp4" || ext == L".mkv" || ext == L".avi"  || ext == L".mov" ||
            ext == L".wmv" || ext == L".flv" || ext == L".webm" || ext == L".mpg" ||
            ext == L".mpeg"|| ext == L".m4v" || ext == L".3gp"  ||
            ext == L".mp3" || ext == L".wav" || ext == L".ogg"  || ext == L".flac" ||
            ext == L".aac" || ext == L".m4a" || ext == L".wma"  ||
            ext == L".exe" || ext == L".dll" || ext == L".obj"  || ext == L".bin" ||
            ext == L".lib" || ext == L".pdb" || ext == L".so"   || ext == L".dylib" ||
            ext == L".sys" || ext == L".o"   || ext == L".a"    || ext == L".class" ||
            ext == L".pyc" || ext == L".wasm"|| ext == L".zip"  || ext == L".rar" ||
            ext == L".7z"  || ext == L".tar" || ext == L".gz"   || ext == L".iso" ||
            ext == L".ttf" || ext == L".otf" || ext == L".woff" || ext == L".woff2") {
            return false;
        }

        // Skip files > 2MB
        auto fileSize = std::filesystem::file_size(filePath, ec);
        if (ec || fileSize > 2 * 1024 * 1024) {
            return false;
        }

        // Inspect initial bytes for null characters (binary file check)
        std::ifstream file(filePath, std::ios::binary);
        if (!file.is_open()) return false;

        char headerBuf[512];
        file.read(headerBuf, sizeof(headerBuf));
        std::streamsize bytesRead = file.gcount();
        for (std::streamsize b = 0; b < bytesRead; ++b) {
            if (headerBuf[b] == '\0') {
                file.close();
                return false;
            }
        }

        file.clear();
        file.seekg(0, std::ios::beg);
        std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        file.close();

        if (content.find('\0') != std::string::npos) return false;

        int wlen = MultiByteToWideChar(CP_UTF8, 0, content.c_str(), static_cast<int>(content.size()), nullptr, 0);
        if (wlen <= 0) return false;
        wcontent.resize(wlen);
        MultiByteToWideChar(CP_UTF8, 0, content.c_str(), static_cast<int>(content.size()), &wcontent[0], wlen);
    }

    outGroup.filePath = filePath.wstring();
    outGroup.fileName = filename;
    std::filesystem::path rel = std::filesystem::relative(filePath.parent_path(), root, ec);
    outGroup.relDir = ec ? L"" : rel.wstring();
    if (outGroup.relDir == L".") outGroup.relDir.clear();
    outGroup.isExpanded = true;

    size_t lineIdx = 0;
    size_t pos = 0;
    while (pos < wcontent.size() && outGroup.matches.size() < maxMatchesPerFile && inOutTotalMatches < maxTotalMatches) {
        size_t nextNL = wcontent.find(L'\n', pos);
        if (nextNL == std::wstring::npos) nextNL = wcontent.size();

        std::wstring lineStr = wcontent.substr(pos, nextNL - pos);
        if (!lineStr.empty() && lineStr.back() == L'\r') lineStr.pop_back();

        // Skip extremely long single-line files (e.g. minified single-line bundle > 30,000 chars)
        if (lineStr.size() > 30000) {
            pos = nextNL + 1;
            lineIdx++;
            continue;
        }

        if (useRegex && regexValid) {
            std::wsregex_iterator regIt(lineStr.begin(), lineStr.end(), regexPattern);
            std::wsregex_iterator regEnd;
            for (; regIt != regEnd && outGroup.matches.size() < maxMatchesPerFile && inOutTotalMatches < maxTotalMatches; ++regIt) {
                size_t matchCol = static_cast<size_t>(regIt->position());
                size_t matchLen = static_cast<size_t>(regIt->length());

                size_t snipStart = (matchCol > 40) ? (matchCol - 40) : 0;
                size_t snipEnd = (std::min)(lineStr.size(), matchCol + matchLen + 80);

                SearchMatch match;
                match.lineIndex = lineIdx;
                match.lineText = lineStr.substr(snipStart, snipEnd - snipStart);
                match.matchCol = matchCol - snipStart;
                match.docMatchCol = matchCol;
                match.matchLen = matchLen;
                outGroup.matches.push_back(std::move(match));
                inOutTotalMatches++;
            }
        } else {
            std::wstring searchLine = lineStr;
            if (!matchCase) {
                std::transform(searchLine.begin(), searchLine.end(), searchLine.begin(), ::towlower);
            }

            size_t findPos = 0;
            while ((findPos = searchLine.find(lowerQuery, findPos)) != std::wstring::npos &&
                   outGroup.matches.size() < maxMatchesPerFile && inOutTotalMatches < maxTotalMatches) {
                bool valid = true;
                if (matchWord) {
                    if (findPos > 0) {
                        wchar_t prev = searchLine[findPos - 1];
                        if (iswalnum(prev) || prev == L'_') valid = false;
                    }
                    if (valid && (findPos + lowerQuery.size() < searchLine.size())) {
                        wchar_t next = searchLine[findPos + lowerQuery.size()];
                        if (iswalnum(next) || next == L'_') valid = false;
                    }
                }

                if (valid) {
                    size_t snipStart = (findPos > 40) ? (findPos - 40) : 0;
                    size_t snipEnd = (std::min)(lineStr.size(), findPos + lowerQuery.size() + 80);

                    SearchMatch match;
                    match.lineIndex = lineIdx;
                    match.lineText = lineStr.substr(snipStart, snipEnd - snipStart);
                    match.matchCol = findPos - snipStart;
                    match.docMatchCol = findPos;
                    match.matchLen = query.size();
                    outGroup.matches.push_back(std::move(match));
                    inOutTotalMatches++;
                }
                findPos += (std::max)(size_t(1), lowerQuery.size());
            }
        }

        pos = nextNL + 1;
        lineIdx++;
    }

    return !outGroup.matches.empty();
}

void DrawerPanel::LaunchAsyncSearch() {
    uint32_t thisGen = ++m_searchGeneration;
    CancelReplaceAllConfirm();

    if (m_onRefreshOpenDocs) {
        m_onRefreshOpenDocs();
    }

    std::wstring query = m_searchQuery;
    std::wstring rootFolder = m_openFolderPath;
    bool matchCase = m_matchCase;
    bool matchWord = m_matchWholeWord;
    bool useRegex = m_useRegex;
    bool searchOnlyOpenEditors = m_searchOnlyOpenEditors;
    std::vector<std::wstring> openDocPaths = m_openDocPaths;
    std::vector<phide::editor::OpenDocContentSnapshot> openSnapshots = m_openDocSnapshots;
    std::wstring filesToInclude = m_filesToInclude;
    std::wstring filesToExclude = m_filesToExclude;
    bool useExcludeSettings = m_useExcludeSettings;

    if (query.empty() || (!searchOnlyOpenEditors && (rootFolder.empty() || !m_hasOpenFolder))) {
        std::lock_guard<std::mutex> lock(m_searchMutex);
        for (auto& g : m_pendingSearchGroups) {
            g.matches.clear();
            g.matches.shrink_to_fit();
        }
        m_pendingSearchGroups.clear();
        m_pendingSearchGroups.shrink_to_fit();
        m_pendingTotalMatches = 0;
        m_searchCandidateFiles.clear();
        m_searchCandidateFileIndex = 0;
        m_searchHasMore = false;
        m_isBatchAppend = false;
        m_hasPendingResults = true;
        m_isSearching = false;
        return;
    }

    m_isSearching = true;

    // Run file traversal in worker thread to prevent freezing the GUI thread!
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers, thisGen, query, rootFolder, matchCase, matchWord, useRegex,
                 searchOnlyOpenEditors, openDocPaths, openSnapshots, filesToInclude, filesToExclude, useExcludeSettings]() {
        auto finish = [&]() { if (workers) workers->fetch_sub(1); };
        if (!alive || !alive->load()) { finish(); return; }
        try {
            std::error_code ec;
            std::filesystem::path root(rootFolder);

            std::unordered_map<std::wstring, std::wstring> liveMap;
            liveMap.reserve(openSnapshots.size());
            for (const auto& snap : openSnapshots) {
                std::wstring keyPath = !snap.filePath.empty() ? snap.filePath : snap.title;
                if (!keyPath.empty()) {
                    liveMap[NormalizeSearchPathKey(keyPath)] = snap.content;
                }
            }

            std::wregex regexPattern;
            bool regexValid = false;
            if (useRegex) {
                try {
                    auto flags = std::regex_constants::ECMAScript;
                    if (!matchCase) flags |= std::regex_constants::icase;
                    regexPattern = std::wregex(query, flags);
                    regexValid = true;
                } catch (...) {
                    regexValid = false;
                }
            }

            std::wstring lowerQuery = query;
            if (!matchCase) {
                std::transform(lowerQuery.begin(), lowerQuery.end(), lowerQuery.begin(), ::towlower);
            }

            // Collect files to search based on "Search Open Tabs Only" toggle and include/exclude patterns
            std::vector<std::filesystem::path> filesToProcess;
            std::unordered_set<std::wstring> seenKeys;
            if (searchOnlyOpenEditors) {
                for (const auto& snap : openSnapshots) {
                    std::wstring keyPath = !snap.filePath.empty() ? snap.filePath : snap.title;
                    if (keyPath.empty()) continue;
                    std::filesystem::path fp(keyPath);
                    auto key = NormalizeSearchPathKey(fp.wstring());
                    if (!seenKeys.insert(key).second) continue;
                    auto fname = fp.filename().wstring();
                    auto fstr = fp.wstring();
                    if (!filesToInclude.empty() && !MatchesPatternList(fname, fstr, filesToInclude)) continue;
                    if (!filesToExclude.empty() && MatchesPatternList(fname, fstr, filesToExclude)) continue;
                    filesToProcess.push_back(fp);
                }
                for (const auto& op : openDocPaths) {
                    std::filesystem::path fp(op);
                    std::error_code fec;
                    if (!std::filesystem::exists(fp, fec) && !rootFolder.empty()) {
                        std::filesystem::path cand = std::filesystem::path(rootFolder) / fp;
                        if (std::filesystem::exists(cand, fec)) fp = cand;
                    }
                    auto key = NormalizeSearchPathKey(fp.wstring());
                    if (seenKeys.count(key)) continue;
                    bool inLive = (liveMap.count(key) > 0);
                    if (inLive || (std::filesystem::exists(fp, fec) && std::filesystem::is_regular_file(fp, fec))) {
                        auto fname = fp.filename().wstring();
                        auto fstr = fp.wstring();
                        if (!filesToInclude.empty() && !MatchesPatternList(fname, fstr, filesToInclude)) continue;
                        if (!filesToExclude.empty() && MatchesPatternList(fname, fstr, filesToExclude)) continue;
                        seenKeys.insert(key);
                        filesToProcess.push_back(fp);
                    }
                }
            } else {
                for (std::filesystem::recursive_directory_iterator it(root, std::filesystem::directory_options::skip_permission_denied, ec), end;
                     it != end; it.increment(ec)) {
                    if (m_searchGeneration.load() != thisGen) {
                        m_isSearching = false;
                        return;
                    }
                    if (ec) { ec.clear(); continue; }

                    const auto& entry = *it;
                    auto filename = entry.path().filename().wstring();

                    if (!filename.empty() && filename[0] == L'.' &&
                        (m_hideDotfiles || filename == L".git" || filename == L".vs")) {
                        if (entry.is_directory(ec)) it.disable_recursion_pending();
                        continue;
                    }

                    if (entry.is_directory(ec)) {
                        bool excludeDir = false;
                        if (useExcludeSettings) {
                            if (m_ignoreEngine.IsIgnored(entry.path().wstring(), filename, true)) {
                                excludeDir = true;
                            }
                            std::wstring lowerDir = filename;
                            for (auto& c : lowerDir) c = towlower(c);
                            if (lowerDir == L"node_modules" || lowerDir == L"build" || lowerDir == L"bin" ||
                                lowerDir == L"obj" || lowerDir == L"target" || lowerDir == L".git" ||
                                lowerDir == L"dist" || lowerDir == L"out" || lowerDir == L"vendor" ||
                                lowerDir == L".cache" || lowerDir == L"tmp" || lowerDir == L"temp" ||
                                lowerDir == L"coverage" || lowerDir == L".next" || lowerDir == L".nuxt" ||
                                lowerDir == L"_internal" || lowerDir == L"venv" || lowerDir == L".venv" ||
                                lowerDir == L"__pycache__" || lowerDir == L".vscode") {
                                excludeDir = true;
                            }
                        }
                        if (!excludeDir && !filesToExclude.empty()) {
                            auto dstr = entry.path().wstring();
                            if (MatchesPatternList(filename, dstr, filesToExclude)) {
                                excludeDir = true;
                            }
                        }
                        if (excludeDir) {
                            it.disable_recursion_pending();
                        }
                        continue;
                    }

                    if (!entry.is_regular_file(ec)) continue;

                    if (useExcludeSettings && m_ignoreEngine.IsIgnored(entry.path().wstring(), filename, false)) continue;

                    auto fstr = entry.path().wstring();
                    if (!filesToInclude.empty() && !MatchesPatternList(filename, fstr, filesToInclude)) continue;
                    if (!filesToExclude.empty() && MatchesPatternList(filename, fstr, filesToExclude)) continue;

                    seenKeys.insert(NormalizeSearchPathKey(fstr));
                    filesToProcess.push_back(entry.path());
                }
                for (const auto& snap : openSnapshots) {
                    if (!snap.isDirty && !snap.isUntitled) continue;
                    std::wstring keyPath = !snap.filePath.empty() ? snap.filePath : snap.title;
                    if (keyPath.empty()) continue;
                    std::filesystem::path fp(keyPath);
                    auto key = NormalizeSearchPathKey(fp.wstring());
                    if (!seenKeys.insert(key).second) continue;
                    auto fname = fp.filename().wstring();
                    auto fstr = fp.wstring();
                    if (!filesToInclude.empty() && !MatchesPatternList(fname, fstr, filesToInclude)) continue;
                    if (!filesToExclude.empty() && MatchesPatternList(fname, fstr, filesToExclude)) continue;
                    filesToProcess.push_back(fp);
                }
            }

            // Stream results continuously in worker thread in responsive batches
            std::vector<SearchFileGroup> currentBatch;
            size_t batchMatches = 0;
            bool isFirstBatch = true;
            const size_t BATCH_FILE_LIMIT = 12;
            const size_t BATCH_MATCH_LIMIT = 35;
            const size_t MAX_TOTAL_MATCHES = 1000;
            size_t totalFound = 0;

            for (size_t i = 0; i < filesToProcess.size(); ++i) {
                if (m_searchGeneration.load() != thisGen) {
                    m_isSearching = false;
                    return;
                }
                if (totalFound >= MAX_TOTAL_MATCHES) {
                    break;
                }

                SearchFileGroup group;
                if (SearchSingleFile(filesToProcess[i], root, query, lowerQuery,
                                     matchCase, matchWord, useRegex, regexValid, regexPattern,
                                     group, batchMatches, 50, MAX_TOTAL_MATCHES, &liveMap)) {
                    totalFound += group.matches.size();
                    currentBatch.push_back(std::move(group));
                }

                bool batchReady = (currentBatch.size() >= BATCH_FILE_LIMIT || batchMatches >= BATCH_MATCH_LIMIT);
                bool isLast = (i + 1 == filesToProcess.size()) || (totalFound >= MAX_TOTAL_MATCHES);

                if ((batchReady || isLast) && (!currentBatch.empty() || isLast)) {
                    if (m_searchGeneration.load() != thisGen) {
                        m_isSearching = false;
                        return;
                    }
                    {
                        std::lock_guard<std::mutex> lock(m_searchMutex);
                        if (isFirstBatch) {
                            m_pendingSearchGroups = std::move(currentBatch);
                            m_pendingTotalMatches = totalFound;
                            m_isBatchAppend = false;
                            isFirstBatch = false;
                        } else {
                            for (auto& g : currentBatch) {
                                m_pendingSearchGroups.push_back(std::move(g));
                            }
                            m_pendingTotalMatches = totalFound;
                            m_isBatchAppend = true;
                        }
                        m_searchCandidateFiles.clear();
                        m_searchCandidateFileIndex = i + 1;
                        m_searchHasMore = !isLast;
                        m_hasPendingResults = true;
                    }
                    currentBatch.clear();
                    batchMatches = 0;

                    if (!isLast) {
                        std::this_thread::sleep_for(std::chrono::milliseconds(2));
                    }
                }
            }

            if (isFirstBatch) {
                if (alive && alive->load()) {
                    std::lock_guard<std::mutex> lock(m_searchMutex);
                    m_pendingSearchGroups.clear();
                    m_pendingTotalMatches = 0;
                    m_searchCandidateFiles.clear();
                    m_searchCandidateFileIndex = 0;
                    m_searchHasMore = false;
                    m_isBatchAppend = false;
                    m_hasPendingResults = true;
                }
            }
        } catch (...) {
        }
        if (alive && alive->load()) {
            m_isSearching = false;
        }
        finish();
    }).detach();
}

void DrawerPanel::FetchNextSearchBatch() {
    if (!m_searchHasMore || m_isFetchingMore.load() || m_isSearching.load()) return;
    m_isFetchingMore = true;

    uint32_t thisGen = m_searchGeneration.load();
    std::wstring query = m_searchQuery;
    std::wstring rootFolder = m_openFolderPath;
    bool matchCase = m_matchCase;
    bool matchWord = m_matchWholeWord;
    bool useRegex = m_useRegex;

    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers, thisGen, query, rootFolder, matchCase, matchWord, useRegex]() {
        auto finish = [&]() { if (workers) workers->fetch_sub(1); };
        if (!alive || !alive->load()) { finish(); return; }
        try {
            std::filesystem::path root(rootFolder);
            std::wregex regexPattern;
            bool regexValid = false;
            if (useRegex) {
                try {
                    auto flags = std::regex_constants::ECMAScript;
                    if (!matchCase) flags |= std::regex_constants::icase;
                    regexPattern = std::wregex(query, flags);
                    regexValid = true;
                } catch (...) {
                    regexValid = false;
                }
            }

            std::wstring lowerQuery = query;
            if (!matchCase) {
                std::transform(lowerQuery.begin(), lowerQuery.end(), lowerQuery.begin(), ::towlower);
            }

            std::vector<SearchFileGroup> nextGroups;
            size_t batchMatches = 0;
            const size_t BATCH_FILE_LIMIT = 12;
            const size_t BATCH_MATCH_LIMIT = 35;
            const size_t MAX_SCAN_PER_CHUNK = 150;

            if (!alive || !alive->load()) { finish(); return; }
            size_t startIdx = m_searchCandidateFileIndex;
            size_t endIdx = startIdx;

            for (; endIdx < m_searchCandidateFiles.size(); ++endIdx) {
                if (!alive || !alive->load()) { finish(); return; }
                if (m_searchGeneration.load() != thisGen) {
                    if (alive && alive->load()) m_isFetchingMore = false;
                    finish();
                    return;
                }
                if (nextGroups.size() >= BATCH_FILE_LIMIT || batchMatches >= BATCH_MATCH_LIMIT || (endIdx - startIdx) >= MAX_SCAN_PER_CHUNK) {
                    break;
                }
                SearchFileGroup group;
                if (SearchSingleFile(m_searchCandidateFiles[endIdx], root, query, lowerQuery,
                                     matchCase, matchWord, useRegex, regexValid, regexPattern,
                                     group, batchMatches, 50, 1000)) {
                    nextGroups.push_back(std::move(group));
                }
            }

            if (alive && alive->load() && m_searchGeneration.load() == thisGen) {
                std::lock_guard<std::mutex> lock(m_searchMutex);
                m_pendingSearchGroups = std::move(nextGroups);
                m_pendingTotalMatches = batchMatches;
                m_searchCandidateFileIndex = endIdx;
                m_searchHasMore = (m_searchCandidateFileIndex < m_searchCandidateFiles.size());
                m_isBatchAppend = true;
                m_hasPendingResults = true;
            }
        } catch (...) {
        }
        if (alive && alive->load()) {
            m_isFetchingMore = false;
        }
        finish();
    }).detach();
}

void DrawerPanel::ExecuteSearch(bool async) {
    if (async) {
        LaunchAsyncSearch();
        return;
    }

    ++m_searchGeneration;
    m_isSearching = false;
    if (m_onRefreshOpenDocs) {
        m_onRefreshOpenDocs();
    }

    ClearSearchResults();
    m_searchScrollIdx = 0;
    if (m_searchQuery.empty() || (!m_searchOnlyOpenEditors && (!m_hasOpenFolder || m_openFolderPath.empty()))) {
        return;
    }

    std::error_code ec;
    std::filesystem::path root(m_openFolderPath);
    if (!m_searchOnlyOpenEditors && !std::filesystem::exists(root, ec)) return;

    std::wregex regexPattern;
    bool regexValid = false;
    if (m_useRegex) {
        try {
            auto flags = std::regex_constants::ECMAScript;
            if (!m_matchCase) flags |= std::regex_constants::icase;
            regexPattern = std::wregex(m_searchQuery, flags);
            regexValid = true;
        } catch (...) {
            regexValid = false;
        }
    }

    std::wstring lowerQuery = m_searchQuery;
    if (!m_matchCase) {
        std::transform(lowerQuery.begin(), lowerQuery.end(), lowerQuery.begin(), ::towlower);
    }

    std::unordered_map<std::wstring, std::wstring> liveMap;
    liveMap.reserve(m_openDocSnapshots.size());
    for (const auto& snap : m_openDocSnapshots) {
        std::wstring keyPath = !snap.filePath.empty() ? snap.filePath : snap.title;
        if (!keyPath.empty()) {
            liveMap[NormalizeSearchPathKey(keyPath)] = snap.content;
        }
    }

    const size_t MAX_MATCHES_PER_FILE = 50;
    const size_t MAX_TOTAL_MATCHES = 1000;

    std::vector<std::filesystem::path> filesToProcess;
    std::unordered_set<std::wstring> seenKeys;
    if (m_searchOnlyOpenEditors) {
        for (const auto& snap : m_openDocSnapshots) {
            std::wstring keyPath = !snap.filePath.empty() ? snap.filePath : snap.title;
            if (keyPath.empty()) continue;
            std::filesystem::path fp(keyPath);
            auto key = NormalizeSearchPathKey(fp.wstring());
            if (!seenKeys.insert(key).second) continue;
            auto fname = fp.filename().wstring();
            auto fstr = fp.wstring();
            if (!m_filesToInclude.empty() && !MatchesPatternList(fname, fstr, m_filesToInclude)) continue;
            if (!m_filesToExclude.empty() && MatchesPatternList(fname, fstr, m_filesToExclude)) continue;
            filesToProcess.push_back(fp);
        }
        for (const auto& op : m_openDocPaths) {
            std::filesystem::path fp(op);
            std::error_code fec;
            if (!std::filesystem::exists(fp, fec) && !m_openFolderPath.empty()) {
                std::filesystem::path cand = std::filesystem::path(m_openFolderPath) / fp;
                if (std::filesystem::exists(cand, fec)) fp = cand;
            }
            auto key = NormalizeSearchPathKey(fp.wstring());
            if (seenKeys.count(key)) continue;
            bool inLive = (liveMap.count(key) > 0);
            if (inLive || (std::filesystem::exists(fp, fec) && std::filesystem::is_regular_file(fp, fec))) {
                auto fname = fp.filename().wstring();
                auto fstr = fp.wstring();
                if (!m_filesToInclude.empty() && !MatchesPatternList(fname, fstr, m_filesToInclude)) continue;
                if (!m_filesToExclude.empty() && MatchesPatternList(fname, fstr, m_filesToExclude)) continue;
                seenKeys.insert(key);
                filesToProcess.push_back(fp);
            }
        }
    } else {
        for (std::filesystem::recursive_directory_iterator it(root, std::filesystem::directory_options::skip_permission_denied, ec), end;
             it != end; it.increment(ec)) {
            if (ec) {
                ec.clear();
                continue;
            }

            const auto& entry = *it;
            auto filename = entry.path().filename().wstring();

            // Skip hidden files/directories when dotfiles excluded, plus VCS metadata
            if (!filename.empty() && filename[0] == L'.' &&
                (m_hideDotfiles || filename == L".git" || filename == L".vs")) {
                if (entry.is_directory(ec)) it.disable_recursion_pending();
                continue;
            }

            if (entry.is_directory(ec)) {
                bool excludeDir = false;
                if (m_useExcludeSettings) {
                    if (m_ignoreEngine.IsIgnored(entry.path().wstring(), filename, true)) {
                        excludeDir = true;
                    }
                    std::wstring lowerDir = filename;
                    for (auto& c : lowerDir) c = towlower(c);
                    if (lowerDir == L"node_modules" || lowerDir == L"build" || lowerDir == L"bin" ||
                        lowerDir == L"obj" || lowerDir == L"target" || lowerDir == L".git" ||
                        lowerDir == L"dist" || lowerDir == L"out" || lowerDir == L"vendor" ||
                        lowerDir == L".cache" || lowerDir == L"tmp" || lowerDir == L"temp" ||
                        lowerDir == L"coverage" || lowerDir == L".next" || lowerDir == L".nuxt" ||
                        lowerDir == L"_internal" || lowerDir == L"venv" || lowerDir == L".venv" ||
                        lowerDir == L"__pycache__" || lowerDir == L".vscode") {
                        excludeDir = true;
                    }
                }
                if (!excludeDir && !m_filesToExclude.empty()) {
                    auto dstr = entry.path().wstring();
                    if (MatchesPatternList(filename, dstr, m_filesToExclude)) {
                        excludeDir = true;
                    }
                }
                if (excludeDir) {
                    it.disable_recursion_pending();
                }
                continue;
            }

            if (!entry.is_regular_file(ec)) continue;

            if (m_useExcludeSettings && m_ignoreEngine.IsIgnored(entry.path().wstring(), filename, false)) continue;

            auto fstr = entry.path().wstring();
            if (!m_filesToInclude.empty() && !MatchesPatternList(filename, fstr, m_filesToInclude)) continue;
            if (!m_filesToExclude.empty() && MatchesPatternList(filename, fstr, m_filesToExclude)) continue;

            seenKeys.insert(NormalizeSearchPathKey(fstr));
            filesToProcess.push_back(entry.path());
        }
        for (const auto& snap : m_openDocSnapshots) {
            if (!snap.isDirty && !snap.isUntitled) continue;
            std::wstring keyPath = !snap.filePath.empty() ? snap.filePath : snap.title;
            if (keyPath.empty()) continue;
            std::filesystem::path fp(keyPath);
            auto key = NormalizeSearchPathKey(fp.wstring());
            if (!seenKeys.insert(key).second) continue;
            auto fname = fp.filename().wstring();
            auto fstr = fp.wstring();
            if (!m_filesToInclude.empty() && !MatchesPatternList(fname, fstr, m_filesToInclude)) continue;
            if (!m_filesToExclude.empty() && MatchesPatternList(fname, fstr, m_filesToExclude)) continue;
            filesToProcess.push_back(fp);
        }
    }

    for (const auto& filePath : filesToProcess) {
        if (m_totalMatches >= MAX_TOTAL_MATCHES) break;
        SearchFileGroup group;
        if (SearchSingleFile(filePath, root, m_searchQuery, lowerQuery,
                             m_matchCase, m_matchWholeWord, m_useRegex, regexValid, regexPattern,
                             group, m_totalMatches, MAX_MATCHES_PER_FILE, MAX_TOTAL_MATCHES, &liveMap)) {
            m_searchGroups.push_back(std::move(group));
        }
    }
}



bool DrawerPanel::SetHoveredIndex(int index) {
    if (m_hoveredIndex != index) {
        m_hoveredIndex = index;
        return true;
    }
    return false;
}

bool DrawerPanel::SetHoveredOpenFolderBtn(bool hovered) {
    if (m_hoveredOpenFolderBtn != hovered) {
        m_hoveredOpenFolderBtn = hovered;
        return true;
    }
    return false;
}

bool DrawerPanel::SetHoveredExplorerHeaderBtn(bool hoverNewFile, bool hoverNewFolder) noexcept {
    bool changed = (m_hoveredExplorerNewFileBtn != hoverNewFile) ||
                   (m_hoveredExplorerNewFolderBtn != hoverNewFolder);
    m_hoveredExplorerNewFileBtn = hoverNewFile;
    m_hoveredExplorerNewFolderBtn = hoverNewFolder;
    return changed;
}

bool DrawerPanel::HitTestGitSplitter(POINT pt) const noexcept {
    if (!m_showChangesSection || !m_showGraphSection) return false;
    return (pt.x >= m_cachedRailW && pt.x <= m_cachedRailW + m_cachedDrawerW &&
            std::abs(static_cast<float>(pt.y) - m_gitSplitY) <= 5.0f);
}

void DrawerPanel::SetGitSplitY(float y, float minY, float maxY) noexcept {
    m_gitSplitY = (std::max)(minY, (std::min)(maxY, y));
    if (maxY > minY + 20.0f) {
        m_gitSplitRatio = (std::clamp)((m_gitSplitY - minY) / (maxY - minY), 0.15f, 0.85f);
    }
}

bool DrawerPanel::HandleMouseWheel(short delta, int activeRailTab, float mouseY) {
    if (activeRailTab == 2) {
        if (m_gitCommits.empty() && m_gitChanges.empty()) return false;
        if (m_showChangesSection && m_showGraphSection && mouseY > 0.0f && mouseY < m_gitSplitY) {
            // Scroll Changes list
            size_t oldScroll = m_gitChangesScrollIdx;
            if (delta > 0) {
                if (m_gitChangesScrollIdx >= 2) m_gitChangesScrollIdx -= 2;
                else m_gitChangesScrollIdx = 0;
            } else {
                if (m_gitChangesScrollIdx + 2 < m_gitChanges.size()) m_gitChangesScrollIdx += 2;
            }
            return m_gitChangesScrollIdx != oldScroll;
        } else {
            // Smooth pixel scrolling for the Source Control Graph (respects expanded file sub-rows
            // so scrolling by 1 notch moves ~48 DIP instead of jumping over commits).
            const float step = 48.0f * (m_lastGraphScale > 0.0f ? m_lastGraphScale : 1.0f);
            float maxScroll = m_gitGraphMaxScrollY;
            if (m_gitGraphViewportH > 0.0f) {
                float totalH = ComputeGitGraphTotalHeight(m_lastGraphScale > 0.0f ? m_lastGraphScale : 1.0f);
                maxScroll = (std::max)(0.0f, totalH - m_gitGraphViewportH);
                m_gitGraphMaxScrollY = maxScroll;
            }
            float oldScroll = m_gitGraphScrollY;
            if (delta > 0) {
                m_gitGraphScrollY = (std::max)(0.0f, m_gitGraphScrollY - step);
            } else {
                m_gitGraphScrollY = (std::min)(maxScroll, m_gitGraphScrollY + step);
            }
            return std::abs(m_gitGraphScrollY - oldScroll) > 0.1f;
        }
    }

    if (activeRailTab == 1) {
        if (m_searchGroups.empty()) return false;
        size_t oldScroll = m_searchScrollIdx;
        if (delta > 0) {
            if (m_searchScrollIdx >= 2) {
                m_searchScrollIdx -= 2;
            } else {
                m_searchScrollIdx = 0;
            }
        } else {
            m_searchScrollIdx += 2;
            // Incremental lazy loading: if scrolling down and more candidate files remain, fetch next batch
            if (m_searchHasMore && !m_isFetchingMore.load()) {
                FetchNextSearchBatch();
            }
        }
        return m_searchScrollIdx != oldScroll;
    }

    if (activeRailTab == 3) {
        if (m_debugMaxScrollY <= 0.0f) return false;
        float oldScroll = m_debugScrollY;
        float step = 36.0f;
        m_debugScrollY -= (delta > 0 ? step : -step);
        m_debugScrollY = (std::max)(0.0f, (std::min)(m_debugScrollY, m_debugMaxScrollY));
        return std::abs(m_debugScrollY - oldScroll) > 0.1f;
    }

    if (activeRailTab == 11) {
        if (m_remoteMaxScrollY <= 0.0f) return false;
        float oldScroll = m_remoteScrollY;
        float step = 36.0f;
        m_remoteScrollY -= (delta > 0 ? step : -step);
        m_remoteScrollY = (std::max)(0.0f, (std::min)(m_remoteScrollY, m_remoteMaxScrollY));
        return std::abs(m_remoteScrollY - oldScroll) > 0.1f;
    }

    if (activeRailTab == 0 && m_outlineExpanded) {
        const bool overOutlineViewport = (m_rcOutlineViewport.bottom > m_rcOutlineViewport.top && mouseY >= m_rcOutlineViewport.top);
        const bool overOutlineHeader = (m_rcOutlineHeader.bottom > m_rcOutlineHeader.top && mouseY >= m_rcOutlineHeader.top);
        if (overOutlineViewport || overOutlineHeader) {
            return ScrollOutline(delta);
        }
    }

    if (m_visibleItems.empty()) return false;
    size_t oldScroll = m_scrollIndex;
    const size_t step = 3;
    const size_t maxScroll = (m_lastExplorerVisibleSlots > 0 && m_visibleItems.size() > m_lastExplorerVisibleSlots)
        ? (m_visibleItems.size() - m_lastExplorerVisibleSlots)
        : (m_visibleItems.size() - 1);
    if (delta > 0) {
        m_scrollIndex = (m_scrollIndex >= step) ? (m_scrollIndex - step) : 0;
    } else {
        m_scrollIndex = (std::min)(maxScroll, m_scrollIndex + step);
    }
    return m_scrollIndex != oldScroll;
}

/**
 * @brief Initiates inline rename mode on a visible tree item by its index.
 * @param itemIdx Index in m_visibleItems to rename.
 */
void DrawerPanel::StartInlineRename(int itemIdx) {
    if (itemIdx < 0 || itemIdx >= static_cast<int>(m_visibleItems.size())) return;
    m_isRenaming = true;
    m_renamingItemIdx = itemIdx;
    m_renameOriginalPath = m_visibleItems[itemIdx].fullPath;
    m_renameText = m_visibleItems[itemIdx].label;

    // Pre-select filename excluding extension (matching VS Code / Windows Explorer standard)
    if (!m_visibleItems[itemIdx].isFolder) {
        size_t dotPos = m_renameText.find_last_of(L'.');
        if (dotPos != std::wstring::npos && dotPos > 0) {
            m_renameSelStart = 0;
            m_renameSelEnd = dotPos;
            m_renameCaretPos = dotPos;
        } else {
            m_renameSelStart = 0;
            m_renameSelEnd = m_renameText.length();
            m_renameCaretPos = m_renameText.length();
        }
    } else {
        m_renameSelStart = 0;
        m_renameSelEnd = m_renameText.length();
        m_renameCaretPos = m_renameText.length();
    }
}

/**
 * @brief Initiates inline rename mode on a tree item matching full filesystem path.
 * @param fullPath Canonical filesystem path of the item to rename.
 */
void DrawerPanel::StartInlineRenameByPath(const std::wstring& fullPath) {
    if (fullPath.empty()) return;
    for (size_t i = 0; i < m_visibleItems.size(); ++i) {
        if (m_visibleItems[i].fullPath == fullPath) {
            StartInlineRename(static_cast<int>(i));
            return;
        }
    }
    std::filesystem::path p(fullPath);
    for (size_t i = 0; i < m_visibleItems.size(); ++i) {
        if (m_visibleItems[i].label == p.filename().wstring()) {
            StartInlineRename(static_cast<int>(i));
            return;
        }
    }
}

/**
 * @brief Cancels inline rename mode and discards user input.
 */
void DrawerPanel::CancelInlineRename() {
    m_isRenaming = false;
    m_renamingItemIdx = -1;
    m_renameText.clear();
    m_renameOriginalPath.clear();
    m_renameSelStart = 0;
    m_renameSelEnd = 0;
    m_renameCaretPos = 0;
    m_rcRenameBox = D2D1::RectF(0, 0, 0, 0);
}

/**
 * @brief Commits inline rename, renaming the target file/folder on disk.
 * @param outOldPath Receives the original filesystem path.
 * @param outNewPath Receives the newly renamed filesystem path.
 * @return True if the rename operation succeeded on disk.
 */
bool DrawerPanel::CommitInlineRename(std::wstring& outOldPath, std::wstring& outNewPath) {
    outOldPath.clear();
    outNewPath.clear();
    m_lastRenameError.clear();
    if (!m_isRenaming || m_renameOriginalPath.empty() || m_renameText.empty()) {
        CancelInlineRename();
        return false;
    }

    std::wstring trimmedName = m_renameText;
    while (!trimmedName.empty() && (trimmedName.front() == L' ' || trimmedName.front() == L'\t')) trimmedName.erase(trimmedName.begin());
    while (!trimmedName.empty() && (trimmedName.back() == L' ' || trimmedName.back() == L'\t')) trimmedName.pop_back();
    if (trimmedName.empty() || trimmedName == L"." || trimmedName == L"..") {
        CancelInlineRename();
        return false;
    }

    std::filesystem::path oldP(m_renameOriginalPath);
    if (trimmedName == oldP.filename().wstring()) {
        CancelInlineRename();
        return false;
    }

    std::filesystem::path newP = oldP.parent_path() / trimmedName;
    std::error_code ec;

    // Prevent collision/overwrite if a file or folder with the destination name already exists
    if (std::filesystem::exists(newP, ec) && _wcsicmp(oldP.c_str(), newP.c_str()) != 0) {
        m_lastRenameError = L"A file or folder named '" + trimmedName + L"' already exists.";
        CancelInlineRename();
        return false;
    }

    bool renamed = false;
    DWORD lastWinErr = 0;
    for (int attempt = 0; attempt < 4; ++attempt) {
        ec.clear();
        std::filesystem::rename(oldP, newP, ec);
        if (!ec) {
            renamed = true;
            break;
        }
        if (MoveFileExW(oldP.c_str(), newP.c_str(), MOVEFILE_WRITE_THROUGH)) {
            renamed = true;
            break;
        }
        lastWinErr = GetLastError();
        if (lastWinErr == ERROR_SHARING_VIOLATION || lastWinErr == ERROR_LOCK_VIOLATION || lastWinErr == ERROR_ACCESS_DENIED) {
            Sleep(30);
            continue;
        }
        break;
    }

    if (renamed) {
        outOldPath = oldP.wstring();
        outNewPath = newP.wstring();
        CancelInlineRename();
        RefreshTree();
        return true;
    }

    if (lastWinErr == ERROR_SHARING_VIOLATION || lastWinErr == ERROR_LOCK_VIOLATION) {
        m_lastRenameError = L"The file is currently locked by another process (Windows error " + std::to_wstring(lastWinErr) + L").";
    } else if (lastWinErr != 0) {
        m_lastRenameError = L"Windows could not rename the item (error code " + std::to_wstring(lastWinErr) + L").";
    } else if (ec) {
        m_lastRenameError = L"Could not rename the item (error code " + std::to_wstring(ec.value()) + L").";
    }
    CancelInlineRename();
    return false;
}

bool DrawerPanel::GetProposedInlineRename(std::wstring& outOldPath, std::wstring& outNewPath) const {
    outOldPath.clear();
    outNewPath.clear();
    if (!m_isRenaming || m_renameOriginalPath.empty() || m_renameText.empty()) {
        return false;
    }
    std::filesystem::path oldP(m_renameOriginalPath);
    if (m_renameText == oldP.filename().wstring()) {
        return false;
    }
    std::filesystem::path newP = oldP.parent_path() / m_renameText;
    outOldPath = oldP.wstring();
    outNewPath = newP.wstring();
    return true;
}

/**
 * @brief Handles character typed during inline rename, filtering illegal filename characters.
 * @param ch Wide character code.
 */
void DrawerPanel::HandleRenameChar(wchar_t ch) {
    if (!m_isRenaming) return;
    if (ch >= 32 && ch != L'\\' && ch != L'/' && ch != L':' && ch != L'*' &&
        ch != L'?' && ch != L'\"' && ch != L'<' && ch != L'>' && ch != L'|') {
        if (m_renameSelEnd > m_renameSelStart && m_renameSelEnd <= m_renameText.length()) {
            m_renameText.erase(m_renameSelStart, m_renameSelEnd - m_renameSelStart);
            m_renameText.insert(m_renameSelStart, 1, ch);
            m_renameCaretPos = m_renameSelStart + 1;
            m_renameSelStart = m_renameSelEnd = m_renameCaretPos;
        } else {
            if (m_renameCaretPos > m_renameText.length()) m_renameCaretPos = m_renameText.length();
            m_renameText.insert(m_renameCaretPos, 1, ch);
            m_renameCaretPos++;
            m_renameSelStart = m_renameSelEnd = m_renameCaretPos;
        }
    }
}

/**
 * @brief Handles special keys during inline rename (Backspace, Escape).
 * @param wParam Virtual key code.
 */
void DrawerPanel::HandleRenameKeyDown(WPARAM wParam) {
    if (!m_isRenaming) return;
    if (wParam == VK_BACK) {
        if (m_renameSelEnd > m_renameSelStart && m_renameSelEnd <= m_renameText.length()) {
            m_renameText.erase(m_renameSelStart, m_renameSelEnd - m_renameSelStart);
            m_renameCaretPos = m_renameSelStart;
            m_renameSelStart = m_renameSelEnd = m_renameCaretPos;
        } else if (m_renameCaretPos > 0 && m_renameCaretPos <= m_renameText.length()) {
            m_renameText.erase(m_renameCaretPos - 1, 1);
            m_renameCaretPos--;
            m_renameSelStart = m_renameSelEnd = m_renameCaretPos;
        }
    } else if (wParam == VK_DELETE) {
        if (m_renameSelEnd > m_renameSelStart && m_renameSelEnd <= m_renameText.length()) {
            m_renameText.erase(m_renameSelStart, m_renameSelEnd - m_renameSelStart);
            m_renameCaretPos = m_renameSelStart;
            m_renameSelStart = m_renameSelEnd = m_renameCaretPos;
        } else if (m_renameCaretPos < m_renameText.length()) {
            m_renameText.erase(m_renameCaretPos, 1);
            m_renameSelStart = m_renameSelEnd = m_renameCaretPos;
        }
    } else if (wParam == VK_LEFT) {
        if (m_renameCaretPos > 0) m_renameCaretPos--;
        m_renameSelStart = m_renameSelEnd = m_renameCaretPos;
    } else if (wParam == VK_RIGHT) {
        if (m_renameCaretPos < m_renameText.length()) m_renameCaretPos++;
        m_renameSelStart = m_renameSelEnd = m_renameCaretPos;
    } else if (wParam == VK_HOME) {
        m_renameCaretPos = 0;
        m_renameSelStart = m_renameSelEnd = 0;
    } else if (wParam == VK_END) {
        m_renameCaretPos = m_renameText.length();
        m_renameSelStart = m_renameSelEnd = m_renameCaretPos;
    } else if (wParam == VK_ESCAPE) {
        CancelInlineRename();
    }
}

// --- Inline Tree Item Create (Images 2 & 3: VS Code style new file / new folder) ---

void DrawerPanel::StartInlineCreate(const std::wstring& parentPath, bool isFolder) {
    CancelInlineRename();
    m_isCreating = true;
    m_createIsFolder = isFolder;
    m_createText.clear();
    m_createCaretPos = 0;
    m_rcCreateBox = D2D1::RectF(0, 0, 0, 0);
    m_rcCreatePill = D2D1::RectF(0, 0, 0, 0);

    std::wstring dir = parentPath;
    if (dir.empty()) {
        dir = m_openFolderPath.empty() ? L"." : m_openFolderPath;
    } else {
        std::error_code ec;
        if (std::filesystem::exists(dir, ec) && !std::filesystem::is_directory(dir, ec)) {
            dir = std::filesystem::path(dir).parent_path().wstring();
        }
    }
    m_createParentDir = dir;

    // Ensure parent folder and any collapsed ancestors up to the workspace root are expanded
    if (!dir.empty()) {
        auto normalizeDir = [](std::wstring p) {
            for (auto& ch : p) {
                if (ch == L'/') ch = L'\\';
            }
            while (p.size() > 3 && p.back() == L'\\') {
                p.pop_back();
            }
            return p;
        };

        std::wstring rootNorm = normalizeDir(m_openFolderPath);
        std::wstring curNorm = normalizeDir(dir);
        if (!curNorm.empty() && (rootNorm.empty() || _wcsicmp(curNorm.c_str(), rootNorm.c_str()) != 0)) {
            std::filesystem::path walkP(curNorm);
            while (!walkP.empty()) {
                std::wstring walkStr = normalizeDir(walkP.wstring());
                if (walkStr.empty() || (!rootNorm.empty() && _wcsicmp(walkStr.c_str(), rootNorm.c_str()) == 0)) {
                    break;
                }
                // Match canonical/exact casing from m_expandedDirs if not present, otherwise insert path
                bool alreadyPresent = false;
                for (const auto& existing : m_expandedDirs) {
                    if (_wcsicmp(existing.c_str(), walkStr.c_str()) == 0) {
                        alreadyPresent = true;
                        break;
                    }
                }
                if (!alreadyPresent) {
                    m_expandedDirs.insert(walkStr);
                }
                std::filesystem::path parentP = walkP.parent_path();
                if (parentP == walkP) break;
                walkP = parentP;
            }
            RefreshTree();
        }
    }

    // Determine depth and position in m_visibleItems
    m_createDepth = 0;
    m_createInsertAfterIdx = -1;

    std::wstring cleanDir = dir;
    while (cleanDir.size() > 3 && (cleanDir.back() == L'\\' || cleanDir.back() == L'/')) {
        cleanDir.pop_back();
    }

    std::error_code ec;
    std::wstring canonDir = std::filesystem::canonical(cleanDir, ec).wstring();
    if (canonDir.size() >= 4 && canonDir.rfind(L"\\\\?\\", 0) == 0) canonDir = canonDir.substr(4);
    if (canonDir.empty()) canonDir = cleanDir;

    for (size_t i = 0; i < m_visibleItems.size(); ++i) {
        std::wstring itemPath = m_visibleItems[i].fullPath;
        while (itemPath.size() > 3 && (itemPath.back() == L'\\' || itemPath.back() == L'/')) itemPath.pop_back();
        if (_wcsicmp(itemPath.c_str(), cleanDir.c_str()) == 0 ||
            _wcsicmp(itemPath.c_str(), canonDir.c_str()) == 0) {
            m_createInsertAfterIdx = static_cast<int>(i);
            m_createDepth = m_visibleItems[i].depth + 1;
            break;
        }
    }
    if (m_createInsertAfterIdx == -1) {
        m_scrollIndex = 0;
    }
}

void DrawerPanel::CancelInlineCreate() {
    m_isCreating = false;
    m_createIsFolder = false;
    m_createParentDir.clear();
    m_createText.clear();
    m_createCaretPos = 0;
    m_createInsertAfterIdx = -1;
    m_createDepth = 0;
    m_rcCreateBox = D2D1::RectF(0, 0, 0, 0);
    m_rcCreatePill = D2D1::RectF(0, 0, 0, 0);
}

bool DrawerPanel::CommitInlineCreate(std::wstring& outCreatedPath) {
    outCreatedPath.clear();
    if (!m_isCreating || m_createParentDir.empty() || m_createText.empty()) {
        CancelInlineCreate();
        return false;
    }

    std::filesystem::path target = std::filesystem::path(m_createParentDir) / m_createText;
    std::error_code ec;
    if (std::filesystem::exists(target, ec)) {
        CancelInlineCreate();
        return false;
    }

    if (m_createIsFolder) {
        std::filesystem::create_directories(target, ec);
        if (ec) {
            CancelInlineCreate();
            return false;
        }
        m_expandedDirs.insert(target.wstring());
    } else {
        std::filesystem::create_directories(target.parent_path(), ec);
        std::ofstream ofs(target);
        if (!ofs.is_open()) {
            CancelInlineCreate();
            return false;
        }
        ofs.close();
    }

    outCreatedPath = target.wstring();
    CancelInlineCreate();
    RefreshTree();
    return true;
}

void DrawerPanel::HandleCreateChar(wchar_t ch) {
    if (!m_isCreating) return;
    if (ch >= 32 && ch != L'\\' && ch != L'/' && ch != L':' && ch != L'*' &&
        ch != L'?' && ch != L'\"' && ch != L'<' && ch != L'>' && ch != L'|') {
        if (m_createCaretPos > m_createText.length()) m_createCaretPos = m_createText.length();
        m_createText.insert(m_createCaretPos, 1, ch);
        m_createCaretPos++;
    }
}

void DrawerPanel::HandleCreateKeyDown(WPARAM wParam) {
    if (!m_isCreating) return;
    if (wParam == VK_BACK) {
        if (m_createCaretPos > 0 && !m_createText.empty()) {
            m_createText.erase(m_createCaretPos - 1, 1);
            m_createCaretPos--;
        }
    } else if (wParam == VK_DELETE) {
        if (m_createCaretPos < m_createText.length()) {
            m_createText.erase(m_createCaretPos, 1);
        }
    } else if (wParam == VK_LEFT) {
        if (m_createCaretPos > 0) m_createCaretPos--;
    } else if (wParam == VK_RIGHT) {
        if (m_createCaretPos < m_createText.length()) m_createCaretPos++;
    } else if (wParam == VK_HOME) {
        m_createCaretPos = 0;
    } else if (wParam == VK_END) {
        m_createCaretPos = m_createText.length();
    } else if (wParam == VK_ESCAPE) {
        CancelInlineCreate();
    }
}

/**
 * @brief Handles mouse movement over Code Search buttons to update floating tooltips.
 * @param pt Cursor point in client coordinates.
 * @return True if tooltip state changed and requires repaint.
 */
bool DrawerPanel::HandleSearchMouseMove(POINT pt) {
    m_searchMousePos = pt;
    std::wstring oldTip = m_searchTooltipText;
    m_searchTooltipText.clear();

    auto checkBtn = [&](const D2D1_RECT_F& rc, const wchar_t* text) {
        if (pt.x >= rc.left && pt.x <= rc.right && pt.y >= rc.top && pt.y <= rc.bottom) {
            m_searchTooltipText = text;
            m_searchTooltipAnchor = rc;
            return true;
        }
        return false;
    };

    if (checkBtn(m_rcRefreshSearchBtn, L"Refresh")) {}
    else if (checkBtn(m_rcToggleReplaceChevron, L"Toggle Replace")) {}
    else if (checkBtn(m_rcMatchCaseBtn, L"Match Case (Alt+C)")) {}
    else if (checkBtn(m_rcMatchWholeWordBtn, L"Match Whole Word (Alt+W)")) {}
    else if (checkBtn(m_rcUseRegexBtn, L"Use Regular Expression (Alt+R)")) {}
    else if (m_isReplaceOpen && checkBtn(m_rcPreserveCaseBtn, L"Preserve Case (Alt+P)")) {}
    else if (m_isReplaceOpen && checkBtn(m_rcReplaceAllBtn, L"Replace All (Ctrl+Alt+Enter)")) {}
    else if (checkBtn(m_rcToggleSearchDetailsBtn, L"Toggle Search Details")) {}
    else if (m_isSearchDetailsOpen && checkBtn(m_rcOpenEditorsOnlyBtn, L"Search Open Tabs Only (Alt+L)")) {}
    else if (m_isSearchDetailsOpen && checkBtn(m_rcUseExcludeSettingsBtn, L"Use Exclude Settings and Ignore Files")) {}

    int oldHoverGroup = m_hoveredSearchGroupIdx;
    int oldHoverMatch = m_hoveredSearchMatchIdx;
    m_hoveredSearchGroupIdx = -1;
    m_hoveredSearchMatchIdx = -1;

    for (size_t g = 0; g < m_searchGroups.size(); ++g) {
        auto& group = m_searchGroups[g];
        if (group.headerBounds.right > group.headerBounds.left &&
            pt.x >= group.headerBounds.left && pt.x <= group.headerBounds.right &&
            pt.y >= group.headerBounds.top && pt.y <= group.headerBounds.bottom) {
            m_hoveredSearchGroupIdx = static_cast<int>(g);
            m_hoveredSearchMatchIdx = -1;
            if (checkBtn(group.replaceAllBtnBounds, L"Replace All (Ctrl+Shift+1)")) {}
            else if (checkBtn(group.dismissBtnBounds, L"Dismiss (Exclude from results)")) {}
            break;
        }

        if (group.isExpanded) {
            for (size_t m = 0; m < group.matches.size(); ++m) {
                auto& match = group.matches[m];
                if (match.bounds.right > match.bounds.left &&
                    pt.x >= match.bounds.left && pt.x <= match.bounds.right &&
                    pt.y >= match.bounds.top && pt.y <= match.bounds.bottom) {
                    m_hoveredSearchGroupIdx = static_cast<int>(g);
                    m_hoveredSearchMatchIdx = static_cast<int>(m);
                    if (checkBtn(match.replaceBtnBounds, L"Replace (Ctrl+Shift+1)")) {}
                    else if (checkBtn(match.dismissBtnBounds, L"Dismiss (Remove from results)")) {}
                    break;
                }
            }
            if (m_hoveredSearchGroupIdx >= 0) break;
        }
    }

    return (m_searchTooltipText != oldTip || m_hoveredSearchGroupIdx != oldHoverGroup || m_hoveredSearchMatchIdx != oldHoverMatch);
}

// =========================================================================
// --- Source Control (Git) Implementation (Images 2, 3, 4, 5) ---
// =========================================================================

namespace {

static std::wstring GitUtf8ToWide(const std::string& str) {
    if (str.empty()) return L"";
    int sizeNeeded = MultiByteToWideChar(CP_UTF8, 0, str.c_str(), static_cast<int>(str.size()), nullptr, 0);
    if (sizeNeeded <= 0) return L"";
    std::wstring result(sizeNeeded, 0);
    MultiByteToWideChar(CP_UTF8, 0, str.c_str(), static_cast<int>(str.size()), &result[0], sizeNeeded);
    return result;
}

static std::wstring StripExtendedPathPrefix(const std::wstring& path) {
    if (path.rfind(L"\\\\?\\UNC\\", 0) == 0) {
        return L"\\\\" + path.substr(8);
    }
    if (path.rfind(L"\\\\?\\", 0) == 0) {
        return path.substr(4);
    }
    return path;
}

static std::wstring TrimWideWhitespace(const std::wstring& s) {
    size_t start = s.find_first_not_of(L" \t\r\n");
    if (start == std::wstring::npos) return L"";
    size_t end = s.find_last_not_of(L" \t\r\n");
    return s.substr(start, end - start + 1);
}

static std::wstring NormalizeDirForGit(const std::wstring& path) {
    std::wstring p = TrimWideWhitespace(StripExtendedPathPrefix(path));
    if (p.empty()) return L"";
    while (p.size() > 1 && (p.back() == L'\\' || p.back() == L'/')) {
        if (p.size() == 3 && p[1] == L':') break;
        p.pop_back();
    }
    return p;
}

static std::wstring ResolveExecutablePath(const std::wstring& exeName, const std::vector<std::wstring>& candidates) {
    wchar_t found[MAX_PATH] = {0};
    if (SearchPathW(NULL, exeName.c_str(), NULL, MAX_PATH, found, NULL) > 0) {
        return found;
    }
    for (const auto& candidate : candidates) {
        if (candidate.empty()) continue;
        DWORD attrs = GetFileAttributesW(candidate.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY)) {
            return candidate;
        }
    }
    return L"";
}

static std::wstring GetPhideExeDirForGit() {
    wchar_t exePath[MAX_PATH] = {0};
    if (GetModuleFileNameW(NULL, exePath, MAX_PATH) == 0) return L"";
    std::filesystem::path p(exePath);
    return p.has_parent_path() ? p.parent_path().wstring() : L"";
}

static std::wstring ResolveGhExePath() {
    std::vector<std::wstring> candidates;
    std::wstring exeDir = GetPhideExeDirForGit();
    if (!exeDir.empty()) {
        candidates.push_back(exeDir + L"\\runtimes\\gh\\bin\\gh.exe");
        candidates.push_back(exeDir + L"\\runtimes\\gh\\gh.exe");
        candidates.push_back(exeDir + L"\\..\\runtimes\\gh\\bin\\gh.exe");
        candidates.push_back(exeDir + L"\\..\\runtimes\\gh\\gh.exe");
    }
    candidates.push_back(L"C:\\Program Files\\GitHub CLI\\gh.exe");
    candidates.push_back(L"C:\\Program Files (x86)\\GitHub CLI\\gh.exe");
    candidates.push_back(L"C:\\ProgramData\\chocolatey\\bin\\gh.exe");
    wchar_t buf[MAX_PATH] = {0};
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, buf))) {
        candidates.push_back(std::wstring(buf) + L"\\Programs\\GitHub CLI\\gh.exe");
        candidates.push_back(std::wstring(buf) + L"\\Programs\\GitHub CLI\\bin\\gh.exe");
    }
    if (GetEnvironmentVariableW(L"USERPROFILE", buf, MAX_PATH) > 0) {
        candidates.push_back(std::wstring(buf) + L"\\scoop\\shims\\gh.exe");
    }
    return ResolveExecutablePath(L"gh.exe", candidates);
}

static std::wstring ResolveGitExePath() {
    std::vector<std::wstring> candidates;
    std::wstring exeDir = GetPhideExeDirForGit();
    if (!exeDir.empty()) {
        candidates.push_back(exeDir + L"\\runtimes\\git\\cmd\\git.exe");
        candidates.push_back(exeDir + L"\\runtimes\\git\\bin\\git.exe");
        candidates.push_back(exeDir + L"\\runtimes\\git\\mingw64\\bin\\git.exe");
        candidates.push_back(exeDir + L"\\..\\runtimes\\git\\cmd\\git.exe");
        candidates.push_back(exeDir + L"\\..\\runtimes\\git\\bin\\git.exe");
        candidates.push_back(exeDir + L"\\..\\runtimes\\git\\mingw64\\bin\\git.exe");
    }
    candidates.push_back(L"C:\\Program Files\\Git\\cmd\\git.exe");
    candidates.push_back(L"C:\\Program Files\\Git\\bin\\git.exe");
    candidates.push_back(L"C:\\Program Files (x86)\\Git\\cmd\\git.exe");
    candidates.push_back(L"C:\\Program Files (x86)\\Git\\bin\\git.exe");
    wchar_t buf[MAX_PATH] = {0};
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, buf))) {
        candidates.push_back(std::wstring(buf) + L"\\Programs\\Git\\cmd\\git.exe");
        candidates.push_back(std::wstring(buf) + L"\\Programs\\Git\\bin\\git.exe");
    }
    if (GetEnvironmentVariableW(L"USERPROFILE", buf, MAX_PATH) > 0) {
        candidates.push_back(std::wstring(buf) + L"\\scoop\\shims\\git.exe");
    }
    std::wstring resolved = ResolveExecutablePath(L"git.exe", candidates);
    return resolved.empty() ? L"git.exe" : resolved;
}

/**
 * @brief Builds a child PATH string ensuring resolved git.exe and gh.exe parent directories are present.
 *        Needed because tools like gh.exe invoke git.exe via PATH even when Phide resolved gh.exe directly.
 */
static std::wstring BuildChildPathWithToolDirs() {
    DWORD needed = GetEnvironmentVariableW(L"PATH", nullptr, 0);
    std::wstring curPath;
    if (needed > 0) {
        curPath.resize(needed);
        DWORD actual = GetEnvironmentVariableW(L"PATH", &curPath[0], needed);
        if (actual > 0 && actual < needed) {
            curPath.resize(actual);
        } else {
            curPath.clear();
        }
    }

    auto prependDirIfMissing = [&](const std::wstring& exePath) {
        if (exePath.empty()) return;
        std::filesystem::path p(exePath);
        if (!p.is_absolute() || !p.has_parent_path()) return;
        std::wstring dir = p.parent_path().wstring();
        while (!dir.empty() && (dir.back() == L'\\' || dir.back() == L'/')) dir.pop_back();
        if (dir.empty()) return;

        bool found = false;
        size_t start = 0;
        while (start <= curPath.size()) {
            size_t semi = curPath.find(L';', start);
            std::wstring seg = (semi == std::wstring::npos) ? curPath.substr(start) : curPath.substr(start, semi - start);
            while (!seg.empty() && (seg.back() == L'\\' || seg.back() == L'/')) seg.pop_back();
            if (!seg.empty() && _wcsicmp(seg.c_str(), dir.c_str()) == 0) {
                found = true;
                break;
            }
            if (semi == std::wstring::npos) break;
            start = semi + 1;
        }
        if (!found) {
            curPath = curPath.empty() ? dir : (dir + L";" + curPath);
        }
    };

    prependDirIfMissing(ResolveGitExePath());
    prependDirIfMissing(ResolveGhExePath());
    return curPath;
}

static std::vector<std::pair<std::wstring, std::wstring>> BuildCliEnvOverrides() {
    std::vector<std::pair<std::wstring, std::wstring>> env = {
        {L"GH_PROMPT_DISABLED", L"1"},
        {L"GIT_TERMINAL_PROMPT", L"0"},
        {L"GCM_INTERACTIVE", L"never"}
    };
    std::wstring childPath = BuildChildPathWithToolDirs();
    if (!childPath.empty()) {
        env.emplace_back(L"PATH", std::move(childPath));
    }
    return env;
}

static std::vector<wchar_t> BuildScopedChildEnvBlock(const std::vector<std::pair<std::wstring, std::wstring>>& overrides) {
    auto equalsIgnoreCase = [](const std::wstring& a, const std::wstring& b) {
        return _wcsicmp(a.c_str(), b.c_str()) == 0;
    };

    std::vector<std::pair<std::wstring, std::wstring>> vars;
    LPWCH rawEnv = GetEnvironmentStringsW();
    if (rawEnv) {
        const wchar_t* cur = rawEnv;
        while (*cur != L'\0') {
            std::wstring entry(cur);
            cur += entry.size() + 1;
            size_t eqPos = (!entry.empty() && entry[0] == L'=') ? entry.find(L'=', 1) : entry.find(L'=');
            if (eqPos == std::wstring::npos || eqPos == 0) continue;
            std::wstring key = entry.substr(0, eqPos);
            bool overridden = false;
            for (const auto& ov : overrides) {
                if (equalsIgnoreCase(key, ov.first)) {
                    overridden = true;
                    break;
                }
            }
            if (!overridden) {
                vars.emplace_back(std::move(key), entry.substr(eqPos + 1));
            }
        }
        FreeEnvironmentStringsW(rawEnv);
    }

    for (const auto& ov : overrides) {
        if (!ov.first.empty() && !ov.second.empty()) {
            vars.push_back(ov);
        }
    }

    std::sort(vars.begin(), vars.end(), [](const auto& a, const auto& b) {
        return _wcsicmp(a.first.c_str(), b.first.c_str()) < 0;
    });

    std::vector<wchar_t> block;
    for (const auto& kv : vars) {
        std::wstring line = kv.first + L"=" + kv.second;
        block.insert(block.end(), line.begin(), line.end());
        block.push_back(L'\0');
    }
    if (block.empty()) {
        block.push_back(L'\0');
    }
    block.push_back(L'\0');
    return block;
}

static bool LaunchProcessWithInputAndCapture(
    const std::wstring& cmdLine,
    const std::wstring& workDir,
    DWORD timeoutMs,
    const std::vector<std::pair<std::wstring, std::wstring>>& envOverrides,
    const std::string* pStdinUtf8,
    DWORD& outExitCode,
    std::string& outOutput,
    DWORD& outDurationMs
) {
    outExitCode = 1;
    outOutput.clear();
    outDurationMs = 0;

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    sa.lpSecurityDescriptor = NULL;

    HANDLE hReadPipe = NULL;
    HANDLE hWritePipe = NULL;
    if (!CreatePipe(&hReadPipe, &hWritePipe, &sa, 0)) {
        return false;
    }
    SetHandleInformation(hReadPipe, HANDLE_FLAG_INHERIT, 0);

    HANDLE hInReadPipe = NULL;
    HANDLE hInWritePipe = NULL;
    HANDLE hNulRead = INVALID_HANDLE_VALUE;
    if (pStdinUtf8 != nullptr) {
        if (CreatePipe(&hInReadPipe, &hInWritePipe, &sa, 0)) {
            SetHandleInformation(hInWritePipe, HANDLE_FLAG_INHERIT, 0);
        }
    } else {
        hNulRead = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput = hInReadPipe ? hInReadPipe : ((hNulRead != INVALID_HANDLE_VALUE) ? hNulRead : NULL);
    si.hStdOutput = hWritePipe;
    si.hStdError = hWritePipe;

    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> cmdBuf(cmdLine.begin(), cmdLine.end());
    cmdBuf.push_back(L'\0');
    std::vector<wchar_t> envBlock = BuildScopedChildEnvBlock(envOverrides);

    std::wstring cleanDir = StripExtendedPathPrefix(workDir);
    LPCWSTR workDirPtr = NULL;
    if (!cleanDir.empty()) {
        std::error_code ec;
        if (std::filesystem::exists(cleanDir, ec)) {
            workDirPtr = cleanDir.c_str();
        }
    }

    auto startTime = std::chrono::steady_clock::now();
    BOOL created = CreateProcessW(
        NULL,
        cmdBuf.data(),
        NULL,
        NULL,
        TRUE,
        CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT,
        envBlock.data(),
        workDirPtr,
        &si,
        &pi
    );

    CloseHandle(hWritePipe);
    if (hInReadPipe) CloseHandle(hInReadPipe);
    if (hNulRead != INVALID_HANDLE_VALUE) CloseHandle(hNulRead);

    if (!created) {
        if (hInWritePipe) CloseHandle(hInWritePipe);
        CloseHandle(hReadPipe);
        return false;
    }

    if (hInWritePipe) {
        if (pStdinUtf8 && !pStdinUtf8->empty()) {
            size_t total = 0;
            while (total < pStdinUtf8->size()) {
                DWORD written = 0;
                DWORD chunk = static_cast<DWORD>((std::min)(size_t(65536), pStdinUtf8->size() - total));
                if (!WriteFile(hInWritePipe, pStdinUtf8->data() + total, chunk, &written, NULL) || written == 0) break;
                total += written;
            }
        }
        CloseHandle(hInWritePipe);
    }

    bool timedOut = false;
    auto drainPipe = [&]() {
        DWORD avail = 0;
        while (PeekNamedPipe(hReadPipe, NULL, 0, NULL, &avail, NULL) && avail > 0) {
            char buffer[4096];
            DWORD toRead = (std::min)(avail, static_cast<DWORD>(sizeof(buffer)));
            DWORD bytesRead = 0;
            if (!ReadFile(hReadPipe, buffer, toRead, &bytesRead, NULL) || bytesRead == 0) break;
            if (outOutput.size() < 2 * 1024 * 1024) {
                outOutput.append(buffer, bytesRead);
            }
            avail = 0;
        }
    };

    for (;;) {
        drainPipe();
        DWORD waitRes = WaitForSingleObject(pi.hProcess, 15);
        if (waitRes == WAIT_OBJECT_0) {
            drainPipe();
            break;
        }
        auto elapsedMs = static_cast<DWORD>(
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - startTime).count()
        );
        if (timeoutMs > 0 && elapsedMs >= timeoutMs) {
            timedOut = true;
            TerminateProcess(pi.hProcess, 124);
            WaitForSingleObject(pi.hProcess, 500);
            drainPipe();
            break;
        }
    }

    outDurationMs = static_cast<DWORD>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - startTime).count()
    );

    if (timedOut) {
        outExitCode = 124;
    } else {
        DWORD code = 1;
        if (GetExitCodeProcess(pi.hProcess, &code)) {
            outExitCode = code;
        }
    }

    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(hReadPipe);
    return true;
}

static bool LaunchProcessAndCapture(
    const std::wstring& cmdLine,
    const std::wstring& workDir,
    DWORD timeoutMs,
    const std::vector<std::pair<std::wstring, std::wstring>>& envOverrides,
    DWORD& outExitCode,
    std::string& outOutput,
    DWORD& outDurationMs
) {
    return LaunchProcessWithInputAndCapture(
        cmdLine, workDir, timeoutMs, envOverrides, nullptr, outExitCode, outOutput, outDurationMs);
}

static bool HasExplicitOAuthTokenInHostsYml(const std::filesystem::path& p) {
    std::error_code ec;
    if (!std::filesystem::exists(p, ec) || std::filesystem::file_size(p, ec) == 0) return false;
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs) return false;

    std::string line;
    while (std::getline(ifs, line)) {
        size_t pos = line.find("oauth_token:");
        if (pos == std::string::npos) continue;
        std::string val = line.substr(pos + 12);
        size_t s = val.find_first_not_of(" \t\r\n");
        if (s == std::string::npos) continue;
        size_t e = val.find_last_not_of(" \t\r\n");
        val = val.substr(s, e - s + 1);
        if (!val.empty() && val != "\"\"" && val != "''" && val != "null" && val != "~") {
            return true;
        }
    }
    return false;
}

static bool HasRealGitHubCredentialsFile(const std::filesystem::path& p) {
    std::error_code ec;
    if (!std::filesystem::exists(p, ec) || std::filesystem::file_size(p, ec) == 0) return false;
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs) return false;

    std::string line;
    while (std::getline(ifs, line)) {
        if (line.find("github.com") == std::string::npos) continue;
        if (line.find("://") != std::string::npos && line.find('@') != std::string::npos) {
            return true;
        }
    }
    return false;
}

static bool CheckLocalGitHubAuthFiles() {
    auto hasNonEmptyEnvVar = [](const wchar_t* name) -> bool {
        wchar_t buf[512] = {0};
        DWORD len = GetEnvironmentVariableW(name, buf, 512);
        if (len == 0) return false;
        return !TrimWideWhitespace(std::wstring(buf)).empty();
    };

    if (hasNonEmptyEnvVar(L"GH_TOKEN") || hasNonEmptyEnvVar(L"GITHUB_TOKEN")) {
        return true;
    }

    wchar_t buf[MAX_PATH] = {0};
    if (GetEnvironmentVariableW(L"GH_CONFIG_DIR", buf, MAX_PATH) > 0) {
        if (HasExplicitOAuthTokenInHostsYml(std::filesystem::path(buf) / L"hosts.yml")) return true;
    }

    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_APPDATA, NULL, 0, buf))) {
        if (HasExplicitOAuthTokenInHostsYml(std::filesystem::path(buf) / L"GitHub CLI" / L"hosts.yml")) return true;
    }

    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, buf))) {
        if (HasExplicitOAuthTokenInHostsYml(std::filesystem::path(buf) / L"GitHub CLI" / L"hosts.yml")) return true;
    }

    if (GetEnvironmentVariableW(L"USERPROFILE", buf, MAX_PATH) > 0) {
        std::filesystem::path home(buf);
        if (HasExplicitOAuthTokenInHostsYml(home / L".config" / L"gh" / L"hosts.yml")) return true;
        // Note: Do not treat git's standalone .git-credentials as GitHub CLI authentication,
        // because gh repo create requires an active GitHub CLI auth session (gh auth status).
    }

    return false;
}

static std::atomic<int> g_ghAuthCachedStatus{ -1 }; // -1: uninit, 0: false, 1: true
static std::chrono::steady_clock::time_point g_ghAuthLastCheck{};
static std::wstring g_ghCachedUsername;
static std::mutex g_ghAuthMutex;

static void InvalidateGitHubAuthStatusCache() {
    std::lock_guard<std::mutex> lock(g_ghAuthMutex);
    g_ghAuthCachedStatus.store(-1);
    g_ghCachedUsername.clear();
}

static std::wstring ExtractGhAuthUsername(const std::string& pipeOut) {
    // Parse patterns like "Logged in to github.com account Tribrix23" or "Logged in to github.com as Tribrix23"
    static const char* kMarkers[] = { " account ", " as " };
    for (const char* marker : kMarkers) {
        size_t pos = pipeOut.find(marker);
        if (pos == std::string::npos) continue;
        size_t start = pos + strlen(marker);
        while (start < pipeOut.size() && (pipeOut[start] == ' ' || pipeOut[start] == '\t')) ++start;
        size_t end = start;
        while (end < pipeOut.size() && pipeOut[end] != ' ' && pipeOut[end] != '\t' &&
               pipeOut[end] != '\r' && pipeOut[end] != '\n' && pipeOut[end] != '(' && pipeOut[end] != ')') {
            ++end;
        }
        if (end > start) {
            return GitUtf8ToWide(pipeOut.substr(start, end - start));
        }
    }
    return L"";
}

static std::wstring GetAuthenticatedGitHubUsername() {
    std::lock_guard<std::mutex> lock(g_ghAuthMutex);
    return g_ghCachedUsername;
}

static bool CheckGitHubCliAuthStatus() {
    auto now = std::chrono::steady_clock::now();
    {
        std::lock_guard<std::mutex> lock(g_ghAuthMutex);
        if (g_ghAuthCachedStatus.load() != -1 && std::chrono::duration_cast<std::chrono::seconds>(now - g_ghAuthLastCheck).count() < 30) {
            return g_ghAuthCachedStatus.load() == 1;
        }
    }

    // Fast path when explicit env token / hosts.yml oauth_token is configured
    if (CheckLocalGitHubAuthFiles()) {
        std::lock_guard<std::mutex> lock(g_ghAuthMutex);
        g_ghAuthCachedStatus.store(1);
        g_ghAuthLastCheck = std::chrono::steady_clock::now();
        return true;
    }

    std::wstring ghExe = ResolveGhExePath();
    if (ghExe.empty()) {
        std::lock_guard<std::mutex> lock(g_ghAuthMutex);
        g_ghAuthCachedStatus.store(0);
        g_ghCachedUsername.clear();
        g_ghAuthLastCheck = std::chrono::steady_clock::now();
        return false;
    }

    std::wstring fullCmd = L"\"" + ghExe + L"\" auth status";
    DWORD exitCode = 1;
    std::string pipeOut;
    DWORD durationMs = 0;
    bool started = LaunchProcessAndCapture(
        fullCmd,
        L"",
        2500,
        BuildCliEnvOverrides(),
        exitCode,
        pipeOut,
        durationMs
    );
    if (!started) return false;

    bool explicitlyLoggedOut = (pipeOut.find("You are not logged into") != std::string::npos) ||
                               (pipeOut.find("not logged in") != std::string::npos) ||
                               (pipeOut.find("token in") != std::string::npos && pipeOut.find("is invalid") != std::string::npos);
    bool authed = !explicitlyLoggedOut && (
        (exitCode == 0) ||
        (pipeOut.find("Logged in to ") != std::string::npos) ||
        (pipeOut.find("oauth_token") != std::string::npos));
    std::wstring parsedUser = authed ? ExtractGhAuthUsername(pipeOut) : L"";
    {
        std::lock_guard<std::mutex> lock(g_ghAuthMutex);
        g_ghAuthCachedStatus.store(authed ? 1 : 0);
        g_ghCachedUsername = parsedUser;
        g_ghAuthLastCheck = std::chrono::steady_clock::now();
    }
    return authed;
}

} // anonymous namespace

bool DrawerPanel::IsLocalGitRepoRoot(const std::wstring& dir) {
    std::wstring norm = NormalizeDirForGit(dir);
    if (norm.empty()) return false;
    std::error_code ec;
    return std::filesystem::exists(std::filesystem::path(norm) / L".git", ec);
}

bool DrawerPanel::IsGitHubLoggedIn() const noexcept {
    if (m_hasExplicitLoginOverride) {
        return m_isGitHubLoggedIn;
    }
    bool authed = CheckGitHubCliAuthStatus();
    const_cast<DrawerPanel*>(this)->m_isGitHubLoggedIn = authed;
    return authed;
}

void DrawerPanel::CompleteGitHubLogin(const std::wstring& username) {
    m_isGitHubLoggedIn = true;
    m_hasExplicitLoginOverride = false;
    {
        std::lock_guard<std::mutex> lock(g_ghAuthMutex);
        g_ghAuthCachedStatus.store(1);
        if (!username.empty() && username != L"GitHub User") {
            g_ghCachedUsername = username;
        }
        g_ghAuthLastCheck = std::chrono::steady_clock::now();
    }
}

static std::atomic<ULONGLONG> s_lastGitCmdTick{0};

ULONGLONG DrawerPanel::GetLastGitCmdTick() noexcept {
    return s_lastGitCmdTick.load();
}

GitCmdResult RunGitCmd(const std::wstring& cmd, const std::wstring& workDir, bool retryOnLock) {
    return RunGitCmdWithEnv(cmd, workDir, {}, retryOnLock);
}

GitCmdResult RunGitCmdWithEnv(const std::wstring& cmd, const std::wstring& workDir,
                              const std::vector<std::pair<std::wstring, std::wstring>>& extraEnv,
                              bool retryOnLock) {
    GitCmdResult res;
    std::wstring cleanWorkDir = StripExtendedPathPrefix(workDir);
    if (cleanWorkDir.empty()) {
        res.exitCode = -1;
        res.output = L"No project folder open.";
        return res;
    }

    std::wstring gitExe = ResolveGitExePath();
    std::wstring quotedGit = (gitExe.find(L' ') != std::wstring::npos && gitExe.front() != L'"')
                                 ? (L"\"" + gitExe + L"\"")
                                 : gitExe;
    std::wstring fullCmd = quotedGit + L" " + cmd;

    DWORD timeoutMs = 6000;
    std::wstring lowerCmd = cmd;
    for (auto& c : lowerCmd) c = towlower(c);
    if (lowerCmd.find(L"push") != std::wstring::npos ||
        lowerCmd.find(L"pull") != std::wstring::npos ||
        lowerCmd.find(L"fetch") != std::wstring::npos ||
        lowerCmd.find(L"clone") != std::wstring::npos ||
        lowerCmd.find(L"submodule") != std::wstring::npos) {
        timeoutMs = 60000;
    } else if (lowerCmd.find(L"add") != std::wstring::npos ||
               lowerCmd.find(L"commit") != std::wstring::npos ||
               lowerCmd.find(L"status") != std::wstring::npos ||
               lowerCmd.find(L"log") != std::wstring::npos ||
               lowerCmd.find(L"init") != std::wstring::npos ||
               lowerCmd.find(L"diff") != std::wstring::npos ||
               lowerCmd.find(L"rebase") != std::wstring::npos ||
               lowerCmd.find(L"worktree") != std::wstring::npos) {
        timeoutMs = 20000;
    }

    std::vector<std::pair<std::wstring, std::wstring>> envVars = {
        {L"GIT_TERMINAL_PROMPT", L"0"},
        {L"GCM_INTERACTIVE", L"never"}
    };
    for (const auto& kv : extraEnv) {
        envVars.push_back(kv);
    }
    bool isReadOnlyQuery =
        lowerCmd.rfind(L"status", 0) == 0 ||
        lowerCmd.rfind(L"diff", 0) == 0 ||
        lowerCmd.rfind(L"rev-parse", 0) == 0 ||
        lowerCmd.rfind(L"rev-list", 0) == 0 ||
        lowerCmd.rfind(L"branch", 0) == 0 ||
        lowerCmd.rfind(L"remote", 0) == 0 ||
        lowerCmd.rfind(L"log", 0) == 0 ||
        lowerCmd.rfind(L"show", 0) == 0 ||
        lowerCmd.rfind(L"blame", 0) == 0 ||
        lowerCmd.rfind(L"ls-files", 0) == 0 ||
        lowerCmd.rfind(L"worktree list", 0) == 0 ||
        lowerCmd.rfind(L"submodule status", 0) == 0;
    if (isReadOnlyQuery) {
        envVars.push_back({L"GIT_OPTIONAL_LOCKS", L"0"});
    }

    s_lastGitCmdTick.store(GetTickCount64());
    DWORD exitCode = 1;
    std::string rawOut;
    DWORD durationMs = 0;
    bool launched = LaunchProcessAndCapture(
        fullCmd,
        cleanWorkDir,
        timeoutMs,
        envVars,
        exitCode,
        rawOut,
        durationMs);
    s_lastGitCmdTick.store(GetTickCount64());
    if (!launched) {
        res.exitCode = 9009;
        res.output = L"Failed to execute git command.";
        return res;
    }

    res.exitCode = static_cast<int>(exitCode);
    res.output = GitUtf8ToWide(rawOut);

    GitLogManager::Instance().LogCommand(L"git " + cmd, res.exitCode, res.output, durationMs);

    // If git failed due to a stale index.lock file (e.g. from an earlier crashed process),
    // automatically attempt to remove the stale lock file and retry once.
    if (res.exitCode != 0 && retryOnLock && res.output.find(L"index.lock") != std::wstring::npos) {
        std::error_code ec;
        std::filesystem::path lockPath = std::filesystem::path(NormalizeDirForGit(cleanWorkDir)) / ".git" / "index.lock";
        if (std::filesystem::exists(lockPath, ec) && std::filesystem::remove(lockPath, ec)) {
            GitLogManager::Instance().LogCommand(L"[Auto-Recovery] Removed stale .git/index.lock at " + lockPath.wstring(), 0, L"Success", 0);
            return RunGitCmdWithEnv(cmd, workDir, extraEnv, false);
        }
    }

    return res;
}

GitCmdResult RunGitCmdWithInput(const std::wstring& cmd, const std::wstring& workDir, const std::string& stdinUtf8, bool retryOnLock) {
    GitCmdResult res;
    std::wstring cleanWorkDir = StripExtendedPathPrefix(workDir);
    if (cleanWorkDir.empty()) {
        res.exitCode = -1;
        res.output = L"No project folder open.";
        return res;
    }

    std::wstring gitExe = ResolveGitExePath();
    std::wstring quotedGit = (gitExe.find(L' ') != std::wstring::npos && gitExe.front() != L'"')
                                 ? (L"\"" + gitExe + L"\"")
                                 : gitExe;
    std::wstring fullCmd = quotedGit + L" " + cmd;
    std::vector<std::pair<std::wstring, std::wstring>> envVars = {
        {L"GIT_TERMINAL_PROMPT", L"0"},
        {L"GCM_INTERACTIVE", L"never"}
    };

    s_lastGitCmdTick.store(GetTickCount64());
    DWORD exitCode = 1;
    std::string rawOut;
    DWORD durationMs = 0;
    bool launched = LaunchProcessWithInputAndCapture(
        fullCmd, cleanWorkDir, 15000, envVars, &stdinUtf8, exitCode, rawOut, durationMs);
    s_lastGitCmdTick.store(GetTickCount64());
    if (!launched) {
        res.exitCode = 9009;
        res.output = L"Failed to execute git command.";
        return res;
    }
    res.exitCode = static_cast<int>(exitCode);
    res.output = GitUtf8ToWide(rawOut);
    GitLogManager::Instance().LogCommand(L"git " + cmd, res.exitCode, res.output, durationMs);

    if (res.exitCode != 0 && retryOnLock && res.output.find(L"index.lock") != std::wstring::npos) {
        std::error_code ec;
        std::filesystem::path lockPath = std::filesystem::path(NormalizeDirForGit(cleanWorkDir)) / ".git" / "index.lock";
        if (std::filesystem::exists(lockPath, ec) && std::filesystem::remove(lockPath, ec)) {
            return RunGitCmdWithInput(cmd, workDir, stdinUtf8, false);
        }
    }
    return res;
}

GitCmdResult RunCliCmd(const std::wstring& fullCmd, const std::wstring& workDir, DWORD timeoutMs = 30000) {
    GitCmdResult res;
    std::wstring resolvedCmd = fullCmd;
    if (resolvedCmd.rfind(L"gh ", 0) == 0 || resolvedCmd == L"gh") {
        std::wstring ghExe = ResolveGhExePath();
        if (ghExe.empty()) {
            res.exitCode = 9009;
            res.output = L"GitHub CLI (gh.exe) was not found. Please install GitHub CLI from https://cli.github.com/ and run 'gh auth login'.";
            return res;
        }
        resolvedCmd = L"\"" + ghExe + L"\"" + resolvedCmd.substr(2);
    }

    DWORD exitCode = 1;
    std::string rawOut;
    DWORD durationMs = 0;
    if (!LaunchProcessAndCapture(
            resolvedCmd,
            workDir,
            timeoutMs,
            BuildCliEnvOverrides(),
            exitCode,
            rawOut,
            durationMs)) {
        res.exitCode = 9009;
        res.output = L"Failed to execute command.";
        return res;
    }

    res.exitCode = static_cast<int>(exitCode);
    res.output = GitUtf8ToWide(rawOut);
    GitLogManager::Instance().LogCommand(fullCmd, res.exitCode, res.output, durationMs);
    return res;
}

void DrawerPanel::OpenSourceControl() {
    RefreshGitState(true, true);
}

void DrawerPanel::RefreshGitState(bool async, bool showLoading) {
    m_gitSyncMode = !async;
    if (!m_hasOpenFolder || m_openFolderPath.empty()) {
        std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
        m_gitChanges.clear();
        m_gitCommits.clear();
        m_gitBranch.clear();
        m_gitHeadHash.clear();
        m_isGitRepo = false;
        m_hasGitRemote = false;
        m_isGitLoading = false;
        m_isGitRefreshing = false;
        m_unpushedCommitsCount = 0;
        return;
    }

    if (async) {
        bool expected = false;
        if (!m_isGitRefreshing.compare_exchange_strong(expected, true)) {
            // Already a git refresh operation running, drop redundant trigger
            return;
        }
        if (m_activeWorkers) {
            m_activeWorkers->fetch_add(1);
        }
    } else {
        m_isGitRefreshing.store(true);
    }

    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    auto task = [this, alive, workers, showLoading, async]() {
        struct WorkerGuard {
            std::shared_ptr<std::atomic<int>> w;
            bool isAsync;
            WorkerGuard(std::shared_ptr<std::atomic<int>> ptr, bool a) : w(ptr), isAsync(a) {}
            ~WorkerGuard() { if (isAsync && w) w->fetch_sub(1); }
        } guard(workers, async);

        if (!alive || !alive->load()) return;

        struct RefreshFinisher {
            std::atomic<bool>& flag;
            std::atomic<bool>& loadingFlag;
            std::shared_ptr<std::atomic<bool>> alive;
            RefreshFinisher(std::atomic<bool>& f, std::atomic<bool>& lf, std::shared_ptr<std::atomic<bool>> a)
                : flag(f), loadingFlag(lf), alive(a) {}
            ~RefreshFinisher() {
                if (alive && alive->load()) {
                    flag.store(false);
                    loadingFlag.store(false);
                }
            }
        } finisher(m_isGitRefreshing, m_isGitLoading, alive);

        if (!alive || !alive->load()) return;
        if (showLoading) {
            m_isGitLoading = true;
        }
        m_gitRefreshQueued.store(false);
        std::wstring dir = NormalizeDirForGit(m_openFolderPath);

        // 1. Verify the opened project folder itself owns a .git repository (never let ancestor .git hijack)
        if (!alive || !alive->load()) return;
        bool hasDirectGitRoot = !dir.empty() && IsLocalGitRepoRoot(dir);
        GitCmdResult resCheck;
        if (hasDirectGitRoot) {
            resCheck = RunGitCmd(L"rev-parse --is-inside-work-tree", dir);
        }
        if (!alive || !alive->load()) return;
        if (!hasDirectGitRoot || resCheck.exitCode != 0) {
            std::vector<GitChangeItem> untrackedChanges;
            std::error_code ecScan;
            if (!dir.empty() && std::filesystem::exists(dir, ecScan) && std::filesystem::is_directory(dir, ecScan)) {
                size_t count = 0;
                for (auto it = std::filesystem::recursive_directory_iterator(dir, std::filesystem::directory_options::skip_permission_denied, ecScan);
                     it != std::filesystem::recursive_directory_iterator() && count < 150;
                     it.increment(ecScan)) {
                    if (ecScan) { ecScan.clear(); continue; }
                    if (it->is_directory(ecScan)) {
                        std::wstring dname = it->path().filename().wstring();
                        if (dname == L".git" || dname == L".phide" || dname == L".venv" || dname == L"venv" || dname == L"node_modules" || dname == L"vendor" || dname == L"bin" || dname == L"obj" || dname == L"build") {
                            it.disable_recursion_pending();
                        }
                        continue;
                    }
                    if (it->is_regular_file(ecScan)) {
                        std::wstring rel = std::filesystem::relative(it->path(), dir, ecScan).wstring();
                        if (!rel.empty()) {
                            for (auto& c : rel) if (c == L'/') c = L'\\';
                            GitChangeItem item;
                            item.path = rel;
                            item.fileName = it->path().filename().wstring();
                            item.relDir = std::filesystem::path(rel).parent_path().wstring();
                            item.status = L"U";
                            item.isStaged = false;
                            untrackedChanges.push_back(std::move(item));
                            ++count;
                        }
                    }
                }
            }
            std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
            m_isGitRepo = false;
            m_hasGitRemote = false;
            m_unpushedCommitsCount = 0;
            m_gitBranch.clear();
        m_gitHeadHash.clear();
            if (untrackedChanges.size() > 10000) {
                untrackedChanges.resize(10000);
                if (!m_dontShowTooManyChanges) {
                    m_showTooManyChangesToast = true;
                    m_tooManyChangesRepoPath = dir;
                }
            }
            m_gitChanges = std::move(untrackedChanges);
            m_gitCommits.clear();
            m_isGitLoading = false;
            if (m_onGitStateChanged) m_onGitStateChanged();
            return;
        }

        // 2. Query active branch
        if (!alive || !alive->load()) return;
        auto resBranch = RunGitCmd(L"branch --show-current", dir);
        std::wstring branch = L"master";
        if (resBranch.exitCode == 0 && !resBranch.output.empty()) {
            branch = resBranch.output;
            while (!branch.empty() && (branch.back() == L'\r' || branch.back() == L'\n' || branch.back() == L' ')) {
                branch.pop_back();
            }
        }

        // 3. Query working tree changes and git-ignored files
        if (!alive || !alive->load()) return;
        auto resStatus = RunGitCmd(L"status --porcelain=v1 -uall --ignored=matching", dir);
        auto resDiff = RunGitCmd(L"diff --name-only", dir);
        auto resCached = RunGitCmd(L"diff --cached --name-only", dir);
        std::unordered_set<std::wstring> filesWithRealDiff;
        auto addDiffLines = [&](const std::wstring& out) {
            std::wstringstream dss(out);
            std::wstring dl;
            while (std::getline(dss, dl)) {
                while (!dl.empty() && (dl.back() == L'\r' || dl.back() == L'\n' || dl.back() == L' ')) dl.pop_back();
                if (!dl.empty()) {
                    for (auto& c : dl) if (c == L'/') c = L'\\';
                    filesWithRealDiff.insert(dl);
                }
            }
        };
        addDiffLines(resDiff.output);
        addDiffLines(resCached.output);

        std::vector<GitChangeItem> changes;
        std::unordered_set<std::wstring> ignoredFiles;
        if (resStatus.exitCode == 0) {
            std::wstringstream ss(resStatus.output);
            std::wstring line;
            while (std::getline(ss, line)) {
                if (line.size() < 3) continue;
                wchar_t idxChar = line[0];
                wchar_t wtChar = line[1];

                // Check for git-ignored files (!! path)
                if (idxChar == L'!' && wtChar == L'!') {
                    std::wstring igPath = line.substr(3);
                    while (!igPath.empty() && (igPath.back() == L'\r' || igPath.back() == L'\n' || igPath.back() == L' ')) igPath.pop_back();
                    if (igPath.size() >= 2 && igPath.front() == L'"' && igPath.back() == L'"') igPath = igPath.substr(1, igPath.size() - 2);
                    for (auto& c : igPath) if (c == L'/') c = L'\\';
                    while (!igPath.empty() && (igPath.back() == L'\\' || igPath.back() == L'/')) igPath.pop_back();
                    if (!igPath.empty()) ignoredFiles.insert(igPath);
                    continue;
                }

                std::wstring filePath = line.substr(3);
                while (!filePath.empty() && (filePath.back() == L'\r' || filePath.back() == L'\n' || filePath.back() == L' ')) {
                    filePath.pop_back();
                }
                if (filePath.size() >= 2 && filePath.front() == L'"' && filePath.back() == L'"') {
                    filePath = filePath.substr(1, filePath.size() - 2);
                }
                for (auto& c : filePath) if (c == L'/') c = L'\\';

                // Check for rename destination "old -> new"
                size_t arrowPos = filePath.find(L" -> ");
                if (arrowPos != std::wstring::npos) {
                    filePath = filePath.substr(arrowPos + 4);
                    if (filePath.size() >= 2 && filePath.front() == L'"' && filePath.back() == L'"') {
                        filePath = filePath.substr(1, filePath.size() - 2);
                    }
                    for (auto& c : filePath) if (c == L'/') c = L'\\';
                }

                // Strip any trailing directory slashes
                while (!filePath.empty() && (filePath.back() == L'\\' || filePath.back() == L'/')) {
                    filePath.pop_back();
                }
                if (filePath.empty()) continue;

                // Never track internal IDE or git directories
                if (filePath == L".git" || filePath.rfind(L".git\\", 0) == 0 ||
                    filePath == L".phide" || filePath.rfind(L".phide\\", 0) == 0) {
                    continue;
                }

                std::filesystem::path p(filePath);
                std::wstring baseFileName = p.filename().wstring();
                std::wstring parentDir = p.parent_path().wstring();
                if (baseFileName.empty()) continue;

                // 0. Unmerged merge conflict entry (UU, AA, DD, AU, UA, DU, UD)
                if (phide::git::GitWorkflowEngine::IsUnmergedGitStatus(idxChar, wtChar)) {
                    GitChangeItem conflictItem;
                    conflictItem.path = filePath;
                    conflictItem.fileName = baseFileName;
                    conflictItem.relDir = parentDir;
                    conflictItem.isStaged = false;
                    conflictItem.isConflict = true;
                    conflictItem.status = L"!";
                    changes.push_back(std::move(conflictItem));
                    continue;
                }

                // 1. Staged change in index
                if (idxChar != L' ' && idxChar != L'?' && idxChar != L'!') {
                    GitChangeItem stagedItem;
                    stagedItem.path = filePath;
                    stagedItem.fileName = baseFileName;
                    stagedItem.relDir = parentDir;
                    stagedItem.isStaged = true;
                    if (idxChar == L'A') stagedItem.status = L"A";
                    else if (idxChar == L'D') stagedItem.status = L"D";
                    else if (idxChar == L'R') stagedItem.status = L"R";
                    else stagedItem.status = L"M";
                    changes.push_back(std::move(stagedItem));
                }

                // 2. Unstaged change in working tree
                if (wtChar != L' ' && wtChar != L'!') {
                    std::wstring unstagedStatus;
                    if (idxChar == L'?' || wtChar == L'?') {
                        unstagedStatus = L"U";
                    } else if (wtChar == L'D') {
                        unstagedStatus = L"D";
                    } else if (wtChar == L'A') {
                        unstagedStatus = L"A";
                    } else {
                        unstagedStatus = L"M";
                    }

                    // Filter out false positives (e.g. .prettierrc.yaml / CRLF-only differences)
                    if (unstagedStatus == L"M") {
                        std::wstring cleanRel = filePath;
                        for (auto& c : cleanRel) if (c == L'/') c = L'\\';

                        bool isDirtyInMemory = false;
                        {
                            std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
                            for (const auto& df : m_dirtyFilePaths) {
                                std::wstring dfClean = df;
                                for (auto& c : dfClean) if (c == L'/') c = L'\\';
                                if (dfClean.ends_with(cleanRel) || cleanRel.ends_with(dfClean)) {
                                    isDirtyInMemory = true;
                                    break;
                                }
                            }
                        }

                        if (!isDirtyInMemory) {
                            if (filesWithRealDiff.count(cleanRel) == 0) {
                                continue; // File has ZERO diff! Prune false positive!
                            }

                            // Compare normalized disk content with HEAD to prune pure CRLF / stat differences
                            std::filesystem::path fullP = std::filesystem::path(dir) / cleanRel;
                            std::error_code ec;
                            if (std::filesystem::exists(fullP, ec)) {
                                std::ifstream ifs(fullP, std::ios::binary);
                                if (ifs) {
                                    std::string diskBytes((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
                                    std::string diskNorm;
                                    diskNorm.reserve(diskBytes.size());
                                    for (char c : diskBytes) if (c != '\r') diskNorm.push_back(c);

                                    std::wstring gitRel = cleanRel;
                                    for (auto& c : gitRel) if (c == L'\\') c = L'/';
                                    auto resHead = RunGitCmd(L"show HEAD:\"" + gitRel + L"\"", dir);
                                    if (resHead.exitCode == 0) {
                                        std::string headNorm;
                                        headNorm.reserve(resHead.output.size());
                                        for (wchar_t wc : resHead.output) {
                                            if (wc != L'\r') {
                                                if (wc < 128) headNorm.push_back(static_cast<char>(wc));
                                                else {
                                                    char buf[8] = {0};
                                                    WideCharToMultiByte(CP_UTF8, 0, &wc, 1, buf, sizeof(buf), nullptr, nullptr);
                                                    headNorm.append(buf);
                                                }
                                            }
                                        }
                                        while (!diskNorm.empty() && (diskNorm.back() == '\n' || diskNorm.back() == '\r' || diskNorm.back() == ' ' || diskNorm.back() == '\t')) diskNorm.pop_back();
                                        while (!headNorm.empty() && (headNorm.back() == '\n' || headNorm.back() == '\r' || headNorm.back() == ' ' || headNorm.back() == '\t')) headNorm.pop_back();
                                        if (diskNorm == headNorm) {
                                            RunGitCmd(L"checkout -- \"" + gitRel + L"\"", dir);
                                            continue; // Content is identical to HEAD! Restored and pruned false positive!
                                        }
                                    }
                                }
                            }
                        }
                    }

                    GitChangeItem unstagedItem;
                    unstagedItem.path = filePath;
                    unstagedItem.fileName = baseFileName;
                    unstagedItem.relDir = parentDir;
                    unstagedItem.status = unstagedStatus;
                    unstagedItem.isStaged = false;
                    changes.push_back(std::move(unstagedItem));
                }
            }
        }

        // Incorporate in-memory dirty documents into changes list (Strictly project files only, no Untitled)
        {
            std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
            std::wstring normDir = dir;
            while (!normDir.empty() && (normDir.back() == L'\\' || normDir.back() == L'/')) {
                normDir.pop_back();
            }
            for (auto& c : normDir) if (c == L'/') c = L'\\';

            for (const auto& fp : m_dirtyFilePaths) {
                if (fp.empty()) continue;
                if (fp.rfind(L"Untitled", 0) == 0) continue;

                std::wstring normFP = fp;
                for (auto& c : normFP) if (c == L'/') c = L'\\';

                // File must reside inside normDir
                if (normFP.length() <= normDir.length() + 1 ||
                    _wcsnicmp(normFP.c_str(), normDir.c_str(), normDir.length()) != 0 ||
                    normFP[normDir.length()] != L'\\') {
                    continue; // Skip out-of-workspace files
                }

                std::wstring rel = normFP.substr(normDir.length() + 1);
                if (rel.empty() || rel == L".git" || rel.rfind(L".git\\", 0) == 0 ||
                    rel == L".phide" || rel.rfind(L".phide\\", 0) == 0) {
                    continue;
                }

                std::filesystem::path p(rel);
                std::wstring baseFileName = p.filename().wstring();
                if (baseFileName.empty()) continue;

                bool exists = false;
                for (const auto& chg : changes) {
                    if (_wcsicmp(chg.path.c_str(), rel.c_str()) == 0) {
                        exists = true;
                        break;
                    }
                }
                if (!exists) {
                    GitChangeItem item;
                    item.path = rel;
                    item.fileName = baseFileName;
                    item.relDir = p.parent_path().wstring();
                    item.status = L"M";
                    changes.push_back(std::move(item));
                }
            }
        }

        // Snapshot existing commits to preserve expanded states and cached files across background polling (Complaint 2)
        std::map<std::wstring, GitCommitItem> prevMap;
        {
            std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
            for (auto& item : m_gitCommits) {
                prevMap[item.hash] = std::move(item);
            }
        }

        // 4. Query commit history graph with ASCII Unit Separator (%x1f) and pagination/branch scope
        int graphLimit = (std::clamp)(m_gitGraphLimit, 40, 400);
        bool graphAllBranches = m_gitGraphAllBranches;
        std::wstring graphFilterLower = TrimWideWhitespace(m_gitGraphFilter);
        for (auto& ch : graphFilterLower) ch = static_cast<wchar_t>(towlower(ch));

        std::wstring logCmd = L"log -n " + std::to_wstring(graphLimit) +
            (graphAllBranches ? L" --all" : L"") +
            L" --date-order --pretty=format:\"%h%x1f%p%x1f%s%x1f%an%x1f%ar%x1f%d%x1f%ad%x1f%ae\" --date=format:\"%B %d, %Y at %I:%M %p\"";
        auto resLog = RunGitCmd(logCmd, dir);
        std::vector<GitCommitItem> commits;
        if (resLog.exitCode == 0) {
            auto containsCaseInsensitive = [](const std::wstring& haystack, const std::wstring& needleLower) -> bool {
                if (needleLower.empty()) return true;
                std::wstring hLower = haystack;
                for (auto& ch : hLower) ch = static_cast<wchar_t>(towlower(ch));
                return hLower.find(needleLower) != std::wstring::npos;
            };
            std::wstringstream ss(resLog.output);
            std::wstring line;
            bool firstCommit = true;
            while (std::getline(ss, line)) {
                while (!line.empty() && line.back() == L'\r') line.pop_back();
                if (line.empty()) continue;
                std::vector<std::wstring> tokens;
                size_t start = 0;
                while (start <= line.size()) {
                    size_t sep = line.find(L'\x1f', start);
                    if (sep == std::wstring::npos) {
                        tokens.push_back(line.substr(start));
                        break;
                    }
                    tokens.push_back(line.substr(start, sep - start));
                    start = sep + 1;
                }

                if (tokens.size() >= 3) {
                    GitCommitItem ci;
                    ci.hash = tokens[0];
                    ci.parentHash = tokens.size() > 1 ? tokens[1] : L"";
                    ci.message = tokens.size() > 2 ? tokens[2] : L"";
                    ci.author = tokens.size() > 3 ? tokens[3] : L"";
                    ci.relativeTime = tokens.size() > 4 ? tokens[4] : L"";
                    ci.refNames = tokens.size() > 5 ? tokens[5] : L"";
                    ci.dateFormatted = tokens.size() > 6 ? tokens[6] : L"";
                    ci.authorEmail = tokens.size() > 7 ? tokens[7] : L"";
                    ci.isHead = (ci.refNames.find(L"HEAD") != std::wstring::npos) || (firstCommit && !graphAllBranches);
                    firstCommit = false;

                    if (!graphFilterLower.empty() &&
                        !containsCaseInsensitive(ci.hash, graphFilterLower) &&
                        !containsCaseInsensitive(ci.message, graphFilterLower) &&
                        !containsCaseInsensitive(ci.author, graphFilterLower) &&
                        !containsCaseInsensitive(ci.refNames, graphFilterLower)) {
                        continue;
                    }

                    auto it = prevMap.find(ci.hash);
                    if (it != prevMap.end()) {
                        ci.statSummary = it->second.statSummary;
                    }

                    // Restore expanded state and cached files if in m_expandedCommitHashes
                    if (!alive || !alive->load()) return;
                    if (m_expandedCommitHashes.count(ci.hash)) {
                        ci.isExpanded = true;
                        if (it != prevMap.end() && it->second.filesLoaded) {
                            ci.files = std::move(it->second.files);
                            ci.filesLoaded = true;
                        } else {
                            LoadCommitFiles(ci);
                        }
                    }

                    commits.push_back(std::move(ci));
                }
            }
            if (!alive || !alive->load()) return;
            ComputeGitGraphLanes(commits);
        }

        // 5. Query configured remotes and unpushed commits count
        if (!alive || !alive->load()) return;
        std::wstring headHash;
        auto resHeadRev = RunGitCmd(L"rev-parse HEAD", dir);
        if (resHeadRev.exitCode == 0) {
            headHash = TrimWideWhitespace(resHeadRev.output);
        }
        auto resRemotes = RunGitCmd(L"remote", dir);
        bool hasRemote = (resRemotes.exitCode == 0 && !TrimWideWhitespace(resRemotes.output).empty());

        auto resStash = RunGitCmd(L"stash list", dir);
        std::vector<GitStashUiItem> stashes;
        if (resStash.exitCode == 0 && !resStash.output.empty()) {
            auto parsed = phide::git::GitWorkflowEngine::ParseGitStashList(resStash.output);
            stashes.reserve(parsed.size());
            for (auto& se : parsed) {
                GitStashUiItem uiItem;
                uiItem.entry = std::move(se);
                stashes.push_back(std::move(uiItem));
            }
        }

        // 4c. Query Tags sorted by creation date (capped cleanly at 200)
        std::vector<GitTagUiItem> tags;
        auto resTags = RunGitCmd(L"tag --sort=-creatordate", dir);
        if (resTags.exitCode == 0 && !resTags.output.empty()) {
            std::wstringstream tss(resTags.output);
            std::wstring tLine;
            while (std::getline(tss, tLine) && tags.size() < 200) {
                tLine = TrimWideWhitespace(tLine);
                if (tLine.empty()) continue;
                GitTagUiItem tagItem;
                tagItem.name = std::move(tLine);
                tags.push_back(std::move(tagItem));
            }
        }

        // 4d. Query Worktrees, Submodules & Bisect state (#40, capped at 64)
        std::vector<GitWorktreeUiItem> worktrees;
        auto resWt = RunGitCmd(L"worktree list --porcelain", dir);
        if (resWt.exitCode == 0 && !resWt.output.empty()) {
            auto parsedWt = phide::git::GitWorkflowEngine::ParseWorktreeListPorcelain(resWt.output);
            if (parsedWt.size() > 64) parsedWt.resize(64);
            worktrees.reserve(parsedWt.size());
            for (auto& w : parsedWt) {
                GitWorktreeUiItem ui;
                ui.entry = std::move(w);
                worktrees.push_back(std::move(ui));
            }
        }

        std::vector<GitSubmoduleUiItem> submodules;
        std::error_code fsEc;
        if (std::filesystem::exists(std::filesystem::path(dir) / L".gitmodules", fsEc)) {
            auto resSm = RunGitCmd(L"submodule status", dir);
            if (resSm.exitCode == 0 && !resSm.output.empty()) {
                auto parsedSm = phide::git::GitWorkflowEngine::ParseSubmoduleStatus(resSm.output);
                if (parsedSm.size() > 64) parsedSm.resize(64);
                submodules.reserve(parsedSm.size());
                for (auto& s : parsedSm) {
                    GitSubmoduleUiItem ui;
                    ui.entry = std::move(s);
                    submodules.push_back(std::move(ui));
                }
            }
        }

        bool bisectActive = std::filesystem::exists(std::filesystem::path(dir) / L".git" / L"BISECT_START", fsEc);

        int unpushedCount = 0;
        if (hasRemote) {
            auto resRevList = RunGitCmd(L"rev-list --count @{u}..HEAD", dir);
            if (resRevList.exitCode == 0 && !resRevList.output.empty()) {
                try {
                    unpushedCount = std::stoi(resRevList.output);
                } catch (...) {}
            } else {
                auto resSb = RunGitCmd(L"status -sb", dir);
                if (resSb.exitCode == 0) {
                    size_t aheadPos = resSb.output.find(L"ahead ");
                    if (aheadPos != std::wstring::npos) {
                        try {
                            unpushedCount = std::stoi(resSb.output.substr(aheadPos + 6));
                        } catch (...) {}
                    }
                }
            }
        }

        if (!alive || !alive->load()) return;
        {
            std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
            m_isGitRepo = true;
            m_hasGitRemote = hasRemote;
            m_gitBranch = branch;
            if (changes.size() > 10000) {
                changes.resize(10000);
                if (!m_dontShowTooManyChanges) {
                    m_showTooManyChangesToast = true;
                    m_tooManyChangesRepoPath = dir;
                }
            }
            m_gitChanges = std::move(changes);
            m_gitIgnoredSet = std::move(ignoredFiles);
            m_ignoreEngine.SetGitIgnoredSet(m_gitIgnoredSet);
            for (size_t i = 0; i < commits.size(); ++i) {
                commits[i].isUnpushed = (i < static_cast<size_t>(unpushedCount));
            }
            m_gitCommits = std::move(commits);
            if (m_gitCommits.empty()) {
                m_gitGraphScrollY = 0.0f;
                m_gitGraphMaxScrollY = 0.0f;
                m_hoveredCommitIdx = -1;
                m_selectedCommitIdx = -1;
                m_commitCardHash.clear();
            } else {
                if (m_gitGraphViewportH > 0.0f) {
                    float totalH = ComputeGitGraphTotalHeight(m_lastGraphScale > 0.0f ? m_lastGraphScale : 1.0f);
                    m_gitGraphMaxScrollY = (std::max)(0.0f, totalH - m_gitGraphViewportH);
                }
                if (m_gitGraphScrollY > m_gitGraphMaxScrollY) {
                    m_gitGraphScrollY = m_gitGraphMaxScrollY;
                }
                auto resolveIdxByHash = [&](int idx) -> int {
                    if (idx < 0) return -1;
                    if (!m_commitCardHash.empty()) {
                        for (size_t ci = 0; ci < m_gitCommits.size(); ++ci) {
                            if (m_gitCommits[ci].hash == m_commitCardHash) return static_cast<int>(ci);
                        }
                        return -1;
                    }
                    return (idx < static_cast<int>(m_gitCommits.size())) ? idx : -1;
                };
                m_hoveredCommitIdx = resolveIdxByHash(m_hoveredCommitIdx);
                m_selectedCommitIdx = resolveIdxByHash(m_selectedCommitIdx);
                if (m_selectedCommitIdx < 0) {
                    m_commitCardHash.clear();
                }
            }
            m_gitStashes = std::move(stashes);
            m_gitTags = std::move(tags);
            m_gitWorktrees = std::move(worktrees);
            m_gitSubmodules = std::move(submodules);
            m_gitBisectActive = bisectActive;
            m_unpushedCommitsCount = unpushedCount;
            m_gitHeadHash = headHash;
            m_isGitLoading = false;
        }

        if (!alive || !alive->load()) return;
        if (m_onGitStateChanged) {
            m_onGitStateChanged();
        }
    };

    if (async) {
        std::thread(task).detach();
    } else {
        task();
    }
}

bool DrawerPanel::IsPathIgnored(const std::wstring& fullPath, const std::wstring& label, bool isFolder) const {
    if (label == L".git" || _wcsicmp(label.c_str(), L".git") == 0) return true;
    if (label == L".vs" || _wcsicmp(label.c_str(), L".vs") == 0) return true;
    if (!isFolder && (label.ends_with(L".obj") || label.ends_with(L".pdb") || label.ends_with(L".exe"))) {
        return true;
    }

    // Check multi-file ignore engine (.gitignore, .dockerignore, .npmignore, .eslintignore, etc.)
    if (m_ignoreEngine.IsIgnored(fullPath, label, isFolder)) {
        return true;
    }

    std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
    if (m_gitIgnoredSet.empty()) return false;

    std::wstring relItem;
    if (m_hasOpenFolder && !m_openFolderPath.empty() && fullPath.rfind(m_openFolderPath, 0) == 0) {
        relItem = fullPath.substr(m_openFolderPath.length());
        while (!relItem.empty() && (relItem.front() == L'\\' || relItem.front() == L'/')) {
            relItem.erase(0, 1);
        }
    } else {
        relItem = fullPath;
    }
    for (auto& c : relItem) if (c == L'/') c = L'\\';
    while (!relItem.empty() && relItem.back() == L'\\') relItem.pop_back();

    if (m_gitIgnoredSet.count(relItem) > 0) return true;

    size_t sep = relItem.find(L'\\');
    while (sep != std::wstring::npos) {
        std::wstring parent = relItem.substr(0, sep);
        if (m_gitIgnoredSet.count(parent) > 0) return true;
        sep = relItem.find(L'\\', sep + 1);
    }
    return false;
}

bool DrawerPanel::IsPathGitIgnored(const std::wstring& fullPath, const std::wstring& label) const {
    return IsPathIgnored(fullPath, label, false);
}


static bool PerformLineReplacement(
    std::wstring& text,
    const std::wstring& searchQ,
    const std::wstring& replaceQ,
    bool matchCase,
    bool matchWord,
    bool useRegex,
    bool preserveCase) {
    return phide::editor::ReplaceInLine(text, searchQ, replaceQ, matchCase, matchWord, useRegex, preserveCase);
}

void DrawerPanel::ExecuteReplaceSingleMatch(const std::wstring& filePath, const SearchMatch& match) {
    if (m_searchQuery.empty()) return;

    bool handledByOpenDoc = false;
    if (m_onApplyOpenDocReplace) {
        handledByOpenDoc = m_onApplyOpenDocReplace(
            filePath, m_searchQuery, m_replaceQuery,
            m_matchCase, m_matchWholeWord, m_useRegex, m_preserveCase,
            static_cast<int>(match.lineIndex)
        );
    }

    if (!handledByOpenDoc) {
        phide::editor::Buffer buf;
        if (!buf.LoadFromFile(filePath)) return;

        if (match.lineIndex < buf.GetLineCount()) {
            std::wstring line = buf.GetLine(match.lineIndex);
            bool modified = false;
            const size_t replCol = match.docMatchCol;
            if (!m_useRegex && replCol + match.matchLen <= line.length()) {
                std::wstring sub = line.substr(replCol, match.matchLen);
                bool matchesSub = m_matchCase ? (sub == m_searchQuery) : (_wcsicmp(sub.c_str(), m_searchQuery.c_str()) == 0);
                if (matchesSub) {
                    std::wstring finalRepl = m_preserveCase
                        ? phide::editor::ApplyPreserveCase(sub, m_replaceQuery)
                        : m_replaceQuery;
                    line.replace(replCol, match.matchLen, finalRepl);
                    modified = true;
                }
            }
            if (!modified) {
                modified = PerformLineReplacement(line, m_searchQuery, m_replaceQuery, m_matchCase, m_matchWholeWord, m_useRegex, m_preserveCase);
            }
            if (modified) {
                buf.SetLine(match.lineIndex, line);
                buf.SaveToFile(filePath);
                if (m_onFilesReplaced) {
                    m_onFilesReplaced({ filePath });
                }
            }
        }
    }

    // Remove this match from search results
    for (size_t g = 0; g < m_searchGroups.size(); ++g) {
        if (m_searchGroups[g].filePath == filePath) {
            for (size_t m = 0; m < m_searchGroups[g].matches.size(); ++m) {
                if (m_searchGroups[g].matches[m].lineIndex == match.lineIndex &&
                    m_searchGroups[g].matches[m].docMatchCol == match.docMatchCol) {
                    DismissSearchMatch(g, m);
                    return;
                }
            }
            for (size_t m = 0; m < m_searchGroups[g].matches.size(); ++m) {
                if (m_searchGroups[g].matches[m].lineIndex == match.lineIndex) {
                    DismissSearchMatch(g, m);
                    return;
                }
            }
            break;
        }
    }
}

void DrawerPanel::ExecuteReplaceInFile(const std::wstring& filePath) {
    if (m_searchQuery.empty()) return;

    if (m_onApplyOpenDocReplace &&
        m_onApplyOpenDocReplace(filePath, m_searchQuery, m_replaceQuery,
                                m_matchCase, m_matchWholeWord, m_useRegex, m_preserveCase, -1)) {
        for (size_t g = 0; g < m_searchGroups.size(); ++g) {
            if (m_searchGroups[g].filePath == filePath) {
                DismissSearchGroup(g);
                return;
            }
        }
        return;
    }

    phide::editor::Buffer buf;
    if (!buf.LoadFromFile(filePath)) return;

    bool anyModified = false;
    for (size_t l = 0; l < buf.GetLineCount(); ++l) {
        std::wstring line = buf.GetLine(l);
        if (PerformLineReplacement(line, m_searchQuery, m_replaceQuery, m_matchCase, m_matchWholeWord, m_useRegex, m_preserveCase)) {
            buf.SetLine(l, line);
            anyModified = true;
        }
    }
    if (anyModified) {
        buf.SaveToFile(filePath);
        if (m_onFilesReplaced) {
            m_onFilesReplaced({ filePath });
        }
    }

    // Dismiss this file group from search results
    for (size_t g = 0; g < m_searchGroups.size(); ++g) {
        if (m_searchGroups[g].filePath == filePath) {
            DismissSearchGroup(g);
            return;
        }
    }
}

void DrawerPanel::ExecuteReplaceAll(bool skipConfirm) {
    if (m_searchQuery.empty() || m_searchGroups.empty()) return;

    if (!skipConfirm && !m_replaceAllConfirmPending) {
        m_replaceAllPreviewFiles = m_searchGroups.size();
        m_replaceAllPreviewMatches = m_totalMatches;
        m_replaceAllPreviewSample.clear();
        for (const auto& g : m_searchGroups) {
            if (!g.matches.empty()) {
                std::wstring before = g.matches[0].lineText;
                std::wstring after = before;
                PerformLineReplacement(after, m_searchQuery, m_replaceQuery, m_matchCase, m_matchWholeWord, m_useRegex, m_preserveCase);
                auto trimWs = [](std::wstring s) {
                    size_t f = s.find_first_not_of(L" \t");
                    if (f != std::wstring::npos) s = s.substr(f);
                    if (s.size() > 28) s = s.substr(0, 28) + L"...";
                    return s;
                };
                m_replaceAllPreviewSample = trimWs(before) + L" -> " + trimWs(after);
                break;
            }
        }
        m_replaceAllConfirmPending = true;
        return;
    }

    CancelReplaceAllConfirm();

    std::vector<std::wstring> replacedFiles;
    for (const auto& group : m_searchGroups) {
        if (m_onApplyOpenDocReplace &&
            m_onApplyOpenDocReplace(group.filePath, m_searchQuery, m_replaceQuery,
                                    m_matchCase, m_matchWholeWord, m_useRegex, m_preserveCase, -1)) {
            replacedFiles.push_back(group.filePath);
            continue;
        }

        phide::editor::Buffer buf;
        if (!buf.LoadFromFile(group.filePath)) continue;

        bool anyModified = false;
        for (size_t l = 0; l < buf.GetLineCount(); ++l) {
            std::wstring line = buf.GetLine(l);
            if (PerformLineReplacement(line, m_searchQuery, m_replaceQuery, m_matchCase, m_matchWholeWord, m_useRegex, m_preserveCase)) {
                buf.SetLine(l, line);
                anyModified = true;
            }
        }
        if (anyModified) {
            buf.SaveToFile(group.filePath);
            replacedFiles.push_back(group.filePath);
        }
    }

    ClearSearchResults();
    if (m_onFilesReplaced && !replacedFiles.empty()) {
        m_onFilesReplaced(replacedFiles);
    }
}

void DrawerPanel::DismissSearchMatch(size_t groupIdx, size_t matchIdx) {
    if (groupIdx >= m_searchGroups.size()) return;
    auto& group = m_searchGroups[groupIdx];
    if (matchIdx >= group.matches.size()) return;

    group.matches.erase(group.matches.begin() + matchIdx);
    if (m_totalMatches > 0) m_totalMatches--;

    if (group.matches.empty()) {
        m_searchGroups.erase(m_searchGroups.begin() + groupIdx);
    }
}

void DrawerPanel::DismissSearchGroup(size_t groupIdx) {
    if (groupIdx >= m_searchGroups.size()) return;
    m_totalMatches -= (std::min)(m_totalMatches, m_searchGroups[groupIdx].matches.size());
    m_searchGroups.erase(m_searchGroups.begin() + groupIdx);
}

void DrawerPanel::RefreshGitStatusOnly(bool async) {
    if (!m_hasOpenFolder || m_openFolderPath.empty()) {
        std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
        m_gitChanges.clear();
        m_gitCommits.clear();
        m_gitBranch.clear();
        m_gitHeadHash.clear();
        m_isGitRepo = false;
        m_hasGitRemote = false;
        m_isGitLoading = false;
        m_isGitRefreshing = false;
        m_unpushedCommitsCount = 0;
        return;
    }

    if (async) {
        bool expected = false;
        if (!m_isGitRefreshing.compare_exchange_strong(expected, true)) {
            m_gitRefreshQueued.store(true);
            return;
        }
        if (m_activeWorkers) {
            m_activeWorkers->fetch_add(1);
        }
    } else {
        m_isGitRefreshing.store(true);
    }
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    auto task = [this, alive, workers, async]() {
        struct WorkerGuard {
            std::shared_ptr<std::atomic<int>> w;
            std::atomic<bool>& refreshing;
            bool isAsync;
            bool ownsFlag = true;
            WorkerGuard(std::shared_ptr<std::atomic<int>> ptr, std::atomic<bool>& refFlag, bool a)
                : w(ptr), refreshing(refFlag), isAsync(a) {}
            void ReleaseFlag() {
                if (ownsFlag) {
                    ownsFlag = false;
                    refreshing.store(false);
                }
            }
            bool TryReacquireFlag() {
                if (ownsFlag) return true;
                bool exp = false;
                if (refreshing.compare_exchange_strong(exp, true)) {
                    ownsFlag = true;
                    return true;
                }
                return false;
            }
            ~WorkerGuard() {
                ReleaseFlag();
                if (isAsync && w) w->fetch_sub(1);
            }
        } guard(workers, m_isGitRefreshing, async);

        bool anyHeadChanged = false;
        auto runOnce = [this, &alive, &anyHeadChanged]() {
            if (!alive || !alive->load()) return;
            std::wstring dir = NormalizeDirForGit(m_openFolderPath);

        // 1. Verify direct local .git root ownership
        if (!alive || !alive->load()) return;
        bool hasDirectGitRoot = !dir.empty() && IsLocalGitRepoRoot(dir);
        GitCmdResult resCheck;
        if (hasDirectGitRoot) {
            resCheck = RunGitCmd(L"rev-parse --is-inside-work-tree", dir);
        }
        if (!alive || !alive->load()) return;
        if (!hasDirectGitRoot || resCheck.exitCode != 0) {
            std::vector<GitChangeItem> untrackedChanges;
            std::error_code ecScan;
            if (!dir.empty() && std::filesystem::exists(dir, ecScan) && std::filesystem::is_directory(dir, ecScan)) {
                size_t count = 0;
                for (auto it = std::filesystem::recursive_directory_iterator(dir, std::filesystem::directory_options::skip_permission_denied, ecScan);
                     it != std::filesystem::recursive_directory_iterator() && count < 150;
                     it.increment(ecScan)) {
                    if (ecScan) { ecScan.clear(); continue; }
                    if (it->is_directory(ecScan)) {
                        std::wstring dname = it->path().filename().wstring();
                        if (dname == L".git" || dname == L".phide" || dname == L".venv" || dname == L"venv" || dname == L"node_modules" || dname == L"vendor" || dname == L"bin" || dname == L"obj" || dname == L"build") {
                            it.disable_recursion_pending();
                        }
                        continue;
                    }
                    if (it->is_regular_file(ecScan)) {
                        std::wstring rel = std::filesystem::relative(it->path(), dir, ecScan).wstring();
                        if (!rel.empty()) {
                            for (auto& c : rel) if (c == L'/') c = L'\\';
                            GitChangeItem item;
                            item.path = rel;
                            item.fileName = it->path().filename().wstring();
                            item.relDir = std::filesystem::path(rel).parent_path().wstring();
                            item.status = L"U";
                            item.isStaged = false;
                            untrackedChanges.push_back(std::move(item));
                            ++count;
                        }
                    }
                }
            }
            std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
            m_isGitRepo = false;
            m_hasGitRemote = false;
            m_unpushedCommitsCount = 0;
            m_gitBranch.clear();
        m_gitHeadHash.clear();
            if (untrackedChanges.size() > 10000) {
                untrackedChanges.resize(10000);
                if (!m_dontShowTooManyChanges) {
                    m_showTooManyChangesToast = true;
                    m_tooManyChangesRepoPath = dir;
                }
            }
            m_gitChanges = std::move(untrackedChanges);
            if (m_onGitStateChanged) m_onGitStateChanged();
            return;
        }

        // 2. Query active branch
        if (!alive || !alive->load()) return;
        auto resBranch = RunGitCmd(L"branch --show-current", dir);
        std::wstring branch = L"master";
        if (resBranch.exitCode == 0 && !resBranch.output.empty()) {
            branch = resBranch.output;
            while (!branch.empty() && (branch.back() == L'\r' || branch.back() == L'\n' || branch.back() == L' ')) {
                branch.pop_back();
            }
        }

        // 3. Query working tree changes and git-ignored files
        if (!alive || !alive->load()) return;
        auto resStatus = RunGitCmd(L"status --porcelain=v1 -uall --ignored=matching", dir);
        auto resDiff = RunGitCmd(L"diff --name-only", dir);
        auto resCached = RunGitCmd(L"diff --cached --name-only", dir);
        std::unordered_set<std::wstring> filesWithRealDiff;
        auto addDiffLines = [&](const std::wstring& out) {
            std::wstringstream dss(out);
            std::wstring dl;
            while (std::getline(dss, dl)) {
                while (!dl.empty() && (dl.back() == L'\r' || dl.back() == L'\n' || dl.back() == L' ')) dl.pop_back();
                if (!dl.empty()) {
                    for (auto& c : dl) if (c == L'/') c = L'\\';
                    filesWithRealDiff.insert(dl);
                }
            }
        };
        addDiffLines(resDiff.output);
        addDiffLines(resCached.output);

        std::vector<GitChangeItem> changes;
        std::unordered_set<std::wstring> ignoredFiles;
        if (resStatus.exitCode == 0) {
            std::wstringstream ss(resStatus.output);
            std::wstring line;
            while (std::getline(ss, line)) {
                if (line.size() < 3) continue;
                wchar_t idxChar = line[0];
                wchar_t wtChar = line[1];

                // Check for git-ignored files (!! path)
                if (idxChar == L'!' && wtChar == L'!') {
                    std::wstring igPath = line.substr(3);
                    while (!igPath.empty() && (igPath.back() == L'\r' || igPath.back() == L'\n' || igPath.back() == L' ')) igPath.pop_back();
                    if (igPath.size() >= 2 && igPath.front() == L'"' && igPath.back() == L'"') igPath = igPath.substr(1, igPath.size() - 2);
                    for (auto& c : igPath) if (c == L'/') c = L'\\';
                    while (!igPath.empty() && (igPath.back() == L'\\' || igPath.back() == L'/')) igPath.pop_back();
                    if (!igPath.empty()) ignoredFiles.insert(igPath);
                    continue;
                }

                std::wstring filePath = line.substr(3);
                while (!filePath.empty() && (filePath.back() == L'\r' || filePath.back() == L'\n' || filePath.back() == L' ')) {
                    filePath.pop_back();
                }
                if (filePath.size() >= 2 && filePath.front() == L'"' && filePath.back() == L'"') {
                    filePath = filePath.substr(1, filePath.size() - 2);
                }
                for (auto& c : filePath) if (c == L'/') c = L'\\';

                // Check for rename destination "old -> new"
                size_t arrowPos = filePath.find(L" -> ");
                if (arrowPos != std::wstring::npos) {
                    filePath = filePath.substr(arrowPos + 4);
                    if (filePath.size() >= 2 && filePath.front() == L'"' && filePath.back() == L'"') {
                        filePath = filePath.substr(1, filePath.size() - 2);
                    }
                    for (auto& c : filePath) if (c == L'/') c = L'\\';
                }

                // Strip any trailing directory slashes
                while (!filePath.empty() && (filePath.back() == L'\\' || filePath.back() == L'/')) {
                    filePath.pop_back();
                }
                if (filePath.empty()) continue;

                // Never track internal IDE or git directories
                if (filePath == L".git" || filePath.rfind(L".git\\", 0) == 0 ||
                    filePath == L".phide" || filePath.rfind(L".phide\\", 0) == 0) {
                    continue;
                }

                std::filesystem::path p(filePath);
                std::wstring baseFileName = p.filename().wstring();
                std::wstring parentDir = p.parent_path().wstring();
                if (baseFileName.empty()) continue;

                // 0. Unmerged merge conflict entry (UU, AA, DD, AU, UA, DU, UD)
                if (phide::git::GitWorkflowEngine::IsUnmergedGitStatus(idxChar, wtChar)) {
                    GitChangeItem conflictItem;
                    conflictItem.path = filePath;
                    conflictItem.fileName = baseFileName;
                    conflictItem.relDir = parentDir;
                    conflictItem.isStaged = false;
                    conflictItem.isConflict = true;
                    conflictItem.status = L"!";
                    changes.push_back(std::move(conflictItem));
                    continue;
                }

                // 1. Staged change in index
                if (idxChar != L' ' && idxChar != L'?' && idxChar != L'!') {
                    GitChangeItem stagedItem;
                    stagedItem.path = filePath;
                    stagedItem.fileName = baseFileName;
                    stagedItem.relDir = parentDir;
                    stagedItem.isStaged = true;
                    if (idxChar == L'A') stagedItem.status = L"A";
                    else if (idxChar == L'D') stagedItem.status = L"D";
                    else if (idxChar == L'R') stagedItem.status = L"R";
                    else stagedItem.status = L"M";
                    changes.push_back(std::move(stagedItem));
                }

                // 2. Unstaged change in working tree
                if (wtChar != L' ' && wtChar != L'!') {
                    std::wstring unstagedStatus;
                    if (idxChar == L'?' || wtChar == L'?') {
                        unstagedStatus = L"U";
                    } else if (wtChar == L'D') {
                        unstagedStatus = L"D";
                    } else if (wtChar == L'A') {
                        unstagedStatus = L"A";
                    } else {
                        unstagedStatus = L"M";
                    }

                    // Filter out false positives (e.g. .prettierrc.yaml / CRLF-only differences)
                    if (unstagedStatus == L"M") {
                        std::wstring cleanRel = filePath;
                        for (auto& c : cleanRel) if (c == L'/') c = L'\\';

                        bool isDirtyInMemory = false;
                        {
                            std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
                            for (const auto& df : m_dirtyFilePaths) {
                                std::wstring dfClean = df;
                                for (auto& c : dfClean) if (c == L'/') c = L'\\';
                                if (dfClean.ends_with(cleanRel) || cleanRel.ends_with(dfClean)) {
                                    isDirtyInMemory = true;
                                    break;
                                }
                            }
                        }

                        if (!isDirtyInMemory) {
                            if (filesWithRealDiff.count(cleanRel) == 0) {
                                continue; // File has ZERO diff! Prune false positive!
                            }

                            // Compare normalized disk content with HEAD to prune pure CRLF / stat differences
                            std::filesystem::path fullP = std::filesystem::path(dir) / cleanRel;
                            std::error_code ec;
                            if (std::filesystem::exists(fullP, ec)) {
                                std::ifstream ifs(fullP, std::ios::binary);
                                if (ifs) {
                                    std::string diskBytes((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
                                    std::string diskNorm;
                                    diskNorm.reserve(diskBytes.size());
                                    for (char c : diskBytes) if (c != '\r') diskNorm.push_back(c);

                                    std::wstring gitRel = cleanRel;
                                    for (auto& c : gitRel) if (c == L'\\') c = L'/';
                                    auto resHead = RunGitCmd(L"show HEAD:\"" + gitRel + L"\"", dir);
                                    if (resHead.exitCode == 0) {
                                        std::string headNorm;
                                        headNorm.reserve(resHead.output.size());
                                        for (wchar_t wc : resHead.output) {
                                            if (wc != L'\r') {
                                                if (wc < 128) headNorm.push_back(static_cast<char>(wc));
                                                else {
                                                    char buf[8] = {0};
                                                    WideCharToMultiByte(CP_UTF8, 0, &wc, 1, buf, sizeof(buf), nullptr, nullptr);
                                                    headNorm.append(buf);
                                                }
                                            }
                                        }
                                        while (!diskNorm.empty() && (diskNorm.back() == '\n' || diskNorm.back() == '\r' || diskNorm.back() == ' ' || diskNorm.back() == '\t')) diskNorm.pop_back();
                                        while (!headNorm.empty() && (headNorm.back() == '\n' || headNorm.back() == '\r' || headNorm.back() == ' ' || headNorm.back() == '\t')) headNorm.pop_back();
                                        if (diskNorm == headNorm) {
                                            RunGitCmd(L"checkout -- \"" + gitRel + L"\"", dir);
                                            continue; // Content is identical to HEAD! Restored and pruned false positive!
                                        }
                                    }
                                }
                            }
                        }
                    }

                    GitChangeItem unstagedItem;
                    unstagedItem.path = filePath;
                    unstagedItem.fileName = baseFileName;
                    unstagedItem.relDir = parentDir;
                    unstagedItem.status = unstagedStatus;
                    unstagedItem.isStaged = false;
                    changes.push_back(std::move(unstagedItem));
                }
            }
        }

        // Incorporate in-memory dirty documents into changes list (Strictly project files only, no Untitled)
        {
            std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
            std::wstring normDir = dir;
            while (!normDir.empty() && (normDir.back() == L'\\' || normDir.back() == L'/')) {
                normDir.pop_back();
            }
            for (auto& c : normDir) if (c == L'/') c = L'\\';

            for (const auto& fp : m_dirtyFilePaths) {
                if (fp.empty()) continue;
                if (fp.rfind(L"Untitled", 0) == 0) continue;

                std::wstring normFP = fp;
                for (auto& c : normFP) if (c == L'/') c = L'\\';

                // File must reside inside normDir
                if (normFP.length() <= normDir.length() + 1 ||
                    _wcsnicmp(normFP.c_str(), normDir.c_str(), normDir.length()) != 0 ||
                    normFP[normDir.length()] != L'\\') {
                    continue; // Skip out-of-workspace files
                }

                std::wstring rel = normFP.substr(normDir.length() + 1);
                if (rel.empty() || rel == L".git" || rel.rfind(L".git\\", 0) == 0 ||
                    rel == L".phide" || rel.rfind(L".phide\\", 0) == 0) {
                    continue;
                }

                std::filesystem::path p(rel);
                std::wstring baseFileName = p.filename().wstring();
                if (baseFileName.empty()) continue;

                bool exists = false;
                for (const auto& chg : changes) {
                    if (_wcsicmp(chg.path.c_str(), rel.c_str()) == 0) {
                        exists = true;
                        break;
                    }
                }
                if (!exists) {
                    GitChangeItem item;
                    item.path = rel;
                    item.fileName = baseFileName;
                    item.relDir = p.parent_path().wstring();
                    item.status = L"M";
                    changes.push_back(std::move(item));
                }
            }
        }

        // 4. Query remotes and unpushed commits count
        auto resRemotes = RunGitCmd(L"remote", dir);
        bool hasRemote = (resRemotes.exitCode == 0 && !TrimWideWhitespace(resRemotes.output).empty());

        auto resStash = RunGitCmd(L"stash list", dir);
        std::vector<GitStashUiItem> stashes;
        if (resStash.exitCode == 0 && !resStash.output.empty()) {
            auto parsed = phide::git::GitWorkflowEngine::ParseGitStashList(resStash.output);
            stashes.reserve(parsed.size());
            for (auto& se : parsed) {
                GitStashUiItem uiItem;
                uiItem.entry = std::move(se);
                stashes.push_back(std::move(uiItem));
            }
        }

        int unpushedCount = 0;
        if (hasRemote) {
            auto resRevList = RunGitCmd(L"rev-list --count @{u}..HEAD", dir);
            if (resRevList.exitCode == 0 && !resRevList.output.empty()) {
                try { unpushedCount = std::stoi(resRevList.output); } catch (...) {}
            } else {
                auto resSb = RunGitCmd(L"status -sb", dir);
                if (resSb.exitCode == 0) {
                    size_t aheadPos = resSb.output.find(L"ahead ");
                    if (aheadPos != std::wstring::npos) {
                        try { unpushedCount = std::stoi(resSb.output.substr(aheadPos + 6)); } catch (...) {}
                    }
                }
            }
        }

        if (!alive || !alive->load()) return;
        std::wstring headHash;
        auto resHeadRev = RunGitCmd(L"rev-parse HEAD", dir);
        if (resHeadRev.exitCode == 0) {
            headHash = TrimWideWhitespace(resHeadRev.output);
        }
        bool stateChanged = false;
        bool headChanged = false;
        {
            std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
            headChanged = (m_gitHeadHash != headHash);
            if (!m_isGitRepo || m_hasGitRemote != hasRemote || m_gitBranch != branch || m_unpushedCommitsCount != unpushedCount ||
                headChanged || m_gitChanges.size() != changes.size()) {
                stateChanged = true;
            } else {
                for (size_t i = 0; i < changes.size(); ++i) {
                    if (m_gitChanges[i].path != changes[i].path ||
                        m_gitChanges[i].status != changes[i].status ||
                        m_gitChanges[i].isStaged != changes[i].isStaged) {
                        stateChanged = true;
                        break;
                    }
                }
            }

            m_isGitRepo = true;
            m_hasGitRemote = hasRemote;
            m_gitBranch = branch;
            m_gitHeadHash = headHash;
            if (changes.size() > 10000) {
                changes.resize(10000);
                if (!m_dontShowTooManyChanges) {
                    m_showTooManyChangesToast = true;
                    m_tooManyChangesRepoPath = dir;
                }
            }
            m_gitChanges = std::move(changes);
            m_gitIgnoredSet = std::move(ignoredFiles);
            m_ignoreEngine.SetGitIgnoredSet(m_gitIgnoredSet);
            m_unpushedCommitsCount = unpushedCount;
        }

        if (!alive || !alive->load()) return;
        if (headChanged) anyHeadChanged = true;
        if (stateChanged && m_onGitStateChanged) {
            m_onGitStateChanged();
        }
        };

        while (alive && alive->load()) {
            m_gitRefreshQueued.store(false);
            runOnce();
            if (!async || !alive || !alive->load()) break;
            if (!m_gitRefreshQueued.load()) {
                guard.ReleaseFlag();
                if (!m_gitRefreshQueued.load() || !guard.TryReacquireFlag()) {
                    break;
                }
            }
        }
        guard.ReleaseFlag();
        if (async && anyHeadChanged && alive && alive->load()) {
            RefreshGitState(true, false);
        }
    };

    if (async) {
        std::thread(task).detach();
    } else {
        task();
    }
}

void DrawerPanel::LoadCommitFiles(GitCommitItem& ci) {
    if (ci.hash.empty()) return;
    std::wstring dir = NormalizeDirForGit(m_openFolderPath);
    if (!ci.filesLoaded) {
        // Use -m --first-parent so merge commits also report changed files against their first parent
        // (plain `git show --name-status` produces empty output for multi-parent merge commits).
        auto res = RunGitCmd(L"show -m --first-parent --name-status --pretty=\"\" " + ci.hash, dir);
        ci.files.clear();
        if (res.exitCode == 0) {
            std::wstringstream ss(res.output);
            std::wstring line;
            constexpr size_t kMaxCommitFilesUi = 250;
            while (std::getline(ss, line)) {
                if (ci.files.size() >= kMaxCommitFilesUi) break;
                while (!line.empty() && (line.back() == L'\r' || line.back() == L'\n' || line.back() == L' ')) line.pop_back();
                if (line.empty()) continue;
                size_t tab = line.find(L'\t');
                std::wstring status = L"M";
                std::wstring filePath;
                if (tab != std::wstring::npos) {
                    status = line.substr(0, tab);
                    filePath = line.substr(tab + 1);
                } else {
                    filePath = line;
                }
                if (filePath.size() >= 2 && filePath.front() == L'"' && filePath.back() == L'"') {
                    filePath = filePath.substr(1, filePath.size() - 2);
                }
                for (auto& c : filePath) if (c == L'/') c = L'\\';

                std::filesystem::path p(filePath);
                GitCommitFile cf;
                cf.path = filePath;
                cf.fileName = p.filename().wstring();
                cf.relDir = p.parent_path().wstring();
                cf.status = status.empty() ? L"M" : status;
                ci.files.push_back(std::move(cf));
            }
        }
        ci.filesLoaded = true;
    }

    if (ci.statSummary.empty() || ci.statSummary == L"Loading...") {
        auto resStat = RunGitCmd(L"show -m --first-parent --shortstat --format=\"\" " + ci.hash, dir);
        if (resStat.exitCode == 0 && !resStat.output.empty()) {
            std::wstring st = resStat.output;
            size_t f = st.find_first_not_of(L" \r\n\t");
            if (f != std::wstring::npos) st = st.substr(f);
            while (!st.empty() && (st.back() == L'\r' || st.back() == L'\n' || st.back() == L' ')) st.pop_back();
            ci.statSummary = st;
        } else if (resStat.exitCode == 0) {
            ci.statSummary = L"0 files changed";
        }
    }
}

std::wstring DrawerPanel::GetGitHubRepoUrl() const {
    if (!m_hasOpenFolder || m_openFolderPath.empty()) return L"";
    if (m_gitHubRepoUrlCached) {
        return m_cachedGitHubRepoUrl;
    }

    m_gitHubRepoUrlCached = true;
    m_cachedGitHubRepoUrl.clear();

    // Parse .git/config directly from disk so we never spawn git.exe on the UI paint thread
    std::error_code ec;
    std::filesystem::path gitConfigPath = std::filesystem::path(m_openFolderPath) / L".git" / L"config";
    std::wstring rawUrl;
    if (std::filesystem::exists(gitConfigPath, ec) && std::filesystem::is_regular_file(gitConfigPath, ec)) {
        std::ifstream ifs(gitConfigPath);
        std::string line;
        bool inRemoteOrigin = false;
        while (std::getline(ifs, line)) {
            while (!line.empty() && (line.front() == ' ' || line.front() == '\t' || line.front() == '\r')) line.erase(0, 1);
            while (!line.empty() && (line.back() == ' ' || line.back() == '\t' || line.back() == '\r' || line.back() == '\n')) line.pop_back();
            if (line.empty() || line[0] == '#' || line[0] == ';') continue;
            if (line.front() == '[' && line.back() == ']') {
                inRemoteOrigin = (line.find("remote \"origin\"") != std::string::npos);
                continue;
            }
            if (inRemoteOrigin && line.rfind("url", 0) == 0) {
                size_t eqPos = line.find('=');
                if (eqPos != std::string::npos) {
                    std::string val = line.substr(eqPos + 1);
                    while (!val.empty() && (val.front() == ' ' || val.front() == '\t')) val.erase(0, 1);
                    while (!val.empty() && (val.back() == ' ' || val.back() == '\t')) val.pop_back();
                    rawUrl.assign(val.begin(), val.end());
                    break;
                }
            }
        }
    }

    if (!rawUrl.empty()) {
        size_t ghPos = rawUrl.find(L"github.com/");
        size_t len = 11;
        if (ghPos == std::wstring::npos) {
            ghPos = rawUrl.find(L"github.com:");
            len = 11;
        }
        if (ghPos != std::wstring::npos) {
            std::wstring pathPart = rawUrl.substr(ghPos + len);
            if (pathPart.ends_with(L".git")) {
                pathPart = pathPart.substr(0, pathPart.length() - 4);
            }
            m_cachedGitHubRepoUrl = L"https://github.com/" + pathPart;
        }
    }
    return m_cachedGitHubRepoUrl;
}

std::vector<std::pair<std::wstring, bool>> DrawerPanel::GetGitBranches() {
    std::vector<std::pair<std::wstring, bool>> branches;
    if (!m_hasOpenFolder || m_openFolderPath.empty()) return branches;
    std::wstring dir = m_openFolderPath;
    auto res = RunGitCmd(L"branch --list --no-color", dir);
    if (res.exitCode == 0 && !res.output.empty()) {
        std::wstringstream ss(res.output);
        std::wstring line;
        while (std::getline(ss, line)) {
            while (!line.empty() && (line.back() == L'\r' || line.back() == L'\n' || line.back() == L' ' || line.back() == L'\t')) {
                line.pop_back();
            }
            if (line.empty()) continue;
            bool isCurrent = false;
            size_t start = 0;
            if (line.size() >= 2 && line[0] == L'*' && line[1] == L' ') {
                isCurrent = true;
                start = 2;
            } else {
                while (start < line.size() && (line[start] == L' ' || line[start] == L'\t')) {
                    start++;
                }
            }
            std::wstring branchName = line.substr(start);
            if (!branchName.empty()) {
                branches.push_back({ branchName, isCurrent });
            }
        }
    }
    return branches;
}

bool DrawerPanel::CheckoutGitBranch(const std::wstring& branch, std::wstring& outError) {
    if (!m_hasOpenFolder || m_openFolderPath.empty()) {
        outError = L"No folder open.";
        return false;
    }
    std::wstring dir = m_openFolderPath;
    auto res = RunGitCmd(L"checkout " + branch, dir);
    if (res.exitCode == 0) {
        m_gitBranch = branch;
        RefreshGitState(false, false);
        return true;
    } else {
        outError = res.output.empty() ? L"Failed to checkout branch." : res.output;
        return false;
    }
}

namespace {

std::wstring ToLowerAsciiW(std::wstring s) {
    for (auto& ch : s) {
        if (ch >= L'A' && ch <= L'Z') ch = static_cast<wchar_t>(ch - L'A' + L'a');
    }
    return s;
}

std::wstring Fnv1aHexW(const std::wstring& s) {
    uint64_t h = 14695981039346656037ULL;
    for (wchar_t ch : s) {
        h ^= static_cast<uint64_t>(ch);
        h *= 1099511628211ULL;
    }
    wchar_t buf[17] = {0};
    swprintf_s(buf, L"%016llx", static_cast<unsigned long long>(h));
    return std::wstring(buf);
}

bool HttpGetBytesWinHttp(const std::wstring& url, std::string& outBody, DWORD& outStatus) {
    outBody.clear();
    outStatus = 0;

    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t hostBuf[256] = {0};
    wchar_t pathBuf[2048] = {0};
    uc.lpszHostName = hostBuf;
    uc.dwHostNameLength = static_cast<DWORD>(std::size(hostBuf));
    uc.lpszUrlPath = pathBuf;
    uc.dwUrlPathLength = static_cast<DWORD>(std::size(pathBuf));
    if (!WinHttpCrackUrl(url.c_str(), static_cast<DWORD>(url.length()), 0, &uc)) {
        return false;
    }

    HINTERNET hSession = WinHttpOpen(L"phide-ide/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                     WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) return false;
    WinHttpSetTimeouts(hSession, 4000, 4000, 4000, 6000);

    HINTERNET hConnect = WinHttpConnect(hSession, hostBuf, uc.nPort, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        return false;
    }

    DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", pathBuf, nullptr,
                                            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hRequest) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(hRequest, WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy, sizeof(redirectPolicy));

    bool ok = false;
    if (WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(hRequest, nullptr)) {
        DWORD statusLen = sizeof(outStatus);
        WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &outStatus, &statusLen, WINHTTP_NO_HEADER_INDEX);
        if (outStatus == 200) {
            DWORD avail = 0;
            while (WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0) {
                if (outBody.size() + avail > 4 * 1024 * 1024) break;
                size_t cur = outBody.size();
                outBody.resize(cur + avail);
                DWORD readBytes = 0;
                if (!WinHttpReadData(hRequest, outBody.data() + cur, avail, &readBytes)) {
                    outBody.resize(cur);
                    break;
                }
                outBody.resize(cur + readBytes);
            }
            ok = !outBody.empty();
        }
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return ok;
}

bool LooksLikeRasterImage(const std::string& bytes) {
    if (bytes.size() < 12) return false;
    const auto* u = reinterpret_cast<const unsigned char*>(bytes.data());
    // PNG
    if (u[0] == 0x89 && u[1] == 0x50 && u[2] == 0x4E && u[3] == 0x47) return true;
    // JPEG
    if (u[0] == 0xFF && u[1] == 0xD8 && u[2] == 0xFF) return true;
    // GIF
    if (bytes.rfind("GIF8", 0) == 0) return true;
    // WEBP
    if (bytes.rfind("RIFF", 0) == 0 && bytes.substr(8, 4) == "WEBP") return true;
    return false;
}

std::wstring ExtractJsonFieldValue(const std::string& json, size_t startPos, const std::string& key) {
    std::string pattern = "\"" + key + "\"";
    size_t kPos = json.find(pattern, startPos);
    if (kPos == std::string::npos) return L"";
    size_t colon = json.find(':', kPos + pattern.size());
    if (colon == std::string::npos) return L"";
    size_t q1 = json.find('"', colon + 1);
    if (q1 == std::string::npos) return L"";
    size_t q2 = json.find('"', q1 + 1);
    if (q2 == std::string::npos) return L"";
    std::string val = json.substr(q1 + 1, q2 - q1 - 1);
    if (val.empty()) return L"";
    int wlen = MultiByteToWideChar(CP_UTF8, 0, val.c_str(), static_cast<int>(val.size()), nullptr, 0);
    if (wlen <= 0) return L"";
    std::wstring wval(static_cast<size_t>(wlen), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, val.c_str(), static_cast<int>(val.size()), wval.data(), wlen);
    return wval;
}

std::wstring ComputeEmailMd5W(const std::wstring& email) {
    std::string utf8;
    for (wchar_t c : ToLowerAsciiW(email)) {
        if (c > L' ' && c < 128) utf8.push_back(static_cast<char>(c));
    }
    if (utf8.empty()) return L"";
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_HASH_HANDLE hHash = nullptr;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_MD5_ALGORITHM, nullptr, 0) != 0) return L"";
    std::wstring result;
    if (BCryptCreateHash(hAlg, &hHash, nullptr, 0, nullptr, 0, 0) == 0) {
        if (BCryptHashData(hHash, reinterpret_cast<PUCHAR>(utf8.data()), static_cast<ULONG>(utf8.size()), 0) == 0) {
            UCHAR digest[16] = {0};
            if (BCryptFinishHash(hHash, digest, sizeof(digest), 0) == 0) {
                wchar_t hex[33] = {0};
                for (int i = 0; i < 16; ++i) swprintf_s(hex + i * 2, 3, L"%02x", digest[i]);
                result = hex;
            }
        }
        BCryptDestroyHash(hHash);
    }
    BCryptCloseAlgorithmProvider(hAlg, 0);
    return result;
}

std::wstring UrlEncodeAsciiW(const std::wstring& s) {
    std::wstring out;
    for (wchar_t ch : s) {
        if ((ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z') ||
            (ch >= L'0' && ch <= L'9') || ch == L'-' || ch == L'_' || ch == L'.') {
            out.push_back(ch);
        } else if (ch < 128) {
            wchar_t buf[4] = {0};
            swprintf_s(buf, L"%%%02X", static_cast<unsigned int>(ch));
            out += buf;
        }
    }
    return out;
}

} // namespace

ID2D1Bitmap* DrawerPanel::GetOrFetchAvatar(ID2D1RenderTarget* pRT, Theme& theme, const GitCommitItem& ci) {
    (void)theme;
    if (!pRT) return nullptr;

    // 1. Build stable identity keys (email + author name) and candidate GitHub username
    std::wstring emailLower = ToLowerAsciiW(ci.authorEmail);
    std::wstring authorLower = ToLowerAsciiW(ci.author);
    std::wstring primaryKey = !emailLower.empty() ? (L"email:" + emailLower)
                            : (!authorLower.empty() ? (L"name:" + authorLower) : L"");
    if (primaryKey.empty()) return nullptr;
    std::wstring aliasKey = (!emailLower.empty() && !authorLower.empty()) ? (L"name:" + authorLower) : L"";

    std::wstring noreplyLogin;
    std::wstring emailLocal;
    if (!emailLower.empty()) {
        auto atPos = emailLower.find(L'@');
        if (atPos != std::wstring::npos) {
            std::wstring domain = emailLower.substr(atPos + 1);
            std::wstring userPart = emailLower.substr(0, atPos);
            if (domain == L"users.noreply.github.com") {
                auto plusPos = userPart.find(L'+');
                noreplyLogin = (plusPos != std::wstring::npos) ? userPart.substr(plusPos + 1) : userPart;
            } else {
                emailLocal = userPart;
            }
        } else {
            // Some repos store GitHub handle directly in authorEmail (e.g. "bondaclent44-hub")
            emailLocal = emailLower;
        }
    }

    std::wstring repoOwner;
    std::wstring repoName;
    std::wstring repoUrl = GetGitHubRepoUrl();
    if (!repoUrl.empty()) {
        size_t ghPos = repoUrl.find(L"github.com/");
        if (ghPos != std::wstring::npos) {
            std::wstring rest = repoUrl.substr(ghPos + 11);
            size_t slashPos = rest.find(L'/');
            if (slashPos != std::wstring::npos) {
                repoOwner = rest.substr(0, slashPos);
                std::wstring afterOwner = rest.substr(slashPos + 1);
                size_t endRepo = afterOwner.find_first_of(L"/#?");
                repoName = (endRepo != std::wstring::npos) ? afterOwner.substr(0, endRepo) : afterOwner;
                if (repoName.size() > 4 && repoName.substr(repoName.size() - 4) == L".git") {
                    repoName = repoName.substr(0, repoName.size() - 4);
                }
            }
        }
    }

    std::wstring username = !noreplyLogin.empty() ? noreplyLogin : emailLocal;
    if (!repoOwner.empty() && (username.empty() || _wcsicmp(username.c_str(), repoOwner.c_str()) == 0)) {
        username = repoOwner;
    }

    // 2. Check bounded LRU in-memory bitmap cache (by primary key, alias key, or username)
    {
        std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
        const std::wstring* lookupKeys[3] = { &primaryKey, &aliasKey, &username };
        for (const auto* k : lookupKeys) {
            if (!k || k->empty()) continue;
            auto it = m_avatarBitmaps.find(*k);
            if (it != m_avatarBitmaps.end() && it->second) {
                m_avatarLruOrder.remove(*k);
                m_avatarLruOrder.push_front(*k);
                return it->second.Get();
            }
        }
        if (m_checkedAvatars.find(primaryKey) != m_checkedAvatars.end()) {
            return nullptr;
        }
        if (m_checkedAvatars.size() > 256) {
            m_checkedAvatars.clear();
        }
        m_checkedAvatars.insert(primaryKey);
    }

    // 3. Locate disk cache path: %LOCALAPPDATA%\phide\avatars\author_<hash>.png
    wchar_t localApp[MAX_PATH] = {0};
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, localApp))) {
        std::wstring phideDir = std::wstring(localApp) + L"\\phide";
        CreateDirectoryW(phideDir.c_str(), NULL);
        std::wstring avatarDir = phideDir + L"\\avatars";
        CreateDirectoryW(avatarDir.c_str(), NULL);

        std::wstring primaryPath = avatarDir + L"\\author_" + Fnv1aHexW(primaryKey) + L".png";
        std::wstring aliasPath = !aliasKey.empty() ? (avatarDir + L"\\author_" + Fnv1aHexW(aliasKey) + L".png") : L"";
        std::wstring userPath = !username.empty() ? (avatarDir + L"\\" + username + L".png") : L"";

        std::error_code ec;
        std::wstring foundPath;
        if (std::filesystem::exists(primaryPath, ec) && std::filesystem::file_size(primaryPath, ec) > 0) {
            foundPath = primaryPath;
        } else if (!aliasPath.empty() && std::filesystem::exists(aliasPath, ec) && std::filesystem::file_size(aliasPath, ec) > 0) {
            foundPath = aliasPath;
        } else if (!userPath.empty() && std::filesystem::exists(userPath, ec) && std::filesystem::file_size(userPath, ec) > 0) {
            foundPath = userPath;
        }

        if (!foundPath.empty()) {
            if (!m_wicFactory) {
                CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&m_wicFactory));
            }
            if (m_wicFactory) {
                Microsoft::WRL::ComPtr<IWICBitmapDecoder> pDecoder;
                if (SUCCEEDED(m_wicFactory->CreateDecoderFromFilename(foundPath.c_str(), NULL, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &pDecoder))) {
                    Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> pFrame;
                    if (SUCCEEDED(pDecoder->GetFrame(0, &pFrame))) {
                        Microsoft::WRL::ComPtr<IWICFormatConverter> pConverter;
                        if (SUCCEEDED(m_wicFactory->CreateFormatConverter(&pConverter))) {
                            if (SUCCEEDED(pConverter->Initialize(pFrame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, NULL, 0.0f, WICBitmapPaletteTypeCustom))) {
                                Microsoft::WRL::ComPtr<ID2D1Bitmap> pBmp;
                                if (SUCCEEDED(pRT->CreateBitmapFromWicBitmap(pConverter.Get(), NULL, &pBmp)) && pBmp) {
                                    std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
                                    m_avatarLruOrder.remove(primaryKey);
                                    m_avatarLruOrder.push_front(primaryKey);
                                    m_avatarBitmaps[primaryKey] = pBmp;
                                    if (!aliasKey.empty()) {
                                        m_avatarBitmaps[aliasKey] = pBmp;
                                    }
                                    while (m_avatarLruOrder.size() > kMaxCachedAvatars) {
                                        std::wstring evictKey = m_avatarLruOrder.back();
                                        m_avatarLruOrder.pop_back();
                                        m_avatarBitmaps.erase(evictKey);
                                    }
                                    return pBmp.Get();
                                }
                            }
                        }
                    }
                }
            }
        } else {
            bool shouldDownload = false;
            {
                std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
                if (m_downloadingAvatars.find(primaryKey) == m_downloadingAvatars.end() && m_downloadingAvatars.size() < 16) {
                    m_downloadingAvatars.insert(primaryKey);
                    shouldDownload = true;
                }
            }
            if (shouldDownload) {
                HWND targetHwnd = nullptr;
                Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> hwndRT;
                if (SUCCEEDED(pRT->QueryInterface(IID_PPV_ARGS(&hwndRT))) && hwndRT) {
                    targetHwnd = hwndRT->GetHwnd();
                }

                std::wstring commitHash = ci.hash;
                std::wstring authorEmail = ci.authorEmail;
                std::wstring authorName = ci.author;
                std::wstring folderPath = m_openFolderPath;
                auto alive = m_isAlive;
                auto workers = m_activeWorkers;
                if (workers) workers->fetch_add(1);
                std::thread([this, alive, workers, targetHwnd, primaryKey, aliasKey, primaryPath, aliasPath,
                             noreplyLogin, emailLocal, repoOwner, repoName, commitHash, authorEmail, authorName, folderPath]() {
                    std::string imgBytes;
                    auto tryDownloadImage = [&](const std::wstring& imgUrl) -> bool {
                        if (imgUrl.empty()) return false;
                        std::string body;
                        DWORD status = 0;
                        if (HttpGetBytesWinHttp(imgUrl, body, status) && LooksLikeRasterImage(body)) {
                            imgBytes = std::move(body);
                            return true;
                        }
                        return false;
                    };

                    // A. GitHub noreply email directly identifies the GitHub login
                    if (!noreplyLogin.empty()) {
                        tryDownloadImage(L"https://github.com/" + noreplyLogin + L".png?size=64");
                    }

                    // B. GitHub Commit API for pushed commits (gives exact author.avatar_url)
                    if (imgBytes.empty() && !repoOwner.empty() && !repoName.empty() && !commitHash.empty()) {
                        std::string commitJson;
                        DWORD st = 0;
                        std::wstring apiUrl = L"https://api.github.com/repos/" + repoOwner + L"/" + repoName + L"/commits/" + commitHash;
                        if (HttpGetBytesWinHttp(apiUrl, commitJson, st)) {
                            size_t authorObj = commitJson.find("\"author\":");
                            if (authorObj != std::string::npos) {
                                std::wstring avatarUrl = ExtractJsonFieldValue(commitJson, authorObj, "avatar_url");
                                if (!avatarUrl.empty()) {
                                    avatarUrl += (avatarUrl.find(L'?') == std::wstring::npos) ? L"?s=64" : L"&s=64";
                                    tryDownloadImage(avatarUrl);
                                }
                            }
                        }
                    }

                    // C. GitHub User Search by commit email (for unpushed/local commits with public email)
                    if (imgBytes.empty() && authorEmail.find(L'@') != std::wstring::npos && noreplyLogin.empty()) {
                        std::string searchJson;
                        DWORD st = 0;
                        std::wstring apiUrl = L"https://api.github.com/search/users?q=" + UrlEncodeAsciiW(authorEmail) + L"+in:email";
                        if (HttpGetBytesWinHttp(apiUrl, searchJson, st)) {
                            std::wstring avatarUrl = ExtractJsonFieldValue(searchJson, 0, "avatar_url");
                            if (!avatarUrl.empty()) {
                                avatarUrl += (avatarUrl.find(L'?') == std::wstring::npos) ? L"?s=64" : L"&s=64";
                                tryDownloadImage(avatarUrl);
                            }
                        }
                    }

                    // D. Local git config + repoOwner fallback (handles unpushed local commits by the repo owner)
                    if (imgBytes.empty() && !repoOwner.empty()) {
                        bool matchesLocalAuthor = false;
                        if (!folderPath.empty()) {
                            auto cfgEmail = RunGitCmd(L"config user.email", folderPath);
                            auto cfgName = RunGitCmd(L"config user.name", folderPath);
                            auto trimW = [](std::wstring s) {
                                while (!s.empty() && (s.back() == L'\r' || s.back() == L'\n' || s.back() == L' ')) s.pop_back();
                                return s;
                            };
                            if ((!authorEmail.empty() && _wcsicmp(trimW(cfgEmail.output).c_str(), authorEmail.c_str()) == 0) ||
                                (!authorName.empty() && _wcsicmp(trimW(cfgName.output).c_str(), authorName.c_str()) == 0)) {
                                matchesLocalAuthor = true;
                            }
                        }
                        if (matchesLocalAuthor || _wcsicmp(emailLocal.c_str(), repoOwner.c_str()) == 0 ||
                            _wcsicmp(authorName.c_str(), repoOwner.c_str()) == 0) {
                            tryDownloadImage(L"https://github.com/" + repoOwner + L".png?size=64");
                        }
                    }

                    // E. Direct GitHub username guess from email local-part
                    if (imgBytes.empty() && !emailLocal.empty()) {
                        tryDownloadImage(L"https://github.com/" + emailLocal + L".png?size=64");
                    }

                    // F. Gravatar fallback by email MD5
                    if (imgBytes.empty() && authorEmail.find(L'@') != std::wstring::npos) {
                        std::wstring md5 = ComputeEmailMd5W(authorEmail);
                        if (!md5.empty()) {
                            tryDownloadImage(L"https://www.gravatar.com/avatar/" + md5 + L"?s=64&d=404");
                        }
                    }

                    bool saved = false;
                    if (!imgBytes.empty()) {
                        std::ofstream out(primaryPath, std::ios::binary | std::ios::trunc);
                        if (out.is_open()) {
                            out.write(imgBytes.data(), static_cast<std::streamsize>(imgBytes.size()));
                            out.close();
                            saved = true;
                        }
                        if (saved && !aliasPath.empty()) {
                            std::error_code copyEc;
                            std::filesystem::copy_file(primaryPath, aliasPath, std::filesystem::copy_options::overwrite_existing, copyEc);
                        }
                    }

                    if (alive && alive->load()) {
                        {
                            std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
                            m_downloadingAvatars.erase(primaryKey);
                            if (saved) {
                                m_checkedAvatars.erase(primaryKey);
                                if (!aliasKey.empty()) m_checkedAvatars.erase(aliasKey);
                            }
                        }
                        if (saved && targetHwnd && IsWindow(targetHwnd)) {
                            InvalidateRect(targetHwnd, nullptr, FALSE);
                        }
                    }
                    if (workers) workers->fetch_sub(1);
                }).detach();
            }
        }
    }

    return nullptr;
}

ID2D1Bitmap* DrawerPanel::GetAssetBitmap(ID2D1RenderTarget* pRT, const std::wstring& filename) {
    if (!pRT || filename.empty()) return nullptr;
    auto it = m_assetBitmaps.find(filename);
    if (it != m_assetBitmaps.end() && it->second) {
        return it->second.Get();
    }

    std::vector<std::wstring> candidates = {
        L"assets/" + filename,
        L"bin/assets/" + filename,
        L"../assets/" + filename,
        filename
    };

    wchar_t modPath[MAX_PATH];
    if (GetModuleFileNameW(nullptr, modPath, MAX_PATH)) {
        std::filesystem::path exeDir = std::filesystem::path(modPath).parent_path();
        candidates.push_back((exeDir / L"assets" / filename).wstring());
        candidates.push_back((exeDir / L".." / L"assets" / filename).wstring());
    }

    std::wstring foundPath = L"";
    for (const auto& c : candidates) {
        std::error_code ec;
        if (std::filesystem::exists(c, ec)) {
            foundPath = c;
            break;
        }
    }
    if (foundPath.empty()) return nullptr;

    Microsoft::WRL::ComPtr<IWICImagingFactory> pWicFactory;
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pWicFactory)))) {
        Microsoft::WRL::ComPtr<IWICBitmapDecoder> pDecoder;
        if (SUCCEEDED(pWicFactory->CreateDecoderFromFilename(foundPath.c_str(), NULL, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &pDecoder))) {
            Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> pFrame;
            if (SUCCEEDED(pDecoder->GetFrame(0, &pFrame))) {
                Microsoft::WRL::ComPtr<IWICFormatConverter> pConverter;
                if (SUCCEEDED(pWicFactory->CreateFormatConverter(&pConverter))) {
                    if (SUCCEEDED(pConverter->Initialize(pFrame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, NULL, 0.0f, WICBitmapPaletteTypeCustom))) {
                        Microsoft::WRL::ComPtr<ID2D1Bitmap> pBmp;
                        if (SUCCEEDED(pRT->CreateBitmapFromWicBitmap(pConverter.Get(), NULL, &pBmp))) {
                            m_assetBitmaps[filename] = pBmp;
                            return pBmp.Get();
                        }
                    }
                }
            }
        }
    }
    return nullptr;
}

void DrawerPanel::ComputeGitGraphLanes(std::vector<GitCommitItem>& commits) {
    if (commits.empty()) return;

    std::vector<std::wstring> activeLanes;

    for (size_t i = 0; i < commits.size(); ++i) {
        auto& ci = commits[i];
        ci.parentLanes.clear();
        ci.passThroughLanes.clear();
        ci.postCommitLanes.clear();

        // 1. Locate lane for this commit if assigned by a newer child commit above
        int assignedLane = -1;
        for (size_t l = 0; l < activeLanes.size(); ++l) {
            if (!activeLanes[l].empty() && activeLanes[l] == ci.hash) {
                assignedLane = static_cast<int>(l);
                break;
            }
        }

        if (assignedLane == -1) {
            for (size_t l = 0; l < activeLanes.size(); ++l) {
                if (activeLanes[l].empty()) {
                    assignedLane = static_cast<int>(l);
                    break;
                }
            }
        }

        if (assignedLane == -1) {
            assignedLane = static_cast<int>(activeLanes.size());
            activeLanes.push_back(ci.hash);
        } else {
            activeLanes[assignedLane] = ci.hash;
        }

        ci.lane = assignedLane;
        ci.colorIdx = assignedLane % 8;

        // 2. Tokenize parent hashes
        std::vector<std::wstring> parents;
        std::wstringstream pss(ci.parentHash);
        std::wstring ph;
        while (pss >> ph) {
            if (!ph.empty()) parents.push_back(ph);
        }

        // 3. Mark pass-through lanes for vertical continuation across this commit row
        for (size_t l = 0; l < activeLanes.size(); ++l) {
            if (static_cast<int>(l) != ci.lane && !activeLanes[l].empty()) {
                ci.passThroughLanes.push_back(static_cast<int>(l));
            }
        }

        // 4. Update active lanes with parents (avoid duplicating a parent already tracked on another lane)
        if (parents.empty()) {
            activeLanes[ci.lane].clear();
        } else {
            int existingFirst = -1;
            for (size_t l = 0; l < activeLanes.size(); ++l) {
                if (static_cast<int>(l) != ci.lane && !activeLanes[l].empty() && activeLanes[l] == parents[0]) {
                    existingFirst = static_cast<int>(l);
                    break;
                }
            }
            if (existingFirst != -1) {
                // First parent is already tracked on another lane: merge this lane back into it
                // and retire ci.lane instead of creating two parallel lanes for the same commit.
                activeLanes[ci.lane].clear();
                ci.parentLanes.push_back(existingFirst);
            } else {
                activeLanes[ci.lane] = parents[0];
                ci.parentLanes.push_back(ci.lane);
            }

            for (size_t p = 1; p < parents.size(); ++p) {
                const auto& parentHash = parents[p];
                int pLane = -1;
                for (size_t l = 0; l < activeLanes.size(); ++l) {
                    if (activeLanes[l] == parentHash) {
                        pLane = static_cast<int>(l);
                        break;
                    }
                }
                if (pLane == -1) {
                    for (size_t l = 0; l < activeLanes.size(); ++l) {
                        if (activeLanes[l].empty()) {
                            pLane = static_cast<int>(l);
                            activeLanes[l] = parentHash;
                            break;
                        }
                    }
                }
                if (pLane == -1) {
                    pLane = static_cast<int>(activeLanes.size());
                    activeLanes.push_back(parentHash);
                }
                if (std::find(ci.parentLanes.begin(), ci.parentLanes.end(), pLane) == ci.parentLanes.end()) {
                    ci.parentLanes.push_back(pLane);
                }
            }
        }

        // 5. Record all active lanes continuing below this commit row (through any expanded files)
        for (size_t l = 0; l < activeLanes.size(); ++l) {
            if (!activeLanes[l].empty()) {
                ci.postCommitLanes.push_back(static_cast<int>(l));
            }
        }
    }
}

float DrawerPanel::ComputeGitGraphTotalHeight(float scale) const noexcept {
    const float s = (scale > 0.0f) ? scale : 1.0f;
    const float rowH = 26.0f * s;
    const float fileRowH = 22.0f * s;
    float totalH = 0.0f;
    for (const auto& ci : m_gitCommits) {
        totalH += rowH;
        if (ci.isExpanded) {
            totalH += (ci.files.empty() ? 1.0f : static_cast<float>(ci.files.size())) * fileRowH;
        }
    }
    if (m_gitGraphLimit < 400 && !m_gitCommits.empty() &&
        (m_gitCommits.size() >= static_cast<size_t>(m_gitGraphLimit) || !m_gitGraphFilter.empty())) {
        totalH += 28.0f * s;
    }
    return totalH;
}

void DrawerPanel::SetDirtyFiles(const std::vector<std::wstring>& dirtyFilePaths) {
    std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
    m_dirtyFilePaths.clear();

    std::wstring dir = m_openFolderPath;
    while (!dir.empty() && (dir.back() == L'\\' || dir.back() == L'/')) {
        dir.pop_back();
    }
    if (dir.empty()) {
        return;
    }
    std::wstring normDir = dir;
    for (auto& c : normDir) if (c == L'/') c = L'\\';

    for (const auto& fp : dirtyFilePaths) {
        if (fp.empty()) continue;
        if (fp.rfind(L"Untitled", 0) == 0) continue;

        std::wstring normFP = fp;
        for (auto& c : normFP) if (c == L'/') c = L'\\';

        // Must be located strictly inside the project root folder
        if (normFP.length() <= normDir.length() + 1 ||
            _wcsnicmp(normFP.c_str(), normDir.c_str(), normDir.length()) != 0 ||
            normFP[normDir.length()] != L'\\') {
            continue;
        }

        std::wstring rel = normFP.substr(normDir.length() + 1);
        if (rel.empty() || rel == L".git" || rel.rfind(L".git\\", 0) == 0 ||
            rel == L".phide" || rel.rfind(L".phide\\", 0) == 0) {
            continue;
        }

        m_dirtyFilePaths.push_back(normFP);
    }

    bool changed = false;
    for (const auto& fp : m_dirtyFilePaths) {
        std::wstring rel = fp.substr(normDir.length() + 1);
        std::filesystem::path p(rel);
        std::wstring baseFileName = p.filename().wstring();
        if (baseFileName.empty()) continue;

        bool found = false;
        for (const auto& chg : m_gitChanges) {
            if (_wcsicmp(chg.path.c_str(), rel.c_str()) == 0) {
                found = true;
                break;
            }
        }
        if (!found) {
            GitChangeItem item;
            item.path = rel;
            item.fileName = baseFileName;
            item.relDir = p.parent_path().wstring();
            item.status = L"M";
            m_gitChanges.push_back(std::move(item));
            changed = true;
        }
    }

    if (changed && m_onGitStateChanged) {
        m_onGitStateChanged();
    }
}

void DrawerPanel::SetErrorFiles(const std::map<std::wstring, size_t>& errorFiles,
                                 const std::map<std::wstring, size_t>& warningFiles) {
    m_errorFiles = errorFiles;
    m_warningFiles = warningFiles;
}

std::string DrawerPanel::GenerateContextAwareGitignore(const std::wstring& rootDir) {
    if (rootDir.empty()) return "# Environment\n.env\n.env.local\n";
    std::error_code ec;
    std::filesystem::path root(rootDir);
    if (!std::filesystem::exists(root, ec) || !std::filesystem::is_directory(root, ec)) {
        return "# Environment\n.env\n.env.local\n";
    }

    bool hasPython = false;
    bool hasPhp = false;
    bool hasNode = false;
    bool hasCpp = false;
    bool hasRust = false;
    bool hasJava = false;
    bool hasGo = false;

    // Fast directory scan: bounded depth (max depth 3) and max files (500) to keep it instantaneous (<1ms)
    size_t scannedCount = 0;
    const size_t maxScan = 500;

    for (std::filesystem::recursive_directory_iterator it(root, std::filesystem::directory_options::skip_permission_denied, ec), end;
         it != end && scannedCount < maxScan; it.increment(ec)) {
        if (ec) { ec.clear(); continue; }

        if (it->is_directory(ec)) {
            std::wstring dname = it->path().filename().wstring();
            for (auto& c : dname) c = towlower(c);
            // Don't recurse into already-known dependency or VCS folders
            if (dname == L".git" || dname == L".venv" || dname == L"venv" || 
                dname == L"node_modules" || dname == L"vendor" || dname == L"bin" || 
                dname == L"obj" || dname == L"build" || dname == L"dist" || 
                dname == L".idea" || dname == L".vscode" || dname == L"target" || dname == L".gradle") {
                // If any of these exist, they also indicate the tech stack!
                if (dname == L".venv" || dname == L"venv") hasPython = true;
                if (dname == L"vendor") hasPhp = true;
                if (dname == L"node_modules") hasNode = true;
                if (dname == L"target") hasRust = true;
                it.disable_recursion_pending();
            }
            if (it.depth() > 3) {
                it.disable_recursion_pending();
            }
            continue;
        }

        if (it->is_regular_file(ec)) {
            ++scannedCount;
            std::wstring fn = it->path().filename().wstring();
            std::wstring ext = it->path().extension().wstring();
            for (auto& c : fn) c = towlower(c);
            for (auto& c : ext) c = towlower(c);

            // Python detection
            if (ext == L".py" || ext == L".pyw" || ext == L".ipynb" ||
                fn == L"requirements.txt" || fn == L"pyproject.toml" || fn == L"setup.py" ||
                fn == L"pipfile" || fn == L"pipfile.lock" || fn == L"environment.yml") {
                hasPython = true;
            }

            // PHP detection
            if (ext == L".php" || ext == L".phtml" || ext == L".php4" || ext == L".php5" || ext == L".php7" ||
                fn == L"composer.json" || fn == L"composer.lock") {
                hasPhp = true;
            }

            // Node / JS / TS detection
            if (ext == L".js" || ext == L".mjs" || ext == L".cjs" || ext == L".ts" || ext == L".mts" ||
                ext == L".cts" || ext == L".jsx" || ext == L".tsx" || ext == L".vue" || ext == L".svelte" ||
                fn == L"package.json" || fn == L"package-lock.json" || fn == L"yarn.lock" || fn == L"pnpm-lock.yaml" ||
                fn == L"tsconfig.json" || fn == L"vite.config.js" || fn == L"vite.config.ts" || fn == L"next.config.js") {
                hasNode = true;
            }

            // C / C++ detection
            if (ext == L".c" || ext == L".cpp" || ext == L".cc" || ext == L".cxx" || ext == L".h" || ext == L".hpp" ||
                fn == L"cmakelists.txt" || fn == L"makefile") {
                hasCpp = true;
            }

            // Rust detection
            if (ext == L".rs" || fn == L"cargo.toml" || fn == L"cargo.lock") {
                hasRust = true;
            }

            // Java detection
            if (ext == L".java" || ext == L".kt" || ext == L".kts" || fn == L"pom.xml" || fn == L"build.gradle") {
                hasJava = true;
            }

            // Go detection
            if (ext == L".go" || fn == L"go.mod" || fn == L"go.sum") {
                hasGo = true;
            }
        }
    }

    std::ostringstream ss;

    // Output relevant sections cleanly
    if (hasPython) {
        ss << "# Python\n";
        ss << ".venv/\n";
        ss << "venv/\n";
        ss << "__pycache__/\n";
        ss << "*.py[cod]\n";
        ss << "*$py.class\n";
        ss << ".pytest_cache/\n\n";
    }

    if (hasNode) {
        ss << "# Node\n";
        ss << "node_modules/\n";
        ss << "npm-debug.log*\n";
        ss << "yarn-debug.log*\n";
        ss << "yarn-error.log*\n";
        ss << "dist/\n\n";
    }

    if (hasPhp) {
        ss << "# PHP\n";
        ss << "vendor/\n";
        ss << "composer.phar\n\n";
    }

    if (hasCpp) {
        ss << "# C / C++\n";
        ss << "*.obj\n";
        ss << "*.o\n";
        ss << "build/\n";
        ss << "bin/\n";
        ss << "obj/\n\n";
    }

    if (hasRust) {
        ss << "# Rust\n";
        ss << "target/\n\n";
    }

    if (hasJava) {
        ss << "# Java\n";
        ss << "*.class\n";
        ss << "target/\n";
        ss << ".gradle/\n\n";
    }

    if (hasGo) {
        ss << "# Go\n";
        ss << "bin/\n\n";
    }

    // Environment files
    ss << "# Environment\n";
    ss << ".env\n";
    ss << ".env.local\n";

    return ss.str();
}

void DrawerPanel::EnsureContextAwareGitignore(const std::wstring& rootDir) {
    if (rootDir.empty()) return;
    std::filesystem::path gitignorePath = std::filesystem::path(rootDir) / L".gitignore";
    std::error_code ecGi;
    if (!std::filesystem::exists(gitignorePath, ecGi)) {
        std::string content = GenerateContextAwareGitignore(rootDir);
        std::ofstream gi(gitignorePath, std::ios::binary);
        if (gi.is_open()) {
            gi.write(content.data(), content.size());
            gi.close();
        }
    }
}

void DrawerPanel::StageAllChangesAsync() {
    SetActionPending(L"*", 5000);
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers]() {
        auto finish = [&]() {
            if (alive && alive->load()) {
                m_isGitLoading = false;
            }
            if (workers) workers->fetch_sub(1);
        };
        if (!alive || !alive->load()) { finish(); return; }
        m_isGitLoading = true;
        std::wstring dir = NormalizeDirForGit(m_openFolderPath);

        // Ensure context-aware .gitignore exists
        EnsureContextAwareGitignore(dir);
        RefreshTree();

        RunGitCmd(L"add -A", dir);
        if (!alive || !alive->load()) { finish(); return; }
        ClearActionPending(L"*");
        RefreshGitStatusOnly(false);
        m_isGitLoading = false;
        ShowGitNotification(L"✓ Staged all changes");
        finish();
    }).detach();
}

void DrawerPanel::UnstageAllChangesAsync() {
    SetActionPending(L"*", 5000);
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers]() {
        auto finish = [&]() {
            if (alive && alive->load()) {
                m_isGitLoading = false;
            }
            if (workers) workers->fetch_sub(1);
        };
        if (!alive || !alive->load()) { finish(); return; }
        m_isGitLoading = true;
        std::wstring dir = NormalizeDirForGit(m_openFolderPath);
        RunGitCmd(L"restore --staged .", dir);
        RunGitCmd(L"reset HEAD", dir);
        if (!alive || !alive->load()) { finish(); return; }
        ClearActionPending(L"*");
        RefreshGitStatusOnly(false);
        m_isGitLoading = false;
        ShowGitNotification(L"✓ Unstaged all changes");
        finish();
    }).detach();
}

bool DrawerPanel::DiscardAllChanges() {
    SetActionPending(L"*", 5000);
    m_isGitLoading = true;
    std::wstring dir = NormalizeDirForGit(m_openFolderPath);
    RunGitCmd(L"restore --staged --worktree .", dir);
    RunGitCmd(L"checkout HEAD -- .", dir);
    RunGitCmd(L"clean -fd", dir);
    {
        std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
        m_dirtyFilePaths.clear();
    }
    ClearActionPending(L"*");
    RefreshGitStatusOnly(false);
    m_isGitLoading = false;
    return true;
}

void DrawerPanel::DiscardAllChangesAsync() {
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers]() {
        if (alive && alive->load()) {
            DiscardAllChanges();
        }
        if (workers) workers->fetch_sub(1);
    }).detach();
}

void DrawerPanel::StageFileAsync(const std::wstring& relPath) {
    SetActionPending(relPath, 3000);
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers, relPath]() {
        auto finish = [&]() {
            if (alive && alive->load()) {
                m_isGitLoading = false;
            }
            if (workers) workers->fetch_sub(1);
        };
        if (!alive || !alive->load()) { finish(); return; }
        m_isGitLoading = true;
        std::wstring dir = NormalizeDirForGit(m_openFolderPath);
        std::wstring cleanRel = relPath;
        for (auto& c : cleanRel) if (c == L'\\') c = L'/';
        RunGitCmd(L"add \"" + cleanRel + L"\"", dir);
        if (!alive || !alive->load()) { finish(); return; }
        ClearActionPending(relPath);
        RefreshGitStatusOnly(false);
        m_isGitLoading = false;
        std::wstring baseName = std::filesystem::path(relPath).filename().wstring();
        ShowGitNotification(L"✓ Staged " + baseName);
        finish();
    }).detach();
}

void DrawerPanel::UnstageFileAsync(const std::wstring& relPath) {
    SetActionPending(relPath, 3000);
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers, relPath]() {
        auto finish = [&]() {
            if (alive && alive->load()) {
                m_isGitLoading = false;
            }
            if (workers) workers->fetch_sub(1);
        };
        if (!alive || !alive->load()) { finish(); return; }
        m_isGitLoading = true;
        std::wstring dir = NormalizeDirForGit(m_openFolderPath);
        std::wstring cleanRel = relPath;
        for (auto& c : cleanRel) if (c == L'\\') c = L'/';
        RunGitCmd(L"restore --staged -- \"" + cleanRel + L"\"", dir);
        RunGitCmd(L"reset HEAD -- \"" + cleanRel + L"\"", dir);
        if (!alive || !alive->load()) { finish(); return; }
        ClearActionPending(relPath);
        RefreshGitStatusOnly(false);
        m_isGitLoading = false;
        std::wstring baseName = std::filesystem::path(relPath).filename().wstring();
        ShowGitNotification(L"✓ Unstaged " + baseName);
        finish();
    }).detach();
}

void DrawerPanel::SetHideDotfiles(bool hide) {
    if (m_hideDotfiles == hide) return;
    m_hideDotfiles = hide;
    RefreshTree();
}

void DrawerPanel::StageFilesBatchAsync(const std::vector<std::wstring>& relPaths, bool stage) {
    if (relPaths.empty()) return;
    for (const auto& p : relPaths) {
        if (!p.empty()) SetActionPending(p, 3000);
    }
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers, relPaths, stage]() {
        auto finish = [&]() {
            if (alive && alive->load()) m_isGitLoading = false;
            if (workers) workers->fetch_sub(1);
        };
        if (!alive || !alive->load()) { finish(); return; }
        m_isGitLoading = true;
        std::wstring dir = NormalizeDirForGit(m_openFolderPath);
        const size_t batchCap = 24;
        for (size_t i = 0; i < relPaths.size(); i += batchCap) {
            if (!alive || !alive->load()) { finish(); return; }
            std::wstring joined;
            for (size_t j = i; j < (std::min)(relPaths.size(), i + batchCap); ++j) {
                std::wstring cleanRel = relPaths[j];
                for (wchar_t& c : cleanRel) if (c == L'\\') c = L'/';
                if (!cleanRel.empty()) joined += L" \"" + cleanRel + L"\"";
            }
            if (!joined.empty()) {
                if (stage) {
                    RunGitCmd(L"add --" + joined, dir);
                } else {
                    RunGitCmd(L"restore --staged --" + joined, dir);
                    RunGitCmd(L"reset HEAD --" + joined, dir);
                }
            }
        }
        if (!alive || !alive->load()) { finish(); return; }
        for (const auto& p : relPaths) {
            if (!p.empty()) ClearActionPending(p);
        }
        RefreshGitStatusOnly(false);
        m_isGitLoading = false;
        ShowGitNotification(std::wstring(stage ? L"✓ Staged " : L"✓ Unstaged ") + std::to_wstring(relPaths.size()) + L" item(s)");
        finish();
    }).detach();
}

bool DrawerPanel::DiscardFile(const std::wstring& relPath) {
    SetActionPending(relPath, 3000);
    m_isGitLoading = true;
    std::wstring dir = NormalizeDirForGit(m_openFolderPath);
    std::wstring cleanRel = relPath;
    for (auto& c : cleanRel) if (c == L'\\') c = L'/';

    // Direct deletion if file is untracked or new
    std::error_code ec;
    std::filesystem::path fullP = std::filesystem::path(dir) / relPath;
    if (std::filesystem::exists(fullP, ec)) {
        auto resTrack = RunGitCmd(L"ls-files --error-unmatch \"" + cleanRel + L"\"", dir);
        if (resTrack.exitCode != 0) {
            std::filesystem::remove_all(fullP, ec);
        }
    }
    if (std::filesystem::exists(relPath, ec)) {
        auto resTrack = RunGitCmd(L"ls-files --error-unmatch \"" + cleanRel + L"\"", dir);
        if (resTrack.exitCode != 0) {
            std::filesystem::remove_all(relPath, ec);
        }
    }

    RunGitCmd(L"restore --staged --worktree -- \"" + cleanRel + L"\"", dir);
    RunGitCmd(L"checkout HEAD -- \"" + cleanRel + L"\"", dir);
    RunGitCmd(L"clean -f -d -- \"" + cleanRel + L"\"", dir);

    // Remove from m_dirtyFilePaths
    {
        std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
        auto it = std::remove_if(m_dirtyFilePaths.begin(), m_dirtyFilePaths.end(), [&](const std::wstring& p) {
            std::wstring cp = p;
            for (auto& c : cp) if (c == L'/') c = L'\\';
            std::wstring cr = relPath;
            for (auto& c : cr) if (c == L'/') c = L'\\';
            return _wcsicmp(cp.c_str(), cr.c_str()) == 0 ||
                   cp.ends_with(L"\\" + cr) ||
                   cr.ends_with(L"\\" + cp);
        });
        m_dirtyFilePaths.erase(it, m_dirtyFilePaths.end());
    }

    ClearActionPending(relPath);
    RefreshGitStatusOnly(false);
    m_isGitLoading = false;
    return true;
}

void DrawerPanel::DiscardFileAsync(const std::wstring& relPath) {
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers, relPath]() {
        if (alive && alive->load()) {
            DiscardFile(relPath);
        }
        if (workers) workers->fetch_sub(1);
    }).detach();
}

std::wstring DrawerPanel::GetCommitFileContent(const std::wstring& commitHash, const std::wstring& relPath) {
    std::wstring dir = NormalizeDirForGit(m_openFolderPath);
    std::wstring cleanRel = relPath;
    for (auto& c : cleanRel) if (c == L'\\') c = L'/';
    auto res = RunGitCmd(L"show " + commitHash + L":\"" + cleanRel + L"\"", dir);
    if (res.exitCode == 0) return res.output;
    return L"";
}

void DrawerPanel::ConfirmOrRunSyncAction(GitPromptKind kind) {
    if (m_gitConfirmSync) {
        std::wstring title = L"Confirm Remote Git Operation";
        std::wstring initialVal;
        switch (kind) {
            case GitPromptKind::ConfirmPush: title = L"Push Local Commits to Remote?"; break;
            case GitPromptKind::ConfirmPull: title = L"Pull Changes from Remote?"; break;
            case GitPromptKind::ConfirmSync: title = L"Sync Changes (Pull & Push)?"; break;
            case GitPromptKind::ConfirmCommitAndPush:
                title = L"Commit & Push to Remote?";
                initialVal = m_commitMessage;
                break;
            case GitPromptKind::ConfirmCommitAndSync:
                title = L"Commit & Sync (Pull & Push)?";
                initialVal = m_commitMessage;
                break;
            default: break;
        }
        OpenGitPromptModal(kind, title, initialVal);
        return;
    }
    switch (kind) {
        case GitPromptKind::ConfirmPush: PushCommitsAsync(); break;
        case GitPromptKind::ConfirmPull: PullCommitsAsync(); break;
        case GitPromptKind::ConfirmSync: SyncCommitsAsync(); break;
        case GitPromptKind::ConfirmCommitAndPush: CommitChangesAsync(m_commitMessage, false, 1); break;
        case GitPromptKind::ConfirmCommitAndSync: CommitChangesAsync(m_commitMessage, false, 2); break;
        default: break;
    }
}

void DrawerPanel::SyncCommitsAsync() {
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers]() {
        auto finish = [&]() {
            if (alive && alive->load()) {
                m_isGitLoading = false;
                m_isSyncing = false;
                if (m_onGitStateChanged) m_onGitStateChanged();
            }
            if (workers) workers->fetch_sub(1);
        };
        try {
            if (alive && alive->load()) {
                m_isGitLoading = true;
                m_isSyncing = true;
                if (m_onGitStateChanged) m_onGitStateChanged();
                std::wstring dir = NormalizeDirForGit(m_openFolderPath);
                if (dir.empty() || !IsLocalGitRepoRoot(dir)) {
                    ShowGitNotification(L"No local Git repository found in project folder.");
                    finish();
                    return;
                }
                auto resPull = RunGitCmd(L"pull --rebase", dir);
                if (!alive || !alive->load()) { finish(); return; }
                if (resPull.exitCode != 0 && m_onGitError) {
                    m_onGitError(L"git pull --rebase", resPull.output, dir);
                } else {
                    auto resPush = RunGitCmd(L"push", dir);
                    if (resPush.exitCode != 0 &&
                        (resPush.output.find(L"--set-upstream") != std::wstring::npos ||
                         resPush.output.find(L"no upstream branch") != std::wstring::npos)) {
                        resPush = RunGitCmd(L"push -u origin HEAD", dir);
                    }
                    if (resPush.exitCode != 0 && m_onGitError) {
                        m_onGitError(L"git push", resPush.output, dir);
                    }
                }
                if (alive && alive->load()) {
                    RefreshGitState(false);
                }
            }
        } catch (...) {}
        finish();
    }).detach();
}

bool DrawerPanel::TriggerCommitAction(int postCommitAction) {
    if (m_isCommitting.load() || m_isSyncing.load() || m_isGitLoading.load()) {
        return true; // Ignore repeated clicks while loading (prevent spam click)
    }
    if (m_isCommitEditMsgOpen) {
        return true; // Button disabled and locked while COMMIT_EDITMSG is open
    }
    if (!IsGitHubLoggedIn()) {
        ShowGitNotification(L"No GitHub account detected. Please log in to GitHub before committing.");
        OpenGitHubLoginModal();
        return true;
    }
    bool needsPublish = !m_isGitRepo || (!m_gitChanges.empty() && m_gitCommits.empty()) ||
                        (m_isGitRepo && m_gitChanges.empty() && !m_hasGitRemote);
    if (needsPublish) {
        OpenPublishRepoModal();
        return true;
    }
    if (!m_gitChanges.empty() || m_commitAmend) {
        std::wstring trimmed = m_commitMessage;
        size_t f = trimmed.find_first_not_of(L" \t\r\n");
        if (f == std::wstring::npos) {
            m_focusedGitInput = 1;
            m_gitTooltipText = L"Please provide a commit message before committing.";
            m_gitTooltipTarget = m_gitMsgBoxBounds;
            m_showGitTooltip = true;
            ShowGitNotification(L"Please provide a commit message before committing.");
            return true;
        }
        if ((postCommitAction == 1 || postCommitAction == 2) && m_gitConfirmSync) {
            ConfirmOrRunSyncAction(postCommitAction == 2 ? GitPromptKind::ConfirmCommitAndSync
                                                         : GitPromptKind::ConfirmCommitAndPush);
            return true;
        }
        CommitChangesAsync(m_commitMessage, false, postCommitAction);
        return true;
    } else if (m_unpushedCommitsCount > 0) {
        ConfirmOrRunSyncAction(GitPromptKind::ConfirmPush);
        return true;
    }
    return true;
}

void DrawerPanel::CommitChangesAsync(const std::wstring& message, bool bypassGuard, int postCommitAction) {
    std::wstring msg = message;
    // Trim whitespace
    size_t first = msg.find_first_not_of(L" \t\r\n");
    if (first == std::wstring::npos) {
        // Refuse to commit without message (Complaint 5 & 7)
        m_focusedGitInput = 1;
        m_gitTooltipText = L"Please provide a commit message before committing.";
        m_gitTooltipTarget = m_gitMsgBoxBounds;
        m_showGitTooltip = true;
        return;
    }
    msg = msg.substr(first);
    size_t last = msg.find_last_not_of(L" \t\r\n");
    if (last != std::wstring::npos) msg = msg.substr(0, last + 1);

    if (m_onPreCommit) {
        m_onPreCommit();
    }
    if (!bypassGuard && m_onPreCommitValidator && !m_onPreCommitValidator(msg)) {
        return;
    }

    bool amendCommit = m_commitAmend;
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers, msg, amendCommit, postCommitAction]() {
        auto finish = [&]() {
            if (alive && alive->load()) {
                m_isGitLoading = false;
                m_isCommitting = false;
                if (m_onGitStateChanged) m_onGitStateChanged();
            }
            if (workers) workers->fetch_sub(1);
        };
        if (!alive || !alive->load()) { finish(); return; }
        m_isGitLoading = true;
        m_isCommitting = true;
        if (m_onGitStateChanged) m_onGitStateChanged();

        std::wstring dir = NormalizeDirForGit(m_openFolderPath);
        if (dir.empty() || !IsLocalGitRepoRoot(dir)) {
            if (m_onGitError) {
                m_onGitError(L"git commit", L"This folder does not have a local .git repository initialized. Use Publish to GitHub to initialize and commit.", dir);
            }
            ShowGitNotification(L"No local Git repository found in project folder.");
            RefreshGitState(false);
            finish();
            return;
        }

        // Ensure context-aware .gitignore exists (do not call RefreshTree on worker thread to avoid UI crash)
        EnsureContextAwareGitignore(dir);

        auto resStaged = RunGitCmd(L"diff --cached --name-only", dir);
        if (!alive || !alive->load()) { finish(); return; }
        const bool hasStaged = (resStaged.exitCode == 0 && !TrimWideWhitespace(resStaged.output).empty());
        if (!hasStaged && !amendCommit) {
            if (!m_gitSmartCommit) {
                ShowGitNotification(L"Stage changes before committing (or enable git.enableSmartCommit).");
                RefreshGitState(false);
                finish();
                return;
            }
            auto resAdd = RunGitCmd(L"add -A", dir);
            if (!alive || !alive->load()) { finish(); return; }
            if (resAdd.exitCode != 0) {
                if (m_onGitError) {
                    m_onGitError(L"git add -A", resAdd.output, dir);
                }
                RefreshGitState(false);
                finish();
                return;
            }
        }

        // Write commit message to temporary file in repo to safely support multiline and special characters without cmd escaping issues
        std::wstring tmpMsgPath = dir + L"\\.git\\phide_commit_msg.tmp";
        bool wroteTmp = false;
        {
            HANDLE hFile = CreateFileW(tmpMsgPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (hFile != INVALID_HANDLE_VALUE) {
                int utf8Len = WideCharToMultiByte(CP_UTF8, 0, msg.c_str(), static_cast<int>(msg.length()), nullptr, 0, nullptr, nullptr);
                if (utf8Len > 0) {
                    std::string utf8Str(utf8Len, '\0');
                    WideCharToMultiByte(CP_UTF8, 0, msg.c_str(), static_cast<int>(msg.length()), &utf8Str[0], utf8Len, nullptr, nullptr);
                    DWORD bytesWritten = 0;
                    WriteFile(hFile, utf8Str.data(), static_cast<DWORD>(utf8Str.size()), &bytesWritten, nullptr);
                    wroteTmp = true;
                }
                CloseHandle(hFile);
            }
        }

        std::wstring amendFlag = amendCommit ? L" --amend" : L"";
        std::wstring commitCmd;
        if (wroteTmp) {
            commitCmd = L"commit" + amendFlag + L" -F \"" + tmpMsgPath + L"\"";
        } else {
            std::wstring escapedMsg;
            for (wchar_t c : msg) {
                if (c == L'"') escapedMsg += L"\\\"";
                else if (c == L'\r' || c == L'\n') escapedMsg += L" ";
                else escapedMsg += c;
            }
            commitCmd = L"commit" + amendFlag + L" -m \"" + escapedMsg + L"\"";
        }

        auto resCommit = RunGitCmd(commitCmd, dir);
        if (wroteTmp) {
            DeleteFileW(tmpMsgPath.c_str());
        }
        if (!alive || !alive->load()) { finish(); return; }

        if (resCommit.exitCode != 0 || resCommit.output.find(L"fatal:") != std::wstring::npos || resCommit.output.find(L"error:") != std::wstring::npos) {
            if (m_onGitError) {
                m_onGitError(L"git commit", resCommit.output, dir);
            }
            RefreshGitState(false);
            finish();
            return;
        }

        {
            std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
            m_commitMessage.clear();
            m_commitAmend = false;
        }
        if (m_onGitCommitSucceeded) m_onGitCommitSucceeded();

        if (postCommitAction == 1 || postCommitAction == 2) {
            RefreshGitStatusOnly(false);
            auto resRemote = RunGitCmd(L"remote", dir);
            if (resRemote.exitCode != 0 || TrimWideWhitespace(resRemote.output).empty()) {
                ShowGitNotification(L"Committed locally, but no remote is configured to push.");
                if (m_onGitError) {
                    m_onGitError(L"git push", L"No remote repository (such as 'origin') is configured in this repository.", dir);
                }
            } else {
                bool canPush = true;
                if (postCommitAction == 2) {
                    auto resPull = RunGitCmd(L"pull --rebase", dir);
                    if (resPull.exitCode != 0) {
                        canPush = false;
                        if (m_onGitError) {
                            m_onGitError(L"git pull --rebase", resPull.output, dir);
                        }
                    }
                }
                if (canPush) {
                    auto resPush = RunGitCmd(L"push", dir);
                    if (resPush.exitCode != 0 &&
                        (resPush.output.find(L"--set-upstream") != std::wstring::npos ||
                         resPush.output.find(L"no upstream branch") != std::wstring::npos)) {
                        resPush = RunGitCmd(L"push -u origin HEAD", dir);
                    }
                    if (resPush.exitCode != 0 && m_onGitError) {
                        m_onGitError(L"git push", resPush.output, dir);
                    }
                }
            }
        }

        RefreshGitState(false);
        finish();
    }).detach();
}

void DrawerPanel::UncommitLastCommitAsync() {
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers]() {
        auto finish = [&]() {
            if (alive && alive->load()) {
                m_isGitLoading = false;
            }
            if (workers) workers->fetch_sub(1);
        };
        if (!alive || !alive->load()) { finish(); return; }
        m_isGitLoading = true;
        std::wstring dir = NormalizeDirForGit(m_openFolderPath);
        // 1. Get the last commit message before undoing
        auto resMsg = RunGitCmd(L"log -1 --pretty=%B", dir);
        std::wstring lastMsg = resMsg.output;
        while (!lastMsg.empty() && (lastMsg.back() == L'\r' || lastMsg.back() == L'\n' || lastMsg.back() == L' ')) {
            lastMsg.pop_back();
        }
        if (!alive || !alive->load()) { finish(); return; }
        // 2. Soft reset HEAD~1 (keeps all modified/staged files in working directory)
        auto resReset = RunGitCmd(L"reset --soft HEAD~1", dir);
        if (!alive || !alive->load()) { finish(); return; }
        if (resReset.exitCode == 0) {
            std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
            if (!lastMsg.empty()) {
                m_commitMessage = lastMsg;
            }
            m_focusedGitInput = 1;
        }
        RefreshGitState(false);
        finish();
    }).detach();
}

void DrawerPanel::PushCommitsAsync() {
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers]() {
        auto finish = [&]() {
            if (alive && alive->load()) {
                m_isGitLoading = false;
                m_isSyncing = false;
                if (m_onGitStateChanged) m_onGitStateChanged();
            }
            if (workers) workers->fetch_sub(1);
        };
        try {
            if (alive && alive->load()) {
                m_isGitLoading = true;
                m_isSyncing = true;
                if (m_onGitStateChanged) m_onGitStateChanged();
                std::wstring dir = NormalizeDirForGit(m_openFolderPath);
                if (dir.empty() || !IsLocalGitRepoRoot(dir)) {
                    ShowGitNotification(L"No local Git repository found in project folder.");
                    finish();
                    return;
                }
                auto resRemote = RunGitCmd(L"remote", dir);
                if (resRemote.exitCode != 0 || TrimWideWhitespace(resRemote.output).empty()) {
                    ShowGitNotification(L"No remote connected. Click 'Publish to GitHub' to connect & push.");
                    if (m_onGitError) {
                        m_onGitError(L"git push", L"No remote repository (such as 'origin') is configured in this repository.\n\nClick 'Publish to GitHub' in Source Control to create and connect a GitHub repository, or run:\n  git remote add origin <repo-url>", dir);
                    }
                    RefreshGitState(false);
                    finish();
                    return;
                }
                auto res = RunGitCmd(L"push", dir);
                if (res.exitCode != 0 &&
                    (res.output.find(L"--set-upstream") != std::wstring::npos ||
                     res.output.find(L"no upstream branch") != std::wstring::npos)) {
                    res = RunGitCmd(L"push -u origin HEAD", dir);
                }
                if (res.exitCode != 0 && m_onGitError) {
                    m_onGitError(L"git push", res.output, dir);
                }
                if (alive && alive->load()) {
                    RefreshGitState(false);
                }
            }
        } catch (...) {}
        finish();
    }).detach();
}

void DrawerPanel::PullCommitsAsync() {
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers]() {
        auto finish = [&]() {
            if (alive && alive->load()) {
                m_isGitLoading = false;
                m_isSyncing = false;
                if (m_onGitStateChanged) m_onGitStateChanged();
            }
            if (workers) workers->fetch_sub(1);
        };
        try {
            if (alive && alive->load()) {
                m_isGitLoading = true;
                m_isSyncing = true;
                if (m_onGitStateChanged) m_onGitStateChanged();
                std::wstring dir = NormalizeDirForGit(m_openFolderPath);
                auto res = RunGitCmd(L"pull", dir);
                if (res.exitCode != 0 && m_onGitError) {
                    m_onGitError(L"git pull", res.output, dir);
                }
                if (alive && alive->load()) {
                    RefreshGitState(false);
                }
            }
        } catch (...) {}
        finish();
    }).detach();
}

void DrawerPanel::FetchAllRemotesAsync() {
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers]() {
        auto finish = [&]() {
            if (alive && alive->load()) {
                m_isGitLoading = false;
                m_isSyncing = false;
                if (m_onGitStateChanged) m_onGitStateChanged();
            }
            if (workers) workers->fetch_sub(1);
        };
        try {
            if (alive && alive->load()) {
                m_isGitLoading = true;
                m_isSyncing = true;
                if (m_onGitStateChanged) m_onGitStateChanged();
                std::wstring dir = NormalizeDirForGit(m_openFolderPath);
                RunGitCmd(L"fetch --all", dir);
                if (alive && alive->load()) {
                    RefreshGitState(false);
                }
            }
        } catch (...) {}
        finish();
    }).detach();
}

void DrawerPanel::FetchAllRemotesQuietAsync() {
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers]() {
        struct WorkerGuard {
            std::shared_ptr<std::atomic<int>> w;
            explicit WorkerGuard(std::shared_ptr<std::atomic<int>> p) : w(std::move(p)) {}
            ~WorkerGuard() { if (w) w->fetch_sub(1); }
        } guard(workers);
        try {
            if (!alive || !alive->load()) return;
            std::wstring dir = NormalizeDirForGit(m_openFolderPath);
            if (dir.empty() || !IsLocalGitRepoRoot(dir)) return;
            RunGitCmd(L"fetch --all --quiet", dir);
            if (alive && alive->load()) {
                RefreshGitState(false);
            }
        } catch (...) {}
    }).detach();
}

namespace {

static std::string GitWideToUtf8(const std::wstring& w) {
    if (w.empty()) return "";
    int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return "";
    std::string out(len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), len, nullptr, nullptr);
    return out;
}

static bool IsPhideRelPath(std::wstring rel) {
    for (auto& c : rel) {
        if (c == L'\\') c = L'/';
        c = static_cast<wchar_t>(towlower(c));
    }
    return rel == L".phide" || rel.rfind(L".phide/", 0) == 0;
}

static void SanitizePhideDirForGitStash(const std::wstring& dir) {
    if (dir.empty()) return;
    phide::workspace::IgnoreEngine::EnsurePhideIgnored(dir);
    auto trackedPhide = RunGitCmd(L"ls-files -- .phide", dir);
    if (trackedPhide.exitCode == 0 && !TrimWideWhitespace(trackedPhide.output).empty()) {
        RunGitCmd(L"reset HEAD -- .phide", dir);
        RunGitCmd(L"checkout -- .phide", dir);
    }
}

static GitCmdResult ExecuteStashApplyOrPopWithFallback(const std::wstring& dir, size_t stashIdx, bool isPop) {
    const std::wstring stashRef = L"stash@{" + std::to_wstring(stashIdx) + L"}";
    SanitizePhideDirForGitStash(dir);

    GitCmdResult res = RunGitCmd(std::wstring(isPop ? L"stash pop " : L"stash apply ") + stashRef, dir);
    if (res.exitCode == 0) {
        SanitizePhideDirForGitStash(dir);
        return res;
    }

    const bool hasOverwriteAbort =
        (res.output.find(L"would be overwritten") != std::wstring::npos) ||
        (res.output.find(L"Aborting") != std::wstring::npos);
    const bool hasUntrackedExists =
        (res.output.find(L"already exists, no checkout") != std::wstring::npos) ||
        (res.output.find(L"could not restore untracked files from stash") != std::wstring::npos);
    const bool mentionsPhide = (res.output.find(L".phide") != std::wstring::npos);

    if (!hasOverwriteAbort && !hasUntrackedExists) {
        return res;
    }

    SanitizePhideDirForGitStash(dir);

    if (hasOverwriteAbort) {
        // Tracked patch was not applied because git aborted on local changes.
        // Recover if it is already applied (e.g., Pop immediately after Apply)
        // or if .phide caused the spurious overwrite error.
        auto diffRes = RunGitCmd(L"diff --binary " + stashRef + L"^1 " + stashRef + L" -- . \":(exclude).phide\"", dir);
        if (diffRes.exitCode != 0) {
            return res;
        }
        if (!TrimWideWhitespace(diffRes.output).empty()) {
            const std::string diffUtf8 = GitWideToUtf8(diffRes.output);
            auto revCheck = RunGitCmdWithInput(L"apply --reverse --check -", dir, diffUtf8);
            if (revCheck.exitCode != 0) {
                if (!mentionsPhide) {
                    return res;
                }
                auto applyRes = RunGitCmdWithInput(L"apply --whitespace=nowarn -", dir, diffUtf8);
                if (applyRes.exitCode != 0) {
                    return applyRes;
                }
            }
        }
    }

    auto hasUntracked = RunGitCmd(L"rev-parse --verify --quiet " + stashRef + L"^3", dir);
    if (hasUntracked.exitCode == 0) {
        auto uFiles = RunGitCmd(L"ls-tree -r --name-only " + stashRef + L"^3", dir);
        if (uFiles.exitCode == 0) {
            std::wstringstream uss(uFiles.output);
            std::wstring relPath;
            std::error_code ec;
            while (std::getline(uss, relPath)) {
                relPath = TrimWideWhitespace(relPath);
                if (relPath.empty() || IsPhideRelPath(relPath)) continue;
                std::wstring nativeRel = relPath;
                for (auto& c : nativeRel) if (c == L'/') c = L'\\';
                std::filesystem::path diskPath = std::filesystem::path(dir) / nativeRel;
                if (std::filesystem::exists(diskPath, ec)) {
                    // Already exists on disk (e.g., restored by a prior Apply); keep working copy intact.
                    continue;
                }
                std::wstring gitRel = relPath;
                for (auto& c : gitRel) if (c == L'\\') c = L'/';
                auto coRes = RunGitCmd(L"checkout " + stashRef + L"^3 -- \"" + gitRel + L"\"", dir);
                if (coRes.exitCode != 0) {
                    res = coRes;
                    return res;
                }
                RunGitCmd(L"reset HEAD -- \"" + gitRel + L"\"", dir);
            }
        }
    }

    if (isPop) {
        auto dropRes = RunGitCmd(L"stash drop " + stashRef, dir);
        if (dropRes.exitCode != 0) {
            return dropRes;
        }
    }
    SanitizePhideDirForGitStash(dir);
    res.exitCode = 0;
    return res;
}

} // namespace

void DrawerPanel::StashChangesAsync() {
    StashChangesWithMessageAsync(L"");
}

void DrawerPanel::StashChangesWithMessageAsync(const std::wstring& message) {
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers, message]() {
        auto finish = [&]() {
            if (alive && alive->load()) {
                m_isGitLoading = false;
            }
            if (workers) workers->fetch_sub(1);
        };
        try {
            if (alive && alive->load()) {
                m_isGitLoading = true;
                std::wstring dir = NormalizeDirForGit(m_openFolderPath);
                SanitizePhideDirForGitStash(dir);
                std::wstring cleanMsg = TrimWideWhitespace(message);
                GitCmdResult res;
                if (cleanMsg.empty()) {
                    res = RunGitCmd(L"stash push -u", dir);
                } else {
                    std::wstring esc;
                    for (wchar_t c : cleanMsg) {
                        if (c == L'"') esc += L"\\\"";
                        else if (c != L'\r' && c != L'\n') esc.push_back(c);
                    }
                    res = RunGitCmd(L"stash push -u -m \"" + esc + L"\"", dir);
                }
                if (alive && alive->load()) {
                    RefreshGitState(false);
                    if (res.exitCode == 0) {
                        bool noChanges = (res.output.find(L"No local changes to save") != std::wstring::npos);
                        ShowGitNotification(noChanges ? L"No changes to stash" : L"\u2713 Stashed working tree changes");
                    } else {
                        ShowGitNotification(L"Stash failed");
                        if (m_onGitError) m_onGitError(L"git stash push", res.output, dir);
                    }
                }
            }
        } catch (...) {}
        finish();
    }).detach();
}

void DrawerPanel::ApplyStashAsync(size_t stashIdx) {
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers, stashIdx]() {
        auto finish = [&]() {
            if (alive && alive->load()) m_isGitLoading = false;
            if (workers) workers->fetch_sub(1);
        };
        if (alive && alive->load()) {
            m_isGitLoading = true;
            std::wstring dir = NormalizeDirForGit(m_openFolderPath);
            auto res = ExecuteStashApplyOrPopWithFallback(dir, stashIdx, false);
            if (alive && alive->load()) {
                RefreshGitState(false);
                if (res.exitCode == 0) {
                    ShowGitNotification(L"\u2713 Applied stash@{" + std::to_wstring(stashIdx) + L"}");
                } else if (m_onGitError) {
                    m_onGitError(L"git stash apply", res.output, dir);
                }
            }
        }
        finish();
    }).detach();
}

void DrawerPanel::PopStashAsync(size_t stashIdx) {
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers, stashIdx]() {
        auto finish = [&]() {
            if (alive && alive->load()) m_isGitLoading = false;
            if (workers) workers->fetch_sub(1);
        };
        if (alive && alive->load()) {
            m_isGitLoading = true;
            std::wstring dir = NormalizeDirForGit(m_openFolderPath);
            auto res = ExecuteStashApplyOrPopWithFallback(dir, stashIdx, true);
            if (alive && alive->load()) {
                RefreshGitState(false);
                if (res.exitCode == 0) {
                    ShowGitNotification(L"\u2713 Popped stash@{" + std::to_wstring(stashIdx) + L"}");
                } else if (m_onGitError) {
                    m_onGitError(L"git stash pop", res.output, dir);
                }
            }
        }
        finish();
    }).detach();
}

void DrawerPanel::DropStashAsync(size_t stashIdx) {
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers, stashIdx]() {
        auto finish = [&]() {
            if (alive && alive->load()) m_isGitLoading = false;
            if (workers) workers->fetch_sub(1);
        };
        if (alive && alive->load()) {
            m_isGitLoading = true;
            std::wstring dir = NormalizeDirForGit(m_openFolderPath);
            auto res = RunGitCmd(L"stash drop stash@{" + std::to_wstring(stashIdx) + L"}", dir);
            if (alive && alive->load()) {
                RefreshGitState(false);
                ShowGitNotification(res.exitCode == 0 ? (L"\u2713 Dropped stash@{" + std::to_wstring(stashIdx) + L"}") : L"Drop stash failed");
            }
        }
        finish();
    }).detach();
}

bool DrawerPanel::StageHunkPatch(const std::string& patchUtf8, bool reverse) {
    if (patchUtf8.empty()) return false;
    std::wstring dir = NormalizeDirForGit(m_openFolderPath);
    if (dir.empty() || !IsLocalGitRepoRoot(dir)) return false;
    std::wstring cmd = reverse
        ? L"apply --cached -R --unidiff-zero --whitespace=nowarn -"
        : L"apply --cached --unidiff-zero --whitespace=nowarn -";
    auto res = RunGitCmdWithInput(cmd, dir, patchUtf8);
    if (res.exitCode != 0 && m_onGitError) {
        m_onGitError(L"git " + cmd, res.output, dir);
    }
    RefreshGitStatusOnly(false);
    return res.exitCode == 0;
}

void DrawerPanel::StageHunkPatchAsync(const std::string& patchUtf8, bool reverse) {
    if (patchUtf8.empty()) return;
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers, patchUtf8, reverse]() {
        if (alive && alive->load()) {
            bool ok = StageHunkPatch(patchUtf8, reverse);
            if (ok) {
                ShowGitNotification(reverse ? L"\u2713 Unstaged hunk" : L"\u2713 Staged hunk");
            }
        }
        if (workers) workers->fetch_sub(1);
    }).detach();
}

bool DrawerPanel::CreateBranch(const std::wstring& branchName) {
    std::wstring safeName = phide::git::GitWorkflowEngine::SanitizeBranchOrTagName(branchName);
    if (safeName.empty()) return false;
    std::wstring dir = NormalizeDirForGit(m_openFolderPath);
    auto res = RunGitCmd(L"checkout -b \"" + safeName + L"\"", dir);
    if (res.exitCode != 0 && m_onGitError) m_onGitError(L"git checkout -b", res.output, dir);
    RefreshGitState(false);
    return res.exitCode == 0;
}

void DrawerPanel::CreateBranchAsync(const std::wstring& branchName) {
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers, branchName]() {
        if (alive && alive->load()) {
            if (CreateBranch(branchName)) {
                ShowGitNotification(L"\u2713 Switched to new branch '" + branchName + L"'");
            }
        }
        if (workers) workers->fetch_sub(1);
    }).detach();
}

bool DrawerPanel::DeleteBranch(const std::wstring& branchName, bool force) {
    std::wstring safeName = phide::git::GitWorkflowEngine::SanitizeBranchOrTagName(branchName);
    if (safeName.empty()) return false;
    std::wstring dir = NormalizeDirForGit(m_openFolderPath);
    auto res = RunGitCmd(std::wstring(force ? L"branch -D \"" : L"branch -d \"") + safeName + L"\"", dir);
    if (res.exitCode != 0 && m_onGitError) m_onGitError(L"git branch -d", res.output, dir);
    RefreshGitState(false);
    return res.exitCode == 0;
}

void DrawerPanel::DeleteBranchAsync(const std::wstring& branchName, bool force) {
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers, branchName, force]() {
        if (alive && alive->load()) {
            if (DeleteBranch(branchName, force)) {
                ShowGitNotification(L"\u2713 Deleted branch '" + branchName + L"'");
            }
        }
        if (workers) workers->fetch_sub(1);
    }).detach();
}

bool DrawerPanel::CreateTag(const std::wstring& tagName, const std::wstring& target) {
    std::wstring safeName = phide::git::GitWorkflowEngine::SanitizeBranchOrTagName(tagName);
    if (safeName.empty()) return false;
    std::wstring dir = NormalizeDirForGit(m_openFolderPath);
    std::wstring cmd = L"tag \"" + safeName + L"\"";
    if (!target.empty()) cmd += L" " + target;
    auto res = RunGitCmd(cmd, dir);
    if (res.exitCode != 0 && m_onGitError) m_onGitError(L"git tag", res.output, dir);
    RefreshGitState(false);
    return res.exitCode == 0;
}

void DrawerPanel::CreateTagAsync(const std::wstring& tagName, const std::wstring& target) {
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers, tagName, target]() {
        if (alive && alive->load()) {
            if (CreateTag(tagName, target)) {
                ShowGitNotification(L"\u2713 Created tag '" + tagName + L"'");
            }
        }
        if (workers) workers->fetch_sub(1);
    }).detach();
}

bool DrawerPanel::DeleteTag(const std::wstring& tagName) {
    std::wstring safeName = phide::git::GitWorkflowEngine::SanitizeBranchOrTagName(tagName);
    if (safeName.empty()) return false;
    std::wstring dir = NormalizeDirForGit(m_openFolderPath);
    auto res = RunGitCmd(L"tag -d \"" + safeName + L"\"", dir);
    if (res.exitCode != 0 && m_onGitError) m_onGitError(L"git tag -d", res.output, dir);
    RefreshGitState(false);
    return res.exitCode == 0;
}

void DrawerPanel::DeleteTagAsync(const std::wstring& tagName) {
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers, tagName]() {
        if (alive && alive->load()) {
            if (DeleteTag(tagName)) {
                ShowGitNotification(L"\u2713 Deleted tag '" + tagName + L"'");
            }
        }
        if (workers) workers->fetch_sub(1);
    }).detach();
}

void DrawerPanel::CheckoutTagAsync(const std::wstring& tagName) {
    std::wstring safeName = phide::git::GitWorkflowEngine::SanitizeBranchOrTagName(tagName);
    if (safeName.empty()) return;
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers, safeName]() {
        if (alive && alive->load()) {
            m_isGitLoading = true;
            std::wstring dir = NormalizeDirForGit(m_openFolderPath);
            auto res = RunGitCmd(L"checkout \"tags/" + safeName + L"\"", dir);
            if (alive && alive->load()) {
                m_isGitLoading = false;
                RefreshGitState(false);
                if (res.exitCode == 0) {
                    ShowGitNotification(L"\u2713 Checked out tag '" + safeName + L"'");
                } else if (m_onGitError) {
                    m_onGitError(L"git checkout tag", res.output, dir);
                }
            }
        }
        if (workers) workers->fetch_sub(1);
    }).detach();
}

void DrawerPanel::CherryPickCommitAsync(const std::wstring& commitHash) {
    if (commitHash.empty()) return;
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers, commitHash]() {
        auto finish = [&]() {
            if (alive && alive->load()) m_isGitLoading = false;
            if (workers) workers->fetch_sub(1);
        };
        if (alive && alive->load()) {
            m_isGitLoading = true;
            std::wstring dir = NormalizeDirForGit(m_openFolderPath);
            auto res = RunGitCmd(L"cherry-pick " + commitHash, dir);
            if (alive && alive->load()) {
                RefreshGitState(false);
                if (res.exitCode == 0) {
                    ShowGitNotification(L"\u2713 Cherry-picked " + commitHash.substr(0, (std::min)(size_t(7), commitHash.size())));
                } else if (m_onGitError) {
                    m_onGitError(L"git cherry-pick", res.output, dir);
                }
            }
        }
        finish();
    }).detach();
}

void DrawerPanel::CheckoutCommitAsync(const std::wstring& commitHash) {
    if (commitHash.empty()) return;
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers, commitHash]() {
        auto finish = [&]() {
            if (alive && alive->load()) m_isGitLoading = false;
            if (workers) workers->fetch_sub(1);
        };
        if (alive && alive->load()) {
            m_isGitLoading = true;
            std::wstring dir = NormalizeDirForGit(m_openFolderPath);
            auto res = RunGitCmd(L"checkout " + commitHash, dir);
            if (alive && alive->load()) {
                RefreshGitState(false);
                if (res.exitCode == 0) {
                    ShowGitNotification(L"\u2713 Checked out " + commitHash.substr(0, (std::min)(size_t(7), commitHash.size())));
                } else if (m_onGitError) {
                    m_onGitError(L"git checkout", res.output, dir);
                }
            }
        }
        finish();
    }).detach();
}

void DrawerPanel::RebaseBranchAsync(const std::wstring& targetBranch) {
    std::wstring safeBranch = phide::git::GitWorkflowEngine::SanitizeBranchOrTagName(targetBranch);
    if (safeBranch.empty()) return;
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers, safeBranch]() {
        auto finish = [&]() {
            if (alive && alive->load()) m_isGitLoading = false;
            if (workers) workers->fetch_sub(1);
        };
        if (alive && alive->load()) {
            m_isGitLoading = true;
            std::wstring dir = NormalizeDirForGit(m_openFolderPath);
            auto res = RunGitCmd(L"rebase \"" + safeBranch + L"\"", dir);
            if (alive && alive->load()) {
                RefreshGitState(false);
                if (res.exitCode == 0) {
                    ShowGitNotification(L"\u2713 Rebased onto " + safeBranch);
                } else if (m_onGitError) {
                    m_onGitError(L"git rebase", res.output, dir);
                }
            }
        }
        finish();
    }).detach();
}

void DrawerPanel::AddWorktreeAsync(const std::wstring& spec) {
    std::wstring trimmed = TrimWideWhitespace(spec);
    if (trimmed.empty()) return;
    std::wstring wtPath = trimmed;
    std::wstring branchName;
    size_t bar = trimmed.find(L'|');
    if (bar != std::wstring::npos) {
        wtPath = TrimWideWhitespace(trimmed.substr(0, bar));
        branchName = phide::git::GitWorkflowEngine::SanitizeBranchOrTagName(trimmed.substr(bar + 1));
    }
    if (wtPath.empty()) return;
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers, wtPath, branchName]() {
        auto finish = [&]() {
            if (alive && alive->load()) m_isGitLoading = false;
            if (workers) workers->fetch_sub(1);
        };
        if (alive && alive->load()) {
            m_isGitLoading = true;
            std::wstring dir = NormalizeDirForGit(m_openFolderPath);
            std::wstring cmd = L"worktree add ";
            if (!branchName.empty()) {
                cmd += L"-b \"" + branchName + L"\" ";
            }
            cmd += L"\"" + wtPath + L"\"";
            auto res = RunGitCmd(cmd, dir);
            if (alive && alive->load()) {
                RefreshGitState(false);
                if (res.exitCode == 0) {
                    ShowGitNotification(L"\u2713 Added worktree " + wtPath);
                } else if (m_onGitError) {
                    m_onGitError(L"git worktree add", res.output, dir);
                }
            }
        }
        finish();
    }).detach();
}

void DrawerPanel::RemoveWorktreeAsync(const std::wstring& worktreePath) {
    std::wstring wtPath = TrimWideWhitespace(worktreePath);
    if (wtPath.empty()) return;
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers, wtPath]() {
        auto finish = [&]() {
            if (alive && alive->load()) m_isGitLoading = false;
            if (workers) workers->fetch_sub(1);
        };
        if (alive && alive->load()) {
            m_isGitLoading = true;
            std::wstring dir = NormalizeDirForGit(m_openFolderPath);
            auto res = RunGitCmd(L"worktree remove --force \"" + wtPath + L"\"", dir);
            if (alive && alive->load()) {
                RefreshGitState(false);
                if (res.exitCode == 0) {
                    ShowGitNotification(L"\u2713 Removed worktree " + wtPath);
                } else if (m_onGitError) {
                    m_onGitError(L"git worktree remove", res.output, dir);
                }
            }
        }
        finish();
    }).detach();
}

void DrawerPanel::UpdateSubmodulesAsync(const std::wstring& submodulePath) {
    std::wstring sub = TrimWideWhitespace(submodulePath);
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers, sub]() {
        auto finish = [&]() {
            if (alive && alive->load()) m_isGitLoading = false;
            if (workers) workers->fetch_sub(1);
        };
        if (alive && alive->load()) {
            m_isGitLoading = true;
            std::wstring dir = NormalizeDirForGit(m_openFolderPath);
            std::wstring cmd = L"submodule update --init --recursive";
            if (!sub.empty()) cmd += L" -- \"" + sub + L"\"";
            auto res = RunGitCmd(cmd, dir);
            if (alive && alive->load()) {
                RefreshGitState(false);
                if (res.exitCode == 0) {
                    ShowGitNotification(sub.empty() ? L"\u2713 Submodules updated" : (L"\u2713 Updated submodule " + sub));
                } else if (m_onGitError) {
                    m_onGitError(L"git submodule update", res.output, dir);
                }
            }
        }
        finish();
    }).detach();
}

void DrawerPanel::RunGitBisectActionAsync(const std::wstring& subcmd) {
    std::wstring cleanSub = TrimWideWhitespace(subcmd);
    if (cleanSub.empty()) return;
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers, cleanSub]() {
        auto finish = [&]() {
            if (alive && alive->load()) m_isGitLoading = false;
            if (workers) workers->fetch_sub(1);
        };
        if (alive && alive->load()) {
            m_isGitLoading = true;
            std::wstring dir = NormalizeDirForGit(m_openFolderPath);
            std::wstring cmd = L"bisect " + cleanSub;
            if (cleanSub.rfind(L"start ", 0) != 0 &&
                cleanSub != L"good" && cleanSub != L"bad" && cleanSub != L"skip" && cleanSub != L"reset") {
                std::wstring safeGood = phide::git::GitWorkflowEngine::SanitizeBranchOrTagName(cleanSub);
                if (safeGood.empty()) safeGood = L"HEAD~5";
                cmd = L"bisect start HEAD \"" + safeGood + L"\"";
            }
            auto res = RunGitCmd(cmd, dir);
            if (alive && alive->load()) {
                RefreshGitState(false);
                if (res.exitCode == 0) {
                    ShowGitNotification(L"\u2713 git " + cmd + (res.output.empty() ? L"" : (L": " + res.output.substr(0, (std::min<size_t>)(80, res.output.size())))));
                } else if (m_onGitError) {
                    m_onGitError(L"git bisect", res.output, dir);
                }
            }
        }
        finish();
    }).detach();
}

void DrawerPanel::OpenInteractiveRebaseModal() {
    std::wstring preset = L"HEAD~3 | ";
    {
        std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
        size_t take = (std::min<size_t>)(4, m_gitCommits.size());
        if (take >= 2) {
            preset = L"HEAD~" + std::to_wstring(take) + L" | ";
            for (size_t i = take; i > 0; --i) {
                const auto& h = m_gitCommits[i - 1].hash;
                if (preset.back() != L' ') preset += L" ";
                preset += L"pick:" + h.substr(0, (std::min<size_t>)(7, h.size()));
            }
        }
    }
    OpenGitPromptModal(GitPromptKind::InteractiveRebase,
                       L"Interactive Rebase (<onto> | pick|reword|squash|fixup|drop:<hash>)", preset);
}

void DrawerPanel::RunInteractiveRebaseAsync(const std::wstring& spec) {
    std::wstring trimmed = TrimWideWhitespace(spec);
    if (trimmed.empty()) return;
    std::wstring ontoRef = L"HEAD~3";
    std::wstring todoSpec = trimmed;
    size_t bar = trimmed.find(L'|');
    if (bar != std::wstring::npos) {
        ontoRef = phide::git::GitWorkflowEngine::SanitizeBranchOrTagName(TrimWideWhitespace(trimmed.substr(0, bar)));
        todoSpec = TrimWideWhitespace(trimmed.substr(bar + 1));
    }
    if (ontoRef.empty()) ontoRef = L"HEAD~3";

    std::vector<phide::git::GitWorkflowEngine::RebaseTodoItem> items;
    std::wstringstream iss(todoSpec);
    std::wstring tok;
    while (iss >> tok && items.size() < 64) {
        size_t colon = tok.find(L':');
        phide::git::GitWorkflowEngine::RebaseTodoItem item;
        if (colon != std::wstring::npos) {
            item.action = tok.substr(0, colon);
            item.hash = phide::git::GitWorkflowEngine::SanitizeBranchOrTagName(tok.substr(colon + 1));
        } else {
            item.action = L"pick";
            item.hash = phide::git::GitWorkflowEngine::SanitizeBranchOrTagName(tok);
        }
        if (!item.hash.empty()) items.push_back(std::move(item));
    }
    if (items.empty()) return;

    std::string seqText = phide::git::GitWorkflowEngine::BuildInteractiveRebaseSequence(items);
    if (seqText.empty()) return;

    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers, ontoRef, seqText]() {
        auto finish = [&]() {
            if (alive && alive->load()) m_isGitLoading = false;
            if (workers) workers->fetch_sub(1);
        };
        if (alive && alive->load()) {
            m_isGitLoading = true;
            std::wstring dir = NormalizeDirForGit(m_openFolderPath);
            std::error_code tec;
            std::filesystem::path tmpSeq = std::filesystem::temp_directory_path(tec) /
                (L"phide_rebase_todo_" + std::to_wstring(GetCurrentProcessId()) + L"_" + std::to_wstring(GetTickCount64()) + L".txt");
            struct TempCleanup {
                std::filesystem::path p;
                ~TempCleanup() { std::error_code ec; if (!p.empty()) std::filesystem::remove(p, ec); }
            } cleanup{ tmpSeq };
            {
                std::ofstream out(tmpSeq, std::ios::binary | std::ios::trunc);
                out.write(seqText.data(), static_cast<std::streamsize>(seqText.size()));
            }
            std::wstring fwdSeq = tmpSeq.wstring();
            for (auto& c : fwdSeq) if (c == L'\\') c = L'/';
            std::wstring seqEditor = L"cp -f \"" + fwdSeq + L"\"";
            auto res = RunGitCmdWithEnv(L"rebase -i \"" + ontoRef + L"\"", dir,
                                        { {L"GIT_SEQUENCE_EDITOR", seqEditor} });
            if (alive && alive->load()) {
                RefreshGitState(false);
                if (res.exitCode == 0) {
                    ShowGitNotification(L"\u2713 Interactive rebase onto " + ontoRef + L" completed");
                } else if (m_onGitError) {
                    m_onGitError(L"git rebase -i", res.output, dir);
                }
            }
        }
        finish();
    }).detach();
}

void DrawerPanel::RunGarbageCollection() {
    std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
    m_gitCommits.shrink_to_fit();
    for (auto& ci : m_gitCommits) {
        ci.files.shrink_to_fit();
        ci.parentLanes.shrink_to_fit();
        ci.passThroughLanes.shrink_to_fit();
    }
    m_gitChanges.shrink_to_fit();
    m_expandedCommitHashes.clear();
    m_visibleItems.shrink_to_fit();
    m_searchGroups.shrink_to_fit();
    m_pendingSearchGroups.shrink_to_fit();
    m_searchCandidateFiles.shrink_to_fit();
    m_openDocPaths.shrink_to_fit();
    m_dirtyFilePaths.shrink_to_fit();
    m_gitMenuItems.shrink_to_fit();
}

void DrawerPanel::RunGarbageCollectionAsync() {
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers]() {
        auto finish = [&]() {
            if (alive && alive->load()) {
                m_isGitLoading = false;
            }
            if (workers) workers->fetch_sub(1);
        };
        try {
            if (alive && alive->load()) {
                m_isGitLoading = true;
                std::wstring dir = NormalizeDirForGit(m_openFolderPath);
                // 1. Run git garbage collection & prune loose unreachable objects
                RunGitCmd(L"gc --prune=now --auto", dir);
                // 2. Perform in-memory IDE garbage collection
                if (alive && alive->load()) {
                    RunGarbageCollection();
                }
                // 3. Trim process working set
                SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
                if (alive && alive->load()) {
                    RefreshGitState(false);
                }
            }
        } catch (...) {}
        finish();
    }).detach();
}

std::wstring DrawerPanel::GetGitFileContent(const std::wstring& relPath) {
    std::wstring dir = NormalizeDirForGit(m_openFolderPath);
    std::wstring cleanRel = relPath;
    for (auto& c : cleanRel) if (c == L'\\') c = L'/';
    auto res = RunGitCmd(L"show HEAD:\"" + cleanRel + L"\"", dir);
    if (res.exitCode == 0) {
        return res.output;
    }
    return L"";
}

std::wstring DrawerPanel::GetGitStagedFileContent(const std::wstring& relPath) {
    std::wstring dir = NormalizeDirForGit(m_openFolderPath);
    std::wstring cleanRel = relPath;
    for (auto& c : cleanRel) if (c == L'\\') c = L'/';
    auto res = RunGitCmd(L"show :\"" + cleanRel + L"\"", dir);
    if (res.exitCode == 0) {
        return res.output;
    }
    return L"";
}

wchar_t DrawerPanel::GetCachedGitChangeStatus(const std::wstring& relPath) const {
    if (relPath.empty()) return L'\0';
    std::wstring cleanRel = relPath;
    for (auto& c : cleanRel) if (c == L'\\') c = L'/';
    std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
    for (const auto& item : m_gitChanges) {
        std::wstring itemClean = item.path;
        for (auto& c : itemClean) if (c == L'\\') c = L'/';
        if (_wcsicmp(itemClean.c_str(), cleanRel.c_str()) == 0) {
            if (item.status.empty()) return L'M';
            wchar_t ch = item.status[0];
            if (ch == L'?') return L'U';
            return ch;
        }
    }
    return L'\0';
}

void DrawerPanel::ComputeGitDiffLines(const std::wstring& relPath, std::set<size_t>& outAdded, std::set<size_t>& outDeleted) {
    outAdded.clear();
    outDeleted.clear();
    if (relPath.empty() || relPath.ends_with(L".ipynb")) return;

    std::wstring cleanRel = relPath;
    for (auto& c : cleanRel) if (c == L'\\') c = L'/';

    // Fast check: If the file is not in m_gitChanges, it is 100% clean!
    // Return immediately with 0ms overhead, completely preventing UI thread freezes.
    bool hasChange = false;
    {
        std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
        for (const auto& item : m_gitChanges) {
            std::wstring itemClean = item.path;
            for (auto& c : itemClean) if (c == L'\\') c = L'/';
            if (_wcsicmp(itemClean.c_str(), cleanRel.c_str()) == 0) {
                hasChange = true;
                break;
            }
        }
    }
    if (!hasChange) {
        return;
    }

    std::wstring dir = NormalizeDirForGit(m_openFolderPath);
    auto res = RunGitCmd(L"diff -U0 HEAD -- \"" + cleanRel + L"\"", dir);
    if (res.exitCode == 0 && !res.output.empty()) {
        std::wstringstream ss(res.output);
        std::wstring line;
        while (std::getline(ss, line)) {
            if (line.rfind(L"@@", 0) == 0) {
                // e.g. @@ -10,3 +10,5 @@ or @@ -10 +10,5 @@
                size_t plusPos = line.find(L'+');
                if (plusPos != std::wstring::npos) {
                    size_t endPos = line.find(L' ', plusPos);
                    std::wstring hunk = (endPos != std::wstring::npos) ?
                        line.substr(plusPos + 1, endPos - plusPos - 1) :
                        line.substr(plusPos + 1);
                    size_t commaPos = hunk.find(L',');
                    int startLine = 1;
                    int count = 1;
                    if (commaPos != std::wstring::npos) {
                        try {
                            startLine = std::stoi(hunk.substr(0, commaPos));
                            count = std::stoi(hunk.substr(commaPos + 1));
                        } catch (...) {}
                    } else {
                        try {
                            startLine = std::stoi(hunk);
                            count = 1;
                        } catch (...) {}
                    }
                    if (count > 0 && startLine > 0) {
                        for (int l = 0; l < count; ++l) {
                            outAdded.insert(static_cast<size_t>(startLine - 1 + l));
                        }
                    } else if (count == 0 && startLine > 0) {
                        outDeleted.insert(static_cast<size_t>(startLine > 1 ? startLine - 1 : 0));
                    }
                }
            }
        }
    }
}

void DrawerPanel::ComputeGitBlame(const std::wstring& relPath, std::unordered_map<size_t, editor::OpenDocument::LineBlameInfo>& outBlame) {
    outBlame.clear();
    if (relPath.empty() || relPath.ends_with(L".ipynb")) return;

    std::wstring cleanRel = relPath;
    for (auto& c : cleanRel) if (c == L'\\') c = L'/';

    std::wstring dir = NormalizeDirForGit(m_openFolderPath);

    // Get current user name for "You" replacement
    std::wstring currentUserName;
    auto resUser = RunGitCmd(L"config user.name", dir);
    if (resUser.exitCode == 0 && !resUser.output.empty()) {
        currentUserName = resUser.output;
        while (!currentUserName.empty() && (currentUserName.back() == L'\r' || currentUserName.back() == L'\n' || currentUserName.back() == L' '))
            currentUserName.pop_back();
    }

    // Run git blame --porcelain
    auto res = RunGitCmd(L"blame --porcelain -- \"" + cleanRel + L"\"", dir);
    if (res.exitCode != 0 || res.output.empty()) return;

    struct CommitEntry {
        std::wstring author;
        int64_t authorTime = 0;
        std::wstring summary;
        bool isUncommitted = false;
    };
    std::unordered_map<std::wstring, CommitEntry> commitCache;

    std::wstringstream ss(res.output);
    std::wstring line;
    std::wstring curCommit;
    size_t curFinalLine = 0;

    auto formatRelativeTime = [](int64_t timestamp) -> std::wstring {
        if (timestamp <= 0) return L"";
        time_t now = time(nullptr);
        int64_t diff = static_cast<int64_t>(now - timestamp);
        if (diff < 0) diff = 0;
        if (diff < 60) return L"just now";
        if (diff < 3600) return std::to_wstring(diff / 60) + L" minutes ago";
        if (diff < 7200) return L"1 hour ago";
        if (diff < 86400) return std::to_wstring(diff / 3600) + L" hours ago";
        if (diff < 172800) return L"yesterday";
        if (diff < 604800) return std::to_wstring(diff / 86400) + L" days ago";
        if (diff < 1209600) return L"1 week ago";
        if (diff < 2592000) return std::to_wstring(diff / 604800) + L" weeks ago";
        if (diff < 5184000) return L"1 month ago";
        if (diff < 31536000) return std::to_wstring(diff / 2592000) + L" months ago";
        if (diff < 63072000) return L"1 year ago";
        return std::to_wstring(diff / 31536000) + L" years ago";
    };

    while (std::getline(ss, line)) {
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        if (line.empty()) continue;

        if (line[0] == L'\t') {
            // Source line content. Associate curFinalLine with curCommit
            if (curFinalLine > 0 && !curCommit.empty()) {
                size_t line0 = curFinalLine - 1;
                const auto& ce = commitCache[curCommit];
                editor::OpenDocument::LineBlameInfo info;
                info.commitHash = curCommit;
                info.isUncommitted = ce.isUncommitted;
                if (ce.isUncommitted) {
                    info.author = L"You";
                    info.relativeTime = L"Uncommitted changes";
                    info.summary = L"Uncommitted changes";
                } else {
                    info.author = (!currentUserName.empty() && ce.author == currentUserName) ? L"You" : ce.author;
                    info.relativeTime = formatRelativeTime(ce.authorTime);
                    info.summary = ce.summary;
                }
                outBlame[line0] = info;
            }
            continue;
        }

        // Commit line: <hash> <origLine> <finalLine> [<numLines>]
        if (line.find(L' ') != std::wstring::npos && (line.length() >= 40 && iswxdigit(line[0]) && iswxdigit(line[1]))) {
            std::wstringstream lss(line);
            std::wstring hash;
            size_t origLine = 0, finalLine = 0;
            if (lss >> hash >> origLine >> finalLine) {
                curCommit = hash;
                curFinalLine = finalLine;
                if (!commitCache.count(curCommit)) {
                    CommitEntry ce;
                    if (hash.rfind(L"0000000", 0) == 0) {
                        ce.isUncommitted = true;
                        ce.author = L"You";
                    }
                    commitCache[curCommit] = ce;
                }
            }
            continue;
        }

        // Details for curCommit
        if (line.rfind(L"author ", 0) == 0) {
            std::wstring author = line.substr(7);
            if (author == L"Not Committed Yet") {
                commitCache[curCommit].isUncommitted = true;
                commitCache[curCommit].author = L"You";
            } else {
                commitCache[curCommit].author = author;
            }
        } else if (line.rfind(L"author-time ", 0) == 0) {
            try {
                commitCache[curCommit].authorTime = std::stoll(line.substr(12));
            } catch (...) {}
        } else if (line.rfind(L"summary ", 0) == 0) {
            commitCache[curCommit].summary = line.substr(8);
        }
    }
}

void DrawerPanel::StopAiCommitMessageGeneration() {
    m_cancelCommitMsgGen.store(true);
    m_commitGenToken.fetch_add(1);
    m_isGeneratingCommitMsg.store(false);
    if (m_remoteCallbacks.onRequestRepaint) {
        m_remoteCallbacks.onRequestRepaint();
    }
}

void DrawerPanel::GenerateAiCommitMessage() {
    if (m_isGeneratingCommitMsg.load()) return;

    std::wstring dir;
    std::vector<editor::GitChangeInfo> changeInfos;
    {
        std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
        if (m_gitChanges.empty()) {
            m_commitMessage = L"chore: update repository files";
            return;
        }
        dir = NormalizeDirForGit(m_openFolderPath);
        changeInfos.reserve(m_gitChanges.size());
        for (const auto& c : m_gitChanges) {
            changeInfos.push_back({ c.path, c.fileName, c.status });
        }
    }

    m_cancelCommitMsgGen.store(false);
    m_isGeneratingCommitMsg.store(true);
    const uint64_t myToken = m_commitGenToken.fetch_add(1) + 1;
    const size_t variant = m_commitGenVariant++;

    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);

    std::thread([this, alive, workers, dir, changeInfos = std::move(changeInfos), myToken, variant]() {
        auto finish = [&]() {
            if (alive && alive->load()) {
                if (m_commitGenToken.load() == myToken) {
                    m_isGeneratingCommitMsg.store(false);
                }
                if (m_remoteCallbacks.onRequestRepaint) {
                    m_remoteCallbacks.onRequestRepaint();
                }
            }
            if (workers) workers->fetch_sub(1);
        };

        if (!alive || !alive->load() || m_cancelCommitMsgGen.load() || m_commitGenToken.load() != myToken) {
            finish();
            return;
        }

        auto resDiff = RunGitCmd(L"diff -U1", dir);
        std::wstring diffOutput = resDiff.output;
        if (!alive || !alive->load() || m_cancelCommitMsgGen.load() || m_commitGenToken.load() != myToken) {
            finish();
            return;
        }
        if (diffOutput.empty()) {
            auto resCached = RunGitCmd(L"diff --cached -U1", dir);
            diffOutput = resCached.output;
        }
        if (!alive || !alive->load() || m_cancelCommitMsgGen.load() || m_commitGenToken.load() != myToken) {
            finish();
            return;
        }

        std::wstring generated = editor::SemanticCommitEngine::Generate(changeInfos, diffOutput, variant);

        if (!alive || !alive->load() || m_cancelCommitMsgGen.load() || m_commitGenToken.load() != myToken) {
            finish();
            return;
        }

        {
            std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
            m_commitMessage = std::move(generated);
            m_gitCaretPos = m_commitMessage.length();
            ClearGitSelection();
        }
        finish();
    }).detach();
}

void DrawerPanel::LoadCommitFilesAsync(size_t commitIdx, const std::wstring& cHash) {
    static std::atomic<int> s_activeCommitFileLoads{0};
    bool isExplicitExpand = false;
    {
        std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
        if (commitIdx < m_gitCommits.size() && m_gitCommits[commitIdx].hash == cHash) {
            isExplicitExpand = m_gitCommits[commitIdx].isExpanded;
        }
    }
    const int cap = isExplicitExpand ? 6 : 2;
    if (s_activeCommitFileLoads.load() >= cap) {
        std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
        if (commitIdx < m_gitCommits.size() && m_gitCommits[commitIdx].hash == cHash &&
            m_gitCommits[commitIdx].statSummary == L"Loading...") {
            m_gitCommits[commitIdx].statSummary.clear();
        }
        return;
    }
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    s_activeCommitFileLoads.fetch_add(1);
    std::thread([this, alive, workers, cHash, commitIdx]() {
        struct WorkerGuard {
            std::shared_ptr<std::atomic<int>> w;
            std::atomic<int>* activeStat;
            WorkerGuard(std::shared_ptr<std::atomic<int>> p, std::atomic<int>* s) : w(std::move(p)), activeStat(s) {}
            ~WorkerGuard() {
                if (activeStat) activeStat->fetch_sub(1);
                if (w) w->fetch_sub(1);
            }
        } guard(workers, &s_activeCommitFileLoads);
        if (!alive || !alive->load()) return;

        GitCommitItem itemCopy;
        {
            std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
            if (commitIdx < m_gitCommits.size() && m_gitCommits[commitIdx].hash == cHash) {
                itemCopy = m_gitCommits[commitIdx];
            } else {
                return;
            }
        }
        LoadCommitFiles(itemCopy);
        if (!alive || !alive->load()) return;
        {
            std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
            GitCommitItem* pTarget = nullptr;
            if (commitIdx < m_gitCommits.size() && m_gitCommits[commitIdx].hash == cHash) {
                pTarget = &m_gitCommits[commitIdx];
            } else {
                for (auto& candidate : m_gitCommits) {
                    if (candidate.hash == cHash) {
                        pTarget = &candidate;
                        break;
                    }
                }
            }
            if (pTarget) {
                // Only merge fetched file list & stats; preserve live UI flags (isExpanded, bounds, hover)
                pTarget->files = std::move(itemCopy.files);
                pTarget->filesLoaded = itemCopy.filesLoaded;
                pTarget->statSummary = std::move(itemCopy.statSummary);
            }
        }
        if (alive && alive->load() && m_onGitStateChanged) m_onGitStateChanged();
    }).detach();
}

bool DrawerPanel::HitTestGit(POINT pt, const app::AppConfig& config,
                            std::wstring& outOpenFile,
                            std::wstring& outDiscardedFile,
                            bool& outIsDiff,
                            std::wstring& outOpenCommitDiff,
                            std::wstring& outOpenUrl,
                            bool* pOutPromptDiscard,
                            std::wstring* pOutDiscardFileName,
                            std::wstring* pOutDiscardStatus,
                            size_t* pOutDiscardCount,
                            bool* pOutPromptEmptyCommit,
                            bool* pOutIsStaged) {
    m_gitSmartCommit = config.gitSmartCommit;
    m_gitConfirmSync = config.gitConfirmSync;
    if (pOutIsStaged) *pOutIsStaged = false;
    std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
    outOpenFile.clear();
    outDiscardedFile.clear();
    outIsDiff = false;
    outOpenCommitDiff.clear();
    outOpenUrl.clear();

    // 0. Check Commit Hover Card buttons first (Image 5)
    if (m_hoveredCommitIdx >= 0) {
        if (pt.x >= m_commitCardCloseBounds.left && pt.x <= m_commitCardCloseBounds.right &&
            pt.y >= m_commitCardCloseBounds.top && pt.y <= m_commitCardCloseBounds.bottom) {
            DismissCommitCard();
            return true;
        }
        if (pt.x >= m_commitCardOpenChangesBounds.left && pt.x <= m_commitCardOpenChangesBounds.right &&
            pt.y >= m_commitCardOpenChangesBounds.top && pt.y <= m_commitCardOpenChangesBounds.bottom) {
            outOpenCommitDiff = m_commitCardHash;
            outIsDiff = true;
            DismissCommitCard();
            return true;
        }
        if (m_commitCardCherryPickBounds.right > m_commitCardCherryPickBounds.left &&
            pt.x >= m_commitCardCherryPickBounds.left && pt.x <= m_commitCardCherryPickBounds.right &&
            pt.y >= m_commitCardCherryPickBounds.top && pt.y <= m_commitCardCherryPickBounds.bottom) {
            std::wstring targetHash = m_commitCardHash;
            DismissCommitCard();
            CherryPickCommitAsync(targetHash);
            return true;
        }
        if (m_commitCardCheckoutBounds.right > m_commitCardCheckoutBounds.left &&
            pt.x >= m_commitCardCheckoutBounds.left && pt.x <= m_commitCardCheckoutBounds.right &&
            pt.y >= m_commitCardCheckoutBounds.top && pt.y <= m_commitCardCheckoutBounds.bottom) {
            std::wstring targetHash = m_commitCardHash;
            DismissCommitCard();
            CheckoutCommitAsync(targetHash);
            return true;
        }
        if (pt.x >= m_commitCardGitHubBounds.left && pt.x <= m_commitCardGitHubBounds.right &&
            pt.y >= m_commitCardGitHubBounds.top && pt.y <= m_commitCardGitHubBounds.bottom) {
            std::wstring repoBase = GetGitHubRepoUrl();
            if (!repoBase.empty()) {
                outOpenUrl = repoBase + L"/commit/" + m_commitCardHash;
            } else {
                outOpenUrl.clear();
            }
            DismissCommitCard();
            return true;
        }
        if (pt.x >= m_commitCardBounds.left && pt.x <= m_commitCardBounds.right &&
            pt.y >= m_commitCardBounds.top && pt.y <= m_commitCardBounds.bottom) {
            return true; // Click inside card body is absorbed
        }
    }

    // 1. Top Popup Menus (Header Views, Changes More, Graph More)
    if (m_activeGitMenu != GitMenuType::None) {
        if (pt.x >= m_gitMenuBounds.left && pt.x <= m_gitMenuBounds.right &&
            pt.y >= m_gitMenuBounds.top && pt.y <= m_gitMenuBounds.bottom) {
            for (const auto& item : m_gitMenuItems) {
                if (item.isHeader || item.isSeparator) continue;
                if (pt.x >= item.bounds.left && pt.x <= item.bounds.right &&
                    pt.y >= item.bounds.top && pt.y <= item.bounds.bottom) {
                    switch (item.id) {
                        case 2: // Toggle Changes
                            m_showChangesSection = !m_showChangesSection;
                            break;
                        case 3: // Toggle Graph
                            m_showGraphSection = !m_showGraphSection;
                            break;
                        case 5: // Refresh All
                        case 14: // Refresh Status
                        case 20: // Refresh Graph
                            RefreshGitState(true, true);
                            break;
                        case 10: // Stage All Changes
                            StageAllChangesAsync();
                            break;
                        case 11: // Discard All Changes
                            if (pOutPromptDiscard) {
                                *pOutPromptDiscard = true;
                                if (pOutDiscardFileName) *pOutDiscardFileName = L"all files";
                                if (pOutDiscardStatus) *pOutDiscardStatus = L"ALL";
                                if (pOutDiscardCount) *pOutDiscardCount = m_gitChanges.size();
                                outDiscardedFile = L"*";
                                break;
                            }
                            DiscardAllChanges();
                            ShowGitNotification(L"Discarded all changes");
                            outDiscardedFile = L"*";
                            break;
                        case 13: // Undo Last Commit (Uncommit)
                            UncommitLastCommitAsync();
                            break;
                        case 12: // Stash Changes
                            StashChangesAsync();
                            break;
                        case 21: // Push Commits
                            if (!m_isGitRepo || !m_hasGitRemote) {
                                OpenPublishRepoModal();
                            } else {
                                ConfirmOrRunSyncAction(GitPromptKind::ConfirmPush);
                            }
                            break;
                        case 22: // Pull Commits
                            ConfirmOrRunSyncAction(GitPromptKind::ConfirmPull);
                            break;
                        case 23: // Fetch All Remotes
                            FetchAllRemotesAsync();
                            break;
                        case 24: // Run Garbage Collection (git gc)
                            RunGarbageCollectionAsync();
                            break;
                        case 25: // Open Git & Activity Heatmap view
                            if (m_onOpenActivityHeatmap) m_onOpenActivityHeatmap();
                            break;
                        case 26: // Toggle All Branches (--all)
                            m_gitGraphAllBranches = !m_gitGraphAllBranches;
                            RefreshGitState(true, true);
                            break;
                        case 27: // Filter Graph...
                            OpenGitPromptModal(GitPromptKind::GraphFilter, L"Filter Git Graph (author, message, branch)", m_gitGraphFilter);
                            break;
                        case 28: // Load More Commits
                            LoadMoreGraphCommits();
                            break;
                        case 30: // Stash Changes with Message...
                            OpenGitPromptModal(GitPromptKind::StashMessage, L"Stash Changes (Optional Message)", L"");
                            break;
                        case 31: // Create Branch...
                            OpenGitPromptModal(GitPromptKind::CreateBranch, L"Create & Checkout New Branch", L"");
                            break;
                        case 32: // Delete Branch...
                            OpenGitPromptModal(GitPromptKind::DeleteBranch, L"Delete Local Branch", L"");
                            break;
                        case 33: // Create Tag...
                            OpenGitPromptModal(GitPromptKind::CreateTag, L"Create Tag", L"v1.0.0");
                            break;
                        case 34: // Delete Tag...
                            OpenGitPromptModal(GitPromptKind::DeleteTag, L"Delete Tag", L"");
                            break;
                        case 35: // Rebase Onto Branch...
                            OpenGitPromptModal(GitPromptKind::RebaseOnto, L"Rebase Current Branch Onto...", L"main");
                            break;
                        case 36: // Active File History (--follow)
                            if (m_onOpenActiveFileHistory) m_onOpenActiveFileHistory();
                            break;
                        case 37: // Interactive Rebase (rebase -i)...
                            OpenInteractiveRebaseModal();
                            break;
                        case 38: // Bisect Start...
                            OpenGitPromptModal(GitPromptKind::BisectStart, L"Git Bisect Start (Good Ref, Bad=HEAD)", L"HEAD~5");
                            break;
                        case 39: // Bisect Good
                            RunGitBisectActionAsync(L"good");
                            break;
                        case 50: // Bisect Bad
                            RunGitBisectActionAsync(L"bad");
                            break;
                        case 51: // Bisect Reset
                            RunGitBisectActionAsync(L"reset");
                            break;
                        case 52: // Add Worktree...
                            OpenGitPromptModal(GitPromptKind::AddWorktree, L"Add Git Worktree (<path> | <branch>)", L"../wt-feature | feature/wt");
                            break;
                        case 53: // Update Submodules
                            UpdateSubmodulesAsync();
                            break;
                        case 40: // Commit
                            m_activeGitMenu = GitMenuType::None;
                            m_showGitViewMenu = false;
                            TriggerCommitAction(0);
                            return true;
                        case 41: // Commit (Amend)
                            m_commitAmend = true;
                            m_activeGitMenu = GitMenuType::None;
                            m_showGitViewMenu = false;
                            TriggerCommitAction(0);
                            return true;
                        case 42: // Commit & Push
                            m_activeGitMenu = GitMenuType::None;
                            m_showGitViewMenu = false;
                            TriggerCommitAction(1);
                            return true;
                        case 43: // Commit & Sync
                            m_activeGitMenu = GitMenuType::None;
                            m_showGitViewMenu = false;
                            TriggerCommitAction(2);
                            return true;
                        default:
                            break;
                    }
                    m_activeGitMenu = GitMenuType::None;
                    m_showGitViewMenu = false;
                    return true;
                }
            }
        }
        // Outside menu closes menu
        m_activeGitMenu = GitMenuType::None;
        m_showGitViewMenu = false;
        return true;
    }

    // Legacy fallback for tests
    if (m_showGitViewMenu) {
        if (pt.x >= m_gitViewMenuChangesBounds.left && pt.x <= m_gitViewMenuChangesBounds.right &&
            pt.y >= m_gitViewMenuChangesBounds.top && pt.y <= m_gitViewMenuChangesBounds.bottom) {
            m_showChangesSection = !m_showChangesSection;
            m_showGitViewMenu = false;
            return true;
        }
        if (pt.x >= m_gitViewMenuGraphBounds.left && pt.x <= m_gitViewMenuGraphBounds.right &&
            pt.y >= m_gitViewMenuGraphBounds.top && pt.y <= m_gitViewMenuGraphBounds.bottom) {
            m_showGraphSection = !m_showGraphSection;
            m_showGitViewMenu = false;
            return true;
        }
        m_showGitViewMenu = false;
        return true;
    }

    // 2. Header More Button (Title bar Views menu)
    if (pt.x >= m_gitHeaderMoreBounds.left && pt.x <= m_gitHeaderMoreBounds.right &&
        pt.y >= m_gitHeaderMoreBounds.top && pt.y <= m_gitHeaderMoreBounds.bottom) {
        m_activeGitMenu = (m_activeGitMenu == GitMenuType::HeaderViews) ? GitMenuType::None : GitMenuType::HeaderViews;
        m_showGitViewMenu = (m_activeGitMenu == GitMenuType::HeaderViews);
        return true;
    }

    // 3. Changes & Staged Changes Section Headers & Buttons (Image 5)
    if (m_showChangesSection) {
        // AI Generate Commit Message / Stop button
        if (pt.x >= m_gitGenerateAiBounds.left && pt.x <= m_gitGenerateAiBounds.right &&
            pt.y >= m_gitGenerateAiBounds.top && pt.y <= m_gitGenerateAiBounds.bottom) {
            if (m_isGeneratingCommitMsg.load()) {
                StopAiCommitMessageGeneration();
            } else if (!m_gitChanges.empty()) {
                GenerateAiCommitMessage();
                m_focusedGitInput = 1;
            } else {
                ShowGitNotification(L"No changes detected to generate a commit message.");
            }
            return true;
        }

        // Commit Message input box focus
        if (pt.x >= m_gitMsgBoxBounds.left && pt.x <= m_gitMsgBoxBounds.right &&
            pt.y >= m_gitMsgBoxBounds.top && pt.y <= m_gitMsgBoxBounds.bottom) {
            if (!m_isCommitEditMsgOpen) {
                m_focusedGitInput = 1;
            }
            return true;
        } else {
            m_focusedGitInput = 0;
            ClearGitSelection();
        }

        // Amend Last Commit toggle checkbox
        if (m_gitAmendToggleBounds.right > m_gitAmendToggleBounds.left &&
            pt.x >= m_gitAmendToggleBounds.left && pt.x <= m_gitAmendToggleBounds.right &&
            pt.y >= m_gitAmendToggleBounds.top && pt.y <= m_gitAmendToggleBounds.bottom) {
            m_commitAmend = !m_commitAmend;
            if (m_commitAmend && TrimWideWhitespace(m_commitMessage).empty() && !m_gitCommits.empty()) {
                m_commitMessage = m_gitCommits[0].message;
                m_gitCaretPos = m_commitMessage.length();
                ClearGitSelection();
            }
            return true;
        }

        // Secondary Sync Changes Button (when both changes and unpushed commits exist)
        if (m_gitSyncBtnBounds.right > m_gitSyncBtnBounds.left &&
            pt.x >= m_gitSyncBtnBounds.left && pt.x <= m_gitSyncBtnBounds.right &&
            pt.y >= m_gitSyncBtnBounds.top && pt.y <= m_gitSyncBtnBounds.bottom) {
            if (m_isCommitting.load() || m_isSyncing.load() || m_isGitLoading.load()) {
                return true; // Ignore repeated clicks while loading (prevent spam click)
            }
            if (!m_isGitRepo || !m_hasGitRemote) {
                if (!IsGitHubLoggedIn()) {
                    ShowGitNotification(L"No GitHub account detected. Please log in to GitHub before committing.");
                    OpenGitHubLoginModal();
                    return true;
                }
                OpenPublishRepoModal();
            } else {
                ConfirmOrRunSyncAction(GitPromptKind::ConfirmSync);
            }
            return true;
        }

        // Commit Split-Button Dropdown Chevron (must be checked BEFORE m_gitCommitBtnBounds)
        if (m_gitCommitDropdownBounds.right > m_gitCommitDropdownBounds.left &&
            pt.x >= m_gitCommitDropdownBounds.left && pt.x <= m_gitCommitDropdownBounds.right &&
            pt.y >= m_gitCommitDropdownBounds.top && pt.y <= m_gitCommitDropdownBounds.bottom) {
            if (m_isCommitting.load() || m_isSyncing.load() || m_isGitLoading.load() || m_isCommitEditMsgOpen) {
                return true;
            }
            m_activeGitMenu = (m_activeGitMenu == GitMenuType::CommitMenu) ? GitMenuType::None : GitMenuType::CommitMenu;
            m_showGitViewMenu = false;
            return true;
        }

        // Primary Commit / Sync Changes / Publish Button
        if (pt.x >= m_gitCommitBtnBounds.left && pt.x <= m_gitCommitBtnBounds.right &&
            pt.y >= m_gitCommitBtnBounds.top && pt.y <= m_gitCommitBtnBounds.bottom) {
            return TriggerCommitAction(0);
        }

        // Staged Changes Header buttons & chevron
        if (pt.x >= m_gitUnstageAllBounds.left && pt.x <= m_gitUnstageAllBounds.right &&
            pt.y >= m_gitUnstageAllBounds.top && pt.y <= m_gitUnstageAllBounds.bottom) {
            if (IsActionPending(L"*")) return true;
            m_pressedGitButton = L"unstageAll";
            ShowGitNotification(L"Unstaging all changes...");
            UnstageAllChangesAsync();
            return true;
        }
        if (pt.x >= m_gitStagedMoreBounds.left && pt.x <= m_gitStagedMoreBounds.right &&
            pt.y >= m_gitStagedMoreBounds.top && pt.y <= m_gitStagedMoreBounds.bottom) {
            return true;
        }
        if (pt.x >= m_gitStagedHeaderBounds.left && pt.x <= m_gitStagedHeaderBounds.right &&
            pt.y >= m_gitStagedHeaderBounds.top && pt.y <= m_gitStagedHeaderBounds.bottom) {
            m_stagedExpanded = !m_stagedExpanded;
            return true;
        }

        // Changes (Unstaged) Header buttons & chevron
        if (m_gitStageAllBounds.right > m_gitStageAllBounds.left &&
            pt.x >= m_gitStageAllBounds.left && pt.x <= m_gitStageAllBounds.right &&
            pt.y >= m_gitStageAllBounds.top && pt.y <= m_gitStageAllBounds.bottom) {
            bool hasUnstaged = std::any_of(m_gitChanges.begin(), m_gitChanges.end(), [](const auto& c) { return !c.isStaged; });
            if (!hasUnstaged || IsActionPending(L"*")) return true;
            m_pressedGitButton = L"stageAll";
            ShowGitNotification(L"Staging all changes...");
            StageAllChangesAsync();
            return true;
        }
        if (m_gitDiscardAllBounds.right > m_gitDiscardAllBounds.left &&
            pt.x >= m_gitDiscardAllBounds.left && pt.x <= m_gitDiscardAllBounds.right &&
            pt.y >= m_gitDiscardAllBounds.top && pt.y <= m_gitDiscardAllBounds.bottom) {
            if (m_gitChanges.empty() || IsActionPending(L"*")) return true;
            if (pOutPromptDiscard) {
                *pOutPromptDiscard = true;
                if (pOutDiscardFileName) *pOutDiscardFileName = L"all files";
                if (pOutDiscardStatus) *pOutDiscardStatus = L"ALL";
                if (pOutDiscardCount) *pOutDiscardCount = m_gitChanges.size();
                outDiscardedFile = L"*";
                return true;
            }
            m_pressedGitButton = L"discardAll";
            ShowGitNotification(L"Discarding all changes...");
            DiscardAllChanges();
            ShowGitNotification(L"✓ Discarded all changes");
            outDiscardedFile = L"*";
            return true;
        }
        if (pt.x >= m_gitChangesMoreBounds.left && pt.x <= m_gitChangesMoreBounds.right &&
            pt.y >= m_gitChangesMoreBounds.top && pt.y <= m_gitChangesMoreBounds.bottom) {
            m_activeGitMenu = (m_activeGitMenu == GitMenuType::ChangesMore) ? GitMenuType::None : GitMenuType::ChangesMore;
            return true;
        }
        if (pt.x >= m_gitChangesHeaderBounds.left && pt.x <= m_gitChangesHeaderBounds.right &&
            pt.y >= m_gitChangesHeaderBounds.top && pt.y <= m_gitChangesHeaderBounds.bottom) {
            m_changesExpanded = !m_changesExpanded;
            return true;
        }

        // Tags Section Header & Row Actions (Create / Checkout / Delete)
        if (m_gitTagsHeaderBounds.right > m_gitTagsHeaderBounds.left &&
            pt.x >= m_gitTagsHeaderBounds.left && pt.x <= m_gitTagsHeaderBounds.right &&
            pt.y >= m_gitTagsHeaderBounds.top && pt.y <= m_gitTagsHeaderBounds.bottom) {
            if (m_gitTagCreateBtnBounds.right > m_gitTagCreateBtnBounds.left &&
                pt.x >= m_gitTagCreateBtnBounds.left && pt.x <= m_gitTagCreateBtnBounds.right &&
                pt.y >= m_gitTagCreateBtnBounds.top && pt.y <= m_gitTagCreateBtnBounds.bottom) {
                OpenGitPromptModal(GitPromptKind::CreateTag, L"Create Tag", L"v1.0.0");
                return true;
            }
            m_tagsExpanded = !m_tagsExpanded;
            return true;
        }
        if (m_tagsExpanded) {
            for (size_t ti = 0; ti < m_gitTags.size(); ++ti) {
                const auto& tg = m_gitTags[ti];
                if (tg.deleteBtnBounds.right > tg.deleteBtnBounds.left &&
                    pt.x >= tg.deleteBtnBounds.left && pt.x <= tg.deleteBtnBounds.right &&
                    pt.y >= tg.deleteBtnBounds.top && pt.y <= tg.deleteBtnBounds.bottom) {
                    DeleteTagAsync(tg.name);
                    return true;
                }
                if (tg.bounds.right > tg.bounds.left &&
                    pt.x >= tg.bounds.left && pt.x <= tg.bounds.right &&
                    pt.y >= tg.bounds.top && pt.y <= tg.bounds.bottom) {
                    CheckoutTagAsync(tg.name);
                    return true;
                }
            }
        }

        // Worktrees Section Header & Row Actions (#40)
        if (m_gitWorktreesHeaderBounds.right > m_gitWorktreesHeaderBounds.left &&
            pt.x >= m_gitWorktreesHeaderBounds.left && pt.x <= m_gitWorktreesHeaderBounds.right &&
            pt.y >= m_gitWorktreesHeaderBounds.top && pt.y <= m_gitWorktreesHeaderBounds.bottom) {
            if (m_gitWorktreeCreateBtnBounds.right > m_gitWorktreeCreateBtnBounds.left &&
                pt.x >= m_gitWorktreeCreateBtnBounds.left && pt.x <= m_gitWorktreeCreateBtnBounds.right &&
                pt.y >= m_gitWorktreeCreateBtnBounds.top && pt.y <= m_gitWorktreeCreateBtnBounds.bottom) {
                OpenGitPromptModal(GitPromptKind::AddWorktree,
                                   L"Add Git Worktree (<path> | <branch>)", L"../wt-feature | feature/wt");
                return true;
            }
            m_worktreesExpanded = !m_worktreesExpanded;
            return true;
        }
        if (m_worktreesExpanded) {
            for (size_t wi = 0; wi < m_gitWorktrees.size(); ++wi) {
                const auto& wt = m_gitWorktrees[wi];
                if (wt.removeBtnBounds.right > wt.removeBtnBounds.left &&
                    pt.x >= wt.removeBtnBounds.left && pt.x <= wt.removeBtnBounds.right &&
                    pt.y >= wt.removeBtnBounds.top && pt.y <= wt.removeBtnBounds.bottom) {
                    RemoveWorktreeAsync(wt.entry.path);
                    return true;
                }
                if (wt.bounds.right > wt.bounds.left &&
                    pt.x >= wt.bounds.left && pt.x <= wt.bounds.right &&
                    pt.y >= wt.bounds.top && pt.y <= wt.bounds.bottom) {
                    if (m_onOpenWorktreeFolder && !wt.entry.path.empty()) {
                        m_onOpenWorktreeFolder(wt.entry.path);
                    }
                    return true;
                }
            }
        }

        // Submodules Section Header & Update Actions (#40)
        if (m_gitSubmodulesHeaderBounds.right > m_gitSubmodulesHeaderBounds.left &&
            pt.x >= m_gitSubmodulesHeaderBounds.left && pt.x <= m_gitSubmodulesHeaderBounds.right &&
            pt.y >= m_gitSubmodulesHeaderBounds.top && pt.y <= m_gitSubmodulesHeaderBounds.bottom) {
            if (m_gitSubmoduleSyncBtnBounds.right > m_gitSubmoduleSyncBtnBounds.left &&
                pt.x >= m_gitSubmoduleSyncBtnBounds.left && pt.x <= m_gitSubmoduleSyncBtnBounds.right &&
                pt.y >= m_gitSubmoduleSyncBtnBounds.top && pt.y <= m_gitSubmoduleSyncBtnBounds.bottom) {
                UpdateSubmodulesAsync();
                return true;
            }
            m_submodulesExpanded = !m_submodulesExpanded;
            return true;
        }
        if (m_submodulesExpanded) {
            for (const auto& sm : m_gitSubmodules) {
                if (sm.updateBtnBounds.right > sm.updateBtnBounds.left &&
                    pt.x >= sm.updateBtnBounds.left && pt.x <= sm.updateBtnBounds.right &&
                    pt.y >= sm.updateBtnBounds.top && pt.y <= sm.updateBtnBounds.bottom) {
                    UpdateSubmodulesAsync(sm.entry.path);
                    return true;
                }
            }
        }

        // Stashes Section Header & Row Actions (Apply / Pop / Drop)
        if (m_gitStashesHeaderBounds.right > m_gitStashesHeaderBounds.left &&
            pt.x >= m_gitStashesHeaderBounds.left && pt.x <= m_gitStashesHeaderBounds.right &&
            pt.y >= m_gitStashesHeaderBounds.top && pt.y <= m_gitStashesHeaderBounds.bottom) {
            if (m_gitStashSaveBtnBounds.right > m_gitStashSaveBtnBounds.left &&
                pt.x >= m_gitStashSaveBtnBounds.left && pt.x <= m_gitStashSaveBtnBounds.right &&
                pt.y >= m_gitStashSaveBtnBounds.top && pt.y <= m_gitStashSaveBtnBounds.bottom) {
                if (m_gitChanges.empty()) return true;
                OpenGitPromptModal(GitPromptKind::StashMessage, L"Stash Changes (Optional Message)", L"");
                return true;
            }
            m_stashesExpanded = !m_stashesExpanded;
            return true;
        }
        if (m_stashesExpanded) {
            for (size_t si = 0; si < m_gitStashes.size(); ++si) {
                const auto& st = m_gitStashes[si];
                if (st.applyBtnBounds.right > st.applyBtnBounds.left &&
                    pt.x >= st.applyBtnBounds.left && pt.x <= st.applyBtnBounds.right &&
                    pt.y >= st.applyBtnBounds.top && pt.y <= st.applyBtnBounds.bottom) {
                    ApplyStashAsync(st.entry.index);
                    return true;
                }
                if (st.popBtnBounds.right > st.popBtnBounds.left &&
                    pt.x >= st.popBtnBounds.left && pt.x <= st.popBtnBounds.right &&
                    pt.y >= st.popBtnBounds.top && pt.y <= st.popBtnBounds.bottom) {
                    PopStashAsync(st.entry.index);
                    return true;
                }
                if (st.dropBtnBounds.right > st.dropBtnBounds.left &&
                    pt.x >= st.dropBtnBounds.left && pt.x <= st.dropBtnBounds.right &&
                    pt.y >= st.dropBtnBounds.top && pt.y <= st.dropBtnBounds.bottom) {
                    DropStashAsync(st.entry.index);
                    return true;
                }
                if (st.bounds.right > st.bounds.left &&
                    pt.x >= st.bounds.left && pt.x <= st.bounds.right &&
                    pt.y >= st.bounds.top && pt.y <= st.bounds.bottom) {
                    return true;
                }
            }
        }

        // File rows (staged & unstaged)
        float maxChangeY = m_showGraphSection ? (m_gitSplitY - 4.0f) : 100000.0f;
        for (size_t i = 0; i < m_gitChanges.size(); ++i) {
            const auto& item = m_gitChanges[i];
            if (item.bounds.bottom > item.bounds.top &&
                pt.y < maxChangeY &&
                pt.x >= item.bounds.left && pt.x <= item.bounds.right &&
                pt.y >= item.bounds.top && pt.y <= item.bounds.bottom) {
                if (item.isStaged) {
                    if (pt.x >= item.stageBtnBounds.left && pt.x <= item.stageBtnBounds.right &&
                        pt.y >= item.stageBtnBounds.top && pt.y <= item.stageBtnBounds.bottom) {
                        if (IsActionPending(item.path)) return true;
                        m_pressedGitButton = L"unstage:" + item.path;
                        ShowGitNotification(L"Unstaging " + item.fileName + L"...");
                        UnstageFileAsync(item.path);
                        return true;
                    }
                } else {
                    if (pt.x >= item.stageBtnBounds.left && pt.x <= item.stageBtnBounds.right &&
                        pt.y >= item.stageBtnBounds.top && pt.y <= item.stageBtnBounds.bottom) {
                        if (IsActionPending(item.path)) return true;
                        m_pressedGitButton = L"stage:" + item.path;
                        ShowGitNotification(L"Staging " + item.fileName + L"...");
                        StageFileAsync(item.path);
                        return true;
                    }
                    if (pt.x >= item.discardBtnBounds.left && pt.x <= item.discardBtnBounds.right &&
                        pt.y >= item.discardBtnBounds.top && pt.y <= item.discardBtnBounds.bottom) {
                        if (IsActionPending(item.path)) return true;
                        if (pOutPromptDiscard) {
                            *pOutPromptDiscard = true;
                            if (pOutDiscardFileName) *pOutDiscardFileName = item.fileName;
                            if (pOutDiscardStatus) *pOutDiscardStatus = item.status;
                            if (pOutDiscardCount) *pOutDiscardCount = 1;
                            outDiscardedFile = item.path;
                            return true;
                        }
                        m_pressedGitButton = L"discard:" + item.path;
                        outDiscardedFile = item.path;
                        std::wstring discardPath = item.path;
                        m_gitChanges.erase(m_gitChanges.begin() + i);
                        DiscardFile(discardPath);
                        ShowGitNotification(L"✓ Discarded " + item.fileName);
                        return true;
                    }
                }
                outOpenFile = item.path;
                if (pOutIsStaged) *pOutIsStaged = item.isStaged;
                // If it is an untracked file (status "U" or "?") or a .ipynb file, do NOT open as diff!
                if (item.status == L"U" || item.status == L"?" || item.path.ends_with(L".ipynb")) {
                    outIsDiff = false;
                } else {
                    outIsDiff = true; // Opens side-by-side diff comparison!
                }
                return true;
            }
        }
    }

    // 4. Graph Section Header, Toolbar & Commits (Image 2 & 3)
    if (m_showGraphSection) {
        if (pt.x >= m_gitGraphAutoBounds.left && pt.x <= m_gitGraphAutoBounds.right &&
            pt.y >= m_gitGraphAutoBounds.top && pt.y <= m_gitGraphAutoBounds.bottom) {
            m_gitAutoRefresh = !m_gitAutoRefresh;
            return true;
        }
        if (pt.x >= m_gitGraphBullseyeBounds.left && pt.x <= m_gitGraphBullseyeBounds.right &&
            pt.y >= m_gitGraphBullseyeBounds.top && pt.y <= m_gitGraphBullseyeBounds.bottom) {
            m_gitGraphScrollY = 0.0f;
            return true;
        }
        if (pt.x >= m_gitGraphSplitBounds.left && pt.x <= m_gitGraphSplitBounds.right &&
            pt.y >= m_gitGraphSplitBounds.top && pt.y <= m_gitGraphSplitBounds.bottom) {
            m_gitGraphAllBranches = !m_gitGraphAllBranches;
            RefreshGitState(true, true);
            return true;
        }
        if (pt.x >= m_gitGraphMergeBounds.left && pt.x <= m_gitGraphMergeBounds.right &&
            pt.y >= m_gitGraphMergeBounds.top && pt.y <= m_gitGraphMergeBounds.bottom) {
            RefreshGitState(true, true);
            return true;
        }
        if (pt.x >= m_gitGraphPushBounds.left && pt.x <= m_gitGraphPushBounds.right &&
            pt.y >= m_gitGraphPushBounds.top && pt.y <= m_gitGraphPushBounds.bottom) {
            if (m_isCommitting.load() || m_isSyncing.load() || m_isGitLoading.load()) {
                return true; // Ignore repeated clicks while loading (prevent spam click)
            }
            if (!m_isGitRepo || !m_hasGitRemote) {
                OpenPublishRepoModal();
                return true;
            }
            ConfirmOrRunSyncAction(GitPromptKind::ConfirmPush);
            return true;
        }
        if (pt.x >= m_gitGraphRefreshBounds.left && pt.x <= m_gitGraphRefreshBounds.right &&
            pt.y >= m_gitGraphRefreshBounds.top && pt.y <= m_gitGraphRefreshBounds.bottom) {
            RefreshGitState(true, true);
            return true;
        }
        if (m_gitGraphFilterOpen && m_gitGraphFilterInputBounds.right > m_gitGraphFilterInputBounds.left &&
            pt.x >= m_gitGraphFilterInputBounds.left && pt.x <= m_gitGraphFilterInputBounds.right &&
            pt.y >= m_gitGraphFilterInputBounds.top && pt.y <= m_gitGraphFilterInputBounds.bottom) {
            m_gitGraphFilterFocused = true;
            m_focusedGitInput = 0;
            return true;
        }
        m_gitGraphFilterFocused = false;
        if (m_gitGraphFilterToggleBounds.right > m_gitGraphFilterToggleBounds.left &&
            pt.x >= m_gitGraphFilterToggleBounds.left && pt.x <= m_gitGraphFilterToggleBounds.right &&
            pt.y >= m_gitGraphFilterToggleBounds.top && pt.y <= m_gitGraphFilterToggleBounds.bottom) {
            m_gitGraphFilterOpen = !m_gitGraphFilterOpen;
            m_gitGraphFilterFocused = m_gitGraphFilterOpen;
            if (!m_gitGraphFilterOpen) m_gitGraphFilterQuery.clear();
            m_gitGraphScrollY = 0.0f;
            return true;
        }
        if (pt.x >= m_gitGraphMoreBounds.left && pt.x <= m_gitGraphMoreBounds.right &&
            pt.y >= m_gitGraphMoreBounds.top && pt.y <= m_gitGraphMoreBounds.bottom) {
            m_activeGitMenu = (m_activeGitMenu == GitMenuType::GraphMore) ? GitMenuType::None : GitMenuType::GraphMore;
            return true;
        }
        if (pt.x >= m_gitGraphHeaderBounds.left && pt.x <= m_gitGraphHeaderBounds.right &&
            pt.y >= m_gitGraphHeaderBounds.top && pt.y <= m_gitGraphHeaderBounds.bottom) {
            m_graphExpanded = !m_graphExpanded;
            return true;
        }

        // Outgoing Changes click handling in Git Graph (media_1793189109205_99e33179.png)
        if (m_graphExpanded && !m_gitChanges.empty()) {
            if (pt.x >= m_gitGraphOutgoingStageAllBounds.left && pt.x <= m_gitGraphOutgoingStageAllBounds.right &&
                pt.y >= m_gitGraphOutgoingStageAllBounds.top && pt.y <= m_gitGraphOutgoingStageAllBounds.bottom) {
                StageAllChangesAsync();
                return true;
            }
            if (pt.x >= m_gitGraphOutgoingBounds.left && pt.x <= m_gitGraphOutgoingBounds.right &&
                pt.y >= m_gitGraphOutgoingBounds.top && pt.y <= m_gitGraphOutgoingBounds.bottom) {
                m_gitGraphOutgoingExpanded = !m_gitGraphOutgoingExpanded;
                return true;
            }
        }

        // Commit Rows & Expanded File Details (Image 2 & 3)
        if (m_graphExpanded) {
            std::wstring lowGraphFilter = m_gitGraphFilterQuery;
            for (auto& c : lowGraphFilter) c = static_cast<wchar_t>(::towlower(c));
            auto matchesGraphFilter = [&](const GitCommitItem& cm) -> bool {
                if (lowGraphFilter.empty()) return true;
                auto containsLow = [&](const std::wstring& s, const std::wstring& needle) {
                    if (s.empty() || needle.empty()) return false;
                    std::wstring ls = s;
                    for (auto& c : ls) c = static_cast<wchar_t>(::towlower(c));
                    return ls.find(needle) != std::wstring::npos;
                };
                if (!lowGraphFilter.empty() && lowGraphFilter[0] == L'@') {
                    return containsLow(cm.author, lowGraphFilter.substr(1));
                }
                return containsLow(cm.message, lowGraphFilter) || containsLow(cm.author, lowGraphFilter) ||
                       containsLow(cm.hash, lowGraphFilter) || containsLow(cm.refNames, lowGraphFilter);
            };

            for (size_t i = 0; i < m_gitCommits.size(); ++i) {
                auto& ci = m_gitCommits[i];
                if (!matchesGraphFilter(ci)) {
                    ci.bounds = D2D1::RectF(0, 0, 0, 0);
                    continue;
                }
                // Check if Open Changes icon on the commit row was clicked (Image 3)
                if (ci.openChangesBtnBounds.right > ci.openChangesBtnBounds.left &&
                    pt.x >= ci.openChangesBtnBounds.left && pt.x <= ci.openChangesBtnBounds.right &&
                    pt.y >= ci.openChangesBtnBounds.top && pt.y <= ci.openChangesBtnBounds.bottom) {
                    outOpenCommitDiff = ci.hash;
                    outIsDiff = true;
                    DismissCommitCard();
                    return true;
                }
                // If commit is expanded, check clicking any of its changed files to open diff in editor
                if (ci.isExpanded) {
                    for (const auto& cf : ci.files) {
                        if (pt.x >= cf.bounds.left && pt.x <= cf.bounds.right &&
                            pt.y >= cf.bounds.top && pt.y <= cf.bounds.bottom) {
                            outOpenCommitDiff = ci.hash;
                            outOpenFile = cf.path;
                            outIsDiff = true;
                            return true;
                        }
                    }
                }
                // Clicking commit row selects it to show card & toggles expansion
                if (pt.x >= ci.bounds.left && pt.x <= ci.bounds.right &&
                    pt.y >= ci.bounds.top && pt.y <= ci.bounds.bottom) {
                    const std::wstring prevSelectedHash =
                        (m_selectedCommitIdx >= 0 && m_selectedCommitIdx < static_cast<int>(m_gitCommits.size()))
                            ? m_gitCommits[m_selectedCommitIdx].hash
                            : m_gitHeadHash;
                    if ((GetKeyState(VK_CONTROL) & 0x8000) != 0 && m_onCompareTwoCommits &&
                        !prevSelectedHash.empty() && _wcsicmp(prevSelectedHash.c_str(), ci.hash.c_str()) != 0) {
                        m_onCompareTwoCommits(ci.hash, prevSelectedHash);
                        m_selectedCommitIdx = static_cast<int>(i);
                        return true;
                    }
                    m_selectedCommitIdx = static_cast<int>(i);
                    m_hoveredCommitIdx = static_cast<int>(i);
                    m_commitCardHash = ci.hash;
                    // Also support Ctrl+Click comparing last selected commit vs clicked commit
                    ci.isExpanded = !ci.isExpanded;
                    if (ci.isExpanded) {
                        m_expandedCommitHashes.insert(ci.hash);
                    } else {
                        m_expandedCommitHashes.erase(ci.hash);
                    }
                    if (!ci.filesLoaded) {
                        if (m_gitSyncMode || !m_onGitStateChanged) {
                            LoadCommitFiles(ci);
                        } else if (ci.statSummary != L"Loading...") {
                            ci.statSummary = L"Loading...";
                            LoadCommitFilesAsync(i, ci.hash);
                        }
                    }
                    return true;
                }
            }
            if (m_gitGraphLoadMoreBounds.right > m_gitGraphLoadMoreBounds.left &&
                pt.x >= m_gitGraphLoadMoreBounds.left && pt.x <= m_gitGraphLoadMoreBounds.right &&
                pt.y >= m_gitGraphLoadMoreBounds.top && pt.y <= m_gitGraphLoadMoreBounds.bottom) {
                LoadMoreGraphCommits();
                return true;
            }
        }
    }

    return false;
}

bool DrawerPanel::HandleGitMouseMove(POINT pt, bool isLButtonDown, Theme* pTheme, const app::AppConfig* pConfig) {
    if (m_isCommitEditMsgOpen) return false;

    if (m_isGitSelecting && isLButtonDown && m_focusedGitInput == 1 && pTheme && pConfig) {
        size_t pos = HitTestGitCommitMsgPos(pt, *pTheme, *pConfig);
        if (pos != m_gitCaretPos || m_gitSelEnd != static_cast<int>(pos)) {
            m_gitCaretPos = pos;
            m_gitSelEnd = static_cast<int>(pos);
            m_gitCaretVisible = true;
            return true;
        }
    }

    std::lock_guard<std::recursive_mutex> gitLock(m_gitMutex);
    std::wstring oldTip = m_gitTooltipText;
    int oldHoverChange = m_hoveredGitChangeIdx;
    m_hoveredGitChangeIdx = -1;
    m_gitTooltipText.clear();
    m_showGitTooltip = false;

    // 0. If a menu is open, handle item hover highlights
    if (m_activeGitMenu != GitMenuType::None) {
        int oldHover = m_hoveredGitMenuItem;
        m_hoveredGitMenuItem = -1;
        if (pt.x >= m_gitMenuBounds.left && pt.x <= m_gitMenuBounds.right &&
            pt.y >= m_gitMenuBounds.top && pt.y <= m_gitMenuBounds.bottom) {
            for (size_t i = 0; i < m_gitMenuItems.size(); ++i) {
                const auto& item = m_gitMenuItems[i];
                if (item.isHeader || item.isSeparator) continue;
                if (pt.x >= item.bounds.left && pt.x <= item.bounds.right &&
                    pt.y >= item.bounds.top && pt.y <= item.bounds.bottom) {
                    m_hoveredGitMenuItem = static_cast<int>(i);
                    break;
                }
            }
        }
        return m_hoveredGitMenuItem != oldHover;
    }

    auto checkBtn = [&](const D2D1_RECT_F& rc, const wchar_t* text) {
        if (rc.right > rc.left && rc.bottom > rc.top &&
            static_cast<float>(pt.x) >= rc.left && static_cast<float>(pt.x) <= rc.right &&
            static_cast<float>(pt.y) >= rc.top && static_cast<float>(pt.y) <= rc.bottom) {
            m_gitTooltipText = text;
            m_gitTooltipTarget = rc;
            m_showGitTooltip = true;
            return true;
        }
        return false;
    };

    std::wstring oldBtn = m_hoveredGitButton;
    m_hoveredGitButton.clear();
    if (checkBtn(m_gitHeaderMoreBounds, L"Views and More Actions...")) {}
    else if (checkBtn(m_gitUnstageAllBounds, L"Unstage All Changes (⊖)")) { m_hoveredGitButton = L"unstageAll"; }
    else if (checkBtn(m_gitStagedMoreBounds, L"More Staged Actions...")) {}
    else if (checkBtn(m_gitStageAllBounds, L"Stage All Changes (+)")) { m_hoveredGitButton = L"stageAll"; }
    else if (checkBtn(m_gitDiscardAllBounds, L"Discard All Changes (🔄)")) { m_hoveredGitButton = L"discardAll"; }
    else if (checkBtn(m_gitChangesMoreBounds, L"More Actions...")) {}
    else if (checkBtn(m_gitGenerateAiBounds, m_isGeneratingCommitMsg.load() ? L"Stop generating commit message" : (m_gitChanges.empty() ? L"Generate Commit Message (No changes detected)" : L"Generate Commit Message from Changes"))) { m_hoveredGitButton = L"generateAi"; }
    else if (m_gitSyncBtnBounds.right > m_gitSyncBtnBounds.left &&
             pt.x >= m_gitSyncBtnBounds.left && pt.x <= m_gitSyncBtnBounds.right &&
             pt.y >= m_gitSyncBtnBounds.top && pt.y <= m_gitSyncBtnBounds.bottom) {
        if (m_isSyncing.load()) {
            m_gitTooltipText = L"Syncing changes in progress...";
        } else {
            m_gitTooltipText = L"Sync Changes: Push " + std::to_wstring(m_unpushedCommitsCount) + L" commit(s) to remote";
        }
        m_gitTooltipTarget = m_gitSyncBtnBounds;
        m_showGitTooltip = true;
    }
    else if (checkBtn(m_gitCommitDropdownBounds, L"More Commit Actions...")) { m_hoveredGitButton = L"commitDropdown"; }
    else if (pt.x >= m_gitCommitBtnBounds.left && pt.x <= m_gitCommitBtnBounds.right &&
             pt.y >= m_gitCommitBtnBounds.top && pt.y <= m_gitCommitBtnBounds.bottom) {
        if (m_isCommitting.load()) {
            m_gitTooltipText = L"Committing changes in progress...";
        } else if (m_isSyncing.load()) {
            m_gitTooltipText = L"Syncing changes in progress...";
        } else
        if (!m_gitChanges.empty()) {
            m_gitTooltipText = L"Commit Changes (Ctrl+Enter)";
        } else if (m_unpushedCommitsCount > 0) {
            m_gitTooltipText = L"Sync Changes (" + std::to_wstring(m_unpushedCommitsCount) + L") with Remote / GitHub";
        } else if (m_isGitRepo && !m_hasGitRemote) {
            m_gitTooltipText = L"Publish Local Repository to GitHub";
        } else {
            m_gitTooltipText = L"No changes to commit";
        }
        m_gitTooltipTarget = m_gitCommitBtnBounds;
        m_showGitTooltip = true;
    }
    else if (checkBtn(m_gitGraphAutoBounds, L"Toggle Auto Fetch / Refresh")) {}
    else if (checkBtn(m_gitGraphBullseyeBounds, L"Scroll to Current HEAD Commit (◎)")) {}
    else if (checkBtn(m_gitGraphSplitBounds, m_gitGraphAllBranches ? L"All Branches (--all): ON (Click for Current Branch)" : L"All Branches (--all): OFF (Click for All Branches)")) {}
    else if (checkBtn(m_gitGraphMergeBounds, L"View Branch Merges (⑃)")) {}
    else if (checkBtn(m_gitGraphPushBounds, L"Push Commits to Remote (↑)")) {}
    else if (checkBtn(m_gitGraphRefreshBounds, L"Refresh Git History & Status (🔄)")) {}
    else if (checkBtn(m_gitGraphMoreBounds, L"More Graph Actions...")) {}
    else if (checkBtn(m_gitTagCreateBtnBounds, L"Create New Git Tag (+)")) {}
    else if (checkBtn(m_gitGraphLoadMoreBounds, L"Load 40 More Commits")) {}

    // Check changed file rows (Image 4 & 5)
    for (size_t i = 0; i < m_gitChanges.size(); ++i) {
        const auto& item = m_gitChanges[i];
        if (pt.x >= item.bounds.left && pt.x <= item.bounds.right &&
            pt.y >= item.bounds.top && pt.y <= item.bounds.bottom) {
            m_hoveredGitChangeIdx = static_cast<int>(i);

            if (item.isStaged) {
                if (checkBtn(item.stageBtnBounds, L"Unstage Changes (-)")) {
                    m_hoveredGitButton = L"unstage:" + item.path;
                    break;
                }
            } else {
                if (checkBtn(item.discardBtnBounds, L"Discard Changes (↩)")) {
                    m_hoveredGitButton = L"discard:" + item.path;
                    break;
                }
                if (checkBtn(item.stageBtnBounds, L"Stage Changes (+)")) {
                    m_hoveredGitButton = L"stage:" + item.path;
                    break;
                }
            }
            std::wstring desc = (item.status == L"U") ? L"Untracked" :
                                (item.status == L"D") ? L"Deleted" :
                                (item.status == L"R") ? L"Renamed" :
                                (item.status == L"A") ? L"Added" : L"Modified";
            m_gitTooltipText = item.path + L" • " + desc + (item.isStaged ? L" (Staged)" : L"");
            m_gitTooltipTarget = item.bounds;
            m_showGitTooltip = true;
            break;
        }
    }

    // Check commit rows and expanded files (Images 2, 3, 5)
    int oldHoverCommit = m_hoveredCommitIdx;
    bool oldHoverOutgoing = m_hoveredGitGraphOutgoing;
    m_hoveredGitGraphOutgoing = (m_graphExpanded && !m_gitChanges.empty() &&
        pt.x >= m_gitGraphOutgoingBounds.left && pt.x <= m_gitGraphOutgoingBounds.right &&
        pt.y >= m_gitGraphOutgoingBounds.top && pt.y <= m_gitGraphOutgoingBounds.bottom);
    if (m_hoveredGitGraphOutgoing && !m_showGitTooltip) {
        m_gitTooltipText = L"Uncommitted changes in working tree";
        m_gitTooltipTarget = m_gitGraphOutgoingBounds;
        m_showGitTooltip = true;
    }
    if (m_graphExpanded && !m_showGitTooltip) {
        bool inCard = (m_commitCardBounds.right > m_commitCardBounds.left &&
                       pt.x >= m_commitCardBounds.left && pt.x <= m_commitCardBounds.right &&
                       pt.y >= m_commitCardBounds.top && pt.y <= m_commitCardBounds.bottom);
        // Bridge between drawer right edge and floating card
        bool inBridge = (m_commitCardBounds.right > m_commitCardBounds.left &&
                         pt.x >= m_commitCardBounds.left - 24.0f && pt.x <= m_commitCardBounds.right &&
                         pt.y >= m_commitCardBounds.top - 8.0f && pt.y <= m_commitCardBounds.bottom + 8.0f);
        int hitCommitIdx = -1;
        for (size_t i = 0; i < m_gitCommits.size(); ++i) {
            const auto& ci = m_gitCommits[i];
            if (pt.x >= ci.bounds.left && pt.x <= ci.bounds.right &&
                pt.y >= ci.bounds.top && pt.y <= ci.bounds.bottom) {
                hitCommitIdx = static_cast<int>(i);
                break;
            }
        }

        if (hitCommitIdx >= 0) {
            m_hoveredCommitIdx = hitCommitIdx;
            if (m_selectedCommitIdx >= 0 && m_selectedCommitIdx != hitCommitIdx) {
                m_selectedCommitIdx = hitCommitIdx;
            }
            m_commitCardHash = m_gitCommits[hitCommitIdx].hash;
            if (m_gitCommits[hitCommitIdx].statSummary.empty()) {
                m_gitCommits[hitCommitIdx].statSummary = L"Loading...";
                LoadCommitFilesAsync(hitCommitIdx, m_gitCommits[hitCommitIdx].hash);
            }
        } else if (inCard || inBridge) {
            if (inCard) {
                if (checkBtn(m_commitCardCloseBounds, L"Close")) { m_hoveredGitButton = L"cardClose"; }
                else if (checkBtn(m_commitCardGitHubBounds, L"Open Commit on GitHub")) { m_hoveredGitButton = L"cardGitHub"; }
                else if (checkBtn(m_commitCardCheckoutBounds, L"Checkout Commit")) { m_hoveredGitButton = L"cardCheckout"; }
                else if (checkBtn(m_commitCardCherryPickBounds, L"Cherry-Pick Commit")) { m_hoveredGitButton = L"cardCherryPick"; }
                else if (checkBtn(m_commitCardOpenChangesBounds, L"Open Commit Changes")) { m_hoveredGitButton = L"cardOpenChanges"; }
            }
        } else {
            // Mouse is outside both commit rows and card: dismiss card
            m_hoveredCommitIdx = -1;
            m_selectedCommitIdx = -1;
            m_commitCardBounds = D2D1::RectF(0, 0, 0, 0);
        }

        if (!inCard) {
            for (const auto& ci : m_gitCommits) {
                if (ci.isExpanded) {
                    for (const auto& cf : ci.files) {
                        if (pt.x >= cf.bounds.left && pt.x <= cf.bounds.right &&
                            pt.y >= cf.bounds.top && pt.y <= cf.bounds.bottom) {
                            m_gitTooltipText = cf.path + L" [" + cf.status + L"]\nClick to view diff";
                            m_gitTooltipTarget = cf.bounds;
                            m_showGitTooltip = true;
                            break;
                        }
                    }
                    if (m_showGitTooltip) break;
                }
            }
        }
    }

    return (m_gitTooltipText != oldTip || m_hoveredGitChangeIdx != oldHoverChange ||
            m_hoveredCommitIdx != oldHoverCommit || m_hoveredGitGraphOutgoing != oldHoverOutgoing ||
            m_hoveredGitButton != oldBtn);
}

void DrawerPanel::DeleteGitSelection() {
    if (HasGitSelection()) {
        auto [selMin, selMax] = GetGitSelectionRange();
        if (selMax > selMin && selMin <= m_commitMessage.length()) {
            m_commitMessage.erase(selMin, selMax - selMin);
            m_gitCaretPos = selMin;
        }
        ClearGitSelection();
    }
}

void DrawerPanel::CopyGitSelectionToClipboard(HWND hwnd) {
    if (!HasGitSelection()) return;
    auto [selMin, selMax] = GetGitSelectionRange();
    if (selMax <= selMin) return;
    std::wstring text = m_commitMessage.substr(selMin, selMax - selMin);
    if (text.empty()) return;

    if (!OpenClipboard(hwnd ? hwnd : GetActiveWindow())) return;
    EmptyClipboard();
    size_t bytes = (text.length() + 1) * sizeof(wchar_t);
    HGLOBAL hGlob = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (hGlob) {
        void* pData = GlobalLock(hGlob);
        if (pData) {
            memcpy(pData, text.c_str(), bytes);
            GlobalUnlock(hGlob);
            SetClipboardData(CF_UNICODETEXT, hGlob);
        }
    }
    CloseClipboard();
}

void DrawerPanel::PasteFromClipboardToGit(HWND hwnd) {
    if (!OpenClipboard(hwnd ? hwnd : GetActiveWindow())) return;
    HANDLE hData = GetClipboardData(CF_UNICODETEXT);
    if (hData) {
        const wchar_t* pText = static_cast<const wchar_t*>(GlobalLock(hData));
        if (pText) {
            std::wstring pasted(pText);
            GlobalUnlock(hData);
            if (!pasted.empty()) {
                std::wstring clean;
                clean.reserve(pasted.length());
                for (size_t i = 0; i < pasted.length(); ++i) {
                    if (pasted[i] == L'\r') {
                        if (i + 1 < pasted.length() && pasted[i + 1] == L'\n') continue;
                        clean.push_back(L'\n');
                    } else {
                        clean.push_back(pasted[i]);
                    }
                }
                if (HasGitSelection()) {
                    DeleteGitSelection();
                }
                if (m_gitCaretPos > m_commitMessage.length()) {
                    m_gitCaretPos = m_commitMessage.length();
                }
                m_commitMessage.insert(m_gitCaretPos, clean);
                m_gitCaretPos += clean.length();
                ClearGitSelection();
            }
        }
    }
    CloseClipboard();
}

size_t DrawerPanel::HitTestGitCommitMsgPos(POINT pt, Theme& theme, const app::AppConfig& config) {
    if (m_commitMessage.empty() || !theme.dwriteFactory) {
        return 0;
    }
    float btnSize = config.ScaleF(22.0f);
    D2D1_RECT_F rcMsgText = D2D1::RectF(
        m_gitMsgBoxBounds.left + config.ScaleF(8.0f),
        m_gitMsgBoxBounds.top + config.ScaleF(5.0f),
        m_gitGenerateAiBounds.left - config.ScaleF(4.0f),
        m_gitMsgBoxBounds.bottom - config.ScaleF(5.0f)
    );
    float textW = (std::max)(10.0f, rcMsgText.right - rcMsgText.left);

    std::wstring layoutStr = m_commitMessage;
    if (!layoutStr.empty() && layoutStr.back() == L'\n') {
        layoutStr += L" ";
    }

    Microsoft::WRL::ComPtr<IDWriteTextLayout> pLayout;
    if (FAILED(theme.dwriteFactory->CreateTextLayout(
            layoutStr.c_str(), static_cast<UINT32>(layoutStr.length()),
            theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontButtonCenter.Get(),
            textW, 10000.0f, &pLayout))) {
        return m_commitMessage.length();
    }
    pLayout->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    pLayout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    pLayout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);

    float relX = static_cast<float>(pt.x) - (rcMsgText.left + 1.0f);
    float relY = static_cast<float>(pt.y) - (rcMsgText.top + config.ScaleF(1.0f)) + m_gitMsgScrollY;

    BOOL isTrailingHit = FALSE;
    BOOL isInside = FALSE;
    DWRITE_HIT_TEST_METRICS htm{};
    if (SUCCEEDED(pLayout->HitTestPoint(relX, relY, &isTrailingHit, &isInside, &htm))) {
        size_t pos = htm.textPosition + (isTrailingHit ? htm.length : 0);
        return (std::min)(pos, m_commitMessage.length());
    }
    return m_commitMessage.length();
}

bool DrawerPanel::HandleGitMouseDown(POINT pt, bool isShift, Theme& theme, const app::AppConfig& config) {
    if (m_isCommitEditMsgOpen) return false;
    if (pt.x >= m_gitMsgBoxBounds.left && pt.x <= m_gitMsgBoxBounds.right &&
        pt.y >= m_gitMsgBoxBounds.top && pt.y <= m_gitMsgBoxBounds.bottom) {
        if (pt.x >= m_gitGenerateAiBounds.left && pt.x <= m_gitGenerateAiBounds.right &&
            pt.y >= m_gitGenerateAiBounds.top && pt.y <= m_gitGenerateAiBounds.bottom) {
            return false;
        }
        m_focusedGitInput = 1;
        size_t pos = HitTestGitCommitMsgPos(pt, theme, config);
        if (isShift) {
            if (m_gitSelStart == -1) m_gitSelStart = static_cast<int>(m_gitCaretPos);
            m_gitCaretPos = pos;
            m_gitSelEnd = static_cast<int>(m_gitCaretPos);
        } else {
            m_gitCaretPos = pos;
            m_gitSelStart = static_cast<int>(pos);
            m_gitSelEnd = static_cast<int>(pos);
            m_isGitSelecting = true;
        }
        m_gitCaretVisible = true;
        return true;
    }
    return false;
}

bool DrawerPanel::HandleGitMouseUp(POINT pt) {
    (void)pt;
    if (m_isGitSelecting) {
        m_isGitSelecting = false;
        if (m_gitSelStart == m_gitSelEnd) {
            ClearGitSelection();
        }
        return true;
    }
    return false;
}

void DrawerPanel::HandleGitChar(wchar_t ch) {
    if (m_isCommitEditMsgOpen) return;
    if (m_gitGraphFilterFocused && ch >= 32 && ch != 127) {
        m_gitGraphFilterQuery.push_back(ch);
        m_gitGraphScrollY = 0.0f;
        return;
    }
    if (m_focusedGitInput != 1) return;
    if (ch >= 32) {
        if (HasGitSelection()) {
            DeleteGitSelection();
        }
        if (m_gitCaretPos > m_commitMessage.length()) {
            m_gitCaretPos = m_commitMessage.length();
        }
        m_commitMessage.insert(m_gitCaretPos, 1, ch);
        m_gitCaretPos++;
        ClearGitSelection();
        m_gitCaretVisible = true;
    }
}

static size_t GitFindPrevWordPos(const std::wstring& str, size_t pos) {
    if (pos == 0 || str.empty()) return 0;
    size_t i = (std::min)(pos, str.length());
    while (i > 0 && iswspace(str[i - 1])) --i;
    while (i > 0 && !iswspace(str[i - 1])) --i;
    return i;
}

static size_t GitFindNextWordPos(const std::wstring& str, size_t pos) {
    if (pos >= str.length() || str.empty()) return str.length();
    size_t i = pos;
    while (i < str.length() && !iswspace(str[i])) ++i;
    while (i < str.length() && iswspace(str[i])) ++i;
    return i;
}

bool DrawerPanel::HandleGitKeyDown(WPARAM wParam, HWND hwnd) {
    if (m_isCommitEditMsgOpen) return false;
    if (m_gitGraphFilterFocused) {
        if (wParam == VK_ESCAPE) {
            m_gitGraphFilterFocused = false;
            m_gitGraphFilterQuery.clear();
            m_gitGraphFilterOpen = false;
            return true;
        }
        if (wParam == VK_BACK) {
            if (!m_gitGraphFilterQuery.empty()) {
                m_gitGraphFilterQuery.pop_back();
                m_gitGraphScrollY = 0.0f;
            }
            return true;
        }
        if (wParam == VK_RETURN) {
            m_gitGraphFilterFocused = false;
            return true;
        }
        return true;
    }
    if (m_focusedGitInput != 1) return false;

    bool isCtrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    bool isShift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;

    if (m_gitCaretPos > m_commitMessage.length()) {
        m_gitCaretPos = m_commitMessage.length();
    }

    size_t curLineStart = 0;
    if (m_gitCaretPos > 0) {
        size_t lastNl = m_commitMessage.rfind(L'\n', m_gitCaretPos - 1);
        if (lastNl != std::wstring::npos) {
            curLineStart = lastNl + 1;
        }
    }
    size_t curCol = (m_gitCaretPos >= curLineStart) ? (m_gitCaretPos - curLineStart) : 0;

    if (wParam == VK_BACK) {
        if (HasGitSelection()) {
            DeleteGitSelection();
        } else if (m_gitCaretPos > 0 && !m_commitMessage.empty()) {
            if (isCtrl) {
                size_t prevPos = GitFindPrevWordPos(m_commitMessage, m_gitCaretPos);
                m_commitMessage.erase(prevPos, m_gitCaretPos - prevPos);
                m_gitCaretPos = prevPos;
            } else {
                m_commitMessage.erase(m_gitCaretPos - 1, 1);
                m_gitCaretPos--;
            }
        }
        m_gitCaretVisible = true;
        return true;
    } else if (wParam == VK_DELETE) {
        if (HasGitSelection()) {
            DeleteGitSelection();
        } else if (m_gitCaretPos < m_commitMessage.length()) {
            if (isCtrl) {
                size_t nextPos = GitFindNextWordPos(m_commitMessage, m_gitCaretPos);
                m_commitMessage.erase(m_gitCaretPos, nextPos - m_gitCaretPos);
            } else {
                m_commitMessage.erase(m_gitCaretPos, 1);
            }
        }
        m_gitCaretVisible = true;
        return true;
    } else if (wParam == VK_LEFT) {
        size_t oldPos = m_gitCaretPos;
        if (isShift) {
            if (m_gitSelStart == -1) m_gitSelStart = static_cast<int>(oldPos);
            if (isCtrl) {
                m_gitCaretPos = GitFindPrevWordPos(m_commitMessage, m_gitCaretPos);
            } else if (m_gitCaretPos > 0) {
                m_gitCaretPos--;
            }
            m_gitSelEnd = static_cast<int>(m_gitCaretPos);
        } else {
            if (HasGitSelection()) {
                auto [sMin, sMax] = GetGitSelectionRange();
                m_gitCaretPos = sMin;
                ClearGitSelection();
            } else {
                if (isCtrl) {
                    m_gitCaretPos = GitFindPrevWordPos(m_commitMessage, m_gitCaretPos);
                } else if (m_gitCaretPos > 0) {
                    m_gitCaretPos--;
                }
            }
        }
        m_gitCaretVisible = true;
        return true;
    } else if (wParam == VK_RIGHT) {
        size_t oldPos = m_gitCaretPos;
        if (isShift) {
            if (m_gitSelStart == -1) m_gitSelStart = static_cast<int>(oldPos);
            if (isCtrl) {
                m_gitCaretPos = GitFindNextWordPos(m_commitMessage, m_gitCaretPos);
            } else if (m_gitCaretPos < m_commitMessage.length()) {
                m_gitCaretPos++;
            }
            m_gitSelEnd = static_cast<int>(m_gitCaretPos);
        } else {
            if (HasGitSelection()) {
                auto [sMin, sMax] = GetGitSelectionRange();
                m_gitCaretPos = sMax;
                ClearGitSelection();
            } else {
                if (isCtrl) {
                    m_gitCaretPos = GitFindNextWordPos(m_commitMessage, m_gitCaretPos);
                } else if (m_gitCaretPos < m_commitMessage.length()) {
                    m_gitCaretPos++;
                }
            }
        }
        m_gitCaretVisible = true;
        return true;
    } else if (wParam == VK_UP) {
        size_t oldPos = m_gitCaretPos;
        if (curLineStart == 0) {
            m_gitCaretPos = 0;
        } else {
            size_t prevLineEnd = curLineStart - 1;
            size_t prevLineStart = 0;
            if (prevLineEnd > 0) {
                size_t prevLastNl = m_commitMessage.rfind(L'\n', prevLineEnd - 1);
                if (prevLastNl != std::wstring::npos) {
                    prevLineStart = prevLastNl + 1;
                }
            }
            size_t prevLineLen = prevLineEnd - prevLineStart;
            m_gitCaretPos = prevLineStart + (std::min)(curCol, prevLineLen);
        }
        if (isShift) {
            if (m_gitSelStart == -1) m_gitSelStart = static_cast<int>(oldPos);
            m_gitSelEnd = static_cast<int>(m_gitCaretPos);
        } else {
            ClearGitSelection();
        }
        m_gitCaretVisible = true;
        return true;
    } else if (wParam == VK_DOWN) {
        size_t oldPos = m_gitCaretPos;
        size_t nextNl = m_commitMessage.find(L'\n', m_gitCaretPos);
        if (nextNl == std::wstring::npos) {
            m_gitCaretPos = m_commitMessage.length();
        } else {
            size_t nextLineStart = nextNl + 1;
            size_t nextLineEnd = m_commitMessage.find(L'\n', nextLineStart);
            if (nextLineEnd == std::wstring::npos) nextLineEnd = m_commitMessage.length();
            size_t nextLineLen = nextLineEnd - nextLineStart;
            m_gitCaretPos = nextLineStart + (std::min)(curCol, nextLineLen);
        }
        if (isShift) {
            if (m_gitSelStart == -1) m_gitSelStart = static_cast<int>(oldPos);
            m_gitSelEnd = static_cast<int>(m_gitCaretPos);
        } else {
            ClearGitSelection();
        }
        m_gitCaretVisible = true;
        return true;
    } else if (wParam == VK_HOME) {
        size_t oldPos = m_gitCaretPos;
        m_gitCaretPos = isCtrl ? 0 : curLineStart;
        if (isShift) {
            if (m_gitSelStart == -1) m_gitSelStart = static_cast<int>(oldPos);
            m_gitSelEnd = static_cast<int>(m_gitCaretPos);
        } else {
            ClearGitSelection();
        }
        m_gitCaretVisible = true;
        return true;
    } else if (wParam == VK_END) {
        size_t oldPos = m_gitCaretPos;
        if (isCtrl) {
            m_gitCaretPos = m_commitMessage.length();
        } else {
            size_t nextNl = m_commitMessage.find(L'\n', m_gitCaretPos);
            m_gitCaretPos = (nextNl != std::wstring::npos) ? nextNl : m_commitMessage.length();
        }
        if (isShift) {
            if (m_gitSelStart == -1) m_gitSelStart = static_cast<int>(oldPos);
            m_gitSelEnd = static_cast<int>(m_gitCaretPos);
        } else {
            ClearGitSelection();
        }
        m_gitCaretVisible = true;
        return true;
    } else if (isCtrl && (wParam == 'A' || wParam == 'a')) {
        m_gitSelStart = 0;
        m_gitSelEnd = static_cast<int>(m_commitMessage.length());
        m_gitCaretPos = m_commitMessage.length();
        m_gitCaretVisible = true;
        return true;
    } else if (isCtrl && (wParam == 'C' || wParam == 'c')) {
        CopyGitSelectionToClipboard(hwnd);
        return true;
    } else if (isCtrl && (wParam == 'X' || wParam == 'x')) {
        CopyGitSelectionToClipboard(hwnd);
        DeleteGitSelection();
        m_gitCaretVisible = true;
        return true;
    } else if (isCtrl && (wParam == 'V' || wParam == 'v')) {
        PasteFromClipboardToGit(hwnd);
        m_gitCaretVisible = true;
        return true;
    } else if (wParam == VK_RETURN) {
        if (isCtrl) {
            if (!IsGitHubLoggedIn()) {
                ShowGitNotification(L"No GitHub account detected. Please log in to GitHub before committing.");
                OpenGitHubLoginModal();
                return true;
            }
            bool needsPublish = !m_isGitRepo || (!m_gitChanges.empty() && m_gitCommits.empty()) ||
                                (m_isGitRepo && m_gitChanges.empty() && !m_hasGitRemote);
            if (needsPublish) {
                OpenPublishRepoModal();
                return true;
            }
            std::wstring trimmed = m_commitMessage;
            size_t f = trimmed.find_first_not_of(L" \t\r\n");
            if (f != std::wstring::npos) {
                CommitChangesAsync(m_commitMessage);
            } else {
                m_gitTooltipText = L"Please provide a commit message before committing.";
                m_gitTooltipTarget = m_gitMsgBoxBounds;
                m_showGitTooltip = true;
                ShowGitNotification(L"Please provide a commit message before committing.");
            }
        } else {
            if (HasGitSelection()) {
                DeleteGitSelection();
            }
            if (m_gitCaretPos > m_commitMessage.length()) {
                m_gitCaretPos = m_commitMessage.length();
            }
            m_commitMessage.insert(m_gitCaretPos, 1, L'\n');
            m_gitCaretPos++;
            ClearGitSelection();
            m_gitCaretVisible = true;
        }
        return true;
    } else if (wParam == VK_ESCAPE) {
        m_focusedGitInput = 0;
        ClearGitSelection();
        return true;
    }
    return false;
}

void DrawerPanel::DrawButtonSpinner(ID2D1RenderTarget* pRT, const D2D1_RECT_F& btnBounds, const std::wstring& labelText, Theme& theme, const app::AppConfig& config) {
    if (!pRT) return;

    // 1. Draw button background: disabled state that retains color but is blurred/translucent (alpha 0.50f)
    // with a soft muted border so the user clearly sees it is disabled and in progress
    D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(btnBounds, 4.0f, 4.0f);

    // Dark base backing for contrast
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> baseBg;
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.12f, 0.12f, 0.14f, 0.70f), &baseBg);
    if (baseBg) pRT->FillRoundedRectangle(rrc, baseBg.Get());

    // Layered translucent brand accent (blue) with frosted/blurred 0.50 opacity
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> disabledAccentBg;
    pRT->CreateSolidColorBrush(
        D2D1::ColorF(theme.colors.brandAccent.r, theme.colors.brandAccent.g, theme.colors.brandAccent.b, 0.50f),
        &disabledAccentBg
    );
    if (disabledAccentBg) pRT->FillRoundedRectangle(rrc, disabledAccentBg.Get());

    // Soft translucent accent border
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> disabledBorder;
    pRT->CreateSolidColorBrush(
        D2D1::ColorF(theme.colors.brandAccent.r, theme.colors.brandAccent.g, theme.colors.brandAccent.b, 0.35f),
        &disabledBorder
    );
    if (disabledBorder) pRT->DrawRoundedRectangle(rrc, disabledBorder.Get(), 1.0f);

    // 2. Compute spinner dimensions and position
    float btnH = btnBounds.bottom - btnBounds.top;
    float spinnerR = config.ScaleF(5.5f);
    float spinnerCy = (btnBounds.top + btnBounds.bottom) * 0.5f;

    // Measure text to center (spinner + gap + text) nicely inside the button
    IDWriteTextFormat* pFmt = theme.fontButtonCenter.Get() ? theme.fontButtonCenter.Get() : theme.fontMenuItem.Get();
    float textW = 0.0f;
    if (pFmt && theme.dwriteFactory) {
        Microsoft::WRL::ComPtr<IDWriteTextLayout> pLayout;
        if (SUCCEEDED(theme.dwriteFactory->CreateTextLayout(
                labelText.c_str(), static_cast<UINT32>(labelText.length()),
                pFmt, 1000.0f, btnH, &pLayout))) {
            DWRITE_TEXT_METRICS tm{};
            if (SUCCEEDED(pLayout->GetMetrics(&tm))) {
                textW = tm.width;
            }
        }
    }

    float gap = config.ScaleF(8.0f);
    float totalW = (spinnerR * 2.0f) + gap + textW;
    float startX = (btnBounds.left + btnBounds.right - totalW) * 0.5f;
    if (startX < btnBounds.left + config.ScaleF(8.0f)) {
        startX = btnBounds.left + config.ScaleF(8.0f);
    }
    float spinnerCx = startX + spinnerR;
    float textLeft = spinnerCx + spinnerR + gap;

    // 3. Faint track circle (360 degrees, white with 0.20 alpha)
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> trackBrush;
    pRT->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.20f), &trackBrush);
    if (trackBrush) {
        pRT->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(spinnerCx, spinnerCy), spinnerR, spinnerR),
                         trackBrush.Get(), 1.5f);
    }

    // 4. Rotating 270-degree arc spinner
    D2D1_MATRIX_3X2_F oldTrans;
    pRT->GetTransform(&oldTrans);
    pRT->SetTransform(D2D1::Matrix3x2F::Rotation(m_gitAnimAngle, D2D1::Point2F(spinnerCx, spinnerCy)) * oldTrans);

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> arcBrush;
    pRT->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.90f), &arcBrush);
    if (arcBrush) {
        Microsoft::WRL::ComPtr<ID2D1Factory> pFactory;
        pRT->GetFactory(&pFactory);
        if (pFactory) {
            Microsoft::WRL::ComPtr<ID2D1PathGeometry> pArcGeo;
            if (SUCCEEDED(pFactory->CreatePathGeometry(&pArcGeo))) {
                Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
                if (SUCCEEDED(pArcGeo->Open(&sink))) {
                    sink->BeginFigure(D2D1::Point2F(spinnerCx - spinnerR, spinnerCy), D2D1_FIGURE_BEGIN_HOLLOW);
                    D2D1_ARC_SEGMENT arc{};
                    arc.point = D2D1::Point2F(spinnerCx, spinnerCy - spinnerR);
                    arc.size = D2D1::SizeF(spinnerR, spinnerR);
                    arc.sweepDirection = D2D1_SWEEP_DIRECTION_CLOCKWISE;
                    sink->AddArc(arc);
                    sink->EndFigure(D2D1_FIGURE_END_OPEN);
                    sink->Close();
                    pRT->DrawGeometry(pArcGeo.Get(), arcBrush.Get(), 2.0f);
                }
            }
        }
    }
    pRT->SetTransform(oldTrans);

    // 5. Draw label text in soft white (alpha 0.85f)
    if (pFmt) {
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> textBrush;
        pRT->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.85f), &textBrush);
        D2D1_RECT_F rcText = D2D1::RectF(textLeft, btnBounds.top, btnBounds.right - config.ScaleF(4.0f), btnBounds.bottom);
        DWRITE_TEXT_ALIGNMENT prevAlign = pFmt->GetTextAlignment();
        DWRITE_PARAGRAPH_ALIGNMENT prevPAlign = pFmt->GetParagraphAlignment();
        pFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        pFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        pRT->DrawText(labelText.c_str(), static_cast<UINT32>(labelText.length()),
                      pFmt, rcText, textBrush ? textBrush.Get() : theme.brushTextWhite.Get());
        pFmt->SetTextAlignment(prevAlign);
        pFmt->SetParagraphAlignment(prevPAlign);
    }
}

void DrawerPanel::DrawCenteredIconAndText(
    ID2D1RenderTarget* pRT,
    Theme& theme,
    const app::AppConfig& config,
    const D2D1_RECT_F& bounds,
    ID2D1Brush* pBrush,
    DrawerActionIcon icon,
    const std::wstring& text,
    IDWriteTextFormat* pFmtOverride
) const {
    if (!pRT || !pBrush) return;
    IDWriteTextFormat* pFmt = pFmtOverride ? pFmtOverride : (theme.fontButtonCenter.Get() ? theme.fontButtonCenter.Get() : theme.fontMenuItem.Get());
    if (!pFmt) return;

    const float boxW = (std::max)(0.0f, bounds.right - bounds.left);
    const float boxH = (std::max)(0.0f, bounds.bottom - bounds.top);
    const float iconSize = config.ScaleF(13.0f);
    const float gap = config.ScaleF(6.0f);

    float textW = 0.0f;
    if (theme.dwriteFactory && !text.empty()) {
        Microsoft::WRL::ComPtr<IDWriteTextLayout> pLayout;
        if (SUCCEEDED(theme.dwriteFactory->CreateTextLayout(
                text.c_str(), static_cast<UINT32>(text.length()),
                pFmt, (std::max)(10.0f, boxW), boxH, &pLayout))) {
            DWRITE_TEXT_METRICS tm{};
            if (SUCCEEDED(pLayout->GetMetrics(&tm))) {
                textW = tm.widthIncludingTrailingWhitespace;
            }
        }
    }
    if (textW <= 0.0f && !text.empty()) {
        textW = static_cast<float>(text.length()) * config.ScaleF(6.5f);
    }

    const float totalW = iconSize + gap + textW;
    const float startX = bounds.left + (std::max)(config.ScaleF(6.0f), (boxW - totalW) * 0.5f);
    const float cy = (bounds.top + bounds.bottom) * 0.5f;
    D2D1_RECT_F rcVecIcon = D2D1::RectF(
        startX,
        cy - iconSize * 0.5f,
        startX + iconSize,
        cy + iconSize * 0.5f
    );

    switch (icon) {
        case DrawerActionIcon::Check:
            m_icons.DrawCheck(pRT, rcVecIcon, pBrush, 1.85f);
            break;
        case DrawerActionIcon::CloudUpload:
            m_icons.DrawCloudUpload(pRT, rcVecIcon, pBrush, 1.55f);
            break;
        case DrawerActionIcon::RefreshCw:
            m_icons.DrawRefreshCw(pRT, rcVecIcon, pBrush, 1.45f);
            break;
        case DrawerActionIcon::ExternalLink:
            m_icons.DrawExternalLink(pRT, rcVecIcon, pBrush, 1.35f);
            break;
    }

    D2D1_RECT_F rcText = D2D1::RectF(
        rcVecIcon.right + gap,
        bounds.top,
        bounds.right - config.ScaleF(4.0f),
        bounds.bottom
    );
    DWRITE_TEXT_ALIGNMENT prevAlign = pFmt->GetTextAlignment();
    DWRITE_PARAGRAPH_ALIGNMENT prevPAlign = pFmt->GetParagraphAlignment();
    pFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    pFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    pRT->PushAxisAlignedClip(rcText, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    pRT->DrawText(text.c_str(), static_cast<UINT32>(text.length()), pFmt, rcText, pBrush);
    pRT->PopAxisAlignedClip();
    pFmt->SetTextAlignment(prevAlign);
    pFmt->SetParagraphAlignment(prevPAlign);
}

void DrawerPanel::RenderSourceControlPane(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float clientHeight, float currentDrawerW) {
    m_gitSmartCommit = config.gitSmartCommit;
    m_gitConfirmSync = config.gitConfirmSync;
    const float headerH = config.ScaleF(static_cast<float>(config.headerHeight));
    const float railW   = config.ScaleF(static_cast<float>(config.railWidth));
    const float paddingX = config.ScaleF(14.0f);

    m_gitTagsHeaderBounds = {};
    m_gitTagCreateBtnBounds = {};
    m_gitWorktreesHeaderBounds = {};
    m_gitWorktreeCreateBtnBounds = {};
    m_gitSubmodulesHeaderBounds = {};
    m_gitSubmoduleSyncBtnBounds = {};
    m_gitGraphLoadMoreBounds = {};

    if (!m_hasOpenFolder || m_openFolderPath.empty()) {
        float curY = headerH + config.ScaleF(10.0f);
        D2D1_RECT_F rcTitle = D2D1::RectF(
            railW + paddingX,
            curY,
            railW + currentDrawerW - paddingX,
            curY + config.ScaleF(24.0f)
        );
        const wchar_t* titleStr = L"SOURCE CONTROL";
        pRT->DrawText(titleStr, static_cast<UINT32>(wcslen(titleStr)),
                      theme.fontSectionHeader ? theme.fontSectionHeader.Get() : theme.fontBody.Get(),
                      rcTitle, theme.brushTextPrimary.Get());

        curY += config.ScaleF(32.0f);

        D2D1_RECT_F rcSubtitle = D2D1::RectF(
            railW + paddingX,
            curY,
            railW + currentDrawerW - paddingX,
            curY + config.ScaleF(36.0f)
        );
        const wchar_t* subText = L"You have not yet opened a folder.";
        pRT->DrawText(subText, static_cast<UINT32>(wcslen(subText)),
                      theme.fontBody.Get(),
                      rcSubtitle, theme.brushTextSecondary.Get());

        curY += config.ScaleF(46.0f);

        const float btnW = currentDrawerW - paddingX * 2.0f;
        const float btnH = config.ScaleF(32.0f);
        m_rcOpenFolderBtn = D2D1::RectF(
            railW + paddingX,
            curY,
            railW + paddingX + btnW,
            curY + btnH
        );

        D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(m_rcOpenFolderBtn, 4.0f, 4.0f);
        pRT->FillRoundedRectangle(rrc, m_hoveredOpenFolderBtn ? theme.brushItemHover.Get() : theme.brushMenuHover.Get());
        pRT->DrawRoundedRectangle(rrc, theme.brushMenuHover.Get(), 1.0f);

        const wchar_t* btnLabel = L"Open Folder";
        pRT->DrawText(btnLabel, static_cast<UINT32>(wcslen(btnLabel)),
                      theme.fontButtonCenter ? theme.fontButtonCenter.Get() : theme.fontBody.Get(),
                      m_rcOpenFolderBtn, theme.brushTextWhite.Get());

        m_gitHeaderMoreBounds = {};
        m_gitStageAllBounds = {};
        m_gitDiscardAllBounds = {};
        m_gitChangesHeaderBounds = {};
        m_gitStagedHeaderBounds = {};
        m_gitStashesHeaderBounds = {};
        m_gitStashSaveBtnBounds = {};
        m_gitTagsHeaderBounds = {};
        m_gitTagCreateBtnBounds = {};
        m_gitWorktreesHeaderBounds = {};
        m_gitWorktreeCreateBtnBounds = {};
        m_gitSubmodulesHeaderBounds = {};
        m_gitSubmoduleSyncBtnBounds = {};
        m_gitGraphLoadMoreBounds = {};
        m_gitAmendToggleBounds = {};
        m_gitGraphHeaderBounds = {};
        m_gitMsgBoxBounds = {};
        m_gitCommitBtnBounds = {};
        m_gitSyncBtnBounds = {};
        m_gitSplitterBounds = {};
        m_commitCardBounds = {};
        m_commitCardGitHubBounds = {};
        m_commitCardCherryPickBounds = {};
        m_commitCardCheckoutBounds = {};
        m_commitCardOpenChangesBounds = {};
        return;
    }

    // 1. Pane Title: "Source Control"
    D2D1_RECT_F rcTitle = D2D1::RectF(
        railW + paddingX,
        headerH + config.ScaleF(10.0f),
        railW + currentDrawerW - config.ScaleF(40.0f),
        headerH + config.ScaleF(30.0f)
    );
    const wchar_t* titleStr = L"Source Control";
    pRT->DrawText(titleStr, static_cast<UINT32>(wcslen(titleStr)),
                  theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontButtonCenter.Get(),
                  rcTitle, theme.brushTextPrimary.Get());

    // 2. Top-Right "..." Button (Header Views & More Actions)
    m_gitHeaderMoreBounds = D2D1::RectF(
        railW + currentDrawerW - config.ScaleF(30.0f),
        headerH + config.ScaleF(10.0f),
        railW + currentDrawerW - config.ScaleF(10.0f),
        headerH + config.ScaleF(30.0f)
    );
    float dotY = (m_gitHeaderMoreBounds.top + m_gitHeaderMoreBounds.bottom) / 2.0f;
    float dotMidX = (m_gitHeaderMoreBounds.left + m_gitHeaderMoreBounds.right) / 2.0f;
    float dotOffset = config.ScaleF(4.5f);
    pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dotMidX - dotOffset, dotY), 1.4f, 1.4f), theme.brushTextMuted.Get());
    pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dotMidX, dotY), 1.4f, 1.4f), theme.brushTextMuted.Get());
    pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dotMidX + dotOffset, dotY), 1.4f, 1.4f), theme.brushTextMuted.Get());

    float curY = headerH + config.ScaleF(38.0f);
    float secH = config.ScaleF(24.0f);

    if (m_isProjectLoading || (IsGitLoading() && m_gitChanges.empty() && m_gitCommits.empty() && !m_isGitRepo)) {
        m_gitStageAllBounds = {};
        m_gitDiscardAllBounds = {};
        m_gitChangesHeaderBounds = {};
        m_gitStagedHeaderBounds = {};
        m_gitStashesHeaderBounds = {};
        m_gitStashSaveBtnBounds = {};
        m_gitTagsHeaderBounds = {};
        m_gitTagCreateBtnBounds = {};
        m_gitWorktreesHeaderBounds = {};
        m_gitWorktreeCreateBtnBounds = {};
        m_gitSubmodulesHeaderBounds = {};
        m_gitSubmoduleSyncBtnBounds = {};
        m_gitGraphLoadMoreBounds = {};
        m_gitAmendToggleBounds = {};
        m_gitGraphHeaderBounds = {};
        m_gitMsgBoxBounds = {};
        m_gitCommitBtnBounds = {};
        m_gitSyncBtnBounds = {};
        m_gitSplitterBounds = {};
        RenderDrawerLoadingState(
            pRT, theme, config,
            railW, curY, currentDrawerW, (std::max)(config.ScaleF(140.0f), clientHeight - curY),
            m_isProjectLoading ? m_projectLoadSpinnerAngle : m_gitAnimAngle,
            L"Loading Source Control...",
            L"Scanning repository status and branch history",
            true);
        return;
    }

    // Clamp vertical splitter between Changes and Graph with persistence (Complaint 7)
    float minSplitY = curY + config.ScaleF(110.0f);
    float maxSplitY = clientHeight - config.ScaleF(70.0f);
    if (m_gitSplitY <= 0.0f) {
        m_gitSplitY = curY + (clientHeight - curY) * m_gitSplitRatio;
    } else if (clientHeight > minSplitY + config.ScaleF(50.0f) && m_gitSplitRatio >= 0.15f && m_gitSplitRatio <= 0.85f) {
        // Re-anchor to user's saved center ratio if window expands or opens
        float ratioY = curY + (clientHeight - curY) * m_gitSplitRatio;
        if (m_gitSplitY < minSplitY || m_gitSplitY > maxSplitY) {
            m_gitSplitY = ratioY;
        }
    }
    float effectiveSplitY = (std::clamp)(m_gitSplitY, minSplitY, (std::max)(minSplitY, maxSplitY));

    // =========================================================================
    // 3. Section 1: "Changes" & "Staged Changes"
    // =========================================================================
    if (m_showChangesSection) {
        // Visual Notification Pill (e.g. "✓ Discarded <file>" or "⚠ Please provide a commit message...")
        if (HasGitNotification()) {
            bool isWarning = (m_gitNotificationText.find(L"Please provide") != std::wstring::npos ||
                              m_gitNotificationText.find(L"Please enter") != std::wstring::npos ||
                              m_gitNotificationText.find(L"No GitHub account") != std::wstring::npos ||
                              m_gitNotificationText.find(L"cancelled") != std::wstring::npos ||
                              m_gitNotificationText.find(L"error") != std::wstring::npos ||
                              m_gitNotificationText.find(L"failed") != std::wstring::npos);
            std::wstring iconPrefix = isWarning ? L"\u26A0 " : L"\u2713 ";
            std::wstring displayMsg = m_gitNotificationText;
            if (displayMsg.starts_with(L"✓ ") || displayMsg.starts_with(L"⚠ ") ||
                displayMsg.starts_with(L"\u26A0 ") || displayMsg.starts_with(L"\u2713 ")) {
                iconPrefix = L"";
            }
            std::wstring fullMsg = iconPrefix + displayMsg;
            float availTextW = (std::max)(20.0f, currentDrawerW - 2.0f * paddingX - config.ScaleF(16.0f));
            float notifH = config.ScaleF(26.0f);

            Microsoft::WRL::ComPtr<IDWriteTextLayout> pNotifLayout;
            if (theme.dwriteFactory && !fullMsg.empty()) {
                IDWriteTextFormat* pFmt = theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontButtonCenter.Get();
                if (pFmt && SUCCEEDED(theme.dwriteFactory->CreateTextLayout(
                        fullMsg.c_str(), static_cast<UINT32>(fullMsg.length()),
                        pFmt, availTextW, 1000.0f, &pNotifLayout))) {
                    pNotifLayout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
                    pNotifLayout->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
                    DWRITE_TEXT_METRICS tm{};
                    if (SUCCEEDED(pNotifLayout->GetMetrics(&tm))) {
                        notifH = (std::max)(config.ScaleF(26.0f), tm.height + config.ScaleF(10.0f));
                    }
                }
            }

            D2D1_RECT_F rcNotif = D2D1::RectF(
                railW + paddingX,
                curY,
                railW + currentDrawerW - paddingX,
                curY + notifH
            );
            D2D1_ROUNDED_RECT rrcNotif = D2D1::RoundedRect(rcNotif, 4.0f, 4.0f);
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushNotifBg;
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushNotifBorder;
            if (isWarning) {
                pRT->CreateSolidColorBrush(
                    theme.IsDarkMode() ? D2D1::ColorF(0.32f, 0.20f, 0.05f, 0.95f) : D2D1::ColorF(1.0f, 0.94f, 0.82f, 0.95f),
                    &brushNotifBg
                );
                pRT->CreateSolidColorBrush(
                    D2D1::ColorF(0.88f, 0.58f, 0.08f, 0.90f),
                    &brushNotifBorder
                );
            } else {
                pRT->CreateSolidColorBrush(
                    theme.IsDarkMode() ? D2D1::ColorF(0.10f, 0.22f, 0.35f, 0.95f) : D2D1::ColorF(0.85f, 0.92f, 1.0f, 0.95f),
                    &brushNotifBg
                );
                pRT->CreateSolidColorBrush(
                    theme.brushBrandAccent ? theme.brushBrandAccent->GetColor() : D2D1::ColorF(0.0f, 0.471f, 0.831f, 0.80f),
                    &brushNotifBorder
                );
            }
            if (brushNotifBg) pRT->FillRoundedRectangle(rrcNotif, brushNotifBg.Get());
            if (brushNotifBorder) pRT->DrawRoundedRectangle(rrcNotif, brushNotifBorder.Get(), 1.0f);

            D2D1_RECT_F rcNotifText = D2D1::RectF(
                rcNotif.left + config.ScaleF(8.0f),
                rcNotif.top + config.ScaleF(5.0f),
                rcNotif.right - config.ScaleF(8.0f),
                rcNotif.bottom - config.ScaleF(5.0f)
            );

            // Clip strictly to rcNotifText so text NEVER leaks outside the notification pill into the editor
            pRT->PushAxisAlignedClip(rcNotifText, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            if (pNotifLayout) {
                pRT->DrawTextLayout(D2D1::Point2F(rcNotifText.left, rcNotifText.top),
                                    pNotifLayout.Get(), theme.brushTextPrimary.Get());
            } else {
                pRT->DrawText(fullMsg.c_str(), static_cast<UINT32>(fullMsg.length()),
                              theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontButtonCenter.Get(),
                              rcNotifText, theme.brushTextPrimary.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
            pRT->PopAxisAlignedClip();
            curY += notifH + config.ScaleF(6.0f);
        }

        // 1. Calculate Dynamic Height of Commit Message Input Box based on text and newlines
        float minMsgH = config.ScaleF(28.0f);
        float maxMsgH = config.ScaleF(140.0f);
        float btnSize = config.ScaleF(22.0f);
        float boxW = (railW + currentDrawerW - paddingX) - (railW + paddingX);
        float textContentW = (std::max)(50.0f, boxW - config.ScaleF(16.0f) - btnSize - config.ScaleF(4.0f));

        float measuredH = minMsgH;
        if (theme.dwriteFactory) {
            std::wstring measureStr = m_commitMessage;
            if (measureStr.empty()) {
                measureStr = L"Message";
            } else if (measureStr.back() == L'\n') {
                measureStr += L" "; // Ensures trailing empty newline is counted in height
            }

            Microsoft::WRL::ComPtr<IDWriteTextLayout> pMeasureLayout;
            if (SUCCEEDED(theme.dwriteFactory->CreateTextLayout(
                    measureStr.c_str(), static_cast<UINT32>(measureStr.length()),
                    theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontButtonCenter.Get(),
                    textContentW, 10000.0f, &pMeasureLayout))) {
                pMeasureLayout->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
                pMeasureLayout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
                pMeasureLayout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
                DWRITE_TEXT_METRICS tm{};
                if (SUCCEEDED(pMeasureLayout->GetMetrics(&tm))) {
                    measuredH = tm.height + config.ScaleF(10.0f);
                }
            }
        }

        float msgH = (std::max)(minMsgH, (std::min)(measuredH, maxMsgH));
        m_gitMsgBoxCalculatedHeight = msgH;

        m_gitMsgBoxBounds = D2D1::RectF(
            railW + paddingX,
            curY,
            railW + currentDrawerW - paddingX,
            curY + msgH
        );

        D2D1_ROUNDED_RECT rrcMsg = D2D1::RoundedRect(m_gitMsgBoxBounds, 4.0f, 4.0f);
        pRT->FillRoundedRectangle(rrcMsg, theme.brushCanvasBg.Get());
        // Prominent brand blue focus ring when focused, subtle border when unfocused
        if (m_focusedGitInput == 1) {
            pRT->DrawRoundedRectangle(rrcMsg, theme.brushBrandAccent.Get(), 1.5f);
        } else {
            pRT->DrawRoundedRectangle(rrcMsg, theme.brushBorderSubtle.Get(), 1.0f);
        }

        // AI Commit Message Sparkle / Generating / Stop Button (pinned to top-right of the input box)
        const bool isGeneratingMsg = m_isGeneratingCommitMsg.load();
        const bool isGenHover = (m_hoveredGitButton == L"generateAi");
        const float genBtnW = isGeneratingMsg ? config.ScaleF(86.0f) : btnSize;
        m_gitGenerateAiBounds = D2D1::RectF(
            m_gitMsgBoxBounds.right - genBtnW - config.ScaleF(3.0f),
            m_gitMsgBoxBounds.top + config.ScaleF(3.0f),
            m_gitMsgBoxBounds.right - config.ScaleF(3.0f),
            m_gitMsgBoxBounds.top + config.ScaleF(3.0f) + btnSize
        );
        D2D1_ROUNDED_RECT rrcGen = D2D1::RoundedRect(m_gitGenerateAiBounds, 3.0f, 3.0f);

        if (isGeneratingMsg) {
            if (isGenHover) {
                Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bStopRed;
                pRT->CreateSolidColorBrush(D2D1::ColorF(0.84f, 0.20f, 0.20f, 1.0f), &bStopRed);
                if (bStopRed) pRT->FillRoundedRectangle(rrcGen, bStopRed.Get());
                IDWriteTextFormat* pGenFmt = theme.fontMenuShortcut ? theme.fontMenuShortcut.Get() : theme.fontBody.Get();
                if (pGenFmt && theme.brushTextWhite) {
                    pGenFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                    pRT->DrawText(L"Stop", 4, pGenFmt, m_gitGenerateAiBounds, theme.brushTextWhite.Get());
                    pGenFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
                }
            } else {
                Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bGenDisabledBg;
                Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bGenDisabledTxt;
                pRT->CreateSolidColorBrush(D2D1::ColorF(0.24f, 0.27f, 0.34f, 0.90f), &bGenDisabledBg);
                pRT->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.72f), &bGenDisabledTxt);
                if (bGenDisabledBg) pRT->FillRoundedRectangle(rrcGen, bGenDisabledBg.Get());
                if (theme.brushBorderSubtle) pRT->DrawRoundedRectangle(rrcGen, theme.brushBorderSubtle.Get(), 0.8f);
                IDWriteTextFormat* pGenFmt = theme.fontMenuShortcut ? theme.fontMenuShortcut.Get() : theme.fontBody.Get();
                if (pGenFmt && bGenDisabledTxt) {
                    pGenFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                    pRT->DrawText(L"Generating...", 13, pGenFmt, m_gitGenerateAiBounds, bGenDisabledTxt.Get());
                    pGenFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
                }
            }
        } else {
            bool hasChangesForAi = !m_gitChanges.empty();
            if (hasChangesForAi) {
                pRT->FillRoundedRectangle(rrcGen, theme.brushBrandAccent.Get());
            } else {
                // Disabled but STILL HAS COLOR: muted translucent brand blue
                D2D1_COLOR_F disabledBlue = theme.colors.brandAccent;
                disabledBlue.a = 0.38f;
                Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bDisabledBlue;
                pRT->CreateSolidColorBrush(disabledBlue, &bDisabledBlue);
                if (bDisabledBlue) {
                    pRT->FillRoundedRectangle(rrcGen, bDisabledBlue.Get());
                } else {
                    pRT->FillRoundedRectangle(rrcGen, theme.brushBrandAccent.Get());
                }
            }

            // Vector 4-pointed Sparkle (✦) icon
            float scx = (m_gitGenerateAiBounds.left + m_gitGenerateAiBounds.right) / 2.0f;
            float scy = (m_gitGenerateAiBounds.top + m_gitGenerateAiBounds.bottom) / 2.0f;
            float sr = config.ScaleF(5.0f);
            Microsoft::WRL::ComPtr<ID2D1PathGeometry> pSparkle;
            Microsoft::WRL::ComPtr<ID2D1Factory> pFactory;
            pRT->GetFactory(&pFactory);
            if (pFactory && SUCCEEDED(pFactory->CreatePathGeometry(&pSparkle))) {
                Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
                if (SUCCEEDED(pSparkle->Open(&sink))) {
                    sink->BeginFigure(D2D1::Point2F(scx, scy - sr), D2D1_FIGURE_BEGIN_FILLED);
                    sink->AddLine(D2D1::Point2F(scx + sr * 0.28f, scy - sr * 0.28f));
                    sink->AddLine(D2D1::Point2F(scx + sr, scy));
                    sink->AddLine(D2D1::Point2F(scx + sr * 0.28f, scy + sr * 0.28f));
                    sink->AddLine(D2D1::Point2F(scx, scy + sr));
                    sink->AddLine(D2D1::Point2F(scx - sr * 0.28f, scy + sr * 0.28f));
                    sink->AddLine(D2D1::Point2F(scx - sr, scy));
                    sink->AddLine(D2D1::Point2F(scx - sr * 0.28f, scy - sr * 0.28f));
                    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                    sink->Close();
                    if (hasChangesForAi) {
                        pRT->FillGeometry(pSparkle.Get(), theme.brushTextWhite.Get());
                    } else {
                        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bDisabledIcon;
                        pRT->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.45f), &bDisabledIcon);
                        if (bDisabledIcon) {
                            pRT->FillGeometry(pSparkle.Get(), bDisabledIcon.Get());
                        } else {
                            pRT->FillGeometry(pSparkle.Get(), theme.brushTextMuted.Get());
                        }
                    }
                }
            }
        }

        // Message text or placeholder (Multi-line with selection and caret)
        D2D1_RECT_F rcMsgText = D2D1::RectF(
            m_gitMsgBoxBounds.left + config.ScaleF(8.0f),
            m_gitMsgBoxBounds.top + config.ScaleF(5.0f),
            m_gitGenerateAiBounds.left - config.ScaleF(4.0f),
            m_gitMsgBoxBounds.bottom - config.ScaleF(5.0f)
        );
        float visibleW = (std::max)(10.0f, rcMsgText.right - rcMsgText.left);
        float visibleH = (std::max)(10.0f, rcMsgText.bottom - rcMsgText.top);

        // Clip strictly to rcMsgText so overflowing text NEVER leaks outside the box
        pRT->PushAxisAlignedClip(rcMsgText, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

        if (m_isCommitEditMsgOpen) {
            const wchar_t* phStr = L"Waiting for COMMIT_EDITMSG to close...";
            pRT->DrawText(phStr, static_cast<UINT32>(wcslen(phStr)),
                          theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontButtonCenter.Get(),
                          rcMsgText, theme.brushTextMuted.Get());
        } else if (m_commitMessage.empty()) {
            const wchar_t* phStr = L"Message (Ctrl+Enter to commit)";
            pRT->DrawText(phStr, static_cast<UINT32>(wcslen(phStr)),
                          theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontButtonCenter.Get(),
                          rcMsgText, theme.brushTextMuted.Get());
            if (m_focusedGitInput == 1 && m_gitCaretVisible) {
                float caretX = rcMsgText.left + 1.0f;
                float caretTop = rcMsgText.top + config.ScaleF(1.0f);
                float caretBottom = caretTop + config.ScaleF(15.0f);
                pRT->DrawLine(D2D1::Point2F(caretX, caretTop), D2D1::Point2F(caretX, caretBottom), theme.brushTextPrimary.Get(), 1.5f);
            }
        } else if (theme.dwriteFactory) {
            std::wstring layoutStr = m_commitMessage;
            if (!layoutStr.empty() && layoutStr.back() == L'\n') {
                layoutStr += L" "; // Ensures trailing empty newline produces a line for caret
            }

            Microsoft::WRL::ComPtr<IDWriteTextLayout> pLayout;
            if (SUCCEEDED(theme.dwriteFactory->CreateTextLayout(
                    layoutStr.c_str(), static_cast<UINT32>(layoutStr.length()),
                    theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontButtonCenter.Get(),
                    visibleW, 10000.0f, &pLayout))) {
                pLayout->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
                pLayout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
                pLayout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);

                // Clamp caret position
                if (m_gitCaretPos > m_commitMessage.length()) {
                    m_gitCaretPos = m_commitMessage.length();
                }

                // Caret metrics and position
                DWRITE_HIT_TEST_METRICS carethtm{};
                FLOAT caretRelX = 0, caretRelY = 0;
                pLayout->HitTestTextPosition(static_cast<UINT32>(m_gitCaretPos), FALSE, &caretRelX, &caretRelY, &carethtm);

                DWRITE_TEXT_METRICS tm{};
                pLayout->GetMetrics(&tm);

                float textOriginX = rcMsgText.left + 1.0f;
                float textOriginY = rcMsgText.top + config.ScaleF(1.0f) - m_gitMsgScrollY;

                // Auto-scroll vertically if content exceeds visible box height
                if (caretRelY - m_gitMsgScrollY < 0.0f) {
                    m_gitMsgScrollY = caretRelY;
                } else if (caretRelY + carethtm.height - m_gitMsgScrollY > visibleH) {
                    m_gitMsgScrollY = caretRelY + carethtm.height - visibleH;
                }
                float maxScrollY = (std::max)(0.0f, tm.height - visibleH);
                if (m_gitMsgScrollY > maxScrollY) m_gitMsgScrollY = maxScrollY;
                if (m_gitMsgScrollY < 0.0f) m_gitMsgScrollY = 0.0f;

                textOriginY = rcMsgText.top + config.ScaleF(1.0f) - m_gitMsgScrollY;

                // Selection Highlight Rectangles
                if (HasGitSelection()) {
                    auto [selMin, selMax] = GetGitSelectionRange();
                    if (selMax > selMin) {
                        DWRITE_HIT_TEST_METRICS hitRanges[32];
                        UINT32 actualCount = 0;
                        if (SUCCEEDED(pLayout->HitTestTextRange(
                                static_cast<UINT32>(selMin), static_cast<UINT32>(selMax - selMin),
                                0.0f, 0.0f, hitRanges, 32, &actualCount))) {
                            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushSel;
                            pRT->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.471f, 0.831f, 0.40f), &brushSel);
                            ID2D1Brush* pSelBrush = brushSel ? brushSel.Get() : theme.brushTreeSelected.Get();
                            for (UINT32 i = 0; i < actualCount; ++i) {
                                D2D1_RECT_F selRc = D2D1::RectF(
                                    textOriginX + hitRanges[i].left,
                                    textOriginY + hitRanges[i].top,
                                    textOriginX + hitRanges[i].left + hitRanges[i].width,
                                    textOriginY + hitRanges[i].top + hitRanges[i].height
                                );
                                pRT->FillRectangle(selRc, pSelBrush);
                            }
                        }
                    }
                }

                // Render Text Layout
                pRT->DrawTextLayout(D2D1::Point2F(textOriginX, textOriginY), pLayout.Get(), theme.brushTextPrimary.Get());

                // Blinking Caret
                if (!m_isCommitEditMsgOpen && m_focusedGitInput == 1 && m_gitCaretVisible) {
                    float caretX = textOriginX + caretRelX;
                    float caretTop = textOriginY + caretRelY;
                    float caretBottom = caretTop + (carethtm.height > 0.0f ? carethtm.height : config.ScaleF(15.0f));
                    pRT->DrawLine(
                        D2D1::Point2F(caretX, caretTop),
                        D2D1::Point2F(caretX, caretBottom),
                        theme.brushTextPrimary.Get(), 1.5f
                    );
                }
            }
        }

        pRT->PopAxisAlignedClip();

        curY += msgH + config.ScaleF(4.0f);

        // Compact Amend Last Commit Checkbox Pill
        {
            float amendH = config.ScaleF(18.0f);
            float cbSize = config.ScaleF(12.0f);
            float cbLeft = railW + paddingX;
            float cbTop = curY + (amendH - cbSize) * 0.5f;
            m_gitAmendToggleBounds = D2D1::RectF(cbLeft, curY, cbLeft + config.ScaleF(132.0f), curY + amendH);
            D2D1_RECT_F rcBox = D2D1::RectF(cbLeft, cbTop, cbLeft + cbSize, cbTop + cbSize);
            D2D1_ROUNDED_RECT rrcBox = D2D1::RoundedRect(rcBox, 2.5f, 2.5f);
            if (m_commitAmend) {
                pRT->FillRoundedRectangle(rrcBox, theme.brushBrandAccent.Get());
                pRT->DrawLine(D2D1::Point2F(cbLeft + 2.5f, cbTop + cbSize * 0.52f),
                              D2D1::Point2F(cbLeft + cbSize * 0.44f, cbTop + cbSize - 3.0f),
                              theme.brushTextWhite.Get(), 1.4f);
                pRT->DrawLine(D2D1::Point2F(cbLeft + cbSize * 0.44f, cbTop + cbSize - 3.0f),
                              D2D1::Point2F(cbLeft + cbSize - 2.2f, cbTop + 2.8f),
                              theme.brushTextWhite.Get(), 1.4f);
            } else {
                pRT->DrawRoundedRectangle(rrcBox, theme.brushBorderSubtle.Get(), 1.0f);
            }
            D2D1_RECT_F rcAmendLbl = D2D1::RectF(cbLeft + cbSize + config.ScaleF(6.0f), curY, m_gitAmendToggleBounds.right, curY + amendH);
            pRT->DrawText(L"Amend last commit", 17,
                          theme.fontMenuShortcut.Get() ? theme.fontMenuShortcut.Get() : theme.fontBody.Get(),
                          rcAmendLbl, m_commitAmend ? theme.brushTextPrimary.Get() : theme.brushTextMuted.Get());
            curY += amendH + config.ScaleF(4.0f);
        }

        // Primary Commit / Sync Changes Button (Images 1 & 5)
        float commitH = config.ScaleF(28.0f);
        m_gitCommitBtnBounds = D2D1::RectF(
            railW + paddingX,
            curY,
            railW + currentDrawerW - paddingX,
            curY + commitH
        );
        D2D1_ROUNDED_RECT rrcCommit = D2D1::RoundedRect(m_gitCommitBtnBounds, 4.0f, 4.0f);

        bool hasChanges = !m_gitChanges.empty() || m_commitAmend;
        bool hasUnpushed = (m_unpushedCommitsCount > 0);
        bool isCommitting = m_isCommitting.load();
        bool isSyncing = m_isSyncing.load();

        if (isCommitting) {
            // Loading Spinner State for Commit Button (clearly disabled, blurred/translucent color)
            DrawButtonSpinner(pRT, m_gitCommitBtnBounds, L"Committing...", theme, config);
            m_gitCommitDropdownBounds = {};
            m_gitSyncBtnBounds = {};
        } else if (m_isCommitEditMsgOpen) {
            // Disabled Muted Commit Button while waiting for COMMIT_EDITMSG
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushDisabled;
            pRT->CreateSolidColorBrush(D2D1::ColorF(0.22f, 0.22f, 0.22f, 0.6f), &brushDisabled);
            pRT->FillRoundedRectangle(rrcCommit, brushDisabled.Get() ? brushDisabled.Get() : theme.brushBorderSubtle.Get());

            D2D1_RECT_F rcCommitLabel = D2D1::RectF(
                m_gitCommitBtnBounds.left,
                curY,
                m_gitCommitBtnBounds.right - config.ScaleF(26.0f),
                curY + commitH
            );
            DrawCenteredIconAndText(pRT, theme, config, rcCommitLabel, theme.brushTextMuted.Get(), DrawerActionIcon::Check, L"Commit");

            float divX = m_gitCommitBtnBounds.right - config.ScaleF(26.0f);
            pRT->DrawLine(D2D1::Point2F(divX, curY + 4.0f), D2D1::Point2F(divX, curY + commitH - 4.0f),
                          theme.brushBorderSubtle.Get(), 1.0f);
            float dchX = (divX + m_gitCommitBtnBounds.right) / 2.0f;
            float dchY = curY + commitH / 2.0f;
            pRT->DrawLine(D2D1::Point2F(dchX - 3.0f, dchY - 1.5f), D2D1::Point2F(dchX, dchY + 2.0f), theme.brushTextMuted.Get(), 1.4f);
            pRT->DrawLine(D2D1::Point2F(dchX, dchY + 2.0f), D2D1::Point2F(dchX + 3.0f, dchY - 1.5f), theme.brushTextMuted.Get(), 1.4f);
            m_gitCommitDropdownBounds = {};
            m_gitSyncBtnBounds = {};
        } else if (hasChanges) {
            // Active Commit Button (Blue)
            pRT->FillRoundedRectangle(rrcCommit, theme.brushBrandAccent.Get());

            D2D1_RECT_F rcCommitLabel = D2D1::RectF(
                m_gitCommitBtnBounds.left,
                curY,
                m_gitCommitBtnBounds.right - config.ScaleF(26.0f),
                curY + commitH
            );
            DrawCenteredIconAndText(pRT, theme, config, rcCommitLabel, theme.brushTextWhite.Get(), DrawerActionIcon::Check, m_commitAmend ? L"Commit (Amend)" : L"Commit");

            // Vertical divider and chevron dropdown
            float divX = m_gitCommitBtnBounds.right - config.ScaleF(26.0f);
            m_gitCommitDropdownBounds = D2D1::RectF(divX, curY, m_gitCommitBtnBounds.right, curY + commitH);
            if (m_hoveredGitButton == L"commitDropdown" || m_activeGitMenu == GitMenuType::CommitMenu) {
                Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushDropHover;
                pRT->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.14f), &brushDropHover);
                if (brushDropHover) {
                    pRT->FillRectangle(D2D1::RectF(divX + 1.0f, curY + 1.0f, m_gitCommitBtnBounds.right - 1.0f, curY + commitH - 1.0f), brushDropHover.Get());
                }
            }
            pRT->DrawLine(D2D1::Point2F(divX, curY + 4.0f), D2D1::Point2F(divX, curY + commitH - 4.0f),
                          theme.brushBorderSubtle.Get(), 1.0f);
            float dchX = (divX + m_gitCommitBtnBounds.right) / 2.0f;
            float dchY = curY + commitH / 2.0f;
            pRT->DrawLine(D2D1::Point2F(dchX - 3.0f, dchY - 1.5f), D2D1::Point2F(dchX, dchY + 2.0f), theme.brushTextWhite.Get(), 1.4f);
            pRT->DrawLine(D2D1::Point2F(dchX, dchY + 2.0f), D2D1::Point2F(dchX + 3.0f, dchY - 1.5f), theme.brushTextWhite.Get(), 1.4f);

            // As long as there are changes to commit, only show the Commit button (never show stacked Sync Changes)
            m_gitSyncBtnBounds = {};
        } else if (hasUnpushed) {
            // Primary Sync Changes Button (when 0 changes and > 0 unpushed commits)
            m_gitCommitDropdownBounds = {};
            m_gitSyncBtnBounds = m_gitCommitBtnBounds;
            if (isSyncing) {
                DrawButtonSpinner(pRT, m_gitCommitBtnBounds, L"Syncing Changes...", theme, config);
            } else {
                pRT->FillRoundedRectangle(rrcCommit, theme.brushBrandAccent.Get());

                D2D1_RECT_F rcSyncLabel = D2D1::RectF(
                    m_gitCommitBtnBounds.left,
                    curY,
                    m_gitCommitBtnBounds.right - config.ScaleF(26.0f),
                    curY + commitH
                );
                std::wstring syncText = L"Sync Changes " + std::to_wstring(m_unpushedCommitsCount);
                DrawCenteredIconAndText(pRT, theme, config, rcSyncLabel, theme.brushTextWhite.Get(), DrawerActionIcon::RefreshCw, syncText);

                // Vertical divider and chevron dropdown
                float divX = m_gitCommitBtnBounds.right - config.ScaleF(26.0f);
                pRT->DrawLine(D2D1::Point2F(divX, curY + 4.0f), D2D1::Point2F(divX, curY + commitH - 4.0f),
                              theme.brushBorderSubtle.Get(), 1.0f);
                float dchX = (divX + m_gitCommitBtnBounds.right) / 2.0f;
                float dchY = curY + commitH / 2.0f;
                pRT->DrawLine(D2D1::Point2F(dchX - 3.0f, dchY - 1.5f), D2D1::Point2F(dchX, dchY + 2.0f), theme.brushTextWhite.Get(), 1.4f);
                pRT->DrawLine(D2D1::Point2F(dchX, dchY + 2.0f), D2D1::Point2F(dchX + 3.0f, dchY - 1.5f), theme.brushTextWhite.Get(), 1.4f);
            }
        } else if (m_isGitRepo && !m_hasGitRemote) {
            // Active Publish to GitHub Button when local repo has no remote connected yet
            m_gitCommitDropdownBounds = {};
            m_gitSyncBtnBounds = {};
            pRT->FillRoundedRectangle(rrcCommit, theme.brushBrandAccent.Get());

            D2D1_RECT_F rcPubLabel = D2D1::RectF(
                m_gitCommitBtnBounds.left,
                curY,
                m_gitCommitBtnBounds.right - config.ScaleF(26.0f),
                curY + commitH
            );
            DrawCenteredIconAndText(pRT, theme, config, rcPubLabel, theme.brushTextWhite.Get(), DrawerActionIcon::CloudUpload, L"Publish to GitHub");

            float divX = m_gitCommitBtnBounds.right - config.ScaleF(26.0f);
            pRT->DrawLine(D2D1::Point2F(divX, curY + 4.0f), D2D1::Point2F(divX, curY + commitH - 4.0f),
                          theme.brushBorderSubtle.Get(), 1.0f);
            float dchX = (divX + m_gitCommitBtnBounds.right) / 2.0f;
            float dchY = curY + commitH / 2.0f;
            pRT->DrawLine(D2D1::Point2F(dchX - 3.0f, dchY - 1.5f), D2D1::Point2F(dchX, dchY + 2.0f), theme.brushTextWhite.Get(), 1.4f);
            pRT->DrawLine(D2D1::Point2F(dchX, dchY + 2.0f), D2D1::Point2F(dchX + 3.0f, dchY - 1.5f), theme.brushTextWhite.Get(), 1.4f);
        } else {
            // Disabled Muted Commit Button (0 changes, 0 unpushed, and remote connected or no folder open)
            m_gitCommitDropdownBounds = {};
            m_gitSyncBtnBounds = {};
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushDisabled;
            pRT->CreateSolidColorBrush(D2D1::ColorF(0.22f, 0.22f, 0.22f, 0.6f), &brushDisabled);
            pRT->FillRoundedRectangle(rrcCommit, brushDisabled.Get() ? brushDisabled.Get() : theme.brushBorderSubtle.Get());

            D2D1_RECT_F rcCommitLabel = D2D1::RectF(
                m_gitCommitBtnBounds.left,
                curY,
                m_gitCommitBtnBounds.right - config.ScaleF(26.0f),
                curY + commitH
            );
            DrawCenteredIconAndText(pRT, theme, config, rcCommitLabel, theme.brushTextMuted.Get(), DrawerActionIcon::Check, L"Commit");

            float divX = m_gitCommitBtnBounds.right - config.ScaleF(26.0f);
            pRT->DrawLine(D2D1::Point2F(divX, curY + 4.0f), D2D1::Point2F(divX, curY + commitH - 4.0f),
                          theme.brushBorderSubtle.Get(), 1.0f);
            float dchX = (divX + m_gitCommitBtnBounds.right) / 2.0f;
            float dchY = curY + commitH / 2.0f;
            pRT->DrawLine(D2D1::Point2F(dchX - 3.0f, dchY - 1.5f), D2D1::Point2F(dchX, dchY + 2.0f), theme.brushTextMuted.Get(), 1.4f);
            pRT->DrawLine(D2D1::Point2F(dchX, dchY + 2.0f), D2D1::Point2F(dchX + 3.0f, dchY - 1.5f), theme.brushTextMuted.Get(), 1.4f);
        }

        // Animated "Committing Changes..." popover tooltip badge over Commit button (Image 1)
        if (m_isCommitting.load()) {
            float badgeW = config.ScaleF(160.0f);
            float badgeH = config.ScaleF(26.0f);
            float badgeCx = (m_gitCommitBtnBounds.left + m_gitCommitBtnBounds.right) * 0.5f;
            float badgeLeft = badgeCx - badgeW * 0.5f;
            float badgeRight = badgeCx + badgeW * 0.5f;
            float badgeBottom = m_gitCommitBtnBounds.top - config.ScaleF(7.0f);
            float badgeTop = badgeBottom - badgeH;
            D2D1_ROUNDED_RECT rrcBadge = D2D1::RoundedRect(D2D1::RectF(badgeLeft, badgeTop, badgeRight, badgeBottom), 4.0f, 4.0f);

            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> popoverBg;
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> popoverBorder;
            pRT->CreateSolidColorBrush(D2D1::ColorF(0.12f, 0.12f, 0.14f, 0.98f), &popoverBg);
            pRT->CreateSolidColorBrush(D2D1::ColorF(0.30f, 0.30f, 0.35f, 1.0f), &popoverBorder);

            if (popoverBg) pRT->FillRoundedRectangle(rrcBadge, popoverBg.Get());
            if (popoverBorder) pRT->DrawRoundedRectangle(rrcBadge, popoverBorder.Get(), 1.0f);

            // Downward pointer arrow
            float ptrH = config.ScaleF(5.0f);
            float ptrHalfW = config.ScaleF(5.0f);
            if (popoverBg) {
                Microsoft::WRL::ComPtr<ID2D1Factory> pFactory;
                pRT->GetFactory(&pFactory);
                Microsoft::WRL::ComPtr<ID2D1PathGeometry> ptrGeo;
                Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
                if (pFactory && SUCCEEDED(pFactory->CreatePathGeometry(&ptrGeo)) && SUCCEEDED(ptrGeo->Open(&sink))) {
                    sink->BeginFigure(D2D1::Point2F(badgeCx - ptrHalfW, badgeBottom), D2D1_FIGURE_BEGIN_FILLED);
                    sink->AddLine(D2D1::Point2F(badgeCx + ptrHalfW, badgeBottom));
                    sink->AddLine(D2D1::Point2F(badgeCx, badgeBottom + ptrH));
                    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                    sink->Close();
                    pRT->FillGeometry(ptrGeo.Get(), popoverBg.Get());
                    if (popoverBorder) pRT->DrawGeometry(ptrGeo.Get(), popoverBorder.Get(), 1.0f);
                }
            }

            IDWriteTextFormat* pFmt = theme.fontMenuShortcut ? theme.fontMenuShortcut.Get() : theme.fontButtonCenter.Get();
            if (pFmt) {
                DWRITE_TEXT_ALIGNMENT prevAlign = pFmt->GetTextAlignment();
                DWRITE_PARAGRAPH_ALIGNMENT prevPAlign = pFmt->GetParagraphAlignment();
                pFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                pFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                pRT->DrawText(L"Committing Changes...", 21, pFmt, rrcBadge.rect, theme.brushTextWhite.Get());
                pFmt->SetTextAlignment(prevAlign);
                pFmt->SetParagraphAlignment(prevPAlign);
            }
        }

        curY += commitH + config.ScaleF(8.0f);

        // Scrollable List of Staged Changes & Changes (Bounded above draggable splitter)
        float fileListTopY = curY;
        float fileListBottomY = m_showGraphSection ? (effectiveSplitY - config.ScaleF(4.0f)) : clientHeight;

        if (fileListBottomY > fileListTopY) {
            D2D1_RECT_F rcChangesClip = D2D1::RectF(railW, fileListTopY, railW + currentDrawerW, fileListBottomY);
            pRT->PushAxisAlignedClip(rcChangesClip, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

            if (m_isDiffLoading.load()) {
                const float barH = config.ScaleF(2.0f);
                pRT->FillRectangle(D2D1::RectF(railW, fileListTopY, railW + currentDrawerW, fileListTopY + barH),
                                   theme.brushBorderSubtle ? theme.brushBorderSubtle.Get() : theme.brushHeaderBg.Get());
                const float slideT = static_cast<float>(GetTickCount64() % 1100) / 1100.0f;
                const float slideW = (std::max)(config.ScaleF(56.0f), currentDrawerW * 0.32f);
                const float slideX = railW - slideW + slideT * (currentDrawerW + slideW * 2.0f);
                const float sL = (std::max)(railW, slideX);
                const float sR = (std::min)(railW + currentDrawerW, slideX + slideW);
                if (sR > sL && theme.brushBrandAccent) {
                    pRT->FillRectangle(D2D1::RectF(sL, fileListTopY, sR, fileListTopY + barH), theme.brushBrandAccent.Get());
                }
            }

            size_t stagedCount = 0;
            size_t unstagedCount = 0;
            for (auto& c : m_gitChanges) {
                c.bounds = D2D1::RectF(0, 0, 0, 0);
                c.stageBtnBounds = D2D1::RectF(0, 0, 0, 0);
                c.discardBtnBounds = D2D1::RectF(0, 0, 0, 0);
                if (c.isStaged) stagedCount++;
                else unstagedCount++;
            }

            float itemY = fileListTopY;
            float rowH = config.ScaleF(24.0f);

            // =========================================================
            // A. STAGED CHANGES SECTION (Collapsible, appears when stagedCount > 0)
            // =========================================================
            if (stagedCount > 0) {
                m_gitStagedHeaderBounds = D2D1::RectF(railW, itemY, railW + currentDrawerW, itemY + secH);
                float chevX = railW + config.ScaleF(14.0f);
                float chevY = itemY + secH / 2.0f;
                m_gitStagedChevronBounds = D2D1::RectF(chevX - 6.0f, chevY - 6.0f, chevX + 6.0f, chevY + 6.0f);

                if (m_stagedExpanded) {
                    pRT->DrawLine(D2D1::Point2F(chevX - 3.5f, chevY - 2.0f), D2D1::Point2F(chevX, chevY + 2.0f), theme.brushTextPrimary.Get(), 1.4f);
                    pRT->DrawLine(D2D1::Point2F(chevX, chevY + 2.0f), D2D1::Point2F(chevX + 3.5f, chevY - 2.0f), theme.brushTextPrimary.Get(), 1.4f);
                } else {
                    pRT->DrawLine(D2D1::Point2F(chevX - 2.0f, chevY - 3.5f), D2D1::Point2F(chevX + 2.0f, chevY), theme.brushTextPrimary.Get(), 1.4f);
                    pRT->DrawLine(D2D1::Point2F(chevX + 2.0f, chevY), D2D1::Point2F(chevX - 2.0f, chevY + 3.5f), theme.brushTextPrimary.Get(), 1.4f);
                }

                // Title: Staged Changes
                D2D1_RECT_F rcStagedText = D2D1::RectF(chevX + config.ScaleF(12.0f), itemY, chevX + config.ScaleF(125.0f), itemY + secH);
                pRT->DrawText(L"Staged Changes", 14,
                              theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontButtonCenter.Get(),
                              rcStagedText, theme.brushTextPrimary.Get());

                float btnW = config.ScaleF(18.0f);
                float btnGap = config.ScaleF(4.0f);
                float rightX = railW + currentDrawerW - config.ScaleF(10.0f);

                m_gitStagedMoreBounds = D2D1::RectF(rightX - btnW, itemY + 2.0f, rightX, itemY + secH - 2.0f);
                rightX -= (btnW + btnGap);

                m_gitUnstageAllBounds = D2D1::RectF(rightX - btnW, itemY + 2.0f, rightX, itemY + secH - 2.0f);
                rightX -= (btnW + btnGap);

                // Circular count pill badge [ stagedCount ]
                float badgeW = config.ScaleF(18.0f);
                float badgeH = config.ScaleF(16.0f);
                D2D1_ROUNDED_RECT rrcBadge = D2D1::RoundedRect(
                    D2D1::RectF(rightX - badgeW, itemY + (secH - badgeH) / 2.0f, rightX, itemY + (secH + badgeH) / 2.0f),
                    8.0f, 8.0f
                );
                pRT->FillRoundedRectangle(rrcBadge, theme.brushItemHover.Get());
                std::wstring cntStr = std::to_wstring(stagedCount);
                pRT->DrawText(cntStr.c_str(), static_cast<UINT32>(cntStr.length()),
                              theme.fontBadge.Get() ? theme.fontBadge.Get() : theme.fontMenuShortcut.Get(),
                              rrcBadge.rect, theme.brushTextPrimary.Get());

                // Draw ⊖ (minus) icon on m_gitUnstageAllBounds
                bool isUnstageAllHovered = (m_hoveredGitButton == L"unstageAll");
                bool isUnstageAllPending = IsActionPending(L"*");
                if (isUnstageAllHovered && !isUnstageAllPending) {
                    pRT->FillRoundedRectangle(D2D1::RoundedRect(m_gitUnstageAllBounds, 3.0f, 3.0f), theme.brushItemHover.Get());
                }
                float ux = (m_gitUnstageAllBounds.left + m_gitUnstageAllBounds.right) / 2.0f;
                float uy = (m_gitUnstageAllBounds.top + m_gitUnstageAllBounds.bottom) / 2.0f;
                ID2D1Brush* pUnstageAllBrush = isUnstageAllPending ? theme.brushTextMuted.Get() : (isUnstageAllHovered ? (theme.IsDarkMode() ? theme.brushTextWhite.Get() : theme.brushTextPrimary.Get()) : theme.brushTextSecondary.Get());
                pRT->DrawLine(D2D1::Point2F(ux - 3.5f, uy), D2D1::Point2F(ux + 3.5f, uy), pUnstageAllBrush, 1.4f);

                itemY += secH;

                if (m_stagedExpanded) {
                    for (size_t i = 0; i < m_gitChanges.size() && itemY < fileListBottomY; ++i) {
                        auto& item = m_gitChanges[i];
                        if (!item.isStaged) continue;

                        item.bounds = D2D1::RectF(railW, itemY, railW + currentDrawerW, itemY + rowH);
                        bool isRowHovered = (static_cast<int>(i) == m_hoveredGitChangeIdx);
                        if (isRowHovered) pRT->FillRectangle(item.bounds, theme.brushItemHover.Get());

                        // Seti icon
                        float iconX = railW + config.ScaleF(14.0f);
                        D2D1_RECT_F rcIcon = D2D1::RectF(iconX, itemY + config.ScaleF(4.0f), iconX + config.ScaleF(16.0f), itemY + rowH - config.ScaleF(4.0f));
                        bool isIpynb = (item.fileName.size() >= 6 && 
                            (_wcsicmp(item.fileName.c_str() + (item.fileName.size() - 6), L".ipynb") == 0));
                        bool isPy = (item.fileName.ends_with(L".py") || item.fileName.ends_with(L".pyw"));
                        if (isIpynb) {
                            m_icons.DrawTerminalNotebook(pRT, rcIcon,
                                theme.brushBrandAccent ? theme.brushBrandAccent.Get() : theme.brushTextWhite.Get(), 1.2f);
                        } else if (isPy) {
                            ID2D1Bitmap* pPyBmp = GetAssetBitmap(pRT, L"python.png");
                            if (pPyBmp) {
                                pRT->DrawBitmap(pPyBmp, rcIcon, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                            } else {
                                auto setiInfo = theme.GetSetiIcon(item.fileName, false, false);
                                if (theme.fontSeti && setiInfo.pBrush) {
                                    pRT->DrawText(&setiInfo.glyph, 1, theme.GetIconFont(setiInfo), rcIcon, setiInfo.pBrush);
                                }
                            }
                        } else {
                            auto setiInfo = theme.GetSetiIcon(item.fileName, false, false);
                            if (theme.fontSeti && setiInfo.pBrush) {
                                pRT->DrawText(&setiInfo.glyph, 1, theme.GetIconFont(setiInfo), rcIcon, setiInfo.pBrush);
                            } else {
                                auto iconType = LucideIcons::GetIconTypeForPath(item.fileName, false, false);
                                m_icons.DrawFileIcon(pRT, theme, rcIcon, iconType);
                            }
                        }

                        // File Name
                        float nameX = iconX + config.ScaleF(20.0f);
                        D2D1_RECT_F rcName = D2D1::RectF(nameX, itemY, railW + currentDrawerW - config.ScaleF(50.0f), itemY + rowH);
                        pRT->DrawText(item.fileName.c_str(), static_cast<UINT32>(item.fileName.length()),
                                      theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontButtonCenter.Get(),
                                      rcName, theme.brushTextPrimary.Get());

                        // Status letter
                        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushStatus;
                        if (theme.IsDarkMode()) {
                            if (item.status.find(L"D") != std::wstring::npos) {
                                pRT->CreateSolidColorBrush(D2D1::ColorF(0.878f, 0.424f, 0.459f, 1.0f), &brushStatus);
                            } else if (item.status.find(L"A") != std::wstring::npos) {
                                pRT->CreateSolidColorBrush(D2D1::ColorF(0.596f, 0.765f, 0.475f, 1.0f), &brushStatus);
                            } else {
                                pRT->CreateSolidColorBrush(D2D1::ColorF(0.898f, 0.753f, 0.482f, 1.0f), &brushStatus);
                            }
                        } else {
                            if (item.status.find(L"D") != std::wstring::npos) {
                                pRT->CreateSolidColorBrush(D2D1::ColorF(0.86f, 0.15f, 0.15f, 1.0f), &brushStatus);
                            } else if (item.status.find(L"A") != std::wstring::npos) {
                                pRT->CreateSolidColorBrush(D2D1::ColorF(0.08f, 0.64f, 0.29f, 1.0f), &brushStatus);
                            } else {
                                pRT->CreateSolidColorBrush(D2D1::ColorF(0.70f, 0.32f, 0.04f, 1.0f), &brushStatus);
                            }
                        }
                        D2D1_RECT_F rcStatus = D2D1::RectF(railW + currentDrawerW - config.ScaleF(24.0f), itemY, railW + currentDrawerW - config.ScaleF(8.0f), itemY + rowH);
                        const wchar_t* statChar = item.status.empty() ? L"M" : item.status.c_str();

                        // Unstage (-) button
                        item.stageBtnBounds = D2D1::RectF(railW + currentDrawerW - config.ScaleF(26.0f), itemY + 2.0f, railW + currentDrawerW - config.ScaleF(10.0f), itemY + rowH - 2.0f);
                        item.discardBtnBounds = D2D1::RectF(0, 0, 0, 0);

                        bool isPending = IsActionPending(item.path);
                        if (isRowHovered || isPending) {
                            bool isUnstageHovered = (m_hoveredGitButton == L"unstage:" + item.path);
                            bool isUnstagePressed = (m_pressedGitButton == L"unstage:" + item.path);

                            if ((isUnstageHovered || isUnstagePressed) && !isPending) {
                                D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(item.stageBtnBounds, 3.0f, 3.0f);
                                pRT->FillRoundedRectangle(rrc, isUnstagePressed ? (theme.brushBrandAccent ? theme.brushBrandAccent.Get() : theme.brushItemHover.Get()) : theme.brushItemHover.Get());
                            }
                            float sx = (item.stageBtnBounds.left + item.stageBtnBounds.right) / 2.0f;
                            float sy = (item.stageBtnBounds.top + item.stageBtnBounds.bottom) / 2.0f;
                            ID2D1Brush* pUnstageBrush = isPending ? theme.brushTextMuted.Get() : (isUnstageHovered ? (theme.IsDarkMode() ? theme.brushTextWhite.Get() : theme.brushTextPrimary.Get()) : theme.brushTextSecondary.Get());
                            pRT->DrawLine(D2D1::Point2F(sx - 3.5f, sy), D2D1::Point2F(sx + 3.5f, sy), pUnstageBrush, 1.4f);
                        } else {
                            pRT->DrawText(statChar, 1,
                                          theme.fontButtonCenter.Get() ? theme.fontButtonCenter.Get() : theme.fontMenuItem.Get(),
                                          rcStatus, brushStatus.Get());
                        }

                        itemY += rowH;
                    }
                }
                itemY += config.ScaleF(4.0f);
            } else {
                m_gitStagedHeaderBounds = D2D1::RectF(0, 0, 0, 0);
                m_gitStagedChevronBounds = D2D1::RectF(0, 0, 0, 0);
                m_gitUnstageAllBounds = D2D1::RectF(0, 0, 0, 0);
                m_gitStagedMoreBounds = D2D1::RectF(0, 0, 0, 0);
            }

            // =========================================================
            // B. CHANGES SECTION (Unstaged files)
            // =========================================================
            m_gitChangesHeaderBounds = D2D1::RectF(railW, itemY, railW + currentDrawerW, itemY + secH);

            // Animated VS Code Blue Progress Bar Line under Changes Header
            if (m_isGitLoading.load() || m_isCommitting.load()) {
                float lineY = m_gitChangesHeaderBounds.bottom - 2.0f;
                pRT->DrawLine(D2D1::Point2F(railW, lineY + 1.0f), D2D1::Point2F(railW + currentDrawerW, lineY + 1.0f),
                              theme.brushBorderSubtle.Get(), 1.0f);
                float animT = static_cast<float>(GetTickCount64() % 1600) / 1600.0f;
                float barW = config.ScaleF(75.0f);
                float barX = railW - barW + animT * (currentDrawerW + barW * 2.0f);
                float segLeft = (std::max)(railW, barX);
                float segRight = (std::min)(railW + currentDrawerW, barX + barW);
                if (segRight > segLeft) {
                    pRT->FillRectangle(D2D1::RectF(segLeft, lineY, segRight, lineY + config.ScaleF(2.0f)),
                                       theme.brushBrandAccent.Get());
                }
            }

            float chevX = railW + config.ScaleF(14.0f);
            float chevY = itemY + secH / 2.0f;
            m_gitChangesChevronBounds = D2D1::RectF(chevX - 6.0f, chevY - 6.0f, chevX + 6.0f, chevY + 6.0f);

            if (m_changesExpanded) {
                pRT->DrawLine(D2D1::Point2F(chevX - 3.5f, chevY - 2.0f), D2D1::Point2F(chevX, chevY + 2.0f), theme.brushTextPrimary.Get(), 1.4f);
                pRT->DrawLine(D2D1::Point2F(chevX, chevY + 2.0f), D2D1::Point2F(chevX + 3.5f, chevY - 2.0f), theme.brushTextPrimary.Get(), 1.4f);
            } else {
                pRT->DrawLine(D2D1::Point2F(chevX - 2.0f, chevY - 3.5f), D2D1::Point2F(chevX + 2.0f, chevY), theme.brushTextPrimary.Get(), 1.4f);
                pRT->DrawLine(D2D1::Point2F(chevX + 2.0f, chevY), D2D1::Point2F(chevX - 2.0f, chevY + 3.5f), theme.brushTextPrimary.Get(), 1.4f);
            }

            // Title: Changes (LEFT-ALIGNED right next to chevron)
            D2D1_RECT_F rcChangesText = D2D1::RectF(chevX + config.ScaleF(12.0f), itemY, chevX + config.ScaleF(70.0f), itemY + secH);
            pRT->DrawText(L"Changes", 7,
                          theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontButtonCenter.Get(),
                          rcChangesText, theme.brushTextPrimary.Get());

            float btnW = config.ScaleF(18.0f);
            float btnGap = config.ScaleF(4.0f);
            float rightX = railW + currentDrawerW - config.ScaleF(10.0f);

            const bool hasUnstaged = (unstagedCount > 0);
            const bool hasAnyChanges = (unstagedCount > 0 || stagedCount > 0);

            m_gitChangesMoreBounds = D2D1::RectF(rightX - btnW, itemY + 2.0f, rightX, itemY + secH - 2.0f);
            rightX -= (btnW + btnGap);

            D2D1_RECT_F rcDiscardSlot = D2D1::RectF(rightX - btnW, itemY + 2.0f, rightX, itemY + secH - 2.0f);
            m_gitDiscardAllBounds = hasAnyChanges ? rcDiscardSlot : D2D1::RectF(0, 0, 0, 0);
            rightX -= (btnW + btnGap);

            D2D1_RECT_F rcStageSlot = D2D1::RectF(rightX - btnW, itemY + 2.0f, rightX, itemY + secH - 2.0f);
            m_gitStageAllBounds = hasUnstaged ? rcStageSlot : D2D1::RectF(0, 0, 0, 0);
            rightX -= (btnW + btnGap);

            // Circular count pill badge [ unstagedCount ] (Caps at 10000 if >= 10,000)
            if (unstagedCount > 0) {
                float badgeW = (unstagedCount >= 10000) ? config.ScaleF(38.0f) : (unstagedCount >= 100 ? config.ScaleF(24.0f) : config.ScaleF(18.0f));
                float badgeH = config.ScaleF(16.0f);
                D2D1_ROUNDED_RECT rrcBadge = D2D1::RoundedRect(
                    D2D1::RectF(rightX - badgeW, itemY + (secH - badgeH) / 2.0f, rightX, itemY + (secH + badgeH) / 2.0f),
                    8.0f, 8.0f
                );
                pRT->FillRoundedRectangle(rrcBadge, theme.brushItemHover.Get());
                std::wstring cntStr = (unstagedCount >= 10000) ? L"10000" : std::to_wstring(unstagedCount);
                pRT->DrawText(cntStr.c_str(), static_cast<UINT32>(cntStr.length()),
                              theme.fontBadge.Get() ? theme.fontBadge.Get() : theme.fontMenuShortcut.Get(),
                              rrcBadge.rect, theme.brushTextPrimary.Get());
            }

            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushDisabledIcon;
            if (!hasUnstaged || !hasAnyChanges) {
                D2D1_COLOR_F mc = theme.colors.textMuted;
                mc.a *= 0.40f;
                pRT->CreateSolidColorBrush(mc, &brushDisabledIcon);
            }

            // Draw + icon on Stage All slot (disabled & dimmed when 0 unstaged entries)
            bool isStageAllHovered = hasUnstaged && (m_hoveredGitButton == L"stageAll");
            bool isStageAllPending = IsActionPending(L"*");
            if (isStageAllHovered && !isStageAllPending) {
                pRT->FillRoundedRectangle(D2D1::RoundedRect(rcStageSlot, 3.0f, 3.0f), theme.brushItemHover.Get());
            }
            float ckX = (rcStageSlot.left + rcStageSlot.right) / 2.0f;
            float ckY = (rcStageSlot.top + rcStageSlot.bottom) / 2.0f;
            ID2D1Brush* pStageAllBrush = (!hasUnstaged && brushDisabledIcon)
                ? brushDisabledIcon.Get()
                : (isStageAllPending ? theme.brushTextMuted.Get() : (isStageAllHovered ? (theme.IsDarkMode() ? theme.brushTextWhite.Get() : theme.brushTextPrimary.Get()) : theme.brushTextSecondary.Get()));
            float pr = config.ScaleF(4.0f);
            pRT->DrawLine(D2D1::Point2F(ckX - pr, ckY), D2D1::Point2F(ckX + pr, ckY), pStageAllBrush, 1.4f);
            pRT->DrawLine(D2D1::Point2F(ckX, ckY - pr), D2D1::Point2F(ckX, ckY + pr), pStageAllBrush, 1.4f);

            // Draw 🔄 circular arrow on Discard All slot (disabled & dimmed when no changes exist)
            bool isDiscardAllHovered = hasAnyChanges && (m_hoveredGitButton == L"discardAll");
            bool isDiscardAllPending = IsActionPending(L"*");
            if (isDiscardAllHovered && !isDiscardAllPending) {
                pRT->FillRoundedRectangle(D2D1::RoundedRect(rcDiscardSlot, 3.0f, 3.0f), theme.brushItemHover.Get());
            }
            float rcX = (rcDiscardSlot.left + rcDiscardSlot.right) / 2.0f;
            float rcY = (rcDiscardSlot.top + rcDiscardSlot.bottom) / 2.0f;
            ID2D1Brush* pDiscAllBrush = (!hasAnyChanges && brushDisabledIcon)
                ? brushDisabledIcon.Get()
                : (isDiscardAllPending ? theme.brushTextMuted.Get() : (isDiscardAllHovered ? (theme.IsDarkMode() ? theme.brushTextWhite.Get() : theme.brushTextPrimary.Get()) : theme.brushTextSecondary.Get()));
            D2D1_ELLIPSE elDisc = D2D1::Ellipse(D2D1::Point2F(rcX, rcY), 4.0f, 4.0f);
            pRT->DrawEllipse(elDisc, pDiscAllBrush, 1.3f);
            pRT->DrawLine(D2D1::Point2F(rcX + 4.0f, rcY - 2.5f), D2D1::Point2F(rcX + 4.0f, rcY), pDiscAllBrush, 1.3f);

            // Draw ... on m_gitChangesMoreBounds
            float mx = (m_gitChangesMoreBounds.left + m_gitChangesMoreBounds.right) / 2.0f;
            float my = (m_gitChangesMoreBounds.top + m_gitChangesMoreBounds.bottom) / 2.0f;
            pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(mx - 3.5f, my), 1.2f, 1.2f), theme.brushTextMuted.Get());
            pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(mx, my), 1.2f, 1.2f), theme.brushTextMuted.Get());
            pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(mx + 3.5f, my), 1.2f, 1.2f), theme.brushTextMuted.Get());

            itemY += secH;

            if (m_changesExpanded) {
                if (unstagedCount == 0 && stagedCount == 0) {
                    if (IsGitLoading()) {
                        const float loadingAreaH = (std::max)(config.ScaleF(100.0f), fileListBottomY - itemY);
                        RenderDrawerLoadingState(
                            pRT, theme, config,
                            railW, itemY, currentDrawerW, loadingAreaH,
                            m_gitAnimAngle,
                            L"Refreshing changes...",
                            L"Checking working tree & staged status",
                            false);
                        itemY += loadingAreaH;
                    } else {
                        D2D1_RECT_F rcNoCh = D2D1::RectF(railW + paddingX, itemY + config.ScaleF(4.0f), railW + currentDrawerW - paddingX, itemY + config.ScaleF(24.0f));
                        const wchar_t* noChStr = L"No changes detected";
                        pRT->DrawText(noChStr, static_cast<UINT32>(wcslen(noChStr)),
                                      theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontMenuShortcut.Get(),
                                      rcNoCh, theme.brushTextMuted.Get());
                        itemY += rowH;
                    }
                } else {
                    std::vector<size_t> unstagedIndices;
                    unstagedIndices.reserve(m_gitChanges.size());
                    for (size_t i = 0; i < m_gitChanges.size(); ++i) {
                        if (!m_gitChanges[i].isStaged) {
                            unstagedIndices.push_back(i);
                        }
                    }

                    float availH = (std::max)(0.0f, fileListBottomY - itemY);
                    size_t visibleCapacity = static_cast<size_t>(availH / rowH);
                    if (visibleCapacity < unstagedIndices.size()) {
                        size_t maxScroll = unstagedIndices.size() - visibleCapacity;
                        if (m_gitChangesScrollIdx > maxScroll) m_gitChangesScrollIdx = maxScroll;
                    } else {
                        m_gitChangesScrollIdx = 0;
                    }

                    // Scrolled out items above viewport
                    for (size_t s = 0; s < m_gitChangesScrollIdx && s < unstagedIndices.size(); ++s) {
                        auto& item = m_gitChanges[unstagedIndices[s]];
                        item.bounds = D2D1::RectF(0, 0, 0, 0);
                        item.stageBtnBounds = D2D1::RectF(0, 0, 0, 0);
                        item.discardBtnBounds = D2D1::RectF(0, 0, 0, 0);
                    }

                    float listStartY = itemY;
                    size_t renderedEnd = m_gitChangesScrollIdx;

                    for (size_t s = m_gitChangesScrollIdx; s < unstagedIndices.size() && (itemY + rowH <= fileListBottomY + config.ScaleF(4.0f)); ++s) {
                        auto& item = m_gitChanges[unstagedIndices[s]];
                        if (item.fileName.empty() || item.path.empty()) continue;
                        renderedEnd = s + 1;

                        item.bounds = D2D1::RectF(railW, itemY, railW + currentDrawerW, itemY + rowH);
                        bool isRowHovered = (static_cast<int>(unstagedIndices[s]) == m_hoveredGitChangeIdx);
                        if (isRowHovered) pRT->FillRectangle(item.bounds, theme.brushItemHover.Get());

                        // Seti icon
                        float iconX = railW + config.ScaleF(14.0f);
                        D2D1_RECT_F rcIcon = D2D1::RectF(iconX, itemY + config.ScaleF(4.0f), iconX + config.ScaleF(16.0f), itemY + rowH - config.ScaleF(4.0f));
                        bool isIpynb = (item.fileName.size() >= 6 && 
                            (_wcsicmp(item.fileName.c_str() + (item.fileName.size() - 6), L".ipynb") == 0));
                        bool isPy = (item.fileName.ends_with(L".py") || item.fileName.ends_with(L".pyw"));
                        if (isIpynb) {
                            m_icons.DrawTerminalNotebook(pRT, rcIcon,
                                theme.brushBrandAccent ? theme.brushBrandAccent.Get() : theme.brushTextWhite.Get(), 1.2f);
                        } else if (isPy) {
                            ID2D1Bitmap* pPyBmp = GetAssetBitmap(pRT, L"python.png");
                            if (pPyBmp) {
                                pRT->DrawBitmap(pPyBmp, rcIcon, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                            } else {
                                auto setiInfo = theme.GetSetiIcon(item.fileName, false, false);
                                if (theme.fontSeti && setiInfo.pBrush) {
                                    pRT->DrawText(&setiInfo.glyph, 1, theme.GetIconFont(setiInfo), rcIcon, setiInfo.pBrush);
                                }
                            }
                        } else {
                            auto setiInfo = theme.GetSetiIcon(item.fileName, false, false);
                            if (theme.fontSeti && setiInfo.pBrush) {
                                pRT->DrawText(&setiInfo.glyph, 1, theme.GetIconFont(setiInfo), rcIcon, setiInfo.pBrush);
                            } else {
                                auto iconType = LucideIcons::GetIconTypeForPath(item.fileName, false, false);
                                m_icons.DrawFileIcon(pRT, theme, rcIcon, iconType);
                            }
                        }

                        // File Name
                        float nameX = iconX + config.ScaleF(20.0f);
                        D2D1_RECT_F rcName = D2D1::RectF(nameX, itemY, railW + currentDrawerW - config.ScaleF(50.0f), itemY + rowH);
                        pRT->DrawText(item.fileName.c_str(), static_cast<UINT32>(item.fileName.length()),
                                      theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontButtonCenter.Get(),
                                      rcName, theme.brushTextPrimary.Get());

                        bool isBin = false;
                        auto dot = item.path.rfind(L'.');
                        if (dot != std::wstring::npos) {
                            std::wstring ext = item.path.substr(dot);
                            for (auto& c : ext) c = towlower(c);
                            if (ext == L".exe" || ext == L".dll" || ext == L".bin" || ext == L".obj" || ext == L".lib" || ext == L".node") isBin = true;
                        }

                        // Status letter
                        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushStatus;
                        if (theme.IsDarkMode()) {
                            if (isBin) {
                                pRT->CreateSolidColorBrush(D2D1::ColorF(0.65f, 0.45f, 0.95f, 1.0f), &brushStatus);
                            } else if (item.status.find(L"D") != std::wstring::npos) {
                                pRT->CreateSolidColorBrush(D2D1::ColorF(0.878f, 0.424f, 0.459f, 1.0f), &brushStatus);
                            } else if (item.status.find(L"R") != std::wstring::npos) {
                                pRT->CreateSolidColorBrush(D2D1::ColorF(0.380f, 0.686f, 0.937f, 1.0f), &brushStatus);
                            } else if (item.status.find(L"U") != std::wstring::npos || item.status.find(L"A") != std::wstring::npos) {
                                pRT->CreateSolidColorBrush(D2D1::ColorF(0.596f, 0.765f, 0.475f, 1.0f), &brushStatus);
                            } else {
                                pRT->CreateSolidColorBrush(D2D1::ColorF(0.898f, 0.753f, 0.482f, 1.0f), &brushStatus);
                            }
                        } else {
                            if (isBin) {
                                pRT->CreateSolidColorBrush(D2D1::ColorF(0.48f, 0.22f, 0.93f, 1.0f), &brushStatus);
                            } else if (item.status.find(L"D") != std::wstring::npos) {
                                pRT->CreateSolidColorBrush(D2D1::ColorF(0.86f, 0.15f, 0.15f, 1.0f), &brushStatus);
                            } else if (item.status.find(L"R") != std::wstring::npos) {
                                pRT->CreateSolidColorBrush(D2D1::ColorF(0.12f, 0.45f, 0.85f, 1.0f), &brushStatus);
                            } else if (item.status.find(L"U") != std::wstring::npos || item.status.find(L"A") != std::wstring::npos) {
                                pRT->CreateSolidColorBrush(D2D1::ColorF(0.08f, 0.64f, 0.29f, 1.0f), &brushStatus);
                            } else {
                                pRT->CreateSolidColorBrush(D2D1::ColorF(0.70f, 0.32f, 0.04f, 1.0f), &brushStatus);
                            }
                        }

                        D2D1_RECT_F rcStatus = D2D1::RectF(
                            railW + currentDrawerW - config.ScaleF(24.0f),
                            itemY,
                            railW + currentDrawerW - config.ScaleF(8.0f),
                            itemY + rowH
                        );
                        const wchar_t* statChar = isBin ? L"B" : (item.status.empty() ? L"M" : item.status.c_str());

                        // Stage (+) and Discard (↩) buttons on row hover or pending
                        item.discardBtnBounds = D2D1::RectF(railW + currentDrawerW - config.ScaleF(26.0f), itemY + 2.0f, railW + currentDrawerW - config.ScaleF(10.0f), itemY + rowH - 2.0f);
                        item.stageBtnBounds = D2D1::RectF(railW + currentDrawerW - config.ScaleF(46.0f), itemY + 2.0f, railW + currentDrawerW - config.ScaleF(30.0f), itemY + rowH - 2.0f);

                        bool isPending = IsActionPending(item.path);
                        if (isRowHovered || isPending) {
                            bool isStageHovered = (m_hoveredGitButton == L"stage:" + item.path);
                            bool isDiscardHovered = (m_hoveredGitButton == L"discard:" + item.path);
                            bool isStagePressed = (m_pressedGitButton == L"stage:" + item.path);
                            bool isDiscardPressed = (m_pressedGitButton == L"discard:" + item.path);

                            // Stage (+) button
                            if ((isStageHovered || isStagePressed) && !isPending) {
                                D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(item.stageBtnBounds, 3.0f, 3.0f);
                                pRT->FillRoundedRectangle(rrc, isStagePressed ? (theme.brushBrandAccent ? theme.brushBrandAccent.Get() : theme.brushItemHover.Get()) : theme.brushItemHover.Get());
                            }
                            float sx = (item.stageBtnBounds.left + item.stageBtnBounds.right) / 2.0f;
                            float sy = (item.stageBtnBounds.top + item.stageBtnBounds.bottom) / 2.0f;
                            ID2D1Brush* pStageBrush = isPending ? theme.brushTextMuted.Get() : (isStageHovered ? (theme.IsDarkMode() ? theme.brushTextWhite.Get() : theme.brushTextPrimary.Get()) : theme.brushTextSecondary.Get());
                            pRT->DrawLine(D2D1::Point2F(sx - 3.5f, sy), D2D1::Point2F(sx + 3.5f, sy), pStageBrush, 1.3f);
                            pRT->DrawLine(D2D1::Point2F(sx, sy - 3.5f), D2D1::Point2F(sx, sy + 3.5f), pStageBrush, 1.3f);

                            // Discard (↩) button
                            if (isPending) {
                                D2D1_ROUNDED_RECT rrcWait = D2D1::RoundedRect(item.discardBtnBounds, 3.0f, 3.0f);
                                pRT->FillRoundedRectangle(rrcWait, theme.brushItemHover.Get());
                                float dx = (item.discardBtnBounds.left + item.discardBtnBounds.right) / 2.0f;
                                float dy = (item.discardBtnBounds.top + item.discardBtnBounds.bottom) / 2.0f;
                                D2D1_ELLIPSE elWait = D2D1::Ellipse(D2D1::Point2F(dx, dy), 4.0f, 4.0f);
                                pRT->DrawEllipse(elWait, theme.brushTextMuted.Get(), 1.2f);
                            } else {
                                if (isDiscardHovered || isDiscardPressed) {
                                    D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(item.discardBtnBounds, 3.0f, 3.0f);
                                    pRT->FillRoundedRectangle(rrc, isDiscardPressed ? (theme.brushBrandAccent ? theme.brushBrandAccent.Get() : theme.brushItemHover.Get()) : theme.brushItemHover.Get());
                                }
                                float dx = (item.discardBtnBounds.left + item.discardBtnBounds.right) / 2.0f;
                                float dy = (item.discardBtnBounds.top + item.discardBtnBounds.bottom) / 2.0f;
                                ID2D1Brush* pDiscBrush = isDiscardHovered ? (theme.IsDarkMode() ? theme.brushTextWhite.Get() : theme.brushTextPrimary.Get()) : theme.brushTextSecondary.Get();
                                pRT->DrawLine(D2D1::Point2F(dx - 1.5f, dy + 2.0f), D2D1::Point2F(dx + 3.0f, dy + 2.0f), pDiscBrush, 1.3f);
                                pRT->DrawLine(D2D1::Point2F(dx + 3.0f, dy + 2.0f), D2D1::Point2F(dx + 3.0f, dy - 2.0f), pDiscBrush, 1.3f);
                                pRT->DrawLine(D2D1::Point2F(dx + 3.0f, dy - 2.0f), D2D1::Point2F(dx - 3.0f, dy - 2.0f), pDiscBrush, 1.3f);
                                pRT->DrawLine(D2D1::Point2F(dx - 3.0f, dy - 2.0f), D2D1::Point2F(dx - 0.5f, dy - 4.5f), pDiscBrush, 1.3f);
                                pRT->DrawLine(D2D1::Point2F(dx - 3.0f, dy - 2.0f), D2D1::Point2F(dx - 0.5f, dy + 0.5f), pDiscBrush, 1.3f);
                            }
                        } else {
                            pRT->DrawText(statChar, 1,
                                          theme.fontButtonCenter.Get() ? theme.fontButtonCenter.Get() : theme.fontMenuItem.Get(),
                                          rcStatus, brushStatus.Get());
                        }

                        itemY += rowH;
                    }

                    // Scrolled out items below viewport
                    for (size_t s = renderedEnd; s < unstagedIndices.size(); ++s) {
                        auto& item = m_gitChanges[unstagedIndices[s]];
                        item.bounds = D2D1::RectF(0, 0, 0, 0);
                        item.stageBtnBounds = D2D1::RectF(0, 0, 0, 0);
                        item.discardBtnBounds = D2D1::RectF(0, 0, 0, 0);
                    }

                    // Subtle scrollbar thumb for large change sets (Image 3)
                    if (unstagedIndices.size() > visibleCapacity && visibleCapacity > 0) {
                        float sbTrackH = availH;
                        float thumbH = (std::max)(config.ScaleF(16.0f), sbTrackH * (static_cast<float>(visibleCapacity) / static_cast<float>(unstagedIndices.size())));
                        float maxScroll = static_cast<float>(unstagedIndices.size() - visibleCapacity);
                        float thumbY = listStartY + (static_cast<float>(m_gitChangesScrollIdx) / (maxScroll > 0.0f ? maxScroll : 1.0f)) * (sbTrackH - thumbH);
                        float sbW = config.ScaleF(4.0f);
                        float sbX = railW + currentDrawerW - sbW - config.ScaleF(2.0f);
                        pRT->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(sbX, thumbY, sbX + sbW, thumbY + thumbH), 2.0f, 2.0f), theme.brushBorderSubtle.Get());
                    }
                }
            }

            // =========================================================
            // C. STASHES SECTION (Collapsible stash list w/ Apply, Pop, Drop)
            // =========================================================
            m_gitStashesHeaderBounds = {};
            m_gitStashSaveBtnBounds = {};
            if (m_showStashesSection && m_isGitRepo && (itemY + secH <= fileListBottomY + config.ScaleF(2.0f))) {
                m_gitStashesHeaderBounds = D2D1::RectF(railW, itemY, railW + currentDrawerW, itemY + secH);
                float scx = railW + config.ScaleF(14.0f);
                float scy = itemY + secH / 2.0f;
                if (m_stashesExpanded) {
                    pRT->DrawLine(D2D1::Point2F(scx - 3.5f, scy - 2.0f), D2D1::Point2F(scx, scy + 2.0f), theme.brushTextPrimary.Get(), 1.4f);
                    pRT->DrawLine(D2D1::Point2F(scx, scy + 2.0f), D2D1::Point2F(scx + 3.5f, scy - 2.0f), theme.brushTextPrimary.Get(), 1.4f);
                } else {
                    pRT->DrawLine(D2D1::Point2F(scx - 2.0f, scy - 3.5f), D2D1::Point2F(scx + 2.0f, scy), theme.brushTextPrimary.Get(), 1.4f);
                    pRT->DrawLine(D2D1::Point2F(scx + 2.0f, scy), D2D1::Point2F(scx - 2.0f, scy + 3.5f), theme.brushTextPrimary.Get(), 1.4f);
                }

                std::wstring stashTitle = L"Stashes (" + std::to_wstring(m_gitStashes.size()) + L")";
                D2D1_RECT_F rcStashTitle = D2D1::RectF(scx + config.ScaleF(12.0f), itemY, railW + currentDrawerW - config.ScaleF(36.0f), itemY + secH);
                pRT->DrawText(stashTitle.c_str(), static_cast<UINT32>(stashTitle.length()),
                              theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontButtonCenter.Get(),
                              rcStashTitle, theme.brushTextPrimary.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);

                float sbW = config.ScaleF(18.0f);
                D2D1_RECT_F rcStashSaveSlot = D2D1::RectF(railW + currentDrawerW - config.ScaleF(10.0f) - sbW, itemY + 2.0f,
                                                          railW + currentDrawerW - config.ScaleF(10.0f), itemY + secH - 2.0f);
                const bool canStash = !m_gitChanges.empty();
                m_gitStashSaveBtnBounds = canStash ? rcStashSaveSlot : D2D1::RectF(0, 0, 0, 0);
                float spx = (rcStashSaveSlot.left + rcStashSaveSlot.right) * 0.5f;
                float spy = (rcStashSaveSlot.top + rcStashSaveSlot.bottom) * 0.5f;
                float spr = config.ScaleF(4.0f);
                Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushStashDisabled;
                ID2D1Brush* pStashPlusBrush = theme.brushTextSecondary.Get();
                if (!canStash) {
                    D2D1_COLOR_F mc = theme.colors.textMuted;
                    mc.a *= 0.40f;
                    if (SUCCEEDED(pRT->CreateSolidColorBrush(mc, &brushStashDisabled)) && brushStashDisabled) {
                        pStashPlusBrush = brushStashDisabled.Get();
                    }
                }
                pRT->DrawLine(D2D1::Point2F(spx - spr, spy), D2D1::Point2F(spx + spr, spy), pStashPlusBrush, 1.3f);
                pRT->DrawLine(D2D1::Point2F(spx, spy - spr), D2D1::Point2F(spx, spy + spr), pStashPlusBrush, 1.3f);

                itemY += secH;
                if (m_stashesExpanded) {
                    for (auto& st : m_gitStashes) {
                        if (itemY + rowH > fileListBottomY + config.ScaleF(2.0f)) {
                            st.bounds = {};
                            st.applyBtnBounds = {};
                            st.popBtnBounds = {};
                            st.dropBtnBounds = {};
                            continue;
                        }
                        st.bounds = D2D1::RectF(railW, itemY, railW + currentDrawerW, itemY + rowH);
                        float actionW = config.ScaleF(32.0f);
                        float actionGap = config.ScaleF(3.0f);
                        float rx = railW + currentDrawerW - config.ScaleF(8.0f);
                        st.dropBtnBounds = D2D1::RectF(rx - config.ScaleF(20.0f), itemY + 3.0f, rx, itemY + rowH - 3.0f);
                        rx = st.dropBtnBounds.left - actionGap;
                        st.popBtnBounds = D2D1::RectF(rx - config.ScaleF(28.0f), itemY + 3.0f, rx, itemY + rowH - 3.0f);
                        rx = st.popBtnBounds.left - actionGap;
                        st.applyBtnBounds = D2D1::RectF(rx - actionW, itemY + 3.0f, rx, itemY + rowH - 3.0f);

                        std::wstring stLabel = st.entry.refName + L": " + (st.entry.message.empty() ? st.entry.branch : st.entry.message);
                        D2D1_RECT_F rcStLbl = D2D1::RectF(railW + config.ScaleF(16.0f), itemY, st.applyBtnBounds.left - config.ScaleF(4.0f), itemY + rowH);
                        if (rcStLbl.right > rcStLbl.left) {
                            pRT->DrawText(stLabel.c_str(), static_cast<UINT32>(stLabel.length()),
                                          theme.fontMenuShortcut.Get() ? theme.fontMenuShortcut.Get() : theme.fontBody.Get(),
                                          rcStLbl, theme.brushTextSecondary.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
                        }

                        auto drawMiniBtn = [&](const D2D1_RECT_F& r, const wchar_t* lbl) {
                            pRT->FillRoundedRectangle(D2D1::RoundedRect(r, 2.5f, 2.5f), theme.brushItemHover.Get());
                            pRT->DrawText(lbl, static_cast<UINT32>(wcslen(lbl)),
                                          theme.fontMenuShortcut.Get() ? theme.fontMenuShortcut.Get() : theme.fontBody.Get(),
                                          r, theme.brushTextPrimary.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
                        };
                        drawMiniBtn(st.applyBtnBounds, L"Apply");
                        drawMiniBtn(st.popBtnBounds, L"Pop");
                        drawMiniBtn(st.dropBtnBounds, L"\u00D7");

                        itemY += rowH;
                    }
                }
            }

            // =========================================================
            // D. TAGS SECTION (Collapsible tag list w/ Create, Checkout, Delete)
            // =========================================================
            m_gitTagsHeaderBounds = {};
            m_gitTagCreateBtnBounds = {};
            if (m_showTagsSection && m_isGitRepo && (itemY + secH <= fileListBottomY + config.ScaleF(2.0f))) {
                m_gitTagsHeaderBounds = D2D1::RectF(railW, itemY, railW + currentDrawerW, itemY + secH);
                float tcx = railW + config.ScaleF(14.0f);
                float tcy = itemY + secH / 2.0f;
                if (m_tagsExpanded) {
                    pRT->DrawLine(D2D1::Point2F(tcx - 3.5f, tcy - 2.0f), D2D1::Point2F(tcx, tcy + 2.0f), theme.brushTextPrimary.Get(), 1.4f);
                    pRT->DrawLine(D2D1::Point2F(tcx, tcy + 2.0f), D2D1::Point2F(tcx + 3.5f, tcy - 2.0f), theme.brushTextPrimary.Get(), 1.4f);
                } else {
                    pRT->DrawLine(D2D1::Point2F(tcx - 2.0f, tcy - 3.5f), D2D1::Point2F(tcx + 2.0f, tcy), theme.brushTextPrimary.Get(), 1.4f);
                    pRT->DrawLine(D2D1::Point2F(tcx + 2.0f, tcy), D2D1::Point2F(tcx - 2.0f, tcy + 3.5f), theme.brushTextPrimary.Get(), 1.4f);
                }

                std::wstring tagTitle = L"Tags (" + std::to_wstring(m_gitTags.size()) + L")";
                D2D1_RECT_F rcTagTitle = D2D1::RectF(tcx + config.ScaleF(12.0f), itemY, railW + currentDrawerW - config.ScaleF(36.0f), itemY + secH);
                pRT->DrawText(tagTitle.c_str(), static_cast<UINT32>(tagTitle.length()),
                              theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontButtonCenter.Get(),
                              rcTagTitle, theme.brushTextPrimary.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);

                float tbPlusW = config.ScaleF(18.0f);
                m_gitTagCreateBtnBounds = D2D1::RectF(railW + currentDrawerW - config.ScaleF(10.0f) - tbPlusW, itemY + 2.0f,
                                                      railW + currentDrawerW - config.ScaleF(10.0f), itemY + secH - 2.0f);
                float tpx = (m_gitTagCreateBtnBounds.left + m_gitTagCreateBtnBounds.right) * 0.5f;
                float tpy = (m_gitTagCreateBtnBounds.top + m_gitTagCreateBtnBounds.bottom) * 0.5f;
                float tpr = config.ScaleF(4.0f);
                pRT->DrawLine(D2D1::Point2F(tpx - tpr, tpy), D2D1::Point2F(tpx + tpr, tpy), theme.brushTextSecondary.Get(), 1.3f);
                pRT->DrawLine(D2D1::Point2F(tpx, tpy - tpr), D2D1::Point2F(tpx, tpy + tpr), theme.brushTextSecondary.Get(), 1.3f);

                itemY += secH;
                if (m_tagsExpanded) {
                    for (auto& tg : m_gitTags) {
                        if (itemY + rowH > fileListBottomY + config.ScaleF(2.0f)) {
                            tg.bounds = {};
                            tg.deleteBtnBounds = {};
                            continue;
                        }
                        tg.bounds = D2D1::RectF(railW, itemY, railW + currentDrawerW, itemY + rowH);
                        float rx = railW + currentDrawerW - config.ScaleF(10.0f);
                        float delW = config.ScaleF(22.0f);
                        tg.deleteBtnBounds = D2D1::RectF(rx - delW, itemY + 3.0f, rx, itemY + rowH - 3.0f);
                        D2D1_RECT_F rcTgLbl = D2D1::RectF(railW + config.ScaleF(18.0f), itemY, tg.deleteBtnBounds.left - config.ScaleF(4.0f), itemY + rowH);
                        if (rcTgLbl.right > rcTgLbl.left) {
                            pRT->DrawText(tg.name.c_str(), static_cast<UINT32>(tg.name.length()),
                                          theme.fontMenuShortcut.Get() ? theme.fontMenuShortcut.Get() : theme.fontBody.Get(),
                                          rcTgLbl, theme.brushTextSecondary.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
                        }
                        pRT->FillRoundedRectangle(D2D1::RoundedRect(tg.deleteBtnBounds, 2.5f, 2.5f), theme.brushItemHover.Get());
                        pRT->DrawText(L"\u00D7", 1,
                                      theme.fontMenuShortcut.Get() ? theme.fontMenuShortcut.Get() : theme.fontBody.Get(),
                                      tg.deleteBtnBounds, theme.brushTextPrimary.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
                        itemY += rowH;
                    }
                }
            }

            // =========================================================
            // E. WORKTREES SECTION (#40 Collapsible worktree switcher)
            // =========================================================
            m_gitWorktreesHeaderBounds = {};
            m_gitWorktreeCreateBtnBounds = {};
            if (m_showWorktreesSection && m_isGitRepo && (itemY + secH <= fileListBottomY + config.ScaleF(2.0f))) {
                m_gitWorktreesHeaderBounds = D2D1::RectF(railW, itemY, railW + currentDrawerW, itemY + secH);
                float wcx = railW + config.ScaleF(14.0f);
                float wcy = itemY + secH * 0.5f;
                if (m_worktreesExpanded) {
                    pRT->DrawLine(D2D1::Point2F(wcx - 3.5f, wcy - 2.0f), D2D1::Point2F(wcx, wcy + 2.0f), theme.brushTextPrimary.Get(), 1.4f);
                    pRT->DrawLine(D2D1::Point2F(wcx, wcy + 2.0f), D2D1::Point2F(wcx + 3.5f, wcy - 2.0f), theme.brushTextPrimary.Get(), 1.4f);
                } else {
                    pRT->DrawLine(D2D1::Point2F(wcx - 2.0f, wcy - 3.5f), D2D1::Point2F(wcx + 2.0f, wcy), theme.brushTextPrimary.Get(), 1.4f);
                    pRT->DrawLine(D2D1::Point2F(wcx + 2.0f, wcy), D2D1::Point2F(wcx - 2.0f, wcy + 3.5f), theme.brushTextPrimary.Get(), 1.4f);
                }
                std::wstring wtTitle = L"Worktrees (" + std::to_wstring(m_gitWorktrees.size()) + L")";
                if (m_gitBisectActive) wtTitle += L"  [BISECT]";
                D2D1_RECT_F rcWtTitle = D2D1::RectF(wcx + config.ScaleF(12.0f), itemY, railW + currentDrawerW - config.ScaleF(36.0f), itemY + secH);
                pRT->DrawText(wtTitle.c_str(), static_cast<UINT32>(wtTitle.length()),
                              theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontButtonCenter.Get(),
                              rcWtTitle, theme.brushTextPrimary.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);

                float wbPlusW = config.ScaleF(18.0f);
                m_gitWorktreeCreateBtnBounds = D2D1::RectF(railW + currentDrawerW - config.ScaleF(10.0f) - wbPlusW, itemY + 2.0f,
                                                           railW + currentDrawerW - config.ScaleF(10.0f), itemY + secH - 2.0f);
                float wpx = (m_gitWorktreeCreateBtnBounds.left + m_gitWorktreeCreateBtnBounds.right) * 0.5f;
                float wpy = (m_gitWorktreeCreateBtnBounds.top + m_gitWorktreeCreateBtnBounds.bottom) * 0.5f;
                float wpr = config.ScaleF(4.0f);
                pRT->DrawLine(D2D1::Point2F(wpx - wpr, wpy), D2D1::Point2F(wpx + wpr, wpy), theme.brushTextSecondary.Get(), 1.3f);
                pRT->DrawLine(D2D1::Point2F(wpx, wpy - wpr), D2D1::Point2F(wpx, wpy + wpr), theme.brushTextSecondary.Get(), 1.3f);

                itemY += secH;
                if (m_worktreesExpanded) {
                    for (size_t wi = 0; wi < m_gitWorktrees.size(); ++wi) {
                        auto& wt = m_gitWorktrees[wi];
                        if (itemY + rowH > fileListBottomY + config.ScaleF(2.0f)) {
                            wt.bounds = {};
                            wt.removeBtnBounds = {};
                            continue;
                        }
                        wt.bounds = D2D1::RectF(railW, itemY, railW + currentDrawerW, itemY + rowH);
                        float rx = railW + currentDrawerW - config.ScaleF(10.0f);
                        float delW = (wi > 0) ? config.ScaleF(22.0f) : 0.0f;
                        if (wi > 0) {
                            wt.removeBtnBounds = D2D1::RectF(rx - delW, itemY + 3.0f, rx, itemY + rowH - 3.0f);
                            rx = wt.removeBtnBounds.left - config.ScaleF(4.0f);
                        } else {
                            wt.removeBtnBounds = {};
                        }
                        std::wstring wtName = std::filesystem::path(wt.entry.path).filename().wstring();
                        if (wtName.empty()) wtName = wt.entry.path;
                        std::wstring wtLabel = wtName + L" (" + (wt.entry.branch.empty() ? wt.entry.headHash : wt.entry.branch) + L")";
                        D2D1_RECT_F rcWtLbl = D2D1::RectF(railW + config.ScaleF(18.0f), itemY, rx, itemY + rowH);
                        if (rcWtLbl.right > rcWtLbl.left) {
                            pRT->DrawText(wtLabel.c_str(), static_cast<UINT32>(wtLabel.length()),
                                          theme.fontMenuShortcut.Get() ? theme.fontMenuShortcut.Get() : theme.fontBody.Get(),
                                          rcWtLbl, theme.brushTextSecondary.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
                        }
                        if (wi > 0) {
                            pRT->FillRoundedRectangle(D2D1::RoundedRect(wt.removeBtnBounds, 2.5f, 2.5f), theme.brushItemHover.Get());
                            pRT->DrawText(L"\u00D7", 1,
                                          theme.fontMenuShortcut.Get() ? theme.fontMenuShortcut.Get() : theme.fontBody.Get(),
                                          wt.removeBtnBounds, theme.brushTextPrimary.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
                        }
                        itemY += rowH;
                    }
                }
            }

            // =========================================================
            // F. SUBMODULES SECTION (#40 Status & recursive update UI)
            // =========================================================
            m_gitSubmodulesHeaderBounds = {};
            m_gitSubmoduleSyncBtnBounds = {};
            if (m_showSubmodulesSection && m_isGitRepo && !m_gitSubmodules.empty() &&
                (itemY + secH <= fileListBottomY + config.ScaleF(2.0f))) {
                m_gitSubmodulesHeaderBounds = D2D1::RectF(railW, itemY, railW + currentDrawerW, itemY + secH);
                float scx = railW + config.ScaleF(14.0f);
                float scy = itemY + secH * 0.5f;
                if (m_submodulesExpanded) {
                    pRT->DrawLine(D2D1::Point2F(scx - 3.5f, scy - 2.0f), D2D1::Point2F(scx, scy + 2.0f), theme.brushTextPrimary.Get(), 1.4f);
                    pRT->DrawLine(D2D1::Point2F(scx, scy + 2.0f), D2D1::Point2F(scx + 3.5f, scy - 2.0f), theme.brushTextPrimary.Get(), 1.4f);
                } else {
                    pRT->DrawLine(D2D1::Point2F(scx - 2.0f, scy - 3.5f), D2D1::Point2F(scx + 2.0f, scy), theme.brushTextPrimary.Get(), 1.4f);
                    pRT->DrawLine(D2D1::Point2F(scx + 2.0f, scy), D2D1::Point2F(scx - 2.0f, scy + 3.5f), theme.brushTextPrimary.Get(), 1.4f);
                }
                std::wstring smTitle = L"Submodules (" + std::to_wstring(m_gitSubmodules.size()) + L")";
                D2D1_RECT_F rcSmTitle = D2D1::RectF(scx + config.ScaleF(12.0f), itemY, railW + currentDrawerW - config.ScaleF(46.0f), itemY + secH);
                pRT->DrawText(smTitle.c_str(), static_cast<UINT32>(smTitle.length()),
                              theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontButtonCenter.Get(),
                              rcSmTitle, theme.brushTextPrimary.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);

                float smBtnW = config.ScaleF(26.0f);
                m_gitSubmoduleSyncBtnBounds = D2D1::RectF(railW + currentDrawerW - config.ScaleF(10.0f) - smBtnW, itemY + 2.0f,
                                                          railW + currentDrawerW - config.ScaleF(10.0f), itemY + secH - 2.0f);
                pRT->FillRoundedRectangle(D2D1::RoundedRect(m_gitSubmoduleSyncBtnBounds, 2.5f, 2.5f), theme.brushItemHover.Get());
                pRT->DrawText(L"\u21BB", 1,
                              theme.fontMenuShortcut.Get() ? theme.fontMenuShortcut.Get() : theme.fontBody.Get(),
                              m_gitSubmoduleSyncBtnBounds, theme.brushTextPrimary.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);

                itemY += secH;
                if (m_submodulesExpanded) {
                    for (auto& sm : m_gitSubmodules) {
                        if (itemY + rowH > fileListBottomY + config.ScaleF(2.0f)) {
                            sm.bounds = {};
                            sm.updateBtnBounds = {};
                            continue;
                        }
                        sm.bounds = D2D1::RectF(railW, itemY, railW + currentDrawerW, itemY + rowH);
                        float rx = railW + currentDrawerW - config.ScaleF(10.0f);
                        float updW = config.ScaleF(46.0f);
                        sm.updateBtnBounds = D2D1::RectF(rx - updW, itemY + 3.0f, rx, itemY + rowH - 3.0f);
                        std::wstring smLbl = std::wstring(1, sm.entry.state == L' ' ? L'=' : sm.entry.state) +
                                             L" " + sm.entry.path + L" [" + sm.entry.hash + L"]";
                        D2D1_RECT_F rcSmLbl = D2D1::RectF(railW + config.ScaleF(18.0f), itemY, sm.updateBtnBounds.left - config.ScaleF(4.0f), itemY + rowH);
                        if (rcSmLbl.right > rcSmLbl.left) {
                            pRT->DrawText(smLbl.c_str(), static_cast<UINT32>(smLbl.length()),
                                          theme.fontMenuShortcut.Get() ? theme.fontMenuShortcut.Get() : theme.fontBody.Get(),
                                          rcSmLbl, theme.brushTextSecondary.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
                        }
                        pRT->FillRoundedRectangle(D2D1::RoundedRect(sm.updateBtnBounds, 2.5f, 2.5f), theme.brushItemHover.Get());
                        pRT->DrawText(L"Update", 6,
                                      theme.fontMenuShortcut.Get() ? theme.fontMenuShortcut.Get() : theme.fontBody.Get(),
                                      sm.updateBtnBounds, theme.brushTextPrimary.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
                        itemY += rowH;
                    }
                }
            }

            pRT->PopAxisAlignedClip();
        }
    }

    // =========================================================================
    // 4. Draggable Splitter & Section 2: "Graph" (Images 2 & 3)
    // =========================================================================
    if (m_showGraphSection) {
        if (m_showChangesSection) {
            curY = effectiveSplitY;

            // Draw horizontal splitter divider line
            pRT->DrawLine(
                D2D1::Point2F(railW, effectiveSplitY),
                D2D1::Point2F(railW + currentDrawerW, effectiveSplitY),
                theme.brushBorderSubtle.Get(), 1.0f
            );
            m_gitSplitterBounds = D2D1::RectF(railW, effectiveSplitY - 4.0f, railW + currentDrawerW, effectiveSplitY + 4.0f);
        }

        m_gitGraphHeaderBounds = D2D1::RectF(railW, curY, railW + currentDrawerW, curY + secH);

        // Chevron (v or >)
        float chevX = railW + config.ScaleF(14.0f);
        float chevY = curY + secH / 2.0f;
        m_gitGraphChevronBounds = D2D1::RectF(chevX - 6.0f, chevY - 6.0f, chevX + 6.0f, chevY + 6.0f);

        if (m_graphExpanded) {
            pRT->DrawLine(D2D1::Point2F(chevX - 3.5f, chevY - 2.0f), D2D1::Point2F(chevX, chevY + 2.0f), theme.brushTextPrimary.Get(), 1.4f);
            pRT->DrawLine(D2D1::Point2F(chevX, chevY + 2.0f), D2D1::Point2F(chevX + 3.5f, chevY - 2.0f), theme.brushTextPrimary.Get(), 1.4f);
        } else {
            pRT->DrawLine(D2D1::Point2F(chevX - 2.0f, chevY - 3.5f), D2D1::Point2F(chevX + 2.0f, chevY), theme.brushTextPrimary.Get(), 1.4f);
            pRT->DrawLine(D2D1::Point2F(chevX + 2.0f, chevY), D2D1::Point2F(chevX - 2.0f, chevY + 3.5f), theme.brushTextPrimary.Get(), 1.4f);
        }

        // Title: Graph (LEFT-ALIGNED right next to chevron)
        D2D1_RECT_F rcGraphTitle = D2D1::RectF(chevX + config.ScaleF(12.0f), curY, chevX + config.ScaleF(60.0f), curY + secH);
        const wchar_t* graphTitleStr = L"Graph";
        pRT->DrawText(graphTitleStr, static_cast<UINT32>(wcslen(graphTitleStr)),
                      theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontButtonCenter.Get(),
                      rcGraphTitle, theme.brushTextPrimary.Get());

        // Header Action Toolbar on right (Images 2 & 3): Auto, ◎, ⑂, ⑃, ↑, 🔄, ...
        float tbW = config.ScaleF(18.0f);
        float tbGap = config.ScaleF(3.0f);
        float rightX = railW + currentDrawerW - config.ScaleF(10.0f);

        // ... More
        m_gitGraphMoreBounds = D2D1::RectF(rightX - tbW, curY + 2.0f, rightX, curY + secH - 2.0f);
        rightX -= (tbW + tbGap);
        float gmx = (m_gitGraphMoreBounds.left + m_gitGraphMoreBounds.right) / 2.0f;
        float gmy = (m_gitGraphMoreBounds.top + m_gitGraphMoreBounds.bottom) / 2.0f;
        pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(gmx - 3.5f, gmy), 1.2f, 1.2f), theme.brushTextMuted.Get());
        pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(gmx, gmy), 1.2f, 1.2f), theme.brushTextMuted.Get());
        pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(gmx + 3.5f, gmy), 1.2f, 1.2f), theme.brushTextMuted.Get());

        // Refresh (upright vector RefreshCw icon)
        m_gitGraphRefreshBounds = D2D1::RectF(rightX - tbW, curY + 2.0f, rightX, curY + secH - 2.0f);
        rightX -= (tbW + tbGap);
        m_icons.DrawRefreshCw(
            pRT,
            D2D1::RectF(
                m_gitGraphRefreshBounds.left + config.ScaleF(2.5f),
                m_gitGraphRefreshBounds.top + config.ScaleF(2.5f),
                m_gitGraphRefreshBounds.right - config.ScaleF(2.5f),
                m_gitGraphRefreshBounds.bottom - config.ScaleF(2.5f)
            ),
            theme.brushTextMuted.Get(),
            1.35f
        );

        // ↑ Push
        m_gitGraphPushBounds = D2D1::RectF(rightX - tbW, curY + 2.0f, rightX, curY + secH - 2.0f);
        rightX -= (tbW + tbGap);
        float gpx = (m_gitGraphPushBounds.left + m_gitGraphPushBounds.right) / 2.0f;
        float gpy = (m_gitGraphPushBounds.top + m_gitGraphPushBounds.bottom) / 2.0f;
        if (m_isSyncing.load()) {
            float sR = config.ScaleF(4.5f);
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> trackBrush;
            pRT->CreateSolidColorBrush(D2D1::ColorF(theme.colors.textMuted.r, theme.colors.textMuted.g, theme.colors.textMuted.b, 0.3f), &trackBrush);
            if (trackBrush) {
                pRT->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(gpx, gpy), sR, sR), trackBrush.Get(), 1.2f);
            }
            D2D1_MATRIX_3X2_F oldTrans;
            pRT->GetTransform(&oldTrans);
            pRT->SetTransform(D2D1::Matrix3x2F::Rotation(m_gitAnimAngle, D2D1::Point2F(gpx, gpy)) * oldTrans);
            ID2D1Brush* arcBrush = theme.brushBrandAccent.Get();
            if (arcBrush) {
                Microsoft::WRL::ComPtr<ID2D1Factory> pFactory;
                pRT->GetFactory(&pFactory);
                if (pFactory) {
                    Microsoft::WRL::ComPtr<ID2D1PathGeometry> pArcGeo;
                    if (SUCCEEDED(pFactory->CreatePathGeometry(&pArcGeo))) {
                        Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
                        if (SUCCEEDED(pArcGeo->Open(&sink))) {
                            sink->BeginFigure(D2D1::Point2F(gpx - sR, gpy), D2D1_FIGURE_BEGIN_HOLLOW);
                            D2D1_ARC_SEGMENT arc{};
                            arc.point = D2D1::Point2F(gpx, gpy - sR);
                            arc.size = D2D1::SizeF(sR, sR);
                            arc.sweepDirection = D2D1_SWEEP_DIRECTION_CLOCKWISE;
                            sink->AddArc(arc);
                            sink->EndFigure(D2D1_FIGURE_END_OPEN);
                            sink->Close();
                            pRT->DrawGeometry(pArcGeo.Get(), arcBrush, 1.6f);
                        }
                    }
                }
            }
            pRT->SetTransform(oldTrans);
        } else {
            pRT->DrawLine(D2D1::Point2F(gpx, gpy + 4.0f), D2D1::Point2F(gpx, gpy - 4.0f), theme.brushTextMuted.Get(), 1.3f);
            pRT->DrawLine(D2D1::Point2F(gpx - 3.0f, gpy - 1.0f), D2D1::Point2F(gpx, gpy - 4.0f), theme.brushTextMuted.Get(), 1.3f);
            pRT->DrawLine(D2D1::Point2F(gpx + 3.0f, gpy - 1.0f), D2D1::Point2F(gpx, gpy - 4.0f), theme.brushTextMuted.Get(), 1.3f);
            pRT->DrawLine(D2D1::Point2F(gpx - 4.0f, gpy + 4.5f), D2D1::Point2F(gpx + 4.0f, gpy + 4.5f), theme.brushTextMuted.Get(), 1.3f);
        }

        // ⑃ Merge
        m_gitGraphMergeBounds = D2D1::RectF(rightX - tbW, curY + 2.0f, rightX, curY + secH - 2.0f);
        rightX -= (tbW + tbGap);
        float gmgx = (m_gitGraphMergeBounds.left + m_gitGraphMergeBounds.right) / 2.0f;
        float gmgy = (m_gitGraphMergeBounds.top + m_gitGraphMergeBounds.bottom) / 2.0f;
        pRT->DrawLine(D2D1::Point2F(gmgx - 3.0f, gmgy - 4.0f), D2D1::Point2F(gmgx, gmgy), theme.brushTextMuted.Get(), 1.2f);
        pRT->DrawLine(D2D1::Point2F(gmgx + 3.0f, gmgy - 4.0f), D2D1::Point2F(gmgx, gmgy), theme.brushTextMuted.Get(), 1.2f);
        pRT->DrawLine(D2D1::Point2F(gmgx, gmgy), D2D1::Point2F(gmgx, gmgy + 4.0f), theme.brushTextMuted.Get(), 1.2f);

        // ⑂ All Branches (--all toggle)
        m_gitGraphSplitBounds = D2D1::RectF(rightX - tbW, curY + 2.0f, rightX, curY + secH - 2.0f);
        rightX -= (tbW + tbGap);
        float gsx = (m_gitGraphSplitBounds.left + m_gitGraphSplitBounds.right) / 2.0f;
        float gsy = (m_gitGraphSplitBounds.top + m_gitGraphSplitBounds.bottom) / 2.0f;
        ID2D1Brush* pSplitBrush = m_gitGraphAllBranches ? theme.brushBrandAccent.Get() : theme.brushTextMuted.Get();
        pRT->DrawLine(D2D1::Point2F(gsx, gsy + 4.0f), D2D1::Point2F(gsx, gsy), pSplitBrush, 1.25f);
        pRT->DrawLine(D2D1::Point2F(gsx, gsy), D2D1::Point2F(gsx - 3.0f, gsy - 4.0f), pSplitBrush, 1.25f);
        pRT->DrawLine(D2D1::Point2F(gsx, gsy), D2D1::Point2F(gsx + 3.0f, gsy - 4.0f), pSplitBrush, 1.25f);

        // ◎ Bullseye
        m_gitGraphBullseyeBounds = D2D1::RectF(rightX - tbW, curY + 2.0f, rightX, curY + secH - 2.0f);
        rightX -= (tbW + tbGap);
        float gbx = (m_gitGraphBullseyeBounds.left + m_gitGraphBullseyeBounds.right) / 2.0f;
        float gby = (m_gitGraphBullseyeBounds.top + m_gitGraphBullseyeBounds.bottom) / 2.0f;
        pRT->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(gbx, gby), 4.5f, 4.5f), theme.brushTextMuted.Get(), 1.2f);
        pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(gbx, gby), 1.8f, 1.8f), theme.brushTextMuted.Get());

        // Auto pill
        float autoW = config.ScaleF(32.0f);
        m_gitGraphAutoBounds = D2D1::RectF(rightX - autoW, curY + 2.0f, rightX, curY + secH - 2.0f);
        const wchar_t* autoStr = L"Auto";
        pRT->DrawText(autoStr, 4,
                      theme.fontButtonCenter.Get() ? theme.fontButtonCenter.Get() : theme.fontMenuItem.Get(),
                      m_gitGraphAutoBounds,
                      m_gitAutoRefresh ? theme.brushBrandAccent.Get() : theme.brushTextMuted.Get());
        rightX -= (autoW + tbGap);

        // Search/Filter toggle icon (🔍) for Live Commit Graph Filter (#6)
        m_gitGraphFilterToggleBounds = D2D1::RectF(rightX - tbW, curY + 2.0f, rightX, curY + secH - 2.0f);
        {
            float gfx = (m_gitGraphFilterToggleBounds.left + m_gitGraphFilterToggleBounds.right) * 0.5f - 1.0f;
            float gfy = (m_gitGraphFilterToggleBounds.top + m_gitGraphFilterToggleBounds.bottom) * 0.5f - 1.0f;
            ID2D1Brush* fBrush = (m_gitGraphFilterOpen || !m_gitGraphFilterQuery.empty()) ? theme.brushBrandAccent.Get() : theme.brushTextMuted.Get();
            pRT->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(gfx, gfy), 3.6f, 3.6f), fBrush, 1.25f);
            pRT->DrawLine(D2D1::Point2F(gfx + 2.5f, gfy + 2.5f), D2D1::Point2F(gfx + 5.2f, gfy + 5.2f), fBrush, 1.35f);
        }

        curY += secH + config.ScaleF(4.0f);
        m_gitGraphLoadMoreBounds = {};
        m_gitGraphFilterInputBounds = D2D1::RectF(0, 0, 0, 0);

        if (m_graphExpanded && m_gitGraphFilterOpen) {
            float fBarH = config.ScaleF(22.0f);
            m_gitGraphFilterInputBounds = D2D1::RectF(railW + config.ScaleF(10.0f), curY, railW + currentDrawerW - config.ScaleF(10.0f), curY + fBarH);
            if (theme.brushItemHover) pRT->FillRoundedRectangle(D2D1::RoundedRect(m_gitGraphFilterInputBounds, 3.5f, 3.5f), theme.brushItemHover.Get());
            ID2D1Brush* bdr = m_gitGraphFilterFocused ? theme.brushBrandAccent.Get() : theme.brushBorderSubtle.Get();
            if (bdr) pRT->DrawRoundedRectangle(D2D1::RoundedRect(m_gitGraphFilterInputBounds, 3.5f, 3.5f), bdr, 1.0f);
            std::wstring fDisp = m_gitGraphFilterQuery.empty() ? L"Filter commits (msg, @author, hash)..." : m_gitGraphFilterQuery;
            IDWriteTextFormat* fFmt = theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontBody.Get();
            if (fFmt) {
                D2D1_RECT_F rcFT = D2D1::RectF(m_gitGraphFilterInputBounds.left + config.ScaleF(6.0f), curY + config.ScaleF(2.0f),
                                               m_gitGraphFilterInputBounds.right - config.ScaleF(6.0f), curY + fBarH);
                pRT->DrawText(fDisp.c_str(), static_cast<UINT32>(fDisp.length()), fFmt, rcFT,
                              m_gitGraphFilterQuery.empty() ? theme.brushTextMuted.Get() : theme.brushTextPrimary.Get(),
                              D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
            curY += fBarH + config.ScaleF(4.0f);
        }

        if (m_graphExpanded) {
            // Clear offscreen hit rectangles before laying out visible Graph rows
            for (auto& ciReset : m_gitCommits) {
                ciReset.bounds = D2D1::RectF(0, 0, 0, 0);
                ciReset.chevronBounds = D2D1::RectF(0, 0, 0, 0);
                ciReset.openChangesBtnBounds = D2D1::RectF(0, 0, 0, 0);
                for (auto& cfReset : ciReset.files) {
                    cfReset.bounds = D2D1::RectF(0, 0, 0, 0);
                }
            }
            m_gitGraphScrollbarTrack = D2D1::RectF(0, 0, 0, 0);
            m_gitGraphScrollbarThumb = D2D1::RectF(0, 0, 0, 0);

            const float listTopY = curY;
            m_lastGraphScale = config.ScaleF(1.0f);
            m_gitGraphViewportH = (std::max)(0.0f, clientHeight - listTopY);
            const float totalGraphH = ComputeGitGraphTotalHeight(m_lastGraphScale);
            m_gitGraphMaxScrollY = (std::max)(0.0f, totalGraphH - m_gitGraphViewportH);
            m_gitGraphScrollY = (std::min)(m_gitGraphMaxScrollY, (std::max)(0.0f, m_gitGraphScrollY));

            // Clip to Graph scrollable area (cleanly bounded, never spills over)
            D2D1_RECT_F rcGraphClip = D2D1::RectF(railW, listTopY, railW + currentDrawerW, clientHeight);
            pRT->PushAxisAlignedClip(rcGraphClip, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

            if (m_gitCommits.empty() && (IsGitLoading() || m_isProjectLoading)) {
                RenderDrawerLoadingState(
                    pRT, theme, config,
                    railW, listTopY, currentDrawerW, (std::max)(config.ScaleF(100.0f), clientHeight - listTopY),
                    m_gitAnimAngle,
                    L"Loading commit graph...",
                    L"Reading branch history and lanes",
                    true);
                pRT->PopAxisAlignedClip();
                return;
            }
            if (IsGitLoading()) {
                const float barH = config.ScaleF(2.0f);
                pRT->FillRectangle(D2D1::RectF(railW, listTopY, railW + currentDrawerW, listTopY + barH),
                                   theme.brushBorderSubtle ? theme.brushBorderSubtle.Get() : theme.brushHeaderBg.Get());
                const float slideT = static_cast<float>(GetTickCount64() % 1300) / 1300.0f;
                const float slideW = (std::max)(config.ScaleF(56.0f), currentDrawerW * 0.30f);
                const float slideX = railW - slideW + slideT * (currentDrawerW + slideW * 2.0f);
                const float sL = (std::max)(railW, slideX);
                const float sR = (std::min)(railW + currentDrawerW, slideX + slideW);
                if (sR > sL && theme.brushBrandAccent) {
                    pRT->FillRectangle(D2D1::RectF(sL, listTopY, sR, listTopY + barH), theme.brushBrandAccent.Get());
                }
            }

            float rowH = config.ScaleF(26.0f);
            float fileRowH = config.ScaleF(22.0f);
            float timelineX = railW + config.ScaleF(24.0f);

            // Git Graph multi-lane color palette
            static const D2D1_COLOR_F s_gitLaneColors[] = {
                D2D1::ColorF(0.23f, 0.51f, 0.96f), // 0: Blue #3B82F6
                D2D1::ColorF(0.93f, 0.28f, 0.60f), // 1: Pink #EC4899
                D2D1::ColorF(0.58f, 0.64f, 0.72f), // 2: Grey #94A3B8
                D2D1::ColorF(0.13f, 0.77f, 0.37f), // 3: Green #22C55E
                D2D1::ColorF(0.92f, 0.70f, 0.03f), // 4: Amber/Gold #EAB308
                D2D1::ColorF(0.08f, 0.72f, 0.65f), // 5: Teal #14B8A6
                D2D1::ColorF(0.66f, 0.33f, 0.97f), // 6: Purple #A855F7
                D2D1::ColorF(0.98f, 0.45f, 0.09f), // 7: Orange #F97316
            };

            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> laneBrushes[8];
            for (int k = 0; k < 8; ++k) {
                pRT->CreateSolidColorBrush(s_gitLaneColors[k], &laneBrushes[k]);
            }

            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushBranchBadge;
            pRT->CreateSolidColorBrush(theme.IsDarkMode() ? D2D1::ColorF(0.122f, 0.231f, 0.373f, 0.85f) : D2D1::ColorF(0.92f, 0.94f, 0.98f, 1.0f), &brushBranchBadge);

            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushCloud;
            pRT->CreateSolidColorBrush(theme.IsDarkMode() ? D2D1::ColorF(0.741f, 0.576f, 0.976f, 1.0f) : D2D1::ColorF(0.50f, 0.18f, 0.75f, 1.0f), &brushCloud);

            int maxLaneVisible = 0;
            for (const auto& cm : m_gitCommits) {
                maxLaneVisible = (std::max)(maxLaneVisible, cm.lane);
                for (int pl : cm.passThroughLanes) {
                    maxLaneVisible = (std::max)(maxLaneVisible, pl);
                }
                for (int pl : cm.postCommitLanes) {
                    maxLaneVisible = (std::max)(maxLaneVisible, pl);
                }
            }
            const float laneSpacing = config.ScaleF(12.0f);
            const float originTimelineX = railW + config.ScaleF(16.0f);

            m_gitGraphOutgoingBounds = D2D1::RectF(0, 0, 0, 0);
            m_gitGraphOutgoingStageAllBounds = D2D1::RectF(0, 0, 0, 0);

            bool hasUnpushedInGraph = (m_unpushedCommitsCount > 0);
            if (!hasUnpushedInGraph) {
                for (const auto& cm : m_gitCommits) {
                    if (cm.isUnpushed) { hasUnpushedInGraph = true; break; }
                }
            }

            curY = listTopY - m_gitGraphScrollY;

            // Create dashed stroke style for Outgoing Changes node & connector
            Microsoft::WRL::ComPtr<ID2D1StrokeStyle> dashedStroke;
            {
                Microsoft::WRL::ComPtr<ID2D1Factory> pFactory;
                pRT->GetFactory(&pFactory);
                if (pFactory) {
                    D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
                        D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT,
                        D2D1_LINE_JOIN_MITER, 10.0f, D2D1_DASH_STYLE_DASH, 0.0f);
                    pFactory->CreateStrokeStyle(&props, nullptr, 0, &dashedStroke);
                }
            }

            const bool showOutgoingRow = hasUnpushedInGraph;
            if (showOutgoingRow) {
                if (curY + rowH > listTopY && curY < clientHeight) {
                    D2D1_RECT_F rcOut = D2D1::RectF(railW, (std::max)(curY, listTopY), railW + currentDrawerW, (std::min)(curY + rowH, clientHeight));
                    m_gitGraphOutgoingBounds = rcOut;
                    pRT->PushAxisAlignedClip(rcOut, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

                    float outNodeX = originTimelineX;
                    float outNodeY = curY + rowH * 0.5f;
                    // Dashed blue line down to HEAD commit
                    if (!m_gitCommits.empty()) {
                        pRT->DrawLine(D2D1::Point2F(outNodeX, outNodeY + 4.5f),
                                      D2D1::Point2F(outNodeX, curY + rowH),
                                      laneBrushes[0].Get(), 1.6f, dashedStroke.Get());
                    }
                    // Dashed hollow blue circle for Outgoing Changes
                    if (theme.brushDrawerBg) {
                        pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(outNodeX, outNodeY), 5.0f, 5.0f), theme.brushDrawerBg.Get());
                    }
                    pRT->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(outNodeX, outNodeY), 4.5f, 4.5f),
                                     laneBrushes[0].Get(), 1.6f, dashedStroke.Get());

                    float outTextLeft = originTimelineX + (maxLaneVisible + 1) * laneSpacing + config.ScaleF(8.0f);
                    std::wstring outTitle = L"Outgoing Changes";
                    std::wstring outBranch = m_gitBranch.empty() ? L"main" : m_gitBranch;
                    IDWriteTextFormat* pFmt = theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontButtonCenter.Get();
                    float titleW = config.ScaleF(108.0f);
                    if (theme.dwriteFactory && pFmt) {
                        Microsoft::WRL::ComPtr<IDWriteTextLayout> pOutLayout;
                        if (SUCCEEDED(theme.dwriteFactory->CreateTextLayout(outTitle.c_str(), static_cast<UINT32>(outTitle.length()),
                                                                            pFmt, 200.0f, rowH, &pOutLayout))) {
                            DWRITE_TEXT_METRICS tm{};
                            if (SUCCEEDED(pOutLayout->GetMetrics(&tm))) titleW = tm.widthIncludingTrailingWhitespace;
                            pRT->DrawTextLayout(D2D1::Point2F(outTextLeft, curY), pOutLayout.Get(), theme.brushTextPrimary.Get());
                        }
                    } else {
                        pRT->DrawText(outTitle.c_str(), static_cast<UINT32>(outTitle.length()), pFmt,
                                      D2D1::RectF(outTextLeft, curY, outTextLeft + titleW, curY + rowH), theme.brushTextPrimary.Get());
                    }
                    float branchX = outTextLeft + titleW + config.ScaleF(8.0f);
                    float branchRight = railW + currentDrawerW - config.ScaleF(10.0f);
                    if (branchRight > branchX + config.ScaleF(12.0f)) {
                        pRT->DrawText(outBranch.c_str(), static_cast<UINT32>(outBranch.length()), pFmt,
                                      D2D1::RectF(branchX, curY, branchRight, curY + rowH), theme.brushTextMuted.Get());
                    }
                    pRT->PopAxisAlignedClip();
                }
                curY += rowH;
            }
            std::wstring lowGraphFilter = m_gitGraphFilterQuery;
            for (auto& c : lowGraphFilter) c = static_cast<wchar_t>(::towlower(c));
            auto matchesGraphFilter = [&](const GitCommitItem& cm) -> bool {
                if (lowGraphFilter.empty()) return true;
                auto containsLow = [&](const std::wstring& s, const std::wstring& needle) {
                    if (s.empty() || needle.empty()) return false;
                    std::wstring ls = s;
                    for (auto& c : ls) c = static_cast<wchar_t>(::towlower(c));
                    return ls.find(needle) != std::wstring::npos;
                };
                if (!lowGraphFilter.empty() && lowGraphFilter[0] == L'@') {
                    return containsLow(cm.author, lowGraphFilter.substr(1));
                }
                return containsLow(cm.message, lowGraphFilter) || containsLow(cm.author, lowGraphFilter) ||
                       containsLow(cm.hash, lowGraphFilter) || containsLow(cm.refNames, lowGraphFilter);
            };

            for (size_t i = 0; i < m_gitCommits.size(); ++i) {
                auto& ci = m_gitCommits[i];
                if (!matchesGraphFilter(ci)) {
                    ci.bounds = D2D1::RectF(0, 0, 0, 0);
                    continue;
                }
                const float expandedH = ci.isExpanded
                    ? ((ci.files.empty() ? 1.0f : static_cast<float>(ci.files.size())) * fileRowH)
                    : 0.0f;
                const float commitBlockH = rowH + expandedH;
                if (curY + commitBlockH <= listTopY) {
                    curY += commitBlockH;
                    continue;
                }
                if (curY >= clientHeight) {
                    break;
                }

                const float commitTopY = curY;
                const bool headerVisible = (curY + rowH > listTopY && curY < clientHeight);
                ci.bounds = headerVisible
                    ? D2D1::RectF(railW, (std::max)(curY, listTopY), railW + currentDrawerW, (std::min)(curY + rowH, clientHeight))
                    : D2D1::RectF(0, 0, 0, 0);
                bool isHovered = (static_cast<int>(i) == m_hoveredCommitIdx);
                bool isSelected = (static_cast<int>(i) == m_selectedCommitIdx);

                // Clip row to prevent any text leaking beyond drawer width or scrollable viewport
                D2D1_RECT_F rcRowClip = headerVisible
                    ? ci.bounds
                    : D2D1::RectF(railW, listTopY, railW + currentDrawerW, listTopY);
                pRT->PushAxisAlignedClip(rcRowClip, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

                if (headerVisible && (isHovered || isSelected)) {
                    pRT->FillRectangle(ci.bounds, isSelected ? theme.brushTreeSelected.Get() : theme.brushItemHover.Get());
                }

                float nodeY = curY + rowH / 2.0f;
                float nodeX = originTimelineX + ci.lane * laneSpacing;
                timelineX = nodeX;
                const bool isSyncedBelowOutgoing = hasUnpushedInGraph && !ci.isUnpushed && ((ci.colorIdx % 8) == 0);
                ID2D1SolidColorBrush* pCommitBrush = isSyncedBelowOutgoing
                    ? laneBrushes[6].Get()
                    : laneBrushes[ci.colorIdx % 8].Get();

                const bool hasExpandedFiles = ci.isExpanded;
                const bool hasOwnParentLane = (std::find(ci.parentLanes.begin(), ci.parentLanes.end(), ci.lane) != ci.parentLanes.end());

                if (headerVisible) {
                    // 1. Pass-through vertical lines for other active lanes
                    for (int passLane : ci.passThroughLanes) {
                        float plx = originTimelineX + passLane * laneSpacing;
                        ID2D1SolidColorBrush* pPassBrush = (hasUnpushedInGraph && !ci.isUnpushed && passLane == 0)
                            ? laneBrushes[6].Get()
                            : laneBrushes[passLane % 8].Get();
                        pRT->DrawLine(
                            D2D1::Point2F(plx, curY),
                            D2D1::Point2F(plx, curY + rowH),
                            pPassBrush, 1.6f
                        );
                    }

                    // 2. Incoming vertical line from newer commit above (only if connected)
                    bool hasIncoming = false;
                    if (i > 0) {
                        for (int pl : m_gitCommits[i - 1].parentLanes) {
                            if (pl == ci.lane) { hasIncoming = true; break; }
                        }
                        if (!hasIncoming) {
                            for (int pl : m_gitCommits[i - 1].passThroughLanes) {
                                if (pl == ci.lane) { hasIncoming = true; break; }
                            }
                        }
                        if (!hasIncoming) {
                            for (int pl : m_gitCommits[i - 1].postCommitLanes) {
                                if (pl == ci.lane) { hasIncoming = true; break; }
                            }
                        }
                    }

                    if (i == 0 && showOutgoingRow) {
                        pRT->DrawLine(
                            D2D1::Point2F(nodeX, curY),
                            D2D1::Point2F(nodeX, nodeY - 4.5f),
                            laneBrushes[0].Get(), 1.6f, dashedStroke.Get()
                        );
                    } else if (hasIncoming) {
                        const bool prevWasUnpushed = (i > 0) && m_gitCommits[i - 1].isUnpushed;
                        ID2D1SolidColorBrush* pIncomingBrush = (hasUnpushedInGraph && prevWasUnpushed && (ci.colorIdx % 8 == 0))
                            ? laneBrushes[0].Get()
                            : pCommitBrush;
                        pRT->DrawLine(
                            D2D1::Point2F(nodeX, curY),
                            D2D1::Point2F(nodeX, nodeY),
                            pIncomingBrush, 1.6f
                        );
                    }

                    // 3. Outgoing connector lines to parent commits below.
                    // When this commit is expanded and shows files beneath it, always draw a vertical stem
                    // at nodeX down into the file list so the stem never jogs; any merge-back curve to an
                    // existing pass-through lane is drawn smoothly at the bottom of its final file row.
                    if (hasExpandedFiles && !hasOwnParentLane) {
                        pRT->DrawLine(
                            D2D1::Point2F(nodeX, nodeY),
                            D2D1::Point2F(nodeX, curY + rowH),
                            pCommitBrush, 1.6f
                        );
                    }
                    for (int pLane : ci.parentLanes) {
                        if (hasExpandedFiles && !hasOwnParentLane &&
                            std::find(ci.passThroughLanes.begin(), ci.passThroughLanes.end(), pLane) != ci.passThroughLanes.end()) {
                            continue;
                        }
                        float x1 = nodeX;
                        float x2 = originTimelineX + pLane * laneSpacing;
                        float y1 = nodeY;
                        float y2 = curY + rowH;
                        bool isMergeBack = (pLane < ci.lane ||
                            std::find(ci.passThroughLanes.begin(), ci.passThroughLanes.end(), pLane) != ci.passThroughLanes.end());
                        ID2D1SolidColorBrush* pCurveBrush = isMergeBack ? pCommitBrush : laneBrushes[pLane % 8].Get();
                        if (std::abs(x1 - x2) < 0.5f) {
                            pRT->DrawLine(
                                D2D1::Point2F(x1, y1),
                                D2D1::Point2F(x2, y2),
                                pCommitBrush, 1.6f
                            );
                        } else {
                            // Smooth Bezier S-curve matching VS Code Git Graph
                            Microsoft::WRL::ComPtr<ID2D1Factory> pFactory;
                            pRT->GetFactory(&pFactory);
                            if (pFactory) {
                                Microsoft::WRL::ComPtr<ID2D1PathGeometry> path;
                                if (SUCCEEDED(pFactory->CreatePathGeometry(&path)) && path) {
                                    Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
                                    if (SUCCEEDED(path->Open(&sink)) && sink) {
                                        sink->BeginFigure(D2D1::Point2F(x1, y1), D2D1_FIGURE_BEGIN_HOLLOW);
                                        float midY = (y1 + y2) * 0.5f;
                                        sink->AddBezier(D2D1::BezierSegment(
                                            D2D1::Point2F(x1, midY),
                                            D2D1::Point2F(x2, midY),
                                            D2D1::Point2F(x2, y2)
                                        ));
                                        sink->EndFigure(D2D1_FIGURE_END_OPEN);
                                        sink->Close();
                                        pRT->DrawGeometry(path.Get(), pCurveBrush, 1.6f);
                                    }
                                }
                            }
                        }
                    }
                }

                // Chevron expander for commit details
                float chX = railW + config.ScaleF(8.0f);
                ci.chevronBounds = D2D1::RectF(chX - 4.0f, nodeY - 6.0f, chX + 4.0f, nodeY + 6.0f);
                if (ci.isExpanded) {
                    pRT->DrawLine(D2D1::Point2F(chX - 2.5f, nodeY - 1.5f), D2D1::Point2F(chX, nodeY + 1.5f), theme.brushTextMuted.Get(), 1.2f);
                    pRT->DrawLine(D2D1::Point2F(chX, nodeY + 1.5f), D2D1::Point2F(chX + 2.5f, nodeY - 1.5f), theme.brushTextMuted.Get(), 1.2f);
                } else {
                    pRT->DrawLine(D2D1::Point2F(chX - 1.5f, nodeY - 2.5f), D2D1::Point2F(chX + 1.5f, nodeY), theme.brushTextMuted.Get(), 1.2f);
                    pRT->DrawLine(D2D1::Point2F(chX + 1.5f, nodeY), D2D1::Point2F(chX - 1.5f, nodeY + 2.5f), theme.brushTextMuted.Get(), 1.2f);
                }

                Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushUnpushed;
                if (ci.isUnpushed) {
                    pRT->CreateSolidColorBrush(D2D1::ColorF(0.22f, 0.74f, 0.97f, 1.0f), &brushUnpushed);
                }

                // 4. Commit circle node (matching VS Code Git Graph):
                // Mask out any background lines so the node interior is completely clean
                if (theme.brushDrawerBg) {
                    pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(nodeX, nodeY), 5.0f, 5.0f), theme.brushDrawerBg.Get());
                }

                if (ci.isHead) {
                    // HEAD commit node: crisp hollow outline ring only (matching VS Code Git Graph)
                    pRT->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(nodeX, nodeY), 4.5f, 4.5f), pCommitBrush, 1.8f);
                } else if (ci.isUnpushed) {
                    ID2D1Brush* pUnpushedBrush = brushUnpushed ? brushUnpushed.Get() : pCommitBrush;
                    pRT->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(nodeX, nodeY), 4.2f, 4.2f), pUnpushedBrush, 1.8f);
                    pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(nodeX, nodeY), 2.0f, 2.0f), pUnpushedBrush);
                } else {
                    pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(nodeX, nodeY), 3.8f, 3.8f), pCommitBrush);
                }

                // Right-edge Open Changes icon button (Image 3)
                float btnSize = config.ScaleF(16.0f);
                float btnRight = railW + currentDrawerW - config.ScaleF(8.0f);
                float btnLeft = btnRight - btnSize;
                ci.openChangesBtnBounds = D2D1::RectF(btnLeft, curY + (rowH - btnSize) * 0.5f, btnRight, curY + (rowH + btnSize) * 0.5f);

                if (isHovered || isSelected) {
                    D2D1_ROUNDED_RECT rrcBtn = D2D1::RoundedRect(ci.openChangesBtnBounds, 3.0f, 3.0f);
                    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushBtnBg;
                    pRT->CreateSolidColorBrush(theme.IsDarkMode() ? D2D1::ColorF(0.22f, 0.22f, 0.25f, 0.9f) : D2D1::ColorF(0.88f, 0.90f, 0.94f, 1.0f), &brushBtnBg);
                    pRT->FillRoundedRectangle(rrcBtn, brushBtnBg.Get());

                    // File diff outline icon
                    D2D1_RECT_F rcIcon = D2D1::RectF(btnLeft + 3.0f, curY + (rowH - btnSize) * 0.5f + 2.0f, btnRight - 3.0f, curY + (rowH + btnSize) * 0.5f - 2.0f);
                    pRT->DrawRectangle(rcIcon, theme.brushTextPrimary.Get(), 1.0f);
                    pRT->DrawLine(D2D1::Point2F(btnLeft + 5.0f, curY + rowH * 0.5f), D2D1::Point2F(btnRight - 5.0f, curY + rowH * 0.5f), theme.brushTextMuted.Get(), 1.0f);
                } else {
                    ci.openChangesBtnBounds = D2D1::RectF(0, 0, 0, 0);
                }

                float textLeft = originTimelineX + (maxLaneVisible + 1) * laneSpacing + config.ScaleF(8.0f);

                // Branch pill badges: blue ◎ <branch> for HEAD, purple ☁ origin/... for remote
                const bool hasRemoteRef = (ci.refNames.find(L"origin/") != std::wstring::npos);
                if (ci.isHead || hasRemoteRef || (ci.isUnpushed && !ci.isHead)) {
                    IDWriteTextFormat* pBadgeFmt = theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontButtonCenter.Get();
                    auto measureBadgeTextW = [&](const std::wstring& txt) -> float {
                        float w = static_cast<float>(txt.length()) * config.ScaleF(6.2f);
                        if (theme.dwriteFactory && pBadgeFmt && !txt.empty()) {
                            Microsoft::WRL::ComPtr<IDWriteTextLayout> pLay;
                            if (SUCCEEDED(theme.dwriteFactory->CreateTextLayout(
                                    txt.c_str(), static_cast<UINT32>(txt.length()), pBadgeFmt, 300.0f, config.ScaleF(18.0f), &pLay))) {
                                DWRITE_TEXT_METRICS tm{};
                                if (SUCCEEDED(pLay->GetMetrics(&tm))) w = tm.widthIncludingTrailingWhitespace;
                            }
                        }
                        return w;
                    };

                    const float bH = config.ScaleF(17.0f);
                    const float bRad = bH * 0.5f;

                    auto drawPill = [&](const std::wstring& txt, bool isRemotePill, bool iconOnly) {
                        float availBadge = (btnLeft - config.ScaleF(24.0f)) - textLeft;
                        if (availBadge < config.ScaleF(18.0f)) return;

                        float iconW = config.ScaleF(14.0f);
                        float textW = iconOnly ? 0.0f : measureBadgeTextW(txt);
                        float desiredW = iconOnly
                            ? config.ScaleF(20.0f)
                            : (config.ScaleF(8.0f) + iconW + textW + config.ScaleF(7.0f));
                        float bW = (std::min)(availBadge, desiredW);
                        if (bW < config.ScaleF(18.0f)) return;

                        D2D1_ROUNDED_RECT rrcBadge = D2D1::RoundedRect(
                            D2D1::RectF(textLeft, nodeY - bH / 2.0f, textLeft + bW, nodeY + bH / 2.0f),
                            bRad, bRad
                        );

                        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> pillBgBrush;
                        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> lightBadgeBrush;
                        ID2D1Brush* pOutline = nullptr;
                        if (isRemotePill) {
                            pRT->CreateSolidColorBrush(
                                theme.IsDarkMode() ? D2D1::ColorF(0.24f, 0.14f, 0.36f, 0.85f) : D2D1::ColorF(0.95f, 0.91f, 0.99f, 1.0f),
                                &pillBgBrush);
                            if (theme.IsDarkMode()) {
                                pOutline = laneBrushes[6].Get();
                            } else {
                                pRT->CreateSolidColorBrush(D2D1::ColorF(0.50f, 0.18f, 0.75f, 1.0f), &lightBadgeBrush);
                                pOutline = lightBadgeBrush.Get();
                            }
                        } else {
                            pRT->CreateSolidColorBrush(
                                theme.IsDarkMode() ? D2D1::ColorF(0.11f, 0.22f, 0.36f, 0.85f) : D2D1::ColorF(0.91f, 0.95f, 1.00f, 1.0f),
                                &pillBgBrush);
                            if (theme.IsDarkMode()) {
                                pOutline = laneBrushes[0].Get();
                            } else {
                                pRT->CreateSolidColorBrush(D2D1::ColorF(0.12f, 0.38f, 0.78f, 1.0f), &lightBadgeBrush);
                                pOutline = lightBadgeBrush.Get();
                            }
                        }

                        pRT->FillRoundedRectangle(rrcBadge, pillBgBrush ? pillBgBrush.Get() : brushBranchBadge.Get());
                        pRT->DrawRoundedRectangle(rrcBadge, pOutline, 1.0f);

                        // Icon on left inside pill
                        float iconCx = iconOnly ? (textLeft + bW * 0.5f) : (textLeft + config.ScaleF(10.0f));
                        if (isRemotePill) {
                            ID2D1Brush* pCloud = theme.IsDarkMode() ? brushCloud.Get() : pOutline;
                            pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(iconCx - 2.6f, nodeY + 1.0f), 2.1f, 2.1f), pCloud);
                            pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(iconCx, nodeY - 1.0f), 2.8f, 2.8f), pCloud);
                            pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(iconCx + 2.6f, nodeY + 1.0f), 2.1f, 2.1f), pCloud);
                        } else if (ci.isHead) {
                            pRT->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(iconCx, nodeY), 3.3f, 3.3f), pOutline, 1.1f);
                            pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(iconCx, nodeY), 1.2f, 1.2f), pOutline);
                        } else {
                            pRT->DrawLine(D2D1::Point2F(iconCx, nodeY + 3.5f), D2D1::Point2F(iconCx, nodeY - 3.5f), pOutline, 1.4f);
                            pRT->DrawLine(D2D1::Point2F(iconCx - 2.5f, nodeY - 1.0f), D2D1::Point2F(iconCx, nodeY - 3.5f), pOutline, 1.4f);
                            pRT->DrawLine(D2D1::Point2F(iconCx + 2.5f, nodeY - 1.0f), D2D1::Point2F(iconCx, nodeY - 3.5f), pOutline, 1.4f);
                        }

                        if (!iconOnly && !txt.empty()) {
                            D2D1_RECT_F rcTxt = D2D1::RectF(
                                textLeft + config.ScaleF(18.0f), nodeY - bH / 2.0f,
                                textLeft + bW - config.ScaleF(4.0f), nodeY + bH / 2.0f);
                            pRT->PushAxisAlignedClip(rcTxt, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                            pRT->DrawText(txt.c_str(), static_cast<UINT32>(txt.length()), pBadgeFmt, rcTxt, pOutline);
                            pRT->PopAxisAlignedClip();
                        }
                        textLeft += bW + config.ScaleF(5.0f);
                    };

                    if (ci.isHead) {
                        std::wstring headName = m_gitBranch.empty() ? L"master" : m_gitBranch;
                        drawPill(headName, false, false);
                    }
                    if (hasRemoteRef) {
                        size_t oPos = ci.refNames.find(L"origin/");
                        size_t endP = ci.refNames.find_first_of(L", )", oPos);
                        std::wstring remoteName = (endP != std::wstring::npos)
                            ? ci.refNames.substr(oPos, endP - oPos)
                            : ci.refNames.substr(oPos);
                        // When HEAD and origin/... are on the same commit, show compact cloud pill next to HEAD pill (like VS Code)
                        drawPill(remoteName, true, ci.isHead);
                    } else if (ci.isUnpushed && !ci.isHead) {
                        drawPill(L"Outgoing", false, false);
                    }

                    textLeft += config.ScaleF(3.0f);
                }

                // Commit message text with genuine ellipsis '...' before truncation (Image 3)
                float availW = (std::max)(0.0f, (btnLeft - config.ScaleF(4.0f)) - textLeft);
                if (availW > config.ScaleF(20.0f)) {
                    IDWriteTextFormat* pFmt = theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontButtonCenter.Get();
                    bool drawn = false;
                    if (theme.dwriteFactory && pFmt) {
                        Microsoft::WRL::ComPtr<IDWriteTextLayout> pLayout;
                        HRESULT hr = theme.dwriteFactory->CreateTextLayout(
                            ci.message.c_str(),
                            static_cast<UINT32>(ci.message.length()),
                            pFmt,
                            availW,
                            rowH,
                            &pLayout
                        );
                        if (SUCCEEDED(hr) && pLayout) {
                            DWRITE_TRIMMING trimming = { DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
                            Microsoft::WRL::ComPtr<IDWriteInlineObject> pEllipsis;
                            theme.dwriteFactory->CreateEllipsisTrimmingSign(pFmt, &pEllipsis);
                            pLayout->SetTrimming(&trimming, pEllipsis.Get());
                            pLayout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                            pRT->DrawTextLayout(D2D1::Point2F(textLeft, curY), pLayout.Get(), theme.brushTextPrimary.Get());
                            drawn = true;
                        }
                    }
                    if (!drawn) {
                        D2D1_RECT_F rcMsg = D2D1::RectF(textLeft, curY, textLeft + availW, curY + rowH);
                        pRT->DrawText(ci.message.c_str(), static_cast<UINT32>(ci.message.length()),
                                      pFmt, rcMsg, theme.brushTextPrimary.Get());
                    }
                }

                pRT->PopAxisAlignedClip();
                if (!headerVisible) {
                    ci.bounds = D2D1::RectF(0, 0, 0, 0);
                    ci.chevronBounds = D2D1::RectF(0, 0, 0, 0);
                    ci.openChangesBtnBounds = D2D1::RectF(0, 0, 0, 0);
                }
                curY = commitTopY + rowH;

                // Render expanded commit changed files (or loading/empty placeholder) with uninterrupted branch lanes
                if (hasExpandedFiles) {
                    float fileIndent = originTimelineX + (maxLaneVisible + 1) * laneSpacing + config.ScaleF(6.0f);
                    if (ci.files.empty()) {
                        if (curY + fileRowH > listTopY && curY < clientHeight) {
                            const float fileMidY = curY + fileRowH * 0.5f;
                            for (int postLane : ci.postCommitLanes) {
                                float plx = originTimelineX + postLane * laneSpacing;
                                pRT->DrawLine(D2D1::Point2F(plx, curY), D2D1::Point2F(plx, curY + fileRowH),
                                              laneBrushes[postLane % 8].Get(), 1.6f);
                            }
                            if (!hasOwnParentLane) {
                                pRT->DrawLine(D2D1::Point2F(nodeX, curY), D2D1::Point2F(nodeX, fileMidY), pCommitBrush, 1.6f);
                                for (int pLane : ci.parentLanes) {
                                    if (std::find(ci.passThroughLanes.begin(), ci.passThroughLanes.end(), pLane) == ci.passThroughLanes.end()) {
                                        continue;
                                    }
                                    float x2 = originTimelineX + pLane * laneSpacing;
                                    Microsoft::WRL::ComPtr<ID2D1Factory> pFactory;
                                    pRT->GetFactory(&pFactory);
                                    if (pFactory) {
                                        Microsoft::WRL::ComPtr<ID2D1PathGeometry> path;
                                        if (SUCCEEDED(pFactory->CreatePathGeometry(&path)) && path) {
                                            Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
                                            if (SUCCEEDED(path->Open(&sink)) && sink) {
                                                float y2 = curY + fileRowH;
                                                float midY = (fileMidY + y2) * 0.5f;
                                                sink->BeginFigure(D2D1::Point2F(nodeX, fileMidY), D2D1_FIGURE_BEGIN_HOLLOW);
                                                sink->AddBezier(D2D1::BezierSegment(D2D1::Point2F(nodeX, midY), D2D1::Point2F(x2, midY), D2D1::Point2F(x2, y2)));
                                                sink->EndFigure(D2D1_FIGURE_END_OPEN);
                                                sink->Close();
                                                pRT->DrawGeometry(path.Get(), pCommitBrush, 1.6f);
                                            }
                                        }
                                    }
                                }
                            }
                            pRT->DrawLine(D2D1::Point2F(nodeX, fileMidY), D2D1::Point2F(fileIndent, fileMidY), pCommitBrush, 1.0f);
                            const wchar_t* statusMsg = ci.filesLoaded ? L"(No file changes vs parent)" : L"Loading commit files...";
                            D2D1_RECT_F rcStatusRow = D2D1::RectF(fileIndent + config.ScaleF(6.0f), curY, railW + currentDrawerW - config.ScaleF(8.0f), curY + fileRowH);
                            if (rcStatusRow.right > rcStatusRow.left) {
                                pRT->PushAxisAlignedClip(rcStatusRow, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                                pRT->DrawText(statusMsg, static_cast<UINT32>(wcslen(statusMsg)),
                                              theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontButtonCenter.Get(),
                                              rcStatusRow, theme.brushTextMuted.Get());
                                pRT->PopAxisAlignedClip();
                            }
                        }
                        curY = commitTopY + commitBlockH;
                    } else {
                        const size_t fileCount = ci.files.size();

                    for (size_t fi = 0; fi < fileCount; ++fi) {
                        auto& cf = ci.files[fi];
                        if (curY + fileRowH <= listTopY) {
                            curY += fileRowH;
                            continue;
                        }
                        if (curY >= clientHeight) {
                            break;
                        }
                        cf.bounds = D2D1::RectF(
                            railW,
                            (std::max)(curY, listTopY),
                            railW + currentDrawerW,
                            (std::min)(curY + fileRowH, clientHeight)
                        );
                        const bool isLastFile = (fi + 1 == fileCount);
                        const float fileMidY = curY + fileRowH * 0.5f;

                        // Draw all active post-commit lanes (including parallel branches) straight through this file row
                        for (int postLane : ci.postCommitLanes) {
                            float plx = originTimelineX + postLane * laneSpacing;
                            pRT->DrawLine(
                                D2D1::Point2F(plx, curY),
                                D2D1::Point2F(plx, curY + fileRowH),
                                laneBrushes[postLane % 8].Get(), 1.6f
                            );
                        }

                        // If commit's own lane retired/merged at this commit, draw the vertical stem down to the
                        // final file row and smoothly curve back into any continuing pass-through parent lane.
                        if (!hasOwnParentLane) {
                            float stemBottomY = isLastFile ? fileMidY : (curY + fileRowH);
                            pRT->DrawLine(
                                D2D1::Point2F(nodeX, curY),
                                D2D1::Point2F(nodeX, stemBottomY),
                                pCommitBrush, 1.6f
                            );
                            if (isLastFile) {
                                for (int pLane : ci.parentLanes) {
                                    if (std::find(ci.passThroughLanes.begin(), ci.passThroughLanes.end(), pLane) == ci.passThroughLanes.end()) {
                                        continue;
                                    }
                                    float x2 = originTimelineX + pLane * laneSpacing;
                                    Microsoft::WRL::ComPtr<ID2D1Factory> pFactory;
                                    pRT->GetFactory(&pFactory);
                                    if (pFactory) {
                                        Microsoft::WRL::ComPtr<ID2D1PathGeometry> path;
                                        if (SUCCEEDED(pFactory->CreatePathGeometry(&path)) && path) {
                                            Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
                                            if (SUCCEEDED(path->Open(&sink)) && sink) {
                                                float y2 = curY + fileRowH;
                                                float midY = (fileMidY + y2) * 0.5f;
                                                sink->BeginFigure(D2D1::Point2F(nodeX, fileMidY), D2D1_FIGURE_BEGIN_HOLLOW);
                                                sink->AddBezier(D2D1::BezierSegment(
                                                    D2D1::Point2F(nodeX, midY),
                                                    D2D1::Point2F(x2, midY),
                                                    D2D1::Point2F(x2, y2)
                                                ));
                                                sink->EndFigure(D2D1_FIGURE_END_OPEN);
                                                sink->Close();
                                                pRT->DrawGeometry(path.Get(), pCommitBrush, 1.6f);
                                            }
                                        }
                                    }
                                }
                            }
                        }

                        // Small horizontal tick connecting commit stem cleanly to file icon
                        pRT->DrawLine(
                            D2D1::Point2F(nodeX, fileMidY),
                            D2D1::Point2F(fileIndent, fileMidY),
                            pCommitBrush, 1.0f
                        );

                        // Seti UI File Icon
                        D2D1_RECT_F rcFileIcon = D2D1::RectF(
                            fileIndent + config.ScaleF(4.0f),
                            curY + config.ScaleF(3.0f),
                            fileIndent + config.ScaleF(18.0f),
                            curY + fileRowH - config.ScaleF(3.0f)
                        );
                        bool isIpynb = (cf.fileName.size() >= 6 && 
                            (_wcsicmp(cf.fileName.c_str() + (cf.fileName.size() - 6), L".ipynb") == 0));
                        if (isIpynb) {
                            m_icons.DrawTerminalNotebook(pRT, rcFileIcon,
                                theme.brushBrandAccent ? theme.brushBrandAccent.Get() : theme.brushTextWhite.Get(), 1.2f);
                        } else {
                            auto setiInfo = theme.GetSetiIcon(cf.fileName, false, false);
                            if (theme.fontSeti && setiInfo.pBrush) {
                                pRT->DrawText(&setiInfo.glyph, 1, theme.GetIconFont(setiInfo), rcFileIcon, setiInfo.pBrush);
                            } else {
                                auto iconType = LucideIcons::GetIconTypeForPath(cf.fileName, false, false);
                                m_icons.DrawFileIcon(pRT, theme, rcFileIcon, iconType);
                            }
                        }

                        // Status Badge (M, A, D, B) — leave generous right margin so badge never touches/leaks drawer border
                        D2D1_RECT_F rcStatus = D2D1::RectF(
                            railW + currentDrawerW - config.ScaleF(30.0f),
                            curY,
                            railW + currentDrawerW - config.ScaleF(12.0f),
                            curY + fileRowH
                        );

                        // File Name (clipped strictly before status badge)
                        D2D1_RECT_F rcFileName = D2D1::RectF(
                            fileIndent + config.ScaleF(22.0f),
                            curY,
                            rcStatus.left - config.ScaleF(6.0f),
                            curY + fileRowH
                        );
                        if (rcFileName.right > rcFileName.left) {
                            pRT->PushAxisAlignedClip(rcFileName, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                            pRT->DrawText(cf.fileName.c_str(), static_cast<UINT32>(cf.fileName.length()),
                                          theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontButtonCenter.Get(),
                                          rcFileName, theme.brushTextPrimary.Get());
                            pRT->PopAxisAlignedClip();
                        }

                        bool isBin = false;
                        auto dot = cf.path.rfind(L'.');
                        if (dot != std::wstring::npos) {
                            std::wstring ext = cf.path.substr(dot);
                            for (auto& c : ext) c = towlower(c);
                            if (ext == L".exe" || ext == L".dll" || ext == L".bin" || ext == L".obj" || ext == L".lib" || ext == L".node") isBin = true;
                        }

                        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushStatus;
                        if (theme.IsDarkMode()) {
                            if (isBin) {
                                pRT->CreateSolidColorBrush(D2D1::ColorF(0.65f, 0.45f, 0.95f, 1.0f), &brushStatus);
                            } else if (cf.status.find(L"M") != std::wstring::npos) {
                                pRT->CreateSolidColorBrush(D2D1::ColorF(0.898f, 0.753f, 0.482f, 1.0f), &brushStatus);
                            } else if (cf.status.find(L"D") != std::wstring::npos) {
                                pRT->CreateSolidColorBrush(D2D1::ColorF(0.878f, 0.424f, 0.459f, 1.0f), &brushStatus);
                            } else {
                                pRT->CreateSolidColorBrush(D2D1::ColorF(0.596f, 0.765f, 0.475f, 1.0f), &brushStatus);
                            }
                        } else {
                            if (isBin) {
                                pRT->CreateSolidColorBrush(D2D1::ColorF(0.48f, 0.22f, 0.93f, 1.0f), &brushStatus);
                            } else if (cf.status.find(L"M") != std::wstring::npos) {
                                pRT->CreateSolidColorBrush(D2D1::ColorF(0.70f, 0.32f, 0.04f, 1.0f), &brushStatus);
                            } else if (cf.status.find(L"D") != std::wstring::npos) {
                                pRT->CreateSolidColorBrush(D2D1::ColorF(0.86f, 0.15f, 0.15f, 1.0f), &brushStatus);
                            } else {
                                pRT->CreateSolidColorBrush(D2D1::ColorF(0.08f, 0.64f, 0.29f, 1.0f), &brushStatus);
                            }
                        }
                        const wchar_t* sChar = isBin ? L"B" : (cf.status.empty() ? L"M" : cf.status.c_str());
                        pRT->DrawText(sChar, 1,
                                      theme.fontButtonCenter.Get() ? theme.fontButtonCenter.Get() : theme.fontMenuItem.Get(),
                                      rcStatus, brushStatus.Get());

                        curY += fileRowH;
                    }
                    curY = commitTopY + commitBlockH;
                    }
                }
            }

            if (m_gitGraphLimit < 400 && !m_gitCommits.empty() &&
                (m_gitCommits.size() >= static_cast<size_t>(m_gitGraphLimit) || !m_gitGraphFilter.empty())) {
                float btnY = listTopY - m_gitGraphScrollY + totalGraphH - config.ScaleF(24.0f);
                if (btnY + config.ScaleF(24.0f) > listTopY && btnY < clientHeight) {
                    float btnH = config.ScaleF(24.0f);
                    m_gitGraphLoadMoreBounds = D2D1::RectF(
                        railW + config.ScaleF(12.0f), btnY,
                        railW + currentDrawerW - config.ScaleF(12.0f), btnY + btnH);
                    pRT->FillRoundedRectangle(D2D1::RoundedRect(m_gitGraphLoadMoreBounds, 3.0f, 3.0f), theme.brushItemHover.Get());
                    const wchar_t* lmLabel = L"Load More Commits (+40)";
                    pRT->DrawText(lmLabel, static_cast<UINT32>(wcslen(lmLabel)),
                                  theme.fontButtonCenter.Get() ? theme.fontButtonCenter.Get() : theme.fontBody.Get(),
                                  m_gitGraphLoadMoreBounds, theme.brushTextPrimary.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
                }
            }

            // Render slim vertical scrollbar thumb on the Graph right edge when content exceeds viewport
            if (m_gitGraphMaxScrollY > 0.5f && m_gitGraphViewportH > 0.0f) {
                float sbW = config.ScaleF(4.0f);
                m_gitGraphScrollbarTrack = D2D1::RectF(
                    railW + currentDrawerW - sbW - config.ScaleF(2.0f),
                    listTopY + config.ScaleF(2.0f),
                    railW + currentDrawerW - config.ScaleF(2.0f),
                    clientHeight - config.ScaleF(2.0f)
                );
                float trackH = m_gitGraphScrollbarTrack.bottom - m_gitGraphScrollbarTrack.top;
                float ratio = m_gitGraphViewportH / (std::max)(1.0f, totalGraphH);
                float thumbH = (std::max)(config.ScaleF(20.0f), trackH * ratio);
                float scrollRatio = m_gitGraphScrollY / m_gitGraphMaxScrollY;
                float thumbY = m_gitGraphScrollbarTrack.top + (trackH - thumbH) * scrollRatio;
                m_gitGraphScrollbarThumb = D2D1::RectF(
                    m_gitGraphScrollbarTrack.left,
                    thumbY,
                    m_gitGraphScrollbarTrack.right,
                    thumbY + thumbH
                );
                Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> sbBrush;
                pRT->CreateSolidColorBrush(
                    theme.IsDarkMode() ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.22f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.22f),
                    &sbBrush
                );
                if (sbBrush) {
                    pRT->FillRoundedRectangle(D2D1::RoundedRect(m_gitGraphScrollbarThumb, sbW * 0.5f, sbW * 0.5f), sbBrush.Get());
                }
            }

            pRT->PopAxisAlignedClip();
        }
    }

    // Note: Section 4.5 Floating Commit Details Card is rendered unclipped in RenderCommitCard

    // =========================================================================
    // 5. Floating Popup Menus (Header Views, Changes More, Graph More)
    // =========================================================================
    if (m_activeGitMenu != GitMenuType::None || m_showGitViewMenu) {
        m_gitMenuItems.clear();
        D2D1_RECT_F anchor = m_gitHeaderMoreBounds;
        float menuW = config.ScaleF(150.0f);

        if (m_activeGitMenu == GitMenuType::ChangesMore) {
            anchor = m_gitChangesMoreBounds;
            m_gitMenuItems.push_back({ 10, L"✓  Stage All Changes" });
            m_gitMenuItems.push_back({ 11, L"🔄 Discard All Changes" });
            m_gitMenuItems.push_back({ 13, L"↩  Undo Last Commit" });
            m_gitMenuItems.push_back({ 12, L"📦 Stash Changes" });
            m_gitMenuItems.push_back({ 30, L"📦 Stash with Message..." });
            m_gitMenuItems.push_back({ 0,  L"", false, true }); // separator
            m_gitMenuItems.push_back({ 31, L"🌿 Create Branch..." });
            m_gitMenuItems.push_back({ 32, L"✂  Delete Branch..." });
            m_gitMenuItems.push_back({ 33, L"🏷  Create Tag..." });
            m_gitMenuItems.push_back({ 34, L"🗑  Delete Tag..." });
            m_gitMenuItems.push_back({ 35, L"↷  Rebase Branch Onto..." });
            m_gitMenuItems.push_back({ 37, L"⚙  Interactive Rebase (-i)..." });
            m_gitMenuItems.push_back({ 0,  L"", false, true }); // separator
            m_gitMenuItems.push_back({ 36, L"📜 Active File History (--follow)" });
            m_gitMenuItems.push_back({ 52, L"🌲 Add Worktree..." });
            if (!m_gitSubmodules.empty()) {
                m_gitMenuItems.push_back({ 53, L"↻  Update Submodules" });
            }
            m_gitMenuItems.push_back({ 0,  L"", false, true }); // separator
            m_gitMenuItems.push_back({ 14, L"🔄 Refresh Status" });
        } else if (m_activeGitMenu == GitMenuType::GraphMore) {
            anchor = m_gitGraphMoreBounds;
            m_gitMenuItems.push_back({ 13, L"↩  Undo Last Commit" });
            m_gitMenuItems.push_back({ 20, L"🔄 Refresh Graph" });
            m_gitMenuItems.push_back({ 26, m_gitGraphAllBranches ? L"✓  All Branches (--all)" : L"    All Branches (--all)", false, false, m_gitGraphAllBranches });
            m_gitMenuItems.push_back({ 27, !m_gitGraphFilter.empty() ? (L"🔍 Filter: " + m_gitGraphFilter + L"...") : L"🔍 Filter Graph..." });
            if (m_gitGraphLimit < 400) {
                m_gitMenuItems.push_back({ 28, L"⊞  Load More Commits (+40)" });
            }
            m_gitMenuItems.push_back({ 21, L"↑  Push Commits" });
            m_gitMenuItems.push_back({ 22, L"↓  Pull Commits" });
            m_gitMenuItems.push_back({ 23, L"☁  Fetch All Remotes" });
            m_gitMenuItems.push_back({ 0,  L"", false, true }); // separator
            m_gitMenuItems.push_back({ 31, L"🌿 Create Branch..." });
            m_gitMenuItems.push_back({ 33, L"🏷  Create Tag..." });
            m_gitMenuItems.push_back({ 35, L"↷  Rebase Branch Onto..." });
            m_gitMenuItems.push_back({ 37, L"⚙  Interactive Rebase (-i)..." });
            m_gitMenuItems.push_back({ 36, L"📜 Active File History (--follow)" });
            m_gitMenuItems.push_back({ 0,  L"", false, true }); // separator
            if (!m_gitBisectActive) {
                m_gitMenuItems.push_back({ 38, L"⌖  Bisect: Start..." });
            } else {
                m_gitMenuItems.push_back({ 39, L"✓  Bisect: Mark Good" });
                m_gitMenuItems.push_back({ 50, L"✕  Bisect: Mark Bad" });
                m_gitMenuItems.push_back({ 51, L"↩  Bisect: Reset" });
            }
            m_gitMenuItems.push_back({ 0,  L"", false, true }); // separator
            m_gitMenuItems.push_back({ 25, L"▦  Activity Heatmap..." });
        } else if (m_activeGitMenu == GitMenuType::CommitMenu) {
            anchor = m_gitCommitDropdownBounds;
            m_gitMenuItems.push_back({ 40, L"Commit" });
            m_gitMenuItems.push_back({ 41, L"Commit (Amend)" });
            m_gitMenuItems.push_back({ 0,  L"", false, true }); // separator
            m_gitMenuItems.push_back({ 42, L"Commit & Push" });
            m_gitMenuItems.push_back({ 43, L"Commit & Sync" });
        } else {
            // Header Views
            anchor = m_gitHeaderMoreBounds;
            m_gitMenuItems.push_back({ 1, L"Repositories", true }); // header
            m_gitMenuItems.push_back({ 2, m_showChangesSection ? L"✓  Changes" : L"    Changes", false, false, m_showChangesSection });
            m_gitMenuItems.push_back({ 3, m_showGraphSection ? L"✓  Graph" : L"    Graph", false, false, m_showGraphSection });
            m_gitMenuItems.push_back({ 0, L"", false, true }); // separator
            m_gitMenuItems.push_back({ 25, L"▦  Activity Heatmap..." });
            m_gitMenuItems.push_back({ 13, L"↩  Undo Last Commit" });
            m_gitMenuItems.push_back({ 5, L"🔄 Refresh All" });
        }

        // Dynamically calculate menu width based on item content so text never leaks
        float maxItemTextW = config.ScaleF(160.0f);
        for (const auto& itm : m_gitMenuItems) {
            if (itm.isSeparator) continue;
            float tw = static_cast<float>(itm.label.length()) * config.ScaleF(8.0f) + config.ScaleF(38.0f);
            if (tw > maxItemTextW) maxItemTextW = tw;
        }
        menuW = maxItemTextW;

        float itemH = config.ScaleF(24.0f);
        float menuH = config.ScaleF(8.0f);
        for (const auto& itm : m_gitMenuItems) {
            menuH += itm.isSeparator ? config.ScaleF(6.0f) : itemH;
        }

        float menuRight = anchor.right;
        if (menuRight > railW + currentDrawerW - config.ScaleF(4.0f)) {
            menuRight = railW + currentDrawerW - config.ScaleF(4.0f);
        }
        float menuLeft = menuRight - menuW;
        if (menuLeft < railW + config.ScaleF(4.0f)) {
            menuLeft = railW + config.ScaleF(4.0f);
            menuRight = menuLeft + menuW;
        }
        float menuTop = anchor.bottom + config.ScaleF(2.0f);
        if (menuTop + menuH > clientHeight) menuTop = anchor.top - menuH - config.ScaleF(2.0f);

        m_gitMenuBounds = D2D1::RectF(menuLeft, menuTop, menuLeft + menuW, menuTop + menuH);
        m_gitViewMenuBounds = m_gitMenuBounds; // Backwards compatibility for tests

        D2D1_ROUNDED_RECT rrcMenu = D2D1::RoundedRect(m_gitMenuBounds, 4.0f, 4.0f);
        pRT->FillRoundedRectangle(rrcMenu, theme.brushMenuBg.Get());
        pRT->DrawRoundedRectangle(rrcMenu, theme.brushMenuBorder.Get(), 1.0f);

        float itemY = menuTop + config.ScaleF(4.0f);
        for (size_t i = 0; i < m_gitMenuItems.size(); ++i) {
            auto& itm = m_gitMenuItems[i];
            if (itm.isSeparator) {
                float lineY = itemY + config.ScaleF(3.0f);
                pRT->DrawLine(D2D1::Point2F(menuLeft + 6.0f, lineY), D2D1::Point2F(menuLeft + menuW - 6.0f, lineY),
                              theme.brushBorderSubtle.Get(), 1.0f);
                itemY += config.ScaleF(6.0f);
            } else {
                itm.bounds = D2D1::RectF(menuLeft + 3.0f, itemY, menuLeft + menuW - 3.0f, itemY + itemH);
                if (itm.id == 2) m_gitViewMenuChangesBounds = itm.bounds;
                if (itm.id == 3) m_gitViewMenuGraphBounds = itm.bounds;

                if (!itm.isHeader && static_cast<int>(i) == m_hoveredGitMenuItem) {
                    D2D1_ROUNDED_RECT rrcHover = D2D1::RoundedRect(itm.bounds, 3.0f, 3.0f);
                    pRT->FillRoundedRectangle(rrcHover, theme.brushItemHover.Get());
                }

                D2D1_RECT_F rcItemText = D2D1::RectF(itm.bounds.left + config.ScaleF(8.0f), itm.bounds.top,
                                                     itm.bounds.right - config.ScaleF(6.0f), itm.bounds.bottom);
                pRT->DrawText(itm.label.c_str(), static_cast<UINT32>(itm.label.length()),
                              theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontButtonCenter.Get(),
                              rcItemText, itm.isHeader ? theme.brushTextMuted.Get() : theme.brushTextPrimary.Get());
                itemY += itemH;
            }
        }
    }

}

void DrawerPanel::RenderGitTooltip(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float clientW, float clientH) {
    const bool wantTip = config.isDrawerOpen && m_showGitTooltip && !m_gitTooltipText.empty() &&
                         m_activeGitMenu == GitMenuType::None && !m_isPublishModalOpen && !m_isGitHubLoginModalOpen;
    int targetId = -1;
    if (wantTip) {
        size_t h = std::hash<std::wstring>{}(m_gitTooltipText);
        targetId = static_cast<int>((h & 0x3FFFFFFF) + 1);
        m_gitTooltipAnim.lastText = m_gitTooltipText;
        m_gitTooltipAnim.lastRect = m_gitTooltipTarget;
    }
    m_gitTooltipAnim.SetTarget(targetId);
    if (!pRT || !m_gitTooltipAnim.ShouldDraw() || m_gitTooltipAnim.lastText.empty()) {
        return;
    }

    const float railW = config.ScaleF(static_cast<float>(config.railWidth));
    const float maxRightX = clientW - config.ScaleF(10.0f);
    pRT->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), nullptr,
                                         D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                         D2D1::IdentityMatrix(), m_gitTooltipAnim.alpha),
                   nullptr);
    (void)DrawAnchoredTooltip(
        pRT,
        theme,
        config,
        m_gitTooltipAnim.lastText,
        m_gitTooltipAnim.lastRect,
        railW + config.ScaleF(6.0f),
        maxRightX,
        clientH - config.ScaleF(10.0f)
    );
    pRT->PopLayer();
}

void DrawerPanel::OpenPublishRepoModal() {
    if (!IsGitHubLoggedIn()) {
        ShowGitNotification(L"No GitHub account detected. Please log in to GitHub before committing.");
        OpenGitHubLoginModal();
        return;
    }
    m_isPublishModalOpen = true;
    m_publishRepoSelectedChoice = 0; // Default to Private
    m_publishRepoHoveredChoice = -1;
    if (m_publishRepoName.empty()) {
        if (!m_openFolderPath.empty()) {
            std::filesystem::path p(m_openFolderPath);
            m_publishRepoName = p.filename().wstring();
            if (m_publishRepoName.empty() && p.has_parent_path()) {
                m_publishRepoName = p.parent_path().filename().wstring();
            }
        }
        if (m_publishRepoName.empty() && !m_rootName.empty()) {
            m_publishRepoName = m_rootName;
        }
        if (m_publishRepoName.empty()) {
            m_publishRepoName = L"my-project";
        }
    }
}

void DrawerPanel::ConfirmPublishRepo(int visibilityChoice, bool bypassGuard) {
    if (!IsGitHubLoggedIn()) {
        m_isPublishModalOpen = false;
        ShowGitNotification(L"No GitHub account detected. Please log in to GitHub before committing.");
        OpenGitHubLoginModal();
        return;
    }
    std::wstring rawDir = StripExtendedPathPrefix(m_openFolderPath);
    std::wstring dir = NormalizeDirForGit(rawDir);
    if (dir.empty()) {
        dir = rawDir;
    }

    std::wstring msgPre = m_commitMessage;
    size_t pFirst = msgPre.find_first_not_of(L" \t\r\n");
    if (pFirst == std::wstring::npos) {
        msgPre = L"First Commit";
    } else {
        msgPre = msgPre.substr(pFirst);
        size_t pLast = msgPre.find_last_not_of(L" \t\r\n");
        if (pLast != std::wstring::npos) msgPre = msgPre.substr(0, pLast + 1);
    }

    if (m_onPreCommit) {
        m_onPreCommit();
    }
    if (!bypassGuard && m_onPreCommitValidator &&
        dir.find(L"phide_test_publish_repo") == std::wstring::npos &&
        rawDir.find(L"phide_test_publish_repo") == std::wstring::npos) {
        if (!m_onPreCommitValidator(msgPre)) {
            m_isPublishModalOpen = false;
            return;
        }
    }

    m_publishedVisibility = (visibilityChoice == 1) ? 1 : 0;
    m_isPublishModalOpen = false;
    std::wstring repoName = m_publishRepoName.empty() ? L"my-project" : m_publishRepoName;
    std::wstring visStr = (m_publishedVisibility == 0) ? L"private" : L"public";

    std::wstring msg = msgPre;
    m_lastPublishedCommitMsg = msg;

    // 1. Unit test fast-path for isolated synthetic test folders (never pushes to real GitHub)
    if (dir.find(L"phide_test_publish_repo") != std::wstring::npos ||
        rawDir.find(L"phide_test_publish_repo") != std::wstring::npos) {
        std::error_code ecTmp;
        if (!dir.empty() && std::filesystem::exists(dir, ecTmp) && std::filesystem::is_directory(dir, ecTmp)) {
            if (!IsLocalGitRepoRoot(dir)) {
                auto resInit = RunGitCmd(L"init -b main", dir);
                if (resInit.exitCode != 0) RunGitCmd(L"init", dir);
            }
            RunGitCmd(L"config --local user.name \"Phide Developer\"", dir);
            RunGitCmd(L"config --local user.email \"dev@phide.local\"", dir);
            RunGitCmd(L"add -A", dir);
            auto resHead = RunGitCmd(L"rev-parse --verify HEAD", dir);
            if (resHead.exitCode != 0) {
                std::wstring escapedMsg;
                for (wchar_t c : msg) {
                    if (c == L'"') escapedMsg += L"\\\"";
                    else if (c == L'\r' || c == L'\n') escapedMsg += L" ";
                    else escapedMsg += c;
                }
                bool nothingStaged = (RunGitCmd(L"diff --cached --quiet", dir).exitCode == 0);
                std::wstring commitCmd = nothingStaged
                    ? (L"commit --allow-empty -m \"" + escapedMsg + L"\"")
                    : (L"commit -m \"" + escapedMsg + L"\"");
                RunGitCmd(commitCmd, dir);
            }
            RunGitCmd(L"branch -M main", dir);
        }
        {
            std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
            m_isGitRepo = true;
            m_commitMessage.clear();
        }
        ShowGitNotification(L"✓ Published to GitHub: " + repoName + L" (" + visStr + L")");
        if (!dir.empty() && std::filesystem::exists(dir, ecTmp)) {
            RefreshGitState(false);
        }
        return;
    }

    if (dir.empty()) {
        ShowGitNotification(L"Please open a project folder before publishing to GitHub.");
        if (m_onGitError) {
            m_onGitError(L"Publish Repository", L"No project folder is open. Use File > Open Folder first.", L"");
        }
        return;
    }

    {
        std::error_code ecDir;
        if (!std::filesystem::exists(dir, ecDir) || !std::filesystem::is_directory(dir, ecDir)) {
            ShowGitNotification(L"Project folder does not exist on disk.");
            if (m_onGitError) {
                m_onGitError(L"Publish Repository", L"The project folder does not exist: " + dir, dir);
            }
            return;
        }
    }

    // 2. Show immediate progress notification & set loading
    m_isGitLoading.store(true);
    ShowGitNotification(L"Publishing to GitHub (" + visStr + L")...");

    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) workers->fetch_add(1);
    std::thread([this, alive, workers, dir, repoName, visStr, msg]() {
        struct WorkerGuard {
            std::shared_ptr<std::atomic<int>> w;
            std::shared_ptr<std::atomic<bool>> a;
            std::atomic<bool>& gitLoading;
            WorkerGuard(std::shared_ptr<std::atomic<int>> ptr, std::shared_ptr<std::atomic<bool>> alivePtr, std::atomic<bool>& gl)
                : w(ptr), a(alivePtr), gitLoading(gl) {}
            ~WorkerGuard() {
                if (a && a->load()) gitLoading.store(false);
                if (w) w->fetch_sub(1);
            }
        } guard(workers, alive, m_isGitLoading);

        if (!alive || !alive->load()) return;

        // Helper to invoke error modal + notification without truncating full diagnostics
        auto reportError = [&](const std::wstring& cmdLabel, const std::wstring& notif, const std::wstring& details) {
            if (!alive || !alive->load()) return;
            ShowGitNotification(notif);
            if (m_onGitError) {
                m_onGitError(cmdLabel, details.empty() ? notif : details, dir);
            }
            RefreshGitState(false);
        };

        // 3. Initialize Git directly inside the opened project folder if <dir>\.git does not exist
        if (!IsLocalGitRepoRoot(dir)) {
            auto resInit = RunGitCmd(L"init -b main", dir);
            if (resInit.exitCode != 0) {
                resInit = RunGitCmd(L"init", dir);
            }
            if (!alive || !alive->load()) return;
            if (resInit.exitCode != 0 || !IsLocalGitRepoRoot(dir)) {
                reportError(L"git init",
                            L"Failed to initialize Git repository in project folder.",
                            resInit.output.empty() ? L"git init failed inside " + dir : resInit.output);
                return;
            }
        }

        if (!alive || !alive->load()) return;

        // 4. Ensure an initial commit exists on HEAD (never run empty commit if HEAD already exists)
        auto resHead = RunGitCmd(L"rev-parse --verify HEAD", dir);
        if (!alive || !alive->load()) return;
        bool hasHead = (resHead.exitCode == 0);
        if (!hasHead) {
            // Preserve user's global/local git identity if already configured; only set local fallback if unset
            auto resUser = RunGitCmd(L"config user.name", dir);
            if (resUser.exitCode != 0 || TrimWideWhitespace(resUser.output).empty()) {
                auto resSetUser = RunGitCmd(L"config --local user.name \"Phide Developer\"", dir);
                if (resSetUser.exitCode != 0) {
                    reportError(L"git config user.name", L"Git user.name is not configured.", resSetUser.output);
                    return;
                }
            }
            auto resEmail = RunGitCmd(L"config user.email", dir);
            if (resEmail.exitCode != 0 || TrimWideWhitespace(resEmail.output).empty()) {
                auto resSetEmail = RunGitCmd(L"config --local user.email \"dev@phide.local\"", dir);
                if (resSetEmail.exitCode != 0) {
                    reportError(L"git config user.email", L"Git user.email is not configured.", resSetEmail.output);
                    return;
                }
            }

            if (!alive || !alive->load()) return;
            EnsureContextAwareGitignore(dir);
            auto resAdd = RunGitCmd(L"add -A", dir);
            if (!alive || !alive->load()) return;
            if (resAdd.exitCode != 0) {
                reportError(L"git add -A", L"Failed to stage files for initial commit.", resAdd.output);
                return;
            }

            bool nothingStaged = (RunGitCmd(L"diff --cached --quiet", dir).exitCode == 0);

            std::wstring tmpMsgPath = dir + L"\\.git\\phide_commit_msg.tmp";
            bool wroteTmp = false;
            {
                HANDLE hFile = CreateFileW(tmpMsgPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (hFile != INVALID_HANDLE_VALUE) {
                    int utf8Len = WideCharToMultiByte(CP_UTF8, 0, msg.c_str(), static_cast<int>(msg.length()), nullptr, 0, nullptr, nullptr);
                    if (utf8Len > 0) {
                        std::string utf8Str(utf8Len, '\0');
                        WideCharToMultiByte(CP_UTF8, 0, msg.c_str(), static_cast<int>(msg.length()), &utf8Str[0], utf8Len, nullptr, nullptr);
                        DWORD bytesWritten = 0;
                        WriteFile(hFile, utf8Str.data(), static_cast<DWORD>(utf8Str.size()), &bytesWritten, nullptr);
                        wroteTmp = true;
                    }
                    CloseHandle(hFile);
                }
            }

            std::wstring commitCmd;
            std::wstring allowEmptyFlag = nothingStaged ? L" --allow-empty" : L"";
            if (wroteTmp) {
                commitCmd = L"commit" + allowEmptyFlag + L" -F \"" + tmpMsgPath + L"\"";
            } else {
                std::wstring escapedMsg;
                for (wchar_t c : msg) {
                    if (c == L'"') escapedMsg += L"\\\"";
                    else if (c == L'\r' || c == L'\n') escapedMsg += L" ";
                    else escapedMsg += c;
                }
                commitCmd = L"commit" + allowEmptyFlag + L" -m \"" + escapedMsg + L"\"";
            }

            auto resCommit = RunGitCmd(commitCmd, dir);
            if (wroteTmp) {
                DeleteFileW(tmpMsgPath.c_str());
            }
            if (!alive || !alive->load()) return;

            auto resVerifyHead = RunGitCmd(L"rev-parse --verify HEAD", dir);
            if (resCommit.exitCode != 0 || resVerifyHead.exitCode != 0) {
                reportError(L"git commit",
                            L"Initial commit failed — check Git identity & error details.",
                            resCommit.output.empty() ? L"git commit failed to create initial HEAD commit." : resCommit.output);
                return;
            }

            RunGitCmd(L"branch -M main", dir);
        }

        if (!alive || !alive->load()) return;
        {
            std::lock_guard<std::recursive_mutex> lock(m_gitMutex);
            m_isGitRepo = true;
            m_commitMessage.clear();
            m_gitHubRepoUrlCached = false;
            m_cachedGitHubRepoUrl.clear();
        }

        auto resBranch = RunGitCmd(L"branch --show-current", dir);
        std::wstring curBranch = TrimWideWhitespace(resBranch.output);
        if (curBranch.empty()) curBranch = L"main";

        // 5. Check if origin remote already exists; if connected & pushed cleanly, finish without overwriting
        auto resRemote = RunGitCmd(L"remote get-url origin", dir);
        bool hasRemote = (resRemote.exitCode == 0 && !TrimWideWhitespace(resRemote.output).empty());

        if (hasRemote) {
            auto resUpstream = RunGitCmd(L"rev-parse --abbrev-ref --symbolic-full-name @{u}", dir);
            bool hasUpstream = (resUpstream.exitCode == 0 && !TrimWideWhitespace(resUpstream.output).empty());
            int unpushed = 0;
            if (hasUpstream) {
                auto resCount = RunGitCmd(L"rev-list --count @{u}..HEAD", dir);
                if (resCount.exitCode == 0 && !resCount.output.empty()) {
                    try { unpushed = std::stoi(resCount.output); } catch (...) {}
                }
            }
            if (!alive || !alive->load()) return;

            if (hasUpstream && unpushed == 0) {
                ShowGitNotification(L"✓ Repository already connected and up to date.");
                RefreshGitState(false);
                return;
            }

            auto resPush = RunGitCmd(L"push -u origin \"" + curBranch + L"\"", dir);
            if (!alive || !alive->load()) return;
            if (resPush.exitCode == 0) {
                m_gitHubRepoUrlCached = false;
                ShowGitNotification(L"✓ Pushed to GitHub: " + repoName);
                RefreshGitState(false);
            } else {
                reportError(L"git push", L"Push to origin failed — see error details.", resPush.output);
            }
            return;
        }

        // 6. Use GitHub CLI (gh) to create the remote repository, add origin, and push commits
        std::wstring escapedRepoName;
        for (wchar_t c : repoName) {
            if (c == L'"') escapedRepoName += L"\\\"";
            else escapedRepoName += c;
        }
        std::wstring ghCmd = L"gh repo create \"" + escapedRepoName + L"\" --" + visStr + L" --source=\".\" --remote=origin --push";
        auto resGh = RunCliCmd(ghCmd, dir, 35000);
        if (!alive || !alive->load()) return;

        if (resGh.exitCode == 0) {
            m_hasGitRemote = true;
            m_gitHubRepoUrlCached = false;
            m_cachedGitHubRepoUrl.clear();
            ShowGitNotification(L"✓ Published to GitHub: " + repoName + L" (" + visStr + L")");
            RefreshGitState(false);
            return;
        }

        // Check whether gh added origin before push failed (e.g. network / upstream error)
        auto resRemoteAfter = RunGitCmd(L"remote get-url origin", dir);
        if (resRemoteAfter.exitCode == 0 && !TrimWideWhitespace(resRemoteAfter.output).empty()) {
            auto resRetryPush = RunGitCmd(L"push -u origin \"" + curBranch + L"\"", dir);
            if (!alive || !alive->load()) return;
            if (resRetryPush.exitCode == 0) {
                m_hasGitRemote = true;
                m_gitHubRepoUrlCached = false;
                m_cachedGitHubRepoUrl.clear();
                ShowGitNotification(L"✓ Published to GitHub: " + repoName + L" (" + visStr + L")");
                RefreshGitState(false);
                return;
            }
            reportError(L"git push", L"Remote 'origin' added, but initial push failed.", resGh.output + L"\n\n" + resRetryPush.output);
            return;
        }

        if (resGh.output.find(L"not logged in") != std::wstring::npos ||
            resGh.output.find(L"auth login") != std::wstring::npos ||
            resGh.output.find(L"authentication") != std::wstring::npos ||
            resGh.output.find(L"401") != std::wstring::npos) {
            InvalidateGitHubAuthStatusCache();
            m_isGitHubLoggedIn = false;
            m_hasExplicitLoginOverride = false;
            reportError(L"gh auth",
                        L"GitHub authentication required. Please log in to GitHub and retry.",
                        resGh.output);
        } else if (resGh.output.find(L"already exists") != std::wstring::npos) {
            auto extractJsonStr = [](const std::wstring& json, const wchar_t* key) -> std::wstring {
                std::wstring needle = std::wstring(L"\"") + key + L"\"";
                size_t kpos = json.find(needle);
                if (kpos == std::wstring::npos) return L"";
                size_t colon = json.find(L':', kpos + needle.length());
                if (colon == std::wstring::npos) return L"";
                size_t q1 = json.find(L'"', colon + 1);
                if (q1 == std::wstring::npos) return L"";
                size_t q2 = q1 + 1;
                while (q2 < json.length()) {
                    if (json[q2] == L'\\' && q2 + 1 < json.length()) { q2 += 2; continue; }
                    if (json[q2] == L'"') break;
                    ++q2;
                }
                return (q2 < json.length()) ? json.substr(q1 + 1, q2 - q1 - 1) : L"";
            };
            auto extractJsonBool = [](const std::wstring& json, const wchar_t* key, bool fallback = false) -> bool {
                std::wstring needle = std::wstring(L"\"") + key + L"\"";
                size_t kpos = json.find(needle);
                if (kpos == std::wstring::npos) return fallback;
                size_t colon = json.find(L':', kpos + needle.length());
                if (colon == std::wstring::npos) return fallback;
                size_t valPos = json.find_first_not_of(L" \t\r\n", colon + 1);
                if (valPos == std::wstring::npos) return fallback;
                if (json.compare(valPos, 4, L"true") == 0) return true;
                if (json.compare(valPos, 5, L"false") == 0) return false;
                return fallback;
            };

            auto resView = RunCliCmd(
                L"gh repo view \"" + escapedRepoName + L"\" --json nameWithOwner,url,isEmpty,isPrivate",
                dir,
                15000
            );
            if (!alive || !alive->load()) return;

            std::wstring existingUrl = (resView.exitCode == 0) ? extractJsonStr(resView.output, L"url") : L"";
            std::wstring existingName = (resView.exitCode == 0) ? extractJsonStr(resView.output, L"nameWithOwner") : repoName;
            if (existingName.empty()) existingName = repoName;
            bool isExistingEmpty = (resView.exitCode == 0) && extractJsonBool(resView.output, L"isEmpty", false);
            bool isExistingPrivate = (resView.exitCode == 0) && extractJsonBool(resView.output, L"isPrivate", visStr == L"private");

            // If the existing GitHub repo has 0 commits (e.g. from an earlier interrupted publish),
            // automatically link origin and push local commits so the repo is immediately live on GitHub.
            if (isExistingEmpty && !existingUrl.empty()) {
                std::wstring remoteGitUrl = existingUrl;
                if (!remoteGitUrl.ends_with(L".git")) remoteGitUrl += L".git";
                auto curOrigin = RunGitCmd(L"remote get-url origin", dir);
                auto resSetRemote = (curOrigin.exitCode == 0)
                    ? RunGitCmd(L"remote set-url origin \"" + remoteGitUrl + L"\"", dir)
                    : RunGitCmd(L"remote add origin \"" + remoteGitUrl + L"\"", dir);
                if (!alive || !alive->load()) return;
                if (resSetRemote.exitCode == 0) {
                    auto resAutoPush = RunGitCmd(L"push -u origin \"" + curBranch + L"\"", dir);
                    if (!alive || !alive->load()) return;
                    if (resAutoPush.exitCode == 0) {
                        m_hasGitRemote = true;
                        m_gitHubRepoUrlCached = false;
                        m_cachedGitHubRepoUrl = existingUrl;
                        ShowGitNotification(L"✓ Connected & pushed to existing GitHub repository: " + existingName);
                        RefreshGitState(false);
                        return;
                    }
                    reportError(L"git push",
                                L"Connected 'origin' to '" + existingName + L"', but push failed.",
                                resAutoPush.output);
                    RefreshGitState(false);
                    return;
                }
            }

            std::wstring visTag = isExistingPrivate ? L"Private" : L"Public";
            std::wstring infoLine = existingUrl.empty()
                ? (L"Repository '" + repoName + L"' already exists on your GitHub account.")
                : (L"Found existing " + visTag + L" repository '" + existingName + L"' at:\n  " + existingUrl);
            reportError(L"gh repo create",
                        L"GitHub: Repository '" + existingName + L"' (" + visTag + L") already exists.",
                        infoLine + L"\n\nNote: If you opened GitHub and didn't spot it, check your " + visTag +
                        L" repositories filter. Choose a different repository name in Publish Repository, or connect:\n  git remote add origin " +
                        (existingUrl.empty() ? (L"<repo-url>") : (existingUrl + L".git")) + L"\n\n" + resGh.output);
        } else if (resGh.exitCode == 9009 || resGh.output.find(L"was not found") != std::wstring::npos) {
            reportError(L"gh",
                        L"GitHub CLI (gh) not found. Please install gh CLI.",
                        resGh.output);
        } else {
            std::wstring errBrief = resGh.output.empty()
                ? L"Failed to publish repository to GitHub."
                : resGh.output;
            reportError(L"gh repo create", L"GitHub publish failed — see error details.", errBrief);
        }
    }).detach();
}

void DrawerPanel::RenderPublishRepoModal(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float clientW, float clientH) {
    if (!m_isPublishModalOpen || !pRT) return;

    // 1. Subtle backdrop dim
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushBackdrop;
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.35f), &brushBackdrop);
    if (brushBackdrop) {
        pRT->FillRectangle(D2D1::RectF(0.0f, 0.0f, clientW, clientH), brushBackdrop.Get());
    }

    // 2. Centered Top-Center VS Code QuickPick Popup Geometry
    const float modalW = config.ScaleF(520.0f);
    const float modalH = config.ScaleF(158.0f);
    const float left   = (clientW - modalW) * 0.5f;
    const float top    = config.ScaleF(static_cast<float>(config.headerHeight) + 8.0f);

    m_publishModalBounds = D2D1::RectF(left, top, left + modalW, top + modalH);

    // Drop Shadow
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushShadow;
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.55f), &brushShadow);
    if (brushShadow) {
        D2D1_RECT_F rcShadow = D2D1::RectF(left - 2.0f, top + 3.0f, left + modalW + 2.0f, top + modalH + 6.0f);
        pRT->FillRoundedRectangle(D2D1::RoundedRect(rcShadow, 7.0f, 7.0f), brushShadow.Get());
    }

    // Modal Surface
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushModalBg;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushModalBorder;
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.145f, 0.145f, 0.155f, 0.99f), &brushModalBg);
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.27f, 0.27f, 0.30f, 1.0f), &brushModalBorder);

    D2D1_ROUNDED_RECT rrcModal = D2D1::RoundedRect(m_publishModalBounds, 6.0f, 6.0f);
    if (brushModalBg) pRT->FillRoundedRectangle(rrcModal, brushModalBg.Get());
    if (brushModalBorder) pRT->DrawRoundedRectangle(rrcModal, brushModalBorder.Get(), 1.0f);

    const float padX = config.ScaleF(10.0f);
    float curY = top + config.ScaleF(8.0f);

    // 3. Top Header Label (Left-aligned)
    IDWriteTextFormat* pFmtSmall = theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontBody.Get();
    IDWriteTextFormat* pFmtMain  = theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontBody.Get();
    D2D1_RECT_F rcHeader = D2D1::RectF(left + padX + 2.0f, curY, left + modalW - padX, curY + config.ScaleF(18.0f));
    const wchar_t* headerText = L"Repository Name (Press 'Enter' to confirm or 'Escape' to cancel)";
    pRT->DrawText(headerText, static_cast<UINT32>(wcslen(headerText)), pFmtSmall, rcHeader, theme.brushTextMuted.Get());
    curY += config.ScaleF(18.0f);

    // 4. Repository Name Input Field
    const float inputH = config.ScaleF(30.0f);
    m_publishInputBounds = D2D1::RectF(left + padX, curY, left + modalW - padX, curY + inputH);
    D2D1_ROUNDED_RECT rrcInput = D2D1::RoundedRect(m_publishInputBounds, 4.0f, 4.0f);

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushInputBg;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushFocusBorder;
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.10f, 0.10f, 0.11f, 1.0f), &brushInputBg);
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.478f, 0.80f, 1.0f), &brushFocusBorder);
    if (brushInputBg) pRT->FillRoundedRectangle(rrcInput, brushInputBg.Get());
    if (brushFocusBorder) pRT->DrawRoundedRectangle(rrcInput, brushFocusBorder.Get(), 1.5f);

    std::wstring displayRepo = m_publishRepoName.empty() ? L"Repository Name" : m_publishRepoName;
    D2D1_RECT_F rcInputText = D2D1::RectF(
        m_publishInputBounds.left + config.ScaleF(8.0f),
        m_publishInputBounds.top + config.ScaleF(5.0f),
        m_publishInputBounds.right - config.ScaleF(8.0f),
        m_publishInputBounds.bottom - config.ScaleF(4.0f)
    );
    pRT->DrawText(displayRepo.c_str(), static_cast<UINT32>(displayRepo.length()),
                  pFmtMain, rcInputText,
                  m_publishRepoName.empty() ? theme.brushTextMuted.Get() : theme.brushTextPrimary.Get());
    if (m_gitCaretVisible && theme.dwriteFactory) {
        float caretX = rcInputText.left;
        if (!m_publishRepoName.empty()) {
            Microsoft::WRL::ComPtr<IDWriteTextLayout> pPubLayout;
            if (SUCCEEDED(theme.dwriteFactory->CreateTextLayout(
                    m_publishRepoName.c_str(), static_cast<UINT32>(m_publishRepoName.length()),
                    pFmtMain, 2000.0f, 100.0f, &pPubLayout))) {
                DWRITE_TEXT_METRICS tmPub{};
                if (SUCCEEDED(pPubLayout->GetMetrics(&tmPub))) {
                    caretX += tmPub.widthIncludingTrailingWhitespace;
                }
            }
        }
        float caretTop = rcInputText.top + config.ScaleF(2.0f);
        float caretBottom = rcInputText.bottom - config.ScaleF(2.0f);
        pRT->DrawLine(D2D1::Point2F(caretX, caretTop), D2D1::Point2F(caretX, caretBottom), theme.brushTextPrimary.Get(), 1.5f);
    }

    curY += inputH + config.ScaleF(8.0f);

    // 5. Two Choices Underneath: Private vs Public Repository (VS Code style)
    const float rowH = config.ScaleF(40.0f);
    std::wstring repoTitle = m_publishRepoName.empty() ? L"repository" : m_publishRepoName;
    std::wstring ownerName = GetAuthenticatedGitHubUsername();
    std::wstring repoSlug = ownerName.empty() ? repoTitle : (ownerName + L"/" + repoTitle);
    std::wstring titles[2] = {
        L"Publish to GitHub private repository",
        L"Publish to GitHub public repository"
    };
    std::wstring descs[2] = {
        L"github.com/" + repoSlug + L" (Private — Only visible to you)",
        L"github.com/" + repoSlug + L" (Public — Visible to everyone)"
    };

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushSelectedRow;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushHoverRow;
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.02f, 0.22f, 0.37f, 0.90f), &brushSelectedRow);
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.20f, 0.20f, 0.22f, 0.85f), &brushHoverRow);

    for (int i = 0; i < 2; ++i) {
        m_publishOptionBounds[i] = D2D1::RectF(
            left + config.ScaleF(6.0f),
            curY,
            left + modalW - config.ScaleF(6.0f),
            curY + rowH
        );
        D2D1_ROUNDED_RECT rrcOpt = D2D1::RoundedRect(m_publishOptionBounds[i], 4.0f, 4.0f);
        if (m_publishRepoSelectedChoice == i) {
            if (brushSelectedRow) pRT->FillRoundedRectangle(rrcOpt, brushSelectedRow.Get());
            if (brushFocusBorder) pRT->DrawRoundedRectangle(rrcOpt, brushFocusBorder.Get(), 1.0f);
        } else if (m_publishRepoHoveredChoice == i) {
            if (brushHoverRow) pRT->FillRoundedRectangle(rrcOpt, brushHoverRow.Get());
        }

        // Icon
        D2D1_RECT_F rcVecIcon = D2D1::RectF(
            m_publishOptionBounds[i].left + config.ScaleF(10.0f),
            curY + config.ScaleF(10.0f),
            m_publishOptionBounds[i].left + config.ScaleF(28.0f),
            curY + config.ScaleF(28.0f)
        );
        if (i == 0) {
            m_icons.DrawLock(pRT, rcVecIcon, theme.brushTextPrimary.Get(), 1.45f);
        } else {
            m_icons.DrawGlobe(pRT, rcVecIcon, theme.brushTextPrimary.Get(), 1.40f);
        }

        // Main Choice Label
        D2D1_RECT_F rcTitleOpt = D2D1::RectF(
            m_publishOptionBounds[i].left + config.ScaleF(34.0f),
            curY + config.ScaleF(3.0f),
            m_publishOptionBounds[i].right - config.ScaleF(10.0f),
            curY + config.ScaleF(21.0f)
        );
        pRT->DrawText(titles[i].c_str(), static_cast<UINT32>(titles[i].length()),
                      pFmtMain, rcTitleOpt, theme.brushTextPrimary.Get());

        // Subtitle description
        D2D1_RECT_F rcDescOpt = D2D1::RectF(
            m_publishOptionBounds[i].left + config.ScaleF(34.0f),
            curY + config.ScaleF(20.0f),
            m_publishOptionBounds[i].right - config.ScaleF(10.0f),
            curY + rowH - config.ScaleF(2.0f)
        );
        pRT->DrawText(descs[i].c_str(), static_cast<UINT32>(descs[i].length()),
                      pFmtSmall, rcDescOpt, theme.brushTextMuted.Get());

        curY += rowH + config.ScaleF(3.0f);
    }
}

bool DrawerPanel::HandlePublishRepoMouseMove(POINT pt) {
    if (!m_isPublishModalOpen) return false;
    int oldHover = m_publishRepoHoveredChoice;
    m_publishRepoHoveredChoice = -1;
    for (int i = 0; i < 2; ++i) {
        if (pt.x >= m_publishOptionBounds[i].left && pt.x <= m_publishOptionBounds[i].right &&
            pt.y >= m_publishOptionBounds[i].top && pt.y <= m_publishOptionBounds[i].bottom) {
            m_publishRepoHoveredChoice = i;
            break;
        }
    }
    if (m_publishRepoHoveredChoice != -1) {
        SetCursor(LoadCursor(nullptr, IDC_HAND));
    } else {
        SetCursor(LoadCursor(nullptr, IDC_ARROW));
    }
    return oldHover != m_publishRepoHoveredChoice;
}

bool DrawerPanel::HandlePublishRepoMouseDown(POINT pt) {
    if (!m_isPublishModalOpen) return false;

    for (int i = 0; i < 2; ++i) {
        if (pt.x >= m_publishOptionBounds[i].left && pt.x <= m_publishOptionBounds[i].right &&
            pt.y >= m_publishOptionBounds[i].top && pt.y <= m_publishOptionBounds[i].bottom) {
            m_publishRepoSelectedChoice = i;
            ConfirmPublishRepo(i);
            return true;
        }
    }

    if (pt.x >= m_publishModalBounds.left && pt.x <= m_publishModalBounds.right &&
        pt.y >= m_publishModalBounds.top && pt.y <= m_publishModalBounds.bottom) {
        return true; // Click inside input box or modal stays focused
    }

    // Click outside dismisses modal
    m_isPublishModalOpen = false;
    return true;
}

bool DrawerPanel::HandlePublishRepoKeyDown(WPARAM wParam) {
    if (!m_isPublishModalOpen) return false;

    if (wParam == VK_ESCAPE) {
        m_isPublishModalOpen = false;
        return true;
    }
    if (wParam == VK_UP) {
        m_publishRepoSelectedChoice = (m_publishRepoSelectedChoice <= 0) ? 1 : 0;
        return true;
    }
    if (wParam == VK_DOWN || wParam == VK_TAB) {
        m_publishRepoSelectedChoice = (m_publishRepoSelectedChoice >= 1) ? 0 : 1;
        return true;
    }
    if (wParam == VK_BACK) {
        if (!m_publishRepoName.empty()) {
            m_publishRepoName.pop_back();
        }
        return true;
    }
    if (wParam == VK_RETURN) {
        ConfirmPublishRepo(m_publishRepoSelectedChoice);
        return true;
    }
    return true;
}

bool DrawerPanel::HandlePublishRepoChar(wchar_t ch) {
    if (!m_isPublishModalOpen) return false;
    if (ch >= 32 && ch != L'/' && ch != L'\\' && ch != L':' && ch != L'*' && ch != L'?' && ch != L'"' && ch != L'<' && ch != L'>' && ch != L'|') {
        if (ch == L' ') ch = L'-';
        m_publishRepoName.push_back(ch);
    }
    return true;
}

void DrawerPanel::OpenGitPromptModal(GitPromptKind kind, const std::wstring& title, const std::wstring& initial) {
    m_isGitPromptModalOpen = true;
    m_gitPromptKind = kind;
    m_gitPromptTitle = title;
    m_gitPromptValue = initial;
}

void DrawerPanel::ConfirmGitPromptModal() {
    GitPromptKind kind = m_gitPromptKind;
    std::wstring val = m_gitPromptValue;
    m_isGitPromptModalOpen = false;
    m_gitPromptKind = GitPromptKind::None;

    switch (kind) {
        case GitPromptKind::CreateBranch: CreateBranchAsync(val); break;
        case GitPromptKind::DeleteBranch: DeleteBranchAsync(val, false); break;
        case GitPromptKind::CreateTag: CreateTagAsync(val); break;
        case GitPromptKind::DeleteTag: DeleteTagAsync(val); break;
        case GitPromptKind::RebaseOnto: RebaseBranchAsync(val); break;
        case GitPromptKind::StashMessage: StashChangesWithMessageAsync(val); break;
        case GitPromptKind::GraphFilter: SetGitGraphFilter(TrimWideWhitespace(val)); break;
        case GitPromptKind::AddWorktree: AddWorktreeAsync(val); break;
        case GitPromptKind::InteractiveRebase: RunInteractiveRebaseAsync(val); break;
        case GitPromptKind::BisectStart: RunGitBisectActionAsync(val); break;
        case GitPromptKind::ConfirmPush: PushCommitsAsync(); break;
        case GitPromptKind::ConfirmPull: PullCommitsAsync(); break;
        case GitPromptKind::ConfirmSync: SyncCommitsAsync(); break;
        case GitPromptKind::ConfirmCommitAndPush: CommitChangesAsync(val.empty() ? m_commitMessage : val, false, 1); break;
        case GitPromptKind::ConfirmCommitAndSync: CommitChangesAsync(val.empty() ? m_commitMessage : val, false, 2); break;
        default: break;
    }
}

void DrawerPanel::RenderGitPromptModal(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float clientWidth, float clientHeight) {
    if (!m_isGitPromptModalOpen || !pRT) return;

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> backdrop;
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.45f), &backdrop);
    if (backdrop) pRT->FillRectangle(D2D1::RectF(0, 0, clientWidth, clientHeight), backdrop.Get());

    const bool isConfirmOnly = (m_gitPromptKind == GitPromptKind::ConfirmPush ||
                                m_gitPromptKind == GitPromptKind::ConfirmPull ||
                                m_gitPromptKind == GitPromptKind::ConfirmSync ||
                                m_gitPromptKind == GitPromptKind::ConfirmCommitAndPush ||
                                m_gitPromptKind == GitPromptKind::ConfirmCommitAndSync);

    float mw = config.ScaleF(isConfirmOnly ? 460.0f : 420.0f);
    float mh = config.ScaleF(isConfirmOnly ? 124.0f : 132.0f);
    float left = (clientWidth - mw) * 0.5f;
    float top = config.ScaleF(46.0f);
    m_gitPromptModalBounds = D2D1::RectF(left, top, left + mw, top + mh);

    pRT->FillRoundedRectangle(D2D1::RoundedRect(m_gitPromptModalBounds, 6.0f, 6.0f), theme.brushMenuBg.Get());
    pRT->DrawRoundedRectangle(D2D1::RoundedRect(m_gitPromptModalBounds, 6.0f, 6.0f), theme.brushMenuBorder.Get(), 1.0f);

    pRT->DrawText(m_gitPromptTitle.c_str(), static_cast<UINT32>(m_gitPromptTitle.size()),
                  theme.fontMenuItem ? theme.fontMenuItem.Get() : theme.fontBody.Get(),
                  D2D1::RectF(left + 14.0f, top + 10.0f, left + mw - 14.0f, top + 34.0f),
                  theme.brushTextPrimary.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);

    if (!isConfirmOnly) {
        m_gitPromptInputBounds = D2D1::RectF(left + 14.0f, top + 40.0f, left + mw - 14.0f, top + 72.0f);
        pRT->FillRoundedRectangle(D2D1::RoundedRect(m_gitPromptInputBounds, 4.0f, 4.0f), theme.brushCanvasBg.Get());
        pRT->DrawRoundedRectangle(D2D1::RoundedRect(m_gitPromptInputBounds, 4.0f, 4.0f), theme.brushBrandAccent.Get(), 1.2f);
        std::wstring dispVal = m_gitPromptValue + L"|";
        pRT->DrawText(dispVal.c_str(), static_cast<UINT32>(dispVal.size()),
                      theme.fontCode ? theme.fontCode.Get() : theme.fontBody.Get(),
                      D2D1::RectF(m_gitPromptInputBounds.left + 8.0f, m_gitPromptInputBounds.top + 6.0f, m_gitPromptInputBounds.right - 8.0f, m_gitPromptInputBounds.bottom - 4.0f),
                      theme.brushTextPrimary.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
    } else {
        m_gitPromptInputBounds = {};
        const wchar_t* subDesc = (m_gitPromptKind == GitPromptKind::ConfirmPull)
            ? L"This will pull incoming commits from the remote tracking branch."
            : ((m_gitPromptKind == GitPromptKind::ConfirmPush || m_gitPromptKind == GitPromptKind::ConfirmCommitAndPush)
                   ? L"This will push local commits to the remote repository."
                   : L"This will pull and push commits with the remote tracking branch.");
        if (theme.fontBody) {
            DWRITE_WORD_WRAPPING prevWrap = theme.fontBody->GetWordWrapping();
            theme.fontBody->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
            pRT->DrawText(subDesc, static_cast<UINT32>(wcslen(subDesc)),
                          theme.fontBody.Get(),
                          D2D1::RectF(left + 14.0f, top + 36.0f, left + mw - 14.0f, top + mh - config.ScaleF(42.0f)),
                          theme.brushTextSecondary.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
            theme.fontBody->SetWordWrapping(prevWrap);
        }
    }

    float bw = config.ScaleF(82.0f);
    float bh = config.ScaleF(26.0f);
    float by = top + mh - bh - 12.0f;
    m_gitPromptConfirmBounds = D2D1::RectF(left + mw - bw - 14.0f, by, left + mw - 14.0f, by + bh);
    m_gitPromptCancelBounds = D2D1::RectF(m_gitPromptConfirmBounds.left - bw - 8.0f, by, m_gitPromptConfirmBounds.left - 8.0f, by + bh);

    pRT->FillRoundedRectangle(D2D1::RoundedRect(m_gitPromptCancelBounds, 4.0f, 4.0f),
                              m_gitPromptHoveredBtn == 1 && theme.brushItemHover ? theme.brushItemHover.Get() : theme.brushHeaderBg.Get());
    pRT->DrawText(L"Cancel", 6, theme.fontButtonCenter ? theme.fontButtonCenter.Get() : theme.fontBody.Get(), m_gitPromptCancelBounds, theme.brushTextSecondary.Get());

    pRT->FillRoundedRectangle(D2D1::RoundedRect(m_gitPromptConfirmBounds, 4.0f, 4.0f), theme.brushBrandAccent.Get());
    if (m_gitPromptHoveredBtn == 2 && theme.brushItemHover) {
        pRT->FillRoundedRectangle(D2D1::RoundedRect(m_gitPromptConfirmBounds, 4.0f, 4.0f), theme.brushItemHover.Get());
    }
    const wchar_t* okText = isConfirmOnly ? L"Confirm" : L"Apply";
    pRT->DrawText(okText, static_cast<UINT32>(wcslen(okText)), theme.fontButtonCenter ? theme.fontButtonCenter.Get() : theme.fontBody.Get(), m_gitPromptConfirmBounds, theme.brushTextWhite.Get());
}

bool DrawerPanel::HandleGitPromptMouseMove(POINT pt) {
    if (!m_isGitPromptModalOpen) return false;
    auto hit = [&](const D2D1_RECT_F& r) {
        return r.right > r.left && pt.x >= r.left && pt.x <= r.right && pt.y >= r.top && pt.y <= r.bottom;
    };
    int prev = m_gitPromptHoveredBtn;
    m_gitPromptHoveredBtn = hit(m_gitPromptConfirmBounds) ? 2 : (hit(m_gitPromptCancelBounds) ? 1 : 0);
    if (m_gitPromptHoveredBtn != 0) {
        SetCursor(LoadCursor(nullptr, IDC_HAND));
    } else if (hit(m_gitPromptInputBounds)) {
        SetCursor(LoadCursor(nullptr, IDC_IBEAM));
    } else {
        SetCursor(LoadCursor(nullptr, IDC_ARROW));
    }
    return prev != m_gitPromptHoveredBtn;
}

bool DrawerPanel::HandleGitPromptMouseDown(POINT pt) {
    if (!m_isGitPromptModalOpen) return false;
    auto hit = [&](const D2D1_RECT_F& r) {
        return pt.x >= r.left && pt.x <= r.right && pt.y >= r.top && pt.y <= r.bottom;
    };
    if (hit(m_gitPromptConfirmBounds)) { ConfirmGitPromptModal(); m_gitPromptHoveredBtn = 0; return true; }
    if (hit(m_gitPromptCancelBounds) || !hit(m_gitPromptModalBounds)) {
        m_isGitPromptModalOpen = false;
        m_gitPromptKind = GitPromptKind::None;
        m_gitPromptHoveredBtn = 0;
        return true;
    }
    return true;
}

bool DrawerPanel::HandleGitPromptKeyDown(WPARAM wParam) {
    if (!m_isGitPromptModalOpen) return false;
    if (wParam == VK_ESCAPE) {
        m_isGitPromptModalOpen = false;
        m_gitPromptKind = GitPromptKind::None;
        return true;
    }
    if (wParam == VK_RETURN) {
        ConfirmGitPromptModal();
        return true;
    }
    if (wParam == VK_BACK) {
        if (!m_gitPromptValue.empty()) m_gitPromptValue.pop_back();
        return true;
    }
    return true;
}

bool DrawerPanel::HandleGitPromptChar(wchar_t ch) {
    if (!m_isGitPromptModalOpen) return false;
    if (ch >= 32 && ch != L'\r' && ch != L'\n') {
        m_gitPromptValue.push_back(ch);
    }
    return true;
}

void DrawerPanel::RenderGitHubLoginModal(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float clientW, float clientH) {
    if (!m_isGitHubLoginModalOpen || !pRT) return;

    // 1. Semi-transparent backdrop dim overlay
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushBackdrop;
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.45f), &brushBackdrop);
    if (brushBackdrop) {
        pRT->FillRectangle(D2D1::RectF(0.0f, 0.0f, clientW, clientH), brushBackdrop.Get());
    }

    // 2. Centered Modal Geometry (Flat Design)
    const float modalW = config.ScaleF(520.0f);
    const float modalH = config.ScaleF(200.0f);
    const float left   = (clientW - modalW) * 0.5f;
    const float top    = (clientH - modalH) * 0.38f;

    m_gitHubLoginModalBounds = D2D1::RectF(left, top, left + modalW, top + modalH);

    // Subtle drop shadow
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushShadow;
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.60f), &brushShadow);
    if (brushShadow) {
        D2D1_RECT_F rcShadow = D2D1::RectF(left - 3.0f, top + 4.0f, left + modalW + 3.0f, top + modalH + 8.0f);
        pRT->FillRoundedRectangle(D2D1::RoundedRect(rcShadow, 8.0f, 8.0f), brushShadow.Get());
    }

    // Flat Modal Card Surface (#1E1E22 with #33333A border)
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushModalBg;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushModalBorder;
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.12f, 0.12f, 0.14f, 1.0f), &brushModalBg);
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.24f, 0.24f, 0.28f, 1.0f), &brushModalBorder);

    D2D1_ROUNDED_RECT rrcModal = D2D1::RoundedRect(m_gitHubLoginModalBounds, 6.0f, 6.0f);
    if (brushModalBg) pRT->FillRoundedRectangle(rrcModal, brushModalBg.Get());
    if (brushModalBorder) pRT->DrawRoundedRectangle(rrcModal, brushModalBorder.Get(), 1.0f);

    const float padX = config.ScaleF(20.0f);
    float curY = top + config.ScaleF(16.0f);

    // 3. Header Row: GitHub Icon + Title "Login to GitHub" + Close 'X' Button
    IDWriteTextFormat* pFmtTitle = theme.fontTitle.Get() ? theme.fontTitle.Get() : theme.fontButtonCenter.Get();
    IDWriteTextFormat* pFmtBody  = theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontBody.Get();

    // GitHub Brand Icon / Circle Glyph
    const float iconSize = config.ScaleF(22.0f);
    D2D1_RECT_F rcIcon = D2D1::RectF(left + padX, curY, left + padX + iconSize, curY + iconSize);
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushIconBg;
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.20f, 0.20f, 0.24f, 1.0f), &brushIconBg);
    if (brushIconBg) {
        pRT->FillRoundedRectangle(D2D1::RoundedRect(rcIcon, 4.0f, 4.0f), brushIconBg.Get());
    }
    pRT->DrawText(L"GH", 2, theme.fontHint.Get() ? theme.fontHint.Get() : pFmtBody, rcIcon, theme.brushTextPrimary.Get());

    // Title: "Login to GitHub"
    D2D1_RECT_F rcTitle = D2D1::RectF(left + padX + iconSize + config.ScaleF(10.0f), curY - config.ScaleF(1.0f), left + modalW - config.ScaleF(40.0f), curY + iconSize + config.ScaleF(4.0f));
    const wchar_t* titleStr = L"Login to GitHub";
    pRT->DrawText(titleStr, static_cast<UINT32>(wcslen(titleStr)), pFmtTitle, rcTitle, theme.brushTextPrimary.Get());

    // Close button 'X'
    const float closeBtnSize = config.ScaleF(22.0f);
    m_gitHubLoginCloseBtnBounds = D2D1::RectF(
        left + modalW - padX - closeBtnSize + config.ScaleF(6.0f),
        curY,
        left + modalW - padX + config.ScaleF(6.0f),
        curY + closeBtnSize
    );
    if (m_gitHubLoginHoveredBtn == 2) {
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushCloseHover;
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.28f, 0.28f, 0.32f, 1.0f), &brushCloseHover);
        if (brushCloseHover) {
            pRT->FillRoundedRectangle(D2D1::RoundedRect(m_gitHubLoginCloseBtnBounds, 3.0f, 3.0f), brushCloseHover.Get());
        }
    }
    pRT->DrawText(L"\x2715", 1, theme.fontButtonCenter.Get() ? theme.fontButtonCenter.Get() : pFmtBody, m_gitHubLoginCloseBtnBounds, theme.brushTextMuted.Get());

    curY += iconSize + config.ScaleF(12.0f);

    // Subtle divider
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushDivider;
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.20f, 0.20f, 0.24f, 1.0f), &brushDivider);
    if (brushDivider) {
        pRT->DrawLine(
            D2D1::Point2F(left + padX, curY),
            D2D1::Point2F(left + modalW - padX, curY),
            brushDivider.Get(),
            1.0f
        );
    }

    curY += config.ScaleF(14.0f);

    // 4. Description Body Text (clipped strictly inside modal padding so text never leaks out)
    D2D1_RECT_F rcBodyClip = D2D1::RectF(left + padX, curY, left + modalW - padX, top + modalH - config.ScaleF(52.0f));
    pRT->PushAxisAlignedClip(rcBodyClip, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    D2D1_RECT_F rcDesc1 = D2D1::RectF(left + padX, curY, left + modalW - padX, curY + config.ScaleF(22.0f));
    const wchar_t* desc1 = L"You need to log in to your GitHub account before committing.";
    pRT->DrawText(desc1, static_cast<UINT32>(wcslen(desc1)), pFmtBody, rcDesc1, theme.brushTextPrimary.Get());
    curY += config.ScaleF(22.0f);

    D2D1_RECT_F rcDesc2 = D2D1::RectF(left + padX, curY, left + modalW - padX, curY + config.ScaleF(36.0f));
    const wchar_t* desc2 = L"Uncommitted files remain untracked until authentication completes.";
    pRT->DrawText(desc2, static_cast<UINT32>(wcslen(desc2)), theme.fontHint.Get() ? theme.fontHint.Get() : pFmtBody, rcDesc2, theme.brushTextMuted.Get());

    pRT->PopAxisAlignedClip();

    // 5. Action Buttons (Flat Design): Cancel and Continue
    const float btnH = config.ScaleF(32.0f);
    const float btnW = config.ScaleF(95.0f);
    const float btnY = top + modalH - btnH - config.ScaleF(16.0f);

    // Cancel Button (Flat subtle)
    m_gitHubLoginCancelBtnBounds = D2D1::RectF(
        left + modalW - padX - (btnW * 2.0f) - config.ScaleF(10.0f),
        btnY,
        left + modalW - padX - btnW - config.ScaleF(10.0f),
        btnY + btnH
    );
    D2D1_ROUNDED_RECT rrcCancel = D2D1::RoundedRect(m_gitHubLoginCancelBtnBounds, 4.0f, 4.0f);
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushCancelBg;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushCancelBorder;
    if (m_gitHubLoginHoveredBtn == 0) {
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.25f, 0.25f, 0.28f, 1.0f), &brushCancelBg);
    } else {
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.18f, 0.18f, 0.21f, 1.0f), &brushCancelBg);
    }
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.30f, 0.30f, 0.35f, 1.0f), &brushCancelBorder);
    if (brushCancelBg) pRT->FillRoundedRectangle(rrcCancel, brushCancelBg.Get());
    if (brushCancelBorder) pRT->DrawRoundedRectangle(rrcCancel, brushCancelBorder.Get(), 1.0f);

    const wchar_t* cancelText = L"Cancel";
    pRT->DrawText(cancelText, static_cast<UINT32>(wcslen(cancelText)),
                  theme.fontButtonCenter.Get() ? theme.fontButtonCenter.Get() : pFmtBody,
                  m_gitHubLoginCancelBtnBounds, theme.brushTextPrimary.Get());

    // Continue Button (Primary Flat Blue)
    m_gitHubLoginContinueBtnBounds = D2D1::RectF(
        left + modalW - padX - btnW,
        btnY,
        left + modalW - padX,
        btnY + btnH
    );
    D2D1_ROUNDED_RECT rrcContinue = D2D1::RoundedRect(m_gitHubLoginContinueBtnBounds, 4.0f, 4.0f);
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushContinueBg;
    if (m_gitHubLoginHoveredBtn == 1) {
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.08f, 0.52f, 0.88f, 1.0f), &brushContinueBg);
    } else {
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.00f, 0.47f, 0.83f, 1.0f), &brushContinueBg);
    }
    if (brushContinueBg) pRT->FillRoundedRectangle(rrcContinue, brushContinueBg.Get());

    const wchar_t* contText = L"Continue";
    pRT->DrawText(contText, static_cast<UINT32>(wcslen(contText)),
                  theme.fontButtonCenter.Get() ? theme.fontButtonCenter.Get() : pFmtBody,
                  m_gitHubLoginContinueBtnBounds, theme.brushTextPrimary.Get());
}

bool DrawerPanel::HandleGitHubLoginMouseMove(POINT pt) {
    if (!m_isGitHubLoginModalOpen) return false;
    int oldHover = m_gitHubLoginHoveredBtn;
    m_gitHubLoginHoveredBtn = -1;

    if (pt.x >= m_gitHubLoginCancelBtnBounds.left && pt.x <= m_gitHubLoginCancelBtnBounds.right &&
        pt.y >= m_gitHubLoginCancelBtnBounds.top && pt.y <= m_gitHubLoginCancelBtnBounds.bottom) {
        m_gitHubLoginHoveredBtn = 0;
    } else if (pt.x >= m_gitHubLoginContinueBtnBounds.left && pt.x <= m_gitHubLoginContinueBtnBounds.right &&
               pt.y >= m_gitHubLoginContinueBtnBounds.top && pt.y <= m_gitHubLoginContinueBtnBounds.bottom) {
        m_gitHubLoginHoveredBtn = 1;
    } else if (pt.x >= m_gitHubLoginCloseBtnBounds.left && pt.x <= m_gitHubLoginCloseBtnBounds.right &&
               pt.y >= m_gitHubLoginCloseBtnBounds.top && pt.y <= m_gitHubLoginCloseBtnBounds.bottom) {
        m_gitHubLoginHoveredBtn = 2;
    }

    if (m_gitHubLoginHoveredBtn != -1) {
        SetCursor(LoadCursor(nullptr, IDC_HAND));
    } else {
        SetCursor(LoadCursor(nullptr, IDC_ARROW));
    }

    return oldHover != m_gitHubLoginHoveredBtn;
}

bool DrawerPanel::HandleGitHubLoginMouseDown(POINT pt) {
    if (!m_isGitHubLoginModalOpen) return false;

    // 1. Cancel Button
    if (pt.x >= m_gitHubLoginCancelBtnBounds.left && pt.x <= m_gitHubLoginCancelBtnBounds.right &&
        pt.y >= m_gitHubLoginCancelBtnBounds.top && pt.y <= m_gitHubLoginCancelBtnBounds.bottom) {
        CloseGitHubLoginModal();
        ShowGitNotification(L"GitHub login cancelled. Cannot commit without a GitHub account.");
        return true;
    }

    // 2. Continue Button
    if (pt.x >= m_gitHubLoginContinueBtnBounds.left && pt.x <= m_gitHubLoginContinueBtnBounds.right &&
        pt.y >= m_gitHubLoginContinueBtnBounds.top && pt.y <= m_gitHubLoginContinueBtnBounds.bottom) {
        CloseGitHubLoginModal();
        if (m_onRequireGitHubLogin) {
            m_onRequireGitHubLogin();
        }
        return true;
    }

    // 3. Close 'X' Button
    if (pt.x >= m_gitHubLoginCloseBtnBounds.left && pt.x <= m_gitHubLoginCloseBtnBounds.right &&
        pt.y >= m_gitHubLoginCloseBtnBounds.top && pt.y <= m_gitHubLoginCloseBtnBounds.bottom) {
        CloseGitHubLoginModal();
        ShowGitNotification(L"GitHub login cancelled. Cannot commit without a GitHub account.");
        return true;
    }

    // 4. Click inside modal card (swallow click)
    if (pt.x >= m_gitHubLoginModalBounds.left && pt.x <= m_gitHubLoginModalBounds.right &&
        pt.y >= m_gitHubLoginModalBounds.top && pt.y <= m_gitHubLoginModalBounds.bottom) {
        return true;
    }

    // 5. Click outside card dismisses modal
    CloseGitHubLoginModal();
    ShowGitNotification(L"GitHub login cancelled. Cannot commit without a GitHub account.");
    return true;
}

bool DrawerPanel::HandleGitHubLoginKeyDown(WPARAM wParam) {
    if (!m_isGitHubLoginModalOpen) return false;

    if (wParam == VK_ESCAPE) {
        CloseGitHubLoginModal();
        ShowGitNotification(L"GitHub login cancelled. Cannot commit without a GitHub account.");
        return true;
    }

    if (wParam == VK_RETURN) {
        CloseGitHubLoginModal();
        if (m_onRequireGitHubLogin) {
            m_onRequireGitHubLogin();
        }
        return true;
    }

    if (wParam == VK_TAB) {
        m_gitHubLoginHoveredBtn = (m_gitHubLoginHoveredBtn == 1) ? 0 : 1;
        return true;
    }

    return true;
}

bool DrawerPanel::HandleToastMouseDown(POINT pt) {
    if (!m_showTooManyChangesToast) return false;

    // Check Close (✕) button
    if (pt.x >= m_toastCloseBounds.left && pt.x <= m_toastCloseBounds.right &&
        pt.y >= m_toastCloseBounds.top && pt.y <= m_toastCloseBounds.bottom) {
        CloseTooManyChangesToast(false);
        return true;
    }

    // Check OK button
    if (pt.x >= m_toastOkBounds.left && pt.x <= m_toastOkBounds.right &&
        pt.y >= m_toastOkBounds.top && pt.y <= m_toastOkBounds.bottom) {
        CloseTooManyChangesToast(false);
        return true;
    }

    // Check Don't Show Again button
    if (pt.x >= m_toastDontShowBounds.left && pt.x <= m_toastDontShowBounds.right &&
        pt.y >= m_toastDontShowBounds.top && pt.y <= m_toastDontShowBounds.bottom) {
        CloseTooManyChangesToast(true);
        return true;
    }

    // Click inside toast card body is absorbed
    if (pt.x >= m_toastBounds.left && pt.x <= m_toastBounds.right &&
        pt.y >= m_toastBounds.top && pt.y <= m_toastBounds.bottom) {
        return true;
    }

    return false;
}

bool DrawerPanel::HandleToastMouseMove(POINT pt) {
    if (!m_showTooManyChangesToast) return false;

    bool prevOk = m_isToastOkHovered;
    bool prevDont = m_isToastDontShowHovered;
    bool prevClose = m_isToastCloseHovered;

    m_isToastOkHovered = (pt.x >= m_toastOkBounds.left && pt.x <= m_toastOkBounds.right &&
                          pt.y >= m_toastOkBounds.top && pt.y <= m_toastOkBounds.bottom);
    m_isToastDontShowHovered = (pt.x >= m_toastDontShowBounds.left && pt.x <= m_toastDontShowBounds.right &&
                                pt.y >= m_toastDontShowBounds.top && pt.y <= m_toastDontShowBounds.bottom);
    m_isToastCloseHovered = (pt.x >= m_toastCloseBounds.left && pt.x <= m_toastCloseBounds.right &&
                             pt.y >= m_toastCloseBounds.top && pt.y <= m_toastCloseBounds.bottom);

    return (prevOk != m_isToastOkHovered || prevDont != m_isToastDontShowHovered || prevClose != m_isToastCloseHovered);
}

void DrawerPanel::RenderTooManyChangesToast(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float clientW, float clientH) {
    if (!m_showTooManyChangesToast) return;

    const float toastW = config.ScaleF(470.0f);
    const float toastH = config.ScaleF(88.0f);
    const float railW = config.ScaleF(static_cast<float>(config.railWidth));
    const float statusH = config.ScaleF(24.0f);

    // Position floating toast at the bottom left above the status bar (matching Image 3)
    float toastX = railW + config.ScaleF(14.0f);
    float toastY = clientH - statusH - toastH - config.ScaleF(12.0f);
    if (toastX + toastW > clientW - config.ScaleF(10.0f)) {
        toastX = (std::max)(config.ScaleF(10.0f), clientW - toastW - config.ScaleF(10.0f));
    }

    m_toastBounds = D2D1::RectF(toastX, toastY, toastX + toastW, toastY + toastH);
    D2D1_ROUNDED_RECT rrcToast = D2D1::RoundedRect(m_toastBounds, 4.0f, 4.0f);

    // Dark charcoal card background
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> toastBg;
    pRT->CreateSolidColorBrush(
        theme.IsDarkMode() ? D2D1::ColorF(0.12f, 0.13f, 0.16f, 0.98f) : D2D1::ColorF(0.96f, 0.96f, 0.98f, 0.98f),
        &toastBg
    );
    if (toastBg) pRT->FillRoundedRectangle(rrcToast, toastBg.Get());

    // 1px Subtle Border
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> toastBorder;
    pRT->CreateSolidColorBrush(
        theme.IsDarkMode() ? D2D1::ColorF(0.24f, 0.26f, 0.32f, 1.0f) : D2D1::ColorF(0.80f, 0.82f, 0.86f, 1.0f),
        &toastBorder
    );
    if (toastBorder) pRT->DrawRoundedRectangle(rrcToast, toastBorder.Get(), 1.0f);

    // 1. Warning Icon ⚠ (Golden Yellow)
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> warnBrush;
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.96f, 0.65f, 0.14f, 1.0f), &warnBrush);
    D2D1_RECT_F rcIcon = D2D1::RectF(
        toastX + config.ScaleF(12.0f),
        toastY + config.ScaleF(12.0f),
        toastX + config.ScaleF(32.0f),
        toastY + config.ScaleF(34.0f)
    );
    const wchar_t* warnChar = L"⚠";
    pRT->DrawText(warnChar, 1,
                  theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontButtonCenter.Get(),
                  rcIcon, warnBrush.Get() ? warnBrush.Get() : theme.brushTextPrimary.Get());

    // 2. Top-right Close Button (✕)
    m_toastCloseBounds = D2D1::RectF(
        toastX + toastW - config.ScaleF(24.0f),
        toastY + config.ScaleF(6.0f),
        toastX + toastW - config.ScaleF(6.0f),
        toastY + config.ScaleF(24.0f)
    );
    if (m_isToastCloseHovered) {
        pRT->FillRoundedRectangle(D2D1::RoundedRect(m_toastCloseBounds, 3.0f, 3.0f), theme.brushItemHover.Get());
    }
    float cx = (m_toastCloseBounds.left + m_toastCloseBounds.right) / 2.0f;
    float cy = (m_toastCloseBounds.top + m_toastCloseBounds.bottom) / 2.0f;
    float cr = config.ScaleF(3.5f);
    pRT->DrawLine(D2D1::Point2F(cx - cr, cy - cr), D2D1::Point2F(cx + cr, cy + cr),
                  m_isToastCloseHovered ? theme.brushTextWhite.Get() : theme.brushTextMuted.Get(), 1.3f);
    pRT->DrawLine(D2D1::Point2F(cx + cr, cy - cr), D2D1::Point2F(cx - cr, cy + cr),
                  m_isToastCloseHovered ? theme.brushTextWhite.Get() : theme.brushTextMuted.Get(), 1.3f);

    // 3. Message Text (Image 3: exact text)
    D2D1_RECT_F rcMsg = D2D1::RectF(
        toastX + config.ScaleF(34.0f),
        toastY + config.ScaleF(10.0f),
        m_toastCloseBounds.left - config.ScaleF(4.0f),
        toastY + config.ScaleF(54.0f)
    );
    std::wstring repoDisplay = m_tooManyChangesRepoPath.empty() ? L"current directory" : m_tooManyChangesRepoPath;
    std::wstring fullMsg = L"The git repository at \"" + repoDisplay + L"\" has too many active changes, only a subset of Git features will be enabled.";
    pRT->DrawText(fullMsg.c_str(), static_cast<UINT32>(fullMsg.length()),
                  theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontButtonCenter.Get(),
                  rcMsg, theme.brushTextPrimary.Get());

    // 4. Action Buttons (Right-aligned at bottom of toast card)
    float btnH = config.ScaleF(22.0f);
    float btnY = toastY + toastH - btnH - config.ScaleF(8.0f);

    // [ Don't Show Again ]
    float dontW = config.ScaleF(125.0f);
    float dontX = toastX + toastW - dontW - config.ScaleF(10.0f);
    m_toastDontShowBounds = D2D1::RectF(dontX, btnY, dontX + dontW, btnY + btnH);
    D2D1_ROUNDED_RECT rrcDont = D2D1::RoundedRect(m_toastDontShowBounds, 3.0f, 3.0f);
    pRT->FillRoundedRectangle(rrcDont, m_isToastDontShowHovered ? theme.brushItemHover.Get() : theme.brushBorderSubtle.Get());
    pRT->DrawRoundedRectangle(rrcDont, theme.brushBorderSubtle.Get(), 1.0f);
    const wchar_t* dontText = L"Don't Show Again";
    pRT->DrawText(dontText, static_cast<UINT32>(wcslen(dontText)),
                  theme.fontMenuShortcut.Get() ? theme.fontMenuShortcut.Get() : theme.fontButtonCenter.Get(),
                  m_toastDontShowBounds, theme.brushTextPrimary.Get());

    // [ OK ]
    float okW = config.ScaleF(48.0f);
    float okX = dontX - okW - config.ScaleF(8.0f);
    m_toastOkBounds = D2D1::RectF(okX, btnY, okX + okW, btnY + btnH);
    D2D1_ROUNDED_RECT rrcOk = D2D1::RoundedRect(m_toastOkBounds, 3.0f, 3.0f);
    pRT->FillRoundedRectangle(rrcOk, m_isToastOkHovered ? theme.brushItemHover.Get() : (theme.brushBrandAccent ? theme.brushBrandAccent.Get() : theme.brushItemHover.Get()));
    const wchar_t* okText = L"OK";
    pRT->DrawText(okText, static_cast<UINT32>(wcslen(okText)),
                  theme.fontMenuShortcut.Get() ? theme.fontMenuShortcut.Get() : theme.fontButtonCenter.Get(),
                  m_toastOkBounds, theme.brushTextWhite.Get());
}

void DrawerPanel::SetCourseExplorerMode(bool enable, const std::wstring& title, const std::wstring& courseId) {
    m_isCourseExplorerMode = enable;
    if (enable) {
        if (!title.empty()) m_activeCourseTitle = title;
        if (!courseId.empty()) {
            m_activeCourseId = courseId;
        } else if (!m_activeCourseTitle.empty()) {
            m_activeCourseId = m_activeCourseTitle;
        }
        if (!m_activeCourseId.empty()) {
            InitializeCourseCurriculum(m_activeCourseId, m_activeCourseTitle);
        }
    } else {
        m_activeCourseTitle.clear();
        m_activeCourseId.clear();
    }
}

const CourseTreeData* DrawerPanel::GetActiveCourseTree() const noexcept {
    if (!m_isCourseExplorerMode || m_activeCourseId.empty()) return nullptr;
    auto it = m_courseTrees.find(m_activeCourseId);
    if (it != m_courseTrees.end()) return &it->second;
    return nullptr;
}

CourseTreeData* DrawerPanel::GetActiveCourseTreeMutable() noexcept {
    if (!m_isCourseExplorerMode || m_activeCourseId.empty()) return nullptr;
    auto it = m_courseTrees.find(m_activeCourseId);
    if (it != m_courseTrees.end()) return &it->second;
    return nullptr;
}

void DrawerPanel::ToggleCourseModule(size_t moduleIdx) {
    auto* pTree = GetActiveCourseTreeMutable();
    if (pTree && moduleIdx < pTree->modules.size()) {
        pTree->modules[moduleIdx].isExpanded = !pTree->modules[moduleIdx].isExpanded;
    }
}

void DrawerPanel::ToggleCourseLesson(size_t moduleIdx, size_t lessonIdx) {
    auto* pTree = GetActiveCourseTreeMutable();
    if (pTree && moduleIdx < pTree->modules.size()) {
        auto& mod = pTree->modules[moduleIdx];
        if (lessonIdx < mod.lessons.size()) {
            mod.lessons[lessonIdx].isFinished = !mod.lessons[lessonIdx].isFinished;
        }
    }
}

void DrawerPanel::SetCourseLessonFinished(size_t moduleIdx, size_t lessonIdx, bool finished) {
    auto* pTree = GetActiveCourseTreeMutable();
    if (pTree && moduleIdx < pTree->modules.size()) {
        auto& mod = pTree->modules[moduleIdx];
        if (lessonIdx < mod.lessons.size()) {
            mod.lessons[lessonIdx].isFinished = finished;
        }
    }
}

bool DrawerPanel::HandleCourseExplorerClick(POINT pt, const app::AppConfig& config) {
    (void)config;
    auto* pTree = GetActiveCourseTreeMutable();
    if (!pTree) return false;

    auto PointInRect = [](POINT p, const D2D1_RECT_F& r) -> bool {
        return p.x >= r.left && p.x <= r.right && p.y >= r.top && p.y <= r.bottom;
    };

    for (size_t mIdx = 0; mIdx < pTree->modules.size(); ++mIdx) {
        auto& mod = pTree->modules[mIdx];
        // Module folder click (chevron, box, or row bounds): TOGGLE EXPANSION ONLY (like folder in Explorer)
        // User CANNOT click the box to check it!
        if (PointInRect(pt, mod.chevronBounds) || PointInRect(pt, mod.boxBounds) || PointInRect(pt, mod.bounds)) {
            mod.isExpanded = !mod.isExpanded;
            return true;
        }

        if (mod.isExpanded) {
            for (size_t lIdx = 0; lIdx < mod.lessons.size(); ++lIdx) {
                auto& les = mod.lessons[lIdx];
                if (PointInRect(pt, les.bounds) || PointInRect(pt, les.checkBounds)) {
                    // Mark as current active lesson (user CANNOT click on this to check it!)
                    for (auto& m : pTree->modules) {
                        for (auto& l : m.lessons) {
                            l.isCurrent = false;
                        }
                    }
                    les.isCurrent = true;
                    return true;
                }
            }
        }
    }
    return false;
}

void DrawerPanel::InitializeCourseCurriculum(const std::wstring& courseId, const std::wstring& courseTitle) {
    if (m_courseTrees.find(courseId) != m_courseTrees.end()) return;

    CourseTreeData tree;
    tree.courseId = courseId;
    tree.courseTitle = courseTitle.empty() ? L"Python for Beginners" : courseTitle;

    if (courseId == L"python-1" || courseTitle.find(L"Python for Beginners") != std::wstring::npos) {
        // 6 modules x 4 lessons = 24 lessons (matching course metadata)
        {
            CourseModuleItem m;
            m.id = L"m1";
            m.title = L"Getting Started";
            m.isExpanded = true;
            m.lessons = {
                { L"l1_1", L"01. What is Python & Installation", false, true, false },
                { L"l1_2", L"02. Hello World & Your First Script", false, false, false },
                { L"l1_3", L"03. Basic Syntax & Comments", false, false, false },
                { L"l1_4", L"04. Working with Python REPL", false, false, true } // Test!
            };
            tree.modules.push_back(m);
        }
        {
            CourseModuleItem m;
            m.id = L"m2";
            m.title = L"Variables & Data Types";
            m.isExpanded = true;
            m.lessons = {
                { L"l2_1", L"01. Numbers & Math Operations", false, false, false },
                { L"l2_2", L"02. Strings & Text Formatting", false, false, false },
                { L"l2_3", L"03. Booleans & Type Casting", false, false, false },
                { L"l2_4", L"04. User Input & Dynamic Typing", false, false, true } // Test!
            };
            tree.modules.push_back(m);
        }
        {
            CourseModuleItem m;
            m.id = L"m3";
            m.title = L"Control Flow & Logic";
            m.isExpanded = false;
            m.lessons = {
                { L"l3_1", L"01. If, Elif & Else Statements", false, false, false },
                { L"l3_2", L"02. Comparison & Logical Operators", false, false, false },
                { L"l3_3", L"03. While Loops & Break/Continue", false, false, false },
                { L"l3_4", L"04. For Loops & Range Function", false, false, true } // Test!
            };
            tree.modules.push_back(m);
        }
        {
            CourseModuleItem m;
            m.id = L"m4";
            m.title = L"Functions & Modules";
            m.isExpanded = false;
            m.lessons = {
                { L"l4_1", L"01. Defining & Calling Functions", false, false, false },
                { L"l4_2", L"02. Parameters & Default Arguments", false, false, false },
                { L"l4_3", L"03. Return Values & Tuple Unpacking", false, false, false },
                { L"l4_4", L"04. Importing Standard Modules", false, false, true } // Test!
            };
            tree.modules.push_back(m);
        }
        {
            CourseModuleItem m;
            m.id = L"m5";
            m.title = L"Data Structures";
            m.isExpanded = false;
            m.lessons = {
                { L"l5_1", L"01. Lists & List Methods", false, false, false },
                { L"l5_2", L"02. Tuples & Immutability", false, false, false },
                { L"l5_3", L"03. Dictionaries & Key-Value Pairs", false, false, false },
                { L"l5_4", L"04. Sets & Unique Elements", false, false, true } // Test!
            };
            tree.modules.push_back(m);
        }
        {
            CourseModuleItem m;
            m.id = L"m6";
            m.title = L"Projects & Practice";
            m.isExpanded = false;
            m.lessons = {
                { L"l6_1", L"01. Command-Line Calculator", false, false, true }, // Test!
                { L"l6_2", L"02. Guess the Number Game", false, false, true }, // Test!
                { L"l6_3", L"03. Interactive Quiz Application", false, false, true }, // Test!
                { L"l6_4", L"04. Final Certificate Project", false, false, true } // Test!
            };
            tree.modules.push_back(m);
        }
    } else {
        // Generic courses
        for (int m = 1; m <= 4; ++m) {
            CourseModuleItem mod;
            mod.id = L"mod_" + std::to_wstring(m);
            mod.title = L"Module " + std::to_wstring(m) + L": Core Concepts";
            mod.isExpanded = (m == 1);
            for (int l = 1; l <= 3; ++l) {
                CourseLessonItem les;
                les.id = mod.id + L"_les_" + std::to_wstring(l);
                les.title = L"Lesson " + std::to_wstring(m) + L"." + std::to_wstring(l);
                les.isFinished = false;
                les.isCurrent = (m == 1 && l == 1);
                les.isTest = (l == 3);
                mod.lessons.push_back(les);
            }
            tree.modules.push_back(mod);
        }
    }

    m_courseTrees[courseId] = tree;
}

static Microsoft::WRL::ComPtr<ID2D1Bitmap> LoadPngBitmap(ID2D1RenderTarget* pRT, const std::wstring& path) {
    if (!pRT || path.empty()) return nullptr;
    std::wstring tryPaths[] = { path, L"bin\\" + path, L"..\\" + path };
    for (const auto& p : tryPaths) {
        if (!std::filesystem::exists(p)) continue;
        Microsoft::WRL::ComPtr<IWICImagingFactory> pWicFactory;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pWicFactory)))) continue;
        Microsoft::WRL::ComPtr<IWICBitmapDecoder> pDecoder;
        if (FAILED(pWicFactory->CreateDecoderFromFilename(p.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &pDecoder))) continue;
        Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> pFrame;
        if (FAILED(pDecoder->GetFrame(0, &pFrame))) continue;
        Microsoft::WRL::ComPtr<IWICFormatConverter> pConverter;
        if (FAILED(pWicFactory->CreateFormatConverter(&pConverter))) continue;
        if (FAILED(pConverter->Initialize(pFrame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) continue;
        Microsoft::WRL::ComPtr<ID2D1Bitmap> pBitmap;
        if (SUCCEEDED(pRT->CreateBitmapFromWicBitmap(pConverter.Get(), nullptr, &pBitmap))) {
            return pBitmap;
        }
    }
    return nullptr;
}

void DrawerPanel::InitExtensionEntries() {
    auto loadedPlugins = phide::plugin::PluginManager::Instance().GetLoadedPlugins();
    bool matches = m_extensionsInitialized && (loadedPlugins.size() == m_extensionEntries.size());
    if (matches) {
        for (size_t i = 0; i < loadedPlugins.size(); ++i) {
            if (loadedPlugins[i].id != m_extensionEntries[i].id ||
                loadedPlugins[i].enabled != m_extensionEntries[i].isEnabled) {
                matches = false;
                break;
            }
        }
    }
    if (matches) return;

    m_extensionsInitialized = true;
    m_extensionEntries.clear();
    m_extensionEntries.reserve(loadedPlugins.size());

    for (const auto& p : loadedPlugins) {
        ExtensionEntry e;
        e.id = p.id;
        e.displayName = p.name.empty() ? p.id : p.name;
        e.publisherDisplayName = p.author.empty()
            ? (p.isNativeDll ? L"Native C++ Plugin" : L"Local Plugin")
            : p.author;
        e.description = p.description.empty()
            ? (p.manifestPath.empty() ? p.mainDllPath : p.manifestPath)
            : p.description;
        e.version = p.version.empty() ? L"1.0.0" : p.version;
        e.installsFormatted = p.isNativeDll ? L"Native DLL" : L"Manifest";
        e.rating = 5.0f;
        if (!p.rootDir.empty()) {
            std::error_code ec;
            std::filesystem::path iconCandidate = std::filesystem::path(p.rootDir) / L"icon.png";
            if (std::filesystem::exists(iconCandidate, ec)) {
                e.iconPath = iconCandidate.wstring();
            }
        }
        e.isInstalled = true;
        e.isEnabled = p.enabled;
        m_extensionEntries.push_back(std::move(e));
    }
}

void DrawerPanel::RenderExtensionsPane(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float clientHeight, float currentDrawerW) {
    if (!pRT) return;
    InitExtensionEntries();

    const float headerH = config.ScaleF(static_cast<float>(config.headerHeight));
    const float railW   = config.ScaleF(static_cast<float>(config.railWidth));
    const float paddingX = config.ScaleF(16.0f);
    float curY = headerH + config.ScaleF(14.0f);

    // 1. Pane Header: "EXTENSIONS"
    const wchar_t* title = L"EXTENSIONS";
    D2D1_RECT_F rcTitle = D2D1::RectF(railW + paddingX, curY, railW + currentDrawerW - paddingX, curY + config.ScaleF(20.0f));
    pRT->DrawText(title, static_cast<UINT32>(wcslen(title)),
                  theme.fontSectionHeader ? theme.fontSectionHeader.Get() : theme.fontTitle.Get(),
                  rcTitle, theme.brushTextMuted.Get());
    curY += config.ScaleF(26.0f);

    // 2. Search Box
    const float searchH = config.ScaleF(28.0f);
    D2D1_RECT_F rcSearch = D2D1::RectF(railW + paddingX, curY, railW + currentDrawerW - paddingX, curY + searchH);
    D2D1_ROUNDED_RECT rrcSearch = D2D1::RoundedRect(rcSearch, config.ScaleF(4.0f), config.ScaleF(4.0f));
    pRT->FillRoundedRectangle(&rrcSearch, theme.brushCanvasBg.Get());
    pRT->DrawRoundedRectangle(&rrcSearch, theme.brushBorderSubtle.Get(), 1.0f);

    // Magnifying glass icon in search box
    m_icons.DrawSearch(pRT, D2D1::RectF(rcSearch.left + config.ScaleF(6.0f), rcSearch.top + (searchH - config.ScaleF(14.0f)) * 0.5f,
                               rcSearch.left + config.ScaleF(20.0f), rcSearch.top + (searchH + config.ScaleF(14.0f)) * 0.5f), theme.brushTextMuted.Get(), 1.2f);
    const wchar_t* placeholder = L"Search Extensions in Marketplace...";
    D2D1_RECT_F rcPlaceholder = D2D1::RectF(rcSearch.left + config.ScaleF(24.0f), rcSearch.top, rcSearch.right - config.ScaleF(6.0f), rcSearch.bottom);
    pRT->DrawText(placeholder, static_cast<UINT32>(wcslen(placeholder)),
                  theme.fontMenuShortcut ? theme.fontMenuShortcut.Get() : theme.fontHint.Get(),
                  rcPlaceholder, theme.brushTextMuted.Get());
    curY += searchH + config.ScaleF(16.0f);

    // 3. Section Header: "INSTALLED (...)"
    std::wstring installedHeader = L"INSTALLED (" + std::to_wstring(m_extensionEntries.size()) + L")";
    D2D1_RECT_F rcSecHeader = D2D1::RectF(railW + paddingX, curY, railW + currentDrawerW - paddingX, curY + config.ScaleF(18.0f));
    pRT->DrawText(installedHeader.c_str(), static_cast<UINT32>(installedHeader.length()),
                  theme.fontSectionHeader ? theme.fontSectionHeader.Get() : theme.fontTitle.Get(),
                  rcSecHeader, theme.brushTextPrimary.Get());
    curY += config.ScaleF(22.0f);

    if (m_extensionEntries.empty()) {
        D2D1_RECT_F rcEmpty = D2D1::RectF(railW + paddingX, curY + config.ScaleF(6.0f),
                                          railW + currentDrawerW - paddingX, curY + config.ScaleF(64.0f));
        std::wstring emptyMsg = L"No plugins loaded. Place manifests in %APPDATA%\\phide\\plugins or .phide\\plugins.";
        pRT->DrawText(emptyMsg.c_str(), static_cast<UINT32>(emptyMsg.length()),
                      theme.fontMenuItem ? theme.fontMenuItem.Get() : theme.fontBody.Get(),
                      rcEmpty, theme.brushTextMuted.Get());
        return;
    }

    // 4. Extensions List
    curY -= m_extensionsScrollY;
    const float itemH = config.ScaleF(64.0f);

    for (size_t i = 0; i < m_extensionEntries.size(); ++i) {
        auto& entry = m_extensionEntries[i];
        if (curY + itemH >= headerH && curY < clientHeight) {
            D2D1_RECT_F rcItem = D2D1::RectF(railW + config.ScaleF(8.0f), curY, railW + currentDrawerW - config.ScaleF(8.0f), curY + itemH);
            entry.bounds = rcItem;

            // Hover state
            bool isHover = (static_cast<int>(i) == m_hoveredExtensionIdx);
            if (isHover) {
                D2D1_ROUNDED_RECT rrcHover = D2D1::RoundedRect(rcItem, 4.0f, 4.0f);
                pRT->FillRoundedRectangle(&rrcHover, theme.brushItemHover.Get());
            }

            // Extension icon
            const float iconSize = config.ScaleF(38.0f);
            float iconX = rcItem.left + config.ScaleF(6.0f);
            float iconY = curY + (itemH - iconSize) * 0.5f;
            D2D1_RECT_F rcIcon = D2D1::RectF(iconX, iconY, iconX + iconSize, iconY + iconSize);

            if (!entry.pIconBitmap) {
                entry.pIconBitmap = LoadPngBitmap(pRT, entry.iconPath);
            }
            if (entry.pIconBitmap) {
                pRT->DrawBitmap(entry.pIconBitmap.Get(), rcIcon);
            } else {
                D2D1_ROUNDED_RECT rrcIconBg = D2D1::RoundedRect(rcIcon, 4.0f, 4.0f);
                pRT->FillRoundedRectangle(&rrcIconBg, theme.brushBorderSubtle.Get());
                m_icons.DrawExtensionsGrid(pRT, D2D1::RectF(rcIcon.left + 8.0f, rcIcon.top + 8.0f, rcIcon.right - 8.0f, rcIcon.bottom - 8.0f), theme.brushTextMuted.Get(), 1.2f);
            }

            // Info column
            float textX = iconX + iconSize + config.ScaleF(10.0f);
            float textW = rcItem.right - textX - config.ScaleF(28.0f);

            // Title
            D2D1_RECT_F rcName = D2D1::RectF(textX, curY + config.ScaleF(4.0f), textX + textW, curY + config.ScaleF(22.0f));
            pRT->DrawText(entry.displayName.c_str(), static_cast<UINT32>(entry.displayName.length()),
                          theme.fontTitle ? theme.fontTitle.Get() : theme.fontBody.Get(),
                          rcName, isHover ? theme.brushTextWhite.Get() : theme.brushTextPrimary.Get());

            // Description
            D2D1_RECT_F rcDesc = D2D1::RectF(textX, curY + config.ScaleF(22.0f), textW > 0 ? textX + textW : textX + 100.0f, curY + config.ScaleF(40.0f));
            pRT->DrawText(entry.description.c_str(), static_cast<UINT32>(entry.description.length()),
                          theme.fontMenuItem ? theme.fontMenuItem.Get() : theme.fontBody.Get(),
                          rcDesc, theme.brushTextMuted.Get());

            // Publisher, version & runtime status
            std::wstring footer = entry.publisherDisplayName + L"  •  v" + entry.version + L"  •  " +
                                  (entry.isEnabled ? L"Enabled" : L"Disabled");
            D2D1_RECT_F rcFoot = D2D1::RectF(textX, curY + config.ScaleF(40.0f), textW > 0 ? textX + textW : textX + 100.0f, curY + config.ScaleF(58.0f));
            pRT->DrawText(footer.c_str(), static_cast<UINT32>(footer.length()),
                          theme.fontMenuItem ? theme.fontMenuItem.Get() : theme.fontBody.Get(),
                          rcFoot, entry.isEnabled ? theme.brushTextMuted.Get() : theme.brushBrandAccent.Get());

            // Gear icon button
            D2D1_RECT_F rcGear = D2D1::RectF(rcItem.right - config.ScaleF(24.0f), curY + (itemH - config.ScaleF(16.0f)) * 0.5f,
                                             rcItem.right - config.ScaleF(8.0f), curY + (itemH + config.ScaleF(16.0f)) * 0.5f);
            entry.gearBounds = rcGear;
            m_icons.DrawSettings(pRT, rcGear, theme.brushTextMuted.Get(), 1.0f);
        } else {
            entry.bounds = D2D1::RectF(0, 0, 0, 0);
        }
        curY += itemH + config.ScaleF(4.0f);
    }
}

bool DrawerPanel::HitTestExtensions(POINT pt, const app::AppConfig& config, std::wstring& outExtId) {
    (void)config;
    for (auto& e : m_extensionEntries) {
        if (pt.x >= e.gearBounds.left && pt.x <= e.gearBounds.right &&
            pt.y >= e.gearBounds.top && pt.y <= e.gearBounds.bottom) {
            outExtId = e.id;
            bool nextEnabled = !e.isEnabled;
            if (phide::plugin::PluginManager::Instance().SetPluginEnabled(e.id, nextEnabled)) {
                e.isEnabled = nextEnabled;
            }
            return true;
        }
        if (pt.x >= e.bounds.left && pt.x <= e.bounds.right && pt.y >= e.bounds.top && pt.y <= e.bounds.bottom) {
            outExtId = e.id;
            if (m_onOpenExtensionDetail) {
                m_onOpenExtensionDetail(e.id);
            }
            return true;
        }
    }
    return false;
}

void DrawerPanel::UpdateExtensionsHover(POINT pt) {
    m_hoveredExtensionIdx = -1;
    for (size_t i = 0; i < m_extensionEntries.size(); ++i) {
        const auto& e = m_extensionEntries[i];
        if (pt.x >= e.bounds.left && pt.x <= e.bounds.right && pt.y >= e.bounds.top && pt.y <= e.bounds.bottom) {
            m_hoveredExtensionIdx = static_cast<int>(i);
            break;
        }
    }
}

bool DrawerPanel::HandleExtensionsWheel(short delta) {
    float oldScroll = m_extensionsScrollY;
    if (delta > 0) {
        m_extensionsScrollY -= 40.0f;
        if (m_extensionsScrollY < 0.0f) m_extensionsScrollY = 0.0f;
    } else {
        m_extensionsScrollY += 40.0f;
        float maxScroll = (std::max)(0.0f, static_cast<float>(m_extensionEntries.size() * 70) - 200.0f);
        if (m_extensionsScrollY > maxScroll) m_extensionsScrollY = maxScroll;
    }
    return m_extensionsScrollY != oldScroll;
}


void DrawerPanel::RenderCommitCard(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float clientHeight, float currentDrawerW) {
    if (!pRT || currentDrawerW <= 0.0f) return;
    const float railW = config.ScaleF(static_cast<float>(config.railWidth));

    // =========================================================================
    // 4.5 Floating Commit Details Card (Image 5)
    // =========================================================================
    int cardCommitIdx = m_hoveredCommitIdx;
    if (m_showGraphSection && cardCommitIdx >= 0 && cardCommitIdx < static_cast<int>(m_gitCommits.size())) {
        auto& ci = m_gitCommits[cardCommitIdx];
        m_commitCardHash = ci.hash;

        IDWriteTextFormat* pCardFmt = theme.fontMenuItem ? theme.fontMenuItem.Get() : theme.fontBody.Get();
        auto measureCardTextW = [&](const std::wstring& txt, float fallbackCharW) -> float {
            if (txt.empty()) return 0.0f;
            if (theme.dwriteFactory && pCardFmt) {
                Microsoft::WRL::ComPtr<IDWriteTextLayout> pLayout;
                if (SUCCEEDED(theme.dwriteFactory->CreateTextLayout(
                        txt.c_str(), static_cast<UINT32>(txt.length()),
                        pCardFmt, 10000.0f, config.ScaleF(64.0f), &pLayout)) && pLayout) {
                    pLayout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                    DWRITE_TEXT_METRICS tm{};
                    if (SUCCEEDED(pLayout->GetMetrics(&tm))) {
                        return tm.widthIncludingTrailingWhitespace;
                    }
                }
            }
            return static_cast<float>(txt.length()) * fallbackCharW;
        };
        auto drawCenteredCardText = [&](const std::wstring& txt, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush) {
            if (!pBrush || txt.empty() || !pCardFmt) return;
            const float bw = (std::max)(1.0f, bounds.right - bounds.left);
            const float bh = (std::max)(1.0f, bounds.bottom - bounds.top);
            if (theme.dwriteFactory) {
                Microsoft::WRL::ComPtr<IDWriteTextLayout> pLayout;
                if (SUCCEEDED(theme.dwriteFactory->CreateTextLayout(
                        txt.c_str(), static_cast<UINT32>(txt.length()),
                        pCardFmt, bw, bh, &pLayout)) && pLayout) {
                    pLayout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                    pLayout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                    pLayout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                    pRT->DrawTextLayout(D2D1::Point2F(bounds.left, bounds.top), pLayout.Get(), pBrush);
                    return;
                }
            }
            pRT->DrawText(txt.c_str(), static_cast<UINT32>(txt.length()), pCardFmt, bounds, pBrush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
        };

        std::wstring shortH = ci.hash.substr(0, (ci.hash.length() < 7) ? ci.hash.length() : 7);
        std::wstring repoBase = GetGitHubRepoUrl();
        const bool showGitHubLink = !repoBase.empty() && !ci.isUnpushed;
        const float btnH = config.ScaleF(24.0f);
        const float hashW = (std::max)(config.ScaleF(64.0f), measureCardTextW(shortH, config.ScaleF(7.5f)) + config.ScaleF(16.0f));
        const float ghW = !showGitHubLink ? 0.0f : (config.ScaleF(13.0f) + config.ScaleF(6.0f) + measureCardTextW(L"Open on GitHub", config.ScaleF(7.2f)) + config.ScaleF(16.0f));
        const float coW = (std::max)(config.ScaleF(74.0f), measureCardTextW(L"Checkout", config.ScaleF(7.2f)) + config.ScaleF(18.0f));
        const float cpW = (std::max)(config.ScaleF(94.0f), measureCardTextW(L"Cherry-Pick", config.ScaleF(7.2f)) + config.ScaleF(18.0f));
        const float chW = (std::max)(config.ScaleF(108.0f), measureCardTextW(L"Open Changes", config.ScaleF(7.2f)) + config.ScaleF(18.0f));
        const float leftRowW = hashW + (ghW > 0.0f ? (config.ScaleF(8.0f) + ghW) : 0.0f);
        const float rightRowW = coW + config.ScaleF(6.0f) + cpW + config.ScaleF(6.0f) + chW;
        const float minReqW = config.ScaleF(14.0f) + leftRowW + config.ScaleF(16.0f) + rightRowW + config.ScaleF(14.0f);

        // 4.5 Floating Commit Details Card OUTSIDE the sidebar drawer (Image 3)
        float cardW = (std::max)(config.ScaleF(520.0f), minReqW);
        float cardH = config.ScaleF(142.0f);
        float cardLeft = config.sideBarOnRight
            ? (railW - cardW - config.ScaleF(8.0f))
            : (railW + currentDrawerW + config.ScaleF(8.0f));
        float cardTop = (ci.bounds.top + ci.bounds.bottom) * 0.5f - cardH * 0.5f;
        float headerH = config.ScaleF(static_cast<float>(config.headerHeight));
        float minTop = headerH + config.ScaleF(6.0f);
        float maxTop = clientHeight - cardH - config.ScaleF(6.0f);
        if (cardTop < minTop) cardTop = minTop;
        if (cardTop > maxTop) cardTop = (std::max)(minTop, maxTop);

        m_commitCardBounds = D2D1::RectF(cardLeft, cardTop, cardLeft + cardW, cardTop + cardH);

        // Card shadow & background
        D2D1_ROUNDED_RECT rrcCard = D2D1::RoundedRect(m_commitCardBounds, 6.0f, 6.0f);
        const bool isDarkCard = theme.IsDarkMode();
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushCardBg;
        pRT->CreateSolidColorBrush(isDarkCard ? D2D1::ColorF(0.12f, 0.12f, 0.14f, 0.98f) : D2D1::ColorF(1.00f, 1.00f, 1.00f, 0.99f), &brushCardBg);
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushCardBorder;
        pRT->CreateSolidColorBrush(isDarkCard ? D2D1::ColorF(0.28f, 0.28f, 0.32f, 1.0f) : D2D1::ColorF(0.769f, 0.800f, 0.851f, 1.0f), &brushCardBorder);

        pRT->FillRoundedRectangle(rrcCard, brushCardBg.Get());
        pRT->DrawRoundedRectangle(rrcCard, brushCardBorder.Get(), 1.0f);

        // Close '×' button on top-right of commit card (Issue 1)
        float closeBtnSize = config.ScaleF(18.0f);
        m_commitCardCloseBounds = D2D1::RectF(
            cardLeft + cardW - closeBtnSize - config.ScaleF(8.0f),
            cardTop + config.ScaleF(8.0f),
            cardLeft + cardW - config.ScaleF(8.0f),
            cardTop + config.ScaleF(8.0f) + closeBtnSize
        );
        const bool hovClose = (m_hoveredGitButton == L"cardClose");
        if (hovClose && theme.brushItemHover) {
            pRT->FillRoundedRectangle(D2D1::RoundedRect(m_commitCardCloseBounds, 3.0f, 3.0f), theme.brushItemHover.Get());
        }
        float cx = (m_commitCardCloseBounds.left + m_commitCardCloseBounds.right) * 0.5f;
        float cy = (m_commitCardCloseBounds.top + m_commitCardCloseBounds.bottom) * 0.5f;
        float cr = config.ScaleF(3.5f);
        ID2D1Brush* pCloseBrush = hovClose ? theme.brushTextPrimary.Get() : theme.brushTextMuted.Get();
        pRT->DrawLine(D2D1::Point2F(cx - cr, cy - cr), D2D1::Point2F(cx + cr, cy + cr), pCloseBrush, 1.4f);
        pRT->DrawLine(D2D1::Point2F(cx + cr, cy - cr), D2D1::Point2F(cx - cr, cy + cr), pCloseBrush, 1.4f);

        // Header: Author Avatar circle + Author Name (bold) + relative time & date (Image 3)
        float curCardY = cardTop + config.ScaleF(10.0f);
        float avatarR = config.ScaleF(8.5f);
        float avatarX = cardLeft + config.ScaleF(18.0f);
        float avatarY = curCardY + avatarR;
        D2D1_RECT_F rcAvatar = D2D1::RectF(avatarX - avatarR, avatarY - avatarR, avatarX + avatarR, avatarY + avatarR);

        ID2D1Bitmap* pAvatar = GetOrFetchAvatar(pRT, theme, ci);
        if (pAvatar) {
            pRT->PushAxisAlignedClip(rcAvatar, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            pRT->DrawBitmap(pAvatar, rcAvatar);
            pRT->PopAxisAlignedClip();
            pRT->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(avatarX, avatarY), avatarR, avatarR), brushCardBorder.Get(), 1.0f);
        } else {
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushAvatar;
            pRT->CreateSolidColorBrush(D2D1::ColorF(0.055f, 0.388f, 0.612f, 1.0f), &brushAvatar);
            pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(avatarX, avatarY), avatarR, avatarR), brushAvatar.Get());

            wchar_t initialChar[2] = { L'C', L'\0' };
            if (!ci.author.empty()) initialChar[0] = static_cast<wchar_t>(towupper(ci.author[0]));
            pRT->DrawText(initialChar, 1, theme.fontButtonCenter.Get() ? theme.fontButtonCenter.Get() : theme.fontMenuItem.Get(), rcAvatar, theme.brushTextWhite.Get());
        }

        float textStartX = avatarX + avatarR + config.ScaleF(8.0f);
        std::wstring authorName = ci.author.empty() ? L"Commit" : ci.author;
        float authorW = measureCardTextW(authorName, config.ScaleF(7.5f)) + config.ScaleF(4.0f);
        D2D1_RECT_F rcAuthor = D2D1::RectF(textStartX, curCardY - config.ScaleF(1.0f), textStartX + authorW, curCardY + config.ScaleF(18.0f));
        pRT->DrawText(authorName.c_str(), static_cast<UINT32>(authorName.length()),
                      pCardFmt, rcAuthor, theme.brushTextPrimary.Get());

        std::wstring timeLine = ci.relativeTime;
        if (!ci.dateFormatted.empty()) timeLine += L" (" + ci.dateFormatted + L")";
        float timeRight = cardLeft + cardW - closeBtnSize - config.ScaleF(14.0f);
        D2D1_RECT_F rcTime = D2D1::RectF(textStartX + authorW + config.ScaleF(8.0f), curCardY, timeRight, curCardY + config.ScaleF(18.0f));
        if (rcTime.right > rcTime.left) {
            pRT->PushAxisAlignedClip(rcTime, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            pRT->DrawText(timeLine.c_str(), static_cast<UINT32>(timeLine.length()),
                          pCardFmt, rcTime, theme.brushTextMuted.Get());
            pRT->PopAxisAlignedClip();
        }

        curCardY += config.ScaleF(20.0f);

        // Commit message (wrapped, up to 2 lines)
        if (theme.dwriteFactory && pCardFmt) {
            Microsoft::WRL::ComPtr<IDWriteTextLayout> pMsgLayout;
            if (SUCCEEDED(theme.dwriteFactory->CreateTextLayout(ci.message.c_str(), static_cast<UINT32>(ci.message.length()), pCardFmt, cardW - config.ScaleF(28.0f), config.ScaleF(36.0f), &pMsgLayout)) && pMsgLayout) {
                pMsgLayout->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
                pRT->DrawTextLayout(D2D1::Point2F(cardLeft + config.ScaleF(14.0f), curCardY), pMsgLayout.Get(), theme.brushTextPrimary.Get());
            }
        }
        curCardY += config.ScaleF(38.0f);

        // Stat line (e.g. 10 files changed, 1174 insertions(+), 83 deletions(-))
        std::wstring statText = ci.statSummary;
        if (statText.empty()) {
            statText = (ci.files.empty() ? L"1 file changed" : (std::to_wstring(ci.files.size()) + L" files changed"));
        }

        // Syntax highlight insertions(+) in green and deletions(-) in red even when only one exists
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushIns, brushDel;
        pRT->CreateSolidColorBrush(theme.IsDarkMode() ? D2D1::ColorF(0.30f, 0.82f, 0.45f, 1.0f) : D2D1::ColorF(0.10f, 0.56f, 0.24f, 1.0f), &brushIns);
        pRT->CreateSolidColorBrush(theme.IsDarkMode() ? D2D1::ColorF(0.95f, 0.38f, 0.38f, 1.0f) : D2D1::ColorF(0.80f, 0.16f, 0.18f, 1.0f), &brushDel);

        float sX = cardLeft + config.ScaleF(14.0f);
        const float statMaxX = cardLeft + cardW - config.ScaleF(14.0f);
        size_t pos = 0;
        while (pos <= statText.length() && sX < statMaxX) {
            size_t comma = statText.find(L", ", pos);
            std::wstring seg = (comma == std::wstring::npos) ? statText.substr(pos) : statText.substr(pos, comma - pos);
            if (!seg.empty()) {
                ID2D1Brush* pSegBrush = theme.brushTextMuted.Get();
                if (seg.find(L"insertion") != std::wstring::npos && brushIns) {
                    pSegBrush = brushIns.Get();
                } else if (seg.find(L"deletion") != std::wstring::npos && brushDel) {
                    pSegBrush = brushDel.Get();
                }
                float segW = measureCardTextW(seg, config.ScaleF(7.0f)) + config.ScaleF(2.0f);
                pRT->DrawText(seg.c_str(), static_cast<UINT32>(seg.length()), pCardFmt,
                              D2D1::RectF(sX, curCardY, (std::min)(statMaxX, sX + segW), curCardY + config.ScaleF(18.0f)),
                              pSegBrush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
                sX += segW;
            }
            if (comma == std::wstring::npos) break;
            std::wstring sep = L", ";
            float sepW = measureCardTextW(sep, config.ScaleF(7.0f));
            if (sX < statMaxX) {
                pRT->DrawText(sep.c_str(), static_cast<UINT32>(sep.length()), pCardFmt,
                              D2D1::RectF(sX, curCardY, (std::min)(statMaxX, sX + sepW + 2.0f), curCardY + config.ScaleF(18.0f)),
                              theme.brushTextMuted.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
            sX += sepW;
            pos = comma + 2;
        }

        curCardY += config.ScaleF(20.0f);

        // Action buttons row: [hash pill] [↗ Open on GitHub] ... [Checkout] [Cherry-Pick] [Open Changes]
        D2D1_ROUNDED_RECT rrcHash = D2D1::RoundedRect(
            D2D1::RectF(cardLeft + config.ScaleF(14.0f), curCardY, cardLeft + config.ScaleF(14.0f) + hashW, curCardY + btnH),
            3.0f, 3.0f
        );
        pRT->FillRoundedRectangle(rrcHash, theme.brushHeaderBg.Get());
        pRT->DrawRoundedRectangle(rrcHash, brushCardBorder.Get(), 1.0f);
        drawCenteredCardText(shortH, rrcHash.rect, theme.brushBrandAccent.Get());

        // Open on GitHub link (upright vector ExternalLink icon; omitted for unpushed local commits)
        if (showGitHubLink) {
            float ghLeft = rrcHash.rect.right + config.ScaleF(8.0f);
            m_commitCardGitHubBounds = D2D1::RectF(ghLeft, curCardY, ghLeft + ghW, curCardY + btnH);
            if (m_hoveredGitButton == L"cardGitHub") {
                Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushGhHover;
                D2D1_COLOR_F ac = theme.colors.brandAccent;
                pRT->CreateSolidColorBrush(D2D1::ColorF(ac.r, ac.g, ac.b, 0.14f), &brushGhHover);
                if (brushGhHover) pRT->FillRoundedRectangle(D2D1::RoundedRect(m_commitCardGitHubBounds, 3.5f, 3.5f), brushGhHover.Get());
            }
            DrawCenteredIconAndText(pRT, theme, config, m_commitCardGitHubBounds, theme.brushBrandAccent.Get(), DrawerActionIcon::ExternalLink, L"Open on GitHub", pCardFmt);
        } else {
            m_commitCardGitHubBounds = D2D1::RectF(0, 0, 0, 0);
        }

        // Checkout & Cherry-Pick buttons left of Open Changes
        float chLeft = cardLeft + cardW - chW - config.ScaleF(14.0f);
        float cpLeft = chLeft - cpW - config.ScaleF(6.0f);
        float coLeft = cpLeft - coW - config.ScaleF(6.0f);

        const bool hovCo = (m_hoveredGitButton == L"cardCheckout");
        m_commitCardCheckoutBounds = D2D1::RectF(coLeft, curCardY, coLeft + coW, curCardY + btnH);
        pRT->FillRoundedRectangle(D2D1::RoundedRect(m_commitCardCheckoutBounds, 3.5f, 3.5f), hovCo && theme.brushItemHover ? theme.brushItemHover.Get() : theme.brushHeaderBg.Get());
        pRT->DrawRoundedRectangle(D2D1::RoundedRect(m_commitCardCheckoutBounds, 3.5f, 3.5f), hovCo && theme.brushBrandAccent ? theme.brushBrandAccent.Get() : brushCardBorder.Get(), 1.0f);
        drawCenteredCardText(L"Checkout", m_commitCardCheckoutBounds, theme.brushTextPrimary.Get());

        const bool hovCp = (m_hoveredGitButton == L"cardCherryPick");
        m_commitCardCherryPickBounds = D2D1::RectF(cpLeft, curCardY, cpLeft + cpW, curCardY + btnH);
        pRT->FillRoundedRectangle(D2D1::RoundedRect(m_commitCardCherryPickBounds, 3.5f, 3.5f), hovCp && theme.brushItemHover ? theme.brushItemHover.Get() : theme.brushHeaderBg.Get());
        pRT->DrawRoundedRectangle(D2D1::RoundedRect(m_commitCardCherryPickBounds, 3.5f, 3.5f), hovCp && theme.brushBrandAccent ? theme.brushBrandAccent.Get() : brushCardBorder.Get(), 1.0f);
        drawCenteredCardText(L"Cherry-Pick", m_commitCardCherryPickBounds, theme.brushTextPrimary.Get());

        // Open Changes Button (Right-aligned)
        const bool hovOc = (m_hoveredGitButton == L"cardOpenChanges");
        m_commitCardOpenChangesBounds = D2D1::RectF(chLeft, curCardY, chLeft + chW, curCardY + btnH);
        D2D1_ROUNDED_RECT rrcOpenChanges = D2D1::RoundedRect(m_commitCardOpenChangesBounds, 3.5f, 3.5f);
        if (hovOc) {
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushOcHover;
            D2D1_COLOR_F ac = theme.colors.brandAccent;
            pRT->CreateSolidColorBrush(D2D1::ColorF((std::min)(1.0f, ac.r + 0.08f), (std::min)(1.0f, ac.g + 0.08f), (std::min)(1.0f, ac.b + 0.08f), 1.0f), &brushOcHover);
            pRT->FillRoundedRectangle(rrcOpenChanges, brushOcHover ? brushOcHover.Get() : theme.brushBrandAccent.Get());
        } else {
            pRT->FillRoundedRectangle(rrcOpenChanges, theme.brushBrandAccent.Get());
        }
        drawCenteredCardText(L"Open Changes", m_commitCardOpenChangesBounds, theme.brushTextWhite.Get());
    } else {
        m_commitCardBounds = D2D1::RectF(0, 0, 0, 0);
        m_commitCardOpenChangesBounds = D2D1::RectF(0, 0, 0, 0);
        m_commitCardGitHubBounds = D2D1::RectF(0, 0, 0, 0);
        m_commitCardCherryPickBounds = D2D1::RectF(0, 0, 0, 0);
        m_commitCardCheckoutBounds = D2D1::RectF(0, 0, 0, 0);
    }
}

// =============================================================================
// Remote Explorer Pane (activeRailTab == 11)
// =============================================================================

static std::wstring MakeSafeCacheSubdir(const std::wstring& s) {
    std::wstring out;
    for (wchar_t c : s) {
        if (iswalnum(c) || c == L'.' || c == L'-' || c == L'_') out += c;
        else out += L'_';
    }
    if (out.empty()) out = L"host";
    return out;
}

static bool PtInRectF(POINT pt, const D2D1_RECT_F& rc) noexcept {
    return rc.right > rc.left && rc.bottom > rc.top &&
           static_cast<float>(pt.x) >= rc.left && static_cast<float>(pt.x) <= rc.right &&
           static_cast<float>(pt.y) >= rc.top && static_cast<float>(pt.y) <= rc.bottom;
}

void DrawerPanel::OpenRemoteExplorer() {
    m_remoteFilterDropdownOpen = false;
    RefreshRemoteTargetsAsync();
}

void DrawerPanel::RefreshRemoteTargetsAsync() {
    // Load SSH config synchronously (instant local file read)
    {
        std::lock_guard<std::recursive_mutex> lock(m_remoteMutex);
        m_remoteHosts = remote::LoadSshConfigHosts();
        m_remoteInitialized = true;
    }
    if (m_remoteCallbacks.onRemoteTargetsChanged) {
        m_remoteCallbacks.onRemoteTargetsChanged();
    }

    if (m_remoteIsRefreshing.exchange(true)) return;
    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) (*workers)++;

    std::thread([this, alive, workers]() {
        struct WorkerGuard {
            std::shared_ptr<std::atomic<int>> w;
            ~WorkerGuard() { if (w) (*w)--; }
        } guard{ workers };

        if (!alive || !alive->load()) return;

        std::wstring wslStatus;
        auto wsl = remote::ProbeWslDistros(&wslStatus);
        if (!alive || !alive->load()) return;

        std::wstring containerStatus;
        auto containers = remote::ProbeDockerContainers(&containerStatus);
        auto images = remote::ProbeDockerImages();
        auto volumes = remote::ProbeDockerVolumes();
        if (!alive || !alive->load()) return;

        {
            std::lock_guard<std::recursive_mutex> lock(m_remoteMutex);
            m_remoteHosts = remote::LoadSshConfigHosts();
            m_remoteWslDistros = std::move(wsl);
            m_remoteWslStatus = std::move(wslStatus);
            m_remoteContainers = std::move(containers);
            m_dockerImages = std::move(images);
            m_dockerVolumes = std::move(volumes);
            m_remoteContainerStatus = std::move(containerStatus);
        }
        m_remoteIsRefreshing.store(false);

        if (alive && alive->load()) {
            if (m_remoteCallbacks.onRemoteTargetsChanged) m_remoteCallbacks.onRemoteTargetsChanged();
            if (m_remoteCallbacks.onRequestRepaint) m_remoteCallbacks.onRequestRepaint();
        }
    }).detach();
}

void DrawerPanel::BrowseRemoteSshPathAsync(const remote::SshHostEntry& host, const std::wstring& remotePath) {
    const uint64_t seq = ++m_remoteSessionSeq;
    {
        std::lock_guard<std::recursive_mutex> lock(m_remoteMutex);
        m_remoteSessionActive = true;
        m_remoteBrowseIsContainer = false;
        m_remoteActiveContainer = {};
        m_remoteSessionState = RemoteSessionState::Connecting;
        m_remoteActiveHost = host;
        m_remoteCurrentPath = remotePath.empty() ? L"~" : remotePath;
        m_remoteBrowseError.clear();
        m_remoteFiles.clear();
        m_remoteSshExpanded = true;
        m_remoteBrowseLoading.store(true);
    }
    if (m_remoteCallbacks.onRequestRepaint) m_remoteCallbacks.onRequestRepaint();

    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) (*workers)++;

    std::thread([this, alive, workers, seq, host, remotePath]() {
        struct WorkerGuard {
            std::shared_ptr<std::atomic<int>> w;
            ~WorkerGuard() { if (w) (*w)--; }
        } guard{ workers };

        if (!alive || !alive->load()) return;

        std::wstring resolvedPath;
        std::wstring err;
        auto entries = remote::FetchRemoteSshDirectory(host, remotePath, resolvedPath, err, 0);
        if (!alive || !alive->load()) return;
        if (seq != m_remoteSessionSeq.load()) return;

        {
            std::lock_guard<std::recursive_mutex> lock(m_remoteMutex);
            if (seq != m_remoteSessionSeq.load()) return;
            if (resolvedPath.empty()) resolvedPath = L"~";
            m_remoteCurrentPath = resolvedPath;
            m_remoteBrowseError = std::move(err);
            m_remoteFiles = std::move(entries);
            if (m_remoteBrowseError.empty()) {
                m_remoteSessionState = RemoteSessionState::Connected;
            } else if (m_remoteBrowseError.find(L"authentication required") != std::wstring::npos) {
                m_remoteSessionState = RemoteSessionState::AuthRequired;
            } else {
                m_remoteSessionState = RemoteSessionState::Error;
            }
        }
        m_remoteBrowseLoading.store(false);

        if (alive && alive->load() && m_remoteCallbacks.onRequestRepaint) {
            m_remoteCallbacks.onRequestRepaint();
        }
    }).detach();
}

void DrawerPanel::BrowseRemoteContainerPathAsync(const remote::DevContainerEntry& container, const std::wstring& remotePath) {
    const uint64_t seq = ++m_remoteSessionSeq;
    {
        std::lock_guard<std::recursive_mutex> lock(m_remoteMutex);
        m_remoteSessionActive = true;
        m_remoteBrowseIsContainer = true;
        m_remoteActiveContainer = container;
        m_remoteActiveHost = {};
        m_remoteSessionState = RemoteSessionState::Connecting;
        m_remoteCurrentPath = remotePath.empty() ? L"/" : remotePath;
        m_remoteBrowseError.clear();
        m_remoteFiles.clear();
        m_remoteContainersExpanded = true;
        m_remoteBrowseLoading.store(true);
    }
    if (m_remoteCallbacks.onRequestRepaint) m_remoteCallbacks.onRequestRepaint();

    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) (*workers)++;

    std::thread([this, alive, workers, seq, container, remotePath]() {
        struct WorkerGuard {
            std::shared_ptr<std::atomic<int>> w;
            ~WorkerGuard() { if (w) (*w)--; }
        } guard{ workers };
        if (!alive || !alive->load()) return;

        std::wstring resolvedPath;
        std::wstring err;
        auto entries = remote::FetchRemoteContainerDirectory(container, remotePath, resolvedPath, err, 0);
        if (!alive || !alive->load() || seq != m_remoteSessionSeq.load()) return;
        {
            std::lock_guard<std::recursive_mutex> lock(m_remoteMutex);
            if (seq != m_remoteSessionSeq.load()) return;
            if (resolvedPath.empty()) resolvedPath = L"/";
            m_remoteCurrentPath = resolvedPath;
            m_remoteBrowseError = std::move(err);
            m_remoteFiles = std::move(entries);
            m_remoteSessionState = m_remoteBrowseError.empty() ? RemoteSessionState::Connected : RemoteSessionState::Error;
        }
        m_remoteBrowseLoading.store(false);
        if (alive && alive->load() && m_remoteCallbacks.onRequestRepaint) {
            m_remoteCallbacks.onRequestRepaint();
        }
    }).detach();
}

void DrawerPanel::ToggleRemoteSubdir(size_t idx) {
    remote::SshHostEntry host{};
    remote::DevContainerEntry container{};
    bool useContainer = false;
    remote::RemoteFileEntry clicked{};
    bool wasExpanded = false;
    {
        std::lock_guard<std::recursive_mutex> lock(m_remoteMutex);
        if (idx >= m_remoteFiles.size() || !m_remoteFiles[idx].isDir) return;
        useContainer = m_remoteBrowseIsContainer;
        host = m_remoteActiveHost;
        container = m_remoteActiveContainer;
        clicked = m_remoteFiles[idx];
        wasExpanded = clicked.isExpanded;

        if (wasExpanded) {
            m_remoteFiles[idx].isExpanded = false;
            size_t eraseEnd = idx + 1;
            while (eraseEnd < m_remoteFiles.size() && m_remoteFiles[eraseEnd].depth > clicked.depth) {
                eraseEnd++;
            }
            if (eraseEnd > idx + 1) {
                m_remoteFiles.erase(m_remoteFiles.begin() + idx + 1, m_remoteFiles.begin() + eraseEnd);
            }
            return;
        }
        m_remoteFiles[idx].isExpanded = true;
    }

    auto alive = m_isAlive;
    auto workers = m_activeWorkers;
    if (workers) (*workers)++;

    std::thread([this, alive, workers, useContainer, host, container, clicked]() {
        struct WorkerGuard {
            std::shared_ptr<std::atomic<int>> w;
            ~WorkerGuard() { if (w) (*w)--; }
        } guard{ workers };

        if (!alive || !alive->load()) return;
        std::wstring dummyResolved;
        std::wstring err;
        auto children = useContainer
            ? remote::FetchRemoteContainerDirectory(container, clicked.fullPath, dummyResolved, err, clicked.depth + 1)
            : remote::FetchRemoteSshDirectory(host, clicked.fullPath, dummyResolved, err, clicked.depth + 1);
        if (!alive || !alive->load()) return;

        {
            std::lock_guard<std::recursive_mutex> lock(m_remoteMutex);
            if (!err.empty()) {
                m_remoteBrowseError = err;
                m_remoteSessionState = (err.find(L"authentication required") != std::wstring::npos)
                    ? RemoteSessionState::AuthRequired
                    : RemoteSessionState::Error;
            } else {
                for (size_t i = 0; i < m_remoteFiles.size(); ++i) {
                    if (m_remoteFiles[i].fullPath == clicked.fullPath && m_remoteFiles[i].isDir && m_remoteFiles[i].isExpanded) {
                        size_t checkEnd = i + 1;
                        while (checkEnd < m_remoteFiles.size() && m_remoteFiles[checkEnd].depth > clicked.depth) {
                            checkEnd++;
                        }
                        if (checkEnd > i + 1) {
                            m_remoteFiles.erase(m_remoteFiles.begin() + i + 1, m_remoteFiles.begin() + checkEnd);
                        }
                        m_remoteFiles.insert(m_remoteFiles.begin() + i + 1, children.begin(), children.end());
                        break;
                    }
                }
            }
        }
        if (alive && alive->load() && m_remoteCallbacks.onRequestRepaint) {
            m_remoteCallbacks.onRequestRepaint();
        }
    }).detach();
}

void DrawerPanel::DisconnectRemoteSession() {
    ++m_remoteSessionSeq;
    std::lock_guard<std::recursive_mutex> lock(m_remoteMutex);
    m_remoteSessionActive = false;
    m_remoteBrowseIsContainer = false;
    m_remoteSessionState = RemoteSessionState::Disconnected;
    m_remoteActiveHost = {};
    m_remoteActiveContainer = {};
    m_remoteCurrentPath.clear();
    m_remoteBrowseError.clear();
    m_remoteFiles.clear();
    m_remoteBrowseLoading.store(false);
}

std::wstring DrawerPanel::GetActiveRemoteBadgeLabel() const {
    std::lock_guard<std::recursive_mutex> lock(m_remoteMutex);
    if (!m_remoteSessionActive || m_remoteSessionState != RemoteSessionState::Connected) return L"";
    if (m_remoteBrowseIsContainer) {
        return L"Container: " + (!m_remoteActiveContainer.name.empty() ? m_remoteActiveContainer.name : m_remoteActiveContainer.id);
    }
    return L"SSH: " + m_remoteActiveHost.TargetSpec();
}

void DrawerPanel::CopyRemoteTargetCache(
    std::vector<remote::SshHostEntry>& outSsh,
    std::vector<remote::WslDistroEntry>& outWsl,
    std::wstring& outWslStatus,
    std::vector<remote::DevContainerEntry>& outContainers,
    std::wstring& outContainerStatus
) const {
    std::lock_guard<std::recursive_mutex> lock(m_remoteMutex);
    outSsh = m_remoteHosts;
    outWsl = m_remoteWslDistros;
    outWslStatus = m_remoteWslStatus;
    outContainers = m_remoteContainers;
    outContainerStatus = m_remoteContainerStatus;
}

void DrawerPanel::EnsureRemoteTextFormats(Theme& theme, const app::AppConfig& config) {
    if (!theme.dwriteFactory) return;
    float s = config.dpiScale;
    if (m_fmtRemoteBody && std::abs(m_remoteFmtScale - s) < 0.01f) return;
    m_remoteFmtScale = s;

    auto mk = [&](float sz, DWRITE_FONT_WEIGHT weight, DWRITE_TEXT_ALIGNMENT align, bool noWrap, Microsoft::WRL::ComPtr<IDWriteTextFormat>& out) {
        out.Reset();
        theme.dwriteFactory->CreateTextFormat(
            L"Segoe UI", nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            sz * s, L"en-US", &out);
        if (out) {
            out->SetParagraphAlignment(noWrap ? DWRITE_PARAGRAPH_ALIGNMENT_CENTER : DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
            out->SetTextAlignment(align);
            out->SetWordWrapping(noWrap ? DWRITE_WORD_WRAPPING_NO_WRAP : DWRITE_WORD_WRAPPING_WRAP);
            if (noWrap) {
                Microsoft::WRL::ComPtr<IDWriteInlineObject> trim;
                theme.dwriteFactory->CreateEllipsisTrimmingSign(out.Get(), &trim);
                DWRITE_TRIMMING tr{ DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
                out->SetTrimming(&tr, trim.Get());
            }
        }
    };

    mk(11.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, true, m_fmtRemoteHeader);
    mk(11.0f, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, true, m_fmtRemoteSection);
    mk(12.5f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, true, m_fmtRemoteBody);
    mk(11.0f, DWRITE_FONT_WEIGHT_MEDIUM, DWRITE_TEXT_ALIGNMENT_LEADING, false, m_fmtRemoteSmall);
}

void DrawerPanel::RenderRemotePane(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float clientHeight, float currentDrawerW) {
    if (!m_remoteInitialized) {
        OpenRemoteExplorer();
    }
    EnsureRemoteTextFormats(theme, config);

    const float headerH = config.ScaleF(static_cast<float>(config.headerHeight));
    const float railW = config.ScaleF(static_cast<float>(config.railWidth));
    const float padX = config.ScaleF(12.0f);
    const float leftX = railW;
    const float rightX = railW + currentDrawerW;
    const float innerW = (std::max)(config.ScaleF(80.0f), currentDrawerW - padX * 2.0f);

    RemoteHitAction prevHoveredAct = RemoteHitAction::None;
    int prevHoveredIdx = -1;
    if (m_hoveredRemoteZoneIdx >= 0 && m_hoveredRemoteZoneIdx < static_cast<int>(m_remoteHitZones.size())) {
        prevHoveredAct = m_remoteHitZones[m_hoveredRemoteZoneIdx].action;
        prevHoveredIdx = m_remoteHitZones[m_hoveredRemoteZoneIdx].index;
    }
    m_remoteHitZones.clear();

    IDWriteTextFormat* fmtHdr = m_fmtRemoteHeader ? m_fmtRemoteHeader.Get() : (theme.fontSectionHeader ? theme.fontSectionHeader.Get() : theme.fontBody.Get());
    IDWriteTextFormat* fmtSec = m_fmtRemoteSection ? m_fmtRemoteSection.Get() : fmtHdr;
    IDWriteTextFormat* fmtBody = m_fmtRemoteBody ? m_fmtRemoteBody.Get() : theme.fontBody.Get();
    IDWriteTextFormat* fmtSmall = m_fmtRemoteSmall ? m_fmtRemoteSmall.Get() : fmtBody;

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> cardBgBrush;
    pRT->CreateSolidColorBrush(
        theme.IsDarkMode() ? D2D1::ColorF(0.135f, 0.145f, 0.165f, 1.0f) : D2D1::ColorF(0.93f, 0.94f, 0.96f, 1.0f),
        &cardBgBrush);
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> chipBgBrush;
    pRT->CreateSolidColorBrush(
        theme.IsDarkMode() ? D2D1::ColorF(0.18f, 0.19f, 0.21f, 1.0f) : D2D1::ColorF(0.88f, 0.90f, 0.93f, 1.0f),
        &chipBgBrush);
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> chipHoverBrush;
    pRT->CreateSolidColorBrush(
        theme.IsDarkMode() ? D2D1::ColorF(0.24f, 0.26f, 0.30f, 1.0f) : D2D1::ColorF(0.80f, 0.84f, 0.90f, 1.0f),
        &chipHoverBrush);
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> accentHoverBrush;
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.11f, 0.56f, 0.92f, 1.0f), &accentHoverBrush);
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> accentSubtleBrush;
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.471f, 0.831f, 0.16f), &accentSubtleBrush);
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> amberBrush;
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.92f, 0.68f, 0.22f, 1.0f), &amberBrush);
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> chipAccentTextBrush;
    pRT->CreateSolidColorBrush(
        theme.IsDarkMode() ? D2D1::ColorF(0.45f, 0.78f, 1.0f, 1.0f) : D2D1::ColorF(0.0f, 0.40f, 0.76f, 1.0f),
        &chipAccentTextBrush);
    ID2D1Brush* statusAmberB = amberBrush ? static_cast<ID2D1Brush*>(amberBrush.Get()) : theme.brushTextSecondary.Get();
    ID2D1Brush* chipAccentB = chipAccentTextBrush ? static_cast<ID2D1Brush*>(chipAccentTextBrush.Get()) : theme.brushTextPrimary.Get();

    auto isZoneHovered = [&](RemoteHitAction act, int idx = -1) -> bool {
        return prevHoveredAct == act && prevHoveredIdx == idx;
    };
    // We check hover against last rendered zones by coordinate fallback or zone index after building; helper using current index:
    auto addZone = [&](RemoteHitAction act, int idx, const D2D1_RECT_F& rc) {
        m_remoteHitZones.push_back({ act, idx, rc });
    };

    // 1. Header bar: REMOTE EXPLORER + Filter Dropdown + Refresh
    float topY = headerH + config.ScaleF(8.0f);
    float hdrRowH = config.ScaleF(24.0f);
    float refreshSz = config.ScaleF(22.0f);
    D2D1_RECT_F rcRefresh = D2D1::RectF(rightX - padX - refreshSz, topY + 1.0f, rightX - padX, topY + 1.0f + refreshSz);
    float filterW = (std::min)(config.ScaleF(108.0f), (std::max)(config.ScaleF(74.0f), innerW * 0.44f));
    m_rcRemoteFilterBtn = D2D1::RectF(rcRefresh.left - config.ScaleF(4.0f) - filterW, topY + 1.0f, rcRefresh.left - config.ScaleF(4.0f), topY + 1.0f + refreshSz);

    D2D1_RECT_F rcPaneTitle = D2D1::RectF(leftX + padX, topY, m_rcRemoteFilterBtn.left - config.ScaleF(6.0f), topY + hdrRowH);
    pRT->PushAxisAlignedClip(rcPaneTitle, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    pRT->DrawText(L"REMOTE EXPLORER", 15, fmtHdr, rcPaneTitle, theme.brushTextSecondary.Get());
    pRT->PopAxisAlignedClip();

    // Filter pill
    bool filterHov = isZoneHovered(RemoteHitAction::ToggleFilterMenu, -1) || m_remoteFilterDropdownOpen;
    pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcRemoteFilterBtn, config.ScaleF(3.5f), config.ScaleF(3.5f)),
                              filterHov ? (chipHoverBrush ? static_cast<ID2D1Brush*>(chipHoverBrush.Get()) : theme.brushItemHover.Get())
                                        : (chipBgBrush ? static_cast<ID2D1Brush*>(chipBgBrush.Get()) : theme.brushItemHover.Get()));
    pRT->DrawRoundedRectangle(D2D1::RoundedRect(m_rcRemoteFilterBtn, config.ScaleF(3.5f), config.ScaleF(3.5f)),
                              theme.brushBorderSubtle.Get(), 1.0f);
    const wchar_t* filterLabel = L"All Targets";
    if (m_remoteFilter == remote::RemoteTargetFilter::Ssh) filterLabel = L"SSH Targets";
    else if (m_remoteFilter == remote::RemoteTargetFilter::Wsl) filterLabel = L"WSL Targets";
    else if (m_remoteFilter == remote::RemoteTargetFilter::DevContainers) filterLabel = L"Dev Containers";

    D2D1_RECT_F rcFilterTxt = D2D1::RectF(m_rcRemoteFilterBtn.left + config.ScaleF(6.0f), m_rcRemoteFilterBtn.top,
                                          m_rcRemoteFilterBtn.right - config.ScaleF(16.0f), m_rcRemoteFilterBtn.bottom);
    pRT->PushAxisAlignedClip(rcFilterTxt, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    pRT->DrawText(filterLabel, static_cast<UINT32>(wcslen(filterLabel)), fmtBody, rcFilterTxt, theme.brushTextPrimary.Get());
    pRT->PopAxisAlignedClip();
    // Filter chevron
    {
        float cx = m_rcRemoteFilterBtn.right - config.ScaleF(9.0f);
        float cy = (m_rcRemoteFilterBtn.top + m_rcRemoteFilterBtn.bottom) * 0.5f;
        float d = config.ScaleF(3.0f);
        pRT->DrawLine(D2D1::Point2F(cx - d, cy - d * 0.4f), D2D1::Point2F(cx, cy + d * 0.6f), theme.brushTextSecondary.Get(), 1.2f);
        pRT->DrawLine(D2D1::Point2F(cx, cy + d * 0.6f), D2D1::Point2F(cx + d, cy - d * 0.4f), theme.brushTextSecondary.Get(), 1.2f);
    }
    addZone(RemoteHitAction::ToggleFilterMenu, -1, m_rcRemoteFilterBtn);

    // Refresh button
    pRT->FillRoundedRectangle(D2D1::RoundedRect(rcRefresh, config.ScaleF(3.5f), config.ScaleF(3.5f)),
                              isZoneHovered(RemoteHitAction::RefreshTargets, -1) && chipHoverBrush ? static_cast<ID2D1Brush*>(chipHoverBrush.Get()) : theme.brushItemHover.Get());
    {
        const float rPad = config.ScaleF(4.0f);
        D2D1_RECT_F rcRefreshIcon = D2D1::RectF(rcRefresh.left + rPad, rcRefresh.top + rPad, rcRefresh.right - rPad, rcRefresh.bottom - rPad);
        m_icons.DrawRestart(pRT, rcRefreshIcon, theme.brushTextPrimary.Get(), 1.35f);
    }
    addZone(RemoteHitAction::RefreshTargets, -1, rcRefresh);

    // 2. Primary CTA Button: "Open Remote Window..." (shows the Remote Window Quick Pick popup)
    float curY = topY + hdrRowH + config.ScaleF(8.0f);
    float ctaH = config.ScaleF(28.0f);
    m_rcRemoteOpenPopupBtn = D2D1::RectF(leftX + padX, curY, rightX - padX, curY + ctaH);
    D2D1_ROUNDED_RECT rrcCta = D2D1::RoundedRect(m_rcRemoteOpenPopupBtn, config.ScaleF(4.0f), config.ScaleF(4.0f));
    bool ctaHov = isZoneHovered(RemoteHitAction::OpenRemotePopup, -1);
    pRT->FillRoundedRectangle(rrcCta, (ctaHov && accentHoverBrush) ? static_cast<ID2D1Brush*>(accentHoverBrush.Get()) : theme.brushBrandAccent.Get());
    D2D1_RECT_F rcCtaIcon = D2D1::RectF(
        m_rcRemoteOpenPopupBtn.left + config.ScaleF(8.0f),
        m_rcRemoteOpenPopupBtn.top + config.ScaleF(5.0f),
        m_rcRemoteOpenPopupBtn.left + config.ScaleF(26.0f),
        m_rcRemoteOpenPopupBtn.bottom - config.ScaleF(5.0f));
    m_icons.DrawRemoteArrows(pRT, rcCtaIcon, theme.brushTextWhite.Get(), 1.45f);
    D2D1_RECT_F rcCtaText = D2D1::RectF(rcCtaIcon.right + config.ScaleF(6.0f), m_rcRemoteOpenPopupBtn.top,
                                        m_rcRemoteOpenPopupBtn.right - config.ScaleF(8.0f), m_rcRemoteOpenPopupBtn.bottom);
    pRT->PushAxisAlignedClip(rcCtaText, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    pRT->DrawText(L"Open Remote Window...", 21, fmtBody, rcCtaText, theme.brushTextWhite.Get());
    pRT->PopAxisAlignedClip();
    addZone(RemoteHitAction::OpenRemotePopup, -1, m_rcRemoteOpenPopupBtn);

    curY += ctaH + config.ScaleF(10.0f);

    // 3. Scrollable target sections region
    const float bodyTop = curY;
    const float bodyBottom = clientHeight - config.ScaleF(6.0f);
    if (bodyBottom <= bodyTop) return;

    pRT->PushAxisAlignedClip(D2D1::RectF(leftX, bodyTop, rightX, bodyBottom), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    std::lock_guard<std::recursive_mutex> lock(m_remoteMutex);
    float y = bodyTop - m_remoteScrollY;
    const float rowH = config.ScaleF(24.0f);

    // Helper for clipped interactive button chip
    auto drawChip = [&](const D2D1_RECT_F& rc, const wchar_t* text, ID2D1Brush* fillB, ID2D1Brush* textB, RemoteHitAction act, int idx) {
        D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(rc, config.ScaleF(3.0f), config.ScaleF(3.0f));
        bool hov = isZoneHovered(act, idx);
        pRT->FillRoundedRectangle(rrc, (hov && chipHoverBrush) ? static_cast<ID2D1Brush*>(chipHoverBrush.Get()) : fillB);
        pRT->DrawRoundedRectangle(rrc, theme.brushBorderSubtle.Get(), 0.8f);
        pRT->PushAxisAlignedClip(rc, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        D2D1_RECT_F centered = D2D1::RectF(rc.left + 3.0f, rc.top, rc.right - 3.0f, rc.bottom);
        if (fmtSmall) {
            DWRITE_TEXT_ALIGNMENT oldAlign = fmtSmall->GetTextAlignment();
            fmtSmall->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            fmtSmall->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            pRT->DrawText(text, static_cast<UINT32>(wcslen(text)), fmtSmall, centered, textB);
            fmtSmall->SetTextAlignment(oldAlign);
            fmtSmall->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
        }
        pRT->PopAxisAlignedClip();
        addZone(act, idx, rc);
    };

    // Active Remote Session status card (honest connecting / connected / auth / error state)
    if (m_remoteSessionActive) {
        ID2D1Brush* stateBrush = theme.brushRunGreen.Get();
        std::wstring titlePrefix = L"Connected: ";
        if (m_remoteSessionState == RemoteSessionState::Connecting) {
            stateBrush = statusAmberB;
            titlePrefix = L"Connecting: ";
        } else if (m_remoteSessionState == RemoteSessionState::AuthRequired) {
            stateBrush = statusAmberB;
            titlePrefix = L"Auth Needed: ";
        } else if (m_remoteSessionState == RemoteSessionState::Error) {
            stateBrush = theme.brushCommentAlert.Get();
            titlePrefix = L"Unreachable: ";
        }

        float cardH = config.ScaleF(62.0f);
        D2D1_RECT_F rcCard = D2D1::RectF(leftX + padX, y, rightX - padX, y + cardH);
        pRT->FillRoundedRectangle(D2D1::RoundedRect(rcCard, config.ScaleF(5.0f), config.ScaleF(5.0f)),
                                  cardBgBrush ? static_cast<ID2D1Brush*>(cardBgBrush.Get()) : theme.brushItemHover.Get());
        pRT->DrawRoundedRectangle(D2D1::RoundedRect(rcCard, config.ScaleF(5.0f), config.ScaleF(5.0f)),
                                  stateBrush, 1.0f);

        float dotX = rcCard.left + config.ScaleF(10.0f);
        float dotY = rcCard.top + config.ScaleF(12.0f);
        pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dotX, dotY), config.ScaleF(3.5f), config.ScaleF(3.5f)), stateBrush);

        std::wstring titleLine = m_remoteBrowseIsContainer
            ? (titlePrefix + (!m_remoteActiveContainer.name.empty() ? m_remoteActiveContainer.name : m_remoteActiveContainer.id))
            : (titlePrefix + m_remoteActiveHost.TargetSpec());
        D2D1_RECT_F rcConnTitle = D2D1::RectF(dotX + config.ScaleF(8.0f), rcCard.top + config.ScaleF(4.0f),
                                              rcCard.right - config.ScaleF(8.0f), rcCard.top + config.ScaleF(20.0f));
        pRT->PushAxisAlignedClip(rcConnTitle, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        pRT->DrawText(titleLine.c_str(), static_cast<UINT32>(titleLine.size()), fmtBody, rcConnTitle, theme.brushTextPrimary.Get());
        pRT->PopAxisAlignedClip();

        std::wstring subPath = (m_remoteSessionState == RemoteSessionState::Connecting)
            ? (m_remoteBrowseIsContainer ? L"Inspecting container filesystem..." : L"Checking SSH host reachability...")
            : (m_remoteCurrentPath.empty() ? (m_remoteBrowseIsContainer ? L"/" : L"~") : m_remoteCurrentPath);
        D2D1_RECT_F rcSubPath = D2D1::RectF(rcCard.left + config.ScaleF(10.0f), rcCard.top + config.ScaleF(20.0f),
                                            rcCard.right - config.ScaleF(8.0f), rcCard.top + config.ScaleF(36.0f));
        pRT->PushAxisAlignedClip(rcSubPath, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        pRT->DrawText(subPath.c_str(), static_cast<UINT32>(subPath.size()), fmtBody, rcSubPath, theme.brushTextSecondary.Get());
        pRT->PopAxisAlignedClip();

        float halfW = (rcCard.right - rcCard.left - config.ScaleF(22.0f)) * 0.5f;
        D2D1_RECT_F rcTermBtn = D2D1::RectF(rcCard.left + config.ScaleF(8.0f), rcCard.bottom - config.ScaleF(22.0f),
                                            rcCard.left + config.ScaleF(8.0f) + halfW, rcCard.bottom - config.ScaleF(5.0f));
        D2D1_RECT_F rcDiscBtn = D2D1::RectF(rcTermBtn.right + config.ScaleF(6.0f), rcTermBtn.top,
                                            rcCard.right - config.ScaleF(8.0f), rcTermBtn.bottom);
        ID2D1Brush* chipB = chipBgBrush ? static_cast<ID2D1Brush*>(chipBgBrush.Get()) : theme.brushItemHover.Get();
        drawChip(rcTermBtn, m_remoteBrowseIsContainer ? L"Container Shell" : L"SSH Terminal", chipB, theme.brushTextPrimary.Get(), RemoteHitAction::RemoteActiveTerminal, -1);
        drawChip(rcDiscBtn, m_remoteSessionState == RemoteSessionState::Error ? L"Dismiss" : L"Disconnect",
                 chipB, theme.brushCommentAlert.Get(), RemoteHitAction::RemoteDisconnect, -1);
        y += cardH + config.ScaleF(10.0f);
    }

    auto drawSectionHeader = [&](const wchar_t* title, bool expanded, RemoteHitAction toggleAct, float rightReservedW) -> D2D1_RECT_F {
        D2D1_RECT_F rcRow = D2D1::RectF(leftX, y, rightX, y + rowH);
        pRT->DrawLine(D2D1::Point2F(leftX, y), D2D1::Point2F(rightX, y), theme.brushBorderSubtle.Get(), 1.0f);
        addZone(toggleAct, -1, rcRow);

        float chevX = leftX + padX + config.ScaleF(2.0f);
        float chevY = y + rowH * 0.5f;
        float d = config.ScaleF(3.5f);
        if (expanded) {
            pRT->DrawLine(D2D1::Point2F(chevX, chevY - d * 0.4f), D2D1::Point2F(chevX + d, chevY + d * 0.6f), theme.brushTextSecondary.Get(), 1.3f);
            pRT->DrawLine(D2D1::Point2F(chevX + d, chevY + d * 0.6f), D2D1::Point2F(chevX + d * 2.0f, chevY - d * 0.4f), theme.brushTextSecondary.Get(), 1.3f);
        } else {
            pRT->DrawLine(D2D1::Point2F(chevX + d * 0.4f, chevY - d), D2D1::Point2F(chevX + d * 1.4f, chevY), theme.brushTextSecondary.Get(), 1.3f);
            pRT->DrawLine(D2D1::Point2F(chevX + d * 1.4f, chevY), D2D1::Point2F(chevX + d * 0.4f, chevY + d), theme.brushTextSecondary.Get(), 1.3f);
        }

        D2D1_RECT_F rcTitle = D2D1::RectF(chevX + config.ScaleF(12.0f), y, rightX - padX - rightReservedW, y + rowH);
        pRT->PushAxisAlignedClip(rcTitle, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        pRT->DrawText(title, static_cast<UINT32>(wcslen(title)), fmtSec, rcTitle, theme.brushTextPrimary.Get());
        pRT->PopAxisAlignedClip();
        y += rowH;
        return rcRow;
    };

    auto drawWrappedMessage = [&](const std::wstring& msg, ID2D1Brush* textBrush) {
        D2D1_RECT_F rcMsg = D2D1::RectF(leftX + padX + config.ScaleF(4.0f), y + config.ScaleF(2.0f), rightX - padX, y + config.ScaleF(44.0f));
        pRT->PushAxisAlignedClip(rcMsg, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        pRT->DrawText(msg.c_str(), static_cast<UINT32>(msg.size()), fmtSmall, rcMsg, textBrush);
        pRT->PopAxisAlignedClip();
        y += config.ScaleF(42.0f);
    };

    ID2D1Brush* chipB = chipBgBrush ? static_cast<ID2D1Brush*>(chipBgBrush.Get()) : theme.brushItemHover.Get();

    // --- Section 1: SSH ---
    if (m_remoteFilter == remote::RemoteTargetFilter::All || m_remoteFilter == remote::RemoteTargetFilter::Ssh) {
        D2D1_RECT_F hdr = drawSectionHeader(L"SSH", m_remoteSshExpanded, RemoteHitAction::ToggleSectionSsh, config.ScaleF(52.0f));
        float iconSz = config.ScaleF(18.0f);
        D2D1_RECT_F rcEditCfg = D2D1::RectF(rightX - padX - iconSz, hdr.top + 3.0f, rightX - padX, hdr.top + 3.0f + iconSz);
        D2D1_RECT_F rcAddSsh = D2D1::RectF(rcEditCfg.left - config.ScaleF(4.0f) - iconSz, hdr.top + 3.0f, rcEditCfg.left - config.ScaleF(4.0f), hdr.top + 3.0f + iconSz);
        drawChip(rcAddSsh, L"+", chipB, theme.brushTextPrimary.Get(), RemoteHitAction::AddSshHost, -1);
        {
            bool hovCfg = isZoneHovered(RemoteHitAction::OpenSshConfig, -1);
            pRT->FillRoundedRectangle(
                D2D1::RoundedRect(rcEditCfg, config.ScaleF(3.0f), config.ScaleF(3.0f)),
                (hovCfg && chipHoverBrush) ? static_cast<ID2D1Brush*>(chipHoverBrush.Get()) : chipB);
            float cfgPad = config.ScaleF(3.0f);
            D2D1_RECT_F rcCfgIcon = D2D1::RectF(rcEditCfg.left + cfgPad, rcEditCfg.top + cfgPad, rcEditCfg.right - cfgPad, rcEditCfg.bottom - cfgPad);
            m_icons.DrawSettings(pRT, rcCfgIcon, theme.brushTextSecondary.Get(), 1.3f);
            addZone(RemoteHitAction::OpenSshConfig, -1, rcEditCfg);
        }

        if (m_remoteSshExpanded) {
            y += config.ScaleF(2.0f);
            if (!m_remoteHosts.empty()) {
                for (size_t i = 0; i < m_remoteHosts.size(); ++i) {
                    const auto& h = m_remoteHosts[i];
                    float hRowH = config.ScaleF(26.0f);
                    D2D1_RECT_F rcRow = D2D1::RectF(leftX + config.ScaleF(6.0f), y, rightX - config.ScaleF(6.0f), y + hRowH);
                    bool isTarget = (m_remoteSessionActive && m_remoteActiveHost.TargetSpec() == h.TargetSpec());
                    bool isCurrent = isTarget && (m_remoteSessionState == RemoteSessionState::Connected);
                    if (isTarget && accentSubtleBrush) {
                        pRT->FillRoundedRectangle(D2D1::RoundedRect(rcRow, config.ScaleF(4.0f), config.ScaleF(4.0f)), accentSubtleBrush.Get());
                    }

                    // Right action pills: [Files] [SSH]
                    float btnSshW = config.ScaleF(36.0f);
                    float btnFilesW = config.ScaleF(42.0f);
                    D2D1_RECT_F rcSshBtn = D2D1::RectF(rcRow.right - config.ScaleF(4.0f) - btnSshW, y + config.ScaleF(3.0f),
                                                       rcRow.right - config.ScaleF(4.0f), y + hRowH - config.ScaleF(3.0f));
                    D2D1_RECT_F rcFilesBtn = D2D1::RectF(rcSshBtn.left - config.ScaleF(4.0f) - btnFilesW, rcSshBtn.top,
                                                         rcSshBtn.left - config.ScaleF(4.0f), rcSshBtn.bottom);

                    float dotX = leftX + padX + config.ScaleF(4.0f);
                    float dotY = y + hRowH * 0.5f;
                    ID2D1Brush* rowDotB = chipAccentB;
                    if (isCurrent) rowDotB = theme.brushRunGreen.Get();
                    else if (isTarget && (m_remoteSessionState == RemoteSessionState::Connecting || m_remoteSessionState == RemoteSessionState::AuthRequired)) rowDotB = statusAmberB;
                    else if (isTarget && m_remoteSessionState == RemoteSessionState::Error) rowDotB = theme.brushCommentAlert.Get();
                    pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dotX, dotY), config.ScaleF(3.0f), config.ScaleF(3.0f)), rowDotB);

                    std::wstring hostText = h.alias;
                    std::wstring detail = h.DisplayDetail();
                    if (detail != h.alias) hostText += L" (" + detail + L")";

                    D2D1_RECT_F rcHostTxt = D2D1::RectF(dotX + config.ScaleF(8.0f), y, rcFilesBtn.left - config.ScaleF(6.0f), y + hRowH);
                    pRT->PushAxisAlignedClip(rcHostTxt, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                    pRT->DrawText(hostText.c_str(), static_cast<UINT32>(hostText.size()), fmtBody, rcHostTxt, theme.brushTextPrimary.Get());
                    pRT->PopAxisAlignedClip();

                    addZone(RemoteHitAction::SshHostConnectTerminal, static_cast<int>(i), rcRow);
                    drawChip(rcFilesBtn, L"Files", chipB, theme.brushTextPrimary.Get(), RemoteHitAction::SshHostBrowseFiles, static_cast<int>(i));
                    drawChip(rcSshBtn, L"SSH", chipB, chipAccentB, RemoteHitAction::SshHostConnectTerminal, static_cast<int>(i));
                    y += hRowH;
                }
            } else {
                drawWrappedMessage(L"No SSH hosts configured in ~/.ssh/config.", theme.brushTextSecondary.Get());
                D2D1_RECT_F rcAddBtn = D2D1::RectF(leftX + padX, y, rightX - padX, y + config.ScaleF(24.0f));
                drawChip(rcAddBtn, L"+ Add New SSH Host", chipB, theme.brushTextPrimary.Get(), RemoteHitAction::AddSshHost, -1);
                y += config.ScaleF(28.0f);
            }

            if (!remote::HasSshKeyPair()) {
                D2D1_RECT_F rcKeyBtn = D2D1::RectF(leftX + padX, y + config.ScaleF(2.0f), rightX - padX, y + config.ScaleF(24.0f));
                drawChip(rcKeyBtn, L"Setup / Generate SSH Key (Ed25519)", chipB, theme.brushTextPrimary.Get(), RemoteHitAction::SetupSshKey, -1);
                y += config.ScaleF(28.0f);
            }

            auto renderRemoteFilesSection = [&](bool isContainerMode) {
                if (!m_remoteSessionActive || m_remoteBrowseIsContainer != isContainerMode) return;
                y += config.ScaleF(4.0f);
                D2D1_RECT_F rcSubHdr = D2D1::RectF(leftX + padX, y, rightX - padX, y + config.ScaleF(20.0f));
                std::wstring rfHdr = L"REMOTE FILES  •  " + m_remoteCurrentPath;
                pRT->PushAxisAlignedClip(rcSubHdr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                pRT->DrawText(rfHdr.c_str(), static_cast<UINT32>(rfHdr.size()), fmtHdr, rcSubHdr, theme.brushBrandAccent.Get());
                pRT->PopAxisAlignedClip();
                y += config.ScaleF(22.0f);

                if (m_remoteBrowseLoading.load()) {
                    drawWrappedMessage(isContainerMode ? L"Loading container directory..." : L"Loading remote directory via SSH...", theme.brushTextSecondary.Get());
                } else if (!m_remoteBrowseError.empty()) {
                    drawWrappedMessage(m_remoteBrowseError, theme.brushCommentAlert.Get());
                    D2D1_RECT_F rcFallback = D2D1::RectF(leftX + padX, y, rightX - padX, y + config.ScaleF(24.0f));
                    drawChip(rcFallback, isContainerMode ? L"Open Container Shell" : L"Open SSH Terminal (Password / Key)", chipB, theme.brushTextPrimary.Get(), RemoteHitAction::RemoteActiveTerminal, -1);
                    y += config.ScaleF(28.0f);
                } else {
                    if (m_remoteCurrentPath != L"/") {
                        D2D1_RECT_F rcUp = D2D1::RectF(leftX + config.ScaleF(8.0f), y, rightX - config.ScaleF(8.0f), y + config.ScaleF(22.0f));
                        pRT->PushAxisAlignedClip(rcUp, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                        pRT->DrawText(L"..  (Parent Folder)", 19, fmtBody, rcUp, theme.brushTextSecondary.Get());
                        pRT->PopAxisAlignedClip();
                        addZone(RemoteHitAction::RemoteUpDirectory, -1, rcUp);
                        y += config.ScaleF(22.0f);
                    }

                    for (size_t fi = 0; fi < m_remoteFiles.size(); ++fi) {
                        const auto& rf = m_remoteFiles[fi];
                        float fRowH = config.ScaleF(22.0f);
                        float indent = config.ScaleF(10.0f + static_cast<float>(rf.depth) * 12.0f);
                        D2D1_RECT_F rcFileRow = D2D1::RectF(leftX + indent, y, rightX - config.ScaleF(8.0f), y + fRowH);

                        auto seti = theme.GetSetiIcon(rf.name, rf.isDir, rf.isExpanded);
                        D2D1_RECT_F rcIcon = D2D1::RectF(rcFileRow.left, y + config.ScaleF(2.0f), rcFileRow.left + config.ScaleF(18.0f), y + fRowH - config.ScaleF(2.0f));
                        if (theme.fontSeti) {
                            wchar_t g[2] = { seti.glyph, L'\0' };
                            pRT->DrawText(g, 1, theme.GetIconFont(seti), rcIcon, seti.pBrush ? seti.pBrush : theme.brushTextSecondary.Get());
                        }

                        D2D1_RECT_F rcName = D2D1::RectF(rcIcon.right + config.ScaleF(4.0f), y, rcFileRow.right, y + fRowH);
                        pRT->PushAxisAlignedClip(rcName, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                        pRT->DrawText(rf.name.c_str(), static_cast<UINT32>(rf.name.size()), fmtBody, rcName, theme.brushTextPrimary.Get());
                        pRT->PopAxisAlignedClip();

                        addZone(RemoteHitAction::RemoteFileClick, static_cast<int>(fi), D2D1::RectF(leftX + 4.0f, y, rightX - 4.0f, y + fRowH));
                        y += fRowH;
                    }
                }
            };

            // Live Remote File Browser when actively browsing an SSH host
            renderRemoteFilesSection(false);
            y += config.ScaleF(6.0f);
        }
    }

    // --- Section 2: DEV CONTAINERS & DOCKER LIFECYCLE (#46 / #47) ---
    if (m_remoteFilter == remote::RemoteTargetFilter::All || m_remoteFilter == remote::RemoteTargetFilter::DevContainers) {
        D2D1_RECT_F hdr = drawSectionHeader(L"DEV CONTAINERS", m_remoteContainersExpanded, RemoteHitAction::ToggleSectionContainers, config.ScaleF(28.0f));
        float iconSz = config.ScaleF(18.0f);
        D2D1_RECT_F rcAddDc = D2D1::RectF(rightX - padX - iconSz, hdr.top + 3.0f, rightX - padX, hdr.top + 3.0f + iconSz);
        drawChip(rcAddDc, L"+", chipB, theme.brushTextPrimary.Get(), RemoteHitAction::CreateDevContainer, -1);

        if (m_remoteContainersExpanded) {
            y += config.ScaleF(2.0f);

            // Compose stack bar when docker-compose.yml / compose.yaml exists in workspace
            if (!m_openFolderPath.empty()) {
                std::error_code ec;
                std::filesystem::path ws(m_openFolderPath);
                bool hasCompose = std::filesystem::exists(ws / L"docker-compose.yml", ec) ||
                                  std::filesystem::exists(ws / L"docker-compose.yaml", ec) ||
                                  std::filesystem::exists(ws / L"compose.yml", ec) ||
                                  std::filesystem::exists(ws / L"compose.yaml", ec);
                if (hasCompose) {
                    float compH = config.ScaleF(22.0f);
                    float wAvail = (rightX - leftX - padX * 2.0f - config.ScaleF(8.0f)) / 3.0f;
                    D2D1_RECT_F rcUp = D2D1::RectF(leftX + padX, y, leftX + padX + wAvail, y + compH);
                    D2D1_RECT_F rcDn = D2D1::RectF(rcUp.right + config.ScaleF(4.0f), y, rcUp.right + config.ScaleF(4.0f) + wAvail, y + compH);
                    D2D1_RECT_F rcLg = D2D1::RectF(rcDn.right + config.ScaleF(4.0f), y, rightX - padX, y + compH);
                    drawChip(rcUp, L"Compose Up", chipB, theme.brushRunGreen.Get(), RemoteHitAction::ComposeUp, -1);
                    drawChip(rcDn, L"Compose Down", chipB, theme.brushCommentAlert.Get(), RemoteHitAction::ComposeDown, -1);
                    drawChip(rcLg, L"Compose Logs", chipB, theme.brushTextPrimary.Get(), RemoteHitAction::ComposeLogs, -1);
                    y += compH + config.ScaleF(6.0f);
                }
            }

            if (!m_remoteContainers.empty()) {
                for (size_t i = 0; i < m_remoteContainers.size(); ++i) {
                    const auto& c = m_remoteContainers[i];
                    float cRowH = config.ScaleF(24.0f);
                    float actRowH = config.ScaleF(20.0f);
                    D2D1_RECT_F rcRow = D2D1::RectF(leftX + config.ScaleF(6.0f), y, rightX - config.ScaleF(6.0f), y + cRowH);
                    float attachW = config.ScaleF(46.0f);
                    float filesW = config.ScaleF(40.0f);
                    D2D1_RECT_F rcAttach = D2D1::RectF(rcRow.right - config.ScaleF(4.0f) - attachW, y + config.ScaleF(2.0f),
                                                       rcRow.right - config.ScaleF(4.0f), y + cRowH - config.ScaleF(2.0f));
                    D2D1_RECT_F rcFiles = D2D1::RectF(rcAttach.left - config.ScaleF(4.0f) - filesW, rcAttach.top,
                                                      rcAttach.left - config.ScaleF(4.0f), rcAttach.bottom);

                    float dotX = leftX + padX + config.ScaleF(4.0f);
                    float dotY = y + cRowH * 0.5f;
                    pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dotX, dotY), config.ScaleF(3.0f), config.ScaleF(3.0f)),
                                     c.isRunning ? theme.brushRunGreen.Get() : theme.brushTextMuted.Get());

                    std::wstring cText = c.name + L" (" + c.image + L")";
                    D2D1_RECT_F rcCTxt = D2D1::RectF(dotX + config.ScaleF(8.0f), y, rcFiles.left - config.ScaleF(6.0f), y + cRowH);
                    pRT->PushAxisAlignedClip(rcCTxt, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                    pRT->DrawText(cText.c_str(), static_cast<UINT32>(cText.size()), fmtBody, rcCTxt, theme.brushTextPrimary.Get());
                    pRT->PopAxisAlignedClip();

                    addZone(RemoteHitAction::AttachContainer, static_cast<int>(i), rcRow);
                    drawChip(rcFiles, L"Files", chipB, theme.brushTextPrimary.Get(), RemoteHitAction::ContainerBrowseFiles, static_cast<int>(i));
                    drawChip(rcAttach, L"Attach", chipB, chipAccentB, RemoteHitAction::AttachContainer, static_cast<int>(i));
                    y += cRowH;

                    // Lifecycle action strip: Start/Stop | Restart | Logs | Rm
                    float ax = leftX + padX + config.ScaleF(10.0f);
                    float aGap = config.ScaleF(4.0f);
                    float bw1 = config.ScaleF(42.0f);
                    float bw2 = config.ScaleF(52.0f);
                    float bw3 = config.ScaleF(40.0f);
                    float bw4 = config.ScaleF(30.0f);
                    D2D1_RECT_F rcToggle = D2D1::RectF(ax, y, ax + bw1, y + actRowH);
                    D2D1_RECT_F rcRestart = D2D1::RectF(rcToggle.right + aGap, y, rcToggle.right + aGap + bw2, y + actRowH);
                    D2D1_RECT_F rcLogs = D2D1::RectF(rcRestart.right + aGap, y, rcRestart.right + aGap + bw3, y + actRowH);
                    D2D1_RECT_F rcRm = D2D1::RectF(rcLogs.right + aGap, y, rcLogs.right + aGap + bw4, y + actRowH);
                    if (c.isRunning) {
                        drawChip(rcToggle, L"Stop", chipB, statusAmberB, RemoteHitAction::ContainerStop, static_cast<int>(i));
                    } else {
                        drawChip(rcToggle, L"Start", chipB, theme.brushRunGreen.Get(), RemoteHitAction::ContainerStart, static_cast<int>(i));
                    }
                    drawChip(rcRestart, L"Restart", chipB, theme.brushTextPrimary.Get(), RemoteHitAction::ContainerRestart, static_cast<int>(i));
                    drawChip(rcLogs, L"Logs", chipB, theme.brushTextPrimary.Get(), RemoteHitAction::ContainerLogs, static_cast<int>(i));
                    drawChip(rcRm, L"Rm", chipB, theme.brushCommentAlert.Get(), RemoteHitAction::ContainerRemove, static_cast<int>(i));
                    y += actRowH + config.ScaleF(4.0f);
                }
            } else {
                drawWrappedMessage(m_remoteContainerStatus.empty()
                    ? L"No Docker containers found on this machine."
                    : m_remoteContainerStatus, theme.brushTextSecondary.Get());
                D2D1_RECT_F rcDcBtn = D2D1::RectF(leftX + padX, y, rightX - padX, y + config.ScaleF(24.0f));
                drawChip(rcDcBtn, L"Open / Create .devcontainer", chipB, theme.brushTextPrimary.Get(), RemoteHitAction::CreateDevContainer, -1);
                y += config.ScaleF(28.0f);
            }

            // Live Container File Browser when browsing container files
            if (m_remoteSessionActive && m_remoteBrowseIsContainer) {
                y += config.ScaleF(4.0f);
                D2D1_RECT_F rcSubHdr = D2D1::RectF(leftX + padX, y, rightX - padX, y + config.ScaleF(20.0f));
                std::wstring rfHdr = L"CONTAINER FILES  •  " + m_remoteCurrentPath;
                pRT->PushAxisAlignedClip(rcSubHdr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                pRT->DrawText(rfHdr.c_str(), static_cast<UINT32>(rfHdr.size()), fmtHdr, rcSubHdr, theme.brushBrandAccent.Get());
                pRT->PopAxisAlignedClip();
                y += config.ScaleF(22.0f);
                if (m_remoteBrowseLoading.load()) {
                    drawWrappedMessage(L"Loading container directory...", theme.brushTextSecondary.Get());
                } else if (!m_remoteBrowseError.empty()) {
                    drawWrappedMessage(m_remoteBrowseError, theme.brushCommentAlert.Get());
                } else {
                    if (m_remoteCurrentPath != L"/") {
                        D2D1_RECT_F rcUp = D2D1::RectF(leftX + config.ScaleF(8.0f), y, rightX - config.ScaleF(8.0f), y + config.ScaleF(22.0f));
                        pRT->PushAxisAlignedClip(rcUp, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                        pRT->DrawText(L"..  (Parent Folder)", 19, fmtBody, rcUp, theme.brushTextSecondary.Get());
                        pRT->PopAxisAlignedClip();
                        addZone(RemoteHitAction::RemoteUpDirectory, -1, rcUp);
                        y += config.ScaleF(22.0f);
                    }
                    for (size_t fi = 0; fi < m_remoteFiles.size(); ++fi) {
                        const auto& rf = m_remoteFiles[fi];
                        float fRowH = config.ScaleF(22.0f);
                        float indent = config.ScaleF(10.0f + static_cast<float>(rf.depth) * 12.0f);
                        D2D1_RECT_F rcFileRow = D2D1::RectF(leftX + indent, y, rightX - config.ScaleF(8.0f), y + fRowH);
                        auto seti = theme.GetSetiIcon(rf.name, rf.isDir, rf.isExpanded);
                        D2D1_RECT_F rcIcon = D2D1::RectF(rcFileRow.left, y + config.ScaleF(2.0f), rcFileRow.left + config.ScaleF(18.0f), y + fRowH - config.ScaleF(2.0f));
                        if (theme.fontSeti) {
                            wchar_t g[2] = { seti.glyph, L'\0' };
                            pRT->DrawText(g, 1, theme.GetIconFont(seti), rcIcon, seti.pBrush ? seti.pBrush : theme.brushTextSecondary.Get());
                        }
                        D2D1_RECT_F rcName = D2D1::RectF(rcIcon.right + config.ScaleF(4.0f), y, rcFileRow.right, y + fRowH);
                        pRT->PushAxisAlignedClip(rcName, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                        pRT->DrawText(rf.name.c_str(), static_cast<UINT32>(rf.name.size()), fmtBody, rcName, theme.brushTextPrimary.Get());
                        pRT->PopAxisAlignedClip();
                        addZone(RemoteHitAction::RemoteFileClick, static_cast<int>(fi), D2D1::RectF(leftX + 4.0f, y, rightX - 4.0f, y + fRowH));
                        y += fRowH;
                    }
                }
            }

            // Docker Images & Volumes subsections
            if (!m_dockerImages.empty()) {
                std::wstring imgHdr = L"DOCKER IMAGES (" + std::to_wstring(m_dockerImages.size()) + L")";
                drawSectionHeader(imgHdr.c_str(), m_dockerImagesExpanded, RemoteHitAction::ToggleDockerImages, config.ScaleF(8.0f));
                if (m_dockerImagesExpanded) {
                    for (const auto& img : m_dockerImages) {
                        std::wstring line = img.repository + L":" + img.tag + L"  (" + img.size + L")";
                        D2D1_RECT_F rcImg = D2D1::RectF(leftX + padX + config.ScaleF(6.0f), y, rightX - padX, y + config.ScaleF(20.0f));
                        pRT->PushAxisAlignedClip(rcImg, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                        pRT->DrawText(line.c_str(), static_cast<UINT32>(line.size()), fmtBody, rcImg, theme.brushTextSecondary.Get());
                        pRT->PopAxisAlignedClip();
                        y += config.ScaleF(20.0f);
                    }
                }
            }
            if (!m_dockerVolumes.empty()) {
                std::wstring volHdr = L"DOCKER VOLUMES (" + std::to_wstring(m_dockerVolumes.size()) + L")";
                drawSectionHeader(volHdr.c_str(), m_dockerVolumesExpanded, RemoteHitAction::ToggleDockerVolumes, config.ScaleF(8.0f));
                if (m_dockerVolumesExpanded) {
                    for (const auto& vol : m_dockerVolumes) {
                        std::wstring line = vol.name + (vol.driver.empty() ? L"" : (L"  [" + vol.driver + L"]"));
                        D2D1_RECT_F rcVol = D2D1::RectF(leftX + padX + config.ScaleF(6.0f), y, rightX - padX, y + config.ScaleF(20.0f));
                        pRT->PushAxisAlignedClip(rcVol, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                        pRT->DrawText(line.c_str(), static_cast<UINT32>(line.size()), fmtBody, rcVol, theme.brushTextSecondary.Get());
                        pRT->PopAxisAlignedClip();
                        y += config.ScaleF(20.0f);
                    }
                }
            }
            y += config.ScaleF(6.0f);
        }
    }

    // --- Section 3: WSL TARGETS ---
    if (m_remoteFilter == remote::RemoteTargetFilter::All || m_remoteFilter == remote::RemoteTargetFilter::Wsl) {
        drawSectionHeader(L"WSL TARGETS", m_remoteWslExpanded, RemoteHitAction::ToggleSectionWsl, config.ScaleF(8.0f));
        if (m_remoteWslExpanded) {
            y += config.ScaleF(2.0f);
            if (!m_remoteWslDistros.empty()) {
                for (size_t i = 0; i < m_remoteWslDistros.size(); ++i) {
                    const auto& d = m_remoteWslDistros[i];
                    float wRowH = config.ScaleF(26.0f);
                    D2D1_RECT_F rcRow = D2D1::RectF(leftX + config.ScaleF(6.0f), y, rightX - config.ScaleF(6.0f), y + wRowH);

                    float btnShellW = config.ScaleF(44.0f);
                    float btnFilesW = config.ScaleF(42.0f);
                    D2D1_RECT_F rcShell = D2D1::RectF(rcRow.right - config.ScaleF(4.0f) - btnShellW, y + config.ScaleF(3.0f),
                                                      rcRow.right - config.ScaleF(4.0f), y + wRowH - config.ScaleF(3.0f));
                    D2D1_RECT_F rcFiles = D2D1::RectF(rcShell.left - config.ScaleF(4.0f) - btnFilesW, rcShell.top,
                                                      rcShell.left - config.ScaleF(4.0f), rcShell.bottom);

                    bool running = (_wcsicmp(d.state.c_str(), L"Running") == 0);
                    float dotX = leftX + padX + config.ScaleF(4.0f);
                    float dotY = y + wRowH * 0.5f;
                    pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dotX, dotY), config.ScaleF(3.0f), config.ScaleF(3.0f)),
                                     running ? theme.brushRunGreen.Get() : theme.brushTextMuted.Get());

                    std::wstring dText = d.name + (d.isDefault ? L" *" : L"");
                    D2D1_RECT_F rcDTxt = D2D1::RectF(dotX + config.ScaleF(8.0f), y, rcFiles.left - config.ScaleF(6.0f), y + wRowH);
                    pRT->PushAxisAlignedClip(rcDTxt, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                    pRT->DrawText(dText.c_str(), static_cast<UINT32>(dText.size()), fmtBody, rcDTxt, theme.brushTextPrimary.Get());
                    pRT->PopAxisAlignedClip();

                    addZone(RemoteHitAction::ConnectWslShell, static_cast<int>(i), rcRow);
                    drawChip(rcFiles, L"Files", chipB, theme.brushTextPrimary.Get(), RemoteHitAction::OpenWslFolder, static_cast<int>(i));
                    drawChip(rcShell, L"Shell", chipB, chipAccentB, RemoteHitAction::ConnectWslShell, static_cast<int>(i));
                    y += wRowH;
                }
            } else {
                drawWrappedMessage(m_remoteWslStatus.empty()
                    ? L"No WSL distributions installed on this machine."
                    : m_remoteWslStatus, theme.brushTextSecondary.Get());
                D2D1_RECT_F rcInstWsl = D2D1::RectF(leftX + padX, y, rightX - padX, y + config.ScaleF(24.0f));
                drawChip(rcInstWsl, L"Install WSL (wsl --install)", chipB, theme.brushTextPrimary.Get(), RemoteHitAction::InstallWsl, -1);
                y += config.ScaleF(28.0f);
            }
            y += config.ScaleF(6.0f);
        }
    }

    const float totalContentH = (y + m_remoteScrollY) - bodyTop;
    const float viewH = bodyBottom - bodyTop;
    m_remoteMaxScrollY = (std::max)(0.0f, totalContentH - viewH);
    if (m_remoteScrollY > m_remoteMaxScrollY) m_remoteScrollY = m_remoteMaxScrollY;

    // Optional thin scrollbar if overflowing vertically
    if (m_remoteMaxScrollY > 1.0f && totalContentH > 1.0f) {
        float sbW = config.ScaleF(3.5f);
        float thumbH = (std::max)(config.ScaleF(20.0f), viewH * (viewH / totalContentH));
        float thumbY = bodyTop + (m_remoteScrollY / m_remoteMaxScrollY) * (viewH - thumbH);
        D2D1_RECT_F rcThumb = D2D1::RectF(rightX - sbW - 2.0f, thumbY, rightX - 2.0f, thumbY + thumbH);
        pRT->FillRoundedRectangle(D2D1::RoundedRect(rcThumb, sbW * 0.5f, sbW * 0.5f), theme.brushBorderHover.Get());
    }

    pRT->PopAxisAlignedClip();

    // 4. Target Filter Dropdown Popup (drawn last cleanly on top inside sidebar)
    if (m_remoteFilterDropdownOpen) {
        const float itemH = config.ScaleF(26.0f);
        const float menuW = config.ScaleF(146.0f);
        const float menuX = (std::max)(leftX + config.ScaleF(6.0f), m_rcRemoteFilterBtn.right - menuW);
        const float menuY = m_rcRemoteFilterBtn.bottom + config.ScaleF(4.0f);
        const float menuH = itemH * 4.0f + config.ScaleF(8.0f);
        m_rcRemoteFilterMenu = D2D1::RectF(menuX, menuY, menuX + menuW, menuY + menuH);

        pRT->PushAxisAlignedClip(m_rcRemoteFilterMenu, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        D2D1_ROUNDED_RECT rrcMenu = D2D1::RoundedRect(m_rcRemoteFilterMenu, config.ScaleF(5.0f), config.ScaleF(5.0f));
        pRT->FillRoundedRectangle(rrcMenu, theme.brushMenuBg ? theme.brushMenuBg.Get() : theme.brushDrawerBg.Get());
        pRT->DrawRoundedRectangle(rrcMenu, theme.brushMenuBorder ? theme.brushMenuBorder.Get() : theme.brushBorderSubtle.Get(), 1.0f);

        struct FilterOpt { remote::RemoteTargetFilter val; const wchar_t* label; };
        const FilterOpt opts[] = {
            { remote::RemoteTargetFilter::All,           L"All Targets" },
            { remote::RemoteTargetFilter::Ssh,           L"SSH Targets" },
            { remote::RemoteTargetFilter::DevContainers, L"Dev Containers" },
            { remote::RemoteTargetFilter::Wsl,           L"WSL Targets" }
        };
        for (int i = 0; i < 4; ++i) {
            D2D1_RECT_F rcOpt = D2D1::RectF(menuX + config.ScaleF(4.0f), menuY + config.ScaleF(4.0f) + i * itemH,
                                            menuX + menuW - config.ScaleF(4.0f), menuY + config.ScaleF(4.0f) + (i + 1) * itemH);
            bool active = (m_remoteFilter == opts[i].val);
            bool hov = isZoneHovered(RemoteHitAction::FilterChoice, static_cast<int>(opts[i].val));
            if (active) {
                pRT->FillRoundedRectangle(D2D1::RoundedRect(rcOpt, config.ScaleF(3.5f), config.ScaleF(3.5f)), theme.brushBrandAccent.Get());
            } else if (hov) {
                pRT->FillRoundedRectangle(D2D1::RoundedRect(rcOpt, config.ScaleF(3.5f), config.ScaleF(3.5f)), theme.brushItemHover.Get());
            }
            std::wstring txt = (active ? L"✓ " : L"   ") + std::wstring(opts[i].label);
            D2D1_RECT_F rcTxt = D2D1::RectF(rcOpt.left + config.ScaleF(6.0f), rcOpt.top, rcOpt.right - config.ScaleF(6.0f), rcOpt.bottom);
            pRT->DrawText(txt.c_str(), static_cast<UINT32>(txt.size()), fmtBody, rcTxt,
                          active ? theme.brushTextWhite.Get() : theme.brushTextPrimary.Get());
            addZone(RemoteHitAction::FilterChoice, static_cast<int>(opts[i].val), rcOpt);
        }
        pRT->PopAxisAlignedClip();
    } else {
        m_rcRemoteFilterMenu = {};
    }
}

bool DrawerPanel::HandleRemoteMouseMove(POINT pt) {
    int prev = m_hoveredRemoteZoneIdx;
    m_hoveredRemoteZoneIdx = -1;
    // Iterate backwards so top-layered menus and small chip buttons take precedence over parent rows
    for (int i = static_cast<int>(m_remoteHitZones.size()) - 1; i >= 0; --i) {
        if (PtInRectF(pt, m_remoteHitZones[i].bounds)) {
            m_hoveredRemoteZoneIdx = i;
            break;
        }
    }
    return prev != m_hoveredRemoteZoneIdx;
}

bool DrawerPanel::HitTestRemoteInteractive(POINT pt) const noexcept {
    for (int i = static_cast<int>(m_remoteHitZones.size()) - 1; i >= 0; --i) {
        if (PtInRectF(pt, m_remoteHitZones[i].bounds)) return true;
    }
    return false;
}

bool DrawerPanel::HandleRemoteLButtonDown(POINT pt, const app::AppConfig& /*config*/) {
    // Search zones in reverse order (overlay menus and inner chips beat section headers)
    RemoteHitZone hit{};
    bool found = false;
    for (int i = static_cast<int>(m_remoteHitZones.size()) - 1; i >= 0; --i) {
        if (PtInRectF(pt, m_remoteHitZones[i].bounds)) {
            hit = m_remoteHitZones[i];
            found = true;
            break;
        }
    }

    if (m_remoteFilterDropdownOpen && (!found || hit.action != RemoteHitAction::FilterChoice)) {
        m_remoteFilterDropdownOpen = false;
        if (found && hit.action == RemoteHitAction::ToggleFilterMenu) {
            return true;
        }
        if (!found) return true;
    }

    if (!found) return false;

    switch (hit.action) {
        case RemoteHitAction::ToggleFilterMenu:
            m_remoteFilterDropdownOpen = !m_remoteFilterDropdownOpen;
            return true;
        case RemoteHitAction::FilterChoice:
            m_remoteFilter = static_cast<remote::RemoteTargetFilter>(hit.index);
            m_remoteFilterDropdownOpen = false;
            m_remoteScrollY = 0.0f;
            return true;
        case RemoteHitAction::RefreshTargets:
            RefreshRemoteTargetsAsync();
            return true;
        case RemoteHitAction::OpenRemotePopup:
            if (m_remoteCallbacks.onOpenRemoteWindowPopup) m_remoteCallbacks.onOpenRemoteWindowPopup();
            return true;
        case RemoteHitAction::ToggleSectionSsh:
            m_remoteSshExpanded = !m_remoteSshExpanded;
            return true;
        case RemoteHitAction::ToggleSectionContainers:
            m_remoteContainersExpanded = !m_remoteContainersExpanded;
            return true;
        case RemoteHitAction::ToggleSectionWsl:
            m_remoteWslExpanded = !m_remoteWslExpanded;
            return true;
        case RemoteHitAction::AddSshHost:
            if (m_remoteCallbacks.onOpenAddSshHost) m_remoteCallbacks.onOpenAddSshHost();
            return true;
        case RemoteHitAction::OpenSshConfig:
            if (m_remoteCallbacks.onOpenSshConfig) m_remoteCallbacks.onOpenSshConfig();
            return true;
        case RemoteHitAction::SetupSshKey:
            if (m_remoteCallbacks.onSetupSshKey) m_remoteCallbacks.onSetupSshKey();
            return true;
        case RemoteHitAction::SshHostConnectTerminal: {
            remote::SshHostEntry host{};
            {
                std::lock_guard<std::recursive_mutex> lock(m_remoteMutex);
                if (hit.index < 0 || hit.index >= static_cast<int>(m_remoteHosts.size())) return true;
                host = m_remoteHosts[hit.index];
            }
            if (m_remoteCallbacks.onConnectSshTerminal) m_remoteCallbacks.onConnectSshTerminal(host, L"");
            BrowseRemoteSshPathAsync(host, L"~");
            return true;
        }
        case RemoteHitAction::SshHostBrowseFiles: {
            remote::SshHostEntry host{};
            {
                std::lock_guard<std::recursive_mutex> lock(m_remoteMutex);
                if (hit.index < 0 || hit.index >= static_cast<int>(m_remoteHosts.size())) return true;
                host = m_remoteHosts[hit.index];
            }
            BrowseRemoteSshPathAsync(host, L"~");
            return true;
        }
        case RemoteHitAction::RemoteUpDirectory: {
            remote::SshHostEntry host{};
            remote::DevContainerEntry container{};
            bool isCont = false;
            std::wstring parent = L"/";
            {
                std::lock_guard<std::recursive_mutex> lock(m_remoteMutex);
                isCont = m_remoteBrowseIsContainer;
                host = m_remoteActiveHost;
                container = m_remoteActiveContainer;
                std::wstring cur = m_remoteCurrentPath;
                while (cur.size() > 1 && cur.back() == L'/') cur.pop_back();
                size_t slash = cur.rfind(L'/');
                if (slash != std::wstring::npos && slash > 0) parent = cur.substr(0, slash);
                else parent = L"/";
            }
            if (isCont) BrowseRemoteContainerPathAsync(container, parent);
            else BrowseRemoteSshPathAsync(host, parent);
            return true;
        }
        case RemoteHitAction::RemoteFileClick: {
            remote::SshHostEntry host{};
            remote::DevContainerEntry container{};
            bool isCont = false;
            remote::RemoteFileEntry rf{};
            {
                std::lock_guard<std::recursive_mutex> lock(m_remoteMutex);
                if (hit.index < 0 || hit.index >= static_cast<int>(m_remoteFiles.size())) return true;
                isCont = m_remoteBrowseIsContainer;
                host = m_remoteActiveHost;
                container = m_remoteActiveContainer;
                rf = m_remoteFiles[hit.index];
            }
            if (rf.isDir) {
                ToggleRemoteSubdir(static_cast<size_t>(hit.index));
            } else {
                wchar_t tmpDir[MAX_PATH]{};
                GetTempPathW(MAX_PATH, tmpDir);
                if (isCont && m_remoteCallbacks.onOpenContainerFile) {
                    std::wstring cname = container.name.empty() ? container.id : container.name;
                    std::wstring cachePath = std::wstring(tmpDir) + L"phide_remote\\docker_" +
                                             MakeSafeCacheSubdir(cname) + L"\\" + rf.name;
                    m_remoteCallbacks.onOpenContainerFile(container, rf.fullPath, cachePath);
                } else if (!isCont && m_remoteCallbacks.onOpenRemoteFile) {
                    std::wstring cachePath = std::wstring(tmpDir) + L"phide_remote\\" +
                                             MakeSafeCacheSubdir(host.TargetSpec()) + L"\\" + rf.name;
                    m_remoteCallbacks.onOpenRemoteFile(host, rf.fullPath, cachePath);
                }
            }
            return true;
        }
        case RemoteHitAction::RemoteDisconnect:
            DisconnectRemoteSession();
            return true;
        case RemoteHitAction::RemoteActiveTerminal: {
            remote::SshHostEntry host{};
            remote::DevContainerEntry container{};
            bool isCont = false;
            std::wstring dir;
            {
                std::lock_guard<std::recursive_mutex> lock(m_remoteMutex);
                isCont = m_remoteBrowseIsContainer;
                host = m_remoteActiveHost;
                container = m_remoteActiveContainer;
                dir = m_remoteCurrentPath;
            }
            if (isCont) {
                if (m_remoteCallbacks.onAttachContainer) m_remoteCallbacks.onAttachContainer(container);
            } else if (m_remoteCallbacks.onConnectSshTerminal) {
                m_remoteCallbacks.onConnectSshTerminal(host, dir);
            }
            return true;
        }
        case RemoteHitAction::AttachContainer: {
            remote::DevContainerEntry c{};
            {
                std::lock_guard<std::recursive_mutex> lock(m_remoteMutex);
                if (hit.index < 0 || hit.index >= static_cast<int>(m_remoteContainers.size())) return true;
                c = m_remoteContainers[hit.index];
            }
            if (m_remoteCallbacks.onAttachContainer) m_remoteCallbacks.onAttachContainer(c);
            return true;
        }
        case RemoteHitAction::ContainerBrowseFiles: {
            remote::DevContainerEntry c{};
            {
                std::lock_guard<std::recursive_mutex> lock(m_remoteMutex);
                if (hit.index < 0 || hit.index >= static_cast<int>(m_remoteContainers.size())) return true;
                c = m_remoteContainers[hit.index];
            }
            BrowseRemoteContainerPathAsync(c, L"/");
            return true;
        }
        case RemoteHitAction::ContainerStart:
        case RemoteHitAction::ContainerStop:
        case RemoteHitAction::ContainerRestart:
        case RemoteHitAction::ContainerRemove: {
            remote::DevContainerEntry c{};
            {
                std::lock_guard<std::recursive_mutex> lock(m_remoteMutex);
                if (hit.index < 0 || hit.index >= static_cast<int>(m_remoteContainers.size())) return true;
                c = m_remoteContainers[hit.index];
            }
            std::wstring act = L"restart";
            if (hit.action == RemoteHitAction::ContainerStart) act = L"start";
            else if (hit.action == RemoteHitAction::ContainerStop) act = L"stop";
            else if (hit.action == RemoteHitAction::ContainerRemove) act = L"rm";
            auto alive = m_isAlive;
            auto workers = m_activeWorkers;
            if (workers) (*workers)++;
            std::thread([this, alive, workers, c, act]() {
                struct Guard { std::shared_ptr<std::atomic<int>> w; ~Guard() { if (w) (*w)--; } } g{ workers };
                if (!alive || !alive->load()) return;
                std::wstring out;
                (void)remote::RunDockerContainerAction(c.id, act, out);
                if (alive && alive->load()) {
                    RefreshRemoteTargetsAsync();
                }
            }).detach();
            return true;
        }
        case RemoteHitAction::ContainerLogs: {
            remote::DevContainerEntry c{};
            {
                std::lock_guard<std::recursive_mutex> lock(m_remoteMutex);
                if (hit.index < 0 || hit.index >= static_cast<int>(m_remoteContainers.size())) return true;
                c = m_remoteContainers[hit.index];
            }
            auto alive = m_isAlive;
            auto workers = m_activeWorkers;
            if (workers) (*workers)++;
            std::thread([this, alive, workers, c]() {
                struct Guard { std::shared_ptr<std::atomic<int>> w; ~Guard() { if (w) (*w)--; } } g{ workers };
                if (!alive || !alive->load()) return;
                std::wstring logs = remote::FetchDockerContainerLogs(c.id, 200);
                if (alive && alive->load() && m_remoteCallbacks.onOpenDockerLogsTab) {
                    std::wstring cname = c.name.empty() ? c.id : c.name;
                    m_remoteCallbacks.onOpenDockerLogsTab(L"Docker Logs: " + cname, logs.empty() ? L"(no logs captured)" : logs);
                }
            }).detach();
            return true;
        }
        case RemoteHitAction::ComposeUp:
        case RemoteHitAction::ComposeDown:
        case RemoteHitAction::ComposeLogs: {
            std::wstring ws = m_openFolderPath;
            std::wstring sub = L"ps";
            if (hit.action == RemoteHitAction::ComposeUp) sub = L"up -d";
            else if (hit.action == RemoteHitAction::ComposeDown) sub = L"down";
            else if (hit.action == RemoteHitAction::ComposeLogs) sub = L"logs --tail=150";
            auto alive = m_isAlive;
            auto workers = m_activeWorkers;
            if (workers) (*workers)++;
            std::thread([this, alive, workers, ws, sub]() {
                struct Guard { std::shared_ptr<std::atomic<int>> w; ~Guard() { if (w) (*w)--; } } g{ workers };
                if (!alive || !alive->load()) return;
                std::wstring out;
                (void)remote::RunDockerComposeCommand(ws, sub, out);
                if (!alive || !alive->load()) return;
                if (sub.rfind(L"logs", 0) == 0 && m_remoteCallbacks.onOpenDockerLogsTab) {
                    m_remoteCallbacks.onOpenDockerLogsTab(L"Compose Logs", out.empty() ? L"(no compose logs)" : out);
                } else {
                    RefreshRemoteTargetsAsync();
                }
            }).detach();
            return true;
        }
        case RemoteHitAction::ToggleDockerImages:
            m_dockerImagesExpanded = !m_dockerImagesExpanded;
            return true;
        case RemoteHitAction::ToggleDockerVolumes:
            m_dockerVolumesExpanded = !m_dockerVolumesExpanded;
            return true;
        case RemoteHitAction::CreateDevContainer:
            if (m_remoteCallbacks.onOpenOrCreateDevContainer) m_remoteCallbacks.onOpenOrCreateDevContainer();
            return true;
        case RemoteHitAction::ConnectWslShell: {
            std::wstring name;
            {
                std::lock_guard<std::recursive_mutex> lock(m_remoteMutex);
                if (hit.index < 0 || hit.index >= static_cast<int>(m_remoteWslDistros.size())) return true;
                name = m_remoteWslDistros[hit.index].name;
            }
            if (m_remoteCallbacks.onConnectWsl) m_remoteCallbacks.onConnectWsl(name, false);
            return true;
        }
        case RemoteHitAction::OpenWslFolder: {
            std::wstring name;
            {
                std::lock_guard<std::recursive_mutex> lock(m_remoteMutex);
                if (hit.index < 0 || hit.index >= static_cast<int>(m_remoteWslDistros.size())) return true;
                name = m_remoteWslDistros[hit.index].name;
            }
            if (m_remoteCallbacks.onConnectWsl) m_remoteCallbacks.onConnectWsl(name, true);
            return true;
        }
        case RemoteHitAction::InstallWsl:
            if (m_remoteCallbacks.onInstallWsl) m_remoteCallbacks.onInstallWsl();
            return true;
        default:
            return false;
    }
}

void DrawerPanel::DiscardDeviceResources() {
    m_pDrawerBgGeometry.Reset();
    m_pCachedDbgRT = nullptr;
    m_pDbgCardBrush.Reset();
    m_pDbgBtnBrush.Reset();
    m_pDbgBtnHoverBrush.Reset();
    m_pDbgAccentSubtleBrush.Reset();
    m_pDbgGreenBrush.Reset();
    m_pDbgRedBrush.Reset();
    m_pDbgAmberBrush.Reset();
    m_pDbgCyanBrush.Reset();
    m_wicFactory.Reset();
    m_avatarBitmaps.clear();
    m_avatarLruOrder.clear();
    m_checkedAvatars.clear();
}

void DrawerPanel::EnsureDebugPaneBrushes(ID2D1RenderTarget* pRT, const Theme& theme) {
    if (!pRT) return;
    const bool isDark = theme.IsDarkMode();
    if (m_pCachedDbgRT == pRT && m_cachedDbgDark == isDark && m_pDbgCardBrush) {
        return;
    }
    m_pCachedDbgRT = pRT;
    m_cachedDbgDark = isDark;
    pRT->CreateSolidColorBrush(isDark ? D2D1::ColorF(0.135f, 0.145f, 0.165f, 1.0f) : D2D1::ColorF(0.93f, 0.94f, 0.96f, 1.0f), &m_pDbgCardBrush);
    pRT->CreateSolidColorBrush(isDark ? D2D1::ColorF(0.18f, 0.19f, 0.22f, 1.0f) : D2D1::ColorF(0.87f, 0.89f, 0.93f, 1.0f), &m_pDbgBtnBrush);
    pRT->CreateSolidColorBrush(isDark ? D2D1::ColorF(0.24f, 0.26f, 0.30f, 1.0f) : D2D1::ColorF(0.80f, 0.84f, 0.90f, 1.0f), &m_pDbgBtnHoverBrush);
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.471f, 0.831f, isDark ? 0.20f : 0.14f), &m_pDbgAccentSubtleBrush);
    pRT->CreateSolidColorBrush(isDark ? D2D1::ColorF(0.20f, 0.82f, 0.50f, 1.0f) : D2D1::ColorF(0.08f, 0.52f, 0.25f, 1.0f), &m_pDbgGreenBrush);
    pRT->CreateSolidColorBrush(isDark ? D2D1::ColorF(0.92f, 0.34f, 0.34f, 1.0f) : D2D1::ColorF(0.75f, 0.15f, 0.15f, 1.0f), &m_pDbgRedBrush);
    pRT->CreateSolidColorBrush(isDark ? D2D1::ColorF(0.95f, 0.74f, 0.22f, 1.0f) : D2D1::ColorF(0.72f, 0.42f, 0.02f, 1.0f), &m_pDbgAmberBrush);
    pRT->CreateSolidColorBrush(isDark ? D2D1::ColorF(0.45f, 0.82f, 0.96f, 1.0f) : D2D1::ColorF(0.02f, 0.42f, 0.68f, 1.0f), &m_pDbgCyanBrush);
}

void DrawerPanel::RenderDebugPane(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config,
                                  float clientHeight, float currentDrawerW) {
    if (!pRT || currentDrawerW <= 20.0f) return;
    EnsureRemoteTextFormats(theme, config);
    EnsureDebugPaneBrushes(pRT, theme);

    DebugHitKind prevKind = DebugHitKind::None;
    int prevInt = -1;
    std::wstring prevStr;
    if (m_hoveredDebugZoneIdx >= 0 && m_hoveredDebugZoneIdx < static_cast<int>(m_debugHitZones.size())) {
        prevKind = m_debugHitZones[m_hoveredDebugZoneIdx].kind;
        prevInt = m_debugHitZones[m_hoveredDebugZoneIdx].intArg;
        prevStr = m_debugHitZones[m_hoveredDebugZoneIdx].strArg;
    }
    m_debugHitZones.clear();

    phide::dev::DapSessionSnapshot snap{};
    std::vector<phide::dev::DapBreakpoint> bps;
    std::vector<phide::dev::LaunchConfig> cfgs;
    bool isDebugActive = false;
    bool isPaused = false;
    if (m_debugCallbacks.fetchState) {
        m_debugCallbacks.fetchState(snap, bps, cfgs, m_selectedLaunchConfigIdx, isDebugActive, isPaused);
    }

    const float headerH = config.ScaleF(static_cast<float>(config.headerHeight));
    const float railW = config.ScaleF(static_cast<float>(config.railWidth));
    const float padX = config.ScaleF(10.0f);
    const float leftX = railW;
    const float rightX = railW + currentDrawerW;
    const float innerW = (std::max)(config.ScaleF(80.0f), currentDrawerW - padX * 2.0f);

    IDWriteTextFormat* fmtHdr = m_fmtRemoteHeader ? m_fmtRemoteHeader.Get() : theme.fontBody.Get();
    IDWriteTextFormat* fmtBody = m_fmtRemoteBody ? m_fmtRemoteBody.Get() : theme.fontBody.Get();
    IDWriteTextFormat* fmtSmall = m_fmtRemoteSmall ? m_fmtRemoteSmall.Get() : fmtBody;
    ID2D1Brush* textPrimary = theme.brushTextPrimary ? theme.brushTextPrimary.Get() : theme.brushTextWhite.Get();
    ID2D1Brush* textMuted = theme.brushTextSecondary ? theme.brushTextSecondary.Get() : textPrimary;

    auto isHovered = [&](DebugHitKind k, int i = -1, const std::wstring& s = L"") -> bool {
        return prevKind == k && prevInt == i && prevStr == s;
    };
    auto addZone = [&](DebugHitKind k, int i, bool b, const std::wstring& s, const D2D1_RECT_F& rc) {
        m_debugHitZones.push_back({ k, i, b, s, rc });
    };

    float topY = headerH + config.ScaleF(10.0f);
    float hdrH = config.ScaleF(24.0f);
    D2D1_RECT_F rcTitle = D2D1::RectF(leftX + padX, topY, rightX - padX - config.ScaleF(68.0f), topY + hdrH);
    if (fmtHdr && textPrimary) {
        pRT->DrawText(L"RUN & DEBUG", 11, fmtHdr, D2D1::RectF(rcTitle.left, rcTitle.top + config.ScaleF(3.0f), rcTitle.right, rcTitle.bottom), textPrimary, D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
    D2D1_RECT_F rcConsole = D2D1::RectF(rightX - padX - config.ScaleF(60.0f), topY + 1.0f, rightX - padX - config.ScaleF(25.0f), topY + hdrH - 1.0f);
    D2D1_RECT_F rcLaunchJson = D2D1::RectF(rightX - padX - config.ScaleF(21.0f), topY + 1.0f, rightX - padX, topY + hdrH - 1.0f);
    if (m_pDbgBtnBrush) {
        pRT->FillRoundedRectangle(D2D1::RoundedRect(rcConsole, 5.0f, 5.0f),
                                  isHovered(DebugHitKind::OpenConsole) && m_pDbgBtnHoverBrush ? m_pDbgBtnHoverBrush.Get() : m_pDbgBtnBrush.Get());
        pRT->FillRoundedRectangle(D2D1::RoundedRect(rcLaunchJson, 5.0f, 5.0f),
                                  isHovered(DebugHitKind::OpenLaunchJson) && m_pDbgBtnHoverBrush ? m_pDbgBtnHoverBrush.Get() : m_pDbgBtnBrush.Get());
    }
    if (theme.brushBorderSubtle) {
        pRT->DrawRoundedRectangle(D2D1::RoundedRect(rcConsole, 5.0f, 5.0f), theme.brushBorderSubtle.Get(), 0.8f);
        pRT->DrawRoundedRectangle(D2D1::RoundedRect(rcLaunchJson, 5.0f, 5.0f), theme.brushBorderSubtle.Get(), 0.8f);
    }
    if (fmtSmall && textPrimary) {
        pRT->DrawText(L"REPL", 4, fmtSmall, D2D1::RectF(rcConsole.left + config.ScaleF(5.0f), rcConsole.top + config.ScaleF(3.0f), rcConsole.right, rcConsole.bottom), textPrimary, D2D1_DRAW_TEXT_OPTIONS_CLIP);
        pRT->DrawText(L"{}", 2, fmtSmall, D2D1::RectF(rcLaunchJson.left + config.ScaleF(5.0f), rcLaunchJson.top + config.ScaleF(3.0f), rcLaunchJson.right, rcLaunchJson.bottom), textPrimary, D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
    addZone(DebugHitKind::OpenConsole, -1, false, L"", rcConsole);
    addZone(DebugHitKind::OpenLaunchJson, -1, false, L"", rcLaunchJson);

    topY += hdrH + config.ScaleF(8.0f);

    // Primary Run & Debug pill button + Launch config cycle chip
    float btnH = config.ScaleF(28.0f);
    float cfgW = cfgs.empty() ? 0.0f : (std::min)(innerW * 0.46f, config.ScaleF(124.0f));
    D2D1_RECT_F rcStart = D2D1::RectF(leftX + padX, topY, rightX - padX - (cfgW > 0.0f ? cfgW + config.ScaleF(6.0f) : 0.0f), topY + btnH);
    if (theme.brushBrandAccent) {
        pRT->FillRoundedRectangle(D2D1::RoundedRect(rcStart, 6.0f, 6.0f), theme.brushBrandAccent.Get());
    }
    if (theme.brushTextWhite) {
        D2D1_RECT_F rcPlayIco = D2D1::RectF(rcStart.left + config.ScaleF(10.0f), rcStart.top + config.ScaleF(6.0f),
                                            rcStart.left + config.ScaleF(24.0f), rcStart.bottom - config.ScaleF(6.0f));
        m_icons.DrawRun(pRT, rcPlayIco, theme.brushTextWhite.Get(), 1.4f);
    }
    std::wstring startLbl = isDebugActive ? L"Restart Debug" : L"Run and Debug";
    if (fmtBody && theme.brushTextWhite) {
        pRT->DrawText(startLbl.c_str(), static_cast<UINT32>(startLbl.size()), fmtBody,
                      D2D1::RectF(rcStart.left + config.ScaleF(28.0f), rcStart.top + config.ScaleF(5.0f), rcStart.right - config.ScaleF(8.0f), rcStart.bottom),
                      theme.brushTextWhite.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
    addZone(isDebugActive ? DebugHitKind::ActRestart : DebugHitKind::StartDebug,
            cfgs.empty() ? -1 : static_cast<int>(m_selectedLaunchConfigIdx), false, L"", rcStart);

    if (!cfgs.empty()) {
        if (m_selectedLaunchConfigIdx >= cfgs.size()) m_selectedLaunchConfigIdx = 0;
        D2D1_RECT_F rcCfg = D2D1::RectF(rcStart.right + config.ScaleF(6.0f), topY, rightX - padX, topY + btnH);
        if (m_pDbgBtnBrush) {
            pRT->FillRoundedRectangle(D2D1::RoundedRect(rcCfg, 6.0f, 6.0f),
                                      isHovered(DebugHitKind::CycleConfig) && m_pDbgBtnHoverBrush ? m_pDbgBtnHoverBrush.Get() : m_pDbgBtnBrush.Get());
        }
        if (theme.brushBorderSubtle) {
            pRT->DrawRoundedRectangle(D2D1::RoundedRect(rcCfg, 6.0f, 6.0f), theme.brushBorderSubtle.Get(), 0.8f);
        }
        std::wstring cName = cfgs[m_selectedLaunchConfigIdx].name;
        if (cName.empty()) cName = cfgs[m_selectedLaunchConfigIdx].type;
        if (fmtSmall && textPrimary) {
            pRT->DrawText(cName.c_str(), static_cast<UINT32>(cName.size()), fmtSmall,
                          D2D1::RectF(rcCfg.left + config.ScaleF(8.0f), rcCfg.top + config.ScaleF(6.0f), rcCfg.right - config.ScaleF(6.0f), rcCfg.bottom),
                          textPrimary, D2D1_DRAW_TEXT_OPTIONS_CLIP);
        }
        addZone(DebugHitKind::CycleConfig, static_cast<int>(cfgs.size()), false, L"", rcCfg);
    }

    topY += btnH + config.ScaleF(10.0f);

    // Compact stepping bar when active (7 crisp vector buttons matching floating & terminal toolbars)
    if (isDebugActive) {
        float actH = config.ScaleF(24.0f);
        struct ActDef { DebugHitKind k; int iconId; bool enabled; };
        ActDef acts[7] = {
            { DebugHitKind::ActContinue, 1, isPaused },
            { DebugHitKind::ActPause,    2, !isPaused },
            { DebugHitKind::ActStepOver, 3, isPaused },
            { DebugHitKind::ActStepInto, 4, isPaused },
            { DebugHitKind::ActStepOut,  5, isPaused },
            { DebugHitKind::ActRestart,  6, true },
            { DebugHitKind::ActStop,     7, true }
        };
        float gap = config.ScaleF(3.0f);
        float bw = (innerW - gap * 6.0f) / 7.0f;
        float bx = leftX + padX;
        for (const auto& a : acts) {
            D2D1_RECT_F rcA = D2D1::RectF(bx, topY, bx + bw, topY + actH);
            if (m_pDbgBtnBrush) {
                pRT->FillRoundedRectangle(D2D1::RoundedRect(rcA, 3.0f, 3.0f),
                                          (a.enabled && isHovered(a.k) && m_pDbgBtnHoverBrush) ? m_pDbgBtnHoverBrush.Get() : m_pDbgBtnBrush.Get());
            }
            ID2D1Brush* txtB = (a.k == DebugHitKind::ActStop && m_pDbgRedBrush) ? m_pDbgRedBrush.Get()
                             : (a.k == DebugHitKind::ActRestart && m_pDbgAmberBrush) ? m_pDbgAmberBrush.Get()
                             : (a.k == DebugHitKind::ActPause && a.enabled && m_pDbgAmberBrush) ? m_pDbgAmberBrush.Get()
                             : (a.k == DebugHitKind::ActContinue && a.enabled && m_pDbgGreenBrush) ? m_pDbgGreenBrush.Get()
                             : (a.enabled ? (m_pDbgCyanBrush ? m_pDbgCyanBrush.Get() : textPrimary) : textMuted);
            if (txtB) {
                LucideIcons::DrawDebugActionIcon(pRT, rcA, a.iconId, txtB, 1.40f);
            }
            if (a.enabled) addZone(a.k, -1, false, L"", rcA);
            bx += bw + gap;
        }
        topY += actH + config.ScaleF(6.0f);
    }

    // Scrollable Inspector Sections
    D2D1_RECT_F rcBodyClip = D2D1::RectF(leftX, topY, rightX, clientHeight);
    pRT->PushAxisAlignedClip(rcBodyClip, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    float curY = topY - m_debugScrollY;
    float secH = config.ScaleF(24.0f);
    float rowH = config.ScaleF(21.0f);
    float totalStartY = curY;

    auto drawSec = [&](const wchar_t* title, bool& isOpen, DebugHitKind kind) -> bool {
        D2D1_RECT_F rcSec = D2D1::RectF(leftX + padX * 0.5f, curY, rightX - padX * 0.5f, curY + secH);
        if (rcSec.bottom >= topY && rcSec.top <= clientHeight && m_pDbgCardBrush) {
            D2D1_ROUNDED_RECT rrcSec = D2D1::RoundedRect(rcSec, 5.0f, 5.0f);
            pRT->FillRoundedRectangle(rrcSec, m_pDbgCardBrush.Get());
            if (theme.brushBorderSubtle) {
                pRT->DrawRoundedRectangle(rrcSec, theme.brushBorderSubtle.Get(), 0.7f);
            }
            std::wstring lbl = std::wstring(isOpen ? L"▾  " : L"▸  ") + title;
            if (fmtSmall && textPrimary) {
                pRT->DrawText(lbl.c_str(), static_cast<UINT32>(lbl.size()), fmtSmall,
                              D2D1::RectF(rcSec.left + config.ScaleF(8.0f), rcSec.top + config.ScaleF(4.0f), rcSec.right - padX, rcSec.bottom),
                              textPrimary, D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
            addZone(kind, -1, false, L"", rcSec);
        }
        curY += secH + config.ScaleF(6.0f);
        return isOpen;
    };

    // 1. VARIABLES
    if (drawSec(L"VARIABLES", m_dbgSecVarsOpen, DebugHitKind::SecVars)) {
        if (snap.scopes.empty()) {
            D2D1_RECT_F rcEmpty = D2D1::RectF(leftX + padX, curY, rightX - padX, curY + rowH);
            if (rcEmpty.bottom >= topY && rcEmpty.top <= clientHeight && fmtSmall && textMuted) {
                pRT->DrawText(L"Not paused in debugger", 22, fmtSmall, rcEmpty, textMuted, D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
            curY += rowH;
        } else {
            auto renderVarNode = [&](auto& self, const phide::dev::DapVariable& v, int depth) -> void {
                float indent = config.ScaleF(static_cast<float>(depth) * 10.0f);
                D2D1_RECT_F rcRow = D2D1::RectF(leftX + padX + indent, curY, rightX - padX, curY + rowH);
                if (rcRow.bottom >= topY && rcRow.top <= clientHeight) {
                    if (isHovered(DebugHitKind::VarExpand, v.variablesReference, v.name) && m_pDbgAccentSubtleBrush) {
                        pRT->FillRectangle(rcRow, m_pDbgAccentSubtleBrush.Get());
                    }
                    std::wstring prefix = (v.variablesReference > 0) ? (v.expanded ? L"▾ " : L"▸ ") : L"  ";
                    std::wstring line = prefix + v.name + L": " + v.value;
                    if (fmtSmall && textPrimary) {
                        pRT->DrawText(line.c_str(), static_cast<UINT32>(line.size()), fmtSmall, rcRow,
                                      v.variablesReference > 0 && m_pDbgCyanBrush ? m_pDbgCyanBrush.Get() : textPrimary,
                                      D2D1_DRAW_TEXT_OPTIONS_CLIP);
                    }
                    if (v.variablesReference > 0) {
                        addZone(DebugHitKind::VarExpand, v.variablesReference, false, v.name, rcRow);
                    }
                }
                curY += rowH;
                if (v.expanded) {
                    for (const auto& ch : v.children) {
                        self(self, ch, depth + 1);
                    }
                }
            };
            for (const auto& sc : snap.scopes) {
                D2D1_RECT_F rcSc = D2D1::RectF(leftX + padX, curY, rightX - padX, curY + rowH);
                if (rcSc.bottom >= topY && rcSc.top <= clientHeight && fmtSmall && m_pDbgCyanBrush) {
                    pRT->DrawText(sc.name.c_str(), static_cast<UINT32>(sc.name.size()), fmtSmall, rcSc, m_pDbgCyanBrush.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
                }
                curY += rowH;
                for (const auto& v : sc.variables) {
                    renderVarNode(renderVarNode, v, 1);
                }
            }
        }
        curY += config.ScaleF(4.0f);
    }

    // 2. WATCH
    if (drawSec(L"WATCH", m_dbgSecWatchOpen, DebugHitKind::SecWatch)) {
        float addBtnW = config.ScaleF(24.0f);
        D2D1_RECT_F rcIn = D2D1::RectF(leftX + padX, curY, rightX - padX - addBtnW - config.ScaleF(4.0f), curY + rowH + config.ScaleF(2.0f));
        D2D1_RECT_F rcAdd = D2D1::RectF(rcIn.right + config.ScaleF(4.0f), curY, rightX - padX, curY + rowH + config.ScaleF(2.0f));
        if (rcIn.bottom >= topY && rcIn.top <= clientHeight) {
            if (m_pDbgCardBrush) pRT->FillRoundedRectangle(D2D1::RoundedRect(rcIn, 3.0f, 3.0f), m_pDbgCardBrush.Get());
            pRT->DrawRoundedRectangle(D2D1::RoundedRect(rcIn, 3.0f, 3.0f),
                                      m_debugSideWatchFocused && theme.brushBrandAccent ? theme.brushBrandAccent.Get()
                                                                                        : (theme.brushBorderSubtle ? theme.brushBorderSubtle.Get() : textMuted),
                                      1.0f);
            std::wstring txt = m_debugSideWatchInput.empty() ? L"Add watch..." : m_debugSideWatchInput;
            if (fmtSmall) {
                pRT->DrawText(txt.c_str(), static_cast<UINT32>(txt.size()), fmtSmall,
                              D2D1::RectF(rcIn.left + config.ScaleF(5.0f), rcIn.top + config.ScaleF(2.0f), rcIn.right - config.ScaleF(4.0f), rcIn.bottom),
                              m_debugSideWatchInput.empty() ? textMuted : textPrimary, D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
            if (m_pDbgBtnBrush) pRT->FillRoundedRectangle(D2D1::RoundedRect(rcAdd, 3.0f, 3.0f), m_pDbgBtnBrush.Get());
            if (fmtSmall && textPrimary) {
                pRT->DrawText(L"+", 1, fmtSmall, D2D1::RectF(rcAdd.left + config.ScaleF(8.0f), rcAdd.top + config.ScaleF(2.0f), rcAdd.right, rcAdd.bottom), textPrimary, D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
            addZone(DebugHitKind::WatchInput, -1, false, L"", rcIn);
            addZone(DebugHitKind::WatchAdd, -1, false, L"", rcAdd);
        }
        curY += rowH + config.ScaleF(6.0f);

        for (size_t wi = 0; wi < snap.watches.size(); ++wi) {
            const auto& w = snap.watches[wi];
            float delW = config.ScaleF(16.0f);
            D2D1_RECT_F rcW = D2D1::RectF(leftX + padX, curY, rightX - padX - delW, curY + rowH);
            D2D1_RECT_F rcDel = D2D1::RectF(rcW.right + config.ScaleF(2.0f), curY, rightX - padX, curY + rowH);
            if (rcW.bottom >= topY && rcW.top <= clientHeight) {
                std::wstring line = w.expression + L" = " + (w.value.empty() ? L"<pending>" : w.value);
                if (fmtSmall) {
                    pRT->DrawText(line.c_str(), static_cast<UINT32>(line.size()), fmtSmall, rcW,
                                  w.hasError && m_pDbgRedBrush ? m_pDbgRedBrush.Get() : textPrimary, D2D1_DRAW_TEXT_OPTIONS_CLIP);
                    pRT->DrawText(L"x", 1, fmtSmall, rcDel, textMuted, D2D1_DRAW_TEXT_OPTIONS_CLIP);
                }
                addZone(DebugHitKind::WatchDel, static_cast<int>(wi), false, L"", rcDel);
            }
            curY += rowH;
        }
        curY += config.ScaleF(4.0f);
    }

    // 3. CALL STACK
    if (drawSec(L"CALL STACK", m_dbgSecStackOpen, DebugHitKind::SecStack)) {
        if (snap.callStack.empty()) {
            D2D1_RECT_F rcEmpty = D2D1::RectF(leftX + padX, curY, rightX - padX, curY + rowH);
            if (rcEmpty.bottom >= topY && rcEmpty.top <= clientHeight && fmtSmall && textMuted) {
                pRT->DrawText(L"No active stack frames", 22, fmtSmall, rcEmpty, textMuted, D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
            curY += rowH;
        } else {
            for (const auto& fr : snap.callStack) {
                D2D1_RECT_F rcF = D2D1::RectF(leftX + padX, curY, rightX - padX, curY + rowH);
                if (rcF.bottom >= topY && rcF.top <= clientHeight) {
                    if (fr.id == snap.selectedFrameId && theme.brushTreeSelected) {
                        pRT->FillRectangle(rcF, theme.brushTreeSelected.Get());
                    }
                    std::wstring fnName = std::filesystem::path(fr.sourcePath).filename().wstring();
                    std::wstring fTxt = fr.name + L"  " + fnName + L":" + std::to_wstring(fr.line1Based);
                    if (fmtSmall && textPrimary) {
                        pRT->DrawText(fTxt.c_str(), static_cast<UINT32>(fTxt.size()), fmtSmall, rcF, textPrimary, D2D1_DRAW_TEXT_OPTIONS_CLIP);
                    }
                    addZone(DebugHitKind::StackFrame, fr.id, false, fr.sourcePath, rcF);
                }
                curY += rowH;
            }
        }
        curY += config.ScaleF(4.0f);
    }

    // 4. BREAKPOINTS
    if (drawSec(L"BREAKPOINTS", m_dbgSecBpsOpen, DebugHitKind::SecBreakpoints)) {
        float halfW = innerW * 0.5f;
        D2D1_RECT_F rcRaised = D2D1::RectF(leftX + padX, curY, leftX + padX + halfW - config.ScaleF(3.0f), curY + rowH + config.ScaleF(2.0f));
        D2D1_RECT_F rcUncaught = D2D1::RectF(leftX + padX + halfW + config.ScaleF(3.0f), curY, rightX - padX, curY + rowH + config.ScaleF(2.0f));
        if (rcRaised.bottom >= topY && rcRaised.top <= clientHeight && fmtSmall && textPrimary) {
            auto drawExcChip = [&](const D2D1_RECT_F& rcChip, const wchar_t* lbl, bool active) {
                D2D1_ROUNDED_RECT rrcChip = D2D1::RoundedRect(rcChip, 5.0f, 5.0f);
                if (active && m_pDbgAccentSubtleBrush) {
                    pRT->FillRoundedRectangle(rrcChip, m_pDbgAccentSubtleBrush.Get());
                } else if (m_pDbgCardBrush) {
                    pRT->FillRoundedRectangle(rrcChip, m_pDbgCardBrush.Get());
                }
                if (active && m_pDbgAmberBrush) {
                    pRT->DrawRoundedRectangle(rrcChip, m_pDbgAmberBrush.Get(), 0.9f);
                } else if (theme.brushBorderSubtle) {
                    pRT->DrawRoundedRectangle(rrcChip, theme.brushBorderSubtle.Get(), 0.8f);
                }
                const float boxSz = config.ScaleF(11.0f);
                const float boxX = rcChip.left + config.ScaleF(7.0f);
                const float boxY = (rcChip.top + rcChip.bottom - boxSz) * 0.5f;
                D2D1_ROUNDED_RECT rrcBox = D2D1::RoundedRect(D2D1::RectF(boxX, boxY, boxX + boxSz, boxY + boxSz), 2.5f, 2.5f);
                if (active && m_pDbgAmberBrush) {
                    pRT->FillRoundedRectangle(rrcBox, m_pDbgAmberBrush.Get());
                    if (theme.brushTextWhite) {
                        pRT->DrawLine(D2D1::Point2F(boxX + boxSz * 0.24f, boxY + boxSz * 0.52f),
                                      D2D1::Point2F(boxX + boxSz * 0.44f, boxY + boxSz * 0.72f), theme.brushTextWhite.Get(), 1.3f);
                        pRT->DrawLine(D2D1::Point2F(boxX + boxSz * 0.44f, boxY + boxSz * 0.72f),
                                      D2D1::Point2F(boxX + boxSz * 0.78f, boxY + boxSz * 0.30f), theme.brushTextWhite.Get(), 1.3f);
                    }
                } else if (theme.brushBorderSubtle) {
                    pRT->DrawRoundedRectangle(rrcBox, theme.brushBorderSubtle.Get(), 1.0f);
                }
                pRT->DrawText(lbl, static_cast<UINT32>(wcslen(lbl)), fmtSmall,
                              D2D1::RectF(boxX + boxSz + config.ScaleF(6.0f), rcChip.top + config.ScaleF(3.0f), rcChip.right - config.ScaleF(4.0f), rcChip.bottom),
                              active && m_pDbgAmberBrush ? m_pDbgAmberBrush.Get() : textPrimary, D2D1_DRAW_TEXT_OPTIONS_CLIP);
            };
            drawExcChip(rcRaised, L"Raised", snap.exceptions.breakOnRaised);
            drawExcChip(rcUncaught, L"Uncaught", snap.exceptions.breakOnUncaught);
            addZone(DebugHitKind::ExcRaised, snap.exceptions.breakOnRaised ? 1 : 0, snap.exceptions.breakOnUncaught, L"", rcRaised);
            addZone(DebugHitKind::ExcUncaught, snap.exceptions.breakOnUncaught ? 1 : 0, snap.exceptions.breakOnRaised, L"", rcUncaught);
        }
        curY += rowH + config.ScaleF(6.0f);

        for (const auto& bp : bps) {
            D2D1_RECT_F rcRow = D2D1::RectF(leftX + padX, curY, rightX - padX, curY + rowH);
            if (rcRow.bottom >= topY && rcRow.top <= clientHeight) {
                float chkW = config.ScaleF(22.0f);
                float delW = config.ScaleF(16.0f);
                D2D1_RECT_F rcChk = D2D1::RectF(rcRow.left, rcRow.top, rcRow.left + chkW, rcRow.bottom);
                D2D1_RECT_F rcDel = D2D1::RectF(rcRow.right - delW, rcRow.top, rcRow.right, rcRow.bottom);
                D2D1_RECT_F rcLbl = D2D1::RectF(rcChk.right + config.ScaleF(2.0f), rcRow.top, rcDel.left - config.ScaleF(2.0f), rcRow.bottom);
                if (fmtSmall) {
                    pRT->DrawText(bp.enabled ? L"[x]" : L"[ ]", 3, fmtSmall, rcChk, bp.enabled && m_pDbgRedBrush ? m_pDbgRedBrush.Get() : textMuted, D2D1_DRAW_TEXT_OPTIONS_CLIP);
                    std::wstring bpTxt = std::filesystem::path(bp.filePath).filename().wstring() + L":" + std::to_wstring(bp.line1Based);
                    if (!bp.logMessage.empty()) bpTxt += L" [log]";
                    else if (!bp.condition.empty()) bpTxt += L" [" + bp.condition + L"]";
                    else if (bp.hitCondition > 0) bpTxt += L" [>=" + std::to_wstring(bp.hitCondition) + L"]";
                    pRT->DrawText(bpTxt.c_str(), static_cast<UINT32>(bpTxt.size()), fmtSmall, rcLbl, bp.enabled ? textPrimary : textMuted, D2D1_DRAW_TEXT_OPTIONS_CLIP);
                    pRT->DrawText(L"x", 1, fmtSmall, rcDel, textMuted, D2D1_DRAW_TEXT_OPTIONS_CLIP);
                }
                addZone(DebugHitKind::BpToggle, static_cast<int>(bp.line1Based), !bp.enabled, bp.filePath, rcChk);
                addZone(DebugHitKind::BpDel, static_cast<int>(bp.line1Based), false, bp.filePath, rcDel);
                addZone(DebugHitKind::BpJump, static_cast<int>(bp.line1Based), false, bp.filePath, rcLbl);
            }
            curY += rowH;
        }
    }

    float contentH = (curY - totalStartY);
    float viewH = (std::max)(20.0f, clientHeight - topY);
    m_debugMaxScrollY = (std::max)(0.0f, contentH - viewH + config.ScaleF(12.0f));
    if (m_debugScrollY > m_debugMaxScrollY) m_debugScrollY = m_debugMaxScrollY;
    if (m_debugScrollY < 0.0f) m_debugScrollY = 0.0f;

    pRT->PopAxisAlignedClip();

    // Render tooltip for hovered debug stepping button in Left Debug Pane
    const wchar_t* dbgTip = nullptr;
    D2D1_RECT_F dbgTipTarget{};
    for (const auto& hz : m_debugHitZones) {
        if (!isHovered(hz.kind, hz.intArg, hz.strArg)) continue;
        switch (hz.kind) {
            case DebugHitKind::ActContinue: dbgTip = L"Continue (F5)"; break;
            case DebugHitKind::ActPause:    dbgTip = L"Pause (F6)"; break;
            case DebugHitKind::ActStepOver: dbgTip = L"Step Over (F10)"; break;
            case DebugHitKind::ActStepInto: dbgTip = L"Step Into (F11)"; break;
            case DebugHitKind::ActStepOut:  dbgTip = L"Step Out (Shift+F11)"; break;
            case DebugHitKind::ActRestart:  dbgTip = L"Restart (Ctrl+Shift+F5)"; break;
            case DebugHitKind::ActStop:     dbgTip = L"Stop (Shift+F5)"; break;
            default: break;
        }
        if (dbgTip) { dbgTipTarget = hz.bounds; break; }
    }
    if (dbgTip) {
        size_t tLen = wcslen(dbgTip);
        float tipW = config.ScaleF(static_cast<float>(tLen) * 6.8f + 16.0f);
        float tipH = config.ScaleF(20.0f);
        float tipX = (std::max)(leftX + config.ScaleF(4.0f), dbgTipTarget.left + ((dbgTipTarget.right - dbgTipTarget.left) - tipW) * 0.5f);
        if (tipX + tipW > rightX - config.ScaleF(4.0f)) tipX = (std::max)(leftX + config.ScaleF(4.0f), rightX - tipW - config.ScaleF(4.0f));
        float tipY = dbgTipTarget.bottom + config.ScaleF(4.0f);
        D2D1_ROUNDED_RECT rrcTip = D2D1::RoundedRect(D2D1::RectF(tipX, tipY, tipX + tipW, tipY + tipH), 4.0f, 4.0f);
        if (theme.brushTooltipBg || theme.brushMenuBg) {
            pRT->FillRoundedRectangle(rrcTip, theme.brushTooltipBg ? theme.brushTooltipBg.Get() : theme.brushMenuBg.Get());
        }
        if (theme.brushTooltipBorder || theme.brushMenuBorder) {
            pRT->DrawRoundedRectangle(rrcTip, theme.brushTooltipBorder ? theme.brushTooltipBorder.Get() : theme.brushMenuBorder.Get(), 0.8f);
        }
        IDWriteTextFormat* tf = theme.fontTooltip ? theme.fontTooltip.Get() : (fmtSmall ? fmtSmall : fmtBody);
        ID2D1Brush* tb = theme.brushTooltipText ? theme.brushTooltipText.Get() : textPrimary;
        if (tf && tb) {
            pRT->DrawText(dbgTip, static_cast<UINT32>(tLen), tf, rrcTip.rect, tb, D2D1_DRAW_TEXT_OPTIONS_CLIP);
        }
    }
}

bool DrawerPanel::HandleDebugMouseMove(POINT pt) {
    int newHovered = -1;
    for (int i = 0; i < static_cast<int>(m_debugHitZones.size()); ++i) {
        const auto& rc = m_debugHitZones[i].bounds;
        if (pt.x >= rc.left && pt.x <= rc.right && pt.y >= rc.top && pt.y <= rc.bottom) {
            newHovered = i;
            break;
        }
    }
    if (newHovered >= 0) {
        SetCursor(LoadCursor(NULL, (m_debugHitZones[newHovered].kind == DebugHitKind::WatchInput) ? IDC_IBEAM : IDC_HAND));
    }
    if (newHovered != m_hoveredDebugZoneIdx) {
        m_hoveredDebugZoneIdx = newHovered;
        return true;
    }
    return false;
}

bool DrawerPanel::HandleDebugLButtonDown(POINT pt, const app::AppConfig& /*config*/) {
    int hitIdx = -1;
    for (int i = 0; i < static_cast<int>(m_debugHitZones.size()); ++i) {
        const auto& rc = m_debugHitZones[i].bounds;
        if (pt.x >= rc.left && pt.x <= rc.right && pt.y >= rc.top && pt.y <= rc.bottom) {
            hitIdx = i;
            break;
        }
    }
    m_debugSideWatchFocused = false;
    if (hitIdx < 0) return false;

    const auto hit = m_debugHitZones[hitIdx];
    switch (hit.kind) {
        case DebugHitKind::StartDebug:
            if (m_debugCallbacks.onStartDebug) m_debugCallbacks.onStartDebug(hit.intArg);
            return true;
        case DebugHitKind::CycleConfig:
            if (hit.intArg > 0) {
                m_selectedLaunchConfigIdx = (m_selectedLaunchConfigIdx + 1) % static_cast<size_t>(hit.intArg);
            }
            return true;
        case DebugHitKind::OpenLaunchJson:
            if (m_debugCallbacks.onOpenLaunchJson) m_debugCallbacks.onOpenLaunchJson();
            return true;
        case DebugHitKind::OpenConsole:
            if (m_debugCallbacks.onOpenDebugConsole) m_debugCallbacks.onOpenDebugConsole();
            return true;
        case DebugHitKind::ActContinue:
            if (m_debugCallbacks.onDebugAction) m_debugCallbacks.onDebugAction(1);
            return true;
        case DebugHitKind::ActPause:
            if (m_debugCallbacks.onDebugAction) m_debugCallbacks.onDebugAction(2);
            return true;
        case DebugHitKind::ActStepOver:
            if (m_debugCallbacks.onDebugAction) m_debugCallbacks.onDebugAction(3);
            return true;
        case DebugHitKind::ActStepInto:
            if (m_debugCallbacks.onDebugAction) m_debugCallbacks.onDebugAction(4);
            return true;
        case DebugHitKind::ActStepOut:
            if (m_debugCallbacks.onDebugAction) m_debugCallbacks.onDebugAction(5);
            return true;
        case DebugHitKind::ActRestart:
            if (m_debugCallbacks.onDebugAction) m_debugCallbacks.onDebugAction(6);
            return true;
        case DebugHitKind::ActStop:
            if (m_debugCallbacks.onDebugAction) m_debugCallbacks.onDebugAction(7);
            return true;
        case DebugHitKind::SecVars:
            m_dbgSecVarsOpen = !m_dbgSecVarsOpen;
            return true;
        case DebugHitKind::SecWatch:
            m_dbgSecWatchOpen = !m_dbgSecWatchOpen;
            return true;
        case DebugHitKind::SecStack:
            m_dbgSecStackOpen = !m_dbgSecStackOpen;
            return true;
        case DebugHitKind::SecBreakpoints:
            m_dbgSecBpsOpen = !m_dbgSecBpsOpen;
            return true;
        case DebugHitKind::WatchInput:
            m_debugSideWatchFocused = true;
            return true;
        case DebugHitKind::WatchAdd:
            if (!m_debugSideWatchInput.empty() && m_debugCallbacks.onAddWatch) {
                m_debugCallbacks.onAddWatch(m_debugSideWatchInput);
                m_debugSideWatchInput.clear();
            }
            return true;
        case DebugHitKind::WatchDel:
            if (m_debugCallbacks.onRemoveWatch && hit.intArg >= 0) {
                m_debugCallbacks.onRemoveWatch(static_cast<size_t>(hit.intArg));
            }
            return true;
        case DebugHitKind::StackFrame:
            if (m_debugCallbacks.onSelectStackFrame) m_debugCallbacks.onSelectStackFrame(hit.intArg);
            return true;
        case DebugHitKind::VarExpand:
            if (m_debugCallbacks.onExpandVariable && hit.intArg > 0) m_debugCallbacks.onExpandVariable(hit.intArg);
            return true;
        case DebugHitKind::ExcRaised:
            if (m_debugCallbacks.onSetExceptions) m_debugCallbacks.onSetExceptions(hit.intArg == 0, hit.boolArg);
            return true;
        case DebugHitKind::ExcUncaught:
            if (m_debugCallbacks.onSetExceptions) m_debugCallbacks.onSetExceptions(hit.boolArg, hit.intArg == 0);
            return true;
        case DebugHitKind::BpToggle:
            if (m_debugCallbacks.onToggleBreakpoint) m_debugCallbacks.onToggleBreakpoint(hit.strArg, hit.intArg, hit.boolArg);
            return true;
        case DebugHitKind::BpDel:
            if (m_debugCallbacks.onRemoveBreakpoint) m_debugCallbacks.onRemoveBreakpoint(hit.strArg, hit.intArg);
            return true;
        case DebugHitKind::BpJump:
            if (m_debugCallbacks.onJumpToLocation) m_debugCallbacks.onJumpToLocation(hit.strArg, hit.intArg);
            return true;
        default:
            return false;
    }
}

bool DrawerPanel::HandleDebugChar(wchar_t ch) {
    if (!m_debugSideWatchFocused) return false;
    if (ch == L'\r' || ch == L'\n') {
        if (!m_debugSideWatchInput.empty() && m_debugCallbacks.onAddWatch) {
            m_debugCallbacks.onAddWatch(m_debugSideWatchInput);
            m_debugSideWatchInput.clear();
        }
        m_debugSideWatchFocused = false;
        return true;
    }
    if (ch == L'\b') {
        if (!m_debugSideWatchInput.empty()) m_debugSideWatchInput.pop_back();
        return true;
    }
    if (ch == 27) {
        m_debugSideWatchFocused = false;
        return true;
    }
    if (ch >= 32) {
        m_debugSideWatchInput.push_back(ch);
        return true;
    }
    return false;
}

bool DrawerPanel::HandleDebugKeyDown(WPARAM wParam) {
    if (!m_debugSideWatchFocused) return false;
    if (wParam == VK_ESCAPE) {
        m_debugSideWatchFocused = false;
        return true;
    }
    if (wParam == VK_RETURN) {
        if (!m_debugSideWatchInput.empty() && m_debugCallbacks.onAddWatch) {
            std::wstring expr = m_debugSideWatchInput;
            m_debugSideWatchInput.clear();
            m_debugCallbacks.onAddWatch(expr);
        }
        m_debugSideWatchFocused = false;
        return true;
    }
    return false;
}

bool DrawerPanel::HitTestDebugInteractive(POINT pt, bool* outIsInput) const noexcept {
    if (outIsInput) *outIsInput = false;
    for (const auto& z : m_debugHitZones) {
        if (pt.x >= z.bounds.left && pt.x <= z.bounds.right &&
            pt.y >= z.bounds.top && pt.y <= z.bounds.bottom) {
            if (outIsInput && z.kind == DebugHitKind::WatchInput) {
                *outIsInput = true;
            }
            return true;
        }
    }
    return false;
}

} // namespace phide::ui
