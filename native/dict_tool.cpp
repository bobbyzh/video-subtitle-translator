// 中英词典 · 原生 Windows 版（Win32 + WinHTTP + llama.cpp 服务）
//
// 复用项目 bin\llamacpp\llama-server.exe 与 models\hy-mt2 的离线模型：
// 程序本身只有一个 exe，不打包 Python；模型仍放在原来的 bin / models 目录。
//
// 支持：自动识别中英方向、单词多义项、整句翻译、历史记录、复制、置顶、1.8B/7B 切换。
// 命令行也可用：DictTool.exe --text "hello"

#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define _WINSOCK_DEPRECATED_NO_WARNINGS
#define _WIN32_WINNT 0x0A00

#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <winhttp.h>
#include <shellapi.h>
#include <winsock2.h>
#include <ws2tcpip.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <regex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "t2s_table.h"

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace fs = std::filesystem;

// ---------------- 配色 ----------------
static const COLORREF C_BG = RGB(242, 244, 247);
static const COLORREF C_CARD = RGB(255, 255, 255);
static const COLORREF C_BORDER = RGB(227, 231, 238);
static const COLORREF C_TEXT = RGB(17, 24, 39);
static const COLORREF C_MUTED = RGB(107, 114, 128);
static const COLORREF C_FAINT = RGB(154, 163, 175);
static const COLORREF C_ACCENT = RGB(37, 99, 235);
static const COLORREF C_ACCENT_DARK = RGB(29, 78, 216);
static const COLORREF C_ACCENT_HOVER = RGB(59, 130, 246);
static const COLORREF C_SOFT = RGB(238, 244, 255);
static const COLORREF C_GREEN = RGB(21, 128, 61);
static const COLORREF C_WARN = RGB(180, 83, 9);
static const COLORREF C_RED = RGB(185, 28, 28);

// ---------------- 控件与消息 ----------------
enum {
    ID_TITLE = 100, ID_SUB, ID_ONTOP, ID_LBL_IN, ID_BADGE, ID_MODE, ID_INPUT,
    ID_COUNT, ID_HINT, ID_CLEAR, ID_TRANSLATE, ID_LBL_OUT, ID_META, ID_COPY,
    ID_OUTPUT, ID_LBL_HIST, ID_CLEARHIST, ID_HINT_HIST, ID_HISTORY,
    ID_DOT, ID_STATUS, ID_TIER_LBL, ID_TIER, ID_HISTSCROLL,
    ID_SETTINGS,
    ID_SET_MODE = 200, ID_SET_URL, ID_SET_KEY, ID_SET_TEST, ID_SET_SAVE, ID_SET_CANCEL,
    ID_SET_HINT, ID_SET_NOTE, ID_SET_SERVER
};

#define IDI_APP 101

#define WM_SET_TEST_DONE (WM_APP + 20)

enum { TIMER_DETECT = 1, TIMER_STATUS = 2 };

#define WM_APP_STATUS (WM_APP + 1)
#define WM_APP_ENGINE_OK (WM_APP + 2)
#define WM_APP_ENGINE_FAIL (WM_APP + 3)
#define WM_APP_RESULT (WM_APP + 4)
#define WM_APP_ERROR (WM_APP + 5)
#define WM_APP_BOOT (WM_APP + 6)

enum BtnStyle { BTN_SECONDARY = 0, BTN_PRIMARY = 1, BTN_LINK = 2 };

// ---------------- 全局 ----------------
struct HistoryItem {
    std::wstring dir;      // en2zh / zh2en
    bool word = false;
    std::wstring source;
    std::wstring output;
    std::wstring senses;   // 0x1F 分隔
    std::wstring engine;
};

struct Result {
    std::wstring source;
    std::wstring dir;
    bool word = false;
    std::wstring output;
    std::vector<std::wstring> senses;
    std::wstring engine;
    double seconds = 0;
};

struct BtnData {
    std::wstring text;
    int style = BTN_SECONDARY;
    bool hover = false;
    bool pressed = false;
};

struct RemoteProfile {
    std::wstring name;
    std::wstring url;
    std::wstring apiKey;
};

struct AppState {
    HWND hwnd = nullptr;
    HWND cardInput = nullptr, cardResult = nullptr, cardSide = nullptr;
    HWND input = nullptr, output = nullptr, history = nullptr, histScroll = nullptr;
    HWND modeBox = nullptr, tierBox = nullptr, ontopCheck = nullptr;
    HWND title = nullptr, subtitle = nullptr;
    HWND lblIn = nullptr, badge = nullptr, count = nullptr, hint = nullptr;
    HWND clearBtn = nullptr, translateBtn = nullptr, copyBtn = nullptr;
    HWND lblOut = nullptr, meta = nullptr;
    HWND lblHist = nullptr, clearHistBtn = nullptr, hintHist = nullptr;
    HWND dot = nullptr, status = nullptr, tierLbl = nullptr, settingsBtn = nullptr;
    HFONT fTitle = nullptr, fSub = nullptr, fLabel = nullptr, fBadge = nullptr;
    HFONT fInput = nullptr, fOutput = nullptr, fBtn = nullptr, fBtnBold = nullptr;
    HFONT fStatus = nullptr, fList = nullptr, fCombo = nullptr;
    HBRUSH brBg = nullptr, brWhite = nullptr, brBorder = nullptr;
    int dpi = 96;
    bool busy = false, engineOk = false, closing = false, pin = true, booting = false;
    int splitPct = 50, inputCardH = 0;
    bool splitDrag = false;
    int splitStartY = 0, splitStartH = 0;
    int histTop = 0, histPage = 1, histCount = 0;
    bool histDrag = false;
    int histDragY = 0, histDragTop = 0;
    std::wstring engineLabel;
    std::wstring tier = L"fast";
    bool remote = false;
    std::wstring serverUrl = L"http://192.168.50.181:8080";
    std::wstring apiKey;
    std::wstring profile = L"NAS";
    std::vector<RemoteProfile> profiles;
    int mode = 0;  // 0 自动 / 1 英→中 / 2 中→英
    std::wstring rootDir;
    Result last;
    bool hasOutput = false;
    std::vector<HistoryItem> hist;
    COLORREF badgeColor = C_FAINT, countColor = C_FAINT, dotColor = C_WARN;
} g;

struct Engine;  // 前置声明
static Engine* g_engine = nullptr;

// ---------------- 小工具 ----------------
static bool IsSpaceW(wchar_t c) {
    return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n' || c == 0x3000 || c == 0x00A0;
}

static std::wstring Trim(const std::wstring& s) {
    size_t b = 0, e = s.size();
    while (b < e && IsSpaceW(s[b])) b++;
    while (e > b && IsSpaceW(s[e - 1])) e--;
    return s.substr(b, e - b);
}

static bool StartsWithI(const std::wstring& s, const std::wstring& p) {
    if (s.size() < p.size()) return false;
    for (size_t i = 0; i < p.size(); i++)
        if (towlower(s[i]) != towlower(p[i])) return false;
    return true;
}

static std::wstring LowerAscii(const std::wstring& s) {
    std::wstring r = s;
    for (auto& c : r) c = (wchar_t)towlower(c);
    return r;
}

