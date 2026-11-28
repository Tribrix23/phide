/**
 * @file IdePolishEngines.cpp
 * @brief Deterministic C++20 engines for Phide's non-AI IDE Polish & Craftsmanship features (#1-#12).
 */

#include "phide/editor/IdePolishEngines.hpp"
#include "phide/app/LocalTimeline.hpp"
#include "phide/editor/SmartImportHelper.hpp"

#include <iphlpapi.h>
#include <tlhelp32.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <ctime>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <numeric>
#include <regex>
#include <sstream>

namespace phide::editor {

namespace {

namespace fs = std::filesystem;

std::wstring ToLowerW(std::wstring s) {
    for (wchar_t& c : s) c = static_cast<wchar_t>(::towlower(c));
    return s;
}

std::wstring NormalizePathKey(std::wstring p) {
    for (wchar_t& c : p) {
        if (c == L'/') c = L'\\';
        c = static_cast<wchar_t>(::towlower(c));
    }
    return p;
}

std::wstring TrimW(const std::wstring& s) {
    size_t a = 0;
    while (a < s.size() && iswspace(s[a])) ++a;
    size_t b = s.size();
    while (b > a && iswspace(s[b - 1])) --b;
    return s.substr(a, b - a);
}

std::string WideToUtf8(const std::wstring& w) {
    return SmartImportHelper::ToUtf8(w);
}

std::wstring Utf8ToWide(const std::string& s) {
    return SmartImportHelper::ToWide(s);
}

bool ReadUtf8FileToWide(const fs::path& p, std::wstring& outText, uintmax_t maxBytes = 512 * 1024) {
    std::error_code ec;
    uintmax_t sz = fs::file_size(p, ec);
    if (ec || sz > maxBytes) return false;
    std::ifstream in(p, std::ios::binary);
    if (!in.is_open()) return false;
    std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (app::LocalTimeline::IsBinaryBytes(bytes)) return false;
    if (bytes.size() >= 3 &&
        static_cast<unsigned char>(bytes[0]) == 0xEF &&
        static_cast<unsigned char>(bytes[1]) == 0xBB &&
        static_cast<unsigned char>(bytes[2]) == 0xBF) {
        bytes.erase(0, 3);
    }
    outText = Utf8ToWide(bytes);
    return true;
}

bool WriteWideFileUtf8Atomic(const fs::path& p, const std::wstring& text) {
    std::error_code ec;
    if (p.has_parent_path()) {
        fs::create_directories(p.parent_path(), ec);
    }
    std::string utf8 = WideToUtf8(text);
    fs::path tmp = p;
    tmp += L".phide_tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) return false;
        if (!utf8.empty()) {
            out.write(utf8.data(), static_cast<std::streamsize>(utf8.size()));
        }
        out.flush();
        if (!out.good()) return false;
    }
    if (!MoveFileExW(tmp.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        fs::remove(tmp, ec);
        return false;
    }
    return true;
}

bool ShouldSkipWorkspaceDir(const std::wstring& dirLower) {
    static const wchar_t* const kSkip[] = {
        L".git", L".hg", L".svn", L"node_modules", L"vendor", L"third_party", L".phide",
        L".vs", L".vscode", L".idea", L"build", L"dist", L"out", L"target", L"obj",
        L"x64", L"x86", L"__pycache__", L"coverage", L".next", L".nuxt", L".cache",
        L".venv", L"venv", L"env", L"site-packages", L".tox",
        L".pytest_cache", L".mypy_cache", L".ruff_cache", L".turbo", L".svelte-kit"
    };
    for (const wchar_t* s : kSkip) {
        if (dirLower == s) return true;
    }
    return false;
}

std::wstring FormatByteSize(uint64_t bytes) {
    wchar_t buf[64]{};
    if (bytes < 1024ULL) {
        swprintf_s(buf, L"%llu B", static_cast<unsigned long long>(bytes));
    } else if (bytes < 1024ULL * 1024ULL) {
        swprintf_s(buf, L"%.1f KB", static_cast<double>(bytes) / 1024.0);
    } else {
        swprintf_s(buf, L"%.2f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    }
    return buf;
}

} // namespace

// =============================================================================
// #2 Live Linked Editing for Paired HTML / JSX / TSX / XML / PHP Tags
// =============================================================================

bool LinkedTagEngine::SupportsLinkedEditingExt(const std::wstring& extLower) noexcept {
    return extLower == L".html" || extLower == L".htm" ||
           extLower == L".jsx"  || extLower == L".tsx" ||
           extLower == L".xml"  || extLower == L".svg" ||
           extLower == L".vue"  || extLower == L".svelte" ||
           extLower == L".astro"|| extLower == L".php" || extLower == L".phtml";
}

bool LinkedTagEngine::IsValidTagNameChar(wchar_t ch) noexcept {
    return iswalnum(ch) || ch == L'-' || ch == L'_' || ch == L':' || ch == L'.' || ch == L'$';
}

bool LinkedTagEngine::IsValidTagNameString(const std::wstring& s) noexcept {
    if (s.empty()) return false;
    if (!(iswalpha(s[0]) || s[0] == L'_' || s[0] == L'$')) return false;
    for (wchar_t ch : s) {
        if (!IsValidTagNameChar(ch)) return false;
    }
    return true;
}

LinkedTagPair LinkedTagEngine::FindLinkedPairedTag(
    const Buffer& buffer,
    const std::wstring& extLower,
    size_t cursorLine,
    size_t cursorCol,
    size_t maxScanLines) {
    LinkedTagPair res;
    if (!SupportsLinkedEditingExt(extLower)) return res;
    if (cursorLine >= buffer.GetLineCount()) return res;

    const std::wstring& curLine = buffer.GetLine(cursorLine);
    if (cursorCol > curLine.size()) return res;

    // Locate `<` preceding `cursorCol` on `cursorLine` with only valid tag-name characters in between
    size_t scanBack = cursorCol;
    while (scanBack > 0 && IsValidTagNameChar(curLine[scanBack - 1])) {
        --scanBack;
    }
    if (scanBack == 0 || curLine[scanBack - 1] != L'<') {
        return res;
    }
    // Reject `</closing` or `<!doctype` or `<?php`
    const size_t openNameStart = scanBack;
    size_t openNameEnd = cursorCol;
    while (openNameEnd < curLine.size() && IsValidTagNameChar(curLine[openNameEnd])) {
        ++openNameEnd;
    }
    std::wstring tagName = curLine.substr(openNameStart, openNameEnd - openNameStart);
    // Allow empty tagName ONLY right when backspacing the final char if caller passes previous tag, otherwise require >=1 char
    if (!IsValidTagNameString(tagName)) return res;

    const bool isXmlStrict = (extLower == L".xml" || extLower == L".svg" || extLower == L".jsx" || extLower == L".tsx");
    if (!isXmlStrict) {
        static const std::unordered_set<std::wstring> kVoidHtmlTags = {
            L"area", L"base", L"br", L"col", L"embed", L"hr", L"img", L"input",
            L"link", L"meta", L"param", L"source", L"track", L"wbr"
        };
        if (kVoidHtmlTags.count(ToLowerW(tagName)) > 0) return res;
    }

    // Scan to the end of the opening tag `>` (within 25 lines) to ensure it is NOT self-closing `/>`
    size_t openTagEndLine = std::wstring::npos;
    size_t openTagEndCol = std::wstring::npos;
    bool inQuote = false;
    wchar_t quoteCh = 0;
    int braceDepth = 0;
    const size_t totalLines = buffer.GetLineCount();
    const size_t openLimit = (std::min)(totalLines, cursorLine + 25);

    for (size_t l = cursorLine; l < openLimit; ++l) {
        const std::wstring& ln = buffer.GetLine(l);
        size_t c = (l == cursorLine) ? openNameEnd : 0;
        for (; c < ln.size(); ++c) {
            wchar_t ch = ln[c];
            if (inQuote) {
                if (ch == L'\\' && c + 1 < ln.size()) { ++c; continue; }
                if (ch == quoteCh) inQuote = false;
                continue;
            }
            if (ch == L'"' || ch == L'\'' || ch == L'`') {
                inQuote = true;
                quoteCh = ch;
            } else if (ch == L'{') {
                ++braceDepth;
            } else if (ch == L'}') {
                if (braceDepth > 0) --braceDepth;
            } else if (braceDepth == 0 && ch == L'>') {
                if (c > 0 && ln[c - 1] == L'=') continue; // ignore `=>`
                if (c > 0 && ln[c - 1] == L'/') {
                    return res; // Self-closing `<Tag ... />` has no closing tag!
                }
                openTagEndLine = l;
                openTagEndCol = c;
                break;
            } else if (braceDepth == 0 && ch == L'<') {
                return res; // Unclosed/malformed opening tag
            }
        }
        if (openTagEndLine != std::wstring::npos) break;
    }
    if (openTagEndLine == std::wstring::npos) return res;

    // Scan forward up to `maxScanLines` for matching `</tagName>` tracking nested `<tagName>` depth
    const bool caseSensitive = (extLower == L".jsx" || extLower == L".tsx" || extLower == L".xml" || extLower == L".svg");
    auto sameTag = [&](const std::wstring& other) -> bool {
        if (caseSensitive) return other == tagName;
        return _wcsicmp(other.c_str(), tagName.c_str()) == 0;
    };

    int depth = 1;
    const size_t closeLimit = (std::min)(totalLines, openTagEndLine + maxScanLines);
    for (size_t l = openTagEndLine; l < closeLimit; ++l) {
        const std::wstring& ln = buffer.GetLine(l);
        size_t c = (l == openTagEndLine) ? (openTagEndCol + 1) : 0;
        while (c < ln.size()) {
            if (ln[c] != L'<') {
                ++c;
                continue;
            }
            if (c + 3 < ln.size() && ln.compare(c, 4, L"<!--") == 0) {
                size_t endCmt = ln.find(L"-->", c + 4);
                if (endCmt != std::wstring::npos) { c = endCmt + 3; continue; }
                break;
            }
            if (c + 1 < ln.size() && ln[c + 1] == L'/') {
                size_t ns = c + 2;
                while (ns < ln.size() && iswspace(ln[ns])) ++ns;
                size_t ne = ns;
                while (ne < ln.size() && IsValidTagNameChar(ln[ne])) ++ne;
                std::wstring closeName = ln.substr(ns, ne - ns);
                size_t gt = ne;
                while (gt < ln.size() && iswspace(ln[gt])) ++gt;
                if (gt < ln.size() && ln[gt] == L'>' && sameTag(closeName)) {
                    --depth;
                    if (depth == 0) {
                        res.valid = true;
                        res.openLine = cursorLine;
                        res.openNameCol = openNameStart;
                        res.openNameLen = openNameEnd - openNameStart;
                        res.closeLine = l;
                        res.closeNameCol = ns;
                        res.closeNameLen = ne - ns;
                        res.tagName = tagName;
                        return res;
                    }
                    c = gt + 1;
                    continue;
                }
            } else if (c + 1 < ln.size() && (iswalpha(ln[c + 1]) || ln[c + 1] == L'_' || ln[c + 1] == L'$')) {
                size_t ns = c + 1;
                size_t ne = ns;
                while (ne < ln.size() && IsValidTagNameChar(ln[ne])) ++ne;
                std::wstring nestedName = ln.substr(ns, ne - ns);
                if (sameTag(nestedName)) {
                    // Check if nested tag is self-closing on this line
                    size_t gt = ln.find(L'>', ne);
                    bool selfClosed = (gt != std::wstring::npos && gt > 0 && ln[gt - 1] == L'/');
                    if (!selfClosed) {
                        ++depth;
                    }
                    if (gt != std::wstring::npos) {
                        c = gt + 1;
                        continue;
                    }
                }
            }
            ++c;
        }
    }
    return res;
}

void LinkedTagEngine::ApplyMirroredTagEdit(
    Buffer& buffer,
    const LinkedTagPair& pair,
    const std::wstring& newTagName,
    size_t newCursorOffsetInName) {
    if (!pair.valid || pair.openLine >= buffer.GetLineCount() || pair.closeLine >= buffer.GetLineCount()) {
        return;
    }

    buffer.PushUndo();

    if (pair.openLine == pair.closeLine) {
        std::wstring ln = buffer.GetLine(pair.openLine);
        if (pair.closeNameCol >= pair.openNameCol + pair.openNameLen &&
            pair.closeNameCol + pair.closeNameLen <= ln.size()) {
            // Replace closing tag first (higher column index) so opening column stays valid
            ln.replace(pair.closeNameCol, pair.closeNameLen, newTagName);
            ln.replace(pair.openNameCol, pair.openNameLen, newTagName);
            buffer.SetLine(pair.openLine, ln);
        }
    } else {
        std::wstring closeLn = buffer.GetLine(pair.closeLine);
        if (pair.closeNameCol + pair.closeNameLen <= closeLn.size()) {
            closeLn.replace(pair.closeNameCol, pair.closeNameLen, newTagName);
            buffer.SetLine(pair.closeLine, closeLn);
        }
        std::wstring openLn = buffer.GetLine(pair.openLine);
        if (pair.openNameCol + pair.openNameLen <= openLn.size()) {
            openLn.replace(pair.openNameCol, pair.openNameLen, newTagName);
            buffer.SetLine(pair.openLine, openLn);
        }
    }

    const size_t clampedOffset = (std::min)(newCursorOffsetInName, newTagName.size());
    buffer.SetCursor(pair.openLine, pair.openNameCol + clampedOffset);
}

// =============================================================================
// #3 Ctrl+Click Document Links & Rich Inline Asset / Path Hover Cards
// =============================================================================

DetectedDocumentLink DocumentLinkAndAssetEngine::DetectLinkAt(
    const Buffer& buffer,
    size_t line,
    size_t col) {
    DetectedDocumentLink out;
    if (line >= buffer.GetLineCount()) return out;
    const std::wstring& ln = buffer.GetLine(line);
    if (ln.empty() || col > ln.size()) return out;

    auto looksLikeLinkTarget = [](const std::wstring& s) -> bool {
        if (s.size() < 2 || s.size() > 512) return false;
        if (s.find(L' ') != std::wstring::npos &&
            s.rfind(L"http://", 0) != 0 && s.rfind(L"https://", 0) != 0 &&
            s.rfind(L"./", 0) != 0 && s.rfind(L"../", 0) != 0 && s.rfind(L"@/", 0) != 0) {
            return false;
        }
        if (s.rfind(L"http://", 0) == 0 || s.rfind(L"https://", 0) == 0) return true;
        if (s.rfind(L"./", 0) == 0 || s.rfind(L"../", 0) == 0 ||
            s.rfind(L"@/", 0) == 0 || s.rfind(L"~/", 0) == 0 ||
            (s[0] == L'/' && s.size() > 1 && s[1] != L'/')) {
            return true;
        }
        // Bare relative paths with an extension like `styles.css`, `images/logo.png`, `db/config.php`
        size_t slash = s.find(L'/');
        size_t dot = s.rfind(L'.');
        if (dot != std::wstring::npos && dot > 0 && dot + 1 < s.size()) {
            std::wstring ext = ToLowerW(s.substr(dot));
            static const std::unordered_set<std::wstring> kLinkExts = {
                L".png", L".jpg", L".jpeg", L".webp", L".gif", L".svg", L".ico", L".bmp",
                L".ts", L".tsx", L".js", L".jsx", L".mjs", L".cjs", L".css", L".scss", L".less",
                L".html", L".htm", L".php", L".py", L".json", L".yaml", L".yml", L".md", L".sql",
                L".hpp", L".h", L".cpp", L".c"
            };
            if (kLinkExts.count(ext) > 0) return true;
        }
        return slash != std::wstring::npos && s.find(L"://") == std::wstring::npos;
    };

    // 1. Check quoted literals `"..."`, `'...'`, `` `...` ``
    for (size_t i = 0; i < ln.size(); ++i) {
        wchar_t q = ln[i];
        if (q != L'"' && q != L'\'' && q != L'`') continue;
        size_t j = i + 1;
        while (j < ln.size()) {
            if (ln[j] == L'\\' && j + 1 < ln.size()) { j += 2; continue; }
            if (ln[j] == q) break;
            ++j;
        }
        if (j < ln.size() && col >= i && col <= j) {
            std::wstring inner = ln.substr(i + 1, j - i - 1);
            if (looksLikeLinkTarget(inner)) {
                out.valid = true;
                out.line = line;
                out.startCol = i + 1;
                out.endCol = j;
                out.rawTarget = inner;
                out.isHttpUrl = (inner.rfind(L"http://", 0) == 0 || inner.rfind(L"https://", 0) == 0);
                return out;
            }
        }
        i = j;
    }

    // 2. Check unquoted CSS `url(path)` or Markdown `[label](path)`
    size_t openP = ln.rfind(L'(', (std::min)(col, ln.size() - 1));
    if (openP != std::wstring::npos) {
        size_t closeP = ln.find(L')', openP + 1);
        if (closeP != std::wstring::npos && col >= openP && col <= closeP) {
            std::wstring inner = TrimW(ln.substr(openP + 1, closeP - openP - 1));
            if (looksLikeLinkTarget(inner)) {
                out.valid = true;
                out.line = line;
                out.startCol = openP + 1;
                out.endCol = closeP;
                out.rawTarget = inner;
                out.isHttpUrl = (inner.rfind(L"http://", 0) == 0 || inner.rfind(L"https://", 0) == 0);
                return out;
            }
        }
    }

    // 3. Bare `http://...` or `https://...` in comments or prose
    for (const wchar_t* scheme : { L"https://", L"http://" }) {
        size_t pos = 0;
        while ((pos = ln.find(scheme, pos)) != std::wstring::npos) {
            size_t endU = pos;
            while (endU < ln.size() && !iswspace(ln[endU]) &&
                   ln[endU] != L'"' && ln[endU] != L'\'' && ln[endU] != L'`' &&
                   ln[endU] != L')' && ln[endU] != L']' && ln[endU] != L'>') {
                ++endU;
            }
            while (endU > pos && (ln[endU - 1] == L'.' || ln[endU - 1] == L',' || ln[endU - 1] == L';')) {
                --endU;
            }
            if (col >= pos && col <= endU && endU > pos + 8) {
                out.valid = true;
                out.line = line;
                out.startCol = pos;
                out.endCol = endU;
                out.rawTarget = ln.substr(pos, endU - pos);
                out.isHttpUrl = true;
                return out;
            }
            pos = endU;
        }
    }

    return out;
}

ResolvedDocumentLink DocumentLinkAndAssetEngine::ResolveTarget(
    const std::wstring& rawTarget,
    const std::wstring& currentFilePath,
    const std::wstring& workspaceRoot) {
    ResolvedDocumentLink res;
    if (rawTarget.empty()) return res;

    if (rawTarget.rfind(L"http://", 0) == 0 || rawTarget.rfind(L"https://", 0) == 0) {
        res.isHttpUrl = true;
        res.resolvedPath = rawTarget;
        return res;
    }

    // Strip query string / hash fragment (`logo.svg?v=2#icon` -> `logo.svg`)
    std::wstring cleanTarget = rawTarget;
    size_t qPos = cleanTarget.find_first_of(L"?#");
    if (qPos != std::wstring::npos) cleanTarget = cleanTarget.substr(0, qPos);
    if (cleanTarget.empty()) return res;

    auto isImageExt = [](const fs::path& p) -> bool {
        std::wstring ext = ToLowerW(p.extension().wstring());
        return ext == L".png" || ext == L".jpg" || ext == L".jpeg" ||
               ext == L".webp" || ext == L".gif" || ext == L".bmp" ||
               ext == L".ico" || ext == L".svg";
    };

    std::vector<fs::path> baseCandidates;
    std::error_code ec;
    const fs::path wsPath = workspaceRoot.empty() ? fs::path{} : fs::path(workspaceRoot);
    const fs::path curDir = currentFilePath.empty() ? wsPath : fs::path(currentFilePath).parent_path();

    if (cleanTarget.rfind(L"@/", 0) == 0 || cleanTarget.rfind(L"~/", 0) == 0) {
        std::wstring sub = cleanTarget.substr(2);
        if (!wsPath.empty()) {
            // Check tsconfig.json / jsconfig.json for `@/*` -> `./src/*` vs `./*`
            bool mappedFromTsconfig = false;
            for (const wchar_t* cfgName : { L"tsconfig.json", L"jsconfig.json" }) {
                std::wstring cfgText;
                if (ReadUtf8FileToWide(wsPath / cfgName, cfgText, 128 * 1024)) {
                    if (cfgText.find(L"\"./src/*\"") != std::wstring::npos ||
                        cfgText.find(L"\"src/*\"") != std::wstring::npos) {
                        baseCandidates.push_back(wsPath / L"src" / sub);
                        mappedFromTsconfig = true;
                    }
                    if (cfgText.find(L"\"./*\"") != std::wstring::npos) {
                        baseCandidates.push_back(wsPath / sub);
                        mappedFromTsconfig = true;
                    }
                }
            }
            if (!mappedFromTsconfig) {
                baseCandidates.push_back(wsPath / L"src" / sub);
                baseCandidates.push_back(wsPath / sub);
            }
        }
    } else if (cleanTarget[0] == L'/') {
        std::wstring sub = cleanTarget.substr(1);
        if (!wsPath.empty()) {
            baseCandidates.push_back(wsPath / L"public" / sub);
            baseCandidates.push_back(wsPath / sub);
            baseCandidates.push_back(wsPath / L"src" / sub);
            baseCandidates.push_back(wsPath / L"app" / sub);
        }
    } else if (cleanTarget.rfind(L"./", 0) == 0 || cleanTarget.rfind(L"../", 0) == 0) {
        if (!curDir.empty()) baseCandidates.push_back(curDir / cleanTarget);
        if (!wsPath.empty()) {
            baseCandidates.push_back(wsPath / cleanTarget);
            baseCandidates.push_back(wsPath / L"include" / cleanTarget);
        }
    } else {
        // Bare module specifier (e.g. "next/navigation", "react"): probe node_modules without offering file creation
        if (!wsPath.empty()) {
            baseCandidates.push_back(wsPath / L"node_modules" / cleanTarget);
        }
        if (!curDir.empty()) {
            baseCandidates.push_back(curDir / L"node_modules" / cleanTarget);
        }
    }

    static const wchar_t* const kProbeExts[] = {
        L"", L".tsx", L".ts", L".jsx", L".js", L".mjs", L".css", L".scss", L".php", L".py", L".json", L".md"
    };
    static const wchar_t* const kIndexFiles[] = {
        L"index.tsx", L"index.ts", L"index.jsx", L"index.js", L"page.tsx", L"page.jsx", L"route.ts", L"index.php"
    };

    for (const auto& base : baseCandidates) {
        for (const wchar_t* ext : kProbeExts) {
            fs::path cand = base;
            if (*ext != L'\0') cand += ext;
            if (fs::exists(cand, ec) && fs::is_regular_file(cand, ec)) {
                fs::path norm = fs::weakly_canonical(cand, ec);
                res.existsOnDisk = true;
                res.resolvedPath = ec ? cand.wstring() : norm.wstring();
                res.isImageOrSvg = isImageExt(cand);
                if (!wsPath.empty()) {
                    auto rel = fs::relative(res.resolvedPath, wsPath, ec);
                    if (!ec && !rel.empty()) res.displayRelPath = rel.generic_wstring();
                }
                if (res.displayRelPath.empty()) res.displayRelPath = cand.filename().wstring();
                return res;
            }
        }
        if (fs::exists(base, ec) && fs::is_directory(base, ec)) {
            for (const wchar_t* idxName : kIndexFiles) {
                fs::path cand = base / idxName;
                if (fs::exists(cand, ec) && fs::is_regular_file(cand, ec)) {
                    fs::path norm = fs::weakly_canonical(cand, ec);
                    res.existsOnDisk = true;
                    res.resolvedPath = ec ? cand.wstring() : norm.wstring();
                    res.isImageOrSvg = false;
                    if (!wsPath.empty()) {
                        auto rel = fs::relative(res.resolvedPath, wsPath, ec);
                        if (!ec && !rel.empty()) res.displayRelPath = rel.generic_wstring();
                    }
                    return res;
                }
            }
        }
    }

    // Target does not exist yet -> compute sensible default creation path for 1-click "Create <path>"
    // Only offer file creation for explicit relative paths or project aliases, never bare npm/package specifiers
    const bool allowCreate =
        cleanTarget.rfind(L"./", 0) == 0 ||
        cleanTarget.rfind(L"../", 0) == 0 ||
        cleanTarget[0] == L'/' ||
        cleanTarget.rfind(L"@/", 0) == 0 ||
        cleanTarget.rfind(L"~/", 0) == 0;
    if (allowCreate && !baseCandidates.empty()) {
        fs::path createCand = baseCandidates.front();
        if (!createCand.has_extension() && !currentFilePath.empty()) {
            std::wstring curExt = ToLowerW(fs::path(currentFilePath).extension().wstring());
            if (curExt == L".tsx" || curExt == L".ts" || curExt == L".jsx" || curExt == L".js" || curExt == L".php" || curExt == L".py") {
                createCand += curExt;
            }
        }
        fs::path norm = fs::weakly_canonical(createCand, ec);
        res.candidateCreatePath = ec ? createCand.wstring() : norm.wstring();
        res.isImageOrSvg = isImageExt(createCand);
        if (!wsPath.empty()) {
            auto rel = fs::relative(res.candidateCreatePath, wsPath, ec);
            if (!ec && !rel.empty() && rel.wstring().rfind(L"..", 0) != 0) {
                res.displayRelPath = rel.generic_wstring();
            }
        }
        if (res.displayRelPath.empty()) {
            res.displayRelPath = createCand.filename().wstring();
        }
    }
    return res;
}

ImageAssetPreviewMeta DocumentLinkAndAssetEngine::InspectImageOrSvgFile(const std::wstring& fullPath) {
    ImageAssetPreviewMeta meta;
    if (fullPath.empty()) return meta;

    std::error_code ec;
    fs::path p(fullPath);
    if (!fs::exists(p, ec) || !fs::is_regular_file(p, ec)) return meta;

    meta.byteSize = fs::file_size(p, ec);
    if (ec) meta.byteSize = 0;
    meta.sizeLabel = FormatByteSize(meta.byteSize);
    meta.fullPath = fullPath;

    std::wstring ext = ToLowerW(p.extension().wstring());
    if (ext == L".svg") {
        meta.isSvg = true;
        std::wstring svgText;
        if (ReadUtf8FileToWide(p, svgText, 256 * 1024)) {
            // Parse `viewBox="minX minY W H"` or `width="..."` / `height="..."`
            std::wregex vbRe(LR"(viewBox\s*=\s*["']\s*[-0-9.]+\s+[-0-9.]+\s+([0-9.]+)\s+([0-9.]+))", std::regex_constants::icase);
            std::wsmatch m;
            if (std::regex_search(svgText, m, vbRe) && m.size() >= 3) {
                meta.width = static_cast<uint32_t>(std::wcstoul(m[1].str().c_str(), nullptr, 10));
                meta.height = static_cast<uint32_t>(std::wcstoul(m[2].str().c_str(), nullptr, 10));
            } else {
                std::wregex wRe(LR"(\bwidth\s*=\s*["']([0-9]+))", std::regex_constants::icase);
                std::wregex hRe(LR"(\bheight\s*=\s*["']([0-9]+))", std::regex_constants::icase);
                std::wsmatch mw, mh;
                if (std::regex_search(svgText, mw, wRe)) meta.width = static_cast<uint32_t>(std::wcstoul(mw[1].str().c_str(), nullptr, 10));
                if (std::regex_search(svgText, mh, hRe)) meta.height = static_cast<uint32_t>(std::wcstoul(mh[1].str().c_str(), nullptr, 10));
            }
            meta.valid = true;
        }
    } else {
        Microsoft::WRL::ComPtr<IWICImagingFactory> factory;
        if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))) {
            Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder;
            if (SUCCEEDED(factory->CreateDecoderFromFilename(fullPath.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder))) {
                Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;
                if (SUCCEEDED(decoder->GetFrame(0, &frame))) {
                    UINT w = 0, h = 0;
                    if (SUCCEEDED(frame->GetSize(&w, &h)) && w > 0 && h > 0) {
                        meta.width = w;
                        meta.height = h;
                        meta.valid = true;
                    }
                }
            }
        }
    }

    if (meta.width > 0 && meta.height > 0) {
        uint32_t g = std::gcd(meta.width, meta.height);
        uint32_t rw = meta.width / g;
        uint32_t rh = meta.height / g;
        meta.aspectLabel = std::to_wstring(rw) + L":" + std::to_wstring(rh);
    }
    return meta;
}

// =============================================================================
// #4 Clipboard Ring & Masked Paste History Popover (Ctrl+Alt+V)
// =============================================================================

bool ClipboardRingEngine::LooksSensitiveText(const std::wstring& text, const std::wstring& sourceFilePath) {
    if (!sourceFilePath.empty()) {
        std::wstring fname = ToLowerW(fs::path(sourceFilePath).filename().wstring());
        if (fname == L".env" || fname.rfind(L".env.", 0) == 0 ||
            fname.find(L"secret") != std::wstring::npos || fname.find(L"credential") != std::wstring::npos) {
            return true;
        }
    }
    std::wstring up = text.substr(0, (std::min<size_t>)(text.size(), 512));
    for (wchar_t& c : up) c = static_cast<wchar_t>(::towupper(c));
    return (up.find(L"API_KEY=") != std::wstring::npos ||
            up.find(L"SECRET=") != std::wstring::npos ||
            up.find(L"PASSWORD=") != std::wstring::npos ||
            up.find(L"TOKEN=") != std::wstring::npos ||
            up.find(L"PRIVATE_KEY") != std::wstring::npos ||
            up.find(L"SK-") != std::wstring::npos);
}

void ClipboardRingEngine::RecordCopy(const std::wstring& rawText, const std::wstring& sourceFilePath) {
    if (rawText.empty()) return;
    std::wstring text = (rawText.size() > kMaxEntryChars) ? rawText.substr(0, kMaxEntryChars) : rawText;

    // Deduplicate existing entry and promote it to index 0 (preserving pin state)
    bool wasPinned = false;
    for (auto it = m_entries.begin(); it != m_entries.end(); ++it) {
        if (it->text == text) {
            wasPinned = it->isPinned;
            m_entries.erase(it);
            break;
        }
    }

    size_t lines = 1;
    for (wchar_t c : text) {
        if (c == L'\n') ++lines;
    }
    if (!text.empty() && text.back() == L'\n' && lines > 1) {
        --lines;
    }

    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t timeBuf[32]{};
    swprintf_s(timeBuf, L"%02u:%02u:%02u", st.wHour, st.wMinute, st.wSecond);

    ClipboardRingEntry entry;
    entry.text = std::move(text);
    entry.sourceFileName = sourceFilePath.empty() ? L"Clipboard" : fs::path(sourceFilePath).filename().wstring();
    entry.lineCount = lines;
    entry.timestampLabel = timeBuf;
    entry.isPinned = wasPinned;
    entry.isSensitive = LooksSensitiveText(entry.text, sourceFilePath);

    m_entries.insert(m_entries.begin(), std::move(entry));

    while (m_entries.size() > kMaxEntries) {
        // Evict oldest unpinned entry first
        bool evicted = false;
        for (size_t i = m_entries.size(); i > 0; --i) {
            if (!m_entries[i - 1].isPinned) {
                m_entries.erase(m_entries.begin() + static_cast<ptrdiff_t>(i - 1));
                evicted = true;
                break;
            }
        }
        if (!evicted) {
            m_entries.pop_back();
        }
    }
}

void ClipboardRingEngine::TogglePin(size_t index) {
    if (index < m_entries.size()) {
        m_entries[index].isPinned = !m_entries[index].isPinned;
    }
}

void ClipboardRingEngine::RemoveAt(size_t index) {
    if (index < m_entries.size()) {
        m_entries.erase(m_entries.begin() + static_cast<ptrdiff_t>(index));
    }
}

void ClipboardRingEngine::ClearUnpinned() {
    std::erase_if(m_entries, [](const ClipboardRingEntry& e) { return !e.isPinned; });
}

std::vector<size_t> ClipboardRingEngine::FilterIndices(const std::wstring& query) const {
    std::vector<size_t> indices;
    std::wstring q = ToLowerW(TrimW(query));
    for (size_t i = 0; i < m_entries.size(); ++i) {
        if (q.empty()) {
            indices.push_back(i);
            continue;
        }
        std::wstring hay = ToLowerW(m_entries[i].text + L" " + m_entries[i].sourceFileName);
        if (hay.find(q) != std::wstring::npos) {
            indices.push_back(i);
        }
    }
    return indices;
}

std::wstring ClipboardRingEngine::BuildDisplayPreview(const ClipboardRingEntry& entry, bool privacyMaskEnabled) {
    if (privacyMaskEnabled && entry.isSensitive) {
        size_t eq = entry.text.find(L'=');
        if (eq != std::wstring::npos && eq < 40) {
            return TrimW(entry.text.substr(0, eq + 1)) + L" \u2022\u2022\u2022\u2022\u2022\u2022\u2022\u2022 (Masked)";
        }
        return L"\u2022\u2022\u2022\u2022\u2022\u2022\u2022\u2022\u2022\u2022\u2022\u2022 (Masked Secret)";
    }

    std::wstring single;
    single.reserve(96);
    bool lastWs = false;
    for (wchar_t ch : entry.text) {
        if (ch == L'\r' || ch == L'\n' || ch == L'\t' || ch == L' ') {
            if (!lastWs && !single.empty()) {
                single.push_back(L' ');
                lastWs = true;
            }
        } else {
            single.push_back(ch);
            lastWs = false;
            if (single.size() >= 84) {
                single += L"...";
                break;
            }
        }
    }
    return single.empty() ? L"(whitespace)" : single;
}

// =============================================================================
// #5 Smart Tab Disambiguation & Framework Route Jumper
// =============================================================================

std::vector<std::wstring> TabAndRoutePolishEngine::ComputeTabDisambiguations(
    const std::vector<std::pair<std::wstring, std::wstring>>& filePathsAndNames,
    const std::wstring& workspaceRoot) {
    std::vector<std::wstring> suffixes(filePathsAndNames.size());
    std::unordered_map<std::wstring, std::vector<size_t>> byLowerName;
    for (size_t i = 0; i < filePathsAndNames.size(); ++i) {
        const auto& [fullPath, fileName] = filePathsAndNames[i];
        if (fullPath.empty() || fileName.empty()) continue;
        byLowerName[ToLowerW(fileName)].push_back(i);
    }

    const fs::path wsPath = workspaceRoot.empty() ? fs::path{} : fs::path(workspaceRoot);

    for (const auto& [lowerName, groupIndices] : byLowerName) {
        (void)lowerName;
        if (groupIndices.size() < 2) continue;

        // Extract reversed directory segments above filename for each tab in this collision group
        std::vector<std::vector<std::wstring>> revSegments(groupIndices.size());
        for (size_t k = 0; k < groupIndices.size(); ++k) {
            fs::path p(filePathsAndNames[groupIndices[k]].first);
            std::error_code ec;
            fs::path dir = p.parent_path();
            if (!wsPath.empty()) {
                fs::path rel = fs::relative(dir, wsPath, ec);
                if (!ec && !rel.empty() && rel.wstring().rfind(L"..", 0) != 0 && rel != L".") {
                    dir = rel;
                }
            }
            for (const auto& seg : dir) {
                std::wstring s = seg.wstring();
                if (!s.empty() && s != L"." && s != L"\\" && s != L"/") {
                    revSegments[k].push_back(s);
                }
            }
            std::reverse(revSegments[k].begin(), revSegments[k].end());
        }

        // Choose minimal depth (1..3 segments) that uniquely distinguishes each tab
        for (size_t k = 0; k < groupIndices.size(); ++k) {
            if (revSegments[k].empty()) {
                suffixes[groupIndices[k]] = L"root";
                continue;
            }
            size_t depth = 1;
            const size_t maxDepth = (std::min<size_t>)(revSegments[k].size(), 3);
            while (depth < maxDepth) {
                bool collides = false;
                for (size_t other = 0; other < groupIndices.size(); ++other) {
                    if (other == k) continue;
                    if (filePathsAndNames[groupIndices[other]].first == filePathsAndNames[groupIndices[k]].first) continue;
                    bool sameUpToDepth = (revSegments[other].size() >= depth);
                    for (size_t d = 0; sameUpToDepth && d < depth; ++d) {
                        if (_wcsicmp(revSegments[other][d].c_str(), revSegments[k][d].c_str()) != 0) {
                            sameUpToDepth = false;
                        }
                    }
                    if (sameUpToDepth) {
                        collides = true;
                        break;
                    }
                }
                if (!collides) break;
                ++depth;
            }

            std::wstring label;
            for (size_t d = depth; d > 0; --d) {
                if (!label.empty()) label += L"/";
                label += revSegments[k][d - 1];
            }
            suffixes[groupIndices[k]] = std::move(label);
        }
    }
    return suffixes;
}

std::vector<DiscoveredWebRoute> TabAndRoutePolishEngine::DiscoverWorkspaceRoutes(
    const std::wstring& workspaceRoot) {
    std::vector<DiscoveredWebRoute> routes;
    if (workspaceRoot.empty()) return routes;

    std::error_code ec;
    fs::path root(workspaceRoot);
    if (!fs::exists(root, ec) || !fs::is_directory(root, ec)) return routes;

    auto buildNextUrlFromRel = [](const fs::path& relFromRouterRoot) -> std::wstring {
        std::wstring url;
        for (const auto& part : relFromRouterRoot.parent_path()) {
            std::wstring seg = part.wstring();
            if (seg.empty() || seg == L".") continue;
            // Strip Next.js route groups `(marketing)` and parallel slots `@modal`
            if ((seg.front() == L'(' && seg.back() == L')') || seg.front() == L'@') continue;
            url += L"/" + seg;
        }
        return url.empty() ? L"/" : url;
    };

    constexpr size_t kMaxScanned = 1500;
    size_t scanned = 0;
    fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec);
    const fs::recursive_directory_iterator endIt;

    while (!ec && it != endIt && scanned < kMaxScanned) {
        const auto& entry = *it;
        if (entry.is_directory(ec)) {
            if (ShouldSkipWorkspaceDir(ToLowerW(entry.path().filename().wstring()))) {
                it.disable_recursion_pending();
            }
            it.increment(ec);
            continue;
        }
        if (ec || !entry.is_regular_file(ec)) {
            ec.clear();
            it.increment(ec);
            continue;
        }

        const fs::path fp = entry.path();
        const std::wstring ext = ToLowerW(fp.extension().wstring());
        const std::wstring stem = ToLowerW(fp.stem().wstring());
        const bool isJsTs = (ext == L".tsx" || ext == L".ts" || ext == L".jsx" || ext == L".js");
        const bool isPy   = (ext == L".py");
        const bool isPhp  = (ext == L".php");

        if (!isJsTs && !isPy && !isPhp) {
            it.increment(ec);
            continue;
        }
        ++scanned;

        fs::path rel = fs::relative(fp, root, ec);
        std::wstring dispRel = (!ec && !rel.empty()) ? rel.generic_wstring() : fp.filename().wstring();
        std::wstring relLower = ToLowerW(dispRel);

        // 1. Next.js App Router (`app/.../page.tsx` or `src/app/.../page.tsx` & `route.ts`)
        size_t appIdx = std::wstring::npos;
        if (relLower.rfind(L"app/", 0) == 0) appIdx = 4;
        else if (relLower.rfind(L"src/app/", 0) == 0) appIdx = 8;

        if (isJsTs && appIdx != std::wstring::npos) {
            fs::path subRel(dispRel.substr(appIdx));
            if (stem == L"page") {
                DiscoveredWebRoute r;
                r.method = L"PAGE";
                r.urlPath = buildNextUrlFromRel(subRel);
                r.filePath = fp.wstring();
                r.displayFile = dispRel;
                r.line0 = 0;
                r.framework = L"Next.js";
                r.isApiRoute = false;
                routes.push_back(std::move(r));
            } else if (stem == L"route") {
                std::wstring url = buildNextUrlFromRel(subRel);
                std::wstring content;
                bool addedMethod = false;
                if (ReadUtf8FileToWide(fp, content, 256 * 1024)) {
                    std::wistringstream iss(content);
                    std::wstring ln;
                    size_t lnIdx = 0;
                    while (std::getline(iss, ln)) {
                        for (const wchar_t* verb : { L"GET", L"POST", L"PUT", L"DELETE", L"PATCH" }) {
                            std::wstring pat1 = std::wstring(L"function ") + verb;
                            std::wstring pat2 = std::wstring(L"const ") + verb;
                            if (ln.find(L"export") != std::wstring::npos &&
                                (ln.find(pat1) != std::wstring::npos || ln.find(pat2) != std::wstring::npos)) {
                                DiscoveredWebRoute r;
                                r.method = verb;
                                r.urlPath = url;
                                r.filePath = fp.wstring();
                                r.displayFile = dispRel;
                                r.line0 = lnIdx;
                                r.framework = L"Next.js API";
                                r.isApiRoute = true;
                                routes.push_back(std::move(r));
                                addedMethod = true;
                            }
                        }
                        ++lnIdx;
                    }
                }
                if (!addedMethod) {
                    DiscoveredWebRoute r{ L"API", url, fp.wstring(), dispRel, 0, L"Next.js API", true };
                    routes.push_back(std::move(r));
                }
            }
        }

        // 2. Next.js Pages Router (`pages/...` or `src/pages/...`)
        size_t pagesIdx = std::wstring::npos;
        if (relLower.rfind(L"pages/", 0) == 0) pagesIdx = 6;
        else if (relLower.rfind(L"src/pages/", 0) == 0) pagesIdx = 10;
        if (isJsTs && pagesIdx != std::wstring::npos && !stem.empty() && stem[0] != L'_') {
            std::wstring sub = dispRel.substr(pagesIdx);
            size_t dot = sub.rfind(L'.');
            if (dot != std::wstring::npos) sub = sub.substr(0, dot);
            if (sub == L"index") sub = L"";
            else if (sub.size() > 6 && sub.ends_with(L"/index")) sub.resize(sub.size() - 6);
            std::wstring url = L"/" + sub;
            bool isApi = (url.rfind(L"/api/", 0) == 0 || url == L"/api");
            routes.push_back({ isApi ? L"API" : L"PAGE", url, fp.wstring(), dispRel, 0, L"Next.js", isApi });
        }

        // 3. Express / FastAPI / Flask / Laravel explicit route decorators & calls
        std::wstring codeText;
        if (ReadUtf8FileToWide(fp, codeText, 192 * 1024)) {
            if (isPy && (codeText.find(L"@app.") != std::wstring::npos || codeText.find(L"@router.") != std::wstring::npos || codeText.find(L".route(") != std::wstring::npos)) {
                static const std::wregex pyRouteRe(LR"(@(?:app|router|bp)\.(get|post|put|delete|patch|route)\s*\(\s*["']([^"']+)["'])", std::regex_constants::icase);
                std::wistringstream iss(codeText);
                std::wstring ln;
                size_t lnIdx = 0;
                while (std::getline(iss, ln)) {
                    std::wsmatch m;
                    if (std::regex_search(ln, m, pyRouteRe) && m.size() >= 3) {
                        std::wstring verb = m[1].str();
                        for (wchar_t& c : verb) c = static_cast<wchar_t>(::towupper(c));
                        if (verb == L"ROUTE") verb = L"GET";
                        routes.push_back({ verb, m[2].str(), fp.wstring(), dispRel, lnIdx, L"Python", true });
                    }
                    ++lnIdx;
                }
            } else if (isJsTs && (codeText.find(L".get(") != std::wstring::npos || codeText.find(L".post(") != std::wstring::npos ||
                                  codeText.find(L".put(") != std::wstring::npos || codeText.find(L".delete(") != std::wstring::npos)) {
                static const std::wregex jsRouteRe(LR"(\b(?:app|router|server)\.(get|post|put|delete|patch)\s*\(\s*["'`](/[^"'`]*)["'`])", std::regex_constants::icase);
                std::wistringstream iss(codeText);
                std::wstring ln;
                size_t lnIdx = 0;
                while (std::getline(iss, ln)) {
                    std::wsmatch m;
                    if (std::regex_search(ln, m, jsRouteRe) && m.size() >= 3) {
                        std::wstring verb = m[1].str();
                        for (wchar_t& c : verb) c = static_cast<wchar_t>(::towupper(c));
                        routes.push_back({ verb, m[2].str(), fp.wstring(), dispRel, lnIdx, L"Express", true });
                    }
                    ++lnIdx;
                }
            } else if (isPhp) {
                if (codeText.find(L"Route::") != std::wstring::npos) {
                    static const std::wregex phpRouteRe(LR"(Route::(get|post|put|delete|patch|any)\s*\(\s*['"]([^'"]+)['"])", std::regex_constants::icase);
                    std::wistringstream iss(codeText);
                    std::wstring ln;
                    size_t lnIdx = 0;
                    while (std::getline(iss, ln)) {
                        std::wsmatch m;
                        if (std::regex_search(ln, m, phpRouteRe) && m.size() >= 3) {
                            std::wstring verb = m[1].str();
                            for (wchar_t& c : verb) c = static_cast<wchar_t>(::towupper(c));
                            std::wstring u = m[2].str();
                            if (u.empty() || u[0] != L'/') u = L"/" + u;
                            routes.push_back({ verb, u, fp.wstring(), dispRel, lnIdx, L"Laravel", verb != L"GET" });
                        }
                        ++lnIdx;
                    }
                } else if (relLower.find(L"includes/") == std::wstring::npos && relLower.find(L"vendor/") == std::wstring::npos) {
                    std::wstring u = L"/" + dispRel;
                    if (u.ends_with(L"/index.php")) u.resize(u.size() - 9);
                    if (u.empty()) u = L"/";
                    routes.push_back({ L"PHP", u, fp.wstring(), dispRel, 0, L"PHP", u.find(L"/api/") != std::wstring::npos });
                }
            }
        }

        it.increment(ec);
    }

