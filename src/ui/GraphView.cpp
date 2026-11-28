/**
 * @file GraphView.cpp
 * @brief Obsidian-styled interactive File Network Graph View implementation.
 */

#include "phide/ui/GraphView.hpp"
#include "phide/workspace/IgnoreEngine.hpp"
#include <cmath>
#include <algorithm>
#include <filesystem>
#include <sstream>
#include <fstream>
#include <iostream>
#include <unordered_map>
#include <unordered_set>

namespace phide::ui {

GraphView::GraphView() {
    RefreshFromWorkspace(L"");
}

D2D1_COLOR_F GraphView::GetExtensionColor(const std::wstring& ext, bool isDir) {
    if (isDir) {
        return D2D1::ColorF(0.98f, 0.42f, 0.42f, 1.0f); // Crimson / Coral
    }
    if (ext == L"php") {
        return D2D1::ColorF(0.68f, 0.58f, 0.98f, 1.0f); // Soft Purple / Violet
    } else if (ext == L"js" || ext == L"ts" || ext == L"jsx" || ext == L"tsx") {
        return D2D1::ColorF(0.98f, 0.82f, 0.16f, 1.0f); // Vibrant Yellow / Gold
    } else if (ext == L"css" || ext == L"scss" || ext == L"less") {
        return D2D1::ColorF(0.25f, 0.75f, 0.98f, 1.0f); // Sky Blue
    } else if (ext == L"html" || ext == L"htm") {
        return D2D1::ColorF(0.98f, 0.56f, 0.22f, 1.0f); // Coral / Orange
    } else if (ext == L"sql" || ext == L"db") {
        return D2D1::ColorF(0.20f, 0.84f, 0.62f, 1.0f); // Emerald / Mint
    } else if (ext == L"json" || ext == L"yaml" || ext == L"yml" || ext == L"xml") {
        return D2D1::ColorF(0.22f, 0.84f, 0.78f, 1.0f); // Cyan / Teal
    } else if (ext == L"md" || ext == L"txt" || ext == L"log") {
        return D2D1::ColorF(0.96f, 0.45f, 0.72f, 1.0f); // Pink / Rose
    } else if (ext == L"py") {
        return D2D1::ColorF(0.98f, 0.76f, 0.18f, 1.0f); // Warm Amber
    } else if (ext == L"cpp" || ext == L"hpp" || ext == L"c" || ext == L"h") {
        return D2D1::ColorF(0.38f, 0.65f, 0.98f, 1.0f); // Cobalt Blue
    }
    return D2D1::ColorF(0.70f, 0.75f, 0.82f, 1.0f); // Lavender Slate
}

std::vector<std::string> GraphView::ExtractReferencedTargets(const std::string& content, const std::wstring& ext) {
    std::vector<std::string> refs;

    auto addCleanRef = [&refs](std::string raw) {
        // Strip query parameters (?...) and anchor fragments (#...)
        auto qPos = raw.find_first_of("?#");
        if (qPos != std::string::npos) raw.erase(qPos);

        // Normalize backslashes to forward slashes
        for (char& c : raw) {
            if (c == '\\') c = '/';
        }

        // Trim leading and trailing whitespace, quotes, and punctuation
        while (!raw.empty() && (isspace(static_cast<unsigned char>(raw.front())) || raw.front() == '\'' || raw.front() == '"')) {
            raw.erase(raw.begin());
        }
        while (!raw.empty() && (isspace(static_cast<unsigned char>(raw.back())) || raw.back() == '\'' || raw.back() == '"' || raw.back() == ';')) {
            raw.pop_back();
        }

        // Trim leading ./ or /
        if (raw.rfind("./", 0) == 0) raw.erase(0, 2);
        else if (raw.rfind("/", 0) == 0) raw.erase(0, 1);

        // Lowercase
        for (char& c : raw) {
            c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
        }

        if (raw.length() >= 2) {
            refs.push_back(std::move(raw));
        }
    };

    // 1. Markdown (.md, .markdown) and Plain Text (.txt, .log):
    // ONLY explicit Obsidian wiki-links [[target]] or Markdown links [text](target)!
    // Casual English prose mentions (e.g. "Check config.php credentials") are strictly IGNORED!
    if (ext == L"md" || ext == L"markdown" || ext == L"txt" || ext == L"log") {
        // A. Obsidian Wiki-links: [[target]], [[target|alias]], [[target#heading]]
        size_t pos = 0;
        while ((pos = content.find("[[", pos)) != std::string::npos) {
            size_t endPos = content.find("]]", pos + 2);
            if (endPos == std::string::npos) break;

            std::string link = content.substr(pos + 2, endPos - (pos + 2));
            auto pipePos = link.find_first_of("|#");
            if (pipePos != std::string::npos) link.erase(pipePos);
            addCleanRef(link);
            pos = endPos + 2;
        }

        // B. Markdown links: [title](target) or ![img](target)
        pos = 0;
        while ((pos = content.find("](", pos)) != std::string::npos) {
            size_t endPos = content.find(")", pos + 2);
            if (endPos == std::string::npos) break;

            std::string link = content.substr(pos + 2, endPos - (pos + 2));
            // Filter out external URLs and mailto
            if (link.rfind("http://", 0) != 0 && link.rfind("https://", 0) != 0 && link.rfind("mailto:", 0) != 0) {
                addCleanRef(link);
            }
            pos = endPos + 1;
        }

        return refs;
    }

    // 2. PHP files (.php, .phtml, .inc):
    if (ext == L"php" || ext == L"phtml" || ext == L"inc") {
        // A. require, require_once, include, include_once
        // Matches e.g. require 'config.php'; or require __DIR__ . '/config.php';
        const char* const incKws[] = { "require_once", "include_once", "require", "include" };
        for (const char* kw : incKws) {
            size_t kwLen = strlen(kw);
            size_t pos = 0;
            while ((pos = content.find(kw, pos)) != std::string::npos) {
                bool validBefore = (pos == 0 || (!isalnum(static_cast<unsigned char>(content[pos - 1])) && content[pos - 1] != '_'));
                bool validAfter = (pos + kwLen < content.length() && (isspace(static_cast<unsigned char>(content[pos + kwLen])) || content[pos + kwLen] == '('));

                if (validBefore && validAfter) {
                    size_t stmtEnd = content.find_first_of(";\n\r?>", pos + kwLen);
                    if (stmtEnd == std::string::npos) stmtEnd = content.length();

                    // Find quoted strings inside statement: '...' or "..."
                    for (size_t k = pos + kwLen; k < stmtEnd; ++k) {
                        char q = content[k];
                        if (q == '\'' || q == '"') {
                            size_t qEnd = content.find(q, k + 1);
                            if (qEnd != std::string::npos && qEnd <= stmtEnd) {
                                std::string lit = content.substr(k + 1, qEnd - (k + 1));
                                addCleanRef(lit);
                                k = qEnd;
                            }
                        }
                    }
                }
                pos += kwLen;
            }
        }

        // B. HTML / View attributes in PHP: href="...", src="...", action="..."
        const char* const attrs[] = { "href=", "src=", "action=" };
        for (const char* attr : attrs) {
            size_t attrLen = strlen(attr);
            size_t pos = 0;
            while ((pos = content.find(attr, pos)) != std::string::npos) {
                size_t valStart = pos + attrLen;
                if (valStart < content.length() && (content[valStart] == '\'' || content[valStart] == '"')) {
                    char q = content[valStart];
                    size_t valEnd = content.find(q, valStart + 1);
                    if (valEnd != std::string::npos) {
                        std::string val = content.substr(valStart + 1, valEnd - (valStart + 1));
                        if (val.rfind("http://", 0) != 0 && val.rfind("https://", 0) != 0 && val.rfind("#", 0) != 0 && val.rfind("javascript:", 0) != 0) {
                            addCleanRef(val);
                        }
                    }
                }
                pos += attrLen;
            }
        }

        // C. HTTP Navigation / Redirects: header('Location: index.php')
        size_t locPos = 0;
        while ((locPos = content.find("Location:", locPos)) != std::string::npos) {
            size_t targetStart = locPos + 9;
            while (targetStart < content.length() && isspace(static_cast<unsigned char>(content[targetStart]))) {
                targetStart++;
            }
            size_t targetEnd = content.find_first_of("'\";\r\n", targetStart);
            if (targetEnd != std::string::npos && targetEnd > targetStart) {
                std::string redir = content.substr(targetStart, targetEnd - targetStart);
                if (redir.rfind("http://", 0) != 0 && redir.rfind("https://", 0) != 0) {
                    addCleanRef(redir);
                }
            }
            locPos += 9;
        }

        return refs;
    }

    // 3. JavaScript / TypeScript (.js, .jsx, .ts, .tsx, .mjs, .cjs):
    if (ext == L"js" || ext == L"jsx" || ext == L"ts" || ext == L"tsx" || ext == L"mjs" || ext == L"cjs") {
        // A. import ... from '...'
        size_t pos = 0;
        while ((pos = content.find("import", pos)) != std::string::npos) {
            bool validBefore = (pos == 0 || !isalnum(static_cast<unsigned char>(content[pos - 1])));
            bool validAfter = (pos + 6 < content.length() && (isspace(static_cast<unsigned char>(content[pos + 6])) || content[pos + 6] == '('));
            if (validBefore && validAfter) {
                size_t stmtEnd = content.find_first_of(";\n\r", pos + 6);
                if (stmtEnd == std::string::npos) stmtEnd = content.length();

                size_t lastQ1 = content.find_last_of("'", stmtEnd);
                size_t lastQ2 = content.find_last_of("\"", stmtEnd);
                size_t qEnd = (lastQ1 != std::string::npos && lastQ1 > pos) ? lastQ1 : (lastQ2 != std::string::npos && lastQ2 > pos ? lastQ2 : std::string::npos);
                if (qEnd != std::string::npos) {
                    char q = content[qEnd];
                    size_t qStart = content.rfind(q, qEnd - 1);
                    if (qStart != std::string::npos && qStart >= pos) {
                        std::string targetRaw = content.substr(qStart + 1, qEnd - (qStart + 1));
                        bool isLocalRef = (targetRaw.rfind("./", 0) == 0 || targetRaw.rfind("../", 0) == 0 ||
                                           targetRaw.rfind("@/", 0) == 0 || targetRaw.rfind("~/", 0) == 0 ||
                                           targetRaw.find('.') != std::string::npos);
                        if (isLocalRef) {
                            addCleanRef(targetRaw);
                        }
                    }
                }
            }
            pos += 6;
        }

        // B. require('...')
        pos = 0;
        while ((pos = content.find("require", pos)) != std::string::npos) {
            bool validBefore = (pos == 0 || !isalnum(static_cast<unsigned char>(content[pos - 1])));
            if (validBefore && pos + 7 < content.length()) {
                size_t pOpen = content.find('(', pos + 7);
                if (pOpen != std::string::npos && pOpen <= pos + 9) {
                    size_t pClose = content.find(')', pOpen + 1);
                    if (pClose != std::string::npos) {
                        for (size_t k = pOpen + 1; k < pClose; ++k) {
                            char q = content[k];
                            if (q == '\'' || q == '"') {
                                size_t qEnd = content.find(q, k + 1);
                                if (qEnd != std::string::npos && qEnd <= pClose) {
                                    std::string targetRaw = content.substr(k + 1, qEnd - (k + 1));
                                    bool isLocalRef = (targetRaw.rfind("./", 0) == 0 || targetRaw.rfind("../", 0) == 0 ||
                                                       targetRaw.rfind("@/", 0) == 0 || targetRaw.rfind("~/", 0) == 0 ||
                                                       targetRaw.find('.') != std::string::npos);
                                    if (isLocalRef) {
                                        addCleanRef(targetRaw);
                                    }
                                    break;
                                }
                            }
                        }
                    }
                }
            }
            pos += 7;
        }

        return refs;
    }

    // 4. HTML files (.html, .htm):
    if (ext == L"html" || ext == L"htm") {
        const char* const attrs[] = { "href=", "src=", "action=" };
        for (const char* attr : attrs) {
            size_t attrLen = strlen(attr);
            size_t pos = 0;
            while ((pos = content.find(attr, pos)) != std::string::npos) {
                size_t valStart = pos + attrLen;
                if (valStart < content.length() && (content[valStart] == '\'' || content[valStart] == '"')) {
                    char q = content[valStart];
                    size_t valEnd = content.find(q, valStart + 1);
                    if (valEnd != std::string::npos) {
                        std::string val = content.substr(valStart + 1, valEnd - (valStart + 1));
                        if (val.rfind("http://", 0) != 0 && val.rfind("https://", 0) != 0 && val.rfind("#", 0) != 0 && val.rfind("javascript:", 0) != 0) {
                            addCleanRef(val);
                        }
                    }
                }
                pos += attrLen;
            }
        }
        return refs;
    }

    // 5. CSS files (.css, .scss, .less):
    if (ext == L"css" || ext == L"scss" || ext == L"less") {
        size_t pos = 0;
        while ((pos = content.find("@import", pos)) != std::string::npos) {
            size_t stmtEnd = content.find_first_of(";\n\r", pos + 7);
            if (stmtEnd == std::string::npos) stmtEnd = content.length();
            for (size_t k = pos + 7; k < stmtEnd; ++k) {
                char q = content[k];
                if (q == '\'' || q == '"') {
                    size_t qEnd = content.find(q, k + 1);
                    if (qEnd != std::string::npos && qEnd <= stmtEnd) {
                        addCleanRef(content.substr(k + 1, qEnd - (k + 1)));
                        break;
                    }
                }
            }
            pos += 7;
        }
        return refs;
    }

    // 6. C/C++ files (.c, .cpp, .cc, .cxx, .h, .hpp, .hxx):
    if (ext == L"c" || ext == L"cpp" || ext == L"cc" || ext == L"cxx" || ext == L"h" || ext == L"hpp" || ext == L"hxx") {
        size_t pos = 0;
        while ((pos = content.find("#include", pos)) != std::string::npos) {
            size_t rest = pos + 8;
            while (rest < content.length() && isspace(static_cast<unsigned char>(content[rest]))) {
                rest++;
            }
            if (rest < content.length() && (content[rest] == '"' || content[rest] == '<')) {
                char closer = (content[rest] == '"') ? '"' : '>';
                size_t closePos = content.find(closer, rest + 1);
                if (closePos != std::string::npos) {
                    addCleanRef(content.substr(rest + 1, closePos - (rest + 1)));
                }
            }
            pos += 8;
        }
        return refs;
    }

    // 7. Python files (.py):
    if (ext == L"py") {
        size_t pos = 0;
        while (pos < content.length()) {
            size_t lineEnd = content.find_first_of("\r\n", pos);
            if (lineEnd == std::string::npos) lineEnd = content.length();
            std::string line = content.substr(pos, lineEnd - pos);
            size_t startIdx = 0;
            while (startIdx < line.length() && isspace(static_cast<unsigned char>(line[startIdx]))) startIdx++;
            if (line.rfind("from ", startIdx) == startIdx) {
                size_t modStart = startIdx + 5;
                while (modStart < line.length() && (line[modStart] == '.' || isspace(static_cast<unsigned char>(line[modStart])))) modStart++;
                size_t modEnd = line.find_first_of(" \t", modStart);
                if (modEnd != std::string::npos) {
                    std::string mod = line.substr(modStart, modEnd - modStart);
                    if (!mod.empty()) addCleanRef(mod + ".py");
                }
            } else if (line.rfind("import ", startIdx) == startIdx) {
                size_t modStart = startIdx + 7;
                while (modStart < line.length() && isspace(static_cast<unsigned char>(line[modStart]))) modStart++;
                size_t modEnd = line.find_first_of(" \t,", modStart);
                if (modEnd == std::string::npos) modEnd = line.length();
                std::string mod = line.substr(modStart, modEnd - modStart);
                if (!mod.empty()) addCleanRef(mod + ".py");
            }
            pos = lineEnd + 1;
        }
        return refs;
    }

    return refs;
}

bool GraphView::MatchesCandidate(const std::string& ref, const std::wstring& candLabel, const std::wstring& candRelPath) {
    if (ref.empty()) return false;

    // Convert candidate label and relative path to lowercase std::string with '/'
    std::string labelA;
    labelA.reserve(candLabel.length());
    for (wchar_t wc : candLabel) {
        labelA.push_back(static_cast<char>(towlower(wc)));
    }

    std::string relA;
    relA.reserve(candRelPath.length());
    for (wchar_t wc : candRelPath) {
        wchar_t low = towlower(wc);
        if (low == L'\\') low = L'/';
        relA.push_back(static_cast<char>(low));
    }
    while (relA.rfind("./", 0) == 0) relA.erase(0, 2);
    while (relA.rfind("/", 0) == 0) relA.erase(0, 1);

    // Clean reference (strip ./, ../, @/, ~/)
    std::string cleanRef = ref;
    for (char& c : cleanRef) {
        c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    }
    while (cleanRef.rfind("./", 0) == 0) cleanRef.erase(0, 2);
    while (cleanRef.rfind("../", 0) == 0) cleanRef.erase(0, 3);
    while (cleanRef.rfind("@/", 0) == 0) cleanRef.erase(0, 2);
    while (cleanRef.rfind("~/", 0) == 0) cleanRef.erase(0, 2);
    while (cleanRef.rfind("/", 0) == 0) cleanRef.erase(0, 1);

    // Basename of extracted ref
    std::string refBase = cleanRef;
    auto lastSlash = refBase.find_last_of('/');
    if (lastSlash != std::string::npos) {
        refBase = refBase.substr(lastSlash + 1);
    }

    // 1. Exact relative path match (e.g. "assets/style.css" == "assets/style.css")
    if (cleanRef == relA) return true;

    // 2. Relative path match without extension (e.g. "components/ui/button" matches "components/ui/button.tsx")
    if (!cleanRef.empty() && relA.rfind(cleanRef, 0) == 0) {
        if (relA.length() > cleanRef.length() && relA[cleanRef.length()] == '.') {
            return true;
        }
    }

    // 3. Exact filename match (e.g. "config.php" == "config.php", "style.css" == "style.css")
    if (refBase == labelA) return true;

    // 4. Stem match (for JS imports without extension e.g. import './app' or wiki-links [[config]])
    auto dotCand = labelA.find_last_of('.');
    std::string candStem = (dotCand != std::string::npos) ? labelA.substr(0, dotCand) : labelA;
    auto dotRef = refBase.find_last_of('.');
    std::string refStem = (dotRef != std::string::npos) ? refBase.substr(0, dotRef) : refBase;

    if (refStem.length() >= 2 && refStem == candStem) {
        return true;
    }

    return false;
}

void GraphView::ParseFileDependencies() {
    m_edges.clear();
    for (auto& n : m_nodes) {
        n.neighbors.clear();
    }
    if (m_nodes.empty()) return;

    std::unordered_set<uint64_t> edgeSet;
    edgeSet.reserve(m_nodes.size() * 4);

    auto addEdge = [this, &edgeSet](size_t a, size_t b) {
        if (a >= m_nodes.size() || b >= m_nodes.size() || a == b) return;
        uint64_t key = ((uint64_t)(std::min)(a, b) << 32) | (uint64_t)(std::max)(a, b);
        if (!edgeSet.insert(key).second) return;
        m_edges.push_back({ a, b, 1.0f });
        m_nodes[a].neighbors.push_back(b);
        m_nodes[b].neighbors.push_back(a);
    };

    // Precompute lowercase normalized paths, stems, and labels ONCE for all nodes
    struct NodeLookupInfo {
        std::string labelA;
        std::string relA;
        std::string stemA;
    };
    std::vector<NodeLookupInfo> nodeInfo(m_nodes.size());
    std::unordered_map<std::string, std::vector<size_t>> byRelExact;
    std::unordered_map<std::string, std::vector<size_t>> byRelNoExt;
    std::unordered_map<std::string, std::vector<size_t>> byLabel;
    std::unordered_map<std::string, std::vector<size_t>> byStem;

    std::vector<std::string> fileContents(m_nodes.size());
    std::filesystem::path rootP = m_currentRootPath;
    std::error_code ec;

    for (size_t i = 0; i < m_nodes.size(); ++i) {
        const auto& node = m_nodes[i];
        if (node.isDirectory) continue;

        // Label
        std::string lA;
        lA.reserve(node.label.length());
        for (wchar_t wc : node.label) lA.push_back(static_cast<char>(towlower(wc)));
        nodeInfo[i].labelA = lA;
        byLabel[lA].push_back(i);

        // Stem
        auto dotPos = lA.find_last_of('.');
        std::string stemA = (dotPos != std::string::npos) ? lA.substr(0, dotPos) : lA;
        nodeInfo[i].stemA = stemA;
        if (stemA.length() >= 2) {
            byStem[stemA].push_back(i);
        }

        // Relative path
        std::wstring rW = node.label;
        std::wstring pStr = node.id;
        std::wstring rootStr = rootP.wstring();
        if (!rootStr.empty() && pStr.rfind(rootStr, 0) == 0) {
            rW = pStr.substr(rootStr.length());
            while (!rW.empty() && (rW[0] == L'\\' || rW[0] == L'/')) rW.erase(0, 1);
        }

        bool isCodeExt = (node.ext == L"js" || node.ext == L"jsx" || node.ext == L"ts" || node.ext == L"tsx" ||
                          node.ext == L"mjs" || node.ext == L"cjs" || node.ext == L"css" || node.ext == L"scss" ||
                          node.ext == L"less" || node.ext == L"html" || node.ext == L"htm" || node.ext == L"php" ||
                          node.ext == L"py" || node.ext == L"json" || node.ext == L"vue" || node.ext == L"svelte");
        if (isCodeExt) {
            FILE* fp = nullptr;
            if (_wfopen_s(&fp, node.id.c_str(), L"rb") == 0 && fp) {
                // Fast header read: dependencies (imports, requires, links) are at the top of code files
                char readBuf[16384];
                size_t readBytes = fread(readBuf, 1, sizeof(readBuf), fp);
                if (readBytes > 0) {
                    fileContents[i].assign(readBuf, readBytes);
                }
                fclose(fp);
            }
        }

        std::string rA;
        rA.reserve(rW.length());
        for (wchar_t wc : rW) {
            wchar_t low = towlower(wc);
            if (low == L'\\') low = L'/';
            rA.push_back(static_cast<char>(low));
        }
        while (rA.rfind("./", 0) == 0) rA.erase(0, 2);
        while (rA.rfind("/", 0) == 0) rA.erase(0, 1);
        nodeInfo[i].relA = rA;
        byRelExact[rA].push_back(i);

        auto dotR = rA.find_last_of('.');
        if (dotR != std::string::npos) {
            byRelNoExt[rA.substr(0, dotR)].push_back(i);
        }
    }

    bool hasDiskContents = false;
    if (!m_currentRootPath.empty()) {
        for (const auto& s : fileContents) {
            if (!s.empty()) { hasDiskContents = true; break; }
        }
    }

    if (hasDiskContents) {
        for (size_t i = 0; i < m_nodes.size(); ++i) {
            if (fileContents[i].empty()) continue;
            auto targets = ExtractReferencedTargets(fileContents[i], m_nodes[i].ext);
            for (const auto& target : targets) {
                // Clean reference
                std::string cleanRef = target;
                for (char& c : cleanRef) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
                while (cleanRef.rfind("./", 0) == 0) cleanRef.erase(0, 2);
                while (cleanRef.rfind("../", 0) == 0) cleanRef.erase(0, 3);
                while (cleanRef.rfind("@/", 0) == 0) cleanRef.erase(0, 2);
                while (cleanRef.rfind("~/", 0) == 0) cleanRef.erase(0, 2);
                while (cleanRef.rfind("/", 0) == 0) cleanRef.erase(0, 1);
                if (cleanRef.empty()) continue;

                std::string refBase = cleanRef;
                auto lastSlash = refBase.find_last_of('/');
                if (lastSlash != std::string::npos) refBase = refBase.substr(lastSlash + 1);

                auto dotRef = refBase.find_last_of('.');
                std::string refStem = (dotRef != std::string::npos) ? refBase.substr(0, dotRef) : refBase;

                // 1. Exact relative path
                auto itRel = byRelExact.find(cleanRef);
                if (itRel != byRelExact.end()) {
                    for (size_t cand : itRel->second) addEdge(i, cand);
                }

                // 2. Relative path without extension
                auto itNoExt = byRelNoExt.find(cleanRef);
                if (itNoExt != byRelNoExt.end()) {
                    for (size_t cand : itNoExt->second) addEdge(i, cand);
                }

                // 3. Exact filename match
                auto itLabel = byLabel.find(refBase);
                if (itLabel != byLabel.end()) {
                    for (size_t cand : itLabel->second) addEdge(i, cand);
                }

                // 4. Stem match
                if (refStem.length() >= 2) {
                    auto itStem = byStem.find(refStem);
                    if (itStem != byStem.end()) {
                        for (size_t cand : itStem->second) addEdge(i, cand);
                    }
                }
            }
        }
    }
}

void GraphView::RefreshFromWorkspace(const std::wstring& rootPath, bool preserveExistingPositions) {
    m_isLoading = false;
    if (!rootPath.empty()) {
        m_currentRootPath = rootPath;
    }
    m_hoveredNode = -1;
    m_draggedNode = -1;

    std::filesystem::path targetDir = m_currentRootPath;
    std::error_code ec;

    // 1. Scan filesystem for project files (up to 250 files for complete project coverage)
    const size_t maxFiles = 250;
    std::vector<std::filesystem::path> collected;

    auto tScanStart = std::chrono::high_resolution_clock::now();
    if (!m_currentRootPath.empty() && std::filesystem::exists(targetDir, ec) && std::filesystem::is_directory(targetDir, ec)) {
        try {
            for (auto it = std::filesystem::recursive_directory_iterator(targetDir, std::filesystem::directory_options::skip_permission_denied, ec);
                 it != std::filesystem::recursive_directory_iterator(); ) {
                if (ec || collected.size() >= maxFiles) break;

                const auto& entry = *it;
                const auto& path = entry.path();
                std::wstring fileName = path.filename().wstring();

                // If this is a directory, skip caches/build outputs immediately without recursing
                if (entry.is_directory(ec)) {
                    std::wstring dirLower = fileName;
                    for (auto& c : dirLower) c = towlower(c);
                    // Skip hidden dirs (.*) e.g. .next, .git, .phide, .vscode, .impeccable, .cache, .turbo, .idea, .venv
                    // Skip package managers, builds, targets, caches
                    if (dirLower.rfind(L".", 0) == 0 ||
                        dirLower == L"node_modules" || dirLower == L"vendor" ||
                        dirLower == L"bin" || dirLower == L"obj" ||
                        dirLower == L"dist" || dirLower == L"build" ||
                        dirLower == L"out" || dirLower == L"target" ||
                        dirLower == L"__pycache__" || dirLower == L"coverage" ||
                        dirLower == L"tmp" || dirLower == L"temp" ||
                        dirLower == L".next") {
                        it.disable_recursion_pending();
                        it.increment(ec);
                        continue;
                    }
                }

                // If regular file, strictly filter out DB logs/sst/meta, maps, locks, binaries
                if (entry.is_regular_file(ec)) {
                    std::wstring ext = path.extension().wstring();
                    if (!ext.empty() && ext.front() == L'.') ext.erase(0, 1);
                    for (auto& c : ext) c = towlower(c);

                    std::wstring fLower = fileName;
                    for (auto& c : fLower) c = towlower(c);

                    bool skipFile = (
                        ext == L"sst" || ext == L"meta" || ext == L"map" ||
                        ext == L"tsbuildinfo" || ext == L"lock" || ext == L"pyc" ||
                        ext == L"exe" || ext == L"dll" || ext == L"obj" ||
                        ext == L"o" || ext == L"lib" || ext == L"a" ||
                        ext == L"so" || ext == L"dylib" || ext == L"bin" ||
                        ext == L"tmp" || ext == L"log" || ext == L"ds_store" ||
                        ext == L"bak" || ext == L"swp" || ext == L"class" ||
                        ext == L"jar" || ext == L"wasm" ||
                        fLower == L"current" || fLower == L"lock" ||
                        fLower.rfind(L"manifest-", 0) == 0 ||
                        fLower.rfind(L"log.", 0) == 0 ||
                        fLower.rfind(L"options-", 0) == 0
                    );

                    if (!skipFile) {
                        std::wstring relP = path.wstring();
                        if (relP.find(L"\\.next") != std::wstring::npos ||
                            relP.find(L"\\.git") != std::wstring::npos ||
                            relP.find(L"\\node_modules") != std::wstring::npos ||
                            relP.find(L"\\.phide") != std::wstring::npos ||
                            relP.find(L"\\dist") != std::wstring::npos ||
                            relP.find(L"\\build") != std::wstring::npos ||
                            relP.find(L"\\out") != std::wstring::npos) {
                            skipFile = true;
                        }
                    }

                    if (!skipFile) {
                        collected.push_back(path);
                    }
                }

                it.increment(ec);
            }
        } catch (...) {
            // Fallback gracefully
        }
    }
    auto tScanEnd = std::chrono::high_resolution_clock::now();
    auto scanMs = std::chrono::duration_cast<std::chrono::milliseconds>(tScanEnd - tScanStart).count();
    std::cout << "    [GraphView scan: " << scanMs << " ms]" << std::endl;

    // If preserveExistingPositions is requested (e.g. from file creation, update, rename, delete, move, or save)
    if (preserveExistingPositions && !m_nodes.empty() && !collected.empty()) {
        std::vector<GraphNode> updatedNodes;
        bool hasNewNodes = false;
        std::wstring rootStr = targetDir.wstring();

        // O(1) fast lookup for existing nodes
        std::unordered_map<std::wstring, size_t> existingMap;
        for (size_t idx = 0; idx < m_nodes.size(); ++idx) {
            existingMap[m_nodes[idx].id] = idx;
        }

        for (const auto& p : collected) {
            std::wstring pStr = p.wstring();
            std::wstring fName = p.filename().wstring();

            // Determine folder via fast string prefix slicing (zero disk I/O)
            std::wstring folder = L"(root)";
            if (!rootStr.empty() && pStr.rfind(rootStr, 0) == 0) {
                std::wstring rel = pStr.substr(rootStr.length());
                while (!rel.empty() && (rel[0] == L'\\' || rel[0] == L'/')) rel.erase(0, 1);
                auto slashPos = rel.find_first_of(L"\\/");
                if (slashPos != std::wstring::npos) {
                    folder = rel.substr(0, slashPos);
                }
            }

            // Match against existing node strictly by unique file path (prevent collapsing duplicate filenames like page.tsx)
            auto itMap = existingMap.find(pStr);
            if (itMap != existingMap.end()) {
                GraphNode existing = m_nodes[itMap->second];
                existing.id = pStr;
                existing.label = fName;
                existing.folderName = folder;
                updatedNodes.push_back(existing);
            } else {
                // Brand new file created dynamically (e.g. hello.txt)
                GraphNode n;
                n.id = pStr;
                n.label = fName;
                std::wstring ext = p.extension().wstring();
                if (!ext.empty() && ext.front() == L'.') ext.erase(0, 1);
                for (auto& c : ext) c = towlower(c);
                n.ext = ext;
                n.folderName = folder;
                n.isDirectory = false;
                n.radius = 5.5f;
                n.color = GetExtensionColor(n.ext, false);

                // Match cluster center of existing nodes in the same folder if any
                float cx = 0.0f, cy = 0.0f;
                for (const auto& ex : updatedNodes) {
                    if (ex.folderName == folder) {
                        cx = ex.clusterX;
                        cy = ex.clusterY;
                        break;
                    }
                }
                n.clusterX = cx;
                n.clusterY = cy;

                float offset = static_cast<float>((updatedNodes.size() * 41) % 70) - 35.0f;
                n.x = cx + offset;
                n.y = cy + offset * 0.75f;
                n.vx = (offset >= 0 ? 2.2f : -2.2f);
                n.vy = 2.0f;

                updatedNodes.push_back(n);
                hasNewNodes = true;
            }
        }

        m_nodes = std::move(updatedNodes);
        ParseFileDependencies();
        // Do not reload layout from disk on dynamic filesystem changes as that would reset user's manual dragging/panning
        if (hasNewNodes) {
            StartBounceAnimation();
        }
        return;
    }

    // Full fresh initial scan
    m_nodes.clear();
    m_edges.clear();
    std::wstring rootStr = targetDir.wstring();

    // Populate nodes strictly from actual scanned workspace files
    for (const auto& p : collected) {
        GraphNode n;
        n.id = p.wstring();
        n.label = p.filename().wstring();
        std::wstring ext = p.extension().wstring();
        if (!ext.empty() && ext.front() == L'.') ext.erase(0, 1);
        for (auto& c : ext) c = towlower(c);
        n.ext = ext;
        n.isDirectory = false;

        // Determine folder name relative to workspace root via fast string prefix slicing (zero disk I/O)
        std::wstring folder = L"(root)";
        std::wstring pStr = n.id;
        if (!rootStr.empty() && pStr.rfind(rootStr, 0) == 0) {
            std::wstring rel = pStr.substr(rootStr.length());
            while (!rel.empty() && (rel[0] == L'\\' || rel[0] == L'/')) rel.erase(0, 1);
            auto slashPos = rel.find_first_of(L"\\/");
            if (slashPos != std::wstring::npos) {
                folder = rel.substr(0, slashPos);
            }
        }
        n.folderName = folder;

        // Main files get larger radius
        std::wstring lowerLabel = n.label;
        for (auto& c : lowerLabel) c = towlower(c);
        if (lowerLabel.find(L"index") != std::wstring::npos ||
            lowerLabel.find(L"config") != std::wstring::npos ||
            lowerLabel.find(L"main") != std::wstring::npos ||
            lowerLabel.find(L"app") != std::wstring::npos ||
            lowerLabel.find(L"layout") != std::wstring::npos ||
            lowerLabel.find(L"page") != std::wstring::npos) {
            n.radius = 7.5f;
        } else if (ext == L"php" || ext == L"js" || ext == L"jsx" || ext == L"ts" || ext == L"tsx" || ext == L"sql") {
            n.radius = 6.0f;
        } else {
            n.radius = 5.0f;
        }
        n.color = GetExtensionColor(n.ext, false);
        m_nodes.push_back(n);
    }

    if (m_nodes.empty()) return;

    // 2. Folder-based cluster layout: place each folder in its own distinct cluster away from the root cluster
    // Group node indices by their folderName
    std::vector<std::wstring> folderOrder;
    std::unordered_map<std::wstring, std::vector<size_t>> folderMap;

    for (size_t i = 0; i < m_nodes.size(); ++i) {
        const std::wstring& fName = m_nodes[i].folderName.empty() ? L"(root)" : m_nodes[i].folderName;
        if (folderMap.find(fName) == folderMap.end()) {
            if (fName == L"(root)") {
                folderOrder.insert(folderOrder.begin(), fName);
            } else {
                folderOrder.push_back(fName);
            }
        }
        folderMap[fName].push_back(i);
    }

    // Number of non-root folders
    size_t nonRootCount = 0;
    for (const auto& f : folderOrder) {
        if (f != L"(root)") nonRootCount++;
    }

    // Compute cluster centers: root stays at center (0, 0), others are positioned outward in an orbit
    float clusterDist = (std::max)(310.0f, 200.0f + 40.0f * static_cast<float>(nonRootCount));
    size_t nonRootIdx = 0;

    for (const auto& fName : folderOrder) {
        float cx = 0.0f;
        float cy = 0.0f;
        if (fName != L"(root)" && nonRootCount > 0) {
            float angle = (2.0f * 3.14159265f * static_cast<float>(nonRootIdx)) / static_cast<float>(nonRootCount) - 1.5707963f;
            cx = clusterDist * std::cos(angle);
            cy = clusterDist * std::sin(angle);
            nonRootIdx++;
        }

        const auto& indices = folderMap[fName];
        float clusterScale = std::sqrt(static_cast<float>(indices.size()));
        float maxClusterR = (std::max)(32.0f, clusterScale * 22.0f);
        for (size_t k = 0; k < indices.size(); ++k) {
            size_t nodeIdx = indices[k];
            m_nodes[nodeIdx].clusterX = cx;
            m_nodes[nodeIdx].clusterY = cy;

            float r = 14.0f + maxClusterR * (static_cast<float>(k) / static_cast<float>((std::max)(size_t(1), indices.size())));
            float theta = static_cast<float>(k) * 2.39996f; // Golden ratio spiral within cluster
            m_nodes[nodeIdx].x = cx + r * std::cos(theta);
            m_nodes[nodeIdx].y = cy + r * std::sin(theta);
            m_nodes[nodeIdx].vx = std::cos(theta) * 2.0f;
            m_nodes[nodeIdx].vy = std::sin(theta) * 2.0f;
        }
    }

    // 3. Connect nodes based strictly on real references
    ParseFileDependencies();

    for (auto& node : m_nodes) {
        if (!node.neighbors.empty()) {
            float extraR = (std::min)(5.5f, std::sqrt(static_cast<float>(node.neighbors.size())) * 0.7f);
            node.radius = (std::max)(node.radius, 5.0f + extraR);
        }
    }

    // 4. Restore saved layout positions if available
    bool hasSavedLayout = LoadLayout();

    if (!hasSavedLayout && !preserveExistingPositions) {
        StartIntroAnimation();
    } else {
        StartBounceAnimation();
    }
}

void GraphView::StepPhysics(float alpha) {
    if (m_nodes.size() < 2) return;
    if (m_layoutMode != GraphLayoutMode::ForceDirected) return;

    const float kRepulse   = 750.0f * (std::max)(0.20f, alpha);
    const float kSpring    = 0.045f * (std::max)(0.20f, alpha);
    const float springLen  = 65.0f;
    const float centerPull = 0.012f * (std::max)(0.15f, alpha);
    const float damping    = 0.85f; // Smooth, elastic motion without explosive scattering

    // A. Repulsion between all node pairs (softened minimum epsilon prevents explosive cluster scattering)
    for (size_t i = 0; i < m_nodes.size(); ++i) {
        for (size_t j = i + 1; j < m_nodes.size(); ++j) {
            float dx = m_nodes[j].x - m_nodes[i].x;
            float dy = m_nodes[j].y - m_nodes[i].y;
            float distSq = dx * dx + dy * dy + 1600.0f; // Softened radius prevents explosive repulsion spikes
            float dist = std::sqrt(distSq);
            float force = (std::min)(kRepulse / distSq, 2.0f); // Clamped maximum force per pair
            float fx = (dx / dist) * force;
            float fy = (dy / dist) * force;

            m_nodes[i].vx -= fx;
            m_nodes[i].vy -= fy;
            m_nodes[j].vx += fx;
            m_nodes[j].vy += fy;
        }
    }

    // B. Spring attraction along edges with degree normalization (prevents hub nodes from collapsing graph into a cone)
    for (const auto& e : m_edges) {
        if (e.from >= m_nodes.size() || e.to >= m_nodes.size()) continue;
        float dx = m_nodes[e.to].x - m_nodes[e.from].x;
        float dy = m_nodes[e.to].y - m_nodes[e.from].y;
        float dist = std::sqrt(dx * dx + dy * dy + 1.0f);

        bool isCrossFolder = (m_nodes[e.from].folderName != m_nodes[e.to].folderName);
        float curSpringLen = isCrossFolder ? 180.0f : springLen;
        float curK = isCrossFolder ? (kSpring * 0.32f) : kSpring;

        size_t degA = m_nodes[e.from].neighbors.size();
        size_t degB = m_nodes[e.to].neighbors.size();
        float degFactor = std::sqrt((std::max)(1.0f, static_cast<float>(degA + degB) * 0.5f));

        size_t maxDeg = (std::max)(degA, degB);
        if (maxDeg > 12) {
            curSpringLen += (std::min)(120.0f, static_cast<float>(maxDeg) * 1.2f);
        }

        float disp = dist - curSpringLen;
        float force = (curK / degFactor) * disp;
        float fx = (dx / dist) * force;
        float fy = (dy / dist) * force;

        m_nodes[e.from].vx += fx;
        m_nodes[e.from].vy += fy;
        m_nodes[e.to].vx   -= fx;
        m_nodes[e.to].vy   -= fy;
    }

    // C. Folder cluster gravity & update positions (skip currently dragged node and pinned nodes)
    for (size_t i = 0; i < m_nodes.size(); ++i) {
        if (static_cast<int>(i) == m_draggedNode) continue;
        if (m_nodes[i].isPinned) {
            m_nodes[i].vx = 0.0f;
            m_nodes[i].vy = 0.0f;
            continue;
        }

        // Pull gently toward this node's folder cluster center
        m_nodes[i].vx -= (m_nodes[i].x - m_nodes[i].clusterX) * centerPull;
        m_nodes[i].vy -= (m_nodes[i].y - m_nodes[i].clusterY) * centerPull;

        m_nodes[i].vx *= damping;
        m_nodes[i].vy *= damping;

        // Clamp maximum speed to ensure smooth physics and prevent cluster nodes exploding off-screen
        float speedSq = m_nodes[i].vx * m_nodes[i].vx + m_nodes[i].vy * m_nodes[i].vy;
        const float maxSpeed = 4.5f;
        if (speedSq > maxSpeed * maxSpeed) {
            float speed = std::sqrt(speedSq);
            m_nodes[i].vx = (m_nodes[i].vx / speed) * maxSpeed;
            m_nodes[i].vy = (m_nodes[i].vy / speed) * maxSpeed;
        }

        m_nodes[i].x += m_nodes[i].vx;
        m_nodes[i].y += m_nodes[i].vy;

        // Ensure nodes stay within bounded simulation space so clusters never explode off-screen
        const float maxCoord = 2200.0f;
        m_nodes[i].x = (std::clamp)(m_nodes[i].x, -maxCoord, maxCoord);
        m_nodes[i].y = (std::clamp)(m_nodes[i].y, -maxCoord, maxCoord);
    }
}

void GraphView::StartIntroAnimation() {
    m_animAlpha = 1.0f;
    m_animFrames = 110;
    m_isAnimating = true;
}

void GraphView::StartBounceAnimation() {
    m_animAlpha = (std::max)(m_animAlpha, 0.45f);
    m_animFrames = (std::max)(m_animFrames, 40);
    m_isAnimating = true;
}

bool GraphView::UpdateAnimation() {
    if (m_isLoading) {
        m_loadingSpinnerAngle = std::fmod(m_loadingSpinnerAngle + 8.0f, 360.0f);
    }
    if (!m_isAnimating) return m_isLoading;

    StepPhysics(m_animAlpha);
    m_animAlpha *= 0.970f;
    m_animFrames--;

    if (m_animFrames <= 0 || m_animAlpha < 0.015f) {
        m_animAlpha = 0.0f;
        m_animFrames = 0;
        m_isAnimating = false;
        return m_isLoading;
    }
    return true;
}

void GraphView::ResetView() {
    m_panX = 0.0f;
    m_panY = 0.0f;
    m_zoom = 1.0f;
    m_hoveredNode = -1;
    m_draggedNode = -1;
}

void GraphView::Render(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config,
                       float left, float width, float top, float height) {
    if (!pRT || width < 10.0f || height < 10.0f) return;

    // Advance organic Obsidian bouncy intro animation if active
    if (m_isAnimating) {
        UpdateAnimation();
    }

    m_canvasBounds = D2D1::RectF(left, top, left + width, top + height);

    // 1. Canvas Deep Background (Obsidian dark background)
    D2D1_COLOR_F bgColor = theme.IsDarkMode() ? D2D1::ColorF(0.08f, 0.08f, 0.09f, 1.0f)
                                              : D2D1::ColorF(0.97f, 0.98f, 0.99f, 1.0f);
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bgBrush;
    pRT->CreateSolidColorBrush(bgColor, &bgBrush);
    if (bgBrush) {
        pRT->FillRectangle(m_canvasBounds, bgBrush.Get());
    }

    pRT->PushAxisAlignedClip(m_canvasBounds, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    if (m_isLoading) {
        const float barH = config.ScaleF(2.5f);
        pRT->FillRectangle(D2D1::RectF(left, top, left + width, top + barH),
                           theme.brushBorderSubtle ? theme.brushBorderSubtle.Get() : bgBrush.Get());
        const float slideT = static_cast<float>(GetTickCount64() % 1300) / 1300.0f;
        const float slideW = (std::max)(config.ScaleF(80.0f), width * 0.28f);
        const float slideX = left - slideW + slideT * (width + slideW * 2.0f);
        const float sL = (std::max)(left, slideX);
        const float sR = (std::min)(left + width, slideX + slideW);
        if (sR > sL && theme.brushBrandAccent) {
            pRT->FillRectangle(D2D1::RectF(sL, top, sR, top + barH), theme.brushBrandAccent.Get());
        }

        const float spinCy = top + (std::min)(height * 0.42f, config.ScaleF(220.0f));
        const float spinCx = left + width * 0.5f;
        const float spinR = config.ScaleF(16.0f);
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> trackBrush;
        pRT->CreateSolidColorBrush(
            theme.IsDarkMode() ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.14f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.12f),
            &trackBrush);
        if (trackBrush) {
            pRT->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(spinCx, spinCy), spinR, spinR), trackBrush.Get(), 2.4f);
        }

