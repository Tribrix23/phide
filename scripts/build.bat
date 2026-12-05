@echo off
setlocal enabledelayedexpansion

echo ======================================================================
echo  Building phide - Web Development IDE (Direct2D Native Desktop)
echo ======================================================================

:: 1. Locate Visual Studio x64 Environment
set "VCVARS_BAT=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"

if not exist "!VCVARS_BAT!" (
    set "VCVARS_BAT=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
)

if not exist "!VCVARS_BAT!" (
    set "VCVARS_BAT=C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat"
)

if not exist "!VCVARS_BAT!" (
    set "VCVARS_BAT=C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat"
)

if not exist "!VCVARS_BAT!" (
    echo [ERROR] Visual Studio x64 Build Tools not found!
    echo Please install Visual Studio 2022 Build Tools with C++ workload.
    exit /b 1
)

echo [INFO] Initializing MSVC x64 Developer Environment...
call "!VCVARS_BAT!" >nul 2>&1
if %errorlevel% neq 0 (
    echo [ERROR] Failed to initialize MSVC x64 environment.
    exit /b %errorlevel%
)

:: 2. Ensure Output Directory and Assets Exist
if not exist "bin" mkdir "bin"
if not exist "bin\assets\fonts" mkdir "bin\assets\fonts"
if exist "assets" (
    xcopy /y /e /i "assets" "bin\assets" >nul 2>&1
)

:: 3. Collect Source Files
set "SOURCES=src\main.cpp src\app\Logger.cpp src\app\Window.cpp src\app\WindowPolishFeatures.cpp src\app\WindowPolishWave2.cpp src\plugin\PluginManager.cpp src\ui\Theme.cpp src\ui\LucideIcons.cpp src\ui\TitleHeader.cpp src\ui\PopupMenu.cpp src\ui\ActivityRail.cpp src\ui\DrawerPanel.cpp src\ui\ConfirmDiscardModal.cpp src\ui\DatabaseSettingsModal.cpp src\ui\EditorCanvas.cpp src\ui\EditorOverlays.cpp src\ui\KeyboardShortcutsView.cpp src\ui\InteractiveGuideView.cpp src\ui\WelcomeView.cpp src\ui\PackageManagerView.cpp src\ui\NotebookView.cpp src\ui\GraphView.cpp src\ui\ActivityHeatmapView.cpp src\ui\SettingsView.cpp src\ui\ApiTesterView.cpp src\ui\ThemePickerModal.cpp src\ui\ColorPickerModal.cpp src\ui\StructuredViewers.cpp src\ui\AssetViewer.cpp src\ui\ErdView.cpp src\ui\AuditView.cpp src\ui\QuickOpenModal.cpp src\ui\RemoteWindowModal.cpp src\ui\TerminalPanel.cpp src\ui\ExtensionsPanel.cpp src\ui\NotificationsPanel.cpp src\ui\SplashScreen.cpp src\editor\Buffer.cpp src\editor\FormatEngine.cpp src\editor\SnippetManager.cpp src\editor\SyntaxValidator.cpp src\editor\IntelliSenseEngine.cpp src\editor\PythonEnvironment.cpp src\editor\SemanticCommitEngine.cpp src\editor\PhpIntelliSenseData.cpp src\editor\PythonIntelliSenseData.cpp src\editor\ReactIntelliSenseData.cpp src\editor\WebIntelliSenseData.cpp src\editor\EmmetEngine.cpp src\editor\PredictionEngine.cpp src\editor\AdaptiveCodeEngine.cpp src\editor\WorkspaceNavigation.cpp src\editor\LanguageIntelligence.cpp src\editor\WorkspaceAuditEngine.cpp src\editor\HostSqlAnalyzer.cpp src\editor\IdePolishEngines.cpp src\editor\IdePolishWave2Engines.cpp src\workspace\WorkspaceManager.cpp src\workspace\IgnoreEngine.cpp src\lsp\LspClient.cpp src\server\LiveServer.cpp src\git\GitWorkflowEngine.cpp src\dev\DevWorkflowEngines.cpp src\dev\DapClient.cpp src\db\SqlEngine.cpp src\db\ErdAndMigrationEngine.cpp src\workspace\WorkspaceConfigEngine.cpp"

:: 4. Compile Resources and C++20 Sources with MSVC
if exist "assets\phide.rc" (
    rc /nologo /fo "bin\phide.res" "assets\phide.rc"
)
echo [INFO] Compiling C++20 sources with MSVC cl.exe...
cl /nologo /MP /EHsc /std:c++20 /O2 /W3 /bigobj /utf-8 /Zi /FS /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /I include /I third_party\webview2\build\native\include !SOURCES! /Fe:bin\phide.exe /Fo:bin\ /link /DEBUG /MAP:bin\phide.map /SUBSYSTEM:WINDOWS bin\phide.res third_party\webview2\build\native\x64\WebView2LoaderStatic.lib user32.lib gdi32.lib dwmapi.lib d2d1.lib dwrite.lib ole32.lib shell32.lib comdlg32.lib advapi32.lib windowscodecs.lib ws2_32.lib winhttp.lib urlmon.lib iphlpapi.lib psapi.lib

if %errorlevel% equ 0 (
    echo ======================================================================
    echo [SUCCESS] Build succeeded: bin\phide.exe
    echo ======================================================================
) else (
    echo ======================================================================
    echo [ERROR] Build failed! Check compiler diagnostics above.
    echo ======================================================================
    exit /b %errorlevel%
)
