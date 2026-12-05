/**
 * @file Theme.hpp
 * @brief Visual theming, color palettes, and Direct2D/DirectWrite rendering resources for Dark IDE.
 * 
 * Provides centralized dark IDE color constants, Direct2D solid color brushes, and
 * DirectWrite text formats. Includes dedicated brushes for red close button hover and
 * customized sidebar tooltips.
 */

#pragma once

#include <algorithm>
#include <d2d1.h>
#include <dwrite.h>
#include <dwrite_3.h>
#include <wrl/client.h>
#include <string>
#include <unordered_map>

namespace phide::ui {

using Microsoft::WRL::ComPtr;

/**
 * @enum ThemeMode
 * @brief Theme appearance mode: Dark, Light, or Auto (synchronized with Windows system theme).
 */
enum class ThemeMode {
    Dark,
    Light,
    Auto,
    Purple,
    Cyan,
    Turquoise,
    Monokai,
    Dracula,
    Nord,
    Solarized,
    GitHubDark,
    OneDark,
    SynthWave,
    RetroGrid80s,      ///< Synthwave Neon 3D Perspective Grid (Image 5)
    CosmicStarfield,   ///< Deep space void with floating twinkling stars/particles
    MatrixDigitalRain, ///< Cyber green terminal with falling matrix code streams
    AuroraBorealis,    ///< Ethereal northern lights polar teal & ice blue glow
    SunsetGlow,        ///< Dusk twilight with sunset orange, magenta & golden peach
    EmeraldForest,     ///< Rich deep moss with vibrant emerald & jade foliage glow
    RosePine,          ///< Muted velvety dark with soft rose, warm gold & iris purple
    Bougainvillea      ///< Mediterranean twilight stone with vibrant magenta, Aegean cobalt & sunlit olive
};

/**
 * @struct ThemeColors
 * @brief Professional Phide IDE color palette.
 */
struct ThemeColors {
    // Window & Canvas Backgrounds
    D2D1_COLOR_F windowBg        = D2D1::ColorF(0.24f, 0.08f, 0.38f, 1.0f);   // #3D1461 (Shell Glass Purple Base)
    D2D1_COLOR_F canvasBg        = D2D1::ColorF(0.118f, 0.118f, 0.118f, 1.0f); // #1E1E1E (Dark IDE Workspace)
    D2D1_COLOR_F headerBg        = D2D1::ColorF(0.24f, 0.08f, 0.38f, 1.0f);   // #3D1461 (Glass Purple)
    D2D1_COLOR_F railBg          = D2D1::ColorF(0.24f, 0.08f, 0.38f, 1.0f);   // #3D1461 (Glass Purple)
    D2D1_COLOR_F drawerBg        = D2D1::ColorF(0.094f, 0.094f, 0.094f, 1.0f); // #181818 (Sidebar Drawer)

    // Borders & Dividers
    D2D1_COLOR_F borderSubtle    = D2D1::ColorF(0.173f, 0.173f, 0.173f, 1.0f); // #2C2C2C
    D2D1_COLOR_F borderHover     = D2D1::ColorF(0.243f, 0.243f, 0.243f, 1.0f); // #3E3E3E

    // Text & Glyphs
    D2D1_COLOR_F textPrimary     = D2D1::ColorF(0.85f, 0.85f, 0.85f, 1.0f);    // #D8D8D8 (High legibility)
    D2D1_COLOR_F textSecondary   = D2D1::ColorF(0.58f, 0.58f, 0.58f, 1.0f);    // #949494
    D2D1_COLOR_F textMuted       = D2D1::ColorF(0.40f, 0.40f, 0.40f, 1.0f);    // #666666
    D2D1_COLOR_F textWhite       = D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f);       // Pure White

    // Interactive States & Caption Buttons
    D2D1_COLOR_F itemHover       = D2D1::ColorF(0.165f, 0.176f, 0.180f, 1.0f); // #2A2D2E
    D2D1_COLOR_F itemActive      = D2D1::ColorF(0.216f, 0.216f, 0.239f, 1.0f); // #37373D
    D2D1_COLOR_F treeSelected    = D2D1::ColorF(0.016f, 0.380f, 0.647f, 0.85f); // #0461A5 (Active explorer selection bar)
    D2D1_COLOR_F captionHover    = D2D1::ColorF(0.200f, 0.200f, 0.200f, 1.0f); // #333333
    D2D1_COLOR_F closeHoverBg    = D2D1::ColorF(0.910f, 0.067f, 0.137f, 1.0f); // #E81123 (Vibrant Red Close Hover)

