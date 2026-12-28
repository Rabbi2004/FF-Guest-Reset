#include "core/json.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace ffg {

std::string json_escape(std::string_view s) {
    std::string out;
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
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    return out;
}

namespace {

void dump_value(const Json& v, int indent, int depth, std::string& out) {
    auto newline = [&](int d) {
        if (indent > 0) {
            out.push_back('\n');
            out.append(static_cast<size_t>(d * indent), ' ');
        }
    };
    switch (v.type()) {
        case Json::Type::Null: out += "null"; break;
        case Json::Type::Bool: out += v.as_bool() ? "true" : "false"; break;
        case Json::Type::Number: {
            double d = v.as_double();
            if (std::isfinite(d) && d == std::floor(d) && std::fabs(d) < 9.0e15) {
                char buf[32];
                std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(d));
                out += buf;
            } else {
                char buf[40];
                std::snprintf(buf, sizeof(buf), "%.17g", d);
                out += buf;
            }
            break;
        }
        case Json::Type::String:
            out.push_back('"');
            out += json_escape(v.as_string());
            out.push_back('"');
            break;
        case Json::Type::Array: {
            const auto& a = v.as_array();
            if (a.empty()) {
                out += "[]";
                break;
            }
            out.push_back('[');
            for (size_t i = 0; i < a.size(); ++i) {
                if (i) out.push_back(',');
                newline(depth + 1);
                dump_value(a[i], indent, depth + 1, out);
            }
            newline(depth);
            out.push_back(']');
            break;
        }
        case Json::Type::Object: {
            const auto& o = v.as_object();
            if (o.empty()) {
                out += "{}";
                break;
            }
            out.push_back('{');
            for (size_t i = 0; i < o.size(); ++i) {
                if (i) out.push_back(',');
                newline(depth + 1);
                out.push_back('"');
                out += json_escape(o[i].first);
                out += (indent > 0 ? "\": " : "\":");
                dump_value(o[i].second, indent, depth + 1, out);
            }
            newline(depth);
            out.push_back('}');
            break;
        }
    }
}

struct Parser {
    std::string_view s;
    size_t i = 0;
    std::string err;