    std::sort(routes.begin(), routes.end(), [](const DiscoveredWebRoute& a, const DiscoveredWebRoute& b) {
        int c = _wcsicmp(a.urlPath.c_str(), b.urlPath.c_str());
        if (c != 0) return c < 0;
        return a.method < b.method;
    });
    return routes;
}

// =============================================================================
// #6 package.json / composer.json / pyproject.toml Inline Script Lenses & Badges
// =============================================================================

bool ManifestLensEngine::IsManifestFileName(const std::wstring& filePath) {
    if (filePath.empty()) return false;
    std::wstring fname = ToLowerW(fs::path(filePath).filename().wstring());
    return fname == L"package.json" || fname == L"composer.json" || fname == L"pyproject.toml";
}

ManifestAnalysisResult ManifestLensEngine::AnalyzeManifest(
    const std::wstring& filePath,
    const std::wstring& workspaceRoot,
    const Buffer& buffer) {
    ManifestAnalysisResult out;
    if (filePath.empty() || buffer.GetLineCount() == 0) return out;

    const fs::path fp(filePath);
    const std::wstring fname = ToLowerW(fp.filename().wstring());
    const fs::path manifestDir = fp.parent_path().empty()
        ? (workspaceRoot.empty() ? fs::path{} : fs::path(workspaceRoot))
        : fp.parent_path();

    if (fname == L"package.json" || fname == L"composer.json") {
        out.isSupportedManifest = true;
        const bool isNode = (fname == L"package.json");

        std::error_code ec;
        std::wstring pkgRunner = L"npm run ";
        out.installCommandLine = isNode ? L"npm install" : L"composer install";
        if (isNode && !manifestDir.empty()) {
            if (fs::exists(manifestDir / L"pnpm-lock.yaml", ec)) {
                pkgRunner = L"pnpm ";
                out.installCommandLine = L"pnpm install";
            } else if (fs::exists(manifestDir / L"yarn.lock", ec)) {
                pkgRunner = L"yarn ";
                out.installCommandLine = L"yarn install";
            } else if (fs::exists(manifestDir / L"bun.lockb", ec) || fs::exists(manifestDir / L"bun.lock", ec)) {
                pkgRunner = L"bun run ";
                out.installCommandLine = L"bun install";
            }
        } else if (!isNode) {
            pkgRunner = L"composer ";
        }

        // For composer.json, pre-read composer.lock versions once if present
        std::unordered_map<std::wstring, std::wstring> composerLockedVersions;
        if (!isNode && !manifestDir.empty()) {
            std::wstring lockText;
            if (ReadUtf8FileToWide(manifestDir / L"composer.lock", lockText, 1024 * 1024)) {
                std::wistringstream iss(lockText);
                std::wstring ln, curPkg;
                while (std::getline(iss, ln)) {
                    size_t np = ln.find(L"\"name\"");
                    if (np != std::wstring::npos) {
                        size_t q1 = ln.find(L'"', np + 6);
                        size_t q2 = (q1 != std::wstring::npos) ? ln.find(L'"', q1 + 1) : std::wstring::npos;
                        if (q1 != std::wstring::npos && q2 != std::wstring::npos) {
                            curPkg = ToLowerW(ln.substr(q1 + 1, q2 - q1 - 1));
                        }
                    } else if (!curPkg.empty() && ln.find(L"\"version\"") != std::wstring::npos) {
                        size_t q1 = ln.find(L'"', ln.find(L"\"version\"") + 9);
                        size_t q2 = (q1 != std::wstring::npos) ? ln.find(L'"', q1 + 1) : std::wstring::npos;
                        if (q1 != std::wstring::npos && q2 != std::wstring::npos) {
                            std::wstring ver = ln.substr(q1 + 1, q2 - q1 - 1);
                            if (!ver.empty() && ver[0] == L'v') ver.erase(0, 1);
                            composerLockedVersions[curPkg] = ver;
                            curPkg.clear();
                        }
                    }
                }
            }
        }

        auto resolveNodeInstalledVersion = [&](const std::wstring& pkgName) -> std::wstring {
            if (manifestDir.empty()) return {};
            fs::path pkgJson = manifestDir / L"node_modules" / fs::path(pkgName) / L"package.json";
            std::wstring txt;
            if (!ReadUtf8FileToWide(pkgJson, txt, 128 * 1024)) return {};
            size_t vp = txt.find(L"\"version\"");
            if (vp == std::wstring::npos) return {};
            size_t colon = txt.find(L':', vp + 9);
            if (colon == std::wstring::npos) return {};
            size_t q1 = txt.find(L'"', colon + 1);
            size_t q2 = (q1 != std::wstring::npos) ? txt.find(L'"', q1 + 1) : std::wstring::npos;
            if (q1 == std::wstring::npos || q2 == std::wstring::npos) return {};
            return txt.substr(q1 + 1, q2 - q1 - 1);
        };

        enum class Section { None, Scripts, Dependencies };
        Section curSection = Section::None;
        int braceDepth = 0;
        int sectionBraceDepth = 0;

        static const std::wregex kvRe(LR"re(^\s*"([^"]+)"\s*:\s*"([^"]*)"\s*,?\s*$)re");
        static const std::wregex secRe(LR"re(^\s*"([^"]+)"\s*:\s*\{\s*$)re");

        const size_t total = (std::min<size_t>)(buffer.GetLineCount(), 2000);
        for (size_t l = 0; l < total; ++l) {
            const std::wstring& ln = buffer.GetLine(l);
            std::wsmatch sm;
            if (braceDepth == 1 && std::regex_match(ln, sm, secRe) && sm.size() >= 2) {
                std::wstring secName = sm[1].str();
                if (secName == L"scripts") {
                    curSection = Section::Scripts;
                    sectionBraceDepth = 2;
                } else if ((isNode && (secName == L"dependencies" || secName == L"devDependencies")) ||
                           (!isNode && (secName == L"require" || secName == L"require-dev"))) {
                    curSection = Section::Dependencies;
                    sectionBraceDepth = 2;
                } else {
                    curSection = Section::None;
                }
            } else if (curSection != Section::None && braceDepth == sectionBraceDepth) {
                std::wsmatch km;
                if (std::regex_match(ln, km, kvRe) && km.size() >= 3) {
                    std::wstring key = km[1].str();
                    std::wstring val = km[2].str();
                    if (curSection == Section::Scripts && !key.empty()) {
                        ManifestScriptEntry se;
                        se.line0 = l;
                        se.name = key;
                        se.command = val;
                        se.runCommandLine = pkgRunner + key;
                        out.scripts.push_back(std::move(se));
                    } else if (curSection == Section::Dependencies && !key.empty() && key != L"php" && key.rfind(L"ext-", 0) != 0) {
                        ManifestDependencyBadge db;
                        db.line0 = l;
                        db.packageName = key;
                        db.declaredRange = val;
                        if (isNode) {
                            db.installedVersion = resolveNodeInstalledVersion(key);
                        } else {
                            auto itLock = composerLockedVersions.find(ToLowerW(key));
                            if (itLock != composerLockedVersions.end()) db.installedVersion = itLock->second;
                        }
                        db.isInstalled = !db.installedVersion.empty();
                        out.dependencies.push_back(std::move(db));
                    }
                }
            }

            // Update braceDepth outside strings
            bool inStr = false;
            for (size_t i = 0; i < ln.size(); ++i) {
                if (inStr) {
                    if (ln[i] == L'\\' && i + 1 < ln.size()) { ++i; continue; }
                    if (ln[i] == L'"') inStr = false;
                } else {
                    if (ln[i] == L'"') inStr = true;
                    else if (ln[i] == L'{') ++braceDepth;
                    else if (ln[i] == L'}') {
                        --braceDepth;
                        if (curSection != Section::None && braceDepth < sectionBraceDepth) {
                            curSection = Section::None;
                        }
                    }
                }
            }
        }
    } else if (fname == L"pyproject.toml") {
        out.isSupportedManifest = true;
        out.installCommandLine = L"pip install -e .";
        bool inScriptsSection = false;
        static const std::wregex tomlKvRe(LR"(^\s*([A-Za-z0-9_-]+)\s*=\s*["']([^"']+)["'])");
        for (size_t l = 0; l < (std::min<size_t>)(buffer.GetLineCount(), 1500); ++l) {
            std::wstring trimmed = TrimW(buffer.GetLine(l));
            if (trimmed.empty() || trimmed[0] == L'#') continue;
            if (trimmed.front() == L'[' && trimmed.back() == L']') {
                std::wstring sec = ToLowerW(trimmed);
                inScriptsSection = (sec == L"[project.scripts]" || sec == L"[tool.poetry.scripts]");
                continue;
            }
            if (inScriptsSection) {
                std::wsmatch m;
                if (std::regex_search(trimmed, m, tomlKvRe) && m.size() >= 3) {
                    ManifestScriptEntry se;
                    se.line0 = l;
                    se.name = m[1].str();
                    se.command = m[2].str();
                    se.runCommandLine = se.name;
                    out.scripts.push_back(std::move(se));
                }
            }
        }
    }
    return out;
}

// =============================================================================
// #7 Dev-Server Pill Popover: Port Inspector, LAN URL & Vector QR Code
// =============================================================================

QrCodeMatrix DevServerQrAndPortEngine::EncodeQrCode(const std::string& rawText) {
    QrCodeMatrix qr;
    if (rawText.empty()) return qr;

    // Clamp to 78 bytes (Version 4 ECC-L capacity)
    std::string data = rawText.size() > 78 ? rawText.substr(0, 78) : rawText;

    // Version 1..4 ECC-L single-block parameters: { version, size, dataCodewords, ecCodewords, alignCoord }
    struct QrVerSpec { int ver; int size; int dataCw; int ecCw; int alignPos; };
    static constexpr QrVerSpec kSpecs[] = {
        { 1, 21, 19,  7,  0 }, // <= 17 bytes
        { 2, 25, 34, 10, 18 }, // <= 32 bytes
        { 3, 29, 55, 15, 22 }, // <= 53 bytes
        { 4, 33, 80, 20, 26 }  // <= 78 bytes
    };

    const QrVerSpec* spec = &kSpecs[3];
    for (const auto& s : kSpecs) {
        if (static_cast<int>(data.size()) + 2 <= s.dataCw) {
            spec = &s;
            break;
        }
    }

    const int N = spec->size;
    qr.size = N;
    qr.modules.assign(static_cast<size_t>(N * N), 0);
    std::vector<uint8_t> isFunc(static_cast<size_t>(N * N), 0);

    auto setFunctionModule = [&](int x, int y, bool dark) {
        if (x < 0 || y < 0 || x >= N || y >= N) return;
        size_t idx = static_cast<size_t>(y * N + x);
        qr.modules[idx] = dark ? 1 : 0;
        isFunc[idx] = 1;
    };

    // 1. Finder patterns (7x7 + 1px white separator)
    auto drawFinder = [&](int ox, int oy) {
        for (int dy = -1; dy <= 7; ++dy) {
            for (int dx = -1; dx <= 7; ++dx) {
                int x = ox + dx, y = oy + dy;
                if (x < 0 || y < 0 || x >= N || y >= N) continue;
                bool dark = (dx >= 0 && dx <= 6 && dy >= 0 && dy <= 6) &&
                            (dx == 0 || dx == 6 || dy == 0 || dy == 6 ||
                             (dx >= 2 && dx <= 4 && dy >= 2 && dy <= 4));
                setFunctionModule(x, y, dark);
            }
        }
    };
    drawFinder(0, 0);
    drawFinder(N - 7, 0);
    drawFinder(0, N - 7);

    // 2. Timing patterns
    for (int i = 8; i < N - 8; ++i) {
        setFunctionModule(i, 6, (i % 2) == 0);
        setFunctionModule(6, i, (i % 2) == 0);
    }

    // 3. Alignment pattern for Version 2..4
    if (spec->alignPos > 0) {
        int cx = spec->alignPos, cy = spec->alignPos;
        for (int dy = -2; dy <= 2; ++dy) {
            for (int dx = -2; dx <= 2; ++dx) {
                int dist = (std::max)(std::abs(dx), std::abs(dy));
                setFunctionModule(cx + dx, cy + dy, dist != 1);
            }
        }
    }

    // 4. Dark module & reserve format-info modules
    setFunctionModule(8, N - 8, true);
    for (int i = 0; i <= 8; ++i) {
        if (i != 6) {
            if (!isFunc[static_cast<size_t>(8 * N + i)]) setFunctionModule(i, 8, false);
            if (!isFunc[static_cast<size_t>(i * N + 8)]) setFunctionModule(8, i, false);
        }
    }
    for (int i = 0; i < 8; ++i) {
        setFunctionModule(N - 1 - i, 8, false);
        if (i < 7) setFunctionModule(8, N - 1 - i, false);
    }

    // 5. Encode Byte-Mode bitstream (`0100` + 8-bit length + UTF-8 bytes + terminator + pad 0xEC/0x11)
    std::vector<uint8_t> bits;
    auto pushBits = [&](uint32_t val, int count) {
        for (int b = count - 1; b >= 0; --b) {
            bits.push_back(static_cast<uint8_t>((val >> b) & 1U));
        }
    };
    pushBits(0b0100, 4);
    pushBits(static_cast<uint32_t>(data.size()), 8);
    for (unsigned char ch : data) pushBits(ch, 8);

    const size_t dataBitCap = static_cast<size_t>(spec->dataCw * 8);
    for (int t = 0; t < 4 && bits.size() < dataBitCap; ++t) bits.push_back(0);
    while ((bits.size() % 8) != 0) bits.push_back(0);

    std::vector<uint8_t> codewords;
    codewords.reserve(static_cast<size_t>(spec->dataCw + spec->ecCw));
    for (size_t i = 0; i < bits.size(); i += 8) {
        uint8_t byteVal = 0;
        for (size_t b = 0; b < 8; ++b) byteVal = static_cast<uint8_t>((byteVal << 1) | bits[i + b]);
        codewords.push_back(byteVal);
    }
    bool padToggle = true;
    while (static_cast<int>(codewords.size()) < spec->dataCw) {
        codewords.push_back(padToggle ? 0xECU : 0x11U);
        padToggle = !padToggle;
    }

    // 6. GF(256) Reed-Solomon ECC (primitive polynomial 0x11D)
    auto gfMul = [](uint8_t a, uint8_t b) -> uint8_t {
        uint8_t p = 0;
        for (int i = 0; i < 8; ++i) {
            if (b & 1U) p ^= a;
            bool hi = (a & 0x80U) != 0;
            a = static_cast<uint8_t>(a << 1);
            if (hi) a ^= 0x1DU;
            b >>= 1;
        }
        return p;
    };

    const int deg = spec->ecCw;
    std::vector<uint8_t> gen(static_cast<size_t>(deg), 0);
    gen.back() = 1;
    uint8_t root = 1;
    for (int i = 0; i < deg; ++i) {
        for (int j = 0; j < deg; ++j) {
            gen[static_cast<size_t>(j)] = gfMul(gen[static_cast<size_t>(j)], root);
            if (j + 1 < deg) gen[static_cast<size_t>(j)] ^= gen[static_cast<size_t>(j + 1)];
        }
        root = gfMul(root, 0x02U);
    }

    std::vector<uint8_t> ecc(static_cast<size_t>(deg), 0);
    for (uint8_t byteVal : codewords) {
        uint8_t factor = byteVal ^ ecc.front();
        ecc.erase(ecc.begin());
        ecc.push_back(0);
        for (int j = 0; j < deg; ++j) {
            ecc[static_cast<size_t>(j)] ^= gfMul(gen[static_cast<size_t>(j)], factor);
        }
    }
    codewords.insert(codewords.end(), ecc.begin(), ecc.end());

    // 7. Zig-zag module placement + Mask 0 `((x + y) % 2 == 0)`
    size_t bitIdx = 0;
    const size_t totalCodewordBits = codewords.size() * 8;
    bool upward = true;
    for (int right = N - 1; right >= 1; right -= 2) {
        if (right == 6) right = 5; // Skip vertical timing line
        for (int vert = 0; vert < N; ++vert) {
            int y = upward ? (N - 1 - vert) : vert;
            for (int j = 0; j < 2; ++j) {
                int x = right - j;
                size_t idx = static_cast<size_t>(y * N + x);
                if (isFunc[idx]) continue;
                bool dark = false;
                if (bitIdx < totalCodewordBits) {
                    dark = ((codewords[bitIdx >> 3] >> (7 - (bitIdx & 7))) & 1U) != 0;
                    ++bitIdx;
                }
                if (((x + y) % 2) == 0) dark = !dark; // Mask pattern 0
                qr.modules[idx] = dark ? 1 : 0;
            }
        }
        upward = !upward;
    }

    // 8. Write 15-bit BCH Format Information for ECC Level L (`01`) + Mask 0 (`000`) -> data = `0b01000`
    uint32_t fmtData = (0b01U << 3) | 0U;
    uint32_t rem = fmtData << 10;
    for (int i = 14; i >= 10; --i) {
        if ((rem >> i) & 1U) rem ^= (0x537U << (i - 10));
    }
    uint32_t fmtBits = ((fmtData << 10) | rem) ^ 0x5412U;

    auto fmtBit = [&](int i) -> bool { return ((fmtBits >> i) & 1U) != 0; };
    for (int i = 0; i <= 5; ++i) setFunctionModule(8, i, fmtBit(i));
    setFunctionModule(8, 7, fmtBit(6));
    setFunctionModule(8, 8, fmtBit(7));
    setFunctionModule(7, 8, fmtBit(8));
    for (int i = 9; i < 15; ++i) setFunctionModule(14 - i, 8, fmtBit(i));

    for (int i = 0; i < 8; ++i) setFunctionModule(N - 1 - i, 8, fmtBit(i));
    for (int i = 8; i < 15; ++i) setFunctionModule(8, N - 15 + i, fmtBit(i));
    setFunctionModule(8, N - 8, true);

    return qr;
}

std::wstring DevServerQrAndPortEngine::DetectLocalLanIpv4() {
    ULONG bufLen = 16384;
    std::vector<uint8_t> buf(bufLen);
    auto* pAddresses = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data());
    ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    DWORD rv = GetAdaptersAddresses(AF_INET, flags, nullptr, pAddresses, &bufLen);
    if (rv == ERROR_BUFFER_OVERFLOW) {
        buf.resize(bufLen);
        pAddresses = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data());
        rv = GetAdaptersAddresses(AF_INET, flags, nullptr, pAddresses, &bufLen);
    }
    if (rv != NO_ERROR) return L"127.0.0.1";

    std::wstring fallbackPrivate;
    for (auto* curr = pAddresses; curr != nullptr; curr = curr->Next) {
        if (curr->OperStatus != IfOperStatusUp) continue;
        if (curr->IfType == IF_TYPE_SOFTWARE_LOOPBACK || curr->IfType == IF_TYPE_TUNNEL) continue;
        std::wstring descLow = curr->Description ? ToLowerW(curr->Description) : L"";
        bool isVirtual = (descLow.find(L"virtual") != std::wstring::npos ||
                          descLow.find(L"hyper-v") != std::wstring::npos ||
                          descLow.find(L"vmware") != std::wstring::npos ||
                          descLow.find(L"wsl") != std::wstring::npos ||
                          descLow.find(L"vbox") != std::wstring::npos);

        for (auto* ua = curr->FirstUnicastAddress; ua != nullptr; ua = ua->Next) {
            if (!ua->Address.lpSockaddr || ua->Address.lpSockaddr->sa_family != AF_INET) continue;
            auto* sin = reinterpret_cast<sockaddr_in*>(ua->Address.lpSockaddr);
            uint32_t ipHost = ntohl(sin->sin_addr.s_addr);
            uint8_t b0 = static_cast<uint8_t>((ipHost >> 24) & 0xFF);
            uint8_t b1 = static_cast<uint8_t>((ipHost >> 16) & 0xFF);
            bool isPrivate = (b0 == 192 && b1 == 168) ||
                             (b0 == 10) ||
                             (b0 == 172 && b1 >= 16 && b1 <= 31);
            if (!isPrivate) continue;

            wchar_t ipStr[32]{};
            swprintf_s(ipStr, L"%u.%u.%u.%u", b0, b1,
                       static_cast<unsigned>((ipHost >> 8) & 0xFF),
                       static_cast<unsigned>(ipHost & 0xFF));
            if (!isVirtual) return ipStr;
            if (fallbackPrivate.empty()) fallbackPrivate = ipStr;
        }
    }
    return fallbackPrivate.empty() ? L"127.0.0.1" : fallbackPrivate;
}

std::wstring DevServerQrAndPortEngine::BuildLanUrl(uint16_t port, const std::wstring& localUrl) {
    std::wstring lanIp = DetectLocalLanIpv4();
    std::wstring suffix;
    if (!localUrl.empty()) {
        size_t schemeEnd = localUrl.find(L"://");
        size_t pathPos = (schemeEnd != std::wstring::npos)
            ? localUrl.find(L'/', schemeEnd + 3)
            : localUrl.find(L'/');
        if (pathPos != std::wstring::npos) suffix = localUrl.substr(pathPos);
    }
    return L"http://" + lanIp + L":" + std::to_wstring(port) + suffix;
}

uint32_t DevServerQrAndPortEngine::FindListeningPidOnPort(uint16_t port) {
    if (port == 0) return 0;
    DWORD size = 0;
    GetExtendedTcpTable(nullptr, &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_LISTENER, 0);
    if (size == 0) return 0;

    std::vector<uint8_t> tableBuf(size);
    if (GetExtendedTcpTable(tableBuf.data(), &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_LISTENER, 0) == NO_ERROR) {
        const auto* tbl = reinterpret_cast<const MIB_TCPTABLE_OWNER_PID*>(tableBuf.data());
        for (DWORD i = 0; i < tbl->dwNumEntries; ++i) {
            uint16_t p = ntohs(static_cast<u_short>(tbl->table[i].dwLocalPort));
            if (p == port && tbl->table[i].dwOwningPid > 4) {
                return static_cast<uint32_t>(tbl->table[i].dwOwningPid);
            }
        }
    }

    // Also check IPv6 listeners (`::` / `::1` used by Next.js / Vite on Windows!)
    DWORD size6 = 0;
    GetExtendedTcpTable(nullptr, &size6, FALSE, AF_INET6, TCP_TABLE_OWNER_PID_LISTENER, 0);
    if (size6 > 0) {
        std::vector<uint8_t> tableBuf6(size6);
        if (GetExtendedTcpTable(tableBuf6.data(), &size6, FALSE, AF_INET6, TCP_TABLE_OWNER_PID_LISTENER, 0) == NO_ERROR) {
            const auto* tbl6 = reinterpret_cast<const MIB_TCP6TABLE_OWNER_PID*>(tableBuf6.data());
            for (DWORD i = 0; i < tbl6->dwNumEntries; ++i) {
                uint16_t p = ntohs(static_cast<u_short>(tbl6->table[i].dwLocalPort));
                if (p == port && tbl6->table[i].dwOwningPid > 4) {
                    return static_cast<uint32_t>(tbl6->table[i].dwOwningPid);
                }
            }
        }
    }
    return 0;
}

bool DevServerQrAndPortEngine::FreeListeningPort(uint16_t port) {
    uint32_t pid = FindListeningPidOnPort(port);
    if (pid == 0 || pid == GetCurrentProcessId()) return false;
    HANDLE hProc = OpenProcess(PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return false;
    BOOL ok = TerminateProcess(hProc, 1);
    CloseHandle(hProc);
    return ok != FALSE;
}

// =============================================================================
// #9 Multi-File Search & Replace Staging Preview + Atomic Workspace Undo
// =============================================================================

std::vector<StagedReplaceFile> MultiFileReplaceStagingEngine::BuildPreview(
    const std::wstring& workspaceRoot,
    const std::unordered_map<std::wstring, std::wstring>& openBufferTextsByNormPath,
    const std::wstring& searchQuery,
    const std::wstring& replaceQuery,
    bool matchCase,
    bool wholeWord,
    bool useRegex) {
    std::vector<StagedReplaceFile> results;
    if (workspaceRoot.empty() || searchQuery.empty()) return results;

    std::error_code ec;
    fs::path root(workspaceRoot);
    if (!fs::exists(root, ec) || !fs::is_directory(root, ec)) return results;

    std::wregex compiledRe;
    if (useRegex) {
        try {
            auto flags = std::regex_constants::ECMAScript;
            if (!matchCase) flags |= std::regex_constants::icase;
            compiledRe = std::wregex(searchQuery, flags);
        } catch (...) {
            return results;
        }
    }

    const std::wstring qCmp = matchCase ? searchQuery : ToLowerW(searchQuery);
    auto isWordChar = [](wchar_t ch) { return iswalnum(ch) || ch == L'_' || ch == L'$'; };

    auto scanContent = [&](const std::wstring& fullPath, const std::wstring& dispPath, const std::wstring& content) {
        StagedReplaceFile srf;
        srf.filePath = fullPath;
        srf.displayPath = dispPath;

        std::wistringstream iss(content);
        std::wstring ln;
        size_t line0 = 0;
        while (std::getline(iss, ln)) {
            if (!ln.empty() && ln.back() == L'\r') ln.pop_back();
            if (useRegex) {
                try {
                    auto begin = std::wsregex_iterator(ln.begin(), ln.end(), compiledRe);
                    auto end = std::wsregex_iterator();
                    for (auto rit = begin; rit != end; ++rit) {
                        const auto& m = *rit;
                        if (m.length() == 0) continue;
                        size_t pos = static_cast<size_t>(m.position());
                        size_t len = static_cast<size_t>(m.length());
                        if (wholeWord) {
                            bool bOk = (pos == 0 || !isWordChar(ln[pos - 1]));
                            bool aOk = (pos + len >= ln.size() || !isWordChar(ln[pos + len]));
                            if (!bOk || !aOk) continue;
                        }
                        std::wstring expanded = m.format(replaceQuery);
                        std::wstring preview = ln;
                        preview.replace(pos, len, expanded);
                        srf.matches.push_back({ line0, pos, len, ln, std::move(expanded), std::move(preview), true });
                        if (srf.matches.size() >= 200) break;
                    }
                } catch (...) {}
            } else {
                std::wstring hay = matchCase ? ln : ToLowerW(ln);
                size_t pos = 0;
                while ((pos = hay.find(qCmp, pos)) != std::wstring::npos) {
                    size_t len = searchQuery.size();
                    bool ok = true;
                    if (wholeWord) {
                        bool bOk = (pos == 0 || !isWordChar(ln[pos - 1]));
                        bool aOk = (pos + len >= ln.size() || !isWordChar(ln[pos + len]));
                        ok = bOk && aOk;
                    }
                    if (ok) {
                        std::wstring preview = ln;
                        preview.replace(pos, len, replaceQuery);
                        srf.matches.push_back({ line0, pos, len, ln, replaceQuery, std::move(preview), true });
                        if (srf.matches.size() >= 200) break;
                    }
                    pos += (std::max<size_t>)(1, len);
                }
            }
            if (srf.matches.size() >= 200) break;
            ++line0;
        }
        if (!srf.matches.empty()) {
            results.push_back(std::move(srf));
        }
    };

    constexpr size_t kMaxScannedFiles = 2000;
    size_t scanned = 0;
    fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec);
    const fs::recursive_directory_iterator endIt;

    while (!ec && it != endIt && scanned < kMaxScannedFiles && results.size() < 250) {
        const auto& entry = *it;
        if (entry.is_directory(ec)) {
            if (ShouldSkipWorkspaceDir(ToLowerW(entry.path().filename().wstring()))) {
                it.disable_recursion_pending();
            }
            it.increment(ec);
            continue;
        }
        if (ec || !entry.is_regular_file(ec)) {
            ec.clear();
            it.increment(ec);
            continue;
        }

        const std::wstring fullPath = entry.path().wstring();
        const std::wstring norm = NormalizePathKey(fullPath);
        fs::path rel = fs::relative(entry.path(), root, ec);
        std::wstring disp = (!ec && !rel.empty()) ? rel.generic_wstring() : entry.path().filename().wstring();

        auto openIt = openBufferTextsByNormPath.find(norm);
        if (openIt != openBufferTextsByNormPath.end()) {
            ++scanned;
            scanContent(fullPath, disp, openIt->second);
        } else {
            std::wstring diskText;
            if (ReadUtf8FileToWide(entry.path(), diskText, 512 * 1024)) {
                ++scanned;
                scanContent(fullPath, disp, diskText);
            }
        }
        it.increment(ec);
    }

    std::sort(results.begin(), results.end(), [](const StagedReplaceFile& a, const StagedReplaceFile& b) {
        return _wcsicmp(a.displayPath.c_str(), b.displayPath.c_str()) < 0;
    });
    return results;
}

std::unordered_map<std::wstring, std::wstring> MultiFileReplaceStagingEngine::ComputeAppliedFileTexts(
    const std::vector<StagedReplaceFile>& stagedFiles,
    const std::unordered_map<std::wstring, std::wstring>& openBufferTextsByNormPath,
    WorkspaceReplaceUndoBatch& outUndoBatch) {
    outUndoBatch.files.clear();
    std::unordered_map<std::wstring, std::wstring> updatedByFullPath;
    size_t totalAppliedMatches = 0;

    for (const auto& sf : stagedFiles) {
        if (!sf.enabled || sf.matches.empty()) continue;

        bool hasEnabledMatch = false;
        for (const auto& m : sf.matches) {
            if (m.enabled) { hasEnabledMatch = true; break; }
        }
        if (!hasEnabledMatch) continue;

        const std::wstring norm = NormalizePathKey(sf.filePath);
        std::wstring origText;
        bool wasOpen = false;
        auto openIt = openBufferTextsByNormPath.find(norm);
        if (openIt != openBufferTextsByNormPath.end()) {
            origText = openIt->second;
            wasOpen = true;
        } else if (!ReadUtf8FileToWide(fs::path(sf.filePath), origText, 1024 * 1024)) {
            continue;
        }

        const bool useCrLf = (origText.find(L"\r\n") != std::wstring::npos);
        const bool trailingNl = (!origText.empty() && (origText.back() == L'\n' || origText.back() == L'\r'));

        std::vector<std::wstring> lines;
        {
            std::wistringstream iss(origText);
            std::wstring ln;
            while (std::getline(iss, ln)) {
                if (!ln.empty() && ln.back() == L'\r') ln.pop_back();
                lines.push_back(std::move(ln));
            }
        }

        // Apply enabled matches per line in reverse column order so offsets stay exact!
        std::unordered_map<size_t, std::vector<const StagedReplaceMatch*>> byLine;
        for (const auto& m : sf.matches) {
            if (m.enabled) byLine[m.line0].push_back(&m);
        }

        bool fileChanged = false;
        for (auto& [lineIdx, lineMatches] : byLine) {
            if (lineIdx >= lines.size()) continue;
            std::sort(lineMatches.begin(), lineMatches.end(), [](const StagedReplaceMatch* a, const StagedReplaceMatch* b) {
                return a->col0 > b->col0;
            });
            std::wstring& targetLn = lines[lineIdx];
            for (const auto* pm : lineMatches) {
                if (pm->col0 + pm->matchLen <= targetLn.size()) {
                    targetLn.replace(pm->col0, pm->matchLen, pm->expandedReplacement);
                    ++totalAppliedMatches;
                    fileChanged = true;
                }
            }
        }

        if (fileChanged) {
            outUndoBatch.files.push_back({ sf.filePath, origText, wasOpen });
            const std::wstring sep = useCrLf ? L"\r\n" : L"\n";
            std::wstring rebuilt;
            for (size_t i = 0; i < lines.size(); ++i) {
                if (i > 0) rebuilt += sep;
                rebuilt += lines[i];
            }
            if (trailingNl) rebuilt += sep;
            updatedByFullPath[sf.filePath] = std::move(rebuilt);
        }
    }

    if (!outUndoBatch.files.empty()) {
        outUndoBatch.summaryLabel = L"Replaced " + std::to_wstring(totalAppliedMatches) +
                                    L" match(es) across " + std::to_wstring(outUndoBatch.files.size()) + L" file(s)";
    }
    return updatedByFullPath;
}

// =============================================================================
// #10 Smart Shift+Drag Imports & Cross-Tab Auto-Import Carry-Over on Paste
// =============================================================================

std::vector<ExtractedImportSymbol> PasteImportCarryOverEngine::ExtractFileImports(
    const std::wstring& filePath,
    const Buffer& buffer) {
    std::vector<ExtractedImportSymbol> out;
    std::wstring ext = ToLowerW(fs::path(filePath).extension().wstring());
    const size_t limit = (std::min<size_t>)(buffer.GetLineCount(), 120);

    if (ext == L".ts" || ext == L".tsx" || ext == L".js" || ext == L".jsx" || ext == L".mjs") {
        // Parse single-line & multi-line ES imports at top of file
        std::wstring accum;
        for (size_t l = 0; l < limit; ++l) {
            std::wstring ln = TrimW(buffer.GetLine(l));
            if (ln.empty() || ln.rfind(L"//", 0) == 0 || ln.rfind(L"/*", 0) == 0 || ln.rfind(L"*", 0) == 0) continue;
            if (ln == L"\"use client\";" || ln == L"'use client';" || ln == L"\"use server\";" || ln == L"'use server';") continue;
            if (accum.empty() && ln.rfind(L"import ", 0) != 0 && ln.rfind(L"import{", 0) != 0) {
                if (l > 25) break;
                continue;
            }
            accum += (accum.empty() ? L"" : L" ") + ln;
            if (ln.find(L"from ") == std::wstring::npos && ln.find(L';') == std::wstring::npos) {
                continue;
            }

            size_t fromPos = accum.rfind(L"from");
            if (fromPos != std::wstring::npos) {
                size_t q1 = accum.find_first_of(L"\"'", fromPos + 4);
                size_t q2 = (q1 != std::wstring::npos) ? accum.find(accum[q1], q1 + 1) : std::wstring::npos;
                if (q1 != std::wstring::npos && q2 != std::wstring::npos) {
                    std::wstring modSpec = accum.substr(q1 + 1, q2 - q1 - 1);
                    std::wstring clause = TrimW(accum.substr(6, fromPos - 6));
                    bool topTypeOnly = false;
                    if (clause.rfind(L"type ", 0) == 0) {
                        topTypeOnly = true;
                        clause = TrimW(clause.substr(5));
                    }

                    // Named `{ a, b as c, type T }`
                    size_t b1 = clause.find(L'{');
                    size_t b2 = (b1 != std::wstring::npos) ? clause.find(L'}', b1 + 1) : std::wstring::npos;
                    if (b1 != std::wstring::npos && b2 != std::wstring::npos) {
                        std::wstring prefix = TrimW(clause.substr(0, b1));
                        if (!prefix.empty() && prefix.back() == L',') prefix.pop_back();
                        prefix = TrimW(prefix);
                        if (!prefix.empty()) {
                            out.push_back({ prefix, L"default", modSpec, true, false, topTypeOnly });
                        }

                        std::wstring named = clause.substr(b1 + 1, b2 - b1 - 1);
                        std::wistringstream ss(named);
                        std::wstring item;
                        while (std::getline(ss, item, L',')) {
                            item = TrimW(item);
                            if (item.empty()) continue;
                            bool itemType = topTypeOnly;
                            if (item.rfind(L"type ", 0) == 0) {
                                itemType = true;
                                item = TrimW(item.substr(5));
                            }
                            size_t asPos = item.find(L" as ");
                            if (asPos != std::wstring::npos) {
                                std::wstring orig = TrimW(item.substr(0, asPos));
                                std::wstring loc  = TrimW(item.substr(asPos + 4));
                                if (!loc.empty()) out.push_back({ loc, orig, modSpec, false, false, itemType });
                            } else {
                                out.push_back({ item, item, modSpec, false, false, itemType });
                            }
                        }
                    } else if (clause.rfind(L"* as ", 0) == 0) {
                        std::wstring ns = TrimW(clause.substr(5));
                        if (!ns.empty()) out.push_back({ ns, L"*", modSpec, false, true, topTypeOnly });
                    } else if (!clause.empty()) {
                        out.push_back({ clause, L"default", modSpec, true, false, topTypeOnly });
                    }
                }
            }
            accum.clear();
        }
    } else if (ext == L".py") {
        static const std::wregex pyFromRe(LR"(^\s*from\s+([A-Za-z0-9_.]+)\s+import\s+(.+)$)");
        static const std::wregex pyImpRe(LR"(^\s*import\s+([A-Za-z0-9_.]+)(?:\s+as\s+([A-Za-z0-9_]+))?\s*$)");
        for (size_t l = 0; l < limit; ++l) {
            std::wstring ln = TrimW(buffer.GetLine(l));
            std::wsmatch m;
            if (std::regex_match(ln, m, pyFromRe) && m.size() >= 3) {
                std::wstring mod = m[1].str();
                std::wistringstream ss(m[2].str());
                std::wstring item;
                while (std::getline(ss, item, L',')) {
                    item = TrimW(item);
                    if (item.empty() || item == L"(" || item == L")") continue;
                    size_t asPos = item.find(L" as ");
                    if (asPos != std::wstring::npos) {
                        out.push_back({ TrimW(item.substr(asPos + 4)), TrimW(item.substr(0, asPos)), mod, false, false, false });
                    } else {
                        out.push_back({ item, item, mod, false, false, false });
                    }
                }
            } else if (std::regex_match(ln, m, pyImpRe) && m.size() >= 2) {
                std::wstring mod = m[1].str();
                std::wstring loc = (m.size() >= 3 && m[2].matched) ? m[2].str() : mod;
                out.push_back({ loc, mod, mod, true, false, false });
            }
        }
    }
    return out;
}

MissingPasteImportSuggestion PasteImportCarryOverEngine::AnalyzePastedCode(
    const std::wstring& pastedText,
    const std::wstring& sourceFilePath,
    const std::vector<ExtractedImportSymbol>& sourceImports,
    const std::wstring& targetFilePath,
    const Buffer& targetBuffer) {
    MissingPasteImportSuggestion sug;
    if (pastedText.empty() || sourceImports.empty() || targetFilePath.empty()) return sug;
    if (NormalizePathKey(sourceFilePath) == NormalizePathKey(targetFilePath)) return sug;

    const std::wstring srcExt = ToLowerW(fs::path(sourceFilePath).extension().wstring());
    const std::wstring dstExt = ToLowerW(fs::path(targetFilePath).extension().wstring());
    auto isJsFamily = [](const std::wstring& e) {
        return e == L".ts" || e == L".tsx" || e == L".js" || e == L".jsx" || e == L".mjs";
    };
    const bool bothJs = isJsFamily(srcExt) && isJsFamily(dstExt);
    const bool bothPy = (srcExt == L".py" && dstExt == L".py");
    if (!bothJs && !bothPy) return sug;

    // Collect identifiers present in pastedText
    std::unordered_set<std::wstring> pastedIdents;
    for (size_t i = 0; i < pastedText.size();) {
        if (iswalpha(pastedText[i]) || pastedText[i] == L'_' || pastedText[i] == L'$') {
            size_t s = i++;
            while (i < pastedText.size() && (iswalnum(pastedText[i]) || pastedText[i] == L'_' || pastedText[i] == L'$')) ++i;
            pastedIdents.insert(pastedText.substr(s, i - s));
        } else {
            ++i;
        }
    }
    if (pastedIdents.empty()) return sug;

    // Collect already-imported or locally-declared identifiers in targetBuffer
    std::unordered_set<std::wstring> existingInTarget;
    for (const auto& ex : ExtractFileImports(targetFilePath, targetBuffer)) {
        existingInTarget.insert(ex.localName);
    }
    std::wstring targetFull = targetBuffer.GetText();
    for (const auto& imp : sourceImports) {
        if (pastedIdents.count(imp.localName) == 0 || existingInTarget.count(imp.localName) > 0) continue;
        // Skip if target file already declares `function <name>` / `const <name>` / `class <name>` / `def <name>`
        if (targetFull.find(L"function " + imp.localName) != std::wstring::npos ||
            targetFull.find(L"const " + imp.localName) != std::wstring::npos ||
            targetFull.find(L"class " + imp.localName) != std::wstring::npos ||
            targetFull.find(L"interface " + imp.localName) != std::wstring::npos ||
            targetFull.find(L"type " + imp.localName) != std::wstring::npos ||
            targetFull.find(L"def " + imp.localName) != std::wstring::npos) {
            continue;
        }
        existingInTarget.insert(imp.localName);
        sug.symbolNames.push_back(imp.localName);

        // Rewrite relative module specifier (`./...` or `../...`) relative to `targetFilePath`!
        std::wstring rewrittenMod = imp.moduleSpec;
        if (bothJs && (imp.moduleSpec.rfind(L"./", 0) == 0 || imp.moduleSpec.rfind(L"../", 0) == 0) && !sourceFilePath.empty()) {
            std::error_code ec;
            fs::path absMod = fs::weakly_canonical(fs::path(sourceFilePath).parent_path() / imp.moduleSpec, ec);
            if (!ec) {
                rewrittenMod = SmartImportHelper::ComputeRelativePath(targetFilePath, absMod.wstring());
            }
        }

        if (bothJs) {
            std::wstring stmt;
            if (imp.isDefault) {
                stmt = L"import " + std::wstring(imp.isTypeOnly ? L"type " : L"") + imp.localName + L" from \"" + rewrittenMod + L"\";";
            } else if (imp.isNamespace) {
                stmt = L"import * as " + imp.localName + L" from \"" + rewrittenMod + L"\";";
            } else {
                std::wstring specItem = (imp.isTypeOnly ? L"type " : L"") +
                    ((imp.importedName != imp.localName) ? (imp.importedName + L" as " + imp.localName) : imp.localName);
                stmt = L"import { " + specItem + L" } from \"" + rewrittenMod + L"\";";
            }
            sug.importLinesToInsert.push_back(std::move(stmt));
        } else if (bothPy) {
            if (imp.isDefault) {
                sug.importLinesToInsert.push_back(
                    imp.importedName == imp.localName
                        ? (L"import " + imp.importedName)
                        : (L"import " + imp.importedName + L" as " + imp.localName));
            } else {
                sug.importLinesToInsert.push_back(
                    L"from " + imp.moduleSpec + L" import " +
                    ((imp.importedName != imp.localName) ? (imp.importedName + L" as " + imp.localName) : imp.localName));
            }
        }
    }

    // Find insertion line right below `"use client"` / existing top imports
    size_t insertLine = 0;
    const size_t scanMax = (std::min<size_t>)(targetBuffer.GetLineCount(), 60);
    for (size_t l = 0; l < scanMax; ++l) {
        std::wstring t = TrimW(targetBuffer.GetLine(l));
        if (t == L"\"use client\";" || t == L"'use client';" || t == L"\"use server\";" || t == L"'use server';" ||
            t.rfind(L"import ", 0) == 0 || t.rfind(L"from ", 0) == 0) {
            insertLine = l + 1;
        }
    }
    sug.insertAtLine0 = insertLine;
    return sug;
}

std::wstring PasteImportCarryOverEngine::BuildShiftDropSnippet(
    const std::wstring& targetFilePath,
    const std::wstring& droppedFilePath,
    const Buffer& targetBuffer,
    size_t dropLine,
    size_t dropCol) {
    (void)dropCol;
    if (droppedFilePath.empty()) return {};

    const std::wstring targetExt = ToLowerW(fs::path(targetFilePath).extension().wstring());
    const std::wstring srcExt    = ToLowerW(fs::path(droppedFilePath).extension().wstring());
    const bool isJsxTarget = (targetExt == L".jsx" || targetExt == L".tsx");
    const bool isImgSrc = (srcExt == L".png" || srcExt == L".jpg" || srcExt == L".jpeg" ||
                           srcExt == L".webp" || srcExt == L".gif" || srcExt == L".svg" || srcExt == L".ico");

    // When Shift-dropping an image inside JSX return markup (after `return (`), emit `<img src="..." alt="..." />`!
    if (isJsxTarget && isImgSrc && dropLine > 0 && dropLine < targetBuffer.GetLineCount()) {
        bool seenReturnMarkup = false;
        for (size_t l = (dropLine > 40 ? dropLine - 40 : 0); l <= dropLine; ++l) {
            const auto& ln = targetBuffer.GetLine(l);
            if (ln.find(L"return") != std::wstring::npos || ln.find(L"<div") != std::wstring::npos || ln.find(L"<main") != std::wstring::npos) {
                seenReturnMarkup = true;
                break;
            }
        }
        if (seenReturnMarkup) {
            std::wstring rel = SmartImportHelper::ComputeRelativePath(targetFilePath, droppedFilePath);
            std::wstring stem = fs::path(droppedFilePath).stem().wstring();
            return L"<img src=\"" + rel + L"\" alt=\"" + stem + L"\" />";
        }
    }

    return SmartImportHelper::Generate(targetFilePath, droppedFilePath);
}

// =============================================================================
// #11 Selection-Scoped Local History Scrubber ("Time Travel for One Function")
// =============================================================================

std::vector<SelectionHistoryEntry> SelectionHistoryEngine::CollectSelectionHistory(
    const std::wstring& workspaceRoot,
    const std::wstring& filePath,
    const Buffer& currentBuffer,
    size_t selStartLine0,
    size_t selEndLine0,
    const std::wstring& customTimelineRoot) {
    std::vector<SelectionHistoryEntry> history;
    if (currentBuffer.GetLineCount() == 0) return history;

    if (selStartLine0 > selEndLine0) std::swap(selStartLine0, selEndLine0);
    selEndLine0 = (std::min)(selEndLine0, currentBuffer.GetLineCount() - 1);

    auto extractSlice = [](const std::vector<std::wstring>& allLines, size_t s0, size_t e0) -> std::vector<std::wstring> {
        std::vector<std::wstring> out;
        if (allLines.empty() || s0 >= allLines.size()) return out;
        size_t clampedEnd = (std::min)(e0, allLines.size() - 1);
        for (size_t i = s0; i <= clampedEnd; ++i) out.push_back(allLines[i]);
        return out;
    };

    auto splitLines = [](const std::wstring& text) -> std::vector<std::wstring> {
        std::vector<std::wstring> out;
        std::wistringstream iss(text);
        std::wstring ln;
        while (std::getline(iss, ln)) {
            if (!ln.empty() && ln.back() == L'\r') ln.pop_back();
            out.push_back(std::move(ln));
        }
        return out;
    };

    // 1. Collect chronological snapshots from Phide's out-of-workspace LocalTimeline
    if (!filePath.empty()) {
        std::wstring effRoot = workspaceRoot.empty()
            ? fs::path(filePath).parent_path().wstring()
            : workspaceRoot;
        auto snaps = app::LocalTimeline::ListSnapshots(effRoot, filePath, customTimelineRoot);
        // `ListSnapshots` returns newest-first -> iterate oldest-to-newest so scrubber reads left-to-right!
        std::reverse(snaps.begin(), snaps.end());

        std::vector<std::wstring> prevSlice;
        bool hasPrev = false;
        for (const auto& sn : snaps) {
            std::string rawBytes;
            if (!app::LocalTimeline::LoadSnapshotContent(sn.snapshotPath, rawBytes)) continue;
            auto allLines = splitLines(Utf8ToWide(rawBytes));
            auto slice = extractSlice(allLines, selStartLine0, selEndLine0);
            if (hasPrev && slice == prevSlice) continue; // Only include revisions that actually modified these lines!

            SelectionHistoryEntry entry;
            entry.label = L"Saved " + sn.displayTime;
            entry.sourceKind = L"Local Save";
            entry.startLine0 = selStartLine0;
            entry.endLine0 = selEndLine0;
            if (hasPrev) {
                entry.addedLines = static_cast<int>(slice.size()) > static_cast<int>(prevSlice.size())
                    ? static_cast<int>(slice.size() - prevSlice.size()) : 1;
                entry.removedLines = static_cast<int>(prevSlice.size()) > static_cast<int>(slice.size())
                    ? static_cast<int>(prevSlice.size() - slice.size()) : 1;
            }
            prevSlice = slice;
            hasPrev = true;
            entry.sliceLines = std::move(slice);
            history.push_back(std::move(entry));
        }
    }

    // 1b. Git commit fallback if LocalTimeline has no prior revisions for this file
    if (history.empty() && !filePath.empty()) {
        std::error_code ec;
        fs::path fileP(filePath);
        fs::path gitCwd = !workspaceRoot.empty() ? fs::path(workspaceRoot) : fileP.parent_path();
        auto runGitCapture = [](const std::wstring& cmdLine, const std::wstring& cwd) -> std::string {
            SECURITY_ATTRIBUTES sa{ sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE };
            HANDLE hRead = nullptr, hWrite = nullptr;
            if (!CreatePipe(&hRead, &hWrite, &sa, 0)) return {};
            SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);
            STARTUPINFOW si{};
            si.cb = sizeof(si);
            si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
            si.wShowWindow = SW_HIDE;
            si.hStdOutput = hWrite;
            si.hStdError = hWrite;
            PROCESS_INFORMATION pi{};
            std::wstring mutableCmd = cmdLine;
            std::string out;
            if (CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                               cwd.empty() ? nullptr : cwd.c_str(), &si, &pi)) {
                CloseHandle(hWrite);
                hWrite = nullptr;
                char buf[4096];
                DWORD rd = 0;
                while (ReadFile(hRead, buf, sizeof(buf), &rd, nullptr) && rd > 0) {
                    out.append(buf, rd);
                    if (out.size() > 2 * 1024 * 1024) break;
                }
                WaitForSingleObject(pi.hProcess, 1500);
                CloseHandle(pi.hProcess);
                CloseHandle(pi.hThread);
            }
            if (hWrite) CloseHandle(hWrite);
            CloseHandle(hRead);
            return out;
        };