    // Brand & Accent
    D2D1_COLOR_F brandAccent     = D2D1::ColorF(0.0f, 0.471f, 0.831f, 1.0f);   // #0078D4 (Accent Blue)
    D2D1_COLOR_F homeBadgeBg     = D2D1::ColorF(0.165f, 0.176f, 0.180f, 1.0f); // #2A2D2E
    D2D1_COLOR_F runGreen        = D2D1::ColorF(0.24f, 0.84f, 0.52f, 1.0f);   // #3DD684 (Vibrant Emerald / IDE Run Green)
    D2D1_COLOR_F runGreenHover   = D2D1::ColorF(0.24f, 0.84f, 0.52f, 0.16f);  // Soft green hover glow
    D2D1_COLOR_F headerIcon      = D2D1::ColorF(0.82f, 0.82f, 0.86f, 1.0f);   // #D1D1DB Bright silver for header/rail on dark surfaces

    // Customized Tooltip Colors
    D2D1_COLOR_F tooltipBg       = D2D1::ColorF(0.169f, 0.176f, 0.188f, 0.98f); // Dark slate in darkmode
    D2D1_COLOR_F tooltipBorder   = D2D1::ColorF(0.285f, 0.295f, 0.320f, 1.0f);  // Subtle border
    D2D1_COLOR_F tooltipText     = D2D1::ColorF(0.910f, 0.920f, 0.940f, 1.0f);  // Light text in darkmode

    // Dropdown / Popup Menu Colors
    D2D1_COLOR_F menuBg          = D2D1::ColorF(0.122f, 0.122f, 0.122f, 1.0f);  // #1F1F1F (100% Opaque)
    D2D1_COLOR_F menuBorder      = D2D1::ColorF(0.271f, 0.271f, 0.271f, 1.0f);  // #454545
    D2D1_COLOR_F menuSeparator   = D2D1::ColorF(0.235f, 0.235f, 0.235f, 1.0f);  // #3C3C3C
    D2D1_COLOR_F menuHover       = D2D1::ColorF(0.0f, 0.471f, 0.831f, 1.0f);   // #0078D4 (Selection Blue)
    D2D1_COLOR_F menuText        = D2D1::ColorF(0.800f, 0.800f, 0.800f, 1.0f);  // #CCCCCC
    D2D1_COLOR_F menuShortcut    = D2D1::ColorF(0.550f, 0.550f, 0.550f, 1.0f);  // #8C8C8C

    // Syntax Highlighting & Code Surface Colors
    D2D1_COLOR_F syntaxKeyword   = D2D1::ColorF(0.773f, 0.525f, 0.753f, 1.0f);  // #C586C0 (Keyword Purple)
    D2D1_COLOR_F syntaxType      = D2D1::ColorF(0.306f, 0.788f, 0.690f, 1.0f);  // #4EC9B0 (Turquoise)
    D2D1_COLOR_F syntaxString    = D2D1::ColorF(0.808f, 0.569f, 0.471f, 1.0f);  // #CE9178 (Orange-Brown)
    D2D1_COLOR_F syntaxComment   = D2D1::ColorF(0.416f, 0.600f, 0.333f, 1.0f);  // #6A9955 (Green)
    D2D1_COLOR_F syntaxNumber    = D2D1::ColorF(0.710f, 0.808f, 0.659f, 1.0f);  // #B5CEA8 (Light Mint)
    D2D1_COLOR_F syntaxOperator  = D2D1::ColorF(0.831f, 0.831f, 0.831f, 1.0f);  // #D4D4D4 (Light Neutral)
    D2D1_COLOR_F syntaxTag       = D2D1::ColorF(0.337f, 0.612f, 0.839f, 1.0f);  // #569CD6 (Tag Blue)
    D2D1_COLOR_F syntaxAttribute = D2D1::ColorF(0.612f, 0.863f, 0.996f, 1.0f);  // #9CDCFE (Light Blue for attributes)
    D2D1_COLOR_F lineNumber      = D2D1::ColorF(0.522f, 0.522f, 0.522f, 1.0f);  // #858585 (Gutter Line Numbers)
    D2D1_COLOR_F currentLineBg   = D2D1::ColorF(0.145f, 0.145f, 0.145f, 1.0f);  // #252525 (Current Line Highlight)
    D2D1_COLOR_F tabBarBg        = D2D1::ColorF(0.094f, 0.094f, 0.094f, 1.0f);  // #181818 (Tab Bar Surface)
    D2D1_COLOR_F tabActiveBg     = D2D1::ColorF(0.118f, 0.118f, 0.118f, 1.0f);  // #1E1E1E (Active Tab Surface)
    D2D1_COLOR_F tabBorder       = D2D1::ColorF(0.173f, 0.173f, 0.173f, 1.0f);  // #2C2C2C

