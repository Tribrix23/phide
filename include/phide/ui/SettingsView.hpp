/**
 * @file SettingsView.hpp
 * @brief Interactive modern Settings editor tab view with categorized card layout, searchable preferences,
 *        tactile switches, numeric steppers, and dropdown selectors.
 */

#pragma once

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <vector>
#include <string>
#include <functional>
#include "phide/app/AppConfig.hpp"
#include "phide/ui/Theme.hpp"
#include "phide/ui/LucideIcons.hpp"

namespace phide::ui {

/**
 * @enum SettingCategory
 * @brief Logical grouping of configuration preferences.
 */
enum class SettingCategory {
    CommonlyUsed     = 0,
    TextEditor       = 1,
    Appearance       = 2,
    Files            = 3,
    Extensions       = 4,
    LanguageLsp      = 5,
    TerminalTasks    = 6,
    GitSourceControl = 7,
    DebugDatabase    = 8
};

/**
 * @enum SettingControl
 * @brief UI control type used for interactive editing in a setting card.
 */
enum class SettingControl {
    Toggle,        ///< Modern iOS/Fluent rounded toggle switch
    Checkbox,      ///< Native checklist checkbox
    Slider,        ///< Interactive horizontal range slider with live value pill
    RadioGroup,    ///< Segmented radio/choice pills
    NumberStepper, ///< [-] [ value ] [+] tactile buttons
    Dropdown,      ///< Clickable cycle pill with chevron
    TextBox,       ///< Inline editable text input field
    RulerChoice    ///< Off toggle pill + editable column numbers input box (default "100")
};

/**
 * @struct SettingItem
 * @brief Defines a single configurable application preference card.
 */
struct SettingItem {
    std::wstring id;          ///< Unique identifier, e.g. "editor.fontSize"
    std::wstring scope;       ///< Tag badge, e.g. "Editor", "Files", "Appearance"
    std::wstring title;       ///< Display name, e.g. "Font Size"
    std::wstring description; ///< Explanatory subtitle
    SettingCategory category = SettingCategory::TextEditor;
    bool isCommonlyUsed      = true;
    bool isAppearance        = false; ///< Surfaces in the Appearance settings tab
    SettingControl control   = SettingControl::Toggle;

    // Dropdown / RadioGroup options
    std::vector<std::wstring> options;
    std::wstring placeholder; ///< Placeholder for TextBox

    // Number stepper / Slider bounds
    float minVal  = 1.0f;
    float maxVal  = 100.0f;
    float stepVal = 1.0f;
    std::wstring unit; ///< e.g. "px", "ms", "sp"

    // Dynamic layout bounds computed during Render
    D2D1_RECT_F cardBounds{};
    D2D1_RECT_F controlBounds{};
    D2D1_RECT_F minusBounds{};
    D2D1_RECT_F plusBounds{};
    D2D1_RECT_F sliderTrackBounds{};
    std::vector<D2D1_RECT_F> optionBounds;
    D2D1_RECT_F rulerOffBounds{};     ///< "Off" radio/check pill bounds for RulerChoice
    D2D1_RECT_F rulerInputBounds{};   ///< Inline column input box bounds for RulerChoice
};

/**
 * @class SettingsView
 * @brief Dedicated editor surface rendering the modern settings view.
 */
class SettingsView {
public:
    SettingsView();
    ~SettingsView() = default;

    /**
     * @brief Releases device-dependent resources.
     */
    void DiscardDeviceResources() {}

    /**
     * @brief Renders the settings view with sidebar categories, modern card grid, and search bar.
     */
    void Render(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config,
                float left, float width, float top, float height);

    /**
     * @brief Handles mouse movement and hover over cards and controls.
     */
    bool HandleMouseMove(POINT clientPt);

    /**
     * @brief Handles mouse clicks on category tabs, search bar, toggle switches, steppers, and dropdowns.
     * @param clientPt Mouse click coordinate.
     * @param config Application configuration to read/write.
     * @param theme Theme to query or update.
     * @param outModifiedSettingId Receives the ID of the setting modified, if any.
     * @return True if an action was handled and repaint is needed.
     */
    bool HandleLButtonDown(POINT clientPt, app::AppConfig& config, Theme& theme, std::wstring& outModifiedSettingId);

    /**
     * @brief Handles mouse wheel scrolling across cards.
     */
    bool HandleMouseWheel(short delta);

    /**
     * @brief Handles character typed into the search bar.
     */
    bool HandleChar(wchar_t ch);

    /**
     * @brief Handles special keys (Backspace, Delete, Escape) in search bar.
     */
    bool HandleKeyDown(WPARAM key);

    [[nodiscard]] bool IsSearchFocused() const noexcept { return m_isSearchFocused; }
    [[nodiscard]] bool IsTextInputActive() const noexcept { return m_isSearchFocused || m_editingItemIdx >= 0; }
    void SetSearchFocused(bool focused) noexcept { m_isSearchFocused = focused; if (focused) m_editingItemIdx = -1; }
    bool HandleSliderDrag(POINT clientPt, app::AppConfig& config, std::wstring& outModifiedSettingId);
    bool HandleTextChar(wchar_t ch, app::AppConfig& config, Theme& theme, std::wstring& outModifiedSettingId);
    bool HandleTextKeyDown(WPARAM key, app::AppConfig& config, Theme& theme, std::wstring& outModifiedSettingId);
    [[nodiscard]] bool IsDraggingSlider() const noexcept { return m_draggingSliderIdx >= 0; }
    [[nodiscard]] const std::wstring& GetSearchQuery() const noexcept { return m_searchQuery; }
    void SetSearchQuery(const std::wstring& q) { m_searchQuery = q; m_scrollOffsetY = 0.0f; }