        std::string topOut = runGitCapture(L"git rev-parse --show-toplevel", gitCwd.wstring());
        while (!topOut.empty() && (topOut.back() == '\n' || topOut.back() == '\r')) topOut.pop_back();
        if (!topOut.empty() && topOut.rfind("fatal:", 0) != 0) {
            fs::path repoRoot(Utf8ToWide(topOut));
            fs::path relPath = fs::relative(fileP, repoRoot, ec);
            if (!ec && !relPath.empty() && relPath.wstring().rfind(L"..", 0) != 0) {
                std::wstring gitRel = relPath.generic_wstring();
                std::string logOut = runGitCapture(
                    L"git log -n 6 --format=%H|%ar -- \"" + gitRel + L"\"",
                    repoRoot.wstring());
                std::vector<std::pair<std::wstring, std::wstring>> commits;
                std::istringstream lss(logOut);
                std::string line;
                while (std::getline(lss, line)) {
                    if (!line.empty() && line.back() == '\r') line.pop_back();
                    auto bar = line.find('|');
                    if (bar != std::string::npos && bar >= 7) {
                        commits.emplace_back(Utf8ToWide(line.substr(0, bar)), Utf8ToWide(line.substr(bar + 1)));
                    }
                }
                // Iterate oldest-to-newest
                std::reverse(commits.begin(), commits.end());
                std::vector<std::wstring> prevSlice;
                bool hasPrev = false;
                for (const auto& [hash, relTime] : commits) {
                    std::string blob = runGitCapture(
                        L"git show \"" + hash + L":" + gitRel + L"\"",
                        repoRoot.wstring());
                    if (blob.empty() || blob.rfind("fatal:", 0) == 0) continue;
                    auto allLines = splitLines(Utf8ToWide(blob));
                    auto slice = extractSlice(allLines, selStartLine0, selEndLine0);
                    if (slice.empty() || (hasPrev && slice == prevSlice)) continue;

                    SelectionHistoryEntry entry;
                    entry.label = hash.substr(0, 7) + L" (" + relTime + L")";
                    entry.sourceKind = L"Git Commit";
                    entry.startLine0 = selStartLine0;
                    entry.endLine0 = selEndLine0;
                    if (hasPrev) {
                        entry.addedLines = static_cast<int>(slice.size()) > static_cast<int>(prevSlice.size())
                            ? static_cast<int>(slice.size() - prevSlice.size()) : 1;
                        entry.removedLines = static_cast<int>(prevSlice.size()) > static_cast<int>(slice.size())
                            ? static_cast<int>(prevSlice.size() - slice.size()) : 1;
                    }
                    prevSlice = slice;
                    hasPrev = true;
                    entry.sliceLines = std::move(slice);
                    history.push_back(std::move(entry));
                }
            }
        }
    }

    // 2. Append live Current Buffer state at the right end of the timeline scrubber
    std::vector<std::wstring> curSlice;
    for (size_t l = selStartLine0; l <= selEndLine0; ++l) {
        curSlice.push_back(currentBuffer.GetLine(l));
    }
    if (history.empty() || history.back().sliceLines != curSlice) {
        SelectionHistoryEntry cur;
        cur.label = L"Current Buffer (Live)";
        cur.sourceKind = L"Current";
        cur.startLine0 = selStartLine0;
        cur.endLine0 = selEndLine0;
        cur.sliceLines = std::move(curSlice);
        history.push_back(std::move(cur));
    }

    return history;
}

