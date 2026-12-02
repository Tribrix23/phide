/**
 * @file IdePolishWave2Engines.cpp
 * @brief Deterministic implementations for Wave 2 IDE Polish & Power Tools.
 */

#include "phide/editor/IdePolishWave2Engines.hpp"
#include "phide/editor/TailwindHelper.hpp"

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>

namespace phide::editor {

namespace fs = std::filesystem;

namespace {

std::wstring ToLowerW(std::wstring s) {
    for (wchar_t& c : s) c = static_cast<wchar_t>(::towlower(c));
    return s;
}

std::wstring TrimW(const std::wstring& s) {
    size_t b = 0;
    while (b < s.size() && ::iswspace(s[b])) ++b;
    size_t e = s.size();
    while (e > b && ::iswspace(s[e - 1])) --e;
    return s.substr(b, e - b);
}

std::wstring Utf8ToWideLocal(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

D2D1_COLOR_F HslToRgbColor(float hDeg, float sPct, float lPct, float a = 1.0f) noexcept {
    float h = std::fmod(std::fmod(hDeg, 360.0f) + 360.0f, 360.0f) / 360.0f;
    float s = (std::clamp)(sPct / 100.0f, 0.0f, 1.0f);
    float l = (std::clamp)(lPct / 100.0f, 0.0f, 1.0f);
    auto hue2rgb = [](float p, float q, float t) -> float {
        if (t < 0.0f) t += 1.0f;
        if (t > 1.0f) t -= 1.0f;
        if (t < 1.0f / 6.0f) return p + (q - p) * 6.0f * t;
        if (t < 1.0f / 2.0f) return q;
        if (t < 2.0f / 3.0f) return p + (q - p) * (2.0f / 3.0f - t) * 6.0f;
        return p;
    };
    float r = l, g = l, b = l;
    if (s > 0.0001f) {
        float q = l < 0.5f ? l * (1.0f + s) : l + s - l * s;
        float p = 2.0f * l - q;
        r = hue2rgb(p, q, h + 1.0f / 3.0f);
        g = hue2rgb(p, q, h);
        b = hue2rgb(p, q, h - 1.0f / 3.0f);
    }
    return D2D1::ColorF(r, g, b, (std::clamp)(a, 0.0f, 1.0f));
}

bool TryParseCssNumberList(const std::wstring& s, std::vector<float>& outNums) {
    outNums.clear();
    size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && (::iswspace(s[i]) || s[i] == L',' || s[i] == L'/')) ++i;
        if (i >= s.size()) break;
        size_t j = i;
        if (s[j] == L'-' || s[j] == L'+') ++j;
        bool hasDigit = false;
        while (j < s.size() && (::iswdigit(s[j]) || s[j] == L'.')) {
            if (::iswdigit(s[j])) hasDigit = true;
            ++j;
        }
        if (!hasDigit) break;
        try {
            float v = std::stof(s.substr(i, j - i));
            if (j < s.size() && s[j] == L'%') {
                ++j;
            }
            outNums.push_back(v);
        } catch (...) {
            break;
        }
        i = j;
    }
    return !outNums.empty();
}

} // namespace

// =============================================================================
// #5 DiffIntraLineEngine
// =============================================================================

IntraLineDiffSpans DiffIntraLineEngine::Compute(
    const std::wstring& leftLine,
    const std::wstring& rightLine) noexcept {
    IntraLineDiffSpans out;
    if (leftLine == rightLine) return out;
    const size_t nL = leftLine.size();
    const size_t nR = rightLine.size();
    const size_t minN = (std::min)(nL, nR);

    size_t prefix = 0;
    while (prefix < minN && leftLine[prefix] == rightLine[prefix]) {
        ++prefix;
    }
    size_t suffix = 0;
    while (suffix < (nL - prefix) && suffix < (nR - prefix) &&
           leftLine[nL - 1 - suffix] == rightLine[nR - 1 - suffix]) {
        ++suffix;
    }
    out.leftStart = prefix;
    out.leftEnd = nL - suffix;
    out.rightStart = prefix;
    out.rightEnd = nR - suffix;
    out.hasDiff = (out.leftEnd > out.leftStart) || (out.rightEnd > out.rightStart);
    return out;
}

