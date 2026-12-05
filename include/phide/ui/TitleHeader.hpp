/**
 * @file TitleHeader.hpp
 * @brief Dark IDE frameless header containing menu bar, title, and Lucide vector caption buttons.
 * 
 * Features crisp vector-drawn window controls (minimize, maximize, close) with red hover
 * background on the Close button, seamless title dragging, and no horizontal divider line.
 */

#pragma once

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <string>
#include <vector>
#include "phide/app/AppConfig.hpp"
#include "phide/ui/Theme.hpp"
#include "phide/ui/LucideIcons.hpp"
#include "phide/ui/PhideLogo.hpp"
#include "phide/ui/TooltipAnim.hpp"

namespace phide::ui {

/**
 * @enum HeaderMenuId
 * @brief Identifies menu bar items in the header.
 */
enum class HeaderMenuId {
    None = -1,
    Sidebar = 0,
    File = 1,
    Edit = 2,
    View = 3,
    Debug = 4,
    Code = 5,
    Tools = 6,
    Window = 7,
    Help = 8
};

/**
 * @enum HeaderExecId
 * @brief Identifies top-right execution widget buttons (Run, Debug, Terminal).
 */
enum class HeaderExecId {
    None = -1,
    Run = 0,        ///< Run / Execute application (vibrant green)
    Debug = 1,      ///< Debug application (vibrant green)
    Terminal = 2,   ///< Terminal toggle (neutral/white text, explicitly not green)
    Restart = 3,    ///< Restart live server / process
    Stop = 4,       ///< Stop live server / process (red square with rounded corners)
    Extensions = 5, ///< Extensions toggle (2x2 grid icon)
    Log = 6         ///< Log icon when stopped on error (per user request!)
};

/**
 * @enum ServerState
 * @brief State of the embedded web server (nginx).
 */
enum class ServerState {
    Stopped = 0,
    Starting,
    Running,
    Failed
};

/**
 * @enum DatabaseState
 * @brief State of the embedded database service (phpMyAdmin).
 */
enum class DatabaseState {
    Stopped = 0,
    Starting,
    Retrying,
    Running,
    Failed
};

/**
 * @struct ServerDatabaseConfig
 * @brief Dropdown checklist configuration for Server and Database.
 */
struct ServerDatabaseConfig {
    bool nginxEnabled = true;
    bool dontRunServer = false;
    bool phpMyAdminEnabled = true;
    bool dontRunDatabase = false;
};

/**
 * @enum CaptionButtonType
 * @brief Identifies top-right window control buttons.
 */
enum class CaptionButtonType {
    None,
    Minimize,   ///< Minimize window to taskbar
    Maximize,   ///< Maximize / Restore window
    Close       ///< Close / Exit application
};

/**
 * @struct MenuItem
 * @brief Visual descriptor for a top menu item.
 */
struct MenuItem {
    HeaderMenuId id;
    const wchar_t* label;
    D2D1_RECT_F bounds{};
};

/**
 * @struct ExecButton
 * @brief Visual descriptor for a top-right execution action button.
 */
struct ExecButton {
    HeaderExecId id;
    const wchar_t* label;
    D2D1_RECT_F bounds{};
};

/**
 * @class TitleHeader
 * @brief Renders the dark IDE title bar, menus, and top-right caption controls.
 */
class TitleHeader {
public:
    TitleHeader();
    ~TitleHeader() = default;

    /**
     * @brief Releases device-dependent Direct2D resources.
     */
    void DiscardDeviceResources() {
        m_pHeaderGradientBrush.Reset();
        m_pLogoBitmap.Reset();
        m_lastWidth = -1.0f;
    }

    /**
     * @brief Paints the header background, menus, centered title, and caption controls.
     * @param pRT Active Direct2D render target.
     * @param theme Visual theme containing dark brushes and text formats.
     * @param config Application configuration and DPI metrics.
     * @param clientWidth Width of the client window in physical pixels.
     * @param isZoomed True if window is currently maximized.
     */
    void Render(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config,
                float clientWidth, bool isZoomed);

    /**
     * @brief Tests if mouse is over a menu item.
     * @param pt Mouse point in client coordinates.
     * @return HeaderMenuId or HeaderMenuId::None.
     */
    HeaderMenuId HitTestMenu(POINT pt) const;

