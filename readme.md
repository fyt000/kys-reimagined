# KYS Reimagined

KYS Reimagined 從《金庸群俠傳》復刻版 [scarsty/kys-cpp](https://github.com/scarsty/kys-cpp) 分支而來，現為獨立開發的武俠自走棋。玩家挑選俠客、搭配武功、戰前佈陣，再由俠客自動交戰。

遊戲以 C++ 與 SDL 開發，透過繁體中文 YAML 設定角色、武功與戰鬥效果。

## 開始開發

程式碼、YAML 與自製美術素材由 Git 管理。音樂、字型與舊版資源由私有 GitHub Releases 提供。

在目前的工作目錄根目錄執行下列命令。已由 T3 自動完成初始化時，可直接建置。

```powershell
pwsh -NoProfile -File ./bootstrap.ps1 -Profile full
.\.github\build-command.ps1
.\x64\Debug\kys_tests.exe
```

### 在 Windows 用 VS Code 按 F5 啟動

1. 依照[開發環境設定](assets/README.md#fresh-checkout-or-worktree)安裝 PowerShell 7、Visual Studio C++ 工具組（v145）、Windows SDK 並啟用 vcpkg 的 MSBuild 整合。
2. 首次執行上方的 `full` 初始化命令，需要有權下載私有資源的 GitHub 帳號或本機資源封存檔。修改美術資源後請重新執行。
3. 在 VS Code 選擇「從檔案開啟工作區」，開啟 [kys-reimagined.code-workspace](kys-reimagined.code-workspace)。安裝 Microsoft C/C++ 擴充套件。偵錯功能需要工作區信任。
4. 選擇 `KYS Debug (x64)` 並按 F5。VS Code 會自動建置遊戲，從目前工作區的 `work/game-dev` 載入資源，無須先建置測試。

### 相關文件

- [資源、相依套件與工作目錄設定](assets/README.md)說明首次下載、離線快取、命令列模式與可選的無損原稿。
- [開發工具指南](tools/README.md)涵蓋 Python 環境、資料檢查、圖像封裝及效能分析。執行 `python -m tools --help` 即可列出指令。
- [協作指引](AGENTS.md)說明如何讓多個代理程式各自在獨立的 Git worktree 開發。
- 棋局資料以頂層 `config/chess_*.yaml` 為準。自製素材放在 `assets/`，執行時使用的副本由初始化腳本產生。

## 上游專案說明

本分支保留上游的主地圖、子場景與即時戰鬥場景，已移除舊版 RPG 事件指令、Lua 腳本及影片播放功能。

金庸群侠传复刻版，为区别于其他语言的复刻版，添加后缀cpp。

<img src='https://raw.githubusercontent.com/scarsty/kys-cpp/master/pic/title.jpg' />

码云（不定期同步）：https://gitee.com/scarsty/kys-cpp

这是一个以SDL为基础实现的2D游戏框架，同时相当于提供了一个使用该框架制作DOS游戏《金庸群侠传》移植版的范例。

版本變更見[更新日誌](docs/更新日志.md)。

## 授权

以下文本，若中文和英文存在冲突，则以中文为准。

```
以 BSD 3-Clause License 授权发布，但是包含两个附加条款：
一般情况下，可以自由使用代码，也可自由用于商业。
但若将其用于金庸武侠题材的游戏，则严禁任何形式的牟利行为。

The source codes are distributed under BSD 3-Clause License license, with two additional clauses.
Full right of the codes is granted.
If the codes are used in Jin Yong's novels related games, the game is strictly prohibited for profit.
```

## 运行截图

<img src='https://raw.githubusercontent.com/scarsty/kys-cpp/master/pic/1.png' />

<img src='https://raw.githubusercontent.com/scarsty/kys-cpp/master/pic/2.png' />

<img src='https://raw.githubusercontent.com/scarsty/kys-cpp/master/pic/3.png' />


## 其他

Special thanks to ReSharper C++ for its support to the open source community.

<img src='https://resources.jetbrains.com/storage/products/company/brand/logos/ReSharperCPP_icon.svg'>

Special thanks to WangZi, NiBa, HuaKaiYeLuo, XiaoWu, LiuYunFeiYue, ZhenZhengDeQiangQiang, SanDaShan, YangYubiao SB250 and SB750.

纪念金庸先生对武侠文化的贡献。
