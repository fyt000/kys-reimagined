# KYS Reimagined

KYS Reimagined 從《金庸群俠傳》復刻版 [scarsty/kys-cpp](https://github.com/scarsty/kys-cpp) 分支而來，現為獨立開發的武俠自走棋。玩家挑選俠客、搭配武功、戰前佈陣，再由俠客自動交戰。

遊戲以 C++ 與 SDL 開發，透過繁體中文 YAML 設定角色、武功與戰鬥效果。

## 開始開發

程式碼、YAML 與自製美術素材由 Git 管理。音樂、字型與舊版資源由 GitHub Releases 提供。

在專案根目錄初始化遊戲資源。已由 T3 完成 `full` 初始化時可跳過這一步。

```powershell
pwsh -NoProfile -File ./bootstrap.ps1 -Profile full
```

### 在 Windows 用 VS Code 按 F5 啟動

1. 依照[開發環境設定](assets/README.md#fresh-checkout-or-worktree)安裝相依工具。確認 `cmake` 版本為 4.2 以上，環境變數 `VCPKG_ROOT` 指向 vcpkg 安裝目錄。
2. 用 VS Code 開啟 [kys-reimagined.code-workspace](kys-reimagined.code-workspace)，安裝建議的 Microsoft C/C++ 和 CMake Tools 擴充套件。偵錯功能需要工作區信任。
3. 按 **F5**。工作區會自動以 CMake 建置 Debug x64 遊戲，啟動 `build/windows-msvc-x64-debug/src/Debug/kys.exe`，並從 `work/game-dev` 載入資源。之後只會重新編譯有變動的檔案。按 **Ctrl+Shift+B** 可單獨建置遊戲。

若 CMake Tools 詢問設定預設集，選擇 `windows-msvc-x64-debug` 供 IntelliSense 和測試總管使用。預設的 **KYS Debug (x64)** 使用 `windows-msvc-x64-debug-kys`。兩種啟動設定都會自動同步 YAML 與自製資源。外部資源更新或快取缺失時，請重新執行 `full` 初始化。

若已安裝 Ninja 和 ccache，可在「執行與偵錯」選擇 **KYS Cached Debug (x64)** 再按 **F5**。此設定只建置遊戲及其相依目標，透過 ccache 在同一台電腦的多個工作樹之間共用編譯結果。每個工作樹仍會各自連結並啟動自己的遊戲。若偵錯時看到其他工作樹的原始碼路徑，請切回 **KYS Debug (x64)**。

### 建置與測試

在命令列執行完整的 CMake 建置與測試，或在建置後從 VS Code 測試總管執行個別測試。

```powershell
cmake --preset windows-msvc-x64-debug
cmake --build --preset windows-msvc-x64-debug
ctest --preset windows-msvc-x64-debug
```

原有的 Visual Studio 方案仍可透過 `.\.github\build-command.ps1` 建置，測試執行檔為 `.\x64\Debug\kys_tests.exe`。

可依[變更範圍選擇測試](tools/README.md#choosing-tests)。只修改單一 Python 工具時，可直接執行對應的測試，無須建置遊戲。局部修改 C++ 時，建置受影響的目標並執行相關的 Catch2 測試。若改動涉及多個系統或影響範圍不明，請執行完整的 C++ 與 Python 測試。

### 網頁版離線遊玩

1. 將同一版的 Windows 與網頁共用 ZIP 存到裝置上。iPhone 可放在「檔案」的「我的 iPhone」。請保留原始 ZIP，不要解壓縮或重新打包。舊版 Windows 專用 ZIP 無法使用，若需要新版可向 QQ 群 **910723737** 詢問。
2. 在手機、平板或電腦上連線開啟 HTTPS 遊戲頁面。**iPhone／iPad** 若想隱藏工具列，用 Safari 點「分享」（可能在「⋯」中）→「加入主畫面」，若有「打開為網頁 App」請開啟，再點「加入」。接著從主畫面開啟「金群自走棋」，在這裡完成後續設定。切換前可先匯出存檔，再到新環境匯入。
3. 按「選擇離線資源包」並選取 ZIP。若有「記住選取的檔案位置」，瀏覽器可保留唯讀授權，下次可能會再詢問。若顯示「在瀏覽器保留資源副本」，可勾選以另存網頁所需的資源。未勾選時，每次遊玩需重新選取 ZIP。
4. 等待啟動程式保存完成並進入遊戲。下次離線開啟同一頁面或主畫面圖示，按「使用上次的資源包」或重新選取 ZIP。移除記錄或刪除副本會保留原始 ZIP 和存檔。若瀏覽器無法保存啟動程式、清除了網站資料或版本更新，請重新連線並選擇配套的資源包。

戰前會另外保留整備進度。「繼續棋局」優先讀取較新的有效進度。遇到資源載入或存檔失敗時，若已有可用的存檔，請在重新載入前按「匯出存檔」並下載 JSON，日後可從遊戲內匯入。

[package_all.ps1](package_all.ps1) 會產生 Windows 與網頁共用的 ZIP。只建置網頁版時，執行 [wasm/package.ps1](wasm/package.ps1) 並指定 `-Version` 可取得較小的 `KYSChess-版本-assets.zip`。將 `dist.zip` 的內容部署到原有 HTTPS 靜態網站，另行分享同次建置的玩家 ZIP。一般連線遊玩仍按需載入資源，可用 `kyschess.html?online` 直接進入。

### 手動建置未簽名的 iOS 版

[Unsigned iOS IPA](.github/workflows/ios.yml) 使用標準 macOS 執行器與 Xcode，為 iOS／iPadOS 17.0 以上的 ARM64 裝置建置原生遊戲。工作流程只接受手動觸發，推送程式碼、建立標籤或開啟 PR 都不會啟動建置。

1. 工作流程進入預設分支後，有寫入權限的成員可在 GitHub 選 **Actions → Unsigned iOS IPA → Run workflow**。
2. 選擇要建置的分支，輸入與其他平台相同的遊戲版本（例如 `0.2.23`），再按 **Run workflow**。若 Apple Silicon 執行器排隊過久，可勾選使用 Intel Mac，產出的遊戲仍適用於 ARM64 裝置。
3. 在執行紀錄中查看建置與驗證結果。工作流程只在執行器上封裝並驗證 IPA，不會上傳檔案供下載。

[建置腳本](ios/Build.ps1)沿用原生 CMake 目標與 vcpkg 相依套件。[封裝工具](ios/package.py)將發行版資源、預設設定及授權聲明放入 App。建置無須 Apple 憑證，不會建立 GitHub Release 或提交至 App Store。

### 相關文件

- [資源、相依套件與工作目錄設定](assets/README.md)說明首次下載、離線快取、命令列模式與可選的無損原稿。
- [開發工具指南](tools/README.md)涵蓋 Python 環境、資料檢查、圖像封裝及效能分析。執行 `python -m tools --help` 即可列出指令。
- [協作指引](AGENTS.md)說明如何讓多個代理程式各自在獨立的 Git worktree 開發。
- 棋局資料以頂層 `config/chess_*.yaml` 為準。自製素材放在 `assets/`，執行時使用的副本由初始化腳本產生。

## 授權

程式碼採用 [BSD 3-Clause](LICENSE)，另見[上游附加條款](licenses/Upstream.txt)。