        D2D1_MATRIX_3X2_F oldTrans;
        pRT->GetTransform(&oldTrans);
        pRT->SetTransform(D2D1::Matrix3x2F::Rotation(m_loadingSpinnerAngle, D2D1::Point2F(spinCx, spinCy)) * oldTrans);
        if (theme.brushBrandAccent) {
            Microsoft::WRL::ComPtr<ID2D1Factory> pFactory;
            pRT->GetFactory(&pFactory);
            if (pFactory) {
                Microsoft::WRL::ComPtr<ID2D1PathGeometry> pArcGeo;
                if (SUCCEEDED(pFactory->CreatePathGeometry(&pArcGeo))) {
                    Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
                    if (SUCCEEDED(pArcGeo->Open(&sink))) {
                        sink->BeginFigure(D2D1::Point2F(spinCx - spinR, spinCy), D2D1_FIGURE_BEGIN_HOLLOW);
                        D2D1_ARC_SEGMENT arc{};
                        arc.point = D2D1::Point2F(spinCx, spinCy - spinR);
                        arc.size = D2D1::SizeF(spinR, spinR);
                        arc.sweepDirection = D2D1_SWEEP_DIRECTION_CLOCKWISE;
                        sink->AddArc(arc);
                        sink->EndFigure(D2D1_FIGURE_END_OPEN);
                        sink->Close();
                        pRT->DrawGeometry(pArcGeo.Get(), theme.brushBrandAccent.Get(), 2.6f);
                    }
                }
            }
        }
        pRT->SetTransform(oldTrans);