    // Rainbow Bracket Pair Colors (User preference: Level 1 Purple -> Level 2 Yellow -> Level 3 Blue/Cyan)
    D2D1_COLOR_F bracket1        = D2D1::ColorF(0.776f, 0.471f, 0.867f, 1.0f);  // #C678DD (Purple / Orchid)
    D2D1_COLOR_F bracket2        = D2D1::ColorF(1.000f, 0.843f, 0.000f, 1.0f);  // #FFD700 (Warm Yellow / Gold)
    D2D1_COLOR_F bracket3        = D2D1::ColorF(0.000f, 0.898f, 1.000f, 1.0f);  // #00E5FF (Electric Cyan / Sky Blue)

    // Better Comments & Interactive TODO Palettes
    D2D1_COLOR_F commentAlert    = D2D1::ColorF(1.000f, 0.333f, 0.333f, 1.0f);  // #FF5555 Bright Red (!, ERROR, FIXME, BUG)
    D2D1_COLOR_F commentUrgent   = D2D1::ColorF(1.000f, 0.180f, 0.388f, 1.0f);  // #FF2E63 Neon Crimson (!!, URGENT, CRITICAL, HOTFIX)
    D2D1_COLOR_F commentAsap     = D2D1::ColorF(0.878f, 0.251f, 0.984f, 1.0f);  // #E040FB Vivid Magenta (ASAP, IMMEDIATE, PRIORITY)
    D2D1_COLOR_F commentWarning  = D2D1::ColorF(1.000f, 0.800f, 0.000f, 1.0f);  // #FFCC00 Bright Yellow (^, WARNING, WARN, DEPRECATED)
    D2D1_COLOR_F commentTodo     = D2D1::ColorF(1.000f, 0.600f, 0.000f, 1.0f);  // #FF9900 Bright Orange (TODO, [ ])
    D2D1_COLOR_F commentHack     = D2D1::ColorF(1.000f, 0.478f, 0.349f, 1.0f);  // #FF7A59 Warm Coral (HACK, WORKAROUND, XXX, TEMP, SECURITY)
    D2D1_COLOR_F commentNote     = D2D1::ColorF(0.176f, 0.831f, 0.749f, 1.0f);  // #2DD4BF Cyan-Teal (NOTE, INFO, DOC)
    D2D1_COLOR_F commentReview   = D2D1::ColorF(0.702f, 0.533f, 1.000f, 1.0f);  // #B388FF Lavender (REVIEW, OPTIMIZE, PERF, REFACTOR)
    D2D1_COLOR_F commentQuestion = D2D1::ColorF(0.275f, 0.627f, 1.000f, 1.0f);  // #46A0FF Sky Blue (?, QUESTION, WHY)
    D2D1_COLOR_F commentImportant= D2D1::ColorF(0.380f, 0.840f, 0.455f, 1.0f);  // #61D674 Mint Green (*, IMPORTANT)
    D2D1_COLOR_F commentDone     = D2D1::ColorF(0.494f, 0.518f, 0.557f, 1.0f);  // #7E848E Muted Grey ([x], completed)
};

/**
 * @class Theme
 * @brief Manages Direct2D solid brushes and DirectWrite typography formats.
 */
class Theme {
public:
    Theme();
    ~Theme() = default;

