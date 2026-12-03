/**
 * @file TitleHeader.cpp
 * @brief Implementation of the Dark IDE frameless header with Lucide vector caption buttons.
 */

#include "phide/ui/TitleHeader.hpp"
#include <cmath>

namespace phide::ui {

static bool PtInRectF(POINT pt, const D2D1_RECT_F& rc) {
    return (pt.x >= rc.left && pt.x < rc.right && pt.y >= rc.top && pt.y < rc.bottom);
}

TitleHeader::TitleHeader() {
    // Header icon buttons with custom tooltips (Sidebar, File, Edit, View, Debug, Code, Tools, Window, Help)
    m_menus.push_back({ HeaderMenuId::Sidebar, L"Toggle Sidebar (Ctrl+B)", {} });
    m_menus.push_back({ HeaderMenuId::File,    L"File",                    {} });
    m_menus.push_back({ HeaderMenuId::Edit,    L"Edit",                    {} });
    m_menus.push_back({ HeaderMenuId::View,    L"View",                    {} });
    m_menus.push_back({ HeaderMenuId::Debug,   L"Debug",                   {} });
    m_menus.push_back({ HeaderMenuId::Code,    L"Code",                    {} });
    m_menus.push_back({ HeaderMenuId::Tools,   L"Tools",                   {} });
    m_menus.push_back({ HeaderMenuId::Window,  L"Window",                  {} });
    m_menus.push_back({ HeaderMenuId::Help,    L"Help",                    {} });

    // Top-right execution widget buttons (Run, Debug, Terminal)
    m_execButtons.push_back({ HeaderExecId::Run,      L"Run (Ctrl+F5)",     {} });
    m_execButtons.push_back({ HeaderExecId::Debug,    L"Debug (F5)",        {} });
    m_execButtons.push_back({ HeaderExecId::Terminal, L"Terminal (Ctrl+`)", {} });
}

void TitleHeader::Render(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config,
                         float clientWidth, bool isZoomed) {
    if (!pRT) return;

    // Initialize vector icon stroke styles if not yet created
    ComPtr<ID2D1Factory> pFactory;
    pRT->GetFactory(&pFactory);
    if (pFactory) {
        m_icons.Initialize(pFactory.Get());
    }

    const float h = config.ScaleF(static_cast<float>(config.headerHeight));

    const float railW = config.ScaleF(static_cast<float>(config.railWidth));
    const float headerLeft = (config.sideBarOnRight && !config.zenMode) ? 0.0f : railW;

    // Ensure horizontal glass gradient brush is initialized/updated
    if (!m_pHeaderGradientBrush || std::abs(m_lastWidth - clientWidth) >= 1.0f ||
        m_lastThemeMode != theme.GetThemeMode() || m_lastSideBarOnRight != config.sideBarOnRight) {
        m_lastWidth = clientWidth;
        m_lastIsDark = theme.IsDarkMode();
        m_lastSideBarOnRight = config.sideBarOnRight;
        m_lastThemeMode = theme.GetThemeMode();
        m_pHeaderGradientBrush.Reset();

        ComPtr<ID2D1GradientStopCollection> pStopColl;
        D2D1_COLOR_F baseCol = theme.colors.headerBg;
        if (theme.IsDarkMode()) {
            D2D1_GRADIENT_STOP stops[4];
            stops[0] = { 0.00f, baseCol };
            stops[1] = { 0.35f, D2D1::ColorF(baseCol.r * 0.90f, baseCol.g * 0.90f, baseCol.b * 0.90f, 1.0f) };
            stops[2] = { 0.70f, D2D1::ColorF(baseCol.r * 0.65f, baseCol.g * 0.65f, baseCol.b * 0.65f, 1.0f) };
            stops[3] = { 1.00f, D2D1::ColorF(baseCol.r * 0.45f, baseCol.g * 0.45f, baseCol.b * 0.45f, 1.0f) };
            pRT->CreateGradientStopCollection(stops, 4, &pStopColl);
        } else {
            D2D1_GRADIENT_STOP stops[3];
            stops[0] = { 0.00f, baseCol };
            stops[1] = { 0.50f, D2D1::ColorF((std::min)(1.0f, baseCol.r * 1.05f), (std::min)(1.0f, baseCol.g * 1.05f), (std::min)(1.0f, baseCol.b * 1.05f), 1.0f) };
            stops[2] = { 1.00f, D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f) };
            pRT->CreateGradientStopCollection(stops, 3, &pStopColl);
        }

        if (pStopColl) {
            D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES props = D2D1::LinearGradientBrushProperties(
                D2D1::Point2F(headerLeft, 0.0f),
                D2D1::Point2F(clientWidth, 0.0f)
            );
            pRT->CreateLinearGradientBrush(props, pStopColl.Get(), &m_pHeaderGradientBrush);
        }
    }

    // 1. Header sits transparently on top of the unified window-spanning diagonal gradient

