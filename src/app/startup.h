#pragma once
#include <string>

namespace reader::app {
// 开机自动启动. The registry is the one source of truth for this switch: nothing about it is
// written into config.json, so a value there can never disagree with what Windows starts.
//
//   key:   HKCU\Software\Microsoft\Windows\CurrentVersion\Run
//   value: ReadingAssistant, REG_SZ, data: "\"<full exe path>\" --autostart"
//
// The subkey can be pointed somewhere else with READING_ASSISTANT_RUN_KEY (e.g.
// "Software\ReadingAssistantTest\Run"), so an automated run never touches the real Run key.
// The value name stays ReadingAssistant in either place.
constexpr const wchar_t* kRunValueName = L"ReadingAssistant";
// "HKCU\Software\Microsoft\Windows\CurrentVersion\Run" unless READING_ASSISTANT_RUN_KEY says
// otherwise. Only the part below HKCU is stored (Create/OpenSubKey takes it that way).
std::wstring autostartKeyPath();
// HKCU\ + autostartKeyPath(), for the log and for the settings page.
std::wstring autostartKeyDisplay();
// "\"<exe path>\" --autostart" — always quoted, so a path with spaces stays one argument.
// Empty when the path is empty.
std::wstring autostartCommand(const std::wstring& exePath);
// Full path of the running executable.
std::wstring currentExePath();
// Is there a non-empty ReadingAssistant value under the Run key right now?
bool isAutostartEnabled();
// The command line stored under the Run key (empty when the value is missing).
std::wstring autostartStoredCommand();
// on: write "\"<current exe>\" --autostart"; off: delete the value. False when the registry
// refused the write (the switch must then not flip in the UI).
bool setAutostart(bool on);
// Portable package moved to another folder: while autostart is on, rewrite the command line so
// it points at this executable again. Returns true when the stored value changed.
bool refreshAutostart();
} // namespace reader::app
