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

### 手動建置未簽名的 iOS 版

[Unsigned iOS IPA](.github/workflows/ios.yml) 使用標準 macOS 執行器與 Xcode，為 iOS／iPadOS 17.0 以上的 ARM64 裝置建置原生遊戲。工作流程只接受手動觸發，推送程式碼、建立標籤或開啟 PR 都不會啟動建置。

1. 工作流程進入預設分支後，有寫入權限的成員可在 GitHub 選 **Actions → Unsigned iOS IPA → Run workflow**。
2. 選擇要建置的分支，輸入與其他平台相同的遊戲版本（例如 `0.2.23`），再按 **Run workflow**。若 Apple Silicon 執行器排隊過久，可勾選使用 Intel Mac，產出的遊戲仍適用於 ARM64 裝置。
3. 成功後，在該次執行的 **Artifacts** 下載 `KYSChess-<版本>-unsigned.ipa`。檔案保留三天。公開儲存庫中，已登入且有讀取權限的使用者都能下載。

[建置腳本](ios/Build.ps1)沿用原生 CMake 目標與 vcpkg 相依套件。[封裝工具](ios/package.py)將發行版資源、預設設定及授權聲明放入 App。建置無須 Apple 憑證，不會建立 GitHub Release 或提交至 App Store。安裝前需自行處理簽名。

### 相關文件

- [資源、相依套件與工作目錄設定](assets/README.md)說明首次下載、離線快取、命令列模式與可選的無損原稿。
- [開發工具指南](tools/README.md)涵蓋 Python 環境、資料檢查、圖像封裝及效能分析。執行 `python -m tools --help` 即可列出指令。
- [協作指引](AGENTS.md)說明如何讓多個代理程式各自在獨立的 Git worktree 開發。
- 棋局資料以頂層 `config/chess_*.yaml` 為準。自製素材放在 `assets/`，執行時使用的副本由初始化腳本產生。

## 授權

程式碼採用 [BSD 3-Clause](LICENSE)，另見[上游附加條款](licenses/Upstream.txt)。