    // Top-left brand badge when Primary Sidebar is docked on the right
    if (config.sideBarOnRight && !config.zenMode && railW > 4.0f && h > 4.0f) {
        if (!m_pLogoBitmap) {
            D2D1_SIZE_U logoSizeU = D2D1::SizeU(kPhideLogoWidth, kPhideLogoHeight);
            D2D1_BITMAP_PROPERTIES bmpProps = D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)
            );
            pRT->CreateBitmap(logoSizeU, g_phideLogoBgra, kPhideLogoWidth * 4, bmpProps, &m_pLogoBitmap);
        }
        if (m_pLogoBitmap) {
            const float logoSz = (std::max)(8.0f, (std::min)(railW, h) - config.ScaleF(12.0f));
            const float lx = (railW - logoSz) * 0.5f;
            const float ly = (h - logoSz) * 0.5f;
            pRT->DrawBitmap(m_pLogoBitmap.Get(), D2D1::RectF(lx, ly, lx + logoSz, ly + logoSz));
        }
    }

    // Top subtle 1px glass specular reflection sheen
    pRT->DrawLine(
        D2D1::Point2F(0.0f, 0.5f),
        D2D1::Point2F(clientWidth, 0.5f),
        theme.brushBorderHover.Get(),
        0.8f
    );

    // 2. Render Header Icon Bar (Sidebar, File, Edit, View, Debug, Code, Tools, Window, Help)
    const float btnSize = config.ScaleF(28.0f);
    const float btnY    = (h - btnSize) / 2.0f;
    float curX          = railW + config.ScaleF(10.0f);
    const MenuItem* hoveredItemPtr = nullptr;

    for (auto& item : m_menus) {
        if (!config.showMenuBar && item.id != HeaderMenuId::Sidebar) {
            item.bounds = D2D1::RectF(-999.0f, -999.0f, -999.0f, -999.0f);
            continue;
        }
        item.bounds = D2D1::RectF(curX, btnY, curX + btnSize, btnY + btnSize);

        bool isHovered = (m_hoveredMenu == item.id);
        bool isActiveSidebar = (item.id == HeaderMenuId::Sidebar && config.isDrawerOpen);
        bool isActiveMenu = (m_activeMenu == item.id);

        if (isActiveSidebar || isActiveMenu) {
            D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(item.bounds, 4.0f, 4.0f);
            if (isHovered) {
                pRT->FillRoundedRectangle(rrc, theme.brushCaptionHover.Get());
            } else {
                pRT->FillRoundedRectangle(rrc, theme.brushItemActive.Get());
            }
            // Crisp border highlight indicating active state
            pRT->DrawRoundedRectangle(rrc, theme.brushBorderHover.Get(), 1.0f);
        } else if (isHovered) {
            D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(item.bounds, 4.0f, 4.0f);
            pRT->FillRoundedRectangle(rrc, theme.brushItemHover.Get());
        }

        if (isHovered && m_activeMenu == HeaderMenuId::None) {
            hoveredItemPtr = &item;
        }

        // In Dark Mode: bright silver (#D1D1DB) or white on hover.
        // In Light Mode: crisp deep black (#141414) as explicitly requested.
        ID2D1Brush* brush = theme.IsDarkMode()
            ? ((isActiveSidebar || isActiveMenu || isHovered) ? theme.brushTextWhite.Get() : (theme.brushHeaderIcon ? theme.brushHeaderIcon.Get() : theme.brushTextSecondary.Get()))
            : (theme.brushHeaderIcon ? theme.brushHeaderIcon.Get() : theme.brushTextPrimary.Get());

        switch (item.id) {
            case HeaderMenuId::Sidebar:
                m_icons.DrawSidebar(pRT, item.bounds, brush, 1.4f);
                break;
            case HeaderMenuId::File:
                m_icons.DrawFile(pRT, item.bounds, brush, 1.4f);
                break;
            case HeaderMenuId::Edit:
                m_icons.DrawEdit(pRT, item.bounds, brush, 1.4f);
                break;
            case HeaderMenuId::View:
                m_icons.DrawView(pRT, item.bounds, brush, 1.4f);
                break;
            case HeaderMenuId::Debug:
                m_icons.DrawDebug(pRT, item.bounds, brush, 1.4f);
                break;
            case HeaderMenuId::Code:
                m_icons.DrawCode(pRT, item.bounds, brush, 1.4f);
                break;
            case HeaderMenuId::Tools:
                m_icons.DrawTools(pRT, item.bounds, brush, 1.4f);
                break;
            case HeaderMenuId::Window:
                m_icons.DrawWindow(pRT, item.bounds, brush, 1.4f);
                break;
            case HeaderMenuId::Help:
                m_icons.DrawHelp(pRT, item.bounds, brush, 1.4f);
                break;
            default:
                break;
        }

        curX += btnSize + config.ScaleF(4.0f);
    }
    const float leftMenusEndX = curX;

    // Floating Tooltip for Hovered Header Button
    if (hoveredItemPtr) {
        const float tipH    = config.ScaleF(24.0f);
        const float tipPadX = config.ScaleF(10.0f);

        size_t textLen = wcslen(hoveredItemPtr->label);
        float textW    = config.ScaleF(static_cast<float>(textLen * 7.0f + 14.0f));
        float tipW     = textW + tipPadX * 2.0f;

        float tipX     = hoveredItemPtr->bounds.left + (btnSize - tipW) / 2.0f;
        float tipY     = hoveredItemPtr->bounds.bottom + config.ScaleF(6.0f);

        if (tipX < 10.0f) tipX = 10.0f;
        if (tipX + tipW > clientWidth - 10.0f) tipX = clientWidth - tipW - 10.0f;

        D2D1_RECT_F rcTip = D2D1::RectF(tipX, tipY, tipX + tipW, tipY + tipH);
        D2D1_ROUNDED_RECT rrcTip = D2D1::RoundedRect(rcTip, 4.0f, 4.0f);

        pRT->FillRoundedRectangle(rrcTip, theme.brushTooltipBg.Get());
        pRT->DrawRoundedRectangle(rrcTip, theme.brushTooltipBorder.Get(), 1.0f);

        IDWriteTextFormat* tipFmt = theme.fontTooltip ? theme.fontTooltip.Get() : theme.fontHint.Get();
        if (tipFmt) {
            DWRITE_TEXT_ALIGNMENT prevAlign = tipFmt->GetTextAlignment();
            DWRITE_PARAGRAPH_ALIGNMENT prevPAlign = tipFmt->GetParagraphAlignment();
            tipFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            tipFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            pRT->DrawText(
                hoveredItemPtr->label,
                static_cast<UINT32>(textLen),
                tipFmt,
                rcTip,
                theme.brushTooltipText ? theme.brushTooltipText.Get() : theme.brushTextPrimary.Get()
            );
            tipFmt->SetTextAlignment(prevAlign);
            tipFmt->SetParagraphAlignment(prevPAlign);
        }
    }

    // 3. Render Top-Right Execution Control Widget (Run ▶, Debug 🐞, Terminal >_)
    // When Live Server is running, Run is replaced by Stop (red square with rounded corners)
    // and a Restart button (circular arrow) is positioned before it.
    m_execButtons.clear();
    if (m_liveServerRunning) {
        m_execButtons.push_back({ HeaderExecId::Restart,  L"Restart (Ctrl+Shift+F5)", {} });
        m_execButtons.push_back({ HeaderExecId::Stop,     L"Stop (Shift+F5)",        {} });
        m_execButtons.push_back({ HeaderExecId::Debug,    L"Debug (F5)",             {} });
        m_execButtons.push_back({ HeaderExecId::Terminal, L"Terminal (Ctrl+`)",      {} });
    } else if (m_isRunErrorStopped) {
        m_execButtons.push_back({ HeaderExecId::Restart,  L"Restart (Force Retry)",  {} });
        m_execButtons.push_back({ HeaderExecId::Log,      L"Error Log - Click to view", {} });
        m_execButtons.push_back({ HeaderExecId::Debug,    L"Debug (F5)",             {} });
        m_execButtons.push_back({ HeaderExecId::Terminal, L"Terminal (Ctrl+`)",      {} });
    } else {
        m_execButtons.push_back({ HeaderExecId::Run,      L"Run (Ctrl+F5)",          {} });
        m_execButtons.push_back({ HeaderExecId::Debug,    L"Debug (F5)",             {} });
        m_execButtons.push_back({ HeaderExecId::Terminal, L"Terminal (Ctrl+`)",      {} });
    }

    const float btnW          = config.ScaleF(static_cast<float>(config.captionBtnWidth)); // 46px
    const float captionTotalW = 3.0f * btnW;
    const float execGap       = config.ScaleF(4.0f);
    const float execBtnW      = config.ScaleF(28.0f);
    const float execBtnH      = config.ScaleF(26.0f);
    const float execY         = (h - execBtnH) / 2.0f;
    const float execRight     = clientWidth - captionTotalW - config.ScaleF(138.0f);
    const size_t numExecBtns  = m_execButtons.size();
    const float execStartX    = execRight - (static_cast<float>(numExecBtns) * execBtnW + static_cast<float>(numExecBtns - 1) * execGap);

    // Grouped pill container backdrop for the execution controls:
    // In Dark Mode: subtle dark pill background.
    // In Light Mode: solid black container ("and the container of these button is not transparent but black on the light mode")
    D2D1_RECT_F rcExecContainer = D2D1::RectF(
        execStartX - config.ScaleF(4.0f),
        execY - config.ScaleF(2.0f),
        execRight + config.ScaleF(4.0f),
        execY + execBtnH + config.ScaleF(2.0f)
    );
    D2D1_ROUNDED_RECT rrcContainer = D2D1::RoundedRect(rcExecContainer, 5.0f, 5.0f);
    if (theme.IsDarkMode()) {
        pRT->FillRoundedRectangle(rrcContainer, theme.brushItemHover.Get());
        pRT->DrawRoundedRectangle(rrcContainer, theme.brushBorderSubtle.Get(), 0.8f);
    } else {
        // Light Mode: Clean subtle light pill container matching theme
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushExecBg;
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.92f, 0.93f, 0.95f, 1.0f), &brushExecBg);
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushExecBorder;
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.82f, 0.83f, 0.86f, 1.0f), &brushExecBorder);
        if (brushExecBg) {
            pRT->FillRoundedRectangle(rrcContainer, brushExecBg.Get());
        }
        if (brushExecBorder) {
            pRT->DrawRoundedRectangle(rrcContainer, brushExecBorder.Get(), 0.8f);
        }
    }

    // 3a2. Run Target Selector Dropdown directly to the left of Execution controls (fixed width, ellipsis trimming, transparent)
    std::wstring displayRunLabel = m_runTargetLabel;
    if (m_selectedRunTargetIdx == 0) {
        displayRunLabel = m_activeFileName.empty() ? L"No File" : m_activeFileName;
    }
    const float runCfgW = config.ScaleF(122.0f);
    const float runCfgGap = config.ScaleF(6.0f);
    m_rcRunTarget = D2D1::RectF(
        rcExecContainer.left - runCfgGap - runCfgW,
        rcExecContainer.top,
        rcExecContainer.left - runCfgGap,
        rcExecContainer.bottom
    );
    D2D1_ROUNDED_RECT rrcRunCfg = D2D1::RoundedRect(m_rcRunTarget, 5.0f, 5.0f);
    if (m_hoveredRunTarget) {
        pRT->FillRoundedRectangle(rrcRunCfg, theme.brushItemHover.Get());
    }
    {
        ID2D1Brush* pRunCfgBrush = theme.IsDarkMode() ? theme.brushTextWhite.Get() : theme.brushTextPrimary.Get();
        D2D1_RECT_F rcCfgIco = D2D1::RectF(m_rcRunTarget.left + config.ScaleF(6.0f), m_rcRunTarget.top + config.ScaleF(6.0f),
                                           m_rcRunTarget.left + config.ScaleF(22.0f), m_rcRunTarget.bottom - config.ScaleF(6.0f));
        if (m_selectedRunTargetIdx == 1) {
            m_icons.DrawServer(pRT, rcCfgIco, pRunCfgBrush, 1.3f);
        } else if (m_selectedRunTargetIdx == 2) {
            m_icons.DrawTaskRunner(pRT, rcCfgIco, pRunCfgBrush, 1.3f);
        } else if (!m_activeFileName.empty()) {
            auto setiInfo = theme.GetSetiIcon(m_activeFileName, false, false);
            if (auto* pIcoFont = theme.GetIconFont(setiInfo); pIcoFont && setiInfo.pBrush) {
                pRT->DrawText(&setiInfo.glyph, 1, pIcoFont, rcCfgIco, setiInfo.pBrush);
            } else {
                m_icons.DrawFileIcon(pRT, theme, rcCfgIco, LucideIcons::GetIconTypeForPath(m_activeFileName, false, false));
            }
        } else {
            m_icons.DrawFile(pRT, D2D1::RectF(rcCfgIco.left - config.ScaleF(4.5f), rcCfgIco.top - config.ScaleF(4.5f),
                                              rcCfgIco.right + config.ScaleF(4.5f), rcCfgIco.bottom + config.ScaleF(4.5f)),
                             pRunCfgBrush, 1.3f);
        }

        D2D1_RECT_F rcCfgTxt = D2D1::RectF(m_rcRunTarget.left + config.ScaleF(25.0f), m_rcRunTarget.top + config.ScaleF(2.0f),
                                           m_rcRunTarget.right - config.ScaleF(16.0f), m_rcRunTarget.bottom - config.ScaleF(2.0f));
        if (theme.fontMenuItem && pRunCfgBrush) {
            const float txtW = (std::max)(8.0f, rcCfgTxt.right - rcCfgTxt.left);
            const float txtH = (std::max)(8.0f, rcCfgTxt.bottom - rcCfgTxt.top);
            bool drewTrimmed = false;
            if (theme.dwriteFactory) {
                Microsoft::WRL::ComPtr<IDWriteTextLayout> pRunLay;
                if (SUCCEEDED(theme.dwriteFactory->CreateTextLayout(
                        displayRunLabel.c_str(), static_cast<UINT32>(displayRunLabel.length()),
                        theme.fontMenuItem.Get(), txtW, txtH, &pRunLay)) && pRunLay) {
                    pRunLay->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                    pRunLay->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                    Microsoft::WRL::ComPtr<IDWriteInlineObject> pEllipsis;
                    if (SUCCEEDED(theme.dwriteFactory->CreateEllipsisTrimmingSign(theme.fontMenuItem.Get(), &pEllipsis)) && pEllipsis) {
                        DWRITE_TRIMMING trim{ DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
                        pRunLay->SetTrimming(&trim, pEllipsis.Get());
                    }
                    pRT->DrawTextLayout(D2D1::Point2F(rcCfgTxt.left, rcCfgTxt.top), pRunLay.Get(), pRunCfgBrush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
                    drewTrimmed = true;
                }
            }
            if (!drewTrimmed) {
                pRT->DrawText(displayRunLabel.c_str(), static_cast<UINT32>(displayRunLabel.length()),
                              theme.fontMenuItem.Get(), rcCfgTxt, pRunCfgBrush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
        }
        // Down chevron
        const float chCx = m_rcRunTarget.right - config.ScaleF(9.5f);
        const float chCy = (m_rcRunTarget.top + m_rcRunTarget.bottom) * 0.5f;
        const float chSz = config.ScaleF(3.2f);
        pRT->DrawLine(D2D1::Point2F(chCx - chSz, chCy - chSz * 0.4f), D2D1::Point2F(chCx, chCy + chSz * 0.6f), pRunCfgBrush, 1.3f);
        pRT->DrawLine(D2D1::Point2F(chCx, chCy + chSz * 0.6f), D2D1::Point2F(chCx + chSz, chCy - chSz * 0.4f), pRunCfgBrush, 1.3f);
    }

    // 3b. Render Editor Zoom In / Zoom Out Control Widget ([-] 100% [+]) directly to left of Run Target pill (Image 3)
    const float zoomBtnW = config.ScaleF(22.0f);
    const float zoomTextW = config.ScaleF(44.0f);
    const float zoomTotalW = zoomBtnW * 2.0f + zoomTextW;
    const float zoomGap = config.ScaleF(10.0f);
    const float zoomRight = m_rcRunTarget.left - zoomGap;
    const float zoomLeft = zoomRight - zoomTotalW;
    const float zoomTop = execY - config.ScaleF(2.0f);
    const float zoomBottom = execY + execBtnH + config.ScaleF(2.0f);

    m_rcZoomContainer = D2D1::RectF(zoomLeft, zoomTop, zoomRight, zoomBottom);
    m_rcZoomOut = D2D1::RectF(zoomLeft, zoomTop, zoomLeft + zoomBtnW, zoomBottom);
    m_rcZoomReset = D2D1::RectF(zoomLeft + zoomBtnW, zoomTop, zoomRight - zoomBtnW, zoomBottom);
    m_rcZoomIn = D2D1::RectF(zoomRight - zoomBtnW, zoomTop, zoomRight, zoomBottom);

    // 3c. Runtimes / Extensions Button (2x2 square grid icon) placed at the top of the right-side chrome rail
    const float extBtnW = config.ScaleF(30.0f);
    const float extBtnH = extBtnW;
    const float extBtnX = clientWidth - btnW + (btnW - extBtnW) * 0.5f;
    const float extBtnY = h + config.ScaleF(8.0f);
    m_rcExtensions = D2D1::RectF(extBtnX, extBtnY, extBtnX + extBtnW, extBtnY + extBtnH);

    D2D1_ROUNDED_RECT rrcExtensions = D2D1::RoundedRect(m_rcExtensions, 5.0f, 5.0f);
    if (m_hoveredExtensions || m_activeExtensions) {
        ID2D1Brush* pExtBg = m_activeExtensions ? (theme.brushItemActive ? theme.brushItemActive.Get() : theme.brushItemHover.Get()) : theme.brushItemHover.Get();
        pRT->FillRoundedRectangle(rrcExtensions, pExtBg);
        pRT->DrawRoundedRectangle(rrcExtensions, theme.brushBorderSubtle.Get(), 0.8f);
    }
    ID2D1Brush* pExtBrush = theme.IsDarkMode() ? theme.brushTextWhite.Get() : theme.brushTextPrimary.Get();
    m_icons.DrawExtensionsGrid(pRT, m_rcExtensions, pExtBrush, 1.4f);

    // Floating Tooltip for Hovered Runtimes Button (opens to the left of the right rail)
    if (m_hoveredExtensions) {
        const float tipH    = config.ScaleF(24.0f);
        const float tipPadX = config.ScaleF(10.0f);
        const wchar_t* tipText = L"Runtimes (Ctrl+Shift+X)";
        size_t textLen = wcslen(tipText);
        float textW    = config.ScaleF(static_cast<float>(textLen * 6.5f + 14.0f));
        float tipW     = textW + tipPadX * 2.0f;

        float tipX     = m_rcExtensions.left - tipW - config.ScaleF(6.0f);
        float tipY     = m_rcExtensions.top + (extBtnH - tipH) * 0.5f;

        if (tipX < 10.0f) tipX = 10.0f;

        D2D1_RECT_F rcTip = D2D1::RectF(tipX, tipY, tipX + tipW, tipY + tipH);
        D2D1_ROUNDED_RECT rrcTip = D2D1::RoundedRect(rcTip, 4.0f, 4.0f);
        pRT->FillRoundedRectangle(rrcTip, theme.brushTooltipBg.Get());
        pRT->DrawRoundedRectangle(rrcTip, theme.brushTooltipBorder.Get(), 1.0f);
        pRT->DrawText(
            tipText,
            static_cast<UINT32>(textLen),
            theme.fontTooltip ? theme.fontTooltip.Get() : theme.fontHint.Get(),
            rcTip,
            theme.brushTooltipText ? theme.brushTooltipText.Get() : theme.brushTextPrimary.Get()
        );
    }

    // 3c-0. Notifications Bell Button on the right-side chrome rail (RightTop under Runtimes, or RightBottom/BottomRight at bottom)
    if (m_showNotificationsBell && (m_notificationsDockPos == 5 || m_notificationsDockPos == 4 || m_notificationsDockPos == 3)) {
        const float notifBtnY = (m_notificationsDockPos == 5)
            ? (extBtnY + extBtnH + config.ScaleF(6.0f))
            : (std::max)(extBtnY + extBtnH + config.ScaleF(6.0f),
                         (m_rightRailBottomY > 0.0f ? m_rightRailBottomY : config.ScaleF(600.0f)) - extBtnH - config.ScaleF(12.0f));
        m_rcNotifications = D2D1::RectF(extBtnX, notifBtnY, extBtnX + extBtnW, notifBtnY + extBtnH);
        D2D1_ROUNDED_RECT rrcNotif = D2D1::RoundedRect(m_rcNotifications, 5.0f, 5.0f);
        if (m_hoveredNotifications || m_activeNotifications) {
            ID2D1Brush* pNotifBg = m_activeNotifications ? (theme.brushItemActive ? theme.brushItemActive.Get() : theme.brushItemHover.Get()) : theme.brushItemHover.Get();
            pRT->FillRoundedRectangle(rrcNotif, pNotifBg);
            pRT->DrawRoundedRectangle(rrcNotif, theme.brushBorderSubtle.Get(), 0.8f);
        }
        D2D1_RECT_F rcBellIcon = D2D1::RectF(m_rcNotifications.left + config.ScaleF(6.0f), m_rcNotifications.top + config.ScaleF(6.0f),
                                             m_rcNotifications.right - config.ScaleF(6.0f), m_rcNotifications.bottom - config.ScaleF(6.0f));
        m_icons.DrawBell(pRT, rcBellIcon, pExtBrush, 1.4f);
        if (m_hasUnreadNotifications) {
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> dotBr;
            pRT->CreateSolidColorBrush(D2D1::ColorF(0.28f, 0.58f, 0.98f, 1.0f), &dotBr);
            if (dotBr) {
                pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(m_rcNotifications.right - config.ScaleF(6.0f), m_rcNotifications.top + config.ScaleF(6.5f)),
                                               config.ScaleF(2.6f), config.ScaleF(2.6f)), dotBr.Get());
            }
        }
        if (m_hoveredNotifications) {
            const float tipH    = config.ScaleF(24.0f);
            const float tipPadX = config.ScaleF(10.0f);
            const wchar_t* tipText = L"Notifications";
            size_t textLen = wcslen(tipText);
            float textW    = config.ScaleF(static_cast<float>(textLen * 6.5f + 10.0f));
            float tipW     = textW + tipPadX * 2.0f;
            float tipX     = m_rcNotifications.left - tipW - config.ScaleF(6.0f);
            float tipY     = m_rcNotifications.top + (extBtnH - tipH) * 0.5f;
            if (tipX < 10.0f) tipX = 10.0f;
            D2D1_RECT_F rcTip = D2D1::RectF(tipX, tipY, tipX + tipW, tipY + tipH);
            D2D1_ROUNDED_RECT rrcTip = D2D1::RoundedRect(rcTip, 4.0f, 4.0f);
            pRT->FillRoundedRectangle(rrcTip, theme.brushTooltipBg.Get());
            pRT->DrawRoundedRectangle(rrcTip, theme.brushTooltipBorder.Get(), 1.0f);
            pRT->DrawText(tipText, static_cast<UINT32>(textLen),
                          theme.fontTooltip ? theme.fontTooltip.Get() : theme.fontHint.Get(),
                          rcTip, theme.brushTooltipText ? theme.brushTooltipText.Get() : theme.brushTextPrimary.Get());
        }
    } else {
        m_rcNotifications = {};
    }

    // 3c-1. Web Server (nginx) & Database (phpMyAdmin) Action Buttons with State Morphing (Image 2)
    // Server button dimensions and morph text
    const float hdrActH = zoomBottom - zoomTop;
    const float hdrActY = zoomTop;
    float srvW = hdrActH;
    bool isSrvExpanded = false;
    std::wstring srvText;
    if (m_serverState == ServerState::Starting) {
        srvW = config.ScaleF(118.0f);
        isSrvExpanded = true;
        srvText = L"Starting nginx...";
    } else if (m_serverState == ServerState::Running) {
        srvW = m_hoveredServer ? config.ScaleF(154.0f) : config.ScaleF(112.0f);
        isSrvExpanded = true;
        srvText = m_hoveredServer ? L"nginx log" : L"nginx is up";
    } else if (m_serverState == ServerState::Failed) {
        srvW = m_hoveredServer ? config.ScaleF(150.0f) : config.ScaleF(108.0f);
        isSrvExpanded = true;
        srvText = m_hoveredServer ? L"View Log" : L"nginx failed";
    }

    // Database button dimensions and morph text
    float dbW = hdrActH;
    bool isDbExpanded = false;
    std::wstring dbText;
    if (m_databaseState == DatabaseState::Starting) {
        dbW = config.ScaleF(110.0f);
        isDbExpanded = true;
        dbText = L"Starting DB...";
    } else if (m_databaseState == DatabaseState::Retrying) {
        dbW = config.ScaleF(122.0f);
        isDbExpanded = true;
        dbText = L"Retrying... (" + std::to_wstring(m_databaseRetryCount) + L"/3)";
    } else if (m_databaseState == DatabaseState::Running) {
        dbW = m_hoveredDatabase ? config.ScaleF(182.0f) : config.ScaleF(138.0f);
        dbText = m_hoveredDatabase ? L"phpMyAdmin log" : L"phpMyAdmin is up";
        isDbExpanded = true;
    } else if (m_databaseState == DatabaseState::Failed) {
        dbW = m_hoveredDatabase ? config.ScaleF(150.0f) : config.ScaleF(108.0f);
        isDbExpanded = true;
        dbText = m_hoveredDatabase ? L"View Log" : L"db failed";
    }

    const float srvBtnX = zoomLeft - config.ScaleF(8.0f) - srvW;
    m_rcServer = D2D1::RectF(srvBtnX, hdrActY, srvBtnX + srvW, hdrActY + hdrActH);

    const float dbBtnX = srvBtnX - config.ScaleF(6.0f) - dbW;
    m_rcDatabase = D2D1::RectF(dbBtnX, hdrActY, dbBtnX + dbW, hdrActY + hdrActH);
    const float rightZoneLeftX = dbBtnX;

    // --- I1: Active CodeLens Test Filter Chip (centered in available header space) ---
    m_rcTestFilterChip = {};
    m_rcTestFilterClose = {};
    if (!m_testFilterLabel.empty()) {
        const float midLeft = leftMenusEndX + config.ScaleF(10.0f);
        const float midRight = rightZoneLeftX - config.ScaleF(10.0f);
        const float availMidW = midRight - midLeft;
        if (availMidW >= config.ScaleF(110.0f)) {
            std::wstring chipText = (m_testFilterRunning ? L"\u27F3 Running test: " : L"\u25B6 Test filter: ") + m_testFilterLabel;
            if (chipText.size() > 38) chipText = chipText.substr(0, 35) + L"\u2026";
            IDWriteTextFormat* pChipFmt = theme.fontCounterBadge ? theme.fontCounterBadge.Get()
                                        : (theme.fontHint ? theme.fontHint.Get() : theme.fontMenuItem.Get());
            float txtW = static_cast<float>(chipText.size()) * config.ScaleF(6.2f);
            if (theme.dwriteFactory && pChipFmt) {
                Microsoft::WRL::ComPtr<IDWriteTextLayout> pL;
                if (SUCCEEDED(theme.dwriteFactory->CreateTextLayout(
                        chipText.c_str(), static_cast<UINT32>(chipText.size()),
                        pChipFmt, availMidW - config.ScaleF(28.0f), hdrActH, &pL)) && pL) {
                    DWRITE_TEXT_METRICS tm{};
                    if (SUCCEEDED(pL->GetMetrics(&tm))) txtW = tm.widthIncludingTrailingWhitespace;
                }
            }
            const float closeW = config.ScaleF(18.0f);
            const float chipW = (std::min)(availMidW, txtW + config.ScaleF(18.0f) + closeW);
            const float chipX = midLeft + (availMidW - chipW) * 0.5f;
            m_rcTestFilterChip = D2D1::RectF(chipX, hdrActY, chipX + chipW, hdrActY + hdrActH);
            m_rcTestFilterClose = D2D1::RectF(chipX + chipW - closeW - config.ScaleF(2.0f), hdrActY + config.ScaleF(2.0f),
                                              chipX + chipW - config.ScaleF(2.0f), hdrActY + hdrActH - config.ScaleF(2.0f));
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> cBg, cBdr, cTxt, cCloseBg;
            pRT->CreateSolidColorBrush(D2D1::ColorF(0.14f, 0.48f, 0.84f, m_hoveredTestFilter == 1 ? 0.30f : 0.18f), &cBg);
            pRT->CreateSolidColorBrush(D2D1::ColorF(0.32f, 0.68f, 0.98f, 0.58f), &cBdr);
            pRT->CreateSolidColorBrush(theme.IsDarkMode() ? D2D1::ColorF(0.76f, 0.90f, 1.0f, 1.0f) : D2D1::ColorF(0.08f, 0.32f, 0.65f, 1.0f), &cTxt);
            if (m_hoveredTestFilter == 2) pRT->CreateSolidColorBrush(D2D1::ColorF(0.90f, 0.30f, 0.34f, 0.30f), &cCloseBg);
            D2D1_ROUNDED_RECT rrcChip = D2D1::RoundedRect(m_rcTestFilterChip, 5.0f, 5.0f);
            if (cBg) pRT->FillRoundedRectangle(rrcChip, cBg.Get());
            if (cBdr) pRT->DrawRoundedRectangle(rrcChip, cBdr.Get(), 1.0f);
            if (pChipFmt && cTxt) {
                D2D1_RECT_F rcChipLbl = D2D1::RectF(m_rcTestFilterChip.left + config.ScaleF(8.0f), hdrActY,
                                                    m_rcTestFilterClose.left - config.ScaleF(2.0f), hdrActY + hdrActH);
                pRT->DrawText(chipText.c_str(), static_cast<UINT32>(chipText.size()), pChipFmt, rcChipLbl, cTxt.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
                if (cCloseBg) pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcTestFilterClose, 3.0f, 3.0f), cCloseBg.Get());
                pRT->DrawText(L"\u00D7", 1, pChipFmt, m_rcTestFilterClose, cTxt.Get());
            }
        }
    }

    // --- Render Web Server Button (nginx) ---
    D2D1_ROUNDED_RECT rrcServer = D2D1::RoundedRect(m_rcServer, 5.0f, 5.0f);
    if (m_serverState == ServerState::Running) {
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bBg, bBdr;
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.12f, 0.50f, 0.25f, 0.22f), &bBg);
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.20f, 0.70f, 0.35f, 0.65f), &bBdr);
        if (bBg) pRT->FillRoundedRectangle(rrcServer, bBg.Get());
        if (bBdr) pRT->DrawRoundedRectangle(rrcServer, bBdr.Get(), 0.8f);
    } else if (m_serverState == ServerState::Failed) {
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bBg, bBdr;
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.85f, 0.20f, 0.20f, 0.25f), &bBg);
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.35f, 0.35f, 0.70f), &bBdr);
        if (bBg) pRT->FillRoundedRectangle(rrcServer, bBg.Get());
        if (bBdr) pRT->DrawRoundedRectangle(rrcServer, bBdr.Get(), 0.8f);
    } else if (m_serverState == ServerState::Starting) {
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bBg, bBdr;
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.20f, 0.45f, 0.85f, 0.25f), &bBg);
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.35f, 0.60f, 0.95f, 0.70f), &bBdr);
        if (bBg) pRT->FillRoundedRectangle(rrcServer, bBg.Get());
        if (bBdr) pRT->DrawRoundedRectangle(rrcServer, bBdr.Get(), 0.8f);
    } else if (m_hoveredServer || m_showServerDropdown) {
        pRT->FillRoundedRectangle(rrcServer, theme.brushItemHover.Get());
        pRT->DrawRoundedRectangle(rrcServer, theme.brushBorderSubtle.Get(), 0.8f);
    }

    D2D1_RECT_F rcSrvIcon = D2D1::RectF(srvBtnX, hdrActY, srvBtnX + hdrActH, hdrActY + hdrActH);
    ID2D1Brush* pSrvBrush = theme.IsDarkMode() ? theme.brushTextWhite.Get() : theme.brushTextPrimary.Get();
    if (m_serverState == ServerState::Running) {
        pSrvBrush = theme.brushRunGreen ? theme.brushRunGreen.Get() : theme.brushTextWhite.Get();
    } else if (m_serverState == ServerState::Failed) {
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bRed;
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.35f, 0.35f, 1.0f), &bRed);
        if (bRed) pSrvBrush = bRed.Get();
    }

    // Hover on running/failed changes icon to Log icon (per user request!)
    if ((m_serverState == ServerState::Running || m_serverState == ServerState::Failed) && m_hoveredServer) {
        m_icons.DrawLogIcon(pRT, rcSrvIcon, pSrvBrush, 1.4f);
    } else {
        m_icons.DrawServer(pRT, rcSrvIcon, pSrvBrush, 1.4f);
    }

    if (isSrvExpanded && !srvText.empty()) {
        float labelRight = srvBtnX + srvW - config.ScaleF(6.0f);
        if (m_hoveredServer && (m_serverState == ServerState::Running || m_serverState == ServerState::Failed)) {
            const float miniW = config.ScaleF(18.0f);
            const float miniH = config.ScaleF(18.0f);
            const float miniY = hdrActY + (hdrActH - miniH) * 0.5f;

            float srvSetX = m_rcServer.right - miniW - config.ScaleF(4.0f);
            m_rcSrvPillSettings = D2D1::RectF(srvSetX, miniY, srvSetX + miniW, miniY + miniH);

            float srvBroX = srvSetX - miniW - config.ScaleF(3.0f);
            m_rcSrvPillBrowser = D2D1::RectF(srvBroX, miniY, srvBroX + miniW, miniY + miniH);

            labelRight = srvBroX - config.ScaleF(3.0f);

            // Draw Browser action button (↗) inside Server pill
            if (m_hoveredSrvPillBrowser && theme.brushItemHover) {
                pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcSrvPillBrowser, 3.5f, 3.5f), theme.brushItemHover.Get());
            }
            m_icons.DrawExternalLink(pRT, m_rcSrvPillBrowser, pSrvBrush, 1.2f);

            // Draw Settings action button (⚙) inside Server pill
            if (m_hoveredSrvPillSettings && theme.brushItemHover) {
                pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcSrvPillSettings, 3.5f, 3.5f), theme.brushItemHover.Get());
            }
            m_icons.DrawSettings(pRT, m_rcSrvPillSettings, pSrvBrush, 1.2f);
        } else {
            m_rcSrvPillSettings = D2D1::RectF(0, 0, 0, 0);
            m_rcSrvPillBrowser = D2D1::RectF(0, 0, 0, 0);
        }

        D2D1_RECT_F rcSrvLabel = D2D1::RectF(srvBtnX + hdrActH - config.ScaleF(2.0f), hdrActY, labelRight, hdrActY + hdrActH);
        IDWriteTextFormat* pFmt = theme.fontCounterBadge ? theme.fontCounterBadge.Get() : (theme.fontHint ? theme.fontHint.Get() : theme.fontMenuItem.Get());
        pRT->DrawText(srvText.c_str(), static_cast<UINT32>(srvText.size()), pFmt, rcSrvLabel, pSrvBrush);
    } else if (m_serverLogOpened && (m_serverState == ServerState::Running || m_serverState == ServerState::Failed)) {
        float dotX = m_rcServer.right - config.ScaleF(4.0f);
        float dotY = m_rcServer.top + config.ScaleF(4.0f);
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bDot;
        D2D1_COLOR_F dotCol = (m_serverState == ServerState::Running) ? D2D1::ColorF(0.25f, 0.85f, 0.40f) : D2D1::ColorF(0.95f, 0.30f, 0.30f);
        pRT->CreateSolidColorBrush(dotCol, &bDot);
        if (bDot) pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dotX, dotY), 2.2f, 2.2f), bDot.Get());
    }

    // --- Render Database Button (phpMyAdmin) ---
    D2D1_ROUNDED_RECT rrcDatabase = D2D1::RoundedRect(m_rcDatabase, 5.0f, 5.0f);
    if (m_databaseState == DatabaseState::Running) {
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bBg, bBdr;
        // User requirement: "the database color is white the icon and name"
        // Translucent white glass pill with white border
        pRT->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.12f), &bBg);
        pRT->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.35f), &bBdr);
        if (bBg) pRT->FillRoundedRectangle(rrcDatabase, bBg.Get());
        if (bBdr) pRT->DrawRoundedRectangle(rrcDatabase, bBdr.Get(), 0.8f);
    } else if (m_databaseState == DatabaseState::Retrying) {
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bBg, bBdr;
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.85f, 0.60f, 0.15f, 0.25f), &bBg);
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.70f, 0.20f, 0.70f), &bBdr);
        if (bBg) pRT->FillRoundedRectangle(rrcDatabase, bBg.Get());
        if (bBdr) pRT->DrawRoundedRectangle(rrcDatabase, bBdr.Get(), 0.8f);
    } else if (m_databaseState == DatabaseState::Failed) {
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bBg, bBdr;
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.85f, 0.20f, 0.20f, 0.25f), &bBg);
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.35f, 0.35f, 0.70f), &bBdr);
        if (bBg) pRT->FillRoundedRectangle(rrcDatabase, bBg.Get());
        if (bBdr) pRT->DrawRoundedRectangle(rrcDatabase, bBdr.Get(), 0.8f);
    } else if (m_databaseState == DatabaseState::Starting) {
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bBg, bBdr;
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.20f, 0.45f, 0.85f, 0.25f), &bBg);
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.35f, 0.60f, 0.95f, 0.70f), &bBdr);
        if (bBg) pRT->FillRoundedRectangle(rrcDatabase, bBg.Get());
        if (bBdr) pRT->DrawRoundedRectangle(rrcDatabase, bBdr.Get(), 0.8f);
    } else if (m_hoveredDatabase || m_showDatabaseDropdown) {
        pRT->FillRoundedRectangle(rrcDatabase, theme.brushItemHover.Get());
        pRT->DrawRoundedRectangle(rrcDatabase, theme.brushBorderSubtle.Get(), 0.8f);
    }

    D2D1_RECT_F rcDbIcon = D2D1::RectF(dbBtnX, hdrActY, dbBtnX + hdrActH, hdrActY + hdrActH);
    ID2D1Brush* pDbBrush = theme.IsDarkMode() ? theme.brushTextWhite.Get() : theme.brushTextPrimary.Get();
    if (m_databaseState == DatabaseState::Running) {
        pDbBrush = theme.IsDarkMode() ? theme.brushTextWhite.Get() : theme.brushTextPrimary.Get();
    } else if (m_databaseState == DatabaseState::Retrying) {
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bAmber;
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.75f, 0.20f, 1.0f), &bAmber);
        if (bAmber) pDbBrush = bAmber.Get();
    } else if (m_databaseState == DatabaseState::Failed) {
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bRed;
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.35f, 0.35f, 1.0f), &bRed);
        if (bRed) pDbBrush = bRed.Get();
    }

    // Hover on running/failed changes icon to Log icon (per user request!)
    if ((m_databaseState == DatabaseState::Running || m_databaseState == DatabaseState::Failed) && m_hoveredDatabase) {
        m_icons.DrawLogIcon(pRT, rcDbIcon, pDbBrush, 1.4f);
    } else {
        m_icons.DrawDatabase(pRT, rcDbIcon, pDbBrush, 1.4f);
    }

    if (isDbExpanded && !dbText.empty()) {
        float dbLabelRight = dbBtnX + dbW - config.ScaleF(6.0f);
        if (m_hoveredDatabase && (m_databaseState == DatabaseState::Running || m_databaseState == DatabaseState::Failed)) {
            const float miniW = config.ScaleF(18.0f);
            const float miniH = config.ScaleF(18.0f);
            const float miniY = hdrActY + (hdrActH - miniH) * 0.5f;

            float dbSetX = m_rcDatabase.right - miniW - config.ScaleF(4.0f);
            m_rcDbPillSettings = D2D1::RectF(dbSetX, miniY, dbSetX + miniW, miniY + miniH);

            float dbBroX = dbSetX - miniW - config.ScaleF(3.0f);
            m_rcDbPillBrowser = D2D1::RectF(dbBroX, miniY, dbBroX + miniW, miniY + miniH);

            dbLabelRight = dbBroX - config.ScaleF(3.0f);

            // Draw Browser action button (↗) inside Database pill
            if (m_hoveredDbPillBrowser && theme.brushItemHover) {
                pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcDbPillBrowser, 3.5f, 3.5f), theme.brushItemHover.Get());
            }
            m_icons.DrawExternalLink(pRT, m_rcDbPillBrowser, pDbBrush, 1.2f);

            // Draw Settings action button (⚙) inside Database pill
            if (m_hoveredDbPillSettings && theme.brushItemHover) {
                pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcDbPillSettings, 3.5f, 3.5f), theme.brushItemHover.Get());
            }
            m_icons.DrawSettings(pRT, m_rcDbPillSettings, pDbBrush, 1.2f);
        } else {
            m_rcDbPillSettings = D2D1::RectF(0, 0, 0, 0);
            m_rcDbPillBrowser = D2D1::RectF(0, 0, 0, 0);
        }

        D2D1_RECT_F rcDbLabel = D2D1::RectF(dbBtnX + hdrActH - config.ScaleF(2.0f), hdrActY, dbLabelRight, hdrActY + hdrActH);
        IDWriteTextFormat* pFmt = theme.fontCounterBadge ? theme.fontCounterBadge.Get() : (theme.fontHint ? theme.fontHint.Get() : theme.fontMenuItem.Get());
        pRT->DrawText(dbText.c_str(), static_cast<UINT32>(dbText.size()), pFmt, rcDbLabel, pDbBrush);
    } else if (m_databaseLogOpened && (m_databaseState == DatabaseState::Running || m_databaseState == DatabaseState::Failed)) {
        float dotX = m_rcDatabase.right - config.ScaleF(4.0f);
        float dotY = m_rcDatabase.top + config.ScaleF(4.0f);
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bDot;
        D2D1_COLOR_F dotCol = (m_databaseState == DatabaseState::Running) ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f) : D2D1::ColorF(0.95f, 0.30f, 0.30f);
        pRT->CreateSolidColorBrush(dotCol, &bDot);
        if (bDot) pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dotX, dotY), 2.2f, 2.2f), bDot.Get());
    }

    // Tooltips for Web Server & Database buttons when not expanded
    if (m_hoveredServer && !isSrvExpanded) {
        const float tipH    = config.ScaleF(24.0f);
        const float tipPadX = config.ScaleF(10.0f);
        const wchar_t* tipText = L"Web Server (nginx)";
        size_t textLen = wcslen(tipText);
        float textW    = config.ScaleF(static_cast<float>(textLen * 6.5f + 14.0f));
        float tipW     = textW + tipPadX * 2.0f;
        float tipX     = m_rcServer.left + (srvW - tipW) / 2.0f;
        float tipY     = m_rcServer.bottom + config.ScaleF(6.0f);
        if (tipX < 10.0f) tipX = 10.0f;
        D2D1_RECT_F rcTip = D2D1::RectF(tipX, tipY, tipX + tipW, tipY + tipH);
        D2D1_ROUNDED_RECT rrcTip = D2D1::RoundedRect(rcTip, 4.0f, 4.0f);
        pRT->FillRoundedRectangle(rrcTip, theme.brushTooltipBg.Get());
        pRT->DrawRoundedRectangle(rrcTip, theme.brushTooltipBorder.Get(), 1.0f);
        pRT->DrawText(tipText, static_cast<UINT32>(textLen), theme.fontTooltip ? theme.fontTooltip.Get() : theme.fontHint.Get(), rcTip, theme.brushTooltipText ? theme.brushTooltipText.Get() : theme.brushTextPrimary.Get());
    }

    if (m_hoveredDatabase && !isDbExpanded) {
        const float tipH    = config.ScaleF(24.0f);
        const float tipPadX = config.ScaleF(10.0f);
        const wchar_t* tipText = L"Database (phpMyAdmin)";
        size_t textLen = wcslen(tipText);
        float textW    = config.ScaleF(static_cast<float>(textLen * 6.5f + 14.0f));
        float tipW     = textW + tipPadX * 2.0f;
        float tipX     = m_rcDatabase.left + (dbW - tipW) / 2.0f;
        float tipY     = m_rcDatabase.bottom + config.ScaleF(6.0f);
        if (tipX < 10.0f) tipX = 10.0f;
        D2D1_RECT_F rcTip = D2D1::RectF(tipX, tipY, tipX + tipW, tipY + tipH);
        D2D1_ROUNDED_RECT rrcTip = D2D1::RoundedRect(rcTip, 4.0f, 4.0f);
        pRT->FillRoundedRectangle(rrcTip, theme.brushTooltipBg.Get());
        pRT->DrawRoundedRectangle(rrcTip, theme.brushTooltipBorder.Get(), 1.0f);
        pRT->DrawText(tipText, static_cast<UINT32>(textLen), theme.fontTooltip ? theme.fontTooltip.Get() : theme.fontHint.Get(), rcTip, theme.brushTooltipText ? theme.brushTooltipText.Get() : theme.brushTextPrimary.Get());
    }

    D2D1_ROUNDED_RECT rrcZoom = D2D1::RoundedRect(m_rcZoomContainer, 5.0f, 5.0f);
    if (!m_zoomEnabled) {
        // Disabled appearance when no project is open
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushDisabledBg, brushDisabledBdr;
        pRT->CreateSolidColorBrush(D2D1::ColorF(theme.IsDarkMode() ? 0.15f : 0.90f, theme.IsDarkMode() ? 0.15f : 0.90f, theme.IsDarkMode() ? 0.15f : 0.90f, 0.25f), &brushDisabledBg);
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.5f, 0.5f, 0.5f, 0.20f), &brushDisabledBdr);
        if (brushDisabledBg) pRT->FillRoundedRectangle(rrcZoom, brushDisabledBg.Get());
        if (brushDisabledBdr) pRT->DrawRoundedRectangle(rrcZoom, brushDisabledBdr.Get(), 0.8f);
    } else if (theme.IsDarkMode()) {
        pRT->FillRoundedRectangle(rrcZoom, theme.brushItemHover.Get());
        pRT->DrawRoundedRectangle(rrcZoom, theme.brushBorderSubtle.Get(), 0.8f);
    } else {
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushZoomBg;
        pRT->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.50f), &brushZoomBg);
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushZoomBorder;
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.65f, 0.55f, 0.78f, 0.75f), &brushZoomBorder);
        if (brushZoomBg) {
            pRT->FillRoundedRectangle(rrcZoom, brushZoomBg.Get());
        }
        if (brushZoomBorder) {
            pRT->DrawRoundedRectangle(rrcZoom, brushZoomBorder.Get(), 0.8f);
        }
    }

    // Hover background highlights (only when enabled)
    if (m_zoomEnabled) {
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> lightZoomHoverBrush;
        if (!theme.IsDarkMode()) {
            pRT->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.85f), &lightZoomHoverBrush);
        }
        ID2D1Brush* pZoomHover = theme.IsDarkMode() 
            ? (theme.brushCaptionHover ? theme.brushCaptionHover.Get() : theme.brushItemHover.Get())
            : (lightZoomHoverBrush ? lightZoomHoverBrush.Get() : theme.brushItemHover.Get());

        if (m_hoveredZoom == 1) { // Zoom Out
            D2D1_ROUNDED_RECT rrcOut = D2D1::RoundedRect(m_rcZoomOut, 4.0f, 4.0f);
            pRT->FillRoundedRectangle(rrcOut, pZoomHover);
        } else if (m_hoveredZoom == 2) { // Zoom Reset
            D2D1_ROUNDED_RECT rrcReset = D2D1::RoundedRect(m_rcZoomReset, 4.0f, 4.0f);
            pRT->FillRoundedRectangle(rrcReset, pZoomHover);
        } else if (m_hoveredZoom == 3) { // Zoom In
            D2D1_ROUNDED_RECT rrcIn = D2D1::RoundedRect(m_rcZoomIn, 4.0f, 4.0f);
            pRT->FillRoundedRectangle(rrcIn, pZoomHover);
        }
    }

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushZoomDisabledGlyph;
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.6f, 0.6f, 0.6f, 0.35f), &brushZoomDisabledGlyph);
    ID2D1Brush* brushZoomGlyph = !m_zoomEnabled
        ? (brushZoomDisabledGlyph ? brushZoomDisabledGlyph.Get() : theme.brushTextMuted.Get())
        : (theme.IsDarkMode() ? theme.brushTextWhite.Get() : (theme.brushHeaderIcon ? theme.brushHeaderIcon.Get() : theme.brushTextPrimary.Get()));

    // Minus glyph [-]
    float cxOut = (m_rcZoomOut.left + m_rcZoomOut.right) / 2.0f;
    float cyOut = (m_rcZoomOut.top + m_rcZoomOut.bottom) / 2.0f;
    float hw = config.ScaleF(4.0f);
    pRT->DrawLine(D2D1::Point2F(cxOut - hw, cyOut), D2D1::Point2F(cxOut + hw, cyOut), brushZoomGlyph, 1.5f);

    // Zoom percentage text (e.g. 100% at base 15px default)
    int zoomPercent = static_cast<int>(std::round((config.fontSize / 15.0f) * 100.0f));
    std::wstring zoomStr = std::to_wstring(zoomPercent) + L"%";
    pRT->DrawText(
        zoomStr.c_str(),
        static_cast<UINT32>(zoomStr.length()),
        theme.fontButtonCenter ? theme.fontButtonCenter.Get() : theme.fontCode.Get(),
        m_rcZoomReset,
        brushZoomGlyph
    );

    // Plus glyph [+]
    float cxIn = (m_rcZoomIn.left + m_rcZoomIn.right) / 2.0f;
    float cyIn = (m_rcZoomIn.top + m_rcZoomIn.bottom) / 2.0f;
    pRT->DrawLine(D2D1::Point2F(cxIn - hw, cyIn), D2D1::Point2F(cxIn + hw, cyIn), brushZoomGlyph, 1.5f);
    pRT->DrawLine(D2D1::Point2F(cxIn, cyIn - hw), D2D1::Point2F(cxIn, cyIn + hw), brushZoomGlyph, 1.5f);

    // Floating Tooltip for Hovered Zoom Button (only when enabled)
    if (m_zoomEnabled && m_hoveredZoom != 0) {
        const wchar_t* tipText = L"";
        D2D1_RECT_F rcTarget = m_rcZoomContainer;
        if (m_hoveredZoom == 1) {
            tipText = L"Zoom Out (Ctrl+-)";
            rcTarget = m_rcZoomOut;
        } else if (m_hoveredZoom == 2) {
            tipText = L"Reset Zoom (Ctrl+0)";
            rcTarget = m_rcZoomReset;
        } else if (m_hoveredZoom == 3) {
            tipText = L"Zoom In (Ctrl+=)";
            rcTarget = m_rcZoomIn;
        }

        const float tipH    = config.ScaleF(24.0f);
        const float tipPadX = config.ScaleF(10.0f);
        size_t textLen = wcslen(tipText);
        float textW    = config.ScaleF(static_cast<float>(textLen * 6.5f + 14.0f));
        float tipW     = textW + tipPadX * 2.0f;

        float tipX     = rcTarget.left + ((rcTarget.right - rcTarget.left) - tipW) / 2.0f;
        float tipY     = m_rcZoomContainer.bottom + config.ScaleF(6.0f);

        if (tipX < 10.0f) tipX = 10.0f;
        if (tipX + tipW > clientWidth - 10.0f) tipX = clientWidth - tipW - 10.0f;

        D2D1_RECT_F rcTip = D2D1::RectF(tipX, tipY, tipX + tipW, tipY + tipH);
        D2D1_ROUNDED_RECT rrcTip = D2D1::RoundedRect(rcTip, 4.0f, 4.0f);

        pRT->FillRoundedRectangle(rrcTip, theme.brushTooltipBg.Get());
        pRT->DrawRoundedRectangle(rrcTip, theme.brushTooltipBorder.Get(), 1.0f);

        pRT->DrawText(
            tipText,
            static_cast<UINT32>(textLen),
            theme.fontTooltip ? theme.fontTooltip.Get() : theme.fontHint.Get(),
            rcTip,
            theme.brushTooltipText ? theme.brushTooltipText.Get() : theme.brushTextPrimary.Get()
        );
    }

    const ExecButton* hoveredExecPtr = nullptr;
    float curExecX = execStartX;

    for (auto& btn : m_execButtons) {
        btn.bounds = D2D1::RectF(curExecX, execY, curExecX + execBtnW, execY + execBtnH);
        bool isHovered = (m_hoveredExec == btn.id);
        if (isHovered) {
            hoveredExecPtr = &btn;
        }

        D2D1_ROUNDED_RECT rrcBtn = D2D1::RoundedRect(btn.bounds, 4.0f, 4.0f);

        switch (btn.id) {
            case HeaderExecId::Restart: {
                if (isHovered) {
                    pRT->FillRoundedRectangle(rrcBtn, theme.brushItemHover.Get());
                }
                // White in dark mode, black in light mode (Lucide rotate-cw vector icon)
                ID2D1Brush* restartBrush = theme.IsDarkMode()
                    ? (theme.brushTextWhite ? theme.brushTextWhite.Get() : theme.brushHeaderIcon.Get())
                    : (theme.brushTextPrimary ? theme.brushTextPrimary.Get() : theme.brushHeaderIcon.Get());
                m_icons.DrawRestart(pRT, btn.bounds, restartBrush, 1.4f);
                break;
            }
            case HeaderExecId::Stop: {
                // Red square with rounded corners (user requirement: "the run button should be change to red sqyare with rounded corder and the tooltip is stop")
                if (isHovered) {
                    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> stopHover;
                    pRT->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.25f, 0.25f, 0.25f), &stopHover);
                    if (stopHover) pRT->FillRoundedRectangle(rrcBtn, stopHover.Get());
                }
                float cx = (btn.bounds.left + btn.bounds.right) / 2.0f;
                float cy = (btn.bounds.top + btn.bounds.bottom) / 2.0f;
                float s = config.ScaleF(4.5f);
                D2D1_RECT_F rcSq = D2D1::RectF(cx - s, cy - s, cx + s, cy + s);
                D2D1_ROUNDED_RECT rrcSq = D2D1::RoundedRect(rcSq, 2.5f, 2.5f);
                Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> stopBrush;
                pRT->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.30f, 0.30f, 1.0f), &stopBrush);
                if (stopBrush) {
                    pRT->FillRoundedRectangle(rrcSq, stopBrush.Get());
                }
                break;
            }
            case HeaderExecId::Run: {
                if (!m_runEnabled) {
                    m_icons.DrawRun(pRT, btn.bounds, theme.brushTextMuted.Get(), 1.4f);
                    break;
                }
                if (isHovered) {
                    pRT->FillRoundedRectangle(rrcBtn, theme.brushRunGreenHover.Get());
                }
                // Vibrant green Run icon (▶)
                m_icons.DrawRun(pRT, btn.bounds, theme.brushRunGreen.Get(), 1.4f);
                break;
            }
            case HeaderExecId::Debug: {
                if (!m_debugEnabled) {
                    m_icons.DrawBug(pRT, btn.bounds, theme.brushTextMuted.Get(), 1.4f);
                    break;
                }
                if (isHovered) {
                    pRT->FillRoundedRectangle(rrcBtn, theme.brushRunGreenHover.Get());
                }
                // Vibrant green Debug icon (beetle 🐞)
                m_icons.DrawBug(pRT, btn.bounds, theme.brushRunGreen.Get(), 1.4f);
                break;
            }
            case HeaderExecId::Terminal: {
                if (isHovered) {
                    pRT->FillRoundedRectangle(rrcBtn, theme.brushItemHover.Get());
                }
                ID2D1Brush* termBrush = theme.IsDarkMode()
                    ? (theme.brushTextWhite ? theme.brushTextWhite.Get() : theme.brushHeaderIcon.Get())
                    : (theme.brushTextPrimary ? theme.brushTextPrimary.Get() : theme.brushHeaderIcon.Get());
                m_icons.DrawTerminal(pRT, btn.bounds, termBrush, 1.4f);
                break;
            }
            case HeaderExecId::Log: {
                if (isHovered) {
                    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> logHover;
                    pRT->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.40f, 0.20f, 0.25f), &logHover);
                    if (logHover) pRT->FillRoundedRectangle(rrcBtn, logHover.Get());
                }
                Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> logBrush;
                pRT->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.45f, 0.25f, 1.0f), &logBrush);
                m_icons.DrawLogIcon(pRT, btn.bounds, logBrush ? logBrush.Get() : theme.brushTextPrimary.Get(), 1.4f);
                break;
            }
            default:
                break;
        }

        curExecX += execBtnW + execGap;
    }

    // Floating Tooltip for Hovered Execution Button
    if (hoveredExecPtr) {
        const float tipH    = config.ScaleF(24.0f);
        const float tipPadX = config.ScaleF(10.0f);

        size_t textLen = wcslen(hoveredExecPtr->label);
        float textW    = config.ScaleF(static_cast<float>(textLen * 7.0f + 14.0f));
        float tipW     = textW + tipPadX * 2.0f;

        float tipX     = hoveredExecPtr->bounds.left + (execBtnW - tipW) / 2.0f;
        float tipY     = hoveredExecPtr->bounds.bottom + config.ScaleF(6.0f);

        if (tipX < 10.0f) tipX = 10.0f;
        if (tipX + tipW > clientWidth - 10.0f) tipX = clientWidth - tipW - 10.0f;

        D2D1_RECT_F rcTip = D2D1::RectF(tipX, tipY, tipX + tipW, tipY + tipH);
        D2D1_ROUNDED_RECT rrcTip = D2D1::RoundedRect(rcTip, 4.0f, 4.0f);

        pRT->FillRoundedRectangle(rrcTip, theme.brushTooltipBg.Get());
        pRT->DrawRoundedRectangle(rrcTip, theme.brushTooltipBorder.Get(), 1.0f);

        pRT->DrawText(
            hoveredExecPtr->label,
            static_cast<UINT32>(textLen),
            theme.fontTooltip ? theme.fontTooltip.Get() : theme.fontHint.Get(),
            rcTip,
            theme.brushTooltipText ? theme.brushTooltipText.Get() : theme.brushTextPrimary.Get()
        );
    }

    // 4. Render Split Editor Button and Quick Open Button (Image 5) in Top-Right
    // As requested: In Dark Mode icon is white; in Light Mode icon is black!
    const float splitW = config.ScaleF(26.0f);
    const float splitH = config.ScaleF(26.0f);
    const float splitX = rcExecContainer.right + config.ScaleF(12.0f);
    const float splitY = (h - splitH) / 2.0f;
    m_rcSplitEditor = D2D1::RectF(splitX, splitY, splitX + splitW, splitY + splitH);

    D2D1_ROUNDED_RECT rrcSplit = D2D1::RoundedRect(m_rcSplitEditor, 4.0f, 4.0f);
    if (m_splitEditorEnabled && m_hoveredSplitEditor) {
        pRT->FillRoundedRectangle(rrcSplit, theme.brushItemHover.Get());
        pRT->DrawRoundedRectangle(rrcSplit, theme.brushBorderSubtle.Get(), 0.8f);
    }

    ID2D1Brush* pSplitBrush = theme.IsDarkMode() ? theme.brushTextWhite.Get() : theme.brushTextPrimary.Get();
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushDisabled;
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.6f, 0.6f, 0.6f, 0.35f), &brushDisabled);

    ID2D1Brush* pSplitDrawBrush = m_splitEditorEnabled ? pSplitBrush : (brushDisabled ? brushDisabled.Get() : theme.brushTextMuted.Get());
    m_icons.DrawSplitEditor(pRT, m_rcSplitEditor, pSplitDrawBrush, 1.3f);

    // Magnifying Glass / Quick Open Button right beside Split Editor (Image 5)
    const float quickOpenX = splitX + splitW + config.ScaleF(6.0f);
    m_rcQuickOpen = D2D1::RectF(quickOpenX, splitY, quickOpenX + splitW, splitY + splitH);

    D2D1_ROUNDED_RECT rrcQuickOpen = D2D1::RoundedRect(m_rcQuickOpen, 4.0f, 4.0f);
    if (m_quickOpenEnabled && m_hoveredQuickOpen) {
        pRT->FillRoundedRectangle(rrcQuickOpen, theme.brushItemHover.Get());
        pRT->DrawRoundedRectangle(rrcQuickOpen, theme.brushBorderSubtle.Get(), 0.8f);
    }

    ID2D1Brush* pQuickOpenDrawBrush = m_quickOpenEnabled ? pSplitBrush : (brushDisabled ? brushDisabled.Get() : theme.brushTextMuted.Get());
    m_icons.DrawSearch(pRT, m_rcQuickOpen, pQuickOpenDrawBrush, 1.4f);

    // Settings Gear Button right beside Quick Open (moved from Activity Rail)
    const float settingsX = quickOpenX + splitW + config.ScaleF(6.0f);
    m_rcSettings = D2D1::RectF(settingsX, splitY, settingsX + splitW, splitY + splitH);
    D2D1_ROUNDED_RECT rrcSettings = D2D1::RoundedRect(m_rcSettings, 4.0f, 4.0f);
    if (m_hoveredSettings) {
        pRT->FillRoundedRectangle(rrcSettings, theme.brushItemHover.Get());
        pRT->DrawRoundedRectangle(rrcSettings, theme.brushBorderSubtle.Get(), 0.8f);
    }
    const float gearExpand = config.ScaleF(2.5f);
    D2D1_RECT_F rcGearDraw = D2D1::RectF(
        m_rcSettings.left - gearExpand, m_rcSettings.top - gearExpand,
        m_rcSettings.right + gearExpand, m_rcSettings.bottom + gearExpand);
    m_icons.DrawSettings(pRT, rcGearDraw, pSplitBrush, 1.4f);

    if (m_hoveredSettings) {
        const float tipH    = config.ScaleF(24.0f);
        const float tipPadX = config.ScaleF(10.0f);
        const wchar_t* tipText = L"Settings (Ctrl+,)";
        size_t textLen = wcslen(tipText);
        float textW    = config.ScaleF(static_cast<float>(textLen * 6.5f + 14.0f));
        float tipW     = textW + tipPadX * 2.0f;
        float tipX     = m_rcSettings.left + (splitW - tipW) / 2.0f;
        float tipY     = m_rcSettings.bottom + config.ScaleF(6.0f);
        if (tipX < 10.0f) tipX = 10.0f;
        if (tipX + tipW > clientWidth - 10.0f) tipX = clientWidth - tipW - 10.0f;
        D2D1_RECT_F rcTip = D2D1::RectF(tipX, tipY, tipX + tipW, tipY + tipH);
        D2D1_ROUNDED_RECT rrcTip = D2D1::RoundedRect(rcTip, 4.0f, 4.0f);
        pRT->FillRoundedRectangle(rrcTip, theme.brushTooltipBg.Get());
        pRT->DrawRoundedRectangle(rrcTip, theme.brushTooltipBorder.Get(), 1.0f);
        pRT->DrawText(tipText, static_cast<UINT32>(textLen),
            theme.fontTooltip ? theme.fontTooltip.Get() : theme.fontHint.Get(),
            rcTip, theme.brushTooltipText ? theme.brushTooltipText.Get() : theme.brushTextPrimary.Get());
    }

    // Floating Tooltip for Hovered Quick Open Button (only when enabled)
    if (m_quickOpenEnabled && m_hoveredQuickOpen) {
        const float tipH    = config.ScaleF(24.0f);
        const float tipPadX = config.ScaleF(10.0f);
        const wchar_t* tipText = L"Go to File... (Ctrl+K, Ctrl+P)";
        size_t textLen = wcslen(tipText);
        float textW    = config.ScaleF(static_cast<float>(textLen * 6.5f + 14.0f));
        float tipW     = textW + tipPadX * 2.0f;

        float tipX     = m_rcQuickOpen.left + (splitW - tipW) / 2.0f;
        float tipY     = m_rcQuickOpen.bottom + config.ScaleF(6.0f);

        if (tipX < 10.0f) tipX = 10.0f;
        if (tipX + tipW > clientWidth - 10.0f) tipX = clientWidth - tipW - 10.0f;

        D2D1_RECT_F rcTip = D2D1::RectF(tipX, tipY, tipX + tipW, tipY + tipH);
        D2D1_ROUNDED_RECT rrcTip = D2D1::RoundedRect(rcTip, 4.0f, 4.0f);

        pRT->FillRoundedRectangle(rrcTip, theme.brushTooltipBg.Get());
        pRT->DrawRoundedRectangle(rrcTip, theme.brushTooltipBorder.Get(), 1.0f);

        pRT->DrawText(
            tipText,
            static_cast<UINT32>(textLen),
            theme.fontTooltip ? theme.fontTooltip.Get() : theme.fontHint.Get(),
            rcTip,
            theme.brushTooltipText ? theme.brushTooltipText.Get() : theme.brushTextPrimary.Get()
        );
    }

    // Floating Tooltip for Hovered Split Editor Button (only when enabled)
    if (m_splitEditorEnabled && m_hoveredSplitEditor) {
        const float tipH    = config.ScaleF(24.0f);
        const float tipPadX = config.ScaleF(10.0f);
        const wchar_t* tipText = L"Split Editor Right (Ctrl+\\)";
        size_t textLen = wcslen(tipText);
        float textW    = config.ScaleF(static_cast<float>(textLen * 6.5f + 14.0f));
        float tipW     = textW + tipPadX * 2.0f;

        float tipX     = m_rcSplitEditor.left + (splitW - tipW) / 2.0f;
        float tipY     = m_rcSplitEditor.bottom + config.ScaleF(6.0f);

        if (tipX < 10.0f) tipX = 10.0f;
        if (tipX + tipW > clientWidth - 10.0f) tipX = clientWidth - tipW - 10.0f;

        D2D1_RECT_F rcTip = D2D1::RectF(tipX, tipY, tipX + tipW, tipY + tipH);
        D2D1_ROUNDED_RECT rrcTip = D2D1::RoundedRect(rcTip, 4.0f, 4.0f);

        pRT->FillRoundedRectangle(rrcTip, theme.brushTooltipBg.Get());
        pRT->DrawRoundedRectangle(rrcTip, theme.brushTooltipBorder.Get(), 1.0f);

        pRT->DrawText(
            tipText,
            static_cast<UINT32>(textLen),
            theme.fontTooltip ? theme.fontTooltip.Get() : theme.fontHint.Get(),
            rcTip,
            theme.brushTooltipText ? theme.brushTooltipText.Get() : theme.brushTextPrimary.Get()
        );
    }

    // 5. Render Vector Window Caption Controls (Minimize, Maximize, Close) in Top-Right
    float rightEdge = clientWidth;
    ID2D1Brush* defaultCaptionBrush = theme.brushHeaderIcon ? theme.brushHeaderIcon.Get() : theme.brushTextSecondary.Get();
    ID2D1Brush* captionHoverGlyphBrush = theme.IsDarkMode() ? theme.brushTextWhite.Get() : (theme.brushHeaderIcon ? theme.brushHeaderIcon.Get() : theme.brushTextPrimary.Get());

    // --- Close Button (✕) ---
    m_rcClose = D2D1::RectF(rightEdge - btnW, 0.0f, rightEdge, h);
    if (m_hoveredCaption == CaptionButtonType::Close) {
        // Red background when hovered as requested!
        pRT->FillRectangle(m_rcClose, theme.brushCloseHoverBg.Get());
        m_icons.DrawClose(pRT, m_rcClose, theme.brushTextWhite.Get(), 1.25f);
    } else {
        m_icons.DrawClose(pRT, m_rcClose, defaultCaptionBrush, 1.25f);
    }
    rightEdge -= btnW;

    // --- Maximize / Restore Button (□) ---
    m_rcMaximize = D2D1::RectF(rightEdge - btnW, 0.0f, rightEdge, h);
    if (m_hoveredCaption == CaptionButtonType::Maximize) {
        pRT->FillRectangle(m_rcMaximize, theme.brushCaptionHover.Get());
        m_icons.DrawMaximize(pRT, m_rcMaximize, captionHoverGlyphBrush, isZoomed, 1.25f);
    } else {
        m_icons.DrawMaximize(pRT, m_rcMaximize, defaultCaptionBrush, isZoomed, 1.25f);
    }
    rightEdge -= btnW;

    // --- Minimize Button (—) ---
    m_rcMinimize = D2D1::RectF(rightEdge - btnW, 0.0f, rightEdge, h);
    if (m_hoveredCaption == CaptionButtonType::Minimize) {
        pRT->FillRectangle(m_rcMinimize, theme.brushCaptionHover.Get());
        m_icons.DrawMinimize(pRT, m_rcMinimize, captionHoverGlyphBrush, 1.25f);
    } else {
        m_icons.DrawMinimize(pRT, m_rcMinimize, defaultCaptionBrush, 1.25f);
    }

    // --- Render Database & Server Checklist Dropdowns on Top (Image 2 & 3: matches sleek dark PopupMenu) ---
    if (m_showDatabaseDropdown) {
        const float dropW = config.ScaleF(240.0f);
        const float dropH = config.ScaleF(74.0f);
        const float dropX = (std::max)(10.0f, m_rcDatabase.right - dropW);
        const float dropY = m_rcDatabase.bottom + config.ScaleF(4.0f);
        m_rcDatabaseDropdown = D2D1::RectF(dropX, dropY, dropX + dropW, dropY + dropH);
        D2D1_ROUNDED_RECT rrcDrop = D2D1::RoundedRect(m_rcDatabaseDropdown, 6.0f, 6.0f);

        // Dropdown Panel Background with Rounded Corners (matching PopupMenu in Image 3)
        pRT->FillRoundedRectangle(rrcDrop, theme.brushMenuBg ? theme.brushMenuBg.Get() : theme.brushDrawerBg.Get());

        // 1px Subtle Menu Border (#454545 / theme.brushMenuBorder)
        pRT->DrawRoundedRectangle(rrcDrop, theme.brushMenuBorder ? theme.brushMenuBorder.Get() : theme.brushBorderSubtle.Get(), 1.0f);

        IDWriteTextFormat* pFmt = theme.fontMenuItem ? theme.fontMenuItem.Get() : theme.fontHint.Get();
        ID2D1Brush* pWhiteBrush = theme.IsDarkMode() ? theme.brushTextWhite.Get() : theme.brushTextPrimary.Get();
        ID2D1Brush* pAccent = theme.brushBrandAccent ? theme.brushBrandAccent.Get() : theme.brushTextPrimary.Get();
        float chkS = config.ScaleF(14.0f);
        float setS = config.ScaleF(26.0f);
        float setX = dropX + dropW - setS - config.ScaleF(6.0f);

        // Item 1: phpMyAdmin
        bool pmaChecked = m_serverDbConfig.phpMyAdminEnabled && !m_serverDbConfig.dontRunDatabase;
        bool isItem1Hovered = (m_hoveredDropdownItem == 0);

        if (isItem1Hovered && theme.brushMenuHover) {
            D2D1_RECT_F rcHover1 = D2D1::RectF(dropX + config.ScaleF(4.0f), dropY + config.ScaleF(4.0f), dropX + dropW - config.ScaleF(4.0f), dropY + config.ScaleF(34.0f));
            pRT->FillRoundedRectangle(D2D1::RoundedRect(rcHover1, 3.5f, 3.5f), theme.brushMenuHover.Get());
        }

        float chk1X = dropX + config.ScaleF(12.0f);
        float chk1Y = dropY + config.ScaleF(12.0f);
        D2D1_RECT_F rcChk1 = D2D1::RectF(chk1X, chk1Y, chk1X + chkS, chk1Y + chkS);
        D2D1_ROUNDED_RECT rrcChk1 = D2D1::RoundedRect(rcChk1, 3.0f, 3.0f);
        if (pmaChecked) {
            pRT->FillRoundedRectangle(rrcChk1, pAccent);
            pRT->DrawLine(D2D1::Point2F(chk1X + 3.0f, chk1Y + 7.0f), D2D1::Point2F(chk1X + 6.0f, chk1Y + 11.0f), pWhiteBrush, 1.6f);
            pRT->DrawLine(D2D1::Point2F(chk1X + 6.0f, chk1Y + 11.0f), D2D1::Point2F(chk1X + 11.5f, chk1Y + 3.5f), pWhiteBrush, 1.6f);
        } else {
            pRT->DrawRoundedRectangle(rrcChk1, theme.brushMenuBorder ? theme.brushMenuBorder.Get() : theme.brushBorderSubtle.Get(), 1.0f);
        }

        // Database icon in dropdown (pure white)
        float dbIcoX = chk1X + chkS + config.ScaleF(8.0f);
        float dbIcoY = dropY + config.ScaleF(11.0f);
        float dbIcoS = config.ScaleF(16.0f);
        D2D1_RECT_F rcMiniDb1 = D2D1::RectF(dbIcoX, dbIcoY, dbIcoX + dbIcoS, dbIcoY + dbIcoS);
        m_icons.DrawDatabase(pRT, rcMiniDb1, pWhiteBrush, 1.2f);

        // Database name: phpMyAdmin
        D2D1_RECT_F rcLbl1 = D2D1::RectF(dbIcoX + dbIcoS + config.ScaleF(6.0f), dropY + config.ScaleF(4.0f), dropX + dropW - config.ScaleF(32.0f), dropY + config.ScaleF(34.0f));
        pRT->DrawText(L"phpMyAdmin", 10, pFmt, rcLbl1, pWhiteBrush);

        // Settings gear button on the right edge of phpMyAdmin
        float setY1 = dropY + config.ScaleF(6.0f);
        m_rcDbSettingsBtn = D2D1::RectF(setX, setY1, setX + setS, setY1 + setS);
        if (m_hoveredDbSettings && theme.brushMenuHover) {
            pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcDbSettingsBtn, 4.0f, 4.0f), theme.brushMenuHover.Get());
        }
        D2D1_RECT_F rcIcoSet1 = D2D1::RectF(setX, setY1, setX + setS, setY1 + setS);
        m_icons.DrawSettings(pRT, rcIcoSet1, m_hoveredDbSettings ? pWhiteBrush : (theme.brushMenuText ? theme.brushMenuText.Get() : pWhiteBrush), 1.4f);

        // Separator 1
        float sep1Y = dropY + config.ScaleF(36.0f);
        pRT->DrawLine(D2D1::Point2F(dropX + config.ScaleF(10.0f), sep1Y), D2D1::Point2F(dropX + dropW - config.ScaleF(10.0f), sep1Y),
                      theme.brushMenuSeparator ? theme.brushMenuSeparator.Get() : theme.brushBorderSubtle.Get(), 1.0f);

        // Item 2: Don't run database
        bool noDbChecked = m_serverDbConfig.dontRunDatabase;
        bool isItem2Hovered = (m_hoveredDropdownItem == 1);

        if (isItem2Hovered && theme.brushMenuHover) {
            D2D1_RECT_F rcHover2 = D2D1::RectF(dropX + config.ScaleF(4.0f), dropY + config.ScaleF(38.0f), dropX + dropW - config.ScaleF(4.0f), dropY + config.ScaleF(68.0f));
            pRT->FillRoundedRectangle(D2D1::RoundedRect(rcHover2, 3.5f, 3.5f), theme.brushMenuHover.Get());
        }

        float chk2X = dropX + config.ScaleF(12.0f);
        float chk2Y = dropY + config.ScaleF(46.0f);
        D2D1_RECT_F rcChk2 = D2D1::RectF(chk2X, chk2Y, chk2X + chkS, chk2Y + chkS);
        D2D1_ROUNDED_RECT rrcChk2 = D2D1::RoundedRect(rcChk2, 3.0f, 3.0f);
        if (noDbChecked) {
            pRT->FillRoundedRectangle(rrcChk2, pAccent);
            pRT->DrawLine(D2D1::Point2F(chk2X + 3.0f, chk2Y + 7.0f), D2D1::Point2F(chk2X + 6.0f, chk2Y + 11.0f), pWhiteBrush, 1.6f);
            pRT->DrawLine(D2D1::Point2F(chk2X + 6.0f, chk2Y + 11.0f), D2D1::Point2F(chk2X + 11.5f, chk2Y + 3.5f), pWhiteBrush, 1.6f);
        } else {
            pRT->DrawRoundedRectangle(rrcChk2, theme.brushMenuBorder ? theme.brushMenuBorder.Get() : theme.brushBorderSubtle.Get(), 1.0f);
        }
        D2D1_RECT_F rcLbl2 = D2D1::RectF(chk2X + chkS + config.ScaleF(10.0f), dropY + config.ScaleF(38.0f), dropX + dropW - config.ScaleF(8.0f), dropY + config.ScaleF(68.0f));
        ID2D1Brush* lbl2Brush = isItem2Hovered ? pWhiteBrush : (theme.brushMenuText ? theme.brushMenuText.Get() : pWhiteBrush);
        pRT->DrawText(L"Don't run database", 18, pFmt, rcLbl2, lbl2Brush);
    }

    if (m_showServerDropdown) {
        const float dropW = config.ScaleF(220.0f);
        const float dropH = config.ScaleF(74.0f);
        const float dropX = (std::max)(10.0f, m_rcServer.right - dropW);
        const float dropY = m_rcServer.bottom + config.ScaleF(4.0f);
        m_rcServerDropdown = D2D1::RectF(dropX, dropY, dropX + dropW, dropY + dropH);
        D2D1_ROUNDED_RECT rrcDrop = D2D1::RoundedRect(m_rcServerDropdown, 6.0f, 6.0f);

        // Dropdown Panel Background with Rounded Corners (matching PopupMenu in Image 3)
        pRT->FillRoundedRectangle(rrcDrop, theme.brushMenuBg ? theme.brushMenuBg.Get() : theme.brushDrawerBg.Get());

        // 1px Subtle Menu Border (#454545 / theme.brushMenuBorder)
        pRT->DrawRoundedRectangle(rrcDrop, theme.brushMenuBorder ? theme.brushMenuBorder.Get() : theme.brushBorderSubtle.Get(), 1.0f);

        IDWriteTextFormat* pFmt = theme.fontMenuItem ? theme.fontMenuItem.Get() : theme.fontHint.Get();

        // Item 1: nginx
        bool nginxChecked = m_serverDbConfig.nginxEnabled && !m_serverDbConfig.dontRunServer;
        bool isItem1Hovered = (m_hoveredDropdownItem == 0);

        if (isItem1Hovered && theme.brushMenuHover) {
            D2D1_RECT_F rcHover1 = D2D1::RectF(dropX + config.ScaleF(4.0f), dropY + config.ScaleF(4.0f), dropX + dropW - config.ScaleF(4.0f), dropY + config.ScaleF(34.0f));
            pRT->FillRoundedRectangle(D2D1::RoundedRect(rcHover1, 3.5f, 3.5f), theme.brushMenuHover.Get());
        }

        float chk1X = dropX + config.ScaleF(12.0f);
        float chk1Y = dropY + config.ScaleF(12.0f);
        float chkS  = config.ScaleF(14.0f);
        D2D1_RECT_F rcChk1 = D2D1::RectF(chk1X, chk1Y, chk1X + chkS, chk1Y + chkS);
        D2D1_ROUNDED_RECT rrcChk1 = D2D1::RoundedRect(rcChk1, 3.0f, 3.0f);
        if (nginxChecked) {
            ID2D1Brush* pAccent = theme.brushBrandAccent ? theme.brushBrandAccent.Get() : theme.brushTextPrimary.Get();
            pRT->FillRoundedRectangle(rrcChk1, pAccent);
            ID2D1Brush* pWhite = theme.brushTextWhite ? theme.brushTextWhite.Get() : theme.brushTextPrimary.Get();
            pRT->DrawLine(D2D1::Point2F(chk1X + 3.0f, chk1Y + 7.0f), D2D1::Point2F(chk1X + 6.0f, chk1Y + 11.0f), pWhite, 1.6f);
            pRT->DrawLine(D2D1::Point2F(chk1X + 6.0f, chk1Y + 11.0f), D2D1::Point2F(chk1X + 11.5f, chk1Y + 3.5f), pWhite, 1.6f);
        } else {
            pRT->DrawRoundedRectangle(rrcChk1, theme.brushMenuBorder ? theme.brushMenuBorder.Get() : theme.brushBorderSubtle.Get(), 1.0f);
        }

        ID2D1Brush* pWhiteBrush = theme.IsDarkMode() ? theme.brushTextWhite.Get() : theme.brushTextPrimary.Get();

        // Server icon in dropdown (pure white)
        float srvIcoX = chk1X + chkS + config.ScaleF(8.0f);
        float srvIcoY = dropY + config.ScaleF(11.0f);
        float srvIcoS = config.ScaleF(16.0f);
        D2D1_RECT_F rcMiniSrv = D2D1::RectF(srvIcoX, srvIcoY, srvIcoX + srvIcoS, srvIcoY + srvIcoS);
        m_icons.DrawServer(pRT, rcMiniSrv, pWhiteBrush, 1.2f);

        // Server label: nginx in pure white
        D2D1_RECT_F rcLbl1 = D2D1::RectF(srvIcoX + srvIcoS + config.ScaleF(6.0f), dropY + config.ScaleF(4.0f), dropX + dropW - config.ScaleF(32.0f), dropY + config.ScaleF(34.0f));
        pRT->DrawText(L"nginx", 5, pFmt, rcLbl1, pWhiteBrush);

        // Settings gear button on the right edge of nginx
        float setS = config.ScaleF(26.0f);
        float setX = dropX + dropW - setS - config.ScaleF(6.0f);
        float setY = dropY + config.ScaleF(6.0f);
        m_rcServerSettingsBtn = D2D1::RectF(setX, setY, setX + setS, setY + setS);
        if (m_hoveredServerSettings && theme.brushMenuHover) {
            pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcServerSettingsBtn, 4.0f, 4.0f), theme.brushMenuHover.Get());
        }
        D2D1_RECT_F rcIcoSet = D2D1::RectF(setX, setY, setX + setS, setY + setS);
        m_icons.DrawSettings(pRT, rcIcoSet, m_hoveredServerSettings ? pWhiteBrush : (theme.brushMenuText ? theme.brushMenuText.Get() : pWhiteBrush), 1.4f);

        // Separator matching PopupMenu
        float sepY = dropY + config.ScaleF(37.0f);
        pRT->DrawLine(D2D1::Point2F(dropX + config.ScaleF(10.0f), sepY), D2D1::Point2F(dropX + dropW - config.ScaleF(10.0f), sepY),
                      theme.brushMenuSeparator ? theme.brushMenuSeparator.Get() : theme.brushBorderSubtle.Get(), 1.0f);

        // Item 2: Don't run server
        bool noSrvChecked = m_serverDbConfig.dontRunServer;
        bool isItem2Hovered = (m_hoveredDropdownItem == 1);

        if (isItem2Hovered && theme.brushMenuHover) {
            D2D1_RECT_F rcHover2 = D2D1::RectF(dropX + config.ScaleF(4.0f), dropY + config.ScaleF(40.0f), dropX + dropW - config.ScaleF(4.0f), dropY + config.ScaleF(70.0f));
            pRT->FillRoundedRectangle(D2D1::RoundedRect(rcHover2, 3.5f, 3.5f), theme.brushMenuHover.Get());
        }

        float chk2X = dropX + config.ScaleF(12.0f);
        float chk2Y = dropY + config.ScaleF(48.0f);
        D2D1_RECT_F rcChk2 = D2D1::RectF(chk2X, chk2Y, chk2X + chkS, chk2Y + chkS);
        D2D1_ROUNDED_RECT rrcChk2 = D2D1::RoundedRect(rcChk2, 3.0f, 3.0f);
        if (noSrvChecked) {
            ID2D1Brush* pAccent = theme.brushBrandAccent ? theme.brushBrandAccent.Get() : theme.brushTextPrimary.Get();
            pRT->FillRoundedRectangle(rrcChk2, pAccent);
            ID2D1Brush* pWhite = theme.brushTextWhite ? theme.brushTextWhite.Get() : theme.brushTextPrimary.Get();
            pRT->DrawLine(D2D1::Point2F(chk2X + 3.0f, chk2Y + 7.0f), D2D1::Point2F(chk2X + 6.0f, chk2Y + 11.0f), pWhite, 1.6f);
            pRT->DrawLine(D2D1::Point2F(chk2X + 6.0f, chk2Y + 11.0f), D2D1::Point2F(chk2X + 11.5f, chk2Y + 3.5f), pWhite, 1.6f);
        } else {
            pRT->DrawRoundedRectangle(rrcChk2, theme.brushMenuBorder ? theme.brushMenuBorder.Get() : theme.brushBorderSubtle.Get(), 1.0f);
        }
        D2D1_RECT_F rcLbl2 = D2D1::RectF(chk2X + chkS + config.ScaleF(10.0f), dropY + config.ScaleF(40.0f), dropX + dropW - config.ScaleF(8.0f), dropY + config.ScaleF(70.0f));
        ID2D1Brush* lbl2Brush = isItem2Hovered ? (theme.brushTextWhite ? theme.brushTextWhite.Get() : theme.brushTextPrimary.Get())
                                               : (theme.brushMenuText ? theme.brushMenuText.Get() : theme.brushTextPrimary.Get());
        pRT->DrawText(L"Don't run server", 16, pFmt, rcLbl2, lbl2Brush);
    }
}