        float txtTop = spinCy + spinR + config.ScaleF(18.0f);
        D2D1_RECT_F rcLoadTitle = D2D1::RectF(left + config.ScaleF(20.0f), txtTop,
                                              left + width - config.ScaleF(20.0f), txtTop + config.ScaleF(24.0f));
        if (theme.fontBody && theme.brushTextPrimary) {
            DWRITE_TEXT_ALIGNMENT prevAlign = theme.fontBody->GetTextAlignment();
            theme.fontBody->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            const wchar_t* msg = L"Loading project graph...";
            pRT->DrawText(msg, static_cast<UINT32>(wcslen(msg)), theme.fontBody.Get(), rcLoadTitle, theme.brushTextPrimary.Get());
            theme.fontBody->SetTextAlignment(prevAlign);
        }
        txtTop += config.ScaleF(22.0f);
        IDWriteTextFormat* subFmt = theme.fontHint ? theme.fontHint.Get() : theme.fontBody.Get();
        D2D1_RECT_F rcLoadSub = D2D1::RectF(left + config.ScaleF(20.0f), txtTop,
                                            left + width - config.ScaleF(20.0f), txtTop + config.ScaleF(28.0f));
        if (subFmt && theme.brushTextSecondary) {
            DWRITE_TEXT_ALIGNMENT prevAlign = subFmt->GetTextAlignment();
            subFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            const wchar_t* subMsg = L"Analyzing workspace files and import relationships";
            pRT->DrawText(subMsg, static_cast<UINT32>(wcslen(subMsg)), subFmt, rcLoadSub, theme.brushTextSecondary.Get());
            subFmt->SetTextAlignment(prevAlign);
        }
        pRT->PopAxisAlignedClip();
        return;
    }

    if (m_nodes.empty()) {
        const wchar_t* emptyMsg = L"No project files found. Open a workspace folder to view the project graph.";
        D2D1_RECT_F rcMsg = D2D1::RectF(left + 20.0f, top + height * 0.45f, left + width - 20.0f, top + height * 0.55f);
        pRT->DrawText(emptyMsg, static_cast<UINT32>(wcslen(emptyMsg)),
                      theme.fontHint ? theme.fontHint.Get() : theme.fontBody.Get(),
                      rcMsg, theme.brushTextMuted.Get());
        pRT->PopAxisAlignedClip();
        return;
    }

    const float cx = left + width * 0.5f + m_panX;
    const float cy = top + height * 0.5f + m_panY;

    auto worldToScreen = [cx, cy, this](float wx, float wy) -> D2D1_POINT_2F {
        return D2D1::Point2F(cx + wx * m_zoom, cy + wy * m_zoom);
    };

    // 2. Draw Edges (Translucent connecting lines, optional directional arrows & cycle highlights)
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> edgeBrushNormal;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> edgeBrushHighlight;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> edgeBrushCycle;
    D2D1_COLOR_F normalEdgeColor = theme.IsDarkMode() ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.14f)
                                                      : D2D1::ColorF(0.48f, 0.52f, 0.60f, 0.45f);
    D2D1_COLOR_F highlightEdgeColor = theme.IsDarkMode() ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.85f)
                                                         : D2D1::ColorF(0.10f, 0.12f, 0.18f, 0.90f);
    D2D1_COLOR_F cycleEdgeColor = D2D1::ColorF(0.96f, 0.36f, 0.28f, 0.88f);
    pRT->CreateSolidColorBrush(normalEdgeColor, &edgeBrushNormal);
    pRT->CreateSolidColorBrush(highlightEdgeColor, &edgeBrushHighlight);
    pRT->CreateSolidColorBrush(cycleEdgeColor, &edgeBrushCycle);

    const float baseEdgeWidth = theme.IsDarkMode() ? (std::max)(0.6f, 0.9f * m_zoom) : (std::max)(0.8f, 1.15f * m_zoom);

    for (size_t eIdx = 0; eIdx < m_edges.size(); ++eIdx) {
        const auto& e = m_edges[eIdx];
        if (e.from >= m_nodes.size() || e.to >= m_nodes.size()) continue;
        if (m_hideIsolated && (m_nodes[e.from].neighbors.empty() || m_nodes[e.to].neighbors.empty())) continue;

        D2D1_POINT_2F p1 = worldToScreen(m_nodes[e.from].x, m_nodes[e.from].y);
        D2D1_POINT_2F p2 = worldToScreen(m_nodes[e.to].x, m_nodes[e.to].y);

        const bool isCycle = m_highlightCycles && (eIdx < m_isCycleEdge.size()) && m_isCycleEdge[eIdx];
        const bool isConnectedToHover = (m_hoveredNode >= 0 && (static_cast<int>(e.from) == m_hoveredNode || static_cast<int>(e.to) == m_hoveredNode));

        ID2D1Brush* useBrush = edgeBrushNormal.Get();
        float useW = baseEdgeWidth;
        if (isCycle && edgeBrushCycle) {
            useBrush = edgeBrushCycle.Get();
            useW = baseEdgeWidth * 1.55f;
        } else if (isConnectedToHover && edgeBrushHighlight) {
            useBrush = edgeBrushHighlight.Get();
            useW = baseEdgeWidth * 1.6f;
        }
        pRT->DrawLine(p1, p2, useBrush, useW);

        if (m_showArrows && m_zoom >= 0.45f) {
            float dx = p2.x - p1.x;
            float dy = p2.y - p1.y;
            float len = std::sqrt(dx * dx + dy * dy);
            const float targetR = (std::clamp)(m_nodes[e.to].radius * m_zoom, 2.8f, 26.0f);
            if (len > targetR + 10.0f) {
                float ux = dx / len;
                float uy = dy / len;
                float tipX = p2.x - ux * (targetR + 2.0f);
                float tipY = p2.y - uy * (targetR + 2.0f);
                float arrowLen = (std::clamp)(6.5f * m_zoom, 4.0f, 10.0f);
                float arrowWid = arrowLen * 0.48f;
                float bx = tipX - ux * arrowLen;
                float by = tipY - uy * arrowLen;
                float px = -uy * arrowWid;
                float py = ux * arrowWid;
                pRT->DrawLine(D2D1::Point2F(tipX, tipY), D2D1::Point2F(bx + px, by + py), useBrush, useW);
                pRT->DrawLine(D2D1::Point2F(tipX, tipY), D2D1::Point2F(bx - px, by - py), useBrush, useW);
            }
        }
    }

    // 3. Draw Nodes (Circular points with colored or monochrome theme)
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> nodeBrush;
    pRT->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::White), &nodeBrush);

    const bool isColored = config.isGraphColored;
    const D2D1_COLOR_F monoColor = theme.IsDarkMode() ? D2D1::ColorF(0.94f, 0.95f, 0.98f, 1.0f)
                                                      : D2D1::ColorF(0.18f, 0.20f, 0.26f, 1.0f);

    IDWriteTextFormat* pFont = theme.fontHint ? theme.fontHint.Get() : theme.fontBody.Get();

    for (size_t i = 0; i < m_nodes.size(); ++i) {
        const auto& node = m_nodes[i];
        if (m_hideIsolated && node.neighbors.empty()) continue;
        D2D1_POINT_2F sp = worldToScreen(node.x, node.y);

        // Viewport culling
        if (sp.x < left - 60.0f || sp.x > left + width + 60.0f ||
            sp.y < top - 60.0f || sp.y > top + height + 60.0f) {
            continue;
        }

        const float r = (std::clamp)(node.radius * m_zoom, 2.8f, 26.0f);
        const bool isHovered = (static_cast<int>(i) == m_hoveredNode);
        const bool isDragged = (static_cast<int>(i) == m_draggedNode);

        // Determine node color (Colored mode vs Monochrome mode)
        D2D1_COLOR_F c = isColored ? node.color : monoColor;

        // Dim unconnected nodes when another node is hovered
        if (m_hoveredNode >= 0 && !isHovered) {
            bool isNeighbor = false;
            for (size_t nIdx : m_nodes[m_hoveredNode].neighbors) {
                if (nIdx == i) { isNeighbor = true; break; }
            }
            if (!isNeighbor) {
                c.a = theme.IsDarkMode() ? 0.28f : 0.45f;
            }
        }

        // Draw halo ring on hover or drag
        if ((isHovered || isDragged) && nodeBrush) {
            D2D1_COLOR_F haloColor = theme.IsDarkMode() ? c : (theme.brushBrandAccent ? D2D1::ColorF(0.40f, 0.35f, 0.75f, 1.0f) : c);
            haloColor.a = 0.35f;
            nodeBrush->SetColor(haloColor);
            pRT->FillEllipse(D2D1::Ellipse(sp, r + 4.5f * m_zoom, r + 4.5f * m_zoom), nodeBrush.Get());
            haloColor.a = 0.90f;
            nodeBrush->SetColor(haloColor);
            pRT->DrawEllipse(D2D1::Ellipse(sp, r + 2.0f * m_zoom, r + 2.0f * m_zoom), nodeBrush.Get(), 1.2f);
        }

        if (nodeBrush) {
            nodeBrush->SetColor(c);
            pRT->FillEllipse(D2D1::Ellipse(sp, r, r), nodeBrush.Get());
        }

        // 4. Node Labels ("the namiong shouuldnt have a div color it transparent and it should be under the note itself")
        const bool showLabel = (m_zoom >= 0.35f) || isHovered || isDragged;
        if (showLabel && pFont && theme.dwriteFactory) {
            auto& mutableNode = m_nodes[i];
            if (!mutableNode.pTextLayout) {
                Microsoft::WRL::ComPtr<IDWriteTextLayout> pLayout;
                if (SUCCEEDED(theme.dwriteFactory->CreateTextLayout(
                        mutableNode.label.c_str(),
                        static_cast<UINT32>(mutableNode.label.length()),
                        pFont,
                        240.0f,
                        30.0f,
                        &pLayout))) {
                    pLayout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                    pLayout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                    mutableNode.pTextLayout = pLayout;
                }
            }

            if (mutableNode.pTextLayout) {
                // Centered horizontally directly beneath the node (NO horizontal offset/gap)
                float labelX = sp.x - 120.0f;
                // Positioned right under the node circle
                float labelY = sp.y + r + 3.0f;

                ID2D1Brush* textBrush = nullptr;
                if (theme.IsDarkMode()) {
                    textBrush = isHovered ? (theme.brushTextWhite ? theme.brushTextWhite.Get() : theme.brushTextPrimary.Get())
                                          : (theme.brushTextSecondary ? theme.brushTextSecondary.Get() : theme.brushTextMuted.Get());
                } else {
                    textBrush = isHovered ? (theme.brushBrandAccent ? theme.brushBrandAccent.Get() : theme.brushTextPrimary.Get())
                                          : theme.brushTextPrimary.Get();
                }

                // Pure transparent text - NO div / pill background box
                pRT->DrawTextLayout(D2D1::Point2F(labelX, labelY), mutableNode.pTextLayout.Get(), textBrush);
            }
        }
    }

    // Floating HUD badge moved from canvas to status bar per user requirement:
    // "also can you move this infor inside here" (pointing to bottom status bar)

    pRT->PopAxisAlignedClip();
}

