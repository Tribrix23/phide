#include "phide/ui/NotificationsPanel.hpp"
#include <algorithm>
#include <ctime>
#include <cwchar>

namespace phide::ui {

namespace {

float MeasureWrappedHeight(IDWriteFactory* pFactory, const std::wstring& txt, IDWriteTextFormat* fmt,
                           float maxW, float minH) {
    if (txt.empty() || !pFactory || !fmt || maxW <= 12.0f) return minH;
    DWRITE_TEXT_ALIGNMENT prevA = fmt->GetTextAlignment();
    DWRITE_PARAGRAPH_ALIGNMENT prevPA = fmt->GetParagraphAlignment();
    DWRITE_WORD_WRAPPING prevWW = fmt->GetWordWrapping();
    fmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);

    float outH = minH;
    Microsoft::WRL::ComPtr<IDWriteTextLayout> pLayout;
    if (SUCCEEDED(pFactory->CreateTextLayout(txt.c_str(), static_cast<UINT32>(txt.size()), fmt, maxW, 1200.0f, &pLayout))) {
        DWRITE_TEXT_METRICS tm{};
        if (SUCCEEDED(pLayout->GetMetrics(&tm))) {
            outH = (std::max)(minH, tm.height + 2.0f);
        }
    }
    fmt->SetWordWrapping(prevWW);
    fmt->SetTextAlignment(prevA);
    fmt->SetParagraphAlignment(prevPA);
    return outH;
}

float MeasureSingleLineWidth(IDWriteFactory* pFactory, const std::wstring& txt, IDWriteTextFormat* fmt, float fallbackCharW) {
    if (txt.empty()) return 0.0f;
    if (pFactory && fmt) {
        DWRITE_WORD_WRAPPING prevWW = fmt->GetWordWrapping();
        fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        Microsoft::WRL::ComPtr<IDWriteTextLayout> pLayout;
        if (SUCCEEDED(pFactory->CreateTextLayout(txt.c_str(), static_cast<UINT32>(txt.size()), fmt, 800.0f, 40.0f, &pLayout))) {
            DWRITE_TEXT_METRICS tm{};
            if (SUCCEEDED(pLayout->GetMetrics(&tm))) {
                fmt->SetWordWrapping(prevWW);
                return tm.widthIncludingTrailingWhitespace;
            }
        }
        fmt->SetWordWrapping(prevWW);
    }
    return static_cast<float>(txt.size()) * fallbackCharW;
}

void DrawAlignedText(ID2D1RenderTarget* pRT, const std::wstring& txt, IDWriteTextFormat* fmt,
                     const D2D1_RECT_F& rc, ID2D1Brush* brush,
                     DWRITE_TEXT_ALIGNMENT hAlign, DWRITE_PARAGRAPH_ALIGNMENT vAlign, DWRITE_WORD_WRAPPING wrap) {
    if (!pRT || !fmt || !brush || txt.empty()) return;
    DWRITE_TEXT_ALIGNMENT prevA = fmt->GetTextAlignment();
    DWRITE_PARAGRAPH_ALIGNMENT prevPA = fmt->GetParagraphAlignment();
    DWRITE_WORD_WRAPPING prevWW = fmt->GetWordWrapping();
    fmt->SetTextAlignment(hAlign);
    fmt->SetParagraphAlignment(vAlign);
    fmt->SetWordWrapping(wrap);
    pRT->DrawText(txt.c_str(), static_cast<UINT32>(txt.size()), fmt, rc, brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
    fmt->SetWordWrapping(prevWW);
    fmt->SetTextAlignment(prevA);
    fmt->SetParagraphAlignment(prevPA);
}

} // namespace

NotificationsPanel::NotificationsPanel() {
    AddNotification(
        NotificationLevel::Info,
        L"Phide 2026 Bougainvillea Ready",
        L"Direct2D workspace, integrated terminals, and live diagnostics are active.",
        { { L"Open Settings", L"open_settings" }, { L"Dismiss", L"dismiss" } },
        false
    );
}

void NotificationsPanel::AddNotification(NotificationLevel level, const std::wstring& title,
                                           const std::wstring& message,
                                           std::vector<NotificationAction> actions,
                                           bool isSuggestion,
                                           bool isRunning) {
    NotificationItem item;
    item.id = m_nextId++;
    item.level = level;
    item.title = title;
    item.message = message;
    item.timestamp = std::chrono::system_clock::now();
    item.isSuggestion = isSuggestion;
    item.isRunning = isRunning;
    item.isRead = false;
    item.actions = std::move(actions);
    m_items.insert(m_items.begin(), std::move(item));
    if (m_items.size() > 100) {
        m_items.resize(100);
    }
}

void NotificationsPanel::RemoveById(uint64_t id) {
    m_items.erase(std::remove_if(m_items.begin(), m_items.end(),
                                 [id](const NotificationItem& it) { return it.id == id; }),
                  m_items.end());
}

void NotificationsPanel::RemoveByTitle(const std::wstring& title) {
    m_items.erase(std::remove_if(m_items.begin(), m_items.end(),
                                 [&title](const NotificationItem& it) { return it.title == title; }),
                  m_items.end());
}

void NotificationsPanel::ClearTimeline() {
    m_items.erase(std::remove_if(m_items.begin(), m_items.end(),
                                 [](const NotificationItem& it) { return !it.isSuggestion && !it.isRunning; }),
                  m_items.end());
    m_scrollOffsetY = 0.0f;
}

void NotificationsPanel::MarkAllRead() {
    for (auto& it : m_items) {
        it.isRead = true;
    }
}

bool NotificationsPanel::HasUnread() const noexcept {
    for (const auto& it : m_items) {
        if (!it.isRead) return true;
    }
    return false;
}

bool NotificationsPanel::HasNotificationWithTitle(const std::wstring& title) const noexcept {
    for (const auto& it : m_items) {
        if (it.title == title) return true;
    }
    return false;
}

std::wstring NotificationsPanel::FormatRelativeTimestamp(std::chrono::system_clock::time_point tp) {
    auto now = std::chrono::system_clock::now();
    std::time_t ttNow = std::chrono::system_clock::to_time_t(now);
    std::time_t ttItem = std::chrono::system_clock::to_time_t(tp);

    std::tm tmNow{}, tmItem{};
    localtime_s(&tmNow, &ttNow);
    localtime_s(&tmItem, &ttItem);

    auto dayKey = [](const std::tm& t) -> int {
        return (t.tm_year + 1900) * 366 + t.tm_yday;
    };
    int diffDays = dayKey(tmNow) - dayKey(tmItem);
    if (diffDays <= 0) {
        wchar_t buf[16] = { 0 };
        swprintf_s(buf, L"%02d:%02d", tmItem.tm_hour, tmItem.tm_min);
        return std::wstring(buf);
    }
    if (diffDays == 1) {
        return L"Yesterday";
    }
    if (diffDays < 7) {
        return std::to_wstring(diffDays) + L" days ago";
    }
    if (diffDays < 14) {
        return L"Last week";
    }
    wchar_t buf[32] = { 0 };
    wcsftime(buf, 32, L"%b %d", &tmItem);
    return std::wstring(buf);
}

static Microsoft::WRL::ComPtr<ID2D1PathGeometry> CreateNotifRoundedRectGeometry(
    ID2D1RenderTarget* pRT, const D2D1_RECT_F& rc,
    float topLeftR, float topRightR, float bottomRightR, float bottomLeftR) {
    if (!pRT || (topLeftR <= 0.0f && topRightR <= 0.0f && bottomRightR <= 0.0f && bottomLeftR <= 0.0f)) {
        return nullptr;
    }
    Microsoft::WRL::ComPtr<ID2D1Factory> pFactory;
    pRT->GetFactory(&pFactory);
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> pPath;
    Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
    if (!pFactory || FAILED(pFactory->CreatePathGeometry(&pPath)) || FAILED(pPath->Open(&sink))) {
        return nullptr;
    }
    const float maxR = (std::min)((rc.right - rc.left) * 0.5f, (rc.bottom - rc.top) * 0.5f);
    const float tl = (maxR > 0.0f) ? (std::min)(topLeftR, maxR) : 0.0f;
    const float tr = (maxR > 0.0f) ? (std::min)(topRightR, maxR) : 0.0f;
    const float br = (maxR > 0.0f) ? (std::min)(bottomRightR, maxR) : 0.0f;
    const float bl = (maxR > 0.0f) ? (std::min)(bottomLeftR, maxR) : 0.0f;

    sink->BeginFigure(D2D1::Point2F(rc.left + tl, rc.top), D2D1_FIGURE_BEGIN_FILLED);
    sink->AddLine(D2D1::Point2F(rc.right - tr, rc.top));
    if (tr > 0.0f) {
        sink->AddArc({ D2D1::Point2F(rc.right, rc.top + tr), D2D1::SizeF(tr, tr), 0.0f,
                       D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL });
    }
    sink->AddLine(D2D1::Point2F(rc.right, rc.bottom - br));
    if (br > 0.0f) {
        sink->AddArc({ D2D1::Point2F(rc.right - br, rc.bottom), D2D1::SizeF(br, br), 0.0f,
                       D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL });
    }
    sink->AddLine(D2D1::Point2F(rc.left + bl, rc.bottom));
    if (bl > 0.0f) {
        sink->AddArc({ D2D1::Point2F(rc.left, rc.bottom - bl), D2D1::SizeF(bl, bl), 0.0f,
                       D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL });
    }
    sink->AddLine(D2D1::Point2F(rc.left, rc.top + tl));
    if (tl > 0.0f) {
        sink->AddArc({ D2D1::Point2F(rc.left + tl, rc.top), D2D1::SizeF(tl, tl), 0.0f,
                       D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL });
    }
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    sink->Close();
    return pPath;
}

void NotificationsPanel::Render(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config,
                                  float x, float y, float width, float height, bool roundBottomCorner) {
    if (!pRT || width < 20.0f || height < 20.0f) return;

    m_panelBounds = D2D1::RectF(x, y, x + width, y + height);
    const bool dark = theme.IsDarkMode();

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> panelBg, borderBr, dividerBr, accentBlue, warnAmber, errRed, okGreen, hoverBg, rowHoverBg, menuBg, shadowBr, btnBorderBr;
    pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.112f, 0.116f, 0.130f, 1.0f) : D2D1::ColorF(0.972f, 0.975f, 0.985f, 1.0f), &panelBg);
    pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.085f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.10f), &borderBr);
    pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.06f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.07f), &dividerBr);
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.32f, 0.60f, 0.98f, 1.0f), &accentBlue);
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.68f, 0.18f, 1.0f), &warnAmber);
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.94f, 0.40f, 0.40f, 1.0f), &errRed);
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.28f, 0.78f, 0.50f, 1.0f), &okGreen);
    pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.08f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.06f), &hoverBg);
    pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.048f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.045f), &rowHoverBg);
    pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.155f, 0.162f, 0.185f, 1.0f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), &menuBg);
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, dark ? 0.44f : 0.16f), &shadowBr);
    pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.22f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.20f), &btnBorderBr);

    float tlR = 0.0f, trR = 0.0f, brR = 0.0f, blR = 0.0f;
    if (m_dockPos == NotificationDockPos::LeftTop || m_dockPos == NotificationDockPos::LeftBottom) {
        tlR = config.ScaleF(14.0f);
        blR = roundBottomCorner ? config.ScaleF(8.0f) : 0.0f;
    } else if (m_dockPos == NotificationDockPos::BottomLeft || m_dockPos == NotificationDockPos::BottomRight) {
        blR = config.ScaleF(8.0f);
        brR = config.ScaleF(8.0f);
    } else {
        trR = config.ScaleF(14.0f);
        brR = roundBottomCorner ? config.ScaleF(8.0f) : 0.0f;
    }
    auto pClipGeo = CreateNotifRoundedRectGeometry(pRT, m_panelBounds, tlR, trR, brR, blR);
    if (pClipGeo) {
        pRT->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), pClipGeo.Get()), nullptr);
    } else {
        pRT->PushAxisAlignedClip(m_panelBounds, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    }

    // Flat crisp tool-window surface
    pRT->FillRectangle(m_panelBounds, panelBg.Get());
    if (m_dockPos == NotificationDockPos::LeftTop || m_dockPos == NotificationDockPos::LeftBottom) {
        pRT->DrawLine(D2D1::Point2F(x + width - 0.5f, y), D2D1::Point2F(x + width - 0.5f, y + height), borderBr.Get(), 1.0f);
    } else if (m_dockPos == NotificationDockPos::BottomLeft || m_dockPos == NotificationDockPos::BottomRight) {
        pRT->DrawLine(D2D1::Point2F(x, y + 0.5f), D2D1::Point2F(x + width, y + 0.5f), borderBr.Get(), 1.0f);
    } else {
        pRT->DrawLine(D2D1::Point2F(x + 0.5f, y), D2D1::Point2F(x + 0.5f, y + height), borderBr.Get(), 1.0f);
    }

    IDWriteTextFormat* headFmt = theme.fontSectionHeader ? theme.fontSectionHeader.Get() : theme.fontBody.Get();
    IDWriteTextFormat* titleFmt = theme.fontMenuItem ? theme.fontMenuItem.Get() : theme.fontBody.Get();
    IDWriteTextFormat* bodyFmt = theme.fontBody ? theme.fontBody.Get() : theme.fontMenuItem.Get();
    ID2D1Brush* fgPrimary = theme.brushTextPrimary ? theme.brushTextPrimary.Get() : theme.brushTextWhite.Get();
    ID2D1Brush* fgMuted = theme.brushTextSecondary ? theme.brushTextSecondary.Get() : fgPrimary;

    const float padX = config.ScaleF(14.0f);
    float curY = y + config.ScaleF(8.0f);

    // 1. Header: "Notifications" + [⋮] + [—]
    const float hdrH = config.ScaleF(26.0f);
    const float iconBtnSz = config.ScaleF(24.0f);
    m_rcCloseBtn = D2D1::RectF(x + width - padX - iconBtnSz, curY + 1.0f, x + width - padX, curY + 1.0f + iconBtnSz);
    m_rcMenuBtn = D2D1::RectF(m_rcCloseBtn.left - iconBtnSz - config.ScaleF(4.0f), curY + 1.0f,
                              m_rcCloseBtn.left - config.ScaleF(4.0f), curY + 1.0f + iconBtnSz);

    if (m_hoverCloseBtn && hoverBg) {
        pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcCloseBtn, 4.0f, 4.0f), hoverBg.Get());
    }
    if ((m_hoverMenuBtn || m_showHeaderMenu) && hoverBg) {
        pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcMenuBtn, 4.0f, 4.0f), hoverBg.Get());
    }

    pRT->DrawLine(D2D1::Point2F(m_rcCloseBtn.left + config.ScaleF(6.5f), (m_rcCloseBtn.top + m_rcCloseBtn.bottom) * 0.5f),
                  D2D1::Point2F(m_rcCloseBtn.right - config.ScaleF(6.5f), (m_rcCloseBtn.top + m_rcCloseBtn.bottom) * 0.5f),
                  fgMuted, 1.4f);
    for (int di = -1; di <= 1; ++di) {
        float dotX = (m_rcMenuBtn.left + m_rcMenuBtn.right) * 0.5f;
        float dotY = (m_rcMenuBtn.top + m_rcMenuBtn.bottom) * 0.5f + static_cast<float>(di) * config.ScaleF(4.0f);
        pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dotX, dotY), config.ScaleF(1.25f), config.ScaleF(1.25f)), fgMuted);
    }

    DrawAlignedText(pRT, L"Notifications", headFmt,
                    D2D1::RectF(x + padX, curY, m_rcMenuBtn.left - 6.0f, curY + hdrH),
                    fgPrimary, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_WORD_WRAPPING_NO_WRAP);
    curY += hdrH + config.ScaleF(8.0f);
    pRT->DrawLine(D2D1::Point2F(x, curY), D2D1::Point2F(x + width, curY), dividerBr.Get(), 1.0f);
    curY += config.ScaleF(10.0f);

    auto drawNotifIcon = [&](NotificationLevel lvl, float ix, float iy) {
        const float sz = config.ScaleF(15.0f);
        const float cx = ix + sz * 0.5f;
        const float cy = iy + sz * 0.5f;
        ID2D1Brush* col = accentBlue.Get();
        if (lvl == NotificationLevel::Warning) col = warnAmber.Get();
        else if (lvl == NotificationLevel::Error) col = errRed.Get();
        else if (lvl == NotificationLevel::Success) col = okGreen.Get();

        pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), sz * 0.5f, sz * 0.5f), col);
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> innerBr;
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.08f, 0.09f, 0.11f, 1.0f), &innerBr);
        ID2D1Brush* glyphBr = innerBr ? innerBr.Get() : fgPrimary;
        if (lvl == NotificationLevel::Warning) {
            pRT->DrawLine(D2D1::Point2F(cx, cy - config.ScaleF(3.6f)), D2D1::Point2F(cx, cy + config.ScaleF(1.0f)), glyphBr, 1.6f);
            pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy + config.ScaleF(3.2f)), config.ScaleF(1.0f), config.ScaleF(1.0f)), glyphBr);
        } else if (lvl == NotificationLevel::Error) {
            float d = config.ScaleF(3.0f);
            pRT->DrawLine(D2D1::Point2F(cx - d, cy - d), D2D1::Point2F(cx + d, cy + d), glyphBr, 1.5f);
            pRT->DrawLine(D2D1::Point2F(cx + d, cy - d), D2D1::Point2F(cx - d, cy + d), glyphBr, 1.5f);
        } else if (lvl == NotificationLevel::Success) {
            m_icons.DrawCheck(pRT, D2D1::RectF(ix + 3.0f, iy + 3.0f, ix + sz - 3.0f, iy + sz - 3.0f), glyphBr, 1.6f);
        } else {
            pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy - config.ScaleF(3.2f)), config.ScaleF(1.0f), config.ScaleF(1.0f)), glyphBr);
            pRT->DrawLine(D2D1::Point2F(cx, cy - config.ScaleF(0.8f)), D2D1::Point2F(cx, cy + config.ScaleF(3.6f)), glyphBr, 1.6f);
        }
    };

    auto layoutAndDrawActions = [&](NotificationItem& it, float startX, float startY, float maxRight, bool primaryButtonFirst, bool drawNow) -> float {
        if (it.actions.empty()) return 0.0f;
        const float btnH = config.ScaleF(24.0f);
        const float linkH = config.ScaleF(20.0f);
        const float rowH = primaryButtonFirst ? btnH : linkH;
        const float gapX = config.ScaleF(12.0f);
        const float gapY = config.ScaleF(4.0f);
        float ax = startX;
        float ay = startY;

        for (size_t ai = 0; ai < it.actions.size(); ++ai) {
            auto& act = it.actions[ai];
            bool isBtn = (primaryButtonFirst && ai == 0);
            float labelW = MeasureSingleLineWidth(theme.dwriteFactory.Get(), act.label, bodyFmt, config.ScaleF(6.8f));
            float aw = labelW + (isBtn ? config.ScaleF(18.0f) : config.ScaleF(4.0f));
            float ah = isBtn ? btnH : linkH;

            if (ax > startX && ax + aw > maxRight) {
                ax = startX;
                ay += rowH + gapY;
            }
            act.bounds = D2D1::RectF(ax, ay, (std::min)(maxRight, ax + aw), ay + ah);
            if (drawNow) {
                if (isBtn) {
                    if (act.isHovered && hoverBg) {
                        pRT->FillRoundedRectangle(D2D1::RoundedRect(act.bounds, 4.0f, 4.0f), hoverBg.Get());
                    }
                    pRT->DrawRoundedRectangle(D2D1::RoundedRect(act.bounds, 4.0f, 4.0f), btnBorderBr.Get(), 1.0f);
                    DrawAlignedText(pRT, act.label, bodyFmt, act.bounds, fgPrimary,
                                    DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_WORD_WRAPPING_NO_WRAP);
                } else {
                    DrawAlignedText(pRT, act.label, bodyFmt, act.bounds, act.isHovered ? fgPrimary : accentBlue.Get(),
                                    DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_WORD_WRAPPING_NO_WRAP);
                }
            }
            ax += aw + gapX;
        }
        return (ay + rowH) - startY;
    };

    // 1b. Running Section (active servers/services, no Dismiss)
    bool hasRunning = false;
    for (const auto& it : m_items) {
        if (it.isRunning) { hasRunning = true; break; }
    }
    if (hasRunning) {
        DrawAlignedText(pRT, L"Running", bodyFmt,
                        D2D1::RectF(x + padX, curY, x + width - padX, curY + config.ScaleF(18.0f)),
                        fgMuted, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_WORD_WRAPPING_NO_WRAP);
        curY += config.ScaleF(24.0f);

        for (auto& it : m_items) {
            if (!it.isRunning) continue;
            const float iconX = x + padX;
            const float textX = iconX + config.ScaleF(24.0f);
            const float textRight = x + width - padX;
            const float textW = (std::max)(40.0f, textRight - textX);

            float titleH = MeasureWrappedHeight(theme.dwriteFactory.Get(), it.title, titleFmt, textW, config.ScaleF(18.0f));
            float msgH = MeasureWrappedHeight(theme.dwriteFactory.Get(), it.message, bodyFmt, textW, config.ScaleF(16.0f));
            float actStartY = curY + titleH + config.ScaleF(4.0f) + msgH + config.ScaleF(8.0f);
            float actH = layoutAndDrawActions(it, textX, actStartY, textRight, true, false);
            float totalRowH = titleH + config.ScaleF(4.0f) + msgH + (actH > 0.0f ? config.ScaleF(8.0f) + actH : 0.0f);

            it.cardBounds = D2D1::RectF(x + padX - config.ScaleF(6.0f), curY - config.ScaleF(6.0f),
                                        textRight + config.ScaleF(6.0f), curY + totalRowH + config.ScaleF(6.0f));
            if (it.isHovered && rowHoverBg) {
                pRT->FillRoundedRectangle(D2D1::RoundedRect(it.cardBounds, 6.0f, 6.0f), rowHoverBg.Get());
            }

            drawNotifIcon(it.level, iconX, curY + config.ScaleF(2.0f));
            DrawAlignedText(pRT, it.title, titleFmt,
                            D2D1::RectF(textX, curY, textRight, curY + titleH),
                            fgPrimary, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, DWRITE_WORD_WRAPPING_WRAP);
            DrawAlignedText(pRT, it.message, bodyFmt,
                            D2D1::RectF(textX, curY + titleH + config.ScaleF(4.0f), textRight, curY + titleH + config.ScaleF(4.0f) + msgH),
                            fgMuted, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, DWRITE_WORD_WRAPPING_WRAP);
            layoutAndDrawActions(it, textX, actStartY, textRight, true, true);
            curY += totalRowH + config.ScaleF(16.0f);
        }
        pRT->DrawLine(D2D1::Point2F(x, curY), D2D1::Point2F(x + width, curY), dividerBr.Get(), 1.0f);
        curY += config.ScaleF(12.0f);
    }

    // 2. Suggestions Section
    bool hasSuggestions = false;
    for (const auto& it : m_items) {
        if (it.isSuggestion) { hasSuggestions = true; break; }
    }
    if (hasSuggestions) {
        DrawAlignedText(pRT, L"Suggestions", bodyFmt,
                        D2D1::RectF(x + padX, curY, x + width - padX, curY + config.ScaleF(18.0f)),
                        fgMuted, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_WORD_WRAPPING_NO_WRAP);
        curY += config.ScaleF(24.0f);

        for (auto& it : m_items) {
            if (!it.isSuggestion) continue;
            const float iconX = x + padX;
            const float textX = iconX + config.ScaleF(24.0f);
            const float textRight = x + width - padX;
            const float textW = (std::max)(40.0f, textRight - textX);

            float titleH = MeasureWrappedHeight(theme.dwriteFactory.Get(), it.title, titleFmt, textW, config.ScaleF(18.0f));
            float msgH = MeasureWrappedHeight(theme.dwriteFactory.Get(), it.message, bodyFmt, textW, config.ScaleF(16.0f));
            float actStartY = curY + titleH + config.ScaleF(4.0f) + msgH + config.ScaleF(8.0f);
            float actH = layoutAndDrawActions(it, textX, actStartY, textRight, true, false);
            float totalRowH = titleH + config.ScaleF(4.0f) + msgH + (actH > 0.0f ? config.ScaleF(8.0f) + actH : 0.0f);

            it.cardBounds = D2D1::RectF(x + padX - config.ScaleF(6.0f), curY - config.ScaleF(6.0f),
                                        textRight + config.ScaleF(6.0f), curY + totalRowH + config.ScaleF(6.0f));
            if (it.isHovered && rowHoverBg) {
                pRT->FillRoundedRectangle(D2D1::RoundedRect(it.cardBounds, 6.0f, 6.0f), rowHoverBg.Get());
            }

            drawNotifIcon(it.level, iconX, curY + config.ScaleF(2.0f));
            DrawAlignedText(pRT, it.title, titleFmt,
                            D2D1::RectF(textX, curY, textRight, curY + titleH),
                            fgPrimary, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, DWRITE_WORD_WRAPPING_WRAP);
            DrawAlignedText(pRT, it.message, bodyFmt,
                            D2D1::RectF(textX, curY + titleH + config.ScaleF(4.0f), textRight, curY + titleH + config.ScaleF(4.0f) + msgH),
                            fgMuted, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, DWRITE_WORD_WRAPPING_WRAP);
            layoutAndDrawActions(it, textX, actStartY, textRight, true, true);
            curY += totalRowH + config.ScaleF(16.0f);
        }
        pRT->DrawLine(D2D1::Point2F(x, curY), D2D1::Point2F(x + width, curY), dividerBr.Get(), 1.0f);
        curY += config.ScaleF(12.0f);
    }

    // 3. Timeline Header ("Timeline" + measured "Clear all" that never clips)
    {
        const float tlHdrH = config.ScaleF(20.0f);
        const float clrMeasuredW = MeasureSingleLineWidth(theme.dwriteFactory.Get(), L"Clear all", bodyFmt, config.ScaleF(7.2f));
        const float clrW = clrMeasuredW + config.ScaleF(12.0f);
        m_rcClearAll = D2D1::RectF(x + width - padX - clrW, curY, x + width - padX, curY + tlHdrH);
        DrawAlignedText(pRT, L"Timeline", bodyFmt, D2D1::RectF(x + padX, curY, m_rcClearAll.left, curY + tlHdrH),
                        fgMuted, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_WORD_WRAPPING_NO_WRAP);
        DrawAlignedText(pRT, L"Clear all", bodyFmt, m_rcClearAll, m_hoverClearAll ? fgPrimary : accentBlue.Get(),
                        DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_WORD_WRAPPING_NO_WRAP);
        curY += tlHdrH + config.ScaleF(10.0f);
    }

    // 4. Scrollable Timeline List (hover-highlighted rows)
    m_timelineBounds = D2D1::RectF(x, curY, x + width, y + height - config.ScaleF(6.0f));
    pRT->PushAxisAlignedClip(m_timelineBounds, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    float itemY = curY - m_scrollOffsetY;
    const float rowRight = x + width - padX - config.ScaleF(6.0f);
    bool hasTimeline = false;

    for (auto& it : m_items) {
        if (it.isSuggestion || it.isRunning) continue;
        hasTimeline = true;

        const float iconX = x + padX;
        const float textX = iconX + config.ScaleF(24.0f);
        const float tsW = config.ScaleF(64.0f);
        const float titleW = (std::max)(40.0f, rowRight - textX - tsW - config.ScaleF(6.0f));
        const float msgW = (std::max)(40.0f, rowRight - textX);

        float titleH = MeasureWrappedHeight(theme.dwriteFactory.Get(), it.title, titleFmt, titleW, config.ScaleF(18.0f));
        float msgH = MeasureWrappedHeight(theme.dwriteFactory.Get(), it.message, bodyFmt, msgW, config.ScaleF(16.0f));
        float actStartY = itemY + titleH + config.ScaleF(4.0f) + msgH + config.ScaleF(6.0f);
        float actH = layoutAndDrawActions(it, textX, actStartY, rowRight, false, false);
        float totalRowH = titleH + config.ScaleF(4.0f) + msgH + (actH > 0.0f ? config.ScaleF(6.0f) + actH : 0.0f);

        it.cardBounds = D2D1::RectF(x + config.ScaleF(6.0f), itemY - config.ScaleF(6.0f),
                                    rowRight + config.ScaleF(4.0f), itemY + totalRowH + config.ScaleF(6.0f));

        if (it.cardBounds.bottom >= m_timelineBounds.top && it.cardBounds.top <= m_timelineBounds.bottom) {
            if (it.isHovered && rowHoverBg) {
                pRT->FillRoundedRectangle(D2D1::RoundedRect(it.cardBounds, 6.0f, 6.0f), rowHoverBg.Get());
            }
            drawNotifIcon(it.level, iconX, itemY + config.ScaleF(2.0f));
            DrawAlignedText(pRT, it.title, titleFmt,
                            D2D1::RectF(textX, itemY, textX + titleW, itemY + titleH),
                            fgPrimary, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, DWRITE_WORD_WRAPPING_WRAP);
            std::wstring ts = FormatRelativeTimestamp(it.timestamp);
            DrawAlignedText(pRT, ts, bodyFmt,
                            D2D1::RectF(rowRight - tsW, itemY, rowRight, itemY + config.ScaleF(18.0f)),
                            fgMuted, DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, DWRITE_WORD_WRAPPING_NO_WRAP);
            DrawAlignedText(pRT, it.message, bodyFmt,
                            D2D1::RectF(textX, itemY + titleH + config.ScaleF(4.0f), rowRight, itemY + titleH + config.ScaleF(4.0f) + msgH),
                            fgMuted, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, DWRITE_WORD_WRAPPING_WRAP);
            layoutAndDrawActions(it, textX, actStartY, rowRight, false, true);
        }
        itemY += totalRowH + config.ScaleF(16.0f);
    }

    if (!hasTimeline) {
        DrawAlignedText(pRT, L"No notifications in timeline.", bodyFmt,
                        D2D1::RectF(x + padX, curY + config.ScaleF(8.0f), x + width - padX, curY + config.ScaleF(36.0f)),
                        fgMuted, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, DWRITE_WORD_WRAPPING_WRAP);
    }

    float totalH = (itemY + m_scrollOffsetY) - curY;
    float visH = (std::max)(10.0f, m_timelineBounds.bottom - m_timelineBounds.top);
    m_maxScrollOffsetY = (std::max)(0.0f, totalH - visH);
    if (m_scrollOffsetY > m_maxScrollOffsetY) m_scrollOffsetY = m_maxScrollOffsetY;

    if (m_maxScrollOffsetY > 0.0f) {
        float sbW = config.ScaleF(5.0f);
        float sbX = x + width - sbW - config.ScaleF(3.0f);
        float trackH = m_timelineBounds.bottom - m_timelineBounds.top;
        float thumbH = (std::max)(config.ScaleF(24.0f), trackH * (visH / totalH));
        float thumbY = m_timelineBounds.top + (m_scrollOffsetY / m_maxScrollOffsetY) * (trackH - thumbH);
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> sbBr;
        pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.28f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.24f), &sbBr);
        if (sbBr) pRT->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(sbX, thumbY, sbX + sbW, thumbY + thumbH), 2.5f, 2.5f), sbBr.Get());
    }

    pRT->PopAxisAlignedClip();
    if (pClipGeo) {
        pRT->PopLayer();
    } else {
        pRT->PopAxisAlignedClip();
    }
}

