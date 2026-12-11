#include "stdafx.h"

#include <PipeChannel.h>
#include <WeaselInputTrace.h>

TRACELOGGING_DEFINE_PROVIDER(g_weaselInputTrace,
                             "Weasel.Input",
                             (0x59d20bba, 0x67de, 0x4c1b, 0xa8, 0x79, 0xe2,
                              0x04, 0x6f, 0xc2, 0x0b, 0xb1));

using namespace weasel;
using namespace std;
using namespace boost;

#define _ThrowLastError throw ::GetLastError()
#define _ThrowCode(__c) throw __c
#define _ThrowIfNot(__c)                 \
  {                                      \
    DWORD err;                           \
    if ((err = ::GetLastError()) != __c) \
      throw err;                         \
  }

PipeChannelBase::PipeChannelBase(std::wstring&& pn_cmd,
                                 size_t bs = 4 * 1024,
                                 SECURITY_ATTRIBUTES* s = NULL)
    : pname(pn_cmd), hpipe_ptr(&_CleanupPipeHandle), buff_size(bs), sa(s) {};

PipeChannelBase::~PipeChannelBase() {
  // Thread-specific pointers are cleaned up automatically
}

bool PipeChannelBase::_Ensure() {
  try {
    HANDLE* phandle = _GetPipeHandle();
    if (_Invalid(*phandle)) {
      *phandle = _Connect(pname.c_str());
      return !_Invalid(*phandle);
    }
  } catch (...) {
    return false;
  }

  return true;
}

HANDLE PipeChannelBase::_Connect(const wchar_t* name) {
  HANDLE pipe = INVALID_HANDLE_VALUE;
  constexpr int kMaxAttempts = 4;
  for (int attempt = 0; attempt < kMaxAttempts; ++attempt) {
    pipe = _TryConnect();
    if (!_Invalid(pipe))
      break;
    ::WaitNamedPipe(name, 50);
  }
  if (_Invalid(pipe)) {
    _ThrowCode(ERROR_PIPE_BUSY);
  }
  DWORD mode = PIPE_READMODE_MESSAGE;
  if (!SetNamedPipeHandleState(pipe, &mode, NULL, NULL)) {
    DWORD err = ::GetLastError();
    CloseHandle(pipe);
    _ThrowCode(err);
  }
  return pipe;
}

void PipeChannelBase::_Reconnect() {
  HANDLE* phandle = _GetPipeHandle();
  _FinalizePipe(*phandle);
  _Ensure();
}