// =============================================================================
// #7 DiagnosticSuppressHelper
// =============================================================================

std::wstring DiagnosticSuppressHelper::BuildSuppressLine(
    const std::wstring& filePath,
    const std::wstring& targetLineText,
    const std::wstring& code,
    const std::wstring& message) {
    std::wstring indent;
    for (wchar_t ch : targetLineText) {
        if (ch == L' ' || ch == L'\t') indent.push_back(ch);
        else break;
    }
    std::wstring ext = ToLowerW(fs::path(filePath).extension().wstring());
    std::wstring cleanCode = TrimW(code);
    if (ext == L".py") {
        if (!cleanCode.empty()) return indent + L"# noqa: " + cleanCode;
        return indent + L"# type: ignore";
    }
    if (ext == L".css" || ext == L".scss" || ext == L".less") {
        if (!cleanCode.empty()) return indent + L"/* stylelint-disable-next-line " + cleanCode + L" */";
        return indent + L"/* stylelint-disable-next-line */";
    }
    if (ext == L".php") {
        if (!cleanCode.empty()) return indent + L"// @phpstan-ignore " + cleanCode;
        return indent + L"// @phpstan-ignore-next-line";
    }
    if (ext == L".ts" || ext == L".tsx" || ext == L".js" || ext == L".jsx" || ext == L".mjs" || ext == L".cjs") {
        if (cleanCode.find(L"react/") != std::wstring::npos || cleanCode.find(L"eslint") != std::wstring::npos ||
            cleanCode.find(L"-") != std::wstring::npos) {
            return indent + L"// eslint-disable-next-line " + cleanCode;
        }
        if (cleanCode.rfind(L"TS", 0) == 0 || message.find(L"Cannot find") != std::wstring::npos) {
            return indent + L"// @ts-expect-error " + (cleanCode.empty() ? L"suppressed" : cleanCode);
        }
        if (!cleanCode.empty()) return indent + L"// eslint-disable-next-line " + cleanCode;
        return indent + L"// @ts-expect-error";
    }
    if (ext == L".cpp" || ext == L".hpp" || ext == L".c" || ext == L".h") {
        return indent + L"// NOLINT" + (cleanCode.empty() ? L"" : (L"(" + cleanCode + L")"));
    }
    return indent + L"// ignore: " + cleanCode;
}

namespace {

bool LineMatchesSuppressDirective(const std::wstring& rawLine, bool isPrevLine, const std::wstring& cleanCodeLow) {
    const std::wstring low = ToLowerW(TrimW(rawLine));
    if (low.empty()) return false;

    auto matchesCodeOrBare = [&](const std::wstring& directive) -> bool {
        size_t pos = low.find(directive);
        if (pos == std::wstring::npos) return false;
        if (cleanCodeLow.empty()) return true;
        // Extract trailing text after directive; if bare (only comment end or whitespace), it suppresses any rule
        std::wstring tail = low.substr(pos + directive.size());
        // Strip trailing comment closers
        size_t endCmt = tail.find(L"*/");
        if (endCmt != std::wstring::npos) tail = tail.substr(0, endCmt);
        tail = TrimW(tail);
        if (tail.empty() || tail == L"suppressed") return true;
        return tail.find(cleanCodeLow) != std::wstring::npos;
    };

    if (isPrevLine) {
        if (matchesCodeOrBare(L"stylelint-disable-next-line")) return true;
        if (matchesCodeOrBare(L"eslint-disable-next-line")) return true;
        if (matchesCodeOrBare(L"@ts-expect-error")) return true;
        if (matchesCodeOrBare(L"@ts-ignore")) return true;
        if (matchesCodeOrBare(L"@phpstan-ignore-next-line")) return true;
        if (matchesCodeOrBare(L"@phpstan-ignore")) return true;
        if (matchesCodeOrBare(L"# noqa")) return true;
        if (matchesCodeOrBare(L"# type: ignore")) return true;
        if (matchesCodeOrBare(L"// nolint") || matchesCodeOrBare(L"/* nolint")) return true;
        if (matchesCodeOrBare(L"// ignore:")) return true;
        return false;
    }

    // Inline suppressions on the target line itself
    if (matchesCodeOrBare(L"stylelint-disable-line")) return true;
    if (matchesCodeOrBare(L"eslint-disable-line")) return true;
    if (matchesCodeOrBare(L"// @ts-expect-error") || matchesCodeOrBare(L"// @ts-ignore")) return true;
    if (matchesCodeOrBare(L"# noqa") || matchesCodeOrBare(L"# type: ignore")) return true;
    if (matchesCodeOrBare(L"// nolint") || matchesCodeOrBare(L"/* nolint")) return true;
    if (matchesCodeOrBare(L"// ignore:")) return true;
    return false;
}

bool IsPureSuppressCommentLine(const std::wstring& rawLine) {
    const std::wstring t = ToLowerW(TrimW(rawLine));
    if (t.empty()) return false;
    if (t.rfind(L"//", 0) != 0 && t.rfind(L"/*", 0) != 0 && t.rfind(L"#", 0) != 0) return false;
    return LineMatchesSuppressDirective(t, true, L"");
}

} // namespace

