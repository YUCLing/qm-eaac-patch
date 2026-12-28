# QQ 音乐 × EA Javelin 反作弊崩溃修复补丁

## 这是什么

同时运行《战地》系列或《Apex 英雄》等带 EA Javelin 反作弊的游戏时，QQ 音乐闪退。本补丁把 `dsound.dll` 放进 QQ 音乐安装目录，QQ 音乐启动时自动加载，避免该闪退。不修改 QQ 音乐、游戏和反作弊的文件。

**下载：<https://github.com/YUCLing/qm-eaac-patch/releases/latest/download/dsound.dll>**

## 适用环境

- Windows 10 / Windows 11（64 位）
- 32 位 QQ 音乐桌面版

## 安装

1. 完全退出 QQ 音乐。
2. 打开 QQ 音乐安装目录，默认 `C:\Program Files (x86)\Tencent\QQMusic`；或右键桌面快捷方式 → “打开文件所在的位置”。
3. 点上面的链接下载 `dsound.dll`。
4. 把 `dsound.dll` 复制到 QQ 音乐安装目录，与 `QQMusic.exe` 同目录。
5. 重新打开 QQ 音乐。

## 卸载

1. 完全退出 QQ 音乐。
2. 删除安装目录中的 `dsound.dll`。
3. 重新打开 QQ 音乐。

## 常见问题

**打不开或没有声音？** 删除 `dsound.dll` 即可恢复。确认它在 `QQMusic.exe` 同一目录。
**杀毒软件报警？** 删除即可。补丁只转发系统音频并在异常时做保护，不联网、不写注册表、不改系统文件。
**还是闪退？** 与补丁无关，删除 `dsound.dll`。
**QQ 音乐更新后？** 若仍闪退，按“安装”步骤再放一次。

## 许可证

The Unlicense，见 [UNLICENSE](UNLICENSE)。技术分析见 [TECH_DETAILS.md](TECH_DETAILS.md)。
