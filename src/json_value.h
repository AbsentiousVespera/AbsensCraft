#pragma once

#include <map>
#include <cstddef>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace absenscraft
{
    struct JsonValue
    {
        using Array = std::vector<JsonValue>;
        using Object = std::map<std::string, JsonValue>;
        using Storage = std::variant<std::nullptr_t, bool, double, std::string, Array, Object>;

        Storage value = nullptr;
        JsonValue() = default;
        JsonValue(std::nullptr_t) : value(nullptr) {}
        JsonValue(bool input) : value(input) {}
        JsonValue(int input) : value(static_cast<double>(input)) {}
        JsonValue(unsigned input) : value(static_cast<double>(input)) {}
        JsonValue(double input) : value(input) {}
        JsonValue(const char* input) : value(std::string(input)) {}
        JsonValue(std::string input) : value(std::move(input)) {}
        JsonValue(Array input) : value(std::move(input)) {}
        JsonValue(Object input) : value(std::move(input)) {}

        const JsonValue* Find(const std::string& key) const;
        std::string StringOr(const std::string& fallback = {}) const;
        double NumberOr(double fallback = 0.0) const;
        bool BoolOr(bool fallback = false) const;
        const Array* AsArray() const;
        const Object* AsObject() const;
    };

    JsonValue ParseJson(const std::string& text);
    std::string WriteJson(const JsonValue& value, bool pretty = false);
}