static std::string ToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s((size_t)n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

static std::wstring FromUtf8(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

static int CountCjk(const std::wstring& s) {
    int n = 0;
    for (wchar_t c : s) {
        unsigned cp = (unsigned)c;
        if ((cp >= 0x4E00 && cp <= 0x9FFF) || (cp >= 0x3400 && cp <= 0x4DBF) ||
            (cp >= 0xF900 && cp <= 0xFAFF)) n++;
    }
    return n;
}

static int CountLatin(const std::wstring& s) {
    int n = 0;
    for (wchar_t c : s) {
        if ((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z')) n++;
    }
    return n;
}

static std::wstring ToSimplified(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size());
    int lo = 0, hi = (int)(sizeof(kT2S) / sizeof(kT2S[0])) - 1;
    for (wchar_t c : s) {
        int l = 0, r = hi, found = -1;
        while (l <= r) {
            int m = (l + r) / 2;
            if (kT2S[m].t == c) { found = m; break; }
            if (kT2S[m].t < c) l = m + 1; else r = m - 1;
        }
        out.push_back(found >= 0 ? kT2S[found].s : c);
    }
    return out;
}

static std::wstring Flatten(const std::wstring& s) {
    std::wstring out;
    std::wstring line;
    std::wistringstream iss(s);
    while (std::getline(iss, line)) {
        line = Trim(line);
        if (line.empty()) continue;
        if (!out.empty()) out += L" ";
        out += line;
    }
    return out;
}

static bool HasSentencePunct(const std::wstring& s) {
    for (wchar_t c : s) {
        if (c == L'。' || c == L'.' || c == L'!' || c == L'?' || c == L'！' || c == L'？' ||
            c == L',' || c == L'，' || c == L';' || c == L'；' || c == L':' || c == L'：' ||
            c == L'\n' || c == L'\r' || c == L'…' || c == L'、')
            return true;
    }
    return false;
}

static int CountWords(const std::wstring& s) {
    int n = 0;
    bool in = false;
    for (wchar_t c : s) {
        if (IsSpaceW(c)) { in = false; }
        else if (!in) { in = true; n++; }
    }
    return n;
}

static std::wstring Truncate(const std::wstring& s, int maxLen) {
    std::wstring t = s;
    for (auto& c : t) if (c == L'\r' || c == L'\n' || c == L'\t') c = L' ';
    if ((int)t.size() <= maxLen) return t;
    return t.substr(0, std::max(0, maxLen - 1)) + L"…";
}

// ---------------- 繁简 / 清理 ----------------
static std::wstring StripLabelPrefix(const std::wstring& in) {
    std::wstring t = Trim(in);
    static const std::wregex reLabel(
        LR"(^(译文|翻译|中文译文|英文译文|Translation|English|Chinese)\s*[:：]\s*)",
        std::regex::icase);
    t = std::regex_replace(t, reLabel, L"");
    static const std::wregex reQuoteEcho(
        LR"(^[「『"'“][^」』"'”\n]{1,40}[」』"'”]\s*(?:的)?(?:常见|最常用|中文|英文|中文意思|释义|意思|翻译)?\s*[:：]?\s*)");
    t = std::regex_replace(t, reQuoteEcho, L"");
    static const std::wregex reCnEcho(
        LR"(^(?:最常用的|常见)(?:三个|3 个)?(?:中文|英文)?(?:意思|释义|表达)?\s*[:：]?\s*)");
    t = std::regex_replace(t, reCnEcho, L"");
    static const std::wregex reEnEcho(
        LR"(^(?:The\s+)?(?:two|three|3)\s+most\s+common\s+(?:English\s+)?(?:equivalents|translations|words|expressions)[^:：]{0,40}[:：]\s*)",
        std::regex::icase);
    t = std::regex_replace(t, reEnEcho, L"");
    static const std::wregex reNum(LR"(^\d+\s*[.、)]\s*)");
    t = std::regex_replace(t, reNum, L"");
    static const std::wregex reBullet(LR"(^[•·\-*]+\s*)");
    t = std::regex_replace(t, reBullet, L"");
    t = Trim(t);
    while (!t.empty() && (t.front() == L'"' || t.front() == L'\'' || t.front() == L'“' ||
                          t.front() == L'”' || t.front() == L'‘' || t.front() == L'’'))
        t.erase(t.begin());
    while (!t.empty() && (t.back() == L'"' || t.back() == L'\'' || t.back() == L'“' ||
                          t.back() == L'”' || t.back() == L'‘' || t.back() == L'’'))
        t.pop_back();
    return Trim(t);
}

static std::vector<std::wstring> SplitSenses(const std::wstring& raw, bool targetZh,
                                             const std::wstring& source) {
    std::wstring t = targetZh ? ToSimplified(raw) : raw;
    t = Flatten(t);
    t = StripLabelPrefix(t);
    static const std::wregex reInlineNum(LR"(\s+\d{1,2}\s*[.、)）]\s+)");
    t = std::regex_replace(t, reInlineNum, L"；");
    if (!t.empty() && t.front() == L'*') t.erase(t.begin());

    // 只有逗号罗列时，退化为逗号切分
    std::vector<std::wstring> parts;
    auto pushSplit = [&](const std::wstring& s) {
        std::wstring cur;
        for (wchar_t c : s) {
            if (c == L'；' || c == L';' || c == L'、' || c == L'|') {
                if (!Trim(cur).empty()) parts.push_back(Trim(cur));
                cur.clear();
            } else cur.push_back(c);
        }
        if (!Trim(cur).empty()) parts.push_back(Trim(cur));
    };
    pushSplit(t);
    if (parts.size() == 1 && t.find(L", ") != std::wstring::npos) {
        parts.clear();
        std::wstring cur;
        for (wchar_t c : t) {
            if (c == L',') {
                if (!Trim(cur).empty()) parts.push_back(Trim(cur));
                cur.clear();
            } else cur.push_back(c);
        }
        if (!Trim(cur).empty()) parts.push_back(Trim(cur));
        // 去掉开头的 and
        for (auto& p : parts) {
            std::wstring x = Trim(p);
            if (StartsWithI(x, L"and ")) x = Trim(x.substr(4));
            p = x;
        }
    }

    std::vector<std::wstring> out;
    std::vector<std::wstring> seen;
    static const std::wregex reHeadNum(LR"(^\d+\s*[.、)]\s*)");
    static const std::wregex rePos(LR"(^(?:词性|词类|part of speech)\s*[:：]\s*)", std::regex::icase);
    for (auto p : parts) {
        p = Trim(p);
        p = std::regex_replace(p, reHeadNum, L"");
        p = std::regex_replace(p, rePos, L"");
        p = Trim(p);
        while (!p.empty() && (p.back() == L'。' || p.back() == L'.' || p.back() == L'，' ||
                              p.back() == L',' || p.back() == L' '))
            p.pop_back();
        p = Trim(p);
        if (p.empty() || (int)p.size() > 24) continue;
        if (targetZh) {
            int cjk = CountCjk(p), lat = CountLatin(p);
            if (cjk == 0 || lat > cjk * 2) continue;
        } else {
            if (CountCjk(p) > 0 || CountLatin(p) == 0) continue;
        }
        std::wstring key = LowerAscii(p);
        if (std::find(seen.begin(), seen.end(), key) != seen.end()) continue;
        seen.push_back(key);
        out.push_back(p);
        if (out.size() >= 4) break;
    }
    return out;
}

static std::wstring CleanSentence(const std::wstring& raw, bool targetZh) {
    std::wstring t = Trim(raw);
    t = StripLabelPrefix(t);
    while (!t.empty() && (t.front() == L'"' || t.front() == L'\'' || t.front() == L'“' ||
                          t.front() == L'”'))
        t.erase(t.begin());
    while (!t.empty() && (t.back() == L'"' || t.back() == L'\'' || t.back() == L'“' ||
                          t.back() == L'”'))
        t.pop_back();
    std::wstring out;
    std::wstring line;
    std::wistringstream iss(t);
    while (std::getline(iss, line)) {
        line = Trim(line);
        if (line.empty()) continue;
        if (targetZh) out += line;
        else {
            if (!out.empty()) out += L" ";
            out += line;
        }
    }
    if (targetZh) {
        out = ToSimplified(out);
        // 中文里的多余空格
        std::wstring clean;
        for (wchar_t c : out) {
            if (IsSpaceW(c)) {
                if (!clean.empty() && !IsSpaceW(clean.back())) clean.push_back(L' ');
            } else clean.push_back(c);
        }
        out = Trim(clean);
    } else {
        std::wstring clean;
        for (wchar_t c : out) {
            if (IsSpaceW(c)) {
                if (!clean.empty() && clean.back() != L' ') clean.push_back(L' ');
            } else clean.push_back(c);
        }
        out = Trim(clean);
    }
    return out;
}

static std::wstring NormalizeForCompare(const std::wstring& s) {
    std::wstring r;
    for (wchar_t c : s) {
        if (IsSpaceW(c)) continue;
        if (c == L'。' || c == L'.' || c == L'，' || c == L',' || c == L'！' || c == L'!' ||
            c == L'？' || c == L'?' || c == L'；' || c == L';' || c == L'：' || c == L':' ||
            c == L'"' || c == L'\'' || c == L'“' || c == L'”')
            continue;
        r.push_back((wchar_t)towlower(c));
    }
    return r;
}

// ---------------- HTTP / JSON ----------------
static int g_httpStatus = 0;
static std::string g_httpBody;
static std::wstring g_httpErr;
static bool g_debug = false;

static void Dbg(const std::wstring& s) {
    if (!g_debug) return;
    fs::create_directories(fs::path(g.rootDir) / L"data");
    std::ofstream f(fs::path(g.rootDir) / L"data" / L"native_debug.log",
                    std::ios::app | std::ios::binary);
    if (f) f << ToUtf8(s) << "\r\n";
}

struct HttpTarget {
    std::wstring host = L"127.0.0.1";
    int port = 0;
    bool secure = false;
    std::wstring basePath;
    std::wstring apiKey;
};

// 解析 http://host:port/prefix 或 https://host:port/prefix
static bool ParseServerUrl(const std::wstring& raw, HttpTarget& out, std::wstring& err) {
    std::wstring s = Trim(raw);
    if (s.empty()) {
        err = L"请填写服务器地址";
        return false;
    }
    bool secure = false;
    if (s.rfind(L"http://", 0) == 0) s = s.substr(7);
    else if (s.rfind(L"https://", 0) == 0) { secure = true; s = s.substr(8); }
    else if (s.rfind(L"//", 0) == 0) s = s.substr(2);
    size_t slash = s.find(L'/');
    std::wstring base = slash == std::wstring::npos ? L"" : s.substr(slash);
    std::wstring hostport = slash == std::wstring::npos ? s : s.substr(0, slash);
    while (!base.empty() && base.back() == L'/') base.pop_back();
    if (hostport.empty()) {
        err = L"服务器地址缺少主机名";
        return false;
    }
    int port = secure ? 443 : 80;
    std::wstring host = hostport;
    if (!hostport.empty() && hostport[0] == L'[') {  // IPv6
        size_t rb = hostport.find(L']');
        if (rb == std::wstring::npos) {
            err = L"IPv6 地址缺少右方括号";
            return false;
        }
        host = hostport.substr(1, rb - 1);
        if (rb + 1 < hostport.size() && hostport[rb + 1] == L':') {
            std::wstring ps = hostport.substr(rb + 2);
            if (!ps.empty()) {
                int p = _wtoi(ps.c_str());
                if (p <= 0 || p > 65535) { err = L"端口号无效"; return false; }
                port = p;
            }
        }
    } else {
        size_t colon = hostport.rfind(L':');
        if (colon != std::wstring::npos) {
            std::wstring ps = hostport.substr(colon + 1);
            if (!ps.empty()) {
                int p = _wtoi(ps.c_str());
                if (p <= 0 || p > 65535) { err = L"端口号无效"; return false; }
                port = p;
            }
            host = hostport.substr(0, colon);
        }
    }
    if (host.empty()) {
        err = L"服务器地址缺少主机名";
        return false;
    }
    out.host = host;
    out.port = port;
    out.secure = secure;
    out.basePath = base;
    return true;
}

static HINTERNET g_httpSession = nullptr;
static std::mutex g_httpMx;

static bool HttpRequest(const HttpTarget& target, const std::wstring& method, const std::wstring& path,
                        const std::string& body, std::string& out, DWORD timeoutMs = 180000) {
    bool ok = false;
    g_httpStatus = 0;
    g_httpBody.clear();
    g_httpErr.clear();
    std::lock_guard<std::mutex> lk(g_httpMx);
    if (!g_httpSession) {
        g_httpSession = WinHttpOpen(L"DictTool/1.0", WINHTTP_ACCESS_TYPE_NO_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!g_httpSession) {
            g_httpErr = L"WinHTTP 初始化失败";
            return false;
        }
        WinHttpSetTimeouts(g_httpSession, 3000, 3000, 6000, 180000);
    }
    WinHttpSetTimeouts(g_httpSession, 3000, 3000, 6000, (int)timeoutMs);
    HINTERNET connect = WinHttpConnect(g_httpSession, target.host.c_str(), (INTERNET_PORT)target.port, 0);
    if (!connect) {
        g_httpErr = L"无法连接 " + target.host + L":" + std::to_wstring(target.port) +
                    L"（" + std::to_wstring(GetLastError()) + L"）";
        return false;
    }
    std::wstring fullPath = target.basePath + path;
    HINTERNET req = WinHttpOpenRequest(connect, method.c_str(), fullPath.c_str(), nullptr,
                                       WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                       target.secure ? WINHTTP_FLAG_SECURE : 0);
    if (req) {
        std::string headers;
        if (!body.empty()) headers += "Content-Type: application/json\r\n";
        if (!target.apiKey.empty())
            headers += "Authorization: Bearer " + ToUtf8(target.apiKey) + "\r\n";
        std::wstring wh = FromUtf8(headers);
        BOOL sent = WinHttpSendRequest(req,
                                       headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : wh.c_str(),
                                       headers.empty() ? 0 : (DWORD)headers.size(),
                                       body.empty() ? nullptr : (LPVOID)body.data(),
                                       (DWORD)body.size(), (DWORD)body.size(), 0);
        if (sent && WinHttpReceiveResponse(req, nullptr)) {
            DWORD code = 0, len = sizeof(code);
            WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &code, &len, WINHTTP_NO_HEADER_INDEX);
            std::string data;
            DWORD avail = 0;
            do {
                avail = 0;
                if (!WinHttpQueryDataAvailable(req, &avail)) break;
                if (!avail) break;
                std::vector<char> buf(avail);
                DWORD read = 0;
                if (!WinHttpReadData(req, buf.data(), avail, &read)) break;
                data.append(buf.data(), read);
            } while (avail > 0);
            out.swap(data);
            g_httpStatus = (int)code;
            g_httpBody = out.substr(0, 4000);
            ok = (code == 200);
        } else {
            g_httpErr = L"WinHTTP 请求失败 " + std::to_wstring(GetLastError());
        }
        WinHttpCloseHandle(req);
    } else {
        g_httpErr = L"无法创建 HTTP 请求";
    }
    WinHttpCloseHandle(connect);
    return ok;
}

static void Utf8Append(std::string& s, unsigned cp) {
    if (cp <= 0x7F) s.push_back((char)cp);
    else if (cp <= 0x7FF) {
        s.push_back((char)(0xC0 | (cp >> 6)));
        s.push_back((char)(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        s.push_back((char)(0xE0 | (cp >> 12)));
        s.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
        s.push_back((char)(0x80 | (cp & 0x3F)));
    } else {
        s.push_back((char)(0xF0 | (cp >> 18)));
        s.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
        s.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
        s.push_back((char)(0x80 | (cp & 0x3F)));
    }
}

static int HexVal(wchar_t c) {
    if (c >= L'0' && c <= L'9') return c - L'0';
    if (c >= L'a' && c <= L'f') return c - L'a' + 10;
    if (c >= L'A' && c <= L'F') return c - L'A' + 10;
    return -1;
}

static bool ExtractContent(const std::string& json, std::wstring& out) {
    size_t msg = json.find("\"message\"");
    if (msg == std::string::npos) msg = 0;
    size_t key = json.find("\"content\"", msg);
    if (key == std::string::npos) return false;
    size_t i = key + 9;  // 跳过 "content"
    while (i < json.size() && (json[i] == ' ' || json[i] == '\t' || json[i] == '\r' || json[i] == '\n')) i++;
    if (i >= json.size() || json[i] != ':') return false;
    i++;
    while (i < json.size() && (json[i] == ' ' || json[i] == '\t' || json[i] == '\r' || json[i] == '\n')) i++;
    if (i >= json.size() || json[i] != '"') return false;
    i++;
    std::string res;
    while (i < json.size()) {
        char c = json[i++];
        if (c == '"') break;
        if (c != '\\') {
            res.push_back(c);
            continue;
        }
        if (i >= json.size()) break;
        char e = json[i++];
        switch (e) {
            case 'n': res.push_back('\n'); break;
            case 'r': res.push_back('\r'); break;
            case 't': res.push_back('\t'); break;
            case 'b': res.push_back('\b'); break;
            case 'f': res.push_back('\f'); break;
            case '"': res.push_back('"'); break;
            case '\\': res.push_back('\\'); break;
            case '/': res.push_back('/'); break;
            case 'u': {
                if (i + 4 > json.size()) return false;
                unsigned cp = 0;
                for (int k = 0; k < 4; k++) {
                    int h = HexVal((wchar_t)(unsigned char)json[i + k]);
                    if (h < 0) return false;
                    cp = (cp << 4) | (unsigned)h;
                }
                i += 4;
                if (cp >= 0xD800 && cp <= 0xDBFF && i + 6 <= json.size() &&
                    json[i] == '\\' && json[i + 1] == 'u') {
                    unsigned lo = 0;
                    for (int k = 0; k < 4; k++) {
                        int h = HexVal((wchar_t)(unsigned char)json[i + 2 + k]);
                        if (h < 0) { lo = 0; break; }
                        lo = (lo << 4) | (unsigned)h;
                    }
                    if (lo >= 0xDC00 && lo <= 0xDFFF) {
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        i += 6;
                    }
                }
                Utf8Append(res, cp);
                break;
            }
            default: res.push_back(e); break;
        }
    }
    out = FromUtf8(res);
    return true;
}

static std::string EscapeJson(const std::wstring& w) {
    std::string u = ToUtf8(w), out;
    out.reserve(u.size() + 32);
    for (char c : u) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if ((unsigned char)c < 0x20) {
                    char buf[8];
                    sprintf_s(buf, "\\u%04x", (unsigned char)c);
                    out += buf;
                } else out.push_back(c);
        }
    }
    return out;
}

static std::string BuildPayload(const std::wstring& system, const std::wstring& user,
                                double temperature, int maxTokens) {
    std::ostringstream os;
    os << "{\"messages\":[{\"role\":\"system\",\"content\":\"" << EscapeJson(system)
       << "\"},{\"role\":\"user\",\"content\":\"" << EscapeJson(user) << "\"}],"
       << "\"temperature\":" << temperature << ",\"top_p\":0.7,\"top_k\":20,"
       << "\"repetition_penalty\":1.05,\"max_tokens\":" << maxTokens << ",\"stream\":false}";
    return os.str();
}

// ---------------- 引擎 ----------------
struct Engine {
    std::mutex m;
    HANDLE proc = nullptr;
    DWORD pid = 0;
    int port = 0;
    bool external = false;
    bool alive = false;
    bool remote = false;
    HttpTarget target;
    std::wstring tier;

    HttpTarget Target() { std::lock_guard<std::mutex> lk(m); return target; }
    bool IsRemote() { std::lock_guard<std::mutex> lk(m); return remote; }
    bool UsingExternal() { std::lock_guard<std::mutex> lk(m); return external; }

    static bool PidAlive(DWORD pid) {
        if (!pid) return false;
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid);
        if (!h) return false;
        DWORD code = 0;
        bool ok = GetExitCodeProcess(h, &code) && code == STILL_ACTIVE;
        CloseHandle(h);
        return ok;
    }

    static bool Health(const HttpTarget& t) {
        std::string body;
        if (!HttpRequest(t, L"GET", L"/health", "", body, 3000)) return false;
        if (body.find("\"ok\"") == std::string::npos) return false;
        // /health 不校验 Key，再用受保护的 /props 验证鉴权是否通过
        std::string props;
        return HttpRequest(t, L"GET", L"/props", "", props, 3000);
    }

    static int FreePort() {
        WSADATA wsa{};
        WSAStartup(MAKEWORD(2, 2), &wsa);
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        int port = 0;
        if (s != INVALID_SOCKET) {
            sockaddr_in a{};
            a.sin_family = AF_INET;
            a.sin_addr.s_addr = inet_addr("127.0.0.1");
            a.sin_port = 0;
            if (bind(s, (sockaddr*)&a, sizeof(a)) == 0) {
                sockaddr_in got{};
                int len = sizeof(got);
                if (getsockname(s, (sockaddr*)&got, &len) == 0) port = ntohs(got.sin_port);
            }
            closesocket(s);
        }
        return port;
    }

    static bool ReadState(DWORD& pid, int& port, std::wstring& tier) {
        std::ifstream f(fs::path(g.rootDir) / L"data" / L"mt_server.json", std::ios::binary);
        if (!f) return false;
        std::string js((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        auto findInt = [&](const char* key) -> long {
            size_t p = js.find(key);
            if (p == std::string::npos) return -1;
            p = js.find(':', p);
            if (p == std::string::npos) return -1;
            return strtol(js.c_str() + p + 1, nullptr, 10);
        };
        long p = findInt("\"pid\"");
        long po = findInt("\"port\"");
        if (p <= 0 || po <= 0 || po > 65535) return false;
        pid = (DWORD)p;
        port = (int)po;
        size_t t = js.find("\"tier\"");
        if (t != std::string::npos) {
            size_t q1 = js.find('"', js.find(':', t) + 1);
            size_t q2 = q1 == std::string::npos ? std::string::npos : js.find('"', q1 + 1);
            if (q1 != std::string::npos && q2 != std::string::npos)
                tier = FromUtf8(js.substr(q1 + 1, q2 - q1 - 1));
        }
        return true;
    }

    static void WriteState(DWORD pid, int port, const std::wstring& tier) {
        fs::create_directories(fs::path(g.rootDir) / L"data");
        std::ofstream f(fs::path(g.rootDir) / L"data" / L"mt_server.json", std::ios::binary | std::ios::trunc);
        if (!f) return;
        f << "{\"pid\":" << pid << ",\"port\":" << port << ",\"tier\":\"" << ToUtf8(tier) << "\"}";
    }

    static void DeleteState() {
        std::error_code ec;
        fs::remove(fs::path(g.rootDir) / L"data" / L"mt_server.json", ec);
    }

    static bool KillPid(DWORD pid) {
        if (!pid) return false;
        HANDLE h = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pid);
        if (!h) return false;
        TerminateProcess(h, 1);
        WaitForSingleObject(h, 3000);
        CloseHandle(h);
        return true;
    }

    void StopLocked(bool includeExternal) {
        if (remote) {
            remote = false;
            alive = false;
            target = HttpTarget{};
            tier.clear();
            return;
        }
        if (proc) {
            if (proc) {
                TerminateProcess(proc, 1);
                WaitForSingleObject(proc, 3000);
                CloseHandle(proc);
                proc = nullptr;
            }
            DeleteState();
        } else if (includeExternal && external && pid) {
            KillPid(pid);
            DeleteState();
        }
        pid = 0;
        port = 0;
        external = false;
        alive = false;
    }

    void StopOwned() {
        std::lock_guard<std::mutex> lk(m);
        if (remote) {
            StopLocked(true);
            return;
        }
        if (external) {
            // 别人启动的引擎不动
            proc = nullptr;
            pid = 0;
            port = 0;
            alive = false;
            external = false;
            return;
        }
        StopLocked(false);
    }

    void StopAll() {
        std::lock_guard<std::mutex> lk(m);
        StopLocked(true);
    }

    static bool ServerExists() {
        fs::path p = fs::path(g.rootDir) / L"bin" / L"llamacpp" / L"llama-server.exe";
        return fs::is_regular_file(p);
    }

    std::wstring ModelPath(const std::wstring& tier) {
        fs::path dir = fs::path(g.rootDir) / L"models" / (tier == L"quality" ? L"hy-mt2-7b" : L"hy-mt2");
        return (dir / (tier == L"quality" ? L"Hunyuan-MT-7B.Q4_K_M.gguf" : L"Hy-MT2-1.8B-Q4_K_M.gguf")).wstring();
    }

    std::wstring Label(const std::wstring& tier) {
        if (g.remote) {
            return g.profile.empty() ? L"远程引擎" : L"远程 · " + g.profile;
        }
        return tier == L"quality" ? L"Hunyuan-MT-7B" : L"Hy-MT2-1.8B";
    }

    std::wstring Availability(const std::wstring& tier) {
        if (!ServerExists()) {
            return L"缺少 llama.cpp 程序（bin\\llamacpp\\llama-server.exe），请先运行「安装依赖.bat」";
        }
        std::wstring model = ModelPath(tier);
        std::error_code ec;
        uintmax_t size = fs::is_regular_file(model, ec) ? fs::file_size(model, ec) : 0;
        uintmax_t need = tier == L"quality" ? 4624950272ULL : 1133080448ULL;
        std::wstring label = Label(tier);
        if (size == 0) {
            return L"缺少 " + label + L" 模型文件（" +
                   (tier == L"quality" ? L"Hunyuan-MT-7B.Q4_K_M.gguf（约 4.3GB）"
                                       : L"Hy-MT2-1.8B-Q4_K_M.gguf（约 1.1GB）") +
                   L"），请运行程序目录下的「下载7B模型.bat」或「安装依赖.bat」";
        }
        if (size < (uintmax_t)(need * 0.999)) {
            wchar_t buf[128];
            swprintf_s(buf, L"模型只下载了 %.2fGB（共约 %.1fGB），不完整无法加载，请续传",
                       size / 1073741824.0, need / 1073741824.0);
            return L"缺少 " + label + L" 模型文件：" + buf;
        }
        return L"";
    }

    bool WaitHealth(const HttpTarget& t, HANDLE hProc, int timeoutMs) {
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        while (std::chrono::steady_clock::now() < deadline) {
            if (hProc) {
                DWORD code = 0;
                if (GetExitCodeProcess(hProc, &code) && code != STILL_ACTIVE) return false;
            }
            if (Health(t)) return true;
            Sleep(600);
        }
        return false;
    }

    bool Start(const std::wstring& tier, const std::function<void(const std::wstring&)>& log,
               std::wstring& err) {
        std::lock_guard<std::mutex> lk(m);

        if (g.remote) {
            HttpTarget t;
            std::wstring perr;
            if (!ParseServerUrl(g.serverUrl, t, perr)) {
                err = perr;
                return false;
            }
            t.apiKey = Trim(g.apiKey);
            if (alive && remote && target.host == t.host && target.port == t.port &&
                target.secure == t.secure && target.basePath == t.basePath &&
                target.apiKey == t.apiKey) {
                return true;
            }
            if (alive) StopLocked(true);
            if (log) log(L"正在连接远程引擎 " + t.host + L":" + std::to_wstring(t.port) + L" …");            if (!WaitHealth(t, nullptr, 15000)) {
                if (g_httpStatus == 401 || g_httpStatus == 403) {
                    err = L"远程引擎拒绝访问（HTTP " + std::to_wstring(g_httpStatus) +
                          L"），请检查 API Key";
                } else if (g_httpStatus) {
                    err = L"远程引擎返回 HTTP " + std::to_wstring(g_httpStatus) +
                          L"，请检查地址和模型状态";
                } else {
                    err = L"无法连接远程引擎 " + t.host + L":" + std::to_wstring(t.port) +
                          L"，请确认远程容器已启动，地址、端口和防火墙可访问";
                }
                return false;
            }
            remote = true;
            target = t;
            alive = true;
            pid = 0;
            port = 0;
            external = false;
            proc = nullptr;
            this->tier = tier;
            if (log) log(L"远程引擎已就绪（" + t.host + L":" + std::to_wstring(t.port) + L"）");
            return true;
        }

        if (alive && remote) StopLocked(true);
        if (alive && this->tier == tier) return true;
        std::wstring note = Availability(tier);
        if (!note.empty()) {
            err = note;
            return false;
        }
        if (alive) StopLocked(true);

        DWORD spid = 0;
        int sport = 0;
        std::wstring stier;
        if (ReadState(spid, sport, stier) && stier == tier && PidAlive(spid) &&
            Health(HttpTarget{L"127.0.0.1", sport, false, L"", L""})) {
            pid = spid;
            port = sport;
            external = true;
            remote = false;
            target = HttpTarget{L"127.0.0.1", sport, false, L"", L""};
            alive = true;
            this->tier = tier;
            if (log) log(L"复用已在运行的离线翻译引擎（" + Label(tier) + L"，端口 " +
                         std::to_wstring(port) + L"）");
            return true;
        }

        int p = FreePort();
        if (!p) {
            err = L"无法分配本地端口";
            return false;
        }
        int threads = (int)std::thread::hardware_concurrency();
        threads = threads > 0 ? std::min(8, std::max(2, threads)) : 4;
        int workers = tier == L"quality" ? 3 : 4;
        std::wstring cmd = L"\"" + (fs::path(g.rootDir) / L"bin" / L"llamacpp" / L"llama-server.exe").wstring() +
                           L"\" -m \"" + ModelPath(tier) + L"\" --host 127.0.0.1 --port " + std::to_wstring(p) +
                           L" -t " + std::to_wstring(threads) + L" -c 8192 -np " + std::to_wstring(workers) +
                           L" --no-warmup --no-webui";
        if (log) log(L"正在启动离线翻译引擎（" + Label(tier) + L"，" + std::to_wstring(threads) + L" 线程）…");

        SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
        HANDLE nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        si.hStdInput = nul;
        si.hStdOutput = nul;
        si.hStdError = nul;
        BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE,
                                 CREATE_NO_WINDOW, nullptr, g.rootDir.c_str(), &si, &pi);
        if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
        if (!ok) {
            err = L"无法启动 llama-server.exe（错误码 " + std::to_wstring(GetLastError()) + L"）";
            return false;
        }
        CloseHandle(pi.hThread);
        proc = pi.hProcess;
        pid = pi.dwProcessId;
        port = p;
        remote = false;
        target = HttpTarget{L"127.0.0.1", p, false, L"", L""};
        external = false;
        if (!WaitHealth(target, proc, 120000)) {
            StopLocked(true);
            err = L"离线翻译引擎启动失败（" + Label(tier) + L"），请查看 data\\logs 或检查模型";
            return false;
        }
        alive = true;
        this->tier = tier;
        WriteState(pid, port, tier);
        if (log) log(L"离线翻译引擎已就绪（" + Label(tier) + L"）");
        return true;
    }
};

// ---------------- 翻译 ----------------
static bool DetectZh(const std::wstring& s) { return CountCjk(s) > 0; }

static bool IsWordText(const std::wstring& s, bool zh) {
    std::wstring t = Trim(s);
    if (t.empty() || t.size() > 40) return false;
    if (HasSentencePunct(t)) return false;
    if (!zh) return CountWords(t) <= 3 && t.size() <= 32;
    std::wstring nows;
    for (wchar_t c : t) if (!IsSpaceW(c)) nows.push_back(c);
    return nows.size() <= 4;
}

static std::wstring SystemZh() {
    return L"你是简明英汉词典与翻译。只用简体中文作答，译文准确、自然，"
           L"只输出译文或释义，不要解释、不要例句、不要重复题干。";
}
static std::wstring SystemDictEn() {
    return L"你是简明汉英词典。只用英文作答，只给对应说法，不要解释、不要例句、不要重复题干。";
}
static std::wstring SystemEn() {
    return L"You are a professional Chinese-English translator. "
           L"Answer in natural idiomatic English only, without explanation or examples.";
}

struct TranslateOutcome {
    std::wstring output;
    std::vector<std::wstring> senses;
};

static std::wstring JoinSenses(const std::vector<std::wstring>& senses, bool zh) {
    std::wstring out;
    for (size_t i = 0; i < senses.size(); i++) {
        if (i) out += zh ? L"；" : L"; ";
        out += senses[i];
    }
    return out;
}

static void Validate(const std::wstring& out, bool targetZh, const std::wstring& source) {
    if (targetZh) {
        if (out.empty() || CountCjk(out) == 0) throw std::wstring(L"模型没有返回中文，请重试");
        if (NormalizeForCompare(out) == NormalizeForCompare(source))
            throw std::wstring(L"模型原样返回了原文，请重试或换个说法");
        int cjk = CountCjk(out), lat = CountLatin(out);
        if (lat > cjk * 1.6) throw std::wstring(L"译文里英文过多，请重试");
    } else {
        if (out.empty() || CountLatin(out) == 0) throw std::wstring(L"模型没有返回英文，请重试");
        if (CountCjk(out) > 0) throw std::wstring(L"英文译文里混入了中文，请重试");
        if (NormalizeForCompare(out) == NormalizeForCompare(source))
            throw std::wstring(L"模型原样返回了原文，请重试或换个说法");
    }
}

static bool PostOnce(const HttpTarget& target, const std::wstring& system, const std::wstring& user,
                     double temp, int maxTokens, std::wstring& content) {
    std::string body = BuildPayload(system, user, temp, maxTokens);
    std::string resp;
    bool reqOk = HttpRequest(target, L"POST", L"/v1/chat/completions", body, resp);
    bool parsed = reqOk && ExtractContent(resp, content);
    Dbg(L"POST " + target.host + L":" + std::to_wstring(target.port) + L" ok=" +
        std::to_wstring(reqOk) + L" parsed=" + std::to_wstring(parsed) +
        L" status=" + std::to_wstring(g_httpStatus) + L" content=" + content +
        L" body=" + FromUtf8(g_httpBody.substr(0, 120)));
    return parsed;
}

static std::wstring AskWord(const std::wstring& source, bool sourceZh, int attempt) {
    std::wstring system, prompt;
    if (!sourceZh) {  // 英文单词 → 中文释义
        system = SystemZh();
        prompt = L"「" + source + L"」最常用的三个中文意思，用分号隔开：";
        if (attempt) {
            size_t p = prompt.find(L"三个");
            if (p != std::wstring::npos) prompt.replace(p, 2, L"两三个");
        }
    } else {  // 中文词 → 英文说法
        system = SystemDictEn();
        prompt = attempt == 0 ? L"「" + source + L"」的英文说法（最多三个，用分号隔开）："
                             : L"用英文怎么说「" + source + L"」？给两三个常见说法，用分号隔开：";
    }
    std::wstring raw;
    HttpTarget target = g_engine->Target();
    if (!PostOnce(target, system, prompt, 0.2, 120, raw)) {
        if (g_httpStatus == 401 || g_httpStatus == 403)
            throw std::wstring(L"远程引擎拒绝访问（HTTP " + std::to_wstring(g_httpStatus) +
                               L"），请检查 API Key");
        if (g_httpStatus)
            throw std::wstring(L"翻译引擎返回 HTTP " + std::to_wstring(g_httpStatus));
        throw std::wstring(L"翻译引擎没有响应");
    }
    return raw;
}

static std::wstring AskSentence(const std::wstring& source, bool sourceZh, int attempt) {
    int tokens = std::max(160, std::min(768, (int)(source.size() * 2.5) + 96));
    std::wstring system, user;
    if (!sourceZh) {  // 英文 → 中文
        system = SystemZh();
        user = attempt == 0 ? L"把下面的英文翻译成简体中文：\n\n" + source
                            : L"请把下面的英文翻译成简体中文，只输出中文译文，不要保留英文：\n\n" + source;
    } else {  // 中文 → 英文
        system = SystemEn();
        user = attempt == 0 ? L"Translate the following Chinese text into English:\n\n" + source
                            : L"Translate the following Chinese text into English. "
                              L"Output English only, keep product names and numbers unchanged:\n\n" + source;
    }
    std::wstring raw;
    HttpTarget target = g_engine->Target();
    if (!PostOnce(target, system, user, attempt == 0 ? 0.3 : 0.15, tokens, raw)) {
        if (g_httpStatus == 401 || g_httpStatus == 403)
            throw std::wstring(L"远程引擎拒绝访问（HTTP " + std::to_wstring(g_httpStatus) +
                               L"），请检查 API Key");
        if (g_httpStatus)
            throw std::wstring(L"翻译引擎返回 HTTP " + std::to_wstring(g_httpStatus));
        throw std::wstring(L"翻译引擎没有响应");
    }
    return raw;
}

static Result TranslateText(const std::wstring& input, int mode,
                            const std::function<void(const std::wstring&)>& log) {
    std::wstring source = Trim(input);
    if (source.empty()) throw std::wstring(L"请先输入要翻译的内容");
    if (source.size() > 1000) throw std::wstring(L"内容太长（" + std::to_wstring(source.size()) +
                                                 L" 字），请控制在 1000 字以内");
    if (CountCjk(source) == 0 && CountLatin(source) == 0)
        throw std::wstring(L"输入里没有可翻译的英文或中文");

    bool zh = (mode == 2) ? true : (mode == 1 ? false : DetectZh(source));
    bool word = IsWordText(source, zh);

    if (!g_engine) throw std::wstring(L"翻译引擎未初始化");
    std::wstring engineErr;
    if (!g_engine->Start(g.tier, log, engineErr)) throw engineErr;

    auto t0 = std::chrono::steady_clock::now();
    Result r;
    r.source = source;
    r.dir = zh ? L"zh2en" : L"en2zh";
    r.word = word;
    r.engine = g_engine->Label(g.tier);

    std::wstring lastErr;
    Dbg(L"translate source=" + source + L" sourceZh=" + std::to_wstring(zh) +
        L" word=" + std::to_wstring(word) + L" tier=" + g.tier);
    for (int attempt = 0; attempt < 2; attempt++) {
        try {
            if (word) {
                std::wstring raw = AskWord(source, zh, attempt);
                Dbg(L"word raw=" + raw);
                auto senses = SplitSenses(raw, !zh, source);
                if (senses.empty()) throw std::wstring(L"没有取到释义");
                r.senses = senses;
                r.output = JoinSenses(senses, !zh);
            } else {
                std::wstring raw = AskSentence(source, zh, attempt);
                Dbg(L"sentence raw=" + raw);
                std::wstring out = CleanSentence(raw, !zh);
                Dbg(L"sentence clean=" + out);
                Validate(out, !zh, source);
                r.output = out;
                r.senses.clear();
            }
            auto t1 = std::chrono::steady_clock::now();
            r.seconds = std::chrono::duration<double>(t1 - t0).count();
            Dbg(L"result=" + r.output);
            return r;
        } catch (const std::wstring& e) {
            lastErr = e;
            Dbg(L"attempt " + std::to_wstring(attempt) + L" error=" + e);
            if (e.find(L"缺少") != std::wstring::npos || e.find(L"无法启动") != std::wstring::npos ||
                e.find(L"API Key") != std::wstring::npos || e.find(L"拒绝访问") != std::wstring::npos)
                throw;
        } catch (...) {
            lastErr = L"翻译失败";
            Dbg(L"attempt " + std::to_wstring(attempt) + L" unknown error");
        }
    }
    throw lastErr.empty() ? std::wstring(L"翻译失败") : lastErr;
}

// ---------------- 设置 / 历史 ----------------
static fs::path DataDir() { return fs::path(g.rootDir) / L"data"; }
static fs::path ExeDir() {
    wchar_t exePath[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    return fs::path(exePath).parent_path();
}
static fs::path IniPath() { return ExeDir() / L"dict_native.ini"; }
static fs::path HistoryPath() { return DataDir() / L"dict_history.tsv"; }

// 新版本把配置放在 exe 同目录；首次运行时从旧的 data\dict_native.ini 迁移一次。
static void EnsureIniBesideExe() {
    std::error_code ec;
    fs::path ini = IniPath();
    if (fs::is_regular_file(ini, ec)) return;
    fs::path legacy = DataDir() / L"dict_native.ini";
    if (!fs::is_regular_file(legacy, ec)) return;
    fs::copy_file(legacy, ini, fs::copy_options::overwrite_existing, ec);
}

static int GetIniInt(const wchar_t* key, int def) {
    return (int)GetPrivateProfileIntW(L"ui", key, def, IniPath().c_str());
}

static std::wstring GetIniStr(const wchar_t* key, const std::wstring& def) {
    wchar_t buf[256]{};
    GetPrivateProfileStringW(L"ui", key, def.c_str(), buf, 255, IniPath().c_str());
    return buf;
}

static int GetIniIntSec(const wchar_t* sec, const wchar_t* key, int def) {
    return (int)GetPrivateProfileIntW(sec, key, def, IniPath().c_str());
}

static std::wstring GetIniStrSec(const wchar_t* sec, const wchar_t* key, const std::wstring& def) {
    wchar_t buf[512]{};
    GetPrivateProfileStringW(sec, key, def.c_str(), buf, 511, IniPath().c_str());
    return buf;
}

static void LoadSettings() {
    EnsureIniBesideExe();
    g.tier = GetIniStr(L"tier", L"fast");
    if (g.tier != L"quality") g.tier = L"fast";
    g.mode = std::max(0, std::min(2, GetIniInt(L"mode", 0)));
    g.pin = GetIniInt(L"pin", 1) != 0;
    g.splitPct = std::max(20, std::min(72, GetIniInt(L"splitpct", 50)));
    g.remote = GetIniIntSec(L"engine", L"remote", 0) != 0;
    std::wstring legacyUrl = GetIniStrSec(L"engine", L"url", L"http://192.168.50.181:8080");
    std::wstring legacyKey = GetIniStrSec(L"engine", L"api_key", L"");

    g.profiles.clear();
    wchar_t sections[8192]{};
    DWORD n = GetPrivateProfileSectionNamesW(sections, 8192, IniPath().c_str());
    for (wchar_t* p = sections; n && *p; p += wcslen(p) + 1) {
        std::wstring sec = p;
        if (sec.rfind(L"server:", 0) != 0) continue;
        std::wstring name = Trim(sec.substr(7));
        if (name.empty()) continue;
        RemoteProfile rp;
        rp.name = name;
        rp.url = GetIniStrSec(sec.c_str(), L"url", L"");
        rp.apiKey = GetIniStrSec(sec.c_str(), L"api_key", L"");
        g.profiles.push_back(rp);
    }
    auto findProfile = [](const std::wstring& name) -> int {
        for (size_t i = 0; i < g.profiles.size(); i++)
            if (g.profiles[i].name == name) return (int)i;
        return -1;
    };
    if (findProfile(L"NAS") < 0)
        g.profiles.insert(g.profiles.begin(), RemoteProfile{L"NAS", legacyUrl, legacyKey});
    if (findProfile(L"公网") < 0)
        g.profiles.push_back(RemoteProfile{L"公网", L"http://47.114.124.59:8080", L""});

    std::wstring active = Trim(GetIniStrSec(L"engine", L"active", L""));
    int idx = findProfile(active);
    if (idx < 0) {
        for (size_t i = 0; i < g.profiles.size(); i++)
            if (g.profiles[i].url == legacyUrl) { idx = (int)i; break; }
    }
    if (idx < 0 && !g.profiles.empty()) idx = 0;
    if (idx >= 0) {
        g.profile = g.profiles[idx].name;
        g.serverUrl = g.profiles[idx].url;
        g.apiKey = g.profiles[idx].apiKey;
    } else {
        g.profile = L"NAS";
        g.serverUrl = legacyUrl;
        g.apiKey = legacyKey;
    }
    if (g.serverUrl.empty()) g.serverUrl = L"http://192.168.50.181:8080";
}

static void SaveSettings() {
    std::error_code ec;
    fs::create_directories(IniPath().parent_path(), ec);
    WritePrivateProfileStringW(L"ui", L"tier", g.tier.c_str(), IniPath().c_str());
    WritePrivateProfileStringW(L"ui", L"mode", std::to_wstring(g.mode).c_str(), IniPath().c_str());
    WritePrivateProfileStringW(L"ui", L"pin", g.pin ? L"1" : L"0", IniPath().c_str());
    WritePrivateProfileStringW(L"ui", L"splitpct", std::to_wstring(g.splitPct).c_str(), IniPath().c_str());
    for (const RemoteProfile& rp : g.profiles) {
        std::wstring sec = L"server:" + rp.name;
        WritePrivateProfileStringW(sec.c_str(), L"url", rp.url.c_str(), IniPath().c_str());
        WritePrivateProfileStringW(sec.c_str(), L"api_key", rp.apiKey.c_str(), IniPath().c_str());
    }
    WritePrivateProfileStringW(L"engine", L"remote", g.remote ? L"1" : L"0", IniPath().c_str());
    WritePrivateProfileStringW(L"engine", L"active", g.profile.c_str(), IniPath().c_str());
    WritePrivateProfileStringW(L"engine", L"url", g.serverUrl.c_str(), IniPath().c_str());
    WritePrivateProfileStringW(L"engine", L"api_key", g.apiKey.c_str(), IniPath().c_str());
}

static void LoadHistory() {
    g.hist.clear();
    std::ifstream f(HistoryPath(), std::ios::binary);
    if (!f) return;
    std::string data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    std::wstring all = FromUtf8(data);
    std::wstringstream ss(all);
    std::wstring line;
    while (std::getline(ss, line) && g.hist.size() < 50) {
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        if (Trim(line).empty()) continue;
        std::vector<std::wstring> fld;
        std::wstring cur;
        for (wchar_t c : line) {
            if (c == L'\t') { fld.push_back(cur); cur.clear(); }
            else cur.push_back(c);
        }
        fld.push_back(cur);
        if (fld.size() < 5) continue;
        HistoryItem h;
        h.dir = fld[0];
        h.word = fld[1] == L"1";
        h.source = fld[2];
        h.output = fld[3];
        h.senses = fld[4];
        if (fld.size() > 5) h.engine = fld[5];
        g.hist.push_back(h);
    }
}

static void SaveHistory() {
    fs::create_directories(DataDir());
    std::wstringstream ss;
    for (auto& h : g.hist) {
        std::wstring src = h.source, out = h.output;
        for (auto& c : src) if (c == L'\t' || c == L'\r' || c == L'\n') c = L' ';
        for (auto& c : out) if (c == L'\t' || c == L'\r' || c == L'\n') c = L' ';
        ss << h.dir << L'\t' << (h.word ? L"1" : L"0") << L'\t' << src << L'\t' << out
           << L'\t' << h.senses << L'\t' << h.engine << L'\n';
    }
    std::ofstream f(HistoryPath(), std::ios::binary | std::ios::trunc);
    if (f) f << ToUtf8(ss.str());
}

// ---------------- UI 辅助 ----------------
static int S(int v) { return MulDiv(v, g.dpi, 96); }

static HFONT MakeFont(bool bold, int scalePercent = 100) {
    // 直接采用 Windows 当前的界面默认字体（SPI_GETNONCLIENTMETRICS 的 lfMessageFont），
    // 这样字体、字号与系统其他窗口保持一致，不再自己指定字号。
    LOGFONTW lf{};
    NONCLIENTMETRICSW ncm{};
    ncm.cbSize = sizeof(ncm);
    if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0)) {
        lf = ncm.lfMessageFont;
        HDC sdc = GetDC(nullptr);
        int sysDpi = sdc ? GetDeviceCaps(sdc, LOGPIXELSY) : 96;
        if (sdc) ReleaseDC(nullptr, sdc);
        if (sysDpi > 0 && lf.lfHeight != 0)
            lf.lfHeight = MulDiv(lf.lfHeight, g.dpi, sysDpi);
    } else {
        lf.lfHeight = -MulDiv(9, g.dpi, 72);
        wcscpy_s(lf.lfFaceName, L"Microsoft YaHei UI");
    }
    if (scalePercent != 100) lf.lfHeight = MulDiv(lf.lfHeight, scalePercent, 100);
    lf.lfWeight = bold ? FW_BOLD : FW_NORMAL;
    lf.lfQuality = CLEARTYPE_QUALITY;
    return CreateFontIndirectW(&lf);
}