    /**
     * @brief Tests if mouse is over an execution button (Run, Debug, Terminal).
     * @param pt Mouse point in client coordinates.
     * @return HeaderExecId or HeaderExecId::None.
     */
    HeaderExecId HitTestExecButton(POINT pt) const;

    /**
     * @brief Tests if mouse is over a caption button (min, max, close).
     * @param pt Mouse point in client coordinates.
     * @return CaptionButtonType under the cursor.
     */
    CaptionButtonType HitTestCaptionButton(POINT pt) const;

    /**
     * @brief Determines whether the cursor is in a draggable title bar zone or over interactive buttons.
     * @param pt Mouse point in client coordinates.
     * @param config Application configuration.
     * @return LRESULT HTCAPTION if draggable, HTCLIENT if over a button.
     */
    LRESULT HitTestNCHitTest(POINT pt, const app::AppConfig& config);

    /**
     * @brief Updates hover state for menus, caption buttons, and execution buttons.
     * @param hoveredMenu Currently hovered menu.
     * @param hoveredCaption Currently hovered caption button.
     * @param hoveredExec Currently hovered execution button.
     * @return True if state changed and repaint is needed.
     */
    bool UpdateHoverState(HeaderMenuId hoveredMenu, CaptionButtonType hoveredCaption, HeaderExecId hoveredExec = HeaderExecId::None);
    bool UpdateTooltipAnim(ULONGLONG nowMs) noexcept { return m_tooltipAnim.Update(nowMs); }
    [[nodiscard]] bool NeedsTooltipTimer() const noexcept { return m_tooltipAnim.NeedsTimer(); }
    void SetSuppressTooltips(bool suppress) noexcept {
        if (m_suppressTooltips != suppress) {
            m_suppressTooltips = suppress;
            if (suppress) m_tooltipAnim.Reset();
            SyncTooltipTarget();
        }
    }

    [[nodiscard]] HeaderMenuId GetHoveredMenu() const noexcept { return m_hoveredMenu; }
    [[nodiscard]] CaptionButtonType GetHoveredCaption() const noexcept { return m_hoveredCaption; }
    [[nodiscard]] HeaderExecId GetHoveredExec() const noexcept { return m_hoveredExec; }

    void SetSplitEditorEnabled(bool enabled) noexcept {
        m_splitEditorEnabled = enabled;
        if (!enabled) m_hoveredSplitEditor = false;
    }
    [[nodiscard]] bool IsSplitEditorEnabled() const noexcept { return m_splitEditorEnabled; }

    /**
     * @brief Checks if mouse is over the Split Editor button.
     * @param pt Mouse point in client coordinates.
     * @return True if cursor is over the Split Editor button and it is enabled.
     */
    [[nodiscard]] bool HitTestSplitEditor(POINT pt) const noexcept;

    /**
     * @brief Updates hover state for the Split Editor button.
     * @return True if hover state changed and repaint is needed.
     */
    bool SetHoveredSplitEditor(bool hovered) noexcept;

    [[nodiscard]] D2D1_RECT_F GetSplitEditorBounds() const noexcept { return m_rcSplitEditor; }

    void SetQuickOpenEnabled(bool enabled) noexcept {
        m_quickOpenEnabled = enabled;
        if (!enabled) m_hoveredQuickOpen = false;
    }
    [[nodiscard]] bool IsQuickOpenEnabled() const noexcept { return m_quickOpenEnabled; }

    /**
     * @brief Checks if mouse is over the Quick Open (magnifying glass) button.
     * @param pt Mouse point in client coordinates.
     * @return True if cursor is over the Quick Open button and it is enabled.
     */
    [[nodiscard]] bool HitTestQuickOpen(POINT pt) const noexcept;

    /**
     * @brief Updates hover state for the Quick Open button.
     * @return True if hover state changed and repaint is needed.
     */
    bool SetHoveredQuickOpen(bool hovered) noexcept;

    [[nodiscard]] D2D1_RECT_F GetQuickOpenBounds() const noexcept { return m_rcQuickOpen; }

    [[nodiscard]] bool HitTestSettings(POINT pt) const noexcept;
    bool SetHoveredSettings(bool hovered) noexcept;
    [[nodiscard]] D2D1_RECT_F GetSettingsBounds() const noexcept { return m_rcSettings; }