void SelectionHistoryEngine::RestoreSelectionSlice(
    Buffer& buffer,
    size_t selStartLine0,
    size_t selEndLine0,
    const std::vector<std::wstring>& replacementLines) {
    if (buffer.GetLineCount() == 0) return;
    if (selStartLine0 > selEndLine0) std::swap(selStartLine0, selEndLine0);
    selStartLine0 = (std::min)(selStartLine0, buffer.GetLineCount() - 1);
    selEndLine0   = (std::min)(selEndLine0, buffer.GetLineCount() - 1);

    buffer.PushUndo();
    buffer.ReplaceLineSlice(selStartLine0, selEndLine0 - selStartLine0 + 1, replacementLines);
    buffer.SetCursor(selStartLine0, 0);
}

// =============================================================================
// #12 Persistent Git-Safe Workspace Scratchpads & Named Layout Presets
// =============================================================================

std::wstring ScratchpadAndLayoutEngine::EnsureScratchpadDirectory(const std::wstring& workspaceRoot) {
    std::error_code ec;
    fs::path scratchDir;
    if (!workspaceRoot.empty() && fs::exists(workspaceRoot, ec)) {
        fs::path phideDir = fs::path(workspaceRoot) / L".phide";
        scratchDir = phideDir / L"scratch";
        fs::create_directories(scratchDir, ec);
        // Guarantee Git ignores everything inside `.phide/` without touching the user's root `.gitignore`!
        fs::path phideGitignore = phideDir / L".gitignore";
        if (!fs::exists(phideGitignore, ec)) {
            WriteWideFileUtf8Atomic(phideGitignore, L"# Created by Phide — keep local IDE state & scratchpads out of Git\n*\n");
        }
    } else {
        wchar_t localApp[MAX_PATH]{};
        DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", localApp, MAX_PATH);
        if (n == 0 || n >= MAX_PATH) GetEnvironmentVariableW(L"APPDATA", localApp, MAX_PATH);
        scratchDir = fs::path(localApp) / L"phide" / L"scratch";
        fs::create_directories(scratchDir, ec);
    }
    return scratchDir.wstring();
}

