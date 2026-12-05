#pragma once

#include "phide/app/AppConfig.hpp"
#include "phide/ui/LucideIcons.hpp"
#include "phide/ui/Theme.hpp"

#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <windows.h>

namespace phide::ui {

struct RunConfigEntry {
    std::wstring name = L"Unnamed";
    std::wstring type = L"php"; // "php", "python", "node", "shell"
    std::wstring program;
    std::wstring args;
    std::wstring cwd;
};

enum class RunConfigModalAction {
    None = 0,
    Apply,
    Ok,
    Cancel,
    RunSelected
};

class RunConfigModal {
public:
    void Open(const std::wstring& workspaceRoot, const std::wstring& activeFile, int activeConfigIdx) {
        m_isOpen = true;
        m_workspaceRoot = workspaceRoot;
        m_activeFile = activeFile;
        m_draftConfigs = m_savedConfigs;
        m_selectedIdx = (activeConfigIdx >= 0 && activeConfigIdx < static_cast<int>(m_draftConfigs.size()))
            ? activeConfigIdx
            : (m_draftConfigs.empty() ? -1 : 0);
        m_focusedField = -1;
        m_caretVisible = true;
        m_hoveredZone = -1;
        m_dirty = false;
    }

    void Close() noexcept {
        m_isOpen = false;
        m_focusedField = -1;
    }

    [[nodiscard]] bool IsOpen() const noexcept { return m_isOpen; }
    [[nodiscard]] const std::vector<RunConfigEntry>& GetSavedConfigs() const noexcept { return m_savedConfigs; }
    [[nodiscard]] int GetSelectedIdx() const noexcept { return m_selectedIdx; }

    void LoadFromWorkspace(const std::wstring& workspaceRoot) {
        m_workspaceRoot = workspaceRoot;
        m_savedConfigs.clear();
        if (workspaceRoot.empty()) return;

        std::filesystem::path cfgPath = std::filesystem::path(workspaceRoot) / L".phide" / L"run_configs.json";
        std::error_code ec;
        if (!std::filesystem::exists(cfgPath, ec)) return;

        std::wifstream in(cfgPath);
        if (!in.is_open()) return;
        std::wstringstream ss;
        ss << in.rdbuf();
        std::wstring content = ss.str();

        // Simple object-array parser for [{"name":...,"type":...,"program":...,"args":...,"cwd":...}]
        size_t pos = 0;
        while ((pos = content.find(L'{', pos)) != std::wstring::npos) {
            size_t endObj = content.find(L'}', pos);
            if (endObj == std::wstring::npos) break;
            std::wstring obj = content.substr(pos, endObj - pos + 1);
            RunConfigEntry e;
            e.name    = ExtractJsonField(obj, L"name");
            e.type    = ExtractJsonField(obj, L"type");
            e.program = ExtractJsonField(obj, L"program");
            e.args    = ExtractJsonField(obj, L"args");
            e.cwd     = ExtractJsonField(obj, L"cwd");
            if (e.type.empty()) e.type = L"php";
            if (!e.name.empty()) {
                m_savedConfigs.push_back(std::move(e));
            }
            pos = endObj + 1;
        }
    }

    void SaveToWorkspace() const {
        if (m_workspaceRoot.empty()) return;
        std::error_code ec;
        std::filesystem::path phideDir = std::filesystem::path(m_workspaceRoot) / L".phide";
        std::filesystem::create_directories(phideDir, ec);
        std::filesystem::path cfgPath = phideDir / L"run_configs.json";
        std::wofstream out(cfgPath);
        if (!out.is_open()) return;

        out << L"[\n";
        for (size_t i = 0; i < m_savedConfigs.size(); ++i) {
            const auto& c = m_savedConfigs[i];
            out << L"  {\n";
            out << L"    \"name\": \"" << EscapeJson(c.name) << L"\",\n";
            out << L"    \"type\": \"" << EscapeJson(c.type) << L"\",\n";
            out << L"    \"program\": \"" << EscapeJson(c.program) << L"\",\n";
            out << L"    \"args\": \"" << EscapeJson(c.args) << L"\",\n";
            out << L"    \"cwd\": \"" << EscapeJson(c.cwd) << L"\"\n";
            out << L"  }" << (i + 1 < m_savedConfigs.size() ? L"," : L"") << L"\n";
        }
        out << L"]\n";
    }

