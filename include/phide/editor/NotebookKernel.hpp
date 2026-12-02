#pragma once

#include <windows.h>
#include <string>
#include <vector>
#include <mutex>
#include <atomic>
#include <chrono>
#include <fstream>
#include <sstream>
#include <filesystem>

namespace phide::editor {

struct KernelOutputSegment {
    bool isImage = false;
    bool isHtml = false;
    std::string textUtf8;
    std::string base64Png;
    std::string htmlUtf8;
};

/**
 * @struct KernelExecutionResult
 * @brief Output and execution status from a kernel cell run.
 */
struct KernelExecutionResult {
    std::wstring output;
    int exitCode = 0;
    uint64_t elapsedMs = 0;
    bool hasError = false;
    std::vector<std::string> base64Pngs;
    std::vector<KernelOutputSegment> segments;
};

/**
 * @class NotebookKernel
 * @brief Persistent, stateful Python kernel process manager (Jupyter / Colab execution model).
 *
 * Keeps a single Python process running with a persistent global namespace dictionary.
 * When cells run in ANY order, variables, functions, and imports are retained in memory.
 */
class NotebookKernel {
public:
    NotebookKernel() = default;
    ~NotebookKernel() {
        Shutdown();
    }

    NotebookKernel(const NotebookKernel&) = delete;
    NotebookKernel& operator=(const NotebookKernel&) = delete;

    [[nodiscard]] const std::wstring& GetPythonPath() const noexcept { return m_pythonPath; }
    [[nodiscard]] const std::wstring& GetWorkingDir() const noexcept { return m_workingDir; }
    void SetWorkspaceDir(const std::wstring& wsDir) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_workspaceDir = wsDir;
    }

    /**
     * @brief Ensures the persistent Python kernel process is running.
     * @param pythonExe Path to the Python executable.
     * @param workingDir Optional project working directory.
     * @return true if running or successfully launched.
     */
    bool EnsureStarted(const std::wstring& pythonExe, const std::wstring& workingDir = L"") {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto samePath = [](const std::wstring& a, const std::wstring& b) {
            if (a.size() != b.size()) return false;
            for (size_t i = 0; i < a.size(); ++i) {
                wchar_t ca = (a[i] == L'/') ? L'\\' : static_cast<wchar_t>(towlower(a[i]));
                wchar_t cb = (b[i] == L'/') ? L'\\' : static_cast<wchar_t>(towlower(b[i]));
                if (ca != cb) return false;
            }
            return true;
        };
        if (IsProcessAlive()) {
            const bool samePy = samePath(m_pythonPath, pythonExe);
            const bool sameWd = workingDir.empty() || samePath(m_workingDir, workingDir);
            if (samePy && sameWd) {
                return true;
            }
        }

        CleanupProcess();

        m_pythonPath = pythonExe;
        m_workingDir = workingDir;
        std::wstring driverPath = EnsureDriverScriptCreated();
        if (driverPath.empty()) {
            return false;
        }

        SECURITY_ATTRIBUTES sa{};
        sa.nLength = sizeof(SECURITY_ATTRIBUTES);
        sa.bInheritHandle = TRUE;
        sa.lpSecurityDescriptor = NULL;

        HANDLE hStdoutRead = NULL;
        HANDLE hStdoutWrite = NULL;
        if (!CreatePipe(&hStdoutRead, &hStdoutWrite, &sa, 0)) {
            return false;
        }
        SetHandleInformation(hStdoutRead, HANDLE_FLAG_INHERIT, 0);

        HANDLE hStdinRead = NULL;
        HANDLE hStdinWrite = NULL;
        if (!CreatePipe(&hStdinRead, &hStdinWrite, &sa, 0)) {
            CloseHandle(hStdoutRead);
            CloseHandle(hStdoutWrite);
            return false;
        }
        SetHandleInformation(hStdinWrite, HANDLE_FLAG_INHERIT, 0);

        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        si.hStdInput = hStdinRead;
        si.hStdOutput = hStdoutWrite;
        si.hStdError = hStdoutWrite;

        // Build clean Unicode environment: strip conflicting PYTHONHOME/PYTHONPATH/PYTHONNOUSERSITE
        // and configure VIRTUAL_ENV + Scripts PATH when launching a virtualenv interpreter.
        std::wstring envBlock;
        {
            std::filesystem::path pyPathObj(pythonExe);
            std::filesystem::path scriptsDir = pyPathObj.parent_path();
            std::filesystem::path venvRoot = scriptsDir.parent_path();
            std::error_code ecEnv;
            bool isVenv = std::filesystem::exists(scriptsDir / L"pyvenv.cfg", ecEnv) ||
                          std::filesystem::exists(venvRoot / L"pyvenv.cfg", ecEnv);
            std::wstring activeVenvDir = std::filesystem::exists(scriptsDir / L"pyvenv.cfg", ecEnv)
                ? scriptsDir.wstring() : (isVenv ? venvRoot.wstring() : L"");

            LPWCH rawEnv = GetEnvironmentStringsW();
            if (rawEnv) {
                for (const wchar_t* p = rawEnv; *p; p += wcslen(p) + 1) {
                    std::wstring kv(p);
                    size_t eq = kv.find(L'=');
                    if (eq == 0 || eq == std::wstring::npos) {
                        envBlock.append(kv);
                        envBlock.push_back(L'\0');
                        continue;
                    }
                    std::wstring keyUpper = kv.substr(0, eq);
                    for (auto& c : keyUpper) c = static_cast<wchar_t>(towupper(c));
                    if (keyUpper == L"PYTHONHOME" || keyUpper == L"PYTHONPATH" || keyUpper == L"PYTHONNOUSERSITE") {
                        continue;
                    }
                    if (!activeVenvDir.empty() && keyUpper == L"VIRTUAL_ENV") {
                        continue;
                    }
                    if (keyUpper == L"PATH" && !scriptsDir.empty()) {
                        std::wstring val = kv.substr(eq + 1);
                        envBlock.append(L"PATH=" + scriptsDir.wstring() + L";" + val);
                        envBlock.push_back(L'\0');
                        continue;
                    }
                    envBlock.append(kv);
                    envBlock.push_back(L'\0');
                }
                FreeEnvironmentStringsW(rawEnv);
            }
            if (!activeVenvDir.empty()) {
                envBlock.append(L"VIRTUAL_ENV=" + activeVenvDir);
                envBlock.push_back(L'\0');
            }
            if (!m_workspaceDir.empty()) {
                envBlock.append(L"PHIDE_WORKSPACE_DIR=" + m_workspaceDir);
                envBlock.push_back(L'\0');
            }
            if (!envBlock.empty()) {
                envBlock.push_back(L'\0');
            }
        }

        PROCESS_INFORMATION pi{};
        std::wstring cmd = L"\"" + pythonExe + L"\" -u \"" + driverPath + L"\"";
        std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
        cmdBuf.push_back(L'\0');

        BOOL ok = CreateProcessW(
            NULL, cmdBuf.data(), NULL, NULL, TRUE,
            CREATE_NO_WINDOW | (!envBlock.empty() ? CREATE_UNICODE_ENVIRONMENT : 0),
            !envBlock.empty() ? static_cast<LPVOID>(envBlock.data()) : NULL,
            workingDir.empty() ? NULL : workingDir.c_str(),
            &si, &pi
        );

        CloseHandle(hStdoutWrite);
        CloseHandle(hStdinRead);

        if (!ok) {
            CloseHandle(hStdoutRead);
            CloseHandle(hStdinWrite);
            return false;
        }

        CloseHandle(pi.hThread);
        m_hProcess.store(pi.hProcess);
        m_hStdinWrite.store(hStdinWrite);
        m_hStdoutRead.store(hStdoutRead);
        m_isRunning.store(true);
        m_shouldInterrupt.store(false);
        return true;
    }

