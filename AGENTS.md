# AGENTS.md

Project notes for coding agents. The full notes (in Traditional Chinese) are in [CLAUDE.md](CLAUDE.md);
the shared rules for every project here are in the parent folder's `CLAUDE.md`, and the rules for
parallel Codex/Claude work in `../.automation/README.md`.

- A C++ Win32 + WebView2 tray app: `build.ps1` -> `out\invoice-lottery.exe`; `build.ps1 -Test` runs `tests/core_test.cpp`.
- `src/core.h` (no Windows API): terms (ROC year × 100 + first month: 11509 = Sep–Oct 2026), draw
  times in Taiwan time (`DrawTimeMs`, `DueTerm`), the fetch schedule (`NextCheckAt`), the Ministry
  of Finance RSS parser (`ParseFeed`), `draws.txt`, the built-in numbers (`kBuiltinDraws`, which the
  tests compare with `tests/feed.xml`) and `settings.txt`.
- `src/main.cpp`: window, tray, WinHTTP fetch on a thread, notifications, start with Windows. The
  WebView2 exists only while the window is open, so scheduling and notifying stay in C++.
- `src/ui.html` is the whole window; its pure section (`quickCheck`, `prizeOf`, `claimRange`,
  `parseHistory`...) is tested by `node tests/core.test.js`.
- Every word is in `WORDS.en` and `WORDS['zh-TW']` (page) and `kEnglish` / `kChinese` (main.cpp);
  error codes sent to the page need an `e_<code>` word.
- UI language: English and Traditional Chinese, following Windows, switchable.
- Real-exe tests: `--data <folder>` (notifications also logged to notified.txt, links to opened.txt
  instead of the browser, autostart.txt instead of the Run key), `--feed-url <url>`, remote debugging. With
  notifications on, WM_CLOSE only hides to the tray: quit from the tray or `send('quit')`.
