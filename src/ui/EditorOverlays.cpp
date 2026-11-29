/**
 * @file EditorOverlays.cpp
 * @brief Interactive EditorCanvas overlays for Section 2 features:
 *        - Inline Per-Editor Find & Replace Bar (#11)
 *        - Inline Peek Definition / References / Call Hierarchy / Code Metrics Panel (#14, #16)
 *        - Interactive Breadcrumb Sibling/Symbol Dropdown (#15)
 *        - Inline Cross-File Symbol Rename Widget (#17)
 */

#include "phide/ui/EditorCanvas.hpp"
#include <wincodec.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <cwctype>

namespace phide::ui {

namespace {

bool PtInRectF(POINT pt, const D2D1_RECT_F& rc) noexcept {
    return rc.right > rc.left && rc.bottom > rc.top &&
           pt.x >= rc.left && pt.x <= rc.right &&
           pt.y >= rc.top && pt.y <= rc.bottom;
}

void DrawToggleChip(
    ID2D1RenderTarget* pRT,
    Theme& theme,
    const D2D1_RECT_F& rc,
    const wchar_t* label,
    bool active,
    bool enabled = true) {
    D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(rc, 3.0f, 3.0f);
    if (active) {
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> fillBrush;
        pRT->CreateSolidColorBrush(
            D2D1::ColorF(theme.colors.brandAccent.r, theme.colors.brandAccent.g, theme.colors.brandAccent.b, 0.28f),
            &fillBrush
        );
        if (fillBrush) pRT->FillRoundedRectangle(&rrc, fillBrush.Get());
        if (theme.brushBrandAccent) pRT->DrawRoundedRectangle(&rrc, theme.brushBrandAccent.Get(), 1.0f);
    } else if (theme.brushBorderSubtle) {
        pRT->DrawRoundedRectangle(&rrc, theme.brushBorderSubtle.Get(), 0.8f);
    }

    ID2D1Brush* textBrush = !enabled
        ? theme.brushTextMuted.Get()
        : (active ? theme.brushTextPrimary.Get() : theme.brushTextSecondary.Get());
    IDWriteTextFormat* fmt = theme.fontButtonCenter ? theme.fontButtonCenter.Get() : theme.fontBody.Get();
    if (fmt && textBrush) {
        pRT->DrawText(label, static_cast<UINT32>(wcslen(label)), fmt, rc, textBrush);
    }
}

void PopulateDirDropdownItems(
    const std::filesystem::path& folder,
    std::vector<EditorCanvas::BreadcrumbDropdownItem>& outItems) {
    outItems.clear();
    std::error_code ec;
    if (folder.empty() || !std::filesystem::exists(folder, ec) || !std::filesystem::is_directory(folder, ec)) {
        return;
    }

    std::vector<EditorCanvas::BreadcrumbDropdownItem> dirs;
    std::vector<EditorCanvas::BreadcrumbDropdownItem> files;
    size_t count = 0;
    for (const auto& entry : std::filesystem::directory_iterator(folder, std::filesystem::directory_options::skip_permission_denied, ec)) {
        if (ec || count >= 80) break;
        EditorCanvas::BreadcrumbDropdownItem it;
        it.label = entry.path().filename().wstring();
        it.fullPath = entry.path().wstring();
        it.isFolder = entry.is_directory(ec);
        if (it.isFolder) dirs.push_back(std::move(it));
        else files.push_back(std::move(it));
        count++;
    }
    auto cmpLabel = [](const auto& a, const auto& b) {
        return _wcsicmp(a.label.c_str(), b.label.c_str()) < 0;
    };
    std::sort(dirs.begin(), dirs.end(), cmpLabel);
    std::sort(files.begin(), files.end(), cmpLabel);
    for (auto& d : dirs) outItems.push_back(std::move(d));
    for (auto& f : files) outItems.push_back(std::move(f));
    if (outItems.size() > 120) outItems.resize(120);
}

} // namespace

// =============================================================================
// Interactive Breadcrumb Sibling / Symbol Dropdown (#15)
// =============================================================================

bool EditorCanvas::HandleBreadcrumbClick(
    POINT pt,
    const app::AppConfig& config,
    const std::wstring& activeFilePath,
    const std::wstring& workspaceRoot,
    std::wstring& outOpenFile,
    size_t& outJumpLine,
    size_t& outJumpCol,
    bool& outJumpInCurrentFile,
    size_t currentCaretLine) {
    (void)config;
    outOpenFile.clear();
    outJumpLine = 0;
    outJumpCol = 0;
    outJumpInCurrentFile = false;

    auto rebuildFiltered = [&]() {
        m_breadcrumbDropdownItems.clear();
        std::wstring lowF = m_breadcrumbFilter;
        for (auto& c : lowF) c = static_cast<wchar_t>(::towlower(c));
        for (const auto& it : m_breadcrumbAllItems) {
            if (!lowF.empty()) {
                std::wstring lowL = it.label;
                for (auto& c : lowL) c = static_cast<wchar_t>(::towlower(c));
                if (lowL.find(lowF) == std::wstring::npos) continue;
            }
            m_breadcrumbDropdownItems.push_back(it);
            if (m_breadcrumbDropdownItems.size() >= 120) break;
        }
        if (m_breadcrumbDropdownSelIdx >= static_cast<int>(m_breadcrumbDropdownItems.size())) {
            m_breadcrumbDropdownSelIdx = m_breadcrumbDropdownItems.empty() ? -1 : 0;
        }
    };

    if (m_breadcrumbDropdownOpen) {
        if (PtInRectF(pt, m_rcBreadcrumbDropdown)) {
            for (size_t idx = 0; idx < m_breadcrumbDropdownItems.size(); ++idx) {
                const auto& item = m_breadcrumbDropdownItems[idx];
                if (PtInRectF(pt, item.bounds)) {
                    m_breadcrumbDropdownSelIdx = static_cast<int>(idx);
                    if (item.isSymbol) {
                        outJumpLine = item.line;
                        outJumpCol = item.col;
                        outJumpInCurrentFile = true;
                        DismissBreadcrumbDropdown();
                        return true;
                    }
                    if (!item.isFolder && !item.fullPath.empty()) {
                        outOpenFile = item.fullPath;
                        DismissBreadcrumbDropdown();
                        return true;
                    }
                    if (item.isFolder && !item.fullPath.empty()) {
                        m_breadcrumbFilter.clear();
                        PopulateDirDropdownItems(item.fullPath, m_breadcrumbAllItems);
                        m_breadcrumbDropdownSelIdx = 0;
                        m_breadcrumbDropdownHoverIdx = -1;
                        rebuildFiltered();
                        return true;
                    }
                }
            }
            return true;
        }
    }

    for (const auto& hit : m_breadcrumbHits) {
        if (PtInRectF(pt, hit.bounds)) {
            if (m_breadcrumbDropdownOpen && m_breadcrumbDropdownSegIdx == hit.segmentIndex &&
                m_breadcrumbDropdownForSymbols == hit.isSymbolTail) {
                DismissBreadcrumbDropdown();
                return true;
            }
            m_breadcrumbDropdownSegIdx = hit.segmentIndex;
            m_breadcrumbDropdownForSymbols = hit.isSymbolTail;
            m_breadcrumbFilter.clear();
            m_breadcrumbDropdownHoverIdx = -1;
            m_breadcrumbDropdownSelIdx = 0;
            m_breadcrumbDropdownScroll = 0;
            m_breadcrumbAllItems.clear();
            m_breadcrumbDropdownItems.clear();

            if (hit.isSymbolTail) {
                int bestSymIdx = 0;
                for (size_t si = 0; si < m_activeDocSymbols.size(); ++si) {
                    const auto& sym = m_activeDocSymbols[si];
                    BreadcrumbDropdownItem item;
                    item.label = std::wstring(L"[") + editor::GetSymbolKindTag(sym.kind) + L"] " + sym.name + L"  :" + std::to_wstring(sym.line + 1);
                    item.fullPath = activeFilePath;
                    item.line = sym.line;
                    item.col = sym.col;
                    item.isSymbol = true;
                    if (sym.line <= currentCaretLine) bestSymIdx = static_cast<int>(m_breadcrumbAllItems.size());
                    m_breadcrumbAllItems.push_back(std::move(item));
                    if (m_breadcrumbAllItems.size() >= 120) break;
                }
                m_breadcrumbDropdownSelIdx = bestSymIdx;
            } else {
                std::filesystem::path targetPath(hit.resolvedPath.empty() ? activeFilePath : hit.resolvedPath);
                std::error_code ec;
                std::filesystem::path folderToList;
                if (hit.isFolder && std::filesystem::is_directory(targetPath, ec)) {
                    folderToList = targetPath;
                } else if (!targetPath.parent_path().empty() && std::filesystem::exists(targetPath.parent_path(), ec)) {
                    folderToList = targetPath.parent_path();
                } else if (!workspaceRoot.empty()) {
                    folderToList = workspaceRoot;
                }
                PopulateDirDropdownItems(folderToList, m_breadcrumbAllItems);
                for (size_t di = 0; di < m_breadcrumbAllItems.size(); ++di) {
                    if (!m_breadcrumbAllItems[di].isFolder &&
                        _wcsicmp(m_breadcrumbAllItems[di].fullPath.c_str(), activeFilePath.c_str()) == 0) {
                        m_breadcrumbDropdownSelIdx = static_cast<int>(di);
                        break;
                    }
                }
            }

            rebuildFiltered();
            if (m_breadcrumbDropdownSelIdx >= 12) {
                const int maxScr = (std::max)(0, static_cast<int>(m_breadcrumbDropdownItems.size()) - 12);
                m_breadcrumbDropdownScroll = (std::clamp)(m_breadcrumbDropdownSelIdx - 5, 0, maxScr);
            }
            m_breadcrumbDropdownOpen = !m_breadcrumbAllItems.empty();
            return true;
        }
    }

    if (m_breadcrumbDropdownOpen) {
        DismissBreadcrumbDropdown();
    }
    return false;
}

bool EditorCanvas::HandleBreadcrumbMouseMove(POINT pt) {
    if (!m_breadcrumbDropdownOpen) return false;
    int prevHover = m_breadcrumbDropdownHoverIdx;
    m_breadcrumbDropdownHoverIdx = -1;
    if (PtInRectF(pt, m_rcBreadcrumbDropdown)) {
        for (size_t i = 0; i < m_breadcrumbDropdownItems.size(); ++i) {
            if (PtInRectF(pt, m_breadcrumbDropdownItems[i].bounds)) {
                m_breadcrumbDropdownHoverIdx = static_cast<int>(i);
                break;
            }
        }
    }
    return m_breadcrumbDropdownHoverIdx != prevHover;
}

bool EditorCanvas::HitTestBreadcrumbSegmentOrDropdown(POINT pt) const noexcept {
    if (m_breadcrumbDropdownOpen && PtInRectF(pt, m_rcBreadcrumbDropdown)) {
        for (const auto& it : m_breadcrumbDropdownItems) {
            if (PtInRectF(pt, it.bounds)) return true;
        }
        return false;
    }
    for (const auto& h : m_breadcrumbHits) {
        if (PtInRectF(pt, h.bounds)) return true;
    }
    return false;
}

bool EditorCanvas::HandleBreadcrumbMouseWheel(POINT pt, short delta) {
    if (!m_breadcrumbDropdownOpen || !PtInRectF(pt, m_rcBreadcrumbDropdown)) return false;
    const int n = static_cast<int>(m_breadcrumbDropdownItems.size());
    const int maxRows = 12;
    const int maxScroll = (std::max)(0, n - maxRows);
    if (maxScroll == 0) return true;
    const int step = (delta > 0) ? -2 : 2;
    m_breadcrumbDropdownScroll = (std::clamp)(m_breadcrumbDropdownScroll + step, 0, maxScroll);
    return true;
}

bool EditorCanvas::HandleBreadcrumbKeyDown(
    WPARAM vk,
    const std::wstring& activeFilePath,
    std::wstring& outOpenFile,
    size_t& outJumpLine,
    size_t& outJumpCol,
    bool& outJumpInCurrentFile) {
    (void)activeFilePath;
    outOpenFile.clear();
    outJumpLine = 0;
    outJumpCol = 0;
    outJumpInCurrentFile = false;
    if (!m_breadcrumbDropdownOpen) return false;

    auto refilter = [&]() {
        m_breadcrumbDropdownItems.clear();
        std::wstring lowF = m_breadcrumbFilter;
        for (auto& c : lowF) c = static_cast<wchar_t>(::towlower(c));
        for (const auto& it : m_breadcrumbAllItems) {
            if (!lowF.empty()) {
                std::wstring lowL = it.label;
                for (auto& c : lowL) c = static_cast<wchar_t>(::towlower(c));
                if (lowL.find(lowF) == std::wstring::npos) continue;
            }
            m_breadcrumbDropdownItems.push_back(it);
            if (m_breadcrumbDropdownItems.size() >= 120) break;
        }
        m_breadcrumbDropdownSelIdx = m_breadcrumbDropdownItems.empty() ? -1 : 0;
        m_breadcrumbDropdownScroll = 0;
    };

    if (vk == VK_ESCAPE) {
        DismissBreadcrumbDropdown();
        return true;
    }
    if (vk == VK_DOWN) {
        if (!m_breadcrumbDropdownItems.empty()) {
            const int n = static_cast<int>(m_breadcrumbDropdownItems.size());
            m_breadcrumbDropdownSelIdx = (m_breadcrumbDropdownSelIdx + 1) % n;
            if (m_breadcrumbDropdownSelIdx < m_breadcrumbDropdownScroll) m_breadcrumbDropdownScroll = m_breadcrumbDropdownSelIdx;
            if (m_breadcrumbDropdownSelIdx >= m_breadcrumbDropdownScroll + 12) m_breadcrumbDropdownScroll = m_breadcrumbDropdownSelIdx - 11;
        }
        return true;
    }
    if (vk == VK_UP) {
        if (!m_breadcrumbDropdownItems.empty()) {
            const int n = static_cast<int>(m_breadcrumbDropdownItems.size());
            m_breadcrumbDropdownSelIdx = (m_breadcrumbDropdownSelIdx <= 0) ? (n - 1) : (m_breadcrumbDropdownSelIdx - 1);
            if (m_breadcrumbDropdownSelIdx < m_breadcrumbDropdownScroll) m_breadcrumbDropdownScroll = m_breadcrumbDropdownSelIdx;
            if (m_breadcrumbDropdownSelIdx >= m_breadcrumbDropdownScroll + 12) m_breadcrumbDropdownScroll = (std::max)(0, m_breadcrumbDropdownSelIdx - 11);
        }
        return true;
    }
    if (vk == VK_BACK) {
        if (!m_breadcrumbFilter.empty()) {
            m_breadcrumbFilter.pop_back();
            refilter();
        }
        return true;
    }
    if (vk == VK_RETURN) {
        if (m_breadcrumbDropdownSelIdx >= 0 && m_breadcrumbDropdownSelIdx < static_cast<int>(m_breadcrumbDropdownItems.size())) {
            const auto& item = m_breadcrumbDropdownItems[m_breadcrumbDropdownSelIdx];
            if (item.isSymbol) {
                outJumpLine = item.line;
                outJumpCol = item.col;
                outJumpInCurrentFile = true;
                DismissBreadcrumbDropdown();
                return true;
            }
            if (item.isFolder && !item.fullPath.empty()) {
                m_breadcrumbFilter.clear();
                PopulateDirDropdownItems(item.fullPath, m_breadcrumbAllItems);
                refilter();
                return true;
            }
            if (!item.fullPath.empty()) {
                outOpenFile = item.fullPath;
                DismissBreadcrumbDropdown();
                return true;
            }
        }
        return true;
    }
    return false;
}

bool EditorCanvas::HandleBreadcrumbChar(wchar_t ch) {
    if (!m_breadcrumbDropdownOpen) return false;
    if (ch >= 32 && ch != 127) {
        m_breadcrumbFilter.push_back(ch);
        m_breadcrumbDropdownItems.clear();
        std::wstring lowF = m_breadcrumbFilter;
        for (auto& c : lowF) c = static_cast<wchar_t>(::towlower(c));
        for (const auto& it : m_breadcrumbAllItems) {
            std::wstring lowL = it.label;
            for (auto& c : lowL) c = static_cast<wchar_t>(::towlower(c));
            if (lowL.find(lowF) == std::wstring::npos) continue;
            m_breadcrumbDropdownItems.push_back(it);
            if (m_breadcrumbDropdownItems.size() >= 120) break;
        }
        m_breadcrumbDropdownSelIdx = m_breadcrumbDropdownItems.empty() ? -1 : 0;
        m_breadcrumbDropdownScroll = 0;
        return true;
    }
    return false;
}

void EditorCanvas::RenderBreadcrumbDropdown(
    ID2D1RenderTarget* pRT,
    Theme& theme,
    const app::AppConfig& config,
    float clientHeight) {
    if (!pRT || !m_breadcrumbDropdownOpen) return;

    float anchorX = m_lastActivePaneBounds.left + config.ScaleF(14.0f);
    float anchorY = m_lastActivePaneBounds.top;
    for (const auto& h : m_breadcrumbHits) {
        if (h.segmentIndex == m_breadcrumbDropdownSegIdx && h.isSymbolTail == m_breadcrumbDropdownForSymbols) {
            anchorX = h.bounds.left;
            anchorY = h.bounds.bottom + config.ScaleF(2.0f);
            break;
        }
    }

    const float filterBarH = config.ScaleF(26.0f);
    const float rowH = config.ScaleF(24.0f);
    const float dropW = config.ScaleF(300.0f);
    const int totalItems = static_cast<int>(m_breadcrumbDropdownItems.size());
    const int maxRows = (std::max)(1, (std::min)(totalItems, 12));
    const int maxScroll = (std::max)(0, totalItems - maxRows);
    m_breadcrumbDropdownScroll = (std::clamp)(m_breadcrumbDropdownScroll, 0, maxScroll);
    const float dropH = filterBarH + static_cast<float>(maxRows) * rowH + config.ScaleF(12.0f);

    if (anchorX + dropW > m_lastActivePaneBounds.right - config.ScaleF(8.0f)) {
        anchorX = (std::max)(m_lastActivePaneBounds.left + config.ScaleF(8.0f),
                             m_lastActivePaneBounds.right - dropW - config.ScaleF(8.0f));
    }
    if (anchorY + dropH > clientHeight - config.ScaleF(8.0f)) {
        anchorY = (std::max)(config.ScaleF(40.0f), clientHeight - dropH - config.ScaleF(8.0f));
    }

    m_rcBreadcrumbDropdown = D2D1::RectF(anchorX, anchorY, anchorX + dropW, anchorY + dropH);
    D2D1_ROUNDED_RECT rrcDrop = D2D1::RoundedRect(m_rcBreadcrumbDropdown, 6.0f, 6.0f);
    const bool dark = theme.IsDarkMode();

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bgBrush, borderBrush, filterBgBrush, selBgBrush, hovBgBrush, txtWhiteBrush, txtNormalBrush, txtSymTagBrush, mutBrush;
    pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.10f, 0.11f, 0.14f, 1.0f) : D2D1::ColorF(0.99f, 0.99f, 1.0f, 1.0f), &bgBrush);
    pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.26f, 0.30f, 0.38f, 1.0f) : D2D1::ColorF(0.76f, 0.80f, 0.88f, 1.0f), &borderBrush);
    pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.14f, 0.16f, 0.21f, 1.0f) : D2D1::ColorF(0.93f, 0.95f, 0.98f, 1.0f), &filterBgBrush);
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.11f, 0.44f, 0.84f, 1.0f), &selBgBrush);
    pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.19f, 0.22f, 0.28f, 1.0f) : D2D1::ColorF(0.89f, 0.92f, 0.97f, 1.0f), &hovBgBrush);
    pRT->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), &txtWhiteBrush);
    pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.92f, 0.94f, 0.97f, 1.0f) : D2D1::ColorF(0.10f, 0.12f, 0.16f, 1.0f), &txtNormalBrush);
    pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.45f, 0.78f, 1.0f, 1.0f) : D2D1::ColorF(0.12f, 0.42f, 0.82f, 1.0f), &txtSymTagBrush);
    pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.62f, 0.67f, 0.75f, 1.0f) : D2D1::ColorF(0.42f, 0.47f, 0.55f, 1.0f), &mutBrush);

    if (bgBrush) pRT->FillRoundedRectangle(&rrcDrop, bgBrush.Get());
    if (borderBrush) pRT->DrawRoundedRectangle(&rrcDrop, borderBrush.Get(), 1.1f);

    pRT->PushAxisAlignedClip(m_rcBreadcrumbDropdown, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    // Filter bar inside Breadcrumb dropdown
    D2D1_RECT_F rcFilter = D2D1::RectF(anchorX + config.ScaleF(6.0f), anchorY + config.ScaleF(6.0f),
                                       anchorX + dropW - config.ScaleF(6.0f), anchorY + filterBarH);
    if (filterBgBrush) pRT->FillRoundedRectangle(D2D1::RoundedRect(rcFilter, 4.0f, 4.0f), filterBgBrush.Get());
    if (theme.brushBrandAccent) pRT->DrawRoundedRectangle(D2D1::RoundedRect(rcFilter, 4.0f, 4.0f), theme.brushBrandAccent.Get(), 1.0f);
    std::wstring filterDisp = m_breadcrumbFilter.empty() ? L"Type to filter (↑/↓ · Enter)..." : m_breadcrumbFilter;
    IDWriteTextFormat* fFmt = theme.fontMenuShortcut ? theme.fontMenuShortcut.Get() : theme.fontBody.Get();
    if (fFmt) {
        D2D1_RECT_F rcFT = D2D1::RectF(rcFilter.left + config.ScaleF(8.0f), rcFilter.top,
                                       rcFilter.right - config.ScaleF(8.0f), rcFilter.bottom);
        DWRITE_PARAGRAPH_ALIGNMENT prevPa = fFmt->GetParagraphAlignment();
        fFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        pRT->DrawText(filterDisp.c_str(), static_cast<UINT32>(filterDisp.length()), fFmt, rcFT,
                      m_breadcrumbFilter.empty() ? mutBrush.Get() : txtNormalBrush.Get(),
                      D2D1_DRAW_TEXT_OPTIONS_CLIP);
        fFmt->SetParagraphAlignment(prevPa);
    }

    float curY = anchorY + filterBarH + config.ScaleF(6.0f);
    IDWriteTextFormat* rowFmt = theme.fontMenuItem ? theme.fontMenuItem.Get() : theme.fontBody.Get();
    for (auto& item : m_breadcrumbDropdownItems) {
        item.bounds = D2D1::RectF(0, 0, 0, 0);
    }
    if (m_breadcrumbDropdownItems.empty()) {
        D2D1_RECT_F rcEmpty = D2D1::RectF(anchorX + config.ScaleF(12.0f), curY, anchorX + dropW - config.ScaleF(8.0f), curY + rowH);
        if (rowFmt && mutBrush) pRT->DrawText(L"No matching items", 17, rowFmt, rcEmpty, mutBrush.Get());
    } else {
        const float scrollReserve = (maxScroll > 0) ? config.ScaleF(8.0f) : 0.0f;
        const int endIdx = (std::min)(totalItems, m_breadcrumbDropdownScroll + maxRows);
        for (int i = m_breadcrumbDropdownScroll; i < endIdx; ++i) {
            auto& item = m_breadcrumbDropdownItems[static_cast<size_t>(i)];
            item.bounds = D2D1::RectF(anchorX + config.ScaleF(5.0f), curY,
                                      anchorX + dropW - config.ScaleF(5.0f) - scrollReserve, curY + rowH);
            const bool isSel = (i == m_breadcrumbDropdownSelIdx);
            const bool isHov = (i == m_breadcrumbDropdownHoverIdx);
            if (isSel && selBgBrush) {
                pRT->FillRoundedRectangle(D2D1::RoundedRect(item.bounds, 4.0f, 4.0f), selBgBrush.Get());
            } else if (isHov && hovBgBrush) {
                pRT->FillRoundedRectangle(D2D1::RoundedRect(item.bounds, 4.0f, 4.0f), hovBgBrush.Get());
            }

            D2D1_RECT_F rcText = D2D1::RectF(item.bounds.left + config.ScaleF(8.0f), curY,
                                             item.bounds.right - config.ScaleF(6.0f), curY + rowH);
            std::wstring text = (item.isFolder ? L"[Dir] " : L"") + item.label;
            ID2D1Brush* br = isSel
                ? txtWhiteBrush.Get()
                : (item.isSymbol ? txtSymTagBrush.Get() : txtNormalBrush.Get());
            if (rowFmt && br) {
                const float tw = (std::max)(1.0f, rcText.right - rcText.left);
                if (theme.dwriteFactory) {
                    Microsoft::WRL::ComPtr<IDWriteTextLayout> pLayout;
                    if (SUCCEEDED(theme.dwriteFactory->CreateTextLayout(
                            text.c_str(), static_cast<UINT32>(text.size()), rowFmt, tw, rowH, &pLayout)) && pLayout) {
                        pLayout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                        pLayout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                        DWRITE_TRIMMING trim{ DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
                        Microsoft::WRL::ComPtr<IDWriteInlineObject> ellip;
                        if (SUCCEEDED(theme.dwriteFactory->CreateEllipsisTrimmingSign(rowFmt, &ellip))) {
                            pLayout->SetTrimming(&trim, ellip.Get());
                        }
                        pRT->DrawTextLayout(D2D1::Point2F(rcText.left, rcText.top), pLayout.Get(), br, D2D1_DRAW_TEXT_OPTIONS_CLIP);
                    } else {
                        pRT->DrawText(text.c_str(), static_cast<UINT32>(text.length()), rowFmt, rcText, br, D2D1_DRAW_TEXT_OPTIONS_CLIP);
                    }
                } else {
                    pRT->DrawText(text.c_str(), static_cast<UINT32>(text.length()), rowFmt, rcText, br, D2D1_DRAW_TEXT_OPTIONS_CLIP);
                }
            }
            curY += rowH;
        }
        if (maxScroll > 0 && mutBrush) {
            const float listTop = anchorY + filterBarH + config.ScaleF(6.0f);
            const float trackH = static_cast<float>(maxRows) * rowH;
            const float thumbH = (std::max)(config.ScaleF(16.0f), trackH * (static_cast<float>(maxRows) / static_cast<float>(totalItems)));
            const float thumbY = listTop + (trackH - thumbH) * (static_cast<float>(m_breadcrumbDropdownScroll) / static_cast<float>(maxScroll));
            D2D1_RECT_F rcThumb = D2D1::RectF(anchorX + dropW - config.ScaleF(7.0f), thumbY,
                                              anchorX + dropW - config.ScaleF(3.5f), thumbY + thumbH);
            pRT->FillRoundedRectangle(D2D1::RoundedRect(rcThumb, 2.0f, 2.0f), mutBrush.Get());
        }
    }
    pRT->PopAxisAlignedClip();
}

// =============================================================================
// Inline Per-Editor Find & Replace Bar (#11)
// =============================================================================

void EditorCanvas::OpenInlineFindBar(
    bool withReplace,
    const std::wstring& seedQuery,
    const editor::SearchRangeFilter* selRange) {
    DismissHoverCard();
    m_findBar.isOpen = true;
    m_findBar.isReplaceOpen = withReplace;
    m_findBar.focusedInput = 1;
    if (selRange && selRange->restrictToRange) {
        m_findBar.selFilter = *selRange;
        m_findBar.hasSelectionFilter = true;
        m_findBar.inSelection = (selRange->endLine > selRange->startLine || selRange->endCol > selRange->startCol);
    } else {
        m_findBar.hasSelectionFilter = false;
        m_findBar.inSelection = false;
    }
    if (!seedQuery.empty()) {
        m_findBar.query = seedQuery;
    }
}

void EditorCanvas::RecomputeInlineFindMatches(const editor::OpenDocument& doc) {
    if (doc.buffer.IsMemoryMappedReadOnly()) {
        std::vector<editor::Buffer::MappedSearchHit> rawHits;
        doc.buffer.FindMatchesInMappedFile(
            m_findBar.query,
            m_findBar.matchCase,
            m_findBar.wholeWord,
            m_findBar.useRegex,
            rawHits,
            2000
        );
        m_findBar.matches.clear();
        m_findBar.matches.reserve(rawHits.size());
        const bool useFilter = (m_findBar.inSelection && m_findBar.hasSelectionFilter);
        for (const auto& h : rawHits) {
            if (useFilter && (h.line < m_findBar.selFilter.startLine || h.line > m_findBar.selFilter.endLine)) {
                continue;
            }
            m_findBar.matches.push_back({ h.line, h.col, h.length });
        }
    } else {
        m_findBar.matches = editor::FindMatchesInLines(
            doc.buffer.GetLines(),
            m_findBar.query,
            m_findBar.matchCase,
            m_findBar.wholeWord,
            m_findBar.useRegex,
            (m_findBar.inSelection && m_findBar.hasSelectionFilter) ? m_findBar.selFilter : editor::SearchRangeFilter{}
        );
    }
    if (m_findBar.matches.empty()) {
        m_findBar.currentMatchIdx = -1;
        return;
    }
    if (m_findBar.currentMatchIdx >= 0 &&
        m_findBar.currentMatchIdx < static_cast<int>(m_findBar.matches.size())) {
        return;
    }
    const auto curPos = doc.buffer.GetCursor();
    int bestIdx = 0;
    for (size_t i = 0; i < m_findBar.matches.size(); ++i) {
        const auto& m = m_findBar.matches[i];
        if (m.line > curPos.line || (m.line == curPos.line && m.col >= curPos.col)) {
            bestIdx = static_cast<int>(i);
            break;
        }
    }
    m_findBar.currentMatchIdx = bestIdx;
}

EditorCanvas::InlineFindAction EditorCanvas::StepInlineFindMatch(editor::OpenDocument& doc, bool forward) {
    if (m_findBar.matches.empty()) {
        RecomputeInlineFindMatches(doc);
    }
    if (m_findBar.matches.empty()) {
        m_findBar.currentMatchIdx = -1;
        return InlineFindAction::Consumed;
    }
    const int n = static_cast<int>(m_findBar.matches.size());
    if (m_findBar.currentMatchIdx < 0 || m_findBar.currentMatchIdx >= n) {
        m_findBar.currentMatchIdx = forward ? 0 : (n - 1);
    } else {
        m_findBar.currentMatchIdx = forward
            ? ((m_findBar.currentMatchIdx + 1) % n)
            : ((m_findBar.currentMatchIdx + n - 1) % n);
    }
    const auto& m = m_findBar.matches[static_cast<size_t>(m_findBar.currentMatchIdx)];
    doc.secondarySelections.clear();
    doc.hasSelection = true;
    doc.selAnchor = { m.line, m.col };
    doc.selEnd = { m.line, m.col + m.length };
    doc.buffer.SetCursor(m.line, m.col + m.length);
    doc.targetHighlightLine = static_cast<size_t>(-1);
    if (m.line < doc.scrollLine || m.line > doc.scrollLine + 18) {
        doc.scrollLine = (m.line > 5) ? (m.line - 5) : 0;
    }
    return forward ? InlineFindAction::FindNext : InlineFindAction::FindPrev;
}

EditorCanvas::InlineFindAction EditorCanvas::HandleInlineFindClick(POINT pt) {
    if (!m_findBar.isOpen || !PtInRectF(pt, m_findBar.rcBar)) {
        return InlineFindAction::None;
    }
    if (PtInRectF(pt, m_findBar.rcCloseBtn)) {
        m_findBar.isOpen = false;
        return InlineFindAction::Closed;
    }
    if (PtInRectF(pt, m_findBar.rcChevron)) {
        m_findBar.isReplaceOpen = !m_findBar.isReplaceOpen;
        return InlineFindAction::Consumed;
    }
    if (PtInRectF(pt, m_findBar.rcFindInput)) {
        m_findBar.focusedInput = 1;
        return InlineFindAction::Consumed;
    }
    if (m_findBar.isReplaceOpen && PtInRectF(pt, m_findBar.rcReplaceInput)) {
        m_findBar.focusedInput = 2;
        return InlineFindAction::Consumed;
    }
    if (PtInRectF(pt, m_findBar.rcMatchCaseBtn)) {
        m_findBar.matchCase = !m_findBar.matchCase;
        m_findBar.currentMatchIdx = -1;
        return InlineFindAction::OptionsChanged;
    }
    if (PtInRectF(pt, m_findBar.rcWholeWordBtn)) {
        m_findBar.wholeWord = !m_findBar.wholeWord;
        m_findBar.currentMatchIdx = -1;
        return InlineFindAction::OptionsChanged;
    }
    if (PtInRectF(pt, m_findBar.rcRegexBtn)) {
        m_findBar.useRegex = !m_findBar.useRegex;
        m_findBar.currentMatchIdx = -1;
        return InlineFindAction::OptionsChanged;
    }
    if (PtInRectF(pt, m_findBar.rcInSelectionBtn)) {
        m_findBar.inSelection = !m_findBar.inSelection;
        m_findBar.currentMatchIdx = -1;
        return InlineFindAction::OptionsChanged;
    }
    if (PtInRectF(pt, m_findBar.rcPrevBtn)) {
        return InlineFindAction::FindPrev;
    }
    if (PtInRectF(pt, m_findBar.rcNextBtn)) {
        return InlineFindAction::FindNext;
    }
    if (m_findBar.isReplaceOpen) {
        if (PtInRectF(pt, m_findBar.rcPreserveCaseBtn)) {
            m_findBar.preserveCase = !m_findBar.preserveCase;
            return InlineFindAction::Consumed;
        }
        if (PtInRectF(pt, m_findBar.rcReplaceOneBtn)) {
            return InlineFindAction::ReplaceCurrent;
        }
        if (PtInRectF(pt, m_findBar.rcReplaceAllBtn)) {
            return InlineFindAction::ReplaceAll;
        }
    }
    return InlineFindAction::Consumed;
}

EditorCanvas::InlineFindAction EditorCanvas::HandleInlineFindKeyDown(WPARAM vk, bool ctrl, bool shift) {
    if (!m_findBar.isOpen) return InlineFindAction::None;
    if (vk == VK_ESCAPE) {
        m_findBar.isOpen = false;
        return InlineFindAction::Closed;
    }
    if (vk == VK_F3) {
        return shift ? InlineFindAction::FindPrev : InlineFindAction::FindNext;
    }
    if (vk == VK_TAB && m_findBar.isReplaceOpen) {
        m_findBar.focusedInput = (m_findBar.focusedInput == 1) ? 2 : 1;
        return InlineFindAction::Consumed;
    }
    if (vk == VK_RETURN) {
        if (m_findBar.focusedInput == 2 && m_findBar.isReplaceOpen) {
            return (ctrl || shift) ? InlineFindAction::ReplaceAll : InlineFindAction::ReplaceCurrent;
        }
        return shift ? InlineFindAction::FindPrev : InlineFindAction::FindNext;
    }
    if (vk == VK_BACK) {
        std::wstring& dst = (m_findBar.isReplaceOpen && m_findBar.focusedInput == 2)
            ? m_findBar.replaceQuery
            : m_findBar.query;
        if (!dst.empty()) {
            dst.pop_back();
            if (m_findBar.focusedInput == 1) {
                m_findBar.currentMatchIdx = -1;
                return InlineFindAction::OptionsChanged;
            }
        }
        return InlineFindAction::Consumed;
    }
    return InlineFindAction::None;
}

bool EditorCanvas::HandleInlineFindChar(wchar_t ch) {
    if (!m_findBar.isOpen) return false;
    if (ch < 32) return false;
    std::wstring& dst = (m_findBar.isReplaceOpen && m_findBar.focusedInput == 2)
        ? m_findBar.replaceQuery
        : m_findBar.query;
    dst.push_back(ch);
    if (m_findBar.focusedInput == 1) {
        m_findBar.currentMatchIdx = -1;
    }
    return true;
}

void EditorCanvas::RenderInlineFindBar(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config) {
    if (!pRT || !m_findBar.isOpen) return;

    const float paneLeft = m_lastActivePaneBounds.left;
    const float paneRight = m_lastActivePaneBounds.right;
    const float paneTop = m_lastActivePaneBounds.top;
    const float availW = (std::max)(config.ScaleF(280.0f), paneRight - paneLeft - config.ScaleF(24.0f));
    const float barW = (std::min)(config.ScaleF(440.0f), availW);
    const float rowH = config.ScaleF(28.0f);
    const float barH = m_findBar.isReplaceOpen ? (rowH * 2.0f + config.ScaleF(14.0f)) : (rowH + config.ScaleF(10.0f));
    const float barX = (std::max)(paneLeft + config.ScaleF(8.0f), paneRight - barW - config.ScaleF(22.0f));
    const float barY = paneTop + config.ScaleF(6.0f);

    m_findBar.rcBar = D2D1::RectF(barX, barY, barX + barW, barY + barH);
    D2D1_ROUNDED_RECT rrcBar = D2D1::RoundedRect(m_findBar.rcBar, 5.0f, 5.0f);

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> barBg;
    pRT->CreateSolidColorBrush(
        theme.IsDarkMode() ? D2D1::ColorF(0.14f, 0.15f, 0.18f, 0.98f) : D2D1::ColorF(0.96f, 0.97f, 0.98f, 0.98f),
        &barBg
    );
    if (barBg) pRT->FillRoundedRectangle(&rrcBar, barBg.Get());
    if (theme.brushBorderSubtle) pRT->DrawRoundedRectangle(&rrcBar, theme.brushBorderSubtle.Get(), 1.0f);

    // Row 1: [v] [Find Input + Badge] [Aa] [ab] [.*] [Sel] [Prev] [Next] [X]
    const float y1 = barY + config.ScaleF(5.0f);
    const float chevW = config.ScaleF(18.0f);
    m_findBar.rcChevron = D2D1::RectF(barX + config.ScaleF(4.0f), y1, barX + config.ScaleF(4.0f) + chevW, y1 + rowH - config.ScaleF(2.0f));
    pRT->DrawText(m_findBar.isReplaceOpen ? L"\u25BE" : L"\u25B8", 1,
                  theme.fontButtonCenter ? theme.fontButtonCenter.Get() : theme.fontBody.Get(),
                  m_findBar.rcChevron, theme.brushTextSecondary.Get());

    const float btnW = config.ScaleF(22.0f);
    const float btnH = config.ScaleF(20.0f);
    const float btnY1 = y1 + (rowH - config.ScaleF(2.0f) - btnH) * 0.5f;
    float rightCursor = barX + barW - config.ScaleF(6.0f);

    auto placeRightBtn = [&](float width) {
        D2D1_RECT_F rc = D2D1::RectF(rightCursor - width, btnY1, rightCursor, btnY1 + btnH);
        rightCursor -= (width + config.ScaleF(3.0f));
        return rc;
    };

    m_findBar.rcCloseBtn = placeRightBtn(btnW);
    m_findBar.rcNextBtn = placeRightBtn(btnW);
    m_findBar.rcPrevBtn = placeRightBtn(btnW);
    m_findBar.rcInSelectionBtn = placeRightBtn(config.ScaleF(26.0f));
    m_findBar.rcRegexBtn = placeRightBtn(btnW);
    m_findBar.rcWholeWordBtn = placeRightBtn(btnW);
    m_findBar.rcMatchCaseBtn = placeRightBtn(btnW);

    const float badgeW = config.ScaleF(46.0f);
    D2D1_RECT_F rcBadge = placeRightBtn(badgeW);

    const float inputLeft = m_findBar.rcChevron.right + config.ScaleF(4.0f);
    m_findBar.rcFindInput = D2D1::RectF(inputLeft, y1 + config.ScaleF(2.0f),
                                        (std::max)(inputLeft + config.ScaleF(40.0f), rcBadge.left - config.ScaleF(4.0f)),
                                        y1 + rowH - config.ScaleF(4.0f));
    D2D1_ROUNDED_RECT rrcFind = D2D1::RoundedRect(m_findBar.rcFindInput, 3.0f, 3.0f);
    if (theme.brushCanvasBg) pRT->FillRoundedRectangle(&rrcFind, theme.brushCanvasBg.Get());
    pRT->DrawRoundedRectangle(&rrcFind,
                              m_findBar.focusedInput == 1 ? theme.brushBrandAccent.Get() : theme.brushBorderSubtle.Get(),
                              m_findBar.focusedInput == 1 ? 1.4f : 1.0f);

    pRT->PushAxisAlignedClip(m_findBar.rcFindInput, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    D2D1_RECT_F rcFindTxt = D2D1::RectF(m_findBar.rcFindInput.left + config.ScaleF(6.0f), m_findBar.rcFindInput.top,
                                        m_findBar.rcFindInput.right - config.ScaleF(4.0f), m_findBar.rcFindInput.bottom);
    if (m_findBar.query.empty()) {
        pRT->DrawText(L"Find", 4, theme.fontBody.Get(), rcFindTxt, theme.brushTextMuted.Get());
    } else {
        pRT->DrawText(m_findBar.query.c_str(), static_cast<UINT32>(m_findBar.query.length()),
                      theme.fontBody.Get(), rcFindTxt, theme.brushTextPrimary.Get());
    }
    pRT->PopAxisAlignedClip();

    std::wstring countTxt;
    if (m_findBar.query.empty()) {
        countTxt = L"";
    } else if (m_findBar.matches.empty()) {
        countTxt = L"0/0";
    } else {
        int disp = (m_findBar.currentMatchIdx >= 0) ? (m_findBar.currentMatchIdx + 1) : 1;
        countTxt = std::to_wstring(disp) + L"/" + std::to_wstring(m_findBar.matches.size());
    }
    if (!countTxt.empty()) {
        pRT->DrawText(countTxt.c_str(), static_cast<UINT32>(countTxt.length()),
                      theme.fontMenuShortcut ? theme.fontMenuShortcut.Get() : theme.fontBody.Get(),
                      rcBadge, m_findBar.matches.empty() ? theme.brushIconRed.Get() : theme.brushTextSecondary.Get());
    }

    DrawToggleChip(pRT, theme, m_findBar.rcMatchCaseBtn, L"Aa", m_findBar.matchCase);
    DrawToggleChip(pRT, theme, m_findBar.rcWholeWordBtn, L"ab", m_findBar.wholeWord);
    DrawToggleChip(pRT, theme, m_findBar.rcRegexBtn, L".*", m_findBar.useRegex);
    DrawToggleChip(pRT, theme, m_findBar.rcInSelectionBtn, L"Sel", m_findBar.inSelection, m_findBar.hasSelectionFilter);
    DrawToggleChip(pRT, theme, m_findBar.rcPrevBtn, L"\u2191", false);
    DrawToggleChip(pRT, theme, m_findBar.rcNextBtn, L"\u2193", false);
    DrawToggleChip(pRT, theme, m_findBar.rcCloseBtn, L"\u2715", false);

    // Row 2 (Replace)
    if (m_findBar.isReplaceOpen) {
        const float y2 = y1 + rowH + config.ScaleF(2.0f);
        const float btnY2 = y2 + (rowH - config.ScaleF(2.0f) - btnH) * 0.5f;
        float r2Cursor = barX + barW - config.ScaleF(6.0f);
        auto placeR2Btn = [&](float width) {
            D2D1_RECT_F rc = D2D1::RectF(r2Cursor - width, btnY2, r2Cursor, btnY2 + btnH);
            r2Cursor -= (width + config.ScaleF(3.0f));
            return rc;
        };

        m_findBar.rcReplaceAllBtn = placeR2Btn(config.ScaleF(34.0f));
        m_findBar.rcReplaceOneBtn = placeR2Btn(config.ScaleF(38.0f));
        m_findBar.rcPreserveCaseBtn = placeR2Btn(config.ScaleF(26.0f));

        m_findBar.rcReplaceInput = D2D1::RectF(inputLeft, y2 + config.ScaleF(2.0f),
                                               (std::max)(inputLeft + config.ScaleF(40.0f), r2Cursor - config.ScaleF(4.0f)),
                                               y2 + rowH - config.ScaleF(4.0f));
        D2D1_ROUNDED_RECT rrcRep = D2D1::RoundedRect(m_findBar.rcReplaceInput, 3.0f, 3.0f);
        if (theme.brushCanvasBg) pRT->FillRoundedRectangle(&rrcRep, theme.brushCanvasBg.Get());
        pRT->DrawRoundedRectangle(&rrcRep,
                                  m_findBar.focusedInput == 2 ? theme.brushBrandAccent.Get() : theme.brushBorderSubtle.Get(),
                                  m_findBar.focusedInput == 2 ? 1.4f : 1.0f);

        pRT->PushAxisAlignedClip(m_findBar.rcReplaceInput, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        D2D1_RECT_F rcRepTxt = D2D1::RectF(m_findBar.rcReplaceInput.left + config.ScaleF(6.0f), m_findBar.rcReplaceInput.top,
                                           m_findBar.rcReplaceInput.right - config.ScaleF(4.0f), m_findBar.rcReplaceInput.bottom);
        if (m_findBar.replaceQuery.empty()) {
            pRT->DrawText(L"Replace", 7, theme.fontBody.Get(), rcRepTxt, theme.brushTextMuted.Get());
        } else {
            pRT->DrawText(m_findBar.replaceQuery.c_str(), static_cast<UINT32>(m_findBar.replaceQuery.length()),
                          theme.fontBody.Get(), rcRepTxt, theme.brushTextPrimary.Get());
        }
        pRT->PopAxisAlignedClip();

        DrawToggleChip(pRT, theme, m_findBar.rcPreserveCaseBtn, L"AB", m_findBar.preserveCase);
        DrawToggleChip(pRT, theme, m_findBar.rcReplaceOneBtn, L"Rep", false);
        DrawToggleChip(pRT, theme, m_findBar.rcReplaceAllBtn, L"All", false);
    } else {
        m_findBar.rcReplaceInput = {};
        m_findBar.rcPreserveCaseBtn = {};
        m_findBar.rcReplaceOneBtn = {};
        m_findBar.rcReplaceAllBtn = {};
    }
}

// =============================================================================
// Inline Peek Definition / References / Call Hierarchy / Code Metrics Panel (#14, #16)
// =============================================================================

void EditorCanvas::OpenPeekPanel(
    PeekMode mode,
    const std::wstring& title,
    const std::wstring& subtitle,
    size_t anchorLine,
    std::vector<PeekItemEntry> items) {
    DismissHoverCard();
    m_peekPanel.isOpen = true;
    m_peekPanel.metricsLoading = false;
    m_peekPanel.rcPanel = {};
    m_peekPanel.rcCloseBtn = {};
    m_peekPanel.rcOpenFileBtn = {};
    m_peekPanel.mode = mode;
    m_peekPanel.title = title;
    m_peekPanel.subtitle = subtitle;
    m_peekPanel.anchorLine = anchorLine;
    m_peekPanel.anchorScreenY = -1.0f;
    m_peekPanel.items = std::move(items);
    m_peekPanel.selectedIndex = 0;
    m_peekPanel.listScrollIdx = 0;
    m_peekPanel.codeScrollY = 0.0f;
    m_peekPanel.previewLines.clear();
    m_peekPanel.previewStartLine = 0;
    LoadSelectedPeekPreview();
}

void EditorCanvas::OpenCodeMetricsLoadingPanel(const std::wstring& activeFileLabel) {
    DismissHoverCard();
    m_peekPanel.isOpen = true;
    m_peekPanel.metricsLoading = true;
    m_peekPanel.rcPanel = {};
    m_peekPanel.rcCloseBtn = {};
    m_peekPanel.rcOpenFileBtn = {};
    m_peekPanel.mode = PeekMode::CodeMetrics;
    m_peekPanel.title = L"Code Metrics & Complexity";
    m_peekPanel.subtitle = activeFileLabel;
    m_peekPanel.metrics = {};
    m_peekPanel.items.clear();
    m_peekPanel.previewLines.clear();
    m_peekPanel.codeScrollY = 0.0f;
}

void EditorCanvas::OpenCodeMetricsPanel(
    const editor::WorkspaceCodeMetrics& metrics,
    const std::wstring& activeFileLabel) {
    DismissHoverCard();
    m_peekPanel.isOpen = true;
    m_peekPanel.metricsLoading = false;
    m_peekPanel.rcPanel = {};
    m_peekPanel.rcCloseBtn = {};
    m_peekPanel.rcOpenFileBtn = {};
    m_peekPanel.mode = PeekMode::CodeMetrics;
    m_peekPanel.title = L"Code Metrics & Complexity";
    m_peekPanel.subtitle = activeFileLabel;
    m_peekPanel.metrics = metrics;
    m_peekPanel.items.clear();
    m_peekPanel.previewLines.clear();
    m_peekPanel.codeScrollY = 0.0f;
}

void EditorCanvas::LoadSelectedPeekPreview() {
    m_peekPanel.previewLines.clear();
    m_peekPanel.previewStartLine = 0;
    if (m_peekPanel.selectedIndex < 0 || m_peekPanel.selectedIndex >= static_cast<int>(m_peekPanel.items.size())) {
        return;
    }
    const auto& sel = m_peekPanel.items[static_cast<size_t>(m_peekPanel.selectedIndex)];
    if (sel.filePath.empty()) {
        if (!sel.snippet.empty()) {
            m_peekPanel.previewLines.push_back(sel.snippet);
            m_peekPanel.previewStartLine = sel.line;
        }
        return;
    }
    std::ifstream ifs(sel.filePath, std::ios::binary);
    if (!ifs.is_open()) return;
    std::string raw((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    if (raw.empty() || raw.size() > 2 * 1024 * 1024) return;
    int wlen = MultiByteToWideChar(CP_UTF8, 0, raw.c_str(), static_cast<int>(raw.size()), nullptr, 0);
    if (wlen <= 0) return;
    std::wstring content(wlen, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, raw.c_str(), static_cast<int>(raw.size()), &content[0], wlen);

    std::vector<std::wstring> allLines;
    size_t pos = 0;
    while (pos <= content.size()) {
        size_t nl = content.find(L'\n', pos);
        if (nl == std::wstring::npos) nl = content.size();
        std::wstring ln = content.substr(pos, nl - pos);
        if (!ln.empty() && ln.back() == L'\r') ln.pop_back();
        allLines.push_back(std::move(ln));
        if (nl == content.size()) break;
        pos = nl + 1;
    }

    size_t startLn = (sel.line > 4) ? (sel.line - 4) : 0;
    size_t endLn = (std::min)(allLines.size(), startLn + 18);
    m_peekPanel.previewStartLine = startLn;
    for (size_t i = startLn; i < endLn; ++i) {
        m_peekPanel.previewLines.push_back(allLines[i]);
    }
}

EditorCanvas::PeekAction EditorCanvas::HandlePeekClick(POINT pt) {
    if (!m_peekPanel.isOpen) return PeekAction::None;
    if (!PtInRectF(pt, m_peekPanel.rcPanel)) return PeekAction::None;

    if (PtInRectF(pt, m_peekPanel.rcCloseBtn)) {
        m_peekPanel.isOpen = false;
        return PeekAction::Closed;
    }
    if (m_peekPanel.mode != PeekMode::CodeMetrics && PtInRectF(pt, m_peekPanel.rcOpenFileBtn)) {
        return PeekAction::NavigateToSelected;
    }
    for (size_t i = 0; i < m_peekPanel.items.size(); ++i) {
        if (PtInRectF(pt, m_peekPanel.items[i].bounds)) {
            if (m_peekPanel.selectedIndex == static_cast<int>(i)) {
                return PeekAction::NavigateToSelected;
            }
            m_peekPanel.selectedIndex = static_cast<int>(i);
            LoadSelectedPeekPreview();
            return PeekAction::SelectionChanged;
        }
    }
    return PeekAction::Consumed;
}

EditorCanvas::PeekAction EditorCanvas::HandlePeekKeyDown(WPARAM vk) {
    if (!m_peekPanel.isOpen) return PeekAction::None;
    if (vk == VK_ESCAPE) {
        m_peekPanel.isOpen = false;
        return PeekAction::Closed;
    }
    if (m_peekPanel.mode != PeekMode::CodeMetrics && !m_peekPanel.items.empty()) {
        int n = static_cast<int>(m_peekPanel.items.size());
        if (vk == VK_DOWN) {
            m_peekPanel.selectedIndex = (m_peekPanel.selectedIndex + 1) % n;
            LoadSelectedPeekPreview();
            return PeekAction::SelectionChanged;
        }
        if (vk == VK_UP) {
            m_peekPanel.selectedIndex = (m_peekPanel.selectedIndex + n - 1) % n;
            LoadSelectedPeekPreview();
            return PeekAction::SelectionChanged;
        }
        if (vk == VK_RETURN) {
            return PeekAction::NavigateToSelected;
        }
    }
    return PeekAction::None;
}

bool EditorCanvas::HandlePeekWheel(POINT pt, short delta) {
    if (!m_peekPanel.isOpen || !PtInRectF(pt, m_peekPanel.rcPanel)) return false;
    if (m_peekPanel.mode == PeekMode::CodeMetrics) {
        m_peekPanel.codeScrollY = (std::max)(0.0f, m_peekPanel.codeScrollY - (delta > 0 ? 24.0f : -24.0f));
        return true;
    }
    if (!m_peekPanel.items.empty()) {
        int maxStart = (std::max)(0, static_cast<int>(m_peekPanel.items.size()) - 6);
        m_peekPanel.listScrollIdx = (std::max)(0, (std::min)(maxStart, m_peekPanel.listScrollIdx + (delta > 0 ? -1 : 1)));
        return true;
    }
    return true;
}

LPCWSTR EditorCanvas::GetPeekCursorForPoint(POINT pt) const noexcept {
    if (!m_peekPanel.isOpen || !PtInRectF(pt, m_peekPanel.rcPanel)) return nullptr;
    if (m_peekPanel.rcCloseBtn.right > m_peekPanel.rcCloseBtn.left && PtInRectF(pt, m_peekPanel.rcCloseBtn)) {
        return IDC_HAND;
    }
    if (m_peekPanel.mode != PeekMode::CodeMetrics &&
        m_peekPanel.rcOpenFileBtn.right > m_peekPanel.rcOpenFileBtn.left &&
        PtInRectF(pt, m_peekPanel.rcOpenFileBtn)) {
        return IDC_HAND;
    }
    if (m_peekPanel.mode != PeekMode::CodeMetrics) {
        for (const auto& item : m_peekPanel.items) {
            if (item.bounds.right > item.bounds.left && item.bounds.bottom > item.bounds.top &&
                PtInRectF(pt, item.bounds)) {
                return IDC_HAND;
            }
        }
    }
    return IDC_ARROW;
}

void EditorCanvas::RenderInlinePeekPanel(
    ID2D1RenderTarget* pRT,
    Theme& theme,
    const app::AppConfig& config,
    float clientHeight) {
    if (!pRT || !m_peekPanel.isOpen) return;

    const float pad = config.ScaleF(20.0f);
    const float pLeft = m_lastActivePaneBounds.left + pad;
    const float pRight = (std::max)(pLeft + config.ScaleF(360.0f), m_lastActivePaneBounds.right - pad);
    const float panelH = (std::min)(config.ScaleF(300.0f), (std::max)(config.ScaleF(160.0f), clientHeight * 0.44f));
    const float lineH = config.ScaleF(std::round(config.fontSize * config.lineHeightMultiplier));
    const float minTop = m_lastActivePaneBounds.top + config.ScaleF(38.0f);
    const float maxTop = (std::max)(minTop, m_lastActivePaneBounds.bottom - panelH - config.ScaleF(8.0f));
    float pTop = (std::max)(minTop, (m_lastActivePaneBounds.bottom - panelH) * 0.45f);
    if (m_peekPanel.mode != PeekMode::CodeMetrics && m_peekPanel.anchorScreenY > 0.0f) {
        float belowTop = m_peekPanel.anchorScreenY + config.ScaleF(4.0f);
        if (belowTop + panelH <= m_lastActivePaneBounds.bottom - config.ScaleF(6.0f)) {
            pTop = (std::max)(minTop, belowTop);
        } else {
            // Flip neatly above the anchored CodeLens/code line if near bottom of pane
            float aboveTop = m_peekPanel.anchorScreenY - lineH - panelH - config.ScaleF(6.0f);
            pTop = (std::max)(minTop, (std::min)(maxTop, (aboveTop >= minTop) ? aboveTop : belowTop));
        }
    }

    m_peekPanel.rcPanel = D2D1::RectF(pLeft, pTop, pRight, pTop + panelH);
    D2D1_ROUNDED_RECT rrcPanel = D2D1::RoundedRect(m_peekPanel.rcPanel, 6.0f, 6.0f);

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bgBrush, hdrBrush, accentLineBrush;
    pRT->CreateSolidColorBrush(
        theme.IsDarkMode() ? D2D1::ColorF(0.11f, 0.12f, 0.15f, 0.99f) : D2D1::ColorF(0.97f, 0.98f, 0.99f, 0.99f),
        &bgBrush
    );
    pRT->CreateSolidColorBrush(
        theme.IsDarkMode() ? D2D1::ColorF(0.16f, 0.18f, 0.22f, 1.0f) : D2D1::ColorF(0.91f, 0.93f, 0.96f, 1.0f),
        &hdrBrush
    );
    pRT->CreateSolidColorBrush(theme.colors.brandAccent, &accentLineBrush);

    if (bgBrush) pRT->FillRoundedRectangle(&rrcPanel, bgBrush.Get());
    if (accentLineBrush) pRT->DrawRoundedRectangle(&rrcPanel, accentLineBrush.Get(), 1.4f);

    const float hdrH = config.ScaleF(28.0f);
    D2D1_RECT_F rcHdr = D2D1::RectF(pLeft + 1.0f, pTop + 1.0f, pRight - 1.0f, pTop + hdrH);
    if (hdrBrush) pRT->FillRectangle(rcHdr, hdrBrush.Get());

    m_peekPanel.rcCloseBtn = D2D1::RectF(pRight - config.ScaleF(30.0f), pTop + config.ScaleF(4.0f),
                                          pRight - config.ScaleF(6.0f), pTop + hdrH - config.ScaleF(4.0f));
    if (m_peekPanel.mode != PeekMode::CodeMetrics && !m_peekPanel.items.empty()) {
        m_peekPanel.rcOpenFileBtn = D2D1::RectF(m_peekPanel.rcCloseBtn.left - config.ScaleF(62.0f),
                                                pTop + config.ScaleF(4.0f),
                                                m_peekPanel.rcCloseBtn.left - config.ScaleF(6.0f),
                                                pTop + hdrH - config.ScaleF(4.0f));
        DrawToggleChip(pRT, theme, m_peekPanel.rcOpenFileBtn, L"Open", true);
    } else {
        m_peekPanel.rcOpenFileBtn = {};
    }
    DrawToggleChip(pRT, theme, m_peekPanel.rcCloseBtn, L"\u2715", false);

    std::wstring hdrLabel = m_peekPanel.title;
    if (!m_peekPanel.subtitle.empty()) hdrLabel += L"  -  " + m_peekPanel.subtitle;
    D2D1_RECT_F rcHdrTxt = D2D1::RectF(pLeft + config.ScaleF(10.0f), pTop,
                                       (m_peekPanel.rcOpenFileBtn.left > 0.0f ? m_peekPanel.rcOpenFileBtn.left : m_peekPanel.rcCloseBtn.left) - config.ScaleF(8.0f),
                                       pTop + hdrH);
    pRT->PushAxisAlignedClip(rcHdrTxt, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    pRT->DrawText(hdrLabel.c_str(), static_cast<UINT32>(hdrLabel.length()),
                  theme.fontSectionHeader ? theme.fontSectionHeader.Get() : theme.fontBody.Get(),
                  rcHdrTxt, theme.brushTextPrimary.Get());
    pRT->PopAxisAlignedClip();

    const float bodyTop = pTop + hdrH + config.ScaleF(4.0f);
    const float bodyBottom = pTop + panelH - config.ScaleF(6.0f);
    D2D1_RECT_F rcBody = D2D1::RectF(pLeft + config.ScaleF(8.0f), bodyTop, pRight - config.ScaleF(8.0f), bodyBottom);
    pRT->PushAxisAlignedClip(rcBody, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    if (m_peekPanel.mode == PeekMode::CodeMetrics) {
        const float kpiH = config.ScaleF(44.0f);
        const float cardW = (rcBody.right - rcBody.left - config.ScaleF(24.0f)) / 4.0f;
        if (m_peekPanel.metricsLoading) {
            // Non-blocking async Code Metrics loading state: sliding accent progress bar + skeleton KPI cards
            const float barH = config.ScaleF(2.5f);
            const float bodyW = (std::max)(config.ScaleF(40.0f), rcBody.right - rcBody.left);
            pRT->FillRectangle(D2D1::RectF(rcBody.left, bodyTop, rcBody.right, bodyTop + barH),
                               theme.brushBorderSubtle ? theme.brushBorderSubtle.Get() : theme.brushHeaderBg.Get());
            const float t = static_cast<float>(GetTickCount64() % 1300) / 1300.0f;
            const float slideW = (std::max)(config.ScaleF(72.0f), bodyW * 0.26f);
            const float slideX = rcBody.left - slideW + t * (bodyW + slideW * 2.0f);
            const float sL = (std::max)(rcBody.left, slideX);
            const float sR = (std::min)(rcBody.right, slideX + slideW);
            if (sR > sL && accentLineBrush) {
                pRT->FillRectangle(D2D1::RectF(sL, bodyTop, sR, bodyTop + barH), accentLineBrush.Get());
            }

            const float phase = static_cast<float>(GetTickCount64() % 1400) / 1400.0f * 6.283185f;
            const float pulseAlpha = 0.16f + 0.14f * (0.5f + 0.5f * std::sin(phase));
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> skelBrush;
            pRT->CreateSolidColorBrush(
                theme.IsDarkMode() ? D2D1::ColorF(1.0f, 1.0f, 1.0f, pulseAlpha) : D2D1::ColorF(0.0f, 0.0f, 0.0f, pulseAlpha * 0.65f),
                &skelBrush);
            static constexpr const wchar_t* kLoadingTitles[4] = { L"Files", L"Code Lines", L"Functions", L"Complexity Avg/Max" };
            for (size_t k = 0; k < 4; ++k) {
                float kx = rcBody.left + static_cast<float>(k) * (cardW + config.ScaleF(8.0f));
                D2D1_RECT_F rcKpi = D2D1::RectF(kx, bodyTop + config.ScaleF(8.0f), kx + cardW, bodyTop + config.ScaleF(8.0f) + kpiH);
                pRT->DrawRoundedRectangle(D2D1::RoundedRect(rcKpi, 4.0f, 4.0f), theme.brushBorderSubtle.Get(), 1.0f);
                D2D1_RECT_F rcKt = D2D1::RectF(kx + config.ScaleF(6.0f), rcKpi.top + config.ScaleF(3.0f), rcKpi.right - config.ScaleF(4.0f), rcKpi.top + config.ScaleF(18.0f));
                pRT->DrawText(kLoadingTitles[k], static_cast<UINT32>(wcslen(kLoadingTitles[k])),
                              theme.fontMenuShortcut ? theme.fontMenuShortcut.Get() : theme.fontBody.Get(),
                              rcKt, theme.brushTextMuted.Get());
                if (skelBrush) {
                    D2D1_RECT_F rcBar = D2D1::RectF(kx + config.ScaleF(6.0f), rcKpi.top + config.ScaleF(24.0f),
                                                    (std::min)(rcKpi.right - config.ScaleF(10.0f), kx + cardW * 0.58f), rcKpi.top + config.ScaleF(34.0f));
                    pRT->FillRoundedRectangle(D2D1::RoundedRect(rcBar, 3.0f, 3.0f), skelBrush.Get());
                }
            }

            float msgY = bodyTop + kpiH + config.ScaleF(20.0f);
            const wchar_t* scanTxt = L"Scanning workspace files for Code Metrics...";
            pRT->DrawText(scanTxt, static_cast<UINT32>(wcslen(scanTxt)), theme.fontBody.Get(),
                          D2D1::RectF(rcBody.left + config.ScaleF(4.0f), msgY, rcBody.right - config.ScaleF(4.0f), msgY + config.ScaleF(22.0f)),
                          theme.brushTextPrimary.Get());
            const wchar_t* subTxt = L"Computing LOC, function counts, and cyclomatic complexity asynchronously in the background.";
            pRT->DrawText(subTxt, static_cast<UINT32>(wcslen(subTxt)),
                          theme.fontMenuShortcut ? theme.fontMenuShortcut.Get() : theme.fontBody.Get(),
                          D2D1::RectF(rcBody.left + config.ScaleF(4.0f), msgY + config.ScaleF(24.0f), rcBody.right - config.ScaleF(4.0f), bodyBottom),
                          theme.brushTextMuted.Get());
        } else {
            const auto& ws = m_peekPanel.metrics;
            size_t maxCC = 1;
            for (const auto& tf : ws.topComplexFiles) {
                if (tf.cyclomaticComplexity > maxCC) maxCC = tf.cyclomaticComplexity;
            }
            struct KpiPair { std::wstring title; std::wstring value; };
            std::vector<KpiPair> kpis = {
                { L"Files", std::to_wstring(ws.totalFiles) },
                { L"Code Lines", std::to_wstring(ws.codeLines) + L" (" + std::to_wstring(ws.totalLines) + L" total)" },
                { L"Functions", std::to_wstring(ws.totalFunctions) },
                { L"Complexity Avg/Max", std::to_wstring(ws.avgComplexity) + L" / " + std::to_wstring(maxCC) }
            };
            for (size_t k = 0; k < 4; ++k) {
                float kx = rcBody.left + static_cast<float>(k) * (cardW + config.ScaleF(8.0f));
                D2D1_RECT_F rcKpi = D2D1::RectF(kx, bodyTop + config.ScaleF(4.0f), kx + cardW, bodyTop + config.ScaleF(4.0f) + kpiH);
                pRT->DrawRoundedRectangle(D2D1::RoundedRect(rcKpi, 4.0f, 4.0f), theme.brushBorderSubtle.Get(), 1.0f);
                D2D1_RECT_F rcKt = D2D1::RectF(kx + config.ScaleF(6.0f), rcKpi.top + config.ScaleF(3.0f), rcKpi.right - config.ScaleF(4.0f), rcKpi.top + config.ScaleF(18.0f));
                D2D1_RECT_F rcKv = D2D1::RectF(kx + config.ScaleF(6.0f), rcKpi.top + config.ScaleF(19.0f), rcKpi.right - config.ScaleF(4.0f), rcKpi.bottom);
                pRT->DrawText(kpis[k].title.c_str(), static_cast<UINT32>(kpis[k].title.length()), theme.fontMenuShortcut ? theme.fontMenuShortcut.Get() : theme.fontBody.Get(), rcKt, theme.brushTextMuted.Get());
                pRT->DrawText(kpis[k].value.c_str(), static_cast<UINT32>(kpis[k].value.length()), theme.fontBody.Get(), rcKv, theme.brushTextPrimary.Get());
            }

            float rowY = bodyTop + kpiH + config.ScaleF(14.0f) - m_peekPanel.codeScrollY;
            const float rH = config.ScaleF(20.0f);
            for (const auto& f : ws.topComplexFiles) {
                if (rowY + rH >= bodyTop + kpiH + config.ScaleF(10.0f) && rowY < bodyBottom) {
                    std::wstring lineTxt = std::filesystem::path(f.filePath).filename().wstring() +
                                           L"   Lines: " + std::to_wstring(f.codeLines) +
                                           L"   Funcs: " + std::to_wstring(f.functionCount) +
                                           L"   Comments: " + std::to_wstring(f.commentLines) +
                                           L"   MaxCC: " + std::to_wstring(f.cyclomaticComplexity);
                    D2D1_RECT_F rcRow = D2D1::RectF(rcBody.left + config.ScaleF(4.0f), rowY, rcBody.right - config.ScaleF(4.0f), rowY + rH);
                    pRT->DrawText(lineTxt.c_str(), static_cast<UINT32>(lineTxt.length()),
                                  theme.fontCode ? theme.fontCode.Get() : theme.fontBody.Get(),
                                  rcRow, theme.brushTextSecondary.Get());
                }
                rowY += rH;
            }
        }
    } else {
        const float listW = (std::max)(config.ScaleF(160.0f), (rcBody.right - rcBody.left) * 0.36f);
        const float codeRight = rcBody.right - listW - config.ScaleF(8.0f);
        const float splitX = codeRight + config.ScaleF(4.0f);
        pRT->DrawLine(D2D1::Point2F(splitX, bodyTop), D2D1::Point2F(splitX, bodyBottom), theme.brushBorderSubtle.Get(), 1.0f);

        // Left: Code preview
        D2D1_RECT_F rcCode = D2D1::RectF(rcBody.left, bodyTop, codeRight, bodyBottom);
        pRT->PushAxisAlignedClip(rcCode, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        size_t highlightBufLine = (m_peekPanel.selectedIndex >= 0 && m_peekPanel.selectedIndex < static_cast<int>(m_peekPanel.items.size()))
            ? m_peekPanel.items[static_cast<size_t>(m_peekPanel.selectedIndex)].line : static_cast<size_t>(-1);
        const float lineH = config.ScaleF(18.0f);
        float cy = bodyTop + config.ScaleF(2.0f);
        for (size_t i = 0; i < m_peekPanel.previewLines.size() && cy < bodyBottom; ++i) {
            size_t actualLine = m_peekPanel.previewStartLine + i;
            D2D1_RECT_F rcLine = D2D1::RectF(rcCode.left, cy, rcCode.right, cy + lineH);
            if (actualLine == highlightBufLine) {
                Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> hlBrush;
                pRT->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.47f, 0.83f, 0.25f), &hlBrush);
                if (hlBrush) pRT->FillRectangle(rcLine, hlBrush.Get());
            }
            std::wstring numbered = std::to_wstring(actualLine + 1) + L"  " + m_peekPanel.previewLines[i];
            pRT->DrawText(numbered.c_str(), static_cast<UINT32>(numbered.length()),
                          theme.fontCode ? theme.fontCode.Get() : theme.fontBody.Get(),
                          rcLine, theme.brushTextPrimary.Get());
            cy += lineH;
        }
        pRT->PopAxisAlignedClip();

        // Right: Selectable items list
        const float itemH = config.ScaleF(24.0f);
        float ly = bodyTop;
        for (size_t i = 0; i < m_peekPanel.items.size(); ++i) {
            auto& entry = m_peekPanel.items[i];
            if (static_cast<int>(i) < m_peekPanel.listScrollIdx || ly + itemH > bodyBottom) {
                entry.bounds = {};
                continue;
            }
            entry.bounds = D2D1::RectF(splitX + config.ScaleF(4.0f), ly, rcBody.right, ly + itemH);
            if (static_cast<int>(i) == m_peekPanel.selectedIndex) {
                pRT->FillRectangle(entry.bounds, theme.brushItemActive ? theme.brushItemActive.Get() : theme.brushItemHover.Get());
            }
            std::wstring txt = entry.label;
            if (!entry.detail.empty()) txt += L"  " + entry.detail;
            D2D1_RECT_F rcITxt = D2D1::RectF(entry.bounds.left + config.ScaleF(6.0f), ly, entry.bounds.right - config.ScaleF(4.0f), ly + itemH);
            pRT->DrawText(txt.c_str(), static_cast<UINT32>(txt.length()), theme.fontBody.Get(), rcITxt, theme.brushTextPrimary.Get());
            ly += itemH;
        }
    }

    pRT->PopAxisAlignedClip();
}

// =============================================================================
// Inline Cross-File Symbol Rename Widget (#17)
// =============================================================================

void EditorCanvas::OpenRenameWidget(
    const std::wstring& oldName,
    editor::RenamePlan plan,
    const std::wstring& statusNote) {
    DismissHoverCard();
    m_renameWidget.isOpen = true;
    m_renameWidget.showPreview = false;
    m_renameWidget.oldName = oldName;
    m_renameWidget.newName = oldName;
    m_renameWidget.plan = std::move(plan);
    m_renameWidget.statusNote = statusNote;
}

EditorCanvas::RenameAction EditorCanvas::HandleRenameClick(POINT pt) {
    if (!m_renameWidget.isOpen) return RenameAction::None;
    if (!PtInRectF(pt, m_renameWidget.rcBox)) {
        CloseRenameWidget();
        return RenameAction::Cancelled;
    }
    if (PtInRectF(pt, m_renameWidget.rcApplyBtn)) {
        return RenameAction::ApplyRequested;
    }
    if (PtInRectF(pt, m_renameWidget.rcPreviewBtn)) {
        m_renameWidget.showPreview = !m_renameWidget.showPreview;
        return RenameAction::PreviewToggled;
    }
    if (PtInRectF(pt, m_renameWidget.rcCancelBtn)) {
        CloseRenameWidget();
        return RenameAction::Cancelled;
    }
    return RenameAction::Consumed;
}

EditorCanvas::RenameAction EditorCanvas::HandleRenameKeyDown(WPARAM vk) {
    if (!m_renameWidget.isOpen) return RenameAction::None;
    if (vk == VK_ESCAPE) {
        CloseRenameWidget();
        return RenameAction::Cancelled;
    }
    if (vk == VK_RETURN) {
        return RenameAction::ApplyRequested;
    }
    if (vk == VK_BACK) {
        if (!m_renameWidget.newName.empty()) {
            m_renameWidget.newName.pop_back();
        }
        return RenameAction::Consumed;
    }
    return RenameAction::None;
}

bool EditorCanvas::HandleRenameChar(wchar_t ch) {
    if (!m_renameWidget.isOpen) return false;
    if (ch < 32) return false;
    if (iswalnum(ch) || ch == L'_' || ch == L'$') {
        m_renameWidget.newName.push_back(ch);
    }
    return true;
}

void EditorCanvas::RenderInlineRenameWidget(
    ID2D1RenderTarget* pRT,
    Theme& theme,
    const app::AppConfig& config,
    float clientHeight) {
    if (!pRT || !m_renameWidget.isOpen) return;

    const float boxW = config.ScaleF(330.0f);
    const float baseH = config.ScaleF(64.0f);
    const size_t previewCount = m_renameWidget.showPreview ? (std::min)(m_renameWidget.plan.fileGroups.size(), size_t(6)) : 0;
    const float previewH = previewCount > 0 ? (static_cast<float>(previewCount) * config.ScaleF(18.0f) + config.ScaleF(10.0f)) : 0.0f;
    const float boxH = baseH + previewH;

    float boxX = m_lastCaretX > 20.0f ? (m_lastCaretX - config.ScaleF(20.0f)) : (m_lastActivePaneBounds.left + config.ScaleF(40.0f));
    float boxY = m_lastCaretY > 40.0f ? (m_lastCaretY + config.ScaleF(22.0f)) : (m_lastActivePaneBounds.top + config.ScaleF(30.0f));
    if (boxX + boxW > m_lastActivePaneBounds.right - config.ScaleF(12.0f)) {
        boxX = (std::max)(m_lastActivePaneBounds.left + config.ScaleF(8.0f), m_lastActivePaneBounds.right - boxW - config.ScaleF(12.0f));
    }
    if (boxY + boxH > clientHeight - config.ScaleF(10.0f)) {
        boxY = (std::max)(m_lastActivePaneBounds.top + config.ScaleF(8.0f), clientHeight - boxH - config.ScaleF(10.0f));
    }

    m_renameWidget.rcBox = D2D1::RectF(boxX, boxY, boxX + boxW, boxY + boxH);
    D2D1_ROUNDED_RECT rrcBox = D2D1::RoundedRect(m_renameWidget.rcBox, 5.0f, 5.0f);

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bgBrush;
    pRT->CreateSolidColorBrush(
        theme.IsDarkMode() ? D2D1::ColorF(0.14f, 0.15f, 0.18f, 0.99f) : D2D1::ColorF(0.97f, 0.98f, 0.99f, 0.99f),
        &bgBrush
    );
    if (bgBrush) pRT->FillRoundedRectangle(&rrcBox, bgBrush.Get());
    if (theme.brushBrandAccent) pRT->DrawRoundedRectangle(&rrcBox, theme.brushBrandAccent.Get(), 1.3f);

    m_renameWidget.rcInput = D2D1::RectF(boxX + config.ScaleF(8.0f), boxY + config.ScaleF(8.0f),
                                         boxX + boxW - config.ScaleF(8.0f), boxY + config.ScaleF(32.0f));
    D2D1_ROUNDED_RECT rrcIn = D2D1::RoundedRect(m_renameWidget.rcInput, 3.0f, 3.0f);
    if (theme.brushCanvasBg) pRT->FillRoundedRectangle(&rrcIn, theme.brushCanvasBg.Get());
    if (theme.brushBrandAccent) pRT->DrawRoundedRectangle(&rrcIn, theme.brushBrandAccent.Get(), 1.2f);

    D2D1_RECT_F rcTxt = D2D1::RectF(m_renameWidget.rcInput.left + config.ScaleF(6.0f), m_renameWidget.rcInput.top,
                                    m_renameWidget.rcInput.right - config.ScaleF(6.0f), m_renameWidget.rcInput.bottom);
    pRT->DrawText(m_renameWidget.newName.c_str(), static_cast<UINT32>(m_renameWidget.newName.length()),
                  theme.fontBody.Get(), rcTxt, theme.brushTextPrimary.Get());

    const float row2Y = boxY + config.ScaleF(38.0f);
    const float btnH = config.ScaleF(20.0f);
    m_renameWidget.rcApplyBtn = D2D1::RectF(boxX + config.ScaleF(8.0f), row2Y, boxX + config.ScaleF(62.0f), row2Y + btnH);
    m_renameWidget.rcPreviewBtn = D2D1::RectF(boxX + config.ScaleF(68.0f), row2Y, boxX + config.ScaleF(132.0f), row2Y + btnH);
    m_renameWidget.rcCancelBtn = D2D1::RectF(boxX + config.ScaleF(138.0f), row2Y, boxX + config.ScaleF(162.0f), row2Y + btnH);

    DrawToggleChip(pRT, theme, m_renameWidget.rcApplyBtn, L"Apply", true);
    DrawToggleChip(pRT, theme, m_renameWidget.rcPreviewBtn, L"Preview", m_renameWidget.showPreview);
    DrawToggleChip(pRT, theme, m_renameWidget.rcCancelBtn, L"\u2715", false);

    std::wstring info = std::to_wstring(m_renameWidget.plan.totalEdits) + L" edits / " +
                        std::to_wstring(m_renameWidget.plan.fileGroups.size()) + L" files";
    D2D1_RECT_F rcInfo = D2D1::RectF(boxX + config.ScaleF(168.0f), row2Y, boxX + boxW - config.ScaleF(8.0f), row2Y + btnH);
    pRT->DrawText(info.c_str(), static_cast<UINT32>(info.length()),
                  theme.fontMenuShortcut ? theme.fontMenuShortcut.Get() : theme.fontBody.Get(),
                  rcInfo, theme.brushTextSecondary.Get());

    if (m_renameWidget.showPreview && previewCount > 0) {
        float py = boxY + baseH;
        for (size_t i = 0; i < previewCount; ++i) {
            const auto& f = m_renameWidget.plan.fileGroups[i];
            std::wstring lineTxt = std::filesystem::path(f.filePath).filename().wstring() +
                                   L" (" + std::to_wstring(f.edits.size()) + L" refs)";
            D2D1_RECT_F rcP = D2D1::RectF(boxX + config.ScaleF(10.0f), py, boxX + boxW - config.ScaleF(10.0f), py + config.ScaleF(18.0f));
            pRT->DrawText(lineTxt.c_str(), static_cast<UINT32>(lineTxt.length()),
                          theme.fontCode ? theme.fontCode.Get() : theme.fontBody.Get(),
                          rcP, theme.brushTextSecondary.Get());
            py += config.ScaleF(18.0f);
        }
    }
}

// ============================================================================
// #22 & #23 & #24: Breadcrumb Badge HitTest, Rich Hover, Signature Help, Code Actions
// ============================================================================

bool EditorCanvas::HitTestBreadcrumbErrorBadge(POINT pt) const noexcept {
    return PtInRectF(pt, m_breadcrumbErrBadgeBounds);
}

static bool HasVisibleTextChars(const std::wstring& s) noexcept {
    for (wchar_t ch : s) {
        if (ch > L' ' && ch != L'\u00A0') return true;
    }
    return false;
}

void EditorCanvas::ShowHoverCard(size_t line, size_t col, POINT screenPt, const std::wstring& markdown, const std::wstring& imageFilePath) {
    if (m_hoverCard.imageFilePath != imageFilePath) {
        m_hoverCard.previewBitmap.Reset();
        m_hoverCard.previewBitmapRT = nullptr;
    }
    m_hoverCard.imageFilePath = imageFilePath;
    m_hoverCard.line = line;
    m_hoverCard.col = col;
    m_hoverCard.anchorPt = screenPt;
    m_hoverCard.rawMarkdown = markdown;
    m_hoverCard.blocks = editor::HoverAndSignatureHelper::ParseMarkdownBlocks(markdown);
    bool hasReadable = !imageFilePath.empty();
    for (const auto& blk : m_hoverCard.blocks) {
        if (blk.kind != editor::MarkdownBlock::Kind::Separator && HasVisibleTextChars(blk.text)) {
            hasReadable = true;
            break;
        }
    }
    m_hoverCard.visible = hasReadable;
    m_hoverCard.paneBounds = {};
    if (!m_hoverCard.visible) {
        m_hoverCard.blocks.clear();
        m_hoverCard.bounds = {};
        m_hoverCard.imageFilePath.clear();
        m_hoverCard.previewBitmap.Reset();
        m_hoverCard.previewBitmapRT = nullptr;
    }
}

void EditorCanvas::RenderRichHoverCard(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float clientHeight) {
    if (!pRT || !m_hoverCard.visible || (m_hoverCard.blocks.empty() && m_hoverCard.imageFilePath.empty()) || !theme.dwriteFactory) return;

    // #3 Lazy WIC Thumbnail Decoding on demand (released immediately on DismissHoverCard)
    float thumbDrawW = 0.0f;
    float thumbDrawH = 0.0f;
    if (!m_hoverCard.imageFilePath.empty()) {
        if (!m_hoverCard.previewBitmap || m_hoverCard.previewBitmapRT != pRT) {
            m_hoverCard.previewBitmap.Reset();
            m_hoverCard.previewBitmapRT = pRT;
            Microsoft::WRL::ComPtr<IWICImagingFactory> wicFactory;
            if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wicFactory)))) {
                Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder;
                if (SUCCEEDED(wicFactory->CreateDecoderFromFilename(
                        m_hoverCard.imageFilePath.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder))) {
                    Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;
                    if (SUCCEEDED(decoder->GetFrame(0, &frame))) {
                        Microsoft::WRL::ComPtr<IWICFormatConverter> converter;
                        if (SUCCEEDED(wicFactory->CreateFormatConverter(&converter)) &&
                            SUCCEEDED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA,
                                                            WICBitmapDitherTypeNone, nullptr, 0.0f, WICBitmapPaletteTypeCustom))) {
                            pRT->CreateBitmapFromWicBitmap(converter.Get(), nullptr, &m_hoverCard.previewBitmap);
                        }
                    }
                }
            }
        }
        if (m_hoverCard.previewBitmap) {
            D2D1_SIZE_F bmpSz = m_hoverCard.previewBitmap->GetSize();
            if (bmpSz.width > 0.0f && bmpSz.height > 0.0f) {
                const float maxThumbW = config.ScaleF(200.0f);
                const float maxThumbH = config.ScaleF(120.0f);
                float scale = (std::min)(1.0f, (std::min)(maxThumbW / bmpSz.width, maxThumbH / bmpSz.height));
                thumbDrawW = (std::max)(config.ScaleF(24.0f), bmpSz.width * scale);
                thumbDrawH = (std::max)(config.ScaleF(24.0f), bmpSz.height * scale);
            }
        }
    }

    const float maxCardW = config.ScaleF(460.0f);
    const float padX = config.ScaleF(10.0f);
    const float padY = config.ScaleF(8.0f);
    const float innerW = maxCardW - padX * 2.0f;
    IDWriteTextFormat* bodyFmt = theme.fontBody.Get();
    IDWriteTextFormat* codeFmt = theme.fontCode ? theme.fontCode.Get() : bodyFmt;
    if (!bodyFmt || !codeFmt) return;

    struct MeasuredBlock {
        editor::MarkdownBlock::Kind kind;
        Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
        float height = 0.0f;
        float maxW = 0.0f;
    };
    std::vector<MeasuredBlock> measured;
    float totalH = padY * 2.0f + (thumbDrawH > 0.0f ? (thumbDrawH + config.ScaleF(10.0f)) : 0.0f);
    float maxContentW = (std::max)(config.ScaleF(180.0f), thumbDrawW + config.ScaleF(12.0f));
    const float maxTotalH = config.ScaleF(320.0f);
    bool hasTextBlock = (thumbDrawH > 0.0f);

    for (const auto& blk : m_hoverCard.blocks) {
        if (blk.kind == editor::MarkdownBlock::Kind::Separator) {
            if (measured.empty()) continue;
            measured.push_back({ blk.kind, nullptr, config.ScaleF(7.0f), 0.0f });
            totalH += config.ScaleF(7.0f);
            continue;
        }
        if (!HasVisibleTextChars(blk.text)) continue;
        IDWriteTextFormat* fmt = (blk.kind == editor::MarkdownBlock::Kind::CodeBlock) ? codeFmt : bodyFmt;
        float availW = (blk.kind == editor::MarkdownBlock::Kind::CodeBlock) ? (innerW - config.ScaleF(12.0f)) : innerW;
        Microsoft::WRL::ComPtr<IDWriteTextLayout> tl;
        if (SUCCEEDED(theme.dwriteFactory->CreateTextLayout(
                blk.text.c_str(), static_cast<UINT32>(blk.text.size()), fmt, availW, 400.0f, &tl)) && tl) {
            // Theme formats default to vertical centering and NO_WRAP; align NEAR and enable wrapping before measuring.
            tl->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
            tl->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
            tl->SetWordWrapping(blk.kind == editor::MarkdownBlock::Kind::CodeBlock
                                ? DWRITE_WORD_WRAPPING_EMERGENCY_BREAK
                                : DWRITE_WORD_WRAPPING_WRAP);
            DWRITE_TEXT_METRICS tm{};
            if (SUCCEEDED(tl->GetMetrics(&tm))) {
                float extra = (blk.kind == editor::MarkdownBlock::Kind::CodeBlock) ? config.ScaleF(10.0f) : config.ScaleF(4.0f);
                float bh = (std::max)(config.ScaleF(16.0f), tm.height + extra);
                if (totalH + bh > maxTotalH && !measured.empty()) break;
                totalH += bh;
                maxContentW = (std::max)(maxContentW, tm.widthIncludingTrailingWhitespace +
                    (blk.kind == editor::MarkdownBlock::Kind::CodeBlock ? config.ScaleF(14.0f) : 0.0f));
                measured.push_back({ blk.kind, std::move(tl), bh, tm.widthIncludingTrailingWhitespace });
                hasTextBlock = true;
            }
        }
    }
    if (!hasTextBlock || measured.empty()) {
        m_hoverCard.visible = false;
        m_hoverCard.bounds = {};
        return;
    }

    float boxW = (std::min)(maxCardW, maxContentW + padX * 2.0f);
    float boxH = (std::min)(maxTotalH, totalH);
    const bool hasExplicitPane = (m_hoverCard.paneBounds.right > m_hoverCard.paneBounds.left);
    const D2D1_RECT_F& activePane = hasExplicitPane ? m_hoverCard.paneBounds : m_lastActivePaneBounds;
    float paneLeft = (activePane.right > activePane.left) ? activePane.left : config.ScaleF(20.0f);
    float paneRight = (activePane.right > activePane.left) ? activePane.right : config.ScaleF(1100.0f);

    float x = static_cast<float>(m_hoverCard.anchorPt.x) - config.ScaleF(12.0f);
    x = (std::max)(paneLeft + config.ScaleF(8.0f), (std::min)(x, paneRight - boxW - config.ScaleF(10.0f)));
    float y = static_cast<float>(m_hoverCard.anchorPt.y) + config.ScaleF(18.0f);
    if (y + boxH > clientHeight - config.ScaleF(28.0f)) {
        y = (std::max)(config.ScaleF(40.0f), static_cast<float>(m_hoverCard.anchorPt.y) - boxH - config.ScaleF(10.0f));
    }

    D2D1_RECT_F rcCard = D2D1::RectF(x, y, x + boxW, y + boxH);
    m_hoverCard.bounds = rcCard;

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bgBrush, codeBgBrush, borderBrush, sepBrush, accentBrush;
    if (theme.IsDarkMode()) {
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.125f, 0.129f, 0.145f, 0.98f), &bgBrush);
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.086f, 0.090f, 0.105f, 1.0f), &codeBgBrush);
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.24f, 0.25f, 0.28f, 1.0f), &borderBrush);
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.22f, 0.23f, 0.26f, 1.0f), &sepBrush);
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.45f, 0.78f, 1.0f, 1.0f), &accentBrush);
    } else {
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.98f, 0.98f, 0.99f, 0.98f), &bgBrush);
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.93f, 0.94f, 0.96f, 1.0f), &codeBgBrush);
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.76f, 0.78f, 0.82f, 1.0f), &borderBrush);
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.84f, 0.85f, 0.88f, 1.0f), &sepBrush);
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.37f, 0.72f, 1.0f), &accentBrush);
    }
    if (!bgBrush || !borderBrush) return;

    pRT->FillRoundedRectangle(D2D1::RoundedRect(rcCard, config.ScaleF(6.0f), config.ScaleF(6.0f)), bgBrush.Get());
    pRT->DrawRoundedRectangle(D2D1::RoundedRect(rcCard, config.ScaleF(6.0f), config.ScaleF(6.0f)), borderBrush.Get(), 1.0f);

    pRT->PushAxisAlignedClip(rcCard, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    float curY = y + padY;
    if (thumbDrawH > 0.0f && m_hoverCard.previewBitmap) {
        D2D1_RECT_F rcWell = D2D1::RectF(x + padX, curY, x + padX + thumbDrawW + config.ScaleF(8.0f), curY + thumbDrawH + config.ScaleF(6.0f));
        if (codeBgBrush) pRT->FillRoundedRectangle(D2D1::RoundedRect(rcWell, 4.0f, 4.0f), codeBgBrush.Get());
        D2D1_RECT_F rcBmp = D2D1::RectF(rcWell.left + config.ScaleF(4.0f), rcWell.top + config.ScaleF(3.0f),
                                        rcWell.left + config.ScaleF(4.0f) + thumbDrawW, rcWell.top + config.ScaleF(3.0f) + thumbDrawH);
        pRT->DrawBitmap(m_hoverCard.previewBitmap.Get(), rcBmp, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        curY = rcWell.bottom + config.ScaleF(4.0f);
    }
    for (const auto& mb : measured) {
        if (mb.kind == editor::MarkdownBlock::Kind::Separator) {
            if (sepBrush) {
                pRT->DrawLine(D2D1::Point2F(x + padX, curY + config.ScaleF(3.0f)),
                              D2D1::Point2F(x + boxW - padX, curY + config.ScaleF(3.0f)), sepBrush.Get(), 1.0f);
            }
            curY += mb.height;
            continue;
        }
        if (mb.kind == editor::MarkdownBlock::Kind::CodeBlock && mb.layout) {
            D2D1_RECT_F rcCode = D2D1::RectF(x + padX, curY, x + boxW - padX, curY + mb.height - config.ScaleF(4.0f));
            if (codeBgBrush) pRT->FillRoundedRectangle(D2D1::RoundedRect(rcCode, 4.0f, 4.0f), codeBgBrush.Get());
            pRT->DrawTextLayout(D2D1::Point2F(rcCode.left + config.ScaleF(6.0f), curY + config.ScaleF(3.0f)),
                                mb.layout.Get(), accentBrush ? accentBrush.Get() : theme.brushTextPrimary.Get());
        } else if (mb.layout) {
            ID2D1Brush* textBr = (mb.kind == editor::MarkdownBlock::Kind::Heading)
                ? theme.brushTextPrimary.Get()
                : (theme.brushTextSecondary ? theme.brushTextSecondary.Get() : theme.brushTextPrimary.Get());
            pRT->DrawTextLayout(D2D1::Point2F(x + padX, curY), mb.layout.Get(), textBr);
        }
        curY += mb.height;
    }
    pRT->PopAxisAlignedClip();
}

void EditorCanvas::ShowSignatureHelp(const lsp::SignatureHelpResult& sigHelp) {
    if (!sigHelp.isValid || sigHelp.signatures.empty()) {
        DismissSignatureHelp();
        return;
    }
    m_sigHelpPopup.result = sigHelp;
    int ov = sigHelp.activeSignature;
    if (ov < 0 || ov >= static_cast<int>(sigHelp.signatures.size())) ov = 0;
    m_sigHelpPopup.selectedOverload = ov;
    m_sigHelpPopup.visible = true;
}

void EditorCanvas::CycleSignatureOverload(int delta) noexcept {
    if (!m_sigHelpPopup.visible || m_sigHelpPopup.result.signatures.empty()) return;
    int n = static_cast<int>(m_sigHelpPopup.result.signatures.size());
    m_sigHelpPopup.selectedOverload = ((m_sigHelpPopup.selectedOverload + delta) % n + n) % n;
}

bool EditorCanvas::HandleSignatureHelpMouseDown(POINT pt) {
    if (!m_sigHelpPopup.visible) return false;
    if (PtInRectF(pt, m_sigHelpPopup.prevBtnBounds)) {
        CycleSignatureOverload(-1);
        return true;
    }
    if (PtInRectF(pt, m_sigHelpPopup.nextBtnBounds)) {
        CycleSignatureOverload(+1);
        return true;
    }
    return PtInRectF(pt, m_sigHelpPopup.bounds);
}

void EditorCanvas::RenderSignatureHelpPopup(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float clientHeight) {
    m_sigHelpPopup.prevBtnBounds = {};
    m_sigHelpPopup.nextBtnBounds = {};
    if (!pRT || !m_sigHelpPopup.visible || m_sigHelpPopup.result.signatures.empty() || !theme.dwriteFactory) return;

    int sigIdx = m_sigHelpPopup.selectedOverload;
    if (sigIdx < 0 || sigIdx >= static_cast<int>(m_sigHelpPopup.result.signatures.size())) sigIdx = 0;
    const auto& sig = m_sigHelpPopup.result.signatures[static_cast<size_t>(sigIdx)];
    int activeParam = (sig.activeParameter >= 0) ? sig.activeParameter : m_sigHelpPopup.result.activeParameter;

    IDWriteTextFormat* codeFmt = theme.fontCode ? theme.fontCode.Get() : theme.fontBody.Get();
    IDWriteTextFormat* docFmt = theme.fontBody.Get();
    if (!codeFmt || !docFmt) return;

    const float maxW = config.ScaleF(480.0f);
    const float padX = config.ScaleF(10.0f);
    const float padY = config.ScaleF(7.0f);
    float sigAvailW = maxW - padX * 2.0f - (m_sigHelpPopup.result.signatures.size() > 1 ? config.ScaleF(64.0f) : 0.0f);

    Microsoft::WRL::ComPtr<IDWriteTextLayout> sigLayout;
    float sigW = config.ScaleF(200.0f), sigH = config.ScaleF(18.0f);
    if (SUCCEEDED(theme.dwriteFactory->CreateTextLayout(
            sig.label.c_str(), static_cast<UINT32>(sig.label.size()), codeFmt, sigAvailW, 120.0f, &sigLayout)) && sigLayout) {
        sigLayout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        sigLayout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
        sigLayout->SetWordWrapping(DWRITE_WORD_WRAPPING_EMERGENCY_BREAK);
        // Highlight active parameter substring inside signature label
        if (activeParam >= 0 && activeParam < static_cast<int>(sig.parameters.size())) {
            const std::wstring& pLbl = sig.parameters[static_cast<size_t>(activeParam)].label;
            size_t lp = sig.label.find(L'(');
            size_t matchPos = (!pLbl.empty() && lp != std::wstring::npos) ? sig.label.find(pLbl, lp) : std::wstring::npos;
            if (matchPos != std::wstring::npos) {
                DWRITE_TEXT_RANGE rng{ static_cast<UINT32>(matchPos), static_cast<UINT32>(pLbl.size()) };
                sigLayout->SetFontWeight(DWRITE_FONT_WEIGHT_BOLD, rng);
                Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> paramBrush;
                pRT->CreateSolidColorBrush(theme.IsDarkMode()
                    ? D2D1::ColorF(0.31f, 0.76f, 1.0f, 1.0f)
                    : D2D1::ColorF(0.0f, 0.37f, 0.72f, 1.0f), &paramBrush);
                if (paramBrush) sigLayout->SetDrawingEffect(paramBrush.Get(), rng);
            }
        }
        DWRITE_TEXT_METRICS tm{};
        if (SUCCEEDED(sigLayout->GetMetrics(&tm))) {
            sigW = tm.widthIncludingTrailingWhitespace;
            sigH = tm.height;
        }
    }

    std::wstring docText;
    if (activeParam >= 0 && activeParam < static_cast<int>(sig.parameters.size()) &&
        !sig.parameters[static_cast<size_t>(activeParam)].documentation.empty()) {
        docText = sig.parameters[static_cast<size_t>(activeParam)].documentation;
    } else if (!sig.documentation.empty()) {
        docText = sig.documentation;
    }

    Microsoft::WRL::ComPtr<IDWriteTextLayout> docLayout;
    float docH = 0.0f, docW = 0.0f;
    if (!docText.empty()) {
        if (SUCCEEDED(theme.dwriteFactory->CreateTextLayout(
                docText.c_str(), static_cast<UINT32>(docText.size()), docFmt, maxW - padX * 2.0f, 120.0f, &docLayout)) && docLayout) {
            docLayout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
            docLayout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
            docLayout->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
            DWRITE_TEXT_METRICS tm{};
            if (SUCCEEDED(docLayout->GetMetrics(&tm))) {
                docW = tm.widthIncludingTrailingWhitespace;
                docH = tm.height + config.ScaleF(5.0f);
            }
        }
    }

    float overloadExtra = (m_sigHelpPopup.result.signatures.size() > 1) ? config.ScaleF(64.0f) : 0.0f;
    float boxW = (std::min)(maxW, (std::max)(config.ScaleF(200.0f), (std::max)(sigW + overloadExtra, docW) + padX * 2.0f));
    float boxH = padY * 2.0f + sigH + docH;

    float paneLeft = (m_lastActivePaneBounds.right > m_lastActivePaneBounds.left) ? m_lastActivePaneBounds.left : config.ScaleF(20.0f);
    float paneRight = (m_lastActivePaneBounds.right > m_lastActivePaneBounds.left) ? m_lastActivePaneBounds.right : config.ScaleF(1100.0f);
    float anchorX = (m_lastCaretX > 10.0f) ? m_lastCaretX : paneLeft + config.ScaleF(80.0f);
    float anchorY = (m_lastCaretY > 20.0f) ? m_lastCaretY : config.ScaleF(140.0f);

    float x = (std::max)(paneLeft + config.ScaleF(8.0f), (std::min)(anchorX - config.ScaleF(20.0f), paneRight - boxW - config.ScaleF(10.0f)));
    float y = anchorY - boxH - config.ScaleF(6.0f);
    if (y < config.ScaleF(45.0f)) {
        y = (std::min)(clientHeight - boxH - config.ScaleF(28.0f), anchorY + config.ScaleF(22.0f));
    }

    D2D1_RECT_F rc = D2D1::RectF(x, y, x + boxW, y + boxH);
    m_sigHelpPopup.bounds = rc;

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bgBrush, borderBrush;
    pRT->CreateSolidColorBrush(theme.IsDarkMode() ? D2D1::ColorF(0.13f, 0.135f, 0.15f, 0.98f) : D2D1::ColorF(0.98f, 0.98f, 0.99f, 0.98f), &bgBrush);
    pRT->CreateSolidColorBrush(theme.IsDarkMode() ? D2D1::ColorF(0.0f, 0.48f, 0.80f, 1.0f) : D2D1::ColorF(0.0f, 0.45f, 0.78f, 1.0f), &borderBrush);
    if (!bgBrush || !borderBrush) return;

    pRT->FillRoundedRectangle(D2D1::RoundedRect(rc, 5.0f, 5.0f), bgBrush.Get());
    pRT->DrawRoundedRectangle(D2D1::RoundedRect(rc, 5.0f, 5.0f), borderBrush.Get(), 1.1f);

    if (sigLayout) {
        pRT->DrawTextLayout(D2D1::Point2F(x + padX, y + padY), sigLayout.Get(), theme.brushTextPrimary.Get());
    }
    if (docLayout) {
        pRT->DrawTextLayout(D2D1::Point2F(x + padX, y + padY + sigH + config.ScaleF(4.0f)),
                            docLayout.Get(), theme.brushTextSecondary ? theme.brushTextSecondary.Get() : theme.brushTextPrimary.Get());
    }

    if (m_sigHelpPopup.result.signatures.size() > 1) {
        float px = x + boxW - config.ScaleF(58.0f);
        m_sigHelpPopup.prevBtnBounds = D2D1::RectF(px, y + padY, px + config.ScaleF(16.0f), y + padY + config.ScaleF(18.0f));
        m_sigHelpPopup.nextBtnBounds = D2D1::RectF(x + boxW - config.ScaleF(20.0f), y + padY, x + boxW - config.ScaleF(4.0f), y + padY + config.ScaleF(18.0f));
        std::wstring ovTxt = L"< " + std::to_wstring(sigIdx + 1) + L"/" +
                             std::to_wstring(m_sigHelpPopup.result.signatures.size()) + L" >";
        D2D1_RECT_F rcOv = D2D1::RectF(px, y + padY, x + boxW - config.ScaleF(4.0f), y + padY + config.ScaleF(18.0f));
        pRT->DrawText(ovTxt.c_str(), static_cast<UINT32>(ovTxt.size()),
                      theme.fontMenuShortcut ? theme.fontMenuShortcut.Get() : docFmt,
                      rcOv, theme.brushTextSecondary ? theme.brushTextSecondary.Get() : theme.brushTextPrimary.Get());
    }
}

void EditorCanvas::ShowCodeActionMenu(size_t line, const std::vector<lsp::CodeActionItem>& items, bool isRefactorMode) {
    m_codeActionMenu.line = line;
    m_codeActionMenu.items = items;
    m_codeActionMenu.isRefactorMode = isRefactorMode;
    m_codeActionMenu.selectedIdx = 0;
    m_codeActionMenu.scrollOffset = 0;
    m_codeActionMenu.itemBounds.clear();
    m_codeActionMenu.itemIndices.clear();
    m_codeActionMenu.visible = !items.empty();
    if (!m_codeActionMenu.visible) m_codeActionMenu.bounds = {};
}

bool EditorCanvas::HitTestLightbulb(POINT pt) const noexcept {
    return m_codeActionMenu.hasLightbulb && PtInRectF(pt, m_codeActionMenu.lightbulbBounds);
}

bool EditorCanvas::HitTestCodeActionMenu(POINT pt, int& outItemIdx) const noexcept {
    outItemIdx = -1;
    if (!m_codeActionMenu.visible || !PtInRectF(pt, m_codeActionMenu.bounds)) {
        return false;
    }
    const size_t n = (std::min)(m_codeActionMenu.itemBounds.size(), m_codeActionMenu.itemIndices.size());
    for (size_t i = 0; i < n; ++i) {
        if (PtInRectF(pt, m_codeActionMenu.itemBounds[i])) {
            outItemIdx = m_codeActionMenu.itemIndices[i];
            break;
        }
    }
    return true;
}

bool EditorCanvas::HandleCodeActionMenuMouseMove(POINT pt) noexcept {
    int hitIdx = -1;
    if (!HitTestCodeActionMenu(pt, hitIdx)) return false;
    if (hitIdx >= 0 && hitIdx < static_cast<int>(m_codeActionMenu.items.size()) &&
        m_codeActionMenu.selectedIdx != hitIdx) {
        m_codeActionMenu.selectedIdx = hitIdx;
        return true;
    }
    return false;
}

bool EditorCanvas::HandleCodeActionMenuKeyDown(WPARAM vk, int& outAcceptedIndex) {
    outAcceptedIndex = -1;
    if (!m_codeActionMenu.visible || m_codeActionMenu.items.empty()) return false;
    int count = static_cast<int>(m_codeActionMenu.items.size());
    constexpr int kMaxVis = 9;
    if (vk == VK_ESCAPE) {
        DismissCodeActionMenu();
        return true;
    }
    if (vk == VK_DOWN) {
        m_codeActionMenu.selectedIdx = (m_codeActionMenu.selectedIdx + 1) % count;
        if (m_codeActionMenu.selectedIdx >= m_codeActionMenu.scrollOffset + kMaxVis) {
            m_codeActionMenu.scrollOffset = m_codeActionMenu.selectedIdx - kMaxVis + 1;
        } else if (m_codeActionMenu.selectedIdx == 0) {
            m_codeActionMenu.scrollOffset = 0;
        }
        return true;
    }
    if (vk == VK_UP) {
        m_codeActionMenu.selectedIdx = (m_codeActionMenu.selectedIdx - 1 + count) % count;
        if (m_codeActionMenu.selectedIdx < m_codeActionMenu.scrollOffset) {
            m_codeActionMenu.scrollOffset = m_codeActionMenu.selectedIdx;
        } else if (m_codeActionMenu.selectedIdx == count - 1 && count > kMaxVis) {
            m_codeActionMenu.scrollOffset = count - kMaxVis;
        }
        return true;
    }
    if (vk == VK_RETURN || vk == VK_TAB) {
        outAcceptedIndex = m_codeActionMenu.selectedIdx;
        DismissCodeActionMenu();
        return true;
    }
    return false;
}

bool EditorCanvas::HandleCodeActionMenuMouseDown(POINT pt, int& outAcceptedIndex) {
    outAcceptedIndex = -1;
    if (!m_codeActionMenu.visible) return false;
    if (!PtInRectF(pt, m_codeActionMenu.bounds)) {
        DismissCodeActionMenu();
        return false;
    }
    int hitIdx = -1;
    if (HitTestCodeActionMenu(pt, hitIdx) && hitIdx >= 0 && hitIdx < static_cast<int>(m_codeActionMenu.items.size())) {
        m_codeActionMenu.selectedIdx = hitIdx;
        outAcceptedIndex = hitIdx;
        DismissCodeActionMenu();
        return true;
    }
    // Check item rows cleanly using rendered row height inside m_codeActionMenu.bounds (fallback before Render)
    constexpr int kMaxVis = 9;
    float headerH = 24.0f;
    float rowH = 26.0f;
    if (m_codeActionMenu.bounds.bottom > m_codeActionMenu.bounds.top) {
        float innerH = (m_codeActionMenu.bounds.bottom - m_codeActionMenu.bounds.top);
        int visRows = (std::min)(kMaxVis, static_cast<int>(m_codeActionMenu.items.size()));
        if (visRows > 0) {
            headerH = (innerH > 26.0f * (visRows + 0.5f)) ? innerH / (visRows + 1) : 24.0f;
            rowH = (innerH - headerH) / static_cast<float>(visRows);
        }
    }
    float relY = static_cast<float>(pt.y) - (m_codeActionMenu.bounds.top + headerH);
    if (relY >= 0.0f && rowH > 1.0f) {
        int visIdx = static_cast<int>(relY / rowH);
        int itemIdx = m_codeActionMenu.scrollOffset + visIdx;
        if (itemIdx >= 0 && itemIdx < static_cast<int>(m_codeActionMenu.items.size())) {
            m_codeActionMenu.selectedIdx = itemIdx;
            outAcceptedIndex = itemIdx;
            DismissCodeActionMenu();
            return true;
        }
    }
    return true;
}

void EditorCanvas::RenderCodeActionMenu(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float clientHeight) {
    if (!pRT || !m_codeActionMenu.visible || m_codeActionMenu.items.empty()) return;

    constexpr int kMaxVis = 9;
    int total = static_cast<int>(m_codeActionMenu.items.size());
    int visCount = (std::min)(total, kMaxVis);
    float headerH = config.ScaleF(24.0f);
    float rowH = config.ScaleF(26.0f);
    float boxW = config.ScaleF(360.0f);
    float boxH = headerH + rowH * static_cast<float>(visCount) + config.ScaleF(4.0f);

    float paneLeft = (m_lastActivePaneBounds.right > m_lastActivePaneBounds.left) ? m_lastActivePaneBounds.left : config.ScaleF(20.0f);
    float paneRight = (m_lastActivePaneBounds.right > m_lastActivePaneBounds.left) ? m_lastActivePaneBounds.right : config.ScaleF(1100.0f);
    float anchorX = (m_lastCaretX > 10.0f) ? m_lastCaretX : paneLeft + config.ScaleF(50.0f);
    float anchorY = (m_lastCaretY > 20.0f) ? m_lastCaretY : config.ScaleF(140.0f);

    float x = (std::max)(paneLeft + config.ScaleF(8.0f), (std::min)(anchorX, paneRight - boxW - config.ScaleF(12.0f)));
    float y = anchorY + config.ScaleF(20.0f);
    if (y + boxH > clientHeight - config.ScaleF(28.0f)) {
        y = (std::max)(config.ScaleF(42.0f), anchorY - boxH - config.ScaleF(6.0f));
    }

    D2D1_RECT_F rcMenu = D2D1::RectF(x, y, x + boxW, y + boxH);
    m_codeActionMenu.bounds = rcMenu;

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bgBrush, borderBrush, selBrush, hdrBrush, badgeBrush;
    if (theme.IsDarkMode()) {
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.137f, 0.141f, 0.157f, 0.98f), &bgBrush);
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.25f, 0.27f, 0.31f, 1.0f), &borderBrush);
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.016f, 0.224f, 0.369f, 1.0f), &selBrush);
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.11f, 0.114f, 0.125f, 1.0f), &hdrBrush);
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.98f, 0.80f, 0.20f, 1.0f), &badgeBrush);
    } else {
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.98f, 0.98f, 0.99f, 0.98f), &bgBrush);
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.75f, 0.77f, 0.82f, 1.0f), &borderBrush);
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.84f, 0.91f, 0.98f, 1.0f), &selBrush);
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.94f, 0.95f, 0.96f, 1.0f), &hdrBrush);
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.75f, 0.45f, 0.0f, 1.0f), &badgeBrush);
    }
    if (!bgBrush || !borderBrush) return;

    pRT->FillRoundedRectangle(D2D1::RoundedRect(rcMenu, 5.0f, 5.0f), bgBrush.Get());
    pRT->DrawRoundedRectangle(D2D1::RoundedRect(rcMenu, 5.0f, 5.0f), borderBrush.Get(), 1.0f);

    if (hdrBrush) {
        D2D1_RECT_F rcHdr = D2D1::RectF(x + 1.0f, y + 1.0f, x + boxW - 1.0f, y + headerH);
        pRT->FillRectangle(rcHdr, hdrBrush.Get());
    }
    std::wstring hdrText = m_codeActionMenu.isRefactorMode
        ? (L"Refactor  (" + std::to_wstring(total) + L")")
        : (L"Code Actions  (" + std::to_wstring(total) + L")");
    D2D1_RECT_F rcHdrText = D2D1::RectF(x + config.ScaleF(10.0f), y + config.ScaleF(3.0f), x + boxW - config.ScaleF(10.0f), y + headerH);
    pRT->DrawText(hdrText.c_str(), static_cast<UINT32>(hdrText.size()),
                  theme.fontMenuItem ? theme.fontMenuItem.Get() : theme.fontBody.Get(),
                  rcHdrText, theme.brushTextSecondary ? theme.brushTextSecondary.Get() : theme.brushTextPrimary.Get());

    IDWriteTextFormat* rowFmt = theme.fontMenu ? theme.fontMenu.Get() : theme.fontBody.Get();
    m_codeActionMenu.itemBounds.clear();
    m_codeActionMenu.itemIndices.clear();
    float curY = y + headerH + config.ScaleF(2.0f);
    for (int r = 0; r < visCount; ++r) {
        int idx = m_codeActionMenu.scrollOffset + r;
        if (idx < 0 || idx >= total) break;
        const auto& act = m_codeActionMenu.items[static_cast<size_t>(idx)];
        D2D1_RECT_F rcRow = D2D1::RectF(x + config.ScaleF(4.0f), curY, x + boxW - config.ScaleF(4.0f), curY + rowH);
        m_codeActionMenu.itemBounds.push_back(rcRow);
        m_codeActionMenu.itemIndices.push_back(idx);
        if (idx == m_codeActionMenu.selectedIdx && selBrush) {
            pRT->FillRoundedRectangle(D2D1::RoundedRect(rcRow, 3.0f, 3.0f), selBrush.Get());
        }
        std::wstring tag = L"Fix";
        if (act.kind.find(L"refactor") != std::wstring::npos) tag = L"Refactor";
        else if (act.kind.find(L"organize") != std::wstring::npos) tag = L"Imports";

        D2D1_RECT_F rcTag = D2D1::RectF(rcRow.left + config.ScaleF(8.0f), curY + config.ScaleF(4.0f),
                                        rcRow.left + config.ScaleF(62.0f), curY + rowH - config.ScaleF(4.0f));
        pRT->DrawText(tag.c_str(), static_cast<UINT32>(tag.size()),
                      theme.fontMenuItem ? theme.fontMenuItem.Get() : rowFmt,
                      rcTag, badgeBrush ? badgeBrush.Get() : theme.brushTextSecondary.Get());

        D2D1_RECT_F rcTitle = D2D1::RectF(rcRow.left + config.ScaleF(64.0f), curY + config.ScaleF(3.0f),
                                          rcRow.right - config.ScaleF(8.0f), curY + rowH - config.ScaleF(3.0f));
        pRT->DrawText(act.title.c_str(), static_cast<UINT32>(act.title.size()), rowFmt,
                      rcTitle, theme.brushTextPrimary.Get());
        curY += rowH;
    }
}

} // namespace phide::ui