    /**
     * @brief Executes cell code in the persistent kernel namespace.
     * @param code Wide string containing the Python cell code.
     * @param pythonExe Path to Python executable.
     * @param workingDir Optional project working directory.
     * @return KernelExecutionResult containing clean stdout/stderr and exit code.
     */
    KernelExecutionResult Execute(const std::wstring& code, const std::wstring& pythonExe, const std::wstring& workingDir = L"",
                                  std::function<void(const std::wstring& chunk, bool isPrompt, const std::wstring& promptText)> onOutputChunk = nullptr) {
        KernelExecutionResult res;
        auto startTime = std::chrono::high_resolution_clock::now();

        // Fast-path: whitespace-only or empty code cells complete instantly in 0 ms
        bool isWhitespaceOnly = true;
        for (wchar_t ch : code) {
            if (!iswspace(ch)) {
                isWhitespaceOnly = false;
                break;
            }
        }
        if (isWhitespaceOnly) {
            res.exitCode = 0;
            res.hasError = false;
            res.output = L"";
            res.elapsedMs = 0;
            return res;
        }

        if (pythonExe.empty()) {
            res.exitCode = 1;
            res.hasError = true;
            res.output = L"Python is not detected. Please install Python and select a Python interpreter to run notebook cells.\n";
            return res;
        }

        if (!EnsureStarted(pythonExe, workingDir)) {
            res.exitCode = 1;
            res.hasError = true;
            res.output = L"Error: Failed to launch Python kernel process. Please ensure Python is installed.\n";
            return res;
        }

        m_shouldInterrupt.store(false);
        m_isBusy.store(true);

        std::string u8Code = WideToUtf8(code);
        std::string b64 = Base64Encode(u8Code);
        std::string line = "EXEC_B64 " + b64 + "\n";

        HANDLE hWrite = m_hStdinWrite.load();
        if (!hWrite || hWrite == INVALID_HANDLE_VALUE) {
            m_isBusy.store(false);
            CleanupProcess();
            res.exitCode = 1;
            res.hasError = true;
            res.output = L"Error: Kernel stdin pipe unavailable.\n";
            return res;
        }

        DWORD written = 0;
        if (!WriteFile(hWrite, line.data(), static_cast<DWORD>(line.size()), &written, NULL)) {
            m_isBusy.store(false);
            CleanupProcess();
            res.exitCode = 1;
            res.hasError = true;
            res.output = L"Error: Failed to write cell code to kernel stdin pipe.\n";
            return res;
        }

        // Read stdout pipe until delimiter sentinel: __PHIDE_NB_END__<exitCode>__
        // Keep fullTranscript intact even while streamBuf flushes live chunks so earlier print(...) output is NEVER lost!
        std::string fullTranscript;
        std::string streamBuf;
        char buffer[4096];
        DWORD bytesRead = 0;
        const std::string sentinelPrefix = "__PHIDE_NB_END__";
        const std::string promptPrefix = "__PHIDE_INPUT_PROMPT__";

        HANDLE hRead = m_hStdoutRead.load();
        HANDLE hProc = m_hProcess.load();
        while (!m_shouldInterrupt.load() && hRead && hRead != INVALID_HANDLE_VALUE) {
            DWORD avail = 0;
            if (!PeekNamedPipe(hRead, NULL, 0, NULL, &avail, NULL)) {
                DWORD code = 1;
                if (hProc) GetExitCodeProcess(hProc, &code);
                res.exitCode = (code != 0) ? code : 1;
                res.hasError = true;
                CleanupProcess();
                break;
            }
            if (avail == 0) {
                if (hProc && WaitForSingleObject(hProc, 0) == WAIT_OBJECT_0) {
                    DWORD code = 1;
                    GetExitCodeProcess(hProc, &code);
                    res.exitCode = (code != 0) ? code : 1;
                    res.hasError = true;
                    DWORD rem = 0;
                    if (PeekNamedPipe(hRead, NULL, 0, NULL, &rem, NULL) && rem > 0) {
                        BOOL rOk = ReadFile(hRead, buffer, (std::min)(rem, static_cast<DWORD>(sizeof(buffer) - 1)), &bytesRead, NULL);
                        if (rOk && bytesRead > 0) {
                            buffer[bytesRead] = '\0';
                            fullTranscript.append(buffer, bytesRead);
                            streamBuf.append(buffer, bytesRead);
                        }
                    }
                    CleanupProcess();
                    break;
                }
                Sleep(20);
                continue;
            }

            BOOL readOk = ReadFile(hRead, buffer, (std::min)(avail, static_cast<DWORD>(sizeof(buffer) - 1)), &bytesRead, NULL);
            if (!readOk || bytesRead == 0 || m_shouldInterrupt.load()) {
                if (m_shouldInterrupt.load()) {
                    fullTranscript.clear();
                    streamBuf.clear();
                    res.hasError = false;
                    res.exitCode = 0;
                }
                CleanupProcess();
                break;
            }
            buffer[bytesRead] = '\0';
            fullTranscript.append(buffer, bytesRead);
            streamBuf.append(buffer, bytesRead);

            // Check for interactive input() prompt sentinel
            size_t pPos = streamBuf.find(promptPrefix);
            if (pPos != std::string::npos) {
                size_t pEnd = streamBuf.find("__", pPos + promptPrefix.size());
                if (pEnd != std::string::npos) {
                    std::string pText = streamBuf.substr(pPos + promptPrefix.size(), pEnd - (pPos + promptPrefix.size()));
                    std::string displayChunk = streamBuf.substr(0, pPos);
                    streamBuf.erase(0, pEnd + 2);
                    if (onOutputChunk) {
                        onOutputChunk(Utf8ToWide(displayChunk), true, Utf8ToWide(pText));
                    }
                }
            } else if (onOutputChunk && !streamBuf.empty()) {
                if (streamBuf.find("__PHIDE") == std::string::npos &&
                    streamBuf.find("PHIDE_IMG_PNG:") == std::string::npos &&
                    streamBuf.find("PHIDE_HTML_B64:") == std::string::npos &&
                    streamBuf.find("PHIDE_VARS_JSON:") == std::string::npos) {
                    onOutputChunk(Utf8ToWide(streamBuf), false, L"");
                    streamBuf.clear();
                }
            }

            size_t sPos = fullTranscript.find(sentinelPrefix);
            if (sPos != std::string::npos) {
                size_t sEnd = fullTranscript.find("__", sPos + sentinelPrefix.size());
                if (sEnd != std::string::npos) {
                    std::string codeStr = fullTranscript.substr(sPos + sentinelPrefix.size(), sEnd - (sPos + sentinelPrefix.size()));
                    try {
                        res.exitCode = std::stoi(codeStr);
                    } catch (...) {
                        res.exitCode = 0;
                    }
                    fullTranscript.erase(sPos);
                    break;
                }
            }
        }

        auto endTime = std::chrono::high_resolution_clock::now();
        res.elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(endTime - startTime).count();
        res.hasError = (res.exitCode != 0);

        // Parse ordered text & PHIDE_IMG_PNG:<b64> segments cleanly (bounded <= 4 images per cell, <= ~2.8MB b64 each)
        {
            auto trimSegmentText = [](std::string s) -> std::string {
                while (!s.empty() && (s.front() == '\r' || s.front() == '\n')) s.erase(s.begin());
                while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ')) s.pop_back();
                if (!s.empty()) s += "\n";
                return s;
            };
            std::string allCleanText;
            std::string curTextSeg;
            allCleanText.reserve(fullTranscript.size());
            size_t pos = 0;
            const size_t n = fullTranscript.size();
            static constexpr size_t kMaxB64Len = (2u * 1024u * 1024u * 4u) / 3u + 64u;
            while (pos < n) {
                size_t eol = fullTranscript.find('\n', pos);
                std::string rawLine = (eol == std::string::npos)
                    ? fullTranscript.substr(pos)
                    : fullTranscript.substr(pos, eol - pos);
                pos = (eol == std::string::npos) ? n : (eol + 1);
                if (!rawLine.empty() && rawLine.back() == '\r') rawLine.pop_back();

                if (rawLine.rfind(promptPrefix, 0) == 0) {
                    continue;
                }
                if (rawLine.rfind("PHIDE_IMG_PNG:", 0) == 0) {
                    std::string trimmedText = trimSegmentText(curTextSeg);
                    if (!trimmedText.empty()) {
                        KernelOutputSegment tSeg;
                        tSeg.isImage = false;
                        tSeg.textUtf8 = std::move(trimmedText);
                        res.segments.push_back(std::move(tSeg));
                    }
                    curTextSeg.clear();
                    if (res.base64Pngs.size() < 4u) {
                        std::string b64 = rawLine.substr(14);
                        if (!b64.empty() && b64.size() <= kMaxB64Len) {
                            res.base64Pngs.push_back(b64);
                            KernelOutputSegment iSeg;
                            iSeg.isImage = true;
                            iSeg.base64Png = std::move(b64);
                            res.segments.push_back(std::move(iSeg));
                        }
                    }
                    continue;
                }
                if (rawLine.rfind("PHIDE_HTML_B64:", 0) == 0) {
                    std::string trimmedText = trimSegmentText(curTextSeg);
                    if (!trimmedText.empty()) {
                        KernelOutputSegment tSeg;
                        tSeg.isImage = false;
                        tSeg.textUtf8 = std::move(trimmedText);
                        res.segments.push_back(std::move(tSeg));
                    }
                    curTextSeg.clear();
                    std::string b64 = rawLine.substr(15);
                    if (!b64.empty() && b64.size() <= kMaxB64Len) {
                        std::string html = Base64Decode(b64);
                        if (!html.empty()) {
                            KernelOutputSegment hSeg;
                            hSeg.isHtml = true;
                            hSeg.htmlUtf8 = std::move(html);
                            res.segments.push_back(std::move(hSeg));
                        }
                    }
                    continue;
                }
                curTextSeg += rawLine;
                allCleanText += rawLine;
                if (eol != std::string::npos) {
                    curTextSeg += '\n';
                    allCleanText += '\n';
                }
            }
            std::string tailText = trimSegmentText(curTextSeg);
            if (!tailText.empty()) {
                KernelOutputSegment tSeg;
                tSeg.isImage = false;
                tSeg.textUtf8 = std::move(tailText);
                res.segments.push_back(std::move(tSeg));
            }
            allCleanText = trimSegmentText(allCleanText);
            res.output = Utf8ToWide(allCleanText);
        }

        if (res.hasError && res.output.empty()) {
            res.output = L"Error: Python kernel process exited unexpectedly (exit code " +
                         std::to_wstring(res.exitCode) +
                         L"). Please ensure Python is installed and working properly.\n";
        }

        m_isBusy.store(false);
        return res;
    }

