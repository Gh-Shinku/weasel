#pragma once

#include "resource.h"
#include <resource.h>
#include <WeaselIPC.h>
#include <WeaselUI.h>
#include <RimeWithWeasel.h>
#include <WeaselUtility.h>
#include <filesystem>
#include <functional>
#include <memory>
#include <thread>
#include <winsparkle.h>

#include "WeaselTrayIcon.h"

namespace fs = std::filesystem;

class WeaselServerApp {
 public:
  static bool execute(const fs::path& cmd, const std::wstring& args) {
    const int show = cmd.filename().wstring() == L"WeaselDeployer.exe"
                         ? SW_HIDE
                         : SW_SHOWNORMAL;
    std::wstring cmdStr = cmd.wstring();
    std::thread([cmdStr = std::move(cmdStr), args, show]() {
      ShellExecuteW(NULL, NULL, cmdStr.c_str(), args.c_str(), NULL, show);
    }).detach();
    return true;
  }

  static bool explore(const fs::path& path) {
    std::wstring quoted_path(L"\"" + path.wstring() + L"\"");
    std::thread([quoted_path = std::move(quoted_path)]() {
      ShellExecuteW(NULL, L"explore", quoted_path.c_str(), NULL, NULL,
                    SW_SHOWNORMAL);
    }).detach();
    return true;
  }

  static bool open(const fs::path& path) {
    std::wstring pathStr = path.wstring();
    std::thread([pathStr = std::move(pathStr)]() {
      ShellExecuteW(NULL, L"open", pathStr.c_str(), NULL, NULL, SW_SHOWNORMAL);
    }).detach();
    return true;
  }

  static bool check_update() {
    std::thread([]() {
      // when checked manually, show testing versions too
      std::string feed_url =
          GetCustomResource("ManualUpdateFeedURL", "APPCAST");
      std::wstring channel{};
      auto ret = RegGetStringValue(HKEY_CURRENT_USER, L"Software\\Rime\\Weasel",
                                   L"UpdateChannel", channel);
      if (!ret && channel == L"testing") {
        feed_url = GetCustomResource("TestingManualUpdateFeedURL", "APPCAST");
      }
      if (!feed_url.empty()) {
        win_sparkle_set_appcast_url(feed_url.c_str());
      }
      win_sparkle_check_update_with_ui();
    }).detach();
    return true;
  }

  static fs::path install_dir() {
    WCHAR exe_path[MAX_PATH] = {0};
    GetModuleFileNameW(GetModuleHandle(NULL), exe_path, _countof(exe_path));
    return fs::path(exe_path).remove_filename();
  }

 public:
  WeaselServerApp();
  ~WeaselServerApp();
  int Run();

 protected:
  void SetupMenuHandlers();

  weasel::Server m_server;
  weasel::UI m_ui;
  WeaselTrayIcon tray_icon;
  std::unique_ptr<RimeWithWeaselHandler> m_handler;
};
