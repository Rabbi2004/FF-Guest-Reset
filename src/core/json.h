// Minimal, dependency-free JSON value with parser and pretty printer.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ffg {

class Json {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };
    using Array = std::vector<Json>;
    using Object = std::vector<std::pair<std::string, Json>>;

    Json() = default;
    Json(std::nullptr_t) {}
    Json(bool b) : type_(Type::Bool), bool_(b) {}
    Json(int v) : type_(Type::Number), num_(static_cast<double>(v)) {}
    Json(int64_t v) : type_(Type::Number), num_(static_cast<double>(v)) {}
    Json(uint64_t v) : type_(Type::Number), num_(static_cast<double>(v)) {}
    Json(double v) : type_(Type::Number), num_(v) {}
    Json(const char* s) : type_(Type::String), str_(s ? s : "") {}
    Json(std::string s) : type_(Type::String), str_(std::move(s)) {}
    Json(std::string_view s) : type_(Type::String), str_(s) {}
    Json(Array a) : type_(Type::Array), arr_(std::move(a)) {}
    Json(Object o) : type_(Type::Object), obj_(std::move(o)) {}

    static Json object() { return Json(Object{}); }
    static Json array() { return Json(Array{}); }

    Type type() const { return type_; }
    bool is_null() const { return type_ == Type::Null; }
    bool is_bool() const { return type_ == Type::Bool; }
    bool is_number() const { return type_ == Type::Number; }
    bool is_string() const { return type_ == Type::String; }
    bool is_array() const { return type_ == Type::Array; }
    bool is_object() const { return type_ == Type::Object; }

    bool as_bool(bool def = false) const { return type_ == Type::Bool ? bool_ : def; }
    double as_double(double def = 0.0) const { return type_ == Type::Number ? num_ : def; }
    int64_t as_int(int64_t def = 0) const { return type_ == Type::Number ? static_cast<int64_t>(num_) : def; }
    uint64_t as_uint(uint64_t def = 0) const {
        if (type_ != Type::Number || num_ < 0) return def;
        return static_cast<uint64_t>(num_);
    }
    const std::string& as_string() const {
        static const std::string empty;
        return type_ == Type::String ? str_ : empty;
    }
    std::string as_string(std::string_view def) const { return type_ == Type::String ? str_ : std::string(def); }
    const Array& as_array() const {
        static const Array empty;
        return type_ == Type::Array ? arr_ : empty;
    }
    Array& as_array_mut() {
        if (type_ != Type::Array) {
            type_ = Type::Array;
            arr_.clear();
        }
        return arr_;
    }
    const Object& as_object() const {
        static const Object empty;
        return type_ == Type::Object ? obj_ : empty;
    }
    Object& as_object_mut() {
        if (type_ != Type::Object) {
            type_ = Type::Object;
            obj_.clear();
        }
        return obj_;
    }

    const Json* find(std::string_view key) const {
        if (type_ != Type::Object) return nullptr;
        for (const auto& kv : obj_) {
            if (kv.first == key) return &kv.second;
        }
        return nullptr;
    }
    Json* find_mut(std::string_view key) {
        if (type_ != Type::Object) return nullptr;
        for (auto& kv : obj_) {
            if (kv.first == key) return &kv.second;
        }
        return nullptr;
    }
    std::string get_string(std::string_view key, std::string_view def = "") const {
        const Json* j = find(key);
        return (j && j->is_string()) ? j->as_string() : std::string(def);
    }
    int64_t get_int(std::string_view key, int64_t def = 0) const {
        const Json* j = find(key);
        return (j && j->is_number()) ? j->as_int() : def;
    }
    double get_double(std::string_view key, double def = 0.0) const {
        const Json* j = find(key);
        return (j && j->is_number()) ? j->as_double() : def;
    }
    uint64_t get_uint(std::string_view key, uint64_t def = 0) const {
        const Json* j = find(key);
        return (j && j->is_number()) ? j->as_uint() : def;
    }
    bool get_bool(std::string_view key, bool def = false) const {
        const Json* j = find(key);
        return (j && j->is_bool()) ? j->as_bool() : def;
    }

    Json& set(std::string key, Json value) {
        as_object_mut();
        for (auto& kv : obj_) {
            if (kv.first == key) {
                kv.second = std::move(value);
                return *this;
            }
        }
        obj_.emplace_back(std::move(key), std::move(value));
        return *this;
    }
    void push(Json v) { as_array_mut().push_back(std::move(v)); }

    std::string dump(int indent = 2) const;
    static std::optional<Json> parse(std::string_view text, std::string* error = nullptr);

    bool operator==(const Json& o) const;
    bool operator!=(const Json& o) const { return !(*this == o); }

private:
    Type type_ = Type::Null;
    bool bool_ = false;
    double num_ = 0.0;
    std::string str_;
    Array arr_;
    Object obj_;
};

std::string json_escape(std::string_view s);

}  // namespace ffg