std::wstring GraphView::GetStatusString(const app::AppConfig& config) const {
    int zoomPct = static_cast<int>(m_zoom * 100.0f + 0.5f);
    const wchar_t* layoutLbl = L"Force";
    switch (m_layoutMode) {
        case GraphLayoutMode::RadialHub: layoutLbl = L"Radial Hubs"; break;
        case GraphLayoutMode::FolderClusters: layoutLbl = L"Folder Clusters"; break;
        case GraphLayoutMode::DependencyHierarchy: layoutLbl = L"Hierarchy"; break;
        default: break;
    }
    size_t cycleEdges = 0;
    if (m_highlightCycles) {
        for (bool b : m_isCycleEdge) if (b) ++cycleEdges;
    }
    std::wstring s = L"Graph view • " + std::to_wstring(zoomPct) + L"% • " +
                     std::to_wstring(m_nodes.size()) + L" files • " +
                     layoutLbl + L" • " +
                     (config.isGraphColored ? L"Colored" : L"Monochrome");
    if (cycleEdges > 0) {
        s += L" • " + std::to_wstring(cycleEdges) + L" cycle edge(s)";
    }
    return s;
}

std::wstring GraphView::GetLayoutFilePath() const {
    if (!m_currentRootPath.empty()) {
        std::filesystem::path root(m_currentRootPath);
        std::filesystem::path phideDir = root / L".phide";
        return (phideDir / L"graph_layout.json").wstring();
    }
    return L"";
}

