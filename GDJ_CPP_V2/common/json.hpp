#pragma once
// 경량 순수 C++20 JSON 파서 및 직렬화기 (외부 헤더 의존성 없음)
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <map>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

namespace gdj {

class JsonValue;
using JsonArray = std::vector<JsonValue>;
using JsonObject = std::map<std::string, JsonValue>;

class JsonValue {
public:
    enum class Type { Null, Bool, Int, Double, String, Array, Object };

    JsonValue() : data_(nullptr) {}
    JsonValue(std::nullptr_t) : data_(nullptr) {}
    JsonValue(bool b) : data_(b) {}
    JsonValue(int i) : data_(static_cast<int64_t>(i)) {}
    JsonValue(int64_t i) : data_(i) {}
    JsonValue(double d) : data_(d) {}
    JsonValue(const char* s) : data_(std::string(s ? s : "")) {}
    JsonValue(std::string s) : data_(std::move(s)) {}
    JsonValue(JsonArray arr) : data_(std::move(arr)) {}
    JsonValue(JsonObject obj) : data_(std::move(obj)) {}

    static JsonValue object() { return JsonValue(JsonObject{}); }
    static JsonValue array() { return JsonValue(JsonArray{}); }

    Type type() const {
        if (std::holds_alternative<std::nullptr_t>(data_)) return Type::Null;
        if (std::holds_alternative<bool>(data_)) return Type::Bool;
        if (std::holds_alternative<int64_t>(data_)) return Type::Int;
        if (std::holds_alternative<double>(data_)) return Type::Double;
        if (std::holds_alternative<std::string>(data_)) return Type::String;
        if (std::holds_alternative<JsonArray>(data_)) return Type::Array;
        return Type::Object;
    }

    bool is_null() const { return type() == Type::Null; }
    bool is_bool() const { return type() == Type::Bool; }
    bool is_number() const { return type() == Type::Int || type() == Type::Double; }
    bool is_string() const { return type() == Type::String; }
    bool is_array() const { return type() == Type::Array; }
    bool is_object() const { return type() == Type::Object; }

    bool as_bool(bool def = false) const {
        if (auto p = std::get_if<bool>(&data_)) return *p;
        return def;
    }
    int64_t as_int(int64_t def = 0) const {
        if (auto p = std::get_if<int64_t>(&data_)) return *p;
        if (auto p = std::get_if<double>(&data_)) return static_cast<int64_t>(*p);
        if (auto p = std::get_if<std::string>(&data_)) {
            try { return std::stoll(*p); } catch (...) { return def; }
        }
        return def;
    }
    double as_double(double def = 0.0) const {
        if (auto p = std::get_if<double>(&data_)) return *p;
        if (auto p = std::get_if<int64_t>(&data_)) return static_cast<double>(*p);
        return def;
    }
    std::string as_string(const std::string& def = "") const {
        if (auto p = std::get_if<std::string>(&data_)) return *p;
        if (auto p = std::get_if<int64_t>(&data_)) return std::to_string(*p);
        if (auto p = std::get_if<double>(&data_)) return std::to_string(*p);
        if (auto p = std::get_if<bool>(&data_)) return *p ? "true" : "false";
        return def;
    }
    const JsonArray& as_array() const {
        static const JsonArray empty;
        if (auto p = std::get_if<JsonArray>(&data_)) return *p;
        return empty;
    }
    JsonArray& as_array_mut() {
        if (!is_array()) data_ = JsonArray{};
        return std::get<JsonArray>(data_);
    }
    const JsonObject& as_object() const {
        static const JsonObject empty;
        if (auto p = std::get_if<JsonObject>(&data_)) return *p;
        return empty;
    }
    JsonObject& as_object_mut() {
        if (!is_object()) data_ = JsonObject{};
        return std::get<JsonObject>(data_);
    }

    bool contains(const std::string& key) const {
        if (auto p = std::get_if<JsonObject>(&data_)) {
            return p->find(key) != p->end();
        }
        return false;
    }

    const JsonValue& get(const std::string& key) const {
        static const JsonValue null_val;
        if (auto p = std::get_if<JsonObject>(&data_)) {
            auto it = p->find(key);
            if (it != p->end()) return it->second;
        }
        return null_val;
    }

    std::string get_string(const std::string& key, const std::string& def = "") const {
        const auto& v = get(key);
        return v.is_null() ? def : v.as_string(def);
    }

