/**
 * @file PopupMenu.hpp
 * @brief Dark IDE popup dropdown menu system with support for cascading submenus (Appearance).
 * 
 * Provides vector-crisp Direct2D rendering matching modern IDE specifications:
 * - Charcoal background (#1F1F1F) with subtle 1px border (#454545)
 * - Rounded corners and smooth hover highlighting (#0078D4 VS Code blue)
 * - Vector-rendered checkmarks (✓) and submenu chevrons (▸)
 * - Cascading Appearance submenu with side bar, fullscreen, and UI element toggles
 */

#pragma once

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <string>
#include <vector>
#include "phide/app/AppConfig.hpp"
#include "phide/ui/LucideIcons.hpp"
#include "phide/ui/Theme.hpp"

namespace phide::ui {

/**
 * @enum MenuActionId
 * @brief Identifies actionable commands triggered from popup dropdown menus.
 */
enum class MenuActionId {
    None = 0,

    // File Menu Actions
    NewTextFile,
    NewFile,
    NewWindow,
    NewWindowWithProfile,
    OpenFile,
    OpenFolder,
    OpenWorkspaceFromFile,
    OpenRecent,
    AddFolderToWorkspace,
    SaveWorkspaceAs,
    DuplicateWorkspace,
    Save,
    SaveAs,
    SaveAll,
    Share,
    ToggleAutoSave,
    Preferences,
    RevertFile,
    CloseEditor,
    CloseFolder,
    CloseWindow,
    Exit,

    // Submenu Actions for File Menu
    NewWindowDefault,
    NewWindowEmpty,
    RecentItem0,
    RecentItem1,
    RecentItem2,
    RecentItem3,
    RecentItem4,
    RecentItem5,
    ReopenClosedEditor,
    ClearRecent,
    ExportProfile,
    ImportProfile,
    Settings,
    KeyboardShortcuts,
    UserSnippets,
    UserSnippetsGui,
    ThemeSettings,

    // Main View Menu Actions
    CommandPalette,
    OpenView,
    AppearanceCascade,
    EditorLayoutCascade,
    NetworkGraphLayoutCascade,
    Explorer,
    Search,
    SourceControl,
    Run,
    Extensions,
    Problems,
    Output,
    DebugConsole,
    Terminal,
    WordWrap,

    // Appearance Submenu Actions
    FullScreen,
    ZenMode,
    CenteredLayout,
    ToggleMenuBar,
    TogglePrimarySideBar,
    ToggleSecondarySideBar,
    ToggleStatusBar,
    TogglePanel,
    MoveSideBarRight,
    ActivityBarPosition,
    ActivityBarPositionSide,
    ActivityBarPositionHidden,
    SecondaryActivityBarPosition,
    PanelPosition,
    PanelPositionBottom,
    PanelPositionRight,
    AlignPanel,
    AlignPanelCenter,
    AlignPanelJustify,
    ToggleMinimap,
    ToggleBreadcrumbs,
    ToggleStickyScroll,
    ToggleMarkdownPreview,
    ToggleCodeLens,
    ToggleErrorLens,
    ToggleGutterBlame,
    ToggleRenderWhitespace,
    ToggleRenderControlChars,
    ZoomIn,
    ZoomOut,
    ResetZoom,

    // Editor Layout Submenu Actions (Image 3)
    ToggleLineNumbers,
    LayoutSplitUp,
    LayoutSplitDown,
    LayoutSplitLeft,
    LayoutSplitRight,
    LayoutSplitInGroup,
    LayoutMoveNewWindow,
    LayoutCopyNewWindow,
    LayoutSingle,
    LayoutTwoColumns,
    LayoutThreeColumns,
    LayoutTwoRows,
    LayoutThreeRows,
    LayoutGrid2x2,
    LayoutTwoRowsLeft,
    LayoutTwoRowsRight,
    LayoutTwoColumnsBottom,
    LayoutFlip,

    // Network Graph Layout Submenu Actions
    GraphToggleColored,
    GraphLayoutForce,
    GraphLayoutRadial,
    GraphLayoutClusters,
    GraphLayoutHierarchy,
    GraphToggleArrows,
    GraphToggleHideIsolated,
    GraphToggleCycles,
    GraphResetLayout,