bool GraphView::SaveLayout() {
    std::wstring path = GetLayoutFilePath();
    if (path.empty()) return false;

    std::filesystem::path p(path);
    std::error_code ec;
    std::filesystem::create_directories(p.parent_path(), ec);
    phide::workspace::IgnoreEngine::EnsurePhideIgnoredForPath(p);

    std::wofstream out(path, std::ios::trunc);
    if (!out.is_open()) return false;

    out << L"{\n";
    out << L"  \"zoom\": " << m_zoom << L",\n";
    out << L"  \"panX\": " << m_panX << L",\n";
    out << L"  \"panY\": " << m_panY << L",\n";
    out << L"  \"nodes\": [\n";

    std::wstring rootStr = m_currentRootPath;
    for (auto& ch : rootStr) { if (ch == L'\\') ch = L'/'; }
    while (!rootStr.empty() && rootStr.back() == L'/') rootStr.pop_back();

    size_t count = 0;
    for (size_t i = 0; i < m_nodes.size(); ++i) {
        const auto& n = m_nodes[i];
        std::wstring normId = n.id;
        for (auto& ch : normId) { if (ch == L'\\') ch = L'/'; }

        std::wstring saveId = normId;
        if (!rootStr.empty() && normId.rfind(rootStr, 0) == 0) {
            saveId = normId.substr(rootStr.length());
            while (!saveId.empty() && saveId.front() == L'/') saveId.erase(0, 1);
        }

        out << L"    { \"id\": \"" << saveId << L"\", \"x\": " << n.x << L", \"y\": " << n.y
            << L", \"pinned\": " << (n.isPinned ? L"true" : L"false") << L" }";
        if (++count < m_nodes.size()) out << L",";
        out << L"\n";
    }

    out << L"  ]\n";
    out << L"}\n";
    return true;
}

