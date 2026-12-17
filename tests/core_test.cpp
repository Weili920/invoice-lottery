// Tests of src/core.h. Run from the repo root: powershell -ExecutionPolicy Bypass -File build.ps1 -Test
#define _CRT_SECURE_NO_WARNINGS
#include <cstdio>

#include "core.h"

static int g_fail = 0, g_pass = 0;

#define CHECK(...)                                                      \
  do {                                                                  \
    if (__VA_ARGS__) {                                                  \
      g_pass++;                                                         \
    } else {                                                            \
      g_fail++;                                                         \
      std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); \
    }                                                                   \
  } while (0)

using namespace core;

static std::string J(std::string_view s) {
  std::string o;
  Json(o, s);
  return o;
}

static std::string ReadFile(const char* path) {
  std::string s;
  if (FILE* f = std::fopen(path, "rb")) {
    char buf[4096];
    for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) s.append(buf, n);
    std::fclose(f);
  }
  return s;
}

// ms since 1970 of a UTC time.
static long long Utc(int y, int mo, int d, int h = 0, int mi = 0) { return DaysFromCivil(y, mo, d) * kDay + h * kHour + mi * kMinute; }
// ms since 1970 of a Taiwan time.
static long long Tw(int y, int mo, int d, int h = 0, int mi = 0) { return Utc(y, mo, d, h, mi) - kTaiwan; }

