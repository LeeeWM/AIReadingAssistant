#pragma once
#include "core/selection.h"
#include <string>

namespace reader {
struct PromptSet {
    std::string common, word, phrase, sentence, nuance, academic, ambiguous, dialogue, idiom, repeated;
};

// Loads the ten template files from <dir>/<name>.txt (UTF-8, whitespace trimmed).
bool loadPrompts(const Text& dir, PromptSet* out, std::string* error = nullptr);
// "<common>\n<template>", byte-identical to benchmarks/run.py prompt().
std::string systemPrompt(const PromptSet& set, std::string_view templateName);
// Stable 12-hex-digit identity of the loaded template contents; changing any prompt
// file changes the cache key.
std::string promptVersion(const PromptSet& set);

struct PromptRequest {
    std::string payload;       // UTF-8 user message content
    std::string templateName;  // word, phrase, sentence, repeated, idiom, dialogue, ambiguous
    size_t start{}, end{};     // UTF-16 span of the target in the payload's original context
    Mode mode{Mode::Word};     // drives max_tokens
};
// Mirrors benchmarks/run.py fixture() so the app and the benchmark ask the same question.
PromptRequest buildPayload(const Snapshot& snapshot);
std::string escapePayload(View text);
int maxTokens(Mode mode);
} // namespace reader