static void ApplyFont(HWND h, HFONT f) {
    if (h && f) SendMessageW(h, WM_SETFONT, (WPARAM)f, TRUE);
}

static std::wstring GetText(HWND h) {
    int len = GetWindowTextLengthW(h);
    if (len <= 0) return {};
    std::wstring s((size_t)len + 1, L'\0');
    GetWindowTextW(h, s.data(), len + 1);
    s.resize((size_t)len);
    return s;
}

static bool IsOnCard(int id) {
    switch (id) {
        case ID_LBL_IN: case ID_BADGE: case ID_COUNT: case ID_HINT:
        case ID_LBL_OUT: case ID_META:
        case ID_LBL_HIST: case ID_HINT_HIST:
            return true;
        default: return false;
    }
}

// ---------------- Flat 按钮 ----------------
static LRESULT CALLBACK FlatBtnProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    BtnData* d = (BtnData*)GetWindowLongPtrW(h, GWLP_USERDATA);
    switch (m) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(h, &ps);
            RECT rc;
            GetClientRect(h, &rc);
            bool enabled = IsWindowEnabled(h) != FALSE;
            COLORREF fill, border, txt;
            if (d && d->style == BTN_PRIMARY) {
                fill = !enabled ? RGB(147, 169, 230) : (d->pressed ? C_ACCENT_DARK : (d->hover ? C_ACCENT_HOVER : C_ACCENT));
                border = fill;
                txt = RGB(255, 255, 255);
            } else {
                fill = d && d->hover ? C_SOFT : C_CARD;
                border = d && d->hover ? RGB(198, 214, 245) : C_BORDER;
                txt = !enabled ? C_FAINT : (d && d->style == BTN_LINK ? C_ACCENT : C_MUTED);
            }
            HBRUSH br = CreateSolidBrush(fill);
            FillRect(dc, &rc, br);
            DeleteObject(br);
            HBRUSH bbr = CreateSolidBrush(border);
            FrameRect(dc, &rc, bbr);
            DeleteObject(bbr);
            if (d) {
                SetBkMode(dc, TRANSPARENT);
                SetTextColor(dc, txt);
                HFONT old = (HFONT)SelectObject(dc, g.fBtn);
                DrawTextW(dc, d->text.c_str(), -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                SelectObject(dc, old);
            }
            EndPaint(h, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_MOUSEMOVE: {
            if (d && !d->hover) {
                d->hover = true;
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, h, 0};
                TrackMouseEvent(&tme);
                InvalidateRect(h, nullptr, TRUE);
            }
            return 0;
        }
        case WM_MOUSELEAVE: if (d && d->hover) { d->hover = false; InvalidateRect(h, nullptr, TRUE); } return 0;
        case WM_LBUTTONDOWN: if (d) { d->pressed = true; SetCapture(h); InvalidateRect(h, nullptr, TRUE); } return 0;
        case WM_LBUTTONUP: {
            bool was = d && d->pressed;
            if (d) d->pressed = false;
            ReleaseCapture();
            InvalidateRect(h, nullptr, TRUE);
            POINT pt{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            RECT rc;
            GetClientRect(h, &rc);
            if (was && PtInRect(&rc, pt))
                SendMessageW(GetParent(h), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(h), BN_CLICKED), (LPARAM)h);
            return 0;
        }
        case WM_SETCURSOR: SetCursor(LoadCursor(nullptr, IDC_HAND)); return TRUE;
        case WM_KEYDOWN:
            if (w == VK_SPACE || w == VK_RETURN) {
                SendMessageW(GetParent(h), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(h), BN_CLICKED), (LPARAM)h);
                return 0;
            }
            break;
        case WM_GETDLGCODE: return DLGC_BUTTON;
        case WM_NCDESTROY: delete d; SetWindowLongPtrW(h, GWLP_USERDATA, 0); break;
    }
    return DefWindowProcW(h, m, w, l);
}