    bool SendStdin(const std::wstring& text) {
        HANDLE hWrite = m_hStdinWrite.load();
        if (!hWrite || hWrite == INVALID_HANDLE_VALUE) return false;
        std::string u8 = WideToUtf8(text) + "\n";
        DWORD written = 0;
        return WriteFile(hWrite, u8.data(), static_cast<DWORD>(u8.size()), &written, NULL) != FALSE;
    }

    /**
     * @brief Immediately interrupts execution without locking or freezing the UI thread.
     */
    void Interrupt() {
        m_shouldInterrupt.store(true);
        HANDLE hRead = m_hStdoutRead.load();
        if (hRead && hRead != INVALID_HANDLE_VALUE) {
            CancelIoEx(hRead, NULL);
        }
        HANDLE hProc = m_hProcess.load();
        if (hProc && hProc != INVALID_HANDLE_VALUE) {
            TerminateProcess(hProc, 1);
        }
        HANDLE hWrite = m_hStdinWrite.load();
        if (hWrite && hWrite != INVALID_HANDLE_VALUE) {
            CloseHandle(hWrite);
            m_hStdinWrite.store(NULL);
        }
        m_isRunning.store(false);
        m_isBusy.store(false);
    }

    /**
     * @brief Restarts the kernel with a clean empty namespace.
     */
    void Restart() {
        Interrupt();
        std::lock_guard<std::mutex> lock(m_mutex);
        CleanupProcess();
    }