    [[nodiscard]] bool HitTestRunTarget(POINT pt) const noexcept;
    bool SetHoveredRunTarget(bool hovered) noexcept;
    [[nodiscard]] D2D1_RECT_F GetRunTargetBounds() const noexcept { return m_rcRunTarget; }
    void SetRunTarget(int idx, const std::wstring& label) { m_selectedRunTargetIdx = idx; m_runTargetLabel = label; }
    void SetActiveFileName(const std::wstring& name) { m_activeFileName = name; }
    [[nodiscard]] int GetSelectedRunTargetIdx() const noexcept { return m_selectedRunTargetIdx; }

    /**
     * @brief Checks if mouse is over the Extensions (2x2 grid) button (Image 2).
     */
    [[nodiscard]] bool HitTestExtensions(POINT pt) const noexcept;

    /**
     * @brief Updates hover state for the Extensions button.
     */
    bool SetHoveredExtensions(bool hovered) noexcept;
    void SetExtensionsActive(bool active) noexcept { m_activeExtensions = active; }
    [[nodiscard]] bool IsExtensionsActive() const noexcept { return m_activeExtensions; }

    [[nodiscard]] D2D1_RECT_F GetExtensionsBounds() const noexcept { return m_rcExtensions; }

    /** @brief Checks if mouse is over the Notifications (bell) button directly below Runtimes. */
    [[nodiscard]] bool HitTestNotifications(POINT pt) const noexcept;
    /** @brief Updates hover state for the Notifications button. */
    bool SetHoveredNotifications(bool hovered) noexcept;
    void SetNotificationsActive(bool active) noexcept { m_activeNotifications = active; }
    void SetHasUnreadNotifications(bool hasUnread) noexcept { m_hasUnreadNotifications = hasUnread; }
    void SetNotificationsDockPos(int pos) noexcept { m_notificationsDockPos = pos; }
    void SetShowNotificationsBell(bool show) noexcept { m_showNotificationsBell = show; }
    void SetRightRailBottomY(float y) noexcept { m_rightRailBottomY = y; }
    [[nodiscard]] bool IsNotificationsActive() const noexcept { return m_activeNotifications; }

    // Server & Database State Machine & Dropdowns
    ServerDatabaseConfig& GetServerDatabaseConfig() noexcept { return m_serverDbConfig; }
    [[nodiscard]] const ServerDatabaseConfig& GetServerDatabaseConfig() const noexcept { return m_serverDbConfig; }

    void SetServerState(ServerState state) noexcept { m_serverState = state; }
    [[nodiscard]] ServerState GetServerState() const noexcept { return m_serverState; }

    void SetDatabaseState(DatabaseState state) noexcept { m_databaseState = state; }
    [[nodiscard]] DatabaseState GetDatabaseState() const noexcept { return m_databaseState; }

    void SetDatabaseRetryCount(int count) noexcept { m_databaseRetryCount = count; }
    [[nodiscard]] int GetDatabaseRetryCount() const noexcept { return m_databaseRetryCount; }

    void SetServerLogOpened(bool opened) noexcept { m_serverLogOpened = opened; }
    [[nodiscard]] bool IsServerLogOpened() const noexcept { return m_serverLogOpened; }

    void SetDatabaseLogOpened(bool opened) noexcept { m_databaseLogOpened = opened; }
    [[nodiscard]] bool IsDatabaseLogOpened() const noexcept { return m_databaseLogOpened; }

    void SetRunErrorStopped(bool stopped) noexcept { m_isRunErrorStopped = stopped; }
    [[nodiscard]] bool IsRunErrorStopped() const noexcept { return m_isRunErrorStopped; }

    [[nodiscard]] D2D1_RECT_F GetDatabaseBounds() const noexcept { return m_rcDatabase; }
    [[nodiscard]] D2D1_RECT_F GetServerBounds() const noexcept { return m_rcServer; }
    [[nodiscard]] D2D1_RECT_F GetDatabaseDropdownBounds() const noexcept { return m_rcDatabaseDropdown; }
    [[nodiscard]] D2D1_RECT_F GetServerDropdownBounds() const noexcept { return m_rcServerDropdown; }