void NotificationsPanel::RenderOverlay(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config) {
    if (!pRT || !m_isOpen) return;
    if (!m_showHeaderMenu) {
        m_rcMenuPopup = {};
        m_rcSubmenuPopup = {};
        m_rcSubmenuRows.clear();
        return;
    }

    const bool dark = theme.IsDarkMode();
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> borderBr, dividerBr, hoverBg, menuBg, shadowBr;
    pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.09f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.10f), &borderBr);
    pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.06f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.07f), &dividerBr);
    pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.08f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.06f), &hoverBg);
    pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.155f, 0.162f, 0.185f, 1.0f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), &menuBg);
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, dark ? 0.44f : 0.16f), &shadowBr);

    IDWriteTextFormat* bodyFmt = theme.fontBody ? theme.fontBody.Get() : theme.fontMenuItem.Get();
    ID2D1Brush* fgPrimary = theme.brushTextPrimary ? theme.brushTextPrimary.Get() : theme.brushTextWhite.Get();
    ID2D1Brush* fgMuted = theme.brushTextSecondary ? theme.brushTextSecondary.Get() : fgPrimary;

    // 5. Header Options Popup Menu ('⋮') + Submenus (rendered unclipped at top-level overlay)
    if (m_showHeaderMenu) {
        const D2D1_SIZE_F rtSize = pRT->GetSize();
        const float margin = config.ScaleF(8.0f);
        const float mw = config.ScaleF(214.0f);
        const float rowH = config.ScaleF(28.0f);
        const float mh = rowH * 6.0f + config.ScaleF(14.0f);
        float mx = (std::max)(margin, m_rcMenuBtn.right - mw);
        if (mx + mw > rtSize.width - margin) {
            mx = (std::max)(margin, rtSize.width - mw - margin);
        }
        float my0 = m_rcMenuBtn.bottom + config.ScaleF(4.0f);
        if (m_dockPos == NotificationDockPos::BottomLeft || m_dockPos == NotificationDockPos::BottomRight ||
            my0 + mh > rtSize.height - margin) {
            float aboveY = m_rcMenuBtn.top - mh - config.ScaleF(4.0f);
            my0 = (aboveY >= margin) ? aboveY : (std::max)(margin, rtSize.height - mh - margin);
        }
        m_rcMenuPopup = D2D1::RectF(mx, my0, mx + mw, my0 + mh);

        if (shadowBr) {
            D2D1_RECT_F rcSh = D2D1::RectF(m_rcMenuPopup.left + 2.0f, m_rcMenuPopup.top + 4.0f,
                                            m_rcMenuPopup.right + 2.0f, m_rcMenuPopup.bottom + 6.0f);
            pRT->FillRoundedRectangle(D2D1::RoundedRect(rcSh, 6.0f, 6.0f), shadowBr.Get());
        }
        pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcMenuPopup, 6.0f, 6.0f), menuBg.Get());
        pRT->DrawRoundedRectangle(D2D1::RoundedRect(m_rcMenuPopup, 6.0f, 6.0f), borderBr.Get(), 1.0f);

        const wchar_t* labels[6] = {
            L"Clear All Notifications",
            L"Mark All as Read",
            L"View Mode",
            L"Move to",
            L"Resize",
            L"Remove from Sidebar"
        };
        const bool hasSub[6] = { false, false, true, true, true, false };
        float ry = m_rcMenuPopup.top + config.ScaleF(5.0f);
        for (int i = 0; i < 6; ++i) {
            if (i == 2 || i == 5) {
                pRT->DrawLine(D2D1::Point2F(m_rcMenuPopup.left + 6.0f, ry + 1.0f),
                              D2D1::Point2F(m_rcMenuPopup.right - 6.0f, ry + 1.0f), dividerBr.Get(), 1.0f);
                ry += config.ScaleF(4.0f);
            }
            m_rcMenuRows[i] = D2D1::RectF(m_rcMenuPopup.left + 5.0f, ry, m_rcMenuPopup.right - 5.0f, ry + rowH);
            if (m_hoveredMenuItem == i || m_activeSubmenu == i) {
                pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcMenuRows[i], 4.0f, 4.0f), hoverBg.Get());
            }
            D2D1_RECT_F rTxt = D2D1::RectF(m_rcMenuRows[i].left + config.ScaleF(10.0f), m_rcMenuRows[i].top,
                                           m_rcMenuRows[i].right - config.ScaleF(22.0f), m_rcMenuRows[i].bottom);
            DrawAlignedText(pRT, labels[i], bodyFmt, rTxt, fgPrimary,
                            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_WORD_WRAPPING_NO_WRAP);
            if (hasSub[i]) {
                D2D1_RECT_F rChev = D2D1::RectF(m_rcMenuRows[i].right - config.ScaleF(18.0f), m_rcMenuRows[i].top,
                                                m_rcMenuRows[i].right - config.ScaleF(6.0f), m_rcMenuRows[i].bottom);
                DrawAlignedText(pRT, L"\u203A", bodyFmt, rChev, fgMuted,
                                DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_WORD_WRAPPING_NO_WRAP);
            }
            ry += rowH;
        }

        // Submenu popup
        m_rcSubmenuRows.clear();
        m_rcSubmenuPopup = {};
        if (m_activeSubmenu == 2 || m_activeSubmenu == 3 || m_activeSubmenu == 4) {
            std::vector<std::wstring> subLabels;
            int activeCheckIdx = -1;
            if (m_activeSubmenu == 2) {
                subLabels = { L"Dock Pinned", L"Dock Unpinned", L"Undock", L"Float" };
                activeCheckIdx = static_cast<int>(m_viewMode);
            } else if (m_activeSubmenu == 3) {
                subLabels = { L"Left Top", L"Left Bottom", L"Bottom Left", L"Bottom Right", L"Right Bottom", L"Right Top" };
                activeCheckIdx = static_cast<int>(m_dockPos);
            } else {
                subLabels = { L"Wider (+60 px)", L"Narrower (-60 px)", L"Reset Size" };
            }
            const float smW = config.ScaleF(164.0f);
            const float smH = rowH * static_cast<float>(subLabels.size()) + config.ScaleF(10.0f);
            bool preferRight = (m_dockPos == NotificationDockPos::LeftTop || m_dockPos == NotificationDockPos::LeftBottom);
            float smX = preferRight ? (m_rcMenuPopup.right + config.ScaleF(2.0f)) : (m_rcMenuPopup.left - smW - config.ScaleF(2.0f));
            if (smX + smW > rtSize.width - margin) {
                smX = m_rcMenuPopup.left - smW - config.ScaleF(2.0f);
            }
            if (smX < margin) {
                float rightCandidate = m_rcMenuPopup.right + config.ScaleF(2.0f);
                smX = (rightCandidate + smW <= rtSize.width - margin) ? rightCandidate : (std::max)(margin, rtSize.width - smW - margin);
            }
            float smY = m_rcMenuRows[m_activeSubmenu].top - config.ScaleF(4.0f);
            if (smY + smH > rtSize.height - margin) {
                smY = (std::max)(margin, rtSize.height - smH - margin);
            }
            if (smY < margin) smY = margin;
            m_rcSubmenuPopup = D2D1::RectF(smX, smY, smX + smW, smY + smH);

            if (shadowBr) {
                pRT->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(smX + 2.0f, smY + 4.0f, smX + smW + 2.0f, smY + smH + 6.0f), 6.0f, 6.0f), shadowBr.Get());
            }
            pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcSubmenuPopup, 6.0f, 6.0f), menuBg.Get());
            pRT->DrawRoundedRectangle(D2D1::RoundedRect(m_rcSubmenuPopup, 6.0f, 6.0f), borderBr.Get(), 1.0f);

            float sy = smY + config.ScaleF(5.0f);
            for (size_t si = 0; si < subLabels.size(); ++si) {
                D2D1_RECT_F rcSubRow = D2D1::RectF(smX + 5.0f, sy, smX + smW - 5.0f, sy + rowH);
                m_rcSubmenuRows.push_back(rcSubRow);
                bool isCurrent = (static_cast<int>(si) == activeCheckIdx);
                if (!isCurrent && m_hoveredSubmenuItem == static_cast<int>(si) && hoverBg) {
                    pRT->FillRoundedRectangle(D2D1::RoundedRect(rcSubRow, 4.0f, 4.0f), hoverBg.Get());
                }
                if (isCurrent) {
                    DrawAlignedText(pRT, L"\u2713", bodyFmt,
                                    D2D1::RectF(rcSubRow.left + config.ScaleF(4.0f), rcSubRow.top, rcSubRow.left + config.ScaleF(22.0f), rcSubRow.bottom),
                                    fgMuted, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_WORD_WRAPPING_NO_WRAP);
                }
                D2D1_RECT_F rSTxt = D2D1::RectF(rcSubRow.left + config.ScaleF(24.0f), rcSubRow.top, rcSubRow.right - config.ScaleF(8.0f), rcSubRow.bottom);
                DrawAlignedText(pRT, subLabels[si], bodyFmt, rSTxt, isCurrent ? fgMuted : fgPrimary,
                                DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, DWRITE_WORD_WRAPPING_NO_WRAP);
                sy += rowH;
            }
        }
    } else {
        m_rcMenuPopup = {};
        m_rcSubmenuPopup = {};
        m_rcSubmenuRows.clear();
    }
}

