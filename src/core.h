// Invoice Lottery's logic that needs no Windows: reading the Ministry of Finance's feed of winning
// numbers, draws.txt, when to check the feed, settings.txt and the JSON the page gets.
// tests/core_test.cpp checks it; keep anything testable here, away from main.cpp.
#pragma once
#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

namespace core {

inline bool IsWs(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
inline bool IsDigit(char c) { return c >= '0' && c <= '9'; }

inline std::string_view Trim(std::string_view s) {
  while (!s.empty() && IsWs(s.front())) s.remove_prefix(1);
  while (!s.empty() && IsWs(s.back())) s.remove_suffix(1);
  return s;
}

inline std::vector<std::string_view> Lines(std::string_view s) {
  std::vector<std::string_view> v;
  while (!s.empty()) {
    const size_t nl = s.find('\n');
    v.push_back(s.substr(0, nl));
    if (nl == std::string_view::npos) break;
    s.remove_prefix(nl + 1);
  }
  return v;
}

inline std::vector<std::string_view> Split(std::string_view s, char sep) {
  std::vector<std::string_view> v;
  for (;;) {
    const size_t at = s.find(sep);
    v.push_back(s.substr(0, at));
    if (at == std::string_view::npos) return v;
    s.remove_prefix(at + 1);
  }
}

// Appends `s` as a JSON string. Bytes that aren't UTF-8 pass as they are; control characters
// are escaped.
inline void Json(std::string& o, std::string_view s) {
  static const char hex[] = "0123456789abcdef";
  o += '"';
  for (const char ch : s) {
    const unsigned char c = (unsigned char)ch;
    if (c == '"' || c == '\\') {
      o += '\\';
      o += ch;
    } else if (c == '\n') {
      o += "\\n";
    } else if (c == '\r') {
      o += "\\r";
    } else if (c == '\t') {
      o += "\\t";
    } else if (c < 0x20) {
      o += "\\u00";
      o += hex[c >> 4];
      o += hex[c & 15];
    } else {
      o += ch;
    }
  }
  o += '"';
}

// A whole number from `lo` to `hi` written in plain digits (no sign, at most 6 digits), or -1.
inline int ParseInt(std::string_view v, int lo, int hi) {
  if (v.empty() || v.size() > 6) return -1;
  int n = 0;
  for (const char c : v) {
    if (!IsDigit(c)) return -1;
    n = n * 10 + (c - '0');
  }
  return n >= lo && n <= hi ? n : -1;
}

// A number of ms written in plain digits (at most 15), or -1.
inline long long ParseMs(std::string_view v) {
  if (v.empty() || v.size() > 15) return -1;
  long long n = 0;
  for (const char c : v) {
    if (!IsDigit(c)) return -1;
    n = n * 10 + (c - '0');
  }
  return n;
}

inline bool AllDigits(std::string_view s, size_t n) {
  return s.size() == n && std::all_of(s.begin(), s.end(), IsDigit);
}

// `pattern` with {1}, {2}... replaced by `args`.
inline std::string Fill(std::string_view pattern, std::initializer_list<std::string> args) {
  std::string s(pattern);
  int i = 0;
  for (const auto& a : args) {
    const std::string key = "{" + std::to_string(++i) + "}";
    for (size_t at = 0; (at = s.find(key, at)) != std::string::npos; at += a.size()) s.replace(at, key.size(), a);
  }
  return s;
}

// ---------- terms and dates ----------
// A term is the two months an invoice belongs to, written as the ROC year * 100 + its first month,
// which is odd: 11509 is 115年 9–10月, September and October 2026.
inline bool IsTerm(int t) {
  const int y = t / 100, m = t % 100;
  return y >= 100 && y <= 299 && m >= 1 && m <= 11 && m % 2 == 1;
}
inline int NextTerm(int t) { return t % 100 == 11 ? (t / 100 + 1) * 100 + 1 : t + 2; }
inline int PrevTerm(int t) { return t % 100 == 1 ? (t / 100 - 1) * 100 + 11 : t - 2; }

// Days since 1970-01-01 of a Gregorian date, and back (Howard Hinnant's civil-date algorithms).
inline long long DaysFromCivil(int y, int m, int d) {
  y -= m <= 2;
  const long long era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (153 * (unsigned)(m + (m > 2 ? -3 : 9)) + 2) / 5 + (unsigned)d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + (long long)doe - 719468;
}
struct Date {
  int y, m, d;
};
inline Date CivilFromDays(long long z) {
  z += 719468;
  const long long era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = (unsigned)(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const long long y = (long long)yoe + era * 400;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  const unsigned d = doy - (153 * mp + 2) / 5 + 1;
  const unsigned m = mp < 10 ? mp + 3 : mp - 9;
  return {(int)(y + (m <= 2)), (int)m, (int)d};
}

constexpr long long kMinute = 60000, kHour = 60 * kMinute, kDay = 24 * kHour;
constexpr long long kTaiwan = 8 * kHour;  // Taiwan time is UTC+8 all year
constexpr int kDrawDay = 25;              // every odd month's 25th, weekends too
constexpr long long kDrawAt = 13 * kHour + 30 * kMinute;  // the numbers are out by about 13:30

// When a term's numbers come out (ms since 1970, UTC): the 25th of the month after it ends, at
// 13:30 Taiwan time. 11509 (September–October 2026): 2026-11-25.
inline long long DrawTimeMs(int term) {
  int y = term / 100 + 1911, m = term % 100 + 2;
  if (m > 12) {
    m -= 12;
    y++;
  }
  return DaysFromCivil(y, m, kDrawDay) * kDay + kDrawAt - kTaiwan;
}

// The latest term whose numbers are out at `nowMs`.
inline int DueTerm(long long nowMs) {
  const long long tw = nowMs + kTaiwan;
  const Date d = CivilFromDays(tw >= 0 ? tw / kDay : (tw - kDay + 1) / kDay);
  int y = d.y, m = d.m - (d.m % 2 == 0);  // the odd month: a draw month
  int start = m - 2;                       // the term drawn in it
  if (start < 1) {
    start += 12;
    y--;
  }
  const int t = (y - 1911) * 100 + start;
  return DrawTimeMs(t) <= nowMs ? t : PrevTerm(t);
}

// When to fetch the feed next (ms since 1970). `last`: when the last fetch started (0: not yet),
// `ok`: whether it worked, `latest`: the newest term known. A draw that should be out but isn't in
// the feed yet is asked for every 10 minutes for two days, then every 3 hours; otherwise twice a
// day, and at the next draw's time.
constexpr long long kEvery = 12 * kHour;
constexpr long long kRetry = 30 * kMinute;
constexpr long long kAwaitEvery = 10 * kMinute;
constexpr long long kLateEvery = 3 * kHour;
constexpr long long kLateAfter = 2 * kDay;
inline long long NextCheckAt(long long nowMs, long long last, bool ok, int latest) {
  if (last <= 0) return nowMs;
  const int due = DueTerm(nowMs);
  if (due > latest) return last + (nowMs - DrawTimeMs(due) < kLateAfter ? kAwaitEvery : kLateEvery);
  return std::min(last + (ok ? kEvery : kRetry), DrawTimeMs(NextTerm(due)));
}

// "115年 9–10月" or "Sep–Oct 2026", for notifications and the tray.
inline std::string TermLabel(int term, bool zh) {
  const int y = term / 100, m = term % 100;
  if (zh) return std::to_string(y) + "年 " + std::to_string(m) + "–" + std::to_string(m + 1) + "月";
  static const char* const kMon[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  return std::string(kMon[(m - 1) % 12]) + "–" + kMon[m % 12] + " " + std::to_string(y + 1911);
}

// ---------- the feed ----------
// One term's winning numbers.
struct Draw {
  int term = 0;
  std::string special, grand;      // 特別獎, 特獎: 8 digits each
  std::vector<std::string> first;  // 頭獎: 8 digits each, usually three
  std::vector<std::string> extra;  // 增開六獎: 3 digits each; older terms only
  bool operator==(const Draw&) const = default;
};
constexpr size_t kMaxFirst = 5, kMaxExtra = 5;

inline bool Valid(const Draw& d) {
  if (!IsTerm(d.term) || !AllDigits(d.special, 8) || !AllDigits(d.grand, 8)) return false;
  if (d.first.empty() || d.first.size() > kMaxFirst || d.extra.size() > kMaxExtra) return false;
  for (const auto& n : d.first)
    if (!AllDigits(n, 8)) return false;
  for (const auto& n : d.extra)
    if (!AllDigits(n, 3)) return false;
  return true;
}

inline std::vector<std::string_view> DigitRuns(std::string_view s) {
  std::vector<std::string_view> v;
  for (size_t i = 0; i < s.size();) {
    if (!IsDigit(s[i])) {
      i++;
      continue;
    }
    const size_t a = i;
    while (i < s.size() && IsDigit(s[i])) i++;
    v.push_back(s.substr(a, i - a));
  }
  return v;
}

// The term an item's title names ("115年 09~10月"), or 0.
inline int TitleTerm(std::string_view title) {
  const auto runs = DigitRuns(title);
  if (runs.size() < 2) return 0;
  const int y = ParseInt(runs[0], 100, 299), m = ParseInt(runs[1], 1, 11);
  if (y < 0 || m < 0 || m % 2 == 0) return 0;
  if (runs.size() >= 3 && ParseInt(runs[2], 1, 12) != m + 1) return 0;
  return y * 100 + m;
}

// The numbers right after `label` ("頭獎：02096005、28745017、76740352"): digit runs separated by
// spaces, commas, 、，：, up to anything else (the end of the paragraph). The first occurrence of
// the label that has numbers counts.
inline std::vector<std::string> NumbersAfter(std::string_view s, std::string_view label) {
  for (size_t at = 0; (at = s.find(label, at)) != std::string_view::npos;) {
    at += label.size();
    std::vector<std::string> v;
    size_t i = at;
    while (i < s.size()) {
      const std::string_view rest = s.substr(i);
      if (IsDigit(s[i])) {
        const size_t a = i;
        while (i < s.size() && IsDigit(s[i])) i++;
        v.emplace_back(s.substr(a, i - a));
      } else if (s[i] == ' ' || s[i] == ',' || s[i] == ':' || s[i] == '\t') {
        i++;
      } else if (rest.starts_with("、") || rest.starts_with("，") || rest.starts_with("：") || rest.starts_with("\xC2\xA0")) {
        i += rest.starts_with("\xC2\xA0") ? 2 : 3;
      } else if (rest.starts_with("&nbsp;")) {
        i += 6;
      } else {
        break;
      }
    }
    if (!v.empty()) return v;
  }
  return {};
}

inline std::string_view Between(std::string_view s, std::string_view open, std::string_view close) {
  const size_t a = s.find(open);
  if (a == std::string_view::npos) return {};
  const size_t b = s.find(close, a + open.size());
  return b == std::string_view::npos ? std::string_view() : s.substr(a + open.size(), b - a - open.size());
}

// One <item> of the feed, or a Draw with term 0 if it isn't a whole, sensible one.
inline Draw ParseItem(std::string_view item) {
  Draw d;
  const std::string_view desc = Between(item, "<description>", "</description>");
  const auto special = NumbersAfter(desc, "特別獎"), grand = NumbersAfter(desc, "特獎");
  d.first = NumbersAfter(desc, "頭獎");
  d.extra = NumbersAfter(desc, "增開六獎");
  if (special.size() == 1) d.special = special[0];
  if (grand.size() == 1) d.grand = grand[0];
  d.term = TitleTerm(Between(item, "<title>", "</title>"));
  if (!Valid(d)) d.term = 0;
  return d;
}

// The feed (https://invoice.etax.nat.gov.tw/invoice.xml, RSS): every whole item, newest term
// first. Items it can't read are left out; empty if none can be read.
inline std::vector<Draw> ParseFeed(std::string_view xml) {
  std::vector<Draw> v;
  for (size_t at = 0; (at = xml.find("<item", at)) != std::string_view::npos;) {
    const size_t end = xml.find("</item>", at);
    if (end == std::string_view::npos) break;
    Draw d = ParseItem(xml.substr(at, end - at));
    if (d.term && std::none_of(v.begin(), v.end(), [&](const Draw& x) { return x.term == d.term; })) v.push_back(std::move(d));
    at = end;
  }
  std::sort(v.begin(), v.end(), [](const Draw& a, const Draw& b) { return a.term > b.term; });
  return v;
}

// ---------- draws.txt ----------
// The terms known: one line each, newest first, "<term> <special> <grand> <first,first,...> <extra,...|->".
constexpr size_t kMaxDraws = 48;  // eight years

inline std::vector<Draw> LoadDraws(std::string_view text) {
  std::vector<Draw> v;
  for (auto line : Lines(text)) {
    const auto f = Split(Trim(line), ' ');
    if (f.size() != 5) continue;
    Draw d;
    d.term = ParseInt(f[0], 0, 99999);
    d.special = std::string(f[1]);
    d.grand = std::string(f[2]);
    for (auto n : Split(f[3], ',')) d.first.emplace_back(n);
    if (f[4] != "-")
      for (auto n : Split(f[4], ',')) d.extra.emplace_back(n);
    if (Valid(d) && std::none_of(v.begin(), v.end(), [&](const Draw& x) { return x.term == d.term; })) v.push_back(std::move(d));
  }
  std::sort(v.begin(), v.end(), [](const Draw& a, const Draw& b) { return a.term > b.term; });
  if (v.size() > kMaxDraws) v.resize(kMaxDraws);
  return v;
}

inline std::string Join(const std::vector<std::string>& v, std::string_view sep) {
  std::string s;
  for (size_t i = 0; i < v.size(); i++) {
    if (i) s += sep;
    s += v[i];
  }
  return s;
}

inline std::string SaveDraws(const std::vector<Draw>& v) {
  std::string s;
  for (const Draw& d : v)
    s += std::to_string(d.term) + ' ' + d.special + ' ' + d.grand + ' ' + Join(d.first, ",") + ' ' +
         (d.extra.empty() ? std::string("-") : Join(d.extra, ",")) + '\n';
  return s;
}

// `known` with `fresh` added: a term in both takes fresh's numbers (a correction). Newest first.
inline std::vector<Draw> MergeDraws(const std::vector<Draw>& known, const std::vector<Draw>& fresh) {
  std::vector<Draw> v = fresh;
  for (const Draw& d : known)
    if (std::none_of(v.begin(), v.end(), [&](const Draw& x) { return x.term == d.term; })) v.push_back(d);
  std::sort(v.begin(), v.end(), [](const Draw& a, const Draw& b) { return a.term > b.term; });
  if (v.size() > kMaxDraws) v.resize(kMaxDraws);
  return v;
}

inline int Latest(const std::vector<Draw>& v) { return v.empty() ? 0 : v.front().term; }

// The numbers this version of the app comes with, from the feed on 2026-12-17: the app has them
// before it first gets online.
constexpr char kBuiltinDraws[] =
    "11509 97606522 76160702 02096005,28745017,76740352 -\n"
    "11507 89996565 91098182 54348835,44991397,06595111 -\n"
    "11505 38548029 10138845 24121106,28589937,83663333 -\n"
    "11503 19531471 85941329 07225810,20231230,83518781 -\n"
    "11501 87510041 32220522 21677046,44662410,31262513 -\n"
    "11411 97023797 00507588 92377231,05232592,78125249 -\n";

inline std::string DrawsJson(const std::vector<Draw>& v) {
  std::string o = "[";
  for (size_t i = 0; i < v.size(); i++) {
    const Draw& d = v[i];
    if (i) o += ',';
    o += "{\"term\":" + std::to_string(d.term) + ",\"special\":";
    Json(o, d.special);
    o += ",\"grand\":";
    Json(o, d.grand);
    o += ",\"first\":[";
    for (size_t j = 0; j < d.first.size(); j++) {
      if (j) o += ',';
      Json(o, d.first[j]);
    }
    o += "],\"extra\":[";
    for (size_t j = 0; j < d.extra.size(); j++) {
      if (j) o += ',';
      Json(o, d.extra[j]);
    }
    o += "]}";
  }
  return o + "]";
}

// ---------- settings.txt ----------
// The page's record of checked invoices (ui.html's historyString): terms "<term>:<count>:<wins>"
// separated by ';', wins "<8 digits>[+]" separated by ','. C++ only checks the characters.
constexpr size_t kMaxHistory = 16384;
inline bool IsHistory(std::string_view v) {
  if (v.size() > kMaxHistory) return false;
  for (const char c : v)
    if (!IsDigit(c) && c != ':' && c != ';' && c != ',' && c != '+') return false;
  return true;
}

// key=value lines. Unknown keys are ignored, so an older app reads a newer file.
// A new setting: add it to Settings, SetValue, SaveSettings and SettingsJson (and the page).
struct Settings {
  std::string lang = "auto";  // auto (follow Windows), en or zh-TW
  bool notify = true;         // tell the user when a term's numbers are out; closing the window keeps the app in the tray
  bool trayTip = false;       // the "still in the tray" notification was shown once
  std::string history;        // IsHistory
};

// Sets one setting from its key and text; false (and nothing changed) if either isn't right.
inline bool SetValue(Settings& s, std::string_view k, std::string_view v) {
  k = Trim(k);
  v = Trim(v);
  if (k == "lang") {
    s.lang = v == "en" || v == "zh-TW" ? std::string(v) : "auto";
    return true;
  }
  if (k == "notify" || k == "trayTip") {
    if (v != "0" && v != "1") return false;
    (k == "notify" ? s.notify : s.trayTip) = v == "1";
    return true;
  }
  if (k == "history") {
    if (!IsHistory(v)) return false;
    s.history = std::string(v);
    return true;
  }
  return false;
}

inline Settings LoadSettings(std::string_view text) {
  Settings s;
  for (auto line : Lines(text)) {
    const size_t eq = line.find('=');
    if (eq != std::string_view::npos) SetValue(s, line.substr(0, eq), line.substr(eq + 1));
  }
  return s;
}

inline std::string SaveSettings(const Settings& s) {
  return "lang=" + s.lang + "\nnotify=" + (s.notify ? "1" : "0") + "\ntrayTip=" + (s.trayTip ? "1" : "0") +
         "\nhistory=" + s.history + "\n";
}

// The settings as the page gets them.
inline std::string SettingsJson(const Settings& s) {
  std::string o = "{\"lang\":";
  Json(o, s.lang);
  o += std::string(",\"notify\":") + (s.notify ? "true" : "false") + ",\"history\":";
  Json(o, s.history);
  return o + "}";
}

// The Ministry of Finance's page for a term's numbers and prize rules.
inline std::string TermUrl(int term) { return "https://www.etax.nat.gov.tw/etw-main/ETW183W2_" + std::to_string(term); }

}  // namespace core