    bool get_bool(const std::string& key, bool def = false) const {
        const auto& v = get(key);
        return v.is_bool() ? v.as_bool(def) : def;
    }

    int64_t get_int(const std::string& key, int64_t def = 0) const {
        const auto& v = get(key);
        return v.is_number() ? v.as_int(def) : def;
    }

    JsonValue& operator[](const std::string& key) {
        return as_object_mut()[key];
    }

    void push_back(JsonValue v) {
        as_array_mut().push_back(std::move(v));
    }

    static std::string escape_str(const std::string& s) {
        std::string out = "\"";
        out.reserve(s.size() + 8);
        for (unsigned char c : s) {
            switch (c) {
                case '"': out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\b': out += "\\b"; break;
                case '\f': out += "\\f"; break;
                case '\n': out += "\\n"; break;
                case '\r': out += "\\r"; break;
                case '\t': out += "\\t"; break;
                default:
                    if (c < 0x20) {
                        char buf[8];
                        std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                        out += buf;
                    } else {
                        out += static_cast<char>(c);
                    }
            }
        }
        out += '"';
        return out;
    }

    std::string dump(int indent = -1, int depth = 0) const {
        switch (type()) {
            case Type::Null: return "null";
            case Type::Bool: return std::get<bool>(data_) ? "true" : "false";
            case Type::Int: return std::to_string(std::get<int64_t>(data_));
            case Type::Double: {
                double d = std::get<double>(data_);
                if (!std::isfinite(d)) return "null";
                char buf[64];
                std::snprintf(buf, sizeof(buf), "%.15g", d);
                return buf;
            }
            case Type::String: return escape_str(std::get<std::string>(data_));
            case Type::Array: {
                const auto& arr = std::get<JsonArray>(data_);
                if (arr.empty()) return "[]";
                std::string out = "[";
                for (size_t i = 0; i < arr.size(); ++i) {
                    if (i > 0) out += ",";
                    if (indent >= 0) out += "\n" + std::string((depth + 1) * indent, ' ');
                    out += arr[i].dump(indent, depth + 1);
                }
                if (indent >= 0) out += "\n" + std::string(depth * indent, ' ');
                out += "]";
                return out;
            }
            case Type::Object: {
                const auto& obj = std::get<JsonObject>(data_);
                if (obj.empty()) return "{}";
                std::string out = "{";
                bool first = true;
                for (const auto& [k, v] : obj) {
                    if (!first) out += ",";
                    first = false;
                    if (indent >= 0) out += "\n" + std::string((depth + 1) * indent, ' ');
                    out += escape_str(k);
                    out += (indent >= 0) ? ": " : ":";
                    out += v.dump(indent, depth + 1);
                }
                if (indent >= 0) out += "\n" + std::string(depth * indent, ' ');
                out += "}";
                return out;
            }
        }
        return "null";
    }

    static bool parse(const std::string& src, JsonValue& out, std::string* err = nullptr) {
        size_t pos = 0;
        // UTF-8 BOM 제거
        if (src.size() >= 3 &&
            static_cast<unsigned char>(src[0]) == 0xEF &&
            static_cast<unsigned char>(src[1]) == 0xBB &&
            static_cast<unsigned char>(src[2]) == 0xBF) {
            pos = 3;
        }
        try {
            out = parse_val(src, pos);
            skip_ws(src, pos);
            return true;
        } catch (const std::exception& e) {
            if (err) *err = e.what();
            return false;
        }
    }

private:
    std::variant<std::nullptr_t, bool, int64_t, double, std::string, JsonArray, JsonObject> data_;

    static void skip_ws(const std::string& s, size_t& pos) {
        while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\r' || s[pos] == '\n')) {
            ++pos;
        }
    }