bool NotificationsPanel::HitTest(POINT pt) const noexcept {
    auto inRect = [](POINT p, const D2D1_RECT_F& r) {
        return r.right > r.left && p.x >= r.left && p.x <= r.right && p.y >= r.top && p.y <= r.bottom;
    };
    if (m_showHeaderMenu) {
        if (inRect(pt, m_rcMenuPopup) || inRect(pt, m_rcSubmenuPopup)) return true;
    }
    return inRect(pt, m_panelBounds);
}

bool NotificationsPanel::HandleMouseMove(POINT pt) {
    auto inRect = [](POINT p, const D2D1_RECT_F& r) {
        return r.right > r.left && p.x >= r.left && p.x <= r.right && p.y >= r.top && p.y <= r.bottom;
    };
    bool changed = false;
    bool hClr = inRect(pt, m_rcClearAll);
    bool hCls = inRect(pt, m_rcCloseBtn);
    bool hMnu = inRect(pt, m_rcMenuBtn);
    if (hClr != m_hoverClearAll || hCls != m_hoverCloseBtn || hMnu != m_hoverMenuBtn) {
        m_hoverClearAll = hClr;
        m_hoverCloseBtn = hCls;
        m_hoverMenuBtn = hMnu;
        changed = true;
    }

    int oldMI = m_hoveredMenuItem;
    int oldSub = m_activeSubmenu;
    int oldSubI = m_hoveredSubmenuItem;
    m_hoveredMenuItem = -1;
    m_hoveredSubmenuItem = -1;

    if (m_showHeaderMenu) {
        for (int i = 0; i < 6; ++i) {
            if (inRect(pt, m_rcMenuRows[i])) {
                m_hoveredMenuItem = i;
                m_activeSubmenu = (i == 2 || i == 3 || i == 4) ? i : -1;
                break;
            }
        }
        if (inRect(pt, m_rcSubmenuPopup)) {
            for (size_t si = 0; si < m_rcSubmenuRows.size(); ++si) {
                if (inRect(pt, m_rcSubmenuRows[si])) {
                    m_hoveredSubmenuItem = static_cast<int>(si);
                    break;
                }
            }
        }
    }
    if (oldMI != m_hoveredMenuItem || oldSub != m_activeSubmenu || oldSubI != m_hoveredSubmenuItem) {
        changed = true;
    }

    for (auto& it : m_items) {
        bool hitCard = !m_showHeaderMenu && inRect(pt, it.cardBounds);
        if (hitCard != it.isHovered) {
            it.isHovered = hitCard;
            changed = true;
        }
        for (auto& act : it.actions) {
            bool ha = !m_showHeaderMenu && inRect(pt, act.bounds);
            if (ha != act.isHovered) {
                act.isHovered = ha;
                changed = true;
            }
        }
    }
    return changed;
}

