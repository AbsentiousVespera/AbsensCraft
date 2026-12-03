#include "json_value.h"

#include <cmath>
#include <iomanip>
#include <cstdlib>
#include <sstream>
#include <stdexcept>

namespace absenscraft
{
    const JsonValue* JsonValue::Find(const std::string& key) const
    {
        const auto* object = AsObject();
        if (!object) return nullptr;
        const auto it = object->find(key);
        return it == object->end() ? nullptr : &it->second;
    }

    std::string JsonValue::StringOr(const std::string& fallback) const
    {
        const auto* string = std::get_if<std::string>(&value);
        return string ? *string : fallback;
    }

    double JsonValue::NumberOr(double fallback) const
    {
        const auto* number = std::get_if<double>(&value);
        return number ? *number : fallback;
    }

    bool JsonValue::BoolOr(bool fallback) const
    {
        const auto* boolean = std::get_if<bool>(&value);
        return boolean ? *boolean : fallback;
    }

    const JsonValue::Array* JsonValue::AsArray() const { return std::get_if<Array>(&value); }
    const JsonValue::Object* JsonValue::AsObject() const { return std::get_if<Object>(&value); }

    namespace
    {
        class Parser
        {
        public:
            explicit Parser(const std::string& input) : input_(input) {}
            JsonValue Parse()
            {
                JsonValue value = ReadValue();
                Space();
                if (position_ != input_.size()) Fail("Unexpected characters after JSON value");
                return value;
            }
        private:
            const std::string& input_;
            size_t position_ = 0;
            [[noreturn]] void Fail(const char* message) const
            {
                throw std::runtime_error(std::string(message) + " at byte " + std::to_string(position_));
            }
            void Space()
            {
                while (position_ < input_.size() && (input_[position_] == ' ' || input_[position_] == '\t' || input_[position_] == '\r' || input_[position_] == '\n')) ++position_;
            }
            bool Take(char ch)
            {
                Space();
                if (position_ < input_.size() && input_[position_] == ch) { ++position_; return true; }
                return false;
            }
            void Expect(char ch) { if (!Take(ch)) Fail("Malformed JSON"); }
            static void AppendUtf8(std::string& out, unsigned codepoint)
            {
                if (codepoint <= 0x7f) out.push_back(static_cast<char>(codepoint));
                else if (codepoint <= 0x7ff) { out.push_back(static_cast<char>(0xc0 | (codepoint >> 6))); out.push_back(static_cast<char>(0x80 | (codepoint & 0x3f))); }
                else if (codepoint <= 0xffff) { out.push_back(static_cast<char>(0xe0 | (codepoint >> 12))); out.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f))); out.push_back(static_cast<char>(0x80 | (codepoint & 0x3f))); }
                else { out.push_back(static_cast<char>(0xf0 | (codepoint >> 18))); out.push_back(static_cast<char>(0x80 | ((codepoint >> 12) & 0x3f))); out.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f))); out.push_back(static_cast<char>(0x80 | (codepoint & 0x3f))); }
            }
            unsigned Hex4()
            {
                unsigned value = 0;
                for (int i = 0; i < 4; ++i)
                {
                    if (position_ >= input_.size()) Fail("Incomplete Unicode escape");
                    const char ch = input_[position_++];
                    value <<= 4;
                    if (ch >= '0' && ch <= '9') value |= static_cast<unsigned>(ch - '0');
                    else if (ch >= 'a' && ch <= 'f') value |= static_cast<unsigned>(ch - 'a' + 10);
                    else if (ch >= 'A' && ch <= 'F') value |= static_cast<unsigned>(ch - 'A' + 10);
                    else Fail("Invalid Unicode escape");
                }
                return value;
            }
            std::string String()
            {
                Expect('"');
                std::string result;
                while (position_ < input_.size())
                {
                    const unsigned char ch = static_cast<unsigned char>(input_[position_++]);
                    if (ch == '"') return result;
                    if (ch < 0x20) Fail("Control character in JSON string");
                    if (ch != '\\') { result.push_back(static_cast<char>(ch)); continue; }
                    if (position_ >= input_.size()) Fail("Incomplete string escape");
                    switch (input_[position_++])
                    {
                    case '"': result.push_back('"'); break;
                    case '\\': result.push_back('\\'); break;
                    case '/': result.push_back('/'); break;
                    case 'b': result.push_back('\b'); break;
                    case 'f': result.push_back('\f'); break;
                    case 'n': result.push_back('\n'); break;
                    case 'r': result.push_back('\r'); break;
                    case 't': result.push_back('\t'); break;
                    case 'u':
                    {
                        unsigned cp = Hex4();
                        if (cp >= 0xd800 && cp <= 0xdbff)
                        {
                            if (position_ + 2 > input_.size() || input_[position_] != '\\' || input_[position_ + 1] != 'u') Fail("Missing low surrogate");
                            position_ += 2;
                            const unsigned low = Hex4();
                            if (low < 0xdc00 || low > 0xdfff) Fail("Invalid low surrogate");
                            cp = 0x10000 + ((cp - 0xd800) << 10) + (low - 0xdc00);
                        }
                        else if (cp >= 0xdc00 && cp <= 0xdfff) Fail("Unexpected low surrogate");
                        AppendUtf8(result, cp);
                        break;
                    }
                    default: Fail("Invalid string escape");
                    }
                }
                Fail("Unterminated JSON string");
            }
            JsonValue ReadValue()
            {
                Space();
                if (position_ >= input_.size()) Fail("Expected JSON value");
                const char ch = input_[position_];
                if (ch == '"') return JsonValue(String());
                if (ch == '{')
                {
                    ++position_;
                    JsonValue::Object object;
                    if (Take('}')) return object;
                    do
                    {
                        Space();
                        if (position_ >= input_.size() || input_[position_] != '"') Fail("Expected object key");
                        std::string key = String();
                        Expect(':');
                        if (!object.emplace(std::move(key), ReadValue()).second) Fail("Duplicate object key");
                    } while (Take(','));
                    Expect('}');
                    return object;
                }
                if (ch == '[')
                {
                    ++position_;
                    JsonValue::Array array;
                    if (Take(']')) return array;
                    do { array.push_back(ReadValue()); } while (Take(','));
                    Expect(']');
                    return array;
                }
                if (input_.compare(position_, 4, "true") == 0) { position_ += 4; return true; }
                if (input_.compare(position_, 5, "false") == 0) { position_ += 5; return false; }
                if (input_.compare(position_, 4, "null") == 0) { position_ += 4; return nullptr; }
                const size_t start = position_;
                if (input_[position_] == '-') ++position_;
                if (position_ >= input_.size()) Fail("Invalid number");
                if (input_[position_] == '0') ++position_;
                else
                {
                    if (input_[position_] < '1' || input_[position_] > '9') Fail("Invalid number");
                    while (position_ < input_.size() && input_[position_] >= '0' && input_[position_] <= '9') ++position_;
                }
                if (position_ < input_.size() && input_[position_] == '.')
                {
                    ++position_;
                    const size_t decimalStart = position_;
                    while (position_ < input_.size() && input_[position_] >= '0' && input_[position_] <= '9') ++position_;
                    if (position_ == decimalStart) Fail("Invalid number fraction");
                }
                if (position_ < input_.size() && (input_[position_] == 'e' || input_[position_] == 'E'))
                {
                    ++position_;
                    if (position_ < input_.size() && (input_[position_] == '+' || input_[position_] == '-')) ++position_;
                    const size_t expStart = position_;
                    while (position_ < input_.size() && input_[position_] >= '0' && input_[position_] <= '9') ++position_;
                    if (position_ == expStart) Fail("Invalid number exponent");
                }
                const double number = std::stod(input_.substr(start, position_ - start));
                if (!std::isfinite(number)) Fail("Non-finite JSON number");
                return number;
            }
        };

        void Escape(std::ostringstream& out, const std::string& string)
        {
            out << '"';
            for (unsigned char ch : string)
            {
                switch (ch)
                {
                case '"': out << "\\\""; break;
                case '\\': out << "\\\\"; break;
                case '\b': out << "\\b"; break;
                case '\f': out << "\\f"; break;
                case '\n': out << "\\n"; break;
                case '\r': out << "\\r"; break;
                case '\t': out << "\\t"; break;
                default: if (ch < 0x20) out << "\\u" << std::hex << std::setw(4) << std::setfill('0') << static_cast<int>(ch) << std::dec; else out << static_cast<char>(ch);
                }
            }
            out << '"';
        }

        void Write(std::ostringstream& out, const JsonValue& value, bool pretty, int depth)
        {
            const auto indent = [&](int amount) { if (pretty) out << std::string(static_cast<size_t>(amount) * 2, ' '); };
            if (std::holds_alternative<std::nullptr_t>(value.value)) out << "null";
            else if (const auto* boolean = std::get_if<bool>(&value.value)) out << (*boolean ? "true" : "false");
            else if (const auto* number = std::get_if<double>(&value.value))
            {
                // The shortest text that reads back as exactly the same double (0.85 stays 0.85, not 0.84999999999999998).
                std::ostringstream text;
                for (int digits = 15; digits <= 17; ++digits)
                {
                    text.str({});
                    text << std::setprecision(digits) << *number;
                    if (std::strtod(text.str().c_str(), nullptr) == *number) break;
                }
                out << text.str();
            }
            else if (const auto* string = std::get_if<std::string>(&value.value)) Escape(out, *string);
            else if (const auto* array = std::get_if<JsonValue::Array>(&value.value))
            {
                out << '[';
                for (size_t i = 0; i < array->size(); ++i) { if (i) out << ','; if (pretty) out << '\n'; indent(depth + 1); Write(out, (*array)[i], pretty, depth + 1); }
                if (pretty && !array->empty()) { out << '\n'; indent(depth); } out << ']';
            }
            else
            {
                const auto& object = std::get<JsonValue::Object>(value.value);
                out << '{'; size_t i = 0;
                for (const auto& entry : object) { if (i++) out << ','; if (pretty) out << '\n'; indent(depth + 1); Escape(out, entry.first); out << (pretty ? ": " : ":"); Write(out, entry.second, pretty, depth + 1); }
                if (pretty && !object.empty()) { out << '\n'; indent(depth); } out << '}';
            }
        }
    }

    JsonValue ParseJson(const std::string& text) { return Parser(text).Parse(); }
    std::string WriteJson(const JsonValue& value, bool pretty)
    {
        std::ostringstream out;
        Write(out, value, pretty, 0);
        return out.str();
    }
}