    // Explorer Context Menu Actions (Images 4 & 5)
    CtxUndo,
    CtxRedo,
    CtxOpenToSide,
    CtxOpenWith,
    CtxRevealInExplorer,
    CtxOpenInTerminal,
    CtxCompareWithSelected,
    CtxSelectForCompare,
    CtxCut,
    CtxCopy,
    CtxPaste,
    CtxCopyPath,
    CtxCopyRelativePath,
    CtxRename,
    CtxDelete,
    CtxGitStage,
    CtxGitUnstage,
    CtxTogglePinTop,
    CtxToggleFileNesting,
    CtxNewFile,
    CtxNewFolder,
    CtxFindInFolder,

    // Editor Context Menu Actions (Image 4)
    EditorChangeAllOccurrences,
    EditorRefactor,
    EditorCut,
    EditorCopy,
    EditorPaste,
    EditorCommandPalette,

    // Edit Menu Actions (Image 5)
    EditUndo,
    EditRedo,
    EditCut,
    EditCopy,
    EditPaste,
    EditFind,
    EditReplace,
    EditFindInFiles,
    EditReplaceInFiles,
    EditToggleLineComment,
    EditToggleBlockComment,
    EditEmmetExpand,

    // Debug & Run Menu Actions
    DebugStart,
    DebugRunWithoutDebug,
    DebugPause,
    DebugStop,
    DebugRestart,
    DebugStepOver,
    DebugStepInto,
    DebugStepOut,
    DebugContinue,
    DebugToggleBreakpoint,
    DebugStartLiveServer,
    DebugStopLiveServer,
    DebugRestartLiveServer,

    // Code Menu Actions (Image 4)
    CodeFormatDocument,
    CodeFormatSelection,
    CodeOrganizeImports,
    CodeGoToDefinition,
    CodePeekDefinition,
    CodeRenameSymbol,
    CodeRefactor,
    CodeToggleLineComment,
    CodeToggleBlockComment,
    CodeEmmetExpand,

    // Tools Menu Actions (Image 4)
    ToolsBuildProject,
    ToolsRunTests,
    ToolsFormatDocument,
    ToolsEmmetExpand,
    ToolsColorThemePicker,
    ToolsKeyboardShortcuts,
    ToolsCommandPalette,
    ToolsToggleTerminal,
    ToolsToggleGitGraph,
    ToolsLiveServerManager,
    ToolsCleanMemoryCache,

    // Window Menu Actions (Image 4)
    WindowNewWindow,
    WindowCloseWindow,
    WindowToggleFullScreen,
    WindowZoomIn,
    WindowZoomOut,
    WindowResetZoom,
    WindowToggleSideBar,
    WindowToggleTerminal,
    WindowNextTab,
    WindowPrevTab,
    WindowSplitEditor,
    WindowCloseEditor,

    // Help Menu Actions
    HelpShowAllCommands,
    HelpWelcome,
    HelpInteractiveGuide,
    HelpDocumentation,
    HelpKeyboardShortcuts,
    HelpShowLogs,
    HelpShowSystemLog,
    HelpShowErrorLog,
    HelpShowCrashLog,
    HelpShowEditorLog,
    HelpShowLspLog,
    HelpShowServerLog,
    HelpShowPluginsLog,
    HelpOpenLogsFolder,
    HelpContactEmail,
    HelpFacebook,
    HelpWhatsApp,
    HelpDiscord,
    HelpAbout,

    // More Actions Menu Actions (Activity Rail 3-Dot Dropdown)
    ViewMonitor,
    ViewTestExplorer,
    ViewTaskRunner,
    ViewSqlConsole,
    ViewDatabaseErd,
    ViewWorkspaceAudit,
    EnvSyncKeysToExample,
    ViewHeatmap,
    MoreTraceCode,
    MoreDependencyGraph,
    MoreCallHierarchy,
    MoreCodeHierarchy,
    MoreCodeMetrics,
    MoreRunDebug,