    void CommitDraft() {
        m_savedConfigs = m_draftConfigs;
        m_dirty = false;
        SaveToWorkspace();
    }

    void ToggleCaret() noexcept { m_caretVisible = !m_caretVisible; }

    [[nodiscard]] bool HitTestBounds(POINT pt) const noexcept {
        return m_isOpen && pt.x >= m_rcModal.left && pt.x <= m_rcModal.right &&
               pt.y >= m_rcModal.top && pt.y <= m_rcModal.bottom;
    }

    [[nodiscard]] bool HitTestHand(POINT pt) const noexcept {
        if (!m_isOpen) return false;
        auto inRc = [&](const D2D1_RECT_F& r) noexcept {
            return r.right > r.left && pt.x >= r.left && pt.x <= r.right && pt.y >= r.top && pt.y <= r.bottom;
        };
        if (inRc(m_rcCloseBtn) || inRc(m_rcOkBtn) || inRc(m_rcCancelBtn) ||
            inRc(m_rcAddBtn) || (m_selectedIdx >= 0 && (inRc(m_rcRunBtn) || inRc(m_rcRemoveBtn) || inRc(m_rcFieldType))) ||
            (m_dirty && inRc(m_rcApplyBtn))) {
            return true;
        }
        for (const auto& r : m_listRowBounds) {
            if (inRc(r)) return true;
        }
        return false;
    }

    [[nodiscard]] bool HitTestIBeam(POINT pt) const noexcept {
        if (!m_isOpen || m_selectedIdx < 0) return false;
        auto inRc = [&](const D2D1_RECT_F& r) noexcept {
            return r.right > r.left && pt.x >= r.left && pt.x <= r.right && pt.y >= r.top && pt.y <= r.bottom;
        };
        return inRc(m_rcFieldName) || inRc(m_rcFieldProgram) || inRc(m_rcFieldArgs) || inRc(m_rcFieldCwd);
    }

