// Invoice Lottery (統一發票對獎): checks receipts of Taiwan's uniform-invoice lottery against the
// Ministry of Finance's winning numbers. The whole interface is src/ui.html, shown in WebView2.
// This file does what the page can't: the window and the tray, fetching the numbers on a schedule
// and telling the user when a term's numbers are out, files, and starting with Windows. Logic that
// can be tested without Windows is in core.h.
//
// The WebView2 exists only while the window is open. With notifications on, closing the window
// hides it to the tray and closes the WebView2, so waiting for the next draw costs a few MB; with
// them off, closing it quits.
#define NOMINMAX
#include <windows.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <winhttp.h>
#include <wrl.h>

#include <algorithm>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "WebView2.h"
#include "core.h"
#include "version.h"

#define WIDEN2(x) L##x
#define WIDEN(x) WIDEN2(x)

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

namespace {

constexpr wchar_t kClass[] = L"Weili920.InvoiceLottery";
constexpr wchar_t kMutex[] = L"Local\\Weili920.InvoiceLottery";
constexpr wchar_t kDataName[] = L"InvoiceLottery";  // %LOCALAPPDATA%\InvoiceLottery
constexpr COLORREF kBg = RGB(14, 16, 20);           // the page's background (--bg): no white flash
constexpr int kUiResource = 2;                      // res/app.rc
// Client sizes in CSS pixels: on first opening, and the smallest the page lays out well in.
constexpr int kStartW = 1040, kStartH = 720, kMinW = 820, kMinH = 560;

constexpr char kFeedUrl[] = "https://invoice.etax.nat.gov.tw/invoice.xml";  // the Ministry of Finance's RSS
constexpr wchar_t kUa[] = L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) invoice-lottery/" WIDEN(APP_VERSION);
constexpr size_t kMaxBody = 1 << 20;  // the feed is about 2 KB

constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRunValue[] = L"InvoiceLottery";

constexpr UINT WM_APP_RUN = WM_APP + 1;   // lParam: a std::function<void()>* to run on the UI thread
constexpr UINT WM_APP_TRAY = WM_APP + 2;  // the tray icon's events
constexpr UINT WM_APP_SHOW = WM_APP + 3;  // another copy was started: show this one instead
constexpr UINT kTrayId = 1;
constexpr UINT_PTR kTickTimer = 1;
constexpr UINT kTickMs = 30000;  // how often core::NextCheckAt is asked whether to fetch
enum : UINT { kMenuOpen = 1, kMenuCheck, kMenuQuit };

// What this file says itself, in each UI language (src/ui.html's WORDS has the page's).
// {1}, {2}...: what core::Fill puts in.
struct Words {
  const char* lang;  // as the page names it
  bool zh;           // for core::TermLabel
  const wchar_t *appName, *needRuntime, *noWebView;
  const wchar_t *menuOpen, *menuCheck, *menuQuit;
  const char* tip;  // the tray icon's tooltip: {1} the newest term
  const wchar_t *hereTitle, *hereBody;
  const char *drawnTitle, *drawnBody, *sep;  // a term's numbers are out
};
constexpr Words kEnglish{
    "en", false,
    L"Invoice Lottery",
    L"Invoice Lottery needs the Microsoft Edge WebView2 Runtime (built into Windows 11). Install it, then open Invoice Lottery again.",
    L"WebView2 couldn't start.",
    L"Open",
    L"Check for new numbers",
    L"Quit",
    "Invoice Lottery · newest: {1}",
    L"Invoice Lottery is here",
    L"It waits in the tray and tells you when the next numbers are out. To quit, right-click this icon.",
    "Winning numbers for {1} are out",
    "Special {1} · Grand {2} · First {3}. Click to check your receipts.",
    ", "};
constexpr Words kChinese{
    "zh-TW", true,
    L"統一發票對獎",
    L"這個程式需要 Microsoft Edge WebView2 Runtime（Windows 11 已內建）。請先安裝，再重新開啟。",
    L"WebView2 無法啟動。",
    L"開啟視窗",
    L"檢查新號碼",
    L"結束",
    "統一發票對獎 · 最新：{1}",
    L"統一發票對獎在這裡",
    L"會在系統匣等候，開獎時通知你。要結束程式，在這個圖示按右鍵。",
    "{1} 統一發票開獎了",
    "特別獎 {1}・特獎 {2}・頭獎 {3}。點這裡對獎。",
    "、"};

HWND g_hwnd = nullptr;
HICON g_iconBig = nullptr, g_iconSmall = nullptr;
NOTIFYICONDATAW g_nid{};
std::wstring g_dir;      // DataDir(), or --data
bool g_test = false;     // --data: see wWinMain
bool g_showMax = false;  // the first ShowMain maximizes: it was maximized when last closed
std::string g_feedUrl = kFeedUrl;
core::Settings g_cfg;
const Words* g_words = &kEnglish;