bool DiagnosticSuppressHelper::IsDiagnosticSuppressed(
    const Buffer& buffer,
    size_t line,
    const std::wstring& code,
    const std::wstring& /*message*/) {
    if (line >= buffer.GetLineCount()) return false;
    const std::wstring cleanCodeLow = ToLowerW(TrimW(code));

    if (LineMatchesSuppressDirective(buffer.GetLine(line), false, cleanCodeLow)) {
        return true;
    }

    // Walk up through consecutive suppression comment lines immediately preceding `line`
    size_t checkLine = line;
    int maxLookback = 5;
    while (checkLine > 0 && maxLookback-- > 0) {
        --checkLine;
        const std::wstring& prev = buffer.GetLine(checkLine);
        if (LineMatchesSuppressDirective(prev, true, cleanCodeLow)) {
            return true;
        }
        if (!IsPureSuppressCommentLine(prev)) {
            break;
        }
    }
    return false;
}

bool DiagnosticSuppressHelper::HasSuppressCommentAboveOrInline(
    const Buffer& buffer,
    size_t line,
    const std::wstring& code) {
    return IsDiagnosticSuppressed(buffer, line, code, L"");
}

// =============================================================================
// #8 CssTokenIndexEngine
// =============================================================================

bool CssTokenIndexEngine::TryParseCssColorValue(const std::wstring& rawVal, D2D1_COLOR_F& outColor) noexcept {
    std::wstring v = TrimW(rawVal);
    if (v.empty()) return false;
    // Strip trailing `!important`
    std::wstring low = ToLowerW(v);
    if (auto imp = low.find(L"!important"); imp != std::wstring::npos) {
        v = TrimW(v.substr(0, imp));
        low = ToLowerW(v);
    }

    if (low[0] == L'#') {
        std::wstring hex = low.substr(1);
        auto hexNibble = [](wchar_t c) -> int {
            if (c >= L'0' && c <= L'9') return c - L'0';
            if (c >= L'a' && c <= L'f') return 10 + (c - L'a');
            return -1;
        };
        if (hex.size() == 3 || hex.size() == 4) {
            int r = hexNibble(hex[0]), g = hexNibble(hex[1]), b = hexNibble(hex[2]);
            int a = (hex.size() == 4) ? hexNibble(hex[3]) : 15;
            if (r >= 0 && g >= 0 && b >= 0 && a >= 0) {
                outColor = D2D1::ColorF((r * 17) / 255.0f, (g * 17) / 255.0f, (b * 17) / 255.0f, (a * 17) / 255.0f);
                return true;
            }
        } else if (hex.size() == 6 || hex.size() == 8) {
            auto hexByte = [&](size_t idx) -> int {
                int hi = hexNibble(hex[idx]), lo = hexNibble(hex[idx + 1]);
                return (hi >= 0 && lo >= 0) ? ((hi << 4) | lo) : -1;
            };
            int r = hexByte(0), g = hexByte(2), b = hexByte(4);
            int a = (hex.size() == 8) ? hexByte(6) : 255;
            if (r >= 0 && g >= 0 && b >= 0 && a >= 0) {
                outColor = D2D1::ColorF(r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f);
                return true;
            }
        }
        return false;
    }

    if (low.rfind(L"rgb(", 0) == 0 || low.rfind(L"rgba(", 0) == 0) {
        size_t op = low.find(L'(');
        size_t cl = low.rfind(L')');
        if (op != std::wstring::npos && cl != std::wstring::npos && cl > op + 1) {
            std::vector<float> nums;
            if (TryParseCssNumberList(low.substr(op + 1, cl - op - 1), nums) && nums.size() >= 3) {
                float a = (nums.size() >= 4) ? (nums[3] > 1.0f ? nums[3] / 100.0f : nums[3]) : 1.0f;
                outColor = D2D1::ColorF(
                    (std::clamp)(nums[0] / 255.0f, 0.0f, 1.0f),
                    (std::clamp)(nums[1] / 255.0f, 0.0f, 1.0f),
                    (std::clamp)(nums[2] / 255.0f, 0.0f, 1.0f),
                    (std::clamp)(a, 0.0f, 1.0f));
                return true;
            }
        }
    }

    if (low.rfind(L"hsl(", 0) == 0 || low.rfind(L"hsla(", 0) == 0) {
        size_t op = low.find(L'(');
        size_t cl = low.rfind(L')');
        if (op != std::wstring::npos && cl != std::wstring::npos && cl > op + 1) {
            std::vector<float> nums;
            if (TryParseCssNumberList(low.substr(op + 1, cl - op - 1), nums) && nums.size() >= 3) {
                float a = (nums.size() >= 4) ? (nums[3] > 1.0f ? nums[3] / 100.0f : nums[3]) : 1.0f;
                outColor = HslToRgbColor(nums[0], nums[1], nums[2], a);
                return true;
            }
        }
    }

    // Tailwind CSS v3 triplet: e.g. `222.2 47.4% 11.2%`
    if (low.find(L'%') != std::wstring::npos && low.find(L'(') == std::wstring::npos) {
        std::vector<float> nums;
        if (TryParseCssNumberList(low, nums) && nums.size() >= 3) {
            outColor = HslToRgbColor(nums[0], nums[1], nums[2], 1.0f);
            return true;
        }
    }

    if (low == L"transparent") { outColor = D2D1::ColorF(0, 0, 0, 0); return true; }
    if (low == L"black") { outColor = D2D1::ColorF(0, 0, 0, 1); return true; }
    if (low == L"white") { outColor = D2D1::ColorF(1, 1, 1, 1); return true; }

    return false;
}

