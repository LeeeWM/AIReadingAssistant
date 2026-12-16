#include "query/request.h"
#include "core/json.h"
#include <charconv>
#include <cmath>
#include <cstdio>

namespace reader {
std::string numberText(double value) {
    if (std::isfinite(value) && value == std::trunc(value) && std::fabs(value) < 1e9) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "%lld.0", static_cast<long long>(value));
        return buf;
    }
    char buf[64];
    const auto result = std::to_chars(buf, buf + sizeof buf, value);
    return result.ec == std::errc() ? std::string(buf, result.ptr) : "0";
}

std::string buildChatRequest(const PromptRequest& request, const PromptSet& prompts, const ChatOptions& options) {
    const std::string system = systemPrompt(prompts, request.templateName);
    const double presence = options.temperature == 0.7 ? 1.5 : 0.0;
    std::string body;
    body.reserve(system.size() + request.payload.size() + 512);
    body += "{\"model\":" + json::quote(options.model);
    body += ",\"temperature\":" + numberText(options.temperature);
    body += ",\"top_p\":" + numberText(0.8);
    body += ",\"top_k\":20";
    body += ",\"min_p\":" + numberText(0.0);
    body += ",\"repeat_penalty\":" + numberText(1.0);
    body += ",\"stream\":true";
    body += ",\"messages\":[{\"role\":\"system\",\"content\":" + json::quote(system) +
            "},{\"role\":\"user\",\"content\":" + json::quote(request.payload) + "}]";
    body += ",\"max_tokens\":" + std::to_string(maxTokens(request.mode));
    body += ",\"cache_prompt\":true,\"seed\":42,\"stream_options\":{\"include_usage\":true}";
    body += ",\"chat_template_kwargs\":{\"enable_thinking\":false}";
    body += ",\"presence_penalty\":" + numberText(presence) + "}";
    return body;
}
} // namespace reader
