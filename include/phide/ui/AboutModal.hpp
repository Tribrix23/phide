#pragma once

#include "phide/app/AppConfig.hpp"
#include "phide/ui/SplashScreen.hpp"
#include "phide/ui/Theme.hpp"

#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>
#include <windows.h>

namespace phide::ui {

enum class AboutModalAction {
    None = 0,
    Close,
    CopyInfo
};

class AboutModal {
public:
    void Open() noexcept {
        m_isOpen = true;
        m_hoveredZone = -1;
        m_copiedFeedback = false;
    }

    void Close() noexcept {
        m_isOpen = false;
        m_hoveredZone = -1;
    }

    [[nodiscard]] bool IsOpen() const noexcept { return m_isOpen; }

    [[nodiscard]] bool HitTestBounds(POINT pt) const noexcept {
        return m_isOpen && pt.x >= m_rcModal.left && pt.x <= m_rcModal.right &&
               pt.y >= m_rcModal.top && pt.y <= m_rcModal.bottom;
    }

    [[nodiscard]] bool HitTestHand(POINT pt) const noexcept {
        if (!m_isOpen) return false;
        auto inRc = [&](const D2D1_RECT_F& r) noexcept {
            return r.right > r.left && pt.x >= r.left && pt.x <= r.right && pt.y >= r.top && pt.y <= r.bottom;
        };
        return inRc(m_rcCopyBtn) || inRc(m_rcOkBtn);
    }