    /**
     * @brief Initializes GPU brushes on the given Direct2D render target.
     * @param pRT Active Direct2D render target.
     * @param pDWriteFactory DirectWrite factory pointer for text formats.
     * @return HRESULT S_OK on success.
     */
    HRESULT CreateDeviceResources(ID2D1RenderTarget* pRT, IDWriteFactory* pDWriteFactory);

    /**
     * @brief Releases device-dependent brushes when render target is recreated.
     */
    void DiscardDeviceResources();

    /**
     * @brief Dynamically updates the editor monospace font size and recreates fontCode.
     * @param size Font size in points.
     */
    void SetEditorFontSize(float size);

    /**
     * @brief Dynamically updates the editor font typeface and size and recreates fontCode.
     * @param family Monospace font family name (e.g. Consolas, Cascadia Code, Courier New, Fira Code).
     * @param size Font size in points.
     */
    void SetEditorFont(const std::wstring& family, float size);

    void SetDpiScale(float scale) noexcept {
        m_dpiScale = (scale > 0.1f) ? scale : 1.0f;
    }
    [[nodiscard]] float GetDpiScale() const noexcept { return m_dpiScale; }

    [[nodiscard]] bool IsAllKodaSemiBoldItalic() const noexcept {
        return (_wcsicmp(m_editorFontFamily.c_str(), L"Koda Mono Semibold Italic") == 0 ||
                _wcsicmp(m_editorFontFamily.c_str(), L"Koda Mono SemiBold Italic") == 0 ||
                _wcsicmp(m_editorFontFamily.c_str(), L"Koda Semi Bold Italic") == 0);
    }

    void RebuildTextFormats(IDWriteFactory* pDWriteFactory);

    [[nodiscard]] const std::wstring& GetEditorFontFamily() const noexcept { return m_editorFontFamily; }
    [[nodiscard]] float GetEditorFontSize() const noexcept { return m_editorFontSize; }

    /**
     * @brief Sets the active theme mode and synchronizes all Direct2D brush colors.
     * @param mode Selected ThemeMode (Dark, Light, or Auto which tracks Windows system theme).
     */
    void SetThemeMode(ThemeMode mode);

    /**
     * @brief Gets the configured theme mode setting.
     * @return Currently active ThemeMode enum.
     */
    [[nodiscard]] ThemeMode GetThemeMode() const noexcept { return m_mode; }

    /**
     * @brief Queries whether dark appearance colors are currently in effect (evaluated for Dark or Auto).
     * @return True if dark palette is active, false if light palette is active.
     */
    [[nodiscard]] bool IsDarkMode() const noexcept { return m_isDarkActive; }

    // Raw color definitions
    ThemeColors colors;

