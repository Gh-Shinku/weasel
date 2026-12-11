# Weasel 输入诊断

安装带有 `Weasel.Input` 提供程序的版本并注销或重启 Windows。下一次复现前，在仓库根目录运行：

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\tools\TraceWeaselInput.ps1 Start
```

正常输入即可，卡顿时中英文是否切换都可以采集。出现候选消失、光标跳动或输入停顿后，尽快结束采集：

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\tools\TraceWeaselInput.ps1 Stop
```

输出位于 `%LOCALAPPDATA%\Weasel\InputTrace`。把脚本打印的 `.etl` 文件和大致复现时间交给排查者即可，脚本也会尝试导出 XML。ETL 使用 8 MB 循环文件。如果 Windows 拒绝启动或停止会话，在管理员 PowerShell 中重试相同命令。

安装目录也包含 `TraceWeaselInput.ps1`，可以用它的绝对路径替换命令中的 `.\tools\TraceWeaselInput.ps1`。

采集只启用 Weasel 的 ETW 提供程序，无需设置 `LogLevel`。事件包含时间、进程和线程 ID、状态、耗时、长度和错误码。它不记录键码、预编辑文字、候选内容、上屏文本、窗口标题或剪贴板。

- `SlowOperation` 和 `SlowServerKey` 只记录达到 25 ms 的处理阶段，可以区分输入回调、管道调用、TSF 写锁等待和 Rime 服务处理。
- `HostTerminatedComposition`、`PreeditFailure`、`CompositionInvalidated` 和 `CandidateVisibility` 用于定位预编辑失步或候选关闭的先后顺序。
- `RimeResponse`、`RimeStatusChanged` 和 `KeyboardOpenClose` 可区分 Rime 模式变化和 Windows 状态通知。