    // Multi-cursor, Line Manipulation, Folding, Navigation & Status-Bar Switcher Actions
    EditorSelectAllOccurrences,
    EditMoveLineUp,
    EditMoveLineDown,
    EditDuplicateLineUp,
    EditDuplicateLineDown,
    EditJoinLines,
    EditSortLinesAsc,
    EditSortLinesDesc,
    EditTrimTrailingWhitespace,
    CodeFoldAll,
    CodeUnfoldAll,
    CodeFoldLevel1,
    CodeFoldLevel2,
    CodeFoldLevel3,
    CodeJumpToBracket,
    StatusEolCRLF,
    StatusEolLF,
    StatusSaveUtf8,
    StatusSaveUtf8Bom,
    StatusSaveUtf16Le,
    StatusSaveUtf16Be,
    StatusSaveWin1252,
    StatusReopenUtf8,
    StatusReopenUtf16Le,
    StatusReopenWin1252,
    StatusIndentSpaces,
    StatusIndentTabs,
    StatusTabSize2,
    StatusTabSize4,
    StatusTabSize8,

    // Section 2: Navigation, Symbol Lookup, Editor Groups & Bookmarks (#10, #14-#18)
    CodeTypeDefinition,
    CodeImplementation,
    CodeFindReferences,
    CodeGoToSymbol,
    NavBack,
    NavForward,
    ToggleBookmark,
    NextBookmark,
    PrevBookmark,
    ClearBookmarks,
    WindowNextGroup,
    WindowPrevGroup,
    EditEmmetWrap,
    EditEmmetBalanceOutward,
    EditEmmetBalanceInward,
    EditCaseTransform,
    EditCaseUpper,
    EditCaseLower,
    EditCaseTitle,
    EditCaseCamel,
    EditCaseSnake,
    EditCaseKebab,
    CodeTypeHierarchy,
    TabClose,
    TabCloseOthers,
    TabCloseToRight,
    TabCloseSaved,
    TabTogglePin,
    TabSplitRight,
    TabAccentCascade,
    TabAccentNone,
    TabAccentBlue,
    TabAccentEmerald,
    TabAccentAmber,
    TabAccentPurple,
    TabMoveNewWindow,
    TabCopyNewWindow,
    TabUndockFloating,
    TabDockToMainWindow,
    TabCopyPath,
    TabRevealInExplorer,
    ViewHexBinary,
    ViewToggleStructured,
    EditorClipboardHistory,
    EditorSelectionHistory,
    FileNewScratchpad,
    LayoutPresetCodeFocus,
    LayoutPresetFullStack,
    LayoutPresetReviewDiff,
    LayoutPresetSaveCustom,
    LayoutPresetLoadCustom,

    // Moved from Activity Rail into More Actions
    ViewApiTester,
    ViewGraphNetwork,

    // Run Target Selector Actions
    RunTargetActiveFile,
    RunTargetDevServer,
    RunTargetTaskRunner,
    RunTargetEditConfigs,
    RunTargetConfig0,
    RunTargetConfig1,
    RunTargetConfig2,
    RunTargetConfig3,
    RunTargetConfig4,
    RunTargetConfig5,
    RunTargetConfig6,
    RunTargetConfig7,
    RunTargetRecent0,
    RunTargetRecent1,
    RunTargetRecent2,

    // Editor Tab Bar More Actions (Markdown view modes)
    TabMarkdownSplit,
    TabMarkdownPreview,
    TabMarkdownCode,

    // Extra Network Graph Layout entries
    GraphZoomIn,
    GraphZoomOut,
    GraphZoomReset,

    // Header Settings Gear Dropdown
    SettingsChangeRestriction,
    SettingsOpenSettings
};

enum class MenuIconKind {
    None = 0,
    Monitor,
    TestExplorer,
    TaskRunner,
    SqlConsole,
    DatabaseErd,
    WorkspaceAudit,
    EnvSyncKeys,
    ActivityHeatmap,
    ApiTester,
    GraphNetwork,
    FindReferences,
    CallHierarchy,
    DocumentOutline,
    TraceCallPath,
    CodeMetrics,
    OpenFolder,
    OpenFile,
    Save,
    Settings,
    Refresh,
    Undo,
    Redo,
    Cut,
    Copy,
    Paste,
    Search,
    Terminal,
    Run,
    Debug,
    Help,
    Server,
    ActiveFileIcon,
    GitBranch,
    ExtensionsGrid,
    SplitEditor,
    WindowIcon,
    Book,
    LogDoc,
    Eye,
    Code,
    AuditShield
};

/**
 * @struct PopupMenuItem
 * @brief Representation of an individual menu item, separator, or submenu parent.
 */
struct PopupMenuItem {
    MenuActionId actionId = MenuActionId::None;
    std::wstring label;
    std::wstring shortcut;
    bool isSeparator = false;
    bool isChecked = false;
    bool hasSubmenu = false;
    bool isEnabled = true;
    std::vector<PopupMenuItem> submenuItems;