    // Solid Brushes
    ComPtr<ID2D1SolidColorBrush> brushWindowBg;
    ComPtr<ID2D1SolidColorBrush> brushCanvasBg;
    ComPtr<ID2D1SolidColorBrush> brushHeaderBg;
    ComPtr<ID2D1SolidColorBrush> brushRailBg;
    ComPtr<ID2D1SolidColorBrush> brushDrawerBg;
    ComPtr<ID2D1SolidColorBrush> brushBorderSubtle;
    ComPtr<ID2D1SolidColorBrush> brushBorderHover;
    ComPtr<ID2D1SolidColorBrush> brushTextPrimary;
    ComPtr<ID2D1SolidColorBrush> brushTextSecondary;
    ComPtr<ID2D1SolidColorBrush> brushTextMuted;
    ComPtr<ID2D1SolidColorBrush> brushTextWhite;
    ComPtr<ID2D1SolidColorBrush> brushItemHover;
    ComPtr<ID2D1SolidColorBrush> brushItemActive;
    ComPtr<ID2D1SolidColorBrush> brushTreeSelected;
    ComPtr<ID2D1SolidColorBrush> brushCaptionHover;
    ComPtr<ID2D1SolidColorBrush> brushHeaderIcon;       ///< Bright silver for unhovered header/rail icons on purple header
    ComPtr<ID2D1SolidColorBrush> brushCloseHoverBg;
    ComPtr<ID2D1SolidColorBrush> brushBrandAccent;
    ComPtr<ID2D1SolidColorBrush> brushHomeBadgeBg;
    ComPtr<ID2D1SolidColorBrush> brushRunGreen;
    ComPtr<ID2D1SolidColorBrush> brushRunGreenHover;
    ComPtr<ID2D1SolidColorBrush> brushTooltipBg;
    ComPtr<ID2D1SolidColorBrush> brushTooltipBorder;
    ComPtr<ID2D1SolidColorBrush> brushTooltipText;
    ComPtr<ID2D1SolidColorBrush> brushMenuBg;
    ComPtr<ID2D1SolidColorBrush> brushMenuBorder;
    ComPtr<ID2D1SolidColorBrush> brushMenuSeparator;
    ComPtr<ID2D1SolidColorBrush> brushMenuHover;
    ComPtr<ID2D1SolidColorBrush> brushMenuText;
    ComPtr<ID2D1SolidColorBrush> brushMenuShortcut;
    ComPtr<ID2D1SolidColorBrush> brushSyntaxKeyword;
    ComPtr<ID2D1SolidColorBrush> brushSyntaxType;
    ComPtr<ID2D1SolidColorBrush> brushSyntaxString;
    ComPtr<ID2D1SolidColorBrush> brushSyntaxComment;
    ComPtr<ID2D1SolidColorBrush> brushSyntaxNumber;
    ComPtr<ID2D1SolidColorBrush> brushSyntaxOperator;
    ComPtr<ID2D1SolidColorBrush> brushSyntaxTag;
    ComPtr<ID2D1SolidColorBrush> brushSyntaxAttribute;
    ComPtr<ID2D1SolidColorBrush> brushLineNumber;
    ComPtr<ID2D1SolidColorBrush> brushCurrentLineBg;
    ComPtr<ID2D1SolidColorBrush> brushTabBarBg;
    ComPtr<ID2D1SolidColorBrush> brushTabActiveBg;
    ComPtr<ID2D1SolidColorBrush> brushTabBorder;

    // Rainbow Bracket Pair Brushes
    ComPtr<ID2D1SolidColorBrush> brushBracket1; // Purple
    ComPtr<ID2D1SolidColorBrush> brushBracket2; // Yellow
    ComPtr<ID2D1SolidColorBrush> brushBracket3; // Cyan/Blue

    // Better Comments & Interactive TODO Brushes
    ComPtr<ID2D1SolidColorBrush> brushCommentAlert;
    ComPtr<ID2D1SolidColorBrush> brushCommentUrgent;
    ComPtr<ID2D1SolidColorBrush> brushCommentAsap;
    ComPtr<ID2D1SolidColorBrush> brushCommentWarning;
    ComPtr<ID2D1SolidColorBrush> brushCommentTodo;
    ComPtr<ID2D1SolidColorBrush> brushCommentHack;
    ComPtr<ID2D1SolidColorBrush> brushCommentNote;
    ComPtr<ID2D1SolidColorBrush> brushCommentReview;
    ComPtr<ID2D1SolidColorBrush> brushCommentQuestion;
    ComPtr<ID2D1SolidColorBrush> brushCommentImportant;
    ComPtr<ID2D1SolidColorBrush> brushCommentDone;

    // Colorful File & Folder Tree Icon Brushes
    ComPtr<ID2D1SolidColorBrush> brushIconBlue;
    ComPtr<ID2D1SolidColorBrush> brushIconPurple;
    ComPtr<ID2D1SolidColorBrush> brushIconYellow;
    ComPtr<ID2D1SolidColorBrush> brushIconGreen;
    ComPtr<ID2D1SolidColorBrush> brushIconRed;
    ComPtr<ID2D1SolidColorBrush> brushIconOrange;
    ComPtr<ID2D1SolidColorBrush> brushIconFolder;
    ComPtr<ID2D1SolidColorBrush> brushIconFolderOpen;
    ComPtr<ID2D1SolidColorBrush> brushIconGray;