HeaderMenuId TitleHeader::HitTestMenu(POINT pt) const {
    for (const auto& item : m_menus) {
        if (PtInRectF(pt, item.bounds)) {
            return item.id;
        }
    }
    return HeaderMenuId::None;
}

D2D1_RECT_F TitleHeader::GetMenuItemBounds(HeaderMenuId id) const {
    for (const auto& item : m_menus) {
        if (item.id == id) {
            return item.bounds;
        }
    }
    return D2D1::RectF(0.0f, 0.0f, 0.0f, 0.0f);
}

HeaderExecId TitleHeader::HitTestExecButton(POINT pt) const {
    for (const auto& item : m_execButtons) {
        if (PtInRectF(pt, item.bounds)) {
            return item.id;
        }
    }
    return HeaderExecId::None;
}

CaptionButtonType TitleHeader::HitTestCaptionButton(POINT pt) const {
    if (PtInRectF(pt, m_rcClose)) return CaptionButtonType::Close;
    if (PtInRectF(pt, m_rcMaximize)) return CaptionButtonType::Maximize;
    if (PtInRectF(pt, m_rcMinimize)) return CaptionButtonType::Minimize;
    return CaptionButtonType::None;
}

bool TitleHeader::HitTestSplitEditor(POINT pt) const noexcept {
    if (!m_splitEditorEnabled) return false;
    return (pt.x >= m_rcSplitEditor.left && pt.x <= m_rcSplitEditor.right &&
            pt.y >= m_rcSplitEditor.top && pt.y <= m_rcSplitEditor.bottom);
}