std::wstring ScratchpadAndLayoutEngine::CreateNextScratchpadFile(
    const std::wstring& workspaceRoot,
    const std::wstring& ext) {
    std::wstring cleanExt = ext.empty() ? L".tsx" : ext;
    if (cleanExt.front() != L'.') cleanExt = L"." + cleanExt;

    fs::path dir(EnsureScratchpadDirectory(workspaceRoot));
    std::error_code ec;
    for (int idx = 1; idx <= 999; ++idx) {
        fs::path cand = dir / (L"scratch-" + std::to_wstring(idx) + cleanExt);
        if (!fs::exists(cand, ec)) {
            std::wstring starter;
            std::wstring eLow = ToLowerW(cleanExt);
            if (eLow == L".sql") starter = L"-- Phide Scratchpad (Git-ignored in .phide/scratch/)\nSELECT 1;\n";
            else if (eLow == L".py") starter = L"# Phide Scratchpad (Git-ignored in .phide/scratch/)\n\n";
            else if (eLow == L".php") starter = L"<?php\n// Phide Scratchpad (Git-ignored in .phide/scratch/)\n\n";
            else if (eLow == L".md") starter = L"# Scratchpad Notes\n\n";
            else if (eLow == L".json") starter = L"{\n  \n}\n";
            else starter = L"// Phide Scratchpad (Git-ignored in .phide/scratch/)\n\n";
            WriteWideFileUtf8Atomic(cand, starter);
            return cand.wstring();
        }
    }
    return (dir / (L"scratch" + cleanExt)).wstring();
}