    // Seti Official Brand Palette Brushes
    ComPtr<ID2D1SolidColorBrush> brushSetiPhp;       ///< PHP (#777BB4 / #8892BF)
    ComPtr<ID2D1SolidColorBrush> brushSetiJs;        ///< JavaScript (#F7DF1E)
    ComPtr<ID2D1SolidColorBrush> brushSetiTs;        ///< TypeScript (#519ABA)
    ComPtr<ID2D1SolidColorBrush> brushSetiReact;     ///< React JSX / TSX (#61DAFB / #00D8FF)
    ComPtr<ID2D1SolidColorBrush> brushSetiCpp;       ///< C / C++ (#519ABA)
    ComPtr<ID2D1SolidColorBrush> brushSetiJson;      ///< JSON (#CBCB41)
    ComPtr<ID2D1SolidColorBrush> brushSetiHtml;      ///< HTML5 (#E34C26)
    ComPtr<ID2D1SolidColorBrush> brushSetiCss;       ///< CSS3 (#42A5F5)
    ComPtr<ID2D1SolidColorBrush> brushSetiPython;    ///< Python (#3572A5)
    ComPtr<ID2D1SolidColorBrush> brushSetiRust;      ///< Rust (#DEA584)
    ComPtr<ID2D1SolidColorBrush> brushSetiJava;      ///< Java (#CC3E44)
    ComPtr<ID2D1SolidColorBrush> brushSetiGit;       ///< Git (#F14E32)
    ComPtr<ID2D1SolidColorBrush> brushSetiShell;     ///< Terminal / Shell / Make (#4D9375)
    ComPtr<ID2D1SolidColorBrush> brushSetiYaml;      ///< YAML (#CB171E)
    ComPtr<ID2D1SolidColorBrush> brushSetiImage;     ///< Images / SVG (#8A52BE)
    ComPtr<ID2D1SolidColorBrush> brushSetiFolder;    ///< Folder Closed (#7998B5)
    ComPtr<ID2D1SolidColorBrush> brushSetiFolderOpen;///< Folder Open (#8CAECF)
    ComPtr<ID2D1SolidColorBrush> brushSetiDefault;   ///< Default Document (#9E9E9E)
    ComPtr<ID2D1SolidColorBrush> brushSetiAndroid;   ///< Android (#3DDC84)

    // DirectWrite Text Formats and Factory
    ComPtr<IDWriteFactory> dwriteFactory;
    ComPtr<IDWriteFontCollection1> customFontCollection; ///< Process font collection for Seti font
    ComPtr<IDWriteTextFormat> fontSeti;          ///< 14.5px Centered Seti UI icon font format
    ComPtr<IDWriteTextFormat> fontFaBrands;      ///< Centered Font Awesome 6 Brands icon font format
    ComPtr<IDWriteTextFormat> fontTitle;         ///< 12px Semi-bold for title
    ComPtr<IDWriteTextFormat> fontMenu;          ///< 12px Regular for top menus
    ComPtr<IDWriteTextFormat> fontMenuItem;      ///< 12px Regular Left-aligned for dropdown items
    ComPtr<IDWriteTextFormat> fontMenuShortcut;  ///< 11.5px Regular Right-aligned for shortcuts
    ComPtr<IDWriteTextFormat> fontBody;          ///< 13px Regular for UI elements
    ComPtr<IDWriteTextFormat> fontButtonCenter;  ///< 13px Centered for buttons
    ComPtr<IDWriteTextFormat> fontBadge;         ///< 8.5px Bold Centered for file badges (PHP, JS, TS, C++)
    ComPtr<IDWriteTextFormat> fontCode;          ///< 13px Monospace for editor code lines (Medium Italic for Koda Mono)
    ComPtr<IDWriteTextFormat> fontTerminal;      ///< 13px Monospace for terminal panels (Medium Normal for Koda Mono)
    ComPtr<IDWriteTextFormat> fontSectionHeader; ///< 11px Semi-bold Leading for section titles (EXPLORER)
    ComPtr<IDWriteTextFormat> fontIcon;          ///< 14px Symbol font for glyphs
    ComPtr<IDWriteTextFormat> fontCaption;       ///< 12px Caption button font
    ComPtr<IDWriteTextFormat> fontHint;          ///< 13px Italic/Muted for workspace hints
    ComPtr<IDWriteTextFormat> fontTooltip;       ///< 11.5px Crisp font for customized sidebar tooltips
    ComPtr<IDWriteTextFormat> fontTab;           ///< 12px Regular Leading-aligned for editor tabs
    ComPtr<IDWriteTextFormat> fontTabPreview;    ///< 12px Italic Leading-aligned for preview tabs
    ComPtr<IDWriteTextFormat> fontKeycap;        ///< 11.5px Centered for keycap badges
    ComPtr<IDWriteTextFormat> fontCounterBadge;  ///< 11.0px Semi-Bold Centered for search & count badges
    ComPtr<IDWriteTextFormat> fontLineNumber;    ///< 12.5px Consolas Regular Right-aligned for gutter numbers
    ComPtr<IDWriteTextFormat> fontLineNumberActive; ///< 12.5px Consolas Semi-Bold Right-aligned for active line glow
    ComPtr<IDWriteTextFormat> fontCourseTitle;   ///< 28px Bold for course / reading view headers
    ComPtr<IDWriteTextFormat> fontCourseHeading; ///< 17px Semi-Bold for course section headings
    ComPtr<IDWriteTextFormat> fontCourseBody;    ///< 14.5px Regular for course reading prose

