/**
 * @file ApiTesterView.hpp
 * @brief Production-ready full-fledged API Tester view (Postman / Thunder Client style in phide design).
 *        Supports GET, POST, PUT, PATCH, DELETE, HEAD, OPTIONS, query params, auth, headers,
 *        body (none, raw JSON, form-data, x-www-form-urlencoded), request settings, and async WinHTTP execution.
 */

#pragma once

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <vector>
#include <string>
#include <unordered_map>
#include <mutex>
#include <chrono>
#include <memory>
#include <functional>
#include "phide/app/AppConfig.hpp"
#include "phide/ui/Theme.hpp"
#include "phide/ui/LucideIcons.hpp"

namespace phide::ui {

/**
 * @enum HttpMethod
 * @brief Supported HTTP Request Methods
 */
enum class HttpMethod {
    Get,
    Post,
    Put,
    Patch,
    Delete,
    Head,
    Options
};

inline const wchar_t* HttpMethodToString(HttpMethod m) {
    switch (m) {
        case HttpMethod::Get:     return L"GET";
        case HttpMethod::Post:    return L"POST";
        case HttpMethod::Put:     return L"PUT";
        case HttpMethod::Patch:   return L"PATCH";
        case HttpMethod::Delete:  return L"DELETE";
        case HttpMethod::Head:    return L"HEAD";
        case HttpMethod::Options: return L"OPTIONS";
    }
    return L"GET";
}

inline D2D1_COLOR_F GetMethodColor(HttpMethod m) {
    switch (m) {
        case HttpMethod::Get:     return D2D1::ColorF(0.13f, 0.77f, 0.37f, 1.0f); // #22C55E Green
        case HttpMethod::Post:    return D2D1::ColorF(0.98f, 0.45f, 0.09f, 1.0f); // #F97316 Orange
        case HttpMethod::Put:     return D2D1::ColorF(0.23f, 0.51f, 0.96f, 1.0f); // #3B82F6 Blue
        case HttpMethod::Patch:   return D2D1::ColorF(0.66f, 0.33f, 0.97f, 1.0f); // #A855F7 Purple
        case HttpMethod::Delete:  return D2D1::ColorF(0.94f, 0.27f, 0.27f, 1.0f); // #EF4444 Red
        case HttpMethod::Head:    return D2D1::ColorF(0.58f, 0.64f, 0.72f, 1.0f); // #94A3B8 Slate
        case HttpMethod::Options: return D2D1::ColorF(0.02f, 0.71f, 0.83f, 1.0f); // #06B6D4 Cyan
    }
    return D2D1::ColorF(0.8f, 0.8f, 0.8f, 1.0f);
}

enum class ApiRequestTab {
    Params,
    Auth,
    Headers,
    Body,
    Settings,
    Environment
};

enum class ApiAuthType {
    NoAuth,
    BearerToken,
    ApiKey,
    BasicAuth,
    OAuth2
};

enum class ApiBodyType {
    None,
    RawJson,
    FormData,
    UrlEncoded,
    GraphQL
};

enum class ApiResponseTab {
    Body,
    Headers,
    Cookies
};

struct ApiKeyValueItem {
    bool enabled = true;
    std::wstring key;
    std::wstring value;
    std::wstring description;

    // Runtime hit bounds
    D2D1_RECT_F checkBounds{};
    D2D1_RECT_F keyBounds{};
    D2D1_RECT_F valBounds{};
    D2D1_RECT_F descBounds{};
    D2D1_RECT_F deleteBounds{};
};

struct ApiStreamEvent {
    size_t index = 0;
    std::wstring timestamp;      // e.g. "19:18:54.731"
    std::wstring rawText;        // e.g. "data: { ... }" or "[DONE]"
    std::wstring formattedJson;  // Formatted pretty JSON if valid JSON
    bool isDone = false;
    bool isExpanded = false;     // Collapsible state
    D2D1_RECT_F itemBounds{};
    D2D1_RECT_F toggleBounds{};
    D2D1_RECT_F collapseBounds{};
};

struct ApiResponseTiming {
    double dnsMs = 28.0;
    double tcpMs = 35.0;
    double sslMs = 62.0;
    double ttfbMs = 0.0;
    double downloadMs = 0.0;
    double processMs = 0.5;
    double totalMs = 0.0;
};

struct ApiResponseData {
    bool hasResponse = false;
    bool isError = false;
    int statusCode = 0;
    std::wstring statusText;
    double timeMs = 0.0;
    size_t sizeBytes = 0;
    std::wstring body;
    std::vector<std::pair<std::wstring, std::wstring>> headers;
    std::vector<std::wstring> cookies;
    std::wstring errorMessage;
    std::wstring errorFilePath;
    size_t errorLine = 0;
    std::wstring errorDetail;

