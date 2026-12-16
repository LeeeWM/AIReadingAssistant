#pragma once
#include "core/selection.h"
#include <string>
#include <string_view>
#include <vector>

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

// The fixed Chinese label lines the word and sentence templates ask for: the popup draws
// them as a label column instead of a paragraph. `focus` is the one line shown in body
// colour and one size up (词性/本句义/用法/整句 → 本句义, 译文/主干/修饰/难点 → 译文).
// Every other mode keeps the plain paragraph, so its label list is empty.
struct ResultLabels {
    std::vector<std::wstring> labels;
    std::wstring focus;
};
ResultLabels resultLabels(Mode mode);
// True when `text` (one template file) asks for every label of `mode` in "标签：" form.
bool templateHasLabels(std::string_view text, Mode mode);
} // namespace reader