    void ws() {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) ++i;
    }
    bool fail(const std::string& e) {
        if (err.empty()) err = e + " at offset " + std::to_string(i);
        return false;
    }
    static void append_utf8(std::string& out, uint32_t cp) {
        if (cp <= 0x7F) {
            out.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FF) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp <= 0xFFFF) {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }
    bool hex4(uint32_t& out) {
        if (i + 4 > s.size()) return false;
        out = 0;
        for (int k = 0; k < 4; ++k) {
            char c = s[i++];
            out <<= 4;
            if (c >= '0' && c <= '9') out |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') out |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') out |= static_cast<uint32_t>(c - 'A' + 10);
            else return false;
        }
        return true;
    }
    bool parse_string(std::string& out) {
        if (i >= s.size() || s[i] != '"') return fail("expected string");
        ++i;
        out.clear();
        while (i < s.size()) {
            unsigned char c = static_cast<unsigned char>(s[i++]);
            if (c == '"') return true;
            if (c == '\\') {
                if (i >= s.size()) return fail("bad escape");
                char e = s[i++];
                switch (e) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        uint32_t cp = 0;
                        if (!hex4(cp)) return fail("bad \\u escape");
                        if (cp >= 0xD800 && cp <= 0xDBFF) {
                            if (i + 2 <= s.size() && s[i] == '\\' && s[i + 1] == 'u') {
                                i += 2;
                                uint32_t lo = 0;
                                if (!hex4(lo) || lo < 0xDC00 || lo > 0xDFFF) return fail("bad surrogate pair");
                                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                            } else {
                                return fail("lone high surrogate");
                            }
                        } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                            return fail("lone low surrogate");
                        }
                        append_utf8(out, cp);
                        break;
                    }
                    default: return fail("unknown escape");
                }
            } else if (c < 0x20) {
                return fail("control character in string");
            } else {
                out.push_back(static_cast<char>(c));
            }
        }
        return fail("unterminated string");
    }
    bool parse_value(Json& out, int depth) {
        if (depth > 64) return fail("nesting too deep");
        ws();
        if (i >= s.size()) return fail("unexpected end");
        char c = s[i];
        if (c == '"') {
            std::string str;
            if (!parse_string(str)) return false;
            out = Json(std::move(str));
            return true;
        }
        if (c == '{') {
            ++i;
            Json obj = Json::object();
            ws();
            if (i < s.size() && s[i] == '}') {
                ++i;
                out = std::move(obj);
                return true;
            }
            for (;;) {
                ws();
                std::string key;
                if (!parse_string(key)) return false;
                ws();
                if (i >= s.size() || s[i] != ':') return fail("expected ':'");
                ++i;
                Json val;
                if (!parse_value(val, depth + 1)) return false;
                obj.set(std::move(key), std::move(val));
                ws();
                if (i < s.size() && s[i] == ',') {
                    ++i;
                    continue;
                }
                if (i < s.size() && s[i] == '}') {
                    ++i;
                    break;
                }
                return fail("expected ',' or '}'");
            }
            out = std::move(obj);
            return true;
        }
        if (c == '[') {
            ++i;
            Json arr = Json::array();
            ws();
            if (i < s.size() && s[i] == ']') {
                ++i;
                out = std::move(arr);
                return true;
            }
            for (;;) {
                Json val;
                if (!parse_value(val, depth + 1)) return false;
                arr.push(std::move(val));
                ws();
                if (i < s.size() && s[i] == ',') {
                    ++i;
                    continue;
                }
                if (i < s.size() && s[i] == ']') {
                    ++i;
                    break;
                }
                return fail("expected ',' or ']'");
            }
            out = std::move(arr);
            return true;
        }
        if (s.substr(i, 4) == "true") {
            i += 4;
            out = Json(true);
            return true;
        }
        if (s.substr(i, 5) == "false") {
            i += 5;
            out = Json(false);
            return true;
        }
        if (s.substr(i, 4) == "null") {
            i += 4;
            out = Json(nullptr);
            return true;
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            size_t start = i;
            if (s[i] == '-') ++i;
            if (i >= s.size() || s[i] < '0' || s[i] > '9') return fail("bad number");
            while (i < s.size() && s[i] >= '0' && s[i] <= '9') ++i;
            if (i < s.size() && s[i] == '.') {
                ++i;
                if (i >= s.size() || s[i] < '0' || s[i] > '9') return fail("bad number");
                while (i < s.size() && s[i] >= '0' && s[i] <= '9') ++i;
            }
            if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
                ++i;
                if (i < s.size() && (s[i] == '+' || s[i] == '-')) ++i;
                if (i >= s.size() || s[i] < '0' || s[i] > '9') return fail("bad exponent");
                while (i < s.size() && s[i] >= '0' && s[i] <= '9') ++i;
            }
            std::string tok(s.substr(start, i - start));
            out = Json(std::strtod(tok.c_str(), nullptr));
            return true;
        }
        return fail("unexpected character");
    }
};

}  // namespace

std::string Json::dump(int indent) const {
    std::string out;
    dump_value(*this, indent, 0, out);
    return out;
}

std::optional<Json> Json::parse(std::string_view text, std::string* error) {
    Parser p{text};
    Json val;
    if (!p.parse_value(val, 0)) {
        if (error) *error = p.err;
        return std::nullopt;
    }
    p.ws();
    if (p.i != text.size()) {
        if (error) *error = "trailing characters at offset " + std::to_string(p.i);
        return std::nullopt;
    }
    return val;
}

bool Json::operator==(const Json& o) const {
    if (type_ != o.type_) return false;
    switch (type_) {
        case Type::Null: return true;
        case Type::Bool: return bool_ == o.bool_;
        case Type::Number: return num_ == o.num_;
        case Type::String: return str_ == o.str_;
        case Type::Array: return arr_ == o.arr_;
        case Type::Object: return obj_ == o.obj_;
    }
    return false;
}

}  // namespace ffg