    struct SetiIconInfo {
        wchar_t glyph = 0xE023;
        ID2D1Brush* pBrush = nullptr;
        IDWriteTextFormat* pFont = nullptr; ///< Optional override font (defaults to fontSeti when null)
    };

    [[nodiscard]] IDWriteTextFormat* GetIconFont(const SetiIconInfo& info) const {
        return info.pFont ? info.pFont : fontSeti.Get();
    }

    /**
     * @brief Maps a filename and folder state to an authentic Seti UI icon glyph & brand brush.
     */
    [[nodiscard]] SetiIconInfo GetSetiIcon(const std::wstring& filename, bool isFolder, bool isExpanded) const;

    ID2D1Bitmap* GetAssetBitmap(ID2D1RenderTarget* pRT, const std::wstring& filename);

    /**
     * @brief Returns the solid color brush for rainbow bracket hierarchy at the given nesting depth.
     * depth % 3 == 0: Purple / Orchid
     * depth % 3 == 1: Gold / Yellow
     * depth % 3 == 2: Cyan / Blue
     */
    [[nodiscard]] ID2D1Brush* GetBracketBrush(int depth) const {
        int d = (depth >= 0) ? (depth % 3) : 0;
        if (d == 0) return brushBracket1 ? brushBracket1.Get() : brushTextPrimary.Get();
        if (d == 1) return brushBracket2 ? brushBracket2.Get() : brushTextPrimary.Get();
        return brushBracket3 ? brushBracket3.Get() : brushTextPrimary.Get();
    }

private:
    ThemeMode m_mode = ThemeMode::Dark;
    bool m_isDarkActive = true;
    float m_dpiScale = 1.0f;
    std::wstring m_editorFontFamily = L"Koda Mono";
    float m_editorFontSize = 15.0f;
    ID2D1RenderTarget* m_cachedAssetRT = nullptr;
    std::unordered_map<std::wstring, ComPtr<ID2D1Bitmap>> m_assetBitmaps;
};

/**
 * @brief Renders Phide's crisp 2.5px horizontal sliding indeterminate progress strip along @p topY.
 */
inline void DrawIndeterminateTopBar(ID2D1RenderTarget* pRT,
                                    const Theme& theme,
                                    float dpiScale,
                                    float left,
                                    float width,
                                    float topY) {
    if (!pRT || width <= 4.0f) return;
    const float barH = 2.5f * dpiScale;
    ID2D1Brush* baseBrush = theme.brushBorderSubtle ? theme.brushBorderSubtle.Get() : theme.brushHeaderBg.Get();
    if (baseBrush) {
        pRT->FillRectangle(D2D1::RectF(left, topY, left + width, topY + barH), baseBrush);
    }
    const float t = static_cast<float>(GetTickCount64() % 1300) / 1300.0f;
    const float slideW = (std::max)(96.0f * dpiScale, width * 0.28f);
    const float slideX = left - slideW + t * (width + slideW * 2.0f);
    const float sL = (std::max)(left, slideX);
    const float sR = (std::min)(left + width, slideX + slideW);
    if (sR > sL && theme.brushBrandAccent) {
        pRT->FillRectangle(D2D1::RectF(sL, topY, sR, topY + barH), theme.brushBrandAccent.Get());
    }
}

} // namespace phide::ui