bool TitleHeader::SetHoveredSplitEditor(bool hovered) noexcept {
    if (!m_splitEditorEnabled) hovered = false;
    if (m_hoveredSplitEditor != hovered) {
        m_hoveredSplitEditor = hovered;
        return true;
    }
    return false;
}

bool TitleHeader::HitTestQuickOpen(POINT pt) const noexcept {
    if (!m_quickOpenEnabled) return false;
    return (pt.x >= m_rcQuickOpen.left && pt.x <= m_rcQuickOpen.right &&
            pt.y >= m_rcQuickOpen.top && pt.y <= m_rcQuickOpen.bottom);
}

bool TitleHeader::SetHoveredQuickOpen(bool hovered) noexcept {
    if (!m_quickOpenEnabled) hovered = false;
    if (m_hoveredQuickOpen != hovered) {
        m_hoveredQuickOpen = hovered;
        return true;
    }
    return false;
}

bool TitleHeader::HitTestSettings(POINT pt) const noexcept {
    return (pt.x >= m_rcSettings.left && pt.x <= m_rcSettings.right &&
            pt.y >= m_rcSettings.top && pt.y <= m_rcSettings.bottom);
}

bool TitleHeader::SetHoveredSettings(bool hovered) noexcept {
    if (m_hoveredSettings != hovered) {
        m_hoveredSettings = hovered;
        return true;
    }
    return false;
}