static HWND CreateFlatBtn(HWND parent, int id, const std::wstring& text, int style,
                          HFONT font, int x, int y, int w, int h) {
    HWND b = CreateWindowExW(0, L"DictFlatBtn", text.c_str(), WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                             x, y, w, h, parent, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    if (!b) return nullptr;
    BtnData* d = new BtnData();
    d->text = text;
    d->style = style;
    SetWindowLongPtrW(b, GWLP_USERDATA, (LONG_PTR)d);
    SendMessageW(b, WM_SETFONT, (WPARAM)font, TRUE);
    return b;
}

static void SetBtnText(HWND b, const std::wstring& text, bool disabled) {
    BtnData* d = (BtnData*)GetWindowLongPtrW(b, GWLP_USERDATA);
    if (d) d->text = text;
    EnableWindow(b, disabled ? FALSE : TRUE);
    InvalidateRect(b, nullptr, TRUE);
}

// ---------------- 历史栏自绘滚动条 ----------------
static int HistItemHeight() { return S(24); }

static void HistScrollMetrics(RECT& track, RECT& thumb) {
    RECT rc{};
    if (g.histScroll) GetClientRect(g.histScroll, &rc);
    int m = S(2);
    track = {m, m, std::max(m + 1, (int)rc.right - m), std::max(m + 1, (int)rc.bottom - m)};
    int th = std::max(1, (int)track.bottom - (int)track.top);
    int count = std::max(1, g.histCount), page = std::max(1, g.histPage);
    int thumbH = count <= page ? th : std::max(S(24), th * page / count);
    int maxTop = std::max(0, count - page);
    int y = track.top;
    if (maxTop > 0) y = track.top + (th - thumbH) * std::min(g.histTop, maxTop) / maxTop;
    thumb = {track.left, y, track.right, y + thumbH};
}

static void SyncHistScroll() {
    if (!g.history || !g.histScroll) return;
    g.histCount = (int)SendMessageW(g.history, LB_GETCOUNT, 0, 0);
    g.histTop = (int)SendMessageW(g.history, LB_GETTOPINDEX, 0, 0);
    RECT rc{};
    GetClientRect(g.history, &rc);
    g.histPage = std::max(1, (int)(rc.bottom - rc.top) / HistItemHeight());
    InvalidateRect(g.histScroll, nullptr, TRUE);
}

static void SetHistTop(int top) {
    if (!g.history) return;
    int maxTop = std::max(0, g.histCount - g.histPage);
    top = std::max(0, std::min(maxTop, top));
    SendMessageW(g.history, LB_SETTOPINDEX, top, 0);
    g.histTop = top;
    SyncHistScroll();
}

static LRESULT CALLBACK HistScrollProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(h, &ps);
            RECT track, thumb;
            HistScrollMetrics(track, thumb);
            HBRUSH tbr = CreateSolidBrush(RGB(242, 244, 248));
            FillRect(dc, &track, tbr);
            DeleteObject(tbr);
            HBRUSH edge = CreateSolidBrush(C_BORDER);
            FrameRect(dc, &track, edge);
            DeleteObject(edge);
            bool canScroll = g.histCount > g.histPage;
            COLORREF fill = canScroll ? RGB(112, 146, 214) : RGB(205, 211, 222);
            HBRUSH br = CreateSolidBrush(fill);
            HPEN pen = CreatePen(PS_SOLID, 1, fill);
            HGDIOBJ ob = SelectObject(dc, br), op = SelectObject(dc, pen);
            int r = S(4);
            RoundRect(dc, thumb.left, thumb.top, thumb.right, thumb.bottom, r, r);
            SelectObject(dc, ob);
            SelectObject(dc, op);
            DeleteObject(br);
            DeleteObject(pen);
            EndPaint(h, &ps);
            return 0;
        }
        case WM_LBUTTONDOWN: {
            POINT pt{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            RECT track, thumb;
            HistScrollMetrics(track, thumb);
            int trackH = track.bottom - track.top;
            int thumbH = thumb.bottom - thumb.top;
            int maxTop = std::max(0, g.histCount - g.histPage);
            if (maxTop > 0 && trackH > thumbH) {
                // 点轨道任意位置先跳到对应比例，然后直接进入拖动，手感更直接
                int newTop = MulDiv(pt.y - track.top - thumbH / 2, maxTop, trackH - thumbH);
                SetHistTop(newTop);
                g.histDrag = true;
                g.histDragY = pt.y;
                g.histDragTop = g.histTop;
                SetCapture(h);
            }
            return 0;
        }
        case WM_MOUSEMOVE:
            if (g.histDrag) {
                RECT track, thumb;
                HistScrollMetrics(track, thumb);
                int trackH = track.bottom - track.top;
                int thumbH = thumb.bottom - thumb.top;
                int maxTop = std::max(0, g.histCount - g.histPage);
                if (maxTop > 0 && trackH > thumbH)
                    SetHistTop(g.histDragTop + MulDiv(GET_Y_LPARAM(l) - g.histDragY, maxTop, trackH - thumbH));
                return 0;
            }
            break;
        case WM_LBUTTONUP:
            if (g.histDrag) {
                g.histDrag = false;
                ReleaseCapture();
                return 0;
            }
            break;
        case WM_CAPTURECHANGED:
            if ((HWND)l != h) g.histDrag = false;
            return 0;
        case WM_MOUSEWHEEL:
            if (g.history) SendMessageW(g.history, WM_MOUSEWHEEL, w, l);
            SyncHistScroll();
            return 0;
        case WM_SETCURSOR: SetCursor(LoadCursor(nullptr, IDC_ARROW)); return TRUE;
    }
    return DefWindowProcW(h, m, w, l);
}