    // Runtime computed bounding box in client coordinates
    D2D1_RECT_F bounds{};
    MenuIconKind icon = MenuIconKind::None;
};

/**
 * @class PopupMenu
 * @brief Manages layout, hit-testing, cascading submenus, and Direct2D rendering for dropdown menus.
 */
class PopupMenu {
public:
    PopupMenu();
    ~PopupMenu() = default;

    [[nodiscard]] float CalculateOptimalMenuWidth(const std::vector<PopupMenuItem>& items, const app::AppConfig& config, float minW = 0.0f) const;

    /**
     * @brief Opens the View dropdown menu at the specified anchor point.
     * @param x Left coordinate of the anchor.
     * @param y Top coordinate of the anchor (e.g. bottom of the header button).
     * @param config Application metrics and DPI scale.
     * @param isSidebarOpen Whether the primary sidebar drawer is currently open.
     * @param isZoomed Whether the window is currently maximized.
     * @param wordWrap Whether editor word wrap is currently active.
     */
    void OpenViewMenu(float x, float y, const app::AppConfig& config,
                      bool isSidebarOpen, bool isZoomed, bool wordWrap = false, size_t groupCount = 1,
                      bool isTerminalOpen = false, bool isRightSidebarOpen = false);

    /**
     * @brief Opens the File dropdown menu at the specified anchor point.
     * @param x Left coordinate of the anchor.
     * @param y Top coordinate of the anchor.
     * @param config Application metrics.
     * @param autoSave Whether auto save is currently toggled on.
     * @param hasOpenFile Whether an editor file is currently open.
     * @param isDirty Whether the active file has unsaved changes.
     * @param hasOpenFolder Whether a folder/project is currently loaded.
     * @param recentItems Optional list of recently opened files or folders.
     */
    void OpenFileMenu(float x, float y, const app::AppConfig& config, bool autoSave,
                      bool hasOpenFile, bool isDirty, bool hasOpenFolder,
                      const std::vector<std::wstring>& recentItems = {});

    /**
     * @brief Opens the Edit dropdown menu at the specified anchor point (Image 5).
     * @param x Left coordinate of the anchor.
     * @param y Top coordinate of the anchor.
     * @param config Application metrics.
     * @param canUndo Whether undo is available.
     * @param canRedo Whether redo is available.
     * @param hasSelection Whether text is selected.
     */
    void OpenEditMenu(float x, float y, const app::AppConfig& config,
                      bool canUndo = true, bool canRedo = true, bool hasSelection = true);

    /**
     * @brief Opens the Run & Debug dropdown menu at the specified anchor point.
     * @param x Left coordinate of the anchor.
     * @param y Top coordinate of the anchor.
     * @param config Application metrics.
     * @param isLiveServerRunning Whether the HTTP Live Server is running.
     * @param isDebugActive Whether an interactive debugger session is running.
     * @param canRun Whether the active document can be executed.
     */
    void OpenDebugMenu(float x, float y, const app::AppConfig& config,
                       bool isLiveServerRunning, bool isDebugActive, bool canRun);

    /**
     * @brief Opens the Code dropdown menu for the < > icon (matching Image 4).
     * @param x Left coordinate of the anchor.
     * @param y Top coordinate of the anchor.
     * @param config Application metrics.
     * @param hasDoc Whether an active editor document exists.
     * @param hasSelection Whether text is currently selected in the editor.
     */
    void OpenCodeMenu(float x, float y, const app::AppConfig& config,
                      bool hasDoc, bool hasSelection);