std::vector<core::Draw> g_draws;  // the terms known, newest first
bool g_saved = false;             // draws.txt is there: a newer term from now on is news
bool g_fetching = false;
long long g_lastStart = 0, g_lastEnd = 0;  // the last fetch (ms since 1970); 0: none yet
bool g_lastOk = true;
std::string g_lastError;  // the last fetch's error code ("timeout", "http:404", "parse"...)
int g_notified = 0;       // the term of the last notification, shown when it is clicked
int g_focus = 0;          // a term for the page to show when it is ready

ComPtr<ICoreWebView2Environment> g_env;
ComPtr<ICoreWebView2Controller> g_ctl;
ComPtr<ICoreWebView2> g_view;
unsigned g_viewGen = 0;  // bumped by StopView, so a WebView2 still being made is dropped
bool g_viewPending = false;
bool g_pageReady = false;  // the page said "ready"

void Fatal(const wchar_t* msg) { MessageBoxW(g_hwnd, msg, g_words->appName, MB_ICONERROR); }

int Scale(int css, UINT dpi) { return MulDiv(css, dpi, 96); }

std::wstring Wide(std::string_view s) {
  const int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
  std::wstring w(len, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), len);
  return w;
}

std::string Utf8(std::wstring_view w) {
  const int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
  std::string s(len, '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), len, nullptr, nullptr);
  return s;
}

long long NowMs() {  // ms since 1970, as the page's Date.now()
  FILETIME ft;
  GetSystemTimeAsFileTime(&ft);
  const ULARGE_INTEGER u{{ft.dwLowDateTime, ft.dwHighDateTime}};
  return (long long)(u.QuadPart / 10000) - 11644473600000LL;
}

// Runs `f` on the UI thread: from the fetching thread, or after the WebView2 event that asked for
// it returns (dialogs and ShellExecute inside a WebView2 callback can hang).
void Defer(std::function<void()> f) {
  auto* p = new std::function<void()>(std::move(f));
  if (!PostMessageW(g_hwnd, WM_APP_RUN, 0, reinterpret_cast<LPARAM>(p))) delete p;
}

// The UI language Windows asks for: the top of the user's preferred languages (not the display
// language). Traditional Chinese for zh-Hant, zh-TW, zh-HK and zh-MO; English for anything else.
const Words& WindowsWords() {
  constexpr wchar_t kKey[] = L"Control Panel\\International\\User Profile";
  std::wstring top;
  DWORD size = 0;
  if (RegGetValueW(HKEY_CURRENT_USER, kKey, L"Languages", RRF_RT_REG_MULTI_SZ, nullptr, nullptr, &size) == ERROR_SUCCESS &&
      size) {
    std::wstring list(size / sizeof(wchar_t) + 1, L'\0');
    if (RegGetValueW(HKEY_CURRENT_USER, kKey, L"Languages", RRF_RT_REG_MULTI_SZ, nullptr, list.data(), &size) ==
        ERROR_SUCCESS)
      top = list.c_str();  // the first of the list
  }
  if (top.empty()) {
    wchar_t name[LOCALE_NAME_MAX_LENGTH];
    if (LCIDToLocaleName(MAKELCID(GetUserDefaultUILanguage(), SORT_DEFAULT), name, LOCALE_NAME_MAX_LENGTH, 0)) top = name;
  }
  const auto has = [&](const wchar_t* part) { return top.find(part) != std::wstring::npos; };
  const bool zh = top.rfind(L"zh", 0) == 0 && (top.size() == 2 || top[2] == L'-');
  return zh && !has(L"Hans") && (has(L"Hant") || has(L"-TW") || has(L"-HK") || has(L"-MO")) ? kChinese : kEnglish;
}

const Words& WordsFor(const std::string& setting) {
  if (setting == kEnglish.lang) return kEnglish;
  if (setting == kChinese.lang) return kChinese;
  return WindowsWords();
}

// ---------- files ----------
// %LOCALAPPDATA%\InvoiceLottery: settings.txt, draws.txt, window.bin and WebView2's cache, away
// from the exe so it can sit anywhere on its own. Empty if Windows can't say (nothing is kept).
std::wstring DataDir() {
  PWSTR base = nullptr;
  std::wstring dir;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &base))) dir = std::wstring(base) + L"\\" + kDataName;
  CoTaskMemFree(base);
  return dir;
}

std::string ReadAll(const std::wstring& path) {
  HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
  if (f == INVALID_HANDLE_VALUE) return {};
  std::string s;
  LARGE_INTEGER size;
  if (GetFileSizeEx(f, &size) && size.QuadPart < (1 << 24)) {
    s.resize((size_t)size.QuadPart);
    DWORD got = 0;
    if (!ReadFile(f, s.data(), (DWORD)s.size(), &got, nullptr) || got != s.size()) s.clear();
  }
  CloseHandle(f);
  return s;
}