void CssTokenIndexEngine::IndexSingleFileInto(
    const std::wstring& filePath,
    const std::wstring& content,
    std::unordered_map<std::wstring, CssCustomPropertyEntry>& inOutMap) {
    if (content.empty()) return;
    bool inDarkBlock = false;
    int braceDepth = 0;
    int darkBlockDepth = -1;
    std::wstring selectorAccum;

    std::wistringstream iss(content);
    std::wstring line;
    size_t line0 = 0;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        std::wstring trimmed = TrimW(line);

        // Track selector blocks for `.dark` / `[data-theme="dark"]` / `prefers-color-scheme: dark`
        for (size_t i = 0; i < line.size(); ++i) {
            wchar_t ch = line[i];
            if (ch == L'{') {
                ++braceDepth;
                std::wstring lowSel = ToLowerW(selectorAccum);
                if (lowSel.find(L".dark") != std::wstring::npos ||
                    lowSel.find(L"data-theme=\"dark\"") != std::wstring::npos ||
                    lowSel.find(L"data-theme='dark'") != std::wstring::npos ||
                    lowSel.find(L"prefers-color-scheme: dark") != std::wstring::npos) {
                    inDarkBlock = true;
                    if (darkBlockDepth < 0) darkBlockDepth = braceDepth;
                }
                selectorAccum.clear();
            } else if (ch == L'}') {
                if (darkBlockDepth >= 0 && braceDepth <= darkBlockDepth) {
                    inDarkBlock = false;
                    darkBlockDepth = -1;
                }
                if (braceDepth > 0) --braceDepth;
                selectorAccum.clear();
            } else {
                selectorAccum.push_back(ch);
            }
        }

        // Parse `--token: value;` declarations
        if (trimmed.rfind(L"--", 0) == 0) {
            size_t colon = trimmed.find(L':');
            if (colon != std::wstring::npos && colon > 2) {
                std::wstring varName = TrimW(trimmed.substr(0, colon));
                if (varName.find(L' ') == std::wstring::npos) {
                    std::wstring rest = trimmed.substr(colon + 1);
                    if (auto semi = rest.find(L';'); semi != std::wstring::npos) {
                        rest = rest.substr(0, semi);
                    }
                    std::wstring val = TrimW(rest);
                    auto& entry = inOutMap[varName];
                    entry.name = varName;
                    D2D1_COLOR_F col{};
                    bool isCol = TryParseCssColorValue(val, col);
                    if (inDarkBlock) {
                        entry.darkRaw = val;
                        entry.darkFilePath = filePath;
                        entry.darkLine0 = line0;
                        if (isCol) { entry.hasDarkColor = true; entry.darkColor = col; }
                    } else {
                        entry.lightRaw = val;
                        entry.defFilePath = filePath;
                        entry.defLine0 = line0;
                        if (isCol) { entry.hasLightColor = true; entry.lightColor = col; }
                    }
                }
            }
        }
        ++line0;
    }
}