    /**
     * @brief Opens the Tools dropdown menu for the wrench icon (matching Image 4).
     * @param x Left coordinate of the anchor.
     * @param y Top coordinate of the anchor.
     * @param config Application metrics.
     * @param hasDoc Whether an active editor document exists.
     * @param isTerminalOpen Whether the integrated terminal panel is open.
     * @param isLiveServerRunning Whether the Live Server is active.
     */
    void OpenToolsMenu(float x, float y, const app::AppConfig& config,
                       bool hasDoc, bool isTerminalOpen, bool isLiveServerRunning);

    /**
     * @brief Opens the Window dropdown menu for the window icon (Image 4).
     */
    void OpenWindowMenu(float x, float y, const app::AppConfig& config,
                        bool isFullscreen, bool isSidebarOpen, bool isTerminalOpen, bool hasDoc);

    /**
     * @brief Opens the Help dropdown menu for the help icon with contact and community links.
     */
    void OpenHelpMenu(float x, float y, const app::AppConfig& config);

    /**
     * @brief Opens the More Actions dropdown menu on the side of the 3-dot Activity Rail button.
     * @param x Left coordinate of the anchor (right edge of the activity rail).
     * @param y Top coordinate of the anchor (top of the 3-dot button).
     * @param config Application metrics.
     */
    void OpenMoreActionsMenu(float x, float y, const app::AppConfig& config, float clientW = 0.0f, float clientH = 0.0f);

    void OpenHeaderSettingsMenu(float x, float y, const app::AppConfig& config,
                                bool canSplit, float clientW = 0.0f, float clientH = 0.0f);

    void OpenRunTargetMenu(float x, float y, const app::AppConfig& config,
                           int selectedIdx, const std::wstring& activeFileName,
                           const std::vector<std::wstring>& recentFiles,
                           const std::vector<std::wstring>& configNames,
                           float clientW = 0.0f, float clientH = 0.0f);

    /**
     * @brief Opens the Encoding & Line Ending switcher popup above the status bar.
     */
    void OpenEncodingMenu(float x, float y, const app::AppConfig& config,
                          int currentEncoding, bool isCRLF, bool hasDoc,
                          float clientW = 0.0f, float clientH = 0.0f);

    /**
     * @brief Opens the Indentation (Spaces / Tabs & Tab Size) popup above the status bar.
     */
    void OpenIndentationMenu(float x, float y, const app::AppConfig& config,
                             bool insertSpaces, int tabSize,
                             float clientW = 0.0f, float clientH = 0.0f);

    /**
     * @brief Opens the custom explorer context menu for a file or folder (matching Images 4 & 5).
     * @param x Left coordinate of the anchor.
     * @param y Top coordinate of the anchor.
     * @param isFolder True if target is a folder, false if a file.
     * @param targetPath Absolute filesystem path of the right-clicked item.
     * @param rootFolder Root workspace path for relative path calculation.
     * @param config Application metrics.
     * @param canPaste True if clipboard contains a path that can be pasted.
     */
    void OpenContextMenu(float x, float y, bool isFolder, const std::wstring& targetPath,
                         const std::wstring& rootFolder, const app::AppConfig& config,
                         bool canPaste = false, bool canUndo = false, bool canRedo = false,
                         float clientW = 0.0f, float clientH = 0.0f, size_t multiSelectCount = 1);

    /**
     * @brief Opens the custom editor context menu (Image 4).
     * @param x Left coordinate of the anchor.
     * @param y Top coordinate of the anchor.
     * @param config Application metrics.
     * @param hasSelection Whether text is currently selected in active editor.
     * @param canPaste Whether Windows clipboard has text to paste.
     */
    void OpenEditorContextMenu(float x, float y, const app::AppConfig& config,
                               bool hasSelection = false, bool canPaste = true,
                               float clientW = 0.0f, float clientH = 0.0f);
    void OpenTabContextMenu(float x, float y, const app::AppConfig& config,
                            bool isPinned, bool hasFilePath,
                            bool canCloseOthers, bool canCloseRight,
                            bool canCloseSaved, bool canToggleStructured,
                            float clientW = 0.0f, float clientH = 0.0f,
                            bool isFloatingWindow = false);
    void OpenTabMoreMenu(float x, float y, const app::AppConfig& config,
                         bool isMarkdown, int markdownViewMode,
                         bool hasDoc, bool isPinned,
                         float clientW = 0.0f, float clientH = 0.0f);

