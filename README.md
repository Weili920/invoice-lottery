# invoice-lottery

A small Windows app for Taiwan's uniform-invoice lottery (統一發票對獎): type the last 3 digits of
a receipt and see at once whether it may have won, then the whole number to see which prize. The
winning numbers come from the Ministry of Finance, and the app tells you from the tray when the
next ones are out. The interface is in English or Traditional Chinese, following Windows.

- **One exe, nothing installed.** About 320 KB, using the WebView2 that ships with Windows 11. The
  latest numbers are built in, so it works offline too.
- **Last 3 digits first.** Most receipts are done after three keystrokes: no prize, or "at least
  a Sixth Prize". When the last 3 digits match, type the first 5 and it tells you the prize, from
  NT$200 to the NT$10 million Special Prize. Pasting a whole number works too.
- **Numbers from the Ministry of Finance.** The six latest terms from the e-Tax portal's feed,
  with the draw date and the claim period for each.
- **Told when they're out.** Closing the window keeps it in the tray; on draw day (the 25th of odd
  months) it checks every 10 minutes from 13:30 until the numbers are published, then shows a
  notification. It can start with Windows.
- **A record of each term.** How many receipts you checked, each winning number with its prize,
  what is still to claim and by when, and a tick for the ones you've claimed.

## Use

1. Download `invoice-lottery.exe` from [Releases](../../releases) and run it.
2. Pick the term printed on your receipts (for example 115年 9–10月), and type the last 3 digits
   of each receipt number: the 8 digits after the two letters.
3. If it says the last 3 digits match, type the first 5 digits. A winner is kept in the record on
   the right, with the dates to claim it.

Cloud-invoice prizes (雲端發票專屬獎) are drawn separately and aren't checked here.

Windows SmartScreen may warn about an unknown publisher the first time, because the exe isn't
signed. Click "More info", then "Run anyway".

The numbers, your record and the settings are kept in `%LOCALAPPDATA%\InvoiceLottery`. To
uninstall, turn off "Start with Windows" (or quit the app from its tray icon), then delete the exe
and that folder.

**Requirements:** Windows 10 or 11 (x64) with the
[Microsoft Edge WebView2 Runtime](https://developer.microsoft.com/microsoft-edge/webview2/).
Windows 11 already has it.

## How it works

The app reads the Ministry of Finance's RSS feed of winning numbers
(`https://invoice.etax.nat.gov.tw/invoice.xml`) when it starts, twice a day, and every 10 minutes
once a draw is due and not yet published. Only that feed is fetched; your receipts never leave
the PC. See [docs/PLAN.md](docs/PLAN.md) for the prize rules, the schedule and the details.

## Build

You need Visual Studio 2022 or later, or just the Build Tools, with the
**Desktop development with C++** workload. Then run:

```powershell
powershell -ExecutionPolicy Bypass -File build.ps1        # out\invoice-lottery.exe
powershell -ExecutionPolicy Bypass -File build.ps1 -Test  # tests of src\core.h
node tests/core.test.js                                   # tests of the page's logic
```

The script downloads the WebView2 SDK from nuget.org into `third_party\` the first time. The icon
is drawn by `tools\make-icon.ps1`.

## Disclaimer

This is an unofficial tool, not made or endorsed by the Ministry of Finance. The Ministry's notice
and your receipt are what count; check a winner against the official numbers before you go to
claim it.