    static void append_utf8(std::string& out, uint32_t cp) {
        if (cp <= 0x7F) {
            out += static_cast<char>(cp);
        } else if (cp <= 0x7FF) {
            out += static_cast<char>(0xC0 | ((cp >> 6) & 0x1F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else if (cp <= 0xFFFF) {
            out += static_cast<char>(0xE0 | ((cp >> 12) & 0x0F));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | ((cp >> 18) & 0x07));
            out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }

    static uint32_t parse_hex4(const std::string& s, size_t& pos) {
        if (pos + 4 > s.size()) throw std::runtime_error("Invalid unicode escape");
        uint32_t val = 0;
        for (int i = 0; i < 4; ++i) {
            char c = s[pos++];
            val <<= 4;
            if (c >= '0' && c <= '9') val |= (c - '0');
            else if (c >= 'a' && c <= 'f') val |= (c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') val |= (c - 'A' + 10);
            else throw std::runtime_error("Invalid hex digit");
        }
        return val;
    }

    static std::string parse_string(const std::string& s, size_t& pos) {
        if (pos >= s.size() || s[pos] != '"') throw std::runtime_error("Expected '\"'");
        ++pos;
        std::string out;
        while (pos < s.size()) {
            char c = s[pos++];
            if (c == '"') return out;
            if (c == '\\') {
                if (pos >= s.size()) throw std::runtime_error("Unterminated escape");
                char e = s[pos++];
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
                        uint32_t cp = parse_hex4(s, pos);
                        if (cp >= 0xD800 && cp <= 0xDBFF && pos + 6 <= s.size() && s[pos] == '\\' && s[pos + 1] == 'u') {
                            pos += 2;
                            uint32_t low = parse_hex4(s, pos);
                            cp = 0x10000 + (((cp - 0xD800) << 10) | (low - 0xDC00));
                        }
                        append_utf8(out, cp);
                        break;
                    }
                    default: out += e; break;
                }
            } else {
                out += c;
            }
        }
        throw std::runtime_error("Unterminated string");
    }

    static JsonValue parse_val(const std::string& s, size_t& pos) {
        skip_ws(s, pos);
        if (pos >= s.size()) throw std::runtime_error("Unexpected end of JSON");
        char c = s[pos];
        if (c == '"') return JsonValue(parse_string(s, pos));
        if (c == '{') {
            ++pos;
            JsonObject obj;
            skip_ws(s, pos);
            if (pos < s.size() && s[pos] == '}') { ++pos; return JsonValue(std::move(obj)); }
            while (true) {
                skip_ws(s, pos);
                std::string k = parse_string(s, pos);
                skip_ws(s, pos);
                if (pos >= s.size() || s[pos] != ':') throw std::runtime_error("Expected ':'");
                ++pos;
                obj[std::move(k)] = parse_val(s, pos);
                skip_ws(s, pos);
                if (pos < s.size() && s[pos] == ',') { ++pos; continue; }
                if (pos < s.size() && s[pos] == '}') { ++pos; break; }
                throw std::runtime_error("Expected ',' or '}'");
            }
            return JsonValue(std::move(obj));
        }
        if (c == '[') {
            ++pos;
            JsonArray arr;
            skip_ws(s, pos);
            if (pos < s.size() && s[pos] == ']') { ++pos; return JsonValue(std::move(arr)); }
            while (true) {
                arr.push_back(parse_val(s, pos));
                skip_ws(s, pos);
                if (pos < s.size() && s[pos] == ',') { ++pos; continue; }
                if (pos < s.size() && s[pos] == ']') { ++pos; break; }
                throw std::runtime_error("Expected ',' or ']'");
            }
            return JsonValue(std::move(arr));
        }
        if (s.compare(pos, 4, "true") == 0) { pos += 4; return JsonValue(true); }
        if (s.compare(pos, 5, "false") == 0) { pos += 5; return JsonValue(false); }
        if (s.compare(pos, 4, "null") == 0) { pos += 4; return JsonValue(nullptr); }
        if (c == '-' || (c >= '0' && c <= '9')) {
            size_t start = pos;
            if (s[pos] == '-') ++pos;
            while (pos < s.size() && std::isdigit(static_cast<unsigned char>(s[pos]))) ++pos;
            bool is_float = false;
            if (pos < s.size() && s[pos] == '.') {
                is_float = true;
                ++pos;
                while (pos < s.size() && std::isdigit(static_cast<unsigned char>(s[pos]))) ++pos;
            }
            if (pos < s.size() && (s[pos] == 'e' || s[pos] == 'E')) {
                is_float = true;
                ++pos;
                if (pos < s.size() && (s[pos] == '+' || s[pos] == '-')) ++pos;
                while (pos < s.size() && std::isdigit(static_cast<unsigned char>(s[pos]))) ++pos;
            }
            std::string num_str = s.substr(start, pos - start);
            if (is_float) return JsonValue(std::stod(num_str));
            return JsonValue(static_cast<int64_t>(std::stoll(num_str)));
        }
        throw std::runtime_error("Unexpected character in JSON");
    }
};

} // namespace gdj