    /**
     * @brief Closes the popup menu and any open submenus.
     */
    void Close();

    /**
     * @brief Returns true if a menu is currently open.
     */
    [[nodiscard]] bool IsOpen() const noexcept { return m_isOpen; }

    /**
     * @brief Renders the open dropdown menu and any active cascading submenus.
     */
    void Render(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config);

    /**
     * @brief Dispatches mouse movement to update hover states and cascading submenu triggers.
     * @param clientPt Mouse point in client coordinates.
     * @param config Application metrics.
     * @param clientW Client window width.
     * @param clientH Client window height.
     * @return True if visual state changed and window should be repainted.
     */
    bool HandleMouseMove(POINT clientPt, const app::AppConfig& config, float clientW, float clientH);

    /**
     * @brief Dispatches mouse click to select an item or trigger submenu action.
     * @param clientPt Mouse point in client coordinates.
     * @return MenuActionId of clicked item, or MenuActionId::None.
     */
    MenuActionId HandleLButtonDown(POINT clientPt);

    /**
     * @brief Tests if the given point is inside the main menu or active submenu bounding rects.
     */
    [[nodiscard]] bool HitTestMenuArea(POINT clientPt) const;

    /**
     * @brief Accesses currently displayed menu items (used for inspection and unit testing).
     */
    [[nodiscard]] const std::vector<PopupMenuItem>& GetItems() const noexcept { return m_items; }

private:
    void BuildViewMenuItems(const app::AppConfig& config, bool isSidebarOpen, bool isZoomed, bool wordWrap,
                            size_t groupCount = 1, bool isTerminalOpen = false, bool isRightSidebarOpen = false);
    void BuildEditMenuItems(bool canUndo, bool canRedo, bool hasSelection);
    void BuildFileMenuItems(bool autoSave, bool hasOpenFile, bool isDirty, bool hasOpenFolder,
                            const std::vector<std::wstring>& recentItems = {});
    void BuildContextMenuItems(bool isFolder, const std::wstring& targetPath,
                               const std::wstring& rootFolder, bool canPaste,
                               bool canUndo = false, bool canRedo = false, size_t multiSelectCount = 1);
    void LayoutMenu(std::vector<PopupMenuItem>& items, float startX, float startY, float width,
                    const app::AppConfig& config, D2D1_RECT_F& outBounds,
                    float clientW = 0.0f, float clientH = 0.0f);
    void LayoutCascadingPanel(std::vector<PopupMenuItem>& subItems, const D2D1_RECT_F& parentBounds,
                              const D2D1_RECT_F& parentItemBounds, float minW,
                              const app::AppConfig& config, D2D1_RECT_F& outBounds,
                              float clientW, float clientH);
    void LayoutSubmenu(int parentItemIdx, const app::AppConfig& config, float clientW, float clientH);
    void LayoutSubmenu2(int subItemIdx, const app::AppConfig& config, float clientW, float clientH);

    void RenderMenuPanel(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config,
                         const std::vector<PopupMenuItem>& items, const D2D1_RECT_F& menuBounds,
                         int hoveredIdx, int activeSubmenuParentIdx);

    void DrawCheckmark(ID2D1RenderTarget* pRT, const D2D1_RECT_F& itemBounds, ID2D1Brush* pBrush);
    void DrawSubmenuChevron(ID2D1RenderTarget* pRT, const D2D1_RECT_F& itemBounds, ID2D1Brush* pBrush);

    bool m_isOpen = false;
    D2D1_RECT_F m_mainMenuBounds{};
    D2D1_RECT_F m_submenuBounds{};
    D2D1_RECT_F m_submenu2Bounds{};

    std::vector<PopupMenuItem> m_items;
    int m_hoveredMainIdx = -1;
    int m_activeSubmenuIdx = -1;
    int m_hoveredSubmenuIdx = -1;
    int m_activeSubmenu2Idx = -1;
    int m_hoveredSubmenu2Idx = -1;
    std::wstring m_runTargetFileName;
    LucideIcons m_icons;
};

} // namespace phide::ui
