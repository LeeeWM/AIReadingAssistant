#pragma once
#include <string>

namespace reader::app {
// Appends one diagnostic line (local time + message) to
// %LOCALAPPDATA%\ReadingAssistant\app.log. Callers must never pass reading text,
// answers, window titles or full paths — only timings, status, issue codes and counts.
void logEvent(const std::wstring& message);
std::wstring logPath();
// Size-based rotation: when the file reaches maxBytes it is renamed to <path>.1 (older
// backups shift up to <path>.<keepBackups>, the oldest is dropped). Defaults: 1 MB, 1 backup.
// Pure path logic so it can be tested without writing to the real %LOCALAPPDATA% log.
inline constexpr unsigned long long kLogMaxBytes = 1024ull * 1024ull;
inline constexpr int kLogBackups = 1;
bool rotateLogIfNeeded(const std::wstring& path, unsigned long long maxBytes = kLogMaxBytes,
                       int keepBackups = kLogBackups);
} // namespace reader::app
