# invoice-lottery — plan

A Windows app for Taiwan's uniform-invoice lottery (統一發票). It keeps the Ministry of Finance's
winning numbers up to date, checks receipts by their last 3 digits as they are typed, and keeps a
record of each term. Fetching, the schedule and notifications are in C++ (`src/main.cpp`,
`src/core.h`); the window is a WebView2 page (`src/ui.html`) that exists only while it is open.

## v0.1 (2026-12-17)

### Terms
- A term is the two months a receipt belongs to, written as the ROC year × 100 + its first month:
  `11509` is 115年 9–10月 (September–October 2026). Terms start in odd months.
- The draw is on the 25th of the month after the term ends (9–10月 → 11/25), weekends included;
  the numbers are out by about 13:30 Taiwan time (UTC+8, no daylight saving).
- The claim period runs from the 6th of the month after the draw for three months, to the 5th:
  9–10月 is claimed 115/12/6 – 116/3/5. The page shows it for each term, with the days left, and
  warns when a term's period hasn't started or is over.
- The term menu lists every term known, newest first, with its claim deadline. The newest is
  chosen when the window opens and when a clicked notification opens it.

### The numbers
- Source: the Ministry of Finance e-Tax portal's RSS, `https://invoice.etax.nat.gov.tw/invoice.xml`.
  It carries the six latest terms: each `<item>` has a title like `115年 09~10月` and a
  description with `特別獎：`, `特獎：` and `頭獎：` followed by the numbers (`增開六獎：` for terms
  that had one). `core::ParseFeed` reads the items whole or not at all: the Special and Grand
  Prize exactly one 8-digit number each, 1–5 First Prize numbers of 8 digits, 0–5 additional
  Sixth Prize numbers of 3 digits, and a title naming an odd first month followed by the next.
  The description may be CDATA or entity-escaped.
- `draws.txt` keeps every term seen, newest first, up to 48 terms (eight years); a fetched term
  replaces the kept one (a correction). The app comes with the six terms of 2026-12-17
  (`core::kBuiltinDraws`), so it works before it first gets online; saved numbers win over them.
- An unreadable feed (`parse`) or a failed fetch keeps the numbers known; the footer says what
  went wrong.

### When it fetches
- At start, then as `core::NextCheckAt` says, checked every 30 seconds (a timer, so a sleeping
  PC can't stall it):
  - nothing due: 12 hours after the last fetch (30 minutes if it failed), but no later than the
    next draw's time;
  - a draw that should be out (`core::DueTerm`) isn't in the feed yet: every 10 minutes for two
    days after the draw, then every 3 hours.
- **Check now** (footer) and the tray menu fetch at once, unless a fetch is running.
- One request each time, to the feed only; the user agent names `invoice-lottery/<version>`.

### Notifications and the tray
- The tray icon is there while the app runs; its tooltip names the newest term. Left click opens
  the window; right click: Open, Check for new numbers, Quit.
- **Tell me when new numbers are out** (on by default): closing the window hides it to the tray
  and closes the WebView2. The first time, a notification says the app is still there. When a
  fetch brings a term newer than any known, a notification gives its Special, Grand and First
  Prize numbers; clicking it opens the window on that term. There is none on the very first run
  (no `draws.txt` yet). Off: closing the window quits.
- **Start with Windows (in the tray)**: the Run key `InvoiceLottery` starts the exe with
  `--tray`. It needs the notification setting on, and turning that off removes it. The key is
  rewritten at start, so it follows the exe if it moved.
- One copy runs at a time: starting it again shows the running one's window.

### Checking receipts
- Type the last 3 digits (full-width digits count). At the third digit:
  - **No prize**: none of the First Prize numbers, Special Prize or Grand Prize (or additional
    Sixth Prize) ends with them, so no prize is possible. The receipt is counted and the digits
    are selected, so the next receipt's digits replace them. Deleting them (Backspace) takes the
    count back.
  - **At least a Sixth Prize (NT$200)**: they match a First Prize number's last 3 (or an
    additional Sixth Prize number).
  - **May have won**: they match the Special or Grand Prize's last 3; all 8 must match.
  In the last two, the first 5 digits are asked for next to the 3 already typed. Escape, Cancel,
  or Backspace in the empty field goes back.
- The whole number decides the prize (`prizeOf`): Special Prize (all 8 digits, NT$10,000,000),
  Grand Prize (all 8, NT$2,000,000), and against each First Prize number: all 8 First Prize
  NT$200,000, last 7 Second NT$40,000, last 6 Third NT$10,000, last 5 Fourth NT$4,000, last 4 Fifth
  NT$1,000, last 3 Sixth NT$200; an additional Sixth Prize is NT$200. A receipt wins its highest
  prize only.
- Pasting (or typing) 8 digits into the last-3 field checks the whole number at once; anything
  else in it ("AB-1234 5678") is dropped.
- A winner goes into the record; the same number again in the same term says it is recorded
  already and isn't counted twice. "Just checked" lists this term's last 12 receipts since the
  window opened.
- Typing digits anywhere in the window goes to the field being filled; Escape clears it.

### The record
- Per term: receipts checked, the winning numbers, the total won, and the claim deadline. Each
  winner shows its prize and amount, a **Claimed** tick, and × to remove it (a mistyped number).
  Clicking a term's line checks that term.
- **To claim** sums the winners not ticked, in terms whose claim period isn't over.
- **Clear this term** (click twice) empties a term's count and winners.
- Kept for the 24 newest terms, up to 50 winners each, in `settings.txt`'s `history`:
  `<term>:<count>:<number>[+],...` joined by `;` (`+`: claimed).

### Settings and files
- `%LOCALAPPDATA%\InvoiceLottery`: `settings.txt` (`lang`, `notify`, `trayTip`, `history`),
  `draws.txt`, `window.bin` (the window's place), `EBWebView\` (WebView2's cache).
- Language: Same as Windows (the top of the preferred-languages list: Traditional Chinese for
  zh-TW, zh-HK, zh-MO, zh-Hant; English otherwise), English, or 繁體中文.
- **Official notice** opens the Ministry's page for the term in the browser.

### For tests
- `--data <folder>` keeps everything there and runs alongside a normal copy. Under it,
  notifications are also written to `notified.txt` (title, text, shown/failed), links go to
  `opened.txt` instead of the browser, and starting with Windows is `autostart.txt` instead of the
  Run key.
- `--feed-url <url>` (with `--data`) fetches the numbers from a test server.
- `--tray` starts hidden in the tray (as the Run key does); with notifications off it shows the
  window anyway.

### Messages between the page and main.cpp
Page → C++ (strings):
- `ready` — the page is up: C++ answers `boot`, `draws` and maybe `focus`.
- `lang:<auto|en|zh-TW>`
- `set:history=<record>` — characters checked by `core::IsHistory`.
- `notify:<0|1>`, `autostart:<0|1>` — C++ answers `boot`.
- `check` — fetch now.
- `open:<term>` — the Ministry's page for the term.
- `quit`

C++ → page (JSON):
- `{t:'boot', ui, version, settings:{lang, notify, history}, autostart, test}`
- `{t:'draws', draws:[{term, special, grand, first:[...], extra:[...]}], fetching, lastStart, lastEnd, ok, error, due, next}`
  — times in ms since 1970; `error` is a code (`timeout`, `dns`, `connect`, `tls`, `http:<n>`,
  `net:<n>`, `parse`, `badurl`) the page words as `e_<code>`; `due` is the term that should be
  out by now.
- `{t:'focus', term}` — show this term (a clicked notification).
- `{t:'toast', key}` — a word key to show as an error (`autostartFail`).
