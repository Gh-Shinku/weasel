#pragma once

#include <windows.h>
#include <TraceLoggingProvider.h>

// Each binary has its own registration for this provider. ETW enables them
// only while a capture is running, and adds process, thread and time metadata.
TRACELOGGING_DECLARE_PROVIDER(g_weaselInputTrace);

#define WEASEL_INPUT_TRACE(event, ...) \
  TraceLoggingWrite(g_weaselInputTrace, event, __VA_ARGS__)

// Measure only during a capture. No per-key records are emitted on the
// normal path. ETW handles buffering and disk I/O outside the input thread.
inline ULONGLONG WeaselInputTraceStart() {
  return TraceLoggingProviderEnabled(g_weaselInputTrace, 0, 0)
             ? GetTickCount64()
             : 0;
}

inline void TraceSlowWeaselInput(const char* operation, ULONGLONG start) {
  if (!start)
    return;
  const auto elapsed = GetTickCount64() - start;
  if (elapsed >= 25) {
    WEASEL_INPUT_TRACE("SlowOperation", TraceLoggingString(operation),
                       TraceLoggingUInt64(elapsed, "ElapsedMs"));
  }
}

class WeaselInputTraceTimer {
 public:
  explicit WeaselInputTraceTimer(const char* operation)
      : _operation(operation), _start(WeaselInputTraceStart()) {}
  ~WeaselInputTraceTimer() { TraceSlowWeaselInput(_operation, _start); }

 private:
  const char* _operation;
  ULONGLONG _start;
};