bool TitleHeader::HitTestRunTarget(POINT pt) const noexcept {
    return (pt.x >= m_rcRunTarget.left && pt.x <= m_rcRunTarget.right &&
            pt.y >= m_rcRunTarget.top && pt.y <= m_rcRunTarget.bottom);
}

bool TitleHeader::SetHoveredRunTarget(bool hovered) noexcept {
    if (m_hoveredRunTarget != hovered) {
        m_hoveredRunTarget = hovered;
        return true;
    }
    return false;
}

bool TitleHeader::HitTestExtensions(POINT pt) const noexcept {
    return (pt.x >= m_rcExtensions.left && pt.x <= m_rcExtensions.right &&
            pt.y >= m_rcExtensions.top && pt.y <= m_rcExtensions.bottom);
}

bool TitleHeader::SetHoveredExtensions(bool hovered) noexcept {
    if (m_hoveredExtensions != hovered) {
        m_hoveredExtensions = hovered;
        return true;
    }
    return false;
}

bool TitleHeader::HitTestNotifications(POINT pt) const noexcept {
    return (pt.x >= m_rcNotifications.left && pt.x <= m_rcNotifications.right &&
            pt.y >= m_rcNotifications.top && pt.y <= m_rcNotifications.bottom);
}

bool TitleHeader::SetHoveredNotifications(bool hovered) noexcept {
    if (m_hoveredNotifications != hovered) {
        m_hoveredNotifications = hovered;
        return true;
    }
    return false;
}