bool GraphView::LoadLayout() {
    std::wstring path = GetLayoutFilePath();
    if (path.empty()) return false;

    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return false;

    std::wifstream in(path);
    if (!in.is_open()) return false;

    std::wstring rootStr = m_currentRootPath;
    for (auto& ch : rootStr) { if (ch == L'\\') ch = L'/'; }
    while (!rootStr.empty() && rootStr.back() == L'/') rootStr.pop_back();

    // Fast O(1) hash lookup for nodes (zero disk I/O)
    std::unordered_map<std::wstring, size_t> nodeMap;
    nodeMap.reserve(m_nodes.size() * 2);

    for (size_t i = 0; i < m_nodes.size(); ++i) {
        std::wstring normId = m_nodes[i].id;
        for (auto& ch : normId) { if (ch == L'\\') ch = L'/'; }
        nodeMap[normId] = i;

        if (!rootStr.empty() && normId.rfind(rootStr, 0) == 0) {
            std::wstring relId = normId.substr(rootStr.length());
            while (!relId.empty() && relId.front() == L'/') relId.erase(0, 1);
            nodeMap[relId] = i;
        }
    }

    std::wstring line;
    bool foundAny = false;

    while (std::getline(in, line)) {
        size_t first = line.find_first_not_of(L" \t\r\n");
        if (first == std::wstring::npos) continue;
        line = line.substr(first);

        if (line.find(L"\"zoom\"") != std::wstring::npos) {
            auto colon = line.find(L':');
            if (colon != std::wstring::npos) {
                float z = static_cast<float>(_wtof(line.substr(colon + 1).c_str()));
                if (z >= 0.20f && z <= 5.0f) m_zoom = z;
            }
        } else if (line.find(L"\"panX\"") != std::wstring::npos) {
            auto colon = line.find(L':');
            if (colon != std::wstring::npos) {
                m_panX = static_cast<float>(_wtof(line.substr(colon + 1).c_str()));
            }
        } else if (line.find(L"\"panY\"") != std::wstring::npos) {
            auto colon = line.find(L':');
            if (colon != std::wstring::npos) {
                m_panY = static_cast<float>(_wtof(line.substr(colon + 1).c_str()));
            }
        } else if (line.find(L"\"id\"") != std::wstring::npos) {
            auto q1 = line.find(L'"', line.find(L"\"id\"") + 4);
            auto q2 = (q1 != std::wstring::npos) ? line.find(L'"', q1 + 1) : std::wstring::npos;
            if (q1 != std::wstring::npos && q2 != std::wstring::npos) {
                std::wstring id = line.substr(q1 + 1, q2 - q1 - 1);
                float x = 0.0f, y = 0.0f;
                bool pinned = false;

                auto xPos = line.find(L"\"x\":");
                if (xPos != std::wstring::npos) {
                    x = static_cast<float>(_wtof(line.substr(xPos + 4).c_str()));
                }
                auto yPos = line.find(L"\"y\":");
                if (yPos != std::wstring::npos) {
                    y = static_cast<float>(_wtof(line.substr(yPos + 4).c_str()));
                }
                if (line.find(L"\"pinned\": true") != std::wstring::npos || line.find(L"\"pinned\":true") != std::wstring::npos) {
                    pinned = true;
                }

                std::wstring normId = id;
                for (auto& ch : normId) { if (ch == L'\\') ch = L'/'; }

                auto it = nodeMap.find(normId);
                if (it != nodeMap.end()) {
                    auto& n = m_nodes[it->second];
                    n.x = x;
                    n.y = y;
                    n.isPinned = pinned;
                    n.vx = 0.0f;
                    n.vy = 0.0f;
                    foundAny = true;
                }
            }
        }
    }
    return foundAny;
}