    // Streaming response data (SSE / chunked)
    bool isStream = false;
    bool streamClosed = false;
    std::vector<ApiStreamEvent> streamEvents;
    ApiResponseTiming timing;
};

struct ApiRequestSession {
    std::wstring name;
    HttpMethod method = HttpMethod::Get;
    std::wstring url;
    ApiRequestTab activeReqTab = ApiRequestTab::Params;

    // Params
    std::vector<ApiKeyValueItem> params;

    // Auth
    ApiAuthType authType = ApiAuthType::NoAuth;
    std::wstring bearerToken;
    std::wstring apiKeyName;
    std::wstring apiKeyValue;
    bool apiKeyInHeader = true;
    std::wstring basicUser;
    std::wstring basicPass;
    std::wstring oauthTokenUrl;
    std::wstring oauthClientId;
    std::wstring oauthClientSecret;
    std::wstring oauthScope;

    // WebSocket state
    bool isWsConnected = false;
    std::vector<std::wstring> wsMessages;
    std::wstring collectionFolder;

    // Headers
    std::vector<ApiKeyValueItem> headers;

    // Body
    ApiBodyType bodyType = ApiBodyType::None;
    std::wstring bodyText;
    std::vector<ApiKeyValueItem> formData;
    std::vector<ApiKeyValueItem> urlEncoded;

    // GraphQL
    std::wstring graphqlQuery = L"query {\n  \n}";
    std::wstring graphqlVariables = L"{\n  \n}";
    size_t graphqlQueryCaret = 0;
    size_t graphqlVarsCaret = 0;
    float graphqlSplitRatio = 0.60f;

    // Settings
    bool verifySsl = false;
    bool followRedirects = true;
    std::wstring timeoutMsStr = L"15000";

    // Response
    ApiResponseData response;
    bool isSending = false;
    bool isStreaming = false;
    float reqScrollY = 0.0f;
    float reqScrollX = 0.0f;
    float respScrollY = 0.0f;
    float respScrollX = 0.0f;
    ApiResponseTab activeRespTab = ApiResponseTab::Body;

    // Carets
    size_t urlCaret = 0;
    size_t bodyCaret = 0;
    size_t cellCaret = 0;
};

enum class ApiFocusField {
    None,
    Url,
    Body,
    GraphqlQuery,
    GraphqlVars,
    ResponseBody,
    ParamKey,
    ParamVal,
    ParamDesc,
    HeaderKey,
    HeaderVal,
    HeaderDesc,
    FormKey,
    FormVal,
    FormDesc,
    UrlEncKey,
    UrlEncVal,
    UrlEncDesc,
    AuthToken,
    ApiKeyName,
    ApiKeyValue,
    AuthUser,
    AuthPass,
    OAuthTokenUrl,
    OAuthClientId,
    OAuthClientSecret,
    OAuthScope,
    EnvVarKey,
    EnvVarVal,
    EnvVarDesc,
    SettingsTimeout
};

struct ApiEnvEntry {
    std::wstring name = L"Default";
    std::vector<ApiKeyValueItem> vars;
};

struct ApiCookieEntry {
    std::wstring domain;
    std::wstring path = L"/";
    std::wstring name;
    std::wstring value;
};

struct ApiCollectionEntry {
    std::wstring folder = L"Default";
    ApiRequestSession request;
};

/**
 * @class ApiTesterView
 * @brief Production-ready API Tester inside Phide Editor Canvas
 */
class ApiTesterView {
public:
    ApiTesterView();
    ~ApiTesterView();