// Writes through a temporary file, so the old file stays whole if this fails halfway.
// COPY_ALLOWED: started from inside an MSIX app (such as the Claude app), %LOCALAPPDATA% is
// redirected and a plain move fails with ERROR_NOT_SAME_DEVICE.
bool SaveData(const wchar_t* name, const void* data, size_t n) {
  if (g_dir.empty()) return false;
  CreateDirectoryW(g_dir.c_str(), nullptr);
  const std::wstring path = g_dir + L"\\" + name, tmp = path + L".tmp";
  HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
  if (f == INVALID_HANDLE_VALUE) return false;
  DWORD put = 0;
  const bool ok = WriteFile(f, data, (DWORD)n, &put, nullptr) && put == n;
  CloseHandle(f);
  if (ok && MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED)) return true;
  DeleteFileW(tmp.c_str());
  return false;
}

bool SaveText(const wchar_t* name, const std::string& s) { return SaveData(name, s.data(), s.size()); }

void SaveCfg() { SaveText(L"settings.txt", core::SaveSettings(g_cfg)); }

void SavePlacement() {
  WINDOWPLACEMENT wp{sizeof wp};
  if (IsWindowVisible(g_hwnd) && GetWindowPlacement(g_hwnd, &wp)) SaveData(L"window.bin", &wp, sizeof wp);
}

// ---------- fetching the feed (WinHTTP) ----------
struct Fetched {
  bool ok = false;
  std::string error;  // NetError's codes, or "badurl"
  std::string body;
};

// What went wrong, as a code the page words (its WORDS has e_<code>): "timeout", "dns", "connect",
// "tls", "http:<status>", "net:<error>".
std::string NetError(DWORD status, DWORD error) {
  if (status) return "http:" + std::to_string(status);
  switch (error) {
    case ERROR_WINHTTP_TIMEOUT: return "timeout";
    case ERROR_WINHTTP_NAME_NOT_RESOLVED: return "dns";
    case ERROR_WINHTTP_CANNOT_CONNECT:
    case ERROR_WINHTTP_CONNECTION_ERROR: return "connect";
    case ERROR_WINHTTP_SECURE_FAILURE:
    case ERROR_WINHTTP_SECURE_CERT_DATE_INVALID:
    case ERROR_WINHTTP_SECURE_CERT_CN_INVALID:
    case ERROR_WINHTTP_SECURE_INVALID_CA:
    case ERROR_WINHTTP_SECURE_CERT_REV_FAILED:
    case ERROR_WINHTTP_SECURE_CHANNEL_ERROR:
    case ERROR_WINHTTP_SECURE_INVALID_CERT:
    case ERROR_WINHTTP_SECURE_CERT_REVOKED:
    case ERROR_WINHTTP_SECURE_CERT_WRONG_USAGE: return "tls";
  }
  return "net:" + std::to_string(error);
}

