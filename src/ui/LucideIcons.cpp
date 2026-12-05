/**
 * @file LucideIcons.cpp
 * @brief Implementation of vector-drawn Lucide icons and caption controls using Direct2D.
 */

#include "phide/ui/LucideIcons.hpp"
#include "phide/ui/Theme.hpp"
#include <algorithm>
#include <cmath>

namespace phide::ui {

LucideIcons::LucideIcons() = default;

static inline void EnsureStrokeStyle(ID2D1RenderTarget* pRT, ComPtr<ID2D1StrokeStyle>& pStyle);

HRESULT LucideIcons::Initialize(ID2D1Factory* pFactory) {
    if (!pFactory) return E_POINTER;

    if (!m_pStrokeStyle) {
        // Create stroke style with rounded line caps and rounded joins matching Lucide icon specs
        D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND,      // startCap
            D2D1_CAP_STYLE_ROUND,      // endCap
            D2D1_CAP_STYLE_ROUND,      // dashCap
            D2D1_LINE_JOIN_ROUND,      // lineJoin
            10.0f,                     // miterLimit
            D2D1_DASH_STYLE_SOLID,     // dashStyle
            0.0f                       // dashOffset
        );

        HRESULT hr = pFactory->CreateStrokeStyle(props, nullptr, 0, &m_pStrokeStyle);
        if (FAILED(hr)) return hr;
    }

    if (!m_pWrenchGeometry) {
        if (SUCCEEDED(pFactory->CreatePathGeometry(&m_pWrenchGeometry))) {
            ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(m_pWrenchGeometry->Open(&sink))) {
                // Official Lucide Wrench path:
                // M14.7 6.3a1 1 0 0 0 0 1.4l1.6 1.6a1 1 0 0 0 1.4 0l3.77-3.77a6 6 0 0 1-7.94 7.94l-6.91 6.91a2.12 2.12 0 0 1-3-3l6.91-6.91a6 6 0 0 1 7.94-7.94l-3.76 3.76z
                sink->BeginFigure(D2D1::Point2F(14.7f, 6.3f), D2D1_FIGURE_BEGIN_HOLLOW);

                D2D1_ARC_SEGMENT a1{ D2D1::Point2F(14.7f, 7.7f), D2D1::SizeF(1.0f, 1.0f), 0.0f, D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE, D2D1_ARC_SIZE_SMALL };
                sink->AddArc(&a1);

                sink->AddLine(D2D1::Point2F(16.3f, 9.3f));

                D2D1_ARC_SEGMENT a2{ D2D1::Point2F(17.7f, 9.3f), D2D1::SizeF(1.0f, 1.0f), 0.0f, D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE, D2D1_ARC_SIZE_SMALL };
                sink->AddArc(&a2);

                sink->AddLine(D2D1::Point2F(21.47f, 5.53f));

                D2D1_ARC_SEGMENT a3{ D2D1::Point2F(13.53f, 13.47f), D2D1::SizeF(6.0f, 6.0f), 0.0f, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL };
                sink->AddArc(&a3);

                sink->AddLine(D2D1::Point2F(6.62f, 20.38f));

                D2D1_ARC_SEGMENT a4{ D2D1::Point2F(3.62f, 17.38f), D2D1::SizeF(2.12f, 2.12f), 0.0f, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL };
                sink->AddArc(&a4);

                sink->AddLine(D2D1::Point2F(10.53f, 10.47f));

                D2D1_ARC_SEGMENT a5{ D2D1::Point2F(18.47f, 2.53f), D2D1::SizeF(6.0f, 6.0f), 0.0f, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL };
                sink->AddArc(&a5);

                sink->AddLine(D2D1::Point2F(14.7f, 6.3f));

                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                sink->Close();
            }
        }
    }

    if (!m_pRunGeometry) {
        if (SUCCEEDED(pFactory->CreatePathGeometry(&m_pRunGeometry))) {
            ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(m_pRunGeometry->Open(&sink))) {
                sink->BeginFigure(D2D1::Point2F(8.5f, 5.5f), D2D1_FIGURE_BEGIN_FILLED);
                sink->AddLine(D2D1::Point2F(18.5f, 12.0f));
                sink->AddLine(D2D1::Point2F(8.5f, 18.5f));
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                sink->Close();
            }
        }
    }

    if (!m_pRestartGeometry) {
        if (SUCCEEDED(pFactory->CreatePathGeometry(&m_pRestartGeometry))) {
            ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(m_pRestartGeometry->Open(&sink))) {
                // Official Lucide rotate-cw: 270 degree circular arc with arrowhead
                sink->BeginFigure(D2D1::Point2F(21.0f, 12.0f), D2D1_FIGURE_BEGIN_HOLLOW);
                D2D1_ARC_SEGMENT arc{ D2D1::Point2F(18.0f, 6.0f), D2D1::SizeF(8.5f, 8.5f), 0.0f, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_LARGE };
                sink->AddArc(&arc);
                sink->EndFigure(D2D1_FIGURE_END_OPEN);

                // Arrowhead at top-right
                sink->BeginFigure(D2D1::Point2F(21.0f, 2.5f), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddLine(D2D1::Point2F(21.0f, 7.5f));
                sink->AddLine(D2D1::Point2F(16.0f, 7.5f));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);

                sink->Close();
            }
        }
    }

    return S_OK;
}

// Coordinate mapping helper from standard Lucide 24x24 viewBox to arbitrary target bounds
static inline D2D1_POINT_2F MapPoint(float x, float y, float ox, float oy, float scale) {
    return D2D1::Point2F(ox + x * scale, oy + y * scale);
}

