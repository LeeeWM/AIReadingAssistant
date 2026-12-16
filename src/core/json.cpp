#include "core/json.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace reader::json {
namespace {
struct Parser {
    std::string_view s;
    size_t i{};
    int depth{};

    void ws() {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) ++i;
    }
    bool literal(std::string_view word) {
        if (s.substr(i, word.size()) != word) return false;
        i += word.size();
        return true;
    }
    static void putUtf8(std::string& out, unsigned cp) {
        if (cp < 0x80) out += char(cp);
        else if (cp < 0x800) {
            out += char(0xC0 | (cp >> 6));
            out += char(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += char(0xE0 | (cp >> 12));
            out += char(0x80 | ((cp >> 6) & 0x3F));
            out += char(0x80 | (cp & 0x3F));
        } else {
            out += char(0xF0 | (cp >> 18));
            out += char(0x80 | ((cp >> 12) & 0x3F));
            out += char(0x80 | ((cp >> 6) & 0x3F));
            out += char(0x80 | (cp & 0x3F));
        }
    }
    bool hex4(unsigned& cp) {
        if (i + 4 > s.size()) return false;
        cp = 0;
        for (int k = 0; k < 4; ++k) {
            const char c = s[i++];
            cp <<= 4;
            if (c >= '0' && c <= '9') cp |= unsigned(c - '0');
            else if (c >= 'a' && c <= 'f') cp |= unsigned(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') cp |= unsigned(c - 'A' + 10);
            else return false;
        }
        return true;
    }
    bool string(std::string& out) {
        if (i >= s.size() || s[i] != '"') return false;
        ++i;
        while (i < s.size()) {
            const unsigned char c = static_cast<unsigned char>(s[i++]);
            if (c == '"') return true;
            if (c < 0x20) return false;
            if (c != '\\') { out += char(c); continue; }
            if (i >= s.size()) return false;
            const char e = s[i++];
            switch (e) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                unsigned cp{};
                if (!hex4(cp)) return false;
                if (cp >= 0xD800 && cp <= 0xDBFF) {
                    if (i + 2 > s.size() || s[i] != '\\' || s[i+1] != 'u') return false;
                    i += 2;
                    unsigned low{};
                    if (!hex4(low) || low < 0xDC00 || low > 0xDFFF) return false;
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                } else if (cp >= 0xDC00 && cp <= 0xDFFF) return false;
                putUtf8(out, cp);
                break;
            }
            default: return false;
            }
        }
        return false;
    }
    bool value(Value& out) {
        if (++depth > 64) return false;
        ws();
        if (i >= s.size()) return false;
        const char c = s[i];
        if (c == 'n') { if (!literal("null")) return false; out.kind = Value::Kind::Null; }
        else if (c == 't') { if (!literal("true")) return false; out.kind = Value::Kind::Bool; out.boolean = true; }
        else if (c == 'f') { if (!literal("false")) return false; out.kind = Value::Kind::Bool; out.boolean = false; }
        else if (c == '"') {
            out.kind = Value::Kind::String;
            if (!string(out.string)) return false;
        } else if (c == '[') {
            out.kind = Value::Kind::Array;
            ++i; ws();
            if (i < s.size() && s[i] == ']') { ++i; --depth; return true; }
            for (;;) {
                Value item;
                if (!value(item)) return false;
                out.array.push_back(std::move(item));
                ws();
                if (i >= s.size()) return false;
                if (s[i] == ',') { ++i; continue; }
                if (s[i] == ']') { ++i; break; }
                return false;
            }
        } else if (c == '{') {
            out.kind = Value::Kind::Object;
            ++i; ws();
            if (i < s.size() && s[i] == '}') { ++i; --depth; return true; }
            for (;;) {
                ws();
                std::string key;
                if (!string(key)) return false;
                ws();
                if (i >= s.size() || s[i] != ':') return false;
                ++i;
                Value item;
                if (!value(item)) return false;
                out.object.emplace_back(std::move(key), std::move(item));
                ws();
                if (i >= s.size()) return false;
                if (s[i] == ',') { ++i; continue; }
                if (s[i] == '}') { ++i; break; }
                return false;
            }
        } else if (c == '-' || (c >= '0' && c <= '9')) {
            const char* begin = s.data() + i;
            char* end{};
            const std::string copy(begin, s.size() - i);
            const double n = std::strtod(copy.c_str(), &end);
            if (end == copy.c_str()) return false;
            i += size_t(end - copy.c_str());
            out.kind = Value::Kind::Number;
            out.number = n;
        } else return false;
        --depth;
        return true;
    }
};
} // namespace

const Value* Value::find(std::string_view key) const {
    if (kind != Kind::Object) return nullptr;
    for (auto it = object.rbegin(); it != object.rend(); ++it)
        if (it->first == key) return &it->second;
    return nullptr;
}
const Value* Value::at(size_t index) const {
    return kind == Kind::Array && index < array.size() ? &array[index] : nullptr;
}

std::optional<Value> parse(std::string_view text) {
    Parser p{text};
    Value out;
    if (!p.value(out)) return std::nullopt;
    p.ws();
    if (p.i != text.size()) return std::nullopt;
    return out;
}

std::string quote(std::string_view utf8) {
    std::string out = "\"";
    for (const char ch : utf8) {
        const unsigned char c = static_cast<unsigned char>(ch);
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        default:
            if (c < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof buf, "\\u%04x", c);
                out += buf;
            } else out += ch;
        }
    }
    return out + "\"";
}

namespace {
void write(std::string& out, const Value& v) {
    switch (v.kind) {
    case Value::Kind::Null: out += "null"; break;
    case Value::Kind::Bool: out += v.boolean ? "true" : "false"; break;
    case Value::Kind::Number: {
        char buf[64];
        if (v.number == double(long long(v.number)) && std::abs(v.number) < 1e15)
            std::snprintf(buf, sizeof buf, "%lld", (long long)v.number);
        else std::snprintf(buf, sizeof buf, "%.17g", v.number);
        out += buf;
        break;
    }
    case Value::Kind::String: out += quote(v.string); break;
    case Value::Kind::Array:
        out += '[';
        for (size_t k = 0; k < v.array.size(); ++k) { if (k) out += ','; write(out, v.array[k]); }
        out += ']';
        break;
    case Value::Kind::Object:
        out += '{';
        for (size_t k = 0; k < v.object.size(); ++k) {
            if (k) out += ',';
            out += quote(v.object[k].first);
            out += ':';
            write(out, v.object[k].second);
        }
        out += '}';
        break;
    }
}
} // namespace

std::string serialize(const Value& value) {
    std::string out;
    write(out, value);
    return out;
}
} // namespace reader::json