bool ScratchpadAndLayoutEngine::IsScratchpadPath(const std::wstring& filePath) {
    std::wstring low = NormalizePathKey(filePath);
    return low.find(L"\\.phide\\scratch\\") != std::wstring::npos ||
           low.find(L"\\phide\\scratch\\") != std::wstring::npos;
}

std::wstring ScratchpadAndLayoutEngine::SwitchScratchpadExtension(
    const std::wstring& scratchFilePath,
    const std::wstring& newExt) {
    if (!IsScratchpadPath(scratchFilePath) || newExt.empty()) return scratchFilePath;
    std::wstring cleanExt = (newExt.front() == L'.') ? newExt : (L"." + newExt);
    fs::path src(scratchFilePath);
    fs::path dst = src.parent_path() / (src.stem().wstring() + cleanExt);
    if (NormalizePathKey(src.wstring()) == NormalizePathKey(dst.wstring())) return scratchFilePath;

    std::error_code ec;
    int suffix = 2;
    while (fs::exists(dst, ec)) {
        dst = src.parent_path() / (src.stem().wstring() + L"-" + std::to_wstring(suffix++) + cleanExt);
    }
    if (MoveFileExW(src.c_str(), dst.c_str(), MOVEFILE_WRITE_THROUGH)) {
        return dst.wstring();
    }
    return scratchFilePath;
}