    [[nodiscard]] bool HitTestDatabase(POINT pt) const noexcept;
    [[nodiscard]] bool HitTestServer(POINT pt) const noexcept;
    bool SetHoveredDatabase(bool hovered) noexcept;
    bool SetHoveredServer(bool hovered) noexcept;

    void ToggleDatabaseDropdown() noexcept;
    void ToggleServerDropdown() noexcept;
    void CloseServerDatabaseDropdowns() noexcept;
    [[nodiscard]] bool IsDatabaseDropdownOpen() const noexcept { return m_showDatabaseDropdown; }
    [[nodiscard]] bool IsServerDropdownOpen() const noexcept { return m_showServerDropdown; }
    [[nodiscard]] bool HitTestDropdowns(POINT pt) const noexcept;
    bool HandleDropdownClick(POINT pt) noexcept;
    [[nodiscard]] bool HitTestDbSettings(POINT pt) const noexcept;
    [[nodiscard]] bool HitTestServerSettings(POINT pt) const noexcept;
    bool SetHoveredDbSettings(bool hovered) noexcept {
        if (m_hoveredDbSettings != hovered) {
            m_hoveredDbSettings = hovered;
            return true;
        }
        return false;
    }
    bool SetHoveredServerSettings(bool hovered) noexcept {
        if (m_hoveredServerSettings != hovered) {
            m_hoveredServerSettings = hovered;
            return true;
        }
        return false;
    }
    [[nodiscard]] bool IsHoveredDbSettings() const noexcept { return m_hoveredDbSettings; }
    [[nodiscard]] bool IsHoveredServerSettings() const noexcept { return m_hoveredServerSettings; }
    bool SetHoveredDropdownItem(int item) noexcept {
        if (m_hoveredDropdownItem != item) {
            m_hoveredDropdownItem = item;
            return true;
        }
        return false;
    }
    [[nodiscard]] int GetHoveredDropdownItem() const noexcept { return m_hoveredDropdownItem; }

    // Hover Action Buttons inside Running Server & Database Pills (Image 3)
    [[nodiscard]] bool HitTestDbPillSettings(POINT pt) const noexcept;
    [[nodiscard]] bool HitTestDbPillBrowser(POINT pt) const noexcept;
    [[nodiscard]] bool HitTestSrvPillSettings(POINT pt) const noexcept;
    [[nodiscard]] bool HitTestSrvPillBrowser(POINT pt) const noexcept;

    bool SetHoveredDbPillSettings(bool hovered) noexcept {
        if (m_hoveredDbPillSettings != hovered) { m_hoveredDbPillSettings = hovered; return true; }
        return false;
    }
    bool SetHoveredDbPillBrowser(bool hovered) noexcept {
        if (m_hoveredDbPillBrowser != hovered) { m_hoveredDbPillBrowser = hovered; return true; }
        return false;
    }
    bool SetHoveredSrvPillSettings(bool hovered) noexcept {
        if (m_hoveredSrvPillSettings != hovered) { m_hoveredSrvPillSettings = hovered; return true; }
        return false;
    }
    bool SetHoveredSrvPillBrowser(bool hovered) noexcept {
        if (m_hoveredSrvPillBrowser != hovered) { m_hoveredSrvPillBrowser = hovered; return true; }
        return false;
    }
    [[nodiscard]] bool IsHoveredDbPillSettings() const noexcept { return m_hoveredDbPillSettings; }
    [[nodiscard]] bool IsHoveredDbPillBrowser() const noexcept { return m_hoveredDbPillBrowser; }
    [[nodiscard]] bool IsHoveredSrvPillSettings() const noexcept { return m_hoveredSrvPillSettings; }
    [[nodiscard]] bool IsHoveredSrvPillBrowser() const noexcept { return m_hoveredSrvPillBrowser; }

    // Zoom In / Zoom Out Controls (Image 3)
    void SetZoomEnabled(bool enabled) noexcept {
        m_zoomEnabled = enabled;
        if (!enabled) m_hoveredZoom = 0;
    }
    [[nodiscard]] bool IsZoomEnabled() const noexcept { return m_zoomEnabled; }

