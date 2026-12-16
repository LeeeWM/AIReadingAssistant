#pragma once
#include <string>

namespace reader::app {
// Appends one diagnostic line (local time + message) to
// %LOCALAPPDATA%\ReadingAssistant\app.log. Callers must never pass reading text,
// answers, window titles or full paths — only timings, status, issue codes and counts.
void logEvent(const std::wstring& message);
std::wstring logPath();
} // namespace reader::app