bool ScratchpadAndLayoutEngine::SaveCustomWorkspaceLayout(
    const std::wstring& workspaceRoot,
    const SavedLayoutMetrics& metrics) {
    if (workspaceRoot.empty()) return false;
    (void)EnsureScratchpadDirectory(workspaceRoot); // Ensures `.phide/.gitignore` exists too
    fs::path p = fs::path(workspaceRoot) / L".phide" / L"layout_preset.json";
    std::wostringstream oss;
    oss << L"{\n"
        << L"  \"drawerOpen\": " << (metrics.drawerOpen ? L"true" : L"false") << L",\n"
        << L"  \"drawerWidth\": " << metrics.drawerWidth << L",\n"
        << L"  \"bottomOpen\": " << (metrics.bottomOpen ? L"true" : L"false") << L",\n"
        << L"  \"bottomHeight\": " << static_cast<int>(metrics.bottomHeight) << L",\n"
        << L"  \"splitGroupCount\": " << metrics.splitGroupCount << L"\n"
        << L"}\n";
    return WriteWideFileUtf8Atomic(p, oss.str());
}

SavedLayoutMetrics ScratchpadAndLayoutEngine::LoadCustomWorkspaceLayout(const std::wstring& workspaceRoot) {
    SavedLayoutMetrics m;
    if (workspaceRoot.empty()) return m;
    std::wstring txt;
    if (!ReadUtf8FileToWide(fs::path(workspaceRoot) / L".phide" / L"layout_preset.json", txt, 16 * 1024)) {
        return m;
    }
    auto parseBool = [&](const wchar_t* key, bool defVal) -> bool {
        size_t kp = txt.find(key);
        if (kp == std::wstring::npos) return defVal;
        size_t colon = txt.find(L':', kp);
        if (colon == std::wstring::npos) return defVal;
        size_t tPos = txt.find(L"true", colon);
        size_t fPos = txt.find(L"false", colon);
        if (tPos != std::wstring::npos && (fPos == std::wstring::npos || tPos < fPos) && tPos - colon < 16) return true;
        if (fPos != std::wstring::npos && fPos - colon < 16) return false;
        return defVal;
    };
    auto parseInt = [&](const wchar_t* key, int defVal) -> int {
        size_t kp = txt.find(key);
        if (kp == std::wstring::npos) return defVal;
        size_t colon = txt.find(L':', kp);
        if (colon == std::wstring::npos) return defVal;
        size_t p = colon + 1;
        while (p < txt.size() && iswspace(txt[p])) ++p;
        if (p < txt.size() && (iswdigit(txt[p]) || txt[p] == L'-')) {
            return static_cast<int>(std::wcstol(txt.c_str() + p, nullptr, 10));
        }
        return defVal;
    };

    m.valid = true;
    m.drawerOpen = parseBool(L"\"drawerOpen\"", true);
    m.drawerWidth = (std::clamp)(parseInt(L"\"drawerWidth\"", 250), 160, 800);
    m.bottomOpen = parseBool(L"\"bottomOpen\"", false);
    m.bottomHeight = static_cast<float>((std::clamp)(parseInt(L"\"bottomHeight\"", 220), 100, 600));
    m.splitGroupCount = (std::clamp)(parseInt(L"\"splitGroupCount\"", 1), 1, 3);
    return m;
}

} // namespace phide::editor