    [[nodiscard]] SettingCategory GetActiveCategory() const noexcept { return m_activeCategory; }
    void SetActiveCategory(SettingCategory cat) noexcept { m_activeCategory = cat; m_scrollOffsetY = 0.0f; }
    [[nodiscard]] int GetActiveScope() const noexcept { return m_activeScope; }
    void SetActiveScope(int scope) noexcept { m_activeScope = scope; m_scrollOffsetY = 0.0f; }
    void ResetScroll() noexcept { m_scrollOffsetY = 0.0f; }
    [[nodiscard]] const std::vector<SettingItem>& GetItems() const noexcept { return m_items; }
    [[nodiscard]] const std::vector<D2D1_RECT_F>& GetScopeBounds() const noexcept { return m_scopeBounds; }
    [[nodiscard]] const std::vector<D2D1_RECT_F>& GetCategoryBounds() const noexcept { return m_categoryBounds; }

    /**
     * @brief Queries the appropriate Windows mouse cursor for the given client coordinate.
     * @return IDC_HAND for interactive buttons, steppers, toggles, and dropdowns; IDC_IBEAM for search input; nullptr for default.
     */
    [[nodiscard]] LPCWSTR GetCursorForPoint(POINT clientPt) const;

    /**
     * @brief Handles mouse button release.
     */
    bool HandleLButtonUp(POINT clientPt);

    [[nodiscard]] bool IsDraggingScrollbar() const noexcept { return m_isDraggingScrollbar; }
    void ReleaseScrollbarDrag() noexcept { m_isDraggingScrollbar = false; }

    [[nodiscard]] bool IsDropdownOpen() const noexcept { return m_openDropdownItemIdx >= 0; }
    void CloseDropdown() noexcept { m_openDropdownItemIdx = -1; m_hoveredDropdownOption = -1; }

private:
    std::vector<SettingItem> m_items;
    SettingCategory m_activeCategory = SettingCategory::CommonlyUsed;
    int m_activeScope = 0; ///< 0 = All Settings, 1 = User, 2 = Workspace
    std::wstring m_searchQuery;
    bool m_isSearchFocused = false;
    bool m_cursorVisible = true;
    float m_scrollOffsetY = 0.0f;
    float m_maxScrollOffsetY = 0.0f;

    // Hover state
    int m_hoveredCardIdx = -1;
    int m_hoveredCategoryIdx = -1;
    int m_hoveredScopeIdx = -1;
    int m_hoveredRadioIdx = -1;
    bool m_hoveredSearchClear = false;
    std::string m_hoveredControlSubId; ///< "toggle", "checkbox", "slider", "radio", "textbox", "minus", "plus", "dropdown"

    // Active inline TextBox & Slider drag state
    int m_editingItemIdx = -1;
    std::wstring m_editingTextBuffer;
    int m_draggingSliderIdx = -1;

    // Dropdown popup state
    int m_openDropdownItemIdx = -1;
    D2D1_RECT_F m_openDropdownBounds{};
    float m_openDropdownRowH = 32.0f;
    float m_openDropdownPadY = 6.0f;
    int m_hoveredDropdownOption = -1;

    // Layout cache
    D2D1_RECT_F m_viewBounds{};
    D2D1_RECT_F m_searchBoxBounds{};
    D2D1_RECT_F m_searchClearBounds{};
    std::vector<D2D1_RECT_F> m_categoryBounds;
    std::vector<D2D1_RECT_F> m_scopeBounds;
    D2D1_RECT_F m_rcScrollTrack{};
    D2D1_RECT_F m_rcScrollThumb{};
    bool m_isDraggingScrollbar = false;
    float m_dragScrollStartY = 0.0f;
    float m_dragScrollStartOffset = 0.0f;
    bool m_isScrollbarHovered = false;
    bool m_isMouseOver = false;

    Microsoft::WRL::ComPtr<IDWriteTextFormat> m_pFontDesc;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> m_pFontTitle;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> m_pFontTabCenter;

    LucideIcons m_icons;

    void InitializeSettings();
    [[nodiscard]] std::vector<size_t> GetFilteredItemIndices() const;
    void DrawToggleSwitch(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config,
                          const D2D1_RECT_F& bounds, bool isChecked, bool isHovered);
    void DrawCheckbox(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config,
                      const D2D1_RECT_F& bounds, bool isChecked, bool isHovered);
    void DrawSlider(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config,
                    SettingItem& item, float currentVal, const std::wstring& valStr, bool isHovered, bool isDragging);
    void DrawRadioGroup(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config,
                        SettingItem& item, const std::wstring& currentVal, int hoveredOptIdx);
    void DrawTextBox(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config,
                     const D2D1_RECT_F& bounds, const std::wstring& text, const std::wstring& placeholder,
                     bool isFocused, bool isHovered);
    void DrawStepper(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config,
                     const SettingItem& item, const std::wstring& valStr, bool isHoveredMinus, bool isHoveredPlus);
    void DrawDropdown(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config,
                      const D2D1_RECT_F& bounds, const std::wstring& valStr, bool isHovered, bool isOpen);
    void DrawDropdownPopup(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config);
};

} // namespace phide::ui
