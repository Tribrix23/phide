#pragma once

#include "phide/ui/Theme.hpp"
#include "phide/app/AppConfig.hpp"
#include "phide/ui/LucideIcons.hpp"
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <chrono>
#include <functional>
#include <string>
#include <vector>

namespace phide::ui {

/**
 * @enum NotificationLevel
 * @brief Severity level determining the icon and accent color of a notification item.
 */
enum class NotificationLevel {
    Info,
    Warning,
    Error,
    Success
};

/**
 * @enum NotificationDockPos
 * @brief Docked tool-window & rail icon position for Notifications.
 */
enum class NotificationDockPos {
    LeftTop = 0,
    LeftBottom = 1,
    BottomLeft = 2,
    BottomRight = 3,
    RightBottom = 4,
    RightTop = 5
};

/**
 * @enum NotificationViewMode
 * @brief Display mode options for the Notifications tool window.
 */
enum class NotificationViewMode {
    DockPinned = 0,
    DockUnpinned = 1,
    Undock = 2,
    Float = 3
};

/**
 * @struct NotificationAction
 * @brief Clickable action link or button attached to a notification or suggestion card.
 */
struct NotificationAction {
    std::wstring label;           ///< Visible label (e.g. "Trust Folder", "Open Settings", "Dismiss")
    std::wstring actionId;        ///< Action identifier dispatched to Window callback
    D2D1_RECT_F bounds{};         ///< Dynamic hit-test bounds computed during Render
    bool isHovered = false;       ///< Hover state
};

/**
 * @struct NotificationItem
 * @brief Represents a single notification or suggestion entry in the Notifications sidebar.
 */
struct NotificationItem {
    uint64_t id = 0;                                    ///< Unique monotonic notification ID
    NotificationLevel level = NotificationLevel::Info;  ///< Visual severity icon
    std::wstring title;                                 ///< Concise headline
    std::wstring message;                               ///< Detailed body text
    std::chrono::system_clock::time_point timestamp;    ///< Creation timestamp for relative formatting
    bool isSuggestion = false;                          ///< True if pinned in the top Suggestions section
    bool isRunning = false;                             ///< True if pinned in the active Running section
    bool isRead = false;                                ///< Read/unread state
    bool isHovered = false;                             ///< Hover highlight state
    std::vector<NotificationAction> actions;            ///< Contextual action buttons/links
    D2D1_RECT_F cardBounds{};                           ///< Rendered row/card bounds
};

/**
 * @class NotificationsPanel
 * @brief Renders the IntelliJ-style Notifications tool window with Suggestions,
 *        scrollable Timeline, relative timestamps ("HH:MM", "Yesterday", "Last week"),
 *        contextual action links, "Clear all", and "⋮" menu with View Mode / Move to / Resize.
 */
class NotificationsPanel {
public:
    NotificationsPanel();
    ~NotificationsPanel() = default;

    /** @brief Opens the Notifications panel. */
    void Open() noexcept { m_isOpen = true; }
    /** @brief Closes the Notifications panel. */
    void Close() noexcept { m_isOpen = false; m_showHeaderMenu = false; m_activeSubmenu = -1; }
    /** @brief Toggles the Notifications panel open/closed. */
    void Toggle() noexcept { if (m_isOpen) Close(); else Open(); }
    /** @brief Returns true if the Notifications panel is currently active. */
    [[nodiscard]] bool IsOpen() const noexcept { return m_isOpen; }

    void SetDockPos(NotificationDockPos pos) noexcept { m_dockPos = pos; }
    [[nodiscard]] NotificationDockPos GetDockPos() const noexcept { return m_dockPos; }

    void SetViewMode(NotificationViewMode mode) noexcept { m_viewMode = mode; }
    [[nodiscard]] NotificationViewMode GetViewMode() const noexcept { return m_viewMode; }

    void SetBellVisible(bool visible) noexcept { m_bellVisible = visible; }
    [[nodiscard]] bool IsBellVisible() const noexcept { return m_bellVisible; }

    /** @brief Appends a new notification to the Timeline (newest first). */
    void AddNotification(NotificationLevel level, const std::wstring& title, const std::wstring& message,
                         std::vector<NotificationAction> actions = {}, bool isSuggestion = false, bool isRunning = false);

    /** @brief Removes a notification or suggestion by ID. */
    void RemoveById(uint64_t id);
    void RemoveByTitle(const std::wstring& title);

    /** @brief Clears all non-suggestion Timeline notifications. */
    void ClearTimeline();

    /** @brief Marks all notifications as read. */
    void MarkAllRead();

