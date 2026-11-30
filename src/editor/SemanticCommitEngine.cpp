#include "phide/editor/SemanticCommitEngine.hpp"
#include <algorithm>
#include <cwctype>
#include <sstream>
#include <regex>

namespace phide::editor {

static std::wstring ToLower(const std::wstring& s) {
    std::wstring res = s;
    for (auto& c : res) c = towlower(c);
    return res;
}

static std::wstring Trim(const std::wstring& s) {
    size_t first = s.find_first_not_of(L" \t\r\n");
    if (first == std::wstring::npos) return L"";
    size_t last = s.find_last_not_of(L" \t\r\n");
    return s.substr(first, (last - first + 1));
}

static void AddUnique(std::vector<std::wstring>& out, const std::wstring& msg) {
    if (msg.empty()) return;
    if (std::find(out.begin(), out.end(), msg) == out.end()) {
        out.push_back(msg);
    }
}

std::wstring SemanticCommitEngine::Generate(const std::vector<GitChangeInfo>& changes, const std::wstring& diffOutput, size_t variantSeed) {
    if (changes.empty()) {
        return L"chore: update repository files";
    }

    const auto& primary = changes[0];
    const std::wstring& path = primary.path;
    const std::wstring& fileName = primary.fileName;
    const std::wstring& status = primary.status;

    size_t dotPos = fileName.rfind(L'.');
    std::wstring baseName = (dotPos != std::wstring::npos) ? fileName.substr(0, dotPos) : fileName;
    std::wstring ext = (dotPos != std::wstring::npos) ? ToLower(fileName.substr(dotPos)) : L"";
    std::wstring lowerPath = ToLower(path);
    std::wstring lowerBase = ToLower(baseName);

    // Parse up to 400 diff lines into added / deleted lines (fast & bounded)
    std::vector<std::wstring> addedLines;
    std::vector<std::wstring> deletedLines;
    {
        std::wistringstream diffStream(diffOutput);
        std::wstring dLine;
        size_t scanned = 0;
        while (scanned < 400 && std::getline(diffStream, dLine)) {
            ++scanned;
            if (dLine.empty()) continue;
            if (dLine[0] == L'+' && dLine.substr(0, 3) != L"+++") {
                addedLines.push_back(Trim(dLine.substr(1)));
            } else if (dLine[0] == L'-' && dLine.substr(0, 3) != L"---") {
                deletedLines.push_back(Trim(dLine.substr(1)));
            }
        }
    }

    std::wstring addedText;
    for (const auto& l : addedLines) {
        if (addedText.size() > 6000) break;
        addedText += l + L" ";
    }
    std::wstring deletedText;
    for (const auto& l : deletedLines) {
        if (deletedText.size() > 4000) break;
        deletedText += l + L" ";
    }
    std::wstring lowerAdded = ToLower(addedText);
    std::wstring lowerDeleted = ToLower(deletedText);

    // 1. Extract primary symbol (static regexes for zero lag)
    std::wstring symbol;
    {
        static const std::wregex symRegex(LR"((?:const|let|var|function|class|def|struct|enum)\s+([A-Za-z0-9_$]+))");
        for (const auto& ln : addedLines) {
            std::wsmatch match;
            if (std::regex_search(ln, match, symRegex) && match.size() > 1) {
                std::wstring found = match[1].str();
                if (found.length() > 1 &&
                    found != L"React" && found != L"useState" && found != L"useEffect" &&
                    found != L"useCallback" && found != L"useMemo" && found != L"useRef" &&
                    found != L"require" && found != L"import" && found != L"export" &&
                    found != L"default" && found != L"function" && found != L"class") {
                    symbol = found;
                    break;
                }
            }
        }
    }

    std::wstring scope = (!symbol.empty() && symbol.length() > 1) ? symbol : baseName;
    if (scope.length() <= 1) scope = L"core";

    std::vector<std::wstring> candidates;
    candidates.reserve(256);

    const std::wstring multiSuffix = (changes.size() > 1)
        ? (L" and " + std::to_wstring(changes.size() - 1) + L" other " + (changes.size() == 2 ? L"file" : L"files"))
        : L"";

    // Helper to expand (types x verbs x objects x details) into rich contextual candidates
    auto expandCombos = [&](const std::vector<std::wstring>& types,
                            const std::vector<std::wstring>& verbs,
                            const std::vector<std::wstring>& objects,
                            const std::vector<std::wstring>& details) {
        for (const auto& tp : types) {
            for (const auto& vb : verbs) {
                for (const auto& ob : objects) {
                    for (const auto& dt : details) {
                        std::wstring msg = tp + L"(" + scope + L"): " + vb + L" " + ob;
                        if (!dt.empty()) msg += L" " + dt;
                        AddUnique(candidates, msg);
                    }
                }
            }
        }
    };

    // 2. Deleted files
    if (status == L"D") {
        expandCombos(
            { L"refactor", L"chore" },
            { L"remove", L"clean up", L"deprecate", L"drop" },
            { fileName + multiSuffix, L"unused " + baseName + L" module" + multiSuffix, L"obsolete " + baseName + L" implementation" + multiSuffix },
            { L"", L"from workspace", L"to simplify codebase" }
        );
    }

    // 3. Dependency manifests
    if (fileName == L"package.json" || fileName == L"composer.json" || fileName == L"package-lock.json" || fileName == L"Cargo.toml") {
        static const std::wregex pkgRegex(LR"(["'](@?[A-Za-z0-9_\-\/]+)["']:\s*["'][\^~]?[0-9])");
        std::wsmatch pkgMatch;
        if (std::regex_search(addedText, pkgMatch, pkgRegex) && pkgMatch.size() > 1) {
            std::wstring pkg = pkgMatch[1].str();
            expandCombos({ L"chore", L"build" }, { L"add", L"install", L"upgrade", L"configure" },
                         { pkg + L" dependency", pkg + L" package" }, { L"", L"in " + fileName, L"for project build" });
        } else if (std::regex_search(deletedText, pkgMatch, pkgRegex) && pkgMatch.size() > 1) {
            std::wstring pkg = pkgMatch[1].str();
            expandCombos({ L"chore", L"build" }, { L"remove", L"drop", L"clean up" },
                         { pkg + L" dependency", pkg + L" package" }, { L"", L"from " + fileName });
        } else {
            expandCombos({ L"chore", L"build" }, { L"update", L"sync", L"pin", L"refresh" },
                         { L"project dependencies", L"manifest configuration", fileName }, { L"", L"and lockfile" });
        }
    }

    // 4. Documentation files
    if (ext == L".md" || ext == L".txt" || ext == L".rst" || lowerBase.find(L"readme") != std::wstring::npos) {
        expandCombos(
            { L"docs", L"chore" },
            { L"update", L"clarify", L"expand", L"refine", L"revise", L"document" },
            { fileName + multiSuffix, L"usage instructions in " + fileName, L"project documentation", L"notes and examples" },
            { L"", L"for clarity", L"with latest changes", L"and formatting" }
        );
    }

    // 5. Stylesheets / CSS
    if (ext == L".css" || ext == L".scss" || ext == L".sass" || ext == L".less") {
        expandCombos(
            { L"style", L"feat", L"fix" },
            { L"update", L"refine", L"polish", L"adjust", L"align", L"improve" },
            { baseName + L" styles" + multiSuffix, L"layout and spacing rules", L"theme tokens and colors", L"responsive styling" },
            { L"", L"in " + fileName, L"for visual consistency", L"across breakpoints" }
        );
    }

    // 6. Test files
    if (lowerPath.find(L"test") != std::wstring::npos || lowerPath.find(L"spec") != std::wstring::npos) {
        expandCombos(
            { L"test", L"chore", L"fix" },
            { L"add", L"update", L"expand", L"strengthen", L"stabilize", L"refactor" },
            { L"unit tests for " + baseName, L"test assertions in " + fileName, L"edge-case coverage", L"test suite" },
            { L"", L"for better reliability", L"and mock fixtures" }
        );
    }

    // 7. Diff-signal driven categories (produces hundreds of accurate combinations)
    const bool hasErrorSignal = (lowerAdded.find(L"try") != std::wstring::npos || lowerAdded.find(L"catch") != std::wstring::npos ||
                                 lowerAdded.find(L"error") != std::wstring::npos || lowerAdded.find(L"throw") != std::wstring::npos ||
                                 lowerAdded.find(L"nullptr") != std::wstring::npos || lowerAdded.find(L"null") != std::wstring::npos);
    const bool hasValidationSignal = (lowerAdded.find(L"valid") != std::wstring::npos || lowerAdded.find(L"schema") != std::wstring::npos ||
                                      lowerAdded.find(L"check") != std::wstring::npos || lowerAdded.find(L"guard") != std::wstring::npos);
    const bool hasStateSignal = (lowerAdded.find(L"usestate") != std::wstring::npos || lowerAdded.find(L"useeffect") != std::wstring::npos ||
                                 lowerAdded.find(L"usememo") != std::wstring::npos || lowerAdded.find(L"usecallback") != std::wstring::npos ||
                                 lowerAdded.find(L"state") != std::wstring::npos);
    const bool hasUiSignal = (ext == L".tsx" || ext == L".jsx" || lowerAdded.find(L"classname") != std::wstring::npos ||
                              lowerAdded.find(L"render") != std::wstring::npos || lowerAdded.find(L"button") != std::wstring::npos ||
                              lowerAdded.find(L"icon") != std::wstring::npos || lowerAdded.find(L"bounds") != std::wstring::npos);
    const bool hasAsyncSignal = (lowerAdded.find(L"async") != std::wstring::npos || lowerAdded.find(L"await") != std::wstring::npos ||
                                 lowerAdded.find(L"fetch") != std::wstring::npos || lowerAdded.find(L"thread") != std::wstring::npos ||
                                 lowerAdded.find(L"promise") != std::wstring::npos);
    const bool hasDbSignal = (lowerAdded.find(L"sql") != std::wstring::npos || lowerAdded.find(L"query") != std::wstring::npos ||
                              lowerAdded.find(L"select ") != std::wstring::npos || lowerAdded.find(L"insert ") != std::wstring::npos ||
                              lowerPath.find(L"db") != std::wstring::npos);
    const bool hasPerfSignal = (lowerAdded.find(L"cache") != std::wstring::npos || lowerAdded.find(L"reserve") != std::wstring::npos ||
                                lowerAdded.find(L"debounce") != std::wstring::npos || lowerAdded.find(L"throttle") != std::wstring::npos ||
                                lowerAdded.find(L"static const") != std::wstring::npos);

    if (hasErrorSignal || hasValidationSignal) {
        expandCombos(
            { L"fix", L"refactor" },
            { L"handle", L"guard against", L"improve", L"validate", L"strengthen", L"fix" },
            { L"error handling", L"edge cases", L"input validation", L"null/boundary checks", L"exception safety" },
            { L"in " + scope, L"in " + fileName, L"during execution", L"for safer state transitions" }
        );
    }
    if (hasPerfSignal || hasAsyncSignal) {
        expandCombos(
            { L"perf", L"feat", L"refactor" },
            { L"optimize", L"streamline", L"offload", L"improve", L"accelerate" },
            { L"async execution", L"data fetching", L"runtime responsiveness", L"background processing", L"request handling" },
            { L"in " + scope, L"in " + fileName, L"to prevent UI blocking", L"for smoother performance" }
        );
    }
    if (hasUiSignal) {
        expandCombos(
            { L"feat", L"style", L"fix", L"refactor" },
            { L"update", L"refine", L"polish", L"enhance", L"restructure", L"align" },
            { L"UI layout", L"component rendering", L"visual hierarchy", L"interactive controls", L"styling and icons" },
            { L"in " + scope, L"in " + fileName, L"for cleaner presentation", L"across views" }
        );
    }
    if (hasStateSignal) {
        expandCombos(
            { L"feat", L"fix", L"refactor" },
            { L"update", L"sync", L"simplify", L"manage", L"refactor" },
            { L"component state", L"lifecycle hooks", L"state synchronization", L"reactive updates" },
            { L"in " + scope, L"in " + fileName, L"for predictable updates" }
        );
    }
    if (hasDbSignal) {
        expandCombos(
            { L"feat", L"fix", L"refactor" },
            { L"update", L"optimize", L"refine", L"secure", L"extend" },
            { L"database queries", L"schema handling", L"data access layer", L"query execution" },
            { L"in " + scope, L"in " + fileName, L"for data integrity" }
        );
    }

    // 8. General structural & fallback rich combinations (always ensures hundreds of clean options)
    const bool isNew = (status == L"A" || status == L"??");
    if (isNew) {
        expandCombos(
            { L"feat", L"chore" },
            { L"add", L"introduce", L"implement", L"create", L"scaffold" },
            { fileName + multiSuffix, baseName + L" module" + multiSuffix, scope + L" implementation" + multiSuffix },
            { L"", L"with core functionality", L"for workspace support", L"to support new workflow" }
        );
    } else {
        expandCombos(
            { L"feat", L"refactor", L"fix", L"chore" },
            { L"update", L"improve", L"refine", L"restructure", L"streamline", L"extend", L"clean up" },
            { baseName + L" logic" + multiSuffix, scope + L" behavior" + multiSuffix, fileName + multiSuffix, L"implementation details" + multiSuffix },
            { L"", L"in " + fileName, L"for better maintainability", L"and edge-case handling", L"for cleaner architecture" }
        );
    }

    if (candidates.empty()) {
        return L"chore(" + scope + L"): update " + fileName + multiSuffix;
    }

    return candidates[variantSeed % candidates.size()];
}

} // namespace phide::editor