int main() {
  // helpers
  CHECK(J("a\"b\\c\n\x01") == "\"a\\\"b\\\\c\\n\\u0001\"");
  CHECK(J("特別獎") == "\"特別獎\"");
  CHECK(Trim("  x \r\n") == "x");
  CHECK(Lines("a\nb").size() == 2 && Lines("").empty());
  CHECK(Split("a,,b", ',').size() == 3 && Split("", ',').size() == 1);
  CHECK(ParseInt("0", 0, 60) == 0 && ParseInt("09", 0, 60) == 9 && ParseInt("61", 0, 60) == -1 && ParseInt("", 0, 9) == -1);
  CHECK(ParseInt("-1", -5, 5) == -1 && ParseInt("1234567", 0, 9999999) == -1);
  CHECK(ParseMs("0") == 0 && ParseMs("1797465600000") == 1797465600000LL && ParseMs("12a") == -1 && ParseMs("") == -1);
  CHECK(AllDigits("01234567", 8) && !AllDigits("0123456", 8) && !AllDigits("0123456a", 8));
  CHECK(Fill("{1} and {2}, {1}", {"a", "b"}) == "a and b, a");
  CHECK(Fill("{1}", {"{1}{1}"}) == "{1}{1}");  // what goes in isn't replaced again
  CHECK(Fill("x {3}", {"a"}) == "x {3}");

  // terms
  CHECK(IsTerm(11509) && IsTerm(11501) && IsTerm(11511) && !IsTerm(11510) && !IsTerm(11513) && !IsTerm(11500) && !IsTerm(9909));
  CHECK(NextTerm(11509) == 11511 && NextTerm(11511) == 11601 && PrevTerm(11601) == 11511 && PrevTerm(11503) == 11501);
  CHECK(TermLabel(11509, true) == "115年 9–10月" && TermLabel(11501, true) == "115年 1–2月");
  CHECK(TermLabel(11511, false) == "Nov–Dec 2026" && TermLabel(11601, false) == "Jan–Feb 2027");

  // dates
  CHECK(DaysFromCivil(1970, 1, 1) == 0 && DaysFromCivil(2000, 3, 1) == 11017 && DaysFromCivil(1969, 12, 31) == -1);
  {
    bool ok = true;
    for (long long z = -800; z < 40000 && ok; z += 7) {
      const Date d = CivilFromDays(z);
      ok = DaysFromCivil(d.y, d.m, d.d) == z;
    }
    CHECK(ok);
    const Date d = CivilFromDays(DaysFromCivil(2028, 2, 29));
    CHECK(d.y == 2028 && d.m == 2 && d.d == 29);
  }

  // draw times: the 25th two months after a term starts, 13:30 in Taiwan (05:30 UTC)
  CHECK(DrawTimeMs(11509) == Utc(2026, 11, 25, 5, 30));
  CHECK(DrawTimeMs(11511) == Utc(2027, 1, 25, 5, 30));
  CHECK(DrawTimeMs(11501) == Tw(2026, 3, 25, 13, 30));
  CHECK(DrawTimeMs(11411) == Tw(2026, 1, 25, 13, 30));

  // the term due: drawn by then
  CHECK(DueTerm(Tw(2026, 11, 25, 13, 29)) == 11507);
  CHECK(DueTerm(Tw(2026, 11, 25, 13, 30)) == 11509);
  CHECK(DueTerm(Tw(2026, 11, 25, 0, 0)) == 11507);   // Taiwan's day, not UTC's
  CHECK(DueTerm(Tw(2026, 11, 24, 23, 59)) == 11507);
  CHECK(DueTerm(Tw(2026, 12, 17, 9, 0)) == 11509);
  CHECK(DueTerm(Tw(2026, 12, 31, 23, 59)) == 11509);
  CHECK(DueTerm(Tw(2027, 1, 10)) == 11509);
  CHECK(DueTerm(Tw(2027, 1, 25, 14, 0)) == 11511);
  CHECK(DueTerm(Tw(2027, 2, 28)) == 11511);
  CHECK(DueTerm(Tw(2027, 3, 25, 13, 30)) == 11601);
  CHECK(DueTerm(Tw(2027, 3, 1)) == 11511);
  {
    bool ok = true;  // every day for ten years: the due term is drawn, and the next one isn't
    for (long long t = Utc(2026, 1, 1); t < Utc(2036, 1, 1) && ok; t += 7 * kHour) {
      const int d = DueTerm(t);
      ok = IsTerm(d) && DrawTimeMs(d) <= t && DrawTimeMs(NextTerm(d)) > t;
    }
    CHECK(ok);
  }

  // when to fetch next
  {
    const long long now = Tw(2026, 12, 17, 9, 0), last = now - kHour;
    CHECK(NextCheckAt(now, 0, true, 11509) == now);
    CHECK(NextCheckAt(now, last, true, 11509) == last + 12 * kHour);
    CHECK(NextCheckAt(now, last, false, 11509) == last + 30 * kMinute);
    CHECK(NextCheckAt(now, last, true, 11507) == last + 3 * kHour);  // 11509 has been out for weeks and isn't known yet
    const long long before = Tw(2027, 1, 25, 12, 0);
    CHECK(NextCheckAt(before, before - kHour, true, 11509) == DrawTimeMs(11511));  // the draw comes before 12 hours pass
    const long long after = Tw(2027, 1, 25, 13, 40);
    CHECK(NextCheckAt(after, before, true, 11509) == before + 10 * kMinute);
    CHECK(NextCheckAt(after, after - kMinute, true, 11509) == after + 9 * kMinute);
    CHECK(NextCheckAt(after, after - kMinute, true, 11511) == after - kMinute + 12 * kHour);
    const long long late = Tw(2027, 1, 28, 12, 0);  // three days on, still not in the feed
    CHECK(NextCheckAt(late, late - kHour, true, 11509) == late - kHour + 3 * kHour);
  }

  // reading the feed
  CHECK(TitleTerm("<![CDATA[115年 09~10月]]>") == 11509);
  CHECK(TitleTerm("115年1-2月") == 11501 && TitleTerm("114年 11~12月") == 11411);
  CHECK(TitleTerm("115年 10~11月") == 0 && TitleTerm("115年 09~11月") == 0 && TitleTerm("統一發票") == 0 && TitleTerm("") == 0);
  CHECK(TitleTerm("99年 01~02月") == 0);
  CHECK(NumbersAfter("<p>頭獎：02096005、28745017、76740352</p>", "頭獎") ==
        std::vector<std::string>{"02096005", "28745017", "76740352"});
  CHECK(NumbersAfter("頭獎號碼相同者<p>頭獎： 1 , 2</p>", "頭獎") == std::vector<std::string>{"1", "2"});
  CHECK(NumbersAfter("<p>特別獎：97606522</p><p>特獎：76160702</p>", "特獎") == std::vector<std::string>{"76160702"});
  CHECK(NumbersAfter("特別獎：97606522 特獎：76160702", "特別獎") == std::vector<std::string>{"97606522"});
  CHECK(NumbersAfter("<p>六獎：</p>", "六獎").empty() && NumbersAfter("", "頭獎").empty());

  const std::string feed = ReadFile("tests/feed.xml");
  CHECK(!feed.empty());
  const auto fromFeed = ParseFeed(feed);
  CHECK(fromFeed.size() == 6);
  CHECK(!fromFeed.empty() && fromFeed[0].term == 11509 && fromFeed[0].special == "97606522" && fromFeed[0].grand == "76160702" &&
        fromFeed[0].first == std::vector<std::string>{"02096005", "28745017", "76740352"} && fromFeed[0].extra.empty());
  CHECK(fromFeed.size() == 6 && fromFeed[5].term == 11411 && fromFeed[5].grand == "00507588");
  const auto builtin = LoadDraws(kBuiltinDraws);
  CHECK(builtin.size() == 6 && builtin == fromFeed);  // kBuiltinDraws is that feed

  const std::string escaped =
      "<rss><channel><title>x</title><item><title>113年 01~02月</title><description>&lt;p&gt;特別獎：12345678&lt;/p&gt;"
      "&lt;p&gt;特獎：87654321&lt;/p&gt;&lt;p&gt;頭獎：11111111、22222222、33333333&lt;/p&gt;&lt;p&gt;增開六獎：123、456&lt;/p&gt;"
      "</description></item>"
      "<item><title>113年 03~04月</title><description>特別獎：1234567 特獎：87654321 頭獎：11111111</description></item>"
      "<item><title>112年 11~12月</title><description>特別獎：12345678 特獎：87654321 頭獎：11111111</description></item>"
      "<item><title>112年 11~12月</title><description>特別獎：99999999 特獎：87654321 頭獎：11111111</description></item>"
      "<item><title>112年 09~10月</title><description>特別獎：12345678 頭獎：11111111</description></item>"
      "<item><title>112年 07~08月</title><description>特別獎：12345678 特獎：87654321 頭獎：11111111";
  const auto e = ParseFeed(escaped);
  CHECK(e.size() == 2);
  CHECK(e.size() == 2 && e[0].term == 11301 && e[0].extra == std::vector<std::string>{"123", "456"} && e[0].first.size() == 3);
  CHECK(e.size() == 2 && e[1].term == 11211 && e[1].special == "12345678");  // the first of a repeated term
  CHECK(ParseFeed("").empty() && ParseFeed("<html>error</html>").empty());

  // draws.txt
  CHECK(SaveDraws(builtin) == kBuiltinDraws);
  CHECK(LoadDraws(SaveDraws(e)) == e);
  CHECK(SaveDraws(e).find("11301 12345678 87654321 11111111,22222222,33333333 123,456\n") == 0);
  CHECK(LoadDraws("11509 97606522 76160702 02096005 -\nbad line\n11510 97606522 76160702 02096005 -\n"
                  "11507 9760652 76160702 02096005 -\n11505 97606522 76160702 02096005 12\n")
            .size() == 1);
  {
    const auto v = LoadDraws("11501 12345678 87654321 11111111 -\r\n11505 12345678 87654321 11111111 -\r\n11501 99999999 87654321 11111111 -\r\n");
    CHECK(v.size() == 2 && v[0].term == 11505 && v[1].special == "12345678");
  }
  {
    Draw fix = builtin[0];
    fix.grand = "00000000";
    Draw added = builtin[0];
    added.term = 11511;
    const auto m = MergeDraws(builtin, {added, fix});
    CHECK(m.size() == 7 && m[0].term == 11511 && m[1].term == 11509 && m[1].grand == "00000000" && m[6].term == 11411);
    CHECK(MergeDraws(builtin, {}) == builtin && MergeDraws({}, builtin) == builtin);
    CHECK(Latest(m) == 11511 && Latest({}) == 0);
    std::vector<Draw> many;
    for (int t = 10001, i = 0; i < 60; i++, t = NextTerm(t)) {
      Draw d = builtin[0];
      d.term = t;
      many.push_back(d);
    }
    const auto capped = MergeDraws({}, many);
    CHECK(capped.size() == kMaxDraws && capped[0].term == many.back().term);
  }
  CHECK(DrawsJson({}) == "[]");
  CHECK(DrawsJson({e[0]}) ==
        "[{\"term\":11301,\"special\":\"12345678\",\"grand\":\"87654321\",\"first\":[\"11111111\",\"22222222\",\"33333333\"],"
        "\"extra\":[\"123\",\"456\"]}]");

  // settings.txt
  CHECK(IsHistory("") && IsHistory("11509:12:02096005+,28745017;11507:3:") && !IsHistory("11509:a") &&
        !IsHistory(std::string(kMaxHistory + 1, '1')));
  {
    Settings s;
    CHECK(s.lang == "auto" && s.notify && !s.trayTip && s.history.empty());
    CHECK(SetValue(s, "lang", "zh-TW") && s.lang == "zh-TW");
    CHECK(SetValue(s, "lang", "fr") && s.lang == "auto");
    CHECK(SetValue(s, "notify", "0") && !s.notify && !SetValue(s, "notify", "yes") && !s.notify);
    CHECK(SetValue(s, " trayTip ", " 1 ") && s.trayTip);
    CHECK(SetValue(s, "history", "11509:1:02096005") && s.history == "11509:1:02096005");
    CHECK(!SetValue(s, "history", "<x>") && s.history == "11509:1:02096005");
    CHECK(!SetValue(s, "other", "1"));
    const Settings t = LoadSettings(SaveSettings(s));
    CHECK(t.lang == s.lang && t.notify == s.notify && t.trayTip == s.trayTip && t.history == s.history);
    CHECK(SaveSettings(s) == "lang=auto\nnotify=0\ntrayTip=1\nhistory=11509:1:02096005\n");
    CHECK(SettingsJson(s) == "{\"lang\":\"auto\",\"notify\":false,\"history\":\"11509:1:02096005\"}");
    const Settings u = LoadSettings("notify=0\r\nunknown=1\r\nhistory=bad!\r\nlang=en\r\n");
    CHECK(!u.notify && u.lang == "en" && u.history.empty());
  }
  CHECK(TermUrl(11509) == "https://www.etax.nat.gov.tw/etw-main/ETW183W2_11509");

  std::printf("%d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