    void Render(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config,
                const LucideIcons& icons, float clientW, float clientH) {
        if (!m_isOpen || !pRT) return;

        const float mw = (std::min)(clientW - config.ScaleF(40.0f), config.ScaleF(730.0f));
        const float mh = (std::min)(clientH - config.ScaleF(40.0f), config.ScaleF(450.0f));
        const float mx = std::floor((clientW - mw) * 0.5f);
        const float my = std::floor((clientH - mh) * 0.5f);
        m_rcModal = D2D1::RectF(mx, my, mx + mw, my + mh);

        const bool dark = theme.IsDarkMode();
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> dimBg, cardBg, sideBg, hdrBg, borderBr, inputBg, inputFocusBr, accentBr, btnBg, btnHoverBg, btnBorderBr, greenBr, textPrim, textMut, whiteBr;
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.52f), &dimBg);
        pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.118f, 0.122f, 0.133f, 1.0f) : D2D1::ColorF(0.97f, 0.97f, 0.98f, 1.0f), &cardBg);
        pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.098f, 0.102f, 0.112f, 1.0f) : D2D1::ColorF(0.94f, 0.945f, 0.96f, 1.0f), &sideBg);
        pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.118f, 0.122f, 0.133f, 1.0f) : D2D1::ColorF(0.95f, 0.955f, 0.97f, 1.0f), &hdrBg);
        pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.225f, 0.232f, 0.252f, 1.0f) : D2D1::ColorF(0.80f, 0.82f, 0.86f, 1.0f), &borderBr);
        pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.155f, 0.160f, 0.175f, 1.0f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), &inputBg);
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.208f, 0.455f, 0.941f, 1.0f), &accentBr);
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.208f, 0.455f, 0.941f, 0.90f), &inputFocusBr);
        pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.145f, 0.150f, 0.164f, 1.0f) : D2D1::ColorF(0.92f, 0.93f, 0.95f, 1.0f), &btnBg);
        pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.200f, 0.208f, 0.228f, 1.0f) : D2D1::ColorF(0.86f, 0.88f, 0.92f, 1.0f), &btnHoverBg);
        pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.295f, 0.308f, 0.335f, 1.0f) : D2D1::ColorF(0.74f, 0.77f, 0.82f, 1.0f), &btnBorderBr);
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.24f, 0.72f, 0.42f, 1.0f), &greenBr);
        pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.88f, 0.89f, 0.92f, 1.0f) : D2D1::ColorF(0.12f, 0.12f, 0.14f, 1.0f), &textPrim);
        pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.55f, 0.57f, 0.62f, 1.0f) : D2D1::ColorF(0.45f, 0.47f, 0.52f, 1.0f), &textMut);
        pRT->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), &whiteBr);

        if (dimBg) pRT->FillRectangle(D2D1::RectF(0, 0, clientW, clientH), dimBg.Get());

        const float r = config.ScaleF(8.0f);
        D2D1_ROUNDED_RECT rrcModal = D2D1::RoundedRect(m_rcModal, r, r);
        if (cardBg) pRT->FillRoundedRectangle(rrcModal, cardBg.Get());
        if (borderBr) pRT->DrawRoundedRectangle(rrcModal, borderBr.Get(), 1.0f);

        IDWriteTextFormat* uiFmt  = theme.fontMenuItem ? theme.fontMenuItem.Get() : theme.fontBody.Get();
        IDWriteTextFormat* hdrFmt = theme.fontSectionHeader ? theme.fontSectionHeader.Get() : uiFmt;

        // 1. Header bar
        const float hdrH = config.ScaleF(36.0f);
        D2D1_RECT_F rcHdr = D2D1::RectF(mx, my, mx + mw, my + hdrH);
        if (hdrBg) pRT->FillRoundedRectangle(D2D1::RoundedRect(rcHdr, r, r), hdrBg.Get());
        if (hdrBg) pRT->FillRectangle(D2D1::RectF(mx, my + hdrH - r, mx + mw, my + hdrH), hdrBg.Get());
        if (borderBr) pRT->DrawLine(D2D1::Point2F(mx, my + hdrH), D2D1::Point2F(mx + mw, my + hdrH), borderBr.Get(), 1.0f);

        if (hdrFmt && textPrim) {
            pRT->DrawText(L"Run/Debug Configurations", 24, hdrFmt,
                          D2D1::RectF(mx + config.ScaleF(16.0f), my + config.ScaleF(8.0f), mx + mw - config.ScaleF(40.0f), my + hdrH),
                          textPrim.Get());
        }

        const float closeSz = config.ScaleF(22.0f);
        m_rcCloseBtn = D2D1::RectF(mx + mw - closeSz - config.ScaleF(10.0f), my + (hdrH - closeSz) * 0.5f,
                                   mx + mw - config.ScaleF(10.0f), my + (hdrH + closeSz) * 0.5f);
        if (m_hoveredZone == 10 && btnHoverBg) {
            pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcCloseBtn, 4.0f, 4.0f), btnHoverBg.Get());
        }
        if (textMut) {
            const float cx = (m_rcCloseBtn.left + m_rcCloseBtn.right) * 0.5f;
            const float cy = (m_rcCloseBtn.top + m_rcCloseBtn.bottom) * 0.5f;
            const float cr = config.ScaleF(4.0f);
            pRT->DrawLine(D2D1::Point2F(cx - cr, cy - cr), D2D1::Point2F(cx + cr, cy + cr), textMut.Get(), 1.4f);
            pRT->DrawLine(D2D1::Point2F(cx + cr, cy - cr), D2D1::Point2F(cx - cr, cy + cr), textMut.Get(), 1.4f);
        }

        // 2. Footer bar
        const float footH = config.ScaleF(46.0f);
        const float footY = my + mh - footH;
        if (borderBr) pRT->DrawLine(D2D1::Point2F(mx, footY), D2D1::Point2F(mx + mw, footY), borderBr.Get(), 1.0f);

        const float btnH = config.ScaleF(26.0f);
        const float btnY = footY + (footH - btnH) * 0.5f;
        const float btnGap = config.ScaleF(8.0f);
        const float btnW = config.ScaleF(74.0f);
        float rx = mx + mw - config.ScaleF(14.0f);

        m_rcApplyBtn  = D2D1::RectF(rx - btnW, btnY, rx, btnY + btnH); rx -= (btnW + btnGap);
        m_rcCancelBtn = D2D1::RectF(rx - btnW, btnY, rx, btnY + btnH); rx -= (btnW + btnGap);
        m_rcOkBtn     = D2D1::RectF(rx - btnW, btnY, rx, btnY + btnH); rx -= (btnW + btnGap);
        m_rcRunBtn    = D2D1::RectF(rx - config.ScaleF(82.0f), btnY, rx, btnY + btnH);

        auto drawFooterBtn = [&](const D2D1_RECT_F& rc, const wchar_t* lbl, bool primary, int hoverId, bool disabled = false) {
            D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(rc, 5.0f, 5.0f);
            if (primary) {
                if (accentBr) pRT->FillRoundedRectangle(rrc, accentBr.Get());
            } else {
                if (m_hoveredZone == hoverId && !disabled && btnHoverBg) pRT->FillRoundedRectangle(rrc, btnHoverBg.Get());
                else if (btnBg) pRT->FillRoundedRectangle(rrc, btnBg.Get());
                if (btnBorderBr) pRT->DrawRoundedRectangle(rrc, btnBorderBr.Get(), 1.0f);
            }
            if (uiFmt) {
                uiFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                pRT->DrawText(lbl, static_cast<UINT32>(wcslen(lbl)), uiFmt,
                              D2D1::RectF(rc.left, rc.top + config.ScaleF(4.0f), rc.right, rc.bottom),
                              primary ? whiteBr.Get() : (disabled ? textMut.Get() : textPrim.Get()));
                uiFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
            }
        };

        drawFooterBtn(m_rcRunBtn,    L"Run",    false, 11, m_selectedIdx < 0);
        drawFooterBtn(m_rcOkBtn,     L"OK",     true,  12);
        drawFooterBtn(m_rcCancelBtn, L"Cancel", false, 13);
        drawFooterBtn(m_rcApplyBtn,  L"Apply",  false, 14, !m_dirty);

        // 3. Left pane (Configuration list + toolbar)
        const float sideW = config.ScaleF(210.0f);
        const float bodyTop = my + hdrH;
        const float bodyH = footY - bodyTop;
        D2D1_RECT_F rcSide = D2D1::RectF(mx + 1.0f, bodyTop, mx + sideW, footY);
        if (sideBg) pRT->FillRectangle(rcSide, sideBg.Get());
        if (borderBr) pRT->DrawLine(D2D1::Point2F(mx + sideW, bodyTop), D2D1::Point2F(mx + sideW, footY), borderBr.Get(), 1.0f);

        const float toolH = config.ScaleF(30.0f);
        if (borderBr) pRT->DrawLine(D2D1::Point2F(mx, bodyTop + toolH), D2D1::Point2F(mx + sideW, bodyTop + toolH), borderBr.Get(), 1.0f);
        const float tBtnSz = config.ScaleF(22.0f);
        m_rcAddBtn = D2D1::RectF(mx + config.ScaleF(8.0f), bodyTop + (toolH - tBtnSz) * 0.5f,
                                 mx + config.ScaleF(8.0f) + tBtnSz, bodyTop + (toolH + tBtnSz) * 0.5f);
        m_rcRemoveBtn = D2D1::RectF(m_rcAddBtn.right + config.ScaleF(4.0f), m_rcAddBtn.top,
                                    m_rcAddBtn.right + config.ScaleF(4.0f) + tBtnSz, m_rcAddBtn.bottom);

        if (m_hoveredZone == 20 && btnHoverBg) pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcAddBtn, 3.0f, 3.0f), btnHoverBg.Get());
        if (m_hoveredZone == 21 && m_selectedIdx >= 0 && btnHoverBg) pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcRemoveBtn, 3.0f, 3.0f), btnHoverBg.Get());
        if (textPrim) {
            const float ax = (m_rcAddBtn.left + m_rcAddBtn.right) * 0.5f;
            const float ay = (m_rcAddBtn.top + m_rcAddBtn.bottom) * 0.5f;
            const float ar = config.ScaleF(4.5f);
            pRT->DrawLine(D2D1::Point2F(ax - ar, ay), D2D1::Point2F(ax + ar, ay), textPrim.Get(), 1.5f);
            pRT->DrawLine(D2D1::Point2F(ax, ay - ar), D2D1::Point2F(ax, ay + ar), textPrim.Get(), 1.5f);

            const float rx2 = (m_rcRemoveBtn.left + m_rcRemoveBtn.right) * 0.5f;
            const float ry2 = (m_rcRemoveBtn.top + m_rcRemoveBtn.bottom) * 0.5f;
            pRT->DrawLine(D2D1::Point2F(rx2 - ar, ry2), D2D1::Point2F(rx2 + ar, ry2),
                          m_selectedIdx >= 0 ? textPrim.Get() : textMut.Get(), 1.5f);
        }

        m_listRowBounds.clear();
        float ly = bodyTop + toolH + config.ScaleF(6.0f);
        const float rowH = config.ScaleF(26.0f);
        for (size_t i = 0; i < m_draftConfigs.size(); ++i) {
            if (ly + rowH > footY) break;
            D2D1_RECT_F rcRow = D2D1::RectF(mx + config.ScaleF(6.0f), ly, mx + sideW - config.ScaleF(6.0f), ly + rowH);
            m_listRowBounds.push_back(rcRow);
            const bool sel = (static_cast<int>(i) == m_selectedIdx);
            if (sel && theme.brushTreeSelected) {
                pRT->FillRoundedRectangle(D2D1::RoundedRect(rcRow, 4.0f, 4.0f), theme.brushTreeSelected.Get());
            } else if (m_hoveredZone == 100 + static_cast<int>(i) && btnHoverBg) {
                pRT->FillRoundedRectangle(D2D1::RoundedRect(rcRow, 4.0f, 4.0f), btnHoverBg.Get());
            }
            D2D1_RECT_F rcIco = D2D1::RectF(rcRow.left + config.ScaleF(6.0f), rcRow.top + config.ScaleF(5.0f),
                                            rcRow.left + config.ScaleF(20.0f), rcRow.bottom - config.ScaleF(5.0f));
            icons.DrawRun(pRT, rcIco, greenBr ? greenBr.Get() : textPrim.Get(), 1.3f);
            if (uiFmt && textPrim) {
                D2D1_RECT_F rcTxt = D2D1::RectF(rcIco.right + config.ScaleF(6.0f), rcRow.top, rcRow.right - config.ScaleF(6.0f), rcRow.bottom);
                pRT->DrawText(m_draftConfigs[i].name.c_str(), static_cast<UINT32>(m_draftConfigs[i].name.size()),
                              uiFmt, rcTxt, sel ? whiteBr.Get() : textPrim.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
            ly += rowH + config.ScaleF(2.0f);
        }

        if (m_draftConfigs.empty() && uiFmt && textMut) {
            pRT->DrawText(L"Click + to add a\nrun configuration", 35, uiFmt,
                          D2D1::RectF(mx + config.ScaleF(14.0f), bodyTop + toolH + config.ScaleF(20.0f),
                                      mx + sideW - config.ScaleF(14.0f), footY),
                          textMut.Get());
        }

        // 4. Right detail pane
        const float detX = mx + sideW + config.ScaleF(18.0f);
        const float detR = mx + mw - config.ScaleF(18.0f);
        if (m_selectedIdx >= 0 && m_selectedIdx < static_cast<int>(m_draftConfigs.size())) {
            const auto& cur = m_draftConfigs[static_cast<size_t>(m_selectedIdx)];
            float cy = bodyTop + config.ScaleF(16.0f);
            const float lblW = config.ScaleF(132.0f);
            const float fldH = config.ScaleF(26.0f);
            const float rowGap = config.ScaleF(12.0f);

            auto drawField = [&](const wchar_t* label, const std::wstring& val, int fieldId, D2D1_RECT_F& outRc) {
                if (uiFmt && textMut) {
                    pRT->DrawText(label, static_cast<UINT32>(wcslen(label)), uiFmt,
                                  D2D1::RectF(detX, cy + config.ScaleF(3.0f), detX + lblW - config.ScaleF(8.0f), cy + fldH),
                                  textMut.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
                }
                outRc = D2D1::RectF(detX + lblW, cy, detR, cy + fldH);
                D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(outRc, 4.0f, 4.0f);
                if (inputBg) pRT->FillRoundedRectangle(rrc, inputBg.Get());
                const bool foc = (m_focusedField == fieldId);
                pRT->DrawRoundedRectangle(rrc, foc ? inputFocusBr.Get() : borderBr.Get(), foc ? 1.4f : 1.0f);
                if (uiFmt && textPrim) {
                    D2D1_RECT_F rcIn = D2D1::RectF(outRc.left + config.ScaleF(8.0f), outRc.top + config.ScaleF(3.0f),
                                                   outRc.right - config.ScaleF(8.0f), outRc.bottom - config.ScaleF(2.0f));
                    pRT->DrawText(val.c_str(), static_cast<UINT32>(val.size()), uiFmt, rcIn, textPrim.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
                    if (foc && m_caretVisible) {
                        float cxPos = rcIn.left + static_cast<float>(val.size()) * config.ScaleF(7.2f);
                        cxPos = (std::min)(cxPos, rcIn.right - 2.0f);
                        pRT->DrawLine(D2D1::Point2F(cxPos, outRc.top + config.ScaleF(5.0f)),
                                      D2D1::Point2F(cxPos, outRc.bottom - config.ScaleF(5.0f)),
                                      accentBr.Get(), 1.3f);
                    }
                }
                cy += fldH + rowGap;
            };

            drawField(L"Name:", cur.name, 0, m_rcFieldName);

            // Type selector pill
            if (uiFmt && textMut) {
                pRT->DrawText(L"Runtime:", 8, uiFmt,
                              D2D1::RectF(detX, cy + config.ScaleF(3.0f), detX + lblW, cy + fldH), textMut.Get());
            }
            m_rcFieldType = D2D1::RectF(detX + lblW, cy, detX + lblW + config.ScaleF(140.0f), cy + fldH);
            if (btnBg) pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcFieldType, 4.0f, 4.0f), m_hoveredZone == 30 ? btnHoverBg.Get() : btnBg.Get());
            if (borderBr) pRT->DrawRoundedRectangle(D2D1::RoundedRect(m_rcFieldType, 4.0f, 4.0f), borderBr.Get(), 1.0f);
            if (uiFmt && textPrim) {
                std::wstring typeLabel = (cur.type == L"php") ? L"PHP Script"
                                       : (cur.type == L"python") ? L"Python"
                                       : (cur.type == L"node") ? L"Node.js" : L"Shell Command";
                pRT->DrawText(typeLabel.c_str(), static_cast<UINT32>(typeLabel.size()), uiFmt,
                              D2D1::RectF(m_rcFieldType.left + config.ScaleF(8.0f), m_rcFieldType.top + config.ScaleF(3.0f),
                                          m_rcFieldType.right - config.ScaleF(8.0f), m_rcFieldType.bottom),
                              textPrim.Get());
            }
            cy += fldH + rowGap;

            drawField(L"Script / Target:", cur.program, 1, m_rcFieldProgram);
            drawField(L"Arguments:",       cur.args,    2, m_rcFieldArgs);
            drawField(L"Working Dir:",     cur.cwd,     3, m_rcFieldCwd);
        } else if (uiFmt && textMut) {
            DWRITE_WORD_WRAPPING prevWrap = uiFmt->GetWordWrapping();
            uiFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
            pRT->DrawText(L"Select a configuration or click + to create a new Run/Debug Configuration.",
                          75, uiFmt, D2D1::RectF(detX, bodyTop + config.ScaleF(24.0f), detR, footY),
                          textMut.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
            uiFmt->SetWordWrapping(prevWrap);
        }
        (void)bodyH;
    }

    RunConfigModalAction HandleLButtonDown(POINT pt) {
        if (!m_isOpen) return RunConfigModalAction::None;
        auto inRc = [&](const D2D1_RECT_F& r) {
            return r.right > r.left && pt.x >= r.left && pt.x <= r.right && pt.y >= r.top && pt.y <= r.bottom;
        };

        if (!inRc(m_rcModal) || inRc(m_rcCloseBtn) || inRc(m_rcCancelBtn)) {
            Close();
            return RunConfigModalAction::Cancel;
        }
        if (inRc(m_rcOkBtn)) {
            CommitDraft();
            Close();
            return RunConfigModalAction::Ok;
        }
        if (inRc(m_rcApplyBtn)) {
            if (m_dirty) CommitDraft();
            return RunConfigModalAction::Apply;
        }
        if (inRc(m_rcRunBtn) && m_selectedIdx >= 0) {
            CommitDraft();
            Close();
            return RunConfigModalAction::RunSelected;
        }
        if (inRc(m_rcAddBtn)) {
            RunConfigEntry entry;
            entry.name = L"Configuration " + std::to_wstring(m_draftConfigs.size() + 1);
            entry.type = L"php";
            entry.program = m_activeFile;
            entry.cwd = m_workspaceRoot;
            m_draftConfigs.push_back(std::move(entry));
            m_selectedIdx = static_cast<int>(m_draftConfigs.size()) - 1;
            m_focusedField = 0;
            m_dirty = true;
            return RunConfigModalAction::None;
        }
        if (inRc(m_rcRemoveBtn) && m_selectedIdx >= 0 && m_selectedIdx < static_cast<int>(m_draftConfigs.size())) {
            m_draftConfigs.erase(m_draftConfigs.begin() + m_selectedIdx);
            if (m_draftConfigs.empty()) m_selectedIdx = -1;
            else if (m_selectedIdx >= static_cast<int>(m_draftConfigs.size())) m_selectedIdx = static_cast<int>(m_draftConfigs.size()) - 1;
            m_focusedField = -1;
            m_dirty = true;
            return RunConfigModalAction::None;
        }
        for (size_t i = 0; i < m_listRowBounds.size(); ++i) {
            if (inRc(m_listRowBounds[i])) {
                m_selectedIdx = static_cast<int>(i);
                m_focusedField = -1;
                return RunConfigModalAction::None;
            }
        }
        if (m_selectedIdx >= 0 && m_selectedIdx < static_cast<int>(m_draftConfigs.size())) {
            auto& cur = m_draftConfigs[static_cast<size_t>(m_selectedIdx)];
            if (inRc(m_rcFieldType)) {
                if (cur.type == L"php") cur.type = L"python";
                else if (cur.type == L"python") cur.type = L"node";
                else if (cur.type == L"node") cur.type = L"shell";
                else cur.type = L"php";
                m_dirty = true;
                m_focusedField = -1;
                return RunConfigModalAction::None;
            }
            if (inRc(m_rcFieldName))    { m_focusedField = 0; m_caretVisible = true; return RunConfigModalAction::None; }
            if (inRc(m_rcFieldProgram)) { m_focusedField = 1; m_caretVisible = true; return RunConfigModalAction::None; }
            if (inRc(m_rcFieldArgs))    { m_focusedField = 2; m_caretVisible = true; return RunConfigModalAction::None; }
            if (inRc(m_rcFieldCwd))     { m_focusedField = 3; m_caretVisible = true; return RunConfigModalAction::None; }
        }
        m_focusedField = -1;
        return RunConfigModalAction::None;
    }

    bool HandleMouseMove(POINT pt) {
        if (!m_isOpen) return false;
        auto inRc = [&](const D2D1_RECT_F& r) {
            return r.right > r.left && pt.x >= r.left && pt.x <= r.right && pt.y >= r.top && pt.y <= r.bottom;
        };
        int next = -1;
        if (inRc(m_rcCloseBtn)) next = 10;
        else if (inRc(m_rcRunBtn)) next = 11;
        else if (inRc(m_rcOkBtn)) next = 12;
        else if (inRc(m_rcCancelBtn)) next = 13;
        else if (inRc(m_rcApplyBtn)) next = 14;
        else if (inRc(m_rcAddBtn)) next = 20;
        else if (inRc(m_rcRemoveBtn)) next = 21;
        else if (inRc(m_rcFieldType)) next = 30;
        else {
            for (size_t i = 0; i < m_listRowBounds.size(); ++i) {
                if (inRc(m_listRowBounds[i])) { next = 100 + static_cast<int>(i); break; }
            }
        }
        if (next != m_hoveredZone) {
            m_hoveredZone = next;
            return true;
        }
        return false;
    }

    bool OnChar(wchar_t ch) {
        if (!m_isOpen || m_selectedIdx < 0 || m_selectedIdx >= static_cast<int>(m_draftConfigs.size())) return false;
        if (m_focusedField < 0 || ch < 32) return false;
        auto& cur = m_draftConfigs[static_cast<size_t>(m_selectedIdx)];
        std::wstring* target = (m_focusedField == 0) ? &cur.name
                             : (m_focusedField == 1) ? &cur.program
                             : (m_focusedField == 2) ? &cur.args
                             : (m_focusedField == 3) ? &cur.cwd : nullptr;
        if (!target) return false;
        target->push_back(ch);
        m_dirty = true;
        m_caretVisible = true;
        return true;
    }

    bool OnKeyDown(WPARAM vk, RunConfigModalAction& outAction) {
        outAction = RunConfigModalAction::None;
        if (!m_isOpen) return false;
        if (vk == VK_ESCAPE) {
            Close();
            outAction = RunConfigModalAction::Cancel;
            return true;
        }
        if (vk == VK_RETURN) {
            CommitDraft();
            Close();
            outAction = RunConfigModalAction::Ok;
            return true;
        }
        if (vk == VK_BACK && m_focusedField >= 0 && m_selectedIdx >= 0 && m_selectedIdx < static_cast<int>(m_draftConfigs.size())) {
            auto& cur = m_draftConfigs[static_cast<size_t>(m_selectedIdx)];
            std::wstring* target = (m_focusedField == 0) ? &cur.name
                                 : (m_focusedField == 1) ? &cur.program
                                 : (m_focusedField == 2) ? &cur.args
                                 : (m_focusedField == 3) ? &cur.cwd : nullptr;
            if (target && !target->empty()) {
                target->pop_back();
                m_dirty = true;
                m_caretVisible = true;
            }
            return true;
        }
        if (vk == VK_TAB && m_selectedIdx >= 0) {
            m_focusedField = (m_focusedField + 1) % 4;
            m_caretVisible = true;
            return true;
        }
        return true;
    }

private:
    static std::wstring EscapeJson(const std::wstring& s) {
        std::wstring out;
        out.reserve(s.size());
        for (wchar_t c : s) {
            if (c == L'\\') out += L"\\\\";
            else if (c == L'"') out += L"\\\"";
            else out.push_back(c);
        }
        return out;
    }

    static std::wstring ExtractJsonField(const std::wstring& obj, const std::wstring& key) {
        std::wstring pat = L"\"" + key + L"\"";
        size_t kpos = obj.find(pat);
        if (kpos == std::wstring::npos) return L"";
        size_t colon = obj.find(L':', kpos + pat.size());
        if (colon == std::wstring::npos) return L"";
        size_t q1 = obj.find(L'"', colon + 1);
        if (q1 == std::wstring::npos) return L"";
        std::wstring val;
        for (size_t i = q1 + 1; i < obj.size(); ++i) {
            if (obj[i] == L'\\' && i + 1 < obj.size()) {
                val.push_back(obj[i + 1]);
                ++i;
            } else if (obj[i] == L'"') {
                break;
            } else {
                val.push_back(obj[i]);
            }
        }
        return val;
    }

    bool m_isOpen = false;
    bool m_dirty = false;
    bool m_caretVisible = true;
    int m_selectedIdx = -1;
    int m_focusedField = -1;
    int m_hoveredZone = -1;
    std::wstring m_workspaceRoot;
    std::wstring m_activeFile;
    std::vector<RunConfigEntry> m_savedConfigs;
    std::vector<RunConfigEntry> m_draftConfigs;

    D2D1_RECT_F m_rcModal{};
    D2D1_RECT_F m_rcCloseBtn{};
    D2D1_RECT_F m_rcRunBtn{};
    D2D1_RECT_F m_rcOkBtn{};
    D2D1_RECT_F m_rcCancelBtn{};
    D2D1_RECT_F m_rcApplyBtn{};
    D2D1_RECT_F m_rcAddBtn{};
    D2D1_RECT_F m_rcRemoveBtn{};
    D2D1_RECT_F m_rcFieldName{};
    D2D1_RECT_F m_rcFieldType{};
    D2D1_RECT_F m_rcFieldProgram{};
    D2D1_RECT_F m_rcFieldArgs{};
    D2D1_RECT_F m_rcFieldCwd{};
    std::vector<D2D1_RECT_F> m_listRowBounds;
};

} // namespace phide::ui