HANDLE PipeChannelBase::_TryConnect() {
  auto pipe = ::CreateFile(pname.c_str(), GENERIC_READ | GENERIC_WRITE, 0, NULL,
                           OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
  if (!_Invalid(pipe)) {
    // connected to the pipe
    return pipe;
  }
  // being busy is not really an error since we just need to wait.
  _ThrowIfNot(ERROR_PIPE_BUSY);
  // All pipe instances are busy
  return INVALID_HANDLE_VALUE;
}

static constexpr DWORD kClientIoTimeoutMs = 200;

size_t PipeChannelBase::_WritePipe(HANDLE pipe, size_t s, char* b) {
  DWORD lwritten = 0;
  HANDLE* client_pipe = _GetPipeHandle();
  if (client_pipe && pipe == *client_pipe) {
    auto ctx = _GetContext();
    OVERLAPPED ov{};
    ov.hEvent = ctx->io_event;
    if (ov.hEvent)
      ::ResetEvent(ov.hEvent);
    BOOL ok = ::WriteFile(pipe, b, static_cast<DWORD>(s), &lwritten, &ov);
    if (!ok) {
      DWORD err = ::GetLastError();
      if (err != ERROR_IO_PENDING) {
        _ThrowCode(err);
      }
      DWORD wait = ::WaitForSingleObject(ov.hEvent, kClientIoTimeoutMs);
      if (wait != WAIT_OBJECT_0) {
        WEASEL_INPUT_TRACE("PipeWaitExpired",
                           TraceLoggingString("write", "Phase"),
                           TraceLoggingUInt32(wait, "WaitResult"));
        ::CancelIoEx(pipe, &ov);
        DWORD dummy = 0;
        ::GetOverlappedResult(pipe, &ov, &dummy, TRUE);
        _FinalizePipe(*client_pipe);
        _ThrowCode(static_cast<DWORD>(ERROR_TIMEOUT));
      }
      if (!::GetOverlappedResult(pipe, &ov, &lwritten, FALSE)) {
        _ThrowLastError;
      }
    }
    if (lwritten <= 0) {
      _ThrowCode(static_cast<DWORD>(ERROR_WRITE_FAULT));
    }
    return lwritten;
  }
  if (!::WriteFile(pipe, b, static_cast<DWORD>(s), &lwritten, NULL) ||
      lwritten <= 0) {
    _ThrowLastError;
  }
  return lwritten;
}

void PipeChannelBase::_FinalizePipe(HANDLE& p) {
  if (!_Invalid(p)) {
    DisconnectNamedPipe(p);
    CloseHandle(p);
  }
  p = INVALID_HANDLE_VALUE;
}

void PipeChannelBase::_Receive(HANDLE pipe, LPVOID msg, size_t rec_len) {
  DWORD lread = 0;
  HANDLE* client_pipe = _GetPipeHandle();
  const bool is_client = (client_pipe && pipe == *client_pipe);

  auto read_with_optional_timeout = [&](LPVOID dst, DWORD len,
                                        DWORD& out_read) -> DWORD {
    if (!is_client) {
      if (::ReadFile(pipe, dst, len, &out_read, NULL))
        return ERROR_SUCCESS;
      return ::GetLastError();
    }
    auto ctx = _GetContext();
    OVERLAPPED ov{};
    ov.hEvent = ctx->io_event;
    if (ov.hEvent)
      ::ResetEvent(ov.hEvent);
    if (::ReadFile(pipe, dst, len, &out_read, &ov))
      return ERROR_SUCCESS;
    DWORD err = ::GetLastError();
    if (err != ERROR_IO_PENDING)
      return err;
    DWORD wait = ::WaitForSingleObject(ov.hEvent, kClientIoTimeoutMs);
    if (wait != WAIT_OBJECT_0) {
      WEASEL_INPUT_TRACE("PipeWaitExpired",
                         TraceLoggingString("read", "Phase"),
                         TraceLoggingUInt32(wait, "WaitResult"));
      ::CancelIoEx(pipe, &ov);
      DWORD dummy = 0;
      ::GetOverlappedResult(pipe, &ov, &dummy, TRUE);
      _FinalizePipe(*client_pipe);
      return ERROR_TIMEOUT;
    }
    if (::GetOverlappedResult(pipe, &ov, &out_read, FALSE))
      return ERROR_SUCCESS;
    return ::GetLastError();
  };

  DWORD err =
      read_with_optional_timeout(msg, static_cast<DWORD>(rec_len), lread);
  if (err != ERROR_SUCCESS) {
    if (err != ERROR_MORE_DATA) {
      _ThrowCode(err);
    }
    auto ctx = _GetContext();
    char* buf = ctx->buffer.get();
    const size_t max_read =
        buff_size > sizeof(wchar_t) ? (buff_size - sizeof(wchar_t)) : buff_size;
    DWORD body_err =
        read_with_optional_timeout(buf, static_cast<DWORD>(max_read), lread);
    if (body_err != ERROR_SUCCESS) {
      _ThrowCode(body_err);
    }
    if (buff_size >= sizeof(wchar_t)) {
      size_t term_pos = (lread < max_read) ? lread : max_read;
      buf[term_pos] = 0;
      buf[term_pos + 1] = 0;
    }
    ctx->has_response_body = lread != 0;
  } else if (lread != rec_len) {
    _ThrowCode(static_cast<DWORD>(ERROR_INVALID_DATA));
  }
  _GetContext()->has_body = false;
}

HANDLE PipeChannelBase::_ConnectServerPipe(std::wstring& pn) {
  HANDLE pipe =
      CreateNamedPipe(pn.c_str(), PIPE_ACCESS_DUPLEX,
                      PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT,
                      PIPE_UNLIMITED_INSTANCES, buff_size, buff_size, 0, sa);
  if (pipe == INVALID_HANDLE_VALUE) {
    _ThrowLastError;
  }
  if (!::ConnectNamedPipe(pipe, NULL)) {
    DWORD err = ::GetLastError();
    if (err != ERROR_PIPE_CONNECTED) {
      CloseHandle(pipe);
      _ThrowCode(err);
    }
  }
  return pipe;
}
