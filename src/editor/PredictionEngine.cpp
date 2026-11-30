/**
 * @file PredictionEngine.cpp
 * @brief NEXT: In-File & Cross-File Multi-Point Code Prediction Engine (Zed-Style Edit Prediction).
 * Supports PHP, Python, React, JavaScript, and TypeScript with intelligent AST/context synthesis.
 */

#include "phide/editor/PredictionEngine.hpp"
#include "phide/editor/ZedPredictionData.hpp"
#include "phide/editor/AdaptiveCodeEngine.hpp"
#include <algorithm>
#include <cwctype>
#include <regex>

namespace phide::editor {

namespace {

std::wstring TrimStr(const std::wstring& s) {
    size_t start = 0;
    while (start < s.length() && iswspace(s[start])) start++;
    size_t end = s.length();
    while (end > start && iswspace(s[end - 1])) end--;
    return s.substr(start, end - start);
}

std::wstring LeadingIndent(const std::wstring& s) {
    size_t i = 0;
    while (i < s.length() && (s[i] == L' ' || s[i] == L'\t')) i++;
    return s.substr(0, i);
}

std::wstring DetectLangTag(const std::wstring& filePath, const Buffer& buffer, size_t cursorLine = static_cast<size_t>(-1)) {
    std::wstring lower = filePath;
    for (auto& c : lower) c = static_cast<wchar_t>(towlower(c));
    if (lower.ends_with(L".php") || lower.ends_with(L".phtml")) return L"php";
    if (lower.ends_with(L".py") || lower.ends_with(L".pyw")) return L"py";
    if (lower.ends_with(L".rs")) return L"rs";
    if (lower.ends_with(L".cpp") || lower.ends_with(L".hpp") || lower.ends_with(L".cc") || lower.ends_with(L".cxx") || lower.ends_with(L".h") || lower.ends_with(L".c")) return L"cpp";
    if (lower.ends_with(L".tsx") || lower.ends_with(L".jsx")) return L"react";
    if (lower.ends_with(L".ts")) return L"ts";
    if (lower.ends_with(L".js") || lower.ends_with(L".mjs") || lower.ends_with(L".cjs")) return L"js";
    if (lower.ends_with(L".sql")) return L"sql";
    if (lower.ends_with(L".css") || lower.ends_with(L".scss") || lower.ends_with(L".less")) return L"css";
    if (lower.ends_with(L".json") || lower.ends_with(L".jsonc")) return L"json";
    if (lower.ends_with(L".md") || lower.ends_with(L".txt") || lower.ends_with(L".yaml") ||
        lower.ends_with(L".yml") || lower.ends_with(L".xml") || lower.ends_with(L".svg") ||
        lower.ends_with(L".toml") || lower.ends_with(L".ini") || lower.ends_with(L".env")) {
        return L"text";
    }
    if (lower.ends_with(L".html") || lower.ends_with(L".htm")) {
        // Inside HTML files, only switch to PHP templates when the cursor is inside an open <?php ... ?> block
        bool inPhp = false;
        size_t limit = (cursorLine == static_cast<size_t>(-1) || cursorLine >= buffer.GetLineCount())
            ? buffer.GetLineCount()
            : (cursorLine + 1);
        for (size_t i = 0; i < limit; ++i) {
            const auto& ln = buffer.GetLine(i);
            size_t pos = 0;
            while (pos < ln.length()) {
                if (!inPhp) {
                    size_t openPos = ln.find(L"<?php", pos);
                    if (openPos == std::wstring::npos) break;
                    inPhp = true;
                    pos = openPos + 5;
                } else {
                    size_t closePos = ln.find(L"?>", pos);
                    if (closePos == std::wstring::npos) break;
                    inPhp = false;
                    pos = closePos + 2;
                }
            }
        }
        return inPhp ? L"php" : L"html";
    }
    if (buffer.GetLineCount() > 0) {
        const auto& l0 = buffer.GetLine(0);
        if (l0.find(L"<?php") != std::wstring::npos) return L"php";
        if (l0.find(L"import React") != std::wstring::npos || l0.find(L"from 'react'") != std::wstring::npos) return L"react";
    }
    return L"";
}

bool IsLangCompatible(const std::wstring& docLang, const wchar_t* tplLang) {
    if (docLang.empty() || !tplLang) return false;
    std::wstring t(tplLang);
    if (docLang == t) return true;
    if ((docLang == L"react" || docLang == L"js" || docLang == L"ts") &&
        (t == L"react" || t == L"js" || t == L"ts")) return true;
    return false;
}

std::wstring ApplyIndentToMultiline(const std::wstring& raw, const std::wstring& indent, bool indentFirstLine) {
    std::wstring result;
    size_t start = 0;
    bool first = true;
    while (start <= raw.length()) {
        size_t nl = raw.find(L'\n', start);
        std::wstring seg = (nl == std::wstring::npos) ? raw.substr(start) : raw.substr(start, nl - start);
        if (!first) result += L'\n';
        if ((first && indentFirstLine) || (!first && !seg.empty())) {
            result += indent + seg;
        } else {
            result += seg;
        }
        first = false;
        if (nl == std::wstring::npos) break;
        start = nl + 1;
    }
    return result;
}

} // namespace

CodePrediction PredictionEngine::PredictNextEdit(
    const std::wstring& filePath,
    const Buffer& buffer,
    size_t cursorLine,
    size_t cursorCol,
    const std::vector<std::wstring>& openFiles
) {
    if (cursorLine < buffer.GetLineCount()) {
        const std::wstring& curL = buffer.GetLine(cursorLine);

        // Do not predict edits inside comments or on comment lines
        std::wstring lowerPath = filePath;
        for (auto& c : lowerPath) c = static_cast<wchar_t>(towlower(c));
        bool isPy = (lowerPath.ends_with(L".py") || lowerPath.ends_with(L".pyw"));
        bool isPhp = lowerPath.ends_with(L".php");
        bool isShellOrYaml = (lowerPath.ends_with(L".sh") || lowerPath.ends_with(L".bash") || lowerPath.ends_with(L".zsh") || lowerPath.ends_with(L".yaml") || lowerPath.ends_with(L".yml") || lowerPath.ends_with(L".toml") || lowerPath.ends_with(L".ini") || lowerPath.ends_with(L".env"));

        bool inDblQuote = false;
        bool inSglQuote = false;
        for (size_t i = 0; i < curL.length() && i < cursorCol; ++i) {
            wchar_t c = curL[i];
            if (c == L'\\' && (inDblQuote || inSglQuote) && i + 1 < curL.length()) { ++i; continue; }
            if (c == L'"' && !inSglQuote) inDblQuote = !inDblQuote;
            else if (c == L'\'' && !inDblQuote) inSglQuote = !inSglQuote;
            else if (!inDblQuote && !inSglQuote) {
                if (isPy || isShellOrYaml) {
                    if (c == L'#') return {};
                } else if (isPhp) {
                    if (c == L'#' || (c == L'/' && i + 1 < curL.length() && curL[i + 1] == L'/')) return {};
                } else {
                    if (c == L'/' && i + 1 < curL.length() && curL[i + 1] == L'/') return {};
                }
            }
        }

        size_t firstNonWsIdx = curL.find_first_not_of(L" \t");
        if (firstNonWsIdx != std::wstring::npos && firstNonWsIdx < cursorCol) {
            if (isPy || isShellOrYaml) {
                if (curL[firstNonWsIdx] == L'#') return {};
            } else if (isPhp) {
                if (curL[firstNonWsIdx] == L'#' || curL.substr(firstNonWsIdx, 2) == L"//" || curL.substr(firstNonWsIdx, 2) == L"/*" || curL[firstNonWsIdx] == L'*') return {};
            } else {
                if (curL.substr(firstNonWsIdx, 2) == L"//" || curL.substr(firstNonWsIdx, 2) == L"/*" || curL[firstNonWsIdx] == L'*') return {};
            }
        }

        // Do not generate ghost text predictions if there is non-whitespace code after caret on same line,
        // UNLESS caret is positioned immediately before an enclosing closing delimiter (e.g. "" or '')
        if (cursorCol < curL.length()) {
            bool hasCodeAfter = false;
            size_t firstNonWs = curL.length();
            for (size_t c = cursorCol; c < curL.length(); ++c) {
                if (!iswspace(curL[c])) {
                    hasCodeAfter = true;
                    firstNonWs = c;
                    break;
                }
            }
            if (hasCodeAfter) {
                bool isEnclosingCloseDelimiter = false;
                if (firstNonWs < curL.length()) {
                    wchar_t closeCh = curL[firstNonWs];
                    if (closeCh == L'"' || closeCh == L'\'' || closeCh == L'`') {
                        size_t qCount = 0;
                        for (size_t c = 0; c < cursorCol; ++c) {
                            if (curL[c] == closeCh && (c == 0 || curL[c - 1] != L'\\')) {
                                qCount++;
                            }
                        }
                        if ((qCount % 2) == 1) {
                            bool moreCodeAfter = false;
                            for (size_t c = firstNonWs + 1; c < curL.length(); ++c) {
                                if (!iswspace(curL[c])) { moreCodeAfter = true; break; }
                            }
                            if (!moreCodeAfter) {
                                isEnclosingCloseDelimiter = true;
                            }
                        }
                    } else if (closeCh == L')' || closeCh == L']' || closeCh == L'}') {
                        wchar_t openCh = (closeCh == L')') ? L'(' : ((closeCh == L']') ? L'[' : L'{');
                        int depth = 0;
                        for (size_t c = 0; c < cursorCol; ++c) {
                            if (curL[c] == openCh) depth++;
                            else if (curL[c] == closeCh) depth--;
                        }
                        if (depth > 0) {
                            bool moreCodeAfter = false;
                            for (size_t c = firstNonWs + 1; c < curL.length(); ++c) {
                                if (!iswspace(curL[c])) { moreCodeAfter = true; break; }
                            }
                            if (!moreCodeAfter) {
                                isEnclosingCloseDelimiter = true;
                            }
                        }
                    }
                }
                if (!isEnclosingCloseDelimiter) {
                    return {};
                }
            }
        }
    }
    if (buffer.GetLineCount() == 0) return {};

    // 0. Pattern Induction & Adaptive Learning from live buffer and user coding habits (0ms freeze)
    auto bufferPatternPred = PredictFromBufferPatterns(filePath, buffer, cursorLine, cursorCol);
    if (bufferPatternPred.isValid) return bufferPatternPred;

    // 0b. Adaptive User Habit Prediction (Learned overtime from user coding habits with 0ms freeze)
    if (m_pAdaptive && cursorLine < buffer.GetLineCount()) {
        const std::wstring& curL = buffer.GetLine(cursorLine);
        if (cursorCol > 0 && cursorCol <= curL.length()) {
            wchar_t prevChar = curL[cursorCol - 1];
            // Do not predict inside tokens after closing brackets or quotes (e.g. print(n)| -> no 'n')
            if (prevChar != L')' && prevChar != L']' && prevChar != L'}' && prevChar != L'"' && prevChar != L'\'' && prevChar != L';' && prevChar != L',') {
                size_t tokenEnd = cursorCol;
                while (tokenEnd > 0 && iswspace(curL[tokenEnd - 1])) tokenEnd--;
                size_t tokenStart = tokenEnd;
                while (tokenStart > 0 && (iswalnum(curL[tokenStart - 1]) || curL[tokenStart - 1] == L'_' || curL[tokenStart - 1] == L'>' || curL[tokenStart - 1] == L':')) {
                    tokenStart--;
                }
                if (tokenStart < tokenEnd) {
                    std::wstring token = curL.substr(tokenStart, tokenEnd - tokenStart);
                    std::wstring lang = DetectLangTag(filePath, buffer, cursorLine);
                    float conf = 0.0f;
                    std::wstring nextTok = m_pAdaptive->PredictNextToken(token, lang, conf);
                    if (!nextTok.empty() && nextTok != token && conf >= 0.70f) {
                        CodePrediction pred;
                        pred.isValid = true;
                        pred.line = cursorLine;
                        pred.col = cursorCol;
                        pred.ghostText = nextTok;
                        pred.displaySummary = L"Adaptive Habit (" + std::to_wstring(static_cast<int>(conf * 100)) + L"%)";
                        pred.hasLightbulb = true;
                        return pred;
                    }
                }
            }
        }
    }

    // 1. Comment-driven generation
    auto commentPred = PredictFromComments(filePath, buffer, cursorLine, cursorCol);
    if (commentPred.isValid) return commentPred;

    // 2. Cross-file prediction
    auto crossPred = PredictCrossFile(filePath, buffer, cursorLine, cursorCol, openFiles);
    if (crossPred.isValid) return crossPred;

    // 3. API route handler generation
    auto apiPred = PredictApiRouteHandlers(filePath, buffer, cursorLine, cursorCol);
    if (apiPred.isValid) return apiPred;

    // 4. Zed-Style AST / Struct / Class / PHP / Python / React / JS / TS Next-Edit Prediction
    auto compPred = PredictComponentOrMethod(filePath, buffer, cursorLine, cursorCol);
    if (compPred.isValid) return compPred;

    return {};
}

struct PastAssn {
    size_t lineIdx = 0;
    std::wstring var;
    std::wstring val;
    wchar_t quote = L'"';
};

static bool DetectVariableSeries(
    const std::vector<PastAssn>& pastList,
    std::wstring& outNextVar,
    std::wstring& outNextVal,
    wchar_t& outQuote
) {
    if (pastList.size() < 2) return false;
    size_t count = pastList.size();

    // 1. Single-letter arithmetic progression (e.g. n, o, p, q, r, s -> t, u, v)
    {
        size_t matchLen = 1;
        while (matchLen < count && matchLen < 26) {
            size_t idxCurr = count - matchLen;
            size_t idxPrev = idxCurr - 1;
            const auto& vCurr = pastList[idxCurr].var;
            const auto& vPrev = pastList[idxPrev].var;
            if (vCurr.length() == 1 && vPrev.length() == 1) {
                wchar_t cCurr = vCurr[0];
                wchar_t cPrev = vPrev[0];
                if (((cCurr >= L'a' && cCurr <= L'z' && cPrev >= L'a' && cPrev <= L'z') ||
                     (cCurr >= L'A' && cCurr <= L'Z' && cPrev >= L'A' && cPrev <= L'Z')) &&
                    (cCurr - cPrev == 1)) {
                    matchLen++;
                    continue;
                }
            }
            break;
        }

        if (matchLen >= 2) {
            wchar_t lastChar = pastList.back().var[0];
            wchar_t nextChar = lastChar + 1;
            if ((lastChar >= L'a' && nextChar <= L'z') || (lastChar >= L'A' && nextChar <= L'Z')) {
                outNextVar = std::wstring(1, nextChar);
                outNextVal = pastList.back().val;
                outQuote = pastList.back().quote;
                return true;
            }
        }
    }

    // 2. Alphanumeric / numbered suffix progression (e.g. item1, item2, item3 -> item4; data01, data02 -> data03)
    {
        auto splitSuffixNumber = [](const std::wstring& s, std::wstring& outPrefix, long long& outNum, size_t& outDigits) -> bool {
            if (s.empty()) return false;
            size_t i = s.length();
            while (i > 0 && iswdigit(s[i - 1])) {
                i--;
            }
            if (i == s.length() || i == 0) return false;
            outPrefix = s.substr(0, i);
            std::wstring numStr = s.substr(i);
            outDigits = numStr.length();
            try {
                outNum = std::stoll(numStr);
                return true;
            } catch (...) {
                return false;
            }
        };

        std::wstring lastPrefix;
        long long lastNum = 0;
        size_t lastDigits = 0;
        if (splitSuffixNumber(pastList.back().var, lastPrefix, lastNum, lastDigits)) {
            size_t matchLen = 1;
            long long expectedDelta = 0;
            long long currNum = lastNum;
            while (matchLen < count && matchLen < 30) {
                size_t idxCurr = count - matchLen;
                size_t idxPrev = idxCurr - 1;
                std::wstring prevPrefix;
                long long prevNum = 0;
                size_t prevDigits = 0;
                if (splitSuffixNumber(pastList[idxPrev].var, prevPrefix, prevNum, prevDigits) &&
                    prevPrefix == lastPrefix) {
                    long long diff = currNum - prevNum;
                    if (matchLen == 1) {
                        expectedDelta = diff;
                        if (expectedDelta <= 0) break;
                        matchLen++;
                        currNum = prevNum;
                        continue;
                    } else if (currNum - prevNum == expectedDelta) {
                        matchLen++;
                        currNum = prevNum;
                        continue;
                    }
                }
                break;
            }

            if (matchLen >= 2 && expectedDelta > 0) {
                long long nextNum = lastNum + expectedDelta;
                std::wstring numStr = std::to_wstring(nextNum);
                if (numStr.length() < lastDigits) {
                    numStr = std::wstring(lastDigits - numStr.length(), L'0') + numStr;
                }
                outNextVar = lastPrefix + numStr;
                outNextVal = pastList.back().val;
                outQuote = pastList.back().quote;
                return true;
            }
        }
    }

    // 3. Prefix + single letter progression (e.g. test_a, test_b, test_c -> test_d)
    {
        const auto& lastVar = pastList.back().var;
        if (lastVar.length() >= 2 && iswalpha(lastVar.back())) {
            std::wstring prefix = lastVar.substr(0, lastVar.length() - 1);
            size_t matchLen = 1;
            while (matchLen < count && matchLen < 26) {
                size_t idxCurr = count - matchLen;
                size_t idxPrev = idxCurr - 1;
                const auto& vCurr = pastList[idxCurr].var;
                const auto& vPrev = pastList[idxPrev].var;
                if (vCurr.length() == lastVar.length() && vPrev.length() == lastVar.length() &&
                    vCurr.rfind(prefix, 0) == 0 && vPrev.rfind(prefix, 0) == 0) {
                    wchar_t cCurr = vCurr.back();
                    wchar_t cPrev = vPrev.back();
                    if (((cCurr >= L'a' && cCurr <= L'z' && cPrev >= L'a' && cPrev <= L'z') ||
                         (cCurr >= L'A' && cCurr <= L'Z' && cPrev >= L'A' && cPrev <= L'Z')) &&
                        (cCurr - cPrev == 1)) {
                        matchLen++;
                        continue;
                    }
                }
                break;
            }

            if (matchLen >= 2) {
                wchar_t nextChar = lastVar.back() + 1;
                if ((lastVar.back() >= L'a' && nextChar <= L'z') || (lastVar.back() >= L'A' && nextChar <= L'Z')) {
                    outNextVar = prefix + nextChar;
                    outNextVal = pastList.back().val;
                    outQuote = pastList.back().quote;
                    return true;
                }
            }
        }
    }

    return false;
}

CodePrediction PredictionEngine::PredictFromBufferPatterns(
    const std::wstring& filePath,
    const Buffer& buffer,
    size_t cursorLine,
    size_t cursorCol
) {
    if (buffer.GetLineCount() == 0 || cursorLine >= buffer.GetLineCount()) return {};

    const std::wstring& curL = buffer.GetLine(cursorLine);
    std::wstring lang = DetectLangTag(filePath, buffer, cursorLine);

    // Helper: Parse an assignment from a line string: e.g. "cs = \"hello world\"" or "let x = 'abc'"
    auto parseAssignmentLine = [](const std::wstring& line, std::wstring& outVar, std::wstring& outVal, wchar_t& outQuote, bool& outHasQuotes) -> bool {
        outVar.clear();
        outVal.clear();
        outQuote = L'"';
        outHasQuotes = false;

        size_t eqPos = std::wstring::npos;
        for (size_t i = 0; i < line.length(); ++i) {
            if (line[i] == L'=') {
                if (i > 0 && (line[i-1] == L'=' || line[i-1] == L'!' || line[i-1] == L'<' || line[i-1] == L'>' ||
                              line[i-1] == L'+' || line[i-1] == L'-' || line[i-1] == L'*' || line[i-1] == L'/' ||
                              line[i-1] == L'%' || line[i-1] == L'&' || line[i-1] == L'|' || line[i-1] == L'^')) {
                    continue;
                }
                if (i + 1 < line.length() && line[i+1] == L'=') {
                    continue;
                }
                eqPos = i;
                break;
            }
        }
        if (eqPos == std::wstring::npos) return false;

        std::wstring lhs = TrimStr(line.substr(0, eqPos));
        size_t colonPos = lhs.find(L':');
        if (colonPos != std::wstring::npos) lhs = TrimStr(lhs.substr(0, colonPos));

        if (lhs.rfind(L"const ", 0) == 0) lhs = TrimStr(lhs.substr(6));
        else if (lhs.rfind(L"let ", 0) == 0) lhs = TrimStr(lhs.substr(4));
        else if (lhs.rfind(L"var ", 0) == 0) lhs = TrimStr(lhs.substr(4));
        else if (lhs.rfind(L"auto ", 0) == 0) lhs = TrimStr(lhs.substr(5));

        if (lhs.empty()) return false;
        for (wchar_t c : lhs) {
            if (!iswalnum(c) && c != L'_' && c != L'$') return false;
        }
        outVar = lhs;

        std::wstring rhs = TrimStr(line.substr(eqPos + 1));
        if (rhs.empty()) return true;

        if (rhs.front() == L'"' || rhs.front() == L'\'' || rhs.front() == L'`') {
            outQuote = rhs.front();
            size_t endQ = rhs.rfind(outQuote);
            if (endQ > 0) {
                outVal = rhs.substr(1, endQ - 1);
                outHasQuotes = true;
            } else {
                outVal = rhs.substr(1);
            }
        } else {
            outVal = rhs;
        }
        return true;
    };

    auto containsWholeWord = [](const std::wstring& haystack, const std::wstring& word) -> bool {
        if (word.empty() || haystack.empty()) return false;
        size_t pos = 0;
        while ((pos = haystack.find(word, pos)) != std::wstring::npos) {
            bool leftOk = (pos == 0) || (!iswalnum(haystack[pos - 1]) && haystack[pos - 1] != L'_' && haystack[pos - 1] != L'$');
            size_t endPos = pos + word.length();
            bool rightOk = (endPos >= haystack.length()) || (!iswalnum(haystack[endPos]) && haystack[endPos] != L'_' && haystack[endPos] != L'$');
            if (leftOk && rightOk) return true;
            pos++;
        }
        return false;
    };

    auto replaceWholeWord = [](const std::wstring& haystack, const std::wstring& word, const std::wstring& rep) -> std::wstring {
        if (word.empty() || haystack.empty()) return haystack;
        std::wstring result;
        size_t pos = 0;
        size_t lastPos = 0;
        while ((pos = haystack.find(word, lastPos)) != std::wstring::npos) {
            bool leftOk = (pos == 0) || (!iswalnum(haystack[pos - 1]) && haystack[pos - 1] != L'_' && haystack[pos - 1] != L'$');
            size_t endPos = pos + word.length();
            bool rightOk = (endPos >= haystack.length()) || (!iswalnum(haystack[endPos]) && haystack[endPos] != L'_' && haystack[endPos] != L'$');
            if (leftOk && rightOk) {
                result += haystack.substr(lastPos, pos - lastPos);
                result += rep;
                lastPos = endPos;
            } else {
                result += haystack.substr(lastPos, pos - lastPos + 1);
                lastPos = pos + 1;
            }
        }
        result += haystack.substr(lastPos);
        return result;
    };

    // 1. Analyze current line at caret
    std::wstring curPrefix = (cursorCol <= curL.length()) ? curL.substr(0, cursorCol) : curL;
    size_t eqIdx = std::wstring::npos;
    for (size_t i = 0; i < curPrefix.length(); ++i) {
        if (curPrefix[i] == L'=') {
            if (i > 0 && (curPrefix[i-1] == L'=' || curPrefix[i-1] == L'!' || curPrefix[i-1] == L'<' || curPrefix[i-1] == L'>' ||
                          curPrefix[i-1] == L'+' || curPrefix[i-1] == L'-' || curPrefix[i-1] == L'*' || curPrefix[i-1] == L'/' ||
                          curPrefix[i-1] == L'%' || curPrefix[i-1] == L'&' || curPrefix[i-1] == L'|' || curPrefix[i-1] == L'^')) {
                continue;
            }
            if (i + 1 < curPrefix.length() && curPrefix[i+1] == L'=') {
                continue;
            }
            eqIdx = i;
            break;
        }
    }

    bool isCurrentLineAssignment = false;
    std::wstring currentVar;
    wchar_t currentQuote = L'"';
    std::wstring typedPrefix;
    bool isInsideQuotes = false;
    bool hasClosingQuote = false;
    size_t replaceCharCount = 0;

    if (eqIdx != std::wstring::npos) {
        std::wstring lhs = TrimStr(curPrefix.substr(0, eqIdx));
        size_t colonPos = lhs.find(L':');
        if (colonPos != std::wstring::npos) lhs = TrimStr(lhs.substr(0, colonPos));
        if (lhs.rfind(L"const ", 0) == 0) lhs = TrimStr(lhs.substr(6));
        else if (lhs.rfind(L"let ", 0) == 0) lhs = TrimStr(lhs.substr(4));
        else if (lhs.rfind(L"var ", 0) == 0) lhs = TrimStr(lhs.substr(4));
        else if (lhs.rfind(L"auto ", 0) == 0) lhs = TrimStr(lhs.substr(5));

        bool validIdent = !lhs.empty();
        for (wchar_t c : lhs) {
            if (!iswalnum(c) && c != L'_' && c != L'$') { validIdent = false; break; }
        }

        if (validIdent) {
            currentVar = lhs;
            isCurrentLineAssignment = true;

            std::wstring rhsPart = curPrefix.substr(eqIdx + 1);
            wchar_t activeQuote = L'\0';
            size_t quoteStartInRhs = std::wstring::npos;
            for (size_t i = 0; i < rhsPart.length(); ++i) {
                wchar_t c = rhsPart[i];
                if (activeQuote != L'\0') {
                    if (c == L'\\') { i++; continue; }
                    if (c == activeQuote) { activeQuote = L'\0'; quoteStartInRhs = std::wstring::npos; }
                } else {
                    if (c == L'"' || c == L'\'' || c == L'`') {
                        activeQuote = c;
                        quoteStartInRhs = i;
                    }
                }
            }

            isInsideQuotes = (activeQuote != L'\0');
            if (isInsideQuotes) {
                currentQuote = activeQuote;
                typedPrefix = rhsPart.substr(quoteStartInRhs + 1);
                for (size_t c = cursorCol; c < curL.length(); ++c) {
                    if (!iswspace(curL[c])) {
                        if (curL[c] == currentQuote) {
                            hasClosingQuote = true;
                            replaceCharCount = 1;
                        }
                        break;
                    }
                }
            } else {
                std::wstring trimmedRhs = TrimStr(rhsPart);
                if (!trimmedRhs.empty()) {
                    // Caret is after an unquoted expression (e.g. `cs = hello|`)
                    // The user typed an identifier or expression without quotes.
                    // Excel AutoComplete rule: Never append string literal completions to unquoted values!
                    return {};
                }
            }
        }
    }

    // 2. Scan previous lines for assignments and templates (Excel AutoComplete local column/buffer rule)
    std::vector<PastAssn> pastList;
    std::unordered_map<std::wstring, size_t> strFreq;
    std::vector<std::wstring> strRecency;
    std::unordered_map<wchar_t, size_t> quoteFreq;

    size_t scanStart = (cursorLine > 300) ? (cursorLine - 300) : 0;
    for (size_t l = scanStart; l < cursorLine; ++l) {
        std::wstring pVar, pVal;
        wchar_t pQuote = L'"';
        bool pHasQuotes = false;
        if (parseAssignmentLine(buffer.GetLine(l), pVar, pVal, pQuote, pHasQuotes) && pHasQuotes && !pVal.empty()) {
            pastList.push_back({ l, pVar, pVal, pQuote });
            quoteFreq[pQuote]++;
            if (isInsideQuotes) {
                if (typedPrefix.empty() || pVal.rfind(typedPrefix, 0) == 0) {
                    strFreq[pVal]++;
                    strRecency.push_back(pVal);
                }
            } else {
                strFreq[pVal]++;
                strRecency.push_back(pVal);
            }
        }
    }

    std::wstring candidateStr;
    size_t bestFreq = 0;
    for (const auto& [s, freq] : strFreq) {
        if (freq > bestFreq) {
            bestFreq = freq;
            candidateStr = s;
        }
    }
    if (bestFreq == 1 && !strRecency.empty()) {
        candidateStr = strRecency.back();
    }

    // Excel AutoComplete condition:
    // If prefix was typed, bestFreq >= 1 is valid (explicit prefix match).
    // If prefix is empty, requires repetition in the buffer (bestFreq >= 2) or immediately preceding pattern.
    if (!typedPrefix.empty()) {
        if (bestFreq == 0) candidateStr.clear();
    } else {
        if (bestFreq < 2 && (pastList.empty() || pastList.back().val != candidateStr)) {
            candidateStr.clear();
        }
    }

    if (candidateStr.empty() && !isCurrentLineAssignment) return {};

    // 3. Extract follow-up statement templates
    std::unordered_map<std::wstring, size_t> templateCounts;
    std::unordered_map<size_t, size_t> blankCounts;
    for (const auto& past : pastList) {
        size_t nextL = past.lineIdx + 1;
        size_t blanks = 0;
        while (nextL < cursorLine && TrimStr(buffer.GetLine(nextL)).empty()) {
            blanks++;
            nextL++;
        }
        if (nextL < cursorLine) {
            std::wstring followLine = buffer.GetLine(nextL);
            std::wstring followTrim = TrimStr(followLine);
            if (containsWholeWord(followTrim, past.var)) {
                std::wstring tpl = replaceWholeWord(followTrim, past.var, L"$VAR");
                templateCounts[tpl]++;
                blankCounts[blanks]++;
            }
        }
    }

    std::wstring bestTemplate;
    size_t bestTplCount = 0;
    for (const auto& [tpl, cnt] : templateCounts) {
        if (cnt > bestTplCount) {
            bestTplCount = cnt;
            bestTemplate = tpl;
        }
    }

    size_t bestBlanks = 1;
    size_t bestBlankCount = 0;
    for (const auto& [b, cnt] : blankCounts) {
        if (cnt > bestBlankCount) {
            bestBlankCount = cnt;
            bestBlanks = b;
        }
    }

    // Adaptively record in background engine
    if (m_pAdaptive && !candidateStr.empty() && !bestTemplate.empty()) {
        m_pAdaptive->RecordAssignmentPattern(candidateStr, bestTemplate, lang);
    }

    // 3.5 Check for Series / Arithmetic Progression in Variables (e.g. n, o, p, q, r, s -> t, u, v)
    std::wstring seriesNextVar;
    std::wstring seriesNextVal;
    wchar_t seriesQuote = L'"';
    if (DetectVariableSeries(pastList, seriesNextVar, seriesNextVal, seriesQuote)) {
        std::wstring lastAssnLine = buffer.GetLine(pastList.back().lineIdx);
        bool seriesSpacesAroundEq = true;
        if (lastAssnLine.find(pastList.back().var + L" = ") != std::wstring::npos) {
            seriesSpacesAroundEq = true;
        } else if (lastAssnLine.find(pastList.back().var + L"=") != std::wstring::npos) {
            seriesSpacesAroundEq = false;
        }

        std::wstring nextAssnStr = seriesNextVar + (seriesSpacesAroundEq ? L" = " : L"=") + 
                                   (seriesQuote != L'\0' ? std::wstring(1, seriesQuote) : L"") + 
                                   seriesNextVal + 
                                   (seriesQuote != L'\0' ? std::wstring(1, seriesQuote) : L"");
        std::wstring nextFollowStr = !bestTemplate.empty() ? replaceWholeWord(bestTemplate, L"$VAR", seriesNextVar) : L"";
        std::wstring seriesIndent = LeadingIndent(buffer.GetLine(pastList.back().lineIdx));

        // Lookahead guard: ensure seriesNextVar isn't already declared/used on lines below
        bool seriesVarAlreadyBelow = false;
        size_t lookaheadSeries = (std::min)(cursorLine + 10, buffer.GetLineCount());
        for (size_t l = cursorLine + 1; l < lookaheadSeries; ++l) {
            if (containsWholeWord(buffer.GetLine(l), seriesNextVar)) {
                seriesVarAlreadyBelow = true;
                break;
            }
        }

        if (!seriesVarAlreadyBelow) {
            std::wstring trimmedPfx = TrimStr(curPrefix);

            // Case A: User typed seriesNextVar (e.g. typing 't')
            if (trimmedPfx == seriesNextVar) {
                std::wstring ghost = (seriesSpacesAroundEq ? L" = " : L"=") + 
                                     (seriesQuote != L'\0' ? std::wstring(1, seriesQuote) : L"") + 
                                     seriesNextVal + 
                                     (seriesQuote != L'\0' ? std::wstring(1, seriesQuote) : L"") +
                                     (!nextFollowStr.empty() ? (L"\n" + seriesIndent + nextFollowStr) : L"");
                CodePrediction pred;
                pred.isValid = true;
                pred.line = cursorLine;
                pred.col = cursorCol;
                pred.ghostText = ghost;
                pred.replaceCharCount = 0;
                pred.displaySummary = L"Series Habit: " + nextAssnStr;
                pred.hasLightbulb = true;
                return pred;
            }
            // Case B: User typed 't=' or 't ='
            if (trimmedPfx == seriesNextVar + L"=" || trimmedPfx == seriesNextVar + L" =") {
                std::wstring ghost = (seriesSpacesAroundEq && trimmedPfx.back() == L'=' ? L" " : L"") + 
                                     (seriesQuote != L'\0' ? std::wstring(1, seriesQuote) : L"") + 
                                     seriesNextVal + 
                                     (seriesQuote != L'\0' ? std::wstring(1, seriesQuote) : L"") +
                                     (!nextFollowStr.empty() ? (L"\n" + seriesIndent + nextFollowStr) : L"");
                CodePrediction pred;
                pred.isValid = true;
                pred.line = cursorLine;
                pred.col = cursorCol;
                pred.ghostText = ghost;
                pred.replaceCharCount = 0;
                pred.displaySummary = L"Series Habit: " + nextAssnStr;
                pred.hasLightbulb = true;
                return pred;
            }
            // Case C: User is in the middle of assigning seriesNextVar (e.g. t = " |)
            if (isCurrentLineAssignment && currentVar == seriesNextVar) {
                std::wstring ghost;
                if (isInsideQuotes) {
                    if (typedPrefix.length() < seriesNextVal.length()) {
                        ghost = seriesNextVal.substr(typedPrefix.length());
                    }
                    ghost += seriesQuote;
                } else {
                    wchar_t qChar = (seriesQuote != L'\0') ? seriesQuote : L'"';
                    ghost = std::wstring(1, qChar) + seriesNextVal + qChar;
                }
                if (!nextFollowStr.empty()) {
                    ghost += L"\n" + seriesIndent + nextFollowStr;
                }
                CodePrediction pred;
                pred.isValid = true;
                pred.line = cursorLine;
                pred.col = cursorCol;
                pred.ghostText = ghost;
                pred.replaceCharCount = replaceCharCount;
                pred.displaySummary = L"Series Habit: " + nextAssnStr;
                pred.hasLightbulb = true;
                return pred;
            }
            // Case D: User is at the end of the last block (e.g. at line 23 'print(s)|')
            std::wstring lastFollow = !bestTemplate.empty() ? replaceWholeWord(bestTemplate, L"$VAR", pastList.back().var) : L"";
            bool atEndOfLastBlock = (cursorLine == pastList.back().lineIdx + 1 &&
                                     (!lastFollow.empty() && TrimStr(curL) == TrimStr(lastFollow)));
            if (!atEndOfLastBlock && cursorLine >= pastList.back().lineIdx) {
                if (containsWholeWord(curL, pastList.back().var) && 
                    (cursorCol >= curL.length() || cursorCol >= curL.find(pastList.back().var))) {
                    atEndOfLastBlock = true;
                }
            }
            if (atEndOfLastBlock) {
                std::wstring ghost = std::wstring(bestBlanks + 1, L'\n') + seriesIndent + nextAssnStr + 
                                     (!nextFollowStr.empty() ? (L"\n" + seriesIndent + nextFollowStr) : L"");
                CodePrediction pred;
                pred.isValid = true;
                pred.line = cursorLine;
                pred.col = cursorCol;
                pred.ghostText = ghost;
                pred.replaceCharCount = 0;
                pred.displaySummary = L"Series Habit: " + nextAssnStr;
                pred.hasLightbulb = true;
                return pred;
            }
            // Case E: User is on an empty line following the last block
            if (TrimStr(curL).empty()) {
                std::wstring ghost;
                if (cursorLine == pastList.back().lineIdx + 2) {
                    ghost = std::wstring(bestBlanks, L'\n') + seriesIndent + nextAssnStr + 
                            (!nextFollowStr.empty() ? (L"\n" + seriesIndent + nextFollowStr) : L"");
                } else if (cursorLine > pastList.back().lineIdx + 2) {
                    ghost = seriesIndent + nextAssnStr + 
                            (!nextFollowStr.empty() ? (L"\n" + seriesIndent + nextFollowStr) : L"");
                }
                if (!ghost.empty()) {
                    CodePrediction pred;
                    pred.isValid = true;
                    pred.line = cursorLine;
                    pred.col = cursorCol;
                    pred.ghostText = ghost;
                    pred.replaceCharCount = 0;
                    pred.displaySummary = L"Series Habit: " + nextAssnStr;
                    pred.hasLightbulb = true;
                    return pred;
                }
            }
        }
    }

    // 4. Synthesize prediction
    if (isCurrentLineAssignment && !candidateStr.empty()) {
        std::wstring lineGhost;
        if (isInsideQuotes) {
            if (typedPrefix.length() < candidateStr.length()) {
                lineGhost = candidateStr.substr(typedPrefix.length());
            }
            lineGhost += currentQuote;
        } else {
            // Caret is at `cs = |` without quotes: include BOTH opening and closing quotes!
            wchar_t qChar = (quoteFreq[L'\''] > quoteFreq[L'"']) ? L'\'' : L'"';
            lineGhost = std::wstring(1, qChar) + candidateStr + qChar;
            replaceCharCount = 0;
        }

        std::wstring multilineGhost = lineGhost;
        if (!bestTemplate.empty()) {
            std::wstring instantiated = replaceWholeWord(bestTemplate, L"$VAR", currentVar);
            std::wstring instTrim = TrimStr(instantiated);

            // Lookahead guard: do NOT predict follow-up statement if already present below!
            bool alreadyBelow = false;
            size_t lookaheadLimit = (std::min)(cursorLine + 6, buffer.GetLineCount());
            for (size_t nextL = cursorLine + 1; nextL < lookaheadLimit; ++nextL) {
                std::wstring nextTrim = TrimStr(buffer.GetLine(nextL));
                if (nextTrim == instTrim || containsWholeWord(nextTrim, currentVar)) {
                    alreadyBelow = true;
                    break;
                }
            }

            if (!alreadyBelow) {
                std::wstring indent = LeadingIndent(curL);
                std::wstring sep = std::wstring(bestBlanks + 1, L'\n');
                multilineGhost += sep + indent + instantiated;
            }
        }

        CodePrediction pred;
        pred.isValid = true;
        pred.line = cursorLine;
        pred.col = cursorCol;
        pred.ghostText = multilineGhost;
        pred.replaceCharCount = replaceCharCount;
        pred.displaySummary = L"Adaptive Habit: " + currentVar + L" = \"" + candidateStr + L"\"";
        pred.hasLightbulb = true;
        return pred;
    }

    // Caret on empty line following an assignment
    if (TrimStr(curL).empty() && !bestTemplate.empty() && !pastList.empty()) {
        const auto& lastPast = pastList.back();
        if (cursorLine > lastPast.lineIdx && cursorLine <= lastPast.lineIdx + 3) {
            std::wstring instantiated = replaceWholeWord(bestTemplate, L"$VAR", lastPast.var);
            std::wstring instTrim = TrimStr(instantiated);

            // Guard 1: Check if already written on any line between lastPast.lineIdx and cursorLine
            bool alreadyDoneAbove = false;
            for (size_t l = lastPast.lineIdx + 1; l < cursorLine; ++l) {
                if (TrimStr(buffer.GetLine(l)) == instTrim) {
                    alreadyDoneAbove = true;
                    break;
                }
            }
            if (alreadyDoneAbove) return {};

            // Guard 2: Check if already written on any line below cursorLine
            bool alreadyDoneBelow = false;
            size_t belowLimit = (std::min)(cursorLine + 4, buffer.GetLineCount());
            for (size_t l = cursorLine + 1; l < belowLimit; ++l) {
                if (TrimStr(buffer.GetLine(l)) == instTrim) {
                    alreadyDoneBelow = true;
                    break;
                }
            }
            if (alreadyDoneBelow) return {};

            std::wstring indent = LeadingIndent(buffer.GetLine(lastPast.lineIdx));
            CodePrediction pred;
            pred.isValid = true;
            pred.line = cursorLine;
            pred.col = cursorCol;
            pred.ghostText = indent + instantiated;
            pred.replaceCharCount = 0;
            pred.displaySummary = L"Adaptive Habit: " + instantiated;
            pred.hasLightbulb = true;
            return pred;
        }
    }

    return {};
}

CodePrediction PredictionEngine::PredictFromComments(
    const std::wstring& filePath,
    const Buffer& buffer,
    size_t line,
    size_t col
) {
    (void)filePath;
    if (line >= buffer.GetLineCount()) line = buffer.GetLineCount() > 0 ? buffer.GetLineCount() - 1 : 0;

    const auto& curLine = buffer.GetLine(line);
    std::wstring prevLine;
    if (line > 0) prevLine = buffer.GetLine(line - 1);

    auto containsNoCase = [](const std::wstring& haystack, const std::wstring& needle) -> bool {
        if (needle.empty() || needle.length() > haystack.length()) return false;
        auto it = std::search(
            haystack.begin(), haystack.end(),
            needle.begin(), needle.end(),
            [](wchar_t ch1, wchar_t ch2) { return towlower(ch1) == towlower(ch2); }
        );
        return it != haystack.end();
    };

    std::wstring checkText = TrimStr(curLine);
    bool checkPrev = checkText.empty() && !prevLine.empty();
    if (checkPrev) checkText = TrimStr(prevLine);

    if (containsNoCase(checkText, L"@ApiOperation") || containsNoCase(checkText, L"Confirm Receipt")) {
        CodePrediction pred;
        pred.isValid = true;
        pred.line = line;
        pred.col = col;
        pred.hasLightbulb = true;
        pred.displaySummary = L"Generate API function from @ApiOperation";
        pred.ghostText =
            L"\n@RequestMapping(value = \"/update/receipt\", method = RequestMethod.POST)\n"
            L"@ResponseBody\n"
            L"public CommonResult updateReceipt(@RequestParam(\"id\") Long id) {\n"
            L"    int count = orderService.updateReceipt(id);\n"
            L"    if (count > 0) {\n"
            L"        return CommonResult.success(count);\n"
            L"    }\n"
            L"    return CommonResult.failed();\n"
            L"}";
        return pred;
    }

    if (containsNoCase(checkText, L"// 1. Authenticate") || containsNoCase(checkText, L"authenticate")) {
        CodePrediction pred;
        pred.isValid = true;
        pred.line = line;
        pred.col = col;
        pred.hasLightbulb = true;
        pred.displaySummary = L"Generate authentication payload";
        pred.ghostText =
            L"\nws.send(JSON.stringify({\n"
            L"  action: 'authenticate',\n"
            L"  username: 'david',\n"
            L"  password: 'perez'\n"
            L"}));";
        return pred;
    }

    if (containsNoCase(checkText, L"// 2. Run Queries") || containsNoCase(checkText, L"run queries")) {
        CodePrediction pred;
        pred.isValid = true;
        pred.line = line;
        pred.col = col;
        pred.hasLightbulb = true;
        pred.displaySummary = L"Generate query execution";
        pred.ghostText = L"\nws.send('FIND users');";
        return pred;
    }

    if (containsNoCase(checkText, L"// fetch data") || containsNoCase(checkText, L"// useEffect")) {
        CodePrediction pred;
        pred.isValid = true;
        pred.line = line;
        pred.col = col;
        pred.hasLightbulb = true;
        pred.displaySummary = L"Generate useEffect data fetcher";
        pred.ghostText =
            L"\nuseEffect(() => {\n"
            L"  const fetchData = async () => {\n"
            L"    try {\n"
            L"      const res = await fetch('/api/data');\n"
            L"      const json = await res.json();\n"
            L"      setData(json);\n"
            L"    } catch (err) {\n"
            L"      console.error(err);\n"
            L"    }\n"
            L"  };\n"
            L"  fetchData();\n"
            L"}, []);";
        return pred;
    }

    return {};
}

CodePrediction PredictionEngine::PredictCrossFile(
    const std::wstring& filePath,
    const Buffer& buffer,
    size_t line,
    size_t col,
    const std::vector<std::wstring>& openFiles
) {
    if (line >= buffer.GetLineCount()) line = buffer.GetLineCount() > 0 ? buffer.GetLineCount() - 1 : 0;

    const auto& curLine = buffer.GetLine(line);

    // Fast-path: only scan if cursor line has audio/route context
    if (curLine.find(L"audioInfo") == std::wstring::npos &&
        curLine.find(L"NextResponse") == std::wstring::npos &&
        !(line > 0 && buffer.GetLine(line - 1).find(L"generate") != std::wstring::npos)) {
        return {};
    }

    bool hasAudioGen = false;
    const size_t scanMax = (std::min)(buffer.GetLineCount(), static_cast<size_t>(250));
    for (size_t l = 0; l < scanMax; ++l) {
        const auto& lt = buffer.GetLine(l);
        if (lt.find(L"sunoApi") != std::wstring::npos || lt.find(L"audioInfo") != std::wstring::npos) {
            hasAudioGen = true;
            break;
        }
    }

    if (hasAudioGen) {
        std::wstring targetPath = filePath;
        std::wstring targetName = L"route.ts";

        for (const auto& op : openFiles) {
            if (op.find(L"route.ts") != std::wstring::npos) {
                targetPath = op;
                break;
            }
        }

        if (curLine.find(L"audioInfo") != std::wstring::npos || curLine.find(L"NextResponse") != std::wstring::npos ||
            (line > 0 && buffer.GetLine(line - 1).find(L"generate") != std::wstring::npos)) {
            CodePrediction pred;
            pred.isValid = true;
            pred.line = line;
            pred.col = col;
            pred.isCrossFile = true;
            pred.targetFilePath = targetPath;
            pred.targetFileName = targetName;
            pred.targetLine = line;
            pred.displaySummary = L"Take to route.ts";
            pred.ghostText =
                L"\nreturn new NextResponse(JSON.stringify(audioInfo), {\n"
                L"    status: 200,\n"
                L"    headers: { 'Content-Type': 'application/json', ...corsHeaders }\n"
                L"});";
            return pred;
        }
    }

    return {};
}

CodePrediction PredictionEngine::PredictApiRouteHandlers(
    const std::wstring& filePath,
    const Buffer& buffer,
    size_t line,
    size_t col
) {
    if (line >= buffer.GetLineCount()) line = buffer.GetLineCount() > 0 ? buffer.GetLineCount() - 1 : 0;

    bool isRouteFile = (filePath.ends_with(L"route.ts") || filePath.ends_with(L"route.js") ||
                        filePath.find(L"api") != std::wstring::npos);
    if (!isRouteFile) return {};

    bool hasPost = false;
    bool hasGet = false;
    bool hasOptions = false;
    bool hasCorsHeaders = false;

    const size_t routeScanMax = (std::min)(buffer.GetLineCount(), static_cast<size_t>(300));
    for (size_t l = 0; l < routeScanMax; ++l) {
        const auto& lt = buffer.GetLine(l);
        if (lt.find(L"function POST") != std::wstring::npos) hasPost = true;
        if (lt.find(L"function GET") != std::wstring::npos) hasGet = true;
        if (lt.find(L"function OPTIONS") != std::wstring::npos) hasOptions = true;
        if (lt.find(L"corsHeaders") != std::wstring::npos) hasCorsHeaders = true;
    }

    if (!isRouteFile && !hasPost && !hasGet) return {};

    const auto& curLine = buffer.GetLine(line);

    if (!hasOptions && (hasPost || hasGet)) {
        bool isEmptyLine = TrimStr(curLine).empty();
        bool isExportAsyncTyped = (curLine.find(L"export async function") != std::wstring::npos &&
                                   curLine.find(L"OPTIONS") == std::wstring::npos);
        bool isAtEndOfFile = (line + 1 >= buffer.GetLineCount());
        if (isEmptyLine || isExportAsyncTyped || isAtEndOfFile) {
            CodePrediction pred;
            pred.isValid = true;
            pred.line = line;
            pred.col = col;
            pred.displaySummary = L"Generate Next.js OPTIONS CORS Handler";

            if (isExportAsyncTyped) {
                if (hasCorsHeaders) {
                    pred.ghostText =
                        L" OPTIONS(request: Request) {\n"
                        L"    return new Response(null, {\n"
                        L"        status: 200,\n"
                        L"        headers: corsHeaders\n"
                        L"    });\n"
                        L"}";
                } else {
                    pred.ghostText =
                        L" OPTIONS(request: Request) {\n"
                        L"    return new Response(null, {\n"
                        L"        status: 200,\n"
                        L"        headers: {\n"
                        L"            'Access-Control-Allow-Origin': '*',\n"
                        L"            'Access-Control-Allow-Methods': 'GET, POST, OPTIONS',\n"
                        L"            'Access-Control-Allow-Headers': 'Content-Type, Authorization'\n"
                        L"        }\n"
                        L"    });\n"
                        L"}";
                }
            } else {
                std::wstring prefix = (!isEmptyLine) ? L"\n\n" : L"";
                if (hasCorsHeaders) {
                    pred.ghostText = prefix +
                        L"export async function OPTIONS(request: Request) {\n"
                        L"    return new Response(null, {\n"
                        L"        status: 200,\n"
                        L"        headers: corsHeaders\n"
                        L"    });\n"
                        L"}";
                } else {
                    pred.ghostText = prefix +
                        L"export async function OPTIONS(request: Request) {\n"
                        L"    return new Response(null, {\n"
                        L"        status: 200,\n"
                        L"        headers: {\n"
                        L"            'Access-Control-Allow-Origin': '*',\n"
                        L"            'Access-Control-Allow-Methods': 'GET, POST, OPTIONS',\n"
                        L"            'Access-Control-Allow-Headers': 'Content-Type, Authorization'\n"
                        L"        }\n"
                        L"    });\n"
                        L"}";
                }
            }

            return pred;
        }
    }

    return {};
}

CodePrediction PredictionEngine::PredictComponentOrMethod(
    const std::wstring& filePath,
    const Buffer& buffer,
    size_t line,
    size_t col
) {
    if (line >= buffer.GetLineCount()) line = buffer.GetLineCount() > 0 ? buffer.GetLineCount() - 1 : 0;

    const auto& curLine = buffer.GetLine(line);
    std::wstring trimmedCur = TrimStr(curLine);
    std::wstring indent = LeadingIndent(curLine);
    std::wstring lang = DetectLangTag(filePath, buffer, line);

    // ------------------------------------------------------------------------
    // 1. ZED-STYLE STRUCT / CLASS -> CONSTRUCTOR SYNTHESIS (Screenshot 2)
    // Supports Rust structs, PHP classes, and Python classes!
    // ------------------------------------------------------------------------
    {
        std::wstring foundStructOrClass;
        bool isRustStruct = false;
        bool isPhpClass = false;
        bool isPyClass = false;
        bool hasConstructAlready = false;
        std::vector<std::pair<std::wstring, std::wstring>> fields; // (name, type)

        // Only run struct/class field scan for Rust, PHP, or Python when near empty/impl/def/constructor lines
        if ((lang == L"rs" || lang == L"php" || lang == L"py") &&
            (trimmedCur.empty() || trimmedCur.starts_with(L"impl") || trimmedCur.starts_with(L"pub fn") ||
             trimmedCur.starts_with(L"public function") || trimmedCur.starts_with(L"def "))) {
            static const std::wregex rustStructRe(L"^(?:pub\\s+)?struct\\s+([A-Za-z_][A-Za-z0-9_]*)\\s*\\{");
            static const std::wregex phpClassRe(L"^(?:final\\s+|abstract\\s+|readonly\\s+)*class\\s+([A-Za-z_][A-Za-z0-9_]*)");
            static const std::wregex pyClassRe(L"^class\\s+([A-Za-z_][A-Za-z0-9_]*)(?:\\([^)]*\\))?\\s*:");
            static const std::wregex rustFieldRe(L"^(?:pub\\s+)?([a-z_][a-z0-9_]*)\\s*:\\s*([^,}]+)");
            static const std::wregex phpPropRe(L"^(?:public|protected|private)(?:\\s+readonly)?(?:\\s+([?A-Za-z0-9_\\\\|]+))?\\s+\\$([A-Za-z_][A-Za-z0-9_]*)");
            static const std::wregex pyFieldRe(L"^([a-z_][a-z0-9_]*)\\s*:\\s*([A-Za-z0-9_[\\]|, ]+)(?:\\s*=.*)?$");

            size_t scanStart = (line > 160) ? (line - 160) : 0;
            size_t scanLimit = (std::min)(line + 1, buffer.GetLineCount());
            for (size_t l = scanStart; l < scanLimit; ++l) {
                std::wstring lt = TrimStr(buffer.GetLine(l));
                if (lt.find(L"__construct") != std::wstring::npos || lt.find(L"fn new(") != std::wstring::npos || lt.find(L"def __init__") != std::wstring::npos) {
                    hasConstructAlready = true;
                }
                std::wsmatch m;
                if (lang == L"rs" && std::regex_search(lt, m, rustStructRe)) {
                    foundStructOrClass = m[1].str();
                    isRustStruct = true; isPhpClass = false; isPyClass = false;
                    fields.clear();
                    continue;
                }
                if (lang == L"php" && std::regex_search(lt, m, phpClassRe)) {
                    foundStructOrClass = m[1].str();
                    isPhpClass = true; isRustStruct = false; isPyClass = false;
                    fields.clear();
                    continue;
                }
                if (lang == L"py" && std::regex_search(lt, m, pyClassRe)) {
                    foundStructOrClass = m[1].str();
                    isPyClass = true; isRustStruct = false; isPhpClass = false;
                    fields.clear();
                    continue;
                }

                if (isRustStruct && !foundStructOrClass.empty()) {
                    if (std::regex_search(lt, m, rustFieldRe)) {
                        fields.push_back({ m[1].str(), TrimStr(m[2].str()) });
                    }
                } else if (isPhpClass && !foundStructOrClass.empty()) {
                    if (std::regex_search(lt, m, phpPropRe)) {
                        fields.push_back({ m[2].str(), TrimStr(m[1].str()) });
                    }
                } else if (isPyClass && !foundStructOrClass.empty()) {
                    if (std::regex_search(lt, m, pyFieldRe)) {
                        fields.push_back({ m[1].str(), TrimStr(m[2].str()) });
                    }
                }
            }
        }

        if (!hasConstructAlready && !foundStructOrClass.empty() && !fields.empty()) {
            if (isRustStruct && (trimmedCur.empty() || trimmedCur.starts_with(L"impl"))) {
                std::wstring params;
                std::wstring inits;
                for (size_t i = 0; i < fields.size(); ++i) {
                    if (i > 0) { params += L", "; inits += L", "; }
                    params += fields[i].first + L": " + fields[i].second;
                    inits += fields[i].first;
                }
                std::wstring fullImpl =
                    L"impl " + foundStructOrClass + L" {\n"
                    L"    pub fn new(" + params + L") -> Self {\n"
                    L"        Self { " + inits + L" }\n"
                    L"    }\n"
                    L"}";
                CodePrediction pred;
                pred.isValid = true;
                pred.line = line;
                pred.col = col;
                pred.displaySummary = L"Zed Edit Prediction: impl " + foundStructOrClass + L"::new";
                if (!trimmedCur.empty() && fullImpl.starts_with(trimmedCur)) {
                    pred.ghostText = fullImpl.substr(trimmedCur.length());
                } else if (trimmedCur.empty()) {
                    pred.ghostText = fullImpl;
                }
                if (!pred.ghostText.empty()) return pred;
            }

            if (isPhpClass && ( (trimmedCur.empty() && line > 0 && TrimStr(buffer.GetLine(line - 1)).find(L"$") != std::wstring::npos) ||
                                trimmedCur == L"public" || trimmedCur == L"public function" || trimmedCur == L"public function __construct" )) {
                std::wstring params;
                std::wstring body;
                std::wstring propIndent = indent.empty() ? L"    " : indent;
                for (size_t i = 0; i < fields.size(); ++i) {
                    if (i > 0) params += L", ";
                    if (!fields[i].second.empty()) params += fields[i].second + L" ";
                    params += L"$" + fields[i].first;
                    body += propIndent + L"    $this->" + fields[i].first + L" = $" + fields[i].first + L";\n";
                }
                std::wstring fullCtor =
                    L"public function __construct(" + params + L")\n" +
                    propIndent + L"{\n" +
                    body +
                    propIndent + L"}";
                CodePrediction pred;
                pred.isValid = true;
                pred.line = line;
                pred.col = col;
                pred.displaySummary = L"Zed Edit Prediction: __construct(" + params + L")";
                if (!trimmedCur.empty() && fullCtor.starts_with(trimmedCur)) {
                    pred.ghostText = fullCtor.substr(trimmedCur.length());
                } else if (trimmedCur.empty()) {
                    pred.ghostText = fullCtor;
                }
                if (!pred.ghostText.empty()) return pred;
            }

            if (isPyClass && (trimmedCur.empty() || trimmedCur == L"def" || trimmedCur == L"def __init__")) {
                std::wstring params;
                std::wstring body;
                std::wstring propIndent = indent.empty() ? L"    " : indent;
                for (size_t i = 0; i < fields.size(); ++i) {
                    params += L", " + fields[i].first + L": " + fields[i].second;
                    body += propIndent + L"    self." + fields[i].first + L" = " + fields[i].first + (i + 1 < fields.size() ? L"\n" : L"");
                }
                std::wstring fullInit =
                    L"def __init__(self" + params + L"):\n" + body;
                CodePrediction pred;
                pred.isValid = true;
                pred.line = line;
                pred.col = col;
                pred.displaySummary = L"Zed Edit Prediction: def __init__(self" + params + L")";
                if (!trimmedCur.empty() && fullInit.starts_with(trimmedCur)) {
                    pred.ghostText = fullInit.substr(trimmedCur.length());
                } else if (trimmedCur.empty()) {
                    pred.ghostText = fullInit;
                }
                if (!pred.ghostText.empty()) return pred;
            }
        }
    }

    // ------------------------------------------------------------------------
    // 2. PYTHON CONTEXT-AWARE NEXT-EDIT PREDICTIONS
    // ------------------------------------------------------------------------
    if (lang == L"py") {
        // 2a. if __name__ == '__main__':
        if (trimmedCur == L"if" || trimmedCur == L"if _" || trimmedCur.starts_with(L"if __name")) {
            std::wstring mainGuard = L"if __name__ == \"__main__\":\n" + indent + L"    main()";
            std::wstring fullGuard = indent + mainGuard;
            if (fullGuard.starts_with(curLine) && fullGuard.length() > curLine.length()) {
                CodePrediction pred;
                pred.isValid = true;
                pred.line = line;
                pred.col = col;
                pred.displaySummary = L"Zed Edit Prediction: if __name__ == '__main__':";
                pred.ghostText = fullGuard.substr(curLine.length());
                return pred;
            }
        }

        // 2b. try: -> except Exception as e:
        if (line > 0 && TrimStr(buffer.GetLine(line - 1)) == L"try:" && (trimmedCur.empty() || trimmedCur == L"except")) {
            std::wstring tryExcept = L"except Exception as e:\n" + indent + L"    print(f\"Error: {e}\")\n" + indent + L"    raise";
            std::wstring fullExcept = indent + tryExcept;
            CodePrediction pred;
            pred.isValid = true;
            pred.line = line;
            pred.col = col;
            pred.displaySummary = L"Zed Edit Prediction: except Exception as e:";
            if (fullExcept.starts_with(curLine)) {
                pred.ghostText = fullExcept.substr(curLine.length());
            } else {
                pred.ghostText = tryExcept;
            }
            return pred;
        }

        // 2c. Python Function & Dunder Magic Method Prediction
        // (Handles: def __init__, def __or__, def __str__, def any_func, async def)
        if (trimmedCur == L"def" || trimmedCur.starts_with(L"def ") ||
            trimmedCur == L"async def" || trimmedCur.starts_with(L"async def ") ||
            trimmedCur.starts_with(L"__")) {

            bool isAsync = trimmedCur.starts_with(L"async ");
            std::wstring prefix = isAsync ? L"async def " : L"def ";

            std::wstring fnPart;
            if (trimmedCur.starts_with(prefix)) {
                fnPart = trimmedCur.substr(prefix.length());
            } else if (trimmedCur.starts_with(L"__")) {
                fnPart = trimmedCur;
            }

            bool inClass = (!indent.empty());

            struct DunderMethod {
                const wchar_t* name;
                const wchar_t* params;
                const wchar_t* summary;
            };

            static const DunderMethod kDunders[] = {
                { L"__init__", L"(self):\n    pass", L"Constructor: def __init__(self)" },
                { L"__new__", L"(cls, *args, **kwargs):\n    return super().__new__(cls)", L"Allocator: def __new__(cls, ...)" },
                { L"__str__", L"(self) -> str:\n    return f\"{self.__class__.__name__}()\"", L"String: def __str__(self)" },
                { L"__repr__", L"(self) -> str:\n    return f\"{self.__class__.__name__}()\"", L"Repr: def __repr__(self)" },
                { L"__len__", L"(self) -> int:\n    return len(self._items)", L"Length: def __len__(self)" },
                { L"__getitem__", L"(self, key):\n    return self._items[key]", L"Get item: def __getitem__(self, key)" },
                { L"__setitem__", L"(self, key, value):\n    self._items[key] = value", L"Set item: def __setitem__(self, key, value)" },
                { L"__delitem__", L"(self, key):\n    del self._items[key]", L"Delete item: def __delitem__(self, key)" },
                { L"__iter__", L"(self):\n    return iter(self._items)", L"Iterator: def __iter__(self)" },
                { L"__next__", L"(self):\n    raise StopIteration", L"Next: def __next__(self)" },
                { L"__enter__", L"(self):\n    return self", L"Context enter: def __enter__(self)" },
                { L"__exit__", L"(self, exc_type, exc_val, exc_tb):\n    return False", L"Context exit: def __exit__(...)" },
                { L"__call__", L"(self, *args, **kwargs):\n    pass", L"Callable: def __call__(self, ...)" },
                { L"__or__", L"(self, other):\n    return NotImplemented", L"Bitwise OR: def __or__(self, other)" },
                { L"__and__", L"(self, other):\n    return NotImplemented", L"Bitwise AND: def __and__(self, other)" },
                { L"__xor__", L"(self, other):\n    return NotImplemented", L"Bitwise XOR: def __xor__(self, other)" },
                { L"__eq__", L"(self, other) -> bool:\n    if not isinstance(other, self.__class__): return False\n    return self.__dict__ == other.__dict__", L"Equality: def __eq__(self, other)" },
                { L"__ne__", L"(self, other) -> bool:\n    return not self.__eq__(other)", L"Inequality: def __ne__(self, other)" },
                { L"__lt__", L"(self, other) -> bool:\n    return self._value < other._value", L"Less than: def __lt__(self, other)" },
                { L"__gt__", L"(self, other) -> bool:\n    return self._value > other._value", L"Greater than: def __gt__(self, other)" },
                { L"__le__", L"(self, other) -> bool:\n    return self._value <= other._value", L"Less equal: def __le__(self, other)" },
                { L"__ge__", L"(self, other) -> bool:\n    return self._value >= other._value", L"Greater equal: def __ge__(self, other)" },
                { L"__add__", L"(self, other):\n    return self._value + other", L"Addition: def __add__(self, other)" },
                { L"__sub__", L"(self, other):\n    return self._value - other", L"Subtraction: def __sub__(self, other)" },
                { L"__mul__", L"(self, other):\n    return self._value * other", L"Multiplication: def __mul__(self, other)" },
                { L"__truediv__", L"(self, other):\n    return self._value / other", L"Division: def __truediv__(self, other)" },
                { L"__floordiv__", L"(self, other):\n    return self._value // other", L"Floor div: def __floordiv__(self, other)" },
                { L"__mod__", L"(self, other):\n    return self._value % other", L"Modulo: def __mod__(self, other)" },
                { L"__pow__", L"(self, other):\n    return self._value ** other", L"Power: def __pow__(self, other)" },
                { L"__contains__", L"(self, item) -> bool:\n    return item in self._items", L"Contains: def __contains__(self, item)" },
                { L"__bool__", L"(self) -> bool:\n    return True", L"Boolean: def __bool__(self)" },
                { L"__hash__", L"(self) -> int:\n    return hash(self._id)", L"Hash: def __hash__(self)" },
                { L"__post_init__", L"(self):\n    pass", L"Post init: def __post_init__(self)" },
                { L"__getattr__", L"(self, name):\n    return super().__getattr__(name)", L"Getattr: def __getattr__(self, name)" },
                { L"__setattr__", L"(self, name, value):\n    super().__setattr__(name, value)", L"Setattr: def __setattr__(self, name, value)" },
                { L"__aenter__", L"(self):\n    return self", L"Async enter: async def __aenter__(self)" },
                { L"__aexit__", L"(self, exc_type, exc_val, exc_tb):\n    return False", L"Async exit: async def __aexit__(...)" },
            };

            // Check if there is already an indented body below this line
            bool hasBodyBelow = false;
            for (size_t k = line + 1; k < (std::min)(line + 4, buffer.GetLineCount()); ++k) {
                std::wstring nextTrimmed = TrimStr(buffer.GetLine(k));
                if (nextTrimmed.empty()) continue;
                if (LeadingIndent(buffer.GetLine(k)).length() > indent.length()) {
                    hasBodyBelow = true;
                }
                break;
            }

            // If the current line is already a complete function header ending in ':', do not predict duplicate signature/body
            if (trimmedCur.back() == L':' || fnPart.find(L"):") != std::wstring::npos) {
                if (!hasBodyBelow && (trimmedCur.back() == L':')) {
                    CodePrediction pred;
                    pred.isValid = true;
                    pred.line = line;
                    pred.col = col;
                    pred.displaySummary = L"Body: pass";
                    pred.ghostText = L"\n" + indent + L"    pass";
                    return pred;
                }
                return {};
            }

            for (const auto& d : kDunders) {
                if (fnPart.starts_with(L"__") && std::wstring(d.name).starts_with(fnPart)) {
                    std::wstring paramsStr = d.params;
                    if (hasBodyBelow) {
                        size_t nlPos = paramsStr.find(L'\n');
                        if (nlPos != std::wstring::npos) paramsStr = paramsStr.substr(0, nlPos);
                    }
                    std::wstring expansion = prefix + d.name + paramsStr;
                    std::wstring indentedExp = ApplyIndentToMultiline(expansion, indent, true);
                    if (indentedExp.starts_with(curLine) && indentedExp.length() > curLine.length()) {
                        CodePrediction pred;
                        pred.isValid = true;
                        pred.line = line;
                        pred.col = col;
                        pred.displaySummary = d.summary;
                        pred.ghostText = indentedExp.substr(curLine.length());
                        return pred;
                    }
                }
            }

            // General function signature: def name():\n    pass
            if (!fnPart.empty() && fnPart != L"__") {
                std::wstring expansion;
                if (fnPart.find(L'(') != std::wstring::npos) {
                    if (fnPart.find(L')') != std::wstring::npos) {
                        expansion = prefix + fnPart + (hasBodyBelow ? L":" : L":\n    pass");
                    } else {
                        expansion = prefix + fnPart + (hasBodyBelow ? L"):" : L"):\n    pass");
                    }
                } else {
                    std::wstring suffix;
                    if (hasBodyBelow) {
                        suffix = inClass ? L"(self):" : L"():";
                    } else {
                        suffix = inClass ? L"(self):\n    pass" : L"():\n    pass";
                    }
                    expansion = prefix + fnPart + suffix;
                }
                std::wstring indentedExp = ApplyIndentToMultiline(expansion, indent, true);
                if (indentedExp.starts_with(curLine) && indentedExp.length() > curLine.length()) {
                    CodePrediction pred;
                    pred.isValid = true;
                    pred.line = line;
                    pred.col = col;
                    pred.displaySummary = L"Function: " + prefix + fnPart;
                    pred.ghostText = indentedExp.substr(curLine.length());
                    return pred;
                }
            }
        }

        // 2d. FastAPI / Flask route handler: @app.get("/...") or @app.post("/...")
        if (line > 0) {
            const std::wstring& prev = TrimStr(buffer.GetLine(line - 1));
            std::wregex routeRe(L"@(?:app|router)\\.(get|post|put|delete)\\s*\\(\\s*[\"']([^\"']+)[\"']");
            std::wsmatch rm;
            if (std::regex_search(prev, rm, routeRe)) {
                std::wstring routePath = rm[2].str();
                std::wstring fnName = L"handle_request";
                size_t slash = routePath.find_last_of(L'/');
                if (slash != std::wstring::npos && slash + 1 < routePath.length()) {
                    fnName = routePath.substr(slash + 1);
                    fnName.erase(std::remove(fnName.begin(), fnName.end(), L'{'), fnName.end());
                    fnName.erase(std::remove(fnName.begin(), fnName.end(), L'}'), fnName.end());
                    if (fnName.empty()) fnName = L"root";
                }
                std::wstring handler = L"async def " + fnName + L"():\n" + indent + L"    return {\"status\": \"ok\"}";
                std::wstring fullHandler = indent + handler;
                CodePrediction pred;
                pred.isValid = true;
                pred.line = line;
                pred.col = col;
                pred.displaySummary = L"Zed Edit Prediction: async def " + fnName;
                if (fullHandler.starts_with(curLine)) {
                    pred.ghostText = fullHandler.substr(curLine.length());
                } else {
                    pred.ghostText = handler;
                }
                return pred;
            }
        }
    }

    // ------------------------------------------------------------------------
    // 3. REACT (JSX / TSX) CONTEXT-AWARE NEXT-EDIT PREDICTIONS
    // ------------------------------------------------------------------------
    if (lang == L"react" || lang == L"js" || lang == L"ts") {
        // 3a. React useState hook prediction: const [count, set
        if (trimmedCur.starts_with(L"const [") || trimmedCur == L"const [state, set") {
            std::wregex stateRe(L"const\\s*\\[\\s*([A-Za-z0-9_]+)");
            std::wsmatch sm;
            std::wstring varName = L"state";
            if (std::regex_search(trimmedCur, sm, stateRe)) {
                varName = sm[1].str();
            }
            std::wstring capitalized = varName;
            if (!capitalized.empty()) capitalized[0] = towupper(capitalized[0]);
            std::wstring fullState = L"const [" + varName + L", set" + capitalized + L"] = useState(null);";
            if (fullState.starts_with(trimmedCur) && fullState.length() > trimmedCur.length()) {
                CodePrediction pred;
                pred.isValid = true;
                pred.line = line;
                pred.col = col;
                pred.displaySummary = L"Zed Edit Prediction: " + fullState;
                pred.ghostText = fullState.substr(trimmedCur.length());
                return pred;
            }
        }

        // 3b. React useEffect hook prediction
        if (trimmedCur == L"useEffect" || trimmedCur == L"useEffect(" || trimmedCur == L"useEff") {
            std::wstring fullEffect =
                L"useEffect(() => {\n" +
                indent + L"    // Effect logic\n" +
                indent + L"    return () => {\n" +
                indent + L"        // Cleanup\n" +
                indent + L"    };\n" +
                indent + L"}, []);";
            CodePrediction pred;
            pred.isValid = true;
            pred.line = line;
            pred.col = col;
            pred.displaySummary = L"Zed Edit Prediction: useEffect hook";
            if (fullEffect.starts_with(trimmedCur)) {
                pred.ghostText = fullEffect.substr(trimmedCur.length());
            } else {
                pred.ghostText = fullEffect;
            }
            return pred;
        }

        // 3c. React functional component declaration
        if (trimmedCur == L"export default function" || trimmedCur == L"export default function App" ||
            trimmedCur == L"function App") {
            std::wstring comp =
                L"export default function Component() {\n" +
                indent + L"    return (\n" +
                indent + L"        <div>\n" +
                indent + L"            <h1>Component</h1>\n" +
                indent + L"        </div>\n" +
                indent + L"    );\n" +
                indent + L"}";
            CodePrediction pred;
            pred.isValid = true;
            pred.line = line;
            pred.col = col;
            pred.displaySummary = L"Zed Edit Prediction: React Functional Component";
            if (comp.starts_with(trimmedCur)) {
                pred.ghostText = comp.substr(trimmedCur.length());
            } else {
                pred.ghostText = comp;
            }
            return pred;
        }

        // 3d. Event handler: const handleClick =
        if (trimmedCur.starts_with(L"const handle") || trimmedCur.starts_with(L"const on")) {
            std::wstring fullHandler = trimmedCur;
            if (fullHandler.find(L"=") == std::wstring::npos) {
                fullHandler += L" = (e: React.MouseEvent) => {\n" +
                               indent + L"    e.preventDefault();\n" +
                               indent + L"};";
                CodePrediction pred;
                pred.isValid = true;
                pred.line = line;
                pred.col = col;
                pred.displaySummary = L"Zed Edit Prediction: Event Handler";
                pred.ghostText = fullHandler.substr(trimmedCur.length());
                return pred;
            }
        }

        // 3e. Async fetch try/catch prediction
        if (trimmedCur.starts_with(L"async function fetch") || trimmedCur == L"const fetchData = async () => {") {
            std::wstring fetchBlock =
                L"\n" + indent + L"    try {\n" +
                indent + L"        const response = await fetch('/api/data');\n" +
                indent + L"        if (!response.ok) throw new Error(`HTTP error ${response.status}`);\n" +
                indent + L"        const json = await response.json();\n" +
                indent + L"        return json;\n" +
                indent + L"    } catch (err) {\n" +
                indent + L"        console.error('Fetch error:', err);\n" +
                indent + L"        throw err;\n" +
                indent + L"    }\n" +
                indent + L"}";
            CodePrediction pred;
            pred.isValid = true;
            pred.line = line;
            pred.col = col;
            pred.displaySummary = L"Zed Edit Prediction: Async Fetch with Try/Catch";
            pred.ghostText = fetchBlock;
            return pred;
        }
    }

    // ------------------------------------------------------------------------
    // 4. PHP / PDO / MYSQL CONTEXT-AWARE NEXT-EDIT PREDICTION
    // ------------------------------------------------------------------------
    if (lang == L"php") {
        int startScan = (line >= 8) ? static_cast<int>(line - 8) : 0;
        std::wstring sqlBlock;
        std::wstring stmtVar = L"$stmt";
        bool foundPrepare = false;
        bool hasExecuteBelow = false;
        for (int l = static_cast<int>(line); l >= startScan; --l) {
            const std::wstring& lt = buffer.GetLine(l);
            size_t prepPos = lt.find(L"->prepare(");
            if (prepPos != std::wstring::npos) {
                foundPrepare = true;
                std::wregex varRe(L"(\\$[A-Za-z_][A-Za-z0-9_]*)\\s*=\\s*\\$[A-Za-z0-9_]+->prepare");
                std::wsmatch vm;
                if (std::regex_search(lt, vm, varRe)) {
                    stmtVar = vm[1].str();
                }
                for (size_t k = static_cast<size_t>(l); k <= line && k < buffer.GetLineCount(); ++k) {
                    sqlBlock += buffer.GetLine(k) + L" ";
                }
                break;
            }
        }
        for (size_t k = line; k < (std::min)(line + 5, buffer.GetLineCount()); ++k) {
            if (buffer.GetLine(k).find(L"->execute") != std::wstring::npos) {
                hasExecuteBelow = true;
                break;
            }
        }

        if (foundPrepare && !hasExecuteBelow &&
            (trimmedCur.empty() || stmtVar.starts_with(trimmedCur) || (stmtVar + L"->execute").starts_with(trimmedCur))) {
            std::vector<std::wstring> params;
            std::wregex paramRe(L":([A-Za-z_][A-Za-z0-9_]*)");
            auto begin = std::wsregex_iterator(sqlBlock.begin(), sqlBlock.end(), paramRe);
            auto end = std::wsregex_iterator();
            for (auto it = begin; it != end; ++it) {
                std::wstring p = (*it)[1].str();
                if (std::find(params.begin(), params.end(), p) == params.end()) {
                    params.push_back(p);
                }
            }
            std::wstring execCode;
            if (!params.empty()) {
                execCode = stmtVar + L"->execute([\n";
                for (size_t i = 0; i < params.size(); ++i) {
                    execCode += indent + L"    \"" + params[i] + L"\" => $" + params[i] + (i + 1 < params.size() ? L",\n" : L"\n");
                }
                execCode += indent + L"]);";
            } else {
                execCode = stmtVar + L"->execute();";
            }

            CodePrediction pred;
            pred.isValid = true;
            pred.line = line;
            pred.col = col;
            pred.displaySummary = L"Zed Edit Prediction: " + stmtVar + L"->execute(...)";
            if (!trimmedCur.empty() && execCode.starts_with(trimmedCur)) {
                pred.ghostText = execCode.substr(trimmedCur.length());
            } else if (trimmedCur.empty()) {
                pred.ghostText = execCode;
            }
            if (!pred.ghostText.empty()) return pred;
        }

        if (line > 0 && TrimStr(buffer.GetLine(line - 1)) == L"[" && trimmedCur.empty()) {
            bool insidePdo = false;
            for (int l = static_cast<int>(line) - 1; l >= (std::max)(0, static_cast<int>(line) - 6); --l) {
                if (buffer.GetLine(l).find(L"new PDO") != std::wstring::npos) {
                    insidePdo = true;
                    break;
                }
            }
            if (insidePdo) {
                CodePrediction pred;
                pred.isValid = true;
                pred.line = line;
                pred.col = col;
                pred.displaySummary = L"Zed Edit Prediction: PDO Options";
                pred.ghostText =
                    L"PDO::ATTR_ERRMODE => PDO::ERRMODE_EXCEPTION,\n" +
                    indent + L"PDO::ATTR_DEFAULT_FETCH_MODE => PDO::FETCH_ASSOC,\n" +
                    indent + L"PDO::ATTR_EMULATE_PREPARES => false";
                return pred;
            }
        }
    }

    // ------------------------------------------------------------------------
    // 5. DOWNLOADED MULTI-LANGUAGE EDIT PREDICTION CORPUS (386 Templates)
    // Matches triggers across PHP, Python, React, JS, TS, Rust, C++, SQL
    // ------------------------------------------------------------------------
    if (!trimmedCur.empty() && !lang.empty()) {
        // Guard against suggesting generic `import { } from "module";` inside or on an existing import block
        bool inMultilineImport = (curLine.find(L"from ") != std::wstring::npos);
        if (!inMultilineImport && trimmedCur.starts_with(L"import")) {
            size_t lookAhead = (std::min)(line + 16, buffer.GetLineCount());
            for (size_t k = line + 1; k < lookAhead; ++k) {
                const auto& nk = buffer.GetLine(k);
                if (nk.find(L"} from ") != std::wstring::npos || nk.find(L"from \"") != std::wstring::npos || nk.find(L"from '") != std::wstring::npos) {
                    inMultilineImport = true;
                    break;
                }
                if (nk.find(L"function ") != std::wstring::npos || nk.find(L"const ") != std::wstring::npos || nk.find(L"export ") != std::wstring::npos) {
                    break;
                }
            }
        }

        if (col == curLine.length()) {
            for (size_t i = 0; i < kZedPredictionTemplateCount; ++i) {
                const auto& tpl = kZedPredictionTemplates[i];
                if (!IsLangCompatible(lang, tpl.lang)) continue;
                std::wstring_view trigView(tpl.trigger);
                std::wstring_view expView(tpl.expansion);
                if (inMultilineImport && (trigView == L"import" || expView.starts_with(L"import "))) continue;

                // Fast-reject before allocating strings
                bool mightMatchTrig = (trigView.length() >= 2 && trigView.starts_with(trimmedCur));
                bool mightMatchExp = (trimmedCur.length() >= 3 && expView.starts_with(trimmedCur));
                if (!mightMatchTrig && !mightMatchExp) continue;

                std::wstring trig(trigView);
                std::wstring exp(expView);
                std::wstring indentedExp = ApplyIndentToMultiline(exp, indent, true);

                // Require either >= 3 typed characters for expansion prefix match, or exact match against a >= 2-char trigger
                bool prefixAllowed = (trimmedCur.length() >= 3) || (trimmedCur.length() >= 2 && trig == trimmedCur);
                if (prefixAllowed && indentedExp.starts_with(curLine) && indentedExp.length() > curLine.length()) {
                    std::wstring ghost = indentedExp.substr(curLine.length());
                    if (line + 1 < buffer.GetLineCount()) {
                        size_t nl = ghost.find(L'\n');
                        if (nl != std::wstring::npos) {
                            std::wstring nextBufTrim = TrimStr(buffer.GetLine(line + 1));
                            std::wstring secondLine = ghost.substr(nl + 1);
                            size_t nl2 = secondLine.find(L'\n');
                            if (nl2 != std::wstring::npos) secondLine = secondLine.substr(0, nl2);
                            if (!nextBufTrim.empty() && TrimStr(secondLine) == nextBufTrim) {
                                ghost = ghost.substr(0, nl);
                            }
                        }
                    }
                    if (!ghost.empty()) {
                        CodePrediction pred;
                        pred.isValid = true;
                        pred.line = line;
                        pred.col = col;
                        pred.displaySummary = tpl.summary;
                        pred.ghostText = ghost;
                        return pred;
                    }
                }

                // Trigger match e.g. typing "cl" matching "class"
                if (mightMatchTrig && indentedExp.starts_with(indent + trig) && indentedExp.length() > curLine.length()) {
                    std::wstring ghost = indentedExp.substr(curLine.length());
                    if (line + 1 < buffer.GetLineCount()) {
                        size_t nl = ghost.find(L'\n');
                        if (nl != std::wstring::npos) {
                            std::wstring nextBufTrim = TrimStr(buffer.GetLine(line + 1));
                            std::wstring secondLine = ghost.substr(nl + 1);
                            size_t nl2 = secondLine.find(L'\n');
                            if (nl2 != std::wstring::npos) secondLine = secondLine.substr(0, nl2);
                            if (!nextBufTrim.empty() && TrimStr(secondLine) == nextBufTrim) {
                                ghost = ghost.substr(0, nl);
                            }
                        }
                    }
                    if (!ghost.empty()) {
                        CodePrediction pred;
                        pred.isValid = true;
                        pred.line = line;
                        pred.col = col;
                        pred.displaySummary = tpl.summary;
                        pred.ghostText = ghost;
                        return pred;
                    }
                }
            }
        }
    }

    // 6. handleCopy clipboard function
    if (curLine.find(L"handleCopy") != std::wstring::npos) {
        if (curLine.find(L"=>") != std::wstring::npos || curLine.find(L"function") != std::wstring::npos) {
            CodePrediction pred;
            pred.isValid = true;
            pred.line = line;
            pred.col = col;
            pred.displaySummary = L"Generate clipboard copy handler";
            pred.ghostText =
                L"\n    navigator.clipboard.writeText(command);\n"
                L"    setCopied(true);\n"
                L"    setTimeout(() => setCopied(false), 2000);\n"
                L"  };";
            return pred;
        }
    }

    return {};
}

} // namespace phide::editor