static LRESULT CALLBACK HistListSub(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (m == WM_MOUSEWHEEL) {
        int delta = GET_WHEEL_DELTA_WPARAM(w);
        int lines = delta == 0 ? 0 : (delta > 0 ? 1 : -1) * 3;
        SetHistTop(g.histTop - lines);
        return 0;
    }
    LRESULT r = DefSubclassProc(h, m, w, l);
    if (m == WM_VSCROLL || m == WM_KEYDOWN || m == WM_LBUTTONUP || m == WM_LBUTTONDOWN)
        SyncHistScroll();
    return r;
}

// ---------------- 卡片窗口 ----------------
static LRESULT CALLBACK CardProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(h, &ps);
            RECT rc;
            GetClientRect(h, &rc);
            FillRect(dc, &rc, g.brWhite);
            FrameRect(dc, &rc, g.brBorder);
            EndPaint(h, &ps);
            return 0;
        }
        case WM_LBUTTONDOWN:
            if (g.input) SetFocus(g.input);
            return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// ---------------- 输入框子类化 ----------------
static LRESULT CALLBACK EditSub(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR) {
    if (m == WM_KEYDOWN && (GetKeyState(VK_CONTROL) & 0x8000) && w == VK_RETURN) {
        PostMessageW(g.hwnd, WM_COMMAND, MAKEWPARAM(ID_TRANSLATE, BN_CLICKED), (LPARAM)g.translateBtn);
        return 0;
    }
    if (m == WM_KEYDOWN && w == VK_ESCAPE) {
        PostMessageW(g.hwnd, WM_COMMAND, MAKEWPARAM(ID_CLEAR, BN_CLICKED), (LPARAM)g.clearBtn);
        return 0;
    }
    if (m == WM_CHAR && w == 10 && (GetKeyState(VK_CONTROL) & 0x8000)) return 0;
    if (m == WM_PAINT) {
        LRESULT r = DefSubclassProc(h, m, w, l);
        if (id == ID_INPUT && GetWindowTextLengthW(h) == 0) {
            HDC dc = GetDC(h);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, C_FAINT);
            HFONT old = (HFONT)SelectObject(dc, g.fInput);
            RECT rc;
            GetClientRect(h, &rc);
            rc.left += S(4);
            rc.top += S(4);
            DrawTextW(dc, L"输入英文或中文，单词、短语、整句都可以…", -1, &rc,
                      DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
            SelectObject(dc, old);
            ReleaseDC(h, dc);
            return r;
        }
        return r;
    }
    if (m == WM_SETFOCUS || m == WM_KILLFOCUS) InvalidateRect(h, nullptr, TRUE);
    if (m == WM_NCDESTROY) RemoveWindowSubclass(h, EditSub, id);
    return DefSubclassProc(h, m, w, l);
}

// ---------------- 检测 / 展示 ----------------
static int EffectiveMode() { return g.mode; }

static void UpdateDetection() {
    std::wstring t = Trim(GetText(g.input));
    if (t.empty()) {
        SetWindowTextW(g.badge, L"等待输入");
        g.badgeColor = C_FAINT;
        SetWindowTextW(g.count, L"0 / 1000");
        g.countColor = C_FAINT;
    } else {
        bool zh = EffectiveMode() == 2 ? true : (EffectiveMode() == 1 ? false : DetectZh(t));
        bool word = IsWordText(t, zh);
        std::wstring label = zh ? L"中文 → 英文" : L"英文 → 中文";
        label += word ? L" · 单词" : L" · 句子";
        SetWindowTextW(g.badge, label.c_str());
        g.badgeColor = C_ACCENT;
        std::wstring cnt = std::to_wstring(t.size()) + L" / 1000";
        SetWindowTextW(g.count, cnt.c_str());
        g.countColor = t.size() > 1000 ? C_RED : C_FAINT;
    }
    InvalidateRect(g.badge, nullptr, TRUE);
    InvalidateRect(g.count, nullptr, TRUE);
}

static void FillHistoryList() {
    SendMessageW(g.history, LB_RESETCONTENT, 0, 0);
    for (auto& h : g.hist) {
        std::wstring line = h.word ? L"词  " : L"句  ";
        line += (h.dir == L"zh2en" ? L"中→英  " : L"英→中  ");
        line += Truncate(h.source, 26);
        SendMessageW(g.history, LB_ADDSTRING, 0, (LPARAM)line.c_str());
    }
    SendMessageW(g.history, LB_SETTOPINDEX, 0, 0);
    SyncHistScroll();
}

static void RenderResult(const Result& r) {
    std::wstring text;
    if (r.word && !r.senses.empty()) {
        for (auto& s : r.senses) text += L"•  " + s + L"\r\n";
        if (!text.empty()) text.resize(text.size() - 2);
    } else {
        text = r.output;
    }
    SetWindowTextW(g.output, text.c_str());
    std::wstring meta = (r.dir == L"zh2en" ? L"中文 → 英文" : L"英文 → 中文");
    meta += r.word ? L" · 单词释义" : L" · 整句译文";
    if (!r.engine.empty()) meta += L" · " + r.engine;
    SetWindowTextW(g.meta, meta.c_str());
    g.hasOutput = true;
    InvalidateRect(g.output, nullptr, TRUE);
}

static void SetOutputMessage(const std::wstring& text) {
    SetWindowTextW(g.output, text.c_str());
    g.hasOutput = false;
    InvalidateRect(g.output, nullptr, TRUE);
}

static void RestoreStatus();