bool GraphView::HandleMouseMove(POINT clientPt) {
    if (m_canvasBounds.right - m_canvasBounds.left < 10.0f) return false;

    const float cx = (m_canvasBounds.left + m_canvasBounds.right) * 0.5f + m_panX;
    const float cy = (m_canvasBounds.top + m_canvasBounds.bottom) * 0.5f + m_panY;
    const float mouseX = static_cast<float>(clientPt.x);
    const float mouseY = static_cast<float>(clientPt.y);

    // Node Arranging / Dragging (User requirement: "and the user can drag the node to arrange it")
    if (m_draggedNode >= 0 && m_draggedNode < static_cast<int>(m_nodes.size())) {
        float wx = (mouseX - cx) / m_zoom;
        float wy = (mouseY - cy) / m_zoom;
        m_nodes[m_draggedNode].x = wx;
        m_nodes[m_draggedNode].y = wy;
        m_nodes[m_draggedNode].vx = 0.0f;
        m_nodes[m_draggedNode].vy = 0.0f;
        m_hasDragged = true;
        return true;
    }

    // Canvas Background Panning
    if (m_isPanning) {
        m_panX += (mouseX - static_cast<float>(m_lastMousePos.x));
        m_panY += (mouseY - static_cast<float>(m_lastMousePos.y));
        m_lastMousePos = clientPt;
        return true;
    }

    // Node Hover Testing
    int prevHover = m_hoveredNode;
    m_hoveredNode = -1;

    for (size_t i = 0; i < m_nodes.size(); ++i) {
        if (m_hideIsolated && m_nodes[i].neighbors.empty()) continue;
        float sx = cx + m_nodes[i].x * m_zoom;
        float sy = cy + m_nodes[i].y * m_zoom;
        float r = (std::clamp)(m_nodes[i].radius * m_zoom, 3.0f, 26.0f) + 6.0f;

        float dx = mouseX - sx;
        float dy = mouseY - sy;
        if (dx * dx + dy * dy <= r * r) {
            m_hoveredNode = static_cast<int>(i);
            break;
        }
    }

    return (m_hoveredNode != prevHover);
}

LPCWSTR GraphView::GetCursorForPoint(POINT clientPt) const noexcept {
    if (clientPt.x < m_canvasBounds.left || clientPt.x > m_canvasBounds.right ||
        clientPt.y < m_canvasBounds.top || clientPt.y > m_canvasBounds.bottom) {
        return IDC_ARROW;
    }
    if (m_draggedNode >= 0 || m_isPanning) return IDC_SIZEALL;
    const float cx = (m_canvasBounds.left + m_canvasBounds.right) * 0.5f + m_panX;
    const float cy = (m_canvasBounds.top + m_canvasBounds.bottom) * 0.5f + m_panY;
    const float mouseX = static_cast<float>(clientPt.x);
    const float mouseY = static_cast<float>(clientPt.y);
    for (size_t i = 0; i < m_nodes.size(); ++i) {
        if (m_hideIsolated && m_nodes[i].neighbors.empty()) continue;
        float sx = cx + m_nodes[i].x * m_zoom;
        float sy = cy + m_nodes[i].y * m_zoom;
        float r = (std::clamp)(m_nodes[i].radius * m_zoom, 3.0f, 26.0f) + 6.0f;
        float dx = mouseX - sx;
        float dy = mouseY - sy;
        if (dx * dx + dy * dy <= r * r) {
            return IDC_HAND;
        }
    }
    return IDC_ARROW;
}

bool GraphView::HandleLButtonDown(POINT clientPt) {
    if (clientPt.x < m_canvasBounds.left || clientPt.x > m_canvasBounds.right ||
        clientPt.y < m_canvasBounds.top || clientPt.y > m_canvasBounds.bottom) {
        return false;
    }

    const float cx = (m_canvasBounds.left + m_canvasBounds.right) * 0.5f + m_panX;
    const float cy = (m_canvasBounds.top + m_canvasBounds.bottom) * 0.5f + m_panY;
    const float mouseX = static_cast<float>(clientPt.x);
    const float mouseY = static_cast<float>(clientPt.y);

    m_draggedNode = -1;
    m_hasDragged = false;
    m_lastMousePos = clientPt;

    // Check hit on nodes
    for (size_t i = 0; i < m_nodes.size(); ++i) {
        if (m_hideIsolated && m_nodes[i].neighbors.empty()) continue;
        float sx = cx + m_nodes[i].x * m_zoom;
        float sy = cy + m_nodes[i].y * m_zoom;
        float r = (std::clamp)(m_nodes[i].radius * m_zoom, 3.0f, 26.0f) + 6.0f;

        float dx = mouseX - sx;
        float dy = mouseY - sy;
        if (dx * dx + dy * dy <= r * r) {
            m_draggedNode = static_cast<int>(i);
            m_hoveredNode = static_cast<int>(i);
            return true;
        }
    }

    // Canvas background drag initiates pan
    m_isPanning = true;
    return true;
}