    void Render(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config,
                float clientW, float clientH) {
        if (!m_isOpen || !pRT) return;

        EnsureBannerBitmap(pRT);

        const float mw = (std::min)(clientW - config.ScaleF(40.0f), config.ScaleF(520.0f));
        const float mh = (std::min)(clientH - config.ScaleF(40.0f), config.ScaleF(385.0f));
        const float mx = std::floor((clientW - mw) * 0.5f);
        const float my = std::floor((clientH - mh) * 0.5f);
        m_rcModal = D2D1::RectF(mx, my, mx + mw, my + mh);

        const bool dark = theme.IsDarkMode();
        const float r = config.ScaleF(10.0f);

        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> dimBg, cardBg, borderBr, dividerBr, badgeBg, badgeBorder, btnHoverBg, btnBorderBr, accentBr, accentHoverBr, textPrim, textMut, whiteBr;
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.60f), &dimBg);
        pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.118f, 0.122f, 0.133f, 1.0f) : D2D1::ColorF(0.98f, 0.98f, 0.99f, 1.0f), &cardBg);
        pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.225f, 0.232f, 0.252f, 1.0f) : D2D1::ColorF(0.80f, 0.82f, 0.86f, 1.0f), &borderBr);
        pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.185f, 0.192f, 0.210f, 1.0f) : D2D1::ColorF(0.88f, 0.89f, 0.92f, 1.0f), &dividerBr);
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.62f, 0.16f, 0.52f, dark ? 0.24f : 0.12f), &badgeBg);
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.86f, 0.34f, 0.72f, 0.55f), &badgeBorder);
        pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.169f, 0.176f, 0.188f, 1.0f) : D2D1::ColorF(0.92f, 0.93f, 0.95f, 1.0f), &btnHoverBg);
        pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.295f, 0.308f, 0.335f, 1.0f) : D2D1::ColorF(0.74f, 0.77f, 0.82f, 1.0f), &btnBorderBr);
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.208f, 0.455f, 0.941f, 1.0f), &accentBr);
        pRT->CreateSolidColorBrush(D2D1::ColorF(0.260f, 0.505f, 0.960f, 1.0f), &accentHoverBr);
        pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.92f, 0.93f, 0.96f, 1.0f) : D2D1::ColorF(0.12f, 0.12f, 0.14f, 1.0f), &textPrim);
        pRT->CreateSolidColorBrush(dark ? D2D1::ColorF(0.58f, 0.60f, 0.66f, 1.0f) : D2D1::ColorF(0.42f, 0.44f, 0.50f, 1.0f), &textMut);
        pRT->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), &whiteBr);

        if (dimBg) pRT->FillRectangle(D2D1::RectF(0, 0, clientW, clientH), dimBg.Get());

        Microsoft::WRL::ComPtr<ID2D1Factory> pFactory;
        pRT->GetFactory(&pFactory);
        Microsoft::WRL::ComPtr<ID2D1RoundedRectangleGeometry> pClipGeo;
        if (pFactory) {
            pFactory->CreateRoundedRectangleGeometry(D2D1::RoundedRect(m_rcModal, r, r), &pClipGeo);
        }
        if (pClipGeo) {
            pRT->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), pClipGeo.Get()), nullptr);
        }

        if (cardBg) pRT->FillRectangle(m_rcModal, cardBg.Get());

        // 1. Bougainvillea Splash Banner (top 182px)
        const float bannerH = config.ScaleF(182.0f);
        D2D1_RECT_F rcBanner = D2D1::RectF(mx, my, mx + mw, my + bannerH);
        if (m_pBannerBitmap) {
            D2D1_SIZE_F bmpSz = m_pBannerBitmap->GetSize();
            float srcAspect = (bmpSz.height > 0.0f) ? (bmpSz.width / bmpSz.height) : 1.6f;
            float dstAspect = mw / bannerH;
            D2D1_RECT_F srcRc = D2D1::RectF(0.0f, 0.0f, bmpSz.width, bmpSz.height);
            if (srcAspect < dstAspect) {
                float cropH = bmpSz.width / dstAspect;
                float topY = (bmpSz.height - cropH) * 0.45f;
                srcRc = D2D1::RectF(0.0f, topY, bmpSz.width, topY + cropH);
            } else {
                float cropW = bmpSz.height * dstAspect;
                float leftX = (bmpSz.width - cropW) * 0.5f;
                srcRc = D2D1::RectF(leftX, 0.0f, leftX + cropW, bmpSz.height);
            }
            pRT->DrawBitmap(m_pBannerBitmap.Get(), rcBanner, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, srcRc);
        } else {
            Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> grad;
            Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> stops;
            D2D1_GRADIENT_STOP gs[2] = {
                { 0.0f, D2D1::ColorF(0.24f, 0.08f, 0.38f, 1.0f) },
                { 1.0f, D2D1::ColorF(0.56f, 0.14f, 0.42f, 1.0f) }
            };
            if (SUCCEEDED(pRT->CreateGradientStopCollection(gs, 2, &stops))) {
                pRT->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(mx, my), D2D1::Point2F(mx + mw, my + bannerH)), stops.Get(), &grad);
                if (grad) pRT->FillRectangle(rcBanner, grad.Get());
            }
        }

        // Smooth bottom fade from banner into card body
        {
            D2D1_COLOR_F cardCol = dark ? D2D1::ColorF(0.118f, 0.122f, 0.133f, 1.0f) : D2D1::ColorF(0.98f, 0.98f, 0.99f, 1.0f);
            D2D1_COLOR_F clearCol = cardCol;
            clearCol.a = 0.0f;
            Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> fadeStops;
            Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> fadeBrush;
            D2D1_GRADIENT_STOP fs[2] = { { 0.0f, clearCol }, { 1.0f, cardCol } };
            if (SUCCEEDED(pRT->CreateGradientStopCollection(fs, 2, &fadeStops))) {
                float fadeTop = my + bannerH - config.ScaleF(56.0f);
                pRT->CreateLinearGradientBrush(
                    D2D1::LinearGradientBrushProperties(D2D1::Point2F(mx, fadeTop), D2D1::Point2F(mx, my + bannerH)),
                    fadeStops.Get(), &fadeBrush);
                if (fadeBrush) pRT->FillRectangle(D2D1::RectF(mx, fadeTop, mx + mw, my + bannerH + 1.0f), fadeBrush.Get());
            }
        }

        // 2. Content Body
        IDWriteTextFormat* uiFmt  = theme.fontMenuItem ? theme.fontMenuItem.Get() : theme.fontBody.Get();
        IDWriteTextFormat* hdrFmt = theme.fontSectionHeader ? theme.fontSectionHeader.Get() : uiFmt;
        const float padX = config.ScaleF(24.0f);
        float curY = my + bannerH + config.ScaleF(8.0f);

        if (hdrFmt && textPrim) {
            DWRITE_PARAGRAPH_ALIGNMENT prevPA = hdrFmt->GetParagraphAlignment();
            hdrFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            pRT->DrawText(L"Phide — Web Development IDE", 27, hdrFmt,
                          D2D1::RectF(mx + padX, curY, mx + mw - padX - config.ScaleF(148.0f), curY + config.ScaleF(24.0f)),
                          textPrim.Get());
            hdrFmt->SetParagraphAlignment(prevPA);
        }

        // Bougainvillea version pill
        D2D1_RECT_F rcPill = D2D1::RectF(mx + mw - padX - config.ScaleF(140.0f), curY + config.ScaleF(1.0f),
                                         mx + mw - padX, curY + config.ScaleF(23.0f));
        if (badgeBg) pRT->FillRoundedRectangle(D2D1::RoundedRect(rcPill, config.ScaleF(11.0f), config.ScaleF(11.0f)), badgeBg.Get());
        if (badgeBorder) pRT->DrawRoundedRectangle(D2D1::RoundedRect(rcPill, config.ScaleF(11.0f), config.ScaleF(11.0f)), badgeBorder.Get(), 1.0f);
        if (uiFmt && textPrim) {
            DWRITE_TEXT_ALIGNMENT prevA = uiFmt->GetTextAlignment();
            DWRITE_PARAGRAPH_ALIGNMENT prevPA = uiFmt->GetParagraphAlignment();
            uiFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            uiFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            pRT->DrawText(L"2026 Bougainvillea", 18, uiFmt, rcPill, textPrim.Get());
            uiFmt->SetTextAlignment(prevA);
            uiFmt->SetParagraphAlignment(prevPA);
        }

        curY += config.ScaleF(32.0f);
        if (uiFmt && textMut) {
            DWRITE_WORD_WRAPPING prevWrap = uiFmt->GetWordWrapping();
            uiFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
            pRT->DrawText(L"Fast, lightweight, native C++20 Direct2D desktop IDE for Web & PHP development.",
                          79, uiFmt,
                          D2D1::RectF(mx + padX, curY, mx + mw - padX, curY + config.ScaleF(40.0f)),
                          textMut.Get());
            uiFmt->SetWordWrapping(prevWrap);
        }

        curY += config.ScaleF(44.0f);
        if (dividerBr) {
            pRT->DrawLine(D2D1::Point2F(mx + padX, curY), D2D1::Point2F(mx + mw - padX, curY), dividerBr.Get(), 1.0f);
        }
        curY += config.ScaleF(10.0f);
        if (uiFmt && textPrim) {
            pRT->DrawText(L"Author: John David Laniohan Perez", 33, uiFmt,
                          D2D1::RectF(mx + padX, curY, mx + mw - padX, curY + config.ScaleF(20.0f)),
                          textPrim.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
        }
        curY += config.ScaleF(20.0f);
        if (uiFmt && textMut) {
            pRT->DrawText(L"Email: john12david12perez@gmail.com", 35, uiFmt,
                          D2D1::RectF(mx + padX, curY, mx + mw - padX, curY + config.ScaleF(20.0f)),
                          textMut.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
        }

        // 3. Flat Modern Footer Buttons (vertically & horizontally centered)
        const float btnH = config.ScaleF(28.0f);
        const float btnY = my + mh - btnH - config.ScaleF(16.0f);
        const float okW = config.ScaleF(80.0f);
        const float cpW = config.ScaleF(112.0f);
        m_rcOkBtn   = D2D1::RectF(mx + mw - padX - okW, btnY, mx + mw - padX, btnY + btnH);
        m_rcCopyBtn = D2D1::RectF(m_rcOkBtn.left - config.ScaleF(10.0f) - cpW, btnY, m_rcOkBtn.left - config.ScaleF(10.0f), btnY + btnH);

        if (m_hoveredZone == 2 && btnHoverBg) {
            pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcCopyBtn, 5.0f, 5.0f), btnHoverBg.Get());
        }
        if (btnBorderBr) pRT->DrawRoundedRectangle(D2D1::RoundedRect(m_rcCopyBtn, 5.0f, 5.0f), btnBorderBr.Get(), 1.0f);
        if (accentBr) {
            pRT->FillRoundedRectangle(D2D1::RoundedRect(m_rcOkBtn, 5.0f, 5.0f),
                                      (m_hoveredZone == 3 && accentHoverBr) ? accentHoverBr.Get() : accentBr.Get());
        }

        if (uiFmt) {
            DWRITE_TEXT_ALIGNMENT prevA = uiFmt->GetTextAlignment();
            DWRITE_PARAGRAPH_ALIGNMENT prevPA = uiFmt->GetParagraphAlignment();
            uiFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            uiFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            const wchar_t* cpLbl = m_copiedFeedback ? L"Copied!" : L"Copy Version";
            pRT->DrawText(cpLbl, static_cast<UINT32>(wcslen(cpLbl)), uiFmt, m_rcCopyBtn, textPrim.Get());
            pRT->DrawText(L"OK", 2, uiFmt, m_rcOkBtn, whiteBr.Get());
            uiFmt->SetTextAlignment(prevA);
            uiFmt->SetParagraphAlignment(prevPA);
        }

        if (pClipGeo) {
            pRT->PopLayer();
        }
        if (borderBr) {
            pRT->DrawRoundedRectangle(D2D1::RoundedRect(m_rcModal, r, r), borderBr.Get(), 1.0f);
        }
    }

    AboutModalAction HandleLButtonDown(POINT pt) {
        if (!m_isOpen) return AboutModalAction::None;
        auto inRc = [&](const D2D1_RECT_F& r) noexcept {
            return r.right > r.left && pt.x >= r.left && pt.x <= r.right && pt.y >= r.top && pt.y <= r.bottom;
        };
        if (!inRc(m_rcModal) || inRc(m_rcOkBtn)) {
            Close();
            return AboutModalAction::Close;
        }
        if (inRc(m_rcCopyBtn)) {
            m_copiedFeedback = true;
            return AboutModalAction::CopyInfo;
        }
        return AboutModalAction::None;
    }

    bool HandleMouseMove(POINT pt) noexcept {
        if (!m_isOpen) return false;
        auto inRc = [&](const D2D1_RECT_F& r) noexcept {
            return r.right > r.left && pt.x >= r.left && pt.x <= r.right && pt.y >= r.top && pt.y <= r.bottom;
        };
        int next = -1;
        if (inRc(m_rcCopyBtn)) next = 2;
        else if (inRc(m_rcOkBtn)) next = 3;
        if (next != m_hoveredZone) {
            m_hoveredZone = next;
            return true;
        }
        return false;
    }

