# Weasel Architecture & Invariants

## Subsystems

- **`WeaselTSF/`**: In-process Text Services Framework DLL (`weaselx64.dll` / `weasel.dll`) loaded into every foreground application's UI thread.
- **`WeaselIPC/` & `WeaselIPCServer/`**: Message-mode named pipe IPC (`PipeChannel`, `WeaselClientImpl`, `WeaselServerImpl`).
- **`WeaselServer/` & `RimeWithWeasel/`**: Background service process (`WeaselServer.exe`) hosting `librime`, tray icon (`WeaselTrayIcon`), and server-side notification UI.
- **`WeaselUI/`**: Candidate and tip window rendering via Direct2D + DirectComposition (`WS_EX_NOREDIRECTIONBITMAP`).

## Key Invariants

- **Foreground UI thread (`WeaselTSF`)**:
  - Never run blocking disk I/O, unbounded `WaitNamedPipe` loops, or synchronous process enumeration on keystrokes.
  - Deduplicate `UpdateInputPosition`, throttle connection checks, and only call `ITfLangBarItemSink::OnUpdate` / compartment writes when state or icon paths actually change.
  - Release all COM `ITfRange` / `ITfCompartment` references and unadvise all sinks in `Deactivate()`.
- **Server locking & pipes (`WeaselIPC` / `WeaselIPCServer`)**:
  - `g_api_mutex` serializes all client requests in `WeaselServer`. Release it before pipe `WriteFile`, and never run `ShellExecuteW` or slow I/O while holding it.
  - Do not call `FlushFileBuffers` on named pipes in `_WritePipe` (blocks the server until the client reads).
  - Treat `ERROR_PIPE_CONNECTED` from `ConnectNamedPipe` as success.
- **Server hot paths (`WeaselServer` / `RimeWithWeasel`)**:
  - Diff `WeaselTrayIconState` before posting `WM_WEASEL_SERVICE_NOTIFY` so unchanged keystrokes never call `Shell_NotifyIcon`.
  - Cache parsed schema settings (`UIStyle`, notifications, `inline_preedit`) and invalidate on `Initialize()`, `Finalize()`, and `UpdateColorTheme()`.
  - Keep `LOG` / `DLOG` lazy so disabled logging (`LogLevel == 0`) has zero allocation overhead.
- **Rendering (`WeaselUI`)**:
  - Gate `D2D1_DEBUG_LEVEL_INFORMATION` under `#ifdef _DEBUG` (`D2D1_DEBUG_LEVEL_NONE` in Release).
  - Use `swapChain->Present(0, 0)` (DirectComposition already synchronizes with DWM VBlank).
  - Minimize `IDWriteTextLayout` recreations and avoid full-window offscreen WARP shadow blur allocations.
- **IPC Serialization Compatibility**:
  - `UIStyle` and `CandidateInfo` use Boost.Serialization (`include/WeaselIPCData.h`).
  - `WeaselServer.exe` and `weaselx64.dll` / `weasel.dll` must match in serialized struct layout; mismatched binaries cause `boost::archive_exception: input stream error` in running apps. Always install via the NSIS installer and sign out/reboot when upgrading.