    // #42 Environments, Collections, Cookie Jar, OAuth2, OpenAPI / Postman / .http & WebSockets
    [[nodiscard]] std::wstring ResolveEnvTemplate(const std::wstring& input) const;
    void SetEnvironments(const std::vector<ApiEnvEntry>& envs, size_t activeIdx);
    [[nodiscard]] const std::vector<ApiEnvEntry>& GetEnvironments() const noexcept { return m_environments; }
    [[nodiscard]] size_t GetActiveEnvIndex() const noexcept { return m_activeEnvIdx; }
    void StoreCookieFromSetCookieHeader(const std::wstring& host, const std::wstring& setCookieHeader);
    [[nodiscard]] std::wstring BuildCookieHeaderForHost(const std::wstring& host, const std::wstring& path) const;
    [[nodiscard]] const std::vector<ApiCookieEntry>& GetCookieJar() const noexcept { return m_cookieJar; }
    void ClearCookieJar();
    void SaveCurrentRequestToCollection(const std::wstring& folder = L"Default");
    [[nodiscard]] const std::vector<ApiCollectionEntry>& GetCollections() const noexcept { return m_collections; }
    [[nodiscard]] static std::vector<ApiRequestSession> ParseDotHttp(const std::wstring& content);
    [[nodiscard]] static std::wstring ExportDotHttp(const std::vector<ApiRequestSession>& sessions);
    static bool ImportPostmanCollection(const std::string& jsonUtf8, std::vector<ApiRequestSession>& outSessions);
    [[nodiscard]] static std::string ExportPostmanCollection(const std::vector<ApiRequestSession>& sessions);
    static bool ImportOpenApiSpec(const std::string& jsonUtf8, std::vector<ApiRequestSession>& outSessions);
    bool FetchOAuth2AccessToken(ApiRequestSession& session, std::wstring& outError);
    void DisconnectWebSocket();

    void SetHwnd(HWND hwnd) noexcept { m_hwnd = hwnd; }
    void SetWorkspaceRoot(const std::wstring& root) { m_workspaceRoot = root; }
    void SetOnJumpToErrorLocation(std::function<void(const std::wstring&, size_t)> cb) {
        m_onJumpToErrorLocation = std::move(cb);
    }
    void DiscardDeviceResources();

    void Render(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config,
                float x, float w, float y, float h);

    bool HandleMouseMove(POINT clientPt, const app::AppConfig& config, Theme& theme);
    bool HandleLButtonDown(POINT clientPt, const app::AppConfig& config, Theme& theme);
    bool HandleLButtonDblClk(POINT clientPt, const app::AppConfig& config, Theme& theme);
    bool HandleLButtonUp(POINT clientPt);
    bool HandleMouseWheel(short delta, float mouseY);
    bool HandleHMouseWheel(short delta, float mouseY);
    bool HandleChar(wchar_t ch);
    bool HandleKeyDown(WPARAM key);
    LPCWSTR GetCursorForPoint(POINT clientPt) const noexcept;

    float GetResponseMaxScrollY(const ApiRequestSession& s) const;
    float GetResponseMaxScrollX(const ApiRequestSession& s) const;
    float GetRequestMaxScrollY(const ApiRequestSession& s) const;
    float GetRequestMaxScrollX(const ApiRequestSession& s) const;

    std::wstring GetActiveRequestDisplay() const;