private:
    void EnsureBannerBitmap(ID2D1RenderTarget* pRT) {
        if (m_pBannerBitmap || m_triedLoadBanner || !pRT) return;
        m_triedLoadBanner = true;

        std::wstring imgPath = SplashScreen::FindSplashImagePath();
        std::error_code ec;
        if (!std::filesystem::exists(imgPath, ec)) return;

        Microsoft::WRL::ComPtr<IWICImagingFactory> pWic;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pWic))) || !pWic) {
            return;
        }
        Microsoft::WRL::ComPtr<IWICBitmapDecoder> pDec;
        if (FAILED(pWic->CreateDecoderFromFilename(imgPath.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &pDec)) || !pDec) {
            return;
        }
        Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> pFrame;
        if (FAILED(pDec->GetFrame(0, &pFrame)) || !pFrame) return;

        Microsoft::WRL::ComPtr<IWICFormatConverter> pConv;
        if (FAILED(pWic->CreateFormatConverter(&pConv)) || !pConv) return;
        if (FAILED(pConv->Initialize(pFrame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
            return;
        }
        pRT->CreateBitmapFromWicBitmap(pConv.Get(), nullptr, &m_pBannerBitmap);
    }

    bool m_isOpen = false;
    bool m_copiedFeedback = false;
    bool m_triedLoadBanner = false;
    int m_hoveredZone = -1;
    Microsoft::WRL::ComPtr<ID2D1Bitmap> m_pBannerBitmap;
    D2D1_RECT_F m_rcModal{};
    D2D1_RECT_F m_rcCopyBtn{};
    D2D1_RECT_F m_rcOkBtn{};
};

} // namespace phide::ui
