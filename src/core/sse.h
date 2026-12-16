#pragma once
#include <string>
#include <string_view>
#include <vector>

namespace reader {
// Server-Sent Events splitter for byte streams. Each completed event is the
// '\n'-joined payload of its "data:" lines. Other fields are ignored.
class SseParser {
public:
    void feed(std::string_view bytes);
    // Returns and clears every event completed so far.
    std::vector<std::string> take();

private:
    std::string pending_;
    std::string data_;
    bool hasData_{};
    std::vector<std::string> ready_;
    void line(std::string_view text);
};
} // namespace reader