    [[nodiscard]] bool HitTestZoomIn(POINT pt) const noexcept;
    [[nodiscard]] bool HitTestZoomOut(POINT pt) const noexcept;
    [[nodiscard]] bool HitTestZoomReset(POINT pt) const noexcept;
    bool SetHoveredZoom(int hovered) noexcept; // 0=none, 1=out, 2=reset, 3=in
    [[nodiscard]] int GetHoveredZoom() const noexcept { return m_hoveredZoom; }
    [[nodiscard]] D2D1_RECT_F GetZoomContainerBounds() const noexcept { return m_rcZoomContainer; }

    /**
     * @brief Gets the bounding rectangle of a menu button.
     * @param id HeaderMenuId to query.
     * @return D2D1_RECT_F bounds of the button.
     */
    D2D1_RECT_F GetMenuItemBounds(HeaderMenuId id) const;

    /**
     * @brief Sets which menu is currently open with an active dropdown.
     */
    void SetActiveMenu(HeaderMenuId id) { m_activeMenu = id; }
    [[nodiscard]] HeaderMenuId GetActiveMenu() const noexcept { return m_activeMenu; }

    // Run & Debug Execution state
    void SetRunEnabled(bool enabled) noexcept { m_runEnabled = enabled; }
    [[nodiscard]] bool IsRunEnabled() const noexcept { return m_runEnabled; }
    void SetDebugEnabled(bool enabled) noexcept { m_debugEnabled = enabled; }
    [[nodiscard]] bool IsDebugEnabled() const noexcept { return m_debugEnabled; }
    void SetLiveServerRunning(bool running) noexcept { m_liveServerRunning = running; }
    [[nodiscard]] bool IsLiveServerRunning() const noexcept { return m_liveServerRunning; }

    // --- I1: Active CodeLens Test Filter Chip (Top-Center Command/Filter Strip) ---
    void SetActiveTestFilter(const std::wstring& label, const std::wstring& filePath, int frameworkId, bool isRunning) {
        m_testFilterLabel = label;
        m_testFilterFile = filePath;
        m_testFilterFw = frameworkId;
        m_testFilterRunning = isRunning;
    }
    void ClearActiveTestFilter() noexcept {
        m_testFilterLabel.clear();
        m_testFilterFile.clear();
        m_testFilterFw = 0;
        m_testFilterRunning = false;
        m_hoveredTestFilter = 0;
        m_rcTestFilterChip = {};
        m_rcTestFilterClose = {};
    }
    [[nodiscard]] bool HasActiveTestFilter() const noexcept { return !m_testFilterLabel.empty(); }
    [[nodiscard]] const std::wstring& GetActiveTestFilterLabel() const noexcept { return m_testFilterLabel; }
    [[nodiscard]] const std::wstring& GetActiveTestFilterFile() const noexcept { return m_testFilterFile; }
    [[nodiscard]] int GetActiveTestFilterFramework() const noexcept { return m_testFilterFw; }
    [[nodiscard]] bool HitTestTestFilterChip(POINT pt) const noexcept;
    [[nodiscard]] bool HitTestTestFilterClose(POINT pt) const noexcept;
    bool SetHoveredTestFilter(int mode) noexcept;
    [[nodiscard]] int GetHoveredTestFilter() const noexcept { return m_hoveredTestFilter; }
    [[nodiscard]] D2D1_RECT_F GetTestFilterChipBounds() const noexcept { return m_rcTestFilterChip; }

private:
    bool m_runEnabled = true;
    bool m_debugEnabled = true;
    bool m_liveServerRunning = false;

    // I1 Test Filter Chip state
    std::wstring m_testFilterLabel;
    std::wstring m_testFilterFile;
    int m_testFilterFw = 0;
    bool m_testFilterRunning = false;
    int m_hoveredTestFilter = 0; // 0=none, 1=chip body, 2=clear x
    D2D1_RECT_F m_rcTestFilterChip{};
    D2D1_RECT_F m_rcTestFilterClose{};

    HeaderMenuId m_hoveredMenu = HeaderMenuId::None;
    HeaderMenuId m_activeMenu = HeaderMenuId::None;
    CaptionButtonType m_hoveredCaption = CaptionButtonType::None;
    HeaderExecId m_hoveredExec = HeaderExecId::None;

    std::vector<MenuItem> m_menus;
    std::vector<ExecButton> m_execButtons;
    LucideIcons m_icons;

    // Bounding rectangles for caption controls
    D2D1_RECT_F m_rcMinimize{};
    D2D1_RECT_F m_rcMaximize{};
    D2D1_RECT_F m_rcClose{};

