/**
 * @file PopupMenu.cpp
 * @brief Implementation of the Dark IDE popup dropdown menu system.
 */

#include "phide/ui/PopupMenu.hpp"
#include <algorithm>
#include <filesystem>

namespace phide::ui {

static bool PtInRectF(POINT pt, const D2D1_RECT_F& rc) {
    return (pt.x >= rc.left && pt.x < rc.right && pt.y >= rc.top && pt.y < rc.bottom);
}

PopupMenu::PopupMenu() = default;

float PopupMenu::CalculateOptimalMenuWidth(const std::vector<PopupMenuItem>& items, const app::AppConfig& config, float minW) const {
    float maxW = minW > 0.0f ? minW : config.ScaleF(240.0f);
    for (const auto& item : items) {
        if (item.isSeparator) continue;
        float itemW = config.ScaleF(28.0f); // Left margin for checkmarks / icons
        itemW += static_cast<float>(item.label.length()) * config.ScaleF(7.8f);
        if (!item.shortcut.empty()) {
            itemW += config.ScaleF(28.0f) + static_cast<float>(item.shortcut.length()) * config.ScaleF(7.4f);
        }
        if (item.hasSubmenu) {
            itemW += config.ScaleF(26.0f);
        }
        itemW += config.ScaleF(16.0f);
        if (itemW > maxW) maxW = itemW;
    }
    return maxW;
}

void PopupMenu::OpenViewMenu(float x, float y, const app::AppConfig& config,
                             bool isSidebarOpen, bool isZoomed, bool wordWrap, size_t groupCount,
                             bool isTerminalOpen, bool isRightSidebarOpen) {
    m_isOpen = true;
    m_hoveredMainIdx = -1;
    m_activeSubmenuIdx = -1;
    m_hoveredSubmenuIdx = -1;

    BuildViewMenuItems(config, isSidebarOpen, isZoomed, wordWrap, groupCount, isTerminalOpen, isRightSidebarOpen);

    const float menuW = CalculateOptimalMenuWidth(m_items, config, config.ScaleF(230.0f));
    LayoutMenu(m_items, x, y, menuW, config, m_mainMenuBounds);
}

void PopupMenu::OpenFileMenu(float x, float y, const app::AppConfig& config, bool autoSave,
                             bool hasOpenFile, bool isDirty, bool hasOpenFolder,
                             const std::vector<std::wstring>& recentItems) {
    m_isOpen = true;
    m_hoveredMainIdx = -1;
    m_activeSubmenuIdx = -1;
    m_hoveredSubmenuIdx = -1;

    BuildFileMenuItems(autoSave, hasOpenFile, isDirty, hasOpenFolder, recentItems);

    const float menuW = CalculateOptimalMenuWidth(m_items, config, config.ScaleF(255.0f));
    LayoutMenu(m_items, x, y, menuW, config, m_mainMenuBounds);
}

void PopupMenu::OpenContextMenu(float x, float y, bool isFolder, const std::wstring& targetPath,
                                const std::wstring& rootFolder, const app::AppConfig& config,
                                bool canPaste, bool canUndo, bool canRedo,
                                float clientW, float clientH, size_t multiSelectCount) {
    m_isOpen = true;
    m_hoveredMainIdx = -1;
    m_activeSubmenuIdx = -1;
    m_hoveredSubmenuIdx = -1;

    BuildContextMenuItems(isFolder, targetPath, rootFolder, canPaste, canUndo, canRedo, multiSelectCount);

    const float menuW = CalculateOptimalMenuWidth(m_items, config, config.ScaleF(240.0f));
    LayoutMenu(m_items, x, y, menuW, config, m_mainMenuBounds, clientW, clientH);
}

void PopupMenu::OpenEditorContextMenu(float x, float y, const app::AppConfig& config,
                                     bool hasSelection, bool canPaste,
                                     float clientW, float clientH) {
    (void)hasSelection;
    m_isOpen = true;
    m_hoveredMainIdx = -1;
    m_activeSubmenuIdx = -1;
    m_hoveredSubmenuIdx = -1;
    m_items.clear();

    // 1. Change All Occurrences (Ctrl+F2)
    m_items.push_back({ MenuActionId::EditorChangeAllOccurrences, L"Change All Occurrences", L"Ctrl+F2", false, false, false, true, {}, {} });
    // 2. Refactor... (Ctrl+Shift+R)
    m_items.push_back({ MenuActionId::EditorRefactor, L"Refactor...", L"Ctrl+Shift+R", false, false, false, true, {}, {} });

    // --- Separator ---
    m_items.push_back({ MenuActionId::None, L"", L"", true, false, false, false, {}, {} });

    // 3. Cut (Ctrl+X)
    m_items.push_back({ MenuActionId::EditorCut, L"Cut", L"Ctrl+X", false, false, false, true, {}, {} });
    // 4. Copy (Ctrl+C)
    m_items.push_back({ MenuActionId::EditorCopy, L"Copy", L"Ctrl+C", false, false, false, true, {}, {} });
    // 5. Paste (Ctrl+V)
    m_items.push_back({ MenuActionId::EditorPaste, L"Paste", L"Ctrl+V", false, false, false, canPaste, {}, {} });
    // 5b. Paste from Clipboard History (Ctrl+Alt+V)
    m_items.push_back({ MenuActionId::EditorClipboardHistory, L"Clipboard History...", L"Ctrl+Alt+V", false, false, false, true, {}, {} });

    // --- Separator ---
    m_items.push_back({ MenuActionId::None, L"", L"", true, false, false, false, {}, {} });

    // 6. Format Document (Shift+Alt+F)
    m_items.push_back({ MenuActionId::CodeFormatDocument, L"Format Document", L"Shift+Alt+F", false, false, false, true, {}, {} });
    // 7. Format Selection (Ctrl+K Ctrl+F)
    m_items.push_back({ MenuActionId::CodeFormatSelection, L"Format Selection", L"Ctrl+K Ctrl+F", false, false, false, true, {}, {} });
    // 7b. Selection History Scrubber
    m_items.push_back({ MenuActionId::EditorSelectionHistory, L"Selection History...", L"Ctrl+K Ctrl+H", false, false, false, true, {}, {} });

    // --- Separator ---
    m_items.push_back({ MenuActionId::None, L"", L"", true, false, false, false, {}, {} });

    // 8. Command Palette... (Ctrl+Shift+P)
    m_items.push_back({ MenuActionId::EditorCommandPalette, L"Command Palette...", L"Ctrl+Shift+P", false, false, false, true, {}, {} });

    const float menuW = CalculateOptimalMenuWidth(m_items, config, config.ScaleF(295.0f));
    LayoutMenu(m_items, x, y, menuW, config, m_mainMenuBounds, clientW, clientH);
}

void PopupMenu::OpenEditMenu(float x, float y, const app::AppConfig& config,
                             bool canUndo, bool canRedo, bool hasSelection) {
    m_isOpen = true;
    m_hoveredMainIdx = -1;
    m_activeSubmenuIdx = -1;
    m_hoveredSubmenuIdx = -1;

    BuildEditMenuItems(canUndo, canRedo, hasSelection);

    const float menuW = config.ScaleF(295.0f);
    LayoutMenu(m_items, x, y, menuW, config, m_mainMenuBounds);
}

void PopupMenu::OpenDebugMenu(float x, float y, const app::AppConfig& config,
                              bool isLiveServerRunning, bool isDebugActive, bool canRun) {
    m_isOpen = true;
    m_hoveredMainIdx = -1;
    m_activeSubmenuIdx = -1;
    m_hoveredSubmenuIdx = -1;

    m_items.clear();

    // 1. Start Debugging (F5)
    m_items.push_back({ MenuActionId::DebugStart, L"Start Debugging", L"F5", false, false, false, canRun, {}, {}, MenuIconKind::Debug });

    // 2. Run Without Debugging (Ctrl+F5)
    m_items.push_back({ MenuActionId::DebugRunWithoutDebug, L"Run Without Debugging", L"Ctrl+F5", false, false, false, canRun, {}, {}, MenuIconKind::Run });

    // 3. Stop (Shift+F5)
    m_items.push_back({ MenuActionId::DebugStop, L"Stop", L"Shift+F5", false, false, false, (isLiveServerRunning || isDebugActive), {}, {} });

    // 4. Restart (Ctrl+Shift+F5)
    m_items.push_back({ MenuActionId::DebugRestart, L"Restart", L"Ctrl+Shift+F5", false, false, false, (isLiveServerRunning || isDebugActive), {}, {}, MenuIconKind::Refresh });

    // --- Separator ---
    m_items.push_back({ MenuActionId::None, L"", L"", true, false, false, false, {}, {} });

    // 5. Stepping actions
    m_items.push_back({ MenuActionId::DebugStepOver, L"Step Over", L"F10", false, false, false, isDebugActive, {}, {} });
    m_items.push_back({ MenuActionId::DebugStepInto, L"Step Into", L"F11", false, false, false, isDebugActive, {}, {} });
    m_items.push_back({ MenuActionId::DebugStepOut, L"Step Out", L"Shift+F11", false, false, false, isDebugActive, {}, {} });
    m_items.push_back({ MenuActionId::DebugContinue, L"Continue", L"F5", false, false, false, isDebugActive, {}, {}, MenuIconKind::Run });
    m_items.push_back({ MenuActionId::DebugPause, L"Pause", L"F6", false, false, false, isDebugActive, {}, {} });

    // --- Separator ---
    m_items.push_back({ MenuActionId::None, L"", L"", true, false, false, false, {}, {} });

    // 6. Breakpoint actions
    m_items.push_back({ MenuActionId::DebugToggleBreakpoint, L"Toggle Breakpoint", L"F9", false, false, false, true, {}, {} });
    m_items.push_back({ MenuActionId::DebugConsole, L"Debug Console", L"Ctrl+Shift+Y", false, false, false, true, {}, {}, MenuIconKind::Terminal });

    // --- Separator ---
    m_items.push_back({ MenuActionId::None, L"", L"", true, false, false, false, {}, {} });

    // 7. Live Server Controls
    if (!isLiveServerRunning) {
        m_items.push_back({ MenuActionId::DebugStartLiveServer, L"Start Live Server", L"", false, false, false, true, {}, {}, MenuIconKind::Server });
    } else {
        m_items.push_back({ MenuActionId::DebugStopLiveServer, L"Stop Live Server", L"", false, false, false, true, {}, {}, MenuIconKind::Server });
        m_items.push_back({ MenuActionId::DebugRestartLiveServer, L"Restart Live Server", L"", false, false, false, true, {}, {}, MenuIconKind::Refresh });
    }

    const float menuW = config.ScaleF(240.0f);
    LayoutMenu(m_items, x, y, menuW, config, m_mainMenuBounds);
}

void PopupMenu::OpenCodeMenu(float x, float y, const app::AppConfig& config,
                             bool hasDoc, bool hasSelection) {
    m_isOpen = true;
    m_hoveredMainIdx = -1;
    m_activeSubmenuIdx = -1;
    m_hoveredSubmenuIdx = -1;

    m_items.clear();

    // 1. Formatting
    m_items.push_back({ MenuActionId::CodeFormatDocument,   L"Format Document",              L"Shift+Alt+F", false, false, false, hasDoc, {}, {} });
    m_items.push_back({ MenuActionId::CodeFormatSelection,  L"Format Selection",             L"Ctrl+K Ctrl+F", false, false, false, hasDoc && hasSelection, {}, {} });

    // --- Separator ---
    m_items.push_back({ MenuActionId::None,                 L"",                             L"",            true,  false, false, false, {}, {} });

    // 2. Comments & Emmet
    m_items.push_back({ MenuActionId::CodeToggleLineComment,  L"Toggle Line Comment",        L"Ctrl+/",      false, false, false, hasDoc, {}, {} });
    m_items.push_back({ MenuActionId::CodeToggleBlockComment, L"Toggle Block Comment",       L"Shift+Alt+A", false, false, false, hasDoc, {}, {} });
    m_items.push_back({ MenuActionId::CodeEmmetExpand,        L"Emmet: Expand Abbreviation", L"Tab",         false, false, false, hasDoc, {}, {} });

    // --- Separator ---
    m_items.push_back({ MenuActionId::None,                 L"",                             L"",            true,  false, false, false, {}, {} });

    // 3. Navigation & Symbol Operations
    m_items.push_back({ MenuActionId::CodeGoToDefinition,   L"Go to Definition",             L"F12",         false, false, false, hasDoc, {}, {} });
    m_items.push_back({ MenuActionId::CodePeekDefinition,   L"Peek Definition",              L"Alt+F12",     false, false, false, hasDoc, {}, {} });
    m_items.push_back({ MenuActionId::CodeRenameSymbol,     L"Rename Symbol",                L"F2",          false, false, false, hasDoc, {}, {} });
    m_items.push_back({ MenuActionId::CodeRefactor,         L"Refactor...",                  L"Ctrl+Shift+R",false, false, false, hasDoc, {}, {} });

    // --- Separator ---
    m_items.push_back({ MenuActionId::None,                 L"",                             L"",            true,  false, false, false, {}, {} });

    // 4. Imports & Source Actions
    m_items.push_back({ MenuActionId::CodeOrganizeImports,  L"Organize Imports",             L"Shift+Alt+O", false, false, false, hasDoc, {}, {} });

    // --- Separator ---
    m_items.push_back({ MenuActionId::None,                 L"",                             L"",            true,  false, false, false, {}, {} });

    // 5. Folding & Bracket Navigation
    m_items.push_back({ MenuActionId::CodeJumpToBracket,    L"Jump to Matching Bracket",     L"Ctrl+Shift+\\", false, false, false, hasDoc, {}, {} });
    m_items.push_back({ MenuActionId::CodeFoldAll,          L"Fold All",                     L"Ctrl+K Ctrl+0", false, false, false, hasDoc, {}, {} });
    m_items.push_back({ MenuActionId::CodeUnfoldAll,        L"Unfold All",                   L"Ctrl+K Ctrl+J", false, false, false, hasDoc, {}, {} });

    // --- Separator ---
    m_items.push_back({ MenuActionId::None,                 L"",                             L"",            true,  false, false, false, {}, {} });

    // 6. Symbol Search, References, History & Bookmarks
    m_items.push_back({ MenuActionId::CodeFindReferences,   L"Find All References",          L"Shift+F12",   false, false, false, hasDoc, {}, {}, MenuIconKind::FindReferences });
    m_items.push_back({ MenuActionId::CodeTypeDefinition,   L"Go to Type Definition",        L"",            false, false, false, hasDoc, {}, {} });
    m_items.push_back({ MenuActionId::CodeTypeHierarchy,    L"Show Type Hierarchy",          L"",            false, false, false, hasDoc, {}, {}, MenuIconKind::CallHierarchy });
    m_items.push_back({ MenuActionId::CodeImplementation,   L"Go to Implementation",         L"Ctrl+F12",    false, false, false, hasDoc, {}, {} });
    m_items.push_back({ MenuActionId::CodeGoToSymbol,       L"Go to Symbol in Editor...",    L"Ctrl+Shift+O",false, false, false, hasDoc, {}, {}, MenuIconKind::DocumentOutline });
    m_items.push_back({ MenuActionId::NavBack,              L"Navigate Back",                L"Alt+Left",    false, false, false, true,   {}, {}, MenuIconKind::Undo });
    m_items.push_back({ MenuActionId::NavForward,           L"Navigate Forward",             L"Alt+Right",   false, false, false, true,   {}, {} });
    m_items.push_back({ MenuActionId::ToggleBookmark,       L"Toggle Line Bookmark",         L"Ctrl+Alt+K",  false, false, false, hasDoc, {}, {} });
    m_items.push_back({ MenuActionId::NextBookmark,         L"Next Bookmark",                L"Ctrl+Alt+N",  false, false, false, hasDoc, {}, {} });
    m_items.push_back({ MenuActionId::PrevBookmark,         L"Previous Bookmark",            L"Ctrl+Alt+P",  false, false, false, hasDoc, {}, {} });

    const float codeMenuW = CalculateOptimalMenuWidth(m_items, config, config.ScaleF(295.0f));
    LayoutMenu(m_items, x, y, codeMenuW, config, m_mainMenuBounds);
}

void PopupMenu::OpenToolsMenu(float x, float y, const app::AppConfig& config,
                              bool hasDoc, bool isTerminalOpen, bool isLiveServerRunning) {
    m_isOpen = true;
    m_hoveredMainIdx = -1;
    m_activeSubmenuIdx = -1;
    m_hoveredSubmenuIdx = -1;

    m_items.clear();

    // 1. Build & Test Actions
    m_items.push_back({ MenuActionId::ToolsBuildProject,        L"Build Project",                 L"Ctrl+Shift+B", false, false, false, true, {}, {}, MenuIconKind::TaskRunner });
    m_items.push_back({ MenuActionId::ToolsRunTests,            L"Run Verification Tests",        L"Ctrl+Alt+T",   false, false, false, true, {}, {}, MenuIconKind::TestExplorer });

    // --- Separator ---
    m_items.push_back({ MenuActionId::None,                     L"",                              L"",             true,  false, false, false, {}, {} });

    // 2. Editor Tools
    m_items.push_back({ MenuActionId::ToolsFormatDocument,      L"Format Active Document",        L"Shift+Alt+F",  false, false, false, hasDoc, {}, {} });
    m_items.push_back({ MenuActionId::ToolsEmmetExpand,         L"Expand Snippet / Emmet",        L"Tab",          false, false, false, hasDoc, {}, {} });

    // --- Separator ---
    m_items.push_back({ MenuActionId::None,                     L"",                              L"",             true,  false, false, false, {}, {} });

    // 3. Modals & Palettes
    m_items.push_back({ MenuActionId::ToolsColorThemePicker,    L"Color Theme Picker...",         L"Ctrl+K Ctrl+T",false, false, false, true, {}, {}, MenuIconKind::Settings });
    m_items.push_back({ MenuActionId::ToolsKeyboardShortcuts,   L"Keyboard Shortcuts Reference",  L"Ctrl+K Ctrl+S",false, false, false, true, {}, {} });
    m_items.push_back({ MenuActionId::ToolsCommandPalette,      L"Command Palette / Quick Open...",L"Ctrl+P",      false, false, false, true, {}, {}, MenuIconKind::Search });

    // --- Separator ---
    m_items.push_back({ MenuActionId::None,                     L"",                              L"",             true,  false, false, false, {}, {} });

    // 4. Panel & Server Toggles
    std::wstring termLabel = isTerminalOpen ? L"Close Integrated Terminal" : L"Toggle Integrated Terminal";
    m_items.push_back({ MenuActionId::ToolsToggleTerminal,      termLabel,                        L"Ctrl+`",       false, false, false, true, {}, {}, MenuIconKind::Terminal });
    m_items.push_back({ MenuActionId::ToolsToggleGitGraph,      L"Open Source Control Git Graph", L"Ctrl+Shift+G", false, false, false, true, {}, {}, MenuIconKind::GitBranch });
    std::wstring liveLabel = isLiveServerRunning ? L"Stop Live Server" : L"Start Live Server (HTTP)";
    m_items.push_back({ MenuActionId::ToolsLiveServerManager,   liveLabel,                        L"Ctrl+Alt+L",   false, false, false, true, {}, {}, MenuIconKind::Server });

    // --- Separator ---
    m_items.push_back({ MenuActionId::None,                     L"",                              L"",             true,  false, false, false, {}, {} });

    // 5. Diagnostics & Memory Cache
    m_items.push_back({ MenuActionId::ToolsCleanMemoryCache,    L"Clean Memory Cache & Run GC",   L"",             false, false, false, true, {}, {}, MenuIconKind::Refresh });

    const float toolsMenuW = CalculateOptimalMenuWidth(m_items, config, config.ScaleF(285.0f));
    LayoutMenu(m_items, x, y, toolsMenuW, config, m_mainMenuBounds);
}

void PopupMenu::OpenWindowMenu(float x, float y, const app::AppConfig& config,
                              bool isFullscreen, bool isSidebarOpen, bool isTerminalOpen, bool hasDoc) {
    m_isOpen = true;
    m_hoveredMainIdx = -1;
    m_activeSubmenuIdx = -1;
    m_hoveredSubmenuIdx = -1;

    m_items.clear();

    // 1. Window Creation & Close
    m_items.push_back({ MenuActionId::WindowNewWindow,          L"New Window",                 L"Ctrl+Shift+N",   false, false, false, true, {}, {}, MenuIconKind::WindowIcon });
    m_items.push_back({ MenuActionId::WindowCloseWindow,        L"Close Window",               L"Alt+F4",         false, false, false, true, {}, {} });

    // --- Separator ---
    m_items.push_back({ MenuActionId::None,                     L"",                           L"",               true,  false, false, false, {}, {} });

    // 2. Window Layout & Zoom
    m_items.push_back({ MenuActionId::WindowToggleFullScreen,   L"Toggle Full Screen",         L"F11",            false, isFullscreen, false, true, {}, {} });
    m_items.push_back({ MenuActionId::WindowZoomIn,             L"Zoom In",                    L"Ctrl+=",         false, false, false, true, {}, {} });
    m_items.push_back({ MenuActionId::WindowZoomOut,            L"Zoom Out",                   L"Ctrl+-",         false, false, false, true, {}, {} });
    m_items.push_back({ MenuActionId::WindowResetZoom,          L"Reset Zoom",                 L"Ctrl+0",         false, false, false, true, {}, {} });

    // --- Separator ---
    m_items.push_back({ MenuActionId::None,                     L"",                           L"",               true,  false, false, false, {}, {} });

    // 3. Panels & Sidebars
    m_items.push_back({ MenuActionId::WindowToggleSideBar,      L"Toggle Primary Side Bar",    L"Ctrl+B",         false, isSidebarOpen, false, true, {}, {} });
    m_items.push_back({ MenuActionId::WindowToggleTerminal,     L"Toggle Integrated Terminal", L"Ctrl+`",         false, isTerminalOpen, false, true, {}, {} });

    // --- Separator ---
    m_items.push_back({ MenuActionId::None,                     L"",                           L"",               true,  false, false, false, {}, {} });

    // 4. Tab Navigation & Split
    m_items.push_back({ MenuActionId::WindowNextTab,            L"Next Tab",                   L"Ctrl+Tab",       false, false, false, hasDoc, {}, {} });
    m_items.push_back({ MenuActionId::WindowPrevTab,            L"Previous Tab",               L"Ctrl+Shift+Tab", false, false, false, hasDoc, {}, {} });
    m_items.push_back({ MenuActionId::WindowSplitEditor,        L"Split Editor Right",         L"Ctrl+\\",        false, false, false, hasDoc, {}, {}, MenuIconKind::SplitEditor });
    m_items.push_back({ MenuActionId::WindowCloseEditor,        L"Close Active Editor",        L"Ctrl+W",         false, false, false, hasDoc, {}, {} });
    m_items.push_back({ MenuActionId::None,                     L"",                           L"",               true,  false, false, false, {}, {} });
    m_items.push_back({ MenuActionId::WindowNextGroup,          L"Focus Next Editor Group",    L"Ctrl+K Ctrl+Right", false, false, false, true, {}, {} });
    m_items.push_back({ MenuActionId::WindowPrevGroup,          L"Focus Previous Editor Group", L"Ctrl+K Ctrl+Left", false, false, false, true, {}, {} });

    const float windowMenuW = CalculateOptimalMenuWidth(m_items, config, config.ScaleF(270.0f));
    LayoutMenu(m_items, x, y, windowMenuW, config, m_mainMenuBounds);
}

void PopupMenu::OpenHelpMenu(float x, float y, const app::AppConfig& config) {
    m_isOpen = true;
    m_hoveredMainIdx = -1;
    m_activeSubmenuIdx = -1;
    m_hoveredSubmenuIdx = -1;

    m_items.clear();

    // 1. Navigation & Interactive Guide
    m_items.push_back({ MenuActionId::HelpShowAllCommands,    L"Show All Commands",             L"Ctrl+Shift+P",   false, false, false, true, {}, {}, MenuIconKind::Search });
    m_items.push_back({ MenuActionId::HelpWelcome,            L"Open Walkthrough...",           L"",               false, false, false, true, {}, {}, MenuIconKind::Book });
    m_items.push_back({ MenuActionId::HelpInteractiveGuide,   L"Interactive Guide",             L"",               false, false, false, true, {}, {}, MenuIconKind::Book });
    m_items.push_back({ MenuActionId::HelpDocumentation,      L"Documentation",                 L"F1",             false, false, false, true, {}, {}, MenuIconKind::Help });
    m_items.push_back({ MenuActionId::HelpKeyboardShortcuts,  L"Keyboard Shortcuts",            L"Ctrl+K Ctrl+S",  false, false, false, true, {}, {} });

    // --- Separator ---
    m_items.push_back({ MenuActionId::None,                   L"",                              L"",               true,  false, false, false, {}, {} });

    // 2. Diagnostics & Application Logs (cascading submenu)
    PopupMenuItem showLogsItem;
    showLogsItem.actionId = MenuActionId::HelpShowLogs;
    showLogsItem.label = L"Show Logs";
    showLogsItem.hasSubmenu = true;
    showLogsItem.isEnabled = true;
    showLogsItem.icon = MenuIconKind::LogDoc;
    showLogsItem.submenuItems.push_back({ MenuActionId::HelpShowSystemLog,   L"System Log (Today)",        L"", false, false, false, true, {}, {} });
    showLogsItem.submenuItems.push_back({ MenuActionId::HelpShowErrorLog,    L"Error Log (Today)",         L"", false, false, false, true, {}, {} });
    showLogsItem.submenuItems.push_back({ MenuActionId::HelpShowCrashLog,    L"Latest Crash Log",          L"", false, false, false, true, {}, {} });
    showLogsItem.submenuItems.push_back({ MenuActionId::None,                L"",                          L"", true,  false, false, false, {}, {} });
    showLogsItem.submenuItems.push_back({ MenuActionId::HelpShowEditorLog,   L"Editor Log (Today)",        L"", false, false, false, true, {}, {} });
    showLogsItem.submenuItems.push_back({ MenuActionId::HelpShowLspLog,      L"LSP Log (Today)",           L"", false, false, false, true, {}, {} });
    showLogsItem.submenuItems.push_back({ MenuActionId::HelpShowServerLog,   L"Server & DB Log (Today)",   L"", false, false, false, true, {}, {} });
    showLogsItem.submenuItems.push_back({ MenuActionId::HelpShowPluginsLog,  L"Plugins Log (Today)",       L"", false, false, false, true, {}, {} });
    showLogsItem.submenuItems.push_back({ MenuActionId::None,                L"",                          L"", true,  false, false, false, {}, {} });
    showLogsItem.submenuItems.push_back({ MenuActionId::HelpOpenLogsFolder,  L"Open Logs Folder...",       L"", false, false, false, true, {}, {} });
    m_items.push_back(std::move(showLogsItem));

    // --- Separator ---
    m_items.push_back({ MenuActionId::None,                   L"",                              L"",               true,  false, false, false, {}, {} });

    // 3. Direct Social & Support Channels
    m_items.push_back({ MenuActionId::HelpContactEmail,       L"✉ Contact via Email (Gmail)",  L"",               false, false, false, true, {}, {} });
    m_items.push_back({ MenuActionId::HelpFacebook,           L"🌐 Facebook Profile",           L"",               false, false, false, true, {}, {} });
    m_items.push_back({ MenuActionId::HelpWhatsApp,           L"💬 WhatsApp Channel",           L"",               false, false, false, true, {}, {} });
    m_items.push_back({ MenuActionId::HelpDiscord,            L"🎮 Discord Community",          L"",               false, false, false, true, {}, {} });

    // --- Separator ---
    m_items.push_back({ MenuActionId::None,                   L"",                              L"",               true,  false, false, false, {}, {} });

    // 3. About
    m_items.push_back({ MenuActionId::HelpAbout,              L"About Phide - Web Development IDE", L"",           false, false, false, true, {}, {} });

    const float helpMenuW = CalculateOptimalMenuWidth(m_items, config, config.ScaleF(280.0f));
    LayoutMenu(m_items, x, y, helpMenuW, config, m_mainMenuBounds);
}

void PopupMenu::OpenMoreActionsMenu(float x, float y, const app::AppConfig& config, float clientW, float clientH) {
    m_isOpen = true;
    m_hoveredMainIdx = -1;
    m_activeSubmenuIdx = -1;
    m_hoveredSubmenuIdx = -1;

    m_items.clear();
    // 1. Monitor & More Actions with bespoke Lucide/IDE vector icons
    m_items.push_back({ MenuActionId::ViewMonitor,          L"Monitor",                                L"",             false, false, false, true, {}, {}, MenuIconKind::Monitor });
    m_items.push_back({ MenuActionId::ViewTestExplorer,     L"Test Explorer",                          L"",             false, false, false, true, {}, {}, MenuIconKind::TestExplorer });
    m_items.push_back({ MenuActionId::ViewTaskRunner,       L"Task Runner",                            L"",             false, false, false, true, {}, {}, MenuIconKind::TaskRunner });
    m_items.push_back({ MenuActionId::ViewSqlConsole,       L"SQL Query Console...",                   L"",             false, false, false, true, {}, {}, MenuIconKind::SqlConsole });
    m_items.push_back({ MenuActionId::ViewDatabaseErd,      L"Database ER Diagram & Schema Diff...",   L"",             false, false, false, true, {}, {}, MenuIconKind::DatabaseErd });
    m_items.push_back({ MenuActionId::ViewWorkspaceAudit,   L"Workspace Dead Code & .env Audit...",    L"",             false, false, false, true, {}, {}, MenuIconKind::WorkspaceAudit });
    m_items.push_back({ MenuActionId::EnvSyncKeysToExample, L"Sync Workspace .env Keys to .env.example", L"",           false, false, false, true, {}, {}, MenuIconKind::EnvSyncKeys });
    m_items.push_back({ MenuActionId::ViewHeatmap,          L"Activity Heatmap...",                    L"",             false, false, false, true, {}, {}, MenuIconKind::ActivityHeatmap });
    m_items.push_back({ MenuActionId::ViewApiTester,        L"API Tester",                             L"",             false, false, false, true, {}, {}, MenuIconKind::ApiTester });
    m_items.push_back({ MenuActionId::ViewGraphNetwork,     L"Graph Network",                          L"",             false, false, false, true, {}, {}, MenuIconKind::GraphNetwork });
    m_items.push_back({ MenuActionId::None,                 L"",                                       L"",             true,  false, false, false, {}, {} });
    m_items.push_back({ MenuActionId::CodeFindReferences,   L"Find All References",                    L"Shift+F12",    false, false, false, true, {}, {}, MenuIconKind::FindReferences });
    m_items.push_back({ MenuActionId::MoreCallHierarchy,    L"Call Hierarchy",                         L"",             false, false, false, true, {}, {}, MenuIconKind::CallHierarchy });
    m_items.push_back({ MenuActionId::MoreCodeHierarchy,    L"Document Outline",                       L"Ctrl+Shift+O", false, false, false, true, {}, {}, MenuIconKind::DocumentOutline });
    m_items.push_back({ MenuActionId::MoreTraceCode,        L"Trace Call Path",                        L"",             false, false, false, true, {}, {}, MenuIconKind::TraceCallPath });
    m_items.push_back({ MenuActionId::MoreCodeMetrics,      L"Code Metrics",                           L"",             false, false, false, true, {}, {}, MenuIconKind::CodeMetrics });

    const float moreMenuW = CalculateOptimalMenuWidth(m_items, config, config.ScaleF(220.0f));
    const float menuX = config.sideBarOnRight ? (x - moreMenuW - config.ScaleF(4.0f)) : x;
    LayoutMenu(m_items, menuX, y, moreMenuW, config, m_mainMenuBounds, clientW, clientH);
}

void PopupMenu::OpenHeaderSettingsMenu(float x, float y, const app::AppConfig& config,
                                       bool canSplit, float clientW, float clientH) {
    m_isOpen = true;
    m_hoveredMainIdx = -1;
    m_activeSubmenuIdx = -1;
    m_hoveredSubmenuIdx = -1;

    m_items.clear();
    m_items.push_back({ MenuActionId::SettingsChangeRestriction, L"Change Project Restriction", L"",       false, false, false, true,     {}, {}, MenuIconKind::AuditShield });
    m_items.push_back({ MenuActionId::WindowSplitEditor,         L"Split Editor Right",         L"Ctrl+\\", false, false, false, canSplit, {}, {}, MenuIconKind::SplitEditor });
    m_items.push_back({ MenuActionId::None,                      L"",                           L"",       true,  false, false, false,    {}, {} });
    m_items.push_back({ MenuActionId::SettingsOpenSettings,      L"Settings",                   L"Ctrl+,", false, false, false, true,     {}, {}, MenuIconKind::Settings });

    const float menuW = CalculateOptimalMenuWidth(m_items, config, config.ScaleF(240.0f));
    const float adjustedX = (std::max)(config.ScaleF(6.0f), x - menuW * 0.5f);
    LayoutMenu(m_items, adjustedX, y, menuW, config, m_mainMenuBounds, clientW, clientH);
}

void PopupMenu::OpenRunTargetMenu(float x, float y, const app::AppConfig& config,
                                    int selectedIdx, const std::wstring& activeFileName,
                                    const std::vector<std::wstring>& recentFiles,
                                    const std::vector<std::wstring>& configNames,
                                    float clientW, float clientH) {
    m_isOpen = true;
    m_hoveredMainIdx = -1;
    m_activeSubmenuIdx = -1;
    m_hoveredSubmenuIdx = -1;
    m_runTargetFileName = activeFileName;

    m_items.clear();
    m_items.push_back({ MenuActionId::RunTargetActiveFile, L"Current File", L"Ctrl+F5", false, selectedIdx == 0, false, true, {}, {}, MenuIconKind::ActiveFileIcon });

    if (!recentFiles.empty()) {
        const size_t maxRec = (std::min)(recentFiles.size(), static_cast<size_t>(3));
        for (size_t i = 0; i < maxRec; ++i) {
            MenuActionId act = static_cast<MenuActionId>(static_cast<int>(MenuActionId::RunTargetRecent0) + static_cast<int>(i));
            std::wstring lbl = recentFiles[i];
            size_t slash = lbl.find_last_of(L"\\/");
            if (slash != std::wstring::npos) lbl = lbl.substr(slash + 1);
            m_items.push_back({ act, lbl, L"", false, selectedIdx == 100 + static_cast<int>(i), false, true, {}, {}, MenuIconKind::ActiveFileIcon });
        }
    }

    const size_t maxCfgs = (std::min)(configNames.size(), static_cast<size_t>(8));
    if (maxCfgs > 0) {
        m_items.push_back({ MenuActionId::None, L"", L"", true, false, false, false, {}, {} });
        for (size_t i = 0; i < maxCfgs; ++i) {
            MenuActionId act = static_cast<MenuActionId>(static_cast<int>(MenuActionId::RunTargetConfig0) + static_cast<int>(i));
            m_items.push_back({ act, configNames[i], L"", false, selectedIdx == static_cast<int>(i) + 1, false, true, {}, {}, MenuIconKind::Run });
        }
    }

    m_items.push_back({ MenuActionId::None, L"", L"", true, false, false, false, {}, {} });
    m_items.push_back({ MenuActionId::RunTargetEditConfigs, L"Edit Configurations...", L"", false, false, false, true, {}, {}, MenuIconKind::Settings });

    const float menuW = CalculateOptimalMenuWidth(m_items, config, config.ScaleF(220.0f));
    LayoutMenu(m_items, x, y, menuW, config, m_mainMenuBounds, clientW, clientH);
}

void PopupMenu::OpenEncodingMenu(float x, float y, const app::AppConfig& config,
                                 int currentEncoding, bool isCRLF, bool hasDoc,
                                 float clientW, float clientH) {
    m_isOpen = true;
    m_hoveredMainIdx = -1;
    m_activeSubmenuIdx = -1;
    m_hoveredSubmenuIdx = -1;

    m_items.clear();
    m_items.push_back({ MenuActionId::StatusEolCRLF, L"Line Ending: CRLF (Windows)", L"", false, isCRLF,  false, hasDoc, {}, {} });
    m_items.push_back({ MenuActionId::StatusEolLF,   L"Line Ending: LF (Unix)",      L"", false, !isCRLF, false, hasDoc, {}, {} });
    m_items.push_back({ MenuActionId::None, L"", L"", true, false, false, false, {}, {} });
    m_items.push_back({ MenuActionId::StatusSaveUtf8,    L"Save as UTF-8",           L"", false, currentEncoding == 0, false, hasDoc, {}, {} });
    m_items.push_back({ MenuActionId::StatusSaveUtf8Bom, L"Save as UTF-8 with BOM",  L"", false, currentEncoding == 1, false, hasDoc, {}, {} });
    m_items.push_back({ MenuActionId::StatusSaveUtf16Le, L"Save as UTF-16 LE",       L"", false, currentEncoding == 2, false, hasDoc, {}, {} });
    m_items.push_back({ MenuActionId::StatusSaveUtf16Be, L"Save as UTF-16 BE",       L"", false, currentEncoding == 3, false, hasDoc, {}, {} });
    m_items.push_back({ MenuActionId::StatusSaveWin1252, L"Save as Windows-1252",    L"", false, currentEncoding == 4, false, hasDoc, {}, {} });
    m_items.push_back({ MenuActionId::None, L"", L"", true, false, false, false, {}, {} });
    m_items.push_back({ MenuActionId::StatusReopenUtf8,    L"Reopen with UTF-8",        L"", false, false, false, hasDoc, {}, {} });
    m_items.push_back({ MenuActionId::StatusReopenUtf16Le, L"Reopen with UTF-16 LE",    L"", false, false, false, hasDoc, {}, {} });
    m_items.push_back({ MenuActionId::StatusReopenWin1252, L"Reopen with Windows-1252", L"", false, false, false, hasDoc, {}, {} });

    const float menuW = CalculateOptimalMenuWidth(m_items, config, config.ScaleF(240.0f));
    LayoutMenu(m_items, x, y, menuW, config, m_mainMenuBounds, clientW, clientH);
}

void PopupMenu::OpenIndentationMenu(float x, float y, const app::AppConfig& config,
                                    bool insertSpaces, int tabSize,
                                    float clientW, float clientH) {
    m_isOpen = true;
    m_hoveredMainIdx = -1;
    m_activeSubmenuIdx = -1;
    m_hoveredSubmenuIdx = -1;

    m_items.clear();
    m_items.push_back({ MenuActionId::StatusIndentSpaces, L"Indent Using Spaces", L"", false, insertSpaces,  false, true, {}, {} });
    m_items.push_back({ MenuActionId::StatusIndentTabs,   L"Indent Using Tabs",   L"", false, !insertSpaces, false, true, {}, {} });
    m_items.push_back({ MenuActionId::None, L"", L"", true, false, false, false, {}, {} });
    m_items.push_back({ MenuActionId::StatusTabSize2,     L"Tab Size: 2",         L"", false, tabSize == 2,  false, true, {}, {} });
    m_items.push_back({ MenuActionId::StatusTabSize4,     L"Tab Size: 4",         L"", false, tabSize == 4,  false, true, {}, {} });
    m_items.push_back({ MenuActionId::StatusTabSize8,     L"Tab Size: 8",         L"", false, tabSize == 8,  false, true, {}, {} });

    const float menuW = CalculateOptimalMenuWidth(m_items, config, config.ScaleF(200.0f));
    LayoutMenu(m_items, x, y, menuW, config, m_mainMenuBounds, clientW, clientH);
}

void PopupMenu::BuildEditMenuItems(bool canUndo, bool canRedo, bool hasSelection) {
    (void)hasSelection;
    m_items.clear();

    // 1. Undo (Ctrl+Z)
    m_items.push_back({ MenuActionId::EditUndo, L"Undo", L"Ctrl+Z", false, false, false, canUndo, {}, {}, MenuIconKind::Undo });
    // 2. Redo (Ctrl+Y)
    m_items.push_back({ MenuActionId::EditRedo, L"Redo", L"Ctrl+Y", false, false, false, canRedo, {}, {}, MenuIconKind::Redo });

    // --- Separator ---
    m_items.push_back({ MenuActionId::None, L"", L"", true, false, false, false, {}, {} });

    // 3. Cut (Ctrl+X)
    m_items.push_back({ MenuActionId::EditCut, L"Cut", L"Ctrl+X", false, false, false, true, {}, {}, MenuIconKind::Cut });
    // 4. Copy (Ctrl+C)
    m_items.push_back({ MenuActionId::EditCopy, L"Copy", L"Ctrl+C", false, false, false, true, {}, {}, MenuIconKind::Copy });
    // 5. Paste (Ctrl+V)
    m_items.push_back({ MenuActionId::EditPaste, L"Paste", L"Ctrl+V", false, false, false, true, {}, {}, MenuIconKind::Paste });

    // --- Separator ---
    m_items.push_back({ MenuActionId::None, L"", L"", true, false, false, false, {}, {} });

    // 6. Find (Ctrl+F)
    m_items.push_back({ MenuActionId::EditFind, L"Find", L"Ctrl+F", false, false, false, true, {}, {}, MenuIconKind::Search });
    // 7. Replace (Ctrl+H)
    m_items.push_back({ MenuActionId::EditReplace, L"Replace", L"Ctrl+H", false, false, false, true, {}, {} });

    // --- Separator ---
    m_items.push_back({ MenuActionId::None, L"", L"", true, false, false, false, {}, {} });

    // 8. Find in Files (Ctrl+Shift+F)
    m_items.push_back({ MenuActionId::EditFindInFiles, L"Find in Files", L"Ctrl+Shift+F", false, false, false, true, {}, {}, MenuIconKind::Search });
    // 9. Replace in Files (Ctrl+Shift+H)
    m_items.push_back({ MenuActionId::EditReplaceInFiles, L"Replace in Files", L"Ctrl+Shift+H", false, false, false, true, {}, {} });

    // --- Separator ---
    m_items.push_back({ MenuActionId::None, L"", L"", true, false, false, false, {}, {} });

    // 10. Toggle Line Comment (Ctrl+/)
    m_items.push_back({ MenuActionId::EditToggleLineComment, L"Toggle Line Comment", L"Ctrl+/", false, false, false, true, {}, {} });
    // 11. Toggle Block Comment (Shift+Alt+A)
    m_items.push_back({ MenuActionId::EditToggleBlockComment, L"Toggle Block Comment", L"Shift+Alt+A", false, false, false, true, {}, {} });
    // 12. Emmet: Expand / Wrap / Balance
    m_items.push_back({ MenuActionId::EditEmmetExpand, L"Emmet: Expand Abbreviation", L"Tab", false, false, false, true, {}, {} });
    m_items.push_back({ MenuActionId::EditEmmetWrap, L"Emmet: Wrap with Abbreviation...", L"", false, false, false, true, {}, {} });
    m_items.push_back({ MenuActionId::EditEmmetBalanceOutward, L"Emmet: Balance (Outward)", L"", false, false, false, true, {}, {} });
    m_items.push_back({ MenuActionId::EditEmmetBalanceInward, L"Emmet: Balance (Inward)", L"", false, false, false, true, {}, {} });

    // 12b. Transform Case Submenu
    PopupMenuItem caseItem;
    caseItem.actionId = MenuActionId::EditCaseTransform;
    caseItem.label = L"Transform Case";
    caseItem.hasSubmenu = true;
    caseItem.isEnabled = true;
    caseItem.submenuItems.push_back({ MenuActionId::EditCaseUpper, L"UPPERCASE", L"", false, false, false, true, {}, {} });
    caseItem.submenuItems.push_back({ MenuActionId::EditCaseLower, L"lowercase", L"", false, false, false, true, {}, {} });
    caseItem.submenuItems.push_back({ MenuActionId::EditCaseTitle, L"Title Case", L"", false, false, false, true, {}, {} });
    caseItem.submenuItems.push_back({ MenuActionId::EditCaseCamel, L"camelCase", L"", false, false, false, true, {}, {} });
    caseItem.submenuItems.push_back({ MenuActionId::EditCaseSnake, L"snake_case", L"", false, false, false, true, {}, {} });
    caseItem.submenuItems.push_back({ MenuActionId::EditCaseKebab, L"kebab-case", L"", false, false, false, true, {}, {} });
    m_items.push_back(std::move(caseItem));

    // --- Separator ---
    m_items.push_back({ MenuActionId::None, L"", L"", true, false, false, false, {}, {} });

    // 13. Format Document (Shift+Alt+F)
    m_items.push_back({ MenuActionId::CodeFormatDocument, L"Format Document", L"Shift+Alt+F", false, false, false, true, {}, {} });
    // 14. Format Selection (Ctrl+K Ctrl+F)
    m_items.push_back({ MenuActionId::CodeFormatSelection, L"Format Selection", L"Ctrl+K Ctrl+F", false, false, false, true, {}, {} });

    // --- Separator ---
    m_items.push_back({ MenuActionId::None, L"", L"", true, false, false, false, {}, {} });

    // 15. Multi-Cursor & Line Manipulation
    m_items.push_back({ MenuActionId::EditorSelectAllOccurrences, L"Select All Occurrences", L"Ctrl+Shift+L", false, false, false, true, {}, {} });
    m_items.push_back({ MenuActionId::EditMoveLineUp,             L"Move Line Up",           L"Alt+Up",       false, false, false, true, {}, {} });
    m_items.push_back({ MenuActionId::EditMoveLineDown,           L"Move Line Down",         L"Alt+Down",     false, false, false, true, {}, {} });
    m_items.push_back({ MenuActionId::EditDuplicateLineDown,      L"Copy Line Down",         L"Shift+Alt+Down", false, false, false, true, {}, {} });
    m_items.push_back({ MenuActionId::EditJoinLines,              L"Join Lines",             L"Ctrl+J",       false, false, false, true, {}, {} });
    m_items.push_back({ MenuActionId::EditSortLinesAsc,           L"Sort Lines Ascending",   L"",             false, false, false, true, {}, {} });
    m_items.push_back({ MenuActionId::EditSortLinesDesc,          L"Sort Lines Descending",  L"",             false, false, false, true, {}, {} });
    m_items.push_back({ MenuActionId::EditTrimTrailingWhitespace, L"Trim Trailing Whitespace", L"",           false, false, false, true, {}, {} });
}

void PopupMenu::Close() {
    m_isOpen = false;
    m_hoveredMainIdx = -1;
    m_activeSubmenuIdx = -1;
    m_hoveredSubmenuIdx = -1;
    m_activeSubmenu2Idx = -1;
    m_hoveredSubmenu2Idx = -1;
    m_mainMenuBounds = {};
    m_submenuBounds = {};
    m_submenu2Bounds = {};
}

void PopupMenu::BuildViewMenuItems(const app::AppConfig& config, bool isSidebarOpen, bool isZoomed, bool wordWrap,
                                    size_t groupCount, bool isTerminalOpen, bool isRightSidebarOpen) {
    (void)wordWrap;
    m_items.clear();

    // 1. Command Palette... (Ctrl+Shift+P)
    m_items.push_back({ MenuActionId::CommandPalette, L"Command Palette...", L"Ctrl+Shift+P", false, false, false, true, {}, {}, MenuIconKind::Search });
    // 2. Open View...
    m_items.push_back({ MenuActionId::OpenView,       L"Open View...",       L"",             false, false, false, true, {}, {}, MenuIconKind::WindowIcon });

    // --- Separator ---
    m_items.push_back({ MenuActionId::None,           L"",                   L"",             true,  false, false, false, {}, {} });

    // 3. Appearance ▸ (Cascading Submenu matching user reference Image 4)
    PopupMenuItem appearanceItem;
    appearanceItem.actionId = MenuActionId::AppearanceCascade;
    appearanceItem.label = L"Appearance";
    appearanceItem.hasSubmenu = true;

    // Appearance Submenu Items
    appearanceItem.submenuItems.push_back({ MenuActionId::FullScreen,                L"Full Screen",                  L"F11",          false, isZoomed,                     false, true, {}, {} });
    appearanceItem.submenuItems.push_back({ MenuActionId::ZenMode,                   L"Zen Mode",                     L"Ctrl+K Z",     false, config.zenMode,               false, true, {}, {} });
    appearanceItem.submenuItems.push_back({ MenuActionId::CenteredLayout,            L"Centered Layout",              L"",             false, config.centeredLayout,        false, true, {}, {} });
    // --- Submenu Separator ---
    appearanceItem.submenuItems.push_back({ MenuActionId::None,                      L"",                             L"",             true,  false,                        false, false, {}, {} });
    appearanceItem.submenuItems.push_back({ MenuActionId::ToggleMenuBar,             L"Menu Bar",                     L"",             false, config.showMenuBar,           false, true, {}, {} });
    appearanceItem.submenuItems.push_back({ MenuActionId::TogglePrimarySideBar,      L"Primary Side Bar",             L"Ctrl+B",       false, isSidebarOpen,                false, true, {}, {} });
    appearanceItem.submenuItems.push_back({ MenuActionId::ToggleSecondarySideBar,    L"Secondary Side Bar",           L"",             false, isRightSidebarOpen,           false, true, {}, {} });
    appearanceItem.submenuItems.push_back({ MenuActionId::ToggleStatusBar,          L"Status Bar",                   L"",             false, config.showStatusBar,         false, true, {}, {} });
    appearanceItem.submenuItems.push_back({ MenuActionId::TogglePanel,              L"Panel",                        L"Ctrl+J",       false, isTerminalOpen,               false, true, {}, {} });
    // --- Submenu Separator ---
    appearanceItem.submenuItems.push_back({ MenuActionId::MoveSideBarRight,          L"Move Primary Side Bar Right",  L"",             false, config.sideBarOnRight,        false, true, {}, {} });

    std::vector<PopupMenuItem> activityBarSubmenu = {
        { MenuActionId::ActivityBarPositionSide,   L"Side",   L"", false, config.showActivityBar,  false, true, {} },
        { MenuActionId::ActivityBarPositionHidden, L"Hidden", L"", false, !config.showActivityBar, false, true, {} }
    };
    appearanceItem.submenuItems.push_back({ MenuActionId::ActivityBarPosition,       L"Activity Bar Position",        L"",             false, false,                        true,  true, std::move(activityBarSubmenu) });

    bool isPanelBottom = (config.terminalDockPosition == 0);
    bool isPanelRight = (config.terminalDockPosition == 2);
    std::vector<PopupMenuItem> panelPositionSubmenu = {
        { MenuActionId::PanelPositionBottom, L"Bottom", L"", false, isPanelBottom, false, true, {} },
        { MenuActionId::PanelPositionRight,  L"Right",  L"", false, isPanelRight,  false, true, {} }
    };
    appearanceItem.submenuItems.push_back({ MenuActionId::PanelPosition,             L"Panel Position",               L"",             false, false,                        true,  true, std::move(panelPositionSubmenu) });

    std::vector<PopupMenuItem> alignPanelSubmenu = {
        { MenuActionId::AlignPanelCenter,  L"Center",  L"", false, config.panelAlignCenter,  false, true, {} },
        { MenuActionId::AlignPanelJustify, L"Justify", L"", false, !config.panelAlignCenter, false, true, {} }
    };
    appearanceItem.submenuItems.push_back({ MenuActionId::AlignPanel,                L"Align Panel",                  L"",             false, false,                        true,  true, std::move(alignPanelSubmenu) });
    // --- Submenu Separator ---
    appearanceItem.submenuItems.push_back({ MenuActionId::ToggleMinimap,             L"Minimap",                      L"",             false, config.showMinimap,           false, true, {}, {} });
    appearanceItem.submenuItems.push_back({ MenuActionId::ToggleBreadcrumbs,         L"Breadcrumbs",                  L"",             false, config.showBreadcrumbs,       false, true, {}, {} });
    appearanceItem.submenuItems.push_back({ MenuActionId::ToggleStickyScroll,        L"Sticky Scroll",                L"",             false, config.enableStickyScroll,    false, true, {}, {} });
    appearanceItem.submenuItems.push_back({ MenuActionId::ToggleMarkdownPreview,     L"Markdown Preview",             L"Ctrl+Shift+V", false, config.enableMarkdownPreview, false, true, {}, {} });
    appearanceItem.submenuItems.push_back({ MenuActionId::ToggleCodeLens,            L"CodeLens",                     L"",             false, config.enableCodeLens,         false, true, {}, {} });
    appearanceItem.submenuItems.push_back({ MenuActionId::ToggleErrorLens,           L"Inline Error Lens Badges",     L"",             false, config.showErrorLens,          false, true, {}, {} });
    appearanceItem.submenuItems.push_back({ MenuActionId::ToggleGutterBlame,         L"Gutter Git Blame Column",      L"",             false, config.showGutterBlame,        false, true, {}, {} });
    appearanceItem.submenuItems.push_back({ MenuActionId::ToggleRenderWhitespace,    L"Render Whitespace",            L"",             false, config.renderWhitespace,      false, true, {}, {} });
    appearanceItem.submenuItems.push_back({ MenuActionId::ToggleRenderControlChars, L"Render Control Characters",     L"",             false, config.renderControlChars,    false, true, {}, {} });
    // --- Submenu Separator ---
    appearanceItem.submenuItems.push_back({ MenuActionId::ZoomIn,                    L"Zoom In",                      L"Ctrl+=",       false, false,                    false, true, {}, {} });
    appearanceItem.submenuItems.push_back({ MenuActionId::ZoomOut,                   L"Zoom Out",                     L"Ctrl+-",       false, false,                    false, true, {}, {} });
    appearanceItem.submenuItems.push_back({ MenuActionId::ResetZoom,                 L"Reset Zoom",                   L"Ctrl+Num0",    false, false,                    false, true, {}, {} });

    m_items.push_back(std::move(appearanceItem));

    // 4. Editor Layout ▸ (Cascading Submenu matching user reference Image 3)
    PopupMenuItem layoutItem;
    layoutItem.actionId = MenuActionId::EditorLayoutCascade;
    layoutItem.label = L"Editor Layout";
    layoutItem.hasSubmenu = true;

    layoutItem.submenuItems.push_back({ MenuActionId::ToggleLineNumbers,       L"Line Numbers",               L"",               false, config.showLineNumbers, false, true, {}, {} });
    // --- Submenu Separator ---
    layoutItem.submenuItems.push_back({ MenuActionId::None,                    L"",                           L"",               true,  false,                  false, false, {}, {} });
    layoutItem.submenuItems.push_back({ MenuActionId::LayoutSplitUp,           L"Split Up",                   L"Ctrl+K Ctrl+\\", false, false,                  false, true, {}, {} });
    layoutItem.submenuItems.push_back({ MenuActionId::LayoutSplitDown,         L"Split Down",                 L"",               false, false,                  false, true, {}, {} });
    layoutItem.submenuItems.push_back({ MenuActionId::LayoutSplitLeft,         L"Split Left",                 L"",               false, false,                  false, true, {}, {} });
    layoutItem.submenuItems.push_back({ MenuActionId::LayoutSplitRight,        L"Split Right",                L"",               false, false,                  false, true, {}, {} });
    layoutItem.submenuItems.push_back({ MenuActionId::LayoutSplitInGroup,      L"Split in Group",             L"Ctrl+K Ctrl+Shift+\\", false, false,            false, true, {}, {} });
    layoutItem.submenuItems.push_back({ MenuActionId::LayoutMoveNewWindow,     L"Move Editor into New Window",L"",               false, false,                  false, true, {}, {} });
    layoutItem.submenuItems.push_back({ MenuActionId::LayoutCopyNewWindow,     L"Copy Editor into New Window",L"Ctrl+K O",       false, false,                  false, true, {}, {} });
    // --- Submenu Separator ---
    layoutItem.submenuItems.push_back({ MenuActionId::None,                    L"",                           L"",               true,  false,                  false, false, {}, {} });
    layoutItem.submenuItems.push_back({ MenuActionId::LayoutSingle,            L"Single",                     L"",               false, groupCount <= 1,        false, true, {}, {} });
    layoutItem.submenuItems.push_back({ MenuActionId::LayoutTwoColumns,        L"Two Columns",                L"",               false, groupCount == 2,        false, true, {}, {} });
    layoutItem.submenuItems.push_back({ MenuActionId::LayoutThreeColumns,      L"Three Columns",              L"",               false, groupCount >= 3,        false, true, {}, {} });
    layoutItem.submenuItems.push_back({ MenuActionId::LayoutTwoRows,           L"Two Rows",                   L"",               false, false,                  false, true, {}, {} });
    layoutItem.submenuItems.push_back({ MenuActionId::LayoutThreeRows,         L"Three Rows",                 L"",               false, false,                  false, true, {}, {} });
    layoutItem.submenuItems.push_back({ MenuActionId::LayoutGrid2x2,           L"Grid (2x2)",                 L"",               false, false,                  false, true, {}, {} });
    layoutItem.submenuItems.push_back({ MenuActionId::LayoutTwoRowsLeft,       L"Two Rows Left",              L"",               false, false,                  false, true, {}, {} });
    layoutItem.submenuItems.push_back({ MenuActionId::LayoutTwoRowsRight,      L"Two Rows Right",             L"",               false, false,                  false, true, {}, {} });
    layoutItem.submenuItems.push_back({ MenuActionId::LayoutTwoColumnsBottom,   L"Two Columns Bottom",         L"",               false, false,                  false, true, {}, {} });
    // --- Submenu Separator ---
    layoutItem.submenuItems.push_back({ MenuActionId::None,                    L"",                           L"",               true,  false,                  false, false, {}, {} });
    layoutItem.submenuItems.push_back({ MenuActionId::LayoutFlip,              L"Flip Layout",                L"Shift+Alt+0",    false, false,                  false, true, {}, {} });
    layoutItem.submenuItems.push_back({ MenuActionId::None,                    L"",                           L"",               true,  false,                  false, false, {}, {} });
    layoutItem.submenuItems.push_back({ MenuActionId::LayoutPresetCodeFocus,   L"Preset: Code Focus",         L"Ctrl+K 1",       false, false,                  false, true, {}, {} });
    layoutItem.submenuItems.push_back({ MenuActionId::LayoutPresetFullStack,   L"Preset: Full-Stack Split",   L"Ctrl+K 2",       false, false,                  false, true, {}, {} });
    layoutItem.submenuItems.push_back({ MenuActionId::LayoutPresetReviewDiff,  L"Preset: Review & Diff",      L"Ctrl+K 3",       false, false,                  false, true, {}, {} });
    layoutItem.submenuItems.push_back({ MenuActionId::LayoutPresetSaveCustom,  L"Save Custom Workspace Preset", L"",             false, false,                  false, true, {}, {} });
    layoutItem.submenuItems.push_back({ MenuActionId::LayoutPresetLoadCustom,  L"Restore Custom Preset",      L"Ctrl+K 4",       false, false,                  false, true, {}, {} });

    m_items.push_back(std::move(layoutItem));

    // 5. Network Graph Layout ▸ (Cascading Submenu per user prompt)
    PopupMenuItem graphLayoutItem;
    graphLayoutItem.actionId = MenuActionId::NetworkGraphLayoutCascade;
    graphLayoutItem.label = L"Network Graph Layout";
    graphLayoutItem.hasSubmenu = true;
    graphLayoutItem.submenuItems.push_back({
        MenuActionId::GraphToggleColored,
        L"Colored",
        L"",
        false,
        config.isGraphColored,
        false,
        true,
        {},
        {}
    });
    graphLayoutItem.submenuItems.push_back({ MenuActionId::None, L"", L"", true, false, false, false, {}, {} });
    graphLayoutItem.submenuItems.push_back({ MenuActionId::GraphLayoutForce,        L"Layout: Force-Directed",        L"", false, config.graphLayoutMode == 0, false, true, {}, {} });
    graphLayoutItem.submenuItems.push_back({ MenuActionId::GraphLayoutRadial,       L"Layout: Radial Hubs",           L"", false, config.graphLayoutMode == 1, false, true, {}, {} });
    graphLayoutItem.submenuItems.push_back({ MenuActionId::GraphLayoutClusters,     L"Layout: Folder Clusters",       L"", false, config.graphLayoutMode == 2, false, true, {}, {} });
    graphLayoutItem.submenuItems.push_back({ MenuActionId::GraphLayoutHierarchy,    L"Layout: Dependency Hierarchy",  L"", false, config.graphLayoutMode == 3, false, true, {}, {} });
    graphLayoutItem.submenuItems.push_back({ MenuActionId::None, L"", L"", true, false, false, false, {}, {} });
    graphLayoutItem.submenuItems.push_back({ MenuActionId::GraphToggleArrows,       L"Show Dependency Arrows",        L"", false, config.graphShowArrows,      false, true, {}, {} });
    graphLayoutItem.submenuItems.push_back({ MenuActionId::GraphToggleCycles,       L"Highlight Circular Imports",    L"", false, config.graphHighlightCycles, false, true, {}, {} });
    graphLayoutItem.submenuItems.push_back({ MenuActionId::GraphToggleHideIsolated, L"Hide Isolated Files",           L"", false, config.graphHideIsolated,    false, true, {}, {} });
    graphLayoutItem.submenuItems.push_back({ MenuActionId::None, L"", L"", true, false, false, false, {}, {} });
    graphLayoutItem.submenuItems.push_back({ MenuActionId::GraphZoomIn,             L"Zoom In",                       L"", false, false,                     false, true, {}, {} });
    graphLayoutItem.submenuItems.push_back({ MenuActionId::GraphZoomOut,            L"Zoom Out",                      L"", false, false,                     false, true, {}, {} });
    graphLayoutItem.submenuItems.push_back({ MenuActionId::GraphZoomReset,          L"Reset Zoom (100%)",             L"", false, false,                     false, true, {}, {} });
    graphLayoutItem.submenuItems.push_back({ MenuActionId::GraphResetLayout,        L"Reset & Re-layout Graph",       L"", false, false,                     false, true, {}, {} });
    graphLayoutItem.submenuItems.push_back({ MenuActionId::None, L"", L"", true, false, false, false, {}, {} });
    graphLayoutItem.submenuItems.push_back({ MenuActionId::ViewGraphNetwork,        L"Open Network Graph View",       L"", false, false,                     false, true, {}, {}, MenuIconKind::GraphNetwork });
    m_items.push_back(std::move(graphLayoutItem));

    // --- Separator ---
    m_items.push_back({ MenuActionId::None,           L"",                   L"",             true,  false, false, false, {}, {} });

    // 5. Explorer, Search, Source Control, Run, Extensions
    m_items.push_back({ MenuActionId::Explorer,       L"Explorer",           L"Ctrl+Shift+E", false, false, false, true, {}, {}, MenuIconKind::Copy });
    m_items.push_back({ MenuActionId::Search,         L"Search",             L"Ctrl+Shift+F", false, false, false, true, {}, {}, MenuIconKind::Search });
    m_items.push_back({ MenuActionId::SourceControl,  L"Source Control",     L"Ctrl+Shift+G", false, false, false, true, {}, {}, MenuIconKind::GitBranch });
    m_items.push_back({ MenuActionId::Run,            L"Run",                L"Ctrl+Shift+D", false, false, false, true, {}, {}, MenuIconKind::Debug });
    m_items.push_back({ MenuActionId::Extensions,     L"Runtimes",           L"Ctrl+Shift+X", false, false, false, true, {}, {}, MenuIconKind::ExtensionsGrid });

    // --- Separator ---
    m_items.push_back({ MenuActionId::None,           L"",                   L"",             true,  false, false, false, {}, {} });

    // 6. Problems, Output, Debug Console, Terminal
    m_items.push_back({ MenuActionId::Problems,       L"Problems",           L"Ctrl+Shift+M", false, false, false, true, {}, {}, MenuIconKind::WorkspaceAudit });
    m_items.push_back({ MenuActionId::Output,         L"Output",             L"Ctrl+Shift+U", false, false, false, true, {}, {}, MenuIconKind::LogDoc });
    m_items.push_back({ MenuActionId::DebugConsole,   L"Debug Console",      L"Ctrl+Shift+Y", false, false, false, true, {}, {}, MenuIconKind::Terminal });
    m_items.push_back({ MenuActionId::Terminal,       L"Terminal",           L"Ctrl+`",       false, false, false, true, {}, {}, MenuIconKind::Terminal });

    // --- Separator ---
    m_items.push_back({ MenuActionId::None,           L"",                   L"",             true,  false, false, false, {}, {} });

    // 7. Word Wrap (Alt+Z)
    m_items.push_back({ MenuActionId::WordWrap,       L"Word Wrap",          L"Alt+Z",        false, config.wordWrap, false, true, {}, {} });
}

void PopupMenu::BuildFileMenuItems(bool autoSave, bool hasOpenFile, bool isDirty, bool hasOpenFolder,
                                  const std::vector<std::wstring>& recentItems) {
    m_items.clear();

    // 1. New Text File (Ctrl+N)
    m_items.push_back({ MenuActionId::NewTextFile, L"New Text File", L"Ctrl+N", false, false, false, true, {}, {} });
    // 1b. New Git-Safe Scratchpad (Ctrl+Alt+N)
    m_items.push_back({ MenuActionId::FileNewScratchpad, L"New Scratchpad", L"Ctrl+Alt+N", false, false, false, true, {}, {} });
    // 2. New File... (Ctrl+Alt+Windows+N)
    m_items.push_back({ MenuActionId::NewFile, L"New File...", L"Ctrl+Alt+Windows+N", false, false, false, true, {}, {} });
    // 3. New Window (Ctrl+Shift+N)
    m_items.push_back({ MenuActionId::NewWindow, L"New Window", L"Ctrl+Shift+N", false, false, false, true, {}, {} });

    // 4. New Window with Profile ▸
    PopupMenuItem winProfile;
    winProfile.actionId = MenuActionId::NewWindowWithProfile;
    winProfile.label = L"New Window with Profile";
    winProfile.hasSubmenu = true;
    winProfile.isEnabled = true;
    winProfile.submenuItems.push_back({ MenuActionId::NewWindowDefault, L"Default", L"", false, true, false, true, {}, {} });
    winProfile.submenuItems.push_back({ MenuActionId::NewWindowEmpty, L"Empty Profile", L"", false, false, false, true, {}, {} });
    m_items.push_back(std::move(winProfile));

    // --- Separator ---
    m_items.push_back({ MenuActionId::None, L"", L"", true, false, false, false, {}, {} });

    // 5. Open File... (Ctrl+O)
    m_items.push_back({ MenuActionId::OpenFile, L"Open File...", L"Ctrl+O", false, false, false, true, {}, {}, MenuIconKind::OpenFile });
    // 6. Open Folder... (Ctrl+K Ctrl+O)
    m_items.push_back({ MenuActionId::OpenFolder, L"Open Folder...", L"Ctrl+K Ctrl+O", false, false, false, true, {}, {}, MenuIconKind::OpenFolder });
    // 7. Open Workspace from File...
    m_items.push_back({ MenuActionId::OpenWorkspaceFromFile, L"Open Workspace from File...", L"", false, false, false, true, {}, {} });

    // 8. Open Recent ▸
    PopupMenuItem openRecent;
    openRecent.actionId = MenuActionId::OpenRecent;
    openRecent.label = L"Open Recent";
    openRecent.hasSubmenu = true;
    openRecent.isEnabled = true;
    if (recentItems.empty()) {
        openRecent.submenuItems.push_back({ MenuActionId::RecentItem0, L"phide", L"", false, false, false, true, {}, {} });
    } else {
        const MenuActionId recentIds[] = {
            MenuActionId::RecentItem0,
            MenuActionId::RecentItem1,
            MenuActionId::RecentItem2,
            MenuActionId::RecentItem3,
            MenuActionId::RecentItem4,
            MenuActionId::RecentItem5
        };
        std::vector<std::wstring> uniqueRecents;
        for (const auto& r : recentItems) {
            std::wstring norm = r;
            while (!norm.empty() && (norm.back() == L'\\' || norm.back() == L'/')) norm.pop_back();
            for (auto& ch : norm) if (ch == L'/') ch = L'\\';
            if (norm.empty()) continue;
            bool dup = false;
            for (const auto& u : uniqueRecents) {
                if (_wcsicmp(u.c_str(), norm.c_str()) == 0) { dup = true; break; }
            }
            if (!dup) uniqueRecents.push_back(norm);
        }
        for (size_t r = 0; r < uniqueRecents.size() && r < 6; ++r) {
            auto pos = uniqueRecents[r].find_last_of(L"\\/");
            std::wstring disp = (pos != std::wstring::npos) ? uniqueRecents[r].substr(pos + 1) : uniqueRecents[r];
            openRecent.submenuItems.push_back({ recentIds[r], disp, L"", false, false, false, true, {}, {} });
        }
    }
    openRecent.submenuItems.push_back({ MenuActionId::None, L"", L"", true, false, false, false, {}, {} });
    openRecent.submenuItems.push_back({ MenuActionId::ReopenClosedEditor, L"Reopen Closed Editor", L"Ctrl+Shift+T", false, false, false, true, {}, {} });
    openRecent.submenuItems.push_back({ MenuActionId::None, L"", L"", true, false, false, false, {}, {} });
    openRecent.submenuItems.push_back({ MenuActionId::ClearRecent, L"Clear Recently Opened", L"", false, false, false, true, {}, {} });
    m_items.push_back(std::move(openRecent));

    // --- Separator ---
    m_items.push_back({ MenuActionId::None, L"", L"", true, false, false, false, {}, {} });

    // 9. Add Folder to Workspace...
    m_items.push_back({ MenuActionId::AddFolderToWorkspace, L"Add Folder to Workspace...", L"", false, false, false, true, {}, {} });
    // 10. Save Workspace As... (disabled if no folder open)
    m_items.push_back({ MenuActionId::SaveWorkspaceAs, L"Save Workspace As...", L"", false, false, false, hasOpenFolder, {}, {} });
    // 11. Duplicate Workspace (disabled if no folder open)
    m_items.push_back({ MenuActionId::DuplicateWorkspace, L"Duplicate Workspace", L"", false, false, false, hasOpenFolder, {}, {} });

    // --- Separator ---
    m_items.push_back({ MenuActionId::None, L"", L"", true, false, false, false, {}, {} });

    // 12. Save (Ctrl+S) - DISABLED if no file open, or if not dirty!
    m_items.push_back({ MenuActionId::Save, L"Save", L"Ctrl+S", false, false, false, hasOpenFile && isDirty, {}, {}, MenuIconKind::Save });
    // 13. Save As... (Ctrl+Shift+S) - DISABLED if no file open!
    m_items.push_back({ MenuActionId::SaveAs, L"Save As...", L"Ctrl+Shift+S", false, false, false, hasOpenFile, {}, {} });
    // 14. Save All (Ctrl+K S) - DISABLED if no file open, or if not dirty!
    m_items.push_back({ MenuActionId::SaveAll, L"Save All", L"Ctrl+K S", false, false, false, hasOpenFile && isDirty, {}, {}, MenuIconKind::Save });

    // --- Separator ---
    m_items.push_back({ MenuActionId::None, L"", L"", true, false, false, false, {}, {} });

    // 15. Share ▸
    PopupMenuItem shareItem;
    shareItem.actionId = MenuActionId::Share;
    shareItem.label = L"Share";
    shareItem.hasSubmenu = true;
    shareItem.isEnabled = true;
    shareItem.submenuItems.push_back({ MenuActionId::ExportProfile, L"Export Profile...", L"", false, false, false, true, {}, {} });
    shareItem.submenuItems.push_back({ MenuActionId::ImportProfile, L"Import Profile...", L"", false, false, false, true, {}, {} });
    m_items.push_back(std::move(shareItem));

    // --- Separator ---
    m_items.push_back({ MenuActionId::None, L"", L"", true, false, false, false, {}, {} });

    // 16. Auto Save (✓)
    m_items.push_back({ MenuActionId::ToggleAutoSave, L"Auto Save", L"", false, autoSave, false, true, {}, {} });

    // 17. Preferences ▸
    PopupMenuItem prefItem;
    prefItem.actionId = MenuActionId::Preferences;
    prefItem.label = L"Preferences";
    prefItem.hasSubmenu = true;
    prefItem.isEnabled = true;
    prefItem.icon = MenuIconKind::Settings;
    prefItem.submenuItems.push_back({ MenuActionId::Settings, L"Settings", L"Ctrl+,", false, false, false, true, {}, {}, MenuIconKind::Settings });
    prefItem.submenuItems.push_back({ MenuActionId::KeyboardShortcuts, L"Keyboard Shortcuts", L"Ctrl+K Ctrl+S", false, false, false, true, {}, {} });
    prefItem.submenuItems.push_back({ MenuActionId::UserSnippetsGui, L"Snippet Editor (GUI)", L"", false, false, false, true, {}, {} });
    prefItem.submenuItems.push_back({ MenuActionId::UserSnippets, L"User Snippets (JSON)", L"", false, false, false, true, {}, {} });
    prefItem.submenuItems.push_back({ MenuActionId::None, L"", L"", true, false, false, false, {}, {} });
    prefItem.submenuItems.push_back({ MenuActionId::ThemeSettings, L"Theme", L"Ctrl+K Ctrl+T", false, false, false, true, {}, {} });
    m_items.push_back(std::move(prefItem));

    // --- Separator ---
    m_items.push_back({ MenuActionId::None, L"", L"", true, false, false, false, {}, {} });

    // 18. Revert File - DISABLED if no file open, or if not dirty!
    m_items.push_back({ MenuActionId::RevertFile, L"Revert File", L"", false, false, false, hasOpenFile && isDirty, {}, {}, MenuIconKind::Refresh });
    // 19. Close Editor (Ctrl+F4) - DISABLED if no file open!
    m_items.push_back({ MenuActionId::CloseEditor, L"Close Editor", L"Ctrl+F4", false, false, false, hasOpenFile, {}, {} });
    // 20. Close Folder (Ctrl+K F) - DISABLED if no folder open!
    m_items.push_back({ MenuActionId::CloseFolder, L"Close Folder", L"Ctrl+K F", false, false, false, hasOpenFolder, {}, {} });
    // 21. Close Window (Alt+F4)
    m_items.push_back({ MenuActionId::CloseWindow, L"Close Window", L"Alt+F4", false, false, false, true, {}, {} });

    // --- Separator ---
    m_items.push_back({ MenuActionId::None, L"", L"", true, false, false, false, {}, {} });

    // 22. Exit
    m_items.push_back({ MenuActionId::Exit, L"Exit", L"", false, false, false, true, {}, {} });
}

void PopupMenu::BuildContextMenuItems(bool isFolder, const std::wstring& targetPath,
                                      const std::wstring& rootFolder, bool canPaste,
                                      bool canUndo, bool canRedo, size_t multiSelectCount) {
    m_items.clear();

    const bool isMulti = multiSelectCount > 1;
    const std::wstring multiSuffix = isMulti ? (L" (" + std::to_wstring(multiSelectCount) + L" items)") : L"";
    bool hasTarget = !targetPath.empty() || isMulti;
    if (!isMulti && hasTarget && !rootFolder.empty()) {
        std::error_code ec;
        if (std::filesystem::equivalent(targetPath, rootFolder, ec) || _wcsicmp(targetPath.c_str(), rootFolder.c_str()) == 0) {
            hasTarget = false;
        }
    }

    auto appendCommonTail = [&](bool includePaste) {
        m_items.push_back({ MenuActionId::None,                 L"",                                     L"",                    true,  false, false, false, {}, {} });
        m_items.push_back({ MenuActionId::CtxCut,               L"Cut" + multiSuffix,                    L"Ctrl+X",              false, false, false, hasTarget, {}, {} });
        m_items.push_back({ MenuActionId::CtxCopy,              L"Copy" + multiSuffix,                   L"Ctrl+C",              false, false, false, hasTarget, {}, {} });
        if (includePaste) {
            m_items.push_back({ MenuActionId::CtxPaste,         L"Paste",                                L"Ctrl+V",              false, false, false, canPaste, {}, {} });
        }
        m_items.push_back({ MenuActionId::None,                 L"",                                     L"",                    true,  false, false, false, {}, {} });
        m_items.push_back({ MenuActionId::CtxCopyPath,          isMulti ? L"Copy Paths" : L"Copy Path",  L"Shift+Alt+C",         false, false, false, hasTarget, {}, {} });
        m_items.push_back({ MenuActionId::CtxCopyRelativePath,  isMulti ? L"Copy Relative Paths" : L"Copy Relative Path", L"Ctrl+K Ctrl+Shift+C", false, false, false, hasTarget, {}, {} });
        m_items.push_back({ MenuActionId::None,                 L"",                                     L"",                    true,  false, false, false, {}, {} });
        m_items.push_back({ MenuActionId::CtxRename,            L"Rename...",                            L"F2",                  false, false, false, hasTarget && !isMulti, {}, {} });
        m_items.push_back({ MenuActionId::CtxDelete,            L"Delete" + multiSuffix,                 L"Delete",              false, false, false, hasTarget, {}, {} });
        m_items.push_back({ MenuActionId::None,                 L"",                                     L"",                    true,  false, false, false, {}, {} });
        m_items.push_back({ MenuActionId::CtxGitStage,          L"Stage Changes (Git)" + multiSuffix,    L"",                    false, false, false, hasTarget, {}, {} });
        m_items.push_back({ MenuActionId::CtxGitUnstage,        L"Unstage Changes (Git)" + multiSuffix,  L"",                    false, false, false, hasTarget, {}, {} });
        m_items.push_back({ MenuActionId::None,                 L"",                                     L"",                    true,  false, false, false, {}, {} });
        if (!isFolder && hasTarget && !isMulti) {
            m_items.push_back({ MenuActionId::CtxTogglePinTop,  L"Pin / Unpin in Favorites Strip",       L"",                    false, false, false, true, {}, {} });
        }
        m_items.push_back({ MenuActionId::CtxToggleFileNesting, L"Toggle Smart File Nesting",            L"",                    false, false, false, true, {}, {} });
    };

    // 0. Undo and Redo actions (Image 1: Explorer Undo/Redo)
    m_items.push_back({ MenuActionId::CtxUndo, L"Undo", L"Ctrl+Z", false, false, false, canUndo, {}, {} });
    m_items.push_back({ MenuActionId::CtxRedo, L"Redo", L"Ctrl+Y", false, false, false, canRedo, {}, {} });

    // --- Separator ---
    m_items.push_back({ MenuActionId::None, L"", L"", true, false, false, false, {}, {} });

    if (isFolder) {
        // --- Folder Context Menu (Matching Image 5) ---
        m_items.push_back({ MenuActionId::CtxNewFile,           L"New File...",                  L"",                       false, false, false, true, {}, {} });
        m_items.push_back({ MenuActionId::CtxNewFolder,         L"New Folder...",                L"",                       false, false, false, true, {}, {} });
        m_items.push_back({ MenuActionId::CtxRevealInExplorer,  L"Reveal in File Explorer",      L"Shift+Alt+R",            false, false, false, true, {}, {} });
        m_items.push_back({ MenuActionId::CtxOpenInTerminal,    L"Open in Integrated Terminal",  L"",                       false, false, false, true, {}, {} });
        m_items.push_back({ MenuActionId::None,                 L"",                             L"",                       true,  false, false, false, {}, {} });
        m_items.push_back({ MenuActionId::CtxFindInFolder,      L"Find in Folder...",            L"Shift+Alt+F",            false, false, false, true, {}, {} });
        appendCommonTail(true);
    } else {
        // --- File Context Menu (Matching Image 4) ---
        m_items.push_back({ MenuActionId::CtxOpenToSide,        isMulti ? L"Open All Selected" : L"Open to the Side", L"",  false, false, false, true, {}, {} });
        m_items.push_back({ MenuActionId::CtxOpenWith,          L"Open With...",                 L"",                       false, false, false, !isMulti, {}, {} });
        m_items.push_back({ MenuActionId::CtxRevealInExplorer,  L"Reveal in File Explorer",      L"Shift+Alt+R",            false, false, false, true, {}, {} });
        m_items.push_back({ MenuActionId::CtxOpenInTerminal,    L"Open in Integrated Terminal",  L"",                       false, false, false, true, {}, {} });
        m_items.push_back({ MenuActionId::None,                 L"",                             L"",                       true,  false, false, false, {}, {} });
        m_items.push_back({ MenuActionId::CtxCompareWithSelected, L"Compare with Selected",      L"",                       false, false, false, !isMulti, {}, {} });
        m_items.push_back({ MenuActionId::CtxSelectForCompare,    L"Select for Compare",         L"",                       false, false, false, !isMulti, {}, {} });
        appendCommonTail(false);
    }
}

void PopupMenu::LayoutMenu(std::vector<PopupMenuItem>& items, float startX, float startY, float width,
                          const app::AppConfig& config, D2D1_RECT_F& outBounds,
                          float clientW, float clientH) {
    const float padY   = config.ScaleF(4.0f);
    const float itemH  = config.ScaleF(25.0f);
    const float sepH   = config.ScaleF(7.0f);

    float totalH = padY * 2.0f;
    for (const auto& item : items) {
        totalH += item.isSeparator ? sepH : itemH;
    }

    float finalX = startX;
    float finalY = startY;

    // Prevent overflowing beyond the right or bottom of the window! (Image 4 fix)
    if (clientW > 0.0f && finalX + width > clientW - config.ScaleF(8.0f)) {
        finalX = (std::max)(config.ScaleF(8.0f), clientW - width - config.ScaleF(8.0f));
    }
    if (clientH > 0.0f && finalY + totalH > clientH - config.ScaleF(8.0f)) {
        if (startY - totalH >= config.ScaleF(8.0f)) {
            finalY = startY - totalH; // Flip upwards above the click point
        } else {
            finalY = (std::max)(config.ScaleF(8.0f), clientH - totalH - config.ScaleF(8.0f)); // Clamp to screen
        }
    }

    float curY = finalY + padY;

    for (auto& item : items) {
        if (item.isSeparator) {
            item.bounds = D2D1::RectF(finalX, curY, finalX + width, curY + sepH);
            curY += sepH;
        } else {
            item.bounds = D2D1::RectF(finalX, curY, finalX + width, curY + itemH);
            curY += itemH;
        }
    }

    outBounds = D2D1::RectF(finalX, finalY, finalX + width, curY + padY);
}

void PopupMenu::LayoutCascadingPanel(std::vector<PopupMenuItem>& subItems, const D2D1_RECT_F& parentBounds,
                                     const D2D1_RECT_F& parentItemBounds, float minW,
                                     const app::AppConfig& config, D2D1_RECT_F& outBounds,
                                     float clientW, float clientH) {
    const float subW = CalculateOptimalMenuWidth(subItems, config, config.ScaleF(minW));
    float subX = parentBounds.right - config.ScaleF(2.0f);
    float subY = parentItemBounds.top - config.ScaleF(4.0f);

    const float padY  = config.ScaleF(4.0f);
    const float itemH = config.ScaleF(23.5f);
    const float sepH  = config.ScaleF(7.0f);
    float totalH = padY * 2.0f;
    for (const auto& sub : subItems) {
        totalH += sub.isSeparator ? sepH : itemH;
    }

    const float topMargin = config.ScaleF(static_cast<float>(config.headerHeight)) + 2.0f;
    const float bottomMargin = config.ScaleF(10.0f);

    if (subY + totalH > clientH - bottomMargin) {
        subY = (std::max)(topMargin, clientH - totalH - bottomMargin);
    }
    if (subX + subW > clientW - config.ScaleF(8.0f)) {
        subX = (std::max)(config.ScaleF(8.0f), parentBounds.left - subW + config.ScaleF(2.0f));
    }

    LayoutMenu(subItems, subX, subY, subW, config, outBounds);
}

void PopupMenu::LayoutSubmenu(int parentItemIdx, const app::AppConfig& config, float clientW, float clientH) {
    m_activeSubmenu2Idx = -1;
    m_hoveredSubmenu2Idx = -1;
    m_submenu2Bounds = {};

    if (parentItemIdx < 0 || parentItemIdx >= static_cast<int>(m_items.size())) {
        m_activeSubmenuIdx = -1;
        m_submenuBounds = {};
        return;
    }

    auto& parent = m_items[parentItemIdx];
    if (!parent.hasSubmenu || parent.submenuItems.empty()) {
        m_activeSubmenuIdx = -1;
        m_submenuBounds = {};
        return;
    }

    m_activeSubmenuIdx = parentItemIdx;
    LayoutCascadingPanel(parent.submenuItems, m_mainMenuBounds, parent.bounds, 265.0f, config, m_submenuBounds, clientW, clientH);
}

void PopupMenu::LayoutSubmenu2(int subItemIdx, const app::AppConfig& config, float clientW, float clientH) {
    if (m_activeSubmenuIdx < 0 || m_activeSubmenuIdx >= static_cast<int>(m_items.size())) {
        m_activeSubmenu2Idx = -1;
        m_submenu2Bounds = {};
        return;
    }
    auto& parent = m_items[m_activeSubmenuIdx];
    if (subItemIdx < 0 || subItemIdx >= static_cast<int>(parent.submenuItems.size())) {
        m_activeSubmenu2Idx = -1;
        m_submenu2Bounds = {};
        return;
    }
    auto& subParent = parent.submenuItems[subItemIdx];
    if (!subParent.hasSubmenu || subParent.submenuItems.empty()) {
        m_activeSubmenu2Idx = -1;
        m_submenu2Bounds = {};
        return;
    }

    m_activeSubmenu2Idx = subItemIdx;
    LayoutCascadingPanel(subParent.submenuItems, m_submenuBounds, subParent.bounds, 160.0f, config, m_submenu2Bounds, clientW, clientH);
}

void PopupMenu::Render(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config) {
    if (!m_isOpen || !pRT) return;

    // 1. Render Main Menu
    RenderMenuPanel(pRT, theme, config, m_items, m_mainMenuBounds, m_hoveredMainIdx, m_activeSubmenuIdx);

    // 2. Render Cascading Submenu (e.g. Appearance) if active
    if (m_activeSubmenuIdx >= 0 && m_activeSubmenuIdx < static_cast<int>(m_items.size())) {
        const auto& parent = m_items[m_activeSubmenuIdx];
        if (parent.hasSubmenu && !parent.submenuItems.empty()) {
            RenderMenuPanel(pRT, theme, config, parent.submenuItems, m_submenuBounds, m_hoveredSubmenuIdx, m_activeSubmenu2Idx);

            // 3. Render Level-2 Cascading Submenu (e.g. Panel Position / Activity Bar Position) if active
            if (m_activeSubmenu2Idx >= 0 && m_activeSubmenu2Idx < static_cast<int>(parent.submenuItems.size())) {
                const auto& subParent = parent.submenuItems[m_activeSubmenu2Idx];
                if (subParent.hasSubmenu && !subParent.submenuItems.empty()) {
                    RenderMenuPanel(pRT, theme, config, subParent.submenuItems, m_submenu2Bounds, m_hoveredSubmenu2Idx, -1);
                }
            }
        }
    }
}

void PopupMenu::RenderMenuPanel(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config,
                               const std::vector<PopupMenuItem>& items, const D2D1_RECT_F& menuBounds,
                               int hoveredIdx, int activeSubmenuParentIdx) {
    if (!m_icons.GetStrokeStyle() && pRT) {
        Microsoft::WRL::ComPtr<ID2D1Factory> pFactory;
        pRT->GetFactory(&pFactory);
        if (pFactory) {
            m_icons.Initialize(pFactory.Get());
        }
    }

    // Dropdown Panel Shadow for depth and clear separation from underlying windows (Image 9)
    D2D1_ROUNDED_RECT rrcShadow = D2D1::RoundedRect(
        D2D1::RectF(menuBounds.left - 2.0f, menuBounds.top + 2.0f, menuBounds.right + 2.0f, menuBounds.bottom + 6.0f),
        7.0f, 7.0f
    );
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> shadowBrush;
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.60f), &shadowBrush);
    if (shadowBrush) pRT->FillRoundedRectangle(rrcShadow, shadowBrush.Get());

    // Dropdown Panel Background with Rounded Corners (5px) - fully opaque, never transparent
    D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(menuBounds, 5.0f, 5.0f);
    pRT->FillRoundedRectangle(rrc, theme.brushMenuBg.Get());

    // 1px Subtle Menu Border (#454545)
    pRT->DrawRoundedRectangle(rrc, theme.brushMenuBorder.Get(), 1.0f);

    for (size_t i = 0; i < items.size(); ++i) {
        const auto& item = items[i];

        if (item.isSeparator) {
            float sepY = (item.bounds.top + item.bounds.bottom) / 2.0f;
            pRT->DrawLine(
                D2D1::Point2F(item.bounds.left + config.ScaleF(10.0f), sepY),
                D2D1::Point2F(item.bounds.right - config.ScaleF(10.0f), sepY),
                theme.brushMenuSeparator.Get(),
                1.0f
            );
            continue;
        }

        bool isHovered = (static_cast<int>(i) == hoveredIdx || static_cast<int>(i) == activeSubmenuParentIdx);

        if (isHovered && item.isEnabled) {
            // Hover background pill with 3.5px rounded corners matching VS Code
            D2D1_RECT_F rcHover = D2D1::RectF(
                item.bounds.left + config.ScaleF(4.0f),
                item.bounds.top,
                item.bounds.right - config.ScaleF(4.0f),
                item.bounds.bottom
            );
            D2D1_ROUNDED_RECT rrcHover = D2D1::RoundedRect(rcHover, 3.5f, 3.5f);
            pRT->FillRoundedRectangle(rrcHover, theme.brushMenuHover.Get());
        }

        ID2D1Brush* textBrush = !item.isEnabled ? theme.brushTextMuted.Get() : (isHovered ? theme.brushTextWhite.Get() : theme.brushMenuText.Get());
        ID2D1Brush* shortcutBrush = !item.isEnabled ? theme.brushTextMuted.Get() : (isHovered ? theme.brushTextWhite.Get() : theme.brushMenuShortcut.Get());
        ID2D1Brush* glyphBrush = !item.isEnabled ? theme.brushTextMuted.Get() : (isHovered ? theme.brushTextWhite.Get() : theme.brushMenuText.Get());

        // 1. Menu Item Vector Icon (or Checkmark ✓ when no icon is assigned)
        if (item.icon != MenuIconKind::None && glyphBrush) {
            const float icoSize = config.ScaleF(16.0f);
            const float icoLeft = item.bounds.left + config.ScaleF(7.0f);
            const float icoTop = (item.bounds.top + item.bounds.bottom - icoSize) * 0.5f;
            const D2D1_RECT_F rcIco = D2D1::RectF(icoLeft, icoTop, icoLeft + icoSize, icoTop + icoSize);
            const float sw = config.ScaleF(1.3f);
            ID2D1Brush* iconDrawBrush = (item.isChecked && item.isEnabled && theme.brushBrandAccent &&
                                         item.icon != MenuIconKind::ActiveFileIcon)
                ? theme.brushBrandAccent.Get()
                : glyphBrush;
            switch (item.icon) {
                case MenuIconKind::Monitor:         m_icons.DrawMonitor(pRT, rcIco, iconDrawBrush, sw); break;
                case MenuIconKind::TestExplorer:    m_icons.DrawTestFlask(pRT, rcIco, iconDrawBrush, sw); break;
                case MenuIconKind::TaskRunner:      m_icons.DrawTaskRunner(pRT, rcIco, iconDrawBrush, sw); break;
                case MenuIconKind::SqlConsole:      m_icons.DrawSqlConsole(pRT, rcIco, iconDrawBrush, sw); break;
                case MenuIconKind::DatabaseErd:     m_icons.DrawDatabaseErd(pRT, rcIco, iconDrawBrush, sw); break;
                case MenuIconKind::WorkspaceAudit:  m_icons.DrawAuditShield(pRT, rcIco, iconDrawBrush, sw); break;
                case MenuIconKind::EnvSyncKeys:     m_icons.DrawKeySync(pRT, rcIco, iconDrawBrush, sw); break;
                case MenuIconKind::ActivityHeatmap: m_icons.DrawHeatmap(pRT, rcIco, iconDrawBrush, sw); break;
                case MenuIconKind::ApiTester:       m_icons.DrawApi(pRT, rcIco, iconDrawBrush, sw); break;
                case MenuIconKind::GraphNetwork:    m_icons.DrawFileNetwork(pRT, rcIco, iconDrawBrush, sw); break;
                case MenuIconKind::FindReferences:  m_icons.DrawFindReferences(pRT, rcIco, iconDrawBrush, sw); break;
                case MenuIconKind::CallHierarchy:   m_icons.DrawCallHierarchy(pRT, rcIco, iconDrawBrush, sw); break;
                case MenuIconKind::DocumentOutline: m_icons.DrawDocumentOutline(pRT, rcIco, iconDrawBrush, sw); break;
                case MenuIconKind::TraceCallPath:   m_icons.DrawTraceCallPath(pRT, rcIco, iconDrawBrush, sw); break;
                case MenuIconKind::CodeMetrics:     m_icons.DrawCodeMetrics(pRT, rcIco, iconDrawBrush, sw); break;
                case MenuIconKind::OpenFolder:      m_icons.DrawFolder(pRT, rcIco, iconDrawBrush, false, sw); break;
                case MenuIconKind::OpenFile:        m_icons.DrawFile(pRT, D2D1::RectF(icoLeft - config.ScaleF(5.5f), icoTop - config.ScaleF(5.5f), icoLeft + icoSize + config.ScaleF(5.5f), icoTop + icoSize + config.ScaleF(5.5f)), iconDrawBrush, sw); break;
                case MenuIconKind::Save:            m_icons.DrawSave(pRT, rcIco, iconDrawBrush, sw); break;
                case MenuIconKind::Settings:        m_icons.DrawSettings(pRT, D2D1::RectF(icoLeft - config.ScaleF(3.5f), icoTop - config.ScaleF(3.5f), icoLeft + icoSize + config.ScaleF(3.5f), icoTop + icoSize + config.ScaleF(3.5f)), iconDrawBrush, sw); break;
                case MenuIconKind::Refresh:         m_icons.DrawRefreshCw(pRT, rcIco, iconDrawBrush, sw); break;
                case MenuIconKind::Undo:            m_icons.DrawReturnBack(pRT, rcIco, iconDrawBrush, sw); break;
                case MenuIconKind::Redo:            m_icons.DrawRestart(pRT, rcIco, iconDrawBrush, sw); break;
                case MenuIconKind::Cut:             m_icons.DrawScissors(pRT, rcIco, iconDrawBrush, sw); break;
                case MenuIconKind::Copy:            m_icons.DrawFiles(pRT, rcIco, iconDrawBrush, sw); break;
                case MenuIconKind::Paste:           m_icons.DrawPaste(pRT, rcIco, iconDrawBrush, sw); break;
                case MenuIconKind::Search:          m_icons.DrawSearch(pRT, D2D1::RectF(icoLeft - config.ScaleF(3.5f), icoTop - config.ScaleF(3.5f), icoLeft + icoSize + config.ScaleF(3.5f), icoTop + icoSize + config.ScaleF(3.5f)), iconDrawBrush, sw); break;
                case MenuIconKind::Terminal:        m_icons.DrawTerminal(pRT, rcIco, iconDrawBrush, sw); break;
                case MenuIconKind::Run:             m_icons.DrawRun(pRT, rcIco, iconDrawBrush, sw); break;
                case MenuIconKind::Debug:           m_icons.DrawBug(pRT, rcIco, iconDrawBrush, sw); break;
                case MenuIconKind::Help:            m_icons.DrawHelp(pRT, rcIco, iconDrawBrush, sw); break;
                case MenuIconKind::Server:          m_icons.DrawServer(pRT, rcIco, iconDrawBrush, sw); break;
                case MenuIconKind::GitBranch:       m_icons.DrawGitBranch(pRT, D2D1::RectF(icoLeft - config.ScaleF(3.5f), icoTop - config.ScaleF(3.5f), icoLeft + icoSize + config.ScaleF(3.5f), icoTop + icoSize + config.ScaleF(3.5f)), iconDrawBrush, sw); break;
                case MenuIconKind::ExtensionsGrid:  m_icons.DrawExtensionsGrid(pRT, rcIco, iconDrawBrush, sw); break;
                case MenuIconKind::SplitEditor:     m_icons.DrawSplitEditor(pRT, rcIco, iconDrawBrush, sw); break;
                case MenuIconKind::WindowIcon:      m_icons.DrawWindow(pRT, D2D1::RectF(icoLeft - config.ScaleF(3.5f), icoTop - config.ScaleF(3.5f), icoLeft + icoSize + config.ScaleF(3.5f), icoTop + icoSize + config.ScaleF(3.5f)), iconDrawBrush, sw); break;
                case MenuIconKind::Book:            m_icons.DrawBook(pRT, rcIco, iconDrawBrush, sw); break;
                case MenuIconKind::LogDoc:          m_icons.DrawLogIcon(pRT, rcIco, iconDrawBrush, sw); break;
                case MenuIconKind::Eye:             m_icons.DrawEye(pRT, rcIco, iconDrawBrush, sw); break;
                case MenuIconKind::Code:            m_icons.DrawCode(pRT, rcIco, iconDrawBrush, sw); break;
                case MenuIconKind::AuditShield:     m_icons.DrawAuditShield(pRT, rcIco, iconDrawBrush, sw); break;
                case MenuIconKind::ActiveFileIcon: {
                    const bool isRecentRunItem = (item.actionId >= MenuActionId::RunTargetRecent0 &&
                                                  item.actionId <= MenuActionId::RunTargetRecent2);
                    const std::wstring& iconFile = isRecentRunItem ? item.label : m_runTargetFileName;
                    if (!iconFile.empty()) {
                        auto endsWithNoCase = [](const std::wstring& s, const wchar_t* suf) {
                            size_t sl = s.size(), fl = wcslen(suf);
                            return sl >= fl && _wcsicmp(s.c_str() + sl - fl, suf) == 0;
                        };
                        ID2D1Bitmap* pPyBmp = (endsWithNoCase(iconFile, L".py") || endsWithNoCase(iconFile, L".pyw") || endsWithNoCase(iconFile, L".pyi"))
                            ? theme.GetAssetBitmap(pRT, L"python.png")
                            : nullptr;
                        if (pPyBmp) {
                            const float pyInset = config.ScaleF(1.8f);
                            D2D1_RECT_F rcPyIco = D2D1::RectF(
                                rcIco.left + pyInset, rcIco.top + pyInset,
                                rcIco.right - pyInset, rcIco.bottom - pyInset);
                            pRT->DrawBitmap(pPyBmp, rcPyIco, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                        } else {
                            auto setiInfo = theme.GetSetiIcon(iconFile, false, false);
                            if (auto* pIcoFont = theme.GetIconFont(setiInfo); pIcoFont && setiInfo.pBrush) {
                                pRT->DrawText(&setiInfo.glyph, 1, pIcoFont, rcIco, setiInfo.pBrush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
                            } else {
                                m_icons.DrawFileIcon(pRT, theme, rcIco, LucideIcons::GetIconTypeForPath(iconFile, false, false));
                            }
                        }
                    } else {
                        m_icons.DrawFile(pRT, D2D1::RectF(icoLeft - config.ScaleF(5.5f), icoTop - config.ScaleF(5.5f), icoLeft + icoSize + config.ScaleF(5.5f), icoTop + icoSize + config.ScaleF(5.5f)), iconDrawBrush, sw);
                    }
                    break;
                }
                default: break;
            }
            if (item.isChecked && !item.hasSubmenu && item.shortcut.empty() && iconDrawBrush) {
                const float cy = (item.bounds.top + item.bounds.bottom) * 0.5f;
                const float rx = item.bounds.right - config.ScaleF(14.0f);
                pRT->DrawLine(D2D1::Point2F(rx - config.ScaleF(3.5f), cy),
                              D2D1::Point2F(rx - config.ScaleF(1.0f), cy + config.ScaleF(2.8f)),
                              iconDrawBrush, config.ScaleF(1.5f));
                pRT->DrawLine(D2D1::Point2F(rx - config.ScaleF(1.0f), cy + config.ScaleF(2.8f)),
                              D2D1::Point2F(rx + config.ScaleF(4.0f), cy - config.ScaleF(3.0f)),
                              iconDrawBrush, config.ScaleF(1.5f));
            }
        } else if (item.isChecked) {
            DrawCheckmark(pRT, item.bounds, glyphBrush);
        }

        // 2. Strictly separate columns for Label and Shortcut to guarantee ZERO text layering/overlap
        float shortcutRightPad = item.hasSubmenu ? config.ScaleF(24.0f) : config.ScaleF(14.0f);
        float shortcutW = 0.0f;
        if (!item.shortcut.empty()) {
            shortcutW = static_cast<float>(item.shortcut.length()) * config.ScaleF(7.4f) + config.ScaleF(8.0f);
        }

        float labelRight = item.bounds.right - shortcutRightPad;
        if (shortcutW > 0.0f) {
            labelRight -= (shortcutW + config.ScaleF(18.0f));
        }
        D2D1_RECT_F rcLabel = D2D1::RectF(
            item.bounds.left + config.ScaleF(28.0f),
            item.bounds.top,
            labelRight,
            item.bounds.bottom
        );
        pRT->DrawText(
            item.label.c_str(),
            static_cast<UINT32>(item.label.length()),
            theme.fontMenuItem.Get(),
            rcLabel,
            textBrush
        );

        // 3. Right-Aligned Keyboard Shortcut (bounded within its own dedicated column to the right)
        if (!item.shortcut.empty()) {
            D2D1_RECT_F rcShortcut = D2D1::RectF(
                item.bounds.right - shortcutW - shortcutRightPad,
                item.bounds.top,
                item.bounds.right - shortcutRightPad,
                item.bounds.bottom
            );
            pRT->DrawText(
                item.shortcut.c_str(),
                static_cast<UINT32>(item.shortcut.length()),
                theme.fontMenuShortcut.Get(),
                rcShortcut,
                shortcutBrush
            );
        }

        // 4. Submenu Right Chevron (▸)
        if (item.hasSubmenu) {
            DrawSubmenuChevron(pRT, item.bounds, glyphBrush);
        }
    }
}

void PopupMenu::DrawCheckmark(ID2D1RenderTarget* pRT, const D2D1_RECT_F& itemBounds, ID2D1Brush* pBrush) {
    const float cx = itemBounds.left + 14.0f;
    const float cy = (itemBounds.top + itemBounds.bottom) / 2.0f;

    // Vector 2-segment checkmark
    pRT->DrawLine(
        D2D1::Point2F(cx - 4.0f, cy),
        D2D1::Point2F(cx - 1.0f, cy + 3.0f),
        pBrush,
        1.4f
    );
    pRT->DrawLine(
        D2D1::Point2F(cx - 1.0f, cy + 3.0f),
        D2D1::Point2F(cx + 4.5f, cy - 3.5f),
        pBrush,
        1.4f
    );
}

void PopupMenu::DrawSubmenuChevron(ID2D1RenderTarget* pRT, const D2D1_RECT_F& itemBounds, ID2D1Brush* pBrush) {
    const float cx = itemBounds.right - 14.0f;
    const float cy = (itemBounds.top + itemBounds.bottom) / 2.0f;

    // Crisp angled chevron (>)
    pRT->DrawLine(
        D2D1::Point2F(cx - 2.5f, cy - 3.5f),
        D2D1::Point2F(cx + 1.5f, cy),
        pBrush,
        1.3f
    );
    pRT->DrawLine(
        D2D1::Point2F(cx + 1.5f, cy),
        D2D1::Point2F(cx - 2.5f, cy + 3.5f),
        pBrush,
        1.3f
    );
}

bool PopupMenu::HandleMouseMove(POINT clientPt, const app::AppConfig& config, float clientW, float clientH) {
    if (!m_isOpen) return false;

    bool stateChanged = false;

    // 0. Check if hovering inside active Level-2 Cascading Submenu
    if (m_activeSubmenuIdx >= 0 && m_activeSubmenu2Idx >= 0 && PtInRectF(clientPt, m_submenu2Bounds)) {
        const auto& parent = m_items[m_activeSubmenuIdx];
        if (m_activeSubmenu2Idx < static_cast<int>(parent.submenuItems.size())) {
            const auto& subParent = parent.submenuItems[m_activeSubmenu2Idx];
            int newHover2 = -1;
            for (size_t i = 0; i < subParent.submenuItems.size(); ++i) {
                if (!subParent.submenuItems[i].isSeparator && subParent.submenuItems[i].isEnabled &&
                    PtInRectF(clientPt, subParent.submenuItems[i].bounds)) {
                    newHover2 = static_cast<int>(i);
                    break;
                }
            }
            if (m_hoveredSubmenu2Idx != newHover2) {
                m_hoveredSubmenu2Idx = newHover2;
                stateChanged = true;
            }
        }
        return stateChanged;
    }

    // 1. Check if hovering inside active Level-1 Cascading Submenu
    if (m_activeSubmenuIdx >= 0 && PtInRectF(clientPt, m_submenuBounds)) {
        const auto& parent = m_items[m_activeSubmenuIdx];
        int newHover = -1;
        for (size_t i = 0; i < parent.submenuItems.size(); ++i) {
            if (!parent.submenuItems[i].isSeparator &&
                (parent.submenuItems[i].isEnabled || parent.submenuItems[i].hasSubmenu) &&
                PtInRectF(clientPt, parent.submenuItems[i].bounds)) {
                newHover = static_cast<int>(i);
                break;
            }
        }
        if (m_hoveredSubmenuIdx != newHover) {
            m_hoveredSubmenuIdx = newHover;
            stateChanged = true;
        }
        if (newHover >= 0 && parent.submenuItems[newHover].hasSubmenu) {
            if (m_activeSubmenu2Idx != newHover) {
                LayoutSubmenu2(newHover, config, clientW, clientH);
                m_hoveredSubmenu2Idx = -1;
                stateChanged = true;
            }
        } else if (newHover >= 0 && !parent.submenuItems[newHover].hasSubmenu) {
            if (m_activeSubmenu2Idx != -1) {
                m_activeSubmenu2Idx = -1;
                m_hoveredSubmenu2Idx = -1;
                m_submenu2Bounds = {};
                stateChanged = true;
            }
        }
        return stateChanged;
    }

    // 2. Check if hovering inside Main Menu
    if (PtInRectF(clientPt, m_mainMenuBounds)) {
        int newMainHover = -1;
        for (size_t i = 0; i < m_items.size(); ++i) {
            if (!m_items[i].isSeparator && PtInRectF(clientPt, m_items[i].bounds)) {
                if (m_items[i].isEnabled || m_items[i].hasSubmenu) {
                    newMainHover = static_cast<int>(i);
                }
                break;
            }
        }

        if (m_hoveredMainIdx != newMainHover) {
            m_hoveredMainIdx = newMainHover;
            stateChanged = true;
        }

        // If hovering over an item with a submenu (e.g. Appearance), cascade it open
        if (newMainHover >= 0 && m_items[newMainHover].hasSubmenu) {
            if (m_activeSubmenuIdx != newMainHover) {
                LayoutSubmenu(newMainHover, config, clientW, clientH);
                m_hoveredSubmenuIdx = -1;
                stateChanged = true;
            }
        } else if (newMainHover >= 0 && !m_items[newMainHover].hasSubmenu) {
            // Hovering another main item closes the submenu
            if (m_activeSubmenuIdx != -1) {
                m_activeSubmenuIdx = -1;
                m_hoveredSubmenuIdx = -1;
                m_submenuBounds = {};
                m_activeSubmenu2Idx = -1;
                m_hoveredSubmenu2Idx = -1;
                m_submenu2Bounds = {};
                stateChanged = true;
            }
        }

        return stateChanged;
    }

    // 3. Outside all menus: reset hover highlights
    if (m_hoveredMainIdx != -1 || m_hoveredSubmenuIdx != -1 || m_hoveredSubmenu2Idx != -1) {
        m_hoveredMainIdx = -1;
        m_hoveredSubmenuIdx = -1;
        m_hoveredSubmenu2Idx = -1;
        stateChanged = true;
    }

    return stateChanged;
}

MenuActionId PopupMenu::HandleLButtonDown(POINT clientPt) {
    if (!m_isOpen) return MenuActionId::None;

    // 0. Click inside Level-2 Cascading Submenu
    if (m_activeSubmenuIdx >= 0 && m_activeSubmenu2Idx >= 0 && PtInRectF(clientPt, m_submenu2Bounds)) {
        const auto& parent = m_items[m_activeSubmenuIdx];
        if (m_activeSubmenu2Idx < static_cast<int>(parent.submenuItems.size())) {
            const auto& subParent = parent.submenuItems[m_activeSubmenu2Idx];
            for (const auto& item : subParent.submenuItems) {
                if (!item.isSeparator && PtInRectF(clientPt, item.bounds)) {
                    if (!item.isEnabled) return MenuActionId::None;
                    return item.actionId;
                }
            }
        }
        return MenuActionId::None;
    }

    // 1. Click inside Level-1 Cascading Submenu
    if (m_activeSubmenuIdx >= 0 && PtInRectF(clientPt, m_submenuBounds)) {
        const auto& parent = m_items[m_activeSubmenuIdx];
        for (const auto& item : parent.submenuItems) {
            if (!item.isSeparator && PtInRectF(clientPt, item.bounds)) {
                if (item.hasSubmenu) return MenuActionId::None;
                if (!item.isEnabled) return MenuActionId::None;
                return item.actionId;
            }
        }
        return MenuActionId::None;
    }

    // 2. Click inside Main Menu
    if (PtInRectF(clientPt, m_mainMenuBounds)) {
        for (const auto& item : m_items) {
            if (!item.isSeparator && PtInRectF(clientPt, item.bounds)) {
                if (item.hasSubmenu) {
                    // Clicking parent with submenu keeps/toggles submenu
                    return MenuActionId::None;
                }
                if (!item.isEnabled) return MenuActionId::None;
                return item.actionId;
            }
        }
        return MenuActionId::None;
    }

    return MenuActionId::None;
}

bool PopupMenu::HitTestMenuArea(POINT clientPt) const {
    if (!m_isOpen) return false;
    if (PtInRectF(clientPt, m_mainMenuBounds)) return true;
    if (m_activeSubmenuIdx >= 0 && PtInRectF(clientPt, m_submenuBounds)) return true;
    if (m_activeSubmenuIdx >= 0 && m_activeSubmenu2Idx >= 0 && PtInRectF(clientPt, m_submenu2Bounds)) return true;
    return false;
}

void PopupMenu::OpenTabContextMenu(float x, float y, const app::AppConfig& config,
                                    bool isPinned, bool hasFilePath,
                                    bool canCloseOthers, bool canCloseRight,
                                    bool canCloseSaved, bool canToggleStructured,
                                    float clientW, float clientH,
                                    bool isFloatingWindow) {
    m_isOpen = true;
    m_hoveredMainIdx = -1;
    m_activeSubmenuIdx = -1;
    m_hoveredSubmenuIdx = -1;

    m_items.clear();
    m_items.push_back({ MenuActionId::TabClose,            L"Close",                     L"Ctrl+W", false, false, false, true, {}, {} });
    m_items.push_back({ MenuActionId::TabCloseOthers,      L"Close Others",              L"",       false, false, false, canCloseOthers, {}, {} });
    m_items.push_back({ MenuActionId::TabCloseToRight,     L"Close to the Right",        L"",       false, false, false, canCloseRight, {}, {} });
    m_items.push_back({ MenuActionId::TabCloseSaved,       L"Close Saved",               L"",       false, false, false, canCloseSaved, {}, {} });
    m_items.push_back({ MenuActionId::None,                L"",                          L"",       true,  false, false, false, {}, {} });
    m_items.push_back({ MenuActionId::TabTogglePin,        isPinned ? L"Unpin Tab" : L"Pin Tab", L"", false, isPinned, false, true, {}, {} });
    PopupMenuItem tabColorItem;
    tabColorItem.actionId = MenuActionId::TabAccentCascade;
    tabColorItem.label = L"Tab Color Accent";
    tabColorItem.hasSubmenu = true;
    tabColorItem.submenuItems.push_back({ MenuActionId::TabAccentNone,    L"None (Default)", L"", false, false, false, true, {}, {} });
    tabColorItem.submenuItems.push_back({ MenuActionId::TabAccentBlue,    L"Blue",           L"", false, false, false, true, {}, {} });
    tabColorItem.submenuItems.push_back({ MenuActionId::TabAccentEmerald, L"Emerald Green",  L"", false, false, false, true, {}, {} });
    tabColorItem.submenuItems.push_back({ MenuActionId::TabAccentAmber,   L"Amber Gold",     L"", false, false, false, true, {}, {} });
    tabColorItem.submenuItems.push_back({ MenuActionId::TabAccentPurple,  L"Purple",         L"", false, false, false, true, {}, {} });
    m_items.push_back(std::move(tabColorItem));
    if (canToggleStructured) {
        m_items.push_back({ MenuActionId::ViewToggleStructured, L"Toggle Structured / Hex Viewer", L"", false, false, false, true, {}, {} });
    }
    m_items.push_back({ MenuActionId::None,                L"",                          L"",       true,  false, false, false, {}, {} });
    m_items.push_back({ MenuActionId::TabSplitRight,       L"Split Right",               L"Ctrl+\\", false, false, false, true, {}, {} });
    if (isFloatingWindow) {
        m_items.push_back({ MenuActionId::TabDockToMainWindow, L"Attach / Dock to Main Window", L"", false, false, false, true, {}, {} });
    } else {
        m_items.push_back({ MenuActionId::TabUndockFloating,   L"Undock Tab to Floating Window", L"", false, false, false, true, {}, {} });
    }
    m_items.push_back({ MenuActionId::TabMoveNewWindow,    L"Move into New Window",      L"",       false, false, false, true, {}, {} });
    m_items.push_back({ MenuActionId::TabCopyNewWindow,    L"Copy into New Window",      L"",       false, false, false, true, {}, {} });
    m_items.push_back({ MenuActionId::None,                L"",                          L"",       true,  false, false, false, {}, {} });
    m_items.push_back({ MenuActionId::TabCopyPath,         L"Copy Path",                 L"Shift+Alt+C", false, false, false, hasFilePath, {}, {} });
    m_items.push_back({ MenuActionId::TabRevealInExplorer, L"Reveal in File Explorer",   L"Shift+Alt+R", false, false, false, hasFilePath, {}, {} });

    const float menuW = CalculateOptimalMenuWidth(m_items, config, config.ScaleF(245.0f));
    LayoutMenu(m_items, x, y, menuW, config, m_mainMenuBounds, clientW, clientH);
}

void PopupMenu::OpenTabMoreMenu(float x, float y, const app::AppConfig& config,
                                bool isMarkdown, int markdownViewMode,
                                bool hasDoc, bool isPinned,
                                float clientW, float clientH) {
    m_isOpen = true;
    m_hoveredMainIdx = -1;
    m_activeSubmenuIdx = -1;
    m_hoveredSubmenuIdx = -1;

    m_items.clear();
    if (isMarkdown) {
        m_items.push_back({ MenuActionId::TabMarkdownSplit,   L"Split",        L"", false, markdownViewMode == 1, false, true, {}, {}, MenuIconKind::SplitEditor });
        m_items.push_back({ MenuActionId::TabMarkdownPreview, L"Preview Mode", L"", false, markdownViewMode == 2, false, true, {}, {}, MenuIconKind::Eye });
        m_items.push_back({ MenuActionId::TabMarkdownCode,    L"Code Mode",    L"", false, markdownViewMode == 0, false, true, {}, {}, MenuIconKind::Code });
        m_items.push_back({ MenuActionId::None,               L"",             L"", true,  false,                 false, false, {}, {} });
    }
    m_items.push_back({ MenuActionId::TabSplitRight,       L"Split Editor Right", L"Ctrl+\\", false, false,    false, hasDoc, {}, {}, MenuIconKind::SplitEditor });
    m_items.push_back({ MenuActionId::TabTogglePin,        isPinned ? L"Unpin Tab" : L"Pin Tab", L"", false, isPinned, false, hasDoc, {}, {} });
    m_items.push_back({ MenuActionId::TabClose,            L"Close Tab",          L"Ctrl+W",  false, false,    false, hasDoc, {}, {} });
    m_items.push_back({ MenuActionId::TabCloseOthers,      L"Close Others",       L"",        false, false,    false, hasDoc, {}, {} });

    const float menuW = CalculateOptimalMenuWidth(m_items, config, config.ScaleF(210.0f));
    const float adjustedX = (std::max)(config.ScaleF(6.0f), x - menuW);
    LayoutMenu(m_items, adjustedX, y, menuW, config, m_mainMenuBounds, clientW, clientH);
}

} // namespace phide::ui
