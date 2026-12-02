/**
 * @file IdePolishWave2Engines.hpp
 * @brief Deterministic C++20 engines for Wave 2 IDE Craftsmanship & Power Tools:
 *        - #5 Intra-line character diff spans
 *        - #7 Problems Git-changed filter & suppress-comment generator
 *        - #8 CSS Custom Property (`var(--token)`) workspace index & dual light/dark color resolver
 *        - #9 `.http` / `.rest` request block parser & cURL generator (connects to ApiTesterView)
 *        - #12 Regex literal detector, sub-token colorizer, and safe match evaluator
 */

#pragma once

#include <d2d1.h>
#include <string>
#include <unordered_map>
#include <vector>
#include <utility>
#include "phide/editor/Buffer.hpp"

namespace phide::editor {

// =============================================================================
// #5 Side-by-Side Diff Intra-Line Character Span Calculator
// =============================================================================

struct IntraLineDiffSpans {
    bool hasDiff = false;
    size_t leftStart = 0;
    size_t leftEnd = 0;
    size_t rightStart = 0;
    size_t rightEnd = 0;
};

class DiffIntraLineEngine {
public:
    [[nodiscard]] static IntraLineDiffSpans Compute(const std::wstring& leftLine,
                                                      const std::wstring& rightLine) noexcept;
};

// =============================================================================
// #7 Diagnostic Suppress Helper
// =============================================================================

class DiagnosticSuppressHelper {
public:
    [[nodiscard]] static std::wstring BuildSuppressLine(
        const std::wstring& filePath,
        const std::wstring& targetLineText,
        const std::wstring& code,
        const std::wstring& message);

    [[nodiscard]] static bool IsDiagnosticSuppressed(
        const Buffer& buffer,
        size_t line,
        const std::wstring& code = L"",
        const std::wstring& message = L"");

    [[nodiscard]] static bool HasSuppressCommentAboveOrInline(
        const Buffer& buffer,
        size_t line,
        const std::wstring& code = L"");
};

// =============================================================================
// #8 CSS Custom Property (`var(--token)`) Workspace Index & Resolver
// =============================================================================

struct CssCustomPropertyEntry {
    std::wstring name;       ///< e.g. L"--primary"
    std::wstring lightRaw;
    std::wstring darkRaw;
    bool hasLightColor = false;
    bool hasDarkColor = false;
    D2D1_COLOR_F lightColor{};
    D2D1_COLOR_F darkColor{};
    std::wstring defFilePath;
    size_t defLine0 = 0;
    std::wstring darkFilePath;
    size_t darkLine0 = 0;
};

class CssTokenIndexEngine {
public:
    [[nodiscard]] static bool TryParseCssColorValue(const std::wstring& rawVal, D2D1_COLOR_F& outColor) noexcept;

    [[nodiscard]] static std::unordered_map<std::wstring, CssCustomPropertyEntry> IndexWorkspace(
        const std::wstring& workspaceRoot);

    static void IndexSingleFileInto(
        const std::wstring& filePath,
        const std::wstring& content,
        std::unordered_map<std::wstring, CssCustomPropertyEntry>& inOutMap);
};

// =============================================================================
// #9 `.http` / `.rest` Request File Parser & ApiTesterView Bridge
// =============================================================================

struct ParsedHttpHeader {
    std::wstring key;
    std::wstring value;
};

struct ParsedHttpRequest {
    size_t blockIndex = 0;
    size_t codeLensLine0 = 0;      ///< Line where the CodeLens pill (`▶ Send Request`) is drawn
    std::wstring title;            ///< Optional comment/title from `### ...`
    std::wstring method = L"GET";
    std::wstring rawUrl;
    std::vector<ParsedHttpHeader> headers;
    std::wstring body;
    std::wstring rawBlockText;
    std::unordered_map<std::wstring, std::wstring> fileVars;
};

class HttpFileEngine {
public:
    [[nodiscard]] static bool IsHttpFile(const std::wstring& filePath) noexcept;

    [[nodiscard]] static std::vector<ParsedHttpRequest> ParseBuffer(const Buffer& buffer);

    [[nodiscard]] static std::wstring SubstituteVariables(
        const std::wstring& text,
        const std::unordered_map<std::wstring, std::wstring>& envVars);

    [[nodiscard]] static std::wstring BuildCurlCommand(
        const ParsedHttpRequest& req,
        const std::unordered_map<std::wstring, std::wstring>& envVars);
};

// =============================================================================
// #12 Inline Regex Sub-Token Colorizer & Quick Match Evaluator
// =============================================================================

enum class RegexSubTokenKind {
    PatternText = 0,
    Delimiter,
    CharClass,
    Quantifier,
    Anchor,
    GroupParen,
    EscapeSeq
};

struct RegexSubSpan {
    size_t startCol = 0;
    size_t length = 0;
    RegexSubTokenKind kind = RegexSubTokenKind::PatternText;
};

struct DetectedRegexLiteral {
    bool valid = false;
    size_t line0 = 0;
    size_t startCol = 0; ///< Index of opening `/`
    size_t endCol = 0;   ///< Index just past closing flags
    std::wstring pattern;
    std::wstring flags;
};

struct RegexEvalMatch {
    size_t start = 0;
    size_t length = 0;
    std::wstring fullMatch;
    std::vector<std::wstring> groups; ///< $1..$9
};

struct RegexEvalResult {
    bool validPattern = true;
    std::wstring errorMessage;
    std::vector<RegexEvalMatch> matches;
};

class RegexLabEngine {
public:
    [[nodiscard]] static DetectedRegexLiteral DetectAt(const std::wstring& lineText, size_t line0, size_t col);

    [[nodiscard]] static std::vector<RegexSubSpan> TokenizeRegexSubSpans(
        const std::wstring& lineText,
        size_t tokStartCol,
        size_t tokLen);

    [[nodiscard]] static RegexEvalResult Evaluate(
        const std::wstring& pattern,
        const std::wstring& flags,
        const std::wstring& sampleText);
};

} // namespace phide::editor
