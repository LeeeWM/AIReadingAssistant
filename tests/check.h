#pragma once
#include <iostream>
#include <stdexcept>

inline int checks{};
#define CHECK(...) do { ++checks; if (!(__VA_ARGS__)) { \
    std::cerr << __FILE__ << ":" << __LINE__ << ": " << #__VA_ARGS__ << "\n"; \
    return 1; } } while (0)