bool TitleHeader::HitTestZoomIn(POINT pt) const noexcept {
    if (!m_zoomEnabled) return false;
    return (pt.x >= m_rcZoomIn.left && pt.x <= m_rcZoomIn.right &&
            pt.y >= m_rcZoomIn.top && pt.y <= m_rcZoomIn.bottom);
}

bool TitleHeader::HitTestZoomOut(POINT pt) const noexcept {
    if (!m_zoomEnabled) return false;
    return (pt.x >= m_rcZoomOut.left && pt.x <= m_rcZoomOut.right &&
            pt.y >= m_rcZoomOut.top && pt.y <= m_rcZoomOut.bottom);
}

bool TitleHeader::HitTestZoomReset(POINT pt) const noexcept {
    if (!m_zoomEnabled) return false;
    return (pt.x >= m_rcZoomReset.left && pt.x <= m_rcZoomReset.right &&
            pt.y >= m_rcZoomReset.top && pt.y <= m_rcZoomReset.bottom);
}

bool TitleHeader::SetHoveredZoom(int hovered) noexcept {
    if (!m_zoomEnabled) hovered = 0;
    if (m_hoveredZoom != hovered) {
        m_hoveredZoom = hovered;
        return true;
    }
    return false;
}

bool TitleHeader::HitTestDbPillSettings(POINT pt) const noexcept {
    return (m_hoveredDatabase && (m_databaseState == DatabaseState::Running || m_databaseState == DatabaseState::Failed) &&
            pt.x >= m_rcDbPillSettings.left && pt.x <= m_rcDbPillSettings.right &&
            pt.y >= m_rcDbPillSettings.top && pt.y <= m_rcDbPillSettings.bottom);
}

