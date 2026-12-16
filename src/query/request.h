#pragma once
#include "query/prompt.h"
#include <string>

namespace reader {
struct ChatOptions {
    std::string model{"reader-local"};
    double temperature{0.2};
};

// Shortest decimal text for a JSON number, keeping a trailing ".0" on whole floats.
std::string numberText(double value);
// Request body for /v1/chat/completions (llama-server). Same parameters as benchmarks/run.py.
std::string buildChatRequest(const PromptRequest& request, const PromptSet& prompts, const ChatOptions& options);
} // namespace reader