static void CopyOutput() {
    if (!g.hasOutput || g.last.output.empty()) {
        SetWindowTextW(g.status, L"还没有可复制的译文");
        SetTimer(g.hwnd, TIMER_STATUS, 2600, nullptr);
        return;
    }
    if (!OpenClipboard(g.hwnd)) return;
    EmptyClipboard();
    size_t bytes = (g.last.output.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (mem) {
        void* p = GlobalLock(mem);
        if (p) {
            memcpy(p, g.last.output.c_str(), bytes);
            GlobalUnlock(mem);
            SetClipboardData(CF_UNICODETEXT, mem);
            mem = nullptr;
        }
    }
    if (mem) GlobalFree(mem);
    CloseClipboard();
    SetWindowTextW(g.status, L"译文已复制到剪贴板");
    SetTimer(g.hwnd, TIMER_STATUS, 2600, nullptr);
}

static void AddHistory(const Result& r) {
    HistoryItem h;
    h.dir = r.dir;
    h.word = r.word;
    h.source = r.source;
    h.output = r.output;
    for (size_t i = 0; i < r.senses.size(); i++) {
        if (i) h.senses.push_back(0x1F);
        h.senses += r.senses[i];
    }
    h.engine = r.engine;
    g.hist.erase(std::remove_if(g.hist.begin(), g.hist.end(),
                                [&](const HistoryItem& x) { return x.source == h.source && x.dir == h.dir; }),
                 g.hist.end());
    g.hist.insert(g.hist.begin(), h);
    if (g.hist.size() > 50) g.hist.resize(50);
    SaveHistory();
    FillHistoryList();
}

// ---------------- 引擎启动 / 翻译线程 ----------------
static void BeginBoot() {
    g.engineOk = false;
    g.booting = true;
    g.dotColor = C_WARN;
    InvalidateRect(g.dot, nullptr, TRUE);
    if (g.remote)
        SetWindowTextW(g.status, (L"正在连接远程引擎（" + g.profile + L" · " + g.serverUrl + L"）…").c_str());
    else
        SetWindowTextW(g.status, (std::wstring(L"正在启动离线引擎（") +
                                 (g.tier == L"quality" ? L"Hunyuan-MT-7B" : L"Hy-MT2-1.8B") +
                                 L"）…").c_str());
    std::thread([] {
        std::wstring err;
        bool ok = g_engine->Start(g.tier, [](const std::wstring& msg) {
                     PostMessageW(g.hwnd, WM_APP_STATUS, 0, (LPARAM)new std::wstring(msg));
                 },
                 err);
        if (ok) {
            auto* p = new std::wstring(g_engine->Label(g.tier));
            PostMessageW(g.hwnd, WM_APP_ENGINE_OK, 0, (LPARAM)p);
        } else {
            PostMessageW(g.hwnd, WM_APP_ENGINE_FAIL, 0, (LPARAM)new std::wstring(err));
        }
    }).detach();
}

static void BeginTranslate() {
    if (g.busy) return;
    std::wstring text = Trim(GetText(g.input));
    if (text.empty()) {
        SetWindowTextW(g.status, L"请先输入要翻译的内容");
        SetTimer(g.hwnd, TIMER_STATUS, 2600, nullptr);
        SetFocus(g.input);
        return;
    }
    if (text.size() > 1000) {
        std::wstring msg = L"内容太长（" + std::to_wstring(text.size()) + L" 字），请控制在 1000 字以内";
        SetWindowTextW(g.status, msg.c_str());
        SetTimer(g.hwnd, TIMER_STATUS, 2600, nullptr);
        return;
    }
    g.busy = true;
    SetBtnText(g.translateBtn, L"翻译中…", true);
    SetOutputMessage(L"正在翻译…");
    SetWindowTextW(g.meta, L"");
    SetWindowTextW(g.status, L"正在翻译…");
    int mode = g.mode;
    std::thread([text, mode] {
        try {
            Result r = TranslateText(text, mode, [](const std::wstring& msg) {
                PostMessageW(g.hwnd, WM_APP_STATUS, 0, (LPARAM)new std::wstring(msg));
            });
            PostMessageW(g.hwnd, WM_APP_RESULT, 0, (LPARAM)new Result(r));
        } catch (const std::wstring& e) {
            PostMessageW(g.hwnd, WM_APP_ERROR, 0, (LPARAM)new std::wstring(e));
        } catch (...) {
            PostMessageW(g.hwnd, WM_APP_ERROR, 0, (LPARAM)new std::wstring(L"翻译失败"));
        }
    }).detach();
}

static void RestoreStatus() {
    if (g.busy) return;
    if (g.engineOk && !g.engineLabel.empty())
        SetWindowTextW(g.status, (L"引擎就绪 · " + g.engineLabel).c_str());
    else if (!g.engineOk && g.dotColor == C_GREEN)
        SetWindowTextW(g.status, L"就绪");
}

// ---------------- 布局 ----------------
static void Layout() {
    RECT rc;
    GetClientRect(g.hwnd, &rc);
    int W = rc.right, H = rc.bottom;
    int pad = S(6);
    int padBottom = S(6);
    int top = S(6);
    int statusH = S(20);
    int headH = S(34);
    int bodyTop = top + headH;
    int bodyBottom = H - padBottom - statusH - S(2);
    int sideW = S(220);
    int gap = S(12);
    int leftW = W - 2 * pad - sideW - gap;
    int bodyH = bodyBottom - bodyTop;
    int avail = std::max(S(240), bodyH - gap);
    int minInput = S(140), minResult = S(160);
    int maxInput = std::max(minInput, avail - minResult);
    int inputH = avail * g.splitPct / 100;
    inputH = std::max(minInput, std::min(maxInput, inputH));
    g.inputCardH = inputH;
    int resultY = bodyTop + inputH + gap;
    int resultH = std::max(S(150), bodyBottom - resultY);

    MoveWindow(g.cardInput, pad, bodyTop, leftW, inputH, TRUE);
    MoveWindow(g.cardResult, pad, resultY, leftW, resultH, TRUE);
    MoveWindow(g.cardSide, W - pad - sideW, bodyTop, sideW, bodyBottom - bodyTop, TRUE);

    // header（已去掉“中英词典”标题，只保留一行说明和置顶开关）
    MoveWindow(g.subtitle, pad, top + S(7), S(680), S(20), TRUE);
    int pinW = S(96), setW = S(64);
    MoveWindow(g.ontopCheck, W - pad - pinW, top + S(2), pinW, S(18), TRUE);
    MoveWindow(g.settingsBtn, W - pad - pinW - S(8) - setW, top + S(2), setW, S(18), TRUE);

    // 输入卡片内
    int px = pad + S(16);
    int py = bodyTop + S(12);
    int cw = leftW - S(32);
    MoveWindow(g.lblIn, px, py, S(40), S(22), TRUE);
    MoveWindow(g.modeBox, px + cw - S(92), py - S(2), S(92), S(26), TRUE);
    MoveWindow(g.badge, px, py, cw - S(104), S(22), TRUE);

    int editY = py + S(34);
    int btnY = bodyTop + inputH - S(46);
    int editH = std::max(S(60), btnY - editY - S(8));
    MoveWindow(g.input, px, editY, cw, editH, TRUE);

    int btnH = S(32);
    int trW = S(108), clW = S(66);
    MoveWindow(g.translateBtn, px + cw - trW, btnY, trW, btnH, TRUE);
    MoveWindow(g.clearBtn, px + cw - trW - S(8) - clW, btnY, clW, btnH, TRUE);
    MoveWindow(g.count, px, btnY + S(7), S(90), S(20), TRUE);
    MoveWindow(g.hint, px + S(96), btnY + S(7), cw - S(96) - trW - clW - S(24), S(20), TRUE);

    // 结果卡片
    py = resultY + S(12);
    MoveWindow(g.lblOut, px, py, S(40), S(22), TRUE);
    MoveWindow(g.copyBtn, px + cw - S(54), py - S(3), S(54), S(26), TRUE);
    MoveWindow(g.meta, px + S(44), py, cw - S(44) - S(60), S(22), TRUE);
    MoveWindow(g.output, px, py + S(32), cw, resultH - S(32) - S(14), TRUE);

    // 侧栏
    int sx = W - pad - sideW + S(14);
    int sw = sideW - S(28);
    int sy = bodyTop + S(12);
    MoveWindow(g.lblHist, sx, sy, sw - S(50), S(22), TRUE);
    MoveWindow(g.clearHistBtn, sx + sw - S(50), sy - S(3), S(50), S(26), TRUE);
    MoveWindow(g.hintHist, sx, sy + S(28), sw, S(18), TRUE);
    int listY = sy + S(50);
    int listH = bodyBottom - bodyTop - S(50) - S(12);
    // 只显示完整条目，避免底部出现半截历史记录
    if (listH > HistItemHeight()) listH = listH / HistItemHeight() * HistItemHeight();
    int sbW = S(10), sbGap = S(6);
    MoveWindow(g.history, sx, listY, sw - sbW - sbGap, listH, TRUE);
    MoveWindow(g.histScroll, sx + sw - sbW, listY, sbW, listH, TRUE);
    SyncHistScroll();

    // 状态栏
    int statY = H - padBottom - statusH;
    MoveWindow(g.dot, pad, statY, S(14), statusH, TRUE);
    MoveWindow(g.status, pad + S(16), statY, W - 2 * pad - S(16) - S(220), statusH, TRUE);
    MoveWindow(g.tierLbl, W - pad - S(212), statY, S(36), statusH, TRUE);
    MoveWindow(g.tierBox, W - pad - S(172), statY, S(172), S(20), TRUE);

    // 布局可能改变子窗口位置，这里再次确保卡片沉底，避免挡住按钮和输入框的点击
    SetWindowPos(g.cardInput, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetWindowPos(g.cardResult, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetWindowPos(g.cardSide, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    RedrawWindow(g.hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

// ---------------- 控件创建 ----------------
static HWND MakeStatic(HWND parent, int id, const std::wstring& text, HFONT f) {
    HWND h = CreateWindowExW(0, L"STATIC", text.c_str(),
                             WS_CHILD | WS_VISIBLE | SS_LEFT | SS_CENTERIMAGE,
                             0, 0, 10, 10, parent, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    ApplyFont(h, f);
    return h;
}

static void UpdateEngineModeUi() {
    if (g.subtitle)
        SetWindowTextW(g.subtitle, g.remote
            ? (L"远程引擎（" + g.profile + L"） · 自动判断中英方向 · 单词给释义，整句给译文").c_str()
            : L"本机离线运行 · 自动判断中英方向 · 单词给释义，整句给译文");
    if (g.tierBox) EnableWindow(g.tierBox, g.remote ? FALSE : TRUE);
    if (g.tierLbl) EnableWindow(g.tierLbl, g.remote ? FALSE : TRUE);
    if (g.tierBox) ShowWindow(g.tierBox, g.remote ? SW_HIDE : SW_SHOW);
    if (g.tierLbl) ShowWindow(g.tierLbl, g.remote ? SW_HIDE : SW_SHOW);
    if (g.tierLbl) SetWindowTextW(g.tierLbl, L"模型");
}

static void CreateControls() {
    HINSTANCE inst = GetModuleHandleW(nullptr);

    g.cardInput = CreateWindowExW(0, L"DictCard", L"", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
                                  0, 0, 10, 10, g.hwnd, nullptr, inst, nullptr);
    g.cardResult = CreateWindowExW(0, L"DictCard", L"", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
                                   0, 0, 10, 10, g.hwnd, nullptr, inst, nullptr);
    g.cardSide = CreateWindowExW(0, L"DictCard", L"", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
                                 0, 0, 10, 10, g.hwnd, nullptr, inst, nullptr);

    g.title = nullptr;
    g.subtitle = MakeStatic(g.hwnd, ID_SUB,
                            L"离线运行 · 自动判断中英方向 · 单词给释义，整句给译文", g.fSub);

    g.ontopCheck = CreateWindowExW(0, L"BUTTON", L"窗口置顶",
                                   WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                                   0, 0, 10, 10, g.hwnd, (HMENU)(INT_PTR)ID_ONTOP, inst, nullptr);
    ApplyFont(g.ontopCheck, g.fStatus);
    SendMessageW(g.ontopCheck, BM_SETCHECK, g.pin ? BST_CHECKED : BST_UNCHECKED, 0);

    g.settingsBtn = CreateFlatBtn(g.hwnd, ID_SETTINGS, L"引擎设置", BTN_LINK, g.fStatus, 0, 0, 10, 10);

    g.lblIn = MakeStatic(g.hwnd, ID_LBL_IN, L"原文", g.fLabel);
    g.badge = MakeStatic(g.hwnd, ID_BADGE, L"等待输入", g.fBadge);
    g.count = MakeStatic(g.hwnd, ID_COUNT, L"0 / 1000", g.fStatus);
    g.hint = MakeStatic(g.hwnd, ID_HINT, L"Ctrl+Enter 翻译 · Esc 清空", g.fStatus);

    g.modeBox = CreateWindowExW(0, L"COMBOBOX", L"",
                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                                0, 0, 10, 10, g.hwnd, (HMENU)(INT_PTR)ID_MODE, inst, nullptr);
    ApplyFont(g.modeBox, g.fStatus);
    SendMessageW(g.modeBox, CB_ADDSTRING, 0, (LPARAM)L"自动识别");
    SendMessageW(g.modeBox, CB_ADDSTRING, 0, (LPARAM)L"英 → 中");
    SendMessageW(g.modeBox, CB_ADDSTRING, 0, (LPARAM)L"中 → 英");
    SendMessageW(g.modeBox, CB_SETCURSEL, g.mode, 0);

    g.input = CreateWindowExW(0, L"EDIT", L"",
                              WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_MULTILINE | ES_AUTOVSCROLL |
                                  ES_WANTRETURN | WS_VSCROLL | ES_NOHIDESEL,
                              0, 0, 10, 10, g.hwnd, (HMENU)(INT_PTR)ID_INPUT, inst, nullptr);
    ApplyFont(g.input, g.fInput);
    SendMessageW(g.input, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(S(3), S(3)));
    SetWindowSubclass(g.input, EditSub, ID_INPUT, 0);

    g.clearBtn = CreateFlatBtn(g.hwnd, ID_CLEAR, L"清空", BTN_SECONDARY, g.fBtn, 0, 0, 10, 10);
    g.translateBtn = CreateFlatBtn(g.hwnd, ID_TRANSLATE, L"翻  译", BTN_PRIMARY, g.fBtnBold, 0, 0, 10, 10);

    g.lblOut = MakeStatic(g.hwnd, ID_LBL_OUT, L"译文", g.fLabel);
    g.meta = MakeStatic(g.hwnd, ID_META, L"", g.fStatus);
    g.copyBtn = CreateFlatBtn(g.hwnd, ID_COPY, L"复制", BTN_LINK, g.fStatus, 0, 0, 10, 10);

    g.output = CreateWindowExW(0, L"EDIT", L"翻译结果会显示在这里。\r\n输入中文自动译成英文，输入英文自动译成中文。",
                               WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL,
                               0, 0, 10, 10, g.hwnd, (HMENU)(INT_PTR)ID_OUTPUT, inst, nullptr);
    ApplyFont(g.output, g.fOutput);
    SendMessageW(g.output, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(S(3), S(3)));

    ShowScrollBar(g.input, SB_VERT, FALSE);
    ShowScrollBar(g.output, SB_VERT, FALSE);

    g.lblHist = MakeStatic(g.hwnd, ID_LBL_HIST, L"历史记录", g.fLabel);
    g.clearHistBtn = CreateFlatBtn(g.hwnd, ID_CLEARHIST, L"清空", BTN_LINK, g.fStatus, 0, 0, 10, 10);
    g.hintHist = MakeStatic(g.hwnd, ID_HINT_HIST, L"点一下查看，双击回填原文", g.fStatus);

    g.history = CreateWindowExW(0, L"LISTBOX", L"",
                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
                                0, 0, 10, 10, g.hwnd, (HMENU)(INT_PTR)ID_HISTORY, inst, nullptr);
    ApplyFont(g.history, g.fList);
    SendMessageW(g.history, LB_SETITEMHEIGHT, 0, MAKELPARAM(HistItemHeight(), 0));
    SetWindowSubclass(g.history, HistListSub, ID_HISTORY, 0);

    g.histScroll = CreateWindowExW(0, L"DictScroll", L"", WS_CHILD | WS_VISIBLE,
                                   0, 0, 10, 10, g.hwnd, (HMENU)(INT_PTR)ID_HISTSCROLL, inst, nullptr);

    g.dot = MakeStatic(g.hwnd, ID_DOT, L"●", g.fStatus);
    g.status = MakeStatic(g.hwnd, ID_STATUS, L"正在准备离线引擎…", g.fStatus);
    g.tierLbl = MakeStatic(g.hwnd, ID_TIER_LBL, L"模型", g.fStatus);
    g.tierBox = CreateWindowExW(0, L"COMBOBOX", L"",
                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                                0, 0, 10, 10, g.hwnd, (HMENU)(INT_PTR)ID_TIER, inst, nullptr);
    ApplyFont(g.tierBox, g.fStatus);
    SendMessageW(g.tierBox, CB_ADDSTRING, 0, (LPARAM)L"Hy-MT2-1.8B（快）");
    SendMessageW(g.tierBox, CB_ADDSTRING, 0, (LPARAM)L"Hunyuan-MT-7B（质量优先）");
    SendMessageW(g.tierBox, CB_SETCURSEL, g.tier == L"quality" ? 1 : 0, 0);

    UpdateEngineModeUi();
    FillHistoryList();
}

static void RecreateFonts() {
    struct FontSlot { HFONT* p; bool bold; int scale; };
    FontSlot slots[] = {
        {&g.fTitle, false, 100}, {&g.fSub, false, 100}, {&g.fLabel, false, 100},
        {&g.fBadge, false, 100}, {&g.fInput, false, 150}, {&g.fOutput, false, 150},
        {&g.fBtn, false, 100}, {&g.fBtnBold, true, 100}, {&g.fStatus, false, 100},
        {&g.fList, false, 100}, {&g.fCombo, false, 100},
    };
    for (auto& s : slots) {
        if (*s.p) DeleteObject(*s.p);
        *s.p = MakeFont(s.bold, s.scale);
    }
    ApplyFont(g.title, g.fTitle);
    ApplyFont(g.subtitle, g.fSub);
    ApplyFont(g.lblIn, g.fLabel);
    ApplyFont(g.badge, g.fBadge);
    ApplyFont(g.count, g.fStatus);
    ApplyFont(g.hint, g.fStatus);
    ApplyFont(g.modeBox, g.fStatus);
    ApplyFont(g.input, g.fInput);
    ApplyFont(g.clearBtn, g.fBtn);
    ApplyFont(g.translateBtn, g.fBtnBold);
    ApplyFont(g.lblOut, g.fLabel);
    ApplyFont(g.meta, g.fStatus);
    ApplyFont(g.copyBtn, g.fStatus);
    ApplyFont(g.output, g.fOutput);
    ApplyFont(g.lblHist, g.fLabel);
    ApplyFont(g.clearHistBtn, g.fStatus);
    ApplyFont(g.hintHist, g.fStatus);
    ApplyFont(g.history, g.fList);
    ApplyFont(g.dot, g.fStatus);
    ApplyFont(g.status, g.fStatus);
    ApplyFont(g.tierLbl, g.fStatus);
    ApplyFont(g.tierBox, g.fStatus);
    ApplyFont(g.ontopCheck, g.fStatus);
    ApplyFont(g.settingsBtn, g.fStatus);

    // 卡片只作为背景，必须沉到所有控件的下面，否则会挡住输入框/按钮的点击
    SetWindowPos(g.cardInput, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetWindowPos(g.cardResult, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetWindowPos(g.cardSide, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

// ---------------- 引擎设置窗口 ----------------
struct SettingsUi {
    HWND wnd = nullptr;
    HWND mode = nullptr, url = nullptr, key = nullptr, server = nullptr;
    HWND test = nullptr, save = nullptr, cancel = nullptr;
    HWND status = nullptr, note = nullptr;
    HWND lblMode = nullptr, lblUrl = nullptr, lblKey = nullptr, lblServer = nullptr;
    HWND hintUrl = nullptr, hintKey = nullptr;
    int currentIndex = -1;
    bool loading = false;
};
static SettingsUi su;

static void CaptureProfileEdit() {
    if (su.loading || su.currentIndex < 0 ||
        su.currentIndex >= (int)g.profiles.size()) return;
    RemoteProfile& rp = g.profiles[su.currentIndex];
    rp.url = Trim(GetText(su.url));
    rp.apiKey = Trim(GetText(su.key));
}

static void ShowSelectedProfile() {
    int sel = (int)SendMessageW(su.server, CB_GETCURSEL, 0, 0);
    if (sel < 0 || sel >= (int)g.profiles.size()) return;
    su.currentIndex = sel;
    su.loading = true;
    SetWindowTextW(su.url, g.profiles[sel].url.c_str());
    SetWindowTextW(su.key, g.profiles[sel].apiKey.c_str());
    su.loading = false;
    SetWindowTextW(su.status,
                   (L"已选择「" + g.profiles[sel].name + L"」").c_str());
}

static void UpdateSettingsFields() {
    int sel = (int)SendMessageW(su.mode, CB_GETCURSEL, 0, 0);
    bool remote = sel == 1;
    EnableWindow(su.server, remote ? TRUE : FALSE);
    EnableWindow(su.url, remote ? TRUE : FALSE);
    EnableWindow(su.key, remote ? TRUE : FALSE);
    EnableWindow(su.test, remote ? TRUE : FALSE);
    if (!su.loading)
        SetWindowTextW(su.status, remote
            ? L"远程模式：连接已运行的服务器，模型由服务器决定"
            : L"本机模式：自动启动本机 llama-server，不需要 API Key");
}

static void LayoutSettings(HWND h) {
    RECT rc;
    GetClientRect(h, &rc);
    int m = S(18), lw = S(88), gap = S(10);
    int fieldX = m + lw + gap;
    int fieldW = std::max(S(160), (int)rc.right - fieldX - m);
    int y = S(18);
    MoveWindow(su.lblMode, m, y + S(4), lw, S(20), TRUE);
    MoveWindow(su.mode, fieldX, y, fieldW, S(26), TRUE);
    y += S(42);
    MoveWindow(su.lblServer, m, y + S(4), lw, S(20), TRUE);
    MoveWindow(su.server, fieldX, y, fieldW, S(26), TRUE);
    y += S(34);
    MoveWindow(su.lblUrl, m, y + S(4), lw, S(20), TRUE);
    MoveWindow(su.url, fieldX, y, fieldW, S(26), TRUE);
    y += S(30);
    MoveWindow(su.hintUrl, fieldX, y, fieldW, S(20), TRUE);
    y += S(30);
    MoveWindow(su.lblKey, m, y + S(4), lw, S(20), TRUE);
    MoveWindow(su.key, fieldX, y, fieldW, S(26), TRUE);
    y += S(30);
    MoveWindow(su.hintKey, fieldX, y, fieldW, S(20), TRUE);
    y += S(34);
    MoveWindow(su.note, m, y, rc.right - 2 * m, S(50), TRUE);

    int btnY = rc.bottom - S(52), btnH = S(30);
    MoveWindow(su.test, m, btnY, S(96), btnH, TRUE);
    MoveWindow(su.cancel, rc.right - m - S(64), btnY, S(64), btnH, TRUE);
    MoveWindow(su.save, rc.right - m - S(64) - S(8) - S(72), btnY, S(72), btnH, TRUE);
    MoveWindow(su.status, m, btnY - S(28), rc.right - 2 * m, S(22), TRUE);
}

static void SettingsTest(HWND h) {
    int sel = (int)SendMessageW(su.mode, CB_GETCURSEL, 0, 0);
    if (sel != 1) {
        SetWindowTextW(su.status, L"本机模式不需要测试，保存后会自动启动");
        return;
    }
    HttpTarget t;
    std::wstring err;
    if (!ParseServerUrl(GetText(su.url), t, err)) {
        SetWindowTextW(su.status, err.c_str());
        return;
    }
    t.apiKey = Trim(GetText(su.key));
    EnableWindow(su.test, FALSE);
    SetWindowTextW(su.status, L"正在连接服务器…");
    HWND wnd = h;
    std::thread([wnd, t] {
        std::string body;
        bool ok = HttpRequest(t, L"GET", L"/props", "", body, 5000);
        bool ready = ok && g_httpStatus == 200;
        std::wstring msg;
        if (ready) msg = L"连接成功，服务已就绪";
        else if (g_httpStatus == 401 || g_httpStatus == 403)
            msg = L"服务器拒绝访问（HTTP " + std::to_wstring(g_httpStatus) + L"），请检查 API Key";
        else if (g_httpStatus)
            msg = L"服务器返回 HTTP " + std::to_wstring(g_httpStatus) + L"：模型可能还在加载";
        else
            msg = L"连接失败：" + (g_httpErr.empty() ? L"无法访问该地址" : g_httpErr);
        PostMessageW(wnd, WM_SET_TEST_DONE, ready ? 1 : 0, (LPARAM)new std::wstring(msg));
    }).detach();
}

static void SettingsApply(HWND h) {
    if (g.busy || g.booting) {
        SetWindowTextW(su.status, L"引擎正在启动或翻译，稍后再保存");
        return;
    }
    int sel = (int)SendMessageW(su.mode, CB_GETCURSEL, 0, 0);
    bool remote = sel == 1;
    std::wstring url = Trim(GetText(su.url));
    std::wstring key = Trim(GetText(su.key));
    if (remote) {
        HttpTarget t;
        std::wstring err;
        if (!ParseServerUrl(url, t, err)) {
            SetWindowTextW(su.status, err.c_str());
            return;
        }
    }
    if (url.empty()) url = L"http://192.168.50.181:8080";
    CaptureProfileEdit();
    int pidx = (int)SendMessageW(su.server, CB_GETCURSEL, 0, 0);
    std::wstring profile = g.profile;
    if (pidx >= 0 && pidx < (int)g.profiles.size()) {
        profile = g.profiles[pidx].name;
        g.profiles[pidx].url = url;
        g.profiles[pidx].apiKey = key;
    }
    bool changed = remote != g.remote || url != g.serverUrl || key != g.apiKey ||
                   profile != g.profile;
    g.remote = remote;
    g.profile = profile;
    g.serverUrl = url;
    g.apiKey = key;
    SaveSettings();
    UpdateEngineModeUi();
    DestroyWindow(h);
    if (changed) {
        g_engine->StopOwned();
        BeginBoot();
    } else {
        RestoreStatus();
    }
}

static LRESULT CALLBACK SettingsProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(h, &ps);
            RECT rc;
            GetClientRect(h, &rc);
            FillRect(dc, &rc, g.brBg);
            EndPaint(h, &ps);
            return 0;
        }
        case WM_CTLCOLORSTATIC: {
            HDC dc = (HDC)w;
            SetTextColor(dc, C_MUTED);
            SetBkColor(dc, C_BG);
            return (LRESULT)g.brBg;
        }
        case WM_COMMAND: {
            int id = LOWORD(w);
            if (id == ID_SET_TEST) SettingsTest(h);
            else if (id == ID_SET_SAVE) SettingsApply(h);
            else if (id == ID_SET_CANCEL) DestroyWindow(h);
            else if (id == ID_SET_MODE && HIWORD(w) == CBN_SELCHANGE) UpdateSettingsFields();
            else if (id == ID_SET_SERVER && HIWORD(w) == CBN_SELCHANGE) {
                CaptureProfileEdit();
                ShowSelectedProfile();
            }
            return 0;
        }
        case WM_SET_TEST_DONE: {
            auto* p = (std::wstring*)l;
            if (p) {
                SetWindowTextW(su.status, p->c_str());
                delete p;
            }
            EnableWindow(su.test, TRUE);
            return 0;
        }
        case WM_CLOSE:
            DestroyWindow(h);
            return 0;
        case WM_DESTROY:
            su.wnd = nullptr;
            return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static void ShowSettings() {
    if (g.busy || g.booting) {
        SetWindowTextW(g.status, L"引擎正在启动或翻译，稍后再打开设置");
        SetTimer(g.hwnd, TIMER_STATUS, 2600, nullptr);
        return;
    }
    if (su.wnd) {
        SetForegroundWindow(su.wnd);
        return;
    }

    int cw = S(560), ch = S(390);
    RECT pr{};
    GetWindowRect(g.hwnd, &pr);
    int x = pr.left + ((pr.right - pr.left) - cw) / 2;
    int y = pr.top + ((pr.bottom - pr.top) - ch) / 2;
    su.wnd = CreateWindowExW(WS_EX_DLGMODALFRAME, L"DictSettings", L"引擎设置",
                             WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN,
                             x, y, cw, ch, g.hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!su.wnd) return;

    HINSTANCE inst = GetModuleHandleW(nullptr);
    su.lblMode = MakeStatic(su.wnd, (int)(INT_PTR)-1, L"引擎位置", g.fStatus);
    su.mode = CreateWindowExW(0, L"COMBOBOX", L"",
                              WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                              0, 0, 10, 10, su.wnd, (HMENU)(INT_PTR)ID_SET_MODE, inst, nullptr);
    ApplyFont(su.mode, g.fStatus);
    SendMessageW(su.mode, CB_ADDSTRING, 0, (LPARAM)L"本机引擎（自动启动）");
    SendMessageW(su.mode, CB_ADDSTRING, 0, (LPARAM)L"远程服务器");
    SendMessageW(su.mode, CB_SETCURSEL, g.remote ? 1 : 0, 0);

    su.lblServer = MakeStatic(su.wnd, (int)(INT_PTR)-8, L"远程服务器", g.fStatus);
    su.server = CreateWindowExW(0, L"COMBOBOX", L"",
                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                                0, 0, 10, 10, su.wnd, (HMENU)(INT_PTR)ID_SET_SERVER, inst, nullptr);
    ApplyFont(su.server, g.fStatus);
    int activeIdx = 0;
    for (size_t i = 0; i < g.profiles.size(); i++) {
        SendMessageW(su.server, CB_ADDSTRING, 0, (LPARAM)g.profiles[i].name.c_str());
        if (g.profiles[i].name == g.profile) activeIdx = (int)i;
    }
    su.loading = true;
    SendMessageW(su.server, CB_SETCURSEL, activeIdx, 0);
    su.currentIndex = activeIdx;
    su.loading = false;

    su.lblUrl = MakeStatic(su.wnd, (int)(INT_PTR)-2, L"服务器地址", g.fStatus);
    su.url = CreateWindowExW(0, L"EDIT", L"",
                             WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                             0, 0, 10, 10, su.wnd, (HMENU)(INT_PTR)ID_SET_URL, inst, nullptr);
    ApplyFont(su.url, g.fStatus);

    su.hintUrl = MakeStatic(su.wnd, (int)(INT_PTR)-3,
                            L"NAS：192.168.50.181:8080；公网：47.114.124.59:8080", g.fStatus);
    su.lblKey = MakeStatic(su.wnd, (int)(INT_PTR)-4, L"API Key", g.fStatus);
    su.key = CreateWindowExW(0, L"EDIT", L"",
                             WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | ES_PASSWORD,
                             0, 0, 10, 10, su.wnd, (HMENU)(INT_PTR)ID_SET_KEY, inst, nullptr);
    ApplyFont(su.key, g.fStatus);
    if (activeIdx >= 0 && activeIdx < (int)g.profiles.size()) {
        SetWindowTextW(su.url, g.profiles[activeIdx].url.c_str());
        SetWindowTextW(su.key, g.profiles[activeIdx].apiKey.c_str());
    } else {
        SetWindowTextW(su.url, g.serverUrl.c_str());
        SetWindowTextW(su.key, g.apiKey.c_str());
    }
    su.hintKey = MakeStatic(su.wnd, (int)(INT_PTR)-5,
                            L"每台服务器可配置不同 Key；已保存的以掩码显示", g.fStatus);

    su.note = CreateWindowExW(0, L"STATIC",
                              L"本机模式：自动启动本机 llama-server，使用 models 目录中的模型。\r\n"
                              L"远程模式：只连接已运行的服务器，模型由服务器决定；API Key 留空表示服务端未启用鉴权。",
                              WS_CHILD | WS_VISIBLE | SS_LEFT,
                              0, 0, 10, 10, su.wnd, (HMENU)(INT_PTR)ID_SET_NOTE, inst, nullptr);
    ApplyFont(su.note, g.fStatus);

    su.status = MakeStatic(su.wnd, (int)(INT_PTR)ID_SET_HINT, L"", g.fStatus);
    su.test = CreateFlatBtn(su.wnd, ID_SET_TEST, L"测试连接", BTN_SECONDARY, g.fBtn, 0, 0, 10, 10);
    su.cancel = CreateFlatBtn(su.wnd, ID_SET_CANCEL, L"取消", BTN_SECONDARY, g.fBtn, 0, 0, 10, 10);
    su.save = CreateFlatBtn(su.wnd, ID_SET_SAVE, L"保存", BTN_PRIMARY, g.fBtnBold, 0, 0, 10, 10);

    LayoutSettings(su.wnd);
    UpdateSettingsFields();
    ShowWindow(su.wnd, SW_SHOW);
    SetForegroundWindow(su.wnd);
    SetFocus(su.mode);
}

// ---------------- 输入/译文高度分隔条 ----------------
static int SplitBodyTop() { return S(6) + S(34); }

static int SplitAvail(HWND h) {
    RECT rc;
    GetClientRect(h, &rc);
    int bodyBottom = rc.bottom - S(6) - S(20) - S(2);
    return std::max(S(240), bodyBottom - SplitBodyTop() - S(12));
}

static bool SplitterHit(HWND h, int x, int y) {
    RECT rc;
    GetClientRect(h, &rc);
    int pad = S(6), gap = S(12), sideW = S(220);
    int leftW = rc.right - 2 * pad - sideW - gap;
    int splitY = SplitBodyTop() + g.inputCardH;
    return x >= pad && x <= pad + leftW && y >= splitY - S(4) && y <= splitY + gap + S(4);
}

// ---------------- 窗口过程 ----------------
static LRESULT CALLBACK MainProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
        case WM_CREATE: {
            g.hwnd = h;
            g.dpi = 96;
            HMODULE user32 = GetModuleHandleW(L"user32.dll");
            if (user32) {
                typedef int(WINAPI * GetDpiForWindowT)(HWND);
                auto fn = (GetDpiForWindowT)GetProcAddress(user32, "GetDpiForWindow");
                if (fn) g.dpi = fn(h);
            }
            g.brBg = CreateSolidBrush(C_BG);
            g.brWhite = CreateSolidBrush(C_CARD);
            g.brBorder = CreateSolidBrush(C_BORDER);
            RecreateFonts();
            CreateControls();
            Layout();
            SetFocus(g.input);
            PostMessageW(h, WM_APP_BOOT, 0, 0);
            return 0;
        }
        case WM_SIZE:
            if (g.cardInput) Layout();
            return 0;
        case WM_ACTIVATE: {
            if ((LOWORD(w) == WA_ACTIVE || LOWORD(w) == WA_CLICKACTIVE) && g.input) {
                HWND f = GetFocus();
                if (!f || f == h) SetFocus(g.input);
            }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            POINT pt{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            if (g.inputCardH > 0 && SplitterHit(h, pt.x, pt.y)) {
                g.splitDrag = true;
                g.splitStartY = pt.y;
                g.splitStartH = g.inputCardH;
                SetCapture(h);
                SetCursor(LoadCursor(nullptr, IDC_SIZENS));
                return 0;
            }
            if (g.input) SetFocus(g.input);
            return 0;
        }
        case WM_LBUTTONDBLCLK: {
            POINT pt{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            if (g.inputCardH > 0 && SplitterHit(h, pt.x, pt.y)) {
                g.splitPct = 50;
                Layout();
                SaveSettings();
                return 0;
            }
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (g.splitDrag) {
                int avail = SplitAvail(h);
                int dy = GET_Y_LPARAM(l) - g.splitStartY;
                int newH = g.splitStartH + dy;
                int minInput = S(140), minResult = S(160);
                int maxInput = std::max(minInput, avail - minResult);
                newH = std::max(minInput, std::min(maxInput, newH));
                int pct = newH * 100 / avail;
                pct = std::max(20, std::min(72, pct));
                if (pct != g.splitPct) {
                    g.splitPct = pct;
                    Layout();
                }
                return 0;
            }
            return 0;
        }
        case WM_LBUTTONUP:
            if (g.splitDrag) {
                g.splitDrag = false;
                ReleaseCapture();
                SaveSettings();
                return 0;
            }
            return 0;
        case WM_CAPTURECHANGED:
            if (g.splitDrag && (HWND)l != h) g.splitDrag = false;
            return 0;
        case WM_SETCURSOR:
            if (LOWORD(l) == HTCLIENT) {
                POINT pt;
                GetCursorPos(&pt);
                ScreenToClient(h, &pt);
                if (g.inputCardH > 0 && SplitterHit(h, pt.x, pt.y)) {
                    SetCursor(LoadCursor(nullptr, IDC_SIZENS));
                    return TRUE;
                }
            }
            break;
        case WM_MOUSEWHEEL: {
            POINT pt{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            HWND hit = WindowFromPoint(pt);
            if (hit == g.history || hit == g.histScroll) {
                int delta = GET_WHEEL_DELTA_WPARAM(w);
                int lines = delta == 0 ? 0 : (delta > 0 ? 1 : -1) * 3;
                SetHistTop(g.histTop - lines);
                return 0;
            }
            break;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(h, &ps);
            RECT rc;
            GetClientRect(h, &rc);
            FillRect(dc, &rc, g.brBg);
            if (g.inputCardH > 0) {
                int pad = S(6), gap = S(12), sideW = S(220);
                int leftW = rc.right - 2 * pad - sideW - gap;
                int cx = pad + leftW / 2;
                int gy = SplitBodyTop() + g.inputCardH + gap / 2;
                HBRUSH br = CreateSolidBrush(RGB(158, 178, 214));
                for (int i = -1; i <= 1; i++) {
                    RECT d{cx + i * S(11) - S(3), gy - S(2), cx + i * S(11) + S(3), gy + S(2)};
                    FillRect(dc, &d, br);
                }
                DeleteObject(br);
            }
            EndPaint(h, &ps);
            return 0;
        }
        case WM_GETMINMAXINFO: {
            auto* mmi = (MINMAXINFO*)l;
            mmi->ptMinTrackSize.x = S(900);
            mmi->ptMinTrackSize.y = S(620);
            return 0;
        }
        case WM_DPICHANGED: {
            g.dpi = HIWORD(w);
            RECT* nr = (RECT*)l;
            SetWindowPos(h, nullptr, nr->left, nr->top, nr->right - nr->left, nr->bottom - nr->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            RecreateFonts();
            Layout();
            InvalidateRect(h, nullptr, TRUE);
            return 0;
        }
        case WM_CTLCOLORSTATIC: {
            HDC dc = (HDC)w;
            HWND ctl = (HWND)l;
            int id = GetDlgCtrlID(ctl);
            SetBkMode(dc, TRANSPARENT);
            COLORREF color = C_TEXT;
            switch (id) {
                case ID_TITLE: color = C_TEXT; break;
                case ID_SUB: color = C_MUTED; break;
                case ID_BADGE: color = g.badgeColor; break;
                case ID_COUNT: color = g.countColor; break;
                case ID_META: case ID_HINT: case ID_HINT_HIST: color = C_FAINT; break;
                case ID_LBL_IN: case ID_LBL_OUT: case ID_LBL_HIST: color = C_TEXT; break;
                case ID_DOT: color = g.dotColor; break;
                case ID_STATUS: color = C_MUTED; break;
                case ID_TIER_LBL: color = C_FAINT; break;
                case ID_OUTPUT: color = g.hasOutput ? C_TEXT : C_FAINT; break;
                default: color = C_MUTED; break;
            }
            SetTextColor(dc, color);
            return (LRESULT)(IsOnCard(id) || id == ID_OUTPUT ? g.brWhite : g.brBg);
        }
        case WM_CTLCOLOREDIT: {
            HDC dc = (HDC)w;
            SetTextColor(dc, C_TEXT);
            SetBkColor(dc, C_CARD);
            return (LRESULT)g.brWhite;
        }
        case WM_CTLCOLORLISTBOX: {
            HDC dc = (HDC)w;
            SetTextColor(dc, C_TEXT);
            SetBkColor(dc, C_CARD);
            return (LRESULT)g.brWhite;
        }
        case WM_CTLCOLORBTN: {
            HDC dc = (HDC)w;
            SetTextColor(dc, C_MUTED);
            SetBkColor(dc, C_BG);
            return (LRESULT)g.brBg;
        }
        case WM_COMMAND: {
            int id = LOWORD(w);
            int code = HIWORD(w);
            if (id == ID_TRANSLATE) BeginTranslate();
            else if (id == ID_CLEAR) {
                SetWindowTextW(g.input, L"");
                g.hasOutput = false;
                SetOutputMessage(L"翻译结果会显示在这里。\r\n输入中文自动译成英文，输入英文自动译成中文。");
                SetWindowTextW(g.meta, L"");
                UpdateDetection();
                SetFocus(g.input);
            } else if (id == ID_COPY) CopyOutput();
            else if (id == ID_CLEARHIST) {
                g.hist.clear();
                SaveHistory();
                FillHistoryList();
                SetWindowTextW(g.status, L"历史记录已清空");
                SetTimer(h, TIMER_STATUS, 2600, nullptr);
            } else if (id == ID_MODE && code == CBN_SELCHANGE) {
                g.mode = (int)SendMessageW(g.modeBox, CB_GETCURSEL, 0, 0);
                SaveSettings();
                UpdateDetection();
            } else if (id == ID_TIER && code == CBN_SELCHANGE) {
                int sel = (int)SendMessageW(g.tierBox, CB_GETCURSEL, 0, 0);
                std::wstring tier = sel == 1 ? L"quality" : L"fast";
                if (tier != g.tier) {
                    if (g.busy) {
                        SendMessageW(g.tierBox, CB_SETCURSEL, g.tier == L"quality" ? 1 : 0, 0);
                        SetWindowTextW(g.status, L"正在翻译，稍后再切换模型");
                        SetTimer(h, TIMER_STATUS, 2600, nullptr);
                    } else {
                        g.tier = tier;
                        SaveSettings();
                        BeginBoot();
                    }
                }
            } else if (id == ID_ONTOP && code == BN_CLICKED) {
                bool on = SendMessageW(g.ontopCheck, BM_GETCHECK, 0, 0) == BST_CHECKED;
                g.pin = on;
                SetWindowPos(h, on ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                             SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                SaveSettings();
            } else if (id == ID_SETTINGS) {
                ShowSettings();
            } else if (id == ID_INPUT && code == EN_CHANGE) {
                InvalidateRect(g.input, nullptr, TRUE);
                SetTimer(h, TIMER_DETECT, 150, nullptr);
            } else if (id == ID_HISTORY && code == LBN_SELCHANGE) {
                int sel = (int)SendMessageW(g.history, LB_GETCURSEL, 0, 0);
                if (sel >= 0 && sel < (int)g.hist.size()) {
                    auto& it = g.hist[sel];
                    Result r;
                    r.source = it.source;
                    r.dir = it.dir;
                    r.word = it.word;
                    r.output = it.output;
                    r.engine = it.engine;
                    std::wstring cur;
                    for (size_t i = 0; i < it.senses.size(); i++) {
                        wchar_t c = it.senses[i];
                        if (c == 0x1F) { if (!cur.empty()) r.senses.push_back(cur); cur.clear(); }
                        else cur.push_back(c);
                    }
                    if (!cur.empty()) r.senses.push_back(cur);
                    g.last = r;
                    RenderResult(r);
                    SetWindowTextW(g.status, L"历史记录（双击回填原文）");
                    SetTimer(h, TIMER_STATUS, 2000, nullptr);
                }
            } else if (id == ID_HISTORY && code == LBN_DBLCLK) {
                int sel = (int)SendMessageW(g.history, LB_GETCURSEL, 0, 0);
                if (sel >= 0 && sel < (int)g.hist.size()) {
                    SetWindowTextW(g.input, g.hist[sel].source.c_str());
                    UpdateDetection();
                    SetFocus(g.input);
                }
            }
            return 0;
        }
        case WM_TIMER:
            if (w == TIMER_DETECT) {
                KillTimer(h, TIMER_DETECT);
                UpdateDetection();
            } else if (w == TIMER_STATUS) {
                KillTimer(h, TIMER_STATUS);
                RestoreStatus();
            }
            return 0;
        case WM_APP_STATUS: {
            auto* p = (std::wstring*)l;
            if (p) {
                SetWindowTextW(g.status, p->c_str());
                delete p;
            }
            return 0;
        }
        case WM_APP_ENGINE_OK: {
            auto* p = (std::wstring*)l;
            g.engineLabel = p ? *p : L"";
            delete p;
            g.engineOk = true;
            g.booting = false;
            g.dotColor = C_GREEN;
            InvalidateRect(g.dot, nullptr, TRUE);
            SetWindowTextW(g.status, (L"引擎就绪 · " + g.engineLabel).c_str());
            return 0;
        }
        case WM_APP_ENGINE_FAIL: {
            auto* p = (std::wstring*)l;
            std::wstring err = p ? *p : L"引擎启动失败";
            delete p;
            g.engineOk = false;
            g.booting = false;
            g.dotColor = C_RED;
            InvalidateRect(g.dot, nullptr, TRUE);
            SetWindowTextW(g.status, (L"引擎启动失败：" + err).c_str());
            return 0;
        }
        case WM_APP_RESULT: {
            auto* r = (Result*)l;
            if (!r) return 0;
            g.busy = false;
            SetBtnText(g.translateBtn, L"翻  译", false);
            g.last = *r;
            delete r;
            RenderResult(g.last);
            g.engineOk = true;
            g.dotColor = C_GREEN;
            InvalidateRect(g.dot, nullptr, TRUE);
            wchar_t buf[96];
            swprintf_s(buf, L"完成 · %.1fs", g.last.seconds);
            SetWindowTextW(g.status, buf);
            SetTimer(h, TIMER_STATUS, 2600, nullptr);
            AddHistory(g.last);
            return 0;
        }
        case WM_APP_ERROR: {
            auto* p = (std::wstring*)l;
            std::wstring err = p ? *p : L"翻译失败";
            delete p;
            g.busy = false;
            SetBtnText(g.translateBtn, L"翻  译", false);
            SetOutputMessage(L"翻译失败：" + err);
            g.dotColor = C_RED;
            InvalidateRect(g.dot, nullptr, TRUE);
            SetWindowTextW(g.status, (L"翻译失败：" + err).c_str());
            if (err.find(L"缺少") != std::wstring::npos ||
                err.find(L"llama.cpp") != std::wstring::npos ||
                err.find(L"启动失败") != std::wstring::npos) {
                MessageBoxW(h, err.c_str(), L"离线引擎不可用", MB_ICONERROR);
            }
            return 0;
        }
        case WM_APP_BOOT:
            BeginBoot();
            return 0;
        case WM_CLOSE: {
            g.closing = true;
            WINDOWPLACEMENT wp{sizeof(wp)};
            GetWindowPlacement(h, &wp);
            RECT r;
            if (IsIconic(h)) r = wp.rcNormalPosition;
            else GetWindowRect(h, &r);
            fs::create_directories(DataDir());
            wchar_t buf[64];
            swprintf_s(buf, L"%ld,%ld,%ld,%ld", r.left, r.top, r.right - r.left, r.bottom - r.top);
            WritePrivateProfileStringW(L"ui", L"rect", buf, IniPath().c_str());
            SaveSettings();
            g_engine->StopOwned();
            DestroyWindow(h);
            return 0;
        }
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// ---------------- 命令行 ----------------
static void WriteStdoutUtf8(const std::wstring& s) {
    std::string u = ToUtf8(s + L"\r\n");
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (out && out != INVALID_HANDLE_VALUE) {
        DWORD wrote = 0;
        WriteFile(out, u.data(), (DWORD)u.size(), &wrote, nullptr);
    }
}

static int RunCli(const std::wstring& text, const std::wstring& tier) {
    AttachConsole(ATTACH_PARENT_PROCESS);
    g_debug = true;
    g.rootDir = std::wstring();
    // 从 exe 位置向上找 bin\llamacpp
    wchar_t exePath[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    fs::path exeDir = fs::path(exePath).parent_path();
    fs::path dir = exeDir;
    for (int i = 0; i < 4; i++) {
        if (fs::is_regular_file(dir / L"bin" / L"llamacpp" / L"llama-server.exe")) {
            g.rootDir = dir.wstring();
            break;
        }
        if (!dir.has_parent_path()) break;
        dir = dir.parent_path();
    }
    if (g.rootDir.empty()) g.rootDir = exeDir.wstring();
    LoadSettings();
    g.tier = tier;
    if (!g.remote && !fs::is_regular_file(fs::path(g.rootDir) / L"bin" / L"llamacpp" /
                                         L"llama-server.exe")) {
        WriteStdoutUtf8(L"失败：本机模式找不到 bin\\llamacpp\\llama-server.exe；如使用 NAS，请在 data\\dict_native.ini 设置 remote=1");
        return 1;
    }
    std::unique_ptr<Engine> eng(new Engine());
    g_engine = eng.get();
    try {
        Result r = TranslateText(text, 0, [](const std::wstring& msg) { WriteStdoutUtf8(msg); });
        WriteStdoutUtf8((r.dir == L"zh2en" ? L"中文 → 英文" : L"英文 → 中文") +
                        std::wstring(r.word ? L" · 单词" : L" · 句子") + L" · " + r.engine);
        WriteStdoutUtf8(r.output);
        eng->StopOwned();
        return 0;
    } catch (const std::wstring& e) {
        WriteStdoutUtf8(L"失败：" + e);
        if (g_httpStatus)
            WriteStdoutUtf8(L"HTTP " + std::to_wstring(g_httpStatus) + L"：" +
                            FromUtf8(g_httpBody.substr(0, 800)));
        else if (!g_httpErr.empty())
            WriteStdoutUtf8(g_httpErr);
        eng->StopOwned();
        return 1;
    } catch (...) {
        WriteStdoutUtf8(L"失败：未知错误");
        eng->StopOwned();
        return 1;
    }
}

// ---------------- 入口 ----------------
static void FitToWorkArea(HWND h) {
    RECT r;
    if (!GetWindowRect(h, &r)) return;
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi)) return;
    RECT wa = mi.rcWork;
    int w = std::min((int)(r.right - r.left), (int)(wa.right - wa.left));
    int ht = std::min((int)(r.bottom - r.top), (int)(wa.bottom - wa.top));
    int x = std::max((int)wa.left, std::min((int)r.left, (int)(wa.right - w)));
    int y = std::max((int)wa.top, std::min((int)r.top, (int)(wa.bottom - ht)));
    if (x != r.left || y != r.top || w != r.right - r.left || ht != r.bottom - r.top)
        SetWindowPos(h, nullptr, x, y, w, ht, SWP_NOZORDER | SWP_NOACTIVATE);
}

static void BringToFront(HWND h) {
    if (IsIconic(h)) ShowWindow(h, SW_RESTORE);
    SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    bool pin = g.pin;
    if (!pin)
        SetWindowPos(h, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetForegroundWindow(h);
    if (g.input) SetFocus(g.input);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    {
        wchar_t dbg[8]{};
        if (GetEnvironmentVariableW(L"DICT_DEBUG", dbg, 8) && dbg[0] && dbg[0] != L'0') g_debug = true;
    }
    {
        HMODULE u = GetModuleHandleW(L"user32.dll");
        if (u) {
            typedef UINT(WINAPI* GetDpiForSystemT)();
            auto fn = (GetDpiForSystemT)GetProcAddress(u, "GetDpiForSystem");
            if (fn) g.dpi = (int)fn();
        }
    }

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::wstring cliText, cliTier = L"fast";
    for (int i = 1; i < argc; i++) {
        std::wstring a = argv[i];
        if ((a == L"--text" || a == L"-t") && i + 1 < argc) cliText = argv[++i];
        else if (a.rfind(L"--text=", 0) == 0) cliText = a.substr(7);
        else if (a == L"--tier" && i + 1 < argc) cliTier = argv[++i];
    }
    if (argv) LocalFree(argv);
    if (!cliText.empty()) return RunCli(cliText, cliTier);

    // 设置 / 资源
    wchar_t exePath[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    fs::path dir = fs::path(exePath).parent_path();
    for (int i = 0; i < 4; i++) {
        if (fs::is_regular_file(dir / L"bin" / L"llamacpp" / L"llama-server.exe")) {
            g.rootDir = dir.wstring();
            break;
        }
        if (!dir.has_parent_path()) break;
        dir = dir.parent_path();
    }
    if (g.rootDir.empty()) g.rootDir = fs::path(exePath).parent_path().wstring();
    g.tier = L"fast";
    LoadSettings();
    LoadHistory();
    g_engine = new Engine();

    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);

    WNDCLASSEXW wc{sizeof(wc)};
    HICON appIcon = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON,
                                     GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
    HICON appIconSm = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON,
                                       GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    wc.lpfnWndProc = MainProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = appIcon;
    wc.hIconSm = appIconSm;
    wc.hbrBackground = CreateSolidBrush(C_BG);
    wc.lpszClassName = L"DictToolMain";
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    RegisterClassExW(&wc);

    WNDCLASSEXW card{sizeof(card)};
    card.lpfnWndProc = CardProc;
    card.hInstance = inst;
    card.hCursor = LoadCursor(nullptr, IDC_ARROW);
    card.lpszClassName = L"DictCard";
    card.style = CS_HREDRAW | CS_VREDRAW;
    RegisterClassExW(&card);

    WNDCLASSEXW btn{sizeof(btn)};
    btn.lpfnWndProc = FlatBtnProc;
    btn.hInstance = inst;
    btn.hCursor = LoadCursor(nullptr, IDC_HAND);
    btn.lpszClassName = L"DictFlatBtn";
    RegisterClassExW(&btn);

    WNDCLASSEXW scr{sizeof(scr)};
    scr.lpfnWndProc = HistScrollProc;
    scr.hInstance = inst;
    scr.hCursor = LoadCursor(nullptr, IDC_ARROW);
    scr.lpszClassName = L"DictScroll";
    scr.style = CS_HREDRAW | CS_VREDRAW;
    RegisterClassExW(&scr);

    WNDCLASSEXW setc{sizeof(setc)};
    setc.lpfnWndProc = SettingsProc;
    setc.hInstance = inst;
    setc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    setc.hIcon = appIcon;
    setc.hIconSm = appIconSm;
    setc.hbrBackground = CreateSolidBrush(C_BG);
    setc.lpszClassName = L"DictSettings";
    RegisterClassExW(&setc);

    int w = S(1000), h = S(720), x = CW_USEDEFAULT, y = CW_USEDEFAULT;
    wchar_t rect[64]{};
    GetPrivateProfileStringW(L"ui", L"rect", L"", rect, 63, IniPath().c_str());
    if (wcslen(rect) > 0) {
        int rx, ry, rw, rh;
        if (swscanf_s(rect, L"%d,%d,%d,%d", &rx, &ry, &rw, &rh) == 4 && rw > 300 && rh > 300) {
            if (rx < -10000 || ry < -10000) { rx = CW_USEDEFAULT; ry = CW_USEDEFAULT; }
            x = rx;
            y = ry;
            w = rw;
            h = rh;
        }
    }
    RECT wa{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int waW = wa.right - wa.left, waH = wa.bottom - wa.top;
    if (waW > 200) w = std::min(w, waW);
    if (waH > 200) h = std::min(h, waH);
    if (x != CW_USEDEFAULT) {
        x = std::max((int)wa.left, std::min(x, (int)(wa.right - w)));
        y = std::max((int)wa.top, std::min(y, (int)(wa.bottom - h)));
    }
    if (HWND old = FindWindowW(L"DictToolMain", nullptr)) {
        BringToFront(old);
        return 0;
    }
    HWND hwnd = CreateWindowExW(0, L"DictToolMain", L"中英词典",
                                WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                x, y, w, h, nullptr, nullptr, inst, nullptr);
    if (!hwnd) return 0;
    ShowWindow(hwnd, show);
    FitToWorkArea(hwnd);
    if (g.input) SetFocus(g.input);
    BringToFront(hwnd);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    delete g_engine;
    if (g_httpSession) {
        WinHttpCloseHandle(g_httpSession);
        g_httpSession = nullptr;
    }
    return (int)msg.wParam;
}
