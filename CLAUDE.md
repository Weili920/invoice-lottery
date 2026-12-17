# 統一發票對獎（invoice-lottery）

統一發票對獎的 Windows 小工具：抓財政部的中獎號碼、打末 3 碼即時提示、可能中獎再核對前 5 碼、記錄每期對過的張數和中獎號碼，開獎時從系統匣通知。功能與規則見 [docs/PLAN.md](docs/PLAN.md)。共用規則在上層的 `CLAUDE.md`，並行開發規則在 `../.automation/README.md`；這裡只寫本專案的結構和例外。

## 結構
- `src/core.h`：純邏輯，不呼叫 Windows API，`tests/core_test.cpp` 測
  - 期別 `term` = 民國年 × 100 + 起始月（奇數），`11509` 是 115年 9–10月
  - 開獎時間 `DrawTimeMs`（期末次月 25 日台灣時間 13:30）、`DueTerm`（現在應已開獎的最新一期）、`NextCheckAt`（下次抓取時間）
  - RSS 解析 `ParseFeed`、`draws.txt`（`LoadDraws`／`SaveDraws`／`MergeDraws`）、內建號碼 `kBuiltinDraws`、settings.txt
- `src/main.cpp`：視窗、系統匣、WinHTTP 抓 RSS（背景執行緒，結果 `Defer` 回 UI 執行緒的 `OnFetched`）、通知、開機啟動、單一執行個體。架構從 web-watch 改來（WebView2 只在視窗開著時存在：`HideMain` → `StopView`），所以排程和通知不能放頁面
  - 主程式自己說的字（系統匣、通知）放 `Words`（`kEnglish`／`kChinese`）
  - 錯誤一律用代碼送頁面（`timeout`、`http:404`、`parse`…），頁面 `errorText` 翻成 `e_<代碼>`；`core.test.js` 會掃 main.cpp 檢查每個代碼都有字
- `src/ui.html`：整個介面。純函式區 `// ---------- core (pure: no DOM) ----------` 到 `// ---------- page ----------`，`tests/core.test.js` 測（別改這兩行）
  - `quickCheck`（末 3 碼）、`prizeOf`（8 碼判獎）、`claimRange`／`claimState`（領獎期間）、`parseHistory`／`historyString`（對獎紀錄）
  - 紀錄的 class 用 `.wrow`，別用 `.win`（結果框的狀態 class 也叫 `win`，撞過）
- `tests/feed.xml`：2026-12-17 抓的真實 RSS，`core_test` 用它測解析，並確認 `kBuiltinDraws` 和它一致
- 資料在 `%LOCALAPPDATA%\InvoiceLottery`：`settings.txt`、`draws.txt`、`window.bin`、`EBWebView\`

## 號碼來源
- 財政部稅務入口網 RSS `https://invoice.etax.nat.gov.tw/invoice.xml`：最近 6 期，每期特別獎、特獎、頭獎。2026 年起已沒有增開六獎（解析仍支援 `增開六獎：`）
- 每期的說明頁 `https://www.etax.nat.gov.tw/etw-main/ETW183W2_<期別>`（301 轉到結尾加 `/`）有獎金和領獎期間，可用來核對規則
- 雲端發票專屬獎不在 RSS，不做
- 發新版前可更新 `kBuiltinDraws` 和 `tests/feed.xml`（用 curl 抓 RSS，兩者要一致，測試會檢查）

## 建置與驗證
- 建置 → `out\invoice-lottery.exe`（約 320 KB）；視窗類別 `Weili920.InvoiceLottery`
- 測試：`build.ps1 -Test`（C++）、`node tests/core.test.js`（頁面）；整套 `tools/verify.ps1 -Name invoice-lottery`
- 關掉 exe：開獎通知開著時 `WM_CLOSE` 只會縮到系統匣，要用系統匣的「結束」，或遠端除錯在頁面 `send('quit')`，或結束行程
- 實際 exe 測試：`--data <暫存資料夾>`（通知寫進 `notified.txt`、官方公告連結寫進 `opened.txt`、開機啟動寫 `autostart.txt`，不碰登錄檔和瀏覽器）、`--feed-url http://127.0.0.1:<port>/invoice.xml`（本機假 RSS，可加一期假的新號碼測通知）、遠端除錯
  - 打字用 CDP `Input.insertText`（先在頁面 `focus()`、`select()`）；Backspace、Escape 用 `Input.dispatchKeyEvent`，都不需要前景
  - 縮到系統匣後 WebView2 會關掉，CDP 的 page 會消失；`PostMessage(WM_APP+3)` 叫回視窗後要重新連
  - 狀態在頁面頂層變數：`D`（號碼和抓取狀態）、`H`（紀錄）、`term`、`res`（結果框）、`pend`、`recent`
- headless 截圖：副本先注入假的 `window.chrome.webview`（`postMessage` 記下來），再在 `setTimeout` 裡呼叫 `receive({t:'boot'…})`、`receive({t:'draws'…})`；沒有 `chrome.webview` 時頁面只會收到空的號碼

## 慣例
- 介面語言：英文和繁體中文（預設跟隨 Windows 慣用語言清單第一個，可切換）。頁面的字放 `WORDS`（兩種語言鍵要一致，`core.test.js` 檢查），HTML 用 `data-t`
- 中文的金額整萬用「萬元」（`money`），日期用民國年（`dateText`）
- 介面和 README 都要保留「實際以財政部公告為準」
