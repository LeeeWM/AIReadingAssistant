#include "core/sse.h"

namespace reader {

void SseParser::line(std::string_view text) {
    if (text.empty()) {
        if (hasData_) {
            ready_.push_back(std::move(data_));
            data_.clear();
            hasData_ = false;
        }
        return;
    }
    if (text == "data") {
        if (hasData_) data_ += '\n';
        hasData_ = true;
        return;
    }
    if (text.substr(0, 5) == "data:") {
        text.remove_prefix(5);
        if (!text.empty() && text.front() == ' ') text.remove_prefix(1);
        if (hasData_) data_ += '\n';
        data_.append(text);
        hasData_ = true;
    }
    // event:, id:, retry: and comment lines carry nothing the reader needs.
}

void SseParser::feed(std::string_view bytes) {
    pending_.append(bytes);
    size_t start = 0;
    for (;;) {
        const size_t nl = pending_.find('\n', start);
        if (nl == std::string::npos) break;
        std::string_view text(pending_.data() + start, nl - start);
        if (!text.empty() && text.back() == '\r') text.remove_suffix(1);
        line(text);
        start = nl + 1;
    }
    pending_.erase(0, start);
}

std::vector<std::string> SseParser::take() {
    std::vector<std::string> out;
    out.swap(ready_);
    return out;
}
} // namespace reader