    /**
     * @brief Cleanly shuts down the kernel process.
     */
    void Shutdown() {
        HANDLE hWrite = m_hStdinWrite.load();
        HANDLE hProc = m_hProcess.load();
        if (hWrite && IsProcessAlive()) {
            DWORD written = 0;
            WriteFile(hWrite, "QUIT\n", 5, &written, NULL);
            if (hProc) WaitForSingleObject(hProc, 200);
        }
        Interrupt();
        std::lock_guard<std::mutex> lock(m_mutex);
        CleanupProcess();
    }

    [[nodiscard]] bool IsBusy() const noexcept { return m_isBusy.load(); }
    [[nodiscard]] bool IsRunning() const noexcept { return m_isRunning.load(); }

    /**
     * @brief Queries non-dunder variables from the live Python namespace without interrupting cells.
     */
    bool QueryVariablesJson(std::string& outJson) {
        outJson.clear();
        std::unique_lock<std::mutex> lk(m_mutex, std::try_to_lock);
        if (!lk.owns_lock() || m_isBusy.load()) return false;
        HANDLE hWrite = m_hStdinWrite.load();
        HANDLE hRead = m_hStdoutRead.load();
        if (!hWrite || !hRead || !IsProcessAlive()) return false;

        DWORD written = 0;
        const char* cmd = "LIST_VARS\n";
        if (!WriteFile(hWrite, cmd, 10, &written, NULL)) return false;

        std::string raw;
        char buf[4096];
        auto t0 = std::chrono::steady_clock::now();
        while (raw.size() < 262144) {
            DWORD avail = 0;
            if (!PeekNamedPipe(hRead, NULL, 0, NULL, &avail, NULL)) break;
            if (avail > 0) {
                DWORD rd = 0;
                if (ReadFile(hRead, buf, (std::min)(avail, static_cast<DWORD>(sizeof(buf) - 1)), &rd, NULL) && rd > 0) {
                    raw.append(buf, rd);
                    if (raw.find("__PHIDE_NB_END__") != std::string::npos) break;
                } else {
                    break;
                }
            } else {
                if (std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - t0).count() > 800) {
                    break;
                }
                Sleep(10);
            }
        }
        size_t pos = raw.find("PHIDE_VARS_JSON:");
        if (pos == std::string::npos) return false;
        pos += 16;
        size_t eol = raw.find_first_of("\r\n", pos);
        outJson = (eol == std::string::npos) ? raw.substr(pos) : raw.substr(pos, eol - pos);
        return !outJson.empty();
    }

    /**
     * @brief Queries a bounded 2D tabular slice (DataFrame/ndarray/dict/list) for a variable in live kernel namespace.
     */
    bool QueryVariableTableJson(const std::wstring& varName, std::string& outJson) {
        outJson.clear();
        if (varName.empty()) return false;
        std::unique_lock<std::mutex> lk(m_mutex, std::try_to_lock);
        if (!lk.owns_lock() || m_isBusy.load()) return false;
        HANDLE hWrite = m_hStdinWrite.load();
        HANDLE hRead = m_hStdoutRead.load();
        if (!hWrite || !hRead || !IsProcessAlive()) return false;

        std::string safeName;
        for (char c : WideToUtf8(varName)) {
            if (c != '\r' && c != '\n') safeName.push_back(c);
        }
        std::string cmd = "INSPECT_VAR " + safeName + "\n";
        DWORD written = 0;
        if (!WriteFile(hWrite, cmd.data(), static_cast<DWORD>(cmd.size()), &written, NULL)) return false;

        std::string raw;
        char buf[4096];
        auto t0 = std::chrono::steady_clock::now();
        while (raw.size() < 1048576) {
            DWORD avail = 0;
            if (!PeekNamedPipe(hRead, NULL, 0, NULL, &avail, NULL)) break;
            if (avail > 0) {
                DWORD rd = 0;
                if (ReadFile(hRead, buf, (std::min)(avail, static_cast<DWORD>(sizeof(buf) - 1)), &rd, NULL) && rd > 0) {
                    raw.append(buf, rd);
                    if (raw.find("__PHIDE_NB_END__") != std::string::npos) break;
                } else {
                    break;
                }
            } else {
                if (std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - t0).count() > 1500) {
                    break;
                }
                Sleep(10);
            }
        }
        size_t pos = raw.find("PHIDE_VAR_TABLE_JSON:");
        if (pos == std::string::npos) return false;
        pos += 21;
        size_t eol = raw.find_first_of("\r\n", pos);
        outJson = (eol == std::string::npos) ? raw.substr(pos) : raw.substr(pos, eol - pos);
        return !outJson.empty();
    }