bool NotificationsPanel::HandleLButtonDown(POINT pt) {
    auto inRect = [](POINT p, const D2D1_RECT_F& r) {
        return r.right > r.left && p.x >= r.left && p.x <= r.right && p.y >= r.top && p.y <= r.bottom;
    };
    if (m_showHeaderMenu) {
        if (m_activeSubmenu >= 2 && inRect(pt, m_rcSubmenuPopup)) {
            for (size_t si = 0; si < m_rcSubmenuRows.size(); ++si) {
                if (inRect(pt, m_rcSubmenuRows[si])) {
                    if (m_activeSubmenu == 2) {
                        m_viewMode = static_cast<NotificationViewMode>(si);
                        if (m_onViewModeChanged) m_onViewModeChanged(m_viewMode);
                    } else if (m_activeSubmenu == 3) {
                        m_dockPos = static_cast<NotificationDockPos>(si);
                        if (m_onMoveTo) m_onMoveTo(m_dockPos);
                    } else if (m_activeSubmenu == 4) {
                        int delta = (si == 0) ? 1 : (si == 1 ? -1 : 0);
                        if (m_onResize) m_onResize(delta);
                    }
                    m_showHeaderMenu = false;
                    m_activeSubmenu = -1;
                    return true;
                }
            }
        }
        if (inRect(pt, m_rcMenuRows[0])) {
            ClearTimeline();
            m_showHeaderMenu = false;
            return true;
        }
        if (inRect(pt, m_rcMenuRows[1])) {
            MarkAllRead();
            m_showHeaderMenu = false;
            return true;
        }
        if (inRect(pt, m_rcMenuRows[2]) || inRect(pt, m_rcMenuRows[3]) || inRect(pt, m_rcMenuRows[4])) {
            m_activeSubmenu = inRect(pt, m_rcMenuRows[2]) ? 2 : (inRect(pt, m_rcMenuRows[3]) ? 3 : 4);
            return true;
        }
        if (inRect(pt, m_rcMenuRows[5])) {
            m_showHeaderMenu = false;
            m_activeSubmenu = -1;
            m_bellVisible = false;
            if (m_onRemoveFromSidebar) m_onRemoveFromSidebar();
            return true;
        }
        m_showHeaderMenu = false;
        m_activeSubmenu = -1;
        return true;
    }

    if (inRect(pt, m_rcCloseBtn)) {
        if (m_onRequestClose) m_onRequestClose();
        return true;
    }
    if (inRect(pt, m_rcMenuBtn)) {
        m_showHeaderMenu = !m_showHeaderMenu;
        m_activeSubmenu = -1;
        return true;
    }
    if (inRect(pt, m_rcClearAll)) {
        ClearTimeline();
        return true;
    }

    for (const auto& it : m_items) {
        for (const auto& act : it.actions) {
            if (inRect(pt, act.bounds)) {
                uint64_t id = it.id;
                std::wstring aid = act.actionId;
                if (aid == L"dismiss") {
                    RemoveById(id);
                } else if (m_onAction) {
                    m_onAction(id, aid);
                }
                return true;
            }
        }
    }
    return HitTest(pt);
}

bool NotificationsPanel::HandleMouseWheel(POINT pt, short delta) {
    if (!HitTest(pt) || m_maxScrollOffsetY <= 0.0f) return false;
    float oldOff = m_scrollOffsetY;
    m_scrollOffsetY -= static_cast<float>(delta) * 0.45f;
    m_scrollOffsetY = (std::clamp)(m_scrollOffsetY, 0.0f, m_maxScrollOffsetY);
    return (m_scrollOffsetY != oldOff);
}

bool NotificationsPanel::IsPointOverInteractive(POINT pt) const noexcept {
    auto inRect = [](POINT p, const D2D1_RECT_F& r) {
        return r.right > r.left && p.x >= r.left && p.x <= r.right && p.y >= r.top && p.y <= r.bottom;
    };
    if (inRect(pt, m_rcClearAll) || inRect(pt, m_rcCloseBtn) || inRect(pt, m_rcMenuBtn)) return true;
    if (m_showHeaderMenu && (inRect(pt, m_rcMenuPopup) || inRect(pt, m_rcSubmenuPopup))) return true;
    for (const auto& it : m_items) {
        for (const auto& act : it.actions) {
            if (inRect(pt, act.bounds)) return true;
        }
    }
    return false;
}

} // namespace phide::ui