std::unordered_map<std::wstring, CssCustomPropertyEntry> CssTokenIndexEngine::IndexWorkspace(
    const std::wstring& workspaceRoot) {
    std::unordered_map<std::wstring, CssCustomPropertyEntry> out;
    if (workspaceRoot.empty()) return out;
    std::error_code ec;
    if (!fs::exists(workspaceRoot, ec)) return out;

    size_t filesScanned = 0;
    for (fs::recursive_directory_iterator it(workspaceRoot, fs::directory_options::skip_permission_denied, ec);
         it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) continue;
        const auto& p = it->path();
        if (it->is_directory(ec)) {
            std::wstring dn = ToLowerW(p.filename().wstring());
            if (dn == L"node_modules" || dn == L".git" || dn == L".next" || dn == L"dist" ||
                dn == L"build" || dn == L"bin" || dn == L".phide" || dn == L"vendor" || dn == L"__pycache__") {
                it.disable_recursion_pending();
            }
            continue;
        }
        if (!it->is_regular_file(ec)) continue;
        std::wstring ext = ToLowerW(p.extension().wstring());
        if (ext != L".css" && ext != L".scss") continue;
        if (fs::file_size(p, ec) > 512 * 1024) continue;

        std::ifstream ifs(p, std::ios::binary);
        if (!ifs) continue;
        std::string bytes((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        IndexSingleFileInto(p.wstring(), Utf8ToWideLocal(bytes), out);
        if (++filesScanned >= 64) break;
    }
    return out;
}

// =============================================================================
// #9 HttpFileEngine (`.http` / `.rest`)
// =============================================================================

bool HttpFileEngine::IsHttpFile(const std::wstring& filePath) noexcept {
    std::wstring ext = ToLowerW(fs::path(filePath).extension().wstring());
    return ext == L".http" || ext == L".rest";
}

std::vector<ParsedHttpRequest> HttpFileEngine::ParseBuffer(const Buffer& buffer) {
    std::vector<ParsedHttpRequest> out;
    const size_t n = buffer.GetLineCount();
    if (n == 0) return out;

    static const wchar_t* kMethods[] = { L"GET", L"POST", L"PUT", L"PATCH", L"DELETE", L"HEAD", L"OPTIONS" };
    auto isMethodLine = [&](const std::wstring& trimmed, std::wstring& outMethod, std::wstring& outUrl) -> bool {
        for (const wchar_t* m : kMethods) {
            size_t len = wcslen(m);
            if (trimmed.size() > len + 1 && _wcsnicmp(trimmed.c_str(), m, len) == 0 && ::iswspace(trimmed[len])) {
                outMethod = m;
                outUrl = TrimW(trimmed.substr(len + 1));
                // Strip trailing `HTTP/1.1` version token if present
                if (auto hPos = outUrl.rfind(L" HTTP/"); hPos != std::wstring::npos) {
                    outUrl = TrimW(outUrl.substr(0, hPos));
                }
                return !outUrl.empty();
            }
        }
        return false;
    };

    size_t i = 0;
    size_t blockIdx = 0;
    std::unordered_map<std::wstring, std::wstring> fileVars;
    while (i < n) {
        std::wstring pendingTitle;
        while (i < n) {
            std::wstring tr = TrimW(buffer.GetLine(i));
            if (tr.rfind(L"###", 0) == 0) {
                pendingTitle = TrimW(tr.substr(3));
                ++i;
                continue;
            }
            if (!tr.empty() && tr[0] == L'@') {
                size_t eqPos = tr.find(L'=', 1);
                if (eqPos != std::wstring::npos) {
                    std::wstring k = TrimW(tr.substr(1, eqPos - 1));
                    std::wstring v = TrimW(tr.substr(eqPos + 1));
                    if (!k.empty()) fileVars[k] = v;
                }
                ++i;
                continue;
            }
            if (tr.empty() || tr[0] == L'#' || tr.rfind(L"//", 0) == 0) {
                ++i;
                continue;
            }
            break;
        }
        if (i >= n) break;

        std::wstring firstTrim = TrimW(buffer.GetLine(i));
        std::wstring method, url;
        if (!isMethodLine(firstTrim, method, url)) {
            ++i;
            continue;
        }

        ParsedHttpRequest req;
        req.blockIndex = blockIdx++;
        req.codeLensLine0 = i;
        req.title = pendingTitle;
        req.method = method;
        req.rawUrl = url;
        req.rawBlockText = buffer.GetLine(i);
        req.fileVars = fileVars;
        ++i;

        // Parse headers until blank line or `###`
        bool inBody = false;
        while (i < n) {
            const std::wstring& raw = buffer.GetLine(i);
            std::wstring tr = TrimW(raw);
            if (tr.rfind(L"###", 0) == 0) break;
            if (!inBody) {
                if (tr.empty()) {
                    inBody = true;
                    ++i;
                    continue;
                }
                if (tr[0] == L'#' || tr.rfind(L"//", 0) == 0) {
                    ++i;
                    continue;
                }
                size_t colPos = tr.find(L':');
                if (colPos != std::wstring::npos && colPos > 0) {
                    req.headers.push_back({ TrimW(tr.substr(0, colPos)), TrimW(tr.substr(colPos + 1)) });
                    req.rawBlockText += L"\n" + raw;
                } else {
                    inBody = true;
                    req.body += raw;
                    req.rawBlockText += L"\n" + raw;
                }
            } else {
                if (!req.body.empty()) req.body += L"\n";
                req.body += raw;
                req.rawBlockText += L"\n" + raw;
            }
            ++i;
        }
        // Trim trailing blank lines from body
        while (!req.body.empty() && (req.body.back() == L'\n' || req.body.back() == L'\r' || req.body.back() == L' ')) {
            req.body.pop_back();
        }
        out.push_back(std::move(req));
    }
    return out;
}

std::wstring HttpFileEngine::SubstituteVariables(
    const std::wstring& text,
    const std::unordered_map<std::wstring, std::wstring>& envVars) {
    if (text.find(L"{{") == std::wstring::npos) return text;
    std::wstring out;
    out.reserve(text.size());
    size_t i = 0;
    while (i < text.size()) {
        if (i + 3 < text.size() && text[i] == L'{' && text[i + 1] == L'{') {
            size_t endP = text.find(L"}}", i + 2);
            if (endP != std::wstring::npos) {
                std::wstring key = TrimW(text.substr(i + 2, endP - (i + 2)));
                auto it = envVars.find(key);
                if (it != envVars.end()) {
                    out += it->second;
                    i = endP + 2;
                    continue;
                }
            }
        }
        out.push_back(text[i++]);
    }
    return out;
}

std::wstring HttpFileEngine::BuildCurlCommand(
    const ParsedHttpRequest& req,
    const std::unordered_map<std::wstring, std::wstring>& envVars) {
    auto mergedVars = req.fileVars;
    for (const auto& [k, v] : envVars) {
        mergedVars[k] = v;
    }
    std::wstring url = SubstituteVariables(req.rawUrl, mergedVars);
    std::wstring cmd = L"curl -X " + req.method + L" \"" + url + L"\"";
    for (const auto& h : req.headers) {
        cmd += L" -H \"" + h.key + L": " + SubstituteVariables(h.value, mergedVars) + L"\"";
    }
    if (!req.body.empty()) {
        std::wstring b = SubstituteVariables(req.body, mergedVars);
        std::wstring escaped;
        for (wchar_t c : b) {
            if (c == L'"') escaped += L"\\\"";
            else if (c == L'\n' || c == L'\r') escaped += L" ";
            else escaped.push_back(c);
        }
        cmd += L" -d \"" + escaped + L"\"";
    }
    return cmd;
}

// =============================================================================
// #12 RegexLabEngine
// =============================================================================

DetectedRegexLiteral RegexLabEngine::DetectAt(const std::wstring& lineText, size_t line0, size_t col) {
    DetectedRegexLiteral out;
    if (lineText.empty() || col > lineText.size()) return out;

    for (size_t i = 0; i < lineText.size(); ++i) {
        wchar_t ch = lineText[i];
        // Skip string literals
        if (ch == L'"' || ch == L'\'' || ch == L'`') {
            size_t j = i + 1;
            while (j < lineText.size()) {
                if (lineText[j] == L'\\' && j + 1 < lineText.size()) { j += 2; continue; }
                if (lineText[j] == ch) break;
                ++j;
            }
            i = j;
            continue;
        }
        if (ch == L'/' && i + 1 < lineText.size() && lineText[i + 1] == L'/') break; // line comment

        if (ch == L'/' && i + 1 < lineText.size() && lineText[i + 1] != L'*' && lineText[i + 1] != L'/') {
            // Heuristic: preceding non-space token should indicate regex context (`= ( , [ : ! ? & | return`)
            size_t prev = i;
            while (prev > 0 && ::iswspace(lineText[prev - 1])) --prev;
            bool okPrev = (prev == 0);
            if (prev > 0) {
                wchar_t pc = lineText[prev - 1];
                okPrev = (pc == L'=' || pc == L'(' || pc == L',' || pc == L'[' || pc == L':' ||
                          pc == L'!' || pc == L'?' || pc == L'&' || pc == L'|' || pc == L'{' || pc == L';');
                if (!okPrev && prev >= 6 && lineText.substr(prev - 6, 6) == L"return") okPrev = true;
            }
            if (!okPrev) continue;

            bool inBracket = false;
            size_t j = i + 1;
            bool closed = false;
            while (j < lineText.size()) {
                wchar_t rch = lineText[j];
                if (rch == L'\\' && j + 1 < lineText.size()) { j += 2; continue; }
                if (rch == L'[') inBracket = true;
                else if (rch == L']') inBracket = false;
                else if (rch == L'/' && !inBracket) { closed = true; break; }
                ++j;
            }
            if (closed && j > i + 1) {
                size_t flagEnd = j + 1;
                while (flagEnd < lineText.size() && ::iswalpha(lineText[flagEnd])) ++flagEnd;
                if (col >= i && col <= flagEnd) {
                    out.valid = true;
                    out.line0 = line0;
                    out.startCol = i;
                    out.endCol = flagEnd;
                    out.pattern = lineText.substr(i + 1, j - i - 1);
                    out.flags = lineText.substr(j + 1, flagEnd - (j + 1));
                    return out;
                }
                i = flagEnd - 1;
            }
        }
    }
    return out;
}

std::vector<RegexSubSpan> RegexLabEngine::TokenizeRegexSubSpans(
    const std::wstring& lineText,
    size_t tokStartCol,
    size_t tokLen) {
    std::vector<RegexSubSpan> spans;
    if (tokStartCol >= lineText.size() || tokLen < 2) return spans;
    const size_t tokEnd = (std::min)(lineText.size(), tokStartCol + tokLen);
    if (lineText[tokStartCol] != L'/') return spans;

    spans.push_back({ tokStartCol, 1, RegexSubTokenKind::Delimiter });
    size_t i = tokStartCol + 1;
    bool inCharClass = false;
    while (i < tokEnd) {
        wchar_t ch = lineText[i];
        if (ch == L'\\' && i + 1 < tokEnd) {
            wchar_t nx = lineText[i + 1];
            bool isAnchorEsc = (nx == L'b' || nx == L'B');
            spans.push_back({ i, 2, isAnchorEsc ? RegexSubTokenKind::Anchor : RegexSubTokenKind::EscapeSeq });
            i += 2;
            continue;
        }
        if (ch == L'/' && !inCharClass) {
            spans.push_back({ i, tokEnd - i, RegexSubTokenKind::Delimiter });
            break;
        }
        if (ch == L'[') {
            inCharClass = true;
            spans.push_back({ i, 1, RegexSubTokenKind::CharClass });
            ++i;
            continue;
        }
        if (ch == L']' && inCharClass) {
            inCharClass = false;
            spans.push_back({ i, 1, RegexSubTokenKind::CharClass });
            ++i;
            continue;
        }
        if (inCharClass) {
            spans.push_back({ i, 1, RegexSubTokenKind::CharClass });
            ++i;
            continue;
        }
        if (ch == L'^' || ch == L'$') {
            spans.push_back({ i, 1, RegexSubTokenKind::Anchor });
            ++i;
            continue;
        }
        if (ch == L'(' || ch == L')' || ch == L'|') {
            spans.push_back({ i, 1, RegexSubTokenKind::GroupParen });
            ++i;
            continue;
        }
        if (ch == L'+' || ch == L'*' || ch == L'?') {
            spans.push_back({ i, 1, RegexSubTokenKind::Quantifier });
            ++i;
            continue;
        }
        if (ch == L'{') {
            size_t cl = lineText.find(L'}', i + 1);
            if (cl != std::wstring::npos && cl < tokEnd) {
                bool validBrace = true;
                for (size_t k = i + 1; k < cl; ++k) {
                    if (!::iswdigit(lineText[k]) && lineText[k] != L',') { validBrace = false; break; }
                }
                if (validBrace) {
                    spans.push_back({ i, cl - i + 1, RegexSubTokenKind::Quantifier });
                    i = cl + 1;
                    continue;
                }
            }
        }
        spans.push_back({ i, 1, RegexSubTokenKind::PatternText });
        ++i;
    }
    return spans;
}

RegexEvalResult RegexLabEngine::Evaluate(
    const std::wstring& pattern,
    const std::wstring& flags,
    const std::wstring& sampleText) {
    RegexEvalResult res;
    if (pattern.empty()) return res;

    auto syntaxFlags = std::regex_constants::ECMAScript;
    if (flags.find(L'i') != std::wstring::npos || flags.find(L'I') != std::wstring::npos) {
        syntaxFlags |= std::regex_constants::icase;
    }
    const bool global = (flags.find(L'g') != std::wstring::npos) || flags.empty();

    try {
        std::wregex re(pattern, syntaxFlags);
        if (global) {
            auto begin = std::wsregex_iterator(sampleText.begin(), sampleText.end(), re);
            auto end = std::wsregex_iterator();
            for (auto it = begin; it != end; ++it) {
                const auto& m = *it;
                RegexEvalMatch em;
                em.start = static_cast<size_t>(m.position(0));
                em.length = static_cast<size_t>(m.length(0));
                em.fullMatch = m.str(0);
                for (size_t g = 1; g < m.size() && g <= 9; ++g) {
                    em.groups.push_back(m[g].matched ? m.str(g) : L"");
                }
                res.matches.push_back(std::move(em));
                if (res.matches.size() >= 64) break;
                if (em.length == 0) break;
            }
        } else {
            std::wsmatch m;
            if (std::regex_search(sampleText, m, re)) {
                RegexEvalMatch em;
                em.start = static_cast<size_t>(m.position(0));
                em.length = static_cast<size_t>(m.length(0));
                em.fullMatch = m.str(0);
                for (size_t g = 1; g < m.size() && g <= 9; ++g) {
                    em.groups.push_back(m[g].matched ? m.str(g) : L"");
                }
                res.matches.push_back(std::move(em));
            }
        }
    } catch (const std::regex_error& e) {
        res.validPattern = false;
        std::string what = e.what();
        res.errorMessage = Utf8ToWideLocal(what);
    }
    return res;
}

} // namespace phide::editor