// GET `url` (http or https; redirects are followed). Runs on its own thread.
Fetched Get(const std::string& url) {
  Fetched r;
  const std::wstring w = Wide(url);
  wchar_t host[256], path[2048], extra[1024];
  URL_COMPONENTS uc{sizeof uc};
  uc.lpszHostName = host;
  uc.dwHostNameLength = ARRAYSIZE(host);
  uc.lpszUrlPath = path;
  uc.dwUrlPathLength = ARRAYSIZE(path);
  uc.lpszExtraInfo = extra;
  uc.dwExtraInfoLength = ARRAYSIZE(extra);
  if (!WinHttpCrackUrl(w.c_str(), (DWORD)w.size(), 0, &uc) || (uc.nScheme != INTERNET_SCHEME_HTTP && uc.nScheme != INTERNET_SCHEME_HTTPS)) {
    r.error = "badurl";
    return r;
  }
  std::wstring object = std::wstring(path, uc.dwUrlPathLength) + std::wstring(extra, uc.dwExtraInfoLength);
  if (object.empty()) object = L"/";
  DWORD status = 0, error = 0;
  HINTERNET s = WinHttpOpen(kUa, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (s) {
    WinHttpSetTimeouts(s, 10000, 10000, 15000, 20000);
    DWORD dec = WINHTTP_DECOMPRESSION_FLAG_ALL;
    WinHttpSetOption(s, WINHTTP_OPTION_DECOMPRESSION, &dec, sizeof dec);
  }
  HINTERNET c = s ? WinHttpConnect(s, std::wstring(host, uc.dwHostNameLength).c_str(), uc.nPort, 0) : nullptr;
  HINTERNET q = c ? WinHttpOpenRequest(c, L"GET", object.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                       uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0)
                  : nullptr;
  constexpr wchar_t kHeaders[] = L"Accept: application/rss+xml, application/xml;q=0.9, */*;q=0.8\r\nCache-Control: no-cache\r\n";
  if (q && WinHttpSendRequest(q, kHeaders, (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(q, nullptr)) {
    DWORD size = sizeof status;
    WinHttpQueryHeaders(q, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size,
                        WINHTTP_NO_HEADER_INDEX);
    for (DWORD n = 0; r.body.size() < kMaxBody && WinHttpQueryDataAvailable(q, &n) && n > 0;) {
      const size_t at = r.body.size();
      n = (DWORD)std::min<size_t>(n, kMaxBody - at);
      r.body.resize(at + n);
      DWORD got = 0;
      if (!WinHttpReadData(q, r.body.data() + at, n, &got)) {
        r.body.resize(at);
        error = GetLastError();
        break;
      }
      r.body.resize(at + got);
    }
  } else {
    error = GetLastError();
  }
  if (q) WinHttpCloseHandle(q);
  if (c) WinHttpCloseHandle(c);
  if (s) WinHttpCloseHandle(s);
  r.ok = status == 200 && !error;
  if (!r.ok) r.error = NetError(status == 200 ? 0 : status, error);
  return r;
}

// ---------- telling the user ----------
void PostJson(const std::string& json) {
  if (g_view) g_view->PostWebMessageAsJson(Wide(json).c_str());
}

void Toast(const char* key) { PostJson(std::string("{\"t\":\"toast\",\"key\":\"") + key + "\"}"); }

// A tray notification. Under --data each is also written to notified.txt, for tests.
bool Notify(const std::string& title, const std::string& text) {
  NOTIFYICONDATAW n = g_nid;
  n.uFlags = NIF_INFO;
  wcsncpy_s(n.szInfoTitle, Wide(title).c_str(), _TRUNCATE);
  wcsncpy_s(n.szInfo, Wide(text.empty() ? " " : text).c_str(), _TRUNCATE);
  n.dwInfoFlags = NIIF_USER | NIIF_LARGE_ICON;
  n.hBalloonIcon = g_iconBig;
  const bool ok = Shell_NotifyIconW(NIM_MODIFY, &n) != FALSE;
  if (g_test) {
    const std::string line = title + '\t' + text + '\t' + (ok ? "shown" : "failed") + '\n';
    SaveText(L"notified.txt", ReadAll(g_dir + L"\\notified.txt") + line);
  }
  return ok;
}

void NotifyDraw(const core::Draw& d) {
  Notify(core::Fill(g_words->drawnTitle, {core::TermLabel(d.term, g_words->zh)}),
         core::Fill(g_words->drawnBody, {d.special, d.grand, core::Join(d.first, g_words->sep)}));
  g_notified = d.term;
}

// ---------- tray ----------
std::wstring TrayTipText() {
  const int t = core::Latest(g_draws);
  return t ? Wide(core::Fill(g_words->tip, {core::TermLabel(t, g_words->zh)})) : g_words->appName;
}

void TrayAdd() {
  g_nid = {sizeof g_nid};
  g_nid.hWnd = g_hwnd;
  g_nid.uID = kTrayId;
  g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
  g_nid.uCallbackMessage = WM_APP_TRAY;
  g_nid.hIcon = g_iconSmall;
  wcsncpy_s(g_nid.szTip, TrayTipText().c_str(), _TRUNCATE);
  Shell_NotifyIconW(NIM_ADD, &g_nid);
  g_nid.uVersion = NOTIFYICON_VERSION_4;
  Shell_NotifyIconW(NIM_SETVERSION, &g_nid);
}

void TrayUpdate() {
  const std::wstring tip = TrayTipText();
  if (tip == g_nid.szTip) return;
  wcsncpy_s(g_nid.szTip, tip.c_str(), _TRUNCATE);
  g_nid.uFlags = NIF_TIP | NIF_SHOWTIP;
  Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

// ---------- the page ----------
// Starting with Windows: the Run key, or under --data autostart.txt in the data folder (tests
// leave the registry alone).
bool Autostart() {
  if (g_test) return !ReadAll(g_dir + L"\\autostart.txt").empty();
  return RegGetValueW(HKEY_CURRENT_USER, kRunKey, kRunValue, RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
}

// Starts this exe, in the tray, when the user signs in to Windows.
bool SetAutostart(bool on) {
  wchar_t exe[MAX_PATH];
  GetModuleFileNameW(nullptr, exe, MAX_PATH);
  const std::wstring cmd = L"\"" + std::wstring(exe) + L"\" --tray";
  if (g_test) {
    if (on) return SaveText(L"autostart.txt", Utf8(cmd));
    const std::wstring f = g_dir + L"\\autostart.txt";
    return DeleteFileW(f.c_str()) || GetLastError() == ERROR_FILE_NOT_FOUND;
  }
  if (!on) {
    const LSTATUS s = RegDeleteKeyValueW(HKEY_CURRENT_USER, kRunKey, kRunValue);
    return s == ERROR_SUCCESS || s == ERROR_FILE_NOT_FOUND;
  }
  return RegSetKeyValueW(HKEY_CURRENT_USER, kRunKey, kRunValue, REG_SZ, cmd.c_str(), (DWORD)((cmd.size() + 1) * sizeof(wchar_t))) ==
         ERROR_SUCCESS;
}

// The boot message: the settings and what the page shows besides the numbers.
void SendBoot() {
  std::string m = "{\"t\":\"boot\",\"ui\":\"" + std::string(g_words->lang) + "\",\"version\":\"" APP_VERSION "\",\"settings\":" +
                  core::SettingsJson(g_cfg) + ",\"autostart\":" + (Autostart() ? "true" : "false") +
                  ",\"test\":" + (g_test ? "true" : "false") + "}";
  PostJson(m);
}

// The terms known and how fetching them goes.
void PushDraws() {
  if (!g_view || !g_pageReady) return;
  const long long now = NowMs();
  auto flag = [](bool v) { return v ? "true" : "false"; };
  std::string o = "{\"t\":\"draws\",\"draws\":" + core::DrawsJson(g_draws) + ",\"fetching\":" + flag(g_fetching) +
                  ",\"lastStart\":" + std::to_string(g_lastStart) + ",\"lastEnd\":" + std::to_string(g_lastEnd) +
                  ",\"ok\":" + flag(g_lastOk) + ",\"error\":";
  core::Json(o, g_lastError);
  o += ",\"due\":" + std::to_string(core::DueTerm(now)) +
       ",\"next\":" + std::to_string(core::NextCheckAt(now, g_lastStart, g_lastOk, core::Latest(g_draws))) + "}";
  PostJson(o);
}

void SendFocus() {
  if (!g_focus || !g_view || !g_pageReady) return;
  PostJson("{\"t\":\"focus\",\"term\":" + std::to_string(g_focus) + "}");
  g_focus = 0;
}

void OnFetched(Fetched r) {
  g_fetching = false;
  g_lastEnd = NowMs();
  std::vector<core::Draw> fresh;
  if (r.ok) {
    fresh = core::ParseFeed(r.body);
    if (fresh.empty()) {
      r.ok = false;
      r.error = "parse";
    }
  }
  g_lastOk = r.ok;
  g_lastError = r.ok ? std::string() : r.error;
  if (r.ok) {
    const int before = core::Latest(g_draws);
    std::vector<core::Draw> merged = core::MergeDraws(g_draws, fresh);
    const bool news = core::Latest(merged) > before;
    if (merged != g_draws || !g_saved) {
      g_draws = std::move(merged);
      if (SaveText(L"draws.txt", core::SaveDraws(g_draws))) {
        if (news && g_saved && g_cfg.notify) NotifyDraw(g_draws.front());
        g_saved = true;
      }
    }
  }
  TrayUpdate();
  PushDraws();
}

void StartFetch() {
  if (g_fetching) return;
  g_fetching = true;
  g_lastStart = NowMs();
  PushDraws();
  std::thread([url = g_feedUrl] {
    Fetched r = Get(url);
    Defer([r = std::move(r)]() mutable { OnFetched(std::move(r)); });
  }).detach();
}

// Every kTickMs: fetches when core::NextCheckAt says so. A timer, not a sleep, so the PC sleeping
// can't stall it.
void Tick() {
  const long long now = NowMs();
  if (!g_fetching && now >= core::NextCheckAt(now, g_lastStart, g_lastOk, core::Latest(g_draws))) StartFetch();
}

void Open(const std::string& url) {
  if (g_test) {
    SaveText(L"opened.txt", url);  // tests don't open the user's browser
    return;
  }
  ShellExecuteW(nullptr, L"open", Wide(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// Messages from the page, handled after the WebView2 event returns. A new verb: here and in the
// page's send() calls, and in docs/PLAN.md's message list.
void OnPage(const std::string& m) {
  const size_t colon = m.find(':');
  const std::string verb = m.substr(0, colon), arg = colon == std::string::npos ? "" : m.substr(colon + 1);
  if (verb == "ready") {
    g_pageReady = true;
    SendBoot();
    PushDraws();
    SendFocus();
  } else if (verb == "lang") {
    g_cfg.lang = arg == "en" || arg == "zh-TW" ? arg : "auto";
    g_words = &WordsFor(g_cfg.lang);
    SaveCfg();
    SetWindowTextW(g_hwnd, g_words->appName);
    TrayUpdate();
    SendBoot();
  } else if (verb == "set") {  // set:history=<record>; the page already shows it
    const size_t eq = arg.find('=');
    if (eq != std::string::npos && arg.substr(0, eq) == "history" && core::SetValue(g_cfg, "history", arg.substr(eq + 1))) SaveCfg();
  } else if (verb == "notify") {
    g_cfg.notify = arg == "1";
    if (!g_cfg.notify && Autostart()) SetAutostart(false);  // starting in the tray is for notifications
    SaveCfg();
    SendBoot();
  } else if (verb == "autostart") {
    if (!SetAutostart(arg == "1" && g_cfg.notify)) Toast("autostartFail");
    SendBoot();
  } else if (verb == "check") {
    StartFetch();
  } else if (verb == "open") {
    const int term = core::ParseInt(arg, 0, 99999);
    if (core::IsTerm(term)) Open(core::TermUrl(term));
  } else if (verb == "quit") {
    DestroyWindow(g_hwnd);
  }
}

HRESULT OnPageMessage(ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* e) {
  LPWSTR raw = nullptr;
  if (FAILED(e->TryGetWebMessageAsString(&raw)) || !raw) return S_OK;
  std::string m = Utf8(raw);
  CoTaskMemFree(raw);
  Defer([m = std::move(m)] { OnPage(m); });
  return S_OK;
}

// Only text fields get a context menu (cut, copy, paste), as in a native app.
HRESULT OnContextMenu(ICoreWebView2*, ICoreWebView2ContextMenuRequestedEventArgs* e) {
  ComPtr<ICoreWebView2ContextMenuTarget> target;
  BOOL editable = FALSE;
  if (SUCCEEDED(e->get_ContextMenuTarget(&target))) target->get_IsEditable(&editable);
  if (!editable) e->put_Handled(TRUE);
  return S_OK;
}

// The page stays the page: no new windows, no navigating away (a link opens nothing here).
HRESULT OnNewWindow(ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* e) {
  e->put_Handled(TRUE);
  return S_OK;
}

HRESULT OnNavigationStarting(ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* e) {
  LPWSTR uri = nullptr;
  if (SUCCEEDED(e->get_Uri(&uri)) && uri) {
    if (wcsncmp(uri, L"http", 4) == 0 || wcsncmp(uri, L"file:", 5) == 0) e->put_Cancel(TRUE);
    CoTaskMemFree(uri);
  }
  return S_OK;
}

// The page, decoded from the UTF-8 resource.
std::wstring LoadUi() {
  HRSRC res = FindResourceW(nullptr, MAKEINTRESOURCEW(kUiResource), RT_RCDATA);
  HGLOBAL mem = res ? LoadResource(nullptr, res) : nullptr;
  const char* p = mem ? static_cast<const char*>(LockResource(mem)) : nullptr;
  if (!p) return {};
  int n = (int)SizeofResource(nullptr, res);
  if (n >= 3 && std::memcmp(p, "\xEF\xBB\xBF", 3) == 0) {
    p += 3;
    n -= 3;
  }
  return Wide(std::string_view(p, n));
}

void OnController(HRESULT hr, ICoreWebView2Controller* raw) {
  if (SUCCEEDED(hr) && raw) {
    g_ctl = raw;
    g_ctl->get_CoreWebView2(&g_view);
  }
  if (!g_view) {
    Fatal(g_words->noWebView);
    DestroyWindow(g_hwnd);
    return;
  }
  ComPtr<ICoreWebView2Controller2> c2;
  if (SUCCEEDED(g_ctl.As(&c2))) c2->put_DefaultBackgroundColor({255, GetRValue(kBg), GetGValue(kBg), GetBValue(kBg)});
  ComPtr<ICoreWebView2Controller4> c4;
  if (SUCCEEDED(g_ctl.As(&c4))) c4->put_AllowExternalDrop(FALSE);  // a dropped file would replace the page
  ComPtr<ICoreWebView2Settings> s;
  if (SUCCEEDED(g_view->get_Settings(&s))) {
    s->put_AreDevToolsEnabled(FALSE);
    s->put_IsStatusBarEnabled(FALSE);
    s->put_IsZoomControlEnabled(FALSE);
    ComPtr<ICoreWebView2Settings3> s3;  // no F5, Ctrl+F, Ctrl+P...; copy and paste still work
    if (SUCCEEDED(s.As(&s3))) s3->put_AreBrowserAcceleratorKeysEnabled(FALSE);
  }
  EventRegistrationToken token;
  ComPtr<ICoreWebView2_11> v11;
  if (SUCCEEDED(g_view.As(&v11)))
    v11->add_ContextMenuRequested(Callback<ICoreWebView2ContextMenuRequestedEventHandler>(OnContextMenu).Get(), &token);
  g_view->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>(OnPageMessage).Get(), &token);
  g_view->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>(OnNewWindow).Get(), &token);
  g_view->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>(OnNavigationStarting).Get(), &token);
  RECT rc;
  GetClientRect(g_hwnd, &rc);
  g_ctl->put_Bounds(rc);
  g_view->NavigateToString(LoadUi().c_str());
  g_ctl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
}

void NoRuntime() {
  Fatal(g_words->needRuntime);
  DestroyWindow(g_hwnd);
}

// Makes the WebView2 (environment, then controller) unless it is there or on its way.
void StartView() {
  if (g_ctl || g_viewPending) return;
  g_viewPending = true;
  const unsigned gen = ++g_viewGen;
  const HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(
      nullptr, g_dir.empty() ? nullptr : g_dir.c_str(), nullptr,
      Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
          [gen](HRESULT hr, ICoreWebView2Environment* env) -> HRESULT {
            if (gen != g_viewGen) return S_OK;  // closed meanwhile
            if (SUCCEEDED(hr) && env) {
              g_env = env;
              hr = env->CreateCoreWebView2Controller(
                  g_hwnd, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                              [gen](HRESULT hr, ICoreWebView2Controller* c) -> HRESULT {
                                if (gen != g_viewGen) {
                                  if (c) c->Close();
                                  return S_OK;
                                }
                                g_viewPending = false;
                                OnController(hr, c);
                                return S_OK;
                              })
                              .Get());
            }
            if (FAILED(hr) || !env) {
              g_viewPending = false;
              NoRuntime();
            }
            return S_OK;
          })
          .Get());
  if (FAILED(hr)) {
    g_viewPending = false;
    NoRuntime();
  }
}

// Closes the WebView2: its processes end, and the app is down to this one.
void StopView() {
  ++g_viewGen;
  g_viewPending = false;
  g_pageReady = false;
  if (g_ctl) g_ctl->Close();
  g_ctl.Reset();
  g_view.Reset();
  g_env.Reset();
}

void ShowMain() {
  if (!IsWindowVisible(g_hwnd)) {
    ShowWindow(g_hwnd, g_showMax ? SW_SHOWMAXIMIZED : SW_SHOW);
    g_showMax = false;
  }
  if (IsIconic(g_hwnd)) ShowWindow(g_hwnd, SW_RESTORE);
  SetForegroundWindow(g_hwnd);
  StartView();
  SendFocus();
}

// The close button: to the tray if it is to tell the user of new numbers, else quit.
void HideMain() {
  if (!g_cfg.notify) {
    DestroyWindow(g_hwnd);
    return;
  }
  SavePlacement();
  ShowWindow(g_hwnd, SW_HIDE);
  StopView();
  if (!g_cfg.trayTip) {
    g_cfg.trayTip = true;
    SaveCfg();
    Notify(Utf8(g_words->hereTitle), Utf8(g_words->hereBody));
    g_notified = 0;
  }
}

void TrayMenu(int x, int y) {
  HMENU m = CreatePopupMenu();
  AppendMenuW(m, MF_STRING, kMenuOpen, g_words->menuOpen);
  AppendMenuW(m, MF_STRING | (g_fetching ? MF_GRAYED : 0), kMenuCheck, g_words->menuCheck);
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(m, MF_STRING, kMenuQuit, g_words->menuQuit);
  SetMenuDefaultItem(m, kMenuOpen, FALSE);
  SetForegroundWindow(g_hwnd);  // so the menu closes when the user clicks elsewhere
  const UINT align = GetSystemMetrics(SM_MENUDROPALIGNMENT) ? TPM_RIGHTALIGN : TPM_LEFTALIGN;
  const int cmd = TrackPopupMenuEx(m, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | align, x, y, g_hwnd, nullptr);
  PostMessageW(g_hwnd, WM_NULL, 0, 0);
  DestroyMenu(m);
  if (cmd == kMenuOpen) ShowMain();
  if (cmd == kMenuCheck) StartFetch();
  if (cmd == kMenuQuit) DestroyWindow(g_hwnd);
}

LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
  static const UINT taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
  if (m == taskbarCreated && taskbarCreated) {  // Explorer restarted: the tray icon is gone
    TrayAdd();
    return 0;
  }
  switch (m) {
    case WM_APP_RUN: {
      const std::unique_ptr<std::function<void()>> f(reinterpret_cast<std::function<void()>*>(l));
      (*f)();
      return 0;
    }
    case WM_APP_TRAY:
      switch (LOWORD(l)) {
        case NIN_BALLOONUSERCLICK:
          g_focus = g_notified;
          ShowMain();
          break;
        case NIN_SELECT:
        case NIN_KEYSELECT: ShowMain(); break;
        case WM_CONTEXTMENU: TrayMenu((short)LOWORD(w), (short)HIWORD(w)); break;
      }
      return 0;
    case WM_APP_SHOW:
      ShowMain();
      return 0;
    case WM_TIMER:
      if (w == kTickTimer) Tick();
      return 0;
    case WM_SIZE:
      if (g_ctl) {
        g_ctl->put_IsVisible(w != SIZE_MINIMIZED);
        RECT rc;
        GetClientRect(h, &rc);
        g_ctl->put_Bounds(rc);
      }
      return 0;
    case WM_MOVE:  // keeps the page's popups (a select's list) by the window
      if (g_ctl) g_ctl->NotifyParentWindowPositionChanged();
      return 0;
    case WM_SETFOCUS:
      if (g_ctl) g_ctl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
      return 0;
    case WM_GETMINMAXINFO: {
      const UINT dpi = GetDpiForWindow(h);
      RECT r{0, 0, Scale(kMinW, dpi), Scale(kMinH, dpi)};
      AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
      reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize = {r.right - r.left, r.bottom - r.top};
      return 0;
    }
    case WM_DPICHANGED: {
      const RECT* r = reinterpret_cast<const RECT*>(l);
      SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
      return 0;
    }
    case WM_CLOSE:
      HideMain();
      return 0;
    case WM_ENDSESSION:
      if (w) SavePlacement();
      return 0;
    case WM_DESTROY:
      KillTimer(h, kTickTimer);
      SavePlacement();
      StopView();
      Shell_NotifyIconW(NIM_DELETE, &g_nid);
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(h, m, w, l);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

  // --tray: started with Windows, so stay in the tray. For tests: --data <folder> keeps everything
  // there (starting with Windows too: autostart.txt), writes notifications to notified.txt and
  // links to opened.txt, and runs alongside a normal copy; with it, --feed-url <url> fetches the
  // numbers from a test server.
  int argc = 0;
  bool trayOnly = false;
  std::wstring feedUrl;
  if (LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc)) {
    for (int i = 1; i < argc; i++)
      if (wcscmp(argv[i], L"--tray") == 0) {
        trayOnly = true;
      } else if (wcscmp(argv[i], L"--data") == 0 && i + 1 < argc) {
        wchar_t full[MAX_PATH];
        if (GetFullPathNameW(argv[++i], MAX_PATH, full, nullptr)) g_dir = full;
        g_test = true;
      } else if (wcscmp(argv[i], L"--feed-url") == 0 && i + 1 < argc) {
        feedUrl = argv[++i];
      }
    LocalFree(argv);
  }
  if (g_test && !feedUrl.empty()) g_feedUrl = Utf8(feedUrl);

  // One copy at a time: a second start shows the first one's window.
  if (!g_test) {
    CreateMutexW(nullptr, FALSE, kMutex);
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
      if (HWND other = FindWindowW(kClass, nullptr)) {
        DWORD pid = 0;
        GetWindowThreadProcessId(other, &pid);
        AllowSetForegroundWindow(pid);
        PostMessageW(other, WM_APP_SHOW, 0, 0);
      }
      return 0;
    }
  }
  if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;

  if (g_dir.empty()) g_dir = DataDir();
  if (!g_dir.empty()) {
    g_cfg = core::LoadSettings(ReadAll(g_dir + L"\\settings.txt"));
    g_draws = core::LoadDraws(ReadAll(g_dir + L"\\draws.txt"));
  }
  g_saved = !g_draws.empty();
  g_draws = core::MergeDraws(core::LoadDraws(core::kBuiltinDraws), g_draws);  // the saved numbers win over the built-in ones
  g_words = &WordsFor(g_cfg.lang);

  g_iconBig = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
  g_iconSmall =
      (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
  WNDCLASSEXW wc{sizeof wc};
  wc.lpfnWndProc = WndProc;
  wc.hInstance = inst;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.hIcon = g_iconBig;
  wc.hIconSm = g_iconSmall;
  wc.hbrBackground = CreateSolidBrush(kBg);
  wc.lpszClassName = kClass;
  RegisterClassExW(&wc);

  // Centered in the primary monitor's work area, shrunk to fit it.
  const UINT dpi = GetDpiForSystem();
  RECT r{0, 0, Scale(kStartW, dpi), Scale(kStartH, dpi)};
  AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
  RECT work{0, 0, r.right - r.left, r.bottom - r.top};
  SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
  const int w = std::min<int>(r.right - r.left, work.right - work.left);
  const int h = std::min<int>(r.bottom - r.top, work.bottom - work.top);
  g_hwnd = CreateWindowExW(0, kClass, g_words->appName, WS_OVERLAPPEDWINDOW, work.left + (work.right - work.left - w) / 2,
                           work.top + (work.bottom - work.top - h) / 2, w, h, nullptr, nullptr, inst, nullptr);
  if (!g_hwnd) return 1;
  BOOL dark = TRUE;
  DwmSetWindowAttribute(g_hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark);
  COLORREF caption = kBg;  // Windows 11: the title bar takes the page's color; ignored on Windows 10
  DwmSetWindowAttribute(g_hwnd, 35 /* DWMWA_CAPTION_COLOR */, &caption, sizeof caption);

  // Where it was last closed (Windows pulls it onto a screen if that one is gone), still hidden.
  const std::string place = g_dir.empty() ? std::string() : ReadAll(g_dir + L"\\window.bin");
  WINDOWPLACEMENT wp{};
  if (place.size() == sizeof wp) std::memcpy(&wp, place.data(), sizeof wp);
  if (wp.length == sizeof wp) {
    g_showMax = wp.showCmd == SW_SHOWMAXIMIZED;
    wp.showCmd = SW_HIDE;
    wp.flags = 0;
    SetWindowPlacement(g_hwnd, &wp);
  }

  TrayAdd();
  if (!g_test && Autostart()) SetAutostart(true);  // follows the exe if it was moved
  SetTimer(g_hwnd, kTickTimer, kTickMs, nullptr);
  Tick();  // the first fetch, now
  if (!trayOnly || !g_cfg.notify) ShowMain();

  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0)) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  return (int)msg.wParam;
}
