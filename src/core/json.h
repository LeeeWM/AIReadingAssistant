#pragma once
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace reader::json {
struct Value;
using Array = std::vector<Value>;
using Object = std::vector<std::pair<std::string, Value>>;

struct Value {
    enum class Kind { Null, Bool, Number, String, Array, Object } kind{Kind::Null};
    bool boolean{};
    double number{};
    std::string string;
    Array array;
    Object object;

    const Value* find(std::string_view key) const;
    const Value* at(size_t index) const;
    bool isNull() const { return kind == Kind::Null; }
    bool isString() const { return kind == Kind::String; }
    bool isObject() const { return kind == Kind::Object; }
    bool isArray() const { return kind == Kind::Array; }
    bool isNumber() const { return kind == Kind::Number; }
};

// Returns nullopt on malformed input or nesting deeper than 64.
std::optional<Value> parse(std::string_view text);
// JSON string literal including the surrounding quotes; valid UTF-8 passes through.
std::string quote(std::string_view utf8);
// Compact serialization; integers print without a decimal point.
std::string serialize(const Value& value);
} // namespace reader::json