private:
    std::atomic<HANDLE> m_hProcess{ NULL };
    std::atomic<HANDLE> m_hStdinWrite{ NULL };
    std::atomic<HANDLE> m_hStdoutRead{ NULL };
    std::mutex m_mutex;
    std::atomic<bool> m_isRunning{ false };
    std::atomic<bool> m_isBusy{ false };
    std::atomic<bool> m_shouldInterrupt{ false };
    std::wstring m_pythonPath;
    std::wstring m_workingDir;
    std::wstring m_workspaceDir;

    bool IsProcessAlive() const {
        HANDLE hProc = m_hProcess.load();
        if (!hProc || hProc == INVALID_HANDLE_VALUE) return false;
        DWORD code = 0;
        if (GetExitCodeProcess(hProc, &code)) {
            return (code == STILL_ACTIVE);
        }
        return false;
    }

    void CleanupProcess() {
        HANDLE hProc = m_hProcess.exchange(NULL);
        if (hProc && hProc != INVALID_HANDLE_VALUE) {
            DWORD code = 0;
            if (GetExitCodeProcess(hProc, &code) && code == STILL_ACTIVE) {
                TerminateProcess(hProc, 0);
            }
            CloseHandle(hProc);
        }
        HANDLE hWrite = m_hStdinWrite.exchange(NULL);
        if (hWrite && hWrite != INVALID_HANDLE_VALUE) {
            CloseHandle(hWrite);
        }
        HANDLE hRead = m_hStdoutRead.exchange(NULL);
        if (hRead && hRead != INVALID_HANDLE_VALUE) {
            CloseHandle(hRead);
        }
        m_isRunning.store(false);
        m_isBusy.store(false);
    }

    std::wstring EnsureDriverScriptCreated() {
        wchar_t tempDir[MAX_PATH]{};
        GetTempPathW(MAX_PATH, tempDir);
        std::wstring scriptPath = std::wstring(tempDir) + L"phide_nb_kernel_driver.py";

        // Always write or verify driver script
        std::ofstream ofs(scriptPath, std::ios::out | std::ios::trunc | std::ios::binary);
        if (!ofs.is_open()) return L"";

        const char* driverCode =
            "import sys, os, site, base64, traceback, ast, io, json, importlib, subprocess, types\n\n"
            "# 1. Ensure current working directory, workspace directory, and local virtual environments are configured\n"
            "cwd = os.getcwd()\n"
            "ws_dir = os.environ.get('PHIDE_WORKSPACE_DIR', '').strip()\n"
            "for _p in (cwd, ws_dir):\n"
            "    if _p and os.path.isdir(_p) and _p not in sys.path:\n"
            "        sys.path.insert(0, _p)\n\n"
            "# 1b. Allow reading relative files from either notebook cwd or Explorer workspace directory\n"
            "import builtins\n"
            "_orig_open = builtins.open\n"
            "def _phide_open(file, mode='r', *args, **kwargs):\n"
            "    if isinstance(file, (str, os.PathLike)):\n"
            "        fspath = os.fspath(file)\n"
            "        m = str(mode or 'r')\n"
            "        is_write = any(c in m for c in ('w', 'a', 'x', '+'))\n"
            "        if not is_write and isinstance(fspath, str) and not os.path.isabs(fspath) and not os.path.exists(fspath):\n"
            "            if ws_dir:\n"
            "                alt = os.path.join(ws_dir, fspath)\n"
            "                if os.path.exists(alt):\n"
            "                    file = alt\n"
            "    return _orig_open(file, mode, *args, **kwargs)\n"
            "builtins.open = _phide_open\n\n"
            "# 2. Ensure active interpreter site-packages (and cwd venv when using base Python) are registered\n"
            "for sub in ('Lib/site-packages', 'lib/site-packages'):\n"
            "    sp_self = os.path.normpath(os.path.join(sys.prefix, sub))\n"
            "    if os.path.isdir(sp_self) and sp_self not in sys.path:\n"
            "        site.addsitedir(sp_self)\n"
            "if sys.prefix == sys.base_prefix:\n"
            "    for vname in ('.venv', 'venv', 'env', '.env'):\n"
            "        candidate = os.path.join(cwd, vname)\n"
            "        if os.path.isdir(candidate):\n"
            "            for sub in ('Lib/site-packages', 'lib/site-packages'):\n"
            "                sp = os.path.normpath(os.path.join(candidate, sub))\n"
            "                if os.path.isdir(sp):\n"
            "                    site.addsitedir(sp)\n\n"
            "# 3. Ensure user global site-packages is available\n"
            "try:\n"
            "    usp = site.getusersitepackages()\n"
            "    if os.path.isdir(usp) and usp not in sys.path:\n"
            "        site.addsitedir(usp)\n"
            "except Exception:\n"
            "    pass\n\n"
            "# 4. Non-interactive Matplotlib Agg backend & bounded PNG emitter\n"
            "try:\n"
            "    os.environ.setdefault('MPLBACKEND', 'Agg')\n"
            "    import matplotlib\n"
            "    matplotlib.use('Agg')\n"
            "except Exception:\n"
            "    pass\n\n"
            "def _phide_flush_figs():\n"
            "    try:\n"
            "        plt = sys.modules.get('matplotlib.pyplot')\n"
            "        if plt is None:\n"
            "            return\n"
            "        fnums = list(plt.get_fignums())[:4]\n"
            "        for fn in fnums:\n"
            "            fig = plt.figure(fn)\n"
            "            buf = io.BytesIO()\n"
            "            fig.savefig(buf, format='png', bbox_inches='tight', pad_inches=0.18, dpi=144, facecolor='white')\n"
            "            data = buf.getvalue()\n"
            "            buf.close()\n"
            "            if len(data) > 1900 * 1024:\n"
            "                buf = io.BytesIO()\n"
            "                fig.savefig(buf, format='png', bbox_inches='tight', pad_inches=0.15, dpi=100, facecolor='white')\n"
            "                data = buf.getvalue()\n"
            "                buf.close()\n"
            "            if 0 < len(data) <= 2 * 1024 * 1024:\n"
            "                b64 = base64.b64encode(data).decode('ascii')\n"
            "                sys.stdout.write('\\nPHIDE_IMG_PNG:' + b64 + '\\n')\n"
            "        plt.close('all')\n"
            "    except Exception:\n"
            "        pass\n\n"
            "def _phide_ensure_plt_hook():\n"
            "    plt = sys.modules.get('matplotlib.pyplot')\n"
            "    if plt is not None and not getattr(plt, '_phide_hooked', False):\n"
            "        def _phide_show(*args, **kwargs):\n"
            "            _phide_flush_figs()\n"
            "        plt.show = _phide_show\n"
            "        plt._phide_hooked = True\n\n"
            "# 5. Interactive input() redirection (Colab/Jupyter standard)\n"
            "def _phide_input(prompt=''):\n"
            "    p_str = str(prompt) if prompt is not None else ''\n"
            "    sys.stdout.write(p_str)\n"
            "    sys.stdout.flush()\n"
            "    sys.stdout.write(f'\\n__PHIDE_INPUT_PROMPT__{p_str}__\\n')\n"
            "    sys.stdout.flush()\n"
            "    inp = sys.stdin.readline()\n"
            "    if not inp:\n"
            "        return ''\n"
            "    return inp.rstrip('\\r\\n')\n"
            "builtins.input = _phide_input\n\n"
            "# 6. Rich HTML / Display / IPython / Colab compatibility\n"
            "def _phide_emit_html(html_str):\n"
            "    if html_str is None:\n"
            "        return\n"
            "    s = str(html_str)\n"
            "    if not s.strip():\n"
            "        return\n"
            "    b64 = base64.b64encode(s.encode('utf-8', errors='replace')).decode('ascii')\n"
            "    sys.stdout.write('\\nPHIDE_HTML_B64:' + b64 + '\\n')\n"
            "    sys.stdout.flush()\n\n"
            "def _phide_emit_png_bytes(data):\n"
            "    if data and len(data) <= 2 * 1024 * 1024:\n"
            "        b64 = base64.b64encode(data).decode('ascii')\n"
            "        sys.stdout.write('\\nPHIDE_IMG_PNG:' + b64 + '\\n')\n"
            "        sys.stdout.flush()\n\n"
            "def _phide_display_one(obj):\n"
            "    if obj is None:\n"
            "        return\n"
            "    if hasattr(obj, '_repr_png_'):\n"
            "        try:\n"
            "            png = obj._repr_png_()\n"
            "            if isinstance(png, (bytes, bytearray)):\n"
            "                _phide_emit_png_bytes(bytes(png))\n"
            "                return\n"
            "        except Exception:\n"
            "            pass\n"
            "    if hasattr(obj, '_repr_svg_'):\n"
            "        try:\n"
            "            svg = obj._repr_svg_()\n"
            "            if svg:\n"
            "                _phide_emit_html(str(svg))\n"
            "                return\n"
            "        except Exception:\n"
            "            pass\n"
            "    if hasattr(obj, '_repr_html_'):\n"
            "        try:\n"
            "            html = obj._repr_html_()\n"
            "            if html is not None:\n"
            "                _phide_emit_html(str(html))\n"
            "                return\n"
            "        except Exception:\n"
            "            pass\n"
            "    sys.stdout.write(repr(obj) + '\\n')\n\n"
            "def _phide_display(*objs, **kwargs):\n"
            "    for o in objs:\n"
            "        _phide_display_one(o)\n\n"
            "try:\n"
            "    import IPython.display as _ipd\n"
            "    _ipd.display = _phide_display\n"
            "except Exception:\n"
            "    _ipy = types.ModuleType('IPython')\n"
            "    _ipd = types.ModuleType('IPython.display')\n"
            "    class _BaseDisp:\n"
            "        def __init__(self, data=None, url=None, filename=None, **kw):\n"
            "            self.data = data\n"
            "            if filename and os.path.exists(filename):\n"
            "                with open(filename, 'rb') as _f:\n"
            "                    self.data = _f.read()\n"
            "    class HTML(_BaseDisp):\n"
            "        def _repr_html_(self):\n"
            "            return str(self.data or '')\n"
            "    class Markdown(_BaseDisp):\n"
            "        def _repr_html_(self):\n"
            "            return '<div style=\"white-space:pre-wrap\">' + str(self.data or '') + '</div>'\n"
            "    class SVG(_BaseDisp):\n"
            "        def _repr_svg_(self):\n"
            "            return self.data.decode('utf-8', errors='replace') if isinstance(self.data, bytes) else str(self.data or '')\n"
            "    class Javascript(_BaseDisp):\n"
            "        def _repr_html_(self):\n"
            "            return '<script>' + str(self.data or '') + '</script>'\n"
            "    class Image(_BaseDisp):\n"
            "        def _repr_png_(self):\n"
            "            return self.data if isinstance(self.data, (bytes, bytearray)) else None\n"
            "    def clear_output(wait=False):\n"
            "        pass\n"
            "    _ipd.HTML = HTML\n"
            "    _ipd.Markdown = Markdown\n"
            "    _ipd.SVG = SVG\n"
            "    _ipd.Javascript = Javascript\n"
            "    _ipd.Image = Image\n"
            "    _ipd.display = _phide_display\n"
            "    _ipd.clear_output = clear_output\n"
            "    _ipy.display = _ipd\n"
            "    sys.modules['IPython'] = _ipy\n"
            "    sys.modules['IPython.display'] = _ipd\n\n"
            "if 'google' not in sys.modules:\n"
            "    try:\n"
            "        import google.colab\n"
            "    except Exception:\n"
            "        _g = types.ModuleType('google')\n"
            "        _gc = types.ModuleType('google.colab')\n"
            "        _gco = types.ModuleType('google.colab.output')\n"
            "        _gcdt = types.ModuleType('google.colab.data_table')\n"
            "        _gcf = types.ModuleType('google.colab.files')\n"
            "        _gco.register_callback = lambda name, fn: None\n"
            "        _gco.eval_js = lambda script: None\n"
            "        _gcdt.enable_dataframe_formatter = lambda: None\n"
            "        _gcdt.disable_dataframe_formatter = lambda: None\n"
            "        _gcf.download = lambda path: None\n"
            "        _gc.output = _gco\n"
            "        _gc.data_table = _gcdt\n"
            "        _gc.files = _gcf\n"
            "        _g.colab = _gc\n"
            "        sys.modules['google'] = _g\n"
            "        sys.modules['google.colab'] = _gc\n"
            "        sys.modules['google.colab.output'] = _gco\n"
            "        sys.modules['google.colab.data_table'] = _gcdt\n"
            "        sys.modules['google.colab.files'] = _gcf\n\n"
            "_ns = {'__name__': '__main__', 'display': _phide_display}\n\n"
            "while True:\n"
            "    try:\n"
            "        line = sys.stdin.readline()\n"
            "        if not line:\n"
            "            break\n"
            "        line = line.strip()\n"
            "        if line in ('EXIT', 'QUIT'):\n"
            "            break\n"
            "        if line == 'LIST_VARS':\n"
            "            items = []\n"
            "            for k, v in list(_ns.items()):\n"
            "                if k.startswith('_'):\n"
            "                    continue\n"
            "                if type(v).__name__ == 'module':\n"
            "                    continue\n"
            "                try:\n"
            "                    tname = type(v).__name__\n"
            "                    shape = getattr(v, 'shape', None)\n"
            "                    dtype = getattr(v, 'dtype', None)\n"
            "                    if shape is not None:\n"
            "                        dt_str = f' {dtype}' if dtype is not None else ''\n"
            "                        tname = f'{tname}{shape}{dt_str}'\n"
            "                    r = repr(v).replace('\\n', ' ')\n"
            "                    if len(r) > 120:\n"
            "                        r = r[:117] + '...'\n"
            "                    items.append({'name': str(k), 'type': tname, 'value': r})\n"
            "                except Exception:\n"
            "                    pass\n"
            "                if len(items) >= 64:\n"
            "                    break\n"
            "            sys.stdout.write('PHIDE_VARS_JSON:' + json.dumps(items) + '\\n')\n"
            "            sys.stdout.flush()\n"
            "            print('__PHIDE_NB_END__0__', flush=True)\n"
            "            continue\n"
            "        if line.startswith('INSPECT_VAR '):\n"
            "            vname = line[12:].strip()\n"
            "            def _clip(s, n=64):\n"
            "                t = str(s).replace('\\n', ' ').replace('\\r', '')\n"
            "                return t if len(t) <= n else (t[:n-3] + '...')\n"
            "            payload = {'name': vname, 'type': 'missing', 'shape': '', 'columns': [], 'rows': [], 'truncated': False}\n"
            "            if vname in _ns:\n"
            "                v = _ns[vname]\n"
            "                tname = type(v).__name__\n"
            "                payload['type'] = tname\n"
            "                cols = []\n"
            "                rows = []\n"
            "                trunc = False\n"
            "                try:\n"
            "                    if hasattr(v, 'columns') and hasattr(v, 'iloc'):\n"
            "                        nr, nc = v.shape[0], v.shape[1]\n"
            "                        payload['shape'] = f'{nr} x {nc}'\n"
            "                        mr, mc = min(nr, 80), min(nc, 16)\n"
            "                        trunc = (nr > mr or nc > mc)\n"
            "                        cols = ['index'] + [_clip(c, 28) for c in list(v.columns)[:mc]]\n"
            "                        sub = v.iloc[:mr, :mc]\n"
            "                        for idx_v, row_v in zip(list(sub.index), sub.itertuples(index=False, name=None)):\n"
            "                            rows.append([_clip(idx_v, 24)] + [_clip(x, 48) for x in row_v])\n"
            "                    elif hasattr(v, 'index') and hasattr(v, 'values') and hasattr(v, 'shape') and len(getattr(v, 'shape', ())) == 1:\n"
            "                        nr = v.shape[0]\n"
            "                        payload['shape'] = f'{nr}'\n"
            "                        mr = min(nr, 80)\n"
            "                        trunc = (nr > mr)\n"
            "                        cols = ['index', vname]\n"
            "                        sub = v.iloc[:mr] if hasattr(v, 'iloc') else v[:mr]\n"
            "                        for idx_v, val_v in zip(list(sub.index), list(sub.values)):\n"
            "                            rows.append([_clip(idx_v, 24), _clip(val_v, 56)])\n"
            "                    elif hasattr(v, 'shape') and hasattr(v, 'tolist'):\n"
            "                        shp = v.shape\n"
            "                        dt = str(getattr(v, 'dtype', ''))\n"
            "                        payload['shape'] = f'{shp} {dt}'.strip()\n"
            "                        if len(shp) == 0:\n"
            "                            cols = ['value']\n"
            "                            rows = [[_clip(v.tolist(), 64)]]\n"
            "                        elif len(shp) == 1:\n"
            "                            nr = shp[0]\n"
            "                            mr = min(nr, 80)\n"
            "                            trunc = (nr > mr)\n"
            "                            cols = ['[i]', 'value']\n"
            "                            for ri, val_v in enumerate(v[:mr].tolist()):\n"
            "                                rows.append([str(ri), _clip(val_v, 56)])\n"
            "                        else:\n"
            "                            sl = v\n"
            "                            if len(shp) > 2:\n"
            "                                sl = v[(0,) * (len(shp) - 2)]\n"
            "                                payload['shape'] = payload['shape'] + ' (slice [0,..,:,:])'\n"
            "                            nr, nc = sl.shape[0], sl.shape[1]\n"
            "                            mr, mc = min(nr, 80), min(nc, 16)\n"
            "                            trunc = (nr > mr or nc > mc)\n"
            "                            cols = ['row'] + [f'[{j}]' for j in range(mc)]\n"
            "                            for ri, row_v in enumerate(sl[:mr, :mc].tolist()):\n"
            "                                rows.append([f'[{ri}]'] + [_clip(x, 40) for x in row_v])\n"
            "                    elif isinstance(v, dict):\n"
            "                        payload['shape'] = f'{len(v)} keys'\n"
            "                        trunc = len(v) > 100\n"
            "                        cols = ['key', 'type', 'value']\n"
            "                        for ki, (dk, dv) in enumerate(v.items()):\n"
            "                            if ki >= 100:\n"
            "                                break\n"
            "                            rows.append([_clip(dk, 32), type(dv).__name__, _clip(dv, 56)])\n"
            "                    elif isinstance(v, (list, tuple, set)):\n"
            "                        seq = list(v)\n"
            "                        payload['shape'] = f'{len(seq)} items'\n"
            "                        if seq and isinstance(seq[0], (list, tuple)):\n"
            "                            mr = min(len(seq), 80)\n"
            "                            mc = min(max((len(r) for r in seq[:mr]), default=1), 16)\n"
            "                            trunc = (len(seq) > mr or mc >= 16)\n"
            "                            cols = ['row'] + [f'[{j}]' for j in range(mc)]\n"
            "                            for ri, r_it in enumerate(seq[:mr]):\n"
            "                                rl = list(r_it)\n"
            "                                rows.append([str(ri)] + [(_clip(rl[j], 40) if j < len(rl) else '') for j in range(mc)])\n"
            "                        elif seq and isinstance(seq[0], dict):\n"
            "                            keys = list(seq[0].keys())[:16]\n"
            "                            mr = min(len(seq), 80)\n"
            "                            trunc = (len(seq) > mr or len(seq[0]) > 16)\n"
            "                            cols = ['row'] + [_clip(k_i, 28) for k_i in keys]\n"
            "                            for ri, d_it in enumerate(seq[:mr]):\n"
            "                                if isinstance(d_it, dict):\n"
            "                                    rows.append([str(ri)] + [_clip(d_it.get(k_i, ''), 40) for k_i in keys])\n"
            "                        else:\n"
            "                            trunc = len(seq) > 100\n"
            "                            cols = ['index', 'type', 'value']\n"
            "                            for ri, it_v in enumerate(seq[:100]):\n"
            "                                rows.append([str(ri), type(it_v).__name__, _clip(it_v, 56)])\n"
            "                    else:\n"
            "                        cols = ['property', 'value']\n"
            "                        rows = [['type', tname], ['value', _clip(v, 120)]]\n"
            "                except Exception as _ex:\n"
            "                    cols = ['error']\n"
            "                    rows = [[_clip(_ex, 120)]]\n"
            "                payload['columns'] = cols\n"
            "                payload['rows'] = rows\n"
            "                payload['truncated'] = trunc\n"
            "            sys.stdout.write('PHIDE_VAR_TABLE_JSON:' + json.dumps(payload) + '\\n')\n"
            "            sys.stdout.flush()\n"
            "            print('__PHIDE_NB_END__0__', flush=True)\n"
            "            continue\n"
            "        if not line.startswith('EXEC_B64'):\n"
            "            continue\n"
            "        b64_str = line[8:].strip()\n"
            "        code_str = ''\n"
            "        if b64_str:\n"
            "            try:\n"
            "                code_str = base64.b64decode(b64_str.encode('ascii')).decode('utf-8', errors='replace')\n"
            "            except Exception:\n"
            "                code_str = ''\n\n"
            "        exit_code = 0\n"
            "        try:\n"
            "            importlib.invalidate_caches()\n"
            "            _phide_ensure_plt_hook()\n"
            "            if code_str.strip():\n"
            "                # Handle Colab/Jupyter cell magics (%%html, %%markdown, %%javascript)\n"
            "                _lines = code_str.splitlines()\n"
            "                _first_non_empty = -1\n"
            "                for _idx, _ln in enumerate(_lines):\n"
            "                    _st = _ln.strip()\n"
            "                    if _st and not _st.startswith('#'):\n"
            "                        _first_non_empty = _idx\n"
            "                        break\n"
            "                _handled_magic = False\n"
            "                if _first_non_empty >= 0:\n"
            "                    _magic = _lines[_first_non_empty].strip().lower()\n"
            "                    _body = '\\n'.join(_lines[_first_non_empty + 1:])\n"
            "                    if _magic.startswith('%%html'):\n"
            "                        _phide_emit_html(_body)\n"
            "                        _handled_magic = True\n"
            "                    elif _magic.startswith('%%javascript') or _magic.startswith('%%js'):\n"
            "                        _phide_emit_html('<script>' + _body + '</script>')\n"
            "                        _handled_magic = True\n"
            "                    elif _magic.startswith('%%markdown') or _magic.startswith('%%md'):\n"
            "                        _phide_emit_html('<div style=\"white-space:pre-wrap\">' + _body + '</div>')\n"
            "                        _handled_magic = True\n"
            "                if not _handled_magic:\n"
            "                    # Preprocess line magics (%load_ext, %matplotlib, etc.) and !shell lines\n"
            "                    _clean_lines = []\n"
            "                    for _ln in _lines:\n"
            "                        _st = _ln.lstrip()\n"
            "                        if _st.startswith('%%'):\n"
            "                            _clean_lines.append('')\n"
            "                        elif _st.startswith('%'):\n"
            "                            _clean_lines.append('pass  # ' + _st)\n"
            "                        elif _st.startswith('!'):\n"
            "                            _cmd_s = _st[1:].strip()\n"
            "                            _indent = _ln[:len(_ln) - len(_st)]\n"
            "                            _clean_lines.append(_indent + f'print(subprocess.run({_cmd_s!r}, shell=True, text=True, capture_output=True).stdout, end=\"\")')\n"
            "                        else:\n"
            "                            _clean_lines.append(_ln)\n"
            "                    _py_src = '\\n'.join(_clean_lines)\n"
            "                    tree = ast.parse(_py_src, '<cell>', 'exec')\n"
            "                    _phide_ensure_plt_hook()\n"
            "                    if tree.body and isinstance(tree.body[-1], ast.Expr):\n"
            "                        last_expr = tree.body.pop()\n"
            "                        if tree.body:\n"
            "                            exec(compile(ast.Module(body=tree.body, type_ignores=[]), '<cell>', 'exec'), _ns)\n"
            "                        _phide_ensure_plt_hook()\n"
            "                        val = eval(compile(ast.Expression(body=last_expr.value), '<cell>', 'eval'), _ns)\n"
            "                        if val is not None:\n"
            "                            _phide_display_one(val)\n"
            "                    else:\n"
            "                        exec(compile(tree, '<cell>', 'exec'), _ns)\n"
            "        except Exception:\n"
            "            etype, evalue, tb = sys.exc_info()\n"
            "            cur = tb\n"
            "            while cur is not None and cur.tb_frame.f_code.co_filename != '<cell>':\n"
            "                cur = cur.tb_next\n"
            "            if cur is not None:\n"
            "                traceback.print_exception(etype, evalue, cur)\n"
            "            else:\n"
            "                traceback.print_exc()\n"
            "            exit_code = 1\n"
            "        except SystemExit as se:\n"
            "            exit_code = se.code if isinstance(se.code, int) else 1\n"
            "        finally:\n"
            "            _phide_flush_figs()\n\n"
            "        sys.stdout.flush()\n"
            "        sys.stderr.flush()\n"
            "        print(f'\\n__PHIDE_NB_END__{exit_code}__', flush=True)\n"
            "    except Exception:\n"
            "        sys.stdout.flush()\n"
            "        sys.stderr.flush()\n"
            "        print('\\n__PHIDE_NB_END__1__', flush=True)\n";

        ofs.write(driverCode, strlen(driverCode));
        ofs.close();
        return scriptPath;
    }

    static std::string Base64Encode(const std::string& in) {
        static const char b64Chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::string out;
        int val = 0, valb = -6;
        for (unsigned char c : in) {
            val = (val << 8) + c;
            valb += 8;
            while (valb >= 0) {
                out.push_back(b64Chars[(val >> valb) & 0x3F]);
                valb -= 6;
            }
        }
        if (valb > -6) out.push_back(b64Chars[((val << 8) >> (valb + 8)) & 0x3F]);
        while (out.size() % 4) out.push_back('=');
        return out;
    }

    static std::string Base64Decode(const std::string& in) {
        static const int kDec[256] = {
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63,52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-1,-1,-1,
            -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,
            -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1,
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
            -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1
        };
        std::string out;
        out.reserve((in.size() * 3u) / 4u + 4u);
        uint32_t val = 0;
        int valb = -8;
        for (unsigned char c : in) {
            if (c == '=') break;
            if (c == '\r' || c == '\n' || c == ' ' || c == '\t') continue;
            int d = kDec[c];
            if (d == -1) break;
            val = (val << 6) + static_cast<uint32_t>(d);
            valb += 6;
            if (valb >= 0) {
                out.push_back(static_cast<char>((val >> valb) & 0xFFu));
                valb -= 8;
            }
        }
        return out;
    }

    std::string WideToUtf8(const std::wstring& w) const {
        if (w.empty()) return "";
        int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
        if (len <= 0) return "";
        std::string s(len, '\0');
        WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), len, nullptr, nullptr);
        if (!s.empty() && s.back() == '\0') s.pop_back();
        return s;
    }

    std::wstring Utf8ToWide(const std::string& u) const {
        if (u.empty()) return L"";
        int len = MultiByteToWideChar(CP_UTF8, 0, u.c_str(), -1, nullptr, 0);
        if (len <= 0) return L"";
        std::wstring w(len, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, u.c_str(), -1, w.data(), len);
        if (!w.empty() && w.back() == L'\0') w.pop_back();
        return w;
    }
};

} // namespace phide::editor