    /** @brief Returns true if there are any unread notifications. */
    [[nodiscard]] bool HasUnread() const noexcept;
    [[nodiscard]] bool HasRunning() const noexcept {
        for (const auto& it : m_items) {
            if (it.isRunning) return true;
        }
        return false;
    }
    [[nodiscard]] bool HasNotificationWithTitle(const std::wstring& title) const noexcept;

    /** @brief Formats a timestamp as "HH:MM" (today), "Yesterday", "Last week", or date. */
    [[nodiscard]] static std::wstring FormatRelativeTimestamp(std::chrono::system_clock::time_point tp);

    /** @brief Registers callback invoked when a notification action link is clicked: (itemId, actionId). */
    void SetOnAction(std::function<void(uint64_t, const std::wstring&)> cb) { m_onAction = std::move(cb); }
    /** @brief Registers callback invoked when the user clicks the collapse ('—') button. */
    void SetOnRequestClose(std::function<void()> cb) { m_onRequestClose = std::move(cb); }
    /** @brief Registers callback invoked when the user selects a Move to dock position. */
    void SetOnMoveTo(std::function<void(NotificationDockPos)> cb) { m_onMoveTo = std::move(cb); }
    /** @brief Registers callback invoked when the user selects a View Mode. */
    void SetOnViewModeChanged(std::function<void(NotificationViewMode)> cb) { m_onViewModeChanged = std::move(cb); }
    /** @brief Registers callback invoked when the user selects Resize (+1 wider, -1 narrower, 0 reset). */
    void SetOnResize(std::function<void(int)> cb) { m_onResize = std::move(cb); }
    /** @brief Registers callback invoked when the user clicks "Remove from Sidebar". */
    void SetOnRemoveFromSidebar(std::function<void()> cb) { m_onRemoveFromSidebar = std::move(cb); }

    /** @brief Renders the Notifications panel within the given bounds. */
    void Render(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config,
                float x, float y, float width, float height, bool roundBottomCorner = true);

    /** @brief Renders the floating '⋮' header menu and submenus outside any panel clip bounds. */
    void RenderOverlay(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config);

    /** @brief Returns true if the given client point lies inside the panel or open menu bounds. */
    [[nodiscard]] bool HitTest(POINT pt) const noexcept;
    /** @brief Updates hover states for panel items, links, buttons, and menus. */
    bool HandleMouseMove(POINT pt);
    /** @brief Handles mouse clicks inside the panel (actions, Clear all, collapse, header menu). */
    bool HandleLButtonDown(POINT pt);
    /** @brief Handles mouse wheel scrolling in the Timeline list. */
    bool HandleMouseWheel(POINT pt, short delta);
    /** @brief Returns true when cursor is over an interactive link/button in the panel. */
    [[nodiscard]] bool IsPointOverInteractive(POINT pt) const noexcept;

private:
    bool m_isOpen = false;
    bool m_bellVisible = true;
    NotificationDockPos m_dockPos = NotificationDockPos::RightTop;
    NotificationViewMode m_viewMode = NotificationViewMode::DockPinned;
    uint64_t m_nextId = 1;
    std::vector<NotificationItem> m_items;

    float m_scrollOffsetY = 0.0f;
    float m_maxScrollOffsetY = 0.0f;

    D2D1_RECT_F m_panelBounds{};
    D2D1_RECT_F m_timelineBounds{};
    D2D1_RECT_F m_rcClearAll{};
    D2D1_RECT_F m_rcCloseBtn{};
    D2D1_RECT_F m_rcMenuBtn{};
    D2D1_RECT_F m_rcMenuPopup{};
    D2D1_RECT_F m_rcMenuRows[6]{};     ///< 0:ClearAll, 1:MarkRead, 2:ViewMode, 3:MoveTo, 4:Resize, 5:RemoveFromSidebar
    D2D1_RECT_F m_rcSubmenuPopup{};
    std::vector<D2D1_RECT_F> m_rcSubmenuRows;

    bool m_hoverClearAll = false;
    bool m_hoverCloseBtn = false;
    bool m_hoverMenuBtn = false;
    bool m_showHeaderMenu = false;
    int m_hoveredMenuItem = -1;
    int m_activeSubmenu = -1;          ///< 2:ViewMode, 3:MoveTo, 4:Resize
    int m_hoveredSubmenuItem = -1;

    LucideIcons m_icons;
    std::function<void(uint64_t, const std::wstring&)> m_onAction;
    std::function<void()> m_onRequestClose;
    std::function<void(NotificationDockPos)> m_onMoveTo;
    std::function<void(NotificationViewMode)> m_onViewModeChanged;
    std::function<void(int)> m_onResize;
    std::function<void()> m_onRemoveFromSidebar;
};

} // namespace phide::ui