bool TitleHeader::HitTestDbPillBrowser(POINT pt) const noexcept {
    return (m_hoveredDatabase && (m_databaseState == DatabaseState::Running || m_databaseState == DatabaseState::Failed) &&
            pt.x >= m_rcDbPillBrowser.left && pt.x <= m_rcDbPillBrowser.right &&
            pt.y >= m_rcDbPillBrowser.top && pt.y <= m_rcDbPillBrowser.bottom);
}

bool TitleHeader::HitTestSrvPillSettings(POINT pt) const noexcept {
    return (m_hoveredServer && (m_serverState == ServerState::Running || m_serverState == ServerState::Failed) &&
            pt.x >= m_rcSrvPillSettings.left && pt.x <= m_rcSrvPillSettings.right &&
            pt.y >= m_rcSrvPillSettings.top && pt.y <= m_rcSrvPillSettings.bottom);
}

bool TitleHeader::HitTestSrvPillBrowser(POINT pt) const noexcept {
    return (m_hoveredServer && (m_serverState == ServerState::Running || m_serverState == ServerState::Failed) &&
            pt.x >= m_rcSrvPillBrowser.left && pt.x <= m_rcSrvPillBrowser.right &&
            pt.y >= m_rcSrvPillBrowser.top && pt.y <= m_rcSrvPillBrowser.bottom);
}