    void AddNewSession();
    void CloseSession(size_t index);
    void SaveSessionsToDisk();
    void LoadSessionsFromDisk();
    void SendCurrentRequest();
    bool TryImportCurlCommand(const std::wstring& rawText, ApiRequestSession& s);
    void OpenEndpointFromRoute(const std::wstring& methodStr, const std::wstring& fullUrl) {
        AddNewSession();
        if (m_sessions.empty()) return;
        auto& s = m_sessions[m_activeSessionIdx];
        if (methodStr == L"POST") s.method = HttpMethod::Post;
        else if (methodStr == L"PUT") s.method = HttpMethod::Put;
        else if (methodStr == L"PATCH") s.method = HttpMethod::Patch;
        else if (methodStr == L"DELETE") s.method = HttpMethod::Delete;
        else if (methodStr == L"HEAD") s.method = HttpMethod::Head;
        else if (methodStr == L"OPTIONS") s.method = HttpMethod::Options;
        else s.method = HttpMethod::Get;
        s.url = fullUrl;
        s.urlCaret = fullUrl.length();
        s.name = methodStr + L" " + fullUrl;
        SyncUrlToParams(s);
        m_focusedField = ApiFocusField::Url;
    }
    [[nodiscard]] std::unordered_map<std::wstring, std::wstring> BuildEnvironmentVariableMap() const {
        std::unordered_map<std::wstring, std::wstring> out;
        if (m_activeEnvIdx < m_environments.size()) {
            for (const auto& kv : m_environments[m_activeEnvIdx].vars) {
                if (kv.enabled && !kv.key.empty()) {
                    out[kv.key] = kv.value;
                }
            }
        }
        return out;
    }
    [[nodiscard]] ApiRequestSession BuildSessionFromHttpBlock(
        const std::wstring& methodStr,
        const std::wstring& resolvedUrl,
        const std::vector<std::pair<std::wstring, std::wstring>>& headers,
        const std::wstring& body) {
        ApiRequestSession s;
        if (methodStr == L"POST") s.method = HttpMethod::Post;
        else if (methodStr == L"PUT") s.method = HttpMethod::Put;
        else if (methodStr == L"PATCH") s.method = HttpMethod::Patch;
        else if (methodStr == L"DELETE") s.method = HttpMethod::Delete;
        else if (methodStr == L"HEAD") s.method = HttpMethod::Head;
        else if (methodStr == L"OPTIONS") s.method = HttpMethod::Options;
        else s.method = HttpMethod::Get;
        s.url = resolvedUrl;
        s.urlCaret = resolvedUrl.length();
        s.name = methodStr + L" " + resolvedUrl;
        EnsureDefaultData(s);
        s.headers.clear();
        for (const auto& h : headers) {
            ApiKeyValueItem kv;
            kv.enabled = true;
            kv.key = h.first;
            kv.value = h.second;
            s.headers.push_back(std::move(kv));
        }
        s.headers.push_back({});
        if (!body.empty()) {
            s.bodyType = ApiBodyType::RawJson;
            s.bodyText = body;
            s.activeReqTab = ApiRequestTab::Body;
        }
        SyncUrlToParams(s);
        return s;
    }
    ApiResponseData ExecuteExternalSessionBlocking(const ApiRequestSession& s) {
        return ExecuteNetworkRequest(s, nullptr);
    }
    void OpenFromHttpBlock(const std::wstring& methodStr,
                           const std::wstring& resolvedUrl,
                           const std::vector<std::pair<std::wstring, std::wstring>>& headers,
                           const std::wstring& body,
                           const ApiResponseData* pPrecomputedResponse = nullptr) {
        AddNewSession();
        if (m_sessions.empty()) return;
        ApiRequestSession s = BuildSessionFromHttpBlock(methodStr, resolvedUrl, headers, body);
        if (pPrecomputedResponse && pPrecomputedResponse->hasResponse) {
            s.response = *pPrecomputedResponse;
        }
        m_sessions[m_activeSessionIdx] = std::move(s);
        m_focusedField = ApiFocusField::Url;
    }
    void ExtractPhpOrNginxErrorLocation(const std::wstring& responseBody, int statusCode,
                                        std::wstring& outFile, size_t& outLine, std::wstring& outDetail) const;

private:
    void EnsureDefaultData(ApiRequestSession& session);
    void SyncParamsToUrl(ApiRequestSession& session);
    void SyncUrlToParams(ApiRequestSession& session);
    using StreamChunkCallback = std::function<void(const std::string& chunk, bool isStream)>;
    ApiResponseData ExecuteNetworkRequest(const ApiRequestSession& session, StreamChunkCallback onChunk = nullptr);

    std::wstring* GetActiveCellString(ApiRequestSession& s);
    void PasteFromClipboard();
    void CopyResponseToClipboard();

    void ClearSelection() noexcept;
    void DeleteSelectedRange(ApiRequestSession& s);
    std::wstring GetSelectedText(const ApiRequestSession& s) const;

    void UpdateHeaderSuggestions(const std::wstring& currentText);
    void SelectHeaderSuggestion(size_t index);

    // Helpers for rendering sub-components
    void RenderSessionTabBar(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float x, float y, float w, float h);
    void RenderUrlBar(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float x, float y, float w);
    void RenderMethodDropdown(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config);
    void RenderAuthDropdown(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config);
    void RenderHeaderSuggestions(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config);
    void RenderSubNavTabs(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float x, float y, float w);
    void RenderSubNavContent(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float x, float y, float w, float h);
    void RenderKeyValueTable(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config,
                             float x, float y, float w, float h,
                             std::vector<ApiKeyValueItem>& rows,
                             ApiFocusField keyField, ApiFocusField valField, ApiFocusField descField,
                             const wchar_t* addBtnLabel);
    void RenderAuthTab(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float x, float y, float w, float h);
    void RenderBodyTab(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float x, float y, float w, float h);
    void RenderGraphqlBody(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float x, float y, float w, float h);
    void RenderSettingsTab(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float x, float y, float w, float h);
    void RenderResponseSection(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float x, float y, float w, float h);
    void RenderStreamEvents(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float x, float y, float w, float h, ApiRequestSession& s);
    void RenderTimingPopup(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config);

private:
    HWND m_hwnd = nullptr;
    std::mutex m_mutex;
    LucideIcons m_icons;

