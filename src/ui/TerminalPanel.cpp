#include "phide/ui/TerminalPanel.hpp"
#include "phide/ui/GitLogManager.hpp"
#include "phide/app/WorkspaceTrustGuard.hpp"
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <cstring>
#include <unordered_set>

namespace phide::ui {

static std::wstring StripExtendedPathPrefix(const std::wstring& path) {
    if (path.rfind(L"\\\\?\\UNC\\", 0) == 0) {
        return L"\\\\" + path.substr(8);
    }
    if (path.rfind(L"\\\\?\\", 0) == 0) {
        return path.substr(4);
    }
    return path;
}

static std::string WideToUtf8Terminal(const std::wstring& w) {
    if (w.empty()) return "";
    int needed = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return "";
    std::string out(needed, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), &out[0], needed, nullptr, nullptr);
    return out;
}

static std::wstring EscapePowerShellSingleQuoted(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t c : s) {
        if (c == L'\'') out.push_back(L'\'');
        out.push_back(c);
    }
    return out;
}

static std::wstring EscapeBashSingleQuoted(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t c : s) {
        if (c == L'\'') out.append(L"'\\''");
        else out.push_back(c);
    }
    return out;
}

static std::wstring GetPhideExeDirForTerminal() {
    wchar_t exePath[MAX_PATH] = {0};
    if (GetModuleFileNameW(NULL, exePath, MAX_PATH) == 0) return L"";
    std::filesystem::path p(exePath);
    return p.has_parent_path() ? p.parent_path().wstring() : L"";
}

static std::wstring ResolveGhExeForTerminal() {
    wchar_t found[MAX_PATH] = {0};
    if (SearchPathW(NULL, L"gh.exe", NULL, MAX_PATH, found, NULL) > 0) {
        return found;
    }

    std::vector<std::wstring> candidates;
    std::wstring exeDir = GetPhideExeDirForTerminal();
    if (!exeDir.empty()) {
        candidates.push_back(exeDir + L"\\runtimes\\gh\\bin\\gh.exe");
        candidates.push_back(exeDir + L"\\runtimes\\gh\\gh.exe");
        candidates.push_back(exeDir + L"\\..\\runtimes\\gh\\bin\\gh.exe");
        candidates.push_back(exeDir + L"\\..\\runtimes\\gh\\gh.exe");
    }
    candidates.push_back(L"C:\\Program Files\\GitHub CLI\\gh.exe");
    candidates.push_back(L"C:\\Program Files (x86)\\GitHub CLI\\gh.exe");
    candidates.push_back(L"C:\\ProgramData\\chocolatey\\bin\\gh.exe");
    wchar_t buf[MAX_PATH] = {0};
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, buf))) {
        candidates.push_back(std::wstring(buf) + L"\\Programs\\GitHub CLI\\gh.exe");
        candidates.push_back(std::wstring(buf) + L"\\Programs\\GitHub CLI\\bin\\gh.exe");
    }
    if (GetEnvironmentVariableW(L"USERPROFILE", buf, MAX_PATH) > 0) {
        candidates.push_back(std::wstring(buf) + L"\\scoop\\shims\\gh.exe");
    }
    for (const auto& candidate : candidates) {
        DWORD attrs = GetFileAttributesW(candidate.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY)) {
            return candidate;
        }
    }
    return L"";
}

static std::wstring ResolveGitExeForTerminal() {
    wchar_t found[MAX_PATH] = {0};
    if (SearchPathW(NULL, L"git.exe", NULL, MAX_PATH, found, NULL) > 0) {
        return found;
    }

    std::vector<std::wstring> candidates;
    std::wstring exeDir = GetPhideExeDirForTerminal();
    if (!exeDir.empty()) {
        candidates.push_back(exeDir + L"\\runtimes\\git\\cmd\\git.exe");
        candidates.push_back(exeDir + L"\\runtimes\\git\\bin\\git.exe");
        candidates.push_back(exeDir + L"\\runtimes\\git\\mingw64\\bin\\git.exe");
        candidates.push_back(exeDir + L"\\..\\runtimes\\git\\cmd\\git.exe");
        candidates.push_back(exeDir + L"\\..\\runtimes\\git\\bin\\git.exe");
        candidates.push_back(exeDir + L"\\..\\runtimes\\git\\mingw64\\bin\\git.exe");
    }
    candidates.push_back(L"C:\\Program Files\\Git\\cmd\\git.exe");
    candidates.push_back(L"C:\\Program Files\\Git\\bin\\git.exe");
    candidates.push_back(L"C:\\Program Files (x86)\\Git\\cmd\\git.exe");
    candidates.push_back(L"C:\\Program Files (x86)\\Git\\bin\\git.exe");
    wchar_t buf[MAX_PATH] = {0};
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, buf))) {
        candidates.push_back(std::wstring(buf) + L"\\Programs\\Git\\cmd\\git.exe");
        candidates.push_back(std::wstring(buf) + L"\\Programs\\Git\\bin\\git.exe");
    }
    if (GetEnvironmentVariableW(L"USERPROFILE", buf, MAX_PATH) > 0) {
        candidates.push_back(std::wstring(buf) + L"\\scoop\\shims\\git.exe");
    }
    for (const auto& candidate : candidates) {
        DWORD attrs = GetFileAttributesW(candidate.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY)) {
            return candidate;
        }
    }
    return L"";
}

static void AppendDirToPathSafely(std::wstring& pathVal, const std::wstring& rawDir) {
    if (rawDir.empty()) return;
    std::error_code ec;
    std::filesystem::path normPath = std::filesystem::weakly_canonical(std::filesystem::path(rawDir), ec);
    std::wstring dir = ec ? rawDir : normPath.wstring();
    while (!dir.empty() && (dir.back() == L'\\' || dir.back() == L'/')) dir.pop_back();
    if (dir.empty()) return;
    DWORD attrs = GetFileAttributesW(dir.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || !(attrs & FILE_ATTRIBUTE_DIRECTORY)) return;

    size_t start = 0;
    while (start <= pathVal.size()) {
        size_t semi = pathVal.find(L';', start);
        std::wstring seg = (semi == std::wstring::npos) ? pathVal.substr(start) : pathVal.substr(start, semi - start);
        while (!seg.empty() && (seg.back() == L'\\' || seg.back() == L'/')) seg.pop_back();
        if (!seg.empty() && _wcsicmp(seg.c_str(), dir.c_str()) == 0) {
            return; // already in PATH
        }
        if (semi == std::wstring::npos) break;
        start = semi + 1;
    }
    if (!pathVal.empty() && pathVal.back() != L';') pathVal.push_back(L';');
    pathVal += dir;
}

static std::vector<wchar_t> BuildCleanTerminalEnvBlock() {
    std::vector<std::pair<std::wstring, std::wstring>> vars;
    bool hasTerm = false;
    bool hasColorTerm = false;
    int pathIdx = -1;
    LPWCH rawEnv = GetEnvironmentStringsW();
    if (rawEnv) {
        const wchar_t* cur = rawEnv;
        while (*cur != L'\0') {
            std::wstring entry(cur);
            cur += entry.size() + 1;
            size_t eqPos = (!entry.empty() && entry[0] == L'=') ? entry.find(L'=', 1) : entry.find(L'=');
            if (eqPos == std::wstring::npos || eqPos == 0) continue;
            std::wstring key = entry.substr(0, eqPos);
            if (_wcsicmp(key.c_str(), L"GH_PROMPT_DISABLED") == 0 ||
                _wcsicmp(key.c_str(), L"GIT_TERMINAL_PROMPT") == 0 ||
                _wcsicmp(key.c_str(), L"GCM_INTERACTIVE") == 0 ||
                _wcsicmp(key.c_str(), L"NO_COLOR") == 0 ||
                _wcsicmp(key.c_str(), L"CI") == 0) {
                continue;
            }
            if (_wcsicmp(key.c_str(), L"TERM") == 0) hasTerm = true;
            if (_wcsicmp(key.c_str(), L"COLORTERM") == 0) hasColorTerm = true;
            if (_wcsicmp(key.c_str(), L"PATH") == 0) pathIdx = static_cast<int>(vars.size());
            vars.emplace_back(std::move(key), entry.substr(eqPos + 1));
        }
        FreeEnvironmentStringsW(rawEnv);
    }

    if (pathIdx < 0) {
        pathIdx = static_cast<int>(vars.size());
        vars.emplace_back(L"PATH", L"");
    }
    {
        std::wstring& pathVal = vars[pathIdx].second;
        std::wstring exeDir = GetPhideExeDirForTerminal();
        if (!exeDir.empty()) {
            AppendDirToPathSafely(pathVal, exeDir + L"\\runtimes\\git\\cmd");
            AppendDirToPathSafely(pathVal, exeDir + L"\\runtimes\\git\\bin");
            AppendDirToPathSafely(pathVal, exeDir + L"\\runtimes\\gh\\bin");
            AppendDirToPathSafely(pathVal, exeDir + L"\\runtimes\\gh");
            AppendDirToPathSafely(pathVal, exeDir + L"\\runtimes\\php");
            AppendDirToPathSafely(pathVal, exeDir + L"\\runtimes\\mysql\\bin");
            AppendDirToPathSafely(pathVal, exeDir + L"\\..\\runtimes\\git\\cmd");
            AppendDirToPathSafely(pathVal, exeDir + L"\\..\\runtimes\\git\\bin");
            AppendDirToPathSafely(pathVal, exeDir + L"\\..\\runtimes\\gh\\bin");
            AppendDirToPathSafely(pathVal, exeDir + L"\\..\\runtimes\\gh");
            AppendDirToPathSafely(pathVal, exeDir + L"\\..\\runtimes\\php");
            AppendDirToPathSafely(pathVal, exeDir + L"\\..\\runtimes\\mysql\\bin");
        }
        std::wstring gitExe = ResolveGitExeForTerminal();
        if (!gitExe.empty()) {
            std::filesystem::path gp(gitExe);
            if (gp.has_parent_path()) AppendDirToPathSafely(pathVal, gp.parent_path().wstring());
        }
        std::wstring ghExe = ResolveGhExeForTerminal();
        if (!ghExe.empty()) {
            std::filesystem::path ghp(ghExe);
            if (ghp.has_parent_path()) AppendDirToPathSafely(pathVal, ghp.parent_path().wstring());
        }
    }

    if (!hasTerm) {
        vars.emplace_back(L"TERM", L"xterm-256color");
    }
    if (!hasColorTerm) {
        vars.emplace_back(L"COLORTERM", L"truecolor");
    }

    std::sort(vars.begin(), vars.end(), [](const auto& a, const auto& b) {
        return _wcsicmp(a.first.c_str(), b.first.c_str()) < 0;
    });

    std::vector<wchar_t> block;
    for (const auto& kv : vars) {
        std::wstring line = kv.first + L"=" + kv.second;
        block.insert(block.end(), line.begin(), line.end());
        block.push_back(L'\0');
    }
    if (block.empty()) {
        block.push_back(L'\0');
    }
    block.push_back(L'\0');
    return block;
}

static std::wstring ReadGitHubUserFromHostsYml() {
    std::vector<std::filesystem::path> paths;
    wchar_t buf[MAX_PATH] = {0};
    if (GetEnvironmentVariableW(L"GH_CONFIG_DIR", buf, MAX_PATH) > 0) {
        paths.push_back(std::filesystem::path(buf) / L"hosts.yml");
    }
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_APPDATA, NULL, 0, buf))) {
        paths.push_back(std::filesystem::path(buf) / L"GitHub CLI" / L"hosts.yml");
    }
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, buf))) {
        paths.push_back(std::filesystem::path(buf) / L"GitHub CLI" / L"hosts.yml");
    }
    if (GetEnvironmentVariableW(L"USERPROFILE", buf, MAX_PATH) > 0) {
        paths.push_back(std::filesystem::path(buf) / L".config" / L"gh" / L"hosts.yml");
    }

    std::error_code ec;
    for (const auto& p : paths) {
        if (!std::filesystem::exists(p, ec) || std::filesystem::file_size(p, ec) == 0) continue;
        std::ifstream ifs(p, std::ios::binary);
        if (!ifs) continue;
        std::string line;
        while (std::getline(ifs, line)) {
            size_t pos = line.find("user:");
            if (pos == std::string::npos) continue;
            std::string val = line.substr(pos + 5);
            size_t s = val.find_first_not_of(" \t\r\n");
            if (s == std::string::npos) continue;
            size_t e = val.find_last_not_of(" \t\r\n");
            val = val.substr(s, e - s + 1);
            if (!val.empty() && val.front() == '"' && val.back() == '"' && val.size() >= 2) {
                val = val.substr(1, val.size() - 2);
            }
            if (!val.empty()) {
                int wlen = MultiByteToWideChar(CP_UTF8, 0, val.c_str(), static_cast<int>(val.size()), nullptr, 0);
                if (wlen > 0) {
                    std::wstring wuser(wlen, L'\0');
                    MultiByteToWideChar(CP_UTF8, 0, val.c_str(), static_cast<int>(val.size()), &wuser[0], wlen);
                    return wuser;
                }
            }
        }
    }
    return L"";
}

static D2D1_COLOR_F AdaptTerminalColorForLight(D2D1_COLOR_F c) {
    // If color is very light / white / near white (e.g. > 0.70f gray/white)
    if (c.r > 0.70f && c.g > 0.70f && c.b > 0.70f) {
        return D2D1::ColorF(0.08f, 0.10f, 0.14f, 1.0f); // Rich dark charcoal
    }
    // If color is washed-out yellow (e.g. command names like python -u ...)
    if (c.r > 0.80f && c.g > 0.65f && c.b < 0.45f) {
        return D2D1::ColorF(0.58f, 0.32f, 0.00f, 1.0f); // Rich deep amber bronze
    }
    // If color is cyan / light blue (e.g. PowerShell path)
    if (c.b > 0.75f && c.g > 0.60f && c.r < 0.50f) {
        return D2D1::ColorF(0.00f, 0.35f, 0.72f, 1.0f); // Rich deep royal blue
    }
    // If color is bright lime / light green
    if (c.g > 0.70f && c.r < 0.50f) {
        return D2D1::ColorF(0.02f, 0.48f, 0.22f, 1.0f); // Deep emerald green
    }
    // If color is bright light magenta
    if (c.r > 0.70f && c.b > 0.70f && c.g < 0.60f) {
        return D2D1::ColorF(0.52f, 0.12f, 0.62f, 1.0f); // Deep rich purple
    }
    // If color is bright light red
    if (c.r > 0.85f && c.g < 0.45f && c.b < 0.45f) {
        return D2D1::ColorF(0.78f, 0.12f, 0.12f, 1.0f); // Deep crimson red
    }
    return c;
}

using PhideCreatePseudoConsoleFn = HRESULT(WINAPI*)(COORD, HANDLE, HANDLE, DWORD, HANDLE*);
using PhideClosePseudoConsoleFn = void(WINAPI*)(HANDLE);
using PhideResizePseudoConsoleFn = HRESULT(WINAPI*)(HANDLE, COORD);

static PhideCreatePseudoConsoleFn GetCreatePseudoConsoleFn() {
    static auto fn = reinterpret_cast<PhideCreatePseudoConsoleFn>(
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "CreatePseudoConsole"));
    return fn;
}

static PhideClosePseudoConsoleFn GetClosePseudoConsoleFn() {
    static auto fn = reinterpret_cast<PhideClosePseudoConsoleFn>(
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "ClosePseudoConsole"));
    return fn;
}

static PhideResizePseudoConsoleFn GetResizePseudoConsoleFn() {
    static auto fn = reinterpret_cast<PhideResizePseudoConsoleFn>(
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "ResizePseudoConsole"));
    return fn;
}

static bool ColorsEqual(const D2D1_COLOR_F& a, const D2D1_COLOR_F& b) noexcept {
    return a.r == b.r && a.g == b.g && a.b == b.b;
}

static D2D1_COLOR_F XtermColorIndexToD2D(int idx) noexcept {
    static constexpr D2D1_COLOR_F kAnsi16[16] = {
        { 0.12f, 0.12f, 0.14f, 1.0f }, { 0.92f, 0.30f, 0.30f, 1.0f },
        { 0.35f, 0.78f, 0.38f, 1.0f }, { 0.95f, 0.80f, 0.25f, 1.0f },
        { 0.35f, 0.65f, 0.95f, 1.0f }, { 0.80f, 0.45f, 0.85f, 1.0f },
        { 0.30f, 0.78f, 0.85f, 1.0f }, { 0.88f, 0.88f, 0.90f, 1.0f },
        { 0.55f, 0.55f, 0.58f, 1.0f }, { 0.98f, 0.40f, 0.40f, 1.0f },
        { 0.45f, 0.90f, 0.48f, 1.0f }, { 0.98f, 0.88f, 0.40f, 1.0f },
        { 0.48f, 0.75f, 1.00f, 1.0f }, { 0.90f, 0.55f, 0.95f, 1.0f },
        { 0.42f, 0.88f, 0.94f, 1.0f }, { 0.96f, 0.96f, 0.98f, 1.0f }
    };
    if (idx >= 0 && idx < 16) return kAnsi16[idx];
    if (idx >= 16 && idx < 232) {
        int c = idx - 16;
        int r = (c / 36) % 6;
        int g = (c / 6) % 6;
        int b = c % 6;
        auto toF = [](int v) -> float { return v == 0 ? 0.0f : static_cast<float>(55 + v * 40) / 255.0f; };
        return D2D1::ColorF(toF(r), toF(g), toF(b), 1.0f);
    }
    if (idx >= 232 && idx <= 255) {
        float gray = static_cast<float>(8 + (idx - 232) * 10) / 255.0f;
        return D2D1::ColorF(gray, gray, gray, 1.0f);
    }
    return D2D1::ColorF(0.92f, 0.92f, 0.92f, 1.0f);
}

static size_t IncompleteUtf8TailLength(const std::string& bytes) noexcept {
    size_t n = bytes.size();
    if (n == 0) return 0;
    size_t scan = (std::min)(size_t{ 3 }, n);
    for (size_t k = 1; k <= scan; ++k) {
        unsigned char lead = static_cast<unsigned char>(bytes[n - k]);
        if ((lead & 0x80) == 0) return 0; // ASCII terminates cleanly
        if ((lead & 0xE0) == 0xC0) return (k < 2) ? k : 0;
        if ((lead & 0xF0) == 0xE0) return (k < 3) ? k : 0;
        if ((lead & 0xF8) == 0xF0) return (k < 4) ? k : 0;
    }
    return 0;
}

static void AppendSpanChar(TerminalLine& line, wchar_t ch, D2D1_COLOR_F curColor, bool bold) {
    line.rawText += ch;
    if (!line.spans.empty() &&
        line.spans.back().color.r == curColor.r &&
        line.spans.back().color.g == curColor.g &&
        line.spans.back().color.b == curColor.b &&
        line.spans.back().bold == bold) {
        line.spans.back().text += ch;
    } else {
        TerminalSpan span;
        span.text = std::wstring(1, ch);
        span.color = curColor;
        span.bold = bold;
        line.spans.push_back(std::move(span));
    }
}

static void TruncateLineFromCol(TerminalLine& line, size_t col) {
    if (col >= line.rawText.size()) return;
    line.rawText.resize(col);
    size_t remaining = col;
    for (size_t s = 0; s < line.spans.size(); ++s) {
        size_t len = line.spans[s].text.size();
        if (remaining >= len) {
            remaining -= len;
        } else {
            line.spans[s].text.resize(remaining);
            if (line.spans[s].text.empty()) {
                line.spans.resize(s);
            } else {
                line.spans.resize(s + 1);
            }
            return;
        }
    }
}

static void OverwriteLineChar(TerminalLine& line, size_t& col, wchar_t ch, D2D1_COLOR_F curColor, bool bold) {
    while (line.rawText.size() < col) {
        AppendSpanChar(line, L' ', D2D1::ColorF(0.92f, 0.92f, 0.92f, 1.0f), false);
    }
    if (col >= line.rawText.size()) {
        AppendSpanChar(line, ch, curColor, bold);
        col++;
        return;
    }
    line.rawText[col] = ch;
    size_t pos = 0;
    for (size_t s = 0; s < line.spans.size(); ++s) {
        size_t len = line.spans[s].text.size();
        if (col < pos + len) {
            size_t localIdx = col - pos;
            if (ColorsEqual(line.spans[s].color, curColor) && line.spans[s].bold == bold) {
                line.spans[s].text[localIdx] = ch;
            } else {
                // Split span so overwritten character keeps its exact ANSI color/bold style
                std::wstring origText = std::move(line.spans[s].text);
                D2D1_COLOR_F origCol = line.spans[s].color;
                bool origBold = line.spans[s].bold;
                line.spans.erase(line.spans.begin() + s);
                size_t ins = s;
                if (localIdx > 0) {
                    line.spans.insert(line.spans.begin() + ins++, { origText.substr(0, localIdx), origCol, origBold });
                }
                line.spans.insert(line.spans.begin() + ins++, { std::wstring(1, ch), curColor, bold });
                if (localIdx + 1 < origText.size()) {
                    line.spans.insert(line.spans.begin() + ins++, { origText.substr(localIdx + 1), origCol, origBold });
                }
            }
            col++;
            return;
        }
        pos += len;
    }
    col++;
}

static std::vector<std::pair<DWORD, std::wstring>> CollectDescendantProcesses(DWORD rootPid) {
    std::vector<std::pair<DWORD, std::wstring>> result;
    if (rootPid == 0) return result;

    HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnap == INVALID_HANDLE_VALUE) return result;

    struct ProcInfo { DWORD pid; DWORD ppid; std::wstring exe; };
    std::vector<ProcInfo> allProcs;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(hSnap, &pe)) {
        do {
            if (pe.th32ProcessID != 0) {
                allProcs.push_back({ pe.th32ProcessID, pe.th32ParentProcessID, pe.szExeFile });
            }
        } while (Process32NextW(hSnap, &pe));
    }
    CloseHandle(hSnap);

    std::vector<DWORD> bfs;
    std::unordered_set<DWORD> visited;
    bfs.push_back(rootPid);
    visited.insert(rootPid);
    result.emplace_back(rootPid, L"");

    size_t head = 0;
    while (head < bfs.size()) {
        DWORD parent = bfs[head++];
        for (const auto& p : allProcs) {
            if (p.ppid == parent && p.pid != parent) {
                if (visited.insert(p.pid).second) {
                    bfs.push_back(p.pid);
                    result.emplace_back(p.pid, p.exe);
                }
            }
        }
    }
    return result;
}

// Native Win32 Process Tree Termination: pure API, ZERO taskkill.exe / powershell.exe, ZERO popping console windows!
static void SafeKillProcessTree(DWORD rootPid) {
    auto procs = CollectDescendantProcesses(rootPid);
    for (auto it = procs.rbegin(); it != procs.rend(); ++it) {
        HANDLE hProc = OpenProcess(PROCESS_TERMINATE, FALSE, it->first);
        if (hProc) {
            TerminateProcess(hProc, 0);
            CloseHandle(hProc);
        }
    }
}

static bool PathsEqualCaseInsensitive(const std::wstring& a, const std::wstring& b) {
    if (a.empty() || b.empty()) return false;
    auto norm = [](std::wstring s) {
        for (auto& c : s) {
            if (c == L'/') c = L'\\';
            c = static_cast<wchar_t>(towlower(c));
        }
        while (s.size() > 3 && s.back() == L'\\') s.pop_back();
        return s;
    };
    return norm(a) == norm(b);
}

static std::vector<std::pair<DWORD, std::wstring>> CollectNonConsoleDescendants(DWORD rootShellPid) {
    auto all = CollectDescendantProcesses(rootShellPid);
    std::vector<std::pair<DWORD, std::wstring>> filtered;
    for (const auto& entry : all) {
        if (entry.first == rootShellPid) continue;
        std::wstring exeLower = entry.second;
        for (auto& c : exeLower) c = static_cast<wchar_t>(towlower(c));
        if (exeLower == L"conhost.exe" || exeLower == L"openconsole.exe") {
            continue;
        }
        filtered.push_back(entry);
    }
    return filtered;
}

size_t TerminalPanel::InterruptForegroundChildProcesses(DWORD rootShellPid) {
    auto procs = CollectNonConsoleDescendants(rootShellPid);
    size_t interrupted = 0;
    for (auto it = procs.rbegin(); it != procs.rend(); ++it) {
        HANDLE hProc = OpenProcess(PROCESS_TERMINATE, FALSE, it->first);
        if (hProc) {
            if (TerminateProcess(hProc, STATUS_CONTROL_C_EXIT)) {
                interrupted++;
            }
            CloseHandle(hProc);
        }
    }
    return interrupted;
}

static void FillUpperLeftRoundedRect(ID2D1RenderTarget* pRT, ID2D1Brush* pBrush,
                                     const D2D1_RECT_F& rc, float radius) {
    if (!pRT || !pBrush) return;
    if (radius <= 0.0f) {
        pRT->FillRectangle(rc, pBrush);
        return;
    }
    Microsoft::WRL::ComPtr<ID2D1Factory> pFactory;
    pRT->GetFactory(&pFactory);
    if (!pFactory) {
        pRT->FillRectangle(rc, pBrush);
        return;
    }
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> pPath;
    if (FAILED(pFactory->CreatePathGeometry(&pPath))) {
        pRT->FillRectangle(rc, pBrush);
        return;
    }
    Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(pPath->Open(&sink))) {
        pRT->FillRectangle(rc, pBrush);
        return;
    }

    const float maxR = (std::min)(rc.right - rc.left, rc.bottom - rc.top);
    const float r = (maxR > 0.0f) ? (std::min)(radius, maxR) : 0.0f;

    sink->BeginFigure(D2D1::Point2F(rc.left + r, rc.top), D2D1_FIGURE_BEGIN_FILLED);
    sink->AddLine(D2D1::Point2F(rc.right, rc.top));
    sink->AddLine(D2D1::Point2F(rc.right, rc.bottom));
    sink->AddLine(D2D1::Point2F(rc.left, rc.bottom));
    sink->AddLine(D2D1::Point2F(rc.left, rc.top + r));

    if (r > 0.0f) {
        D2D1_ARC_SEGMENT arc{};
        arc.point = D2D1::Point2F(rc.left + r, rc.top);
        arc.size = D2D1::SizeF(r, r);
        arc.rotationAngle = 0.0f;
        arc.sweepDirection = D2D1_SWEEP_DIRECTION_CLOCKWISE;
        arc.arcSize = D2D1_ARC_SIZE_SMALL;
        sink->AddArc(arc);
    }
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    sink->Close();

    pRT->FillGeometry(pPath.Get(), pBrush);
}

static Microsoft::WRL::ComPtr<ID2D1PathGeometry> CreateBottomRoundedRectGeometry(
    ID2D1RenderTarget* pRT, const D2D1_RECT_F& rc, float radius) {
    if (!pRT || radius <= 0.0f) return nullptr;
    Microsoft::WRL::ComPtr<ID2D1Factory> pFactory;
    pRT->GetFactory(&pFactory);
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> pPath;
    Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
    if (!pFactory || FAILED(pFactory->CreatePathGeometry(&pPath)) || FAILED(pPath->Open(&sink))) {
        return nullptr;
    }
    const float maxR = (std::min)((rc.right - rc.left) * 0.5f, (rc.bottom - rc.top) * 0.5f);
    const float r = (maxR > 0.0f) ? (std::min)(radius, maxR) : 0.0f;

    sink->BeginFigure(D2D1::Point2F(rc.left, rc.top), D2D1_FIGURE_BEGIN_FILLED);
    sink->AddLine(D2D1::Point2F(rc.right, rc.top));
    sink->AddLine(D2D1::Point2F(rc.right, rc.bottom - r));
    if (r > 0.0f) {
        D2D1_ARC_SEGMENT brArc{ D2D1::Point2F(rc.right - r, rc.bottom), D2D1::SizeF(r, r), 0.0f,
                                D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL };
        sink->AddArc(brArc);
    }
    sink->AddLine(D2D1::Point2F(rc.left + r, rc.bottom));
    if (r > 0.0f) {
        D2D1_ARC_SEGMENT blArc{ D2D1::Point2F(rc.left, rc.bottom - r), D2D1::SizeF(r, r), 0.0f,
                                D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL };
        sink->AddArc(blArc);
    }
    sink->AddLine(D2D1::Point2F(rc.left, rc.top));
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    sink->Close();
    return pPath;
}

TerminalTab::~TerminalTab() {
    Terminate();
}

void TerminalTab::Terminate() {
    isAlive = false;
    onErrorCallback = nullptr;
    onReadyCallback = nullptr;
    onOutput = nullptr;
    if (splitTab) {
        splitTab->Terminate();
        splitTab.reset();
    }

    // 1. Terminate processes first so pipe writes cease and ReadFile unblocks
    if (hProcess) {
        TerminateProcess(hProcess, 0);
    }
    if (processId != 0) {
        SafeKillProcessTree(processId);
        processId = 0;
    }

    // 2. Unblock any synchronous ReadFile calls immediately
    {
        void* pcToClose = nullptr;
        {
            std::lock_guard<std::mutex> ptyLk(ptyMutex);
            pcToClose = hPC;
            hPC = nullptr;
        }
        if (pcToClose) {
            if (auto closePty = GetClosePseudoConsoleFn()) {
                closePty(pcToClose);
            }
        }
    }
    if (readerThread.joinable()) {
        CancelSynchronousIo(readerThread.native_handle());
    }
    if (stderrReaderThread.joinable()) {
        CancelSynchronousIo(stderrReaderThread.native_handle());
    }

    // 3. Close pipe and process handles
    if (hStdinWrite) {
        CloseHandle(hStdinWrite);
        hStdinWrite = NULL;
    }
    if (hStdoutRead) {
        CloseHandle(hStdoutRead);
        hStdoutRead = NULL;
    }
    if (hStderrRead) {
        CloseHandle(hStderrRead);
        hStderrRead = NULL;
    }
    if (hProcess) {
        CloseHandle(hProcess);
        hProcess = NULL;
    }
    if (hThread) {
        CloseHandle(hThread);
        hThread = NULL;
    }

    // 4. Safely join worker threads (guaranteed to exit promptly now that processes and pipes are terminated)
    if (exitWatcherThread.joinable()) {
        exitWatcherThread.join();
    }
    if (readerThread.joinable()) {
        readerThread.join();
    }
    if (stderrReaderThread.joinable()) {
        stderrReaderThread.join();
    }
}

void TerminalTab::SendInput(const std::string& input) {
    if (!hStdinWrite || !isAlive.load()) return;
    DWORD written = 0;
    WriteFile(hStdinWrite, input.data(), static_cast<DWORD>(input.size()), &written, NULL);
}

std::wstring TerminalTab::GetSelectedText() const {
    if (!selection.hasSelection()) return L"";
    TerminalPos s = selection.getStart();
    TerminalPos e = selection.getEnd();

    std::wstring result;
    std::lock_guard<std::mutex> lock(const_cast<TerminalTab*>(this)->bufferMutex);

    for (int l = s.line; l <= e.line && l < static_cast<int>(lines.size()); ++l) {
        if (l < 0) continue;
        std::wstring lineText = lines[l].rawText;
        if (l == static_cast<int>(lines.size()) - 1 && !currentInputLine.empty()) {
            lineText += currentInputLine;
        }

        int startCol = 0;
        int endCol = static_cast<int>(lineText.length());

        if (l == s.line && l == e.line) {
            startCol = (std::max)(0, (std::min)(s.col, static_cast<int>(lineText.length())));
            endCol = (std::max)(0, (std::min)(e.col, static_cast<int>(lineText.length())));
        } else if (l == s.line) {
            startCol = (std::max)(0, (std::min)(s.col, static_cast<int>(lineText.length())));
            endCol = static_cast<int>(lineText.length());
        } else if (l == e.line) {
            startCol = 0;
            endCol = (std::max)(0, (std::min)(e.col, static_cast<int>(lineText.length())));
        }

        if (endCol > startCol) {
            result += lineText.substr(startCol, endCol - startCol);
        }
        if (l < e.line) {
            result += L"\r\n";
        }
    }
    return result;
}

void TerminalTab::AppendOutput(const char* data, size_t length, bool isError, bool forceAppend) {
    if (!data || length == 0 || (!isAlive.load() && !forceAppend)) return;

    // Convert UTF-8 / ANSI to wide string (preserving multi-byte UTF-8 spinner glyphs split across ReadFile chunks)
    std::string rawChunk;
    {
        std::lock_guard<std::mutex> lock(bufferMutex);
        if (!conPtyPendingUtf8.empty()) {
            rawChunk = std::move(conPtyPendingUtf8);
            conPtyPendingUtf8.clear();
        }
        rawChunk.append(data, length);
        size_t tailLen = IncompleteUtf8TailLength(rawChunk);
        if (tailLen > 0 && tailLen <= rawChunk.size()) {
            conPtyPendingUtf8 = rawChunk.substr(rawChunk.size() - tailLen);
            rawChunk.resize(rawChunk.size() - tailLen);
        }
    }
    if (rawChunk.empty()) return;

    int wlen = MultiByteToWideChar(CP_UTF8, 0, rawChunk.data(), static_cast<int>(rawChunk.size()), NULL, 0);
    std::wstring wstr;
    if (wlen > 0) {
        wstr.resize(wlen);
        MultiByteToWideChar(CP_UTF8, 0, rawChunk.data(), static_cast<int>(rawChunk.size()), &wstr[0], wlen);
    } else {
        // Fallback to ANSI code page
        wlen = MultiByteToWideChar(CP_ACP, 0, rawChunk.data(), static_cast<int>(rawChunk.size()), NULL, 0);
        if (wlen > 0) {
            wstr.resize(wlen);
            MultiByteToWideChar(CP_ACP, 0, rawChunk.data(), static_cast<int>(rawChunk.size()), &wstr[0], wlen);
        } else {
            return;
        }
    }

    // Filter out Git Bash non-PTY startup warnings (Image 4)
    if (wstr.find(L"cannot set terminal process group") != std::wstring::npos ||
        wstr.find(L"no job control in this shell") != std::wstring::npos ||
        wstr.find(L"Inappropriate ioctl for device") != std::wstring::npos) {
        return;
    }

    // Clean up internal Node inspector CLI prompt artifacts for professional Debug Console (Image 3)
    if (shellType == TerminalShellType::DebugConsole) {
        std::wstring filtered;
        filtered.reserve(wstr.length());
        size_t pos = 0;
        while (pos < wstr.length()) {
            size_t nl = wstr.find(L'\n', pos);
            std::wstring line = (nl == std::wstring::npos) ? wstr.substr(pos) : wstr.substr(pos, nl - pos + 1);
            pos = (nl == std::wstring::npos) ? wstr.length() : nl + 1;

            std::wstring trimmed = line;
            while (!trimmed.empty() && (trimmed.back() == L'\r' || trimmed.back() == L'\n' || trimmed.back() == L' ')) {
                trimmed.pop_back();
            }
            if (trimmed == L"<" || trimmed == L"debug>" ||
                trimmed.find(L"Waiting for the debugger to disconnect") != std::wstring::npos ||
                trimmed.find(L"For help, see:") != std::wstring::npos) {
                continue;
            }
            if (line.rfind(L"debug> ", 0) == 0) {
                line = line.substr(7);
            }
            if (line.rfind(L"< ", 0) == 0) {
                line = line.substr(2);
            }
            filtered += line;
        }
        if (filtered.empty()) {
            return;
        }
        wstr = std::move(filtered);
    }

    if (isServerTab) {
        // Strip ANSI CSI/OSC escape sequences so colored framework output (Next.js, Vite, etc.) matches cleanly
        auto stripAnsi = [](const std::wstring& src) -> std::wstring {
            std::wstring out;
            out.reserve(src.size());
            const size_t n = src.size();
            for (size_t i = 0; i < n; ++i) {
                wchar_t ch = src[i];
                if (ch == L'\x1b' && i + 1 < n) {
                    wchar_t next = src[i + 1];
                    if (next == L'[') {
                        i += 2;
                        while (i < n && !(src[i] >= 0x40 && src[i] <= 0x7E)) ++i;
                        continue;
                    } else if (next == L']') {
                        i += 2;
                        while (i < n) {
                            if (src[i] == L'\x07') break;
                            if (src[i] == L'\x1b' && i + 1 < n && src[i + 1] == L'\\') { ++i; break; }
                            ++i;
                        }
                        continue;
                    } else {
                        ++i;
                        continue;
                    }
                }
                if (ch != L'\r') out.push_back(ch);
            }
            return out;
        };

        std::wstring cleanText = stripAnsi(wstr);
        std::wstring checkText = cleanText;
        for (auto& c : checkText) c = static_cast<wchar_t>(towlower(c));

        // Maintain a rolling ANSI-stripped monitor buffer so readiness phrases split across ConPTY chunks are never missed
        serverMonitorBuffer += checkText;
        if (serverMonitorBuffer.size() > 4096) {
            serverMonitorBuffer.erase(0, serverMonitorBuffer.size() - 4096);
        }

        // Capture actual localhost / 127.0.0.1 URL printed by the dev server (e.g., if port 3000 switched to 3001)
        auto tryExtractUrl = [&](const std::wstring& text) {
            const wchar_t* prefixes[] = {
                L"http://localhost:", L"https://localhost:",
                L"http://127.0.0.1:", L"https://127.0.0.1:",
                L"http://[::1]:", L"https://[::1]:"
            };
            for (const wchar_t* pfx : prefixes) {
                size_t p = text.find(pfx);
                if (p != std::wstring::npos) {
                    size_t end = p + wcslen(pfx);
                    size_t portStart = end;
                    while (end < text.size() && text[end] >= L'0' && text[end] <= L'9') ++end;
                    if (end > portStart) {
                        while (end < text.size()) {
                            wchar_t c = text[end];
                            if (c == L' ' || c == L'\t' || c == L'\n' || c == L'\r' ||
                                c == L')' || c == L']' || c == L'"' || c == L'\'' ||
                                c == L',' || c == L';' || c == L'>') {
                                break;
                            }
                            ++end;
                        }
                        std::wstring url = text.substr(p, end - p);
                        while (!url.empty() && url.back() == L'.') url.pop_back();
                        if (!url.empty()) {
                            detectedServerUrl = url;
                            return;
                        }
                    }
                }
            }
        };
        tryExtractUrl(serverMonitorBuffer);

        // 1. Detect server ready / listening indicators
        if (!serverReadyFired) {
            std::wstring titleLower = title;
            for (auto& c : titleLower) c = static_cast<wchar_t>(towlower(c));

            const bool isNextJs = (
                titleLower.find(L"next") != std::wstring::npos ||
                serverMonitorBuffer.find(L"next.js") != std::wstring::npos ||
                serverMonitorBuffer.find(L"next dev") != std::wstring::npos
            );

            bool isSuccessIndicator = false;
            if (isNextJs) {
                // Next.js prints "- Local: http://localhost:3000" BEFORE it finishes booting ("✓ Starting...").
                // Wait until it emits the actual ready/compiled signal so the browser never hits an unready server.
                isSuccessIndicator = (
                    serverMonitorBuffer.find(L"ready in") != std::wstring::npos ||
                    serverMonitorBuffer.find(L"started server on") != std::wstring::npos ||
                    serverMonitorBuffer.find(L"compiled successfully") != std::wstring::npos ||
                    serverMonitorBuffer.find(L"compiled client and server successfully") != std::wstring::npos
                );
            } else {
                const bool hasLocalUrl = (
                    (serverMonitorBuffer.find(L"local:") != std::wstring::npos && !detectedServerUrl.empty())
                );
                isSuccessIndicator = (
                    hasLocalUrl ||
                    serverMonitorBuffer.find(L"ready in") != std::wstring::npos ||
                    serverMonitorBuffer.find(L"compiled successfully") != std::wstring::npos ||
                    serverMonitorBuffer.find(L"server running on") != std::wstring::npos ||
                    serverMonitorBuffer.find(L"server running at") != std::wstring::npos ||
                    serverMonitorBuffer.find(L"listening on") != std::wstring::npos ||
                    serverMonitorBuffer.find(L"listening at") != std::wstring::npos ||
                    serverMonitorBuffer.find(L"started on") != std::wstring::npos ||
                    serverMonitorBuffer.find(L"started server on") != std::wstring::npos ||
                    serverMonitorBuffer.find(L"starting development server at") != std::wstring::npos ||
                    serverMonitorBuffer.find(L"running on http://") != std::wstring::npos ||
                    serverMonitorBuffer.find(L"running on https://") != std::wstring::npos ||
                    serverMonitorBuffer.find(L"now listening on:") != std::wstring::npos ||
                    serverMonitorBuffer.find(L"development server (http://") != std::wstring::npos ||
                    serverMonitorBuffer.find(L"application startup complete") != std::wstring::npos ||
                    serverMonitorBuffer.find(L"available on:") != std::wstring::npos ||
                    serverMonitorBuffer.find(L"serving!") != std::wstring::npos
                );
            }

            if (isSuccessIndicator) {
                serverReadyFired = true;
                hasError = false;
                lastErrorText.clear();
                if (onReadyCallback) {
                    onReadyCallback(associatedFilePath, detectedServerUrl);
                }
            }
        }

        // 2. Distinguish benign warnings and live in-code HMR compile errors from true fatal server failures
        bool isWarning = (
            checkText.find(L"warning") != std::wstring::npos ||
            checkText.find(L"warn -") != std::wstring::npos ||
            checkText.find(L"deprecationwarning") != std::wstring::npos ||
            checkText.find(L"experimentalwarning") != std::wstring::npos
        );

        // If the server recovered (e.g., Next.js / Vite recompiled cleanly or served 200 OK), clear any prior error flag
        if (serverReadyFired && hasError) {
            bool recovered = (
                checkText.find(L"compiled in ") != std::wstring::npos ||
                checkText.find(L"compiled successfully") != std::wstring::npos ||
                checkText.find(L"ready in") != std::wstring::npos ||
                checkText.find(L"get / 200") != std::wstring::npos ||
                checkText.find(L" 200 in ") != std::wstring::npos
            );
            if (recovered) {
                hasError = false;
                lastErrorText.clear();
            }
        }

        // True fatal server startup / crash errors (port busy, missing CLI, npm lifecycle exit, etc.)
        bool hasFatalServerError = (
            checkText.find(L"npm err!") != std::wstring::npos ||
            checkText.find(L"npm error") != std::wstring::npos ||
            checkText.find(L"elifecycle") != std::wstring::npos ||
            checkText.find(L"eaddrinuse") != std::wstring::npos ||
            checkText.find(L"address already in use") != std::wstring::npos ||
            checkText.find(L"another next dev server is already running") != std::wstring::npos ||
            checkText.find(L"commandnotfoundexception") != std::wstring::npos ||
            checkText.find(L"not recognized as the name of a cmdlet") != std::wstring::npos ||
            checkText.find(L"not recognized as an internal or external command") != std::wstring::npos ||
            checkText.find(L"modulenotfounderror") != std::wstring::npos ||
            checkText.find(L"fatal error:") != std::wstring::npos ||
            checkText.find(L"fatal:") != std::wstring::npos
        );

        // In-code / compile errors: only treat as server startup failure BEFORE the server is up and running.
        // Once the dev server is already running (serverReadyFired == true), code/syntax errors in user files
        // do NOT kill the dev server (HMR stays alive and recovers on next edit).
        bool hasCodeCompileError = (
            checkText.find(L"error:") != std::wstring::npos ||
            checkText.find(L": error") != std::wstring::npos ||
            checkText.find(L"[error]") != std::wstring::npos ||
            checkText.find(L"syntaxerror") != std::wstring::npos ||
            checkText.find(L"cannot find module") != std::wstring::npos ||
            checkText.find(L"failed to compile") != std::wstring::npos
        );

        bool isFatalError = !isWarning && (hasFatalServerError || (!serverReadyFired && hasCodeCompileError));

        if (isFatalError) {
            hasError = true;
            if (lastErrorText.empty()) {
                std::wstring line = cleanText;
                size_t nl = line.find(L'\n');
                if (nl != std::wstring::npos) line = line.substr(0, nl);
                while (!line.empty() && (line.back() == L'\r' || line.back() == L' ')) line.pop_back();
                lastErrorText = line;
            }
            if (onErrorCallback) {
                onErrorCallback(associatedFilePath, lastErrorText);
            }
        }
    }

    std::lock_guard<std::mutex> lock(bufferMutex);

    if (lines.empty()) {
        lines.push_back({});
        conPtyViewportTop = 0;
        conPtyCursorLine = 0;
        conPtyCursorCol = 0;
    }

    if (!conPtyPendingEsc.empty()) {
        wstr = conPtyPendingEsc + wstr;
        conPtyPendingEsc.clear();
    }

    D2D1_COLOR_F localErrColor = D2D1::ColorF(0.94f, 0.32f, 0.32f, 1.0f);
    D2D1_COLOR_F pipeColorCopy = localErrColor;
    D2D1_COLOR_F& curColor = (!isConPty && isError) ? pipeColorCopy : conPtyCurColor;
    D2D1_COLOR_F activeColor = isError ? localErrColor : curColor;
    bool pipeBoldCopy = true;
    bool& bold = (!isConPty && isError) ? pipeBoldCopy : conPtyCurBold;

    auto getActiveLineIdx = [&]() -> size_t {
        if (!isConPty) {
            return lines.size() - 1;
        }
        while (lines.size() <= conPtyCursorLine) {
            lines.push_back({});
        }
        return conPtyCursorLine;
    };

    auto parseCsiParams = [](const std::wstring& seqStr) -> std::vector<int> {
        std::vector<int> vals;
        if (seqStr.empty()) return vals;
        std::wstring clean = seqStr;
        if (!clean.empty() && (clean.front() == L'?' || clean.front() == L'>')) {
            clean.erase(clean.begin());
        }
        std::wstringstream ss(clean);
        std::wstring part;
        while (std::getline(ss, part, L';')) {
            int v = 0;
            try { if (!part.empty()) v = std::stoi(part); } catch (...) {}
            vals.push_back(v);
        }
        return vals;
    };

    for (size_t i = 0; i < wstr.length(); ++i) {
        wchar_t ch = wstr[i];

        // Incomplete trailing ESC sequence split across chunk boundary: buffer for next AppendOutput
        if (ch == L'\x1b' && i + 1 == wstr.length() && isConPty) {
            conPtyPendingEsc = wstr.substr(i);
            break;
        }

        // OSC (Operating System Command) sequence (BEL or ESC ST terminator)
        if (ch == L'\x1b' && i + 1 < wstr.length() && wstr[i + 1] == L']') {
            size_t bellEnd = wstr.find(L'\x07', i + 2);
            size_t stEnd = wstr.find(L"\x1b\\", i + 2);
            if (bellEnd != std::wstring::npos && (stEnd == std::wstring::npos || bellEnd < stEnd)) {
                i = bellEnd;
                continue;
            }
            if (stEnd != std::wstring::npos) {
                i = stEnd + 1;
                continue;
            }
            if (isConPty && (wstr.length() - i) < 256) {
                conPtyPendingEsc = wstr.substr(i);
                break;
            }
        }

        // Character set / keypad escapes: \x1b(B, \x1b)0, \x1b=, \x1b>
        if (ch == L'\x1b' && i + 1 < wstr.length()) {
            wchar_t nxt = wstr[i + 1];
            if (nxt == L'(' || nxt == L')' || nxt == L'*' || nxt == L'+') {
                if (i + 2 < wstr.length()) {
                    i += 2;
                    continue;
                } else if (isConPty) {
                    conPtyPendingEsc = wstr.substr(i);
                    break;
                }
            } else if (nxt == L'=' || nxt == L'>' || nxt == L'M') {
                i += 1;
                continue;
            }
        }

        // ANSI Escape sequence: \x1b[ ...
        if (ch == L'\x1b' && i + 1 < wstr.length() && wstr[i + 1] == L'[') {
            size_t j = i + 2;
            while (j < wstr.length() && (wstr[j] < 0x40 || wstr[j] > 0x7E)) {
                j++;
            }
            if (j >= wstr.length()) {
                if (isConPty && (wstr.length() - i) < 128) {
                    conPtyPendingEsc = wstr.substr(i);
                }
                break;
            }
            {
                wchar_t cmd = wstr[j];
                std::wstring seq = wstr.substr(i + 2, j - (i + 2));
                if (cmd == L'm') {
                    std::vector<int> codes = parseCsiParams(seq.empty() ? L"0" : seq);
                    if (codes.empty()) codes.push_back(0);
                    for (size_t k = 0; k < codes.size(); ++k) {
                        int code = codes[k];
                        if (code == 0) {
                            curColor = D2D1::ColorF(0.92f, 0.92f, 0.92f, 1.0f);
                            activeColor = isError ? localErrColor : curColor;
                            bold = false;
                        } else if (code == 1) {
                            bold = true;
                        } else if (code == 22) {
                            bold = false;
                        } else if (code == 38 && k + 1 < codes.size()) {
                            if (codes[k + 1] == 5 && k + 2 < codes.size()) {
                                curColor = XtermColorIndexToD2D(codes[k + 2]);
                                activeColor = curColor;
                                k += 2;
                            } else if (codes[k + 1] == 2 && k + 4 < codes.size()) {
                                float r = (std::max)(0.0f, (std::min)(1.0f, static_cast<float>(codes[k + 2]) / 255.0f));
                                float g = (std::max)(0.0f, (std::min)(1.0f, static_cast<float>(codes[k + 3]) / 255.0f));
                                float b = (std::max)(0.0f, (std::min)(1.0f, static_cast<float>(codes[k + 4]) / 255.0f));
                                curColor = D2D1::ColorF(r, g, b, 1.0f);
                                activeColor = curColor;
                                k += 4;
                            }
                        } else if (code == 48 && k + 1 < codes.size()) {
                            // Skip extended background color params so RGB bytes are not parsed as SGR foreground colors
                            if (codes[k + 1] == 5 && k + 2 < codes.size()) {
                                k += 2;
                            } else if (codes[k + 1] == 2 && k + 4 < codes.size()) {
                                k += 4;
                            }
                        } else if (code >= 30 && code <= 37) {
                            curColor = XtermColorIndexToD2D(code - 30);
                            activeColor = curColor;
                        } else if (code >= 90 && code <= 97) {
                            curColor = XtermColorIndexToD2D((code - 90) + 8);
                            activeColor = curColor;
                        } else if (code == 39) {
                            curColor = D2D1::ColorF(0.92f, 0.92f, 0.92f, 1.0f);
                            activeColor = isError ? localErrColor : curColor;
                        }
                    }
                } else if (cmd == L'J') {
                    // ANSI Erase in Display: 0=cursor->end, 1=top->cursor, 2=clear screen, 3=clear scrollback
                    int mode = 0;
                    try { if (!seq.empty()) mode = std::stoi(seq); } catch (...) {}
                    if (mode == 3) {
                        lines.clear();
                        lines.push_back({});
                        scrollOffsetY = 0.0f;
                        conPtyViewportTop = 0;
                        conPtyCursorLine = 0;
                        conPtyCursorCol = 0;
                    } else if (mode == 2) {
                        if (isConPty && conPtyViewportTop < lines.size()) {
                            lines.resize(conPtyViewportTop);
                            lines.push_back({});
                            conPtyCursorLine = conPtyViewportTop;
                        } else {
                            lines.clear();
                            lines.push_back({});
                            conPtyViewportTop = 0;
                            conPtyCursorLine = 0;
                        }
                        scrollOffsetY = 0.0f;
                        conPtyCursorCol = 0;
                    } else if (mode == 0) {
                        size_t curL = getActiveLineIdx();
                        TruncateLineFromCol(lines[curL], conPtyCursorCol);
                        if (curL + 1 < lines.size()) {
                            lines.resize(curL + 1);
                        }
                    } else if (mode == 1) {
                        size_t curL = getActiveLineIdx();
                        for (size_t li = conPtyViewportTop; li < curL && li < lines.size(); ++li) {
                            lines[li].spans.clear();
                            lines[li].rawText.clear();
                        }
                        size_t clearEnd = (std::min)(conPtyCursorCol + 1, lines[curL].rawText.size());
                        size_t tmpCol = 0;
                        for (size_t c = 0; c < clearEnd; ++c) {
                            OverwriteLineChar(lines[curL], tmpCol, L' ', activeColor, bold);
                        }
                    }
                } else if (cmd == L'K') {
                    // ANSI Erase in Line: 0=cursor->end, 1=start->cursor, 2=entire line (preserve col)
                    size_t curL = getActiveLineIdx();
                    int mode = 0;
                    try { if (!seq.empty()) mode = std::stoi(seq); } catch (...) {}
                    if (mode == 2) {
                        lines[curL].spans.clear();
                        lines[curL].rawText.clear();
                    } else if (mode == 1) {
                        size_t clearEnd = (std::min)(conPtyCursorCol + 1, lines[curL].rawText.size());
                        size_t tmpCol = 0;
                        for (size_t c = 0; c < clearEnd; ++c) {
                            OverwriteLineChar(lines[curL], tmpCol, L' ', activeColor, bold);
                        }
                    } else {
                        TruncateLineFromCol(lines[curL], conPtyCursorCol);
                    }
                } else if (cmd == L'X') {
                    // ECH: Erase N characters from cursor without moving cursor
                    int n = 1;
                    try { if (!seq.empty()) n = (std::max)(1, std::stoi(seq)); } catch (...) {}
                    size_t curL = getActiveLineIdx();
                    size_t tmpCol = conPtyCursorCol;
                    for (int c = 0; c < n; ++c) {
                        OverwriteLineChar(lines[curL], tmpCol, L' ', activeColor, false);
                    }
                } else if (cmd == L'h' || cmd == L'l') {
                    bool setMode = (cmd == L'h');
                    if (seq == L"?25") {
                        conPtyCursorVisible = setMode;
                    } else if (seq == L"?1049" && isConPty) {
                        if (setMode && !conPtyUseAltScreen) {
                            conPtyAltSavedLines = std::move(lines);
                            conPtyAltSavedViewportTop = conPtyViewportTop;
                            conPtyAltSavedCursorLine = conPtyCursorLine;
                            conPtyAltSavedCursorCol = conPtyCursorCol;
                            lines.clear();
                            lines.push_back({});
                            conPtyViewportTop = 0;
                            conPtyCursorLine = 0;
                            conPtyCursorCol = 0;
                            conPtyUseAltScreen = true;
                        } else if (!setMode && conPtyUseAltScreen) {
                            lines = std::move(conPtyAltSavedLines);
                            if (lines.empty()) lines.push_back({});
                            conPtyViewportTop = conPtyAltSavedViewportTop;
                            conPtyCursorLine = conPtyAltSavedCursorLine;
                            conPtyCursorCol = conPtyAltSavedCursorCol;
                            conPtyUseAltScreen = false;
                        }
                    }
                } else if (cmd == L'C' || cmd == L'D' || cmd == L'G' ||
                           (isConPty && (cmd == L'A' || cmd == L'B' || cmd == L'd' || cmd == L'H' || cmd == L'f'))) {
                    std::vector<int> params = parseCsiParams(seq);
                    int p1 = (!params.empty() && params[0] > 0) ? params[0] : 1;
                    int p2 = (params.size() >= 2 && params[1] > 0) ? params[1] : 1;
                    if (cmd == L'A') {
                        size_t step = static_cast<size_t>(p1);
                        conPtyCursorLine = (conPtyCursorLine > conPtyViewportTop + step) ? (conPtyCursorLine - step) : conPtyViewportTop;
                    } else if (cmd == L'B') {
                        size_t maxRow = conPtyViewportTop + static_cast<size_t>((std::max)(1, static_cast<int>(conPtyRows)) - 1);
                        conPtyCursorLine = (std::min)(maxRow, conPtyCursorLine + static_cast<size_t>(p1));
                        while (lines.size() <= conPtyCursorLine) lines.push_back({});
                    } else if (cmd == L'C') {
                        conPtyCursorCol += static_cast<size_t>(p1);
                    } else if (cmd == L'D') {
                        size_t step = static_cast<size_t>(p1);
                        conPtyCursorCol = (conPtyCursorCol > step) ? (conPtyCursorCol - step) : 0;
                    } else if (cmd == L'G') {
                        conPtyCursorCol = static_cast<size_t>(p1 - 1);
                    } else if (cmd == L'd') {
                        int maxRow0 = (std::max)(0, static_cast<int>(conPtyRows) - 1);
                        int row0 = (std::min)(maxRow0, p1 - 1);
                        conPtyCursorLine = conPtyViewportTop + static_cast<size_t>(row0);
                        while (lines.size() <= conPtyCursorLine) lines.push_back({});
                    } else if (cmd == L'H' || cmd == L'f') {
                        int maxRow0 = (std::max)(0, static_cast<int>(conPtyRows) - 1);
                        int row0 = (std::min)(maxRow0, p1 - 1);
                        conPtyCursorLine = conPtyViewportTop + static_cast<size_t>(row0);
                        while (lines.size() <= conPtyCursorLine) lines.push_back({});
                        conPtyCursorCol = static_cast<size_t>(p2 - 1);
                    }
                }
                i = j;
                continue;
            }
        }

        // Drop non-printable control characters (< 32), except \n, \r, \t, \b
        if (ch < 32 && ch != L'\n' && ch != L'\r' && ch != L'\t' && ch != L'\b') {
            continue;
        }

        if (ch == L'\r') {
            conPtyCursorCol = 0;
            continue;
        }

        if (ch == L'\n') {
            if (isConPty) {
                size_t bottomRow = conPtyViewportTop + static_cast<size_t>((std::max)(1, static_cast<int>(conPtyRows)) - 1);
                if (conPtyCursorLine >= bottomRow) {
                    conPtyViewportTop++;
                }
                conPtyCursorLine++;
                while (lines.size() <= conPtyCursorLine) {
                    lines.push_back({});
                }
            } else {
                lines.push_back({});
                conPtyCursorLine = lines.size() - 1;
            }
            conPtyCursorCol = 0;
            continue;
        }

        if (ch == L'\b') {
            size_t curL = getActiveLineIdx();
            if (isConPty || conPtyCursorCol < lines[curL].rawText.size()) {
                if (conPtyCursorCol > 0) conPtyCursorCol--;
            } else if (!lines[curL].rawText.empty()) {
                lines[curL].rawText.pop_back();
                if (!lines[curL].spans.empty() && !lines[curL].spans.back().text.empty()) {
                    lines[curL].spans.back().text.pop_back();
                    if (lines[curL].spans.back().text.empty()) {
                        lines[curL].spans.pop_back();
                    }
                }
                if (conPtyCursorCol > 0) conPtyCursorCol--;
            }
            continue;
        }

        // Add character at active cursor position (in-place overwrite supports live spinners cleanly)
        size_t curL = getActiveLineIdx();
        OverwriteLineChar(lines[curL], conPtyCursorCol, ch, activeColor, bold);
    }

    // Limit scrollback buffer to configured maxScrollbackLines
    const size_t maxLines = static_cast<size_t>((std::clamp)(maxScrollbackLines, 200, 20000));
    if (lines.size() > maxLines) {
        size_t excess = lines.size() - maxLines;
        lines.erase(lines.begin(), lines.begin() + excess);
        conPtyViewportTop = (conPtyViewportTop >= excess) ? (conPtyViewportTop - excess) : 0;
        conPtyCursorLine = (conPtyCursorLine >= excess) ? (conPtyCursorLine - excess) : 0;
        if (lastScannedLineIdx >= excess) {
            lastScannedLineIdx -= excess;
        } else {
            lastScannedLineIdx = 0;
        }
    }

    // Real-time Debugger Paused Location Interception (pdb & node inspect)
    if (shellType == TerminalShellType::DebugConsole && onDebugPaused && !lines.empty()) {
        size_t dbgStart = lastScannedLineIdx;
        if (dbgStart >= lines.size()) {
            dbgStart = lines.size() > 0 ? lines.size() - 1 : 0;
        }
        for (size_t li = dbgStart; li < lines.size(); ++li) {
            std::wstring pausedFile;
            int pausedLine1 = 0;
            if (TerminalPanel::ParseDebugPausedLine(lines[li].rawText, debugBackend, pausedFile, pausedLine1)) {
                onDebugPaused(pausedFile, pausedLine1);
            } else if (lines[li].rawText.find(L"The program finished") != std::wstring::npos) {
                if (onDebugResumed) onDebugResumed();
            }
        }
    }

    // Real-time Runtime Execution Error & Traceback Interception (Python, Node.js, PHP)
    if (onExecutionError && !lines.empty()) {
        size_t scanStart = lastScannedLineIdx;
        if (scanStart >= lines.size()) {
            scanStart = lines.size() > 0 ? lines.size() - 1 : 0;
        }
        for (size_t li = scanStart; li < lines.size(); ++li) {
            const std::wstring& raw = lines[li].rawText;

            // Check if a shell prompt arrived (e.g. "PS C:\...>", "$", ">")
            bool isPrompt = (raw.find(L"PS ") != std::wstring::npos && raw.find(L">") != std::wstring::npos) ||
                            (!raw.empty() && (raw.back() == L'>' || raw.back() == L'$')) ||
                            raw.find(L"> ") != std::wstring::npos;
            if (isPrompt) {
                pendingErrorFile.clear();
                pendingErrorLine = 0;
                pendingErrorToken.clear();
                if (!hadExecutionErrorInCurrentCommand && onClearRuntimeErrors) {
                    onClearRuntimeErrors();
                }
            }

            // 1. Python Traceback: File "...", line X
            size_t fp = raw.find(L"File \"");
            if (fp != std::wstring::npos) {
                size_t fStart = fp + 6;
                size_t fEnd = raw.find(L"\"", fStart);
                if (fEnd != std::wstring::npos) {
                    size_t lp = raw.find(L", line ", fEnd);
                    if (lp != std::wstring::npos) {
                        size_t numStart = lp + 7;
                        size_t numEnd = numStart;
                        while (numEnd < raw.length() && iswdigit(raw[numEnd])) numEnd++;
                        if (numEnd > numStart) {
                            pendingErrorFile = raw.substr(fStart, fEnd - fStart);
                            try { pendingErrorLine = std::stoi(raw.substr(numStart, numEnd - numStart)); } catch (...) {}
                            pendingErrorToken.clear();
                        }
                    }
                }
            } else if (pendingErrorLine > 0 && !raw.empty()) {
                if ((raw[0] == L' ' || raw[0] == L'\t') && raw.find(L"Error:") == std::wstring::npos && raw.find(L"Exception:") == std::wstring::npos && raw.find(L"error:") == std::wstring::npos) {
                    size_t ts = 0;
                    while (ts < raw.length() && (raw[ts] == L' ' || raw[ts] == L'\t')) ts++;
                    std::wstring candidate = raw.substr(ts);
                    while (!candidate.empty() && iswspace(candidate.back())) candidate.pop_back();

                    // Check if candidate is caret/tilde underline line (e.g. ^^^^^^^^^^)
                    bool isCaretOnly = true;
                    for (wchar_t ch : candidate) {
                        if (ch != L'^' && ch != L'~' && ch != L' ' && ch != L'\t') {
                            isCaretOnly = false;
                            break;
                        }
                    }
                    if (!isCaretOnly && !candidate.empty()) {
                        pendingErrorToken = candidate;
                    }
                } else if (raw.find(L"Error:") != std::wstring::npos || raw.find(L"Exception:") != std::wstring::npos || raw.find(L"error:") != std::wstring::npos) {
                    if (onExecutionError) {
                        onExecutionError(pendingErrorFile, pendingErrorLine, raw, pendingErrorToken);
                    }
                    hadExecutionErrorInCurrentCommand = true;
                    pendingErrorFile.clear();
                    pendingErrorLine = 0;
                    pendingErrorToken.clear();
                }
            }

            // 2. PHP Error: Fatal error: ... in C:\... on line X (or :X)
            if (raw.find(L"Fatal error:") != std::wstring::npos || raw.find(L"Parse error:") != std::wstring::npos) {
                size_t inPos = raw.find(L" in ");
                if (inPos != std::wstring::npos) {
                    size_t onLinePos = raw.find(L" on line ", inPos);
                    if (onLinePos != std::wstring::npos) {
                        std::wstring phpFile = raw.substr(inPos + 4, onLinePos - (inPos + 4));
                        size_t nStart = onLinePos + 9;
                        size_t nEnd = nStart;
                        while (nEnd < raw.length() && iswdigit(raw[nEnd])) nEnd++;
                        if (nEnd > nStart) {
                            int phpLine = std::stoi(raw.substr(nStart, nEnd - nStart));
                            std::wstring phpErr = raw.substr(0, inPos);
                            if (onExecutionError) {
                                onExecutionError(phpFile, phpLine, phpErr, L"");
                            }
                            hadExecutionErrorInCurrentCommand = true;
                        }
                    }
                }
            }

            // 3. Node.js Error: at ... (path:line:col) or ReferenceError / TypeError
            if (raw.find(L"ReferenceError:") != std::wstring::npos || raw.find(L"TypeError:") != std::wstring::npos || raw.find(L"SyntaxError:") != std::wstring::npos) {
                size_t atPos = raw.find(L" (");
                if (atPos != std::wstring::npos) {
                    size_t colon1 = raw.rfind(L':');
                    if (colon1 != std::wstring::npos) {
                        size_t colon2 = raw.rfind(L':', colon1 - 1);
                        if (colon2 != std::wstring::npos && colon2 > atPos + 2) {
                            std::wstring jsFile = raw.substr(atPos + 2, colon2 - (atPos + 2));
                            int jsLine = 0;
                            try { jsLine = std::stoi(raw.substr(colon2 + 1, colon1 - colon2 - 1)); } catch (...) {}
                            if (jsLine > 0 && onExecutionError) {
                                onExecutionError(jsFile, jsLine, raw.substr(0, atPos), L"");
                                hadExecutionErrorInCurrentCommand = true;
                            }
                        }
                    }
                }
            }
        }
    }

    // Real-time Compiler / Linter Problem Matcher (#30: MSVC, Clang, GCC, tsc, ESLint, PHPStan)
    if (!lines.empty()) {
        size_t pmStart = lastScannedLineIdx;
        if (pmStart >= lines.size()) {
            pmStart = lines.size() - 1;
        }
        for (size_t li = pmStart; li < lines.size(); ++li) {
            if (lines[li].hasProblemMatch) continue;
            phide::dev::ProblemMatch pm;
            if (phide::dev::ProblemMatcherEngine::ParseLine(lines[li].rawText, workingDir, problemMatcherState, pm)) {
                lines[li].hasProblemMatch = true;
                lines[li].problemFile = pm.filePath;
                lines[li].problemLine1 = pm.line1Based;
                lines[li].problemCol1 = pm.col1Based;
                lines[li].problemLinkStart = pm.linkStart;
                lines[li].problemLinkLen = pm.linkLength;
                if (onProblemMatched) {
                    onProblemMatched(pm);
                }
            }
        }
        lastScannedLineIdx = lines.size() > 0 ? lines.size() - 1 : 0;
    }

    UpdateCommandBlockTrackingLocked();

    if (onOutput) {
        onOutput();
    }
}

void TerminalTab::BeginCommandBlock(const std::wstring& cmd) {
    std::wstring trimmed = cmd;
    while (!trimmed.empty() && (trimmed.front() == L' ' || trimmed.front() == L'\t' || trimmed.front() == L'\r' || trimmed.front() == L'\n')) {
        trimmed.erase(trimmed.begin());
    }
    while (!trimmed.empty() && (trimmed.back() == L' ' || trimmed.back() == L'\t' || trimmed.back() == L'\r' || trimmed.back() == L'\n')) {
        trimmed.pop_back();
    }
    std::lock_guard<std::mutex> lock(bufferMutex);
    const uint64_t now = GetTickCount64();
    if (!commandBlocks.empty() && !commandBlocks.back().completed) {
        commandBlocks.back().completed = true;
        commandBlocks.back().endTick = now;
        commandBlocks.back().endLine = lines.empty() ? 0 : (lines.size() - 1);
        if (hadExecutionErrorInCurrentCommand) {
            commandBlocks.back().exitCode = 1;
        }
    }
    if (trimmed.empty()) return;
    TerminalCommandBlock blk;
    blk.startLine = isConPty ? conPtyCursorLine : (lines.empty() ? 0 : (lines.size() - 1));
    blk.endLine = blk.startLine;
    blk.startTick = now;
    blk.endTick = now;
    blk.exitCode = 0;
    blk.completed = false;
    blk.commandText = std::move(trimmed);
    commandBlocks.push_back(std::move(blk));
    if (commandBlocks.size() > 120) {
        commandBlocks.erase(commandBlocks.begin(), commandBlocks.begin() + (commandBlocks.size() - 120));
    }
}

void TerminalTab::UpdateCommandBlockTracking() {
    std::lock_guard<std::mutex> lock(bufferMutex);
    UpdateCommandBlockTrackingLocked();
}

void TerminalTab::UpdateCommandBlockTrackingLocked() {
    if (commandBlocks.empty() || lines.empty()) return;
    auto& blk = commandBlocks.back();
    blk.endLine = lines.size() - 1;
    if (hadExecutionErrorInCurrentCommand && blk.exitCode == 0) {
        blk.exitCode = 1;
    }
    for (size_t li = blk.startLine; li < lines.size(); ++li) {
        const std::wstring& r = lines[li].rawText;
        if (lines[li].hasProblemMatch) {
            blk.exitCode = 1;
        } else {
            size_t posExit = r.find(L"Exit Code:");
            if (posExit == std::wstring::npos) posExit = r.find(L"exit code ");
            if (posExit == std::wstring::npos) posExit = r.find(L"exited with code ");
            if (posExit != std::wstring::npos) {
                size_t p = posExit;
                while (p < r.size() && !iswdigit(r[p]) && r[p] != L'-') ++p;
                if (p < r.size()) {
                    try {
                        int code = std::stoi(r.substr(p));
                        if (code != 0) blk.exitCode = code;
                    } catch (...) {}
                }
            }
        }
    }
    if (!blk.completed && blk.endLine > blk.startLine) {
        const std::wstring& tail = lines.back().rawText;
        auto isPromptLine = [](const std::wstring& s) -> bool {
            if (s.empty()) return false;
            size_t len = s.size();
            while (len > 0 && s[len - 1] == L' ') --len;
            if (len == 0) return false;
            std::wstring sub = s.substr(0, len);
            if (sub.rfind(L"PS ", 0) == 0 && sub.back() == L'>') return true;
            if (sub.size() >= 4 && iswalpha(sub[0]) && sub[1] == L':' && (sub[2] == L'\\' || sub[2] == L'/') && sub.back() == L'>') return true;
            if ((sub.back() == L'$' || sub.back() == L'#') && sub.size() < 90 && sub.find(L'@') != std::wstring::npos) return true;
            return false;
        };
        if (isPromptLine(tail) && (lines.back().rawText.back() == L' ' || lines.back().rawText.back() == L'>')) {
            blk.completed = true;
            blk.endTick = GetTickCount64();
            if (blk.endLine > blk.startLine) blk.endLine -= 1;
        }
    }
}

void TerminalTab::RunGarbageCollection() {
    std::lock_guard<std::mutex> lock(bufferMutex);
    lines.shrink_to_fit();
    for (auto& l : lines) {
        l.spans.shrink_to_fit();
        l.rawText.shrink_to_fit();
        l.problemFile.shrink_to_fit();
    }
    if (!conPtyUseAltScreen && !conPtyAltSavedLines.empty()) {
        conPtyAltSavedLines.clear();
    }
    conPtyAltSavedLines.shrink_to_fit();
    if (commandHistory.size() > 200) {
        commandHistory.erase(commandHistory.begin(), commandHistory.begin() + (commandHistory.size() - 200));
    }
    commandHistory.shrink_to_fit();
    conPtyPendingUtf8.shrink_to_fit();
    conPtyPendingEsc.shrink_to_fit();
    currentInputLine.shrink_to_fit();
    lastErrorText.shrink_to_fit();
    pendingErrorFile.shrink_to_fit();
    pendingErrorToken.shrink_to_fit();
    if (splitTab) {
        splitTab->RunGarbageCollection();
    }
}

// =============================================================================
// TerminalPanel Implementation
// =============================================================================

TerminalPanel::TerminalPanel() = default;

TerminalPanel::~TerminalPanel() {
    m_isDestroying.store(true);
    if (m_runTracker) {
        std::lock_guard<std::mutex> lk(m_runTracker->mtx);
        m_runTracker->destroyed.store(true);
        m_runTracker->onChanged = nullptr;
        m_runTracker->runs.clear();
    }
    m_dap.onOutput = nullptr;
    m_dap.onPaused = nullptr;
    m_dap.onContinued = nullptr;
    m_dap.onStateChanged = nullptr;
    m_dap.onTerminated = nullptr;
    m_dap.StopSession();
    DiscardDeviceResources();
    CloseAllTabs();
}

void TerminalPanel::DiscardDeviceResources() {
    m_pCachedDebugRT = nullptr;
    m_pDbgToolbarBgBrush.Reset();
    m_pDbgStopBrush.Reset();
    m_pDbgRestartBrush.Reset();
    m_pDbgStepBrush.Reset();
    m_pDbgContinueBrush.Reset();
    m_pDbgPauseBrush.Reset();
    m_pDbgDimBrush.Reset();
    m_pDbgBgBrush.Reset();
    m_pDbgSecBgBrush.Reset();
    m_pDbgAccentBrush.Reset();
    m_pDbgGreenBrush.Reset();
    m_pDbgRedBrush.Reset();
    m_pDbgAmberBrush.Reset();
    m_pDbgCyanBrush.Reset();
    m_pDbgBtnBrush.Reset();
}

void TerminalPanel::EnsureDebugBrushes(ID2D1RenderTarget* pRT, const Theme& theme) {
    if (!pRT) return;
    const bool isDark = theme.IsDarkMode();
    if (m_pCachedDebugRT == pRT && m_cachedDebugDark == isDark && m_pDbgToolbarBgBrush) {
        return;
    }
    DiscardDeviceResources();
    m_pCachedDebugRT = pRT;
    m_cachedDebugDark = isDark;
    pRT->CreateSolidColorBrush(isDark ? D2D1::ColorF(0.12f, 0.12f, 0.14f, 0.90f) : D2D1::ColorF(0.88f, 0.88f, 0.92f, 0.90f), &m_pDbgToolbarBgBrush);
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.35f, 0.35f), &m_pDbgStopBrush);
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.82f, 0.25f), &m_pDbgRestartBrush);
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.35f, 0.75f, 0.98f), &m_pDbgStepBrush);
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.30f, 0.85f, 0.45f), &m_pDbgContinueBrush);
    pRT->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.72f, 0.22f), &m_pDbgPauseBrush);
    pRT->CreateSolidColorBrush(isDark ? D2D1::ColorF(0.45f, 0.47f, 0.52f, 0.55f) : D2D1::ColorF(0.55f, 0.57f, 0.62f, 0.55f), &m_pDbgDimBrush);
    pRT->CreateSolidColorBrush(isDark ? D2D1::ColorF(0.085f, 0.095f, 0.120f, 1.0f) : D2D1::ColorF(0.95f, 0.96f, 0.98f, 1.0f), &m_pDbgBgBrush);
    pRT->CreateSolidColorBrush(isDark ? D2D1::ColorF(0.125f, 0.140f, 0.175f, 1.0f) : D2D1::ColorF(0.90f, 0.92f, 0.95f, 1.0f), &m_pDbgSecBgBrush);
    pRT->CreateSolidColorBrush(isDark ? D2D1::ColorF(0.24f, 0.66f, 0.98f, 1.0f) : D2D1::ColorF(0.00f, 0.40f, 0.85f, 1.0f), &m_pDbgAccentBrush);
    pRT->CreateSolidColorBrush(isDark ? D2D1::ColorF(0.20f, 0.82f, 0.50f, 1.0f) : D2D1::ColorF(0.08f, 0.52f, 0.25f, 1.0f), &m_pDbgGreenBrush);
    pRT->CreateSolidColorBrush(isDark ? D2D1::ColorF(0.92f, 0.34f, 0.34f, 1.0f) : D2D1::ColorF(0.75f, 0.15f, 0.15f, 1.0f), &m_pDbgRedBrush);
    pRT->CreateSolidColorBrush(isDark ? D2D1::ColorF(0.95f, 0.74f, 0.22f, 1.0f) : D2D1::ColorF(0.72f, 0.42f, 0.02f, 1.0f), &m_pDbgAmberBrush);
    pRT->CreateSolidColorBrush(isDark ? D2D1::ColorF(0.45f, 0.82f, 0.96f, 1.0f) : D2D1::ColorF(0.02f, 0.42f, 0.68f, 1.0f), &m_pDbgCyanBrush);
    pRT->CreateSolidColorBrush(isDark ? D2D1::ColorF(0.18f, 0.20f, 0.25f, 1.0f) : D2D1::ColorF(0.84f, 0.87f, 0.92f, 1.0f), &m_pDbgBtnBrush);
}

void TerminalPanel::SetBreakpointsSnapshot(const std::vector<phide::dev::DapBreakpoint>& bps) {
    m_activeDapBreakpoints = bps;
    if (m_useDapBackend && m_dap.IsRunning()) {
        m_dap.UpdateBreakpoints(bps);
    }
}

void TerminalPanel::Open(const std::wstring& workingDir) {
    m_isOpen = true;
    m_defaultWorkingDir = workingDir;
    if (m_height < 320.0f) {
        m_height = 360.0f; // Tall default size matching Image 1
    }
    if (m_availableProfiles.empty()) {
        RebuildAvailableProfiles();
    }
    if (m_tabs.empty()) {
        NewTab(TerminalShellType::PowerShell, workingDir);
    }

    // Ensure dedicated un-Xable "Git Logs" tab exists (Image 3)
    bool hasGitLogTab = false;
    for (auto& t : m_tabs) {
        if (t && (t->title == L"Git Logs" || t->title == L"Git")) {
            hasGitLogTab = true;
            t->title = L"Git Logs";
            t->canClose = false;
            break;
        }
    }
    if (!hasGitLogTab) {
        auto gitTab = std::make_unique<TerminalTab>();
        gitTab->shellType = TerminalShellType::PowerShell;
        gitTab->title = L"Git Logs";
        gitTab->canClose = false;
        gitTab->isServerTab = true;
        gitTab->workingDir = m_defaultWorkingDir;
        gitTab->isAlive = false;

        auto lines = GitLogManager::Instance().GetLogLines();
        for (const auto& lineStr : lines) {
            TerminalLine tl;
            tl.rawText = lineStr;
            D2D1_COLOR_F color = D2D1::ColorF(0.85f, 0.85f, 0.88f, 1.0f);
            if (lineStr.find(L" [info] >") != std::wstring::npos) {
                color = D2D1::ColorF(0.40f, 0.80f, 1.0f, 1.0f);
            } else if (lineStr.find(L"fatal:") != std::wstring::npos || lineStr.find(L"error:") != std::wstring::npos) {
                color = D2D1::ColorF(0.95f, 0.35f, 0.35f, 1.0f);
            } else if (lineStr.find(L"warning:") != std::wstring::npos) {
                color = D2D1::ColorF(0.95f, 0.75f, 0.25f, 1.0f);
            }
            tl.spans.push_back({ lineStr, color, false });
            gitTab->lines.push_back(std::move(tl));
        }
        m_tabs.push_back(std::move(gitTab));
    }
}

void TerminalPanel::Close() noexcept {
    m_isOpen = false;
    CloseMenus();
}

void TerminalPanel::Toggle(const std::wstring& workingDir) {
    if (m_isOpen) {
        Close();
    } else {
        Open(workingDir);
    }
}

void TerminalPanel::SetHeight(float h) noexcept {
    m_height = (std::max)(100.0f, (std::min)(800.0f, h));
}

void TerminalPanel::SetScrollbackLines(int lines) noexcept {
    m_scrollbackLines = (std::clamp)(lines, 200, 20000);
    std::lock_guard<std::recursive_mutex> lock(m_tabsMutex);
    for (auto& t : m_tabs) {
        if (!t) continue;
        t->maxScrollbackLines = m_scrollbackLines;
        if (t->splitTab) t->splitTab->maxScrollbackLines = m_scrollbackLines;
    }
}

void TerminalPanel::RebuildAvailableProfiles() {
    m_availableProfiles = DetectAvailableShells();
    for (const auto& cp : m_customProfiles) {
        m_availableProfiles.push_back(cp);
    }
}

void TerminalPanel::AddCustomProfile(const TerminalProfileDef& profile) {
    if (profile.name.empty() || profile.exePath.empty()) return;
    for (auto& existing : m_customProfiles) {
        if (existing.name == profile.name) {
            existing = profile;
            RebuildAvailableProfiles();
            return;
        }
    }
    if (m_customProfiles.size() < 32) {
        m_customProfiles.push_back(profile);
    }
    RebuildAvailableProfiles();
}

void TerminalPanel::NewTabFromProfileIndex(size_t profileIdx, const std::wstring& workingDir) {
    if (m_availableProfiles.empty()) {
        RebuildAvailableProfiles();
    }
    if (profileIdx >= m_availableProfiles.size()) return;
    const auto& prof = m_availableProfiles[profileIdx];
    if (prof.type != TerminalShellType::Custom) {
        NewTab(prof.type, workingDir);
        return;
    }
    std::wstring cmd = L"\"" + prof.exePath + L"\"";
    if (!prof.args.empty()) {
        cmd += L" " + prof.args;
    }
    auto tab = std::make_unique<TerminalTab>();
    tab->shellType = TerminalShellType::Custom;
    tab->title = prof.name;
    tab->customCommand = cmd;
    tab->workingDir = workingDir.empty() ? m_defaultWorkingDir : workingDir;
    tab->isConPty = m_useConPtyForShells;
    tab->maxScrollbackLines = m_scrollbackLines;
    tab->onOutput = m_outputCallback;
    tab->onExecutionError = m_onExecutionError;
    tab->onClearRuntimeErrors = m_onClearRuntimeErrors;
    tab->onProblemMatched = m_onProblemMatched;
    StartShellProcess(*tab);
    std::lock_guard<std::recursive_mutex> lock(m_tabsMutex);
    m_tabs.push_back(std::move(tab));
    m_activeTabIdx = static_cast<int>(m_tabs.size() - 1);
}

void TerminalPanel::SetFindQuery(const std::wstring& q) {
    m_findQuery = (q.size() > 256) ? q.substr(0, 256) : q;
    m_findMatches.clear();
    m_findMatchIdx = -1;
    if (m_findQuery.empty()) return;

    TerminalTab* tab = GetActiveTab();
    if (!tab) return;

    std::wstring needle = m_findQuery;
    if (!m_findCaseSensitive) {
        for (wchar_t& ch : needle) ch = static_cast<wchar_t>(towlower(ch));
    }

    {
        std::lock_guard<std::mutex> bufLock(tab->bufferMutex);
        for (size_t li = 0; li < tab->lines.size(); ++li) {
            std::wstring hay = tab->lines[li].rawText;
            if (!m_findCaseSensitive) {
                for (wchar_t& ch : hay) ch = static_cast<wchar_t>(towlower(ch));
            }
            size_t pos = 0;
            while ((pos = hay.find(needle, pos)) != std::wstring::npos) {
                m_findMatches.push_back({ static_cast<int>(li), pos, needle.size() });
                if (m_findMatches.size() >= 2000) break;
                pos += needle.size();
            }
            if (m_findMatches.size() >= 2000) break;
        }
    }

    if (!m_findMatches.empty()) {
        m_findMatchIdx = 0;
        StepFindMatch(0);
    }
}

void TerminalPanel::StepFindMatch(int delta) {
    if (m_findMatches.empty()) {
        m_findMatchIdx = -1;
        return;
    }
    const int n = static_cast<int>(m_findMatches.size());
    if (m_findMatchIdx < 0 || m_findMatchIdx >= n) {
        m_findMatchIdx = 0;
    } else if (delta != 0) {
        m_findMatchIdx = ((m_findMatchIdx + delta) % n + n) % n;
    }
    TerminalTab* tab = GetActiveTab();
    if (!tab) return;
    std::lock_guard<std::mutex> bufLock(tab->bufferMutex);
    const int totalLines = static_cast<int>(tab->lines.size());
    const int targetLine = m_findMatches[static_cast<size_t>(m_findMatchIdx)].line;
    if (totalLines > 0) {
        // Bring matched line roughly into view by adjusting scrollOffsetLines from bottom
        int distFromBottom = (totalLines - 1) - targetLine;
        tab->scrollOffsetLines = (std::max)(0, distFromBottom - 4);
    }
}

void TerminalPanel::StartTabRename(int tabIdx) {
    std::lock_guard<std::recursive_mutex> lock(m_tabsMutex);
    if (tabIdx < 0 || tabIdx >= static_cast<int>(m_tabs.size()) || !m_tabs[tabIdx]) return;
    m_renamingTabIdx = tabIdx;
    m_renameBuffer = m_tabs[tabIdx]->title;
}

void TerminalPanel::CommitTabRename() {
    std::lock_guard<std::recursive_mutex> lock(m_tabsMutex);
    if (m_renamingTabIdx >= 0 && m_renamingTabIdx < static_cast<int>(m_tabs.size()) && m_tabs[m_renamingTabIdx]) {
        std::wstring trimmed = m_renameBuffer;
        while (!trimmed.empty() && iswspace(trimmed.front())) trimmed.erase(trimmed.begin());
        while (!trimmed.empty() && iswspace(trimmed.back())) trimmed.pop_back();
        if (!trimmed.empty()) {
            if (trimmed.size() > 48) trimmed.resize(48);
            m_tabs[m_renamingTabIdx]->title = trimmed;
            m_tabs[m_renamingTabIdx]->hasCustomTitle = true;
        }
    }
    m_renamingTabIdx = -1;
    m_renameBuffer.clear();
}

bool TerminalPanel::ParseArbitraryFileLineCol(const std::wstring& text,
                                              const std::wstring& workingDir,
                                              std::wstring& outFile,
                                              int& outLine1,
                                              int& outCol1,
                                              size_t& outStart,
                                              size_t& outLen) {
    outFile.clear();
    outLine1 = 1;
    outCol1 = 1;
    outStart = 0;
    outLen = 0;
    if (text.size() < 4 || text.size() > 2048) return false;

    auto isPathChar = [](wchar_t c) {
        return iswalnum(c) || c == L'_' || c == L'-' || c == L'.' || c == L'/' || c == L'\\';
    };

    // Match path:line[:col] or path(line[,col])
    for (size_t i = 0; i + 2 < text.size(); ++i) {
        if (text[i] != L':' && text[i] != L'(') continue;
        // Skip URL scheme "http://", "https://", "ws://"
        if (text[i] == L':' && i + 2 < text.size() && text[i + 1] == L'/' && text[i + 2] == L'/') continue;
        // Skip Windows drive colon "C:\" or "C:/"
        if (text[i] == L':' && i >= 1 && iswalpha(text[i - 1]) &&
            (i == 1 || !isPathChar(text[i - 2])) &&
            i + 1 < text.size() && (text[i + 1] == L'\\' || text[i + 1] == L'/')) {
            continue;
        }

        size_t numStart = i + 1;
        if (numStart >= text.size() || !iswdigit(text[numStart])) continue;
        size_t numEnd = numStart;
        while (numEnd < text.size() && iswdigit(text[numEnd])) numEnd++;

        int lineVal = 0;
        try { lineVal = std::stoi(text.substr(numStart, numEnd - numStart)); } catch (...) { lineVal = 0; }
        if (lineVal <= 0 || lineVal > 5000000) continue;

        int colVal = 1;
        size_t linkEnd = numEnd;
        if (text[i] == L':') {
            if (numEnd < text.size() && text[numEnd] == L':' &&
                numEnd + 1 < text.size() && iswdigit(text[numEnd + 1])) {
                size_t colStart = numEnd + 1;
                size_t colEnd = colStart;
                while (colEnd < text.size() && iswdigit(text[colEnd])) colEnd++;
                try { colVal = (std::max)(1, std::stoi(text.substr(colStart, colEnd - colStart))); } catch (...) {}
                linkEnd = colEnd;
            }
        } else { // '('
            size_t cur = numEnd;
            if (cur < text.size() && text[cur] == L',' && cur + 1 < text.size() && iswdigit(text[cur + 1])) {
                size_t colStart = cur + 1;
                size_t colEnd = colStart;
                while (colEnd < text.size() && iswdigit(text[colEnd])) colEnd++;
                try { colVal = (std::max)(1, std::stoi(text.substr(colStart, colEnd - colStart))); } catch (...) {}
                cur = colEnd;
            }
            if (cur < text.size() && text[cur] == L')') {
                linkEnd = cur + 1;
            } else {
                continue;
            }
        }

        // Walk backwards to capture file path token
        size_t pStart = i;
        while (pStart > 0) {
            wchar_t prev = text[pStart - 1];
            if (isPathChar(prev)) {
                pStart--;
            } else if (prev == L':' && pStart >= 2 && iswalpha(text[pStart - 2]) &&
                       (pStart == 2 || !isPathChar(text[pStart - 3])) &&
                       (text[pStart] == L'\\' || text[pStart] == L'/')) {
                pStart -= 2;
                break;
            } else {
                break;
            }
        }
        if (pStart >= i) continue;
        std::wstring cand = text.substr(pStart, i - pStart);
        // Must contain a file extension dot or path separator (avoids matching timestamps like 12:34:56)
        size_t dotPos = cand.rfind(L'.');
        bool hasSep = (cand.find(L'/') != std::wstring::npos || cand.find(L'\\') != std::wstring::npos);
        if (dotPos == std::wstring::npos || dotPos == 0 || dotPos + 1 >= cand.size()) continue;
        // Require extension to be alphabetic/alnum (1..10 chars) and not purely numeric (like v1.2:80)
        std::wstring ext = cand.substr(dotPos + 1);
        if (ext.size() > 10) continue;
        bool hasAlpha = false;
        for (wchar_t ec : ext) {
            if (iswalpha(ec)) { hasAlpha = true; break; }
        }
        if (!hasAlpha && !hasSep) continue;

        std::filesystem::path fp(cand);
        if (fp.is_relative() && !workingDir.empty()) {
            fp = std::filesystem::path(workingDir) / fp;
        }
        std::error_code ec;
        std::wstring resolved = fp.lexically_normal().wstring();
        if (!resolved.empty() && resolved.rfind(L"file:", 0) != 0) {
            // If file exists on disk OR looks clearly like a project path with extension, accept it
            if (std::filesystem::exists(fp, ec) && !std::filesystem::is_directory(fp, ec)) {
                outFile = resolved;
                outLine1 = lineVal;
                outCol1 = colVal;
                outStart = pStart;
                outLen = linkEnd - pStart;
                return true;
            }
            if (hasSep && ext.size() >= 1 && ext.size() <= 8) {
                outFile = resolved;
                outLine1 = lineVal;
                outCol1 = colVal;
                outStart = pStart;
                outLen = linkEnd - pStart;
                return true;
            }
        }
    }
    return false;
}

std::vector<wchar_t> TerminalPanel::BuildTabEnvBlock() const {
    std::vector<std::pair<std::wstring, std::wstring>> vars;
    auto setVar = [&vars](const std::wstring& key, const std::wstring& val) {
        if (key.empty()) return;
        for (auto& kv : vars) {
            if (_wcsicmp(kv.first.c_str(), key.c_str()) == 0) {
                kv.second = val;
                return;
            }
        }
        vars.emplace_back(key, val);
    };

    LPWCH rawEnv = GetEnvironmentStringsW();
    if (rawEnv) {
        for (LPWCH p = rawEnv; *p != L'\0'; ) {
            std::wstring entry(p);
            size_t len = entry.size() + 1;
            p += len;
            size_t eq = entry.find(L'=');
            if (eq == std::wstring::npos || eq == 0) continue;
            std::wstring k = entry.substr(0, eq);
            std::wstring v = entry.substr(eq + 1);
            if (_wcsicmp(k.c_str(), L"NODE_OPTIONS") == 0 ||
                _wcsicmp(k.c_str(), L"VSCODE_PID") == 0 ||
                _wcsicmp(k.c_str(), L"ELECTRON_RUN_AS_NODE") == 0) {
                continue;
            }
            vars.emplace_back(std::move(k), std::move(v));
        }
        FreeEnvironmentStringsW(rawEnv);
    }

    setVar(L"TERM", L"xterm-256color");
    setVar(L"COLORTERM", L"truecolor");

    // Auto-activate workspace Python virtual environment (.venv / venv / env) on PATH & VIRTUAL_ENV
    {
        std::wstring venvSearchRoot = !m_envWorkspaceDir.empty()
            ? StripExtendedPathPrefix(m_envWorkspaceDir)
            : StripExtendedPathPrefix(m_defaultWorkingDir);
        if (!venvSearchRoot.empty()) {
            std::error_code ecVenv;
            std::filesystem::path wsRootFs(venvSearchRoot);
            for (const wchar_t* vname : { L".venv", L"venv", L"env", L".env" }) {
                std::filesystem::path venvDir = wsRootFs / vname;
                std::filesystem::path scriptsDir = venvDir / L"Scripts";
                if (std::filesystem::is_directory(scriptsDir, ecVenv) &&
                    std::filesystem::exists(scriptsDir / L"python.exe", ecVenv)) {
                    setVar(L"VIRTUAL_ENV", venvDir.wstring());
                    vars.erase(std::remove_if(vars.begin(), vars.end(), [](const auto& kv) {
                        return _wcsicmp(kv.first.c_str(), L"PYTHONHOME") == 0;
                    }), vars.end());
                    bool updatedPath = false;
                    for (auto& kv : vars) {
                        if (_wcsicmp(kv.first.c_str(), L"PATH") == 0) {
                            std::wstring sDirW = scriptsDir.wstring();
                            if (kv.second.rfind(sDirW, 0) != 0) {
                                kv.second = sDirW + L";" + kv.second;
                            }
                            updatedPath = true;
                            break;
                        }
                    }
                    if (!updatedPath) {
                        setVar(L"PATH", scriptsDir.wstring());
                    }
                    break;
                }
            }
        }
    }

    // Parse workspace .env (capped at 256 KB & 200 entries)
    if (!m_envWorkspaceDir.empty()) {
        std::filesystem::path envPath = std::filesystem::path(StripExtendedPathPrefix(m_envWorkspaceDir)) / L".env";
        std::error_code ec;
        if (std::filesystem::exists(envPath, ec) && std::filesystem::is_regular_file(envPath, ec)) {
            uintmax_t sz = std::filesystem::file_size(envPath, ec);
            if (!ec && sz > 0 && sz <= 262144) {
                std::ifstream ifs(envPath, std::ios::binary);
                if (ifs.is_open()) {
                    std::string line;
                    int added = 0;
                    while (std::getline(ifs, line) && added < 200) {
                        if (!line.empty() && line.back() == '\r') line.pop_back();
                        size_t s = line.find_first_not_of(" \t");
                        if (s == std::string::npos || line[s] == '#') continue;
                        if (line.compare(s, 7, "export ") == 0) {
                            s += 7;
                            s = line.find_first_not_of(" \t", s);
                            if (s == std::string::npos) continue;
                        }
                        size_t eq = line.find('=', s);
                        if (eq == std::string::npos || eq == s) continue;
                        std::string k = line.substr(s, eq - s);
                        while (!k.empty() && (k.back() == ' ' || k.back() == '\t')) k.pop_back();
                        std::string v = line.substr(eq + 1);
                        size_t vs = v.find_first_not_of(" \t");
                        v = (vs == std::string::npos) ? "" : v.substr(vs);
                        while (!v.empty() && (v.back() == ' ' || v.back() == '\t')) v.pop_back();
                        if (v.size() >= 2 && ((v.front() == '"' && v.back() == '"') || (v.front() == '\'' && v.back() == '\''))) {
                            v = v.substr(1, v.size() - 2);
                        }
                        auto toW = [](const std::string& u) -> std::wstring {
                            if (u.empty()) return L"";
                            int wn = MultiByteToWideChar(CP_UTF8, 0, u.data(), static_cast<int>(u.size()), nullptr, 0);
                            if (wn <= 0) return L"";
                            std::wstring w(wn, L'\0');
                            MultiByteToWideChar(CP_UTF8, 0, u.data(), static_cast<int>(u.size()), w.data(), wn);
                            return w;
                        };
                        setVar(toW(k), toW(v));
                        added++;
                    }
                }
            }
        }
    }

    if (!m_envHttpProxy.empty()) {
        setVar(L"HTTP_PROXY", m_envHttpProxy);
        setVar(L"http_proxy", m_envHttpProxy);
    }
    if (!m_envHttpsProxy.empty()) {
        setVar(L"HTTPS_PROXY", m_envHttpsProxy);
        setVar(L"https_proxy", m_envHttpsProxy);
    }

    std::vector<wchar_t> block;
    block.reserve(16384);
    for (const auto& kv : vars) {
        std::wstring entry = kv.first + L"=" + kv.second;
        block.insert(block.end(), entry.begin(), entry.end());
        block.push_back(L'\0');
    }
    block.push_back(L'\0');
    return block;
}

void TerminalPanel::NewTab(TerminalShellType shell, const std::wstring& workingDir) {
    auto tab = std::make_unique<TerminalTab>();
    tab->shellType = shell;
    tab->workingDir = workingDir.empty() ? m_defaultWorkingDir : workingDir;
    tab->maxScrollbackLines = m_scrollbackLines;

    size_t shellCount = 0;
    for (const auto& t : m_tabs) {
        if (t && !t->isServerTab && t->title != L"Git Logs" && !t->isGitHubLoginTab) {
            shellCount++;
        }
    }
    size_t count = shellCount + 1;
    std::wstring shellName = L"powershell";
    if (shell == TerminalShellType::Cmd) shellName = L"cmd";
    else if (shell == TerminalShellType::GitBash) shellName = L"bash";
    else if (shell == TerminalShellType::Node) shellName = L"node";
    else if (shell == TerminalShellType::Python) shellName = L"python";

    tab->title = std::to_wstring(count) + L": " + shellName;
    if (m_useConPtyForShells &&
        (shell == TerminalShellType::PowerShell || shell == TerminalShellType::Cmd ||
         shell == TerminalShellType::GitBash || shell == TerminalShellType::Node ||
         shell == TerminalShellType::Python)) {
        tab->isConPty = true;
    }
    tab->onOutput = m_outputCallback;
    tab->onExecutionError = m_onExecutionError;
    tab->onClearRuntimeErrors = m_onClearRuntimeErrors;
    tab->onProblemMatched = m_onProblemMatched;

    StartShellProcess(*tab);
    m_tabs.push_back(std::move(tab));
    m_activeTabIdx = static_cast<int>(m_tabs.size() - 1);
}

void TerminalPanel::NewRemoteCommandTab(const std::wstring& title, const std::wstring& commandLine, const std::wstring& workingDir, bool useConPty) {
    m_isOpen = true;
    auto tab = std::make_unique<TerminalTab>();
    tab->shellType = TerminalShellType::Custom;
    tab->title = title.empty() ? L"Remote SSH" : title;
    tab->customCommand = commandLine;
    tab->workingDir = workingDir.empty() ? m_defaultWorkingDir : workingDir;
    tab->isConPty = useConPty;
    tab->onOutput = m_outputCallback;
    tab->onExecutionError = m_onExecutionError;
    tab->onClearRuntimeErrors = m_onClearRuntimeErrors;
    tab->onProblemMatched = m_onProblemMatched;

    if (!commandLine.empty()) {
        int u8Len = WideCharToMultiByte(CP_UTF8, 0, commandLine.c_str(), -1, nullptr, 0, nullptr, nullptr);
        std::string cmdUtf8 = (u8Len > 1) ? std::string(u8Len - 1, '\0') : std::string();
        if (u8Len > 1) {
            WideCharToMultiByte(CP_UTF8, 0, commandLine.c_str(), -1, cmdUtf8.data(), u8Len, nullptr, nullptr);
        }
        std::string banner = "> " + cmdUtf8 + "\r\nConnecting...\r\n";
        tab->AppendOutput(banner.data(), banner.size(), false, true);
    }

    StartShellProcess(*tab);
    std::lock_guard<std::recursive_mutex> lock(m_tabsMutex);
    m_tabs.push_back(std::move(tab));
    m_activeTabIdx = static_cast<int>(m_tabs.size() - 1);
}

void TerminalPanel::CloseTab(size_t index) {
    std::wstring associatedPath;
    bool isServer = false;
    DWORD closedPid = 0;
    std::unique_ptr<TerminalTab> tabToClose;
    {
        std::lock_guard<std::recursive_mutex> tabsLock(m_tabsMutex);
        if (index >= m_tabs.size()) return;
        if (!m_tabs[index]->canClose) return; // Un-Xable tabs cannot be closed
        associatedPath = m_tabs[index]->associatedFilePath;
        isServer = (m_tabs[index]->shellType == TerminalShellType::LiveServer || m_tabs[index]->isServerTab);
        closedPid = m_tabs[index]->processId;

        tabToClose = std::move(m_tabs[index]);
        m_tabs.erase(m_tabs.begin() + index);
        m_tabs.shrink_to_fit();

        if (m_tabs.empty()) {
            m_isOpen = false;
            m_activeTabIdx = 0;
        } else if (m_activeTabIdx >= static_cast<int>(m_tabs.size())) {
            m_activeTabIdx = static_cast<int>(m_tabs.size() - 1);
        }
    }

    if (closedPid != 0) {
        ClearRunsForShellPid(closedPid);
    }

    // Terminate processes, pipes, and threads in background worker so UI thread NEVER freezes
    if (tabToClose) {
        std::thread([t = std::move(tabToClose)]() mutable {
            if (t) t->Terminate();
        }).detach();
    }

    if (isServer && !associatedPath.empty() && m_onLiveServerTabClosed) {
        m_onLiveServerTabClosed(associatedPath);
    }
}

bool TerminalPanel::CloseTabByAssociatedFile(const std::wstring& filePath) {
    if (filePath.empty()) return false;
    std::unique_ptr<TerminalTab> tabToClose;
    {
        std::lock_guard<std::recursive_mutex> tabsLock(m_tabsMutex);
        for (size_t i = 0; i < m_tabs.size(); ++i) {
            if ((m_tabs[i]->shellType == TerminalShellType::LiveServer || m_tabs[i]->isServerTab) &&
                _wcsicmp(m_tabs[i]->associatedFilePath.c_str(), filePath.c_str()) == 0) {
                tabToClose = std::move(m_tabs[i]);
                m_tabs.erase(m_tabs.begin() + i);
                m_tabs.shrink_to_fit();
                if (m_tabs.empty()) {
                    m_isOpen = false;
                    m_activeTabIdx = 0;
                } else if (m_activeTabIdx >= static_cast<int>(m_tabs.size())) {
                    m_activeTabIdx = static_cast<int>(m_tabs.size() - 1);
                }
                break;
            }
        }
    }
    if (tabToClose) {
        std::thread([t = std::move(tabToClose)]() mutable {
            if (t) t->Terminate();
        }).detach();
        return true;
    }
    return false;
}

void TerminalPanel::CloseAllTabs() {
    if (m_runTracker) {
        std::lock_guard<std::mutex> lk(m_runTracker->mtx);
        m_runTracker->runs.clear();
    }
    std::vector<std::unique_ptr<TerminalTab>> tabsToClose;
    {
        std::lock_guard<std::recursive_mutex> tabsLock(m_tabsMutex);
        tabsToClose = std::move(m_tabs);
        m_tabs.clear();
        m_tabs.shrink_to_fit();
        m_isOpen = false;
        m_activeTabIdx = 0;
        CloseMenus();
    }
    if (!tabsToClose.empty()) {
        std::thread([list = std::move(tabsToClose)]() mutable {
            for (auto& tab : list) {
                if (tab) tab->Terminate();
            }
        }).detach();
    }
}

void TerminalPanel::RunGarbageCollection() {
    std::lock_guard<std::recursive_mutex> lock(m_tabsMutex);
    m_tabs.shrink_to_fit();
    for (auto& tab : m_tabs) {
        if (tab) {
            tab->RunGarbageCollection();
        }
    }
    m_availableProfiles.shrink_to_fit();
    m_visibleUrls.shrink_to_fit();
    m_visibleProblemLinks.shrink_to_fit();
    m_debugStackHits.shrink_to_fit();
    m_debugVarHits.shrink_to_fit();
    m_debugWatchDelHits.shrink_to_fit();
    m_debugBpHits.shrink_to_fit();
    m_optionsItemBounds.shrink_to_fit();
    m_engineSubmenuItemBounds.shrink_to_fit();
    m_viewModeSubmenuItemBounds.shrink_to_fit();
    m_moveToSubmenuItemBounds.shrink_to_fit();
    m_resizeSubmenuItemBounds.shrink_to_fit();
}

void TerminalPanel::SetActiveTabIdx(int idx) noexcept {
    if (idx >= 0 && idx < static_cast<int>(m_tabs.size())) {
        m_activeTabIdx = idx;
    }
}

TerminalTab* TerminalPanel::GetActiveTab() {
    if (m_activeTabIdx >= 0 && m_activeTabIdx < static_cast<int>(m_tabs.size())) {
        auto* primary = m_tabs[m_activeTabIdx].get();
        if (primary && primary->splitTab && primary->activeSplitIndex == 1) {
            return primary->splitTab.get();
        }
        return primary;
    }
    return nullptr;
}

TerminalShellType TerminalPanel::GetActiveShellType() const noexcept {
    const TerminalTab* current = nullptr;
    if (m_activeTabIdx >= 0 && m_activeTabIdx < static_cast<int>(m_tabs.size())) {
        const auto* primary = m_tabs[m_activeTabIdx].get();
        if (primary) {
            current = (primary->splitTab && primary->activeSplitIndex == 1) ? primary->splitTab.get() : primary;
        }
    }
    if (current && !current->isServerTab && current->title != L"Git Logs" && !current->isGitHubLoginTab) {
        return current->shellType;
    }
    for (const auto& t : m_tabs) {
        if (t && !t->isServerTab && t->title != L"Git Logs" && !t->isGitHubLoginTab) {
            return t->shellType;
        }
    }
    if (m_defaultShellProfile == 1) return TerminalShellType::Cmd;
    if (m_defaultShellProfile == 2) return TerminalShellType::GitBash;
    if (m_defaultShellProfile == 3) return TerminalShellType::Node;
    if (m_defaultShellProfile == 4) return TerminalShellType::Python;
    return TerminalShellType::PowerShell;
}

bool TerminalPanel::IsActiveTabSplit() const noexcept {
    if (m_activeTabIdx >= 0 && m_activeTabIdx < static_cast<int>(m_tabs.size())) {
        return m_tabs[m_activeTabIdx] && m_tabs[m_activeTabIdx]->splitTab != nullptr;
    }
    return false;
}

void TerminalPanel::SplitActiveTab(std::optional<TerminalShellType> shell) {
    if (m_activeTabIdx < 0 || m_activeTabIdx >= static_cast<int>(m_tabs.size())) return;
    auto& primary = m_tabs[m_activeTabIdx];
    if (!primary) return;

    if (primary->splitTab) {
        // Already split - close split pane
        CloseSplitPane(static_cast<size_t>(m_activeTabIdx));
        return;
    }

    TerminalShellType splitShell = shell.value_or(primary->shellType);
    auto split = std::make_unique<TerminalTab>();
    split->shellType = splitShell;
    split->workingDir = primary->workingDir.empty() ? m_defaultWorkingDir : primary->workingDir;
    std::wstring shellName = L"powershell";
    if (splitShell == TerminalShellType::Cmd) shellName = L"cmd";
    else if (splitShell == TerminalShellType::GitBash) shellName = L"bash";
    else if (splitShell == TerminalShellType::Node) shellName = L"node";
    else if (splitShell == TerminalShellType::Python) shellName = L"python";
    split->title = primary->title + L" (split: " + shellName + L")";
    if (m_useConPtyForShells &&
        (splitShell == TerminalShellType::PowerShell || splitShell == TerminalShellType::Cmd ||
         splitShell == TerminalShellType::GitBash || splitShell == TerminalShellType::Node ||
         splitShell == TerminalShellType::Python)) {
        split->isConPty = true;
    }
    split->maxScrollbackLines = m_scrollbackLines;
    split->onOutput = m_outputCallback;
    split->onExecutionError = m_onExecutionError;
    split->onClearRuntimeErrors = m_onClearRuntimeErrors;
    split->onProblemMatched = m_onProblemMatched;

    StartShellProcess(*split);
    primary->splitTab = std::move(split);
    primary->splitRatio = 0.5f;
    primary->activeSplitIndex = 1; // Focus right split pane
}

void TerminalPanel::CloseSplitPane(size_t tabIdx) {
    if (tabIdx >= m_tabs.size()) return;
    auto& tab = m_tabs[tabIdx];
    if (tab && tab->splitTab) {
        tab->splitTab->Terminate();
        tab->splitTab.reset();
        tab->activeSplitIndex = 0;
    }
}

void TerminalPanel::SetWorkingDir(const std::wstring& dir) {
    std::wstring cleanDir = StripExtendedPathPrefix(dir);
    m_defaultWorkingDir = cleanDir;
    if (cleanDir.empty()) return;

    std::error_code ec;
    if (!std::filesystem::exists(cleanDir, ec)) return;

    std::lock_guard<std::recursive_mutex> tabsLock(m_tabsMutex);
    for (auto& tab : m_tabs) {
        if (!tab) continue;
        if (tab->isServerTab || tab->isGitHubLoginTab || tab->shellType == TerminalShellType::DebugConsole ||
            tab->shellType == TerminalShellType::Custom) {
            continue;
        }
        if (tab->workingDir == cleanDir) continue;
        tab->workingDir = cleanDir;
        if (tab->isAlive.load() && tab->hStdinWrite && tab->currentInputLine.empty()) {
            const wchar_t* nl = tab->isConPty ? L"\r" : L"\n";
            std::wstring cdCmd;
            if (tab->shellType == TerminalShellType::PowerShell) {
                cdCmd = L"Set-Location -LiteralPath '" + EscapePowerShellSingleQuoted(cleanDir) + L"'" + nl;
            } else if (tab->shellType == TerminalShellType::Cmd) {
                cdCmd = L"cd /d \"" + cleanDir + L"\"" + nl;
            } else if (tab->shellType == TerminalShellType::GitBash) {
                cdCmd = L"cd '" + EscapeBashSingleQuoted(cleanDir) + L"'" + nl;
            }
            if (!cdCmd.empty()) {
                std::string utf8 = WideToUtf8Terminal(cdCmd);
                if (!utf8.empty()) {
                    tab->SendInput(utf8);
                }
            }
        }
    }
}

void TerminalPanel::StartShellProcess(TerminalTab& tab) {
    if (tab.shellType == TerminalShellType::DebugConsole &&
        (tab.isIdleDebugConsole || tab.debugBackend == DebugBackend::None)) {
        tab.isAlive = false;
        return;
    }
    if (tab.shellType == TerminalShellType::LiveServer) {
        tab.isAlive = true;
        return;
    }
    if (tab.shellType == TerminalShellType::Custom && tab.customCommand.empty()) {
        tab.isAlive = false;
        return;
    }

    HANDLE hStdoutRead = NULL, hStdoutWrite = NULL;
    HANDLE hStderrRead = NULL, hStderrWrite = NULL;
    HANDLE hStdinRead = NULL, hStdinWrite = NULL;

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(SECURITY_ATTRIBUTES);
    sa.bInheritHandle = TRUE;
    sa.lpSecurityDescriptor = NULL;

    CreatePipe(&hStdoutRead, &hStdoutWrite, &sa, 0);
    SetHandleInformation(hStdoutRead, HANDLE_FLAG_INHERIT, 0);

    CreatePipe(&hStderrRead, &hStderrWrite, &sa, 0);
    SetHandleInformation(hStderrRead, HANDLE_FLAG_INHERIT, 0);

    CreatePipe(&hStdinRead, &hStdinWrite, &sa, 0);
    SetHandleInformation(hStdinWrite, HANDLE_FLAG_INHERIT, 0);

    tab.hStdinWrite = hStdinWrite;
    tab.hStdoutRead = hStdoutRead;
    tab.hStderrRead = hStderrRead;

    // Determine executable command
    std::wstring cmd;
    if (tab.shellType == TerminalShellType::PowerShell) {
        cmd = L"powershell.exe -NoLogo";
    } else if (tab.shellType == TerminalShellType::Cmd) {
        cmd = L"cmd.exe /K";
    } else if (tab.shellType == TerminalShellType::GitBash) {
        std::wstring exeDir = GetPhideExeDirForTerminal();
        std::wstring bundledBash1 = exeDir.empty() ? L"" : (exeDir + L"\\runtimes\\git\\bin\\bash.exe");
        std::wstring bundledBash2 = exeDir.empty() ? L"" : (exeDir + L"\\..\\runtimes\\git\\bin\\bash.exe");
        if (!bundledBash1.empty() && std::filesystem::exists(bundledBash1)) {
            cmd = L"\"" + bundledBash1 + L"\" --login -i";
        } else if (!bundledBash2.empty() && std::filesystem::exists(bundledBash2)) {
            cmd = L"\"" + bundledBash2 + L"\" --login -i";
        } else if (std::filesystem::exists(L"C:\\Program Files\\Git\\bin\\bash.exe")) {
            cmd = L"\"C:\\Program Files\\Git\\bin\\bash.exe\" --login -i";
        } else if (std::filesystem::exists(L"C:\\Program Files (x86)\\Git\\bin\\bash.exe")) {
            cmd = L"\"C:\\Program Files (x86)\\Git\\bin\\bash.exe\" --login -i";
        } else {
            cmd = L"bash.exe --login -i";
        }
    } else if (tab.shellType == TerminalShellType::Node) {
        if (std::filesystem::exists(L"C:\\Program Files\\nodejs\\node.exe")) {
            cmd = L"\"C:\\Program Files\\nodejs\\node.exe\" -i";
        } else if (std::filesystem::exists(L"C:\\Program Files (x86)\\nodejs\\node.exe")) {
            cmd = L"\"C:\\Program Files (x86)\\nodejs\\node.exe\" -i";
        } else {
            cmd = L"node.exe -i";
        }
    } else if (tab.shellType == TerminalShellType::Python) {
        cmd = L"python.exe -i";
    } else if (tab.shellType == TerminalShellType::DebugConsole) {
        if (tab.debugBackend == DebugBackend::Pdb) {
            std::wstring pyExe = m_debugPythonExe.empty() ? L"python.exe" : m_debugPythonExe;
            if (pyExe.find(L' ') != std::wstring::npos && pyExe.front() != L'"') {
                pyExe = L"\"" + pyExe + L"\"";
            }
            cmd = pyExe + L" -u -m pdb \"" + m_debugTargetFile + L"\"";
        } else {
            std::wstring nodeExe = L"node.exe";
            if (std::filesystem::exists(L"C:\\Program Files\\nodejs\\node.exe")) {
                nodeExe = L"\"C:\\Program Files\\nodejs\\node.exe\"";
            } else if (std::filesystem::exists(L"C:\\Program Files (x86)\\nodejs\\node.exe")) {
                nodeExe = L"\"C:\\Program Files (x86)\\nodejs\\node.exe\"";
            }
            std::filesystem::path p(m_debugTargetFile);
            std::wstring ext = p.extension().wstring();
            for (auto& c : ext) c = towlower(c);
            std::wstring extraFlags = (ext == L".ts") ? L" --experimental-strip-types" : L"";
            cmd = nodeExe + extraFlags + L" inspect --port=0 \"" + m_debugTargetFile + L"\"";
        }
    } else if (tab.shellType == TerminalShellType::Custom) {
        cmd = tab.customCommand;
    }

    std::wstring rawWorkDir = tab.workingDir.empty() ? m_defaultWorkingDir : tab.workingDir;
    std::wstring validWorkDir = StripExtendedPathPrefix(rawWorkDir);
    if (!validWorkDir.empty() && rawWorkDir != validWorkDir) {
        tab.workingDir = validWorkDir;
    }
    std::error_code ec;
    if (!validWorkDir.empty() && !std::filesystem::exists(validWorkDir, ec)) {
        validWorkDir.clear();
    }
    LPCWSTR workDir = validWorkDir.empty() ? nullptr : validWorkDir.c_str();
    std::vector<wchar_t> cleanEnvBlock = BuildTabEnvBlock();

    // ConPTY interactive console launch for SSH / WSL / Docker sessions (handles password prompts & interactive shells)
    if (tab.isConPty) {
        auto createPty = GetCreatePseudoConsoleFn();
        if (createPty) {
            HANDLE hPtyInR = NULL, hPtyInW = NULL;
            HANDLE hPtyOutR = NULL, hPtyOutW = NULL;
            if (CreatePipe(&hPtyInR, &hPtyInW, NULL, 0) && CreatePipe(&hPtyOutR, &hPtyOutW, NULL, 0)) {
                HANDLE hPC = nullptr;
                COORD ptySize{ 120, 36 };
                if (SUCCEEDED(createPty(ptySize, hPtyInR, hPtyOutW, 0, &hPC)) && hPC) {
                    CloseHandle(hPtyInR);
                    hPtyInR = NULL;
                    CloseHandle(hPtyOutW);
                    hPtyOutW = NULL;

                    SIZE_T attrSize = 0;
                    InitializeProcThreadAttributeList(NULL, 1, 0, &attrSize);
                    std::vector<BYTE> attrBuf(attrSize);
                    LPPROC_THREAD_ATTRIBUTE_LIST pAttrList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrBuf.data());
                    bool attrOk = (attrSize > 0 && InitializeProcThreadAttributeList(pAttrList, 1, 0, &attrSize));
                    if (attrOk) {
#ifdef PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE
                        constexpr DWORD_PTR kPtyAttr = PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE;
#else
                        constexpr DWORD_PTR kPtyAttr = 0x00020016;
#endif
                        attrOk = (UpdateProcThreadAttribute(pAttrList, 0, kPtyAttr, hPC, sizeof(hPC), NULL, NULL) != FALSE);
                    }

                    STARTUPINFOEXW siEx{};
                    siEx.StartupInfo.cb = sizeof(STARTUPINFOEXW);
                    // Prevent inheriting parent's redirected stdio pipes so child binds strictly to ConPTY
                    siEx.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
                    siEx.StartupInfo.hStdInput = NULL;
                    siEx.StartupInfo.hStdOutput = NULL;
                    siEx.StartupInfo.hStdError = NULL;
                    siEx.lpAttributeList = attrOk ? pAttrList : NULL;

                    PROCESS_INFORMATION pi{};
                    std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
                    cmdBuf.push_back(L'\0');

                    BOOL ok = phide::app::WorkspaceTrustGuard::IsTrusted() && attrOk && CreateProcessW(
                        NULL, cmdBuf.data(), NULL, NULL, FALSE,
                        EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT,
                        cleanEnvBlock.data(), workDir, &siEx.StartupInfo, &pi);

                    if (pAttrList) {
                        DeleteProcThreadAttributeList(pAttrList);
                    }
                    // Release parent-side copies of child ConPTY pipe ends so ClosePseudoConsole delivers true EOF.
                    if (hPtyInR) { CloseHandle(hPtyInR); hPtyInR = NULL; }
                    if (hPtyOutW) { CloseHandle(hPtyOutW); hPtyOutW = NULL; }

                    if (ok) {
                        CloseHandle(hStdoutRead);
                        CloseHandle(hStdoutWrite);
                        CloseHandle(hStderrRead);
                        CloseHandle(hStderrWrite);
                        CloseHandle(hStdinRead);
                        CloseHandle(hStdinWrite);

                        {
                            std::lock_guard<std::mutex> ptyLk(tab.ptyMutex);
                            tab.hPC = hPC;
                        }
                        tab.hStdinWrite = hPtyInW;
                        tab.hStdoutRead = hPtyOutR;
                        tab.hStderrRead = NULL;
                        tab.hProcess = pi.hProcess;
                        tab.hThread = pi.hThread;
                        tab.processId = pi.dwProcessId;
                        tab.processExitCode = -1;
                        tab.isAlive = true;

                        HANDLE hWatchProc = NULL;
                        BOOL dupOk = DuplicateHandle(GetCurrentProcess(), pi.hProcess, GetCurrentProcess(), &hWatchProc,
                                                     SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, 0);
                        DWORD dupErr = dupOk ? 0 : GetLastError();

                        TerminalTab* pTab = &tab;
                        tab.exitWatcherThread = std::thread([pTab, hWatchProc, dupErr]() {
                            if (hWatchProc) {
                                WaitForSingleObject(hWatchProc, INFINITE);
                                DWORD code = 0;
                                if (GetExitCodeProcess(hWatchProc, &code)) {
                                    pTab->processExitCode.store(static_cast<int>(code));
                                }
                                CloseHandle(hWatchProc);
                            } else {
                                std::string dbg = "[ConPTY watch err=" + std::to_string(dupErr) + "]\r\n";
                                pTab->AppendOutput(dbg.data(), dbg.size(), true, true);
                            }
                            if (pTab->isAlive.load()) {
                                void* pcToClose = nullptr;
                                {
                                    std::lock_guard<std::mutex> ptyLk(pTab->ptyMutex);
                                    pcToClose = pTab->hPC;
                                    pTab->hPC = nullptr;
                                }
                                if (pcToClose) {
                                    if (auto closePty = GetClosePseudoConsoleFn()) {
                                        closePty(pcToClose);
                                    }
                                }
                            }
                        });

                        tab.readerThread = std::thread([pTab, hPtyOutR]() {
                            char buffer[4096];
                            DWORD bytesRead = 0;
                            while (pTab->isAlive.load() && ReadFile(hPtyOutR, buffer, sizeof(buffer) - 1, &bytesRead, NULL) && bytesRead > 0) {
                                buffer[bytesRead] = '\0';
                                pTab->AppendOutput(buffer, bytesRead, false);
                                if (pTab->onOutput) {
                                    pTab->onOutput();
                                }
                            }
                            DWORD readErr = GetLastError();
                            if (pTab->isAlive.load()) {
                                int code = pTab->processExitCode.load();
                                std::string label = (pTab->shellType == TerminalShellType::Custom)
                                    ? "Remote session closed"
                                    : "Process exited";
                                std::string exitMsg = (code >= 0)
                                    ? ("\r\n[" + label + " (exit code " + std::to_string(code) + ")]\r\n")
                                    : ("\r\n[" + label + " (readErr=" + std::to_string(readErr) + ")]\r\n");
                                // Append status BEFORE flipping isAlive=false so observers see complete final lines.
                                pTab->AppendOutput(exitMsg.data(), exitMsg.size(), code > 0, true);
                                pTab->isAlive.store(false);
                                if (pTab->onOutput) pTab->onOutput();
                            }
                        });
                        return;
                    }

                    if (auto closePty = GetClosePseudoConsoleFn()) closePty(hPC);
                    CloseHandle(hPtyInW);
                    CloseHandle(hPtyOutR);
                } else {
                    CloseHandle(hPtyInR);
                    CloseHandle(hPtyInW);
                    CloseHandle(hPtyOutR);
                    CloseHandle(hPtyOutW);
                }
            } else {
                if (hPtyInR) CloseHandle(hPtyInR);
                if (hPtyInW) CloseHandle(hPtyInW);
                if (hPtyOutR) CloseHandle(hPtyOutR);
                if (hPtyOutW) CloseHandle(hPtyOutW);
            }
        }
        tab.isConPty = false;
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.hStdError = hStderrWrite;
    si.hStdOutput = hStdoutWrite;
    si.hStdInput = hStdinRead;
    si.dwFlags |= STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;

    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
    cmdBuf.push_back(L'\0');

    BOOL success = CreateProcessW(
        NULL,
        cmdBuf.data(),
        NULL,
        NULL,
        TRUE,
        CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP | CREATE_UNICODE_ENVIRONMENT,
        cleanEnvBlock.data(),
        workDir,
        &si,
        &pi
    );

    CloseHandle(hStdoutWrite);
    CloseHandle(hStderrWrite);
    CloseHandle(hStdinRead);

    if (success) {
        tab.hProcess = pi.hProcess;
        tab.hThread = pi.hThread;
        tab.processId = pi.dwProcessId;
        tab.isAlive = true;

        // Background asynchronous stdout reader thread
        TerminalTab* pTab = &tab;
        tab.readerThread = std::thread([pTab, hStdoutRead]() {
            char buffer[4096];
            DWORD bytesRead = 0;
            while (pTab->isAlive.load() && ReadFile(hStdoutRead, buffer, sizeof(buffer) - 1, &bytesRead, NULL) && bytesRead > 0) {
                buffer[bytesRead] = '\0';
                pTab->AppendOutput(buffer, bytesRead, false);
                if (pTab->onOutput) {
                    pTab->onOutput();
                }
            }
            if (pTab->shellType == TerminalShellType::DebugConsole) {
                if (pTab->onDebugEnded) {
                    pTab->onDebugEnded();
                }
            }
            if (pTab->isAlive.load() && pTab->isServerTab && pTab->hProcess) {
                WaitForSingleObject(pTab->hProcess, 100);
                DWORD exitCode = 0;
                if (pTab->isAlive.load() && GetExitCodeProcess(pTab->hProcess, &exitCode) && exitCode != STILL_ACTIVE && exitCode != 0) {
                    pTab->hasError = true;
                    if (pTab->lastErrorText.empty()) {
                        pTab->lastErrorText = L"Process exited with error code " + std::to_wstring(exitCode);
                    }
                    if (pTab->isAlive.load() && pTab->onErrorCallback) {
                        pTab->onErrorCallback(pTab->associatedFilePath, pTab->lastErrorText);
                    }
                }
            }
        });

        // Background asynchronous stderr reader thread: interactive shells (Git Bash, Python, Node, PowerShell, Cmd)
        // write prompts, readline echo, and CLI progress to stderr; let per-line error detection highlight actual errors.
        tab.stderrReaderThread = std::thread([pTab, hStderrRead]() {
            char buffer[4096];
            DWORD bytesRead = 0;
            bool streamDefaultError = (pTab->shellType == TerminalShellType::LiveServer);
            while (pTab->isAlive.load() && ReadFile(hStderrRead, buffer, sizeof(buffer) - 1, &bytesRead, NULL) && bytesRead > 0) {
                buffer[bytesRead] = '\0';
                pTab->AppendOutput(buffer, bytesRead, streamDefaultError);
                if (pTab->onOutput) {
                    pTab->onOutput();
                }
            }
            if (pTab->shellType == TerminalShellType::DebugConsole) {
                if (pTab->onDebugEnded) {
                    pTab->onDebugEnded();
                }
            }
            if (pTab->isAlive.load() && pTab->isServerTab && pTab->hProcess) {
                WaitForSingleObject(pTab->hProcess, 100);
                DWORD exitCode = 0;
                if (pTab->isAlive.load() && GetExitCodeProcess(pTab->hProcess, &exitCode) && exitCode != STILL_ACTIVE && exitCode != 0) {
                    pTab->hasError = true;
                    if (pTab->lastErrorText.empty()) {
                        pTab->lastErrorText = L"Process exited with error code " + std::to_wstring(exitCode);
                    }
                    if (pTab->isAlive.load() && pTab->onErrorCallback) {
                        pTab->onErrorCallback(pTab->associatedFilePath, pTab->lastErrorText);
                    }
                }
            }
        });
    } else {
        tab.AppendOutput("Failed to launch terminal shell process.\r\n", 41);
    }
}

// =============================================================================
// Direct2D Rendering
// =============================================================================

std::vector<TerminalSpan> TerminalPanel::TokenizeCommandLine(const std::wstring& cmdLine) {
    std::vector<TerminalSpan> spans;
    if (cmdLine.empty()) return spans;

    size_t i = 0;
    bool isFirstToken = true;

    while (i < cmdLine.length()) {
        // Collect whitespace
        if (cmdLine[i] == L' ' || cmdLine[i] == L'\t') {
            size_t wsStart = i;
            while (i < cmdLine.length() && (cmdLine[i] == L' ' || cmdLine[i] == L'\t')) {
                i++;
            }
            spans.push_back({ cmdLine.substr(wsStart, i - wsStart), D2D1::ColorF(0.85f, 0.85f, 0.85f) });
            continue;
        }

        // Quoted string: "..." or '...'
        if (cmdLine[i] == L'"' || cmdLine[i] == L'\'') {
            wchar_t q = cmdLine[i];
            size_t strStart = i;
            i++;
            while (i < cmdLine.length() && cmdLine[i] != q) {
                if (cmdLine[i] == L'\\' && i + 1 < cmdLine.length()) i += 2;
                else i++;
            }
            if (i < cmdLine.length()) i++;
            spans.push_back({ cmdLine.substr(strStart, i - strStart), D2D1::ColorF(0.60f, 0.85f, 0.60f) });
            isFirstToken = false;
            continue;
        }

        // Word token
        size_t wordStart = i;
        while (i < cmdLine.length() && cmdLine[i] != L' ' && cmdLine[i] != L'\t' && cmdLine[i] != L'"' && cmdLine[i] != L'\'') {
            i++;
        }
        std::wstring word = cmdLine.substr(wordStart, i - wordStart);

        if (word == L"|" || word == L";" || word == L"&&" || word == L"||") {
            spans.push_back({ word, D2D1::ColorF(0.95f, 0.80f, 0.35f) });
            isFirstToken = true;
        } else if (isFirstToken) {
            // Executable command name (cd, git, npm, dir, etc.) -> Vibrant Cyan
            spans.push_back({ word, D2D1::ColorF(0.35f, 0.82f, 0.98f), true });
            isFirstToken = false;
        } else if (word.rfind(L"-", 0) == 0) {
            // Flag/Option (-m, -v, --help) -> Soft Magenta
            spans.push_back({ word, D2D1::ColorF(0.85f, 0.55f, 0.88f) });
        } else {
            // Path, argument, or parameter -> Crisp white/gray
            spans.push_back({ word, D2D1::ColorF(0.88f, 0.88f, 0.90f) });
        }
    }

    return spans;
}

std::vector<TerminalSpan> TerminalPanel::TokenizeCommandLineWithLinuxRules(const std::wstring& text, const std::wstring& workingDir) {
    std::vector<TerminalSpan> spans;
    if (text.empty()) return spans;

    size_t i = 0;
    bool isFirstCommand = true;
    bool isFolderArgCmd = false;

    while (i < text.length()) {
        // Collect whitespace
        if (text[i] == L' ' || text[i] == L'\t') {
            size_t wsStart = i;
            while (i < text.length() && (text[i] == L' ' || text[i] == L'\t')) {
                i++;
            }
            spans.push_back({ text.substr(wsStart, i - wsStart), D2D1::ColorF(0.92f, 0.92f, 0.92f), false });
            continue;
        }

        // Delimiter '>' should NEVER be blue; it is always white!
        if (text[i] == L'>') {
            spans.push_back({ L">", D2D1::ColorF(0.92f, 0.92f, 0.92f), false });
            i++;
            continue;
        }

        // Quoted string: "..." or '...'
        if (text[i] == L'"' || text[i] == L'\'') {
            wchar_t q = text[i];
            size_t strStart = i;
            i++;
            while (i < text.length() && text[i] != q) {
                if (text[i] == L'\\' && i + 1 < text.length()) i += 2;
                else i++;
            }
            if (i < text.length()) i++;
            std::wstring strVal = text.substr(strStart, i - strStart);
            std::wstring unquoted = (strVal.length() >= 2) ? strVal.substr(1, strVal.length() - 2) : strVal;
            bool isRealDir = false;
            if (!unquoted.empty()) {
                std::error_code ec;
                std::filesystem::path p(unquoted);
                if (std::filesystem::is_directory(p, ec)) isRealDir = true;
                else if (!workingDir.empty() && std::filesystem::is_directory(std::filesystem::path(workingDir) / p, ec)) isRealDir = true;
            }
            D2D1_COLOR_F strColor = (isFolderArgCmd && isRealDir) ? D2D1::ColorF(0.38f, 0.68f, 0.98f) : D2D1::ColorF(0.92f, 0.92f, 0.92f);
            spans.push_back({ strVal, strColor, false });
            isFirstCommand = false;
            continue;
        }

        // Word token (stop on whitespace, quotes, or '>')
        size_t wordStart = i;
        while (i < text.length() && text[i] != L' ' && text[i] != L'\t' && text[i] != L'"' && text[i] != L'\'' && text[i] != L'>') {
            i++;
        }
        std::wstring word = text.substr(wordStart, i - wordStart);

        if (word == L"|" || word == L";" || word == L"&&" || word == L"||") {
            spans.push_back({ word, D2D1::ColorF(0.95f, 0.80f, 0.25f), true });
            isFirstCommand = true;
            isFolderArgCmd = false;
        } else if (isFirstCommand) {
            // Command name: Gold / Yellow color matching Image 2
            spans.push_back({ word, D2D1::ColorF(0.95f, 0.80f, 0.25f), true });
            isFirstCommand = false;

            std::wstring lowerWord = word;
            for (auto& c : lowerWord) c = towlower(c);
            if (lowerWord == L"cd" || lowerWord == L"dir" || lowerWord == L"ls" ||
                lowerWord == L"mkdir" || lowerWord == L"md" || lowerWord == L"rmdir" ||
                lowerWord == L"rd" || lowerWord == L"pushd" || lowerWord == L"popd") {
                isFolderArgCmd = true;
            }
        } else {
            // Check if argument is an ACTUAL existing folder on disk!
            // "why its color blue even tho theres no folder like that and the shouldnt be blue"
            bool isFolder = false;
            if (word == L"." || word == L".." || word == L"~") {
                isFolder = true;
            } else if (!word.empty() && word[0] != L'-' && word[0] != L'/') {
                std::error_code ec;
                std::filesystem::path p(word);
                if (std::filesystem::is_directory(p, ec)) {
                    isFolder = true;
                } else if (!workingDir.empty()) {
                    std::filesystem::path combined = std::filesystem::path(workingDir) / p;
                    if (std::filesystem::is_directory(combined, ec)) {
                        isFolder = true;
                    }
                }
            }

            if (isFolder) {
                spans.push_back({ word, D2D1::ColorF(0.38f, 0.68f, 0.98f), false });
            } else {
                spans.push_back({ word, D2D1::ColorF(0.92f, 0.92f, 0.92f), false });
            }
        }
    }

    return spans;
}

static bool IsLikelyTerminalErrorLine(const std::wstring& rawText) {
    if (rawText.empty()) return false;
    // Ignore benign non-PTY bash startup job-control notices written to stderr on Windows pipes
    if (rawText.find(L"cannot set terminal process group") != std::wstring::npos ||
        rawText.find(L"no job control in this shell") != std::wstring::npos) {
        return false;
    }

    if (rawText.find(L"Cannot find path") != std::wstring::npos ||
        rawText.find(L"CategoryInfo") != std::wstring::npos ||
        rawText.find(L"FullyQualifiedErrorId") != std::wstring::npos ||
        rawText.rfind(L"+ ", 0) == 0 ||
        rawText.rfind(L"Error:", 0) == 0 ||
        rawText.rfind(L"error:", 0) == 0 ||
        rawText.rfind(L"fatal:", 0) == 0 ||
        rawText.rfind(L"Fatal error:", 0) == 0 ||
        rawText.rfind(L"Parse error:", 0) == 0 ||
        rawText.rfind(L"Exception:", 0) == 0 ||
        rawText.rfind(L"Traceback ", 0) == 0 ||
        rawText.rfind(L"Uncaught ", 0) == 0 ||
        rawText.rfind(L"SyntaxError:", 0) == 0 ||
        rawText.rfind(L"TypeError:", 0) == 0 ||
        rawText.rfind(L"ReferenceError:", 0) == 0 ||
        rawText.rfind(L"NameError:", 0) == 0 ||
        rawText.rfind(L"ValueError:", 0) == 0 ||
        rawText.rfind(L"ImportError:", 0) == 0 ||
        rawText.rfind(L"ModuleNotFoundError:", 0) == 0 ||
        rawText.rfind(L"The term '", 0) == 0 ||
        rawText.find(L"The term '") != std::wstring::npos ||
        rawText.find(L"command not found") != std::wstring::npos ||
        rawText.find(L"is not recognized as an internal or external command") != std::wstring::npos ||
        rawText.find(L"CommandNotFoundException") != std::wstring::npos ||
        rawText.find(L"Permission denied") != std::wstring::npos ||
        rawText.find(L"not a git repository") != std::wstring::npos ||
        rawText.find(L"failed to push some refs") != std::wstring::npos ||
        rawText.find(L"No such file or directory") != std::wstring::npos) {
        return true;
    }
    return false;
}

static bool TryFormatGitBashBannerPrompt(const std::wstring& text, std::vector<TerminalSpan>& outSpans) {
    static const wchar_t* envs[] = { L" MINGW64 ", L" MINGW32 ", L" UCRT64 ", L" CLANG64 ", L" MSYS " };
    size_t envPos = std::wstring::npos;
    size_t envLen = 0;
    for (const auto* env : envs) {
        size_t p = text.find(env);
        if (p != std::wstring::npos) {
            envPos = p;
            envLen = wcslen(env);
            break;
        }
    }
    if (envPos == std::wstring::npos) return false;
    std::wstring userHost = text.substr(0, envPos);
    if (userHost.find(L'@') == std::wstring::npos) return false;

    outSpans.clear();
    outSpans.push_back({ userHost, D2D1::ColorF(0.38f, 0.82f, 0.48f), false });
    outSpans.push_back({ L" ", D2D1::ColorF(0.92f, 0.92f, 0.92f), false });
    outSpans.push_back({ text.substr(envPos + 1, envLen - 2), D2D1::ColorF(0.76f, 0.45f, 0.88f), false });
    outSpans.push_back({ L" ", D2D1::ColorF(0.92f, 0.92f, 0.92f), false });

    std::wstring rest = text.substr(envPos + envLen);
    if (!rest.empty() && rest.back() == L')') {
        size_t lp = rest.rfind(L" (");
        if (lp != std::wstring::npos) {
            outSpans.push_back({ rest.substr(0, lp + 1), D2D1::ColorF(0.95f, 0.80f, 0.25f), false });
            outSpans.push_back({ rest.substr(lp + 1), D2D1::ColorF(0.35f, 0.82f, 0.98f), false });
            return true;
        }
    }
    if (!rest.empty()) {
        outSpans.push_back({ rest, D2D1::ColorF(0.95f, 0.80f, 0.25f), false });
    }
    return true;
}

std::vector<TerminalSpan> TerminalPanel::FormatTerminalLine(const TerminalLine& line, bool isError, const std::wstring& workingDir) {
    if (isError) {
        return { { line.rawText, D2D1::ColorF(0.94f, 0.32f, 0.32f), false } };
    }

    if (line.spans.size() > 1) {
        return line.spans;
    }

    const std::wstring& text = line.rawText;
    if (text.empty()) {
        return line.spans;
    }

    // 1. Error line detection
    if (text.find(L"Cannot find path") != std::wstring::npos ||
        text.find(L"CategoryInfo") != std::wstring::npos ||
        text.find(L"FullyQualifiedErrorId") != std::wstring::npos ||
        text.rfind(L"+ ", 0) == 0 ||
        text.rfind(L"Error:", 0) == 0 ||
        text.rfind(L"Exception:", 0) == 0 ||
        text.find(L"The term '") != std::wstring::npos) {
        return { { text, D2D1::ColorF(0.94f, 0.32f, 0.32f), false } };
    }

    // 1b. Git Bash MINGW64/MSYS2 prompt header: "user@host MINGW64 /path (branch)"
    std::vector<TerminalSpan> gitBashBanner;
    if (TryFormatGitBashBannerPrompt(text, gitBashBanner)) {
        return gitBashBanner;
    }

    // 2. PowerShell prompt: "PS C:\path> command"
    if (text.rfind(L"PS ", 0) == 0) {
        size_t gt = text.find(L">");
        if (gt != std::wstring::npos) {
            std::vector<TerminalSpan> out;
            out.push_back({ L"PS", D2D1::ColorF(0.95f, 0.80f, 0.25f), true });
            out.push_back({ L" ", D2D1::ColorF(0.92f, 0.92f, 0.92f), false });

            // Folder path in BLUE
            if (gt > 3) {
                out.push_back({ text.substr(3, gt - 3), D2D1::ColorF(0.38f, 0.68f, 0.98f), false });
            }

            // ">" in white (NEVER blue!)
            out.push_back({ L">", D2D1::ColorF(0.92f, 0.92f, 0.92f), false });

            // Command part after ">"
            if (gt + 1 < text.length()) {
                auto cmdSpans = TokenizeCommandLineWithLinuxRules(text.substr(gt + 1), workingDir);
                out.insert(out.end(), cmdSpans.begin(), cmdSpans.end());
            }
            return out;
        }
    }

    // 3. CMD prompt: "C:\path> command"
    size_t gt = text.find(L">");
    if (gt != std::wstring::npos && gt >= 2 && text[1] == L':') {
        std::vector<TerminalSpan> out;
        out.push_back({ text.substr(0, gt), D2D1::ColorF(0.38f, 0.68f, 0.98f), false });
        out.push_back({ L">", D2D1::ColorF(0.92f, 0.92f, 0.92f), false });
        if (gt + 1 < text.length()) {
            auto cmdSpans = TokenizeCommandLineWithLinuxRules(text.substr(gt + 1), workingDir);
            out.insert(out.end(), cmdSpans.begin(), cmdSpans.end());
        }
        return out;
    }

    // 4. Git Bash / Linux prompt: "user@host:path$ command"
    size_t dollar = text.find(L"$");
    if (dollar != std::wstring::npos && text.find(L"@") != std::wstring::npos) {
        std::vector<TerminalSpan> out;
        size_t atPos = text.find(L"@");
        size_t spaceAfterHost = text.find(L' ', atPos);
        if (spaceAfterHost != std::wstring::npos) {
            out.push_back({ text.substr(0, spaceAfterHost), D2D1::ColorF(0.95f, 0.80f, 0.25f), true });

            size_t pathStart = text.find_first_of(L"/~", spaceAfterHost);
            if (pathStart != std::wstring::npos && pathStart < dollar) {
                out.push_back({ text.substr(spaceAfterHost, pathStart - spaceAfterHost), D2D1::ColorF(0.92f, 0.92f, 0.92f), false });
                size_t pathEnd = text.find_first_of(L" (", pathStart);
                if (pathEnd == std::wstring::npos || pathEnd > dollar) pathEnd = dollar;
                out.push_back({ text.substr(pathStart, pathEnd - pathStart), D2D1::ColorF(0.38f, 0.68f, 0.98f), false });
                out.push_back({ text.substr(pathEnd, dollar - pathEnd + 1), D2D1::ColorF(0.92f, 0.92f, 0.92f), false });
            } else {
                out.push_back({ text.substr(spaceAfterHost, dollar - spaceAfterHost + 1), D2D1::ColorF(0.92f, 0.92f, 0.92f), false });
            }

            if (dollar + 1 < text.length()) {
                auto cmdSpans = TokenizeCommandLineWithLinuxRules(text.substr(dollar + 1), workingDir);
                out.insert(out.end(), cmdSpans.begin(), cmdSpans.end());
            }
            return out;
        }
    }

    // 5. Standalone command line starting with a command (e.g. "cd src", "npm run build")
    std::wstring trimmed = text;
    size_t firstNonSpace = trimmed.find_first_not_of(L" \t");
    if (firstNonSpace != std::wstring::npos) {
        size_t firstWordEnd = trimmed.find_first_of(L" \t", firstNonSpace);
        std::wstring firstWord = trimmed.substr(firstNonSpace, (firstWordEnd == std::wstring::npos) ? std::wstring::npos : (firstWordEnd - firstNonSpace));
        std::wstring lowerFirstWord = firstWord;
        for (auto& c : lowerFirstWord) c = towlower(c);
        if (lowerFirstWord == L"cd" || lowerFirstWord == L"dir" || lowerFirstWord == L"ls" ||
            lowerFirstWord == L"mkdir" || lowerFirstWord == L"rmdir" || lowerFirstWord == L"git" ||
            lowerFirstWord == L"npm" || lowerFirstWord == L"node" || lowerFirstWord == L"python" ||
            lowerFirstWord == L"cargo" || lowerFirstWord == L"cmake" || lowerFirstWord == L"cat") {
            return TokenizeCommandLineWithLinuxRules(text, workingDir);
        }
    }

    // 6. Directory listing line (dir / ls): Folder names in BLUE
    bool isDirEntry = false;
    size_t dirTokenPos = text.find(L"<DIR>");
    if (dirTokenPos == std::wstring::npos) {
        if (text.rfind(L"d----", 0) == 0 || text.rfind(L"d-r--", 0) == 0 || text.rfind(L"drwx", 0) == 0) {
            isDirEntry = true;
            dirTokenPos = 0;
        }
    } else {
        isDirEntry = true;
    }

    if (isDirEntry) {
        size_t lastNonWs = text.find_last_not_of(L" \t");
        if (lastNonWs != std::wstring::npos) {
            size_t nameStart = text.find_last_of(L" \t", lastNonWs);
            if (nameStart != std::wstring::npos && nameStart > dirTokenPos) {
                std::vector<TerminalSpan> out;
                out.push_back({ text.substr(0, nameStart + 1), D2D1::ColorF(0.92f, 0.92f, 0.92f), false });
                out.push_back({ text.substr(nameStart + 1), D2D1::ColorF(0.38f, 0.68f, 0.98f), true });
                return out;
            }
        }
    }

    // 6. Explicit ANSI escape colors
    bool hasCustomAnsi = false;
    for (const auto& sp : line.spans) {
        if (std::abs(sp.color.r - 0.92f) > 0.05f || std::abs(sp.color.g - 0.92f) > 0.05f || std::abs(sp.color.b - 0.92f) > 0.05f) {
            hasCustomAnsi = true;
            break;
        }
    }
    if (hasCustomAnsi) {
        return line.spans;
    }

    return { { text, D2D1::ColorF(0.92f, 0.92f, 0.92f), false } };
}

void TerminalPanel::Render(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config,
                           float clientW, float clientH, float leftOffset, float animatedHeight) {
    if (m_debugProcessEnded.exchange(false)) {
        m_isDebugActive = false;
        if (m_onDebugEnded) m_onDebugEnded();
    }
    if (!m_isOpen) return;

    std::lock_guard<std::recursive_mutex> tabsLock(m_tabsMutex);

    float panelX = leftOffset;
    const float headerTopH = config.ScaleF(static_cast<float>(config.headerHeight));
    float fullH = clientH - headerTopH;
    float maxH = m_height + (fullH - m_height) * m_fullScreenProgress;
    if (m_isFullScreen && m_fullScreenProgress <= 0.001f) {
        maxH = fullH;
    }
    float panelH = (animatedHeight >= 0.0f) ? animatedHeight : maxH;
    if (panelH <= 0.0f) return;
    float panelY = clientH - panelH;
    if (panelY < headerTopH) {
        panelH -= (headerTopH - panelY);
        panelY = headerTopH;
    }
    if (panelH <= 0.0f) return;
    float panelW = clientW - leftOffset;

    m_panelBounds = D2D1::RectF(panelX, panelY, panelX + panelW, panelY + panelH);

    pRT->PushAxisAlignedClip(m_panelBounds, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    // Bottom-only rounded corners (sharp top-left & top-right, rounded bottom-left & bottom-right)
    float cornerRadius = config.ScaleF(8.0f);
    auto pClipGeo = CreateBottomRoundedRectGeometry(pRT, m_panelBounds, cornerRadius);
    if (pClipGeo) {
        pRT->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), pClipGeo.Get()), nullptr);
    }

    // 1. Panel Background
    D2D1_COLOR_F bgColor = theme.IsDarkMode() ? D2D1::ColorF(0.08f, 0.08f, 0.09f, 1.0f) : D2D1::ColorF(0.96f, 0.96f, 0.97f, 1.0f);
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bgBrush;
    pRT->CreateSolidColorBrush(bgColor, &bgBrush);
    if (bgBrush) {
        pRT->FillRectangle(m_panelBounds, bgBrush.Get());
    }

    // 2. Top Resizing Splitter (100% drawn flush, centered hit handle)
    m_splitterBounds = D2D1::RectF(panelX, panelY - config.ScaleF(4.0f), panelX + panelW, panelY + config.ScaleF(4.0f));

    // 3. Header Toolbar (Image 1)
    float headerH = config.ScaleF(32.0f);
    m_headerBounds = D2D1::RectF(panelX, panelY + config.ScaleF(2.0f), panelX + panelW, panelY + headerH);
    RenderHeader(pRT, theme, config, panelX, panelY + config.ScaleF(2.0f), panelW, headerH - config.ScaleF(2.0f), cornerRadius);

    // 4. Terminal Content Area
    float contentY = panelY + headerH;
    float contentH = panelH - headerH;
    m_textAreaBounds = D2D1::RectF(panelX, contentY, panelX + panelW, panelY + panelH);
    if (contentH > 5.0f) {
        RenderContent(pRT, theme, config, panelX, contentY, panelW, contentH);
    }

    if (pClipGeo) {
        pRT->PopLayer();
        if (theme.brushBorderSubtle) {
            pRT->DrawGeometry(pClipGeo.Get(), theme.brushBorderSubtle.Get(), 1.0f);
        }
    }
    pRT->PopAxisAlignedClip();

    // 5. Shell Dropdown Menu (Image 2) - Rendered outside panel clip so it floats freely
    if (m_showShellMenu) {
        RenderShellMenu(pRT, theme, config);
    }

    // 6. Options Dropdown Menu (Image 4) - Rendered outside panel clip so it floats freely
    if (m_showOptionsMenu) {
        RenderOptionsMenu(pRT, theme, config, clientH);
    }

    // 7. Floating Tooltip for Hovered Debug Action
    // Rendered OUTSIDE panel clip so it floats freely above toolbar over editor canvas without horizontal line clipping artifact (User requirement)
    if (m_hoveredDebugAction != DebugAction::None) {
        const wchar_t* tipText = L"";
        D2D1_RECT_F tipTarget{};
        switch (m_hoveredDebugAction) {
            case DebugAction::Continue: tipText = L"Continue (F5)"; tipTarget = m_debugContinueBounds; break;
            case DebugAction::Pause:    tipText = L"Pause (F6)"; tipTarget = m_debugPauseBounds; break;
            case DebugAction::StepOver: tipText = L"Step Over (F10)"; tipTarget = m_debugStepOverBounds; break;
            case DebugAction::StepInto: tipText = L"Step Into (F11)"; tipTarget = m_debugStepIntoBounds; break;
            case DebugAction::StepOut:  tipText = L"Step Out (Shift+F11)"; tipTarget = m_debugStepOutBounds; break;
            case DebugAction::Restart:  tipText = L"Restart (Ctrl+Shift+F5)"; tipTarget = m_debugRestartBounds; break;
            case DebugAction::Stop:     tipText = L"Stop (Shift+F5)"; tipTarget = m_debugStopBounds; break;
            default: break;
        }
        if (tipText[0] != L'\0') {
            size_t tipLen = wcslen(tipText);
            float textW = config.ScaleF(static_cast<float>(tipLen * 7.0f + 14.0f));
            float tipH = config.ScaleF(22.0f);
            float tipW = textW + config.ScaleF(16.0f);
            float targetW = tipTarget.right - tipTarget.left;
            float tipX = tipTarget.left + (targetW - tipW) * 0.5f;
            float tipY = tipTarget.top - tipH - config.ScaleF(4.0f);
            if (tipY < 2.0f) tipY = tipTarget.bottom + config.ScaleF(4.0f);

            D2D1_ROUNDED_RECT rrcTip = D2D1::RoundedRect(D2D1::RectF(tipX, tipY, tipX + tipW, tipY + tipH), 4.0f, 4.0f);
            pRT->FillRoundedRectangle(rrcTip, theme.brushTooltipBg ? theme.brushTooltipBg.Get() : theme.brushMenuBg.Get());
            pRT->DrawRoundedRectangle(rrcTip, theme.brushTooltipBorder ? theme.brushTooltipBorder.Get() : theme.brushMenuBorder.Get(), 0.8f);
            pRT->DrawText(tipText, static_cast<UINT32>(tipLen),
                          theme.fontTooltip ? theme.fontTooltip.Get() : theme.fontHint.Get(),
                          rrcTip.rect,
                          theme.brushTooltipText ? theme.brushTooltipText.Get() : theme.brushTextPrimary.Get());
        }
    }
}

void TerminalPanel::RenderBounds(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config,
                                 const D2D1_RECT_F& bounds, float clientH, bool isRightDocked) {
    if (m_debugProcessEnded.exchange(false)) {
        m_isDebugActive = false;
        if (m_onDebugEnded) m_onDebugEnded();
    }
    if (!m_isOpen) return;

    std::lock_guard<std::recursive_mutex> tabsLock(m_tabsMutex);

    float panelX = bounds.left;
    float panelY = bounds.top;
    float panelW = bounds.right - bounds.left;
    float panelH = bounds.bottom - bounds.top;
    if (panelW <= 0.0f || panelH <= 0.0f) return;

    m_panelBounds = bounds;

    pRT->PushAxisAlignedClip(m_panelBounds, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    // 1. Panel Background
    D2D1_COLOR_F bgColor = theme.IsDarkMode() ? D2D1::ColorF(0.08f, 0.08f, 0.09f, 1.0f) : D2D1::ColorF(0.96f, 0.96f, 0.97f, 1.0f);
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bgBrush;
    pRT->CreateSolidColorBrush(bgColor, &bgBrush);
    if (bgBrush) {
        pRT->FillRectangle(m_panelBounds, bgBrush.Get());
    }

    // 2. Splitter
    if (isRightDocked) {
        // Vertical splitter on left edge
        m_splitterBounds = D2D1::RectF(panelX - config.ScaleF(4.0f), panelY, panelX + config.ScaleF(4.0f), panelY + panelH);
        if (theme.brushBorderSubtle) {
            pRT->DrawLine(D2D1::Point2F(panelX, panelY), D2D1::Point2F(panelX, panelY + panelH), theme.brushBorderSubtle.Get(), 1.0f);
        }
    } else {
        m_splitterBounds = D2D1::RectF(0, 0, 0, 0);
    }

    // 3. Header Toolbar
    float headerH = config.ScaleF(32.0f);
    m_headerBounds = D2D1::RectF(panelX, panelY + config.ScaleF(2.0f), panelX + panelW, panelY + headerH);
    RenderHeader(pRT, theme, config, panelX, panelY + config.ScaleF(2.0f), panelW, headerH - config.ScaleF(2.0f), 0.0f);

    // 4. Terminal Content Area
    float contentY = panelY + headerH;
    float contentH = panelH - headerH;
    m_textAreaBounds = D2D1::RectF(panelX, contentY, panelX + panelW, panelY + panelH);
    if (contentH > 5.0f) {
        RenderContent(pRT, theme, config, panelX, contentY, panelW, contentH);
    }

    pRT->PopAxisAlignedClip();

    // 5. Popups & Shell/Options Menus drawn outside clip bounds
    if (m_showShellMenu) {
        RenderShellMenu(pRT, theme, config);
    }
    if (m_showOptionsMenu) {
        RenderOptionsMenu(pRT, theme, config, clientH);
    }
}

void TerminalPanel::RenderHeader(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config,
                                float x, float y, float w, float h, float cornerRadius) {
    // Subtle header bottom line
    pRT->DrawLine(
        D2D1::Point2F(x, y + h),
        D2D1::Point2F(x + w, y + h),
        theme.brushBorderSubtle.Get(),
        1.0f
    );

    float curX = x + (cornerRadius > 0.0f ? config.ScaleF(18.0f) : config.ScaleF(12.0f));

    // "Debug" or "Terminal" Title Label
    const bool isDbgHdr = IsDebugConsoleActive();
    const wchar_t* hdrLbl = isDbgHdr ? L"Debug" : L"Terminal";
    const UINT32 hdrLen = isDbgHdr ? 5u : 8u;
    D2D1_RECT_F rcTitle = D2D1::RectF(curX, y, curX + config.ScaleF(isDbgHdr ? 48.0f : 60.0f), y + h);
    pRT->DrawText(hdrLbl, hdrLen, theme.fontButtonCenter.Get() ? theme.fontButtonCenter.Get() : theme.fontMenuItem.Get(),
                  rcTitle, theme.brushTextPrimary.Get());
    curX += config.ScaleF(isDbgHdr ? 54.0f : 68.0f);

    float btnSize = config.ScaleF(20.0f);
    float btnY = y + (h - btnSize) / 2.0f;
    float nr = config.ScaleF(4.0f);

    if (m_showToolbar) {
        const float rightControlsReserve = config.ScaleF(m_isDebugActive ? 344.0f : 136.0f);
        const float tabStripMaxX = (std::max)(curX + config.ScaleF(20.0f), x + w - rightControlsReserve);
        pRT->PushAxisAlignedClip(D2D1::RectF(curX, y, tabStripMaxX, y + h), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        // Tabs List: "Local x", "Local (2) x"
        for (size_t i = 0; i < m_tabs.size(); ++i) {
            auto& tab = m_tabs[i];
            bool isActive = (static_cast<int>(i) == m_activeTabIdx);
            bool isHover = (static_cast<int>(i) == m_hoveredTabIdx);

            float basePad = config.ScaleF(tab->shellType == TerminalShellType::DebugConsole ? 52.0f : 36.0f);
            float tabW = config.ScaleF(static_cast<float>(tab->title.length() * 7)) + basePad;
            float tabH = config.ScaleF(24.0f);
            float tabY = y + (h - tabH) / 2.0f;

            tab->tabBounds = D2D1::RectF(curX, tabY, curX + tabW, tabY + tabH);
            D2D1_ROUNDED_RECT rrcTab = D2D1::RoundedRect(tab->tabBounds, 3.5f, 3.5f);

            if (isActive) {
                // Active Tab: Darker rounded pill background (Image 1)
                Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> activePillBg;
                pRT->CreateSolidColorBrush(theme.IsDarkMode() ? D2D1::ColorF(0.12f, 0.22f, 0.36f, 1.0f) : D2D1::ColorF(0.000f, 0.400f, 0.850f, 1.0f), &activePillBg);
                if (activePillBg) pRT->FillRoundedRectangle(rrcTab, activePillBg.Get());
            } else if (isHover) {
                pRT->FillRoundedRectangle(rrcTab, theme.brushItemHover.Get());
            }

            float textLeftX = curX + config.ScaleF(8.0f);
            if (tab->shellType == TerminalShellType::DebugConsole) {
                D2D1_RECT_F rcBug = D2D1::RectF(curX + config.ScaleF(6.0f), tabY + config.ScaleF(4.0f),
                                                curX + config.ScaleF(22.0f), tabY + tabH - config.ScaleF(4.0f));
                ID2D1Brush* bugBrush = isActive ? theme.brushTextWhite.Get() : (m_pDbgGreenBrush ? m_pDbgGreenBrush.Get() : theme.brushTextSecondary.Get());
                m_icons.DrawBug(pRT, rcBug, bugBrush, 1.35f);
                textLeftX = curX + config.ScaleF(24.0f);
            }

            // Tab Title Text (or inline rename input)
            D2D1_RECT_F rcTabText = D2D1::RectF(textLeftX, tabY, curX + tabW - (tab->canClose ? config.ScaleF(20.0f) : config.ScaleF(8.0f)), tabY + tabH);
            if (static_cast<int>(i) == m_renamingTabIdx) {
                Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> renameBg;
                pRT->CreateSolidColorBrush(theme.IsDarkMode() ? D2D1::ColorF(0.08f, 0.09f, 0.12f, 1.0f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), &renameBg);
                D2D1_RECT_F rcRename = D2D1::RectF(rcTabText.left - config.ScaleF(2.0f), tabY + config.ScaleF(2.0f), rcTabText.right, tabY + tabH - config.ScaleF(2.0f));
                if (renameBg) pRT->FillRectangle(rcRename, renameBg.Get());
                pRT->DrawRectangle(rcRename, theme.brushBrandAccent.Get(), 1.2f);
                std::wstring disp = m_renameBuffer + L"|";
                pRT->DrawText(disp.c_str(), static_cast<UINT32>(disp.length()),
                              theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontButtonCenter.Get(),
                              rcTabText, theme.brushTextWhite.Get());
            } else {
                ID2D1Brush* textBrush = isActive ? theme.brushTextWhite.Get() : theme.brushTextSecondary.Get();
                pRT->DrawText(tab->title.c_str(), static_cast<UINT32>(tab->title.length()),
                              theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontButtonCenter.Get(),
                              rcTabText, textBrush);
            }

            // Close 'x' button on tab (un-Xable if !tab->canClose, e.g. "Git Logs")
            if (tab->canClose) {
                float closeX = curX + tabW - config.ScaleF(16.0f);
                float closeY = tabY + tabH / 2.0f;
                tab->closeBounds = D2D1::RectF(closeX - config.ScaleF(6.0f), tabY + config.ScaleF(4.0f),
                                               closeX + config.ScaleF(6.0f), tabY + tabH - config.ScaleF(4.0f));

                float xr = config.ScaleF(3.0f);
                ID2D1Brush* closeBrush = (static_cast<int>(i) == m_hoveredCloseIdx) ? theme.brushCloseHoverBg.Get() : theme.brushTextMuted.Get();
                pRT->DrawLine(D2D1::Point2F(closeX - xr, closeY - xr), D2D1::Point2F(closeX + xr, closeY + xr), closeBrush, 1.2f);
                pRT->DrawLine(D2D1::Point2F(closeX + xr, closeY - xr), D2D1::Point2F(closeX - xr, closeY + xr), closeBrush, 1.2f);
            } else {
                tab->closeBounds = D2D1::RectF(0.0f, 0.0f, 0.0f, 0.0f);
            }

            curX += tabW + config.ScaleF(4.0f);
        }

        // '+' Button (New tab)
        m_newTabBtnBounds = D2D1::RectF(curX, btnY, curX + btnSize, btnY + btnSize);
        if (m_hoverNewTab) {
            D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(m_newTabBtnBounds, 3.0f, 3.0f);
            pRT->FillRoundedRectangle(rrc, theme.brushItemHover.Get());
        }
        float ncx = curX + btnSize / 2.0f;
        float ncy = btnY + btnSize / 2.0f;
        pRT->DrawLine(D2D1::Point2F(ncx - nr, ncy), D2D1::Point2F(ncx + nr, ncy), theme.brushTextPrimary.Get(), 1.4f);
        pRT->DrawLine(D2D1::Point2F(ncx, ncy - nr), D2D1::Point2F(ncx, ncy + nr), theme.brushTextPrimary.Get(), 1.4f);
        curX += btnSize + config.ScaleF(2.0f);

        // 'v' Chevron Dropdown Button (Image 2)
        m_shellDropdownBtnBounds = D2D1::RectF(curX, btnY, curX + btnSize, btnY + btnSize);
        if (m_hoverShellDropdown || m_showShellMenu) {
            D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(m_shellDropdownBtnBounds, 3.0f, 3.0f);
            pRT->FillRoundedRectangle(rrc, theme.brushItemHover.Get());
        }
        float scx = curX + btnSize / 2.0f;
        float scy = btnY + btnSize / 2.0f;
        float sr = config.ScaleF(3.0f);
        pRT->DrawLine(D2D1::Point2F(scx - sr, scy - sr * 0.5f), D2D1::Point2F(scx, scy + sr * 0.7f), theme.brushTextSecondary.Get(), 1.3f);
        pRT->DrawLine(D2D1::Point2F(scx, scy + sr * 0.7f), D2D1::Point2F(scx + sr, scy - sr * 0.5f), theme.brushTextSecondary.Get(), 1.3f);
        pRT->PopAxisAlignedClip();
    } else {
        m_newTabBtnBounds = D2D1::RectF(0.0f, 0.0f, 0.0f, 0.0f);
        m_shellDropdownBtnBounds = D2D1::RectF(0.0f, 0.0f, 0.0f, 0.0f);
        for (auto& tab : m_tabs) {
            tab->tabBounds = D2D1::RectF(0.0f, 0.0f, 0.0f, 0.0f);
            tab->closeBounds = D2D1::RectF(0.0f, 0.0f, 0.0f, 0.0f);
        }
    }

    // =========================================================================
    // Right Controls: '...' (Options) and '-' (Minimize)
    // NOTE: AI Agents is EXCLUDED per user instruction ("DONT INCLIUDE THE ONE IN DRAW X")
    // =========================================================================
    float rightX = x + w - config.ScaleF(8.0f);

    // '-' Minimize / Close Panel Button
    rightX -= btnSize;
    m_minimizeBtnBounds = D2D1::RectF(rightX, btnY, rightX + btnSize, btnY + btnSize);
    if (m_hoverMinimize) {
        D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(m_minimizeBtnBounds, 3.0f, 3.0f);
        pRT->FillRoundedRectangle(rrc, theme.brushItemHover.Get());
    }
    float mcx = rightX + btnSize / 2.0f;
    float mcy = btnY + btnSize / 2.0f;
    pRT->DrawLine(D2D1::Point2F(mcx - nr, mcy), D2D1::Point2F(mcx + nr, mcy), theme.brushTextSecondary.Get(), 1.4f);

    // Full Screen / Maximize / Restore Button
    rightX -= (btnSize + config.ScaleF(4.0f));
    m_fullScreenBtnBounds = D2D1::RectF(rightX, btnY, rightX + btnSize, btnY + btnSize);
    if (m_hoverFullScreen) {
        D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(m_fullScreenBtnBounds, 3.0f, 3.0f);
        pRT->FillRoundedRectangle(rrc, theme.brushItemHover.Get());
    }
    float fcx = rightX + btnSize / 2.0f;
    float fcy = btnY + btnSize / 2.0f;
    float fSize = config.ScaleF(4.5f);
    if (!m_isFullScreen) {
        // Draw maximize single square box
        pRT->DrawRectangle(D2D1::RectF(fcx - fSize, fcy - fSize, fcx + fSize, fcy + fSize), theme.brushTextSecondary.Get(), 1.2f);
    } else {
        // Draw restore double overlapping boxes
        pRT->DrawRectangle(D2D1::RectF(fcx - fSize + 2.0f, fcy - fSize - 2.0f, fcx + fSize + 2.0f, fcy + fSize - 2.0f), theme.brushTextSecondary.Get(), 1.0f);
        pRT->DrawRectangle(D2D1::RectF(fcx - fSize - 1.0f, fcy - fSize + 1.0f, fcx + fSize - 1.0f, fcy + fSize + 1.0f), theme.brushTextSecondary.Get(), 1.2f);
    }

    // Undock (↗) / Dock-Back (↙) Floating Window Button
    rightX -= (btnSize + config.ScaleF(4.0f));
    m_undockBtnBounds = D2D1::RectF(rightX, btnY, rightX + btnSize, btnY + btnSize);
    if (m_hoverUndock || m_dockPosition == 3) {
        D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(m_undockBtnBounds, 3.0f, 3.0f);
        pRT->FillRoundedRectangle(rrc, (m_dockPosition == 3) ? theme.brushBrandAccent.Get() : theme.brushItemHover.Get());
    }
    {
        ID2D1Brush* uBrush = (m_dockPosition == 3) ? theme.brushTextWhite.Get() : theme.brushTextSecondary.Get();
        float ucx = rightX + btnSize * 0.5f;
        float ucy = btnY + btnSize * 0.5f;
        float ur = config.ScaleF(4.3f);
        pRT->DrawLine(D2D1::Point2F(ucx - ur, ucy - ur), D2D1::Point2F(ucx, ucy - ur), uBrush, 1.2f);
        pRT->DrawLine(D2D1::Point2F(ucx - ur, ucy - ur), D2D1::Point2F(ucx - ur, ucy + ur), uBrush, 1.2f);
        pRT->DrawLine(D2D1::Point2F(ucx - ur, ucy + ur), D2D1::Point2F(ucx + ur, ucy + ur), uBrush, 1.2f);
        pRT->DrawLine(D2D1::Point2F(ucx + ur, ucy + ur), D2D1::Point2F(ucx + ur, ucy), uBrush, 1.2f);
        if (m_dockPosition != 3) {
            // Up-right arrow (↗) to undock into floating window
            pRT->DrawLine(D2D1::Point2F(ucx - config.ScaleF(0.5f), ucy + config.ScaleF(0.5f)),
                          D2D1::Point2F(ucx + ur, ucy - ur), uBrush, 1.35f);
            pRT->DrawLine(D2D1::Point2F(ucx + ur, ucy - ur),
                          D2D1::Point2F(ucx + ur - config.ScaleF(3.3f), ucy - ur), uBrush, 1.35f);
            pRT->DrawLine(D2D1::Point2F(ucx + ur, ucy - ur),
                          D2D1::Point2F(ucx + ur, ucy - ur + config.ScaleF(3.3f)), uBrush, 1.35f);
        } else {
            // Down-left arrow (↙) to dock back into main window
            pRT->DrawLine(D2D1::Point2F(ucx + ur + config.ScaleF(0.5f), ucy - ur - config.ScaleF(0.5f)),
                          D2D1::Point2F(ucx - config.ScaleF(1.0f), ucy + config.ScaleF(1.0f)), uBrush, 1.35f);
            pRT->DrawLine(D2D1::Point2F(ucx - config.ScaleF(1.0f), ucy + config.ScaleF(1.0f)),
                          D2D1::Point2F(ucx - config.ScaleF(1.0f), ucy - config.ScaleF(2.2f)), uBrush, 1.35f);
            pRT->DrawLine(D2D1::Point2F(ucx - config.ScaleF(1.0f), ucy + config.ScaleF(1.0f)),
                          D2D1::Point2F(ucx + config.ScaleF(2.2f), ucy + config.ScaleF(1.0f)), uBrush, 1.35f);
        }
    }

    // Split Terminal Button [|] (Images 4 & 5)
    rightX -= (btnSize + config.ScaleF(4.0f));
    m_splitBtnBounds = D2D1::RectF(rightX, btnY, rightX + btnSize, btnY + btnSize);
    bool isSplitActive = IsActiveTabSplit();
    if (m_hoverSplitBtn || isSplitActive) {
        D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(m_splitBtnBounds, 3.0f, 3.0f);
        pRT->FillRoundedRectangle(rrc, isSplitActive ? theme.brushBrandAccent.Get() : theme.brushItemHover.Get());
    }
    float scxSplit = rightX + btnSize / 2.0f;
    float scySplit = btnY + btnSize / 2.0f;
    float sSizeSplit = config.ScaleF(4.5f);
    ID2D1Brush* splitBrush = isSplitActive ? theme.brushTextWhite.Get() : theme.brushTextSecondary.Get();
    pRT->DrawRectangle(D2D1::RectF(scxSplit - sSizeSplit, scySplit - sSizeSplit, scxSplit + sSizeSplit, scySplit + sSizeSplit), splitBrush, 1.2f);
    pRT->DrawLine(D2D1::Point2F(scxSplit, scySplit - sSizeSplit), D2D1::Point2F(scxSplit, scySplit + sSizeSplit), splitBrush, 1.2f);

    // '...' Options Menu Button (Circled in Green in Image 3)
    rightX -= (btnSize + config.ScaleF(4.0f));
    m_optionsBtnBounds = D2D1::RectF(rightX, btnY, rightX + btnSize, btnY + btnSize);
    if (m_hoverOptions || m_showOptionsMenu) {
        D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(m_optionsBtnBounds, 3.0f, 3.0f);
        pRT->FillRoundedRectangle(rrc, theme.brushItemHover.Get());
    }
    float ocx = rightX + btnSize / 2.0f;
    float ocy = btnY + btnSize / 2.0f;
    float dotR = config.ScaleF(1.3f);
    pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(ocx, ocy - config.ScaleF(5.0f)), dotR, dotR), theme.brushTextSecondary.Get());
    pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(ocx, ocy), dotR, dotR), theme.brushTextSecondary.Get());
    pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(ocx, ocy + config.ScaleF(5.0f)), dotR, dotR), theme.brushTextSecondary.Get());

    // =========================================================================
    // Debug Toolbar Controls: Continue, Step Over, Step Into, Step Out, Restart, Stop
    // Rendered when Debug session is active (Reinforced toolbar pill with tooltips)
    // =========================================================================
    if (m_isDebugActive) {
        EnsureDebugBrushes(pRT, theme);
        const bool isPaused = IsDebugPaused();
        float dbgBtnW = config.ScaleF(24.0f);
        float dbgSpacing = config.ScaleF(3.0f);
        float numBtns = 7.0f;
        float totalToolbarW = numBtns * dbgBtnW + (numBtns - 1.0f) * dbgSpacing + config.ScaleF(8.0f);

        rightX -= config.ScaleF(8.0f);
        float toolbarRight = rightX;
        float toolbarLeft = toolbarRight - totalToolbarW;
        float toolbarTop = btnY - config.ScaleF(1.0f);
        float toolbarBottom = btnY + btnSize + config.ScaleF(1.0f);

        // Reinforced toolbar container backdrop
        D2D1_ROUNDED_RECT rrcToolbar = D2D1::RoundedRect(
            D2D1::RectF(toolbarLeft, toolbarTop, toolbarRight, toolbarBottom), 4.0f, 4.0f);
        if (m_pDbgToolbarBgBrush) pRT->FillRoundedRectangle(rrcToolbar, m_pDbgToolbarBgBrush.Get());
        pRT->DrawRoundedRectangle(rrcToolbar, theme.brushBorderSubtle ? theme.brushBorderSubtle.Get() : theme.brushItemHover.Get(), 0.8f);

        // 7. Stop Debugging (Shift+F5)
        float curBtnX = toolbarRight - config.ScaleF(4.0f) - dbgBtnW;
        m_debugStopBounds = D2D1::RectF(curBtnX, btnY, curBtnX + dbgBtnW, btnY + btnSize);
        if (m_hoveredDebugAction == DebugAction::Stop) {
            pRT->FillRoundedRectangle(D2D1::RoundedRect(m_debugStopBounds, 3.0f, 3.0f), theme.brushItemHover.Get());
        }
        if (m_pDbgStopBrush) {
            LucideIcons::DrawDebugActionIcon(pRT, m_debugStopBounds, 7, m_pDbgStopBrush.Get(), 1.45f);
        }

        // 6. Restart Session (Ctrl+Shift+F5)
        curBtnX -= (dbgBtnW + dbgSpacing);
        m_debugRestartBounds = D2D1::RectF(curBtnX, btnY, curBtnX + dbgBtnW, btnY + btnSize);
        if (m_hoveredDebugAction == DebugAction::Restart) {
            pRT->FillRoundedRectangle(D2D1::RoundedRect(m_debugRestartBounds, 3.0f, 3.0f), theme.brushItemHover.Get());
        }
        if (m_pDbgRestartBrush) {
            LucideIcons::DrawDebugActionIcon(pRT, m_debugRestartBounds, 6, m_pDbgRestartBrush.Get(), 1.45f);
        }

        // 5. Step Out (Shift+F11)
        curBtnX -= (dbgBtnW + dbgSpacing);
        m_debugStepOutBounds = D2D1::RectF(curBtnX, btnY, curBtnX + dbgBtnW, btnY + btnSize);
        if (m_hoveredDebugAction == DebugAction::StepOut) {
            pRT->FillRoundedRectangle(D2D1::RoundedRect(m_debugStepOutBounds, 3.0f, 3.0f), theme.brushItemHover.Get());
        }
        ID2D1Brush* stepB = isPaused ? static_cast<ID2D1Brush*>(m_pDbgStepBrush.Get()) : static_cast<ID2D1Brush*>(m_pDbgDimBrush.Get());
        if (stepB) {
            LucideIcons::DrawDebugActionIcon(pRT, m_debugStepOutBounds, 5, stepB, 1.45f);
        }

        // 4. Step Into (F11)
        curBtnX -= (dbgBtnW + dbgSpacing);
        m_debugStepIntoBounds = D2D1::RectF(curBtnX, btnY, curBtnX + dbgBtnW, btnY + btnSize);
        if (m_hoveredDebugAction == DebugAction::StepInto) {
            pRT->FillRoundedRectangle(D2D1::RoundedRect(m_debugStepIntoBounds, 3.0f, 3.0f), theme.brushItemHover.Get());
        }
        if (stepB) {
            LucideIcons::DrawDebugActionIcon(pRT, m_debugStepIntoBounds, 4, stepB, 1.45f);
        }

        // 3. Step Over (F10)
        curBtnX -= (dbgBtnW + dbgSpacing);
        m_debugStepOverBounds = D2D1::RectF(curBtnX, btnY, curBtnX + dbgBtnW, btnY + btnSize);
        if (m_hoveredDebugAction == DebugAction::StepOver) {
            pRT->FillRoundedRectangle(D2D1::RoundedRect(m_debugStepOverBounds, 3.0f, 3.0f), theme.brushItemHover.Get());
        }
        if (stepB) {
            LucideIcons::DrawDebugActionIcon(pRT, m_debugStepOverBounds, 3, stepB, 1.45f);
        }

        // 2. Pause (F6)
        curBtnX -= (dbgBtnW + dbgSpacing);
        m_debugPauseBounds = D2D1::RectF(curBtnX, btnY, curBtnX + dbgBtnW, btnY + btnSize);
        if (m_hoveredDebugAction == DebugAction::Pause) {
            pRT->FillRoundedRectangle(D2D1::RoundedRect(m_debugPauseBounds, 3.0f, 3.0f), theme.brushItemHover.Get());
        }
        ID2D1Brush* pauseB = (!isPaused || !m_useDapBackend) ? static_cast<ID2D1Brush*>(m_pDbgPauseBrush.Get()) : static_cast<ID2D1Brush*>(m_pDbgDimBrush.Get());
        if (pauseB) {
            LucideIcons::DrawDebugActionIcon(pRT, m_debugPauseBounds, 2, pauseB, 1.45f);
        }

        // 1. Continue (F5)
        curBtnX -= (dbgBtnW + dbgSpacing);
        m_debugContinueBounds = D2D1::RectF(curBtnX, btnY, curBtnX + dbgBtnW, btnY + btnSize);
        if (m_hoveredDebugAction == DebugAction::Continue) {
            pRT->FillRoundedRectangle(D2D1::RoundedRect(m_debugContinueBounds, 3.0f, 3.0f), theme.brushItemHover.Get());
        }
        ID2D1Brush* contB = isPaused ? static_cast<ID2D1Brush*>(m_pDbgContinueBrush.Get()) : static_cast<ID2D1Brush*>(m_pDbgDimBrush.Get());
        if (contB) {
            LucideIcons::DrawDebugActionIcon(pRT, m_debugContinueBounds, 1, contB, 1.45f);
        }

        rightX = toolbarLeft - config.ScaleF(6.0f);
    } else {
        m_debugContinueBounds = {};
        m_debugPauseBounds = {};
        m_debugStepOverBounds = {};
        m_debugStepIntoBounds = {};
        m_debugStepOutBounds = {};
        m_debugRestartBounds = {};
        m_debugStopBounds = {};
    }
}

void TerminalPanel::RenderContent(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config,
                                 float x, float y, float w, float h) {
    if (m_activeTabIdx < 0 || m_activeTabIdx >= static_cast<int>(m_tabs.size())) return;
    auto* primaryTab = m_tabs[m_activeTabIdx].get();
    if (!primaryTab) return;

    if (primaryTab->splitTab) {
        float splitterW = config.ScaleF(4.0f);
        float totalW = w;
        float leftW = (totalW - splitterW) * primaryTab->splitRatio;
        float rightW = totalW - splitterW - leftW;

        D2D1_RECT_F leftBounds = D2D1::RectF(x, y, x + leftW, y + h);
        primaryTab->paneBounds = leftBounds;

        D2D1_RECT_F splitterBounds = D2D1::RectF(x + leftW, y, x + leftW + splitterW, y + h);
        primaryTab->splitSplitterBounds = splitterBounds;

        D2D1_RECT_F rightBounds = D2D1::RectF(x + leftW + splitterW, y, x + totalW, y + h);
        primaryTab->splitTab->paneBounds = rightBounds;

        // Render left pane
        RenderSinglePane(pRT, theme, config, primaryTab, leftBounds, primaryTab->activeSplitIndex == 0);

        // Render vertical splitter bar
        ID2D1Brush* splitterBrush = m_isSplitDragging ? theme.brushBrandAccent.Get() : theme.brushBorderSubtle.Get();
        pRT->FillRectangle(splitterBounds, splitterBrush);

        // Render right pane
        RenderSinglePane(pRT, theme, config, primaryTab->splitTab.get(), rightBounds, primaryTab->activeSplitIndex == 1);
    } else {
        primaryTab->paneBounds = D2D1::RectF(x, y, x + w, y + h);
        RenderSinglePane(pRT, theme, config, primaryTab, primaryTab->paneBounds, true);
    }
}

void TerminalPanel::RenderSinglePane(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config,
                                     TerminalTab* tab, const D2D1_RECT_F& fullBounds, bool isFocused) {
    if (!tab) return;

    D2D1_RECT_F bounds = fullBounds;
    D2D1_RECT_F inspectorBounds{};
    D2D1_RECT_F railBounds{};
    const bool isDbgTab = (tab->shellType == TerminalShellType::DebugConsole);
    if (isDbgTab && (fullBounds.right - fullBounds.left) >= config.ScaleF(200.0f)) {
        float railW = config.ScaleF(34.0f);
        railBounds = D2D1::RectF(fullBounds.left, fullBounds.top, fullBounds.left + railW, fullBounds.bottom);
        bounds.left = railBounds.right;
        RenderDebugActionRail(pRT, theme, config, railBounds);
    } else if (isDbgTab) {
        m_dbgRailBounds = {};
    }
    if (!isDbgTab) {
        m_dbgRailBounds = {};
        m_debugInspectorBounds = {};
    }
    bool showInspector = isDbgTab && ((bounds.right - bounds.left) >= config.ScaleF(460.0f));
    if (showInspector) {
        float inspW = (std::clamp)((bounds.right - bounds.left) * 0.38f, config.ScaleF(230.0f), config.ScaleF(430.0f));
        inspectorBounds = D2D1::RectF(bounds.left, bounds.top, bounds.left + inspW, bounds.bottom);
        bounds.left = inspectorBounds.right + 1.0f;
    } else if (isDbgTab) {
        m_debugInspectorBounds = {};
    }

    pRT->PushAxisAlignedClip(bounds, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    // Active pane highlight border (when split)
    if (IsActiveTabSplit() && isFocused) {
        pRT->DrawRectangle(bounds, theme.brushBrandAccent.Get(), 1.0f);
    }

    // Split pane badge and close button (if split and this is the right split tab)
    if (IsActiveTabSplit() && tab != m_tabs[m_activeTabIdx].get()) {
        float badgeW = config.ScaleF(static_cast<float>(tab->title.length() * 6 + 28));
        float badgeH = config.ScaleF(18.0f);
        float badgeX = bounds.right - badgeW - config.ScaleF(8.0f);
        float badgeY = bounds.top + config.ScaleF(4.0f);
        D2D1_RECT_F rcBadge = D2D1::RectF(badgeX, badgeY, badgeX + badgeW, badgeY + badgeH);
        D2D1_ROUNDED_RECT rrcBadge = D2D1::RoundedRect(rcBadge, 3.0f, 3.0f);

        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> badgeBrush;
        pRT->CreateSolidColorBrush(theme.IsDarkMode() ? D2D1::ColorF(0.14f, 0.16f, 0.20f, 0.90f) : D2D1::ColorF(0.90f, 0.92f, 0.95f, 0.90f), &badgeBrush);
        if (badgeBrush) pRT->FillRoundedRectangle(rrcBadge, badgeBrush.Get());

        D2D1_RECT_F rcBadgeText = D2D1::RectF(badgeX + config.ScaleF(6.0f), badgeY, badgeX + badgeW - config.ScaleF(14.0f), badgeY + badgeH);
        pRT->DrawText(tab->title.c_str(), static_cast<UINT32>(tab->title.length()),
                      theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontButtonCenter.Get(),
                      rcBadgeText, theme.brushTextSecondary.Get());

        // Split close button 'x'
        float cx = badgeX + badgeW - config.ScaleF(8.0f);
        float cy = badgeY + badgeH / 2.0f;
        float cr = config.ScaleF(3.0f);
        tab->splitCloseBounds = D2D1::RectF(cx - cr - 2.0f, cy - cr - 2.0f, cx + cr + 2.0f, cy + cr + 2.0f);
        pRT->DrawLine(D2D1::Point2F(cx - cr, cy - cr), D2D1::Point2F(cx + cr, cy + cr), theme.brushTextMuted.Get(), 1.2f);
        pRT->DrawLine(D2D1::Point2F(cx + cr, cy - cr), D2D1::Point2F(cx - cr, cy + cr), theme.brushTextMuted.Get(), 1.2f);
    }

    std::lock_guard<std::mutex> lock(tab->bufferMutex);

    bool isDebugConsole = (tab->shellType == TerminalShellType::DebugConsole);
    float debugBarH = isDebugConsole ? config.ScaleF(26.0f) : 0.0f;
    float debugEvalH = isDebugConsole ? config.ScaleF(26.0f) : 0.0f;

    float padX = config.ScaleF(12.0f);
    float padY = config.ScaleF(6.0f) + debugBarH;
    float padBottom = config.ScaleF(22.0f) + debugEvalH;
    float lineH = config.ScaleF(17.0f);

    // If Debug Console, render top filter bar (Image 3)
    if (isDebugConsole) {
        D2D1_RECT_F rcToolbar = D2D1::RectF(bounds.left, bounds.top, bounds.right, bounds.top + debugBarH);
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> barBg;
        pRT->CreateSolidColorBrush(theme.IsDarkMode() ? D2D1::ColorF(0.10f, 0.11f, 0.14f, 0.95f) : D2D1::ColorF(0.92f, 0.94f, 0.96f, 0.98f), &barBg);
        pRT->FillRectangle(rcToolbar, barBg.Get());
        pRT->DrawLine(D2D1::Point2F(bounds.left, bounds.top + debugBarH),
                      D2D1::Point2F(bounds.right, bounds.top + debugBarH),
                      theme.brushBorderSubtle.Get(), 0.8f);

        IDWriteTextFormat* uiFmt = theme.fontMenuItem ? theme.fontMenuItem.Get() : theme.fontBody.Get();
        // Filter search input
        float filterW = config.ScaleF(156.0f);
        D2D1_ROUNDED_RECT rrcFilter = D2D1::RoundedRect(
            D2D1::RectF(bounds.left + config.ScaleF(10.0f), bounds.top + config.ScaleF(3.0f),
                        bounds.left + config.ScaleF(10.0f) + filterW, bounds.top + debugBarH - config.ScaleF(3.0f)),
            4.0f, 4.0f);
        m_dbgFilterInputBounds = rrcFilter.rect;
        if (m_dbgFilterInputFocused && theme.brushBrandAccent) {
            pRT->DrawRoundedRectangle(rrcFilter, theme.brushBrandAccent.Get(), 1.1f);
        } else {
            pRT->DrawRoundedRectangle(rrcFilter, theme.brushBorderSubtle.Get(), 0.8f);
        }
        std::wstring filterText = m_dbgFilterQuery.empty()
            ? (m_dbgFilterInputFocused ? L"|" : L"Filter output...")
            : (m_dbgFilterInputFocused ? (m_dbgFilterQuery + L"|") : m_dbgFilterQuery);
        if (uiFmt) {
            pRT->DrawText(filterText.c_str(), static_cast<UINT32>(filterText.length()),
                          uiFmt,
                          D2D1::RectF(rrcFilter.rect.left + config.ScaleF(8.0f), rrcFilter.rect.top + config.ScaleF(2.0f),
                                      rrcFilter.rect.right - config.ScaleF(6.0f), rrcFilter.rect.bottom),
                          m_dbgFilterQuery.empty() ? theme.brushTextMuted.Get() : theme.brushTextPrimary.Get(),
                          D2D1_DRAW_TEXT_OPTIONS_CLIP);
        }

        // Category chips: All (●), Info, Errors (dynamic live count + clickable filter)
        size_t dbgErrorCount = 0;
        for (const auto& ln : tab->lines) {
            if (IsLikelyTerminalErrorLine(ln.rawText) ||
                ln.rawText.find(L"Exception") != std::wstring::npos ||
                ln.rawText.find(L"[Error]") != std::wstring::npos) {
                ++dbgErrorCount;
            }
        }
        std::wstring errChipLabel = L"Errors (" + std::to_wstring(dbgErrorCount) + L")";

        float chipX = rrcFilter.rect.right + config.ScaleF(10.0f);
        auto drawChip = [&](const std::wstring& txt, D2D1_COLOR_F dotCol, bool active, D2D1_RECT_F& outBounds) {
            float cW = config.ScaleF(static_cast<float>(txt.length() * 6.8f + 22.0f));
            D2D1_RECT_F rcChip = D2D1::RectF(chipX, bounds.top + config.ScaleF(3.0f), chipX + cW, bounds.top + debugBarH - config.ScaleF(3.0f));
            outBounds = rcChip;
            if (active) {
                pRT->FillRoundedRectangle(D2D1::RoundedRect(rcChip, 4.0f, 4.0f), theme.brushTreeSelected.Get());
            }
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> dotBrush;
            pRT->CreateSolidColorBrush(dotCol, &dotBrush);
            pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(chipX + config.ScaleF(8.0f), bounds.top + debugBarH / 2.0f), 2.5f, 2.5f), dotBrush.Get());
            if (uiFmt) {
                pRT->DrawText(txt.c_str(), static_cast<UINT32>(txt.length()), uiFmt,
                              D2D1::RectF(chipX + config.ScaleF(15.0f), rcChip.top + config.ScaleF(2.0f), rcChip.right - config.ScaleF(4.0f), rcChip.bottom),
                              active ? theme.brushTextWhite.Get() : theme.brushTextSecondary.Get(),
                              D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
            chipX += cW + config.ScaleF(6.0f);
        };
        drawChip(L"All", D2D1::ColorF(0.35f, 0.82f, 0.98f), m_debugConsoleFilterMode == 0, m_dbgFilterAllBounds);
        drawChip(L"Info", D2D1::ColorF(0.20f, 0.85f, 0.55f), m_debugConsoleFilterMode == 1, m_dbgFilterInfoBounds);
        drawChip(errChipLabel, D2D1::ColorF(0.92f, 0.35f, 0.35f), m_debugConsoleFilterMode == 2, m_dbgFilterErrorsBounds);

        // Clear console button on right
        float clrW = config.ScaleF(108.0f);
        m_clearConsoleBtnBounds = D2D1::RectF(bounds.right - clrW - config.ScaleF(10.0f), bounds.top + config.ScaleF(3.0f),
                                             bounds.right - config.ScaleF(10.0f), bounds.top + debugBarH - config.ScaleF(3.0f));
        if (m_hoverClearConsole) {
            pRT->FillRoundedRectangle(D2D1::RoundedRect(m_clearConsoleBtnBounds, 4.0f, 4.0f), theme.brushItemHover.Get());
        }
        std::wstring clrText = L"Clear Console";
        if (uiFmt) {
            pRT->DrawText(clrText.c_str(), static_cast<UINT32>(clrText.length()), uiFmt,
                          D2D1::RectF(m_clearConsoleBtnBounds.left + config.ScaleF(8.0f), m_clearConsoleBtnBounds.top + config.ScaleF(2.0f),
                                      m_clearConsoleBtnBounds.right - config.ScaleF(6.0f), m_clearConsoleBtnBounds.bottom),
                          m_hoverClearConsole ? theme.brushTextWhite.Get() : theme.brushTextSecondary.Get(),
                          D2D1_DRAW_TEXT_OPTIONS_CLIP);
        }
    } else {
        m_clearConsoleBtnBounds = {};
        m_dbgFilterAllBounds = {};
        m_dbgFilterInfoBounds = {};
        m_dbgFilterErrorsBounds = {};
        m_dbgFilterInputBounds = {};
        m_dbgEvalBarBounds = {};
    }

    float availableH = (bounds.bottom - bounds.top) - padY - padBottom;
    float maxVisibleLines = availableH > 0.0f ? (availableH / lineH) : 1.0f;

    std::vector<size_t> displayLineIndices;
    if (isDebugConsole && (m_debugConsoleFilterMode != 0 || !m_dbgFilterQuery.empty())) {
        std::wstring qLower = m_dbgFilterQuery;
        for (auto& ch : qLower) ch = static_cast<wchar_t>(towlower(ch));
        displayLineIndices.reserve(tab->lines.size());
        for (size_t li = 0; li < tab->lines.size(); ++li) {
            const auto& lnTxt = tab->lines[li].rawText;
            bool isErr = IsLikelyTerminalErrorLine(lnTxt) ||
                         lnTxt.find(L"Exception") != std::wstring::npos ||
                         lnTxt.find(L"[Error]") != std::wstring::npos;
            if (m_debugConsoleFilterMode == 2 && !isErr) continue;
            if (m_debugConsoleFilterMode == 1 && isErr) continue;
            if (!qLower.empty()) {
                std::wstring lLower = lnTxt;
                for (auto& ch : lLower) ch = static_cast<wchar_t>(towlower(ch));
                if (lLower.find(qLower) == std::wstring::npos) continue;
            }
            displayLineIndices.push_back(li);
        }
    }

    const bool usingFilterIndices = isDebugConsole && m_debugConsoleFilterMode != 0;
    size_t totalLines = usingFilterIndices ? displayLineIndices.size() : tab->lines.size();
    size_t maxScroll = (totalLines > static_cast<size_t>(maxVisibleLines)) ? (totalLines - static_cast<size_t>(maxVisibleLines)) : 0;
    if (tab->scrollOffsetLines > static_cast<int>(maxScroll)) {
        tab->scrollOffsetLines = static_cast<int>(maxScroll);
    }
    if (tab->scrollOffsetLines < 0) {
        tab->scrollOffsetLines = 0;
    }
    size_t startLine = (maxScroll > 0) ? (maxScroll - static_cast<size_t>(tab->scrollOffsetLines)) : 0;

    m_visibleUrls.clear();
    m_visibleProblemLinks.clear();

    float curY = bounds.top + padY;
    float curX = bounds.left + padX;

    // DirectWrite character advance width using Medium Normal terminal font
    float charW = config.ScaleF(7.8f);
    IDWriteTextFormat* termFmt = theme.fontTerminal ? theme.fontTerminal.Get() : theme.fontCode.Get();
    if (theme.dwriteFactory && termFmt) {
        Microsoft::WRL::ComPtr<IDWriteTextLayout> pLayout;
        if (SUCCEEDED(theme.dwriteFactory->CreateTextLayout(L"M", 1, termFmt, 1000.0f, lineH, &pLayout))) {
            DWRITE_TEXT_METRICS tm{};
            if (SUCCEEDED(pLayout->GetMetrics(&tm))) {
                charW = tm.widthIncludingTrailingWhitespace;
            }
        }
    }

    m_uiScale = config.dpiScale;

    if (tab->isConPty && tab->isAlive.load()) {
        short targetCols = (std::max)(short{ 30 }, (std::min)(short{ 320 }, static_cast<short>((bounds.right - bounds.left - padX * 2.0f) / (std::max)(4.0f, charW))));
        short targetRows = (std::max)(short{ 8 }, (std::min)(short{ 120 }, static_cast<short>(availableH / (std::max)(8.0f, lineH))));
        if (targetCols != tab->conPtyCols || targetRows != tab->conPtyRows) {
            if (auto resizePty = GetResizePseudoConsoleFn()) {
                std::lock_guard<std::mutex> ptyLk(tab->ptyMutex);
                if (tab->hPC) {
                    resizePty(tab->hPC, COORD{ targetCols, targetRows });
                    tab->conPtyCols = targetCols;
                    tab->conPtyRows = targetRows;
                }
            }
        }
    }

    if (tab->isConPty && tab->shellType == TerminalShellType::Custom && tab->isAlive.load()) {
        bool allBlank = true;
        for (const auto& ln : tab->lines) {
            for (wchar_t ch : ln.rawText) {
                if (ch != L' ' && ch != L'\t' && ch != L'\r' && ch != L'\n') {
                    allBlank = false;
                    break;
                }
            }
            if (!allBlank) break;
        }
        if (allBlank && termFmt && theme.brushTextSecondary) {
            std::wstring waitMsg = L"Connecting remote session (" + tab->title + L")...";
            D2D1_RECT_F rcWait = D2D1::RectF(bounds.left + padX, curY, bounds.right - padX, curY + lineH);
            pRT->DrawText(waitMsg.c_str(), static_cast<UINT32>(waitMsg.size()), termFmt, rcWait, theme.brushTextSecondary.Get());
            pRT->PopAxisAlignedClip();
            return;
        }
    }

    for (size_t l = startLine; l < totalLines && (curY + lineH) <= (bounds.bottom - padBottom + 2.0f); ++l) {
        const size_t actualLineIdx = usingFilterIndices ? displayLineIndices[l] : l;
        const auto& line = tab->lines[actualLineIdx];
        curX = bounds.left + padX;

        // Render Find-in-Terminal highlights for line l (#41)
        if (m_showFindBar && !m_findQuery.empty() && !m_findMatches.empty() && tab == GetActiveTab()) {
            const int lInt = static_cast<int>(l);
            for (size_t mi = 0; mi < m_findMatches.size(); ++mi) {
                const auto& m = m_findMatches[mi];
                if (m.line != lInt) continue;
                float mx = bounds.left + padX + static_cast<float>(m.col) * charW;
                float mw = static_cast<float>(m.len) * charW;
                D2D1_RECT_F rcM = D2D1::RectF(mx, curY + 1.0f, mx + mw, curY + lineH - 1.0f);
                bool isCurrent = (static_cast<int>(mi) == m_findMatchIdx);
                Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> findBr;
                pRT->CreateSolidColorBrush(
                    isCurrent ? D2D1::ColorF(0.95f, 0.56f, 0.12f, 0.48f)
                              : D2D1::ColorF(0.95f, 0.80f, 0.25f, 0.24f), &findBr);
                if (findBr) {
                    pRT->FillRectangle(rcM, findBr.Get());
                    if (isCurrent) {
                        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> rimBr;
                        pRT->CreateSolidColorBrush(D2D1::ColorF(1.0f, 0.72f, 0.22f, 0.95f), &rimBr);
                        if (rimBr) pRT->DrawRectangle(rcM, rimBr.Get(), 1.0f);
                    }
                }
            }
        }

        // Render selection highlight background for line l
        if (tab->selection.hasSelection()) {
            TerminalPos selStart = tab->selection.getStart();
            TerminalPos selEnd = tab->selection.getEnd();
            int lInt = static_cast<int>(l);
            if (lInt >= selStart.line && lInt <= selEnd.line) {
                std::wstring fullLineText = line.rawText;
                if (!isDebugConsole && l == totalLines - 1 && !tab->currentInputLine.empty()) {
                    fullLineText += tab->currentInputLine;
                }
                int startCol = 0;
                int endCol = static_cast<int>(fullLineText.length());

                if (lInt == selStart.line && lInt == selEnd.line) {
                    startCol = (std::max)(0, (std::min)(selStart.col, static_cast<int>(fullLineText.length())));
                    endCol = (std::max)(0, (std::min)(selEnd.col, static_cast<int>(fullLineText.length())));
                } else if (lInt == selStart.line) {
                    startCol = (std::max)(0, (std::min)(selStart.col, static_cast<int>(fullLineText.length())));
                    endCol = static_cast<int>(fullLineText.length()) + 1;
                } else if (lInt == selEnd.line) {
                    startCol = 0;
                    endCol = (std::max)(0, (std::min)(selEnd.col, static_cast<int>(fullLineText.length())));
                } else {
                    startCol = 0;
                    endCol = static_cast<int>(fullLineText.length()) + 1;
                }

                if (endCol > startCol) {
                    float selLeft = bounds.left + padX + static_cast<float>(startCol) * charW;
                    float selRight = bounds.left + padX + static_cast<float>(endCol) * charW;
                    D2D1_RECT_F rcSel = D2D1::RectF(selLeft, curY, selRight, curY + lineH);
                    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brushSel;
                    pRT->CreateSolidColorBrush(D2D1::ColorF(0.18f, 0.48f, 0.90f, 0.42f), &brushSel);
                    if (brushSel) pRT->FillRectangle(rcSel, brushSel.Get());
                }
            }
        }

        // Auto-detect genuine error lines (stdout or non-colored stderr lines)
        bool isLineError = IsLikelyTerminalErrorLine(line.rawText);

        auto formattedSpans = FormatTerminalLine(line, isLineError, tab->workingDir);

        for (const auto& span : formattedSpans) {
            float spanW = static_cast<float>(span.text.length()) * charW;
            D2D1_RECT_F rcSpan = D2D1::RectF(curX, curY, curX + spanW + 50.0f, curY + lineH);

            D2D1_COLOR_F drawColor = theme.IsDarkMode() ? span.color : AdaptTerminalColorForLight(span.color);
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> spanBrush;
            pRT->CreateSolidColorBrush(drawColor, &spanBrush);
            if (spanBrush) {
                pRT->DrawText(span.text.c_str(), static_cast<UINT32>(span.text.length()),
                              termFmt, rcSpan, spanBrush.Get());
            }

            // Detect hyperlinks directly within span.text for pixel-perfect Ctrl+Click hitboxes
            size_t searchPos = 0;
            while (searchPos < span.text.length()) {
                size_t pHttp = span.text.find(L"http://", searchPos);
                size_t pHttps = span.text.find(L"https://", searchPos);
                size_t uStart = std::wstring::npos;
                if (pHttp != std::wstring::npos && pHttps != std::wstring::npos) {
                    uStart = (std::min)(pHttp, pHttps);
                } else if (pHttp != std::wstring::npos) {
                    uStart = pHttp;
                } else {
                    uStart = pHttps;
                }

                if (uStart == std::wstring::npos) break;

                size_t uEnd = uStart;
                while (uEnd < span.text.length()) {
                    wchar_t uc = span.text[uEnd];
                    if (uc == L' ' || uc == L'\t' || uc == L'\r' || uc == L'\n' || uc == L'"' || uc == L'\'' || uc == L'<' || uc == L'>' || uc == L')' || uc == L']') {
                        break;
                    }
                    uEnd++;
                }

                if (uEnd > uStart) {
                    std::wstring uStr = span.text.substr(uStart, uEnd - uStart);
                    float uX = curX + static_cast<float>(uStart) * charW;
                    float uW = static_cast<float>(uStr.length()) * charW;
                    D2D1_RECT_F uRc = D2D1::RectF(uX, curY, uX + uW, curY + lineH);
                    m_visibleUrls.push_back({ uStr, uRc });

                    if ((GetKeyState(VK_CONTROL) & 0x8000) != 0) {
                        pRT->DrawLine(
                            D2D1::Point2F(uX, curY + lineH - 2.0f),
                            D2D1::Point2F(uX + uW, curY + lineH - 2.0f),
                            theme.brushBrandAccent.Get() ? theme.brushBrandAccent.Get() : theme.brushTextPrimary.Get(),
                            1.2f
                        );
                    }
                }
                searchPos = uEnd + 1;
            }

            curX += spanW;
        }

        if (line.hasProblemMatch && line.problemLinkLen > 0) {
            float pX = bounds.left + padX + static_cast<float>(line.problemLinkStart) * charW;
            float pW = static_cast<float>(line.problemLinkLen) * charW;
            D2D1_RECT_F pRc = D2D1::RectF(pX, curY, pX + pW, curY + lineH);
            m_visibleProblemLinks.push_back({ line.problemFile, line.problemLine1, line.problemCol1, pRc });
            if ((GetKeyState(VK_CONTROL) & 0x8000) != 0) {
                Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> pmBrush;
                pRT->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.72f, 0.20f, 0.95f), &pmBrush);
                if (pmBrush) {
                    pRT->DrawLine(D2D1::Point2F(pX, curY + lineH - 2.0f),
                                  D2D1::Point2F(pX + pW, curY + lineH - 2.0f),
                                  pmBrush.Get(), 1.3f);
                }
            }
        } else if (!line.rawText.empty() && line.rawText.find(L'.') != std::wstring::npos &&
                   (line.rawText.find(L':') != std::wstring::npos || line.rawText.find(L'(') != std::wstring::npos)) {
            std::wstring arbFile;
            int arbLine1 = 1, arbCol1 = 1;
            size_t arbStart = 0, arbLen = 0;
            if (ParseArbitraryFileLineCol(line.rawText, tab->workingDir, arbFile, arbLine1, arbCol1, arbStart, arbLen) && arbLen > 0) {
                float pX = bounds.left + padX + static_cast<float>(arbStart) * charW;
                float pW = static_cast<float>(arbLen) * charW;
                D2D1_RECT_F pRc = D2D1::RectF(pX, curY, pX + pW, curY + lineH);
                m_visibleProblemLinks.push_back({ arbFile, arbLine1, arbCol1, pRc });
                if ((GetKeyState(VK_CONTROL) & 0x8000) != 0) {
                    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> arbBrush;
                    pRT->CreateSolidColorBrush(D2D1::ColorF(0.38f, 0.76f, 0.98f, 0.95f), &arbBrush);
                    if (arbBrush) {
                        pRT->DrawLine(D2D1::Point2F(pX, curY + lineH - 2.0f),
                                      D2D1::Point2F(pX + pW, curY + lineH - 2.0f),
                                      arbBrush.Get(), 1.2f);
                    }
                }
            }
        }

        // Render typed command line in real-time (normal terminal only; DebugConsole uses bottom eval bar)
        if (!isDebugConsole && l == totalLines - 1 && !tab->currentInputLine.empty()) {
            auto inputSpans = TokenizeCommandLineWithLinuxRules(tab->currentInputLine, tab->workingDir);
            for (const auto& span : inputSpans) {
                float spanW = static_cast<float>(span.text.length()) * charW;
                D2D1_RECT_F rcSpan = D2D1::RectF(curX, curY, curX + spanW + 50.0f, curY + lineH);
                D2D1_COLOR_F drawColor = theme.IsDarkMode() ? span.color : AdaptTerminalColorForLight(span.color);
                Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> spanBrush;
                pRT->CreateSolidColorBrush(drawColor, &spanBrush);
                if (spanBrush) {
                    pRT->DrawText(span.text.c_str(), static_cast<UINT32>(span.text.length()),
                                  termFmt, rcSpan, spanBrush.Get());
                }
                curX += spanW;
            }
        }

        // Blinking cursor '█' at active cursor position (normal terminal only)
        if (isFocused && !isDebugConsole) {
            bool blinkOn = ((GetTickCount64() / 500) % 2 == 0);
            if (tab->isConPty && tab->isAlive.load()) {
                if (tab->conPtyCursorVisible && l == tab->conPtyCursorLine && blinkOn) {
                    float caretX = bounds.left + padX + static_cast<float>(tab->conPtyCursorCol) * charW;
                    float cursorW = config.ScaleF(7.5f);
                    float cursorH = lineH - config.ScaleF(2.0f);
                    D2D1_RECT_F rcCursor = D2D1::RectF(caretX, curY + 1.0f, caretX + cursorW, curY + 1.0f + cursorH);
                    pRT->FillRectangle(rcCursor, theme.brushTextPrimary.Get());
                }
            } else if (l == totalLines - 1 && blinkOn) {
                int safeCursorCol = (std::max)(0, (std::min)(tab->inputCursorCol, static_cast<int>(tab->currentInputLine.length())));
                float caretX = curX - static_cast<float>(static_cast<int>(tab->currentInputLine.length()) - safeCursorCol) * charW;
                float cursorW = config.ScaleF(7.5f);
                float cursorH = lineH - config.ScaleF(2.0f);
                D2D1_RECT_F rcCursor = D2D1::RectF(caretX, curY + 1.0f, caretX + cursorW, curY + 1.0f + cursorH);
                pRT->FillRectangle(rcCursor, theme.brushTextPrimary.Get());
            }
        }

        // Command Block gutter decoration + duration badge + hover Copy / Re-run actions (#10)
        for (size_t bi = 0; bi < tab->commandBlocks.size(); ++bi) {
            auto& blk = const_cast<TerminalCommandBlock&>(tab->commandBlocks[bi]);
            if (blk.startLine != actualLineIdx) continue;
            blk.rowBounds = D2D1::RectF(bounds.left, curY, bounds.right, curY + lineH);
            blk.copyBtnBounds = {};
            blk.rerunBtnBounds = {};

            const float dotR = config.ScaleF(3.2f);
            const float dotCx = bounds.left + (std::max)(config.ScaleF(5.5f), padX * 0.45f);
            const float dotCy = curY + lineH * 0.5f;
            D2D1_COLOR_F dotCol = !blk.completed
                ? D2D1::ColorF(0.28f, 0.65f, 0.98f, 0.95f)
                : (blk.exitCode == 0
                    ? D2D1::ColorF(0.18f, 0.80f, 0.45f, 0.95f)
                    : D2D1::ColorF(0.95f, 0.34f, 0.36f, 0.95f));
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> dotBr;
            pRT->CreateSolidColorBrush(dotCol, &dotBr);
            if (dotBr) {
                pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dotCx, dotCy), dotR, dotR), dotBr.Get());
            }

            const bool isHoveredBlk = (static_cast<int>(bi) == m_hoveredCmdBlockIdx) ||
                (m_lastMousePt.x >= bounds.left && m_lastMousePt.x <= bounds.right &&
                 m_lastMousePt.y >= curY && m_lastMousePt.y <= curY + lineH);

            uint64_t elapsedMs = blk.completed
                ? (blk.endTick >= blk.startTick ? (blk.endTick - blk.startTick) : 0)
                : (GetTickCount64() >= blk.startTick ? (GetTickCount64() - blk.startTick) : 0);

            float rightCursor = bounds.right - config.ScaleF(10.0f);
            if (isHoveredBlk && termFmt) {
                const float btnH = (std::max)(14.0f, lineH - config.ScaleF(2.0f));
                const float btnY = curY + (lineH - btnH) * 0.5f;
                const float rerunW = config.ScaleF(54.0f);
                const float copyW = config.ScaleF(44.0f);
                blk.rerunBtnBounds = D2D1::RectF(rightCursor - rerunW, btnY, rightCursor, btnY + btnH);
                rightCursor -= (rerunW + config.ScaleF(4.0f));
                blk.copyBtnBounds = D2D1::RectF(rightCursor - copyW, btnY, rightCursor, btnY + btnH);
                rightCursor -= (copyW + config.ScaleF(6.0f));

                Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> pillBg, pillRim;
                pRT->CreateSolidColorBrush(theme.IsDarkMode() ? D2D1::ColorF(0.18f, 0.21f, 0.27f, 0.92f) : D2D1::ColorF(0.90f, 0.92f, 0.96f, 0.95f), &pillBg);
                pRT->CreateSolidColorBrush(theme.IsDarkMode() ? D2D1::ColorF(0.35f, 0.42f, 0.55f, 0.70f) : D2D1::ColorF(0.62f, 0.68f, 0.78f, 0.75f), &pillRim);
                if (pillBg) {
                    pRT->FillRoundedRectangle(D2D1::RoundedRect(blk.copyBtnBounds, config.ScaleF(3.0f), config.ScaleF(3.0f)), pillBg.Get());
                    pRT->FillRoundedRectangle(D2D1::RoundedRect(blk.rerunBtnBounds, config.ScaleF(3.0f), config.ScaleF(3.0f)), pillBg.Get());
                }
                if (pillRim) {
                    pRT->DrawRoundedRectangle(D2D1::RoundedRect(blk.copyBtnBounds, config.ScaleF(3.0f), config.ScaleF(3.0f)), pillRim.Get(), 1.0f);
                    pRT->DrawRoundedRectangle(D2D1::RoundedRect(blk.rerunBtnBounds, config.ScaleF(3.0f), config.ScaleF(3.0f)), pillRim.Get(), 1.0f);
                }
                if (theme.brushTextPrimary) {
                    IDWriteTextFormat* badgeFmt = theme.fontBadge.Get() ? theme.fontBadge.Get() : termFmt;
                    pRT->DrawText(L"Copy", 4, badgeFmt,
                                  D2D1::RectF(blk.copyBtnBounds.left + config.ScaleF(6.0f), blk.copyBtnBounds.top, blk.copyBtnBounds.right, blk.copyBtnBounds.bottom),
                                  theme.brushTextPrimary.Get());
                    pRT->DrawText(L"Re-run", 6, badgeFmt,
                                  D2D1::RectF(blk.rerunBtnBounds.left + config.ScaleF(6.0f), blk.rerunBtnBounds.top, blk.rerunBtnBounds.right, blk.rerunBtnBounds.bottom),
                                  theme.brushTextPrimary.Get());
                }
            }

            if (elapsedMs >= 50 || blk.exitCode != 0) {
                wchar_t durBuf[64]{};
                if (elapsedMs >= 1000) {
                    swprintf_s(durBuf, L"%.1fs", static_cast<double>(elapsedMs) / 1000.0);
                } else {
                    swprintf_s(durBuf, L"%llums", static_cast<unsigned long long>(elapsedMs));
                }
                std::wstring badge = durBuf;
                if (blk.completed && blk.exitCode != 0) {
                    badge += L" [";
                    badge += std::to_wstring(blk.exitCode);
                    badge += L"]";
                }
                const float badgeW = config.ScaleF(6.5f) * static_cast<float>(badge.size()) + config.ScaleF(8.0f);
                D2D1_RECT_F rcBadge = D2D1::RectF(rightCursor - badgeW, curY + config.ScaleF(1.0f), rightCursor, curY + lineH - config.ScaleF(1.0f));
                Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> badgeFg;
                pRT->CreateSolidColorBrush(blk.exitCode == 0 ? D2D1::ColorF(0.56f, 0.76f, 0.62f, 0.90f) : D2D1::ColorF(0.95f, 0.45f, 0.45f, 0.95f), &badgeFg);
                if (badgeFg && (theme.fontBadge || termFmt)) {
                    pRT->DrawText(badge.c_str(), static_cast<UINT32>(badge.size()),
                                  theme.fontBadge.Get() ? theme.fontBadge.Get() : termFmt, rcBadge, badgeFg.Get());
                }
            }
            break;
        }

        curY += lineH;
    }

    // Vertical scrollbar on right if content overflows
    if (totalLines > static_cast<size_t>(maxVisibleLines) && maxScroll > 0) {
        float sbW = config.ScaleF(4.0f);
        float sbRight = bounds.right - config.ScaleF(2.0f);
        float sbLeft = sbRight - sbW;
        float sbTop = bounds.top + padY;
        float sbH = availableH;

        float thumbH = (std::max)(config.ScaleF(14.0f), sbH * (maxVisibleLines / static_cast<float>(totalLines)));
        float thumbY = sbTop + (static_cast<float>(maxScroll - tab->scrollOffsetLines) / static_cast<float>(maxScroll)) * (sbH - thumbH);

        D2D1_ROUNDED_RECT rrcSb = D2D1::RoundedRect(D2D1::RectF(sbLeft, thumbY, sbRight, thumbY + thumbH), 2.0f, 2.0f);
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> sbBrush;
        pRT->CreateSolidColorBrush(theme.IsDarkMode() ? D2D1::ColorF(0.40f, 0.42f, 0.48f, 0.6f) : D2D1::ColorF(0.65f, 0.65f, 0.70f, 0.7f), &sbBrush);
        if (sbBrush) pRT->FillRoundedRectangle(rrcSb, sbBrush.Get());
    }

    // Bottom div under terminal so letters don't stick to bottom border (Image 2)
    D2D1_RECT_F bottomDiv = D2D1::RectF(bounds.left, bounds.bottom - padBottom, bounds.right, bounds.bottom);
    D2D1_COLOR_F bottomDivColor = theme.IsDarkMode() ? D2D1::ColorF(0.07f, 0.07f, 0.08f, 1.0f) : D2D1::ColorF(0.94f, 0.94f, 0.95f, 1.0f);
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> divBrush;
    pRT->CreateSolidColorBrush(bottomDivColor, &divBrush);
    if (divBrush) pRT->FillRectangle(bottomDiv, divBrush.Get());
    pRT->DrawLine(D2D1::Point2F(bounds.left, bounds.bottom - padBottom), D2D1::Point2F(bounds.right, bounds.bottom - padBottom), theme.brushBorderSubtle.Get(), 0.5f);

    // Dedicated Bottom Evaluation Bar for Debug Console
    if (isDebugConsole) {
        D2D1_RECT_F rcEval = D2D1::RectF(bounds.left, bounds.bottom - debugEvalH, bounds.right, bounds.bottom);
        m_dbgEvalBarBounds = rcEval;
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> evalBg;
        pRT->CreateSolidColorBrush(theme.IsDarkMode() ? D2D1::ColorF(0.08f, 0.09f, 0.12f, 0.98f) : D2D1::ColorF(0.94f, 0.955f, 0.975f, 0.98f), &evalBg);
        pRT->FillRectangle(rcEval, evalBg.Get());
        pRT->DrawLine(D2D1::Point2F(bounds.left, rcEval.top), D2D1::Point2F(bounds.right, rcEval.top), theme.brushBorderSubtle.Get(), 0.8f);

        // Prompt glyph "❯"
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> promptBrush;
        pRT->CreateSolidColorBrush(theme.IsDarkMode() ? D2D1::ColorF(0.35f, 0.82f, 0.98f) : D2D1::ColorF(0.00f, 0.40f, 0.85f), &promptBrush);
        pRT->DrawText(L"❯", 1, termFmt,
                      D2D1::RectF(rcEval.left + config.ScaleF(10.0f), rcEval.top + config.ScaleF(4.0f),
                                 rcEval.left + config.ScaleF(24.0f), rcEval.bottom),
                      promptBrush.Get());

        float textStartX = rcEval.left + config.ScaleF(26.0f);
        if (tab->currentInputLine.empty()) {
            std::wstring evalPlaceholder = L"Evaluate expression in context (e.g. document.title, location.href, 1 + 1)...";
            pRT->DrawText(evalPlaceholder.c_str(), static_cast<UINT32>(evalPlaceholder.length()),
                          termFmt,
                          D2D1::RectF(textStartX, rcEval.top + config.ScaleF(4.0f), rcEval.right - config.ScaleF(10.0f), rcEval.bottom),
                          theme.brushTextMuted.Get());
        } else {
            pRT->DrawText(tab->currentInputLine.c_str(), static_cast<UINT32>(tab->currentInputLine.length()),
                          termFmt,
                          D2D1::RectF(textStartX, rcEval.top + config.ScaleF(4.0f), rcEval.right - config.ScaleF(10.0f), rcEval.bottom),
                          theme.brushTextPrimary.Get());
        }

        // Always draw caret '|' in eval bar when eval bar has focus (including when empty!)
        if (isFocused && !m_debugWatchInputFocused && !m_dbgFilterInputFocused) {
            int safeCursorCol = (std::max)(0, (std::min)(tab->inputCursorCol, static_cast<int>(tab->currentInputLine.length())));
            float caretX = textStartX + static_cast<float>(safeCursorCol) * charW;
            pRT->FillRectangle(D2D1::RectF(caretX, rcEval.top + config.ScaleF(5.0f), caretX + 1.6f, rcEval.bottom - config.ScaleF(5.0f)),
                               theme.brushTextPrimary.Get());
        }
    }

    // Floating Find-in-Terminal Bar (Ctrl+F) (#41)
    if (m_showFindBar && tab == GetActiveTab()) {
        float barW = (std::min)(config.ScaleF(300.0f), (std::max)(config.ScaleF(180.0f), (bounds.right - bounds.left) - config.ScaleF(16.0f)));
        float barH = config.ScaleF(28.0f);
        float barX = bounds.right - barW - config.ScaleF(10.0f);
        float barY = bounds.top + config.ScaleF(6.0f);
        m_findBarBounds = D2D1::RectF(barX, barY, barX + barW, barY + barH);

        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> fBg;
        pRT->CreateSolidColorBrush(theme.IsDarkMode() ? D2D1::ColorF(0.11f, 0.12f, 0.15f, 0.96f)
                                                      : D2D1::ColorF(0.97f, 0.98f, 1.0f, 0.96f), &fBg);
        if (fBg) pRT->FillRoundedRectangle(D2D1::RoundedRect(m_findBarBounds, 4.0f, 4.0f), fBg.Get());
        pRT->DrawRoundedRectangle(D2D1::RoundedRect(m_findBarBounds, 4.0f, 4.0f),
                                  m_findFocused ? theme.brushBrandAccent.Get() : theme.brushBorderSubtle.Get(), 1.1f);

        float btnW = config.ScaleF(20.0f);
        float btnH = config.ScaleF(20.0f);
        float btnY = barY + config.ScaleF(4.0f);
        float bx = m_findBarBounds.right - config.ScaleF(4.0f) - btnW;
        m_findCloseBounds = D2D1::RectF(bx, btnY, bx + btnW, btnY + btnH);
        bx -= (btnW + config.ScaleF(2.0f));
        m_findNextBounds = D2D1::RectF(bx, btnY, bx + btnW, btnY + btnH);
        bx -= (btnW + config.ScaleF(2.0f));
        m_findPrevBounds = D2D1::RectF(bx, btnY, bx + btnW, btnY + btnH);
        bx -= (btnW + config.ScaleF(2.0f));
        m_findCaseBounds = D2D1::RectF(bx, btnY, bx + btnW, btnY + btnH);

        float cntW = config.ScaleF(46.0f);
        D2D1_RECT_F rcCnt = D2D1::RectF(bx - cntW - config.ScaleF(2.0f), btnY, bx - config.ScaleF(2.0f), btnY + btnH);
        m_findInputBounds = D2D1::RectF(barX + config.ScaleF(6.0f), btnY, rcCnt.left - config.ScaleF(4.0f), btnY + btnH);

        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> inBg;
        pRT->CreateSolidColorBrush(theme.IsDarkMode() ? D2D1::ColorF(0.07f, 0.08f, 0.10f, 1.0f)
                                                      : D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), &inBg);
        if (inBg) pRT->FillRoundedRectangle(D2D1::RoundedRect(m_findInputBounds, 2.5f, 2.5f), inBg.Get());

        IDWriteTextFormat* fSmall = theme.fontHint.Get() ? theme.fontHint.Get() : termFmt;
        if (m_findQuery.empty()) {
            pRT->DrawText(L"Find...", 7, fSmall,
                          D2D1::RectF(m_findInputBounds.left + 4.0f, m_findInputBounds.top + 2.0f,
                                      m_findInputBounds.right - 2.0f, m_findInputBounds.bottom),
                          theme.brushTextMuted.Get());
        } else {
            pRT->DrawText(m_findQuery.c_str(), static_cast<UINT32>(m_findQuery.length()), fSmall,
                          D2D1::RectF(m_findInputBounds.left + 4.0f, m_findInputBounds.top + 2.0f,
                                      m_findInputBounds.right - 2.0f, m_findInputBounds.bottom),
                          theme.brushTextWhite.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
        }

        std::wstring cntTxt = m_findMatches.empty()
            ? (m_findQuery.empty() ? L"" : L"0/0")
            : (std::to_wstring(m_findMatchIdx + 1) + L"/" + std::to_wstring(m_findMatches.size()));
        if (!cntTxt.empty()) {
            pRT->DrawText(cntTxt.c_str(), static_cast<UINT32>(cntTxt.length()), fSmall, rcCnt, theme.brushTextSecondary.Get());
        }

        auto drawFindBtn = [&](const D2D1_RECT_F& rc, const wchar_t* lbl, bool active) {
            if (active) {
                pRT->FillRoundedRectangle(D2D1::RoundedRect(rc, 2.5f, 2.5f), theme.brushBrandAccent.Get());
            }
            pRT->DrawText(lbl, static_cast<UINT32>(wcslen(lbl)), fSmall,
                          D2D1::RectF(rc.left + 3.0f, rc.top + 2.0f, rc.right, rc.bottom),
                          active ? theme.brushTextWhite.Get() : theme.brushTextSecondary.Get());
        };
        drawFindBtn(m_findCaseBounds, L"Aa", m_findCaseSensitive);
        drawFindBtn(m_findPrevBounds, L"▲", false);
        drawFindBtn(m_findNextBounds, L"▼", false);
        drawFindBtn(m_findCloseBounds, L"✕", false);
    } else if (!m_showFindBar) {
        m_findBarBounds = {};
        m_findInputBounds = {};
        m_findPrevBounds = {};
        m_findNextBounds = {};
        m_findCaseBounds = {};
        m_findCloseBounds = {};
    }

    pRT->PopAxisAlignedClip();

    if (showInspector) {
        RenderDebugInspector(pRT, theme, config, inspectorBounds);
    }
}

// =============================================================================
// Shell Dropdown Menu (Image 2)
// =============================================================================

void TerminalPanel::RenderShellMenu(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config) {
    if (m_availableProfiles.empty()) {
        RebuildAvailableProfiles();
    }

    float itemH = config.ScaleF(24.0f);
    float menuW = config.ScaleF(210.0f);
    float menuH = config.ScaleF(static_cast<float>(m_availableProfiles.size() * 24 + 14));
    float menuX = m_shellDropdownBtnBounds.left;
    float menuY = m_shellDropdownBtnBounds.bottom + config.ScaleF(2.0f);

    m_shellMenuBounds = D2D1::RectF(menuX, menuY, menuX + menuW, menuY + menuH);
    D2D1_ROUNDED_RECT rrcMenu = D2D1::RoundedRect(m_shellMenuBounds, 4.0f, 4.0f);

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> menuBgBrush;
    pRT->CreateSolidColorBrush(theme.IsDarkMode() ? D2D1::ColorF(0.14f, 0.15f, 0.18f, 0.98f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.98f), &menuBgBrush);
    if (menuBgBrush) pRT->FillRoundedRectangle(rrcMenu, menuBgBrush.Get());
    pRT->DrawRoundedRectangle(rrcMenu, theme.brushBorderSubtle.Get(), 1.0f);

    float itemY = menuY + config.ScaleF(6.0f);

    for (size_t i = 0; i < m_availableProfiles.size(); ++i) {
        const auto& profile = m_availableProfiles[i];
        D2D1_RECT_F rcItem = D2D1::RectF(menuX + 4.0f, itemY, menuX + menuW - 4.0f, itemY + itemH);
        if (static_cast<int>(i) == m_hoveredShellMenuItem) {
            D2D1_ROUNDED_RECT rrcItem = D2D1::RoundedRect(rcItem, 3.0f, 3.0f);
            pRT->FillRoundedRectangle(rrcItem, theme.brushBrandAccent.Get());
        }

        std::wstring label = profile.name;
        D2D1_RECT_F rcText = D2D1::RectF(menuX + config.ScaleF(14.0f), itemY, menuX + menuW - 4.0f, itemY + itemH);
        ID2D1Brush* brush = (static_cast<int>(i) == m_hoveredShellMenuItem) ? theme.brushTextWhite.Get() : theme.brushTextPrimary.Get();
        pRT->DrawText(label.c_str(), static_cast<UINT32>(label.length()),
                      theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontButtonCenter.Get(),
                      rcText, brush);

        itemY += itemH;
    }
}

// =============================================================================
// Options Dropdown Menu (Image 4)
// =============================================================================

void TerminalPanel::RenderOptionsMenu(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float clientH) {
    float menuW = config.ScaleF(185.0f);
    float itemH = config.ScaleF(22.0f);
    float sepH = config.ScaleF(6.0f);

    struct MenuItemDef {
        int id;
        std::wstring title;
        bool hasSubmenu;
        bool isSep;
    };
    std::vector<MenuItemDef> items = {
        { 0, L"Terminal Engine", true, false },
        { 1, L"⚙ Settings", false, false },
        { -1, L"", false, true },
        { 3, L"Close All", false, false },
        { 4, m_showToolbar ? L"✓ Show Toolbar" : L"  Show Toolbar", false, false },
        { 5, IsActiveTabSplit() ? L"Ungroup Tabs" : L"Group Tabs", false, false },
        { 6, L"View Mode", true, false },
        { 7, L"Move to", true, false },
        { 8, L"Resize", true, false },
        { -1, L"", false, true },
        { 10, L"Remove from Sidebar", false, false }
    };

    float menuH = config.ScaleF(8.0f);
    for (const auto& it : items) {
        menuH += it.isSep ? sepH : itemH;
    }

    float menuX = m_optionsBtnBounds.right - menuW;
    float menuY = m_optionsBtnBounds.bottom + config.ScaleF(2.0f);
    if (clientH > 0.0f && menuY + menuH > clientH - config.ScaleF(24.0f)) {
        if (m_optionsBtnBounds.top - menuH >= config.ScaleF(32.0f)) {
            menuY = m_optionsBtnBounds.top - menuH - config.ScaleF(2.0f);
        } else {
            menuY = (std::max)(config.ScaleF(36.0f), clientH - config.ScaleF(24.0f) - menuH - config.ScaleF(4.0f));
        }
    }
    m_optionsMenuBounds = D2D1::RectF(menuX, menuY, menuX + menuW, menuY + menuH);
    D2D1_ROUNDED_RECT rrcMenu = D2D1::RoundedRect(m_optionsMenuBounds, 4.0f, 4.0f);

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> menuBgBrush;
    pRT->CreateSolidColorBrush(theme.IsDarkMode() ? D2D1::ColorF(0.14f, 0.15f, 0.18f, 0.98f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.98f), &menuBgBrush);
    if (menuBgBrush) pRT->FillRoundedRectangle(rrcMenu, menuBgBrush.Get());
    pRT->DrawRoundedRectangle(rrcMenu, theme.brushBorderSubtle.Get(), 1.0f);

    m_optionsItemBounds.assign(items.size(), D2D1::RectF(0, 0, 0, 0));
    float itemY = menuY + config.ScaleF(4.0f);

    for (size_t i = 0; i < items.size(); ++i) {
        if (items[i].isSep) {
            pRT->DrawLine(D2D1::Point2F(menuX + 6.0f, itemY + sepH / 2.0f),
                          D2D1::Point2F(menuX + menuW - 6.0f, itemY + sepH / 2.0f),
                          theme.brushBorderSubtle.Get(), 1.0f);
            itemY += sepH;
            continue;
        }

        D2D1_RECT_F rcItem = D2D1::RectF(menuX + 4.0f, itemY, menuX + menuW - 4.0f, itemY + itemH);
        m_optionsItemBounds[i] = rcItem;

        if (static_cast<int>(i) == m_hoveredOptionsMenuItem) {
            D2D1_ROUNDED_RECT rrcItem = D2D1::RoundedRect(rcItem, 3.0f, 3.0f);
            pRT->FillRoundedRectangle(rrcItem, theme.brushBrandAccent.Get());
        }

        D2D1_RECT_F rcText = D2D1::RectF(menuX + config.ScaleF(12.0f), itemY, menuX + menuW - config.ScaleF(20.0f), itemY + itemH);
        ID2D1Brush* brush = (static_cast<int>(i) == m_hoveredOptionsMenuItem) ? theme.brushTextWhite.Get() : theme.brushTextPrimary.Get();
        pRT->DrawText(items[i].title.c_str(), static_cast<UINT32>(items[i].title.length()),
                      theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontButtonCenter.Get(),
                      rcText, brush);

        if (items[i].hasSubmenu) {
            float arrX = menuX + menuW - config.ScaleF(12.0f);
            float arrY = itemY + itemH / 2.0f;
            float ar = config.ScaleF(3.0f);
            pRT->DrawLine(D2D1::Point2F(arrX - ar, arrY - ar), D2D1::Point2F(arrX, arrY), brush, 1.2f);
            pRT->DrawLine(D2D1::Point2F(arrX, arrY), D2D1::Point2F(arrX - ar, arrY + ar), brush, 1.2f);
        }

        itemY += itemH;
    }

    // Helper lambda to draw any submenu
    auto drawSubmenu = [&](const std::vector<std::wstring>& subItems,
                           float parentItemTop,
                           float subW,
                           D2D1_RECT_F& outSubBounds,
                           std::vector<D2D1_RECT_F>& outItemBounds,
                           int hoveredIdx,
                           int sepIndex = -1) {
        float totalSubH = config.ScaleF(8.0f) + itemH * static_cast<float>(subItems.size()) + (sepIndex >= 0 ? sepH : 0.0f);
        float subX = menuX - subW - config.ScaleF(2.0f);
        if (subX < config.ScaleF(4.0f)) subX = menuX + menuW + config.ScaleF(2.0f);
        float subY = parentItemTop;
        float maxBottom = (clientH > 0.0f) ? (clientH - config.ScaleF(24.0f)) : m_panelBounds.bottom;
        if (subY + totalSubH > maxBottom) {
            subY = (std::max)(config.ScaleF(36.0f), maxBottom - totalSubH - config.ScaleF(4.0f));
        }
        if (subY < config.ScaleF(4.0f)) {
            subY = config.ScaleF(4.0f);
        }

        outSubBounds = D2D1::RectF(subX, subY, subX + subW, subY + totalSubH);
        D2D1_ROUNDED_RECT rrcSub = D2D1::RoundedRect(outSubBounds, 4.0f, 4.0f);
        if (menuBgBrush) pRT->FillRoundedRectangle(rrcSub, menuBgBrush.Get());
        pRT->DrawRoundedRectangle(rrcSub, theme.brushBorderSubtle.Get(), 1.0f);

        outItemBounds.assign(subItems.size(), D2D1::RectF(0, 0, 0, 0));
        float sy = subY + config.ScaleF(4.0f);

        for (size_t s = 0; s < subItems.size(); ++s) {
            if (static_cast<int>(s) == sepIndex) {
                pRT->DrawLine(D2D1::Point2F(subX + 6.0f, sy + sepH / 2.0f),
                              D2D1::Point2F(subX + subW - 6.0f, sy + sepH / 2.0f),
                              theme.brushBorderSubtle.Get(), 1.0f);
                sy += sepH;
            }

            D2D1_RECT_F rcSubItem = D2D1::RectF(subX + 4.0f, sy, subX + subW - 4.0f, sy + itemH);
            outItemBounds[s] = rcSubItem;

            if (static_cast<int>(s) == hoveredIdx) {
                D2D1_ROUNDED_RECT rrc = D2D1::RoundedRect(rcSubItem, 3.0f, 3.0f);
                pRT->FillRoundedRectangle(rrc, theme.brushBrandAccent.Get());
            }

            ID2D1Brush* subBrush = (static_cast<int>(s) == hoveredIdx) ? theme.brushTextWhite.Get() : theme.brushTextPrimary.Get();
            D2D1_RECT_F rcSubText = D2D1::RectF(subX + config.ScaleF(10.0f), sy, subX + subW - config.ScaleF(8.0f), sy + itemH);
            pRT->DrawText(subItems[s].c_str(), static_cast<UINT32>(subItems[s].length()),
                          theme.fontMenuItem.Get() ? theme.fontMenuItem.Get() : theme.fontButtonCenter.Get(),
                          rcSubText, subBrush);
            sy += itemH;
        }
    };

    // 1. Terminal Engine Submenu (Item 0)
    if (m_showEngineSubmenu || m_hoveredOptionsMenuItem == 0) {
        std::vector<std::wstring> engineItems = {
            (m_defaultShellProfile == 0 ? L"✓ PowerShell" : L"  PowerShell"),
            (m_defaultShellProfile == 1 ? L"✓ Command Prompt" : L"  Command Prompt"),
            (m_defaultShellProfile == 2 ? L"✓ Git Bash" : L"  Git Bash"),
            (m_defaultShellProfile == 3 ? L"✓ Node.js REPL" : L"  Node.js REPL"),
            (m_defaultShellProfile == 4 ? L"✓ Python" : L"  Python"),
            (m_engineType == 0 ? L"✓ Modern 2026 Engine" : L"  Modern 2026 Engine"),
            (m_engineType == 1 ? L"✓ Classic PTY Engine" : L"  Classic PTY Engine")
        };
        drawSubmenu(engineItems, m_optionsItemBounds[0].top, config.ScaleF(175.0f),
                    m_engineSubmenuBounds, m_engineSubmenuItemBounds, m_hoveredEngineSubmenuItem, 5);
    }

    // 2. View Mode Submenu (Item 6)
    if (m_showViewModeSubmenu || m_hoveredOptionsMenuItem == 6) {
        std::vector<std::wstring> viewItems = {
            (!m_isFullScreen && m_height >= config.ScaleF(220.0f) ? L"✓ Standard (Docked)" : L"  Standard (Docked)"),
            (m_isFullScreen ? L"✓ Maximized" : L"  Maximized"),
            (!m_isFullScreen && m_height < config.ScaleF(220.0f) ? L"✓ Compact" : L"  Compact")
        };
        drawSubmenu(viewItems, m_optionsItemBounds[6].top, config.ScaleF(160.0f),
                    m_viewModeSubmenuBounds, m_viewModeSubmenuItemBounds, m_hoveredViewModeSubmenuItem);
    }

    // 3. Move to Submenu (Item 7)
    if (m_showMoveToSubmenu || m_hoveredOptionsMenuItem == 7) {
        std::vector<std::wstring> moveItems = {
            (m_dockPosition == 0 ? L"✓ Panel (Bottom)" : L"  Panel (Bottom)"),
            (m_dockPosition == 1 ? L"✓ Editor Area" : L"  Editor Area"),
            (m_dockPosition == 2 ? L"✓ Right Side" : L"  Right Side"),
            (m_dockPosition == 3 ? L"✓ Floating Window" : L"  Floating Window")
        };
        drawSubmenu(moveItems, m_optionsItemBounds[7].top, config.ScaleF(158.0f),
                    m_moveToSubmenuBounds, m_moveToSubmenuItemBounds, m_hoveredMoveToSubmenuItem);
    }

    // 4. Resize Submenu (Item 8)
    if (m_showResizeSubmenu || m_hoveredOptionsMenuItem == 8) {
        std::vector<std::wstring> resizeItems = {
            L"Default Height (360px)",
            L"Increase Height (+60px)",
            L"Decrease Height (-60px)",
            (m_isFullScreen ? L"Restore Height" : L"Maximize")
        };
        drawSubmenu(resizeItems, m_optionsItemBounds[8].top, config.ScaleF(175.0f),
                    m_resizeSubmenuBounds, m_resizeSubmenuItemBounds, m_hoveredResizeSubmenuItem);
    }
}

// =============================================================================
// Hit-testing & Mouse Event Handling
// =============================================================================

bool TerminalPanel::HasSelection() const noexcept {
    const auto* tab = const_cast<TerminalPanel*>(this)->GetActiveTab();
    return tab && tab->selection.hasSelection();
}

std::wstring TerminalPanel::GetSelectedText() const {
    const auto* tab = const_cast<TerminalPanel*>(this)->GetActiveTab();
    return tab ? tab->GetSelectedText() : L"";
}

void TerminalPanel::ClearSelection() noexcept {
    auto* tab = GetActiveTab();
    if (tab) tab->selection.clear();
}

TerminalPos TerminalPanel::PointToTerminalPos(POINT pt, const app::AppConfig& config, const TerminalTab& tab, float clientH) const {
    (void)clientH;
    TerminalPos pos{};
    D2D1_RECT_F textBounds = m_textAreaBounds;
    if (tab.paneBounds.right > tab.paneBounds.left) {
        textBounds = tab.paneBounds;
    }

    float scale = (config.dpiScale > 0.0f) ? config.dpiScale : (m_uiScale > 0.0f ? m_uiScale : 1.0f);
    const float padX = 10.0f * scale;
    const float padY = 6.0f * scale;
    const float padBottom = 10.0f * scale;
    const float lineH = 18.0f * scale;
    const float charW = 7.8f * scale;

    float availableH = (textBounds.bottom - padBottom) - (textBounds.top + padY);
    int maxVisibleLines = (std::max)(1, static_cast<int>(availableH / lineH));
    size_t totalLines = tab.lines.size();

    size_t startLine = 0;
    if (totalLines > static_cast<size_t>(maxVisibleLines)) {
        size_t maxScroll = totalLines - maxVisibleLines;
        size_t effectiveOffset = (std::min)(static_cast<size_t>(tab.scrollOffsetLines), maxScroll);
        startLine = maxScroll - effectiveOffset;
    }

    float relY = static_cast<float>(pt.y) - (textBounds.top + padY);
    int lineOffset = static_cast<int>(relY / lineH);
    if (lineOffset < 0) lineOffset = 0;
    if (lineOffset >= maxVisibleLines) lineOffset = maxVisibleLines - 1;

    size_t targetLine = startLine + static_cast<size_t>(lineOffset);
    if (targetLine >= totalLines) {
        targetLine = (totalLines > 0) ? (totalLines - 1) : 0;
    }
    pos.line = static_cast<int>(targetLine);

    // Calculate column
    float relX = static_cast<float>(pt.x) - (textBounds.left + padX);
    if (relX < 0.0f) relX = 0.0f;
    int col = static_cast<int>((relX + (charW * 0.5f)) / charW);

    std::wstring lineText;
    if (targetLine < tab.lines.size()) {
        lineText = tab.lines[targetLine].rawText;
        if (targetLine == totalLines - 1 && !tab.currentInputLine.empty()) {
            lineText += tab.currentInputLine;
        }
    }
    if (col < 0) col = 0;
    if (col > static_cast<int>(lineText.length())) col = static_cast<int>(lineText.length());
    pos.col = col;

    return pos;
}

bool TerminalPanel::HitTestMenuArea(POINT pt) const noexcept {
    if (!m_isOpen) return false;
    auto inRect = [](POINT p, const D2D1_RECT_F& rc) {
        return p.x >= rc.left && p.x <= rc.right && p.y >= rc.top && p.y <= rc.bottom;
    };
    if (m_showShellMenu && inRect(pt, m_shellMenuBounds)) return true;
    if (m_showOptionsMenu) {
        if (inRect(pt, m_optionsMenuBounds)) return true;
        if ((m_showEngineSubmenu || m_hoveredOptionsMenuItem == 0) && inRect(pt, m_engineSubmenuBounds)) return true;
        if ((m_showViewModeSubmenu || m_hoveredOptionsMenuItem == 6) && inRect(pt, m_viewModeSubmenuBounds)) return true;
        if ((m_showMoveToSubmenu || m_hoveredOptionsMenuItem == 7) && inRect(pt, m_moveToSubmenuBounds)) return true;
        if ((m_showResizeSubmenu || m_hoveredOptionsMenuItem == 8) && inRect(pt, m_resizeSubmenuBounds)) return true;
    }
    return false;
}

bool TerminalPanel::HitTest(POINT pt) const noexcept {
    if (!m_isOpen) return false;
    if (HitTestMenuArea(pt)) return true;
    if (HitTestButtons(pt)) return true;
    return pt.x >= m_panelBounds.left && pt.x <= m_panelBounds.right &&
           pt.y >= m_panelBounds.top && pt.y <= m_panelBounds.bottom;
}

bool TerminalPanel::HitTestSplitter(POINT pt) const noexcept {
    if (!m_isOpen) return false;
    if (m_dockPosition == 1 || m_dockPosition == 3) return false; // Editor area / Floating window: no dock splitter
    if (m_dockPosition == 2) {
        // Right side: vertical splitter
        return pt.x >= static_cast<LONG>(m_splitterBounds.left - 4.0f) &&
               pt.x <= static_cast<LONG>(m_splitterBounds.right + 4.0f) &&
               pt.y >= static_cast<LONG>(m_splitterBounds.top) &&
               pt.y <= static_cast<LONG>(m_splitterBounds.bottom);
    }
    if (m_isFullScreen) return false;
    return pt.x >= m_splitterBounds.left && pt.x <= m_splitterBounds.right &&
           pt.y >= m_splitterBounds.top - 2 && pt.y <= m_splitterBounds.bottom + 2;
}

bool TerminalPanel::HitTestSplitButton(POINT pt) const noexcept {
    if (!m_isOpen) return false;
    return pt.x >= m_splitBtnBounds.left && pt.x <= m_splitBtnBounds.right &&
           pt.y >= m_splitBtnBounds.top && pt.y <= m_splitBtnBounds.bottom;
}

bool TerminalPanel::HitTestTerminalSplitter(POINT pt) const noexcept {
    if (!m_isOpen) return false;
    if (m_activeTabIdx >= 0 && m_activeTabIdx < static_cast<int>(m_tabs.size())) {
        const auto& tab = m_tabs[m_activeTabIdx];
        if (tab && tab->splitTab) {
            const auto& sb = tab->splitSplitterBounds;
            return pt.x >= sb.left - 2 && pt.x <= sb.right + 2 &&
                   pt.y >= sb.top && pt.y <= sb.bottom;
        }
    }
    return false;
}

bool TerminalPanel::HitTestUrl(POINT pt, std::wstring* outUrl) const {
    if (!m_isOpen) return false;
    auto inRect = [](POINT p, const D2D1_RECT_F& rc) {
        return p.x >= rc.left && p.x <= rc.right && p.y >= rc.top && p.y <= rc.bottom;
    };
    for (const auto& hit : m_visibleUrls) {
        if (inRect(pt, hit.bounds)) {
            if (outUrl) *outUrl = hit.url;
            return true;
        }
    }
    return false;
}

bool TerminalPanel::HitTestProblemLink(POINT pt, TerminalProblemHit* outHit) const {
    if (!m_isOpen) return false;
    auto inRect = [](POINT p, const D2D1_RECT_F& rc) {
        return p.x >= rc.left && p.x <= rc.right && p.y >= rc.top && p.y <= rc.bottom;
    };
    for (const auto& hit : m_visibleProblemLinks) {
        if (inRect(pt, hit.bounds)) {
            if (outHit) *outHit = hit;
            return true;
        }
    }
    return false;
}

void TerminalPanel::RenderDebugActionRail(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config,
                                          const D2D1_RECT_F& railBounds) {
    m_dbgRailBounds = railBounds;
    m_dbgRailStartBounds = {};
    m_dbgRailStopBounds = {};
    m_dbgRailContBounds = {};
    m_dbgRailPauseBounds = {};
    m_dbgRailOverBounds = {};
    m_dbgRailIntoBounds = {};
    m_dbgRailOutBounds = {};
    m_dbgRailConfigBounds = {};

    if (!pRT || railBounds.right <= railBounds.left + 4.0f) return;
    EnsureDebugBrushes(pRT, theme);

    pRT->PushAxisAlignedClip(railBounds, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    if (m_pDbgBgBrush) {
        pRT->FillRectangle(railBounds, m_pDbgBgBrush.Get());
    }
    if (theme.brushBorderSubtle) {
        pRT->DrawLine(D2D1::Point2F(railBounds.right - 0.5f, railBounds.top),
                      D2D1::Point2F(railBounds.right - 0.5f, railBounds.bottom),
                      theme.brushBorderSubtle.Get(), 1.0f);
    }

    const bool isPaused = IsDebugPaused();
    const float btnSz = config.ScaleF(24.0f);
    const float gap = config.ScaleF(4.0f);
    const float btnX = railBounds.left + ((railBounds.right - railBounds.left) - btnSz) * 0.5f;
    float curY = railBounds.top + config.ScaleF(8.0f);

    auto drawBtn = [&](int idx, D2D1_RECT_F& outRc, auto&& drawIconFn) {
        if (curY + btnSz > railBounds.bottom - config.ScaleF(4.0f)) return;
        outRc = D2D1::RectF(btnX, curY, btnX + btnSz, curY + btnSz);
        if (m_hoveredDbgRailBtn == idx && theme.brushItemHover) {
            pRT->FillRoundedRectangle(D2D1::RoundedRect(outRc, 4.0f, 4.0f), theme.brushItemHover.Get());
        }
        drawIconFn(outRc);
        curY += btnSz + gap;
    };

    // 0: Run / Restart
    drawBtn(0, m_dbgRailStartBounds, [&](const D2D1_RECT_F& rc) {
        if (m_isDebugActive) {
            if (m_pDbgRestartBrush) LucideIcons::DrawDebugActionIcon(pRT, rc, 6, m_pDbgRestartBrush.Get(), 1.45f);
        } else {
            D2D1_RECT_F rcIco = D2D1::RectF(rc.left + config.ScaleF(4.0f), rc.top + config.ScaleF(4.0f),
                                            rc.right - config.ScaleF(4.0f), rc.bottom - config.ScaleF(4.0f));
            if (m_pDbgGreenBrush) m_icons.DrawRun(pRT, rcIco, m_pDbgGreenBrush.Get(), 1.55f);
        }
    });

    // 1: Stop
    drawBtn(1, m_dbgRailStopBounds, [&](const D2D1_RECT_F& rc) {
        ID2D1Brush* b = m_isDebugActive ? m_pDbgStopBrush.Get() : m_pDbgDimBrush.Get();
        if (b) LucideIcons::DrawDebugActionIcon(pRT, rc, 7, b, 1.45f);
    });

    // 2: Continue (when paused) or Pause (when running)
    if (m_isDebugActive && isPaused) {
        drawBtn(2, m_dbgRailContBounds, [&](const D2D1_RECT_F& rc) {
            if (m_pDbgContinueBrush) LucideIcons::DrawDebugActionIcon(pRT, rc, 1, m_pDbgContinueBrush.Get(), 1.45f);
        });
    } else {
        drawBtn(2, m_dbgRailPauseBounds, [&](const D2D1_RECT_F& rc) {
            ID2D1Brush* b = m_isDebugActive ? m_pDbgPauseBrush.Get() : m_pDbgDimBrush.Get();
            if (b) LucideIcons::DrawDebugActionIcon(pRT, rc, 2, b, 1.45f);
        });
    }

    // Subtle separator
    if (theme.brushBorderSubtle && curY + config.ScaleF(6.0f) < railBounds.bottom) {
        pRT->DrawLine(D2D1::Point2F(railBounds.left + config.ScaleF(6.0f), curY + config.ScaleF(1.0f)),
                      D2D1::Point2F(railBounds.right - config.ScaleF(6.0f), curY + config.ScaleF(1.0f)),
                      theme.brushBorderSubtle.Get(), 1.0f);
        curY += config.ScaleF(6.0f);
    }

    ID2D1Brush* stepB = (m_isDebugActive && isPaused) ? m_pDbgStepBrush.Get() : m_pDbgDimBrush.Get();
    // 3: Step Over
    drawBtn(3, m_dbgRailOverBounds, [&](const D2D1_RECT_F& rc) {
        if (stepB) LucideIcons::DrawDebugActionIcon(pRT, rc, 3, stepB, 1.45f);
    });
    // 4: Step Into
    drawBtn(4, m_dbgRailIntoBounds, [&](const D2D1_RECT_F& rc) {
        if (stepB) LucideIcons::DrawDebugActionIcon(pRT, rc, 4, stepB, 1.45f);
    });
    // 5: Step Out
    drawBtn(5, m_dbgRailOutBounds, [&](const D2D1_RECT_F& rc) {
        if (stepB) LucideIcons::DrawDebugActionIcon(pRT, rc, 5, stepB, 1.45f);
    });

    // Subtle separator
    if (theme.brushBorderSubtle && curY + config.ScaleF(6.0f) < railBounds.bottom) {
        pRT->DrawLine(D2D1::Point2F(railBounds.left + config.ScaleF(6.0f), curY + config.ScaleF(1.0f)),
                      D2D1::Point2F(railBounds.right - config.ScaleF(6.0f), curY + config.ScaleF(1.0f)),
                      theme.brushBorderSubtle.Get(), 1.0f);
        curY += config.ScaleF(6.0f);
    }

    // 6: Open launch.json ({})
    drawBtn(6, m_dbgRailConfigBounds, [&](const D2D1_RECT_F& rc) {
        IDWriteTextFormat* fSmall = theme.fontHint ? theme.fontHint.Get() : theme.fontCode.Get();
        ID2D1Brush* txtB = theme.brushTextSecondary ? theme.brushTextSecondary.Get() : theme.brushTextPrimary.Get();
        if (fSmall && txtB) {
            pRT->DrawText(L"{}", 2, fSmall,
                          D2D1::RectF(rc.left + config.ScaleF(6.0f), rc.top + config.ScaleF(4.0f), rc.right, rc.bottom),
                          txtB, D2D1_DRAW_TEXT_OPTIONS_CLIP);
        }
    });

    pRT->PopAxisAlignedClip();
}

void TerminalPanel::RenderDebugInspector(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config,
                                         const D2D1_RECT_F& inspectorBounds) {
    m_debugInspectorBounds = inspectorBounds;
    m_debugStackHits.clear();
    m_debugVarHits.clear();
    m_debugWatchDelHits.clear();
    m_debugBpHits.clear();
    m_debugWatchInputBounds = {};
    m_debugWatchAddBtnBounds = {};
    m_debugExcRaisedBounds = {};
    m_debugExcUncaughtBounds = {};
    m_dbgStartBtnBounds = {};
    m_dbgConfigChipBounds = {};
    m_dbgSecVarsHdrBounds = {};
    m_dbgSecWatchHdrBounds = {};
    m_dbgSecStackHdrBounds = {};
    m_dbgSecBpsHdrBounds = {};

    if (!pRT || inspectorBounds.right <= inspectorBounds.left + 10.0f) return;

    pRT->PushAxisAlignedClip(inspectorBounds, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    EnsureDebugBrushes(pRT, theme);
    const auto& brBg = m_pDbgBgBrush;
    const auto& brSecBg = m_pDbgSecBgBrush;
    const auto& brAccent = m_pDbgAccentBrush;
    const auto& brGreen = m_pDbgGreenBrush;
    const auto& brRed = m_pDbgRedBrush;
    const auto& brAmber = m_pDbgAmberBrush;
    const auto& brCyan = m_pDbgCyanBrush;
    const auto& brBtn = m_pDbgBtnBrush;

    ID2D1Brush* textPrimary = theme.brushTextPrimary ? theme.brushTextPrimary.Get() : theme.brushTextWhite.Get();
    ID2D1Brush* textMuted = theme.brushTextSecondary ? theme.brushTextSecondary.Get() : textPrimary;
    IDWriteTextFormat* fHdr = theme.fontMenuItem ? theme.fontMenuItem.Get() : theme.fontCode.Get();
    IDWriteTextFormat* fSmall = theme.fontMenuItem ? theme.fontMenuItem.Get() : (theme.fontBody ? theme.fontBody.Get() : theme.fontCode.Get());

    if (brBg) pRT->FillRectangle(inspectorBounds, brBg.Get());
    if (theme.brushBorderSubtle) {
        pRT->DrawLine(D2D1::Point2F(inspectorBounds.right - 0.5f, inspectorBounds.top),
                      D2D1::Point2F(inspectorBounds.right - 0.5f, inspectorBounds.bottom),
                      theme.brushBorderSubtle.Get(), 1.0f);
    }

    auto snap = m_dap.GetSnapshot();
    std::vector<phide::dev::LaunchConfig> cfgs;
    if (m_fetchLaunchConfigs) {
        m_fetchLaunchConfigs(cfgs, m_selectedLaunchConfigIdx);
    }

    float padX = config.ScaleF(8.0f);
    float secH = config.ScaleF(22.0f);
    float rowH = config.ScaleF(19.0f);
    float innerW = (std::max)(config.ScaleF(80.0f), (inspectorBounds.right - inspectorBounds.left) - padX * 2.0f);
    float topBarY = inspectorBounds.top + config.ScaleF(6.0f);

    // Fixed Launch Bar at top of Left Inspector Pane (Run and Debug pill + Config selector)
    {
        float btnH = config.ScaleF(24.0f);
        float cfgW = cfgs.empty() ? 0.0f : (std::min)(innerW * 0.44f, config.ScaleF(130.0f));
        m_dbgStartBtnBounds = D2D1::RectF(inspectorBounds.left + padX, topBarY,
                                          inspectorBounds.right - padX - (cfgW > 0.0f ? cfgW + config.ScaleF(6.0f) : 0.0f),
                                          topBarY + btnH);
        if (theme.brushBrandAccent) {
            pRT->FillRoundedRectangle(D2D1::RoundedRect(m_dbgStartBtnBounds, 5.0f, 5.0f), theme.brushBrandAccent.Get());
        }
        if (theme.brushTextWhite) {
            D2D1_RECT_F rcPlayIco = D2D1::RectF(m_dbgStartBtnBounds.left + config.ScaleF(8.0f), m_dbgStartBtnBounds.top + config.ScaleF(5.0f),
                                                m_dbgStartBtnBounds.left + config.ScaleF(20.0f), m_dbgStartBtnBounds.bottom - config.ScaleF(5.0f));
            m_icons.DrawRun(pRT, rcPlayIco, theme.brushTextWhite.Get(), 1.35f);
        }
        std::wstring startLbl = m_isDebugActive ? L"Restart Debug" : L"Run and Debug";
        if (fSmall && theme.brushTextWhite) {
            pRT->DrawText(startLbl.c_str(), static_cast<UINT32>(startLbl.size()), fSmall,
                          D2D1::RectF(m_dbgStartBtnBounds.left + config.ScaleF(24.0f), m_dbgStartBtnBounds.top + config.ScaleF(4.0f),
                                      m_dbgStartBtnBounds.right - config.ScaleF(6.0f), m_dbgStartBtnBounds.bottom),
                          theme.brushTextWhite.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
        }

        if (!cfgs.empty()) {
            if (m_selectedLaunchConfigIdx >= cfgs.size()) m_selectedLaunchConfigIdx = 0;
            m_dbgConfigChipBounds = D2D1::RectF(m_dbgStartBtnBounds.right + config.ScaleF(6.0f), topBarY,
                                                inspectorBounds.right - padX, topBarY + btnH);
            if (brBtn) pRT->FillRoundedRectangle(D2D1::RoundedRect(m_dbgConfigChipBounds, 5.0f, 5.0f), brBtn.Get());
            if (theme.brushBorderSubtle) {
                pRT->DrawRoundedRectangle(D2D1::RoundedRect(m_dbgConfigChipBounds, 5.0f, 5.0f), theme.brushBorderSubtle.Get(), 0.8f);
            }
            std::wstring cName = cfgs[m_selectedLaunchConfigIdx].name;
            if (cName.empty()) cName = cfgs[m_selectedLaunchConfigIdx].type;
            if (fSmall && textPrimary) {
                pRT->DrawText(cName.c_str(), static_cast<UINT32>(cName.size()), fSmall,
                              D2D1::RectF(m_dbgConfigChipBounds.left + config.ScaleF(7.0f), m_dbgConfigChipBounds.top + config.ScaleF(4.0f),
                                          m_dbgConfigChipBounds.right - config.ScaleF(6.0f), m_dbgConfigChipBounds.bottom),
                              textPrimary, D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
        }
        topBarY += btnH + config.ScaleF(5.0f);

        // Status Line
        std::wstring stMsg = snap.isRunning
            ? (snap.isPaused ? (L"PAUSED (" + snap.stoppedReason + L") L" + std::to_wstring(snap.pausedLine1Based)) : L"RUNNING")
            : L"IDLE";
        ID2D1Brush* stBrush = snap.isPaused
            ? static_cast<ID2D1Brush*>(brAmber.Get())
            : (snap.isRunning ? static_cast<ID2D1Brush*>(brGreen.Get()) : textMuted);
        if (stBrush) {
            float dotR = config.ScaleF(3.5f);
            pRT->FillEllipse(D2D1::Ellipse(D2D1::Point2F(inspectorBounds.left + padX + dotR, topBarY + rowH * 0.45f), dotR, dotR), stBrush);
            if (fSmall) {
                pRT->DrawText(stMsg.c_str(), static_cast<UINT32>(stMsg.size()), fSmall,
                              D2D1::RectF(inspectorBounds.left + padX + config.ScaleF(12.0f), topBarY, inspectorBounds.right - padX, topBarY + rowH),
                              stBrush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
        }
        topBarY += rowH + config.ScaleF(4.0f);
        if (theme.brushBorderSubtle) {
            pRT->DrawLine(D2D1::Point2F(inspectorBounds.left, topBarY),
                          D2D1::Point2F(inspectorBounds.right, topBarY),
                          theme.brushBorderSubtle.Get(), 0.8f);
        }
        topBarY += config.ScaleF(4.0f);
    }

    pRT->PopAxisAlignedClip();

    D2D1_RECT_F rcScrollArea = D2D1::RectF(inspectorBounds.left, topBarY, inspectorBounds.right - 1.0f, inspectorBounds.bottom);
    pRT->PushAxisAlignedClip(rcScrollArea, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    float curY = topBarY + config.ScaleF(2.0f) - m_debugInspectorScrollY;

    auto drawSectionHdr = [&](const wchar_t* title, bool isOpen, D2D1_RECT_F& outHdrBounds) -> bool {
        D2D1_RECT_F rcSec = D2D1::RectF(inspectorBounds.left + padX * 0.5f, curY, inspectorBounds.right - padX * 0.5f, curY + secH);
        if (rcSec.bottom > topBarY && rcSec.top < inspectorBounds.bottom) {
            outHdrBounds = rcSec;
            if (brSecBg) pRT->FillRoundedRectangle(D2D1::RoundedRect(rcSec, 4.0f, 4.0f), brSecBg.Get());
            if (theme.brushBorderSubtle) {
                pRT->DrawRoundedRectangle(D2D1::RoundedRect(rcSec, 4.0f, 4.0f), theme.brushBorderSubtle.Get(), 0.6f);
            }
            std::wstring lbl = std::wstring(isOpen ? L"▾  " : L"▸  ") + title;
            if (fSmall && textPrimary) {
                pRT->DrawText(lbl.c_str(), static_cast<UINT32>(lbl.size()), fSmall,
                              D2D1::RectF(rcSec.left + config.ScaleF(7.0f), curY + config.ScaleF(3.0f), rcSec.right - padX, curY + secH),
                              textPrimary, D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
        }
        curY += secH + config.ScaleF(4.0f);
        return isOpen;
    };

    // 1. VARIABLES (Locals / Globals / Closure)
    if (drawSectionHdr(L"VARIABLES", m_dbgSecVarsOpen, m_dbgSecVarsHdrBounds)) {
        if (snap.scopes.empty()) {
            D2D1_RECT_F rcEmpty = D2D1::RectF(inspectorBounds.left + padX, curY, inspectorBounds.right - padX, curY + rowH);
            if (rcEmpty.bottom > topBarY && rcEmpty.top < inspectorBounds.bottom && fSmall && textMuted) {
                pRT->DrawText(L"(Pause debugger to inspect variables)", 37, fSmall, rcEmpty, textMuted, D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
            curY += rowH;
        } else {
            auto drawVarRow = [&](auto& selfRef, const phide::dev::DapVariable& v, int depth) -> void {
                D2D1_RECT_F rcV = D2D1::RectF(inspectorBounds.left + padX, curY, inspectorBounds.right - padX, curY + rowH);
                if (rcV.bottom > topBarY && rcV.top < inspectorBounds.bottom) {
                    float indent = static_cast<float>(depth) * config.ScaleF(12.0f);
                    std::wstring prefix = (v.variablesReference > 0) ? (v.expanded ? L"v " : L"> ") : L"  ";
                    std::wstring lineStr = prefix + v.name + L" = " + v.value;
                    if (!v.type.empty()) lineStr += L"  [" + v.type + L"]";
                    if (fSmall && brCyan) {
                        pRT->DrawText(lineStr.c_str(), static_cast<UINT32>(lineStr.size()), fSmall,
                                      D2D1::RectF(rcV.left + indent, rcV.top + 1.0f, rcV.right, rcV.bottom),
                                      textPrimary, D2D1_DRAW_TEXT_OPTIONS_CLIP);
                    }
                    if (v.variablesReference > 0) {
                        m_debugVarHits.push_back({ v.variablesReference, rcV });
                    }
                }
                curY += rowH;
                if (v.expanded) {
                    for (const auto& ch : v.children) {
                        selfRef(selfRef, ch, depth + 1);
                    }
                }
            };

            for (const auto& sc : snap.scopes) {
                D2D1_RECT_F rcSc = D2D1::RectF(inspectorBounds.left + padX, curY, inspectorBounds.right - padX, curY + rowH);
                if (rcSc.bottom > topBarY && rcSc.top < inspectorBounds.bottom && fSmall && brAccent) {
                    std::wstring scLbl = L"[" + sc.name + L"] (" + std::to_wstring(sc.variables.size()) + L")";
                    pRT->DrawText(scLbl.c_str(), static_cast<UINT32>(scLbl.size()), fSmall, rcSc, brAccent.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
                }
                curY += rowH;
                for (const auto& v : sc.variables) {
                    drawVarRow(drawVarRow, v, 1);
                }
            }
        }
    }

    curY += config.ScaleF(4.0f);

    // 2. WATCH EXPRESSIONS
    if (drawSectionHdr(L"WATCH", m_dbgSecWatchOpen, m_dbgSecWatchHdrBounds)) {
        {
            float addW = config.ScaleF(52.0f);
            float inH = config.ScaleF(22.0f);
            D2D1_RECT_F rcWatchIn = D2D1::RectF(inspectorBounds.left + padX, curY, inspectorBounds.right - padX - addW - config.ScaleF(6.0f), curY + inH);
            D2D1_RECT_F rcWatchBtn = D2D1::RectF(rcWatchIn.right + config.ScaleF(6.0f), curY, inspectorBounds.right - padX, curY + inH);
            if (curY + inH > topBarY && curY < inspectorBounds.bottom) {
                m_debugWatchInputBounds = rcWatchIn;
                m_debugWatchAddBtnBounds = rcWatchBtn;
                if (theme.brushBorderSubtle) {
                    pRT->DrawRoundedRectangle(D2D1::RoundedRect(rcWatchIn, 4.0f, 4.0f),
                                              m_debugWatchInputFocused && brAccent ? brAccent.Get() : theme.brushBorderSubtle.Get(), 1.0f);
                }
                std::wstring wTxt = m_debugWatchInput.empty()
                    ? (m_debugWatchInputFocused ? L"|" : L"Add watch expression...")
                    : (m_debugWatchInputFocused ? (m_debugWatchInput + L"|") : m_debugWatchInput);
                if (fSmall) {
                    pRT->DrawText(wTxt.c_str(), static_cast<UINT32>(wTxt.size()), fSmall,
                                  D2D1::RectF(rcWatchIn.left + config.ScaleF(6.0f), rcWatchIn.top + config.ScaleF(3.0f), rcWatchIn.right - config.ScaleF(4.0f), rcWatchIn.bottom),
                                  m_debugWatchInput.empty() ? textMuted : textPrimary, D2D1_DRAW_TEXT_OPTIONS_CLIP);
                }
                if (brBtn) pRT->FillRoundedRectangle(D2D1::RoundedRect(rcWatchBtn, 4.0f, 4.0f), brBtn.Get());
                if (theme.brushBorderSubtle) {
                    pRT->DrawRoundedRectangle(D2D1::RoundedRect(rcWatchBtn, 4.0f, 4.0f), theme.brushBorderSubtle.Get(), 0.7f);
                }
                if (fSmall && textPrimary) {
                    pRT->DrawText(L"+ Add", 5, fSmall, D2D1::RectF(rcWatchBtn.left + config.ScaleF(8.0f), rcWatchBtn.top + config.ScaleF(3.0f), rcWatchBtn.right - config.ScaleF(4.0f), rcWatchBtn.bottom), textPrimary, D2D1_DRAW_TEXT_OPTIONS_CLIP);
                }
            }
            curY += inH + config.ScaleF(4.0f);
        }
        for (size_t wi = 0; wi < snap.watches.size(); ++wi) {
            const auto& w = snap.watches[wi];
            float delW = config.ScaleF(18.0f);
            D2D1_RECT_F rcW = D2D1::RectF(inspectorBounds.left + padX, curY, inspectorBounds.right - padX - delW, curY + rowH);
            D2D1_RECT_F rcDel = D2D1::RectF(inspectorBounds.right - padX - delW, curY, inspectorBounds.right - padX, curY + rowH);
            if (rcW.bottom > topBarY && rcW.top < inspectorBounds.bottom) {
                std::wstring wLine = w.expression + L" = " + (w.value.empty() ? L"<pending>" : w.value);
                if (fSmall) {
                    pRT->DrawText(wLine.c_str(), static_cast<UINT32>(wLine.size()), fSmall, rcW,
                                  w.hasError && brRed ? brRed.Get() : textPrimary, D2D1_DRAW_TEXT_OPTIONS_CLIP);
                    pRT->DrawText(L"x", 1, fSmall, rcDel, textMuted, D2D1_DRAW_TEXT_OPTIONS_CLIP);
                }
                m_debugWatchDelHits.push_back({ wi, rcDel });
            }
            curY += rowH;
        }
    }

    curY += config.ScaleF(4.0f);

    // 3. CALL STACK
    if (drawSectionHdr(L"CALL STACK", m_dbgSecStackOpen, m_dbgSecStackHdrBounds)) {
        if (snap.callStack.empty()) {
            D2D1_RECT_F rcEmpty = D2D1::RectF(inspectorBounds.left + padX, curY, inspectorBounds.right - padX, curY + rowH);
            if (rcEmpty.bottom > topBarY && rcEmpty.top < inspectorBounds.bottom && fSmall && textMuted) {
                pRT->DrawText(L"(No active stack frames)", 24, fSmall, rcEmpty, textMuted, D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
            curY += rowH;
        } else {
            for (const auto& fr : snap.callStack) {
                D2D1_RECT_F rcF = D2D1::RectF(inspectorBounds.left + padX, curY, inspectorBounds.right - padX, curY + rowH);
                if (rcF.bottom > topBarY && rcF.top < inspectorBounds.bottom) {
                    if (fr.id == snap.selectedFrameId && theme.brushTreeSelected) {
                        pRT->FillRectangle(rcF, theme.brushTreeSelected.Get());
                    }
                    std::wstring fnName = std::filesystem::path(fr.sourcePath).filename().wstring();
                    std::wstring fTxt = fr.name + L"  (" + fnName + L":" + std::to_wstring(fr.line1Based) + L")";
                    if (fSmall && textPrimary) {
                        pRT->DrawText(fTxt.c_str(), static_cast<UINT32>(fTxt.size()), fSmall, rcF, textPrimary, D2D1_DRAW_TEXT_OPTIONS_CLIP);
                    }
                    m_debugStackHits.push_back({ fr.id, rcF });
                }
                curY += rowH;
            }
        }
    }

    curY += config.ScaleF(4.0f);

    // 4. EXCEPTION BREAKPOINTS, LINE BREAKPOINTS & LOADED SCRIPTS
    if (drawSectionHdr(L"BREAKPOINTS & SCRIPTS", m_dbgSecBpsOpen, m_dbgSecBpsHdrBounds)) {
        {
            float halfW = innerW * 0.5f;
            D2D1_RECT_F rcRaised = D2D1::RectF(inspectorBounds.left + padX, curY, inspectorBounds.left + padX + halfW - config.ScaleF(4.0f), curY + rowH);
            D2D1_RECT_F rcUncaught = D2D1::RectF(inspectorBounds.left + padX + halfW, curY, inspectorBounds.right - padX, curY + rowH);
            if (curY + rowH > topBarY && curY < inspectorBounds.bottom && fSmall && textPrimary) {
                m_debugExcRaisedBounds = rcRaised;
                m_debugExcUncaughtBounds = rcUncaught;
                std::wstring lblR = std::wstring(snap.exceptions.breakOnRaised ? L"[x] " : L"[ ] ") + L"Raised";
                std::wstring lblU = std::wstring(snap.exceptions.breakOnUncaught ? L"[x] " : L"[ ] ") + L"Uncaught";
                pRT->DrawText(lblR.c_str(), static_cast<UINT32>(lblR.size()), fSmall, rcRaised, snap.exceptions.breakOnRaised && brAmber ? brAmber.Get() : textPrimary, D2D1_DRAW_TEXT_OPTIONS_CLIP);
                pRT->DrawText(lblU.c_str(), static_cast<UINT32>(lblU.size()), fSmall, rcUncaught, snap.exceptions.breakOnUncaught && brAmber ? brAmber.Get() : textPrimary, D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
            curY += rowH + config.ScaleF(2.0f);
        }
        for (const auto& bp : m_activeDapBreakpoints) {
            D2D1_RECT_F rcRow = D2D1::RectF(inspectorBounds.left + padX, curY, inspectorBounds.right - padX, curY + rowH);
            if (rcRow.bottom > topBarY && rcRow.top < inspectorBounds.bottom && fSmall) {
                float chkW = config.ScaleF(22.0f);
                float delW = config.ScaleF(16.0f);
                D2D1_RECT_F rcChk = D2D1::RectF(rcRow.left, rcRow.top, rcRow.left + chkW, rcRow.bottom);
                D2D1_RECT_F rcDel = D2D1::RectF(rcRow.right - delW, rcRow.top, rcRow.right, rcRow.bottom);
                D2D1_RECT_F rcLbl = D2D1::RectF(rcChk.right + config.ScaleF(2.0f), rcRow.top, rcDel.left - config.ScaleF(2.0f), rcRow.bottom);
                pRT->DrawText(bp.enabled ? L"[x]" : L"[ ]", 3, fSmall, rcChk, bp.enabled && brRed ? brRed.Get() : textMuted, D2D1_DRAW_TEXT_OPTIONS_CLIP);
                std::wstring bpTxt = std::filesystem::path(bp.filePath).filename().wstring() + L":" + std::to_wstring(bp.line1Based);
                if (!bp.logMessage.empty()) bpTxt += L"  [log]";
                else if (!bp.condition.empty()) bpTxt += L"  [" + bp.condition + L"]";
                else if (bp.hitCondition > 0) bpTxt += L"  [>=" + std::to_wstring(bp.hitCondition) + L"]";
                pRT->DrawText(bpTxt.c_str(), static_cast<UINT32>(bpTxt.size()), fSmall, rcLbl, bp.enabled ? textPrimary : textMuted, D2D1_DRAW_TEXT_OPTIONS_CLIP);
                pRT->DrawText(L"x", 1, fSmall, rcDel, textMuted, D2D1_DRAW_TEXT_OPTIONS_CLIP);
                m_debugBpHits.push_back({ bp.filePath, static_cast<int>(bp.line1Based), bp.enabled, rcChk, rcRow, rcDel });
            }
            curY += rowH;
        }
        for (const auto& scPath : snap.loadedScripts) {
            D2D1_RECT_F rcSc = D2D1::RectF(inspectorBounds.left + padX, curY, inspectorBounds.right - padX, curY + rowH);
            if (rcSc.bottom > topBarY && rcSc.top < inspectorBounds.bottom && fSmall && textMuted) {
                std::wstring fn = std::filesystem::path(scPath).filename().wstring();
                std::wstring shortSc = fn.empty() ? scPath : fn;
                pRT->DrawText(shortSc.c_str(), static_cast<UINT32>(shortSc.size()), fSmall, rcSc, textMuted, D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
            curY += rowH;
        }
    }

    float contentH = (curY + m_debugInspectorScrollY) - topBarY;
    float viewH = inspectorBounds.bottom - topBarY;
    m_debugInspectorMaxScrollY = (std::max)(0.0f, contentH - viewH + config.ScaleF(8.0f));
    if (m_debugInspectorScrollY > m_debugInspectorMaxScrollY) m_debugInspectorScrollY = m_debugInspectorMaxScrollY;
    if (m_debugInspectorScrollY < 0.0f) m_debugInspectorScrollY = 0.0f;

    pRT->PopAxisAlignedClip();
}

DebugAction TerminalPanel::HitTestDebugButtons(POINT pt) const noexcept {
    if (!m_isOpen || !m_isDebugActive) return DebugAction::None;
    auto inRect = [](POINT p, const D2D1_RECT_F& rc) {
        return p.x >= rc.left && p.x <= rc.right && p.y >= rc.top && p.y <= rc.bottom;
    };
    if (inRect(pt, m_debugContinueBounds)) return DebugAction::Continue;
    if (inRect(pt, m_debugPauseBounds)) return DebugAction::Pause;
    if (inRect(pt, m_debugStepOverBounds)) return DebugAction::StepOver;
    if (inRect(pt, m_debugStepIntoBounds)) return DebugAction::StepInto;
    if (inRect(pt, m_debugStepOutBounds)) return DebugAction::StepOut;
    if (inRect(pt, m_debugRestartBounds)) return DebugAction::Restart;
    if (inRect(pt, m_debugStopBounds)) return DebugAction::Stop;
    return DebugAction::None;
}

void TerminalPanel::StartLiveServerSession(const std::wstring& localUrl, const std::wstring& networkUrl, const std::wstring& filePath, const std::wstring& fileName) {
    if (!m_isOpen) {
        Open(m_defaultWorkingDir);
    }

    int liveTabIdx = -1;
    for (size_t i = 0; i < m_tabs.size(); ++i) {
        if (m_tabs[i]->shellType == TerminalShellType::LiveServer) {
            if (!filePath.empty() && _wcsicmp(m_tabs[i]->associatedFilePath.c_str(), filePath.c_str()) == 0) {
                liveTabIdx = static_cast<int>(i);
                break;
            } else if (filePath.empty() && m_tabs[i]->associatedFilePath.empty()) {
                liveTabIdx = static_cast<int>(i);
                break;
            }
        }
    }

    TerminalTab* tab = nullptr;
    if (liveTabIdx >= 0) {
        m_activeTabIdx = liveTabIdx;
        tab = m_tabs[liveTabIdx].get();
        if (!fileName.empty()) {
            tab->title = L"⚡ Live Server (" + fileName + L")";
        }
        tab->associatedFilePath = filePath;
    } else {
        auto newTab = std::make_unique<TerminalTab>();
        newTab->shellType = TerminalShellType::LiveServer;
        newTab->title = fileName.empty() ? L"⚡ Live Server" : (L"⚡ Live Server (" + fileName + L")");
        newTab->associatedFilePath = filePath;
        newTab->workingDir = m_defaultWorkingDir;
        newTab->isAlive = true;
        newTab->onOutput = m_outputCallback;
        m_tabs.push_back(std::move(newTab));
        m_activeTabIdx = static_cast<int>(m_tabs.size() - 1);
        tab = m_tabs.back().get();
    }

    if (!tab) return;

    {
        std::lock_guard<std::mutex> lock(tab->bufferMutex);
        tab->lines.clear();

        // 1. Header banner (Clean, modern card - v1.0.0 removed)
        TerminalLine l1;
        l1.rawText = L"  ⚡ PHIDE LIVE SERVER";
        l1.spans.push_back({ L"  ⚡ PHIDE LIVE SERVER", D2D1::ColorF(0.20f, 0.85f, 0.55f), true });
        tab->lines.push_back(std::move(l1));

        // 2. Empty spacer
        tab->lines.push_back({});

        // 3. Local URL line
        TerminalLine l3;
        l3.rawText = L"  ➜  Local:    " + localUrl;
        l3.spans.push_back({ L"  ➜  ", D2D1::ColorF(0.20f, 0.85f, 0.55f), true });
        l3.spans.push_back({ L"Local:    ", D2D1::ColorF(0.92f, 0.92f, 0.95f), true });
        l3.spans.push_back({ localUrl, D2D1::ColorF(0.35f, 0.78f, 1.0f), true });
        tab->lines.push_back(std::move(l3));

        // 4. Network URL line
        TerminalLine l4;
        l4.rawText = L"  ➜  Network:  " + networkUrl;
        l4.spans.push_back({ L"  ➜  ", D2D1::ColorF(0.20f, 0.85f, 0.55f), true });
        l4.spans.push_back({ L"Network:  ", D2D1::ColorF(0.92f, 0.92f, 0.95f), true });
        l4.spans.push_back({ networkUrl, D2D1::ColorF(0.35f, 0.78f, 1.0f), true });
        tab->lines.push_back(std::move(l4));

        // 5. Empty spacer
        tab->lines.push_back({});

        // 6. Usage tip (Hold Ctrl + Click)
        TerminalLine l6;
        l6.rawText = L"  ➜  press Ctrl + Click to open in browser";
        l6.spans.push_back({ L"  ➜  ", D2D1::ColorF(0.45f, 0.48f, 0.55f), false });
        l6.spans.push_back({ L"press ", D2D1::ColorF(0.60f, 0.62f, 0.68f), false });
        l6.spans.push_back({ L"Ctrl + Click", D2D1::ColorF(0.98f, 0.82f, 0.28f), true });
        l6.spans.push_back({ L" to open in browser", D2D1::ColorF(0.60f, 0.62f, 0.68f), false });
        tab->lines.push_back(std::move(l6));

        // 7. Watcher status
        TerminalLine l7;
        l7.rawText = L"  ➜  watching for file changes...";
        l7.spans.push_back({ L"  ➜  ", D2D1::ColorF(0.45f, 0.48f, 0.55f), false });
        l7.spans.push_back({ L"watching for file changes...", D2D1::ColorF(0.50f, 0.52f, 0.58f), false });
        tab->lines.push_back(std::move(l7));

        // 8. Empty spacer
        tab->lines.push_back({});

        tab->scrollOffsetLines = 0;
    }

    if (m_outputCallback) m_outputCallback();
}

void TerminalPanel::SetOnCommandStateChanged(std::function<void()> cb) {
    if (!m_runTracker) return;
    std::lock_guard<std::mutex> lk(m_runTracker->mtx);
    m_runTracker->onChanged = std::move(cb);
}

void TerminalPanel::ClearRunsForShellPid(DWORD shellPid) {
    if (!m_runTracker || shellPid == 0) return;
    std::function<void()> cb;
    bool erased = false;
    {
        std::lock_guard<std::mutex> lk(m_runTracker->mtx);
        for (auto it = m_runTracker->runs.begin(); it != m_runTracker->runs.end();) {
            if (it->rootShellPid == shellPid) {
                it->active = false;
                it = m_runTracker->runs.erase(it);
                erased = true;
            } else {
                ++it;
            }
        }
        if (erased) cb = m_runTracker->onChanged;
    }
    if (erased && cb) cb();
}

bool TerminalPanel::IsCommandRunningForFile(const std::wstring& filePath) const {
    if (filePath.empty() || !m_runTracker) return false;
    std::lock_guard<std::mutex> lk(m_runTracker->mtx);
    for (const auto& r : m_runTracker->runs) {
        if (r.active && PathsEqualCaseInsensitive(r.filePath, filePath)) {
            return true;
        }
    }
    return false;
}

bool TerminalPanel::StopCommandForFile(const std::wstring& filePath) {
    if (filePath.empty() || !m_runTracker) return false;
    std::vector<DWORD> pidsToInterrupt;
    std::function<void()> cb;
    {
        std::lock_guard<std::mutex> lk(m_runTracker->mtx);
        for (auto it = m_runTracker->runs.begin(); it != m_runTracker->runs.end();) {
            if (it->active && PathsEqualCaseInsensitive(it->filePath, filePath)) {
                it->active = false;
                if (!it->testSimulated && it->rootShellPid != 0) {
                    pidsToInterrupt.push_back(it->rootShellPid);
                }
                it = m_runTracker->runs.erase(it);
            } else {
                ++it;
            }
        }
        cb = m_runTracker->onChanged;
    }
    if (pidsToInterrupt.empty() && !cb) return false;

    for (DWORD shellPid : pidsToInterrupt) {
        TerminalTab* targetTab = nullptr;
        {
            std::lock_guard<std::recursive_mutex> tabsLock(m_tabsMutex);
            for (const auto& t : m_tabs) {
                if (t && t->processId == shellPid) {
                    targetTab = t.get();
                    break;
                }
            }
        }
        if (targetTab && targetTab->isAlive.load()) {
            targetTab->SendInput("\x03");
            InterruptForegroundChildProcesses(shellPid);
        }
    }
    if (cb) cb();
    return true;
}

void TerminalPanel::SimulateFileRunForTest(const std::wstring& filePath, bool active) {
    if (!m_runTracker || filePath.empty()) return;
    std::function<void()> cb;
    {
        std::lock_guard<std::mutex> lk(m_runTracker->mtx);
        for (auto it = m_runTracker->runs.begin(); it != m_runTracker->runs.end();) {
            if (PathsEqualCaseInsensitive(it->filePath, filePath)) {
                it->active = false;
                it = m_runTracker->runs.erase(it);
            } else {
                ++it;
            }
        }
        if (active) {
            ActiveFileRunEntry e;
            e.id = m_runTracker->nextRunId++;
            e.filePath = filePath;
            e.rootShellPid = 0;
            e.active = true;
            e.testSimulated = true;
            m_runTracker->runs.push_back(std::move(e));
        }
        cb = m_runTracker->onChanged;
    }
    if (cb) cb();
}

TerminalTab* TerminalPanel::PrepareInteractiveTabForCommand(const std::wstring& preferIdleFromFile) {
    if (!m_isOpen) {
        Open(m_defaultWorkingDir);
    }

    auto isInteractiveTab = [](const TerminalTab* t) -> bool {
        return t && !t->isServerTab && t->title != L"Git Logs" && !t->isGitHubLoginTab;
    };
    auto isTabBusyWithOtherRun = [&](const TerminalTab* t) -> bool {
        if (!t || preferIdleFromFile.empty() || !m_runTracker || t->processId == 0) return false;
        std::lock_guard<std::mutex> lk(m_runTracker->mtx);
        for (const auto& r : m_runTracker->runs) {
            if (r.active && r.rootShellPid == t->processId && !PathsEqualCaseInsensitive(r.filePath, preferIdleFromFile)) {
                return true;
            }
        }
        return false;
    };

    TerminalTab* tab = nullptr;
    TerminalTab* current = GetActiveTab();
    if (isInteractiveTab(current) && !isTabBusyWithOtherRun(current)) {
        tab = current;
    } else {
        for (size_t i = 0; i < m_tabs.size(); ++i) {
            auto* t = m_tabs[i].get();
            if (isInteractiveTab(t) && !isTabBusyWithOtherRun(t)) {
                m_activeTabIdx = static_cast<int>(i);
                tab = t;
                break;
            }
        }
    }

    if (!tab) {
        TerminalShellType shell = current ? current->shellType : TerminalShellType::PowerShell;
        if (shell == TerminalShellType::Custom || shell == TerminalShellType::LiveServer) {
            shell = TerminalShellType::PowerShell;
        }
        std::wstring workDir = !m_defaultWorkingDir.empty() ? m_defaultWorkingDir : (current ? current->workingDir : L"");
        NewTab(shell, workDir);
        tab = GetActiveTab();
    }
    return tab;
}

void TerminalPanel::ExecuteCommandLine(const std::wstring& command) {
    ExecuteCommandForFile(command, L"");
}

void TerminalPanel::ExecuteCommandForFile(const std::wstring& command, const std::wstring& filePath) {
    if (!phide::app::WorkspaceTrustGuard::IsTrusted()) {
        return;
    }
    TerminalTab* tab = PrepareInteractiveTabForCommand(filePath);
    if (!tab) return;

    tab->lastScannedLineIdx = tab->lines.size();
    tab->hadExecutionErrorInCurrentCommand = false;
    tab->pendingErrorFile.clear();
    tab->pendingErrorLine = 0;
    tab->pendingErrorToken.clear();
    if (m_onClearRuntimeErrors) {
        m_onClearRuntimeErrors();
    }

    int utf8Len = WideCharToMultiByte(CP_UTF8, 0, command.c_str(), -1, NULL, 0, NULL, NULL);
    if (utf8Len <= 1) return;

    std::string utf8(utf8Len - 1, '\0');
    WideCharToMultiByte(CP_UTF8, 0, command.c_str(), -1, &utf8[0], utf8Len, NULL, NULL);
    utf8 += tab->isConPty ? "\r" : "\n";

    if (!filePath.empty() && tab->isAlive.load() && tab->processId != 0 && m_runTracker) {
        uint64_t runId = 0;
        const DWORD shellPid = tab->processId;
        {
            std::lock_guard<std::mutex> lk(m_runTracker->mtx);
            for (auto it = m_runTracker->runs.begin(); it != m_runTracker->runs.end();) {
                if (PathsEqualCaseInsensitive(it->filePath, filePath)) {
                    it->active = false;
                    it = m_runTracker->runs.erase(it);
                } else {
                    ++it;
                }
            }
            runId = m_runTracker->nextRunId++;
            ActiveFileRunEntry entry;
            entry.id = runId;
            entry.filePath = filePath;
            entry.rootShellPid = shellPid;
            entry.active = true;
            entry.testSimulated = false;
            m_runTracker->runs.push_back(std::move(entry));
        }

        tab->SendInput(utf8);
        tab->BeginCommandBlock(command);

        std::shared_ptr<FileRunTrackerState> tracker = m_runTracker;
        std::thread([tracker, runId, shellPid]() {
            auto isStillActive = [&]() -> bool {
                if (tracker->destroyed.load()) return false;
                std::lock_guard<std::mutex> lk(tracker->mtx);
                for (const auto& r : tracker->runs) {
                    if (r.id == runId && r.active) return true;
                }
                return false;
            };
            auto finishRun = [&]() {
                std::function<void()> cb;
                bool removed = false;
                {
                    std::lock_guard<std::mutex> lk(tracker->mtx);
                    for (auto it = tracker->runs.begin(); it != tracker->runs.end(); ++it) {
                        if (it->id == runId) {
                            it->active = false;
                            tracker->runs.erase(it);
                            removed = true;
                            break;
                        }
                    }
                    if (removed && !tracker->destroyed.load()) {
                        cb = tracker->onChanged;
                    }
                }
                if (removed && cb) cb();
            };

            // Phase 1: Wait briefly for ConPTY shell to spawn the child runtime process (python.exe / node.exe)
            std::vector<std::pair<DWORD, std::wstring>> children;
            static constexpr DWORD kStartupWaitsMs[] = { 20, 20, 30, 30, 40, 50, 60, 75, 75, 100, 100, 150 };
            for (DWORD delayMs : kStartupWaitsMs) {
                Sleep(delayMs);
                if (!isStillActive()) return;
                children = CollectNonConsoleDescendants(shellPid);
                if (!children.empty()) break;
            }

            // Phase 2: Wait efficiently on child process handles until all foreground child runtimes exit
            while (!children.empty() && isStillActive()) {
                HANDLE hChild = OpenProcess(SYNCHRONIZE, FALSE, children.front().first);
                if (hChild) {
                    for (;;) {
                        DWORD waitRes = WaitForSingleObject(hChild, 200);
                        if (waitRes == WAIT_OBJECT_0 || !isStillActive()) {
                            break;
                        }
                    }
                    CloseHandle(hChild);
                } else {
                    Sleep(100);
                }
                if (!isStillActive()) return;
                children = CollectNonConsoleDescendants(shellPid);
                if (children.empty()) {
                    Sleep(40);
                    children = CollectNonConsoleDescendants(shellPid);
                }
            }

            finishRun();
        }).detach();
        return;
    }

    tab->SendInput(utf8);
}

void TerminalPanel::StartServerSession(const std::wstring& serverTitle, const std::wstring& command, const std::wstring& workingDir, const std::wstring& projectRoot) {
    if (!m_isOpen) {
        Open(workingDir.empty() ? m_defaultWorkingDir : workingDir);
    }

    TerminalTab* tab = nullptr;
    int existingIdx = -1;
    for (size_t i = 0; i < m_tabs.size(); ++i) {
        if (m_tabs[i]->isServerTab && (_wcsicmp(m_tabs[i]->associatedFilePath.c_str(), projectRoot.c_str()) == 0 || m_tabs[i]->title == serverTitle)) {
            existingIdx = static_cast<int>(i);
            break;
        }
    }

    if (existingIdx >= 0) {
        m_activeTabIdx = existingIdx;
        tab = m_tabs[existingIdx].get();
        tab->Terminate();
        tab->title = serverTitle;
        tab->associatedFilePath = projectRoot;
        tab->workingDir = workingDir.empty() ? m_defaultWorkingDir : workingDir;
        tab->onErrorCallback = m_onServerError;
        tab->onReadyCallback = m_onServerReady;
        tab->hasError = false;
        tab->serverReadyFired = false;
        tab->lastErrorText.clear();
        tab->serverMonitorBuffer.clear();
        tab->detectedServerUrl.clear();
        std::lock_guard<std::mutex> lock(tab->bufferMutex);
        tab->lines.clear();
        tab->lines.push_back({});
        tab->scrollOffsetY = 0.0f;
        tab->scrollOffsetLines = 0;
    } else {
        auto newTab = std::make_unique<TerminalTab>();
        newTab->shellType = TerminalShellType::PowerShell;
        newTab->title = serverTitle;
        newTab->isServerTab = true;
        newTab->associatedFilePath = projectRoot;
        newTab->workingDir = workingDir.empty() ? m_defaultWorkingDir : workingDir;
        newTab->onOutput = m_outputCallback;
        newTab->onErrorCallback = m_onServerError;
        newTab->onReadyCallback = m_onServerReady;
        newTab->hasError = false;
        newTab->serverReadyFired = false;
        newTab->lastErrorText.clear();
        newTab->serverMonitorBuffer.clear();
        newTab->detectedServerUrl.clear();
        m_tabs.push_back(std::move(newTab));
        m_activeTabIdx = static_cast<int>(m_tabs.size() - 1);
        tab = m_tabs.back().get();
    }

    if (!tab) return;
    StartShellProcess(*tab);

    if (!command.empty()) {
        int utf8Len = WideCharToMultiByte(CP_UTF8, 0, command.c_str(), -1, NULL, 0, NULL, NULL);
        if (utf8Len > 1) {
            std::string utf8(utf8Len - 1, '\0');
            WideCharToMultiByte(CP_UTF8, 0, command.c_str(), -1, &utf8[0], utf8Len, NULL, NULL);
            utf8 += tab->isConPty ? "\r" : "\n";
            tab->SendInput(utf8);
        }
    }
}

void TerminalPanel::OpenLogTab(const std::wstring& logTitle, const std::vector<std::wstring>& logLines) {
    if (!m_isOpen) {
        Open(m_defaultWorkingDir);
    }

    std::lock_guard<std::recursive_mutex> tabsLock(m_tabsMutex);

    TerminalTab* tab = nullptr;
    int existingIdx = -1;
    for (size_t i = 0; i < m_tabs.size(); ++i) {
        if (m_tabs[i]->title == logTitle ||
            ((logTitle == L"Git Logs" || logTitle == L"Git") && (m_tabs[i]->title == L"Git Logs" || m_tabs[i]->title == L"Git"))) {
            existingIdx = static_cast<int>(i);
            break;
        }
    }

    if (existingIdx >= 0) {
        m_activeTabIdx = existingIdx;
        tab = m_tabs[existingIdx].get();
        if (logTitle == L"Git Logs" || logTitle == L"Git") {
            tab->title = L"Git Logs";
            tab->canClose = false;
        }
        std::lock_guard<std::mutex> lock(tab->bufferMutex);
        tab->lines.clear();
    } else {
        auto newTab = std::make_unique<TerminalTab>();
        newTab->shellType = TerminalShellType::PowerShell;
        newTab->title = (logTitle == L"Git") ? L"Git Logs" : logTitle;
        if (newTab->title == L"Git Logs") {
            newTab->canClose = false;
        }
        newTab->isServerTab = true; // locked input, read-only process stream
        newTab->workingDir = m_defaultWorkingDir;
        newTab->isAlive = false;
        m_tabs.push_back(std::move(newTab));
        m_activeTabIdx = static_cast<int>(m_tabs.size() - 1);
        tab = m_tabs.back().get();
    }

    if (tab) {
        std::lock_guard<std::mutex> lock(tab->bufferMutex);
        for (const auto& lineStr : logLines) {
            TerminalLine tl;
            tl.rawText = lineStr;
            D2D1_COLOR_F color = D2D1::ColorF(0.85f, 0.85f, 0.88f, 1.0f);
            if (lineStr.find(L" [info] >") != std::wstring::npos) {
                color = D2D1::ColorF(0.40f, 0.80f, 1.0f, 1.0f);
            } else if (lineStr.find(L"error") != std::wstring::npos || lineStr.find(L"failed") != std::wstring::npos || lineStr.find(L"Error") != std::wstring::npos || lineStr.find(L"fatal:") != std::wstring::npos) {
                color = D2D1::ColorF(0.95f, 0.35f, 0.35f, 1.0f);
            } else if (lineStr.find(L"up") != std::wstring::npos || lineStr.find(L"started") != std::wstring::npos || lineStr.find(L"ready") != std::wstring::npos) {
                color = D2D1::ColorF(0.35f, 0.85f, 0.45f, 1.0f);
            } else if (lineStr.find(L"Retrying") != std::wstring::npos || lineStr.find(L"warn") != std::wstring::npos) {
                color = D2D1::ColorF(0.95f, 0.75f, 0.25f, 1.0f);
            }
            tl.spans.push_back({ lineStr, color, false });
            tab->lines.push_back(std::move(tl));
        }
        tab->scrollOffsetY = 0.0f;
        tab->scrollOffsetLines = 0;
    }
    if (m_outputCallback) m_outputCallback();
}

void TerminalPanel::OpenGitLogTab(const std::vector<std::wstring>& logLines) {
    OpenLogTab(L"Git Logs", logLines);
}

void TerminalPanel::AppendGitLogLines(const std::vector<std::wstring>& newLines) {
    if (newLines.empty()) return;
    std::lock_guard<std::recursive_mutex> tabsLock(m_tabsMutex);
    TerminalTab* tab = nullptr;
    for (auto& t : m_tabs) {
        if (t && (t->title == L"Git Logs" || t->title == L"Git")) {
            tab = t.get();
            tab->title = L"Git Logs";
            tab->canClose = false;
            break;
        }
    }
    if (!tab) {
        auto newTab = std::make_unique<TerminalTab>();
        newTab->shellType = TerminalShellType::PowerShell;
        newTab->title = L"Git Logs";
        newTab->canClose = false;
        newTab->isServerTab = true;
        newTab->workingDir = m_defaultWorkingDir;
        newTab->isAlive = false;
        m_tabs.push_back(std::move(newTab));
        tab = m_tabs.back().get();
    }

    std::lock_guard<std::mutex> bufferLock(tab->bufferMutex);
    for (const auto& lineStr : newLines) {
        TerminalLine tl;
        tl.rawText = lineStr;
        D2D1_COLOR_F color = D2D1::ColorF(0.85f, 0.85f, 0.88f, 1.0f);
        if (lineStr.find(L" [info] >") != std::wstring::npos) {
            color = D2D1::ColorF(0.40f, 0.80f, 1.0f, 1.0f);
        } else if (lineStr.find(L"fatal:") != std::wstring::npos || lineStr.find(L"error:") != std::wstring::npos) {
            color = D2D1::ColorF(0.95f, 0.35f, 0.35f, 1.0f);
        } else if (lineStr.find(L"warning:") != std::wstring::npos) {
            color = D2D1::ColorF(0.95f, 0.75f, 0.25f, 1.0f);
        }
        tl.spans.push_back({ lineStr, color, false });
        tab->lines.push_back(std::move(tl));
    }
    if (tab->lines.size() > 5000) {
        tab->lines.erase(tab->lines.begin(), tab->lines.begin() + (tab->lines.size() - 5000));
    }
    if (m_outputCallback) m_outputCallback();
}

static void CopyTextToClipboardHelper(const std::wstring& text) {
    if (!OpenClipboard(NULL)) return;
    EmptyClipboard();
    size_t bytes = (text.length() + 1) * sizeof(wchar_t);
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (hMem) {
        void* pMem = GlobalLock(hMem);
        if (pMem) {
            memcpy(pMem, text.c_str(), bytes);
            GlobalUnlock(hMem);
            SetClipboardData(CF_UNICODETEXT, hMem);
        }
    }
    CloseClipboard();
}

void TerminalPanel::OpenGitHubLoginTab(const std::wstring& workingDir) {
    if (!m_isOpen) {
        Open(workingDir.empty() ? m_defaultWorkingDir : workingDir);
    }

    std::lock_guard<std::recursive_mutex> tabsLock(m_tabsMutex);

    TerminalTab* tab = nullptr;
    int existingIdx = -1;
    for (size_t i = 0; i < m_tabs.size(); ++i) {
        if (m_tabs[i]->title == L"Github Login" || m_tabs[i]->isGitHubLoginTab) {
            existingIdx = static_cast<int>(i);
            break;
        }
    }

    if (existingIdx >= 0) {
        m_activeTabIdx = existingIdx;
        tab = m_tabs[existingIdx].get();
        tab->Terminate();
        tab->title = L"Github Login";
        tab->canClose = true;
        tab->isGitHubLoginTab = true;
        tab->gitHubBrowserOpened = false;
        tab->gitHubAuthCompleted = false;
        tab->isServerTab = false;
        tab->workingDir = StripExtendedPathPrefix(workingDir.empty() ? m_defaultWorkingDir : workingDir);
        tab->gitHubAuthUser.clear();
        tab->gitHubLoginCode.clear();
        std::lock_guard<std::mutex> lock(tab->bufferMutex);
        tab->lines.clear();
    } else {
        auto newTab = std::make_unique<TerminalTab>();
        newTab->shellType = TerminalShellType::PowerShell;
        newTab->title = L"Github Login";
        newTab->canClose = true;
        newTab->isGitHubLoginTab = true;
        newTab->gitHubBrowserOpened = false;
        newTab->gitHubAuthCompleted = false;
        newTab->isServerTab = false; // allows Enter key interaction
        newTab->workingDir = StripExtendedPathPrefix(workingDir.empty() ? m_defaultWorkingDir : workingDir);
        newTab->isAlive = false;
        newTab->onOutput = m_outputCallback;
        m_tabs.push_back(std::move(newTab));
        m_activeTabIdx = static_cast<int>(m_tabs.size() - 1);
        tab = m_tabs.back().get();
    }

    if (tab) {
        std::wstring userPrompt = L"User";
        wchar_t winUser[256] = {0};
        DWORD winUserLen = 256;
        if (GetUserNameW(winUser, &winUserLen) && winUserLen > 0) {
            userPrompt = winUser;
        }

        {
            std::lock_guard<std::mutex> lock(tab->bufferMutex);

            // 1. PS C:\Users\<user>> gh auth login
            {
                TerminalLine lPrompt;
                std::wstring promptPfx = L"PS C:\\Users\\" + userPrompt + L"> ";
                lPrompt.rawText = promptPfx + L"gh auth login";
                lPrompt.spans.push_back({ promptPfx, D2D1::ColorF(0.85f, 0.85f, 0.88f), false });
                lPrompt.spans.push_back({ L"gh", D2D1::ColorF(0.95f, 0.80f, 0.25f), true });
                lPrompt.spans.push_back({ L" auth login", D2D1::ColorF(0.95f, 0.95f, 0.95f), false });
                tab->lines.push_back(std::move(lPrompt));
            }

            // 2. ? What account do you want to log into? GitHub.com
            {
                TerminalLine l;
                l.rawText = L"? What account do you want to log into? GitHub.com";
                l.spans.push_back({ L"? ", D2D1::ColorF(0.20f, 0.85f, 0.45f), true });
                l.spans.push_back({ L"What account do you want to log into? ", D2D1::ColorF(1.0f, 1.0f, 1.0f), true });
                l.spans.push_back({ L"GitHub.com", D2D1::ColorF(0.35f, 0.65f, 0.95f), false });
                tab->lines.push_back(std::move(l));
            }

            // 3. ? What is your preferred protocol for Git operations? HTTPS
            {
                TerminalLine l;
                l.rawText = L"? What is your preferred protocol for Git operations? HTTPS";
                l.spans.push_back({ L"? ", D2D1::ColorF(0.20f, 0.85f, 0.45f), true });
                l.spans.push_back({ L"What is your preferred protocol for Git operations? ", D2D1::ColorF(1.0f, 1.0f, 1.0f), true });
                l.spans.push_back({ L"HTTPS", D2D1::ColorF(0.35f, 0.65f, 0.95f), false });
                tab->lines.push_back(std::move(l));
            }

            // 4. ? Authenticate Git with your GitHub credentials? Yes
            {
                TerminalLine l;
                l.rawText = L"? Authenticate Git with your GitHub credentials? Yes";
                l.spans.push_back({ L"? ", D2D1::ColorF(0.20f, 0.85f, 0.45f), true });
                l.spans.push_back({ L"Authenticate Git with your GitHub credentials? ", D2D1::ColorF(1.0f, 1.0f, 1.0f), true });
                l.spans.push_back({ L"Yes", D2D1::ColorF(0.35f, 0.65f, 0.95f), false });
                tab->lines.push_back(std::move(l));
            }

            // 5. ? How would you like to authenticate GitHub CLI? Login with a web browser
            {
                TerminalLine l;
                l.rawText = L"? How would you like to authenticate GitHub CLI? Login with a web browser";
                l.spans.push_back({ L"? ", D2D1::ColorF(0.20f, 0.85f, 0.45f), true });
                l.spans.push_back({ L"How would you like to authenticate GitHub CLI? ", D2D1::ColorF(1.0f, 1.0f, 1.0f), true });
                l.spans.push_back({ L"Login with a web browser", D2D1::ColorF(0.35f, 0.65f, 0.95f), false });
                tab->lines.push_back(std::move(l));
            }

            // Blank line
            {
                TerminalLine l;
                l.rawText = L"";
                tab->lines.push_back(std::move(l));
            }
        }

        // Search for real gh.exe
        std::wstring ghPath = ResolveGhExeForTerminal();

        if (!ghPath.empty()) {
            HANDLE hStdoutRead = NULL, hStdoutWrite = NULL;
            HANDLE hStderrRead = NULL, hStderrWrite = NULL;
            HANDLE hStdinRead = NULL, hStdinWrite = NULL;

            SECURITY_ATTRIBUTES sa{};
            sa.nLength = sizeof(SECURITY_ATTRIBUTES);
            sa.bInheritHandle = TRUE;
            sa.lpSecurityDescriptor = NULL;

            CreatePipe(&hStdoutRead, &hStdoutWrite, &sa, 0);
            SetHandleInformation(hStdoutRead, HANDLE_FLAG_INHERIT, 0);

            CreatePipe(&hStderrRead, &hStderrWrite, &sa, 0);
            SetHandleInformation(hStderrRead, HANDLE_FLAG_INHERIT, 0);

            CreatePipe(&hStdinRead, &hStdinWrite, &sa, 0);
            SetHandleInformation(hStdinWrite, HANDLE_FLAG_INHERIT, 0);

            tab->hStdinWrite = hStdinWrite;
            tab->hStdoutRead = hStdoutRead;
            tab->hStderrRead = hStderrRead;

            STARTUPINFOW si{};
            si.cb = sizeof(si);
            si.hStdError = hStderrWrite;
            si.hStdOutput = hStdoutWrite;
            si.hStdInput = hStdinRead;
            si.dwFlags |= STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
            si.wShowWindow = SW_HIDE;

            PROCESS_INFORMATION pi{};
            std::wstring cmd = L"\"" + ghPath + L"\" auth login --hostname github.com --git-protocol https --web --clipboard";
            std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
            cmdBuf.push_back(L'\0');

            std::vector<wchar_t> cleanEnvBlock = BuildTabEnvBlock();
            std::wstring cleanWorkDir = StripExtendedPathPrefix(tab->workingDir);
            std::error_code dirEc;
            if (!cleanWorkDir.empty() && !std::filesystem::exists(cleanWorkDir, dirEc)) {
                cleanWorkDir.clear();
            }
            LPCWSTR workDirPtr = cleanWorkDir.empty() ? nullptr : cleanWorkDir.c_str();

            BOOL ok = CreateProcessW(
                NULL,
                cmdBuf.data(),
                NULL,
                NULL,
                TRUE,
                CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP | CREATE_UNICODE_ENVIRONMENT,
                cleanEnvBlock.data(),
                workDirPtr,
                &si,
                &pi
            );

            CloseHandle(hStdoutWrite);
            CloseHandle(hStderrWrite);
            CloseHandle(hStdinRead);

            if (ok) {
                tab->hProcess = pi.hProcess;
                tab->hThread = pi.hThread;
                tab->processId = pi.dwProcessId;
                tab->isAlive = true;

                TerminalTab* pTab = tab;
                auto onAuthSuccess = m_onGitHubAuthSuccess;
                auto onOutput = m_outputCallback;

                auto parseOutput = [pTab, onOutput](const char* data, size_t len, bool isErr) {
                    if (!data || len == 0) return;
                    pTab->AppendOutput(data, len, isErr);

                    // Scan for real one-time code: e.g. "! One-time code (BA4D-68FD) copied to clipboard"
                    std::string s(data, len);
                    size_t pos = s.find("One-time code (");
                    if (pos != std::string::npos) {
                        size_t endP = s.find(")", pos + 15);
                        if (endP != std::string::npos) {
                            std::string codeStr = s.substr(pos + 15, endP - (pos + 15));
                            std::wstring wCode(codeStr.begin(), codeStr.end());
                            {
                                std::lock_guard<std::mutex> lock(pTab->bufferMutex);
                                pTab->gitHubLoginCode = wCode;
                            }
                            CopyTextToClipboardHelper(wCode);
                        }
                    } else {
                        pos = s.find("First copy your one-time code: ");
                        if (pos != std::string::npos) {
                            size_t startC = pos + 31;
                            size_t endC = s.find_first_of("\r\n ", startC);
                            if (endC == std::string::npos) endC = s.length();
                            std::string codeStr = s.substr(startC, endC - startC);
                            std::wstring wCode(codeStr.begin(), codeStr.end());
                            {
                                std::lock_guard<std::mutex> lock(pTab->bufferMutex);
                                pTab->gitHubLoginCode = wCode;
                            }
                            CopyTextToClipboardHelper(wCode);
                        }
                    }

                    // Check for logged in username ("Logged in as <user>" or "Logged in to github.com account <user>")
                    std::string parsedUser;
                    pos = s.find("Logged in as ");
                    if (pos != std::string::npos) {
                        size_t startU = pos + 13;
                        size_t endU = s.find_first_of("\r\n \t\x1b", startU);
                        if (endU == std::string::npos) endU = s.length();
                        parsedUser = s.substr(startU, endU - startU);
                    } else {
                        size_t hostPos = s.find("Logged in to ");
                        if (hostPos != std::string::npos) {
                            size_t acctPos = s.find("account ", hostPos + 13);
                            if (acctPos != std::string::npos) {
                                size_t startU = acctPos + 8;
                                size_t endU = s.find_first_of("\r\n \t(\x1b", startU);
                                if (endU == std::string::npos) endU = s.length();
                                parsedUser = s.substr(startU, endU - startU);
                            }
                        }
                    }
                    if (!parsedUser.empty()) {
                        std::lock_guard<std::mutex> lock(pTab->bufferMutex);
                        pTab->gitHubAuthUser = std::wstring(parsedUser.begin(), parsedUser.end());
                    }

                    if (onOutput) onOutput();
                };

                // Asynchronous stdout reader thread
                tab->readerThread = std::thread([pTab, hStdoutRead, parseOutput, onAuthSuccess, onOutput]() {
                    char buf[4096];
                    DWORD bytesRead = 0;
                    while (pTab->isAlive.load() && ReadFile(hStdoutRead, buf, sizeof(buf) - 1, &bytesRead, NULL) && bytesRead > 0) {
                        buf[bytesRead] = '\0';
                        parseOutput(buf, bytesRead, false);
                    }
                    bool wasAlive = pTab->isAlive.load();
                    if (wasAlive && pTab->hProcess) {
                        WaitForSingleObject(pTab->hProcess, INFINITE);
                        // Allow stderrReaderThread a brief window to finish parsing final "Logged in to..." lines
                        std::this_thread::sleep_for(std::chrono::milliseconds(60));
                        DWORD exitCode = 1;
                        if (GetExitCodeProcess(pTab->hProcess, &exitCode)) {
                            pTab->processExitCode.store(static_cast<int>(exitCode));
                            if (exitCode == 0) {
                                std::wstring authUser;
                                {
                                    std::lock_guard<std::mutex> lock(pTab->bufferMutex);
                                    if (pTab->gitHubAuthUser.empty()) {
                                        pTab->gitHubAuthUser = ReadGitHubUserFromHostsYml();
                                    }
                                    if (pTab->gitHubAuthUser.empty()) {
                                        pTab->gitHubAuthUser = L"GitHub User";
                                    }
                                    authUser = pTab->gitHubAuthUser;
                                }
                                pTab->gitHubAuthCompleted = true;
                                pTab->isAlive = false;
                                if (onAuthSuccess) {
                                    onAuthSuccess(authUser);
                                }
                                if (onOutput) onOutput();
                            } else {
                                std::string errMsg = "\r\n! GitHub authentication exited with code " + std::to_string(exitCode) + ".\r\n";
                                pTab->AppendOutput(errMsg.data(), errMsg.size(), true);
                                pTab->isAlive = false;
                                if (onOutput) onOutput();
                            }
                        } else {
                            pTab->isAlive = false;
                        }
                    }
                });

                // Asynchronous stderr reader thread (gh prints device codes and info to stderr)
                tab->stderrReaderThread = std::thread([pTab, hStderrRead, parseOutput]() {
                    char buf[4096];
                    DWORD bytesRead = 0;
                    while (pTab->isAlive.load() && ReadFile(hStderrRead, buf, sizeof(buf) - 1, &bytesRead, NULL) && bytesRead > 0) {
                        buf[bytesRead] = '\0';
                        bool isActualError = (strstr(buf, "error:") != nullptr || strstr(buf, "failed") != nullptr);
                        parseOutput(buf, bytesRead, isActualError);
                    }
                });
            }
        } else {
            // gh.exe not found on system: notify user
            std::lock_guard<std::mutex> lock(tab->bufferMutex);
            TerminalLine lErr;
            lErr.rawText = L"! GitHub CLI (gh) was not found on PATH. Please install it from https://cli.github.com/";
            lErr.spans.push_back({ L"! ", D2D1::ColorF(0.95f, 0.80f, 0.20f), true });
            lErr.spans.push_back({ L"GitHub CLI (gh) was not found on PATH. Please install it from https://cli.github.com/", D2D1::ColorF(0.92f, 0.92f, 0.92f), false });
            tab->lines.push_back(std::move(lErr));
        }

        tab->scrollOffsetY = 0.0f;
        tab->scrollOffsetLines = 0;
    }

    if (m_outputCallback) m_outputCallback();
}

void TerminalPanel::TriggerGitHubLoginEnter() {
    TerminalTab* tab = nullptr;
    {
        std::lock_guard<std::recursive_mutex> tabsLock(m_tabsMutex);
        for (auto& t : m_tabs) {
            if (t && (t->title == L"Github Login" || t->isGitHubLoginTab)) {
                tab = t.get();
                break;
            }
        }
    }
    if (!tab || tab->gitHubAuthCompleted || tab->gitHubBrowserOpened) return;
    tab->gitHubBrowserOpened = true;

    if (tab->isAlive.load()) {
        tab->SendInput("\n");
    }

    // Launch GitHub device login page in default web browser strictly once per login session
    if (!tab->suppressBrowserLaunchForTest) {
        ShellExecuteW(NULL, L"open", L"https://github.com/login/device", NULL, NULL, SW_SHOWNORMAL);
    }

    // If gh process is not running or finishes synchronously (e.g. mock / unit test mode), complete auth:
    if (!tab->isAlive.load() || !tab->hProcess) {
        tab->gitHubAuthCompleted = true;
        std::wstring user = tab->gitHubAuthUser;
        if (user.empty()) user = ReadGitHubUserFromHostsYml();
        if (user.empty()) user = L"GitHub User";
        {
            std::lock_guard<std::mutex> lock(tab->bufferMutex);
            TerminalLine l1;
            l1.rawText = L"✓ Authentication complete.";
            l1.spans.push_back({ L"✓ ", D2D1::ColorF(0.20f, 0.85f, 0.45f), true });
            l1.spans.push_back({ L"Authentication complete.", D2D1::ColorF(0.95f, 0.95f, 0.95f), false });
            tab->lines.push_back(std::move(l1));

            TerminalLine l2;
            l2.rawText = L"- gh config set -h github.com git_protocol https";
            l2.spans.push_back({ L"- ", D2D1::ColorF(0.55f, 0.58f, 0.65f), false });
            l2.spans.push_back({ L"gh config set -h github.com git_protocol https", D2D1::ColorF(0.85f, 0.85f, 0.88f), false });
            tab->lines.push_back(std::move(l2));

            TerminalLine l3;
            l3.rawText = L"✓ Configured git protocol";
            l3.spans.push_back({ L"✓ ", D2D1::ColorF(0.20f, 0.85f, 0.45f), true });
            l3.spans.push_back({ L"Configured git protocol", D2D1::ColorF(0.95f, 0.95f, 0.95f), false });
            tab->lines.push_back(std::move(l3));

            TerminalLine l4;
            l4.rawText = L"✓ Logged in as " + user;
            l4.spans.push_back({ L"✓ ", D2D1::ColorF(0.20f, 0.85f, 0.45f), true });
            l4.spans.push_back({ L"Logged in as ", D2D1::ColorF(0.95f, 0.95f, 0.95f), false });
            l4.spans.push_back({ user, D2D1::ColorF(0.35f, 0.65f, 0.95f), true });
            tab->lines.push_back(std::move(l4));
        }

        if (m_onGitHubAuthSuccess) {
            m_onGitHubAuthSuccess(user);
        }
    }

    if (m_outputCallback) m_outputCallback();
}

bool TerminalPanel::IsGitHubLoginActive() const noexcept {
    for (const auto& tab : m_tabs) {
        if (tab && (tab->title == L"Github Login" || tab->isGitHubLoginTab) && !tab->gitHubAuthCompleted) {
            return true;
        }
    }
    return false;
}

void TerminalPanel::TerminateServerSession(const std::wstring& projectRoot) {
    std::lock_guard<std::recursive_mutex> tabsLock(m_tabsMutex);
    for (auto& tab : m_tabs) {
        if (tab && tab->isServerTab) {
            if (projectRoot.empty() || _wcsicmp(tab->associatedFilePath.c_str(), projectRoot.c_str()) == 0) {
                HANDLE hProc = tab->hProcess;
                DWORD pid = tab->processId;
                tab->hProcess = nullptr;
                tab->processId = 0;
                if (hProc || pid != 0) {
                    std::thread([hProc, pid]() {
                        if (pid != 0) SafeKillProcessTree(pid);
                        if (hProc) {
                            TerminateProcess(hProc, 0);
                            CloseHandle(hProc);
                        }
                    }).detach();
                }
                std::lock_guard<std::mutex> lock(tab->bufferMutex);
                TerminalLine lStop;
                lStop.rawText = L"\r\n● Server stopped.";
                lStop.spans.push_back({ L"● Server stopped.", D2D1::ColorF(0.92f, 0.40f, 0.40f, 1.0f), true });
                tab->lines.push_back(std::move(lStop));
                if (tab->onOutput) tab->onOutput();
            }
        }
    }
}

void TerminalPanel::RunWorkspaceTaskTab(const std::wstring& taskLabel, const std::wstring& command, const std::wstring& workingDir, bool focusTab) {
    if (taskLabel.empty() || command.empty()) return;
    const std::wstring key = L"task:" + taskLabel;
    int existingIdx = -1;
    {
        std::lock_guard<std::recursive_mutex> lock(m_tabsMutex);
        for (size_t i = 0; i < m_tabs.size(); ++i) {
            if (m_tabs[i] && m_tabs[i]->shellType == TerminalShellType::Custom &&
                m_tabs[i]->associatedFilePath == key) {
                existingIdx = static_cast<int>(i);
                break;
            }
        }
    }
    if (existingIdx >= 0) {
        CloseTab(static_cast<size_t>(existingIdx));
    }

    auto tab = std::make_unique<TerminalTab>();
    tab->title = L"Task: " + taskLabel;
    tab->shellType = TerminalShellType::Custom;
    tab->customCommand = command;
    tab->workingDir = workingDir.empty() ? m_defaultWorkingDir : workingDir;
    tab->associatedFilePath = key;
    tab->canClose = true;
    tab->onOutput = m_outputCallback;
    tab->onExecutionError = m_onExecutionError;
    tab->onClearRuntimeErrors = m_onClearRuntimeErrors;
    tab->onProblemMatched = m_onProblemMatched;
    {
        std::lock_guard<std::mutex> lock(tab->bufferMutex);
        TerminalLine hdr;
        hdr.rawText = L"[task] > " + command;
        hdr.spans.push_back({ hdr.rawText, D2D1::ColorF(0.45f, 0.78f, 0.98f), true });
        tab->lines.push_back(std::move(hdr));
    }
    StartShellProcess(*tab);
    {
        std::lock_guard<std::recursive_mutex> lock(m_tabsMutex);
        m_tabs.push_back(std::move(tab));
        int newIdx = static_cast<int>(m_tabs.size()) - 1;
        if (focusTab || m_activeTabIdx < 0) {
            m_activeTabIdx = newIdx;
        }
    }
    if (focusTab) {
        m_isOpen = true;
    }
    if (m_outputCallback) m_outputCallback();
}

bool TerminalPanel::StopWorkspaceTaskTab(const std::wstring& taskLabel) {
    if (taskLabel.empty()) return false;
    const std::wstring key = L"task:" + taskLabel;
    bool wasAlive = false;
    std::lock_guard<std::recursive_mutex> lock(m_tabsMutex);
    for (const auto& t : m_tabs) {
        if (t && t->shellType == TerminalShellType::Custom && t->associatedFilePath == key) {
            wasAlive = t->isAlive.load();
            t->Terminate();
            {
                std::lock_guard<std::mutex> bufLock(t->bufferMutex);
                TerminalLine msg;
                msg.rawText = L"[task stopped]";
                msg.spans.push_back({ msg.rawText, D2D1::ColorF(0.95f, 0.75f, 0.30f), false });
                t->lines.push_back(std::move(msg));
            }
            if (t->onOutput) t->onOutput();
            break;
        }
    }
    return wasAlive;
}

bool TerminalPanel::IsWorkspaceTaskRunning(const std::wstring& taskLabel) const {
    if (taskLabel.empty()) return false;
    const std::wstring key = L"task:" + taskLabel;
    std::lock_guard<std::recursive_mutex> lock(m_tabsMutex);
    for (const auto& t : m_tabs) {
        if (t && t->shellType == TerminalShellType::Custom && t->associatedFilePath == key) {
            return t->isAlive.load();
        }
    }
    return false;
}

DWORD TerminalPanel::GetWorkspaceTaskExitCode(const std::wstring& taskLabel) const {
    if (taskLabel.empty()) return 0;
    const std::wstring key = L"task:" + taskLabel;
    std::lock_guard<std::recursive_mutex> lock(m_tabsMutex);
    for (const auto& t : m_tabs) {
        if (t && t->shellType == TerminalShellType::Custom && t->associatedFilePath == key) {
            return t->processExitCode.load();
        }
    }
    return 0;
}

bool TerminalPanel::HasActiveServerSession(const std::wstring& projectRoot) const {
    for (const auto& tab : m_tabs) {
        if (tab && tab->isServerTab) {
            if (projectRoot.empty() || _wcsicmp(tab->associatedFilePath.c_str(), projectRoot.c_str()) == 0) {
                if (tab->hProcess) {
                    DWORD exitCode = 0;
                    if (GetExitCodeProcess(tab->hProcess, &exitCode) && exitCode == STILL_ACTIVE) {
                        return true;
                    }
                }
            }
        }
    }
    return false;
}

bool TerminalPanel::HasServerError(const std::wstring& projectRoot) const {
    for (const auto& tab : m_tabs) {
        if (tab && tab->isServerTab) {
            if (projectRoot.empty() || _wcsicmp(tab->associatedFilePath.c_str(), projectRoot.c_str()) == 0) {
                if (tab->hasError) return true;
            }
        }
    }
    return false;
}

std::wstring TerminalPanel::GetServerErrorText(const std::wstring& projectRoot) const {
    for (const auto& tab : m_tabs) {
        if (tab && tab->isServerTab) {
            if (projectRoot.empty() || _wcsicmp(tab->associatedFilePath.c_str(), projectRoot.c_str()) == 0) {
                if (tab->hasError) return tab->lastErrorText;
            }
        }
    }
    return L"";
}

TerminalTab* TerminalPanel::FindServerTab(const std::wstring& projectRoot) {
    for (auto& tab : m_tabs) {
        if (tab && tab->isServerTab) {
            if (projectRoot.empty() || _wcsicmp(tab->associatedFilePath.c_str(), projectRoot.c_str()) == 0) {
                return tab.get();
            }
        }
    }
    return nullptr;
}

DebugBackend TerminalPanel::SelectDebugBackendForFile(const std::wstring& filePath) noexcept {
    if (filePath.empty()) return DebugBackend::None;
    std::filesystem::path p(filePath);
    std::wstring ext = p.extension().wstring();
    for (auto& c : ext) c = static_cast<wchar_t>(towlower(c));
    if (ext == L".py" || ext == L".pyw") {
        return DebugBackend::Pdb;
    }
    if (ext == L".js" || ext == L".mjs" || ext == L".cjs" || ext == L".ts" || ext == L".tsx" || ext == L".jsx") {
        return DebugBackend::Node;
    }
    return DebugBackend::None;
}

std::string TerminalPanel::GetDebugActionCommand(DebugBackend backend, DebugAction action) {
    switch (action) {
    case DebugAction::Continue:
        return "c\r\n";
    case DebugAction::Pause:
        return (backend == DebugBackend::Node) ? "pause\r\n" : "";
    case DebugAction::StepOver:
        return "n\r\n";
    case DebugAction::StepInto:
        return "s\r\n";
    case DebugAction::StepOut:
        return (backend == DebugBackend::Pdb) ? "r\r\n" : "o\r\n";
    case DebugAction::Restart:
        return "restart\r\n";
    case DebugAction::Stop:
        return (backend == DebugBackend::Pdb) ? "q\r\n" : ".exit\r\n";
    default:
        return "";
    }
}

std::vector<std::string> TerminalPanel::BuildBreakpointCommands(DebugBackend backend,
                                                                const std::wstring& filePath,
                                                                const std::vector<size_t>& breakpoints) {
    std::vector<std::string> cmds;
    if (backend == DebugBackend::None || filePath.empty()) return cmds;

    auto toUtf8 = [](const std::wstring& w) -> std::string {
        if (w.empty()) return "";
        int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, NULL, 0, NULL, NULL);
        if (len <= 1) return "";
        std::string s(len - 1, '\0');
        WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &s[0], len, NULL, NULL);
        return s;
    };

    if (backend == DebugBackend::Pdb) {
        std::error_code ec;
        std::filesystem::path absPath = std::filesystem::absolute(filePath, ec);
        std::wstring target = ec ? filePath : absPath.wstring();
        std::string u8Target = toUtf8(target);
        for (size_t bp0 : breakpoints) {
            cmds.push_back("b " + u8Target + ":" + std::to_string(bp0 + 1) + "\r\n");
        }
        cmds.push_back("c\r\n");
    } else if (backend == DebugBackend::Node) {
        std::filesystem::path p(filePath);
        std::wstring baseName = p.filename().wstring();
        std::string u8Base = toUtf8(baseName);
        std::string escaped;
        for (char c : u8Base) {
            if (c == '\'' || c == '\\') escaped.push_back('\\');
            escaped.push_back(c);
        }
        for (size_t bp0 : breakpoints) {
            cmds.push_back("sb('" + escaped + "', " + std::to_string(bp0 + 1) + ")\r\n");
        }
        cmds.push_back("c\r\n");
    }
    return cmds;
}

bool TerminalPanel::ParseDebugPausedLine(const std::wstring& line, DebugBackend backend,
                                         std::wstring& outFile, int& outLine1Based) {
    outFile.clear();
    outLine1Based = 0;
    if (line.empty()) return false;

    std::wstring s = line;
    while (!s.empty() && (s.front() == L' ' || s.front() == L'\t')) s.erase(s.begin());
    while (!s.empty() && (s.back() == L'\r' || s.back() == L'\n' || s.back() == L' ')) s.pop_back();

    // Pdb pattern: "> c:\path\to\file.py(12)func_name()" or "(Pdb) > c:\path\to\file.py(12)<module>()"
    if (backend == DebugBackend::Pdb || backend == DebugBackend::None) {
        size_t gtPos = s.find(L"> ");
        if (gtPos != std::wstring::npos && (gtPos == 0 || s.rfind(L"(Pdb)", 0) == 0)) {
            size_t pathStart = gtPos + 2;
            size_t closeParen = s.rfind(L')');
            if (closeParen != std::wstring::npos && closeParen > pathStart) {
                // Find the (digits) right before function name
                size_t openParen = std::wstring::npos;
                size_t numEnd = 0;
                for (size_t i = pathStart; i < s.length(); ++i) {
                    if (s[i] == L'(' && i + 1 < s.length() && iswdigit(s[i + 1])) {
                        size_t j = i + 1;
                        while (j < s.length() && iswdigit(s[j])) j++;
                        if (j < s.length() && s[j] == L')') {
                            openParen = i;
                            numEnd = j;
                        }
                    }
                }
                if (openParen != std::wstring::npos && openParen > pathStart) {
                    std::wstring candidateFile = s.substr(pathStart, openParen - pathStart);
                    if (candidateFile != L"<string>" && candidateFile != L"<stdin>") {
                        try {
                            int ln = std::stoi(s.substr(openParen + 1, numEnd - (openParen + 1)));
                            if (ln > 0) {
                                outFile = candidateFile;
                                outLine1Based = ln;
                                return true;
                            }
                        } catch (...) {}
                    }
                }
            }
        }
    }

    // Node inspect pattern: "break in file.js:12" or "break in start (file.js:12)"
    if (backend == DebugBackend::Node || backend == DebugBackend::None) {
        size_t brkPos = s.find(L"break in ");
        if (brkPos != std::wstring::npos) {
            std::wstring rest = s.substr(brkPos + 9);
            if (!rest.empty() && rest.back() == L')') {
                size_t lp = rest.rfind(L'(');
                if (lp != std::wstring::npos) {
                    rest = rest.substr(lp + 1, rest.length() - lp - 2);
                }
            }
            size_t colonPos = rest.rfind(L':');
            if (colonPos != std::wstring::npos && colonPos > 0 && colonPos + 1 < rest.length()) {
                bool allDigits = true;
                for (size_t i = colonPos + 1; i < rest.length(); ++i) {
                    if (!iswdigit(rest[i])) {
                        allDigits = false;
                        break;
                    }
                }
                if (allDigits) {
                    try {
                        int ln = std::stoi(rest.substr(colonPos + 1));
                        if (ln > 0) {
                            outFile = rest.substr(0, colonPos);
                            outLine1Based = ln;
                            return true;
                        }
                    } catch (...) {}
                }
            }
        }
    }

    return false;
}

void TerminalPanel::StartDebugSession(const std::wstring& filePath, const std::wstring& workingDir,
                                      const std::vector<size_t>& breakpoints, const std::wstring& pythonExe) {
    if (!m_isOpen) {
        Open(workingDir);
    }

    // Terminate existing debug console tab if open
    for (size_t i = 0; i < m_tabs.size(); ++i) {
        if (m_tabs[i]->shellType == TerminalShellType::DebugConsole) {
            CloseTab(i);
            break;
        }
    }

    m_debugProcessEnded.store(false);
    m_debugTargetFile = filePath;
    m_debugWorkingDir = workingDir.empty() ? m_defaultWorkingDir : workingDir;
    m_pendingBreakpoints = breakpoints;
    m_debugPythonExe = pythonExe;
    m_debugBackend = SelectDebugBackendForFile(filePath);
    m_useDapBackend = false;
    m_dap.StopSession();

    auto debugTab = std::make_unique<TerminalTab>();
    debugTab->shellType = TerminalShellType::DebugConsole;
    debugTab->title = L"Debug Console";
    debugTab->workingDir = m_debugWorkingDir;
    debugTab->associatedFilePath = filePath;
    debugTab->debugBackend = m_debugBackend;
    debugTab->onOutput = m_outputCallback;
    debugTab->onExecutionError = m_onExecutionError;
    debugTab->onClearRuntimeErrors = m_onClearRuntimeErrors;
    debugTab->onProblemMatched = m_onProblemMatched;
    debugTab->onDebugPaused = m_onDebugPaused;
    debugTab->onDebugResumed = m_onDebugResumed;
    debugTab->onDebugEnded = [this]() {
        m_debugProcessEnded.store(true);
        if (m_outputCallback) m_outputCallback();
    };

    if (m_debugBackend == DebugBackend::None) {
        m_isDebugActive = true;
        debugTab->isIdleDebugConsole = true;
        std::filesystem::path p(filePath);
        std::wstring ext = p.extension().wstring();
        {
            std::lock_guard<std::mutex> lock(debugTab->bufferMutex);
            TerminalLine l0;
            if (filePath.empty()) {
                l0.rawText = L"● [Debugger] Debug Console ready. Press F5 on a Python (.py) or JavaScript/TypeScript (.js/.ts) file to start debugging.";
                l0.spans.push_back({ L"● [Debugger] ", D2D1::ColorF(0.20f, 0.85f, 0.55f), true });
                l0.spans.push_back({ L"Debug Console ready. Press F5 on a Python (.py) or JavaScript/TypeScript (.js/.ts) file to start debugging.", D2D1::ColorF(0.85f, 0.88f, 0.92f), false });
            } else {
                std::wstring msg = L"Interactive CLI debugging is supported for Python (pdb) and Node.js (V8 Inspector). File: " + p.filename().wstring();
                l0.rawText = L"● [Debugger] " + msg;
                l0.spans.push_back({ L"● [Debugger] ", D2D1::ColorF(0.95f, 0.75f, 0.25f), true });
                l0.spans.push_back({ msg, D2D1::ColorF(0.85f, 0.88f, 0.92f), false });
            }
            debugTab->lines.push_back(std::move(l0));
        }
        StartShellProcess(*debugTab);
        m_tabs.push_back(std::move(debugTab));
        m_activeTabIdx = static_cast<int>(m_tabs.size() - 1);
        if (m_outputCallback) m_outputCallback();
        return;
    }

    m_isDebugActive = true;
    std::filesystem::path p(filePath);
    std::wstring backendName = (m_debugBackend == DebugBackend::Pdb) ? L"Python pdb" : L"Node.js V8 Inspector";
    std::wstring bpSummary = std::to_wstring(breakpoints.size()) + (breakpoints.size() == 1 ? L" breakpoint" : L" breakpoints");

    {
        std::lock_guard<std::mutex> lock(debugTab->bufferMutex);
        TerminalLine l0;
        std::wstring infoText = backendName + L" · " + bpSummary + L" · " + p.filename().wstring();
        l0.rawText = L"● [Debugger] " + infoText;
        l0.spans.push_back({ L"● [Debugger] ", D2D1::ColorF(0.20f, 0.85f, 0.55f), true });
        l0.spans.push_back({ infoText, D2D1::ColorF(0.92f, 0.92f, 0.92f), false });
        debugTab->lines.push_back(std::move(l0));
    }

    StartShellProcess(*debugTab);

    // Inject active editor breakpoints and auto-continue to first breakpoint (or program completion)
    if (debugTab->isAlive.load()) {
        auto cmds = BuildBreakpointCommands(m_debugBackend, filePath, breakpoints);
        for (const auto& cmdStr : cmds) {
            debugTab->SendInput(cmdStr);
        }
    }

    m_tabs.push_back(std::move(debugTab));
    m_activeTabIdx = static_cast<int>(m_tabs.size() - 1);

    if (m_outputCallback) m_outputCallback();
}

void TerminalPanel::SyncBreakpoint(const std::wstring& filePath, size_t line0, bool added) {
    if (!m_isDebugActive) return;
    if (m_useDapBackend && m_dap.IsRunning()) {
        auto it = std::find(m_pendingBreakpoints.begin(), m_pendingBreakpoints.end(), line0);
        if (added && it == m_pendingBreakpoints.end()) m_pendingBreakpoints.push_back(line0);
        else if (!added && it != m_pendingBreakpoints.end()) m_pendingBreakpoints.erase(it);

        size_t target1 = line0 + 1;
        m_activeDapBreakpoints.erase(
            std::remove_if(m_activeDapBreakpoints.begin(), m_activeDapBreakpoints.end(),
                           [&](const phide::dev::DapBreakpoint& bp) {
                               return bp.line1Based == target1 &&
                                      (filePath.empty() || _wcsicmp(bp.filePath.c_str(), filePath.c_str()) == 0);
                           }),
            m_activeDapBreakpoints.end());
        if (added) {
            phide::dev::DapBreakpoint nb;
            nb.filePath = filePath;
            nb.line1Based = target1;
            nb.enabled = true;
            m_activeDapBreakpoints.push_back(std::move(nb));
        }
        m_dap.UpdateBreakpoints(m_activeDapBreakpoints);
        return;
    }
    if (m_debugBackend == DebugBackend::None) return;
    TerminalTab* tab = nullptr;
    for (auto& t : m_tabs) {
        if (t && t->shellType == TerminalShellType::DebugConsole) {
            tab = t.get();
            break;
        }
    }
    if (!tab || !tab->isAlive.load()) return;

    // Update pending list for restarts
    auto it = std::find(m_pendingBreakpoints.begin(), m_pendingBreakpoints.end(), line0);
    if (added) {
        if (it == m_pendingBreakpoints.end()) m_pendingBreakpoints.push_back(line0);
    } else {
        if (it != m_pendingBreakpoints.end()) m_pendingBreakpoints.erase(it);
    }

    auto toUtf8 = [](const std::wstring& w) -> std::string {
        if (w.empty()) return "";
        int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, NULL, 0, NULL, NULL);
        if (len <= 1) return "";
        std::string s(len - 1, '\0');
        WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &s[0], len, NULL, NULL);
        return s;
    };

    if (m_debugBackend == DebugBackend::Pdb) {
        std::error_code ec;
        std::filesystem::path absPath = std::filesystem::absolute(filePath, ec);
        std::string u8Target = toUtf8(ec ? filePath : absPath.wstring());
        std::string cmd = (added ? "b " : "cl ") + u8Target + ":" + std::to_string(line0 + 1) + "\r\n";
        tab->SendInput(cmd);
    } else if (m_debugBackend == DebugBackend::Node) {
        std::filesystem::path p(filePath);
        std::string u8Base = toUtf8(p.filename().wstring());
        std::string escaped;
        for (char c : u8Base) {
            if (c == '\'' || c == '\\') escaped.push_back('\\');
            escaped.push_back(c);
        }
        std::string cmd = (added ? "sb('" : "cb('") + escaped + "', " + std::to_string(line0 + 1) + ")\r\n";
        tab->SendInput(cmd);
    }
}

void TerminalPanel::ShowDebugConsole() {
    if (!m_isOpen) {
        Open(m_defaultWorkingDir);
    }
    for (size_t i = 0; i < m_tabs.size(); ++i) {
        if (m_tabs[i]->shellType == TerminalShellType::DebugConsole) {
            m_activeTabIdx = static_cast<int>(i);
            if (m_outputCallback) m_outputCallback();
            return;
        }
    }
    // Create an idle Debug Console tab without spawning a bogus node inspect process
    auto debugTab = std::make_unique<TerminalTab>();
    debugTab->shellType = TerminalShellType::DebugConsole;
    debugTab->title = L"Debug Console";
    debugTab->workingDir = m_defaultWorkingDir;
    debugTab->isIdleDebugConsole = true;
    debugTab->debugBackend = DebugBackend::None;
    debugTab->onOutput = m_outputCallback;
    {
        std::lock_guard<std::mutex> lock(debugTab->bufferMutex);
        TerminalLine l0;
        l0.rawText = L"● [Debugger] Debug Console ready. Press F5 to start a debugging session.";
        l0.spans.push_back({ L"● [Debugger] ", D2D1::ColorF(0.20f, 0.85f, 0.55f), true });
        l0.spans.push_back({ L"Debug Console ready. Press F5 to start a debugging session.", D2D1::ColorF(0.85f, 0.88f, 0.92f), false });
        debugTab->lines.push_back(std::move(l0));
    }
    StartShellProcess(*debugTab);
    m_tabs.push_back(std::move(debugTab));
    m_activeTabIdx = static_cast<int>(m_tabs.size() - 1);
    if (m_outputCallback) m_outputCallback();
}

void TerminalPanel::StartDapDebugSession(const phide::dev::LaunchConfig& cfg,
                                         const std::vector<phide::dev::DapBreakpoint>& breakpoints,
                                         const std::wstring& pythonExe) {
    StopDebugSession();
    if (!m_isOpen) {
        Open(cfg.cwd.empty() ? m_defaultWorkingDir : cfg.cwd);
    }

    // Remove existing DebugConsole tabs so only the live DAP console is active
    for (int i = static_cast<int>(m_tabs.size()) - 1; i >= 0; --i) {
        if (m_tabs[i]->shellType == TerminalShellType::DebugConsole) {
            m_tabs[i]->Terminate();
            m_tabs.erase(m_tabs.begin() + i);
        }
    }

    m_activeLaunchConfig = cfg;
    m_activeDapBreakpoints = breakpoints;
    m_debugTargetFile = cfg.program;
    m_debugWorkingDir = cfg.cwd.empty() ? m_defaultWorkingDir : cfg.cwd;
    m_debugPythonExe = pythonExe;
    m_pendingBreakpoints.clear();
    for (const auto& bp : breakpoints) {
        if (bp.line1Based > 0) m_pendingBreakpoints.push_back(bp.line1Based - 1);
    }
    m_debugProcessEnded.store(false);
    m_isDebugActive = true;
    m_useDapBackend = true;
    m_debugBackend = SelectDebugBackendForFile(cfg.program);

    auto debugTab = std::make_unique<TerminalTab>();
    debugTab->shellType = TerminalShellType::DebugConsole;
    debugTab->title = cfg.name.empty() ? L"Debug Console (DAP)" : cfg.name;
    debugTab->workingDir = m_debugWorkingDir;
    debugTab->associatedFilePath = cfg.program;
    debugTab->debugBackend = m_debugBackend;
    debugTab->isIdleDebugConsole = true;
    debugTab->onOutput = m_outputCallback;
    debugTab->onExecutionError = m_onExecutionError;
    debugTab->onClearRuntimeErrors = m_onClearRuntimeErrors;
    debugTab->onProblemMatched = m_onProblemMatched;
    debugTab->onDebugPaused = m_onDebugPaused;
    debugTab->onDebugResumed = m_onDebugResumed;
    debugTab->onDebugEnded = m_onDebugEnded;

    {
        std::lock_guard<std::mutex> lock(debugTab->bufferMutex);
        TerminalLine l0;
        std::wstring info = L"[DAP] Launching " + (cfg.type.empty() ? L"auto" : cfg.type) + L" · " +
                            std::filesystem::path(cfg.program).filename().wstring() + L" (" +
                            std::to_wstring(breakpoints.size()) + L" breakpoints)";
        l0.rawText = info;
        l0.spans.push_back({ info, D2D1::ColorF(0.24f, 0.78f, 0.96f), true });
        debugTab->lines.push_back(std::move(l0));
    }

    m_tabs.push_back(std::move(debugTab));
    m_activeTabIdx = static_cast<int>(m_tabs.size() - 1);

    TerminalTab* rawTab = m_tabs.back().get();
    m_dap.onOutput = [this, rawTab](const std::wstring& txt) {
        if (m_isDestroying.load()) return;
        {
            std::lock_guard<std::recursive_mutex> tabsLock(m_tabsMutex);
            // Split multiline text cleanly into active debug tab if still present
            for (const auto& t : m_tabs) {
                if (t.get() == rawTab) {
                    std::lock_guard<std::mutex> lock(rawTab->bufferMutex);
                    std::wstringstream ss(txt);
                    std::wstring ln;
                    while (std::getline(ss, ln)) {
                        if (!ln.empty() && ln.back() == L'\r') ln.pop_back();
                        if (ln.empty()) continue;
                        TerminalLine tl;
                        tl.rawText = ln;
                        D2D1_COLOR_F col = (ln.find(L"Exception") != std::wstring::npos || ln.find(L"error") != std::wstring::npos)
                            ? D2D1::ColorF(0.95f, 0.42f, 0.42f)
                            : D2D1::ColorF(0.88f, 0.90f, 0.94f);
                        tl.spans.push_back({ ln, col, false });
                        rawTab->lines.push_back(std::move(tl));
                    }
                    const size_t maxDapLines = static_cast<size_t>((std::clamp)(rawTab->maxScrollbackLines, 200, 20000));
                    if (rawTab->lines.size() > maxDapLines) {
                        size_t trimCnt = rawTab->lines.size() - maxDapLines;
                        rawTab->lines.erase(rawTab->lines.begin(), rawTab->lines.begin() + trimCnt);
                    }
                    break;
                }
            }
        }
        if (!m_isDestroying.load() && m_outputCallback) m_outputCallback();
    };
    m_dap.onPaused = [this](const std::wstring& filePath, int line1) {
        if (m_isDestroying.load()) return;
        if (m_onDebugPaused) m_onDebugPaused(filePath, line1);
        if (m_outputCallback) m_outputCallback();
    };
    m_dap.onContinued = [this]() {
        if (m_isDestroying.load()) return;
        if (m_onDebugResumed) m_onDebugResumed();
        if (m_outputCallback) m_outputCallback();
    };
    m_dap.onStateChanged = [this]() {
        if (m_isDestroying.load()) return;
        if (m_outputCallback) m_outputCallback();
    };
    m_dap.onTerminated = [this](int exitCode) {
        (void)exitCode;
        if (m_isDestroying.load()) return;
        m_debugProcessEnded.store(true);
        m_isDebugActive = false;
        m_useDapBackend = false;
        if (m_onDebugEnded) m_onDebugEnded();
        if (m_outputCallback) m_outputCallback();
    };

    auto curSnap = m_dap.GetSnapshot();
    bool started = m_dap.StartSession(cfg, breakpoints, curSnap.exceptions, pythonExe);
    if (!started) {
        // Graceful fallback to legacy interactive ConPTY backend if no DAP adapter binary started
        m_useDapBackend = false;
        std::vector<size_t> lines0 = m_pendingBreakpoints;
        StartDebugSession(cfg.program, m_debugWorkingDir, lines0, pythonExe);
        return;
    }

    if (m_outputCallback) m_outputCallback();
}

void TerminalPanel::UpdateDapBreakpoints(const std::vector<phide::dev::DapBreakpoint>& bps) {
    m_activeDapBreakpoints = bps;
    m_pendingBreakpoints.clear();
    for (const auto& b : bps) {
        if (b.line1Based > 0) m_pendingBreakpoints.push_back(b.line1Based - 1);
    }
    if (m_useDapBackend && m_dap.IsRunning()) {
        m_dap.UpdateBreakpoints(bps);
    }
}

void TerminalPanel::TriggerDebugAction(DebugAction action) {
    if (!m_isDebugActive) return;
    if (action == DebugAction::Stop) {
        StopDebugSession();
        return;
    }
    if (m_useDapBackend) {
        if (action == DebugAction::Restart) {
            if (m_onDebugResumed) m_onDebugResumed();
            StartDapDebugSession(m_activeLaunchConfig, m_activeDapBreakpoints, m_debugPythonExe);
            return;
        }
        if (action == DebugAction::Pause) {
            m_dap.Pause();
            return;
        }
        if (m_onDebugResumed) m_onDebugResumed();
        if (action == DebugAction::Continue) m_dap.Continue();
        else if (action == DebugAction::StepOver) m_dap.StepOver();
        else if (action == DebugAction::StepInto) m_dap.StepInto();
        else if (action == DebugAction::StepOut) m_dap.StepOut();
        return;
    }
    if (action == DebugAction::Restart) {
        if (m_onDebugResumed) m_onDebugResumed();
        if (!m_debugTargetFile.empty()) {
            StartDebugSession(m_debugTargetFile, m_debugWorkingDir, m_pendingBreakpoints, m_debugPythonExe);
            return;
        }
    }

    TerminalTab* tab = nullptr;
    for (auto& t : m_tabs) {
        if (t && t->shellType == TerminalShellType::DebugConsole) {
            tab = t.get();
            break;
        }
    }
    if (!tab) return;

    if (m_onDebugResumed) {
        m_onDebugResumed();
    }

    std::string cmd = GetDebugActionCommand(m_debugBackend, action);
    if (!cmd.empty()) {
        tab->SendInput(cmd);
    }
}

void TerminalPanel::StopDebugSession() {
    m_isDebugActive = false;
    m_debugProcessEnded.store(false);
    if (m_useDapBackend) {
        m_useDapBackend = false;
        m_dap.StopSession();
    }
    if (m_onDebugEnded) {
        m_onDebugEnded();
    }
    for (auto& tab : m_tabs) {
        if (tab && tab->shellType == TerminalShellType::DebugConsole) {
            if (tab->isAlive.load() && tab->hProcess) {
                std::string quitCmd = GetDebugActionCommand(tab->debugBackend, DebugAction::Stop);
                if (!quitCmd.empty()) {
                    tab->SendInput(quitCmd);
                }
                WaitForSingleObject(tab->hProcess, 150);
            }
            tab->Terminate();
        }
    }
    m_debugBackend = DebugBackend::None;
    if (m_outputCallback) m_outputCallback();
}

bool TerminalPanel::HitTestButtons(POINT pt) const noexcept {
    if (!m_isOpen) return false;
    auto inRect = [](POINT p, const D2D1_RECT_F& rc) {
        return p.x >= rc.left && p.x <= rc.right && p.y >= rc.top && p.y <= rc.bottom;
    };
    if (m_isDebugActive && HitTestDebugButtons(pt) != DebugAction::None) {
        return true;
    }
    if (inRect(pt, m_newTabBtnBounds) || inRect(pt, m_shellDropdownBtnBounds) ||
        inRect(pt, m_splitBtnBounds) || inRect(pt, m_optionsBtnBounds) ||
        inRect(pt, m_undockBtnBounds) ||
        inRect(pt, m_fullScreenBtnBounds) || inRect(pt, m_minimizeBtnBounds) ||
        inRect(pt, m_clearConsoleBtnBounds) ||
        inRect(pt, m_dbgRailStartBounds) || inRect(pt, m_dbgRailStopBounds) ||
        inRect(pt, m_dbgRailContBounds) || inRect(pt, m_dbgRailPauseBounds) ||
        inRect(pt, m_dbgRailOverBounds) || inRect(pt, m_dbgRailIntoBounds) ||
        inRect(pt, m_dbgRailOutBounds) || inRect(pt, m_dbgRailConfigBounds) ||
        inRect(pt, m_dbgStartBtnBounds) || inRect(pt, m_dbgConfigChipBounds) ||
        inRect(pt, m_dbgSecVarsHdrBounds) || inRect(pt, m_dbgSecWatchHdrBounds) ||
        inRect(pt, m_dbgSecStackHdrBounds) || inRect(pt, m_dbgSecBpsHdrBounds)) {
        return true;
    }
    for (const auto& tab : m_tabs) {
        if (inRect(pt, tab->tabBounds) || (tab->canClose && inRect(pt, tab->closeBounds))) {
            return true;
        }
        if (tab->splitTab && inRect(pt, tab->splitTab->splitCloseBounds)) {
            return true;
        }
    }
    if (HitTestMenuArea(pt)) return true;
    return false;
}

bool TerminalPanel::HitTestTextArea(POINT pt) const noexcept {
    if (!m_isOpen) return false;
    return pt.x >= m_textAreaBounds.left && pt.x <= m_textAreaBounds.right &&
           pt.y >= m_textAreaBounds.top && pt.y <= m_textAreaBounds.bottom;
}

bool TerminalPanel::OnMouseDown(POINT pt, const app::AppConfig& config, const std::wstring& workingDir) {
    (void)config;
    if (!m_isOpen) return false;

    auto inRect = [](POINT p, const D2D1_RECT_F& rc) {
        return p.x >= rc.left && p.x <= rc.right && p.y >= rc.top && p.y <= rc.bottom;
    };

    // Check Find-in-Terminal Bar Clicks (#41)
    if (m_showFindBar && m_findBarBounds.right > m_findBarBounds.left && inRect(pt, m_findBarBounds)) {
        m_findFocused = inRect(pt, m_findInputBounds);
        if (inRect(pt, m_findPrevBounds)) {
            StepFindMatch(-1);
        } else if (inRect(pt, m_findNextBounds)) {
            StepFindMatch(1);
        } else if (inRect(pt, m_findCaseBounds)) {
            m_findCaseSensitive = !m_findCaseSensitive;
            SetFindQuery(m_findQuery);
        } else if (inRect(pt, m_findCloseBounds)) {
            CloseFindBar();
        }
        return true;
    }
    if (m_renamingTabIdx >= 0 && m_renamingTabIdx < static_cast<int>(m_tabs.size()) &&
        m_tabs[m_renamingTabIdx] && !inRect(pt, m_tabs[m_renamingTabIdx]->tabBounds)) {
        CommitTabRename();
    }

    // Check Ctrl + Click on URL links or Compiler/Linter Problem Matcher links (#30)
    if ((GetKeyState(VK_CONTROL) & 0x8000) != 0) {
        std::wstring clickedUrl;
        if (HitTestUrl(pt, &clickedUrl)) {
            ShellExecuteW(NULL, L"open", clickedUrl.c_str(), NULL, NULL, SW_SHOWNORMAL);
            return true;
        }
        TerminalProblemHit probHit;
        if (HitTestProblemLink(pt, &probHit) && m_onOpenProblemLink) {
            m_onOpenProblemLink(probHit.filePath, probHit.line1Based, probHit.col1Based);
            return true;
        }
    }

    // Check Debug Filter Output input box
    if (m_dbgFilterInputBounds.right > m_dbgFilterInputBounds.left && inRect(pt, m_dbgFilterInputBounds)) {
        m_dbgFilterInputFocused = true;
        m_debugWatchInputFocused = false;
        if (m_outputCallback) m_outputCallback();
        return true;
    }
    m_dbgFilterInputFocused = false;

    // Check Debug Eval Bar click (focuses REPL input, unfocuses watch/filter)
    if (m_dbgEvalBarBounds.right > m_dbgEvalBarBounds.left && inRect(pt, m_dbgEvalBarBounds)) {
        m_debugWatchInputFocused = false;
        m_dbgFilterInputFocused = false;
        if (m_outputCallback) m_outputCallback();
        return true;
    }

    // Check Left Vertical Debug Action Rail (#AndroidStudio bottom layout)
    if (m_dbgRailBounds.right > m_dbgRailBounds.left && inRect(pt, m_dbgRailBounds)) {
        if (inRect(pt, m_dbgRailStartBounds)) {
            if (m_isDebugActive) {
                TriggerDebugAction(DebugAction::Restart);
            } else if (m_onStartDebug) {
                std::vector<phide::dev::LaunchConfig> cfgs;
                if (m_fetchLaunchConfigs) m_fetchLaunchConfigs(cfgs, m_selectedLaunchConfigIdx);
                m_onStartDebug(cfgs.empty() ? -1 : static_cast<int>(m_selectedLaunchConfigIdx));
            }
        } else if (inRect(pt, m_dbgRailStopBounds) && m_isDebugActive) {
            TriggerDebugAction(DebugAction::Stop);
        } else if (inRect(pt, m_dbgRailContBounds) && m_isDebugActive) {
            TriggerDebugAction(DebugAction::Continue);
        } else if (inRect(pt, m_dbgRailPauseBounds) && m_isDebugActive) {
            TriggerDebugAction(DebugAction::Pause);
        } else if (inRect(pt, m_dbgRailOverBounds) && m_isDebugActive && IsDebugPaused()) {
            TriggerDebugAction(DebugAction::StepOver);
        } else if (inRect(pt, m_dbgRailIntoBounds) && m_isDebugActive && IsDebugPaused()) {
            TriggerDebugAction(DebugAction::StepInto);
        } else if (inRect(pt, m_dbgRailOutBounds) && m_isDebugActive && IsDebugPaused()) {
            TriggerDebugAction(DebugAction::StepOut);
        } else if (inRect(pt, m_dbgRailConfigBounds)) {
            if (m_onOpenLaunchJson) m_onOpenLaunchJson();
        }
        if (m_outputCallback) m_outputCallback();
        return true;
    }

    // Check Debug Inspector Panel (#27 Variables / Watch / Call Stack / Exceptions)
    if (m_debugInspectorBounds.right > m_debugInspectorBounds.left && inRect(pt, m_debugInspectorBounds)) {
        if (inRect(pt, m_dbgStartBtnBounds)) {
            if (m_isDebugActive) {
                TriggerDebugAction(DebugAction::Restart);
            } else if (m_onStartDebug) {
                std::vector<phide::dev::LaunchConfig> cfgs;
                if (m_fetchLaunchConfigs) m_fetchLaunchConfigs(cfgs, m_selectedLaunchConfigIdx);
                m_onStartDebug(cfgs.empty() ? -1 : static_cast<int>(m_selectedLaunchConfigIdx));
            }
            if (m_outputCallback) m_outputCallback();
            return true;
        }
        if (inRect(pt, m_dbgConfigChipBounds)) {
            std::vector<phide::dev::LaunchConfig> cfgs;
            if (m_fetchLaunchConfigs) m_fetchLaunchConfigs(cfgs, m_selectedLaunchConfigIdx);
            if (!cfgs.empty()) {
                m_selectedLaunchConfigIdx = (m_selectedLaunchConfigIdx + 1) % cfgs.size();
            }
            if (m_outputCallback) m_outputCallback();
            return true;
        }
        if (inRect(pt, m_dbgSecVarsHdrBounds)) { m_dbgSecVarsOpen = !m_dbgSecVarsOpen; if (m_outputCallback) m_outputCallback(); return true; }
        if (inRect(pt, m_dbgSecWatchHdrBounds)) { m_dbgSecWatchOpen = !m_dbgSecWatchOpen; if (m_outputCallback) m_outputCallback(); return true; }
        if (inRect(pt, m_dbgSecStackHdrBounds)) { m_dbgSecStackOpen = !m_dbgSecStackOpen; if (m_outputCallback) m_outputCallback(); return true; }
        if (inRect(pt, m_dbgSecBpsHdrBounds)) { m_dbgSecBpsOpen = !m_dbgSecBpsOpen; if (m_outputCallback) m_outputCallback(); return true; }
        if (inRect(pt, m_debugWatchInputBounds)) {
            m_debugWatchInputFocused = true;
            if (m_outputCallback) m_outputCallback();
            return true;
        }
        m_debugWatchInputFocused = false;
        if (inRect(pt, m_debugWatchAddBtnBounds)) {
            if (!m_debugWatchInput.empty()) {
                m_dap.AddWatch(m_debugWatchInput);
                m_debugWatchInput.clear();
            }
            if (m_outputCallback) m_outputCallback();
            return true;
        }
        for (const auto& wd : m_debugWatchDelHits) {
            if (inRect(pt, wd.bounds)) {
                m_dap.RemoveWatch(wd.index);
                if (m_outputCallback) m_outputCallback();
                return true;
            }
        }
        if (inRect(pt, m_debugExcRaisedBounds)) {
            auto opts = m_dap.GetSnapshot().exceptions;
            opts.breakOnRaised = !opts.breakOnRaised;
            m_dap.SetExceptionOptions(opts);
            if (m_outputCallback) m_outputCallback();
            return true;
        }
        if (inRect(pt, m_debugExcUncaughtBounds)) {
            auto opts = m_dap.GetSnapshot().exceptions;
            opts.breakOnUncaught = !opts.breakOnUncaught;
            m_dap.SetExceptionOptions(opts);
            if (m_outputCallback) m_outputCallback();
            return true;
        }
        for (const auto& st : m_debugStackHits) {
            if (inRect(pt, st.bounds)) {
                m_dap.SelectStackFrame(st.frameId);
                if (m_onJumpToDebugLocation) {
                    auto snap = m_dap.GetSnapshot();
                    for (const auto& fr : snap.callStack) {
                        if (fr.id == st.frameId && !fr.sourcePath.empty()) {
                            m_onJumpToDebugLocation(fr.sourcePath, fr.line1Based);
                            break;
                        }
                    }
                }
                if (m_outputCallback) m_outputCallback();
                return true;
            }
        }
        for (const auto& vh : m_debugVarHits) {
            if (inRect(pt, vh.bounds)) {
                m_dap.ExpandVariableChildren(vh.varRef);
                if (m_outputCallback) m_outputCallback();
                return true;
            }
        }
        for (const auto& bp : m_debugBpHits) {
            if (inRect(pt, bp.checkBounds)) {
                if (m_onToggleBreakpoint) m_onToggleBreakpoint(bp.filePath, bp.line1Based, !bp.currentlyEnabled);
                if (m_outputCallback) m_outputCallback();
                return true;
            }
            if (inRect(pt, bp.delBounds)) {
                if (m_onRemoveBreakpoint) m_onRemoveBreakpoint(bp.filePath, bp.line1Based);
                if (m_outputCallback) m_outputCallback();
                return true;
            }
            if (inRect(pt, bp.rowBounds)) {
                if (m_onJumpToDebugLocation) m_onJumpToDebugLocation(bp.filePath, bp.line1Based);
                if (m_outputCallback) m_outputCallback();
                return true;
            }
        }
        return true;
    }
    m_debugWatchInputFocused = false;

    // Check Debug Toolbar Actions
    if (m_isDebugActive) {
        DebugAction dbgAct = HitTestDebugButtons(pt);
        if (dbgAct != DebugAction::None) {
            TriggerDebugAction(dbgAct);
            return true;
        }
    }

    // Check Debug Console category filter chips (All / Info / Errors)
    if (inRect(pt, m_dbgFilterAllBounds)) {
        m_debugConsoleFilterMode = 0;
        if (m_outputCallback) m_outputCallback();
        return true;
    }
    if (inRect(pt, m_dbgFilterInfoBounds)) {
        m_debugConsoleFilterMode = 1;
        if (m_outputCallback) m_outputCallback();
        return true;
    }
    if (inRect(pt, m_dbgFilterErrorsBounds)) {
        m_debugConsoleFilterMode = 2;
        if (m_outputCallback) m_outputCallback();
        return true;
    }

    // Check Clear Console button in Debug Console
    if (inRect(pt, m_clearConsoleBtnBounds)) {
        TerminalTab* tab = GetActiveTab();
        if (tab) {
            std::lock_guard<std::mutex> lock(tab->bufferMutex);
            tab->lines.clear();
            tab->lines.push_back({});
            tab->scrollOffsetLines = 0;
            m_debugConsoleFilterMode = 0;
            if (m_outputCallback) m_outputCallback();
            return true;
        }
    }

    // 1. Check Splitter Resize
    if (HitTestSplitter(pt)) {
        m_isResizing = true;
        if (m_dockPosition == 2) {
            m_dragStartX = static_cast<float>(pt.x);
            m_widthStart = m_rightWidth;
        } else {
            m_dragStartY = static_cast<float>(pt.y);
            m_heightStart = m_height;
        }
        return true;
    }

    // 2. Check Split Button [|]
    if (inRect(pt, m_splitBtnBounds)) {
        SplitActiveTab();
        return true;
    }

    // 3. Check Split Pane Close button
    if (m_activeTabIdx >= 0 && m_activeTabIdx < static_cast<int>(m_tabs.size())) {
        auto& primary = m_tabs[m_activeTabIdx];
        if (primary && primary->splitTab && inRect(pt, primary->splitTab->splitCloseBounds)) {
            CloseSplitPane(static_cast<size_t>(m_activeTabIdx));
            return true;
        }
    }

    // 4. Check Terminal Splitter Drag (vertical divider between panes)
    if (HitTestTerminalSplitter(pt)) {
        m_isSplitDragging = true;
        m_splitDragStartX = static_cast<float>(pt.x);
        if (m_activeTabIdx >= 0 && m_activeTabIdx < static_cast<int>(m_tabs.size())) {
            m_splitRatioStart = m_tabs[m_activeTabIdx]->splitRatio;
        }
        return true;
    }

    // 6. Check Shell Menu Items (Image 2)
    if (m_showShellMenu) {
        if (inRect(pt, m_shellMenuBounds)) {
            float relY = pt.y - (m_shellMenuBounds.top + 6.0f);
            float itemH = 24.0f;
            int idx = static_cast<int>(relY / itemH);
            if (idx >= 0 && idx < static_cast<int>(m_availableProfiles.size())) {
                NewTabFromProfileIndex(static_cast<size_t>(idx), workingDir);
            }
            m_showShellMenu = false;
            return true;
        } else {
            m_showShellMenu = false;
        }
    }

    // 7. Check Options Menu and Submenus (Image 4)
    if (m_showOptionsMenu) {
        // A. Check Engine Submenu
        if ((m_showEngineSubmenu || m_hoveredOptionsMenuItem == 0) && inRect(pt, m_engineSubmenuBounds)) {
            for (size_t s = 0; s < m_engineSubmenuItemBounds.size(); ++s) {
                if (inRect(pt, m_engineSubmenuItemBounds[s]) || (pt.y >= m_engineSubmenuItemBounds[s].top && pt.y <= m_engineSubmenuItemBounds[s].bottom)) {
                    if (s == 0) { m_defaultShellProfile = 0; NewTab(TerminalShellType::PowerShell, workingDir); }
                    else if (s == 1) { m_defaultShellProfile = 1; NewTab(TerminalShellType::Cmd, workingDir); }
                    else if (s == 2) { m_defaultShellProfile = 2; NewTab(TerminalShellType::GitBash, workingDir); }
                    else if (s == 3) { m_defaultShellProfile = 3; NewTab(TerminalShellType::Node, workingDir); }
                    else if (s == 4) { m_defaultShellProfile = 4; NewTab(TerminalShellType::Python, workingDir); }
                    else if (s == 5) { m_engineType = 0; }
                    else if (s == 6) { m_engineType = 1; }
                    break;
                }
            }
            CloseMenus();
            return true;
        }

        // B. Check View Mode Submenu
        if ((m_showViewModeSubmenu || m_hoveredOptionsMenuItem == 6) && inRect(pt, m_viewModeSubmenuBounds)) {
            for (size_t s = 0; s < m_viewModeSubmenuItemBounds.size(); ++s) {
                if (inRect(pt, m_viewModeSubmenuItemBounds[s]) || (pt.y >= m_viewModeSubmenuItemBounds[s].top && pt.y <= m_viewModeSubmenuItemBounds[s].bottom)) {
                    if (s == 0) {
                        // Standard (Docked 360px)
                        if (m_isFullScreen) {
                            ToggleFullScreen();
                            if (m_onToggleFullScreen) m_onToggleFullScreen(m_isFullScreen);
                        }
                        SetHeight(config.ScaleF(360.0f));
                    } else if (s == 1) {
                        // Maximized
                        if (!m_isFullScreen) {
                            ToggleFullScreen();
                            if (m_onToggleFullScreen) m_onToggleFullScreen(m_isFullScreen);
                        }
                    } else if (s == 2) {
                        // Compact (160px)
                        if (m_isFullScreen) {
                            ToggleFullScreen();
                            if (m_onToggleFullScreen) m_onToggleFullScreen(m_isFullScreen);
                        }
                        SetHeight(config.ScaleF(160.0f));
                    }
                    break;
                }
            }
            CloseMenus();
            return true;
        }

        // C. Check Move To Submenu
        if ((m_showMoveToSubmenu || m_hoveredOptionsMenuItem == 7) && inRect(pt, m_moveToSubmenuBounds)) {
            for (size_t s = 0; s < m_moveToSubmenuItemBounds.size(); ++s) {
                if (inRect(pt, m_moveToSubmenuItemBounds[s]) || (pt.y >= m_moveToSubmenuItemBounds[s].top && pt.y <= m_moveToSubmenuItemBounds[s].bottom)) {
                    m_dockPosition = static_cast<int>(s);
                    if (m_onMoveToPosition) m_onMoveToPosition(m_dockPosition);
                    break;
                }
            }
            CloseMenus();
            return true;
        }

        // D. Check Resize Submenu
        if ((m_showResizeSubmenu || m_hoveredOptionsMenuItem == 8) && inRect(pt, m_resizeSubmenuBounds)) {
            for (size_t s = 0; s < m_resizeSubmenuItemBounds.size(); ++s) {
                if (inRect(pt, m_resizeSubmenuItemBounds[s]) || (pt.y >= m_resizeSubmenuItemBounds[s].top && pt.y <= m_resizeSubmenuItemBounds[s].bottom)) {
                    if (s == 0) {
                        // Default Height (360px)
                        if (m_isFullScreen) {
                            ToggleFullScreen();
                            if (m_onToggleFullScreen) m_onToggleFullScreen(m_isFullScreen);
                        }
                        SetHeight(config.ScaleF(360.0f));
                    } else if (s == 1) {
                        // Increase Height (+60px)
                        if (m_isFullScreen) {
                            ToggleFullScreen();
                            if (m_onToggleFullScreen) m_onToggleFullScreen(m_isFullScreen);
                        }
                        SetHeight(m_height + config.ScaleF(60.0f));
                    } else if (s == 2) {
                        // Decrease Height (-60px)
                        if (m_isFullScreen) {
                            ToggleFullScreen();
                            if (m_onToggleFullScreen) m_onToggleFullScreen(m_isFullScreen);
                        }
                        SetHeight(m_height - config.ScaleF(60.0f));
                    } else if (s == 3) {
                        // Maximize / Restore
                        ToggleFullScreen();
                        if (m_onToggleFullScreen) m_onToggleFullScreen(m_isFullScreen);
                    }
                    break;
                }
            }
            CloseMenus();
            return true;
        }

        // E. Check Main Options Menu Items
        if (inRect(pt, m_optionsMenuBounds)) {
            for (size_t i = 0; i < m_optionsItemBounds.size(); ++i) {
                if (inRect(pt, m_optionsItemBounds[i]) || (pt.y >= m_optionsItemBounds[i].top && pt.y <= m_optionsItemBounds[i].bottom)) {
                    if (i == 0) {
                        // Terminal Engine >
                        m_showEngineSubmenu = true;
                        m_showViewModeSubmenu = false;
                        m_showMoveToSubmenu = false;
                        m_showResizeSubmenu = false;
                        m_hoveredOptionsMenuItem = 0;
                        return true;
                    } else if (i == 1) {
                        // Settings
                        CloseMenus();
                        if (m_onOpenSettings) m_onOpenSettings();
                        return true;
                    } else if (i == 3) {
                        // Close All
                        CloseMenus();
                        CloseAllTabs();
                        if (m_onMinimize) m_onMinimize();
                        return true;
                    } else if (i == 4) {
                        // Show Toolbar
                        m_showToolbar = !m_showToolbar;
                        CloseMenus();
                        return true;
                    } else if (i == 5) {
                        // Group Tabs / Split
                        CloseMenus();
                        SplitActiveTab();
                        return true;
                    } else if (i == 6) {
                        // View Mode >
                        m_showViewModeSubmenu = true;
                        m_showEngineSubmenu = false;
                        m_showMoveToSubmenu = false;
                        m_showResizeSubmenu = false;
                        m_hoveredOptionsMenuItem = 6;
                        return true;
                    } else if (i == 7) {
                        // Move to >
                        m_showMoveToSubmenu = true;
                        m_showEngineSubmenu = false;
                        m_showViewModeSubmenu = false;
                        m_showResizeSubmenu = false;
                        m_hoveredOptionsMenuItem = 7;
                        return true;
                    } else if (i == 8) {
                        // Resize >
                        m_showResizeSubmenu = true;
                        m_showEngineSubmenu = false;
                        m_showViewModeSubmenu = false;
                        m_showMoveToSubmenu = false;
                        m_hoveredOptionsMenuItem = 8;
                        return true;
                    } else if (i == 10) {
                        // Remove from Sidebar
                        CloseMenus();
                        Close();
                        if (m_onMinimize) m_onMinimize();
                        return true;
                    }
                    break;
                }
            }
            CloseMenus();
            return true;
        } else {
            // Click outside options menu
            CloseMenus();
        }
    }

    // 5. Check Pane Focus Selection (Checked AFTER floating menus so menu clicks inside split panes aren't swallowed!)
    if (m_activeTabIdx >= 0 && m_activeTabIdx < static_cast<int>(m_tabs.size())) {
        auto& primary = m_tabs[m_activeTabIdx];
        if (primary && primary->splitTab) {
            if (inRect(pt, primary->paneBounds)) {
                primary->activeSplitIndex = 0;
            } else if (inRect(pt, primary->splitTab->paneBounds)) {
                primary->activeSplitIndex = 1;
            }
        }
    }

    // Check Undock / Dock Floating Window Button (↗ / ↙)
    if (inRect(pt, m_undockBtnBounds)) {
        m_dockPosition = (m_dockPosition == 3) ? 0 : 3;
        if (m_onMoveToPosition) {
            m_onMoveToPosition(m_dockPosition);
        }
        return true;
    }

    // Check Full Screen / Maximize Button
    if (inRect(pt, m_fullScreenBtnBounds)) {
        ToggleFullScreen();
        if (m_onToggleFullScreen) {
            m_onToggleFullScreen(m_isFullScreen);
        }
        return true;
    }

    // 8. Check '-' Minimize Button
    if (inRect(pt, m_minimizeBtnBounds)) {
        if (m_onMinimize) {
            m_onMinimize();
        } else {
            Close();
        }
        return true;
    }

    // 9. Check '...' Options Button
    if (inRect(pt, m_optionsBtnBounds)) {
        m_showOptionsMenu = !m_showOptionsMenu;
        m_showShellMenu = false;
        return true;
    }

    // 10. Check 'v' Shell Dropdown Button
    if (inRect(pt, m_shellDropdownBtnBounds)) {
        m_showShellMenu = !m_showShellMenu;
        m_showOptionsMenu = false;
        return true;
    }

    // 11. Check '+' New Tab Button
    if (inRect(pt, m_newTabBtnBounds)) {
        NewTab(TerminalShellType::PowerShell, workingDir);
        return true;
    }

    // 12. Check Tabs and Tab Close Buttons
    for (size_t i = 0; i < m_tabs.size(); ++i) {
        if (m_tabs[i]->canClose && inRect(pt, m_tabs[i]->closeBounds)) {
            CloseTab(i);
            return true;
        }
        if (inRect(pt, m_tabs[i]->tabBounds)) {
            ULONGLONG nowTick = GetTickCount64();
            if (m_lastClickedTabIdx == static_cast<int>(i) &&
                m_lastTabClickTick != 0 &&
                (nowTick - m_lastTabClickTick) <= 450 &&
                m_tabs[i]->canClose) {
                StartTabRename(static_cast<int>(i));
                m_lastTabClickTick = 0;
                m_lastClickedTabIdx = -1;
            } else {
                m_activeTabIdx = static_cast<int>(i);
                m_lastClickedTabIdx = static_cast<int>(i);
                m_lastTabClickTick = nowTick;
                if (m_showFindBar) SetFindQuery(m_findQuery);
            }
            return true;
        }
    }

    // 13. Focus Terminal Content Area & Initiate Selection (check Command Block Copy / Re-run buttons first)
    if (HitTestTextArea(pt)) {
        TerminalTab* tab = GetActiveTab();
        if (tab) {
            for (const auto& blk : tab->commandBlocks) {
                if (inRect(pt, blk.copyBtnBounds)) {
                    std::wstring outText;
                    std::lock_guard<std::mutex> lock(tab->bufferMutex);
                    const size_t endL = (std::min)(blk.endLine + 1, tab->lines.size());
                    for (size_t li = blk.startLine; li < endL; ++li) {
                        if (li > blk.startLine) outText += L"\r\n";
                        outText += tab->lines[li].rawText;
                    }
                    if (!outText.empty()) CopyTextToClipboardHelper(outText);
                    return true;
                }
                if (inRect(pt, blk.rerunBtnBounds) && !blk.commandText.empty()) {
                    int utf8Len = WideCharToMultiByte(CP_UTF8, 0, blk.commandText.c_str(), -1, NULL, 0, NULL, NULL);
                    if (utf8Len > 1) {
                        std::string utf8(utf8Len - 1, '\0');
                        WideCharToMultiByte(CP_UTF8, 0, blk.commandText.c_str(), -1, &utf8[0], utf8Len, NULL, NULL);
                        utf8 += tab->isConPty ? "\r" : "\n";
                        tab->SendInput(utf8);
                        tab->BeginCommandBlock(blk.commandText);
                        tab->scrollOffsetLines = 0;
                    }
                    return true;
                }
            }
            TerminalPos pos = PointToTerminalPos(pt, config, *tab, 0.0f);
            if ((GetKeyState(VK_SHIFT) & 0x8000) != 0 && tab->selection.active) {
                tab->selection.end = pos;
            } else {
                tab->selection.start = pos;
                tab->selection.end = pos;
                tab->selection.active = false;
                m_selectionAnchor = pos;
            }
            m_isSelecting = true;
        }
        return true;
    }

    return false;
}

bool TerminalPanel::OnMouseMove(POINT pt, bool isLButtonDown, float clientH) {
    if (!m_isOpen) return false;
    m_lastMousePt = pt;

    if (m_isResizing && isLButtonDown) {
        if (m_dockPosition == 2) {
            float deltaX = m_dragStartX - static_cast<float>(pt.x);
            m_rightWidth = (std::clamp)(m_widthStart + deltaX, 260.0f, 900.0f);
        } else {
            float deltaY = m_dragStartY - static_cast<float>(pt.y);
            SetHeight(m_heightStart + deltaY);
        }
        return true;
    }

    if (m_isSplitDragging && isLButtonDown) {
        if (m_activeTabIdx >= 0 && m_activeTabIdx < static_cast<int>(m_tabs.size())) {
            auto& primary = m_tabs[m_activeTabIdx];
            if (primary && primary->splitTab) {
                float totalW = m_textAreaBounds.right - m_textAreaBounds.left;
                if (totalW > 50.0f) {
                    float deltaX = static_cast<float>(pt.x) - m_splitDragStartX;
                    float newRatio = m_splitRatioStart + (deltaX / totalW);
                    primary->splitRatio = (std::max)(0.2f, (std::min)(0.8f, newRatio));
                }
            }
        }
        return true;
    }

    if (m_isSelecting && isLButtonDown) {
        TerminalTab* tab = GetActiveTab();
        if (tab) {
            TerminalPos pos = PointToTerminalPos(pt, app::AppConfig{}, *tab, clientH);
            tab->selection.start = m_selectionAnchor;
            tab->selection.end = pos;
            tab->selection.active = (tab->selection.start != tab->selection.end);
            return true;
        }
    }

    auto inRect = [](POINT p, const D2D1_RECT_F& rc) {
        return p.x >= rc.left && p.x <= rc.right && p.y >= rc.top && p.y <= rc.bottom;
    };

    m_hoverNewTab = inRect(pt, m_newTabBtnBounds);
    m_hoverShellDropdown = inRect(pt, m_shellDropdownBtnBounds);
    m_hoverSplitBtn = inRect(pt, m_splitBtnBounds);
    m_hoverOptions = inRect(pt, m_optionsBtnBounds);
    m_hoverUndock = inRect(pt, m_undockBtnBounds);
    m_hoverFullScreen = inRect(pt, m_fullScreenBtnBounds);
    m_hoverMinimize = inRect(pt, m_minimizeBtnBounds);
    m_hoverClearConsole = inRect(pt, m_clearConsoleBtnBounds);

    m_hoveredDbgRailBtn = -1;
    if (inRect(pt, m_dbgRailStartBounds)) m_hoveredDbgRailBtn = 0;
    else if (inRect(pt, m_dbgRailStopBounds)) m_hoveredDbgRailBtn = 1;
    else if (inRect(pt, m_dbgRailContBounds) || inRect(pt, m_dbgRailPauseBounds)) m_hoveredDbgRailBtn = 2;
    else if (inRect(pt, m_dbgRailOverBounds)) m_hoveredDbgRailBtn = 3;
    else if (inRect(pt, m_dbgRailIntoBounds)) m_hoveredDbgRailBtn = 4;
    else if (inRect(pt, m_dbgRailOutBounds)) m_hoveredDbgRailBtn = 5;
    else if (inRect(pt, m_dbgRailConfigBounds)) m_hoveredDbgRailBtn = 6;

    if (m_isDebugActive) {
        m_hoveredDebugAction = HitTestDebugButtons(pt);
    } else {
        m_hoveredDebugAction = DebugAction::None;
    }

    if ((GetKeyState(VK_CONTROL) & 0x8000) != 0 && (HitTestUrl(pt) || HitTestProblemLink(pt))) {
        SetCursor(LoadCursor(NULL, IDC_HAND));
    } else if (HitTestButtons(pt)) {
        SetCursor(LoadCursor(NULL, IDC_HAND));
    } else if (HitTestTextArea(pt)) {
        m_hoveredCmdBlockIdx = -1;
        bool overCmdBtn = false;
        if (TerminalTab* tab = GetActiveTab()) {
            for (size_t bi = 0; bi < tab->commandBlocks.size(); ++bi) {
                const auto& blk = tab->commandBlocks[bi];
                if (inRect(pt, blk.rowBounds)) m_hoveredCmdBlockIdx = static_cast<int>(bi);
                if (inRect(pt, blk.copyBtnBounds) || inRect(pt, blk.rerunBtnBounds)) {
                    overCmdBtn = true;
                    break;
                }
            }
        }
        SetCursor(LoadCursor(NULL, overCmdBtn ? IDC_HAND : IDC_IBEAM));
    }

    m_hoveredTabIdx = -1;
    m_hoveredCloseIdx = -1;
    for (size_t i = 0; i < m_tabs.size(); ++i) {
        if (inRect(pt, m_tabs[i]->tabBounds)) {
            m_hoveredTabIdx = static_cast<int>(i);
        }
        if (m_tabs[i]->canClose && inRect(pt, m_tabs[i]->closeBounds)) {
            m_hoveredCloseIdx = static_cast<int>(i);
        }
    }

    if (m_showShellMenu && inRect(pt, m_shellMenuBounds)) {
        float relY = pt.y - (m_shellMenuBounds.top + 6.0f);
        m_hoveredShellMenuItem = static_cast<int>(relY / 24.0f);
    } else {
        m_hoveredShellMenuItem = -1;
    }

    if (m_showOptionsMenu) {
        if (inRect(pt, m_optionsMenuBounds)) {
            m_hoveredOptionsMenuItem = -1;
            for (size_t i = 0; i < m_optionsItemBounds.size(); ++i) {
                if (inRect(pt, m_optionsItemBounds[i]) || (pt.y >= m_optionsItemBounds[i].top && pt.y <= m_optionsItemBounds[i].bottom && pt.x >= m_optionsMenuBounds.left && pt.x <= m_optionsMenuBounds.right)) {
                    m_hoveredOptionsMenuItem = static_cast<int>(i);
                    if (i == 0) {
                        m_showEngineSubmenu = true;
                        m_showViewModeSubmenu = false;
                        m_showMoveToSubmenu = false;
                        m_showResizeSubmenu = false;
                    } else if (i == 6) {
                        m_showViewModeSubmenu = true;
                        m_showEngineSubmenu = false;
                        m_showMoveToSubmenu = false;
                        m_showResizeSubmenu = false;
                    } else if (i == 7) {
                        m_showMoveToSubmenu = true;
                        m_showEngineSubmenu = false;
                        m_showViewModeSubmenu = false;
                        m_showResizeSubmenu = false;
                    } else if (i == 8) {
                        m_showResizeSubmenu = true;
                        m_showEngineSubmenu = false;
                        m_showViewModeSubmenu = false;
                        m_showMoveToSubmenu = false;
                    }
                    break;
                }
            }
        } else if (!m_showEngineSubmenu && !m_showViewModeSubmenu && !m_showMoveToSubmenu && !m_showResizeSubmenu) {
            m_hoveredOptionsMenuItem = -1;
        }

        // Submenu hover tracking
        m_hoveredEngineSubmenuItem = -1;
        if ((m_showEngineSubmenu || m_hoveredOptionsMenuItem == 0) && inRect(pt, m_engineSubmenuBounds)) {
            for (size_t s = 0; s < m_engineSubmenuItemBounds.size(); ++s) {
                if (inRect(pt, m_engineSubmenuItemBounds[s]) || (pt.y >= m_engineSubmenuItemBounds[s].top && pt.y <= m_engineSubmenuItemBounds[s].bottom)) {
                    m_hoveredEngineSubmenuItem = static_cast<int>(s);
                    break;
                }
            }
        }

        m_hoveredViewModeSubmenuItem = -1;
        if ((m_showViewModeSubmenu || m_hoveredOptionsMenuItem == 6) && inRect(pt, m_viewModeSubmenuBounds)) {
            for (size_t s = 0; s < m_viewModeSubmenuItemBounds.size(); ++s) {
                if (inRect(pt, m_viewModeSubmenuItemBounds[s]) || (pt.y >= m_viewModeSubmenuItemBounds[s].top && pt.y <= m_viewModeSubmenuItemBounds[s].bottom)) {
                    m_hoveredViewModeSubmenuItem = static_cast<int>(s);
                    break;
                }
            }
        }

        m_hoveredMoveToSubmenuItem = -1;
        if ((m_showMoveToSubmenu || m_hoveredOptionsMenuItem == 7) && inRect(pt, m_moveToSubmenuBounds)) {
            for (size_t s = 0; s < m_moveToSubmenuItemBounds.size(); ++s) {
                if (inRect(pt, m_moveToSubmenuItemBounds[s]) || (pt.y >= m_moveToSubmenuItemBounds[s].top && pt.y <= m_moveToSubmenuItemBounds[s].bottom)) {
                    m_hoveredMoveToSubmenuItem = static_cast<int>(s);
                    break;
                }
            }
        }

        m_hoveredResizeSubmenuItem = -1;
        if ((m_showResizeSubmenu || m_hoveredOptionsMenuItem == 8) && inRect(pt, m_resizeSubmenuBounds)) {
            for (size_t s = 0; s < m_resizeSubmenuItemBounds.size(); ++s) {
                if (inRect(pt, m_resizeSubmenuItemBounds[s]) || (pt.y >= m_resizeSubmenuItemBounds[s].top && pt.y <= m_resizeSubmenuItemBounds[s].bottom)) {
                    m_hoveredResizeSubmenuItem = static_cast<int>(s);
                    break;
                }
            }
        }

        if (HitTestMenuArea(pt)) {
            SetCursor(LoadCursor(NULL, IDC_HAND));
            return true;
        }
    } else {
        m_hoveredOptionsMenuItem = -1;
        m_hoveredEngineSubmenuItem = -1;
        m_hoveredViewModeSubmenuItem = -1;
        m_hoveredMoveToSubmenuItem = -1;
        m_hoveredResizeSubmenuItem = -1;
    }

    if (m_showShellMenu && inRect(pt, m_shellMenuBounds)) {
        SetCursor(LoadCursor(NULL, IDC_HAND));
        return true;
    }

    return false;
}

void TerminalPanel::OnMouseUp(POINT pt) {
    (void)pt;
    m_isResizing = false;
    m_isSplitDragging = false;
    if (m_isSelecting) {
        m_isSelecting = false;
        TerminalTab* tab = GetActiveTab();
        if (tab) {
            if (tab->selection.start == tab->selection.end) {
                tab->selection.clear();
            } else if (m_copyOnSelection && tab->selection.hasSelection()) {
                std::wstring sel = tab->GetSelectedText();
                if (!sel.empty()) {
                    CopyTextToClipboardHelper(sel);
                }
            }
        }
    }
}

bool TerminalPanel::OnMouseWheel(POINT pt, short delta) {
    if (!m_isOpen) return false;
    if (m_debugInspectorBounds.right > m_debugInspectorBounds.left &&
        pt.x >= m_debugInspectorBounds.left && pt.x <= m_debugInspectorBounds.right &&
        pt.y >= m_debugInspectorBounds.top && pt.y <= m_debugInspectorBounds.bottom) {
        m_debugInspectorScrollY -= (static_cast<float>(delta) / 120.0f) * 28.0f;
        if (m_debugInspectorScrollY < 0.0f) m_debugInspectorScrollY = 0.0f;
        if (m_debugInspectorScrollY > m_debugInspectorMaxScrollY) m_debugInspectorScrollY = m_debugInspectorMaxScrollY;
        return true;
    }
    if (m_textAreaBounds.bottom > m_textAreaBounds.top && !HitTestTextArea(pt)) return false;
    TerminalTab* tab = GetActiveTab();
    if (!tab) return false;

    int lineDelta = (delta > 0) ? 3 : -3;
    tab->scrollOffsetLines += lineDelta;
    if (tab->scrollOffsetLines < 0) tab->scrollOffsetLines = 0;
    return true;
}

// =============================================================================
// Keyboard Input Handling
// =============================================================================

bool TerminalPanel::OnChar(wchar_t ch) {
    if (!m_isOpen) return false;
    if (m_renamingTabIdx >= 0) {
        if (ch == L'\r' || ch == L'\n') {
            CommitTabRename();
        } else if (ch == L'\b') {
            if (!m_renameBuffer.empty()) m_renameBuffer.pop_back();
        } else if (ch == 27) {
            CancelTabRename();
        } else if (ch >= 32 && m_renameBuffer.size() < 48) {
            m_renameBuffer.push_back(ch);
        }
        return true;
    }
    if (m_dbgFilterInputFocused) {
        if (ch == L'\r' || ch == L'\n') {
            m_dbgFilterInputFocused = false;
        } else if (ch == L'\b') {
            if (!m_dbgFilterQuery.empty()) m_dbgFilterQuery.pop_back();
        } else if (ch == 27) {
            m_dbgFilterQuery.clear();
            m_dbgFilterInputFocused = false;
        } else if (ch >= 32 && ch != 127 && m_dbgFilterQuery.size() < 128) {
            m_dbgFilterQuery.push_back(ch);
        }
        if (m_outputCallback) m_outputCallback();
        return true;
    }
    if (m_showFindBar && m_findFocused) {
        if (ch == L'\r' || ch == L'\n') {
            StepFindMatch(1);
        } else if (ch == L'\b') {
            if (!m_findQuery.empty()) {
                m_findQuery.pop_back();
                SetFindQuery(m_findQuery);
            }
        } else if (ch == 27) {
            CloseFindBar();
        } else if (ch >= 32 && ch != 127 && m_findQuery.size() < 256) {
            m_findQuery.push_back(ch);
            SetFindQuery(m_findQuery);
        }
        return true;
    }
    TerminalTab* tab = GetActiveTab();
    if (!tab) return false;

    // Server tabs (e.g. Vite Server) are dedicated process streams: typing is locked (User requirement)
    if (tab->isServerTab || tab->shellType == TerminalShellType::LiveServer) {
        return true;
    }

    // GitHub Login tab: wait for user to press Enter to launch browser and authenticate
    if (tab->title == L"Github Login" || tab->isGitHubLoginTab) {
        if (ch == L'\r' || ch == L'\n') {
            if (!tab->gitHubAuthCompleted && !tab->gitHubBrowserOpened) {
                TriggerGitHubLoginEnter();
            }
            return true;
        } else if (ch == L'\b') {
            if (!tab->currentInputLine.empty()) {
                tab->currentInputLine.pop_back();
            } else {
                std::lock_guard<std::mutex> lock(tab->bufferMutex);
                if (!tab->lines.empty() && !tab->lines.back().rawText.empty()) {
                    wchar_t lastCh = tab->lines.back().rawText.back();
                    if (lastCh == L' ' || lastCh == L'\t') {
                        tab->lines.back().rawText.pop_back();
                        if (!tab->lines.back().spans.empty()) {
                            if (!tab->lines.back().spans.back().text.empty()) {
                                tab->lines.back().spans.back().text.pop_back();
                                if (tab->lines.back().spans.back().text.empty()) {
                                    tab->lines.back().spans.pop_back();
                                }
                            }
                        }
                    }
                }
            }
            return true;
        }
        return true;
    }

    // Debug Watch Expression Input typing (#27)
    if (m_debugWatchInputFocused && tab->shellType == TerminalShellType::DebugConsole) {
        if (ch == L'\r' || ch == L'\n') {
            std::wstring wExpr = m_debugWatchInput;
            while (!wExpr.empty() && wExpr.front() == L' ') wExpr.erase(wExpr.begin());
            while (!wExpr.empty() && wExpr.back() == L' ') wExpr.pop_back();
            if (!wExpr.empty()) {
                m_dap.AddWatch(wExpr);
            }
            m_debugWatchInput.clear();
            m_debugWatchInputFocused = false;
            if (m_outputCallback) m_outputCallback();
            return true;
        }
        if (ch == L'\b') {
            if (!m_debugWatchInput.empty()) m_debugWatchInput.pop_back();
            if (m_outputCallback) m_outputCallback();
            return true;
        }
        if (ch == 27) {
            m_debugWatchInputFocused = false;
            if (m_outputCallback) m_outputCallback();
            return true;
        }
        if (ch >= 32) {
            m_debugWatchInput.push_back(ch);
            if (m_outputCallback) m_outputCallback();
        }
        return true;
    }

    // ConPTY interactive pass-through: send characters directly to PTY (passwords stay hidden & interactive shells respond immediately)
    if (tab->isConPty && tab->isAlive.load()) {
        if (ch == L'\r' || ch == L'\n') {
            std::wstring cmdText;
            {
                std::lock_guard<std::mutex> lock(tab->bufferMutex);
                if (tab->conPtyCursorLine < tab->lines.size()) {
                    const std::wstring& line = tab->lines[tab->conPtyCursorLine].rawText;
                    size_t gt = line.find(L"> ");
                    size_t dl = line.find(L"$ ");
                    size_t sp = (gt != std::wstring::npos) ? (gt + 2) : ((dl != std::wstring::npos) ? (dl + 2) : 0);
                    if (sp < line.size()) cmdText = line.substr(sp);
                }
            }
            tab->SendInput("\r");
            tab->BeginCommandBlock(cmdText.empty() ? L"command" : cmdText);
            tab->scrollOffsetLines = 0;
        } else if (ch == L'\b') {
            tab->SendInput("\x7f");
        } else if (ch == L'\t') {
            tab->SendInput("\t");
        } else if (ch >= 32) {
            wchar_t wbuf[2] = { ch, L'\0' };
            int utf8Len = WideCharToMultiByte(CP_UTF8, 0, wbuf, 1, NULL, 0, NULL, NULL);
            if (utf8Len > 0) {
                std::string utf8(utf8Len, '\0');
                WideCharToMultiByte(CP_UTF8, 0, wbuf, 1, &utf8[0], utf8Len, NULL, NULL);
                tab->SendInput(utf8);
            }
        }
        return true;
    }

    if (ch == L'\r' || ch == L'\n') {
        std::wstring trimmed = tab->currentInputLine;
        while (!trimmed.empty() && (trimmed.front() == L' ' || trimmed.front() == L'\t')) trimmed.erase(trimmed.begin());
        while (!trimmed.empty() && (trimmed.back() == L' ' || trimmed.back() == L'\t')) trimmed.pop_back();
        std::wstring lower = trimmed;
        for (auto& c : lower) c = towlower(c);
        bool isClearCmd = (lower == L"cls" || lower == L"clear" || lower == L"clear-host");
        if (isClearCmd) {
            std::lock_guard<std::mutex> lock(tab->bufferMutex);
            tab->lines.clear();
            tab->lines.push_back({});
            tab->scrollOffsetY = 0.0f;
            tab->scrollOffsetLines = 0;
        }

        // Add to history (capped <= 200 entries)
        if (!trimmed.empty()) {
            if (tab->commandHistory.empty() || tab->commandHistory.back() != tab->currentInputLine) {
                tab->commandHistory.push_back(tab->currentInputLine);
                if (tab->commandHistory.size() > 200) {
                    tab->commandHistory.erase(tab->commandHistory.begin(),
                                              tab->commandHistory.begin() + (tab->commandHistory.size() - 200));
                }
            }
        }
        tab->historyIndex = -1;

        // For Node and Python, append user's command to lines so it remains visible above output
        if (tab->shellType == TerminalShellType::Node || tab->shellType == TerminalShellType::Python) {
            std::lock_guard<std::mutex> lock(tab->bufferMutex);
            if (!tab->lines.empty()) {
                tab->lines.back().rawText += tab->currentInputLine;
                tab->lines.back().spans.push_back({ tab->currentInputLine, D2D1::ColorF(0.92f, 0.92f, 0.92f), false });
                tab->lines.push_back({});
            }
        } else if (tab->shellType == TerminalShellType::DebugConsole) {
            std::wstring expr = trimmed;
            {
                std::lock_guard<std::mutex> lock(tab->bufferMutex);
                TerminalLine lInput;
                lInput.rawText = L"❯ " + tab->currentInputLine;
                lInput.spans.push_back({ L"❯ ", D2D1::ColorF(0.35f, 0.82f, 0.98f), true });
                lInput.spans.push_back({ tab->currentInputLine, D2D1::ColorF(0.95f, 0.78f, 0.35f), false });
                tab->lines.push_back(std::move(lInput));
            }

            std::wstring evalResult;
            bool hasDap = (m_useDapBackend && m_dap.IsRunning());
            if (hasDap && !expr.empty()) {
                // Release tab->bufferMutex during blocking DAP evaluation so render/output never deadlock
                evalResult = m_dap.EvaluateBlocking(expr);
                if (evalResult.empty()) evalResult = L"<no response>";
            } else if (!hasDap && !expr.empty() && (tab->isIdleDebugConsole || !tab->isAlive.load())) {
                evalResult = L"[Debug Console] Start a debug session (F5) to evaluate expressions in the active frame.";
            }

            if (!evalResult.empty()) {
                std::lock_guard<std::mutex> lock(tab->bufferMutex);
                TerminalLine lRes;
                lRes.rawText = L"◀ " + evalResult;
                lRes.spans.push_back({ L"◀ ", hasDap ? D2D1::ColorF(0.20f, 0.85f, 0.55f) : D2D1::ColorF(0.65f, 0.68f, 0.74f), true });
                lRes.spans.push_back({ evalResult, hasDap ? D2D1::ColorF(0.40f, 0.85f, 0.95f) : D2D1::ColorF(0.75f, 0.78f, 0.84f), false });
                tab->lines.push_back(std::move(lRes));
            }
            if (hasDap || tab->isIdleDebugConsole || !tab->isAlive.load()) {
                tab->currentInputLine.clear();
                tab->inputCursorCol = 0;
                if (m_outputCallback) m_outputCallback();
                return true;
            }
        }

        // Convert currentInputLine to UTF-8 and send complete line + newline to process
        tab->lastScannedLineIdx = tab->lines.size();
        tab->hadExecutionErrorInCurrentCommand = false;
        tab->pendingErrorFile.clear();
        tab->pendingErrorLine = 0;
        tab->pendingErrorToken.clear();
        if (m_onClearRuntimeErrors) {
            m_onClearRuntimeErrors();
        }

        if (!isClearCmd) {
            int utf8Len = WideCharToMultiByte(CP_UTF8, 0, tab->currentInputLine.c_str(), -1, NULL, 0, NULL, NULL);
            if (utf8Len > 1) {
                std::string utf8(utf8Len - 1, '\0');
                WideCharToMultiByte(CP_UTF8, 0, tab->currentInputLine.c_str(), -1, &utf8[0], utf8Len, NULL, NULL);
                // Pipe-based shells (notably Git Bash readline) treat "\r\n" as two Enter keypresses.
                utf8 += "\n";
                tab->SendInput(utf8);
            } else {
                tab->SendInput("\n");
            }
        tab->SendInput("\n");
        }

        if (!isClearCmd && !trimmed.empty()) {
            tab->BeginCommandBlock(trimmed);
        }
        tab->currentInputLine.clear();
        tab->inputCursorCol = 0;
        tab->scrollOffsetLines = 0; // pin back to bottom
        return true;
    } else if (ch == L'\b') {
        if (tab->inputCursorCol > 0 && tab->inputCursorCol <= static_cast<int>(tab->currentInputLine.length())) {
            tab->currentInputLine.erase(tab->inputCursorCol - 1, 1);
            tab->inputCursorCol--;
        } else if (tab->inputCursorCol == 0 && tab->currentInputLine.empty()) {
            std::lock_guard<std::mutex> lock(tab->bufferMutex);
            if (!tab->lines.empty() && !tab->lines.back().rawText.empty()) {
                if (tab->lines.back().rawText.ends_with(L"[D")) {
                    tab->lines.back().rawText.pop_back();
                    tab->lines.back().rawText.pop_back();
                    if (!tab->lines.back().spans.empty()) {
                        auto& sp = tab->lines.back().spans.back();
                        if (sp.text.ends_with(L"[D")) {
                            sp.text.pop_back();
                            sp.text.pop_back();
                        }
                    }
                }
            }
        }
        return true;
    } else if (ch == L'\t') {
        if (tab->inputCursorCol >= 0 && tab->inputCursorCol <= static_cast<int>(tab->currentInputLine.length())) {
            tab->currentInputLine.insert(tab->inputCursorCol, L"    ");
            tab->inputCursorCol += 4;
        } else {
            tab->currentInputLine += L"    ";
            tab->inputCursorCol = static_cast<int>(tab->currentInputLine.length());
        }
        return true;
    } else if (ch >= 32) {
        if (tab->inputCursorCol >= 0 && tab->inputCursorCol <= static_cast<int>(tab->currentInputLine.length())) {
            tab->currentInputLine.insert(tab->inputCursorCol, 1, ch);
            tab->inputCursorCol++;
        } else {
            tab->currentInputLine += ch;
            tab->inputCursorCol = static_cast<int>(tab->currentInputLine.length());
        }
        return true;
    }
    return true;
}

bool TerminalPanel::OnKeyDown(UINT vk, bool isCtrl, bool isShift) {
    if (!m_isOpen) return false;
    if (m_renamingTabIdx >= 0) {
        if (vk == VK_RETURN) {
            CommitTabRename();
            return true;
        }
        if (vk == VK_ESCAPE) {
            CancelTabRename();
            return true;
        }
        return true;
    }
    if (isCtrl && !isShift && (vk == 'F' || vk == 'f')) {
        OpenFindBar();
        if (!m_findQuery.empty()) SetFindQuery(m_findQuery);
        return true;
    }
    if (m_showFindBar) {
        if (vk == VK_ESCAPE) {
            CloseFindBar();
            return true;
        }
        if (vk == VK_F3 || (m_findFocused && vk == VK_RETURN)) {
            StepFindMatch(isShift ? -1 : 1);
            return true;
        }
        if (m_findFocused && vk == VK_BACK) {
            return true;
        }
    }
    if (m_debugWatchInputFocused) {
        if (vk == VK_ESCAPE) {
            m_debugWatchInputFocused = false;
            return true;
        }
        if (vk == VK_BACK || vk == VK_RETURN) {
            return true;
        }
    }
    TerminalTab* tab = GetActiveTab();
    if (!tab) return false;

    // Server tabs: typing is locked; allow Ctrl+C to send SIGINT, and let other Ctrl shortcuts (e.g. Ctrl+S) pass through to IDE
    if (tab->isServerTab || tab->shellType == TerminalShellType::LiveServer) {
        if (isCtrl && (vk == 'C' || vk == 'c')) {
            tab->SendInput("\x03"); // SIGINT interrupt
            return true;
        }
        if (isCtrl) {
            return false; // Let IDE handle Ctrl+S, Ctrl+Shift+S, Ctrl+P, etc.
        }
        return true; // Ignore typing keys inside read-only server tab
    }

    // GitHub Login tab: Enter key triggers browser opening and completes login flow once
    if (tab->title == L"Github Login" || tab->isGitHubLoginTab) {
        if (vk == VK_RETURN) {
            if (!tab->gitHubAuthCompleted && !tab->gitHubBrowserOpened) {
                TriggerGitHubLoginEnter();
            }
            return true;
        }
        if (isCtrl && isShift && (vk == 'C' || vk == 'c')) {
            if (tab->selection.hasSelection()) {
                CopyTextToClipboardHelper(tab->GetSelectedText());
            }
            return true;
        }
        if (isCtrl && (vk == 'C' || vk == 'c')) {
            tab->Terminate();
            tab->selection.clear();
            tab->currentInputLine.clear();
            {
                std::lock_guard<std::mutex> lock(tab->bufferMutex);
                TerminalLine l;
                l.rawText = L"^C";
                l.spans.push_back({ L"^C", D2D1::ColorF(0.92f, 0.92f, 0.92f), false });
                tab->lines.push_back(std::move(l));
                TerminalLine lCancel;
                lCancel.rawText = L"! Authentication cancelled.";
                lCancel.spans.push_back({ L"! ", D2D1::ColorF(0.95f, 0.80f, 0.20f), true });
                lCancel.spans.push_back({ L"Authentication cancelled.", D2D1::ColorF(0.92f, 0.92f, 0.92f), false });
                tab->lines.push_back(std::move(lCancel));
            }
            return true;
        }
        if (isCtrl) {
            return false;
        }
        return true;
    }

    // 1. Ctrl + Shift + C: Copy selected terminal text to clipboard
    if (isCtrl && isShift && (vk == 'C' || vk == 'c')) {
        if (tab->selection.hasSelection()) {
            CopyTextToClipboardHelper(tab->GetSelectedText());
        }
        return true;
    }

    // 2. Ctrl + Shift + V or Ctrl + V: Paste from clipboard into current terminal input
    if (isCtrl && (vk == 'V' || vk == 'v')) {
        if (OpenClipboard(NULL)) {
            HANDLE hData = GetClipboardData(CF_UNICODETEXT);
            if (hData) {
                LPCWSTR pText = static_cast<LPCWSTR>(GlobalLock(hData));
                if (pText) {
                    std::wstring pasted(pText);
                    if (tab->isConPty && tab->isAlive.load()) {
                        int utf8Len = WideCharToMultiByte(CP_UTF8, 0, pasted.c_str(), -1, NULL, 0, NULL, NULL);
                        if (utf8Len > 1) {
                            std::string utf8(utf8Len - 1, '\0');
                            WideCharToMultiByte(CP_UTF8, 0, pasted.c_str(), -1, &utf8[0], utf8Len, NULL, NULL);
                            tab->SendInput(utf8);
                        }
                    } else if (tab->inputCursorCol >= 0 && tab->inputCursorCol <= static_cast<int>(tab->currentInputLine.length())) {
                        tab->currentInputLine.insert(tab->inputCursorCol, pasted);
                        tab->inputCursorCol += static_cast<int>(pasted.length());
                    } else {
                        tab->currentInputLine += pasted;
                        tab->inputCursorCol = static_cast<int>(tab->currentInputLine.length());
                    }
                    GlobalUnlock(hData);
                }
            }
            CloseClipboard();
        }
        return true;
    }

    // 3. Ctrl + C (strictly without Shift): STOP / CANCEL process execution & input
    if (isCtrl && !isShift && (vk == 'C' || vk == 'c')) {
        tab->selection.clear();
        tab->scrollOffsetLines = 0;
        tab->SendInput("\x03"); // SIGINT interrupt via PTY or pipe
        if (tab->isConPty && tab->isAlive.load()) {
            ULONGLONG now = GetTickCount64();
            // If user presses Ctrl+C again rapidly (< 800ms) while stubborn non-shell child ignores SIGINT, terminate foreground child
            if (tab->lastCtrlCTick != 0 && (now - tab->lastCtrlCTick) <= 800 && tab->processId != 0) {
                InterruptForegroundChildProcesses(tab->processId);
            }
            tab->lastCtrlCTick = now;
            return true;
        }
        size_t killedChildren = 0;
        if (tab->processId != 0) {
            killedChildren = InterruptForegroundChildProcesses(tab->processId);
            if (killedChildren == 0) {
                GenerateConsoleCtrlEvent(CTRL_C_EVENT, tab->processId);
            }
        }
        bool hadInput = !tab->currentInputLine.empty();
        tab->currentInputLine.clear();
        tab->inputCursorCol = 0;
        if (hadInput || killedChildren > 0 || tab->processId == 0) {
            std::lock_guard<std::mutex> lock(tab->bufferMutex);
            if (!tab->lines.empty()) {
                tab->lines.back().rawText += L"^C";
                tab->lines.back().spans.push_back({ L"^C", D2D1::ColorF(0.92f, 0.92f, 0.92f), false });
            }
            tab->lines.push_back({});
            tab->conPtyCursorLine = tab->lines.empty() ? 0 : (tab->lines.size() - 1);
            tab->conPtyCursorCol = 0;
        }
        return true;
    }

    if (isCtrl && !isShift && (vk == VK_UP || vk == VK_DOWN) && !tab->commandBlocks.empty()) {
        const size_t totalL = tab->lines.size();
        const int maxVis = (std::max)(4, static_cast<int>((m_textAreaBounds.bottom - m_textAreaBounds.top) / 18.0f));
        const size_t maxScroll = (totalL > static_cast<size_t>(maxVis)) ? (totalL - static_cast<size_t>(maxVis)) : 0;
        if (m_cmdBlockNavIdx < 0 || m_cmdBlockNavIdx >= static_cast<int>(tab->commandBlocks.size())) {
            m_cmdBlockNavIdx = static_cast<int>(tab->commandBlocks.size()) - 1;
        } else if (vk == VK_UP && m_cmdBlockNavIdx > 0) {
            --m_cmdBlockNavIdx;
        } else if (vk == VK_DOWN && m_cmdBlockNavIdx + 1 < static_cast<int>(tab->commandBlocks.size())) {
            ++m_cmdBlockNavIdx;
        }
        const size_t targetStart = tab->commandBlocks[m_cmdBlockNavIdx].startLine;
        tab->scrollOffsetLines = (maxScroll > targetStart) ? static_cast<int>(maxScroll - targetStart) : 0;
        return true;
    }

    if (tab->isConPty && tab->isAlive.load()) {
        if (vk == VK_BACK || vk == VK_RETURN || vk == VK_TAB) return true;
        if (vk == VK_DELETE) { tab->SendInput("\x1b[3~"); return true; }
        if (vk == VK_INSERT) { tab->SendInput("\x1b[2~"); return true; }
        if (vk == VK_LEFT)   { tab->SendInput("\x1b[D");  return true; }
        if (vk == VK_RIGHT)  { tab->SendInput("\x1b[C");  return true; }
        if (vk == VK_HOME)   { tab->SendInput("\x1b[H");  return true; }
        if (vk == VK_END)    { tab->SendInput("\x1b[F");  return true; }
        if (vk == VK_UP)     { tab->SendInput("\x1b[A");  return true; }
        if (vk == VK_DOWN)   { tab->SendInput("\x1b[B");  return true; }
        if (vk == VK_PRIOR) {
            if (isShift) {
                tab->scrollOffsetLines += 10;
                return true;
            }
            tab->SendInput("\x1b[5~");
            return true;
        }
        if (vk == VK_NEXT) {
            if (isShift) {
                tab->scrollOffsetLines = (std::max)(0, tab->scrollOffsetLines - 10);
                return true;
            }
            tab->SendInput("\x1b[6~");
            return true;
        }
        if (vk >= VK_F1 && vk <= VK_F12) {
            static const char* kFnSeq[12] = {
                "\x1bOP", "\x1bOQ", "\x1bOR", "\x1bOS",
                "\x1b[15~", "\x1b[17~", "\x1b[18~", "\x1b[19~",
                "\x1b[20~", "\x1b[21~", "\x1b[23~", "\x1b[24~"
            };
            tab->SendInput(kFnSeq[vk - VK_F1]);
            return true;
        }
        if (isCtrl && !isShift) {
            if (vk == 'A' || vk == 'a') { tab->SendInput("\x01"); return true; }
            if (vk == 'D' || vk == 'd') { tab->SendInput("\x04"); return true; }
            if (vk == 'E' || vk == 'e') { tab->SendInput("\x05"); return true; }
            if (vk == 'K' || vk == 'k') { tab->SendInput("\x0b"); return true; }
            if (vk == 'L' || vk == 'l') { tab->SendInput("\x0c"); return true; }
            if (vk == 'R' || vk == 'r') { tab->SendInput("\x12"); return true; }
            if (vk == 'U' || vk == 'u') { tab->SendInput("\x15"); return true; }
            if (vk == 'W' || vk == 'w') { tab->SendInput("\x17"); return true; }
            if (vk == 'Y' || vk == 'y') { tab->SendInput("\x19"); return true; }
            if (vk == 'Z' || vk == 'z') { tab->SendInput("\x1a"); return true; }
            return false;
        }
        return false;
    }

    if (vk == VK_BACK) {
        return true; // Swallowed so editor buffer never sees VK_BACK; WM_CHAR handles terminal backspace
    } else if (vk == VK_RETURN) {
        return true; // Swallowed so editor buffer never sees VK_RETURN; WM_CHAR handles terminal newline
    } else if (vk == VK_TAB) {
        return true; // Swallowed so editor buffer never sees VK_TAB; WM_CHAR handles terminal tab
    } else if (vk == VK_DELETE) {
        if (tab->inputCursorCol >= 0 && tab->inputCursorCol < static_cast<int>(tab->currentInputLine.length())) {
            tab->currentInputLine.erase(tab->inputCursorCol, 1);
        }
        return true;
    } else if (vk == VK_LEFT) {
        if (tab->inputCursorCol > 0) {
            tab->inputCursorCol--;
        }
        return true;
    } else if (vk == VK_RIGHT) {
        if (tab->inputCursorCol < static_cast<int>(tab->currentInputLine.length())) {
            tab->inputCursorCol++;
        }
        return true;
    } else if (vk == VK_HOME) {
        tab->inputCursorCol = 0;
        return true;
    } else if (vk == VK_END) {
        tab->inputCursorCol = static_cast<int>(tab->currentInputLine.length());
        return true;
    } else if (vk == VK_UP) {
        if (!tab->commandHistory.empty()) {
            if (tab->historyIndex == -1) {
                tab->historyIndex = static_cast<int>(tab->commandHistory.size()) - 1;
            } else if (tab->historyIndex > 0) {
                tab->historyIndex--;
            }
            if (tab->historyIndex >= 0 && tab->historyIndex < static_cast<int>(tab->commandHistory.size())) {
                tab->currentInputLine = tab->commandHistory[tab->historyIndex];
                tab->inputCursorCol = static_cast<int>(tab->currentInputLine.length());
            }
        }
        return true;
    } else if (vk == VK_DOWN) {
        if (tab->historyIndex >= 0) {
            if (tab->historyIndex + 1 < static_cast<int>(tab->commandHistory.size())) {
                tab->historyIndex++;
                tab->currentInputLine = tab->commandHistory[tab->historyIndex];
                tab->inputCursorCol = static_cast<int>(tab->currentInputLine.length());
            } else {
                tab->historyIndex = -1;
                tab->currentInputLine.clear();
                tab->inputCursorCol = 0;
            }
        }
        return true;
    }

    return false;
}

} // namespace phide::ui