bool TitleHeader::HitTestDatabase(POINT pt) const noexcept {
    return (pt.x >= m_rcDatabase.left && pt.x <= m_rcDatabase.right &&
            pt.y >= m_rcDatabase.top && pt.y <= m_rcDatabase.bottom);
}

bool TitleHeader::HitTestServer(POINT pt) const noexcept {
    return (pt.x >= m_rcServer.left && pt.x <= m_rcServer.right &&
            pt.y >= m_rcServer.top && pt.y <= m_rcServer.bottom);
}

bool TitleHeader::SetHoveredDatabase(bool hovered) noexcept {
    if (m_hoveredDatabase != hovered) {
        m_hoveredDatabase = hovered;
        return true;
    }
    return false;
}

bool TitleHeader::SetHoveredServer(bool hovered) noexcept {
    if (m_hoveredServer != hovered) {
        m_hoveredServer = hovered;
        return true;
    }
    return false;
}

void TitleHeader::ToggleDatabaseDropdown() noexcept {
    m_showDatabaseDropdown = !m_showDatabaseDropdown;
    if (m_showDatabaseDropdown) {
        m_showServerDropdown = false;
    }
}

void TitleHeader::ToggleServerDropdown() noexcept {
    m_showServerDropdown = !m_showServerDropdown;
    if (m_showServerDropdown) {
        m_showDatabaseDropdown = false;
    }
}

void TitleHeader::CloseServerDatabaseDropdowns() noexcept {
    m_showDatabaseDropdown = false;
    m_showServerDropdown = false;
}

bool TitleHeader::HitTestTestFilterChip(POINT pt) const noexcept {
    return !m_testFilterLabel.empty() && PtInRectF(pt, m_rcTestFilterChip);
}

bool TitleHeader::HitTestTestFilterClose(POINT pt) const noexcept {
    return !m_testFilterLabel.empty() && PtInRectF(pt, m_rcTestFilterClose);
}

bool TitleHeader::SetHoveredTestFilter(int mode) noexcept {
    if (m_hoveredTestFilter != mode) {
        m_hoveredTestFilter = mode;
        return true;
    }
    return false;
}

bool TitleHeader::HitTestDropdowns(POINT pt) const noexcept {
    if (m_showDatabaseDropdown && PtInRectF(pt, m_rcDatabaseDropdown)) return true;
    if (m_showServerDropdown && PtInRectF(pt, m_rcServerDropdown)) return true;
    return false;
}

bool TitleHeader::HitTestDbSettings(POINT pt) const noexcept {
    return m_showDatabaseDropdown && PtInRectF(pt, m_rcDbSettingsBtn);
}

bool TitleHeader::HitTestServerSettings(POINT pt) const noexcept {
    return m_showServerDropdown && PtInRectF(pt, m_rcServerSettingsBtn);
}

bool TitleHeader::HandleDropdownClick(POINT pt) noexcept {
    if (m_showDatabaseDropdown && PtInRectF(pt, m_rcDatabaseDropdown)) {
        float relY = pt.y - m_rcDatabaseDropdown.top;
        float totalH = m_rcDatabaseDropdown.bottom - m_rcDatabaseDropdown.top;
        float half = totalH * 0.5f;
        if (relY < half) {
            // Item 1: phpMyAdmin
            m_serverDbConfig.phpMyAdminEnabled = !m_serverDbConfig.phpMyAdminEnabled;
            if (m_serverDbConfig.phpMyAdminEnabled) {
                m_serverDbConfig.dontRunDatabase = false;
            }
        } else {
            // Item 2: Don't run database
            m_serverDbConfig.dontRunDatabase = !m_serverDbConfig.dontRunDatabase;
            if (m_serverDbConfig.dontRunDatabase) {
                m_serverDbConfig.phpMyAdminEnabled = false;
            }
        }
        return true;
    }
    if (m_showServerDropdown && PtInRectF(pt, m_rcServerDropdown)) {
        float midY = (m_rcServerDropdown.top + m_rcServerDropdown.bottom) * 0.5f;
        if (pt.y < midY) {
            // Item 1: nginx
            m_serverDbConfig.nginxEnabled = !m_serverDbConfig.nginxEnabled;
            if (m_serverDbConfig.nginxEnabled) m_serverDbConfig.dontRunServer = false;
        } else {
            // Item 2: Don't run server
            m_serverDbConfig.dontRunServer = !m_serverDbConfig.dontRunServer;
            if (m_serverDbConfig.dontRunServer) m_serverDbConfig.nginxEnabled = false;
        }
        return true;
    }
    return false;
}

LRESULT TitleHeader::HitTestNCHitTest(POINT pt, const app::AppConfig& config) {
    const float h = config.ScaleF(static_cast<float>(config.headerHeight));
    if (pt.y >= h) return HTCLIENT;

    // If mouse is over any interactive element (menus, exec buttons, split editor, quick open, zoom controls, caption buttons, server/db), return HTCLIENT
    if (HitTestMenu(pt) != HeaderMenuId::None) return HTCLIENT;
    if (HitTestExecButton(pt) != HeaderExecId::None) return HTCLIENT;
    if (PtInRectF(pt, m_rcSplitEditor)) return HTCLIENT;
    if (PtInRectF(pt, m_rcQuickOpen)) return HTCLIENT;
    if (PtInRectF(pt, m_rcSettings)) return HTCLIENT;
    if (PtInRectF(pt, m_rcRunTarget)) return HTCLIENT;
    if (HitTestExtensions(pt)) return HTCLIENT;
    if (HitTestNotifications(pt)) return HTCLIENT;
    if (HitTestDatabase(pt)) return HTCLIENT;
    if (HitTestServer(pt)) return HTCLIENT;
    if (HitTestTestFilterChip(pt)) return HTCLIENT;
    if (HitTestDropdowns(pt)) return HTCLIENT;
    if (PtInRectF(pt, m_rcZoomContainer)) return HTCLIENT;
    if (HitTestCaptionButton(pt) != CaptionButtonType::None) return HTCLIENT;

    // The remaining empty header area allows dragging the window
    return HTCAPTION;
}

bool TitleHeader::UpdateHoverState(HeaderMenuId hoveredMenu, CaptionButtonType hoveredCaption, HeaderExecId hoveredExec) {
    bool changed = false;
    if (m_hoveredMenu != hoveredMenu) {
        m_hoveredMenu = hoveredMenu;
        changed = true;
    }
    if (m_hoveredCaption != hoveredCaption) {
        m_hoveredCaption = hoveredCaption;
        changed = true;
    }
    if (m_hoveredExec != hoveredExec) {
        m_hoveredExec = hoveredExec;
        changed = true;
    }
    return changed;
}

} // namespace phide::ui