    std::vector<ApiRequestSession> m_sessions;
    size_t m_activeSessionIdx = 0;

    // Session tabs targets
    struct SessionTabTarget {
        size_t index = 0;
        D2D1_RECT_F tabRc{};
        D2D1_RECT_F closeRc{};
    };
    std::vector<SessionTabTarget> m_sessionTabTargets;
    D2D1_RECT_F m_rcAddSessionBtn{};

    // Layout metrics & hit targets
    float m_viewX = 0.0f;
    float m_viewY = 0.0f;
    float m_viewW = 0.0f;
    float m_viewH = 0.0f;
    float m_subContentH = 200.0f;
    float m_respContentH = 200.0f;
    float m_splitRatio = 0.52f;
    bool m_isDraggingSplitter = false;
    float m_splitterH = 8.0f;
    D2D1_RECT_F m_rcSplitter{};

    POINT m_mousePt{ -1, -1 };

    // Request Bar targets
    D2D1_RECT_F m_rcMethodBtn{};
    D2D1_RECT_F m_rcUrlBox{};
    D2D1_RECT_F m_rcSendBtn{};
    bool m_isMethodDropdownOpen = false;
    D2D1_RECT_F m_rcMethodDropdown{};

    // Auth dropdown & inputs
    bool m_isAuthDropdownOpen = false;
    D2D1_RECT_F m_rcAuthTypeBtn{};
    D2D1_RECT_F m_rcAuthDropdown{};
    D2D1_RECT_F m_rcAuthField1{};
    D2D1_RECT_F m_rcAuthField2{};
    D2D1_RECT_F m_rcApiKeyHeaderBtn{};
    D2D1_RECT_F m_rcApiKeyQueryBtn{};
    bool m_showBearerToken = false;
    D2D1_RECT_F m_rcBearerEyeBtn{};

    // Timing breakdown popup & status
    bool m_showTimingPopup = false;
    D2D1_RECT_F m_rcStatusBadge{};
    D2D1_RECT_F m_rcTimingPopup{};

    // Settings tab targets
    D2D1_RECT_F m_rcSslToggleBtn{};
    D2D1_RECT_F m_rcRedirectToggleBtn{};
    D2D1_RECT_F m_rcTimeoutInput{};

    // Sub nav tabs bounds
    std::vector<std::pair<ApiRequestTab, D2D1_RECT_F>> m_subNavTabs;

    // Body format selector bounds
    std::vector<std::pair<ApiBodyType, D2D1_RECT_F>> m_bodyFormatTabs;
    D2D1_RECT_F m_rcBodyEditor{};
    D2D1_RECT_F m_rcGraphqlQuery{};
    D2D1_RECT_F m_rcGraphqlVars{};

    // Response tabs bounds
    std::vector<std::pair<ApiResponseTab, D2D1_RECT_F>> m_respNavTabs;
    D2D1_RECT_F m_rcCopyBtn{};
    D2D1_RECT_F m_rcClearBtn{};
    D2D1_RECT_F m_rcAddRowBtn{};
    D2D1_RECT_F m_rcResponseBodyArea{};

    // Header Autocomplete Dropdown state
    bool m_isHeaderSuggestOpen = false;
    bool m_isHeaderKeySuggest = true;
    size_t m_headerSuggestRow = 0;
    D2D1_RECT_F m_rcHeaderSuggest{};
    std::vector<std::wstring> m_headerSuggestions;
    int m_headerSuggestHoverIdx = -1;

    // Selection & Mouse Drag state (Ctrl+A / Selection range)
    bool m_hasSelection = false;
    size_t m_selStart = 0;
    size_t m_selEnd = 0;
    size_t m_selAnchor = 0;
    bool m_isMouseSelecting = false;

    // Response selection state
    bool m_hasRespSelection = false;
    size_t m_respSelStart = 0;
    size_t m_respSelEnd = 0;
    size_t m_respSelAnchor = 0;
    bool m_isRespSelecting = false;

