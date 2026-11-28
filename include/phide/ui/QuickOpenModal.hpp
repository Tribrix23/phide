/**
 * @file QuickOpenModal.hpp
 * @brief Modal quick open palette (Ctrl+K, Ctrl+P) for searching files and commands with file extension icons.
 */

#pragma once

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <string>
#include <unordered_map>
#include <vector>
#include <wrl/client.h>
#include "phide/app/AppConfig.hpp"
#include "phide/ui/Theme.hpp"
#include "phide/ui/LucideIcons.hpp"
#include "phide/editor/WorkspaceNavigation.hpp"
#include "phide/editor/IdePolishEngines.hpp"

namespace phide::ui {

/**
 * @struct QuickOpenItem
 * @brief Represents a file, action, or command in the Quick Open palette.
 */
struct QuickOpenItem {
    enum class Type {
        Action,
        File
    } type = Type::File;

    std::wstring title;         ///< File name or Action label
    std::wstring description;   ///< Directory path or Action suffix
    std::wstring fullPath;      ///< Full file path (for Type::File)
    std::wstring shortcut;      ///< Shortcut badge (e.g. "Ctrl + P")
    FileIconType iconType = FileIconType::DefaultFile;
    std::wstring iconFileName;  ///< Filename used for Explorer-matched Seti/asset icon rendering
    bool isDirectory = false;
    bool isRecent = false;
    D2D1_RECT_F bounds{};
    int targetLine = -1;
    int targetCol = -1;
    int score = 0;
    std::wstring actionCommand;
};

/**
 * @class QuickOpenModal
 * @brief Manages the Quick Open search dialog matching user reference Image 5.
 */
class QuickOpenModal {
public:
    QuickOpenModal();
    ~QuickOpenModal() = default;

    /**
     * @brief Opens the quick open palette with recent files and workspace scan.
     */
    void Open(const std::vector<std::wstring>& recentPaths,
              const std::vector<std::wstring>& openPaths,
              const std::wstring& workspaceFolder);

    /**
     * @brief Dismisses the quick open modal.
     */
    void Close() noexcept;

    [[nodiscard]] bool IsOpen() const noexcept { return m_isOpen; }

    /**
     * @brief Renders the quick open palette overlay.
     */
    void Render(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float clientW, float clientH);

    /**
     * @brief Handles mouse movement and hover over items.
     */
    bool HandleMouseMove(POINT pt);

    /**
     * @brief Handles mouse clicks on items or background.
     */
    bool HandleMouseDown(POINT pt, std::wstring& outSelectedFile, int& outTargetLine, std::wstring& outActionCommand);

    /**
     * @brief Handles keyboard navigation (arrows, Enter, Escape, Backspace).
     */
    bool HandleKeyDown(WPARAM wParam, std::wstring& outSelectedFile, int& outTargetLine, std::wstring& outActionCommand);

    // Overloads for backwards compatibility
    bool HandleMouseDown(POINT pt, std::wstring& outSelectedFile) {
        int dummyLine = -1;
        std::wstring dummyCmd;
        return HandleMouseDown(pt, outSelectedFile, dummyLine, dummyCmd);
    }
    bool HandleKeyDown(WPARAM wParam, std::wstring& outSelectedFile) {
        int dummyLine = -1;
        std::wstring dummyCmd;
        return HandleKeyDown(wParam, outSelectedFile, dummyLine, dummyCmd);
    }

    /**
     * @brief Handles printable character typing into the search input.
     */
    bool HandleChar(wchar_t ch);

    /**
     * @brief Handles mouse wheel scrolling of results list.
     */
    bool HandleMouseWheel(short delta);

    [[nodiscard]] const std::vector<QuickOpenItem>& GetFilteredItems() const noexcept { return m_filteredItems; }
    [[nodiscard]] const std::vector<QuickOpenItem>& GetItems() const noexcept { return m_filteredItems; }
    [[nodiscard]] const std::wstring& GetQuery() const noexcept { return m_query; }
    [[nodiscard]] const std::wstring& GetFilterQuery() const noexcept { return m_query; }
    [[nodiscard]] int GetSelectedIndex() const noexcept { return m_selectedIndex; }
    [[nodiscard]] int GetLastSelectedCol() const noexcept { return m_lastSelectedCol; }
    void SetQuery(const std::wstring& q) { m_query = q; FilterItems(); }
    void SetSymbolIndex(const phide::editor::WorkspaceSymbolIndex* idx) noexcept { m_symbolIndex = idx; }
    void SetActiveDocumentContent(const std::wstring& filePath, const std::wstring& content) {
        m_activeFilePath = filePath;
        m_activeFileContent = content;
    }
    void SetLspSymbols(std::vector<phide::editor::DocumentSymbol> syms) {
        m_lspActiveSymbols = std::move(syms);
    }

    [[nodiscard]] bool HitTest(POINT pt) const noexcept {
        return m_isOpen && (pt.x >= m_modalBounds.left && pt.x <= m_modalBounds.right &&
                            pt.y >= m_modalBounds.top && pt.y <= m_modalBounds.bottom);
    }
    [[nodiscard]] bool HitTestInput(POINT pt) const noexcept {
        return m_isOpen && (pt.x >= m_inputBounds.left && pt.x <= m_inputBounds.right &&
                            pt.y >= m_inputBounds.top && pt.y <= m_inputBounds.bottom);
    }

private:
    void FilterItems();
    ID2D1Bitmap* GetAssetBitmap(ID2D1RenderTarget* pRT, const std::wstring& filename);

    bool m_isOpen = false;
    std::wstring m_query;
    int m_selectedIndex = 0;
    int m_hoveredIndex = -1;
    float m_scrollOffset = 0.0f;

    std::vector<QuickOpenItem> m_allItems;
    std::vector<QuickOpenItem> m_filteredItems;

    std::vector<std::wstring> m_recentPaths;
    std::vector<std::wstring> m_openPaths;
    std::wstring m_workspaceFolder;

    D2D1_RECT_F m_modalBounds{};
    D2D1_RECT_F m_inputBounds{};

    const phide::editor::WorkspaceSymbolIndex* m_symbolIndex = nullptr;
    std::wstring m_activeFilePath;
    std::wstring m_activeFileContent;
    std::vector<phide::editor::DocumentSymbol> m_lspActiveSymbols;
    bool m_routesDiscoveredForSession = false;
    std::vector<phide::editor::DiscoveredWebRoute> m_cachedRoutes;
    int m_lastSelectedCol = -1;

    LucideIcons m_icons;
    ID2D1RenderTarget* m_cachedAssetRT = nullptr;
    std::unordered_map<std::wstring, Microsoft::WRL::ComPtr<ID2D1Bitmap>> m_assetBitmaps;
};

} // namespace phide::ui