    // Split Editor control button (Image 3)
    D2D1_RECT_F m_rcSplitEditor{};
    bool m_hoveredSplitEditor = false;
    bool m_splitEditorEnabled = true;

    // Quick Open (magnifying glass) button (Image 5)
    D2D1_RECT_F m_rcQuickOpen{};
    bool m_hoveredQuickOpen = false;
    bool m_quickOpenEnabled = true;

    // Settings gear button right beside Quick Open
    D2D1_RECT_F m_rcSettings{};
    bool m_hoveredSettings = false;

    // Run Target dropdown pill beside the Execution pill
    D2D1_RECT_F m_rcRunTarget{};
    bool m_hoveredRunTarget = false;
    int m_selectedRunTargetIdx = 0;
    std::wstring m_runTargetLabel = L"Current File";
    TooltipAnimState m_tooltipAnim;
    bool m_suppressTooltips = false;
    void SyncTooltipTarget() noexcept;
    std::wstring m_activeFileName;

    // Extensions (2x2 grid) button (Image 2)
    D2D1_RECT_F m_rcExtensions{};
    bool m_hoveredExtensions = false;
    bool m_activeExtensions = false;

    // Notifications (Bell) button on the right rail
    D2D1_RECT_F m_rcNotifications{};
    bool m_hoveredNotifications = false;
    bool m_activeNotifications = false;
    bool m_hasUnreadNotifications = false;
    bool m_showNotificationsBell = true;
    int m_notificationsDockPos = 5; ///< 5=RightTop, 4=RightBottom, 3=BottomRight
    float m_rightRailBottomY = 0.0f;

    // Server & Database State Machine & Dropdown Controls (Image 2)
    ServerDatabaseConfig m_serverDbConfig;
    ServerState m_serverState = ServerState::Stopped;
    DatabaseState m_databaseState = DatabaseState::Stopped;
    int m_databaseRetryCount = 0;
    bool m_serverLogOpened = false;
    bool m_databaseLogOpened = false;
    bool m_isRunErrorStopped = false;

    D2D1_RECT_F m_rcDatabase{};
    D2D1_RECT_F m_rcServer{};
    bool m_hoveredDatabase = false;
    bool m_hoveredServer = false;

    bool m_showDatabaseDropdown = false;
    bool m_showServerDropdown = false;
    int m_hoveredDropdownItem = -1; // -1=none, 0=item1, 1=item2
    bool m_hoveredDbSettings = false;
    bool m_hoveredServerSettings = false;
    D2D1_RECT_F m_rcDbSettingsBtn{};
    D2D1_RECT_F m_rcServerSettingsBtn{};
    D2D1_RECT_F m_rcDatabaseDropdown{};
    D2D1_RECT_F m_rcServerDropdown{};

    // Mini action buttons inside running pills (Image 3)
    D2D1_RECT_F m_rcDbPillSettings{};
    D2D1_RECT_F m_rcDbPillBrowser{};
    D2D1_RECT_F m_rcSrvPillSettings{};
    D2D1_RECT_F m_rcSrvPillBrowser{};
    bool m_hoveredDbPillSettings = false;
    bool m_hoveredDbPillBrowser = false;
    bool m_hoveredSrvPillSettings = false;
    bool m_hoveredSrvPillBrowser = false;

    // Zoom In / Zoom Out controls widget (Image 3)
    D2D1_RECT_F m_rcZoomContainer{};
    D2D1_RECT_F m_rcZoomOut{};
    D2D1_RECT_F m_rcZoomReset{};
    D2D1_RECT_F m_rcZoomIn{};
    int m_hoveredZoom = 0; // 0=none, 1=out, 2=reset, 3=in
    bool m_zoomEnabled = true;

    // Direct2D Purple Glass Gradient Brush and theme state cache
    Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> m_pHeaderGradientBrush;
    Microsoft::WRL::ComPtr<ID2D1Bitmap> m_pLogoBitmap;
    float m_lastWidth = -1.0f;
    bool  m_lastIsDark = true; ///< Tracks theme transitions to invalidate gradient cache
    bool  m_lastSideBarOnRight = false;
    ThemeMode m_lastThemeMode = static_cast<ThemeMode>(-1);
};

} // namespace phide::ui