    // Active Focus & Caret state
    ApiFocusField m_focusedField = ApiFocusField::Url;
    size_t m_focusedRowIndex = 0;
    DWORD m_lastCaretBlink = 0;
    bool m_showCaret = true;

    // Scrollbar state and hit testing
    enum class ApiScrollbarTarget { None, ReqVert, ReqHoriz, RespVert, RespHoriz };
    bool m_isDraggingScrollbar = false;
    ApiScrollbarTarget m_dragScrollbarTarget = ApiScrollbarTarget::None;
    float m_scrollbarDragStartPos = 0.0f;
    float m_scrollbarDragStartScroll = 0.0f;

    // Response scrollbars
    D2D1_RECT_F m_rcRespVertTrack{};
    D2D1_RECT_F m_rcRespVertThumb{};
    D2D1_RECT_F m_rcRespHorizTrack{};
    D2D1_RECT_F m_rcRespHorizThumb{};
    bool m_respHasVertScroll = false;
    bool m_respHasHorizScroll = false;
    float m_respContentW = 800.0f;

    // Request body scrollbars
    D2D1_RECT_F m_rcReqVertTrack{};
    D2D1_RECT_F m_rcReqVertThumb{};
    D2D1_RECT_F m_rcReqHorizTrack{};
    D2D1_RECT_F m_rcReqHorizThumb{};
    bool m_reqHasVertScroll = false;
    bool m_reqHasHorizScroll = false;

    void DrawScrollbar(ID2D1RenderTarget* pRT, Theme& theme, const D2D1_RECT_F& trackRc,
                       const D2D1_RECT_F& thumbRc, bool isHovered, bool isDragging);

    // Toast notification
    std::wstring m_toastMessage;
    DWORD m_toastExpiry = 0;

    // PHP / Nginx Error Jump banner & callback
    std::wstring m_workspaceRoot;
    D2D1_RECT_F m_rcErrorJumpBanner{};
    std::function<void(const std::wstring&, size_t)> m_onJumpToErrorLocation;

    // #42 Environment variables, Collections, Cookie Jar, OAuth2 & WebSockets
    struct WsSessionState {
        std::atomic<bool> alive{false};
        void* hSession = nullptr;
        void* hConnect = nullptr;
        void* hRequest = nullptr;
        void* hWebSocket = nullptr;
        std::mutex ioMutex;
        std::thread recvThread;
    };
    void SaveEnvsToDisk() const;
    void LoadEnvsFromDisk();
    void SaveCollectionsToDisk() const;
    void LoadCollectionsFromDisk();
    void SaveCookiesToDisk() const;
    void LoadCookiesFromDisk();
    void StartOrSendWebSocket(size_t sessionIdx);
    void RenderEnvironmentTab(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config, float x, float y, float w, float h);
    void RenderEnvDropdown(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config);
    void RenderCollectionsDropdown(ID2D1RenderTarget* pRT, Theme& theme, const app::AppConfig& config);

    std::vector<ApiEnvEntry> m_environments;
    size_t m_activeEnvIdx = 0;
    mutable std::mutex m_cookieMutex;
    std::vector<ApiCookieEntry> m_cookieJar;
    std::vector<ApiCollectionEntry> m_collections;
    std::shared_ptr<WsSessionState> m_wsState = std::make_shared<WsSessionState>();
    std::shared_ptr<std::atomic<bool>> m_viewAlive = std::make_shared<std::atomic<bool>>(true);
    bool m_isEnvDropdownOpen = false;
    bool m_isCollectionsOpen = false;
    D2D1_RECT_F m_rcEnvBtn{};
    D2D1_RECT_F m_rcEnvDropdown{};
    D2D1_RECT_F m_rcSaveCollectionBtn{};
    D2D1_RECT_F m_rcCollectionsBtn{};
    D2D1_RECT_F m_rcCollectionsDropdown{};
    D2D1_RECT_F m_rcImportBtn{};
    D2D1_RECT_F m_rcExportBtn{};
    D2D1_RECT_F m_rcClearCookiesBtn{};
    D2D1_RECT_F m_rcAuthField3{};
    D2D1_RECT_F m_rcAuthField4{};
    D2D1_RECT_F m_rcOAuthFetchBtn{};
    std::vector<D2D1_RECT_F> m_collectionItemRects;
    std::vector<D2D1_RECT_F> m_envItemRects;
};

} // namespace phide::ui
