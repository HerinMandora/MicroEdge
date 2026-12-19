#pragma once
#include <charconv>
#include <cstdlib>
#include <json.h>
#include <memory>
#include <ostream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace edge::json {
using Value = json_value_s;
using Document = std::unique_ptr<Value, decltype(&std::free)>;
inline Document parse(std::string_view bytes) {
    // Bound the recursive parser's stack, respecting delimiters inside strings.
    if (bytes.size() > 3 * 1024 * 1024)
        throw std::invalid_argument("JSON too large");
    int depth = 0;
    bool quoted = false, escape = false;
    for (char c : bytes) {
        if (escape) {
            escape = false;
            continue;
        }
        if (quoted && c == '\\') {
            escape = true;
            continue;
        }
        if (c == '"')
            quoted = !quoted;
        if (quoted)
            continue;
        if ((c == '{' || c == '[') && ++depth > 40)
            throw std::invalid_argument("JSON nesting limit");
        if ((c == '}' || c == ']') && --depth < 0)
            throw std::invalid_argument("Unbalanced JSON");
    }
    Document doc(json_parse(bytes.data(), bytes.size()), &std::free);
    if (!doc)
        throw std::invalid_argument("Malformed JSON");
    return doc;
}
inline const Value *find(const Value &v, std::string_view key) {
    auto obj = json_value_as_object(const_cast<Value *>(&v));
    if (!obj)
        throw std::invalid_argument("Expected JSON object");
    for (auto e = obj->start; e; e = e->next)
        if (std::string_view(e->name->string, e->name->string_size) == key)
            return e->value;
    return nullptr;
}
inline const Value &get(const Value &v, std::string_view k) {
    auto p = find(v, k);
    if (!p)
        throw std::invalid_argument("Missing JSON field " + std::string(k));
    return *p;
}
inline std::string_view string(const Value &v) {
    auto s = json_value_as_string(const_cast<Value *>(&v));
    if (!s)
        throw std::invalid_argument("Expected JSON string");
    return {s->string, s->string_size};
}
inline std::string_view number(const Value &v) {
    auto n = json_value_as_number(const_cast<Value *>(&v));
    if (!n)
        throw std::invalid_argument("Expected JSON number");
    return {n->number, n->number_size};
}
template <class T> T integer(std::string_view s) {
    T v{};
    auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (ec != std::errc{} || p != s.data() + s.size())
        throw std::invalid_argument("Expected bounded integer");
    return v;
}
template <class F> void each(const Value &v, F &&fn) {
    auto a = json_value_as_array(const_cast<Value *>(&v));
    if (!a)
        throw std::invalid_argument("Expected JSON array");
    for (auto e = a->start; e; e = e->next)
        fn(*e->value);
}
inline void quote(std::ostream &out, std::string_view s) {
    constexpr char hex[] = "0123456789abcdef";
    out << '"';
    for (unsigned char c : s) {
        if (c == '"' || c == '\\')
            out << '\\' << c;
        else if (c < 32)
            out << "\\u00" << hex[c / 16] << hex[c % 16];
        else
            out << c;
    }
    out << '"';
}
} // namespace edge::json