void LucideIcons::DrawHome(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.52f; // 52% of button box
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    // Outer roof & walls: (3, 9) -> (12, 2.5) -> (21, 9) -> (21, 20) -> (19, 22) -> (5, 22) -> (3, 20) -> closed
    // Roof lines:
    pRT->DrawLine(MapPoint(3.0f, 9.5f, ox, oy, s), MapPoint(12.0f, 2.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(12.0f, 2.5f, ox, oy, s), MapPoint(21.0f, 9.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // Wall lines:
    pRT->DrawLine(MapPoint(4.0f, 9.0f, ox, oy, s), MapPoint(4.0f, 21.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(20.0f, 9.0f, ox, oy, s), MapPoint(20.0f, 21.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // Floor lines:
    pRT->DrawLine(MapPoint(4.0f, 21.0f, ox, oy, s), MapPoint(9.0f, 21.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(15.0f, 21.0f, ox, oy, s), MapPoint(20.0f, 21.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // Doorway: (9, 21) -> (9, 12) -> (15, 12) -> (15, 21)
    pRT->DrawLine(MapPoint(9.0f, 21.0f, ox, oy, s), MapPoint(9.0f, 12.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(9.0f, 12.0f, ox, oy, s), MapPoint(15.0f, 12.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(15.0f, 12.0f, ox, oy, s), MapPoint(15.0f, 21.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawSearch(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.50f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    // Lucide Search: Circle at (10.5, 10.5) with radius 7
    D2D1_ELLIPSE glass = D2D1::Ellipse(MapPoint(10.5f, 10.5f, ox, oy, s), 6.8f * s, 6.8f * s);
    pRT->DrawEllipse(glass, pBrush, strokeWidth, m_pStrokeStyle.Get());

    // Lucide Search Handle: from (15.5, 15.5) to (21, 21)
    pRT->DrawLine(MapPoint(15.5f, 15.5f, ox, oy, s), MapPoint(21.0f, 21.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawGitBranch(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.52f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    // Node 1: Top Branch Circle at (18, 6), radius 2.6
    D2D1_ELLIPSE nodeTop = D2D1::Ellipse(MapPoint(18.0f, 6.0f, ox, oy, s), 2.5f * s, 2.5f * s);
    pRT->DrawEllipse(nodeTop, pBrush, strokeWidth, m_pStrokeStyle.Get());

    // Node 2: Bottom Trunk Circle at (6, 18), radius 2.6
    D2D1_ELLIPSE nodeBottom = D2D1::Ellipse(MapPoint(6.0f, 18.0f, ox, oy, s), 2.5f * s, 2.5f * s);
    pRT->DrawEllipse(nodeBottom, pBrush, strokeWidth, m_pStrokeStyle.Get());

    // Node 3: Top Trunk Circle at (6, 6), radius 2.6
    D2D1_ELLIPSE nodeTrunkTop = D2D1::Ellipse(MapPoint(6.0f, 6.0f, ox, oy, s), 2.5f * s, 2.5f * s);
    pRT->DrawEllipse(nodeTrunkTop, pBrush, strokeWidth, m_pStrokeStyle.Get());

    // Straight Trunk Line connecting (6, 8.5) to (6, 15.5)
    pRT->DrawLine(MapPoint(6.0f, 8.5f, ox, oy, s), MapPoint(6.0f, 15.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // Curved Branch: Smooth arc from (18, 8.5) curving into (6, 15.5)
    // Direct2D bezier approximation
    ComPtr<ID2D1Factory> pFactory;
    pRT->GetFactory(&pFactory);
    if (pFactory) {
        ComPtr<ID2D1PathGeometry> path;
        if (SUCCEEDED(pFactory->CreatePathGeometry(&path))) {
            ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(path->Open(&sink))) {
                sink->BeginFigure(MapPoint(18.0f, 8.5f, ox, oy, s), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment(
                    MapPoint(18.0f, 14.5f, ox, oy, s),  // Control point
                    MapPoint(6.0f, 14.5f, ox, oy, s)    // End point connecting to trunk
                ));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
                sink->Close();
                pRT->DrawGeometry(path.Get(), pBrush, strokeWidth, m_pStrokeStyle.Get());
            }
        }
    }
}

void LucideIcons::DrawGitCommit(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.75f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    // Center circle at (12, 12), radius 3.5
    D2D1_ELLIPSE centerCircle = D2D1::Ellipse(MapPoint(12.0f, 12.0f, ox, oy, s), 3.5f * s, 3.5f * s);
    pRT->DrawEllipse(centerCircle, pBrush, strokeWidth, m_pStrokeStyle.Get());

    // Left line from (3, 12) to (8.5, 12)
    pRT->DrawLine(MapPoint(3.0f, 12.0f, ox, oy, s), MapPoint(8.5f, 12.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // Right line from (15.5, 12) to (21, 12)
    pRT->DrawLine(MapPoint(15.5f, 12.0f, ox, oy, s), MapPoint(21.0f, 12.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawFile(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.52f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    // Lucide File: Document outline with folded top-right corner
    pRT->DrawLine(MapPoint(14.0f, 2.0f, ox, oy, s), MapPoint(6.0f, 2.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(6.0f, 2.0f, ox, oy, s), MapPoint(4.0f, 4.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(4.0f, 4.0f, ox, oy, s), MapPoint(4.0f, 20.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(4.0f, 20.0f, ox, oy, s), MapPoint(6.0f, 22.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(6.0f, 22.0f, ox, oy, s), MapPoint(18.0f, 22.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(18.0f, 22.0f, ox, oy, s), MapPoint(20.0f, 20.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(20.0f, 20.0f, ox, oy, s), MapPoint(20.0f, 8.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(20.0f, 8.0f, ox, oy, s), MapPoint(14.0f, 2.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // Corner fold: (14, 2) down to (14, 8) and right to (20, 8)
    pRT->DrawLine(MapPoint(14.0f, 2.0f, ox, oy, s), MapPoint(14.0f, 8.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(14.0f, 8.0f, ox, oy, s), MapPoint(20.0f, 8.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // Subtle internal code line: (8, 14) to (16, 14) and (8, 17.5) to (13, 17.5)
    pRT->DrawLine(MapPoint(8.0f, 14.0f, ox, oy, s), MapPoint(16.0f, 14.0f, ox, oy, s), pBrush, strokeWidth * 0.9f, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(8.0f, 17.5f, ox, oy, s), MapPoint(13.0f, 17.5f, ox, oy, s), pBrush, strokeWidth * 0.9f, m_pStrokeStyle.Get());
}

void LucideIcons::DrawFiles(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float minDim = (std::min)(bw, bh);
    const float iconSize = (minDim > 22.0f) ? (minDim * 0.52f) : (minDim * 0.84f);
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    // 1. Front sheet (upper-right foreground document with folded top-right corner, matching Image 2)
    // Top horizontal edge
    pRT->DrawLine(MapPoint(8.0f, 3.0f, ox, oy, s), MapPoint(15.0f, 3.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    // Slanted dog-ear fold edge
    pRT->DrawLine(MapPoint(15.0f, 3.0f, ox, oy, s), MapPoint(19.5f, 7.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    // Right vertical edge
    pRT->DrawLine(MapPoint(19.5f, 7.5f, ox, oy, s), MapPoint(19.5f, 18.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    // Bottom horizontal edge
    pRT->DrawLine(MapPoint(19.5f, 18.5f, ox, oy, s), MapPoint(8.0f, 18.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    // Left vertical edge
    pRT->DrawLine(MapPoint(8.0f, 18.5f, ox, oy, s), MapPoint(8.0f, 3.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // Front dog-ear fold interior lines: (15, 3) -> (15, 7.5) -> (19.5, 7.5)
    pRT->DrawLine(MapPoint(15.0f, 3.0f, ox, oy, s), MapPoint(15.0f, 7.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(15.0f, 7.5f, ox, oy, s), MapPoint(19.5f, 7.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // 2. Back sheet (background document offset down & left, cleanly visible without crossing inside front sheet)
    // Top horizontal segment (stops at front sheet's left edge at x=8.0)
    pRT->DrawLine(MapPoint(4.5f, 6.5f, ox, oy, s), MapPoint(8.0f, 6.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    // Left vertical segment
    pRT->DrawLine(MapPoint(4.5f, 6.5f, ox, oy, s), MapPoint(4.5f, 21.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    // Bottom horizontal segment
    pRT->DrawLine(MapPoint(4.5f, 21.0f, ox, oy, s), MapPoint(16.0f, 21.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    // Right vertical stub (stops at front sheet's bottom edge at y=18.5)
    pRT->DrawLine(MapPoint(16.0f, 21.0f, ox, oy, s), MapPoint(16.0f, 18.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawDebug(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float minDim = (std::min)(bw, bh);
    const float iconSize = (minDim > 22.0f) ? (minDim * 0.52f) : (minDim * 0.84f);
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    // 1. Crisp upright Play Triangle on the left (clean Lucide stroke proportions)
    pRT->DrawLine(MapPoint(3.5f, 4.0f, ox, oy, s), MapPoint(12.5f, 9.8f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(12.5f, 9.8f, ox, oy, s), MapPoint(3.5f, 15.6f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(3.5f, 15.6f, ox, oy, s), MapPoint(3.5f, 4.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // 2. Clean symmetrical Bug / Breakpoint Beetle badge on lower right
    D2D1_ROUNDED_RECT bugBody = D2D1::RoundedRect(
        D2D1::RectF(ox + 13.0f * s, oy + 12.2f * s, ox + 19.6f * s, oy + 20.6f * s),
        3.3f * s, 3.3f * s
    );
    pRT->DrawRoundedRectangle(bugBody, pBrush, strokeWidth * 0.9f, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(13.0f, 15.2f, ox, oy, s), MapPoint(19.6f, 15.2f, ox, oy, s), pBrush, strokeWidth * 0.8f, m_pStrokeStyle.Get());
    // Symmetric antennae & 4 clean legs
    pRT->DrawLine(MapPoint(14.8f, 12.2f, ox, oy, s), MapPoint(13.8f, 10.2f, ox, oy, s), pBrush, strokeWidth * 0.8f, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(17.8f, 12.2f, ox, oy, s), MapPoint(18.8f, 10.2f, ox, oy, s), pBrush, strokeWidth * 0.8f, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(13.0f, 15.8f, ox, oy, s), MapPoint(10.8f, 15.8f, ox, oy, s), pBrush, strokeWidth * 0.8f, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(19.6f, 15.8f, ox, oy, s), MapPoint(21.8f, 15.8f, ox, oy, s), pBrush, strokeWidth * 0.8f, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(13.3f, 18.8f, ox, oy, s), MapPoint(11.2f, 19.8f, ox, oy, s), pBrush, strokeWidth * 0.8f, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(19.3f, 18.8f, ox, oy, s), MapPoint(21.4f, 19.8f, ox, oy, s), pBrush, strokeWidth * 0.8f, m_pStrokeStyle.Get());
}

void LucideIcons::DrawExtensions(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.52f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    // 1. Top-Left Square (Block 1)
    D2D1_RECT_F b1 = D2D1::RectF(ox + 4.0f * s, oy + 4.0f * s, ox + 10.5f * s, oy + 10.5f * s);
    pRT->DrawRectangle(b1, pBrush, strokeWidth, m_pStrokeStyle.Get());

    // 2. Bottom-Left Square (Block 2)
    D2D1_RECT_F b2 = D2D1::RectF(ox + 4.0f * s, oy + 13.5f * s, ox + 10.5f * s, oy + 20.0f * s);
    pRT->DrawRectangle(b2, pBrush, strokeWidth, m_pStrokeStyle.Get());

    // 3. Bottom-Right Square (Block 3)
    D2D1_RECT_F b3 = D2D1::RectF(ox + 13.5f * s, oy + 13.5f * s, ox + 20.0f * s, oy + 20.0f * s);
    pRT->DrawRectangle(b3, pBrush, strokeWidth, m_pStrokeStyle.Get());

    // 4. Top-Right Rotated Diamond (Block 4 - detached plug-in module matching Image 2)
    pRT->DrawLine(MapPoint(16.5f, 3.5f, ox, oy, s), MapPoint(20.0f, 7.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(20.0f, 7.0f, ox, oy, s), MapPoint(16.5f, 10.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(16.5f, 10.5f, ox, oy, s), MapPoint(13.0f, 7.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(13.0f, 7.0f, ox, oy, s), MapPoint(16.5f, 3.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawPackage(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float minDim = (std::min)(bw, bh);
    // In small contexts like editor tabs (16x16), use a generous scale factor so the 3D cube facets are crisp and unmistakable
    const float scaleFactor = (minDim <= 24.0f) ? 0.88f : 0.60f;
    const float effStroke = (minDim <= 24.0f) ? 1.15f : strokeWidth;
    const float iconSize = minDim * scaleFactor;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    // Outer hexagon / 3D box profile
    D2D1_POINT_2F pTop      = MapPoint(12.0f, 2.5f, ox, oy, s);
    D2D1_POINT_2F pTopRight = MapPoint(21.0f, 7.5f, ox, oy, s);
    D2D1_POINT_2F pBotRight = MapPoint(21.0f, 16.5f, ox, oy, s);
    D2D1_POINT_2F pBot      = MapPoint(12.0f, 21.5f, ox, oy, s);
    D2D1_POINT_2F pBotLeft  = MapPoint(3.0f, 16.5f, ox, oy, s);
    D2D1_POINT_2F pTopLeft  = MapPoint(3.0f, 7.5f, ox, oy, s);
    D2D1_POINT_2F pCenter   = MapPoint(12.0f, 12.0f, ox, oy, s);

    // Draw outer boundary
    pRT->DrawLine(pTop, pTopRight, pBrush, effStroke, m_pStrokeStyle.Get());
    pRT->DrawLine(pTopRight, pBotRight, pBrush, effStroke, m_pStrokeStyle.Get());
    pRT->DrawLine(pBotRight, pBot, pBrush, effStroke, m_pStrokeStyle.Get());
    pRT->DrawLine(pBot, pBotLeft, pBrush, effStroke, m_pStrokeStyle.Get());
    pRT->DrawLine(pBotLeft, pTopLeft, pBrush, effStroke, m_pStrokeStyle.Get());
    pRT->DrawLine(pTopLeft, pTop, pBrush, effStroke, m_pStrokeStyle.Get());

    // Internal 3D edges meeting at center
    pRT->DrawLine(pCenter, pTopLeft, pBrush, effStroke, m_pStrokeStyle.Get());
    pRT->DrawLine(pCenter, pTopRight, pBrush, effStroke, m_pStrokeStyle.Get());
    pRT->DrawLine(pCenter, pBot, pBrush, effStroke, m_pStrokeStyle.Get());

    // Parcel tape / top detail line across top face (only drawn on larger icons to prevent cluttering 16px tabs)
    if (minDim > 24.0f) {
        pRT->DrawLine(MapPoint(16.5f, 5.0f, ox, oy, s), MapPoint(7.5f, 10.0f, ox, oy, s), pBrush, effStroke * 0.9f, m_pStrokeStyle.Get());
    }
}

void LucideIcons::DrawSidebar(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.52f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(
        D2D1::RectF(ox + 3.0f * s, oy + 3.5f * s, ox + 21.0f * s, oy + 20.5f * s),
        2.5f * s, 2.5f * s
    );
    pRT->DrawRoundedRectangle(rrc, pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(9.0f, 3.5f, ox, oy, s), MapPoint(9.0f, 20.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawEdit(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.52f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    pRT->DrawLine(MapPoint(12.0f, 3.5f, ox, oy, s), MapPoint(5.0f, 3.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(5.0f, 3.5f, ox, oy, s), MapPoint(3.5f, 5.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(3.5f, 5.0f, ox, oy, s), MapPoint(3.5f, 19.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(3.5f, 19.0f, ox, oy, s), MapPoint(5.0f, 20.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(5.0f, 20.5f, ox, oy, s), MapPoint(19.0f, 20.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(19.0f, 20.5f, ox, oy, s), MapPoint(20.5f, 19.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(20.5f, 19.0f, ox, oy, s), MapPoint(20.5f, 12.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    pRT->DrawLine(MapPoint(18.5f, 2.5f, ox, oy, s), MapPoint(8.5f, 12.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(8.5f, 12.5f, ox, oy, s), MapPoint(8.0f, 16.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(8.0f, 16.0f, ox, oy, s), MapPoint(11.5f, 15.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(11.5f, 15.5f, ox, oy, s), MapPoint(21.5f, 5.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawView(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.52f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(
        D2D1::RectF(ox + 3.0f * s, oy + 3.5f * s, ox + 21.0f * s, oy + 20.5f * s),
        2.5f * s, 2.5f * s
    );
    pRT->DrawRoundedRectangle(rrc, pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(3.0f, 9.5f, ox, oy, s), MapPoint(21.0f, 9.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(12.0f, 9.5f, ox, oy, s), MapPoint(12.0f, 20.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawCode(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.52f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    pRT->DrawLine(MapPoint(16.0f, 18.0f, ox, oy, s), MapPoint(22.0f, 12.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(22.0f, 12.0f, ox, oy, s), MapPoint(16.0f, 6.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    pRT->DrawLine(MapPoint(8.0f, 6.0f, ox, oy, s), MapPoint(2.0f, 12.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(2.0f, 12.0f, ox, oy, s), MapPoint(8.0f, 18.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawTools(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.52f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    if (m_pWrenchGeometry) {
        D2D1_MATRIX_3X2_F oldTransform;
        pRT->GetTransform(&oldTransform);
        D2D1_MATRIX_3X2_F iconTransform = D2D1::Matrix3x2F::Scale(s, s) *
                                           D2D1::Matrix3x2F::Translation(ox, oy) *
                                           oldTransform;
        pRT->SetTransform(iconTransform);
        pRT->DrawGeometry(m_pWrenchGeometry.Get(), pBrush, strokeWidth / s, m_pStrokeStyle.Get());
        pRT->SetTransform(oldTransform);
    }
}

void LucideIcons::DrawRun(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.52f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    if (m_pRunGeometry) {
        D2D1_MATRIX_3X2_F oldTransform;
        pRT->GetTransform(&oldTransform);
        D2D1_MATRIX_3X2_F iconTransform = D2D1::Matrix3x2F::Scale(s, s) *
                                           D2D1::Matrix3x2F::Translation(ox, oy) *
                                           oldTransform;
        pRT->SetTransform(iconTransform);
        pRT->FillGeometry(m_pRunGeometry.Get(), pBrush);
        pRT->DrawGeometry(m_pRunGeometry.Get(), pBrush, strokeWidth / s, m_pStrokeStyle.Get());
        pRT->SetTransform(oldTransform);
    } else {
        D2D1_POINT_2F p1 = MapPoint(8.5f, 5.5f, ox, oy, s);
        D2D1_POINT_2F p2 = MapPoint(18.5f, 12.0f, ox, oy, s);
        D2D1_POINT_2F p3 = MapPoint(8.5f, 18.5f, ox, oy, s);
        pRT->DrawLine(p1, p2, pBrush, strokeWidth, m_pStrokeStyle.Get());
        pRT->DrawLine(p2, p3, pBrush, strokeWidth, m_pStrokeStyle.Get());
        pRT->DrawLine(p3, p1, pBrush, strokeWidth, m_pStrokeStyle.Get());
    }
}

void LucideIcons::DrawRestart(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.52f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    if (m_pRestartGeometry) {
        D2D1_MATRIX_3X2_F oldTransform;
        pRT->GetTransform(&oldTransform);
        D2D1_MATRIX_3X2_F iconTransform = D2D1::Matrix3x2F::Scale(s, s) *
                                           D2D1::Matrix3x2F::Translation(ox, oy) *
                                           oldTransform;
        pRT->SetTransform(iconTransform);
        pRT->DrawGeometry(m_pRestartGeometry.Get(), pBrush, strokeWidth / s, m_pStrokeStyle.Get());
        pRT->SetTransform(oldTransform);
    } else {
        // Fallback drawing if geometry not yet created
        D2D1_ELLIPSE circle = D2D1::Ellipse(MapPoint(12.0f, 12.0f, ox, oy, s), 8.5f * s, 8.5f * s);
        pRT->DrawEllipse(circle, pBrush, strokeWidth, m_pStrokeStyle.Get());
    }
}

void LucideIcons::DrawBug(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.56f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    // Symmetrical, upright Lucide Beetle body
    D2D1_ROUNDED_RECT body = D2D1::RoundedRect(
        D2D1::RectF(ox + 7.5f * s, oy + 7.0f * s, ox + 16.5f * s, oy + 19.5f * s),
        4.5f * s, 4.5f * s
    );
    pRT->DrawRoundedRectangle(body, pBrush, strokeWidth, m_pStrokeStyle.Get());

    // Horizontal thorax collar & center wing seam (gives unmistakable crisp upright beetle silhouette)
    pRT->DrawLine(MapPoint(7.5f, 11.2f, ox, oy, s), MapPoint(16.5f, 11.2f, ox, oy, s), pBrush, strokeWidth * 0.9f, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(12.0f, 11.2f, ox, oy, s), MapPoint(12.0f, 19.5f, ox, oy, s), pBrush, strokeWidth * 0.85f, m_pStrokeStyle.Get());

    // Symmetric antennae
    pRT->DrawLine(MapPoint(9.8f, 7.0f, ox, oy, s), MapPoint(8.0f, 4.2f, ox, oy, s), pBrush, strokeWidth * 0.9f, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(14.2f, 7.0f, ox, oy, s), MapPoint(16.0f, 4.2f, ox, oy, s), pBrush, strokeWidth * 0.9f, m_pStrokeStyle.Get());

    // 3 Crisp symmetric leg pairs (level middle, gently angled top/bottom)
    pRT->DrawLine(MapPoint(7.5f, 11.5f, ox, oy, s), MapPoint(4.5f, 10.0f, ox, oy, s), pBrush, strokeWidth * 0.9f, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(16.5f, 11.5f, ox, oy, s), MapPoint(19.5f, 10.0f, ox, oy, s), pBrush, strokeWidth * 0.9f, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(7.5f, 14.5f, ox, oy, s), MapPoint(4.0f, 14.5f, ox, oy, s), pBrush, strokeWidth * 0.9f, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(16.5f, 14.5f, ox, oy, s), MapPoint(20.0f, 14.5f, ox, oy, s), pBrush, strokeWidth * 0.9f, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(7.8f, 17.5f, ox, oy, s), MapPoint(4.5f, 19.2f, ox, oy, s), pBrush, strokeWidth * 0.9f, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(16.2f, 17.5f, ox, oy, s), MapPoint(19.5f, 19.2f, ox, oy, s), pBrush, strokeWidth * 0.9f, m_pStrokeStyle.Get());
}

void LucideIcons::DrawTerminal(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.52f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    // Prompt >
    pRT->DrawLine(MapPoint(5.0f, 7.5f, ox, oy, s), MapPoint(10.5f, 12.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(10.5f, 12.0f, ox, oy, s), MapPoint(5.0f, 16.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // Cursor _
    pRT->DrawLine(MapPoint(12.5f, 16.5f, ox, oy, s), MapPoint(19.0f, 16.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawTerminalNotebook(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float minDim = (std::min)(bw, bh);
    const float iconSize = (minDim > 22.0f) ? (minDim * 0.52f) : (minDim * 0.84f);
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    // 1. Notebook outer page outline
    D2D1_ROUNDED_RECT page = D2D1::RoundedRect(
        D2D1::RectF(ox + 4.5f * s, oy + 3.0f * s, ox + 20.5f * s, oy + 21.0f * s),
        2.5f * s, 2.5f * s
    );
    pRT->DrawRoundedRectangle(page, pBrush, strokeWidth, m_pStrokeStyle.Get());

    // 2. Vertical binding margin spine line
    pRT->DrawLine(MapPoint(7.5f, 3.0f, ox, oy, s), MapPoint(7.5f, 21.0f, ox, oy, s), pBrush, strokeWidth * 0.9f, m_pStrokeStyle.Get());

    // 3. Spiral binding loops on the left edge
    pRT->DrawLine(MapPoint(2.5f, 7.0f, ox, oy, s), MapPoint(5.0f, 7.0f, ox, oy, s), pBrush, strokeWidth * 0.9f, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(2.5f, 12.0f, ox, oy, s), MapPoint(5.0f, 12.0f, ox, oy, s), pBrush, strokeWidth * 0.9f, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(2.5f, 17.0f, ox, oy, s), MapPoint(5.0f, 17.0f, ox, oy, s), pBrush, strokeWidth * 0.9f, m_pStrokeStyle.Get());

    // 4. Terminal prompt inside the notebook: prompt chevron >
    pRT->DrawLine(MapPoint(10.0f, 9.5f, ox, oy, s), MapPoint(13.0f, 12.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(13.0f, 12.0f, ox, oy, s), MapPoint(10.0f, 14.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // 5. Terminal cursor underline _
    pRT->DrawLine(MapPoint(14.5f, 14.5f, ox, oy, s), MapPoint(18.0f, 14.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawWindow(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.52f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(
        D2D1::RectF(ox + 2.5f * s, oy + 4.0f * s, ox + 21.5f * s, oy + 20.0f * s),
        2.5f * s, 2.5f * s
    );
    pRT->DrawRoundedRectangle(rrc, pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(2.5f, 9.0f, ox, oy, s), MapPoint(21.5f, 9.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(6.0f, 6.5f, ox, oy, s), MapPoint(6.5f, 6.5f, ox, oy, s), pBrush, strokeWidth * 1.3f, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(9.0f, 6.5f, ox, oy, s), MapPoint(9.5f, 6.5f, ox, oy, s), pBrush, strokeWidth * 1.3f, m_pStrokeStyle.Get());
}

void LucideIcons::DrawHelp(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.52f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    D2D1_ELLIPSE circle = D2D1::Ellipse(MapPoint(12.0f, 12.0f, ox, oy, s), 9.0f * s, 9.0f * s);
    pRT->DrawEllipse(circle, pBrush, strokeWidth, m_pStrokeStyle.Get());

    pRT->DrawLine(MapPoint(9.5f, 9.0f, ox, oy, s), MapPoint(12.0f, 6.8f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(12.0f, 6.8f, ox, oy, s), MapPoint(14.5f, 9.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(14.5f, 9.0f, ox, oy, s), MapPoint(12.0f, 11.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(12.0f, 11.5f, ox, oy, s), MapPoint(12.0f, 13.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    pRT->DrawLine(MapPoint(12.0f, 16.5f, ox, oy, s), MapPoint(12.0f, 17.0f, ox, oy, s), pBrush, strokeWidth * 1.3f, m_pStrokeStyle.Get());
}

void LucideIcons::DrawMinimize(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    const float cx = bounds.left + (bounds.right - bounds.left) / 2.0f;
    const float cy = bounds.top + (bounds.bottom - bounds.top) / 2.0f;
    pRT->DrawLine(D2D1::Point2F(cx - 5.0f, cy), D2D1::Point2F(cx + 5.0f, cy), pBrush, strokeWidth);
}

void LucideIcons::DrawMaximize(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, bool isZoomed, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    const float cx = bounds.left + (bounds.right - bounds.left) / 2.0f;
    const float cy = bounds.top + (bounds.bottom - bounds.top) / 2.0f;

    if (!isZoomed) {
        // Single clean square when window is restored
        D2D1_RECT_F rc = D2D1::RectF(cx - 5.0f, cy - 5.0f, cx + 5.0f, cy + 5.0f);
        pRT->DrawRectangle(rc, pBrush, strokeWidth);
    } else {
        // Pixel-perfect restore icon matching Image 3:
        // Front rectangle (lower-left)
        D2D1_RECT_F front = D2D1::RectF(cx - 5.0f, cy - 3.0f, cx + 3.0f, cy + 5.0f);
        pRT->DrawRectangle(front, pBrush, strokeWidth);

        // Back square (upper-right) - drawn behind front rectangle without intersecting lines
        // 1. Top horizontal segment
        pRT->DrawLine(D2D1::Point2F(cx - 2.5f, cy - 5.5f), D2D1::Point2F(cx + 5.5f, cy - 5.5f), pBrush, strokeWidth);
        // 2. Right vertical segment
        pRT->DrawLine(D2D1::Point2F(cx + 5.5f, cy - 5.5f), D2D1::Point2F(cx + 5.5f, cy + 2.5f), pBrush, strokeWidth);
        // 3. Left vertical stub (stops precisely at top edge of the front rectangle)
        pRT->DrawLine(D2D1::Point2F(cx - 2.5f, cy - 5.5f), D2D1::Point2F(cx - 2.5f, cy - 3.0f), pBrush, strokeWidth);
        // 4. Bottom horizontal stub (stops precisely at right edge of the front rectangle)
        pRT->DrawLine(D2D1::Point2F(cx + 3.0f, cy + 2.5f), D2D1::Point2F(cx + 5.5f, cy + 2.5f), pBrush, strokeWidth);
    }
}

void LucideIcons::DrawClose(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    const float cx = bounds.left + (bounds.right - bounds.left) / 2.0f;
    const float cy = bounds.top + (bounds.bottom - bounds.top) / 2.0f;
    const float s = 4.8f;

    pRT->DrawLine(D2D1::Point2F(cx - s, cy - s), D2D1::Point2F(cx + s, cy + s), pBrush, strokeWidth);
    pRT->DrawLine(D2D1::Point2F(cx + s, cy - s), D2D1::Point2F(cx - s, cy + s), pBrush, strokeWidth);
}

static inline void EnsureStrokeStyle(ID2D1RenderTarget* pRT, ComPtr<ID2D1StrokeStyle>& pStyle) {
    if (!pStyle && pRT) {
        ComPtr<ID2D1Factory> pFactory;
        pRT->GetFactory(&pFactory);
        if (pFactory) {
            D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
                D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                D2D1_LINE_JOIN_ROUND, 10.0f, D2D1_DASH_STYLE_SOLID, 0.0f
            );
            pFactory->CreateStrokeStyle(props, nullptr, 0, &pStyle);
        }
    }
}

FileIconType LucideIcons::GetIconTypeForPath(const std::wstring& filename, bool isFolder, bool isExpanded) {
    if (isFolder) {
        return isExpanded ? FileIconType::FolderOpen : FileIconType::Folder;
    }

    std::wstring lower = filename;
    auto sep = lower.find_last_of(L"\\/");
    if (sep != std::wstring::npos) {
        lower = lower.substr(sep + 1);
    }
    std::transform(lower.begin(), lower.end(), lower.begin(), ::towlower);

    // Exact filename matches
    if (lower.rfind(L"tsconfig", 0) == 0) {
        return FileIconType::Ts;
    }
    if (lower == L"package.json" || lower == L"package-lock.json" || lower == L"composer.json") {
        return FileIconType::Json;
    }
    if (lower == L"cmakelists.txt" || lower == L"makefile") {
        return FileIconType::Cpp;
    }
    if (lower == L"dockerfile") {
        return FileIconType::Terminal;
    }
    if (lower == L".env" || lower.rfind(L".env.", 0) == 0 || lower.rfind(L".env-", 0) == 0) {
        return FileIconType::Yaml;
    }
    if (lower == L".gitignore" || lower == L".gitattributes" || lower == L".gitmodules" ||
        lower == L".gitkeep" || lower == L".git-blame-ignore-revs" || lower == L".keep") {
        return FileIconType::Yaml;
    }

    // Extension matches
    auto dot = lower.find_last_of(L'.');
    if (dot != std::wstring::npos) {
        std::wstring ext = lower.substr(dot);
        if (ext == L".dist" || ext == L".example" || ext == L".template" ||
            ext == L".sample" || ext == L".orig" || ext == L".bak") {
            std::wstring stem = lower.substr(0, dot);
            auto innerDot = stem.find_last_of(L'.');
            if (innerDot != std::wstring::npos) {
                ext = stem.substr(innerDot);
            }
        }
        if (ext == L".php" || ext == L".phtml" || ext == L".phar") return FileIconType::Php;
        if (ext == L".cpp" || ext == L".cxx" || ext == L".cc" || ext == L".c") return FileIconType::Cpp;
        if (ext == L".hpp" || ext == L".hxx" || ext == L".hh" || ext == L".h") return FileIconType::Header;
        if (ext == L".jsx" || ext == L".tsx") return FileIconType::React;
        if (ext == L".js" || ext == L".mjs" || ext == L".cjs") return FileIconType::Js;
        if (ext == L".ts") return FileIconType::Ts;
        if (ext == L".json" || ext == L".jsonc") return FileIconType::Json;
        if (ext == L".md" || ext == L".markdown" || ext == L".mdown") return FileIconType::Markdown;
        if (ext == L".html" || ext == L".htm" || ext == L".xml") return FileIconType::Html;
        if (ext == L".css" || ext == L".scss" || ext == L".sass" || ext == L".less") return FileIconType::Css;
        if (ext == L".bat" || ext == L".cmd" || ext == L".sh" || ext == L".ps1" || ext == L".bash") return FileIconType::Terminal;
        if (ext == L".yml" || ext == L".yaml") return FileIconType::Yaml;
        if (ext == L".png" || ext == L".jpg" || ext == L".jpeg" || ext == L".svg" || ext == L".gif" || ext == L".ico" || ext == L".webp") return FileIconType::Image;
        if (ext == L".exe" || ext == L".dll" || ext == L".bin" || ext == L".so" || ext == L".obj") return FileIconType::Exe;
        if (ext == L".sql") return FileIconType::Sql;
    }

    return FileIconType::DefaultFile;
}

void LucideIcons::DrawFileIcon(ID2D1RenderTarget* pRT, Theme& theme, const D2D1_RECT_F& bounds, FileIconType type) const {
    if (!pRT) return;

    switch (type) {
        case FileIconType::Folder:
            DrawFolder(pRT, bounds, theme.brushIconFolder.Get(), false);
            break;
        case FileIconType::FolderOpen:
            DrawFolder(pRT, bounds, theme.brushIconFolderOpen.Get(), true);
            break;
        case FileIconType::Php:
            DrawFilePhp(pRT, bounds, theme.brushIconPurple.Get());
            break;
        case FileIconType::Cpp:
            DrawFileCpp(pRT, bounds, theme.brushIconBlue.Get());
            break;
        case FileIconType::Header:
            DrawFileHeader(pRT, bounds, theme.brushIconBlue.Get());
            break;
        case FileIconType::Js:
            DrawFileJs(pRT, bounds, theme.brushIconYellow.Get());
            break;
        case FileIconType::Ts:
            DrawFileTs(pRT, bounds, theme.brushIconBlue.Get());
            break;
        case FileIconType::React:
            DrawFileReact(pRT, bounds, theme.brushSetiReact ? theme.brushSetiReact.Get() : theme.brushIconBlue.Get());
            break;
        case FileIconType::Json:
            DrawFileJson(pRT, bounds, theme.brushIconYellow.Get());
            break;
        case FileIconType::Markdown:
            DrawFileMarkdown(pRT, bounds, theme.brushIconBlue.Get());
            break;
        case FileIconType::Html:
            DrawFileHtml(pRT, bounds, theme.brushIconOrange.Get());
            break;
        case FileIconType::Css:
            DrawFileCss(pRT, bounds, theme.brushIconBlue.Get());
            break;
        case FileIconType::Terminal:
            DrawTerminal(pRT, bounds, theme.brushIconGreen.Get());
            break;
        case FileIconType::Yaml:
            DrawFileYaml(pRT, bounds, theme.brushIconRed.Get());
            break;
        case FileIconType::Image:
            DrawFileImage(pRT, bounds, theme.brushIconPurple.Get());
            break;
        case FileIconType::Exe:
            DrawFileExe(pRT, bounds, theme.brushIconGreen.Get());
            break;
        case FileIconType::Sql:
            DrawDatabase(pRT, bounds, theme.brushIconOrange ? theme.brushIconOrange.Get() : theme.brushIconBlue.Get(), 1.25f);
            break;
        case FileIconType::DefaultFile:
        default:
            DrawFile(pRT, bounds, theme.brushIconGray.Get());
            break;
    }
}

void LucideIcons::DrawFolder(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, bool isOpen, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.90f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    // Folder tab & back: (3, 5) -> (9, 5) -> (11, 7.5) -> (21, 7.5) -> (21, 19) -> (3, 19) -> (3, 5)
    pRT->DrawLine(MapPoint(3.0f, 5.0f, ox, oy, s), MapPoint(9.0f, 5.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(9.0f, 5.0f, ox, oy, s), MapPoint(11.0f, 7.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(11.0f, 7.5f, ox, oy, s), MapPoint(21.0f, 7.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(21.0f, 7.5f, ox, oy, s), MapPoint(21.0f, 19.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(21.0f, 19.0f, ox, oy, s), MapPoint(3.0f, 19.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(3.0f, 19.0f, ox, oy, s), MapPoint(3.0f, 5.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    if (isOpen) {
        // Open front flap angled forward
        pRT->DrawLine(MapPoint(1.5f, 19.0f, ox, oy, s), MapPoint(4.5f, 11.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
        pRT->DrawLine(MapPoint(4.5f, 11.5f, ox, oy, s), MapPoint(21.5f, 11.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
        pRT->DrawLine(MapPoint(21.5f, 11.5f, ox, oy, s), MapPoint(18.5f, 19.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    } else {
        // Closed horizontal crease
        pRT->DrawLine(MapPoint(3.0f, 9.5f, ox, oy, s), MapPoint(21.0f, 9.5f, ox, oy, s), pBrush, strokeWidth * 0.85f, m_pStrokeStyle.Get());
    }
}

void LucideIcons::DrawFileJson(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.90f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    // Left curly brace '{'
    pRT->DrawLine(MapPoint(9.5f, 4.0f, ox, oy, s), MapPoint(7.0f, 4.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(7.0f, 4.0f, ox, oy, s), MapPoint(7.0f, 10.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(7.0f, 10.0f, ox, oy, s), MapPoint(4.5f, 12.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(4.5f, 12.0f, ox, oy, s), MapPoint(7.0f, 14.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(7.0f, 14.0f, ox, oy, s), MapPoint(7.0f, 20.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(7.0f, 20.0f, ox, oy, s), MapPoint(9.5f, 20.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // Right curly brace '}'
    pRT->DrawLine(MapPoint(14.5f, 4.0f, ox, oy, s), MapPoint(17.0f, 4.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(17.0f, 4.0f, ox, oy, s), MapPoint(17.0f, 10.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(17.0f, 10.0f, ox, oy, s), MapPoint(19.5f, 12.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(19.5f, 12.0f, ox, oy, s), MapPoint(17.0f, 14.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(17.0f, 14.0f, ox, oy, s), MapPoint(17.0f, 20.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(17.0f, 20.0f, ox, oy, s), MapPoint(14.5f, 20.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawFileJs(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.90f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    // 'J'
    pRT->DrawLine(MapPoint(6.5f, 6.0f, ox, oy, s), MapPoint(11.5f, 6.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(11.5f, 6.0f, ox, oy, s), MapPoint(11.5f, 15.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(11.5f, 15.5f, ox, oy, s), MapPoint(9.5f, 18.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(9.5f, 18.0f, ox, oy, s), MapPoint(6.5f, 16.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // 'S'
    pRT->DrawLine(MapPoint(18.0f, 7.5f, ox, oy, s), MapPoint(14.5f, 6.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(14.5f, 6.0f, ox, oy, s), MapPoint(13.5f, 8.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(13.5f, 8.5f, ox, oy, s), MapPoint(18.0f, 12.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(18.0f, 12.0f, ox, oy, s), MapPoint(17.5f, 17.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(17.5f, 17.5f, ox, oy, s), MapPoint(13.5f, 18.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawFileTs(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.90f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    // 'T'
    pRT->DrawLine(MapPoint(4.0f, 6.0f, ox, oy, s), MapPoint(13.0f, 6.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(8.5f, 6.0f, ox, oy, s), MapPoint(8.5f, 18.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // 'S'
    pRT->DrawLine(MapPoint(19.0f, 7.5f, ox, oy, s), MapPoint(15.5f, 6.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(15.5f, 6.0f, ox, oy, s), MapPoint(14.5f, 8.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(14.5f, 8.5f, ox, oy, s), MapPoint(19.0f, 12.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(19.0f, 12.0f, ox, oy, s), MapPoint(18.5f, 17.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(18.5f, 17.5f, ox, oy, s), MapPoint(14.5f, 18.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawFileReact(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float cx = bounds.left + bw * 0.5f;
    const float cy = bounds.top + bh * 0.5f;
    const float rNucleus = (std::min)(bw, bh) * 0.12f;
    const float rx = (std::min)(bw, bh) * 0.42f;
    const float ry = (std::min)(bw, bh) * 0.16f;

    // Center nucleus
    pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rNucleus, rNucleus), pBrush);

    // 3 orbital rings rotated at 0, 60, and 120 degrees
    D2D1::Matrix3x2F oldTransform;
    pRT->GetTransform(&oldTransform);
    for (float angle : { 0.0f, 60.0f, 120.0f }) {
        pRT->SetTransform(D2D1::Matrix3x2F::Rotation(angle, D2D1::Point2F(cx, cy)) * oldTransform);
        pRT->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rx, ry), pBrush, strokeWidth, m_pStrokeStyle.Get());
    }
    pRT->SetTransform(oldTransform);
}

void LucideIcons::DrawFileCpp(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.90f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    // 'C'
    pRT->DrawLine(MapPoint(10.5f, 7.0f, ox, oy, s), MapPoint(6.5f, 7.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(6.5f, 7.0f, ox, oy, s), MapPoint(4.5f, 12.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(4.5f, 12.0f, ox, oy, s), MapPoint(6.5f, 17.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(6.5f, 17.0f, ox, oy, s), MapPoint(10.5f, 17.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // First '+'
    pRT->DrawLine(MapPoint(12.0f, 12.0f, ox, oy, s), MapPoint(16.0f, 12.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(14.0f, 10.0f, ox, oy, s), MapPoint(14.0f, 14.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // Second '+'
    pRT->DrawLine(MapPoint(17.5f, 12.0f, ox, oy, s), MapPoint(21.5f, 12.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(19.5f, 10.0f, ox, oy, s), MapPoint(19.5f, 14.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawFileHeader(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.90f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    // 'C'
    pRT->DrawLine(MapPoint(9.5f, 7.0f, ox, oy, s), MapPoint(5.5f, 7.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(5.5f, 7.0f, ox, oy, s), MapPoint(4.0f, 12.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(4.0f, 12.0f, ox, oy, s), MapPoint(5.5f, 17.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(5.5f, 17.0f, ox, oy, s), MapPoint(9.5f, 17.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // 'H'
    pRT->DrawLine(MapPoint(13.5f, 7.0f, ox, oy, s), MapPoint(13.5f, 17.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(19.0f, 7.0f, ox, oy, s), MapPoint(19.0f, 17.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(13.5f, 12.0f, ox, oy, s), MapPoint(19.0f, 12.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawFilePhp(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.90f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    // First 'p'
    pRT->DrawLine(MapPoint(4.0f, 8.0f, ox, oy, s), MapPoint(4.0f, 18.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(4.0f, 8.0f, ox, oy, s), MapPoint(8.0f, 8.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(8.0f, 8.0f, ox, oy, s), MapPoint(8.0f, 13.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(8.0f, 13.0f, ox, oy, s), MapPoint(4.0f, 13.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // 'h'
    pRT->DrawLine(MapPoint(10.5f, 5.0f, ox, oy, s), MapPoint(10.5f, 17.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(10.5f, 10.5f, ox, oy, s), MapPoint(14.5f, 10.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(14.5f, 10.5f, ox, oy, s), MapPoint(14.5f, 17.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // Second 'p'
    pRT->DrawLine(MapPoint(17.0f, 8.0f, ox, oy, s), MapPoint(17.0f, 18.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(17.0f, 8.0f, ox, oy, s), MapPoint(21.0f, 8.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(21.0f, 8.0f, ox, oy, s), MapPoint(21.0f, 13.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(21.0f, 13.0f, ox, oy, s), MapPoint(17.0f, 13.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawFileMarkdown(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.90f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    // 'M'
    pRT->DrawLine(MapPoint(3.5f, 17.0f, ox, oy, s), MapPoint(3.5f, 7.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(3.5f, 7.0f, ox, oy, s), MapPoint(8.5f, 12.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(8.5f, 12.5f, ox, oy, s), MapPoint(13.5f, 7.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(13.5f, 7.0f, ox, oy, s), MapPoint(13.5f, 17.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // '↓'
    pRT->DrawLine(MapPoint(18.5f, 7.0f, ox, oy, s), MapPoint(18.5f, 17.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(16.0f, 14.5f, ox, oy, s), MapPoint(18.5f, 17.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(18.5f, 17.0f, ox, oy, s), MapPoint(21.0f, 14.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawFileImage(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.90f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    // Picture frame: (3, 4) to (21, 20) with 2px corner radius
    D2D1_RECT_F rcFrame = D2D1::RectF(ox + 3.0f * s, oy + 4.0f * s, ox + 21.0f * s, oy + 20.0f * s);
    pRT->DrawRoundedRectangle(D2D1::RoundedRect(rcFrame, 2.0f * s, 2.0f * s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // Circle Sun: Center at (8.5, 9.0) radius 2.0
    D2D1_ELLIPSE sun = D2D1::Ellipse(MapPoint(8.5f, 9.0f, ox, oy, s), 2.0f * s, 2.0f * s);
    pRT->DrawEllipse(sun, pBrush, strokeWidth, m_pStrokeStyle.Get());

    // Mountains: (21, 15) -> (16, 10.5) -> (12, 14.5) -> (9, 12) -> (3, 17.5)
    pRT->DrawLine(MapPoint(21.0f, 15.0f, ox, oy, s), MapPoint(16.0f, 10.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(16.0f, 10.5f, ox, oy, s), MapPoint(12.0f, 14.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(12.0f, 14.5f, ox, oy, s), MapPoint(9.0f, 12.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(9.0f, 12.0f, ox, oy, s), MapPoint(3.0f, 17.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawFileYaml(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.90f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    // 'Y'
    pRT->DrawLine(MapPoint(5.0f, 6.0f, ox, oy, s), MapPoint(11.0f, 12.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(17.0f, 6.0f, ox, oy, s), MapPoint(11.0f, 12.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(11.0f, 12.0f, ox, oy, s), MapPoint(11.0f, 18.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // '!'
    pRT->DrawLine(MapPoint(20.0f, 6.0f, ox, oy, s), MapPoint(20.0f, 14.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    D2D1_ELLIPSE dot = D2D1::Ellipse(MapPoint(20.0f, 17.5f, ox, oy, s), 1.0f * s, 1.0f * s);
    pRT->FillEllipse(dot, pBrush);
}

void LucideIcons::DrawFileExe(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.90f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    // Lucide Cogwheel / Settings gear for Executables (.exe)
    D2D1_ELLIPSE hub = D2D1::Ellipse(MapPoint(12.0f, 12.0f, ox, oy, s), 4.5f * s, 4.5f * s);
    pRT->DrawEllipse(hub, pBrush, strokeWidth, m_pStrokeStyle.Get());

    // 8 gear teeth
    pRT->DrawLine(MapPoint(12.0f, 3.5f, ox, oy, s), MapPoint(12.0f, 6.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(12.0f, 17.5f, ox, oy, s), MapPoint(12.0f, 20.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(3.5f, 12.0f, ox, oy, s), MapPoint(6.5f, 12.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(17.5f, 12.0f, ox, oy, s), MapPoint(20.5f, 12.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    pRT->DrawLine(MapPoint(6.0f, 6.0f, ox, oy, s), MapPoint(8.1f, 8.1f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(15.9f, 15.9f, ox, oy, s), MapPoint(18.0f, 18.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(18.0f, 6.0f, ox, oy, s), MapPoint(15.9f, 8.1f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(8.1f, 15.9f, ox, oy, s), MapPoint(6.0f, 18.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawFileHtml(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.90f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    // '<'
    pRT->DrawLine(MapPoint(7.5f, 7.5f, ox, oy, s), MapPoint(3.5f, 12.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(3.5f, 12.0f, ox, oy, s), MapPoint(7.5f, 16.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // '/'
    pRT->DrawLine(MapPoint(13.5f, 6.0f, ox, oy, s), MapPoint(10.5f, 18.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // '>'
    pRT->DrawLine(MapPoint(16.5f, 7.5f, ox, oy, s), MapPoint(20.5f, 12.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(20.5f, 12.0f, ox, oy, s), MapPoint(16.5f, 16.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawFileCss(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.90f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    // Lucide Hash '#'
    pRT->DrawLine(MapPoint(9.0f, 4.0f, ox, oy, s), MapPoint(7.0f, 20.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(17.0f, 4.0f, ox, oy, s), MapPoint(15.0f, 20.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(4.0f, 9.5f, ox, oy, s), MapPoint(20.0f, 9.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(4.0f, 15.0f, ox, oy, s), MapPoint(20.0f, 15.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawSplitEditor(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.70f;
    const float cx = bounds.left + bw * 0.5f;
    const float cy = bounds.top + bh * 0.5f;

    // Narrower width for compact, well-balanced split rectangle
    const float halfW = iconSize * 0.38f;
    const float halfH = iconSize * 0.45f;
    D2D1_RECT_F rc = D2D1::RectF(cx - halfW, cy - halfH, cx + halfW, cy + halfH);
    D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(rc, 2.0f, 2.0f);

    pRT->DrawRoundedRectangle(&rrc, pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(
        D2D1::Point2F(cx, cy - halfH),
        D2D1::Point2F(cx, cy + halfH),
        pBrush, strokeWidth, m_pStrokeStyle.Get()
    );
}

void LucideIcons::DrawExtensionsGrid(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float cx = bounds.left + bw * 0.5f;
    const float cy = bounds.top + bh * 0.5f;

    // 2x2 grid of squares with rounded corners, sized proportionally to match beside buttons (~16-17px total)
    const float totalSize = (std::min)(bw, bh) * 0.56f;
    const float g = 2.6f;
    const float s = (totalSize - g) * 0.5f;
    const float off = g * 0.5f;
    const float r = 1.4f;

    // Top-left
    D2D1_ROUNDED_RECT rrcTL = D2D1::RoundedRect(D2D1::RectF(cx - s - off, cy - s - off, cx - off, cy - off), r, r);
    pRT->DrawRoundedRectangle(&rrcTL, pBrush, strokeWidth, m_pStrokeStyle.Get());

    // Top-right
    D2D1_ROUNDED_RECT rrcTR = D2D1::RoundedRect(D2D1::RectF(cx + off, cy - s - off, cx + s + off, cy - off), r, r);
    pRT->DrawRoundedRectangle(&rrcTR, pBrush, strokeWidth, m_pStrokeStyle.Get());

    // Bottom-left
    D2D1_ROUNDED_RECT rrcBL = D2D1::RoundedRect(D2D1::RectF(cx - s - off, cy + off, cx - off, cy + s + off), r, r);
    pRT->DrawRoundedRectangle(&rrcBL, pBrush, strokeWidth, m_pStrokeStyle.Get());

    // Bottom-right
    D2D1_ROUNDED_RECT rrcBR = D2D1::RoundedRect(D2D1::RectF(cx + off, cy + off, cx + s + off, cy + s + off), r, r);
    pRT->DrawRoundedRectangle(&rrcBR, pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawReturnBack(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float cx = bounds.left + bw * 0.5f;
    const float cy = bounds.top + bh * 0.5f;
    const float s = (std::min)(bw, bh) * 0.55f;

    // Dimensions matching return back icon (Image 5)
    const float arrowTipX = cx - s * 0.48f;
    const float topY = cy - s * 0.28f;
    const float botY = cy + s * 0.36f;
    const float r = (botY - topY) * 0.5f;
    const float rightX = cx + s * 0.48f;
    const float headSize = s * 0.28f;

    // Arrow Head pointing Left (<)
    pRT->DrawLine(
        D2D1::Point2F(arrowTipX + headSize, topY - headSize),
        D2D1::Point2F(arrowTipX, topY),
        pBrush, strokeWidth, m_pStrokeStyle.Get()
    );
    pRT->DrawLine(
        D2D1::Point2F(arrowTipX + headSize, topY + headSize),
        D2D1::Point2F(arrowTipX, topY),
        pBrush, strokeWidth, m_pStrokeStyle.Get()
    );

    // Top horizontal shaft
    pRT->DrawLine(
        D2D1::Point2F(arrowTipX, topY),
        D2D1::Point2F(rightX - r, topY),
        pBrush, strokeWidth, m_pStrokeStyle.Get()
    );

    // Bottom horizontal shaft
    const float botStartX = cx - s * 0.30f;
    pRT->DrawLine(
        D2D1::Point2F(botStartX, botY),
        D2D1::Point2F(rightX - r, botY),
        pBrush, strokeWidth, m_pStrokeStyle.Get()
    );

    // Right rounded curve connecting top and bottom shafts (Image 5)
    Microsoft::WRL::ComPtr<ID2D1Factory> pFactory;
    pRT->GetFactory(&pFactory);
    if (pFactory) {
        Microsoft::WRL::ComPtr<ID2D1PathGeometry> pPath;
        if (SUCCEEDED(pFactory->CreatePathGeometry(&pPath)) && pPath) {
            Microsoft::WRL::ComPtr<ID2D1GeometrySink> pSink;
            if (SUCCEEDED(pPath->Open(&pSink)) && pSink) {
                pSink->BeginFigure(D2D1::Point2F(rightX - r, topY), D2D1_FIGURE_BEGIN_HOLLOW);
                pSink->AddArc(D2D1::ArcSegment(
                    D2D1::Point2F(rightX - r, botY),
                    D2D1::SizeF(r, r),
                    0.0f,
                    D2D1_SWEEP_DIRECTION_CLOCKWISE,
                    D2D1_ARC_SIZE_SMALL
                ));
                pSink->EndFigure(D2D1_FIGURE_END_OPEN);
                pSink->Close();
                pRT->DrawGeometry(pPath.Get(), pBrush, strokeWidth, m_pStrokeStyle.Get());
            }
        }
    }
}

void LucideIcons::DrawDatabase(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float cx = bounds.left + bw * 0.5f;
    const float cy = bounds.top + bh * 0.5f;
    const float s  = (std::min)(bw, bh) * 0.65f;
    const float rx = s * 0.48f;
    const float ry = s * 0.16f;
    const float topY = cy - s * 0.38f;
    const float midY = cy + s * 0.02f;
    const float botY = cy + s * 0.42f;

    // Top full ellipse
    pRT->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, topY), rx, ry), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // Left and right vertical spine lines
    pRT->DrawLine(D2D1::Point2F(cx - rx, topY), D2D1::Point2F(cx - rx, botY), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(D2D1::Point2F(cx + rx, topY), D2D1::Point2F(cx + rx, botY), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // Middle curved arc and bottom curved arc
    Microsoft::WRL::ComPtr<ID2D1Factory> pFactory;
    pRT->GetFactory(&pFactory);
    if (pFactory) {
        Microsoft::WRL::ComPtr<ID2D1PathGeometry> pPath;
        if (SUCCEEDED(pFactory->CreatePathGeometry(&pPath)) && pPath) {
            Microsoft::WRL::ComPtr<ID2D1GeometrySink> pSink;
            if (SUCCEEDED(pPath->Open(&pSink)) && pSink) {
                // Middle arc: from (cx - rx, midY) curving down to (cx + rx, midY)
                pSink->BeginFigure(D2D1::Point2F(cx - rx, midY), D2D1_FIGURE_BEGIN_HOLLOW);
                pSink->AddArc(D2D1::ArcSegment(
                    D2D1::Point2F(cx + rx, midY),
                    D2D1::SizeF(rx, ry),
                    0.0f,
                    D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE,
                    D2D1_ARC_SIZE_SMALL
                ));
                pSink->EndFigure(D2D1_FIGURE_END_OPEN);

                // Bottom arc: from (cx - rx, botY) curving down to (cx + rx, botY)
                pSink->BeginFigure(D2D1::Point2F(cx - rx, botY), D2D1_FIGURE_BEGIN_HOLLOW);
                pSink->AddArc(D2D1::ArcSegment(
                    D2D1::Point2F(cx + rx, botY),
                    D2D1::SizeF(rx, ry),
                    0.0f,
                    D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE,
                    D2D1_ARC_SIZE_SMALL
                ));
                pSink->EndFigure(D2D1_FIGURE_END_OPEN);

                pSink->Close();
                pRT->DrawGeometry(pPath.Get(), pBrush, strokeWidth, m_pStrokeStyle.Get());
            }
        }
    }
}

void LucideIcons::DrawServer(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float cx = bounds.left + bw * 0.5f;
    const float cy = bounds.top + bh * 0.5f;
    const float s  = (std::min)(bw, bh) * 0.65f;
    const float halfW = s * 0.50f;
    const float chassisH = s * 0.38f;
    const float gap = s * 0.16f;

    // Top server tray
    float topY1 = cy - gap * 0.5f - chassisH;
    float topY2 = cy - gap * 0.5f;
    D2D1_ROUNDED_RECT rrcTop = D2D1::RoundedRect(D2D1::RectF(cx - halfW, topY1, cx + halfW, topY2), 2.0f, 2.0f);
    pRT->DrawRoundedRectangle(&rrcTop, pBrush, strokeWidth, m_pStrokeStyle.Get());

    // Top tray status dot & drive line
    float midTopY = (topY1 + topY2) * 0.5f;
    pRT->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx - halfW + 4.0f, midTopY), 1.0f, 1.0f), pBrush, strokeWidth);
    pRT->DrawLine(D2D1::Point2F(cx - 1.0f, midTopY), D2D1::Point2F(cx + halfW - 4.0f, midTopY), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // Bottom server tray
    float botY1 = cy + gap * 0.5f;
    float botY2 = cy + gap * 0.5f + chassisH;
    D2D1_ROUNDED_RECT rrcBot = D2D1::RoundedRect(D2D1::RectF(cx - halfW, botY1, cx + halfW, botY2), 2.0f, 2.0f);
    pRT->DrawRoundedRectangle(&rrcBot, pBrush, strokeWidth, m_pStrokeStyle.Get());

    // Bottom tray status dot & drive line
    float midBotY = (botY1 + botY2) * 0.5f;
    pRT->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx - halfW + 4.0f, midBotY), 1.0f, 1.0f), pBrush, strokeWidth);
    pRT->DrawLine(D2D1::Point2F(cx - 1.0f, midBotY), D2D1::Point2F(cx + halfW - 4.0f, midBotY), pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawLogIcon(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float cx = bounds.left + bw * 0.5f;
    const float cy = bounds.top + bh * 0.5f;
    const float s  = (std::min)(bw, bh) * 0.65f;
    const float halfW = s * 0.42f;
    const float halfH = s * 0.50f;

    // Document outer frame with rounded corners
    D2D1_ROUNDED_RECT rrcDoc = D2D1::RoundedRect(D2D1::RectF(cx - halfW, cy - halfH, cx + halfW, cy + halfH), 2.0f, 2.0f);
    pRT->DrawRoundedRectangle(&rrcDoc, pBrush, strokeWidth, m_pStrokeStyle.Get());

    // 3 horizontal log lines inside
    float lineLeft  = cx - halfW + 3.2f;
    float lineRight = cx + halfW - 3.2f;
    float lineY1    = cy - halfH * 0.35f;
    float lineY2    = cy;
    float lineY3    = cy + halfH * 0.35f;

    pRT->DrawLine(D2D1::Point2F(lineLeft, lineY1), D2D1::Point2F(lineRight, lineY1), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(D2D1::Point2F(lineLeft, lineY2), D2D1::Point2F(lineRight - 2.0f, lineY2), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(D2D1::Point2F(lineLeft, lineY3), D2D1::Point2F(lineRight - 4.5f, lineY3), pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawSettings(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<Microsoft::WRL::ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    // Match Lucide icon size scale (~52% of container bounds, same as DrawFiles and DrawSearch)
    const float iconSize = (std::min)(bw, bh) * 0.52f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) * 0.5f;
    const float oy = bounds.top + (bh - 24.0f * s) * 0.5f;
    const float cx = ox + 12.0f * s;
    const float cy = oy + 12.0f * s;

    // 1. Center circular hole (radius = 3.2 on 24x24 canvas, matching Image 4)
    const float rHole = 3.2f * s;
    pRT->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rHole, rHole), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // 2. 6-tooth undulating cog perimeter matching official Lucide icon geometry (Image 4)
    Microsoft::WRL::ComPtr<ID2D1Factory> pFactory;
    pRT->GetFactory(&pFactory);
    if (!pFactory) return;

    Microsoft::WRL::ComPtr<ID2D1PathGeometry> pGearPath;
    if (FAILED(pFactory->CreatePathGeometry(&pGearPath))) return;

    Microsoft::WRL::ComPtr<ID2D1GeometrySink> pSink;
    if (FAILED(pGearPath->Open(&pSink))) return;

    // 12 nodes: 6 peaks (r = 9.8s) and 6 valleys (r = 6.4s)
    // Starting with top tooth at 12 o'clock (angle = -pi/2)
    const float rPeak = 9.8f * s;
    const float rValley = 6.4f * s;
    const float pi = 3.1415926535f;

    D2D1_POINT_2F pts[12];
    float angles[12];
    for (int i = 0; i < 12; ++i) {
        angles[i] = -pi * 0.5f + static_cast<float>(i) * (pi / 6.0f);
        float r = (i % 2 == 0) ? rPeak : rValley;
        pts[i] = D2D1::Point2F(cx + r * cosf(angles[i]), cy + r * sinf(angles[i]));
    }

    pSink->BeginFigure(pts[0], D2D1_FIGURE_BEGIN_HOLLOW);
    for (int i = 0; i < 12; ++i) {
        int next = (i + 1) % 12;
        float tLen1 = (i % 2 == 0) ? (1.75f * s) : (1.15f * s);
        float tLen2 = (next % 2 == 0) ? (1.75f * s) : (1.15f * s);
        // Tangent unit vector is (-sin(a), cos(a))
        D2D1_POINT_2F cp1 = D2D1::Point2F(pts[i].x - sinf(angles[i]) * tLen1, pts[i].y + cosf(angles[i]) * tLen1);
        D2D1_POINT_2F cp2 = D2D1::Point2F(pts[next].x + sinf(angles[next]) * tLen2, pts[next].y - cosf(angles[next]) * tLen2);
        pSink->AddBezier(D2D1::BezierSegment(cp1, cp2, pts[next]));
    }
    pSink->EndFigure(D2D1_FIGURE_END_CLOSED);
    pSink->Close();

    pRT->DrawGeometry(pGearPath.Get(), pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawExternalLink(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float minDim = (std::min)(bw, bh);
    const float iconSize = (minDim > 22.0f) ? (minDim * 0.52f) : (minDim * 0.84f);
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    // Box with top-right opening
    pRT->DrawLine(MapPoint(11.0f, 6.0f, ox, oy, s), MapPoint(5.0f, 6.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(5.0f, 6.0f, ox, oy, s), MapPoint(5.0f, 19.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(5.0f, 19.0f, ox, oy, s), MapPoint(18.0f, 19.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(18.0f, 19.0f, ox, oy, s), MapPoint(18.0f, 13.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // Diagonal arrow pointing out
    pRT->DrawLine(MapPoint(10.0f, 14.0f, ox, oy, s), MapPoint(20.0f, 4.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(15.0f, 4.0f, ox, oy, s), MapPoint(20.0f, 4.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(20.0f, 4.0f, ox, oy, s), MapPoint(20.0f, 9.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawGraduationCap(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.58f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    // Official Lucide graduation-cap (student hat):
    // 1. Mortarboard diamond cap top:
    pRT->DrawLine(MapPoint(2.5f, 10.0f, ox, oy, s), MapPoint(12.0f, 5.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(12.0f, 5.0f, ox, oy, s), MapPoint(21.5f, 10.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(21.5f, 10.0f, ox, oy, s), MapPoint(12.0f, 14.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(12.0f, 14.5f, ox, oy, s), MapPoint(2.5f, 10.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // 2. Head / Cap underside curved band:
    Microsoft::WRL::ComPtr<ID2D1Factory> pFactory;
    pRT->GetFactory(&pFactory);
    if (pFactory) {
        Microsoft::WRL::ComPtr<ID2D1PathGeometry> pCapGeo;
        if (SUCCEEDED(pFactory->CreatePathGeometry(&pCapGeo))) {
            Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(pCapGeo->Open(&sink))) {
                sink->BeginFigure(MapPoint(6.0f, 12.5f, ox, oy, s), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddLine(MapPoint(6.0f, 15.5f, ox, oy, s));
                D2D1_ARC_SEGMENT arc{};
                arc.point = MapPoint(18.0f, 15.5f, ox, oy, s);
                arc.size = D2D1::SizeF(6.0f * s, 3.2f * s);
                arc.sweepDirection = D2D1_SWEEP_DIRECTION_CLOCKWISE;
                sink->AddArc(arc);
                sink->AddLine(MapPoint(18.0f, 12.5f, ox, oy, s));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
                sink->Close();
                pRT->DrawGeometry(pCapGeo.Get(), pBrush, strokeWidth, m_pStrokeStyle.Get());
            }
        }
    }

    // 3. Tassel hanging down from right corner
    pRT->DrawLine(MapPoint(22.0f, 10.2f, ox, oy, s), MapPoint(22.0f, 17.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    // Small tassel knot / bob at the tip
    pRT->DrawEllipse(D2D1::Ellipse(MapPoint(22.0f, 17.8f, ox, oy, s), 0.8f * s, 0.8f * s), pBrush, strokeWidth * 0.8f);
}

void LucideIcons::DrawBook(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.85f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    // Center spine
    pRT->DrawLine(MapPoint(12.0f, 6.5f, ox, oy, s), MapPoint(12.0f, 20.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // Left page:
    // Top edge: (12, 6.5) -> (3.5, 4.5)
    pRT->DrawLine(MapPoint(12.0f, 6.5f, ox, oy, s), MapPoint(3.5f, 4.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    // Left outer edge: (3.5, 4.5) -> (3.5, 18.0)
    pRT->DrawLine(MapPoint(3.5f, 4.5f, ox, oy, s), MapPoint(3.5f, 18.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    // Bottom edge: (3.5, 18.0) -> (12.0, 20.0)
    pRT->DrawLine(MapPoint(3.5f, 18.0f, ox, oy, s), MapPoint(12.0f, 20.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // Right page:
    // Top edge: (12, 6.5) -> (20.5, 4.5)
    pRT->DrawLine(MapPoint(12.0f, 6.5f, ox, oy, s), MapPoint(20.5f, 4.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    // Right outer edge: (20.5, 4.5) -> (20.5, 18.0)
    pRT->DrawLine(MapPoint(20.5f, 4.5f, ox, oy, s), MapPoint(20.5f, 18.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    // Bottom edge: (20.5, 18.0) -> (12.0, 20.0)
    pRT->DrawLine(MapPoint(20.5f, 18.0f, ox, oy, s), MapPoint(12.0f, 20.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawTestFlask(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.85f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    // Rim: (9.0, 3.0) -> (15.0, 3.0)
    pRT->DrawLine(MapPoint(9.0f, 3.0f, ox, oy, s), MapPoint(15.0f, 3.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    // Neck: (10.0, 3.0) -> (10.0, 8.5) and (14.0, 3.0) -> (14.0, 8.5)
    pRT->DrawLine(MapPoint(10.0f, 3.0f, ox, oy, s), MapPoint(10.0f, 8.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(14.0f, 3.0f, ox, oy, s), MapPoint(14.0f, 8.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    // Body: (10.0, 8.5) -> (5.0, 19.5) -> (19.0, 19.5) -> (14.0, 8.5)
    pRT->DrawLine(MapPoint(10.0f, 8.5f, ox, oy, s), MapPoint(5.0f, 19.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(5.0f, 19.5f, ox, oy, s), MapPoint(19.0f, 19.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(19.0f, 19.5f, ox, oy, s), MapPoint(14.0f, 8.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    // Liquid level line: (7.5, 15.0) -> (16.5, 15.0)
    pRT->DrawLine(MapPoint(7.5f, 15.0f, ox, oy, s), MapPoint(16.5f, 15.0f, ox, oy, s), pBrush, strokeWidth * 0.9f, m_pStrokeStyle.Get());
}

void LucideIcons::DrawMoreHorizontal(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush) const {
    if (!pRT || !pBrush) return;
    const float cx = (bounds.left + bounds.right) * 0.5f;
    const float cy = (bounds.top + bounds.bottom) * 0.5f;
    const float r = 1.9f;
    const float spacing = 5.2f;

    pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx - spacing, cy), r, r), pBrush);
    pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r, r), pBrush);
    pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx + spacing, cy), r, r), pBrush);
}

void LucideIcons::DrawEye(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.72f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) / 2.0f;
    const float oy = bounds.top + (bh - 24.0f * s) / 2.0f;

    ComPtr<ID2D1Factory> pFactory;
    pRT->GetFactory(&pFactory);
    if (pFactory) {
        ComPtr<ID2D1PathGeometry> pGeo;
        ComPtr<ID2D1GeometrySink> sink;
        if (SUCCEEDED(pFactory->CreatePathGeometry(&pGeo)) && SUCCEEDED(pGeo->Open(&sink))) {
            // Lucide Eye: M2 12 s3-7 10-7 10 7 10 7-3 7-10 7-10-7-10-7Z
            sink->BeginFigure(MapPoint(2.0f, 12.0f, ox, oy, s), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddBezier(D2D1::BezierSegment(
                MapPoint(5.0f, 6.0f, ox, oy, s),
                MapPoint(8.5f, 5.0f, ox, oy, s),
                MapPoint(12.0f, 5.0f, ox, oy, s)));
            sink->AddBezier(D2D1::BezierSegment(
                MapPoint(15.5f, 5.0f, ox, oy, s),
                MapPoint(19.0f, 6.0f, ox, oy, s),
                MapPoint(22.0f, 12.0f, ox, oy, s)));
            sink->AddBezier(D2D1::BezierSegment(
                MapPoint(19.0f, 18.0f, ox, oy, s),
                MapPoint(15.5f, 19.0f, ox, oy, s),
                MapPoint(12.0f, 19.0f, ox, oy, s)));
            sink->AddBezier(D2D1::BezierSegment(
                MapPoint(8.5f, 19.0f, ox, oy, s),
                MapPoint(5.0f, 18.0f, ox, oy, s),
                MapPoint(2.0f, 12.0f, ox, oy, s)));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            sink->Close();
            pRT->DrawGeometry(pGeo.Get(), pBrush, strokeWidth, m_pStrokeStyle.Get());
        }
    }

    D2D1_POINT_2F center = MapPoint(12.0f, 12.0f, ox, oy, s);
    float r = 3.0f * s;
    pRT->DrawEllipse(D2D1::Ellipse(center, r, r), pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawMonitorAppIcon(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds) const {
    if (!pRT) return;

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    if (bw <= 0.0f || bh <= 0.0f) return;

    const float pad = (std::min)(bw, bh) * 0.05f;
    D2D1_RECT_F rc = D2D1::RectF(bounds.left + pad, bounds.top + pad, bounds.right - pad, bounds.bottom - pad);
    const float w = rc.right - rc.left;
    const float h = rc.bottom - rc.top;
    const float cornerRadius = h * 0.22f;

    ComPtr<ID2D1Factory> pFactory;
    pRT->GetFactory(&pFactory);
    if (!pFactory) return;

    // 1. Dark obsidian badge background (#10141E) with subtle border (#253347)
    ComPtr<ID2D1SolidColorBrush> brushBg;
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.063f, 0.078f, 0.118f, 1.0f), &brushBg);
    ComPtr<ID2D1SolidColorBrush> brushBorder;
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.145f, 0.200f, 0.278f, 1.0f), &brushBorder);

    D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(rc, cornerRadius, cornerRadius);
    if (brushBg) pRT->FillRoundedRectangle(rrc, brushBg.Get());
    if (brushBorder) pRT->DrawRoundedRectangle(rrc, brushBorder.Get(), 1.0f);

    // 2. High-Tech Monitor Screen Chassis
    const float sW = w * 0.72f;
    const float sH = h * 0.52f;
    const float sX = rc.left + (w - sW) * 0.5f;
    const float sY = rc.top + h * 0.16f;
    D2D1_RECT_F rcScreenBezel = D2D1::RectF(sX, sY, sX + sW, sY + sH);

    ComPtr<ID2D1SolidColorBrush> brushBezel;
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.125f, 0.157f, 0.220f, 1.0f), &brushBezel);
    if (brushBezel) pRT->FillRoundedRectangle(D2D1::RoundedRect(rcScreenBezel, 3.5f, 3.5f), brushBezel.Get());

    // Screen display interior (deep black glass #07090E)
    D2D1_RECT_F rcScreenInside = D2D1::RectF(sX + 2.0f, sY + 2.0f, sX + sW - 2.0f, sY + sH - 2.0f);
    ComPtr<ID2D1SolidColorBrush> brushScreen;
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.031f, 0.039f, 0.059f, 1.0f), &brushScreen);
    if (brushScreen) pRT->FillRectangle(rcScreenInside, brushScreen.Get());

    // Monitor stand and base
    const float standW = w * 0.16f;
    const float standH = h * 0.12f;
    const float standX = rc.left + (w - standW) * 0.5f;
    const float standY = sY + sH;
    D2D1_RECT_F rcStand = D2D1::RectF(standX, standY, standX + standW, standY + standH);
    if (brushBezel) pRT->FillRectangle(rcStand, brushBezel.Get());

    const float baseW = w * 0.40f;
    const float baseH = h * 0.045f;
    const float baseX = rc.left + (w - baseW) * 0.5f;
    const float baseY = standY + standH;
    D2D1_RECT_F rcBase = D2D1::RectF(baseX, baseY, baseX + baseW, baseY + baseH);
    if (brushBezel) pRT->FillRoundedRectangle(D2D1::RoundedRect(rcBase, 1.5f, 1.5f), brushBezel.Get());

    // 3. Grid lines inside screen (subtle telemetry grid)
    ComPtr<ID2D1SolidColorBrush> brushGrid;
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.10f, 0.14f, 0.20f, 0.6f), &brushGrid);
    if (brushGrid) {
        float midY = (rcScreenInside.top + rcScreenInside.bottom) * 0.5f;
        pRT->DrawLine(D2D1::Point2F(rcScreenInside.left, midY), D2D1::Point2F(rcScreenInside.right, midY), brushGrid.Get(), 0.8f);
    }

    // 4. Razor-sharp Activity Pulse Line inside screen (Cyber Cyan #00E5FF)
    ComPtr<ID2D1SolidColorBrush> brushPulse;
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.898f, 1.0f, 1.0f), &brushPulse); // #00E5FF

    ComPtr<ID2D1PathGeometry> pPulseGeo;
    if (SUCCEEDED(pFactory->CreatePathGeometry(&pPulseGeo))) {
        ComPtr<ID2D1GeometrySink> sink;
        if (SUCCEEDED(pPulseGeo->Open(&sink))) {
            const float inW = rcScreenInside.right - rcScreenInside.left;
            const float inH = rcScreenInside.bottom - rcScreenInside.top;
            const float baseLineY = rcScreenInside.top + inH * 0.54f;

            sink->BeginFigure(D2D1::Point2F(rcScreenInside.left + inW * 0.08f, baseLineY), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(D2D1::Point2F(rcScreenInside.left + inW * 0.28f, baseLineY));
            sink->AddLine(D2D1::Point2F(rcScreenInside.left + inW * 0.38f, rcScreenInside.top + inH * 0.32f));
            sink->AddLine(D2D1::Point2F(rcScreenInside.left + inW * 0.48f, rcScreenInside.top + inH * 0.78f));
            sink->AddLine(D2D1::Point2F(rcScreenInside.left + inW * 0.60f, rcScreenInside.top + inH * 0.18f));
            sink->AddLine(D2D1::Point2F(rcScreenInside.left + inW * 0.72f, rcScreenInside.top + inH * 0.62f));
            sink->AddLine(D2D1::Point2F(rcScreenInside.left + inW * 0.80f, baseLineY));
            sink->AddLine(D2D1::Point2F(rcScreenInside.right - inW * 0.08f, baseLineY));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            sink->Close();
            if (brushPulse) pRT->DrawGeometry(pPulseGeo.Get(), brushPulse.Get(), 1.7f);
        }
    }

    // 5. Active Telemetry Node (glowing dot at highest peak)
    const float inW = rcScreenInside.right - rcScreenInside.left;
    const float inH = rcScreenInside.bottom - rcScreenInside.top;
    const float nodeX = rcScreenInside.left + inW * 0.60f;
    const float nodeY = rcScreenInside.top + inH * 0.18f;

    ComPtr<ID2D1SolidColorBrush> brushNodeGlow;
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.898f, 1.0f, 0.35f), &brushNodeGlow);
    if (brushNodeGlow) {
        pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(nodeX, nodeY), 3.5f, 3.5f), brushNodeGlow.Get());
    }
    if (brushPulse) {
        pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(nodeX, nodeY), 1.8f, 1.8f), brushPulse.Get());
    }

    // 6. Mini Status Green LED on top right of screen bezel
    ComPtr<ID2D1SolidColorBrush> brushLed;
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.133f, 0.773f, 0.369f, 1.0f), &brushLed); // #22C55E
    if (brushLed) {
        pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(sX + sW - 4.5f, sY + 4.0f), 1.3f, 1.3f), brushLed.Get());
    }
}

void LucideIcons::DrawMonitor(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float minDim = (std::min)(bw, bh);
    const float iconSize = (minDim > 28.0f) ? (minDim * 0.50f) : (minDim * 0.88f);
    const float s = iconSize / 24.0f;
    const float cx = (bounds.left + bounds.right) * 0.5f;
    const float cy = (bounds.top + bounds.bottom) * 0.5f;

    // Monitor display chassis
    D2D1_RECT_F rc = D2D1::RectF(cx - 10.0f * s, cy - 8.5f * s, cx + 10.0f * s, cy + 5.5f * s);
    pRT->DrawRoundedRectangle(D2D1::RoundedRect(rc, 2.0f * s, 2.0f * s), pBrush, strokeWidth);

    // Stand & Base
    pRT->DrawLine(D2D1::Point2F(cx, cy + 5.5f * s), D2D1::Point2F(cx, cy + 8.5f * s), pBrush, strokeWidth);
    pRT->DrawLine(D2D1::Point2F(cx - 4.5f * s, cy + 8.5f * s), D2D1::Point2F(cx + 4.5f * s, cy + 8.5f * s), pBrush, strokeWidth);

    ComPtr<ID2D1Factory> pFactory;
    pRT->GetFactory(&pFactory);
    if (!pFactory) return;

    // Telemetry heartbeat pulse line inside display
    ComPtr<ID2D1PathGeometry> pWave;
    if (SUCCEEDED(pFactory->CreatePathGeometry(&pWave))) {
        ComPtr<ID2D1GeometrySink> sink;
        if (SUCCEEDED(pWave->Open(&sink))) {
            const float midY = cy - 1.5f * s;
            sink->BeginFigure(D2D1::Point2F(cx - 7.5f * s, midY), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(D2D1::Point2F(cx - 3.5f * s, midY));
            sink->AddLine(D2D1::Point2F(cx - 1.5f * s, midY - 4.0f * s));
            sink->AddLine(D2D1::Point2F(cx + 0.5f * s, midY + 4.0f * s));
            sink->AddLine(D2D1::Point2F(cx + 2.5f * s, midY - 3.0f * s));
            sink->AddLine(D2D1::Point2F(cx + 4.5f * s, midY));
            sink->AddLine(D2D1::Point2F(cx + 7.5f * s, midY));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            sink->Close();
            pRT->DrawGeometry(pWave.Get(), pBrush, strokeWidth);
        }
    }
}

void LucideIcons::DrawFileNetwork(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float minDim = (std::min)(bw, bh);
    // Optical scale: Activity Rail items (~48px) scale by 0.46f (~22px); Tab icons (~16px) scale by 0.88f (~14px)
    const float iconSize = (minDim > 28.0f) ? (minDim * 0.46f) : (minDim * 0.88f);
    const float s = iconSize / 24.0f;
    const float cx = (bounds.left + bounds.right) * 0.5f;
    const float cy = (bounds.top + bounds.bottom) * 0.5f;

    const float sw = (minDim > 28.0f) ? (strokeWidth * s * 1.15f) : (strokeWidth * 0.95f);
    const float rCen = 3.0f * s;
    const float rSat = 2.0f * s;

    // 5 Satellite nodes matching user reference image
    const D2D1_POINT_2F satellites[5] = {
        D2D1::Point2F(cx - 6.2f * s, cy - 6.2f * s), // Top-Left
        D2D1::Point2F(cx + 3.2f * s, cy - 7.5f * s), // Top-Right
        D2D1::Point2F(cx + 7.8f * s, cy - 0.5f * s), // Right-Mid
        D2D1::Point2F(cx + 4.2f * s, cy + 7.5f * s), // Bottom-Right
        D2D1::Point2F(cx - 6.0f * s, cy + 6.0f * s)  // Bottom-Left
    };

    // Draw connecting spokes stopping cleanly at circle perimeters
    for (int i = 0; i < 5; ++i) {
        float dx = satellites[i].x - cx;
        float dy = satellites[i].y - cy;
        float len = std::sqrt(dx * dx + dy * dy);
        if (len > 0.001f) {
            float ux = dx / len;
            float uy = dy / len;
            D2D1_POINT_2F pStart = D2D1::Point2F(cx + ux * rCen, cy + uy * rCen);
            D2D1_POINT_2F pEnd = D2D1::Point2F(satellites[i].x - ux * rSat, satellites[i].y - uy * rSat);
            pRT->DrawLine(pStart, pEnd, pBrush, sw, m_pStrokeStyle.Get());
        }
        // Draw satellite circle ring
        pRT->DrawEllipse(D2D1::Ellipse(satellites[i], rSat, rSat), pBrush, sw, m_pStrokeStyle.Get());
    }

    // Draw central hub circle ring
    pRT->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rCen, rCen), pBrush, sw, m_pStrokeStyle.Get());
}

void LucideIcons::DrawBell(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<Microsoft::WRL::ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));
    const float w = bounds.right - bounds.left;
    const float h = bounds.bottom - bounds.top;
    const float s = (std::min)(w, h) / 24.0f;
    const float ox = bounds.left + (w - 24.0f * s) * 0.5f;
    const float oy = bounds.top + (h - 24.0f * s) * 0.5f;

    Microsoft::WRL::ComPtr<ID2D1Factory> pFactory;
    pRT->GetFactory(&pFactory);
    if (pFactory) {
        Microsoft::WRL::ComPtr<ID2D1PathGeometry> pGeo;
        if (SUCCEEDED(pFactory->CreatePathGeometry(&pGeo))) {
            Microsoft::WRL::ComPtr<ID2D1GeometrySink> pSink;
            if (SUCCEEDED(pGeo->Open(&pSink))) {
                // Smooth Lucide-style bell dome & flared skirt
                pSink->BeginFigure(MapPoint(6.0f, 10.5f, ox, oy, s), D2D1_FIGURE_BEGIN_HOLLOW);
                pSink->AddBezier(D2D1::BezierSegment(
                    MapPoint(6.0f, 6.2f, ox, oy, s),
                    MapPoint(8.5f, 3.5f, ox, oy, s),
                    MapPoint(12.0f, 3.5f, ox, oy, s)));
                pSink->AddBezier(D2D1::BezierSegment(
                    MapPoint(15.5f, 3.5f, ox, oy, s),
                    MapPoint(18.0f, 6.2f, ox, oy, s),
                    MapPoint(18.0f, 10.5f, ox, oy, s)));
                pSink->AddBezier(D2D1::BezierSegment(
                    MapPoint(18.0f, 14.2f, ox, oy, s),
                    MapPoint(19.2f, 15.8f, ox, oy, s),
                    MapPoint(20.5f, 17.0f, ox, oy, s)));
                pSink->AddLine(MapPoint(3.5f, 17.0f, ox, oy, s));
                pSink->AddBezier(D2D1::BezierSegment(
                    MapPoint(4.8f, 15.8f, ox, oy, s),
                    MapPoint(6.0f, 14.2f, ox, oy, s),
                    MapPoint(6.0f, 10.5f, ox, oy, s)));
                pSink->EndFigure(D2D1_FIGURE_END_OPEN);
                pSink->Close();
                pRT->DrawGeometry(pGeo.Get(), pBrush, strokeWidth, m_pStrokeStyle.Get());
            }
        }
        // Curved clapper arc at bottom
        Microsoft::WRL::ComPtr<ID2D1PathGeometry> pClap;
        if (SUCCEEDED(pFactory->CreatePathGeometry(&pClap))) {
            Microsoft::WRL::ComPtr<ID2D1GeometrySink> pSink;
            if (SUCCEEDED(pClap->Open(&pSink))) {
                pSink->BeginFigure(MapPoint(10.0f, 19.2f, ox, oy, s), D2D1_FIGURE_BEGIN_HOLLOW);
                pSink->AddBezier(D2D1::BezierSegment(
                    MapPoint(10.6f, 20.8f, ox, oy, s),
                    MapPoint(13.4f, 20.8f, ox, oy, s),
                    MapPoint(14.0f, 19.2f, ox, oy, s)));
                pSink->EndFigure(D2D1_FIGURE_END_OPEN);
                pSink->Close();
                pRT->DrawGeometry(pClap.Get(), pBrush, strokeWidth, m_pStrokeStyle.Get());
            }
        }
    }
}

void LucideIcons::DrawGitHub(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    const float w = bounds.right - bounds.left;
    const float h = bounds.bottom - bounds.top;
    const float s = (std::min)(w, h) / 24.0f;
    const float ox = bounds.left + (w - 24.0f * s) * 0.5f;
    const float oy = bounds.top + (h - 24.0f * s) * 0.5f;

    // GitHub Octocat silhouette mark
    // Circular body outline
    pRT->DrawEllipse(D2D1::Ellipse(MapPoint(12.0f, 12.0f, ox, oy, s), 8.5f * s, 8.5f * s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    // Pointed cat ears
    pRT->DrawLine(MapPoint(8.2f, 6.2f, ox, oy, s), MapPoint(9.4f, 9.2f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(15.8f, 6.2f, ox, oy, s), MapPoint(14.6f, 9.2f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    // Lower chest curve
    pRT->DrawLine(MapPoint(9.5f, 15.0f, ox, oy, s), MapPoint(12.0f, 17.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(12.0f, 17.0f, ox, oy, s), MapPoint(14.5f, 15.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawUser(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<Microsoft::WRL::ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float w = bounds.right - bounds.left;
    const float h = bounds.bottom - bounds.top;
    const float s = (std::min)(w, h) / 24.0f;
    const float ox = bounds.left + (w - 24.0f * s) * 0.5f;
    const float oy = bounds.top + (h - 24.0f * s) * 0.5f;

    // 1. User Head (Circle at cx=12, cy=7, radius=4)
    pRT->DrawEllipse(D2D1::Ellipse(MapPoint(12.0f, 7.0f, ox, oy, s), 4.0f * s, 4.0f * s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // 2. User Shoulders / Body (Lucide path: M19 21v-2a4 4 0 0 0-4-4H9a4 4 0 0 0-4 4v2)
    Microsoft::WRL::ComPtr<ID2D1Factory> pFactory;
    pRT->GetFactory(&pFactory);
    if (pFactory) {
        Microsoft::WRL::ComPtr<ID2D1PathGeometry> pPath;
        if (SUCCEEDED(pFactory->CreatePathGeometry(&pPath)) && pPath) {
            Microsoft::WRL::ComPtr<ID2D1GeometrySink> pSink;
            if (SUCCEEDED(pPath->Open(&pSink)) && pSink) {
                pSink->BeginFigure(MapPoint(5.0f, 21.0f, ox, oy, s), D2D1_FIGURE_BEGIN_HOLLOW);
                pSink->AddLine(MapPoint(5.0f, 19.0f, ox, oy, s));
                pSink->AddArc(D2D1::ArcSegment(
                    MapPoint(9.0f, 15.0f, ox, oy, s),
                    D2D1::SizeF(4.0f * s, 4.0f * s),
                    0.0f,
                    D2D1_SWEEP_DIRECTION_CLOCKWISE,
                    D2D1_ARC_SIZE_SMALL
                ));
                pSink->AddLine(MapPoint(15.0f, 15.0f, ox, oy, s));
                pSink->AddArc(D2D1::ArcSegment(
                    MapPoint(19.0f, 19.0f, ox, oy, s),
                    D2D1::SizeF(4.0f * s, 4.0f * s),
                    0.0f,
                    D2D1_SWEEP_DIRECTION_CLOCKWISE,
                    D2D1_ARC_SIZE_SMALL
                ));
                pSink->AddLine(MapPoint(19.0f, 21.0f, ox, oy, s));
                pSink->EndFigure(D2D1_FIGURE_END_OPEN);
                pSink->Close();
                pRT->DrawGeometry(pPath.Get(), pBrush, strokeWidth, m_pStrokeStyle.Get());
            }
        }
    }
}

void LucideIcons::DrawApi(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<Microsoft::WRL::ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));
    ID2D1StrokeStyle* st = m_pStrokeStyle.Get();

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float minDim = (std::min)(bw, bh);
    const float iconSize = (minDim > 22.0f) ? (minDim * 0.52f) : (minDim * 0.84f);
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) * 0.5f;
    const float oy = bounds.top + (bh - 24.0f * s) * 0.5f;

    // Crisp Lucide Send (API Request Paper-Plane) + Endpoint Signal
    // Outer paper-plane silhouette: (21.5, 2.5) -> (14.5, 21.5) -> (10.5, 13.5) -> (2.5, 9.5) -> (21.5, 2.5)
    const D2D1_POINT_2F tip   = MapPoint(21.0f, 3.0f, ox, oy, s);
    const D2D1_POINT_2F tailR = MapPoint(14.5f, 21.0f, ox, oy, s);
    const D2D1_POINT_2F fold  = MapPoint(10.8f, 13.2f, ox, oy, s);
    const D2D1_POINT_2F tailL = MapPoint(3.0f, 9.5f, ox, oy, s);

    pRT->DrawLine(tip, tailR, pBrush, strokeWidth, st);
    pRT->DrawLine(tailR, fold, pBrush, strokeWidth, st);
    pRT->DrawLine(fold, tailL, pBrush, strokeWidth, st);
    pRT->DrawLine(tailL, tip, pBrush, strokeWidth, st);
    // Center crease from tip to fold
    pRT->DrawLine(tip, fold, pBrush, strokeWidth * 0.9f, st);
}

void LucideIcons::DrawRemoteExplorer(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, ID2D1Brush* /*pBgBrush*/, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<Microsoft::WRL::ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float minDim = (std::min)(bw, bh);
    const float iconSize = (minDim > 28.0f) ? (minDim * 0.56f) : (minDim * 0.88f);
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) * 0.5f;
    const float oy = bounds.top + (bh - 24.0f * s) * 0.5f;

    ComPtr<ID2D1Factory> pFactory;
    pRT->GetFactory(&pFactory);
    if (!pFactory) return;

    // 1. Monitor bezel (open figure notched cleanly around the bottom-right circular badge)
    ComPtr<ID2D1PathGeometry> pBezel;
    if (SUCCEEDED(pFactory->CreatePathGeometry(&pBezel))) {
        ComPtr<ID2D1GeometrySink> sink;
        if (SUCCEEDED(pBezel->Open(&sink))) {
            const float r = 1.6f * s;
            sink->BeginFigure(MapPoint(10.6f, 15.0f, ox, oy, s), D2D1_FIGURE_BEGIN_HOLLOW);
            // Bottom-left rounded corner
            sink->AddLine(MapPoint(2.5f + 1.6f, 15.0f, ox, oy, s));
            sink->AddArc(D2D1::ArcSegment(MapPoint(2.5f, 15.0f - 1.6f, ox, oy, s), D2D1::SizeF(r, r), 0.0f, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
            // Top-left rounded corner
            sink->AddLine(MapPoint(2.5f, 3.0f + 1.6f, ox, oy, s));
            sink->AddArc(D2D1::ArcSegment(MapPoint(2.5f + 1.6f, 3.0f, ox, oy, s), D2D1::SizeF(r, r), 0.0f, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
            // Top-right rounded corner
            sink->AddLine(MapPoint(19.5f - 1.6f, 3.0f, ox, oy, s));
            sink->AddArc(D2D1::ArcSegment(MapPoint(19.5f, 3.0f + 1.6f, ox, oy, s), D2D1::SizeF(r, r), 0.0f, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
            // Right side stopping cleanly above badge circle
            sink->AddLine(MapPoint(19.5f, 10.2f, ox, oy, s));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            sink->Close();
            pRT->DrawGeometry(pBezel.Get(), pBrush, strokeWidth, m_pStrokeStyle.Get());
        }
    }

    // 2. Monitor neck & left-trimmed stand base
    pRT->DrawLine(MapPoint(9.2f, 15.0f, ox, oy, s), MapPoint(9.2f, 18.2f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(5.6f, 18.2f, ox, oy, s), MapPoint(11.0f, 18.2f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // 3. Bottom-right circular badge containing opposing remote chevrons (><)
    const D2D1_POINT_2F badgeCenter = MapPoint(17.0f, 16.0f, ox, oy, s);
    const float badgeR = 5.0f * s;
    pRT->DrawEllipse(D2D1::Ellipse(badgeCenter, badgeR, badgeR), pBrush, strokeWidth, m_pStrokeStyle.Get());

    const float arrowStroke = (std::max)(1.05f, strokeWidth * 0.80f);
    // Upper-left chevron '>' inside badge
    pRT->DrawLine(MapPoint(14.7f, 13.7f, ox, oy, s), MapPoint(17.1f, 15.5f, ox, oy, s), pBrush, arrowStroke, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(17.1f, 15.5f, ox, oy, s), MapPoint(14.7f, 17.3f, ox, oy, s), pBrush, arrowStroke, m_pStrokeStyle.Get());
    // Lower-right chevron '<' inside badge
    pRT->DrawLine(MapPoint(19.3f, 14.7f, ox, oy, s), MapPoint(16.9f, 16.5f, ox, oy, s), pBrush, arrowStroke, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(16.9f, 16.5f, ox, oy, s), MapPoint(19.3f, 18.3f, ox, oy, s), pBrush, arrowStroke, m_pStrokeStyle.Get());
}

void LucideIcons::DrawRemoteArrows(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<Microsoft::WRL::ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float minDim = (std::min)(bw, bh);
    const float iconSize = (minDim > 26.0f) ? (minDim * 0.56f) : (minDim * 0.82f);
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) * 0.5f;
    const float oy = bounds.top + (bh - 24.0f * s) * 0.5f;

    // Upper-left chevron '>'
    pRT->DrawLine(MapPoint(4.5f, 4.0f, ox, oy, s), MapPoint(12.2f, 10.2f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(12.2f, 10.2f, ox, oy, s), MapPoint(4.5f, 16.4f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // Lower-right chevron '<'
    pRT->DrawLine(MapPoint(19.5f, 7.6f, ox, oy, s), MapPoint(11.8f, 13.8f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(11.8f, 13.8f, ox, oy, s), MapPoint(19.5f, 20.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawFilePlus(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<Microsoft::WRL::ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float minDim = (std::min)(bw, bh);
    const float iconSize = (minDim > 26.0f) ? (minDim * 0.62f) : (minDim * 0.88f);
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) * 0.5f;
    const float oy = bounds.top + (bh - 24.0f * s) * 0.5f;

    // File sheet perimeter stopping cleanly before bottom-right '+' badge (matching VS Code Explorer icon)
    pRT->DrawLine(MapPoint(4.5f, 3.0f, ox, oy, s), MapPoint(13.5f, 3.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(13.5f, 3.0f, ox, oy, s), MapPoint(18.5f, 8.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(18.5f, 8.0f, ox, oy, s), MapPoint(18.5f, 11.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(4.5f, 3.0f, ox, oy, s), MapPoint(4.5f, 20.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(4.5f, 20.5f, ox, oy, s), MapPoint(11.0f, 20.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    // Dog-ear fold lines
    pRT->DrawLine(MapPoint(13.5f, 3.0f, ox, oy, s), MapPoint(13.5f, 8.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(13.5f, 8.0f, ox, oy, s), MapPoint(18.5f, 8.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    // Upright '+' in bottom-right corner
    pRT->DrawLine(MapPoint(16.5f, 14.0f, ox, oy, s), MapPoint(16.5f, 21.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(12.75f, 17.75f, ox, oy, s), MapPoint(20.25f, 17.75f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawFolderPlus(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<Microsoft::WRL::ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float minDim = (std::min)(bw, bh);
    const float iconSize = (minDim > 26.0f) ? (minDim * 0.62f) : (minDim * 0.88f);
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) * 0.5f;
    const float oy = bounds.top + (bh - 24.0f * s) * 0.5f;

    // Folder top tab & spine stopping cleanly before bottom-right '+' badge (matching VS Code Explorer icon)
    pRT->DrawLine(MapPoint(2.5f, 4.5f, ox, oy, s), MapPoint(9.2f, 4.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(9.2f, 4.5f, ox, oy, s), MapPoint(11.4f, 6.8f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(11.4f, 6.8f, ox, oy, s), MapPoint(20.5f, 6.8f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(20.5f, 6.8f, ox, oy, s), MapPoint(20.5f, 11.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    // Horizontal inner tab divider line
    pRT->DrawLine(MapPoint(2.5f, 9.2f, ox, oy, s), MapPoint(20.5f, 9.2f, ox, oy, s), pBrush, strokeWidth * 0.9f, m_pStrokeStyle.Get());
    // Left wall & partial bottom wall
    pRT->DrawLine(MapPoint(2.5f, 4.5f, ox, oy, s), MapPoint(2.5f, 19.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(2.5f, 19.5f, ox, oy, s), MapPoint(11.0f, 19.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    // Upright '+' in bottom-right corner
    pRT->DrawLine(MapPoint(16.8f, 14.0f, ox, oy, s), MapPoint(16.8f, 21.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(13.05f, 17.75f, ox, oy, s), MapPoint(20.55f, 17.75f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawCloudUpload(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<Microsoft::WRL::ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float minDim = (std::min)(bw, bh);
    const float iconSize = (minDim > 26.0f) ? (minDim * 0.62f) : (minDim * 0.88f);
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) * 0.5f;
    const float oy = bounds.top + (bh - 24.0f * s) * 0.5f;

    ComPtr<ID2D1Factory> pFactory;
    pRT->GetFactory(&pFactory);
    if (pFactory) {
        ComPtr<ID2D1PathGeometry> pCloudGeo;
        if (SUCCEEDED(pFactory->CreatePathGeometry(&pCloudGeo))) {
            ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(pCloudGeo->Open(&sink))) {
                // Cloud silhouette open at bottom center for the upload arrow stem
                sink->BeginFigure(MapPoint(7.5f, 18.0f, ox, oy, s), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddLine(MapPoint(6.2f, 18.0f, ox, oy, s));
                sink->AddArc(D2D1::ArcSegment(MapPoint(6.4f, 9.6f, ox, oy, s), D2D1::SizeF(4.2f * s, 4.2f * s), 0.0f, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
                sink->AddArc(D2D1::ArcSegment(MapPoint(16.6f, 8.8f, ox, oy, s), D2D1::SizeF(5.4f * s, 5.4f * s), 0.0f, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_LARGE));
                sink->AddArc(D2D1::ArcSegment(MapPoint(17.8f, 18.0f, ox, oy, s), D2D1::SizeF(4.4f * s, 4.4f * s), 0.0f, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
                sink->AddLine(MapPoint(16.5f, 18.0f, ox, oy, s));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
                sink->Close();
                pRT->DrawGeometry(pCloudGeo.Get(), pBrush, strokeWidth, m_pStrokeStyle.Get());
            }
        }
    }
    // Centered upright upload arrow
    pRT->DrawLine(MapPoint(12.0f, 12.2f, ox, oy, s), MapPoint(12.0f, 20.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(8.8f, 15.2f, ox, oy, s), MapPoint(12.0f, 12.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(12.0f, 12.0f, ox, oy, s), MapPoint(15.2f, 15.2f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawLock(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<Microsoft::WRL::ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float minDim = (std::min)(bw, bh);
    const float iconSize = (minDim > 26.0f) ? (minDim * 0.60f) : (minDim * 0.86f);
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) * 0.5f;
    const float oy = bounds.top + (bh - 24.0f * s) * 0.5f;

    // Rounded padlock body
    D2D1_RECT_F rcBody = D2D1::RectF(ox + 4.5f * s, oy + 11.0f * s, ox + 19.5f * s, oy + 20.5f * s);
    pRT->DrawRoundedRectangle(D2D1::RoundedRect(rcBody, 2.2f * s, 2.2f * s), pBrush, strokeWidth, m_pStrokeStyle.Get());

    // Upright U-shackle on top
    ComPtr<ID2D1Factory> pFactory;
    pRT->GetFactory(&pFactory);
    if (pFactory) {
        ComPtr<ID2D1PathGeometry> pShackle;
        if (SUCCEEDED(pFactory->CreatePathGeometry(&pShackle))) {
            ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(pShackle->Open(&sink))) {
                sink->BeginFigure(MapPoint(7.5f, 11.0f, ox, oy, s), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddLine(MapPoint(7.5f, 7.6f, ox, oy, s));
                sink->AddArc(D2D1::ArcSegment(MapPoint(16.5f, 7.6f, ox, oy, s), D2D1::SizeF(4.5f * s, 4.5f * s), 0.0f, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
                sink->AddLine(MapPoint(16.5f, 11.0f, ox, oy, s));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
                sink->Close();
                pRT->DrawGeometry(pShackle.Get(), pBrush, strokeWidth, m_pStrokeStyle.Get());
            }
        }
    }
    // Small keyhole dot
    pRT->FillEllipse(D2D1::Ellipse(MapPoint(12.0f, 15.6f, ox, oy, s), 1.3f * s, 1.3f * s), pBrush);
}

void LucideIcons::DrawGlobe(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<Microsoft::WRL::ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float minDim = (std::min)(bw, bh);
    const float iconSize = (minDim > 26.0f) ? (minDim * 0.60f) : (minDim * 0.86f);
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) * 0.5f;
    const float oy = bounds.top + (bh - 24.0f * s) * 0.5f;

    const D2D1_POINT_2F center = MapPoint(12.0f, 12.0f, ox, oy, s);
    const float r = 9.0f * s;
    pRT->DrawEllipse(D2D1::Ellipse(center, r, r), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawEllipse(D2D1::Ellipse(center, 4.2f * s, r), pBrush, strokeWidth * 0.9f, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(3.0f, 12.0f, ox, oy, s), MapPoint(21.0f, 12.0f, ox, oy, s), pBrush, strokeWidth * 0.9f, m_pStrokeStyle.Get());
}

void LucideIcons::DrawCheck(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<Microsoft::WRL::ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float minDim = (std::min)(bw, bh);
    const float iconSize = (minDim > 26.0f) ? (minDim * 0.60f) : (minDim * 0.86f);
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) * 0.5f;
    const float oy = bounds.top + (bh - 24.0f * s) * 0.5f;

    pRT->DrawLine(MapPoint(4.5f, 12.5f, ox, oy, s), MapPoint(9.5f, 17.5f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(9.5f, 17.5f, ox, oy, s), MapPoint(19.5f, 7.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawRefreshCw(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<Microsoft::WRL::ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float minDim = (std::min)(bw, bh);
    const float iconSize = (minDim > 26.0f) ? (minDim * 0.60f) : (minDim * 0.86f);
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) * 0.5f;
    const float oy = bounds.top + (bh - 24.0f * s) * 0.5f;

    ComPtr<ID2D1Factory> pFactory;
    pRT->GetFactory(&pFactory);
    if (pFactory) {
        ComPtr<ID2D1PathGeometry> pGeo;
        if (SUCCEEDED(pFactory->CreatePathGeometry(&pGeo))) {
            ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(pGeo->Open(&sink))) {
                sink->BeginFigure(MapPoint(20.0f, 12.5f, ox, oy, s), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddArc(D2D1::ArcSegment(MapPoint(18.5f, 7.2f, ox, oy, s), D2D1::SizeF(8.0f * s, 8.0f * s), 0.0f, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_LARGE));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
                sink->Close();
                pRT->DrawGeometry(pGeo.Get(), pBrush, strokeWidth, m_pStrokeStyle.Get());
            }
        }
    }
    pRT->DrawLine(MapPoint(19.5f, 3.8f, ox, oy, s), MapPoint(19.5f, 8.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
    pRT->DrawLine(MapPoint(19.5f, 8.0f, ox, oy, s), MapPoint(15.2f, 8.0f, ox, oy, s), pBrush, strokeWidth, m_pStrokeStyle.Get());
}

void LucideIcons::DrawDebugActionIcon(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, int actionId, ID2D1Brush* pBrush, float strokeWidth) {
    if (!pRT || !pBrush) return;
    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float minDim = (std::min)(bw, bh);
    if (minDim <= 2.0f) return;

    const float scale = (std::max)(0.65f, minDim / 18.0f);
    const float cx = bounds.left + bw * 0.5f;
    const float cy = bounds.top + bh * 0.5f;

    ComPtr<ID2D1Factory> pFactory;
    pRT->GetFactory(&pFactory);
    ComPtr<ID2D1StrokeStyle> roundStyle;
    if (pFactory) {
        D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND, 10.0f, D2D1_DASH_STYLE_SOLID, 0.0f);
        pFactory->CreateStrokeStyle(&props, nullptr, 0, &roundStyle);
    }
    ID2D1StrokeStyle* st = roundStyle.Get();

    switch (actionId) {
        case 1: { // Continue (upright crisp play triangle)
            float r = 4.0f * scale;
            float dx = 3.5f * scale;
            pRT->DrawLine(D2D1::Point2F(cx - dx * 0.85f, cy - r), D2D1::Point2F(cx + dx, cy), pBrush, strokeWidth, st);
            pRT->DrawLine(D2D1::Point2F(cx + dx, cy), D2D1::Point2F(cx - dx * 0.85f, cy + r), pBrush, strokeWidth, st);
            pRT->DrawLine(D2D1::Point2F(cx - dx * 0.85f, cy + r), D2D1::Point2F(cx - dx * 0.85f, cy - r), pBrush, strokeWidth, st);
            break;
        }
        case 2: { // Pause (upright twin bars)
            float dx = 2.4f * scale;
            float dy = 3.8f * scale;
            pRT->DrawLine(D2D1::Point2F(cx - dx, cy - dy), D2D1::Point2F(cx - dx, cy + dy), pBrush, strokeWidth * 1.15f, st);
            pRT->DrawLine(D2D1::Point2F(cx + dx, cy - dy), D2D1::Point2F(cx + dx, cy + dy), pBrush, strokeWidth * 1.15f, st);
            break;
        }
        case 3: { // Step Over (upright arch over center dot)
            if (pFactory) {
                ComPtr<ID2D1PathGeometry> pGeo;
                if (SUCCEEDED(pFactory->CreatePathGeometry(&pGeo))) {
                    ComPtr<ID2D1GeometrySink> sink;
                    if (SUCCEEDED(pGeo->Open(&sink))) {
                        sink->BeginFigure(D2D1::Point2F(cx - 4.4f * scale, cy + 0.8f * scale), D2D1_FIGURE_BEGIN_HOLLOW);
                        sink->AddArc(D2D1::ArcSegment(
                            D2D1::Point2F(cx + 4.4f * scale, cy + 0.8f * scale),
                            D2D1::SizeF(4.6f * scale, 4.6f * scale),
                            0.0f, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
                        sink->EndFigure(D2D1_FIGURE_END_OPEN);
                        sink->Close();
                        pRT->DrawGeometry(pGeo.Get(), pBrush, strokeWidth, st);
                    }
                }
            } else {
                pRT->DrawLine(D2D1::Point2F(cx - 4.0f * scale, cy + 1.0f * scale), D2D1::Point2F(cx - 2.0f * scale, cy - 3.0f * scale), pBrush, strokeWidth, st);
                pRT->DrawLine(D2D1::Point2F(cx - 2.0f * scale, cy - 3.0f * scale), D2D1::Point2F(cx + 2.0f * scale, cy - 3.0f * scale), pBrush, strokeWidth, st);
                pRT->DrawLine(D2D1::Point2F(cx + 2.0f * scale, cy - 3.0f * scale), D2D1::Point2F(cx + 4.0f * scale, cy + 1.0f * scale), pBrush, strokeWidth, st);
            }
            pRT->DrawLine(D2D1::Point2F(cx + 1.8f * scale, cy + 0.8f * scale), D2D1::Point2F(cx + 4.4f * scale, cy + 0.8f * scale), pBrush, strokeWidth, st);
            pRT->DrawLine(D2D1::Point2F(cx + 4.4f * scale, cy - 1.8f * scale), D2D1::Point2F(cx + 4.4f * scale, cy + 0.8f * scale), pBrush, strokeWidth, st);
            pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy + 3.4f * scale), 1.3f * scale, 1.3f * scale), pBrush);
            break;
        }
        case 4: { // Step Into (vertical down arrow onto dot)
            pRT->DrawLine(D2D1::Point2F(cx, cy - 4.6f * scale), D2D1::Point2F(cx, cy + 1.2f * scale), pBrush, strokeWidth, st);
            pRT->DrawLine(D2D1::Point2F(cx - 2.8f * scale, cy - 1.6f * scale), D2D1::Point2F(cx, cy + 1.2f * scale), pBrush, strokeWidth, st);
            pRT->DrawLine(D2D1::Point2F(cx + 2.8f * scale, cy - 1.6f * scale), D2D1::Point2F(cx, cy + 1.2f * scale), pBrush, strokeWidth, st);
            pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy + 3.8f * scale), 1.3f * scale, 1.3f * scale), pBrush);
            break;
        }
        case 5: { // Step Out (vertical up arrow from dot)
            pRT->DrawLine(D2D1::Point2F(cx, cy + 1.6f * scale), D2D1::Point2F(cx, cy - 4.4f * scale), pBrush, strokeWidth, st);
            pRT->DrawLine(D2D1::Point2F(cx - 2.8f * scale, cy - 1.6f * scale), D2D1::Point2F(cx, cy - 4.4f * scale), pBrush, strokeWidth, st);
            pRT->DrawLine(D2D1::Point2F(cx + 2.8f * scale, cy - 1.6f * scale), D2D1::Point2F(cx, cy - 4.4f * scale), pBrush, strokeWidth, st);
            pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy + 4.0f * scale), 1.3f * scale, 1.3f * scale), pBrush);
            break;
        }
        case 6: { // Restart (upright open circular arc + arrowhead)
            float r = 4.1f * scale;
            if (pFactory) {
                ComPtr<ID2D1PathGeometry> pGeo;
                if (SUCCEEDED(pFactory->CreatePathGeometry(&pGeo))) {
                    ComPtr<ID2D1GeometrySink> sink;
                    if (SUCCEEDED(pGeo->Open(&sink))) {
                        sink->BeginFigure(D2D1::Point2F(cx + r, cy), D2D1_FIGURE_BEGIN_HOLLOW);
                        sink->AddArc(D2D1::ArcSegment(
                            D2D1::Point2F(cx + r * 0.72f, cy - r * 0.70f),
                            D2D1::SizeF(r, r),
                            0.0f, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_LARGE));
                        sink->EndFigure(D2D1_FIGURE_END_OPEN);
                        sink->Close();
                        pRT->DrawGeometry(pGeo.Get(), pBrush, strokeWidth, st);
                    }
                }
            } else {
                pRT->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r, r), pBrush, strokeWidth, st);
            }
            pRT->DrawLine(D2D1::Point2F(cx + r * 0.72f, cy - r * 0.70f - 2.6f * scale),
                          D2D1::Point2F(cx + r * 0.72f, cy - r * 0.70f), pBrush, strokeWidth, st);
            pRT->DrawLine(D2D1::Point2F(cx + r * 0.72f - 2.6f * scale, cy - r * 0.70f),
                          D2D1::Point2F(cx + r * 0.72f, cy - r * 0.70f), pBrush, strokeWidth, st);
            break;
        }
        case 7: { // Stop (rounded solid square)
            float hs = 3.5f * scale;
            pRT->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - hs, cy - hs, cx + hs, cy + hs), 1.6f * scale, 1.6f * scale), pBrush);
            break;
        }
        default: break;
    }
}

void LucideIcons::DrawTag(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.85f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) * 0.5f;
    const float oy = bounds.top + (bh - 24.0f * s) * 0.5f;

    // Angled Lucide tag silhouette: (12, 2) -> (3, 2) -> (3, 11) -> (12.5, 20.5) -> (21.5, 11.5) -> (12, 2)
    const D2D1_POINT_2F p1 = MapPoint(11.5f, 2.5f, ox, oy, s);
    const D2D1_POINT_2F p2 = MapPoint(3.0f, 2.5f, ox, oy, s);
    const D2D1_POINT_2F p3 = MapPoint(3.0f, 11.0f, ox, oy, s);
    const D2D1_POINT_2F p4 = MapPoint(12.2f, 20.2f, ox, oy, s);
    const D2D1_POINT_2F p5 = MapPoint(20.7f, 11.7f, ox, oy, s);
    ID2D1StrokeStyle* st = m_pStrokeStyle.Get();
    pRT->DrawLine(p1, p2, pBrush, strokeWidth, st);
    pRT->DrawLine(p2, p3, pBrush, strokeWidth, st);
    pRT->DrawLine(p3, p4, pBrush, strokeWidth, st);
    pRT->DrawLine(p4, p5, pBrush, strokeWidth, st);
    pRT->DrawLine(p5, p1, pBrush, strokeWidth, st);

    // Tag eyelet dot near top-left corner
    pRT->FillEllipse(D2D1::Ellipse(MapPoint(7.5f, 7.0f, ox, oy, s), 1.4f * s, 1.4f * s), pBrush);
}

void LucideIcons::DrawTaskRunner(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));
    ID2D1StrokeStyle* st = m_pStrokeStyle.Get();

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.88f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) * 0.5f;
    const float oy = bounds.top + (bh - 24.0f * s) * 0.5f;

    // Task list card outline (open at bottom-right for play badge)
    pRT->DrawLine(MapPoint(4.0f, 5.0f, ox, oy, s), MapPoint(17.0f, 5.0f, ox, oy, s), pBrush, strokeWidth, st);
    pRT->DrawLine(MapPoint(4.0f, 5.0f, ox, oy, s), MapPoint(4.0f, 19.0f, ox, oy, s), pBrush, strokeWidth, st);
    pRT->DrawLine(MapPoint(4.0f, 19.0f, ox, oy, s), MapPoint(11.0f, 19.0f, ox, oy, s), pBrush, strokeWidth, st);
    pRT->DrawLine(MapPoint(17.0f, 5.0f, ox, oy, s), MapPoint(17.0f, 10.5f, ox, oy, s), pBrush, strokeWidth, st);

    // Two task lines inside
    pRT->DrawLine(MapPoint(7.5f, 9.5f, ox, oy, s), MapPoint(13.5f, 9.5f, ox, oy, s), pBrush, strokeWidth, st);
    pRT->DrawLine(MapPoint(7.5f, 14.0f, ox, oy, s), MapPoint(11.5f, 14.0f, ox, oy, s), pBrush, strokeWidth, st);

    // Crisp play triangle badge in bottom-right
    D2D1_POINT_2F t1 = MapPoint(14.5f, 13.0f, ox, oy, s);
    D2D1_POINT_2F t2 = MapPoint(21.0f, 16.8f, ox, oy, s);
    D2D1_POINT_2F t3 = MapPoint(14.5f, 20.6f, ox, oy, s);
    pRT->DrawLine(t1, t2, pBrush, strokeWidth, st);
    pRT->DrawLine(t2, t3, pBrush, strokeWidth, st);
    pRT->DrawLine(t3, t1, pBrush, strokeWidth, st);
}

void LucideIcons::DrawSqlConsole(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));
    ID2D1StrokeStyle* st = m_pStrokeStyle.Get();

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.88f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) * 0.5f;
    const float oy = bounds.top + (bh - 24.0f * s) * 0.5f;

    // Compact database drum on top-left (3..15 x, 3..15 y)
    pRT->DrawEllipse(D2D1::Ellipse(MapPoint(9.0f, 5.5f, ox, oy, s), 5.5f * s, 2.2f * s), pBrush, strokeWidth, st);
    pRT->DrawLine(MapPoint(3.5f, 5.5f, ox, oy, s), MapPoint(3.5f, 15.5f, ox, oy, s), pBrush, strokeWidth, st);
    pRT->DrawLine(MapPoint(14.5f, 5.5f, ox, oy, s), MapPoint(14.5f, 10.5f, ox, oy, s), pBrush, strokeWidth, st);

    ComPtr<ID2D1Factory> pFactory;
    pRT->GetFactory(&pFactory);
    if (pFactory) {
        auto drawArc = [&](float yMid) {
            ComPtr<ID2D1PathGeometry> pGeo;
            if (SUCCEEDED(pFactory->CreatePathGeometry(&pGeo))) {
                ComPtr<ID2D1GeometrySink> sink;
                if (SUCCEEDED(pGeo->Open(&sink))) {
                    sink->BeginFigure(MapPoint(3.5f, yMid, ox, oy, s), D2D1_FIGURE_BEGIN_HOLLOW);
                    sink->AddArc(D2D1::ArcSegment(
                        MapPoint(11.0f, yMid + 1.4f, ox, oy, s),
                        D2D1::SizeF(5.5f * s, 2.2f * s), 0.0f,
                        D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
                    sink->EndFigure(D2D1_FIGURE_END_OPEN);
                    sink->Close();
                    pRT->DrawGeometry(pGeo.Get(), pBrush, strokeWidth, st);
                }
            }
        };
        drawArc(10.5f);
        drawArc(15.5f);
    }

    // Console '>_' query badge on bottom-right
    pRT->DrawLine(MapPoint(13.0f, 14.0f, ox, oy, s), MapPoint(16.5f, 16.8f, ox, oy, s), pBrush, strokeWidth, st);
    pRT->DrawLine(MapPoint(16.5f, 16.8f, ox, oy, s), MapPoint(13.0f, 19.6f, ox, oy, s), pBrush, strokeWidth, st);
    pRT->DrawLine(MapPoint(17.5f, 19.6f, ox, oy, s), MapPoint(21.5f, 19.6f, ox, oy, s), pBrush, strokeWidth, st);
}

void LucideIcons::DrawDatabaseErd(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));
    ID2D1StrokeStyle* st = m_pStrokeStyle.Get();

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.88f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) * 0.5f;
    const float oy = bounds.top + (bh - 24.0f * s) * 0.5f;

    // Top-left entity table card
    D2D1_RECT_F t1 = D2D1::RectF(ox + 2.5f * s, oy + 3.0f * s, ox + 11.0f * s, oy + 10.5f * s);
    pRT->DrawRoundedRectangle(D2D1::RoundedRect(t1, 1.5f * s, 1.5f * s), pBrush, strokeWidth);
    pRT->DrawLine(MapPoint(2.5f, 6.0f, ox, oy, s), MapPoint(11.0f, 6.0f, ox, oy, s), pBrush, strokeWidth * 0.85f, st);

    // Bottom-right entity table card
    D2D1_RECT_F t2 = D2D1::RectF(ox + 13.0f * s, oy + 13.5f * s, ox + 21.5f * s, oy + 21.0f * s);
    pRT->DrawRoundedRectangle(D2D1::RoundedRect(t2, 1.5f * s, 1.5f * s), pBrush, strokeWidth);
    pRT->DrawLine(MapPoint(13.0f, 16.5f, ox, oy, s), MapPoint(21.5f, 16.5f, ox, oy, s), pBrush, strokeWidth * 0.85f, st);

    // Orthogonal ER relationship connector + crow's-foot fork
    pRT->DrawLine(MapPoint(11.0f, 7.0f, ox, oy, s), MapPoint(17.2f, 7.0f, ox, oy, s), pBrush, strokeWidth, st);
    pRT->DrawLine(MapPoint(17.2f, 7.0f, ox, oy, s), MapPoint(17.2f, 13.5f, ox, oy, s), pBrush, strokeWidth, st);
    pRT->DrawLine(MapPoint(15.2f, 13.5f, ox, oy, s), MapPoint(17.2f, 11.2f, ox, oy, s), pBrush, strokeWidth * 0.9f, st);
    pRT->DrawLine(MapPoint(19.2f, 13.5f, ox, oy, s), MapPoint(17.2f, 11.2f, ox, oy, s), pBrush, strokeWidth * 0.9f, st);
}

void LucideIcons::DrawAuditShield(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));
    ID2D1StrokeStyle* st = m_pStrokeStyle.Get();

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.88f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) * 0.5f;
    const float oy = bounds.top + (bh - 24.0f * s) * 0.5f;

    ComPtr<ID2D1Factory> pFactory;
    pRT->GetFactory(&pFactory);
    if (pFactory) {
        ComPtr<ID2D1PathGeometry> pShield;
        if (SUCCEEDED(pFactory->CreatePathGeometry(&pShield))) {
            ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(pShield->Open(&sink))) {
                sink->BeginFigure(MapPoint(12.0f, 2.5f, ox, oy, s), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddLine(MapPoint(19.5f, 5.5f, ox, oy, s));
                sink->AddLine(MapPoint(19.5f, 11.5f, ox, oy, s));
                sink->AddBezier(D2D1::BezierSegment(
                    MapPoint(19.5f, 16.5f, ox, oy, s),
                    MapPoint(16.0f, 19.5f, ox, oy, s),
                    MapPoint(12.0f, 21.5f, ox, oy, s)));
                sink->AddBezier(D2D1::BezierSegment(
                    MapPoint(8.0f, 19.5f, ox, oy, s),
                    MapPoint(4.5f, 16.5f, ox, oy, s),
                    MapPoint(4.5f, 11.5f, ox, oy, s)));
                sink->AddLine(MapPoint(4.5f, 5.5f, ox, oy, s));
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                sink->Close();
                pRT->DrawGeometry(pShield.Get(), pBrush, strokeWidth, st);
            }
        }
    }

    // Crisp audit checkmark inside shield
    pRT->DrawLine(MapPoint(8.8f, 12.0f, ox, oy, s), MapPoint(11.2f, 14.4f, ox, oy, s), pBrush, strokeWidth, st);
    pRT->DrawLine(MapPoint(11.2f, 14.4f, ox, oy, s), MapPoint(15.6f, 9.6f, ox, oy, s), pBrush, strokeWidth, st);
}

void LucideIcons::DrawKeySync(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));
    ID2D1StrokeStyle* st = m_pStrokeStyle.Get();

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.88f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) * 0.5f;
    const float oy = bounds.top + (bh - 24.0f * s) * 0.5f;

    // Key ring + blade
    pRT->DrawEllipse(D2D1::Ellipse(MapPoint(7.5f, 8.5f, ox, oy, s), 3.8f * s, 3.8f * s), pBrush, strokeWidth, st);
    pRT->DrawLine(MapPoint(11.3f, 8.5f, ox, oy, s), MapPoint(20.5f, 8.5f, ox, oy, s), pBrush, strokeWidth, st);
    pRT->DrawLine(MapPoint(16.5f, 8.5f, ox, oy, s), MapPoint(16.5f, 11.5f, ox, oy, s), pBrush, strokeWidth, st);
    pRT->DrawLine(MapPoint(19.5f, 8.5f, ox, oy, s), MapPoint(19.5f, 12.0f, ox, oy, s), pBrush, strokeWidth, st);

    // Bidirectional sync arrows underneath
    pRT->DrawLine(MapPoint(6.0f, 16.5f, ox, oy, s), MapPoint(18.0f, 16.5f, ox, oy, s), pBrush, strokeWidth, st);
    pRT->DrawLine(MapPoint(15.5f, 14.3f, ox, oy, s), MapPoint(18.0f, 16.5f, ox, oy, s), pBrush, strokeWidth, st);
    pRT->DrawLine(MapPoint(8.5f, 20.5f, ox, oy, s), MapPoint(6.0f, 18.3f, ox, oy, s), pBrush, strokeWidth, st);
    pRT->DrawLine(MapPoint(6.0f, 18.3f, ox, oy, s), MapPoint(15.0f, 18.3f, ox, oy, s), pBrush, strokeWidth, st);
}

void LucideIcons::DrawHeatmap(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.85f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) * 0.5f;
    const float oy = bounds.top + (bh - 24.0f * s) * 0.5f;

    // 3x3 contribution grid (varying filled vs outlined cells for heat intensity)
    const float xs[3] = { 3.5f, 9.75f, 16.0f };
    const float ys[3] = { 3.5f, 9.75f, 16.0f };
    const float cell = 4.5f;
    const bool filled[3][3] = {
        { false, true,  false },
        { true,  true,  true  },
        { false, true,  true  }
    };
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            D2D1_RECT_F rc = D2D1::RectF(ox + xs[c] * s, oy + ys[r] * s,
                                          ox + (xs[c] + cell) * s, oy + (ys[r] + cell) * s);
            D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(rc, 1.0f * s, 1.0f * s);
            if (filled[r][c]) {
                pRT->FillRoundedRectangle(rrc, pBrush);
            } else {
                pRT->DrawRoundedRectangle(rrc, pBrush, strokeWidth * 0.85f);
            }
        }
    }
}

void LucideIcons::DrawFindReferences(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));
    ID2D1StrokeStyle* st = m_pStrokeStyle.Get();

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.88f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) * 0.5f;
    const float oy = bounds.top + (bh - 24.0f * s) * 0.5f;

    // Search lens
    pRT->DrawEllipse(D2D1::Ellipse(MapPoint(10.0f, 10.0f, ox, oy, s), 5.8f * s, 5.8f * s), pBrush, strokeWidth, st);
    pRT->DrawLine(MapPoint(14.3f, 14.3f, ox, oy, s), MapPoint(19.8f, 19.8f, ox, oy, s), pBrush, strokeWidth * 1.1f, st);

    // Inner '<>' / node dot reference glyph
    pRT->FillEllipse(D2D1::Ellipse(MapPoint(10.0f, 10.0f, ox, oy, s), 1.6f * s, 1.6f * s), pBrush);
    // Reference satellite nodes on right
    pRT->FillEllipse(D2D1::Ellipse(MapPoint(19.5f, 5.5f, ox, oy, s), 1.5f * s, 1.5f * s), pBrush);
    pRT->FillEllipse(D2D1::Ellipse(MapPoint(20.5f, 11.5f, ox, oy, s), 1.5f * s, 1.5f * s), pBrush);
}

void LucideIcons::DrawCallHierarchy(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));
    ID2D1StrokeStyle* st = m_pStrokeStyle.Get();

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.88f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) * 0.5f;
    const float oy = bounds.top + (bh - 24.0f * s) * 0.5f;

    // Root node at top-center
    pRT->DrawRoundedRectangle(D2D1::RoundedRect(
        D2D1::RectF(ox + 8.5f * s, oy + 3.0f * s, ox + 15.5f * s, oy + 8.0f * s), 1.2f * s, 1.2f * s), pBrush, strokeWidth);
    // Two child nodes at bottom
    pRT->DrawRoundedRectangle(D2D1::RoundedRect(
        D2D1::RectF(ox + 3.0f * s, oy + 15.5f * s, ox + 10.0f * s, oy + 20.5f * s), 1.2f * s, 1.2f * s), pBrush, strokeWidth);
    pRT->DrawRoundedRectangle(D2D1::RoundedRect(
        D2D1::RectF(ox + 14.0f * s, oy + 15.5f * s, ox + 21.0f * s, oy + 20.5f * s), 1.2f * s, 1.2f * s), pBrush, strokeWidth);

    // Orthogonal hierarchy connectors
    pRT->DrawLine(MapPoint(12.0f, 8.0f, ox, oy, s), MapPoint(12.0f, 11.8f, ox, oy, s), pBrush, strokeWidth, st);
    pRT->DrawLine(MapPoint(6.5f, 11.8f, ox, oy, s), MapPoint(17.5f, 11.8f, ox, oy, s), pBrush, strokeWidth, st);
    pRT->DrawLine(MapPoint(6.5f, 11.8f, ox, oy, s), MapPoint(6.5f, 15.5f, ox, oy, s), pBrush, strokeWidth, st);
    pRT->DrawLine(MapPoint(17.5f, 11.8f, ox, oy, s), MapPoint(17.5f, 15.5f, ox, oy, s), pBrush, strokeWidth, st);
}

void LucideIcons::DrawDocumentOutline(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));
    ID2D1StrokeStyle* st = m_pStrokeStyle.Get();

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.88f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) * 0.5f;
    const float oy = bounds.top + (bh - 24.0f * s) * 0.5f;

    // Indented symbol tree lines + node dots
    pRT->FillEllipse(D2D1::Ellipse(MapPoint(4.5f, 6.0f, ox, oy, s), 1.5f * s, 1.5f * s), pBrush);
    pRT->DrawLine(MapPoint(8.5f, 6.0f, ox, oy, s), MapPoint(20.5f, 6.0f, ox, oy, s), pBrush, strokeWidth, st);

    pRT->FillEllipse(D2D1::Ellipse(MapPoint(8.5f, 12.0f, ox, oy, s), 1.4f * s, 1.4f * s), pBrush);
    pRT->DrawLine(MapPoint(12.0f, 12.0f, ox, oy, s), MapPoint(20.5f, 12.0f, ox, oy, s), pBrush, strokeWidth, st);

    pRT->FillEllipse(D2D1::Ellipse(MapPoint(8.5f, 18.0f, ox, oy, s), 1.4f * s, 1.4f * s), pBrush);
    pRT->DrawLine(MapPoint(12.0f, 18.0f, ox, oy, s), MapPoint(18.5f, 18.0f, ox, oy, s), pBrush, strokeWidth, st);

    // Tree guide line
    pRT->DrawLine(MapPoint(4.5f, 8.0f, ox, oy, s), MapPoint(4.5f, 18.0f, ox, oy, s), pBrush, strokeWidth * 0.85f, st);
}

void LucideIcons::DrawTraceCallPath(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));
    ID2D1StrokeStyle* st = m_pStrokeStyle.Get();

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.88f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) * 0.5f;
    const float oy = bounds.top + (bh - 24.0f * s) * 0.5f;

    // Start node -> step -> target arrow
    pRT->DrawEllipse(D2D1::Ellipse(MapPoint(5.5f, 6.5f, ox, oy, s), 2.3f * s, 2.3f * s), pBrush, strokeWidth, st);
    pRT->DrawLine(MapPoint(7.8f, 6.5f, ox, oy, s), MapPoint(14.5f, 6.5f, ox, oy, s), pBrush, strokeWidth, st);
    pRT->DrawLine(MapPoint(14.5f, 6.5f, ox, oy, s), MapPoint(14.5f, 17.5f, ox, oy, s), pBrush, strokeWidth, st);
    pRT->DrawLine(MapPoint(14.5f, 17.5f, ox, oy, s), MapPoint(20.0f, 17.5f, ox, oy, s), pBrush, strokeWidth, st);
    // Arrowhead
    pRT->DrawLine(MapPoint(17.5f, 14.8f, ox, oy, s), MapPoint(20.3f, 17.5f, ox, oy, s), pBrush, strokeWidth, st);
    pRT->DrawLine(MapPoint(17.5f, 20.2f, ox, oy, s), MapPoint(20.3f, 17.5f, ox, oy, s), pBrush, strokeWidth, st);
    // Secondary waypoint dot
    pRT->FillEllipse(D2D1::Ellipse(MapPoint(14.5f, 12.0f, ox, oy, s), 1.6f * s, 1.6f * s), pBrush);
}

void LucideIcons::DrawCodeMetrics(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));
    ID2D1StrokeStyle* st = m_pStrokeStyle.Get();

    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.88f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) * 0.5f;
    const float oy = bounds.top + (bh - 24.0f * s) * 0.5f;

    // Baseline axis
    pRT->DrawLine(MapPoint(3.5f, 20.0f, ox, oy, s), MapPoint(20.5f, 20.0f, ox, oy, s), pBrush, strokeWidth, st);
    // 3 rounded vertical metric bars
    pRT->DrawRoundedRectangle(D2D1::RoundedRect(
        D2D1::RectF(ox + 4.5f * s, oy + 12.5f * s, ox + 8.0f * s, oy + 20.0f * s), 0.9f * s, 0.9f * s), pBrush, strokeWidth);
    pRT->DrawRoundedRectangle(D2D1::RoundedRect(
        D2D1::RectF(ox + 10.2f * s, oy + 7.5f * s, ox + 13.7f * s, oy + 20.0f * s), 0.9f * s, 0.9f * s), pBrush, strokeWidth);
    pRT->DrawRoundedRectangle(D2D1::RoundedRect(
        D2D1::RectF(ox + 16.0f * s, oy + 4.5f * s, ox + 19.5f * s, oy + 20.0f * s), 0.9f * s, 0.9f * s), pBrush, strokeWidth);
}

void LucideIcons::DrawSave(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));
    ID2D1StrokeStyle* st = m_pStrokeStyle.Get();
    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.85f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) * 0.5f;
    const float oy = bounds.top + (bh - 24.0f * s) * 0.5f;

    // Floppy outer chamfered outline
    pRT->DrawLine(MapPoint(4.0f, 3.5f, ox, oy, s), MapPoint(17.0f, 3.5f, ox, oy, s), pBrush, strokeWidth, st);
    pRT->DrawLine(MapPoint(17.0f, 3.5f, ox, oy, s), MapPoint(20.5f, 7.0f, ox, oy, s), pBrush, strokeWidth, st);
    pRT->DrawLine(MapPoint(20.5f, 7.0f, ox, oy, s), MapPoint(20.5f, 20.5f, ox, oy, s), pBrush, strokeWidth, st);
    pRT->DrawLine(MapPoint(20.5f, 20.5f, ox, oy, s), MapPoint(3.5f, 20.5f, ox, oy, s), pBrush, strokeWidth, st);
    pRT->DrawLine(MapPoint(3.5f, 20.5f, ox, oy, s), MapPoint(3.5f, 3.5f, ox, oy, s), pBrush, strokeWidth, st);
    // Top shutter & bottom label
    pRT->DrawRectangle(D2D1::RectF(ox + 7.5f * s, oy + 3.5f * s, ox + 15.0f * s, oy + 8.5f * s), pBrush, strokeWidth * 0.85f);
    pRT->DrawRectangle(D2D1::RectF(ox + 7.0f * s, oy + 13.5f * s, ox + 17.0f * s, oy + 20.5f * s), pBrush, strokeWidth * 0.85f);
}

void LucideIcons::DrawScissors(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));
    ID2D1StrokeStyle* st = m_pStrokeStyle.Get();
    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.85f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) * 0.5f;
    const float oy = bounds.top + (bh - 24.0f * s) * 0.5f;

    pRT->DrawEllipse(D2D1::Ellipse(MapPoint(6.0f, 6.5f, ox, oy, s), 2.8f * s, 2.8f * s), pBrush, strokeWidth, st);
    pRT->DrawEllipse(D2D1::Ellipse(MapPoint(6.0f, 17.5f, ox, oy, s), 2.8f * s, 2.8f * s), pBrush, strokeWidth, st);
    pRT->DrawLine(MapPoint(8.2f, 8.2f, ox, oy, s), MapPoint(20.0f, 19.0f, ox, oy, s), pBrush, strokeWidth, st);
    pRT->DrawLine(MapPoint(8.2f, 15.8f, ox, oy, s), MapPoint(20.0f, 5.0f, ox, oy, s), pBrush, strokeWidth, st);
}

void LucideIcons::DrawPaste(ID2D1RenderTarget* pRT, const D2D1_RECT_F& bounds, ID2D1Brush* pBrush, float strokeWidth) const {
    if (!pRT || !pBrush) return;
    EnsureStrokeStyle(pRT, const_cast<ComPtr<ID2D1StrokeStyle>&>(m_pStrokeStyle));
    const float bw = bounds.right - bounds.left;
    const float bh = bounds.bottom - bounds.top;
    const float iconSize = (std::min)(bw, bh) * 0.85f;
    const float s = iconSize / 24.0f;
    const float ox = bounds.left + (bw - 24.0f * s) * 0.5f;
    const float oy = bounds.top + (bh - 24.0f * s) * 0.5f;

    pRT->DrawRoundedRectangle(D2D1::RoundedRect(
        D2D1::RectF(ox + 8.5f * s, oy + 2.5f * s, ox + 15.5f * s, oy + 6.0f * s), 1.0f * s, 1.0f * s), pBrush, strokeWidth);
    pRT->DrawRoundedRectangle(D2D1::RoundedRect(
        D2D1::RectF(ox + 4.5f * s, oy + 4.5f * s, ox + 19.5f * s, oy + 21.0f * s), 2.0f * s, 2.0f * s), pBrush, strokeWidth);
}

} // namespace phide::ui