bool GraphView::HandleLButtonUp(POINT clientPt) {
    (void)clientPt;
    bool hadAction = (m_draggedNode >= 0 || m_isPanning);

    if (m_draggedNode >= 0) {
        if (!m_hasDragged) {
            // User clicked node without dragging -> store last clicked file
            if (m_draggedNode < static_cast<int>(m_nodes.size())) {
                m_lastClickedFile = m_nodes[m_draggedNode].id;
            }
        } else {
            // User finished dragging and arranging a node -> pin it, persist layout, and start settling
            if (m_draggedNode < static_cast<int>(m_nodes.size())) {
                m_nodes[m_draggedNode].isPinned = true;
                m_nodes[m_draggedNode].vx = 0.0f;
                m_nodes[m_draggedNode].vy = 0.0f;
            }
            SaveLayout();
            StartBounceAnimation();
        }
    } else if (m_isPanning) {
        SaveLayout();
    }

    m_draggedNode = -1;
    m_isPanning = false;
    m_hasDragged = false;
    return hadAction;
}

bool GraphView::HandleMouseWheel(short delta, POINT clientPt) {
    if (clientPt.x < m_canvasBounds.left || clientPt.x > m_canvasBounds.right ||
        clientPt.y < m_canvasBounds.top || clientPt.y > m_canvasBounds.bottom) {
        return false;
    }

    const float midX = (m_canvasBounds.left + m_canvasBounds.right) * 0.5f;
    const float midY = (m_canvasBounds.top + m_canvasBounds.bottom) * 0.5f;
    const float mouseX = static_cast<float>(clientPt.x);
    const float mouseY = static_cast<float>(clientPt.y);

    // World coordinate under cursor before zoom
    float wx = (mouseX - midX - m_panX) / m_zoom;
    float wy = (mouseY - midY - m_panY) / m_zoom;

    float zoomFactor = (delta > 0) ? 1.15f : 0.87f;
    float newZoom = (std::clamp)(m_zoom * zoomFactor, 0.25f, 3.5f);

    // Keep point under cursor stable after zoom
    m_panX = mouseX - midX - wx * newZoom;
    m_panY = mouseY - midY - wy * newZoom;
    m_zoom = newZoom;

    SaveLayout();
    return true;
}

void GraphView::ApplyWorkspaceDataFrom(GraphView&& other) {
    m_isLoading = false;
    m_currentRootPath = std::move(other.m_currentRootPath);
    m_nodes = std::move(other.m_nodes);
    m_edges = std::move(other.m_edges);
    m_hoveredNode = -1;
    m_draggedNode = -1;
    m_animAlpha = other.m_animAlpha;
    m_animFrames = other.m_animFrames;
    m_isAnimating = other.m_isAnimating;
    RecomputeCycleEdges();
    if (m_layoutMode != GraphLayoutMode::ForceDirected) {
        ApplyCurrentLayoutGeometry();
    }
}

void GraphView::RecomputeCycleEdges() {
    m_isCycleEdge.assign(m_edges.size(), false);
    const size_t n = m_nodes.size();
    if (n == 0 || m_edges.empty()) return;

    std::vector<std::vector<std::pair<size_t, size_t>>> adj(n);
    for (size_t ei = 0; ei < m_edges.size(); ++ei) {
        if (m_edges[ei].from < n && m_edges[ei].to < n && m_edges[ei].from != m_edges[ei].to) {
            adj[m_edges[ei].from].emplace_back(m_edges[ei].to, ei);
        }
    }

    // Standard 3-color DFS (0 = unvisited, 1 = on stack, 2 = done)
    std::vector<uint8_t> color(n, 0);
    auto dfs = [&](auto&& self, size_t u) -> void {
        color[u] = 1;
        for (const auto& [v, ei] : adj[u]) {
            if (color[v] == 1) {
                m_isCycleEdge[ei] = true;
            } else if (color[v] == 0) {
                self(self, v);
            }
        }
        color[u] = 2;
    };
    for (size_t i = 0; i < n; ++i) {
        if (color[i] == 0) dfs(dfs, i);
    }
}

void GraphView::SetHighlightCycles(bool highlight) {
    m_highlightCycles = highlight;
    if (highlight && m_isCycleEdge.size() != m_edges.size()) {
        RecomputeCycleEdges();
    }
}

void GraphView::SetLayoutMode(GraphLayoutMode mode) {
    m_layoutMode = mode;
    ApplyCurrentLayoutGeometry();
}

void GraphView::ResetAndRelayout() {
    ResetView();
    for (auto& nd : m_nodes) {
        nd.isPinned = false;
        nd.vx = 0.0f;
        nd.vy = 0.0f;
    }
    ApplyCurrentLayoutGeometry();
}

void GraphView::ApplyCurrentLayoutGeometry() {
    const size_t n = m_nodes.size();
    if (n == 0) return;

    if (m_layoutMode == GraphLayoutMode::ForceDirected) {
        StartIntroAnimation();
        return;
    }

    m_isAnimating = false;
    m_animAlpha = 0.0f;
    constexpr float kTwoPi = 6.28318530718f;

    if (m_layoutMode == GraphLayoutMode::RadialHub) {
        std::vector<size_t> order(n);
        for (size_t i = 0; i < n; ++i) order[i] = i;
        std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
            return m_nodes[a].neighbors.size() > m_nodes[b].neighbors.size();
        });

        size_t idx = 0;
        if (n >= 1) {
            m_nodes[order[0]].x = 0.0f;
            m_nodes[order[0]].y = 0.0f;
            idx = 1;
        }
        int ring = 1;
        while (idx < n) {
            const float radius = 115.0f * static_cast<float>(ring);
            const size_t cap = static_cast<size_t>(6 * ring + 2);
            const size_t count = (std::min)(cap, n - idx);
            for (size_t k = 0; k < count; ++k) {
                float angle = kTwoPi * (static_cast<float>(k) / static_cast<float>(count));
                m_nodes[order[idx + k]].x = std::cos(angle) * radius;
                m_nodes[order[idx + k]].y = std::sin(angle) * radius;
            }
            idx += count;
            ++ring;
        }
        return;
    }

    if (m_layoutMode == GraphLayoutMode::FolderClusters) {
        std::vector<std::wstring> folders;
        std::vector<std::vector<size_t>> groups;
        for (size_t i = 0; i < n; ++i) {
            const std::wstring& fn = m_nodes[i].folderName.empty() ? L"(root)" : m_nodes[i].folderName;
            size_t gIdx = folders.size();
            for (size_t g = 0; g < folders.size(); ++g) {
                if (folders[g] == fn) { gIdx = g; break; }
            }
            if (gIdx == folders.size()) {
                folders.push_back(fn);
                groups.emplace_back();
            }
            groups[gIdx].push_back(i);
        }
        const size_t gCount = groups.size();
        const size_t cols = (std::max)(size_t{1}, static_cast<size_t>(std::ceil(std::sqrt(static_cast<double>(gCount)))));
        const size_t rows = (gCount + cols - 1) / cols;
        const float spacing = 220.0f;
        for (size_t g = 0; g < gCount; ++g) {
            float gx = (static_cast<float>(g % cols) - (static_cast<float>(cols) - 1.0f) * 0.5f) * spacing;
            float gy = (static_cast<float>(g / cols) - (static_cast<float>(rows) - 1.0f) * 0.5f) * spacing;
            const auto& members = groups[g];
            if (members.size() == 1) {
                m_nodes[members[0]].x = gx;
                m_nodes[members[0]].y = gy;
            } else {
                const float r = (std::min)(82.0f, 30.0f + static_cast<float>(members.size()) * 6.0f);
                for (size_t k = 0; k < members.size(); ++k) {
                    float angle = kTwoPi * (static_cast<float>(k) / static_cast<float>(members.size()));
                    m_nodes[members[k]].x = gx + std::cos(angle) * r;
                    m_nodes[members[k]].y = gy + std::sin(angle) * r;
                }
            }
        }
        return;
    }

    if (m_layoutMode == GraphLayoutMode::DependencyHierarchy) {
        std::vector<int> inDeg(n, 0);
        std::vector<int> outDeg(n, 0);
        for (const auto& e : m_edges) {
            if (e.from < n && e.to < n && e.from != e.to) {
                ++outDeg[e.from];
                ++inDeg[e.to];
            }
        }
        // Tier 0 (top): shared libraries/targets (inDeg > 0 && outDeg == 0)
        // Tier 1 (middle): intermediate modules (inDeg > 0 && outDeg > 0)
        // Tier 2 (bottom): entry pages/roots (inDeg == 0 && outDeg > 0)
        // Tier 3 (bottom-most): isolated nodes
        std::vector<size_t> tiers[4];
        for (size_t i = 0; i < n; ++i) {
            if (inDeg[i] > 0 && outDeg[i] == 0) tiers[0].push_back(i);
            else if (inDeg[i] > 0 && outDeg[i] > 0) tiers[1].push_back(i);
            else if (outDeg[i] > 0) tiers[2].push_back(i);
            else tiers[3].push_back(i);
        }
        std::vector<int> activeTiers;
        for (int t = 0; t < 4; ++t) if (!tiers[t].empty()) activeTiers.push_back(t);
        const float rowSpacing = 135.0f;
        const float colSpacing = 115.0f;
        for (size_t rIdx = 0; rIdx < activeTiers.size(); ++rIdx) {
            const auto& row = tiers[activeTiers[rIdx]];
            float y = (static_cast<float>(rIdx) - (static_cast<float>(activeTiers.size()) - 1.0f) * 0.5f) * rowSpacing;
            for (size_t cIdx = 0; cIdx < row.size(); ++cIdx) {
                float x = (static_cast<float>(cIdx) - (static_cast<float>(row.size()) - 1.0f) * 0.5f) * colSpacing;
                m_nodes[row[cIdx]].x = x;
                m_nodes[row[cIdx]].y = y;
            }
        }
    }
}

} // namespace phide::ui
