# KYS Reimagined

KYS Reimagined 從《金庸群俠傳》復刻版 [scarsty/kys-cpp](https://github.com/scarsty/kys-cpp) 分支而來，現為獨立開發的武俠自走棋。玩家挑選俠客、搭配武功、戰前佈陣，再由俠客自動交戰。

遊戲以 C++ 與 SDL 開發，透過繁體中文 YAML 設定角色、武功與戰鬥效果。

## 開始開發

程式碼、YAML 與自製美術素材由 Git 管理。音樂、字型與舊版資源由 GitHub Releases 提供。

在目前的工作目錄根目錄執行下列命令。已由 T3 自動完成初始化時，可直接建置。

```powershell
pwsh -NoProfile -File ./bootstrap.ps1 -Profile full
.\.github\build-command.ps1
.\x64\Debug\kys_tests.exe
```

### 在 Windows 用 VS Code 按 F5 啟動

1. 依照[開發環境設定](assets/README.md#fresh-checkout-or-worktree)安裝 PowerShell 7、Visual Studio C++ 工具組（v145）、Windows SDK 並啟用 vcpkg 的 MSBuild 整合。
2. 首次執行上方的 `full` 初始化命令，需要有權下載資源的 GitHub 帳號或本機資源封存檔。修改美術資源後請重新執行。
3. 在 VS Code 選擇「從檔案開啟工作區」，開啟 [kys-reimagined.code-workspace](kys-reimagined.code-workspace)。安裝 Microsoft C/C++ 擴充套件。偵錯功能需要工作區信任。
4. 按 F5。工作區的 `KYS Debug (x64)` 會用 MSBuild 建置缺少或有變動的檔案，再啟動 `x64/Debug/kys.exe`，從 `work/game-dev` 載入資源。無須選擇 CMake 目標或先建置測試。

若使用 CMake Tools，請選擇建置預設集 `windows-msvc-x64-debug-kys`（目標 `kys`）來單獨建置遊戲。完整的 `windows-msvc-x64-debug` 預設集也會建置 `kys_tests`。CMake 的遊戲執行檔位於 `build/windows-msvc-x64-debug/src/Debug/kys.exe`，與上述 F5 設定使用的執行檔分開。

### 相關文件

- [資源、相依套件與工作目錄設定](assets/README.md)說明首次下載、離線快取、命令列模式與可選的無損原稿。
- [開發工具指南](tools/README.md)涵蓋 Python 環境、資料檢查、圖像封裝及效能分析。執行 `python -m tools --help` 即可列出指令。
- [協作指引](AGENTS.md)說明如何讓多個代理程式各自在獨立的 Git worktree 開發。
- 棋局資料以頂層 `config/chess_*.yaml` 為準。自製素材放在 `assets/`，執行時使用的副本由初始化腳本產生。

## 授權

程式碼採用 [BSD 3-Clause](LICENSE)，另見[上游附加條款](licenses/Upstream.txt)。
