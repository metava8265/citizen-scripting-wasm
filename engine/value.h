#pragma once

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace engine
{
        struct Vector2
        {
                float x = 0.0f;
                float y = 0.0f;
        };

        struct Vector3
        {
                float x = 0.0f;
                float y = 0.0f;
                float z = 0.0f;

                float length() const
                {
                        return std::sqrt(x * x + y * y + z * z);
                }
        };

        struct Vector4
        {
                float x = 0.0f;
                float y = 0.0f;
                float z = 0.0f;
                float w = 0.0f;
        };

        enum class Kind : uint8_t
        {
                Nil,
                Bool,
                Int,
                Float,
                Text,
                Bytes,
                Array,
                Map,
                Vector,
                Ref,
        };

        class Value;
        using Args = std::vector<Value>;
        using Callable = std::function<Value(const Args & args)>;

        namespace detail
        {
                inline std::string refFor(std::shared_ptr<Callable> function);
                inline void hold(const std::string & reference);
                inline void release(const std::string & reference);
        }

        struct Function
        {
                std::shared_ptr<Callable> call;
        };

        class Value
        {
        public:
                Kind kind = Kind::Nil;
                bool flag = false;
                int64_t integer = 0;
                double number = 0.0;
                std::string text;
                std::vector<Value> items;
                std::vector<std::pair<Value, Value>> pairs;
                std::array<float, 4> vector{};
                int8_t vectorType = 0;
                uint8_t components = 0;
                std::shared_ptr<Callable> function;
                std::shared_ptr<std::string> held;

                Value() = default;
                Value(std::nullptr_t) {}
                Value(bool value) : kind(Kind::Bool), flag(value) {}
                Value(const char * value) : kind(value ? Kind::Text : Kind::Nil), text(value ? value : "") {}
                Value(std::string value) : kind(Kind::Text), text(std::move(value)) {}
                Value(std::string_view value) : kind(Kind::Text), text(value) {}
                Value(Vector2 value) : kind(Kind::Vector), vector{ value.x, value.y, 0.0f, 0.0f }, vectorType(20), components(2) {}
                Value(Vector3 value) : kind(Kind::Vector), vector{ value.x, value.y, value.z, 0.0f }, vectorType(21), components(3) {}
                Value(Vector4 value) : kind(Kind::Vector), vector{ value.x, value.y, value.z, value.w }, vectorType(22), components(4) {}
                Value(Function value) : kind(value.call ? Kind::Ref : Kind::Nil), function(std::move(value.call)) {}
                Value(std::vector<Value> values) : kind(Kind::Array), items(std::move(values)) {}

                template<typename T, std::enable_if_t<std::is_integral_v<T> && !std::is_same_v<T, bool>, int> = 0>
                Value(T value) : kind(Kind::Int), integer((int64_t)value) {}

                template<typename T, std::enable_if_t<std::is_floating_point_v<T>, int> = 0>
                Value(T value) : kind(Kind::Float), number((double)value) {}

                template<typename T>
                Value(const std::vector<T> & values) : kind(Kind::Array)
                {
                        for (const T & value : values)
                        {
                                items.emplace_back(value);
                        }
                }

                template<typename T>
                Value(const std::map<std::string, T> & values) : kind(Kind::Map)
                {
                        for (const auto & [key, value] : values)
                        {
                                pairs.emplace_back(Value(key), Value(value));
                        }
                }

                template<typename T>
                Value(const std::unordered_map<std::string, T> & values) : kind(Kind::Map)
                {
                        for (const auto & [key, value] : values)
                        {
                                pairs.emplace_back(Value(key), Value(value));
                        }
                }

                template<typename T>
                Value(const std::optional<T> & value)
                {
                        if (value)
                        {
                                *this = Value(*value);
                        }
                }

                static Value map()
                {
                        Value out;
                        out.kind = Kind::Map;
                        return out;
                }

                static Value array()
                {
                        Value out;
                        out.kind = Kind::Array;
                        return out;
                }

                static Value bytes(std::string_view bytes)
                {
                        Value out;
                        out.kind = Kind::Bytes;
                        out.text.assign(bytes);
                        return out;
                }

                static Value reference(std::string reference)
                {
                        Value out;
                        out.kind = Kind::Ref;
                        out.text = std::move(reference);
                        return out;
                }

                bool isNil() const
                {
                        return kind == Kind::Nil;
                }

                bool isText() const
                {
                        return kind == Kind::Text;
                }

                bool isNumber() const
                {
                        return kind == Kind::Int || kind == Kind::Float;
                }

                bool isMap() const
                {
                        return kind == Kind::Map;
                }

                bool isArray() const
                {
                        return kind == Kind::Array;
                }

                bool isRef() const
                {
                        return kind == Kind::Ref;
                }

                bool asBool(bool otherwise = false) const
                {
                        return kind == Kind::Bool ? flag : kind == Kind::Int ? integer != 0 : otherwise;
                }

                int64_t asInt(int64_t otherwise = 0) const
                {
                        if (kind == Kind::Int)
                        {
                                return integer;
                        }
                        if (kind == Kind::Float && std::isfinite(number) && std::fabs(number) < 9.2e18)
                        {
                                return (int64_t)number;
                        }
                        if (kind == Kind::Bool)
                        {
                                return flag ? 1 : 0;
                        }
                        return otherwise;
                }

                double asFloat(double otherwise = 0.0) const
                {
                        return kind == Kind::Float ? number : kind == Kind::Int ? (double)integer : otherwise;
                }

                const std::string & asText() const
                {
                        static const std::string empty;
                        return kind == Kind::Text || kind == Kind::Bytes ? text : empty;
                }

                size_t size() const
                {
                        return kind == Kind::Array ? items.size() : kind == Kind::Map ? pairs.size() : 0;
                }

                const Value & operator[](size_t index) const
                {
                        static const Value nil;
                        return kind == Kind::Array && index < items.size() ? items[index] : nil;
                }

                const Value & operator[](std::string_view key) const
                {
                        static const Value nil;
                        if (kind != Kind::Map)
                        {
                                return nil;
                        }
                        for (const auto & [name, value] : pairs)
                        {
                                if (name.kind == Kind::Text && name.text == key)
                                {
                                        return value;
                                }
                        }
                        return nil;
                }

                bool has(std::string_view key) const
                {
                        return std::any_of(pairs.begin(), pairs.end(), [&](const auto & pair) { return pair.first.kind == Kind::Text && pair.first.text == key; });
                }

                Value & set(std::string key, Value value)
                {
                        if (kind != Kind::Map)
                        {
                                *this = map();
                        }
                        for (auto & [name, existing] : pairs)
                        {
                                if (name.kind == Kind::Text && name.text == key)
                                {
                                        existing = std::move(value);
                                        return *this;
                                }
                        }
                        pairs.emplace_back(Value(std::move(key)), std::move(value));
                        return *this;
                }

                Value & push(Value value)
                {
                        if (kind != Kind::Array)
                        {
                                *this = array();
                        }
                        items.push_back(std::move(value));
                        return *this;
                }

                std::optional<Vector3> asVector3() const
                {
                        if (kind == Kind::Vector && components >= 3)
                        {
                                return Vector3{ vector[0], vector[1], vector[2] };
                        }
                        if (kind == Kind::Array && items.size() >= 3 && items[0].isNumber() && items[1].isNumber() && items[2].isNumber())
                        {
                                return Vector3{ (float)items[0].asFloat(), (float)items[1].asFloat(), (float)items[2].asFloat() };
                        }
                        const Value & x = (*this)["x"], & y = (*this)["y"], & z = (*this)["z"];
                        if (x.isNumber() && y.isNumber() && z.isNumber())
                        {
                                return Vector3{ (float)x.asFloat(), (float)y.asFloat(), (float)z.asFloat() };
                        }
                        return std::nullopt;
                }

                Value call(Args args) const;

                template<typename... T>
                Value operator()(T &&... args) const
                {
                        return call(Args{ Value(std::forward<T>(args))... });
                }
        };

        namespace msgpack
        {
                constexpr int NESTING_MOST = 32;
                constexpr int8_t EXT_FUNCTION_REF = 10;
                constexpr size_t FUNCTION_REF_MOST = 96;

                inline void big(std::string & out, uint64_t value, int size)
                {
                        for (int shift = (size - 1) * 8; shift >= 0; shift -= 8)
                        {
                                out += (char)(value >> shift);
                        }
                }

                inline void sized(std::string & out, uint8_t small, uint8_t b8, uint8_t b16, uint8_t b32, size_t size, size_t smallMost)
                {
                        if (size <= smallMost && small)
                        {
                                out += (char)(small | size);
                        }
                        else if (size <= 0xFF && b8)
                        {
                                out += (char)b8;
                                big(out, size, 1);
                        }
                        else if (size <= 0xFFFF)
                        {
                                out += (char)b16;
                                big(out, size, 2);
                        }
                        else
                        {
                                out += (char)b32;
                                big(out, size, 4);
                        }
                }

                inline void pack(std::string & out, const Value & value, int depth = 0)
                {
                        if (depth > NESTING_MOST)
                        {
                                out += (char)0xC0;
                                return;
                        }
                        switch (value.kind)
                        {
                        case Kind::Nil:
                                out += (char)0xC0;
                                break;
                        case Kind::Bool:
                                out += (char)(value.flag ? 0xC3 : 0xC2);
                                break;
                        case Kind::Int:
                                if (value.integer >= 0 && value.integer <= 0x7F)
                                {
                                        out += (char)value.integer;
                                }
                                else if (value.integer < 0 && value.integer >= -32)
                                {
                                        out += (char)(int8_t)value.integer;
                                }
                                else
                                {
                                        out += (char)0xD3;
                                        big(out, (uint64_t)value.integer, 8);
                                }
                                break;
                        case Kind::Float:
                        {
                                uint64_t bits = 0;
                                memcpy(&bits, &value.number, sizeof(bits));
                                out += (char)0xCB;
                                big(out, bits, 8);
                                break;
                        }
                        case Kind::Text:
                                sized(out, 0xA0, 0xD9, 0xDA, 0xDB, value.text.size(), 31);
                                out += value.text;
                                break;
                        case Kind::Bytes:
                                sized(out, 0, 0xC4, 0xC5, 0xC6, value.text.size(), 0);
                                out += value.text;
                                break;
                        case Kind::Array:
                                sized(out, 0x90, 0, 0xDC, 0xDD, value.items.size(), 15);
                                for (const Value & item : value.items)
                                {
                                        pack(out, item, depth + 1);
                                }
                                break;
                        case Kind::Map:
                                sized(out, 0x80, 0, 0xDE, 0xDF, value.pairs.size(), 15);
                                for (const auto & [key, item] : value.pairs)
                                {
                                        pack(out, key, depth + 1);
                                        pack(out, item, depth + 1);
                                }
                                break;
                        case Kind::Vector:
                        {
                                size_t size = value.components * sizeof(float);
                                out += (char)(size == 8 ? 0xD7 : size == 16 ? 0xD8 : 0xC7);
                                if (size != 8 && size != 16)
                                {
                                        out += (char)size;
                                }
                                out += (char)value.vectorType;
                                for (int i = 0; i < value.components; i++)
                                {
                                        char bytes[4];
                                        memcpy(bytes, &value.vector[i], 4);
                                        out.append(bytes, 4);
                                }
                                break;
                        }
                        case Kind::Ref:
                        {
                                std::string reference = value.function ? detail::refFor(value.function) : value.text;
                                if (reference.empty() || reference.size() > FUNCTION_REF_MOST)
                                {
                                        out += (char)0xC0;
                                        break;
                                }
                                out += (char)0xC7;
                                out += (char)reference.size();
                                out += (char)EXT_FUNCTION_REF;
                                out += reference;
                                break;
                        }
                        }
                }

                inline std::string packArgs(const Args & args)
                {
                        std::string out;
                        sized(out, 0x90, 0, 0xDC, 0xDD, args.size(), 15);
                        for (const Value & arg : args)
                        {
                                pack(out, arg);
                        }
                        return out;
                }

                struct Reader
                {
                        std::string_view data;
                        size_t at = 0;
                        bool failed = false;

                        bool has(size_t size)
                        {
                                failed = failed || size > data.size() - at;
                                return !failed;
                        }

                        uint64_t read(int size)
                        {
                                uint64_t value = 0;
                                if (!has((size_t)size))
                                {
                                        return 0;
                                }
                                for (int i = 0; i < size; i++)
                                {
                                        value = (value << 8) | (uint8_t)data[at++];
                                }
                                return value;
                        }

                        std::string_view take(size_t size)
                        {
                                if (!has(size))
                                {
                                        return {};
                                }
                                std::string_view out = data.substr(at, size);
                                at += size;
                                return out;
                        }

                        Value extension(int8_t type, std::string_view bytes)
                        {
                                if (type == EXT_FUNCTION_REF)
                                {
                                        if (bytes.empty() || bytes.size() > FUNCTION_REF_MOST)
                                        {
                                                return {};
                                        }
                                        Value out = Value::reference(std::string(bytes));
                                        detail::hold(out.text);
                                        out.held = std::shared_ptr<std::string>(new std::string(out.text), [](std::string * reference)
                                        {
                                                detail::release(*reference);
                                                delete reference;
                                        });
                                        return out;
                                }
                                if (type < 20 || type > 23 || bytes.size() % 4 != 0 || bytes.size() > 16)
                                {
                                        return {};
                                }
                                Value out;
                                out.kind = Kind::Vector;
                                out.vectorType = type;
                                out.components = (uint8_t)(bytes.size() / 4);
                                for (size_t i = 0; i < out.components; i++)
                                {
                                        memcpy(&out.vector[i], bytes.data() + i * 4, 4);
                                }
                                return out;
                        }

                        Value next(int depth = 0)
                        {
                                if (!has(1) || depth > NESTING_MOST)
                                {
                                        failed = true;
                                        return {};
                                }
                                uint8_t lead = (uint8_t)data[at++];
                                if (lead <= 0x7F)
                                {
                                        return Value((int64_t)lead);
                                }
                                if (lead >= 0xE0)
                                {
                                        return Value((int64_t)(int8_t)lead);
                                }
                                if ((lead & 0xE0) == 0xA0)
                                {
                                        return Value(std::string(take(lead & 0x1F)));
                                }
                                if ((lead & 0xF0) == 0x90)
                                {
                                        return items(lead & 0x0F, depth);
                                }
                                if ((lead & 0xF0) == 0x80)
                                {
                                        return pairs(lead & 0x0F, depth);
                                }
                                switch (lead)
                                {
                                case 0xC0:
                                        return {};
                                case 0xC2:
                                        return Value(false);
                                case 0xC3:
                                        return Value(true);
                                case 0xC4:
                                case 0xC5:
                                case 0xC6:
                                        return Value::bytes(take(read(1 << (lead - 0xC4))));
                                case 0xC7:
                                case 0xC8:
                                case 0xC9:
                                {
                                        size_t size = read(1 << (lead - 0xC7));
                                        int8_t type = (int8_t)read(1);
                                        return extension(type, take(size));
                                }
                                case 0xCA:
                                {
                                        uint32_t bits = (uint32_t)read(4);
                                        float value = 0.0f;
                                        memcpy(&value, &bits, 4);
                                        return Value((double)value);
                                }
                                case 0xCB:
                                {
                                        uint64_t bits = read(8);
                                        double value = 0.0;
                                        memcpy(&value, &bits, 8);
                                        return Value(value);
                                }
                                case 0xCC:
                                case 0xCD:
                                case 0xCE:
                                case 0xCF:
                                        return Value((int64_t)read(1 << (lead - 0xCC)));
                                case 0xD0:
                                        return Value((int64_t)(int8_t)read(1));
                                case 0xD1:
                                        return Value((int64_t)(int16_t)read(2));
                                case 0xD2:
                                        return Value((int64_t)(int32_t)read(4));
                                case 0xD3:
                                        return Value((int64_t)read(8));
                                case 0xD4:
                                case 0xD5:
                                case 0xD6:
                                case 0xD7:
                                case 0xD8:
                                {
                                        int8_t type = (int8_t)read(1);
                                        return extension(type, take((size_t)1 << (lead - 0xD4)));
                                }
                                case 0xD9:
                                case 0xDA:
                                case 0xDB:
                                        return Value(std::string(take(read(1 << (lead - 0xD9)))));
                                case 0xDC:
                                case 0xDD:
                                        return items(read(lead == 0xDC ? 2 : 4), depth);
                                case 0xDE:
                                case 0xDF:
                                        return pairs(read(lead == 0xDE ? 2 : 4), depth);
                                default:
                                        failed = true;
                                        return {};
                                }
                        }

                        Value items(uint64_t count, int depth)
                        {
                                Value out = Value::array();
                                if (count > data.size() - at)
                                {
                                        failed = true;
                                        return out;
                                }
                                for (uint64_t i = 0; i < count && !failed; i++)
                                {
                                        out.items.push_back(next(depth + 1));
                                }
                                return out;
                        }

                        Value pairs(uint64_t count, int depth)
                        {
                                Value out = Value::map();
                                if (count > data.size() - at)
                                {
                                        failed = true;
                                        return out;
                                }
                                for (uint64_t i = 0; i < count && !failed; i++)
                                {
                                        Value key = next(depth + 1);
                                        Value item = next(depth + 1);
                                        out.pairs.emplace_back(std::move(key), std::move(item));
                                }
                                return out;
                        }
                };

                inline std::optional<Value> unpack(std::string_view data)
                {
                        Reader reader{ data };
                        Value out = reader.next();
                        if (reader.failed)
                        {
                                return std::nullopt;
                        }
                        return out;
                }

                inline Args unpackArgs(std::string_view data)
                {
                        std::optional<Value> all = unpack(data);
                        return all && all->isArray() ? std::move(all->items) : Args{};
                }
        }

        namespace json
        {
                inline void quote(std::string & out, std::string_view text)
                {
                        out += '"';
                        for (unsigned char c : text)
                        {
                                switch (c)
                                {
                                case '"':
                                        out += "\\\"";
                                        break;
                                case '\\':
                                        out += "\\\\";
                                        break;
                                case '\n':
                                        out += "\\n";
                                        break;
                                case '\r':
                                        out += "\\r";
                                        break;
                                case '\t':
                                        out += "\\t";
                                        break;
                                default:
                                        if (c < 0x20)
                                        {
                                                char escaped[8];
                                                snprintf(escaped, sizeof(escaped), "\\u%04x", c);
                                                out += escaped;
                                        }
                                        else
                                        {
                                                out += (char)c;
                                        }
                                }
                        }
                        out += '"';
                }

                inline void number(std::string & out, double value)
                {
                        if (!std::isfinite(value))
                        {
                                out += "null";
                                return;
                        }
                        char text[32];
                        auto [end, failed] = std::to_chars(text, text + sizeof(text), value);
                        out.append(text, failed == std::errc() ? end : text);
                }

                inline void encode(std::string & out, const Value & value, int depth = 0)
                {
                        if (depth > msgpack::NESTING_MOST)
                        {
                                out += "null";
                                return;
                        }
                        switch (value.kind)
                        {
                        case Kind::Nil:
                        case Kind::Ref:
                                out += "null";
                                break;
                        case Kind::Bool:
                                out += value.flag ? "true" : "false";
                                break;
                        case Kind::Int:
                                out += std::to_string(value.integer);
                                break;
                        case Kind::Float:
                                number(out, value.number);
                                break;
                        case Kind::Text:
                        case Kind::Bytes:
                                quote(out, value.text);
                                break;
                        case Kind::Vector:
                                out += '[';
                                for (int i = 0; i < value.components; i++)
                                {
                                        out += i ? "," : "";
                                        number(out, value.vector[i]);
                                }
                                out += ']';
                                break;
                        case Kind::Array:
                                out += '[';
                                for (size_t i = 0; i < value.items.size(); i++)
                                {
                                        out += i ? "," : "";
                                        encode(out, value.items[i], depth + 1);
                                }
                                out += ']';
                                break;
                        case Kind::Map:
                                out += '{';
                                for (size_t i = 0; i < value.pairs.size(); i++)
                                {
                                        out += i ? "," : "";
                                        const Value & key = value.pairs[i].first;
                                        quote(out, key.isText() ? key.text : key.kind == Kind::Int ? std::to_string(key.integer) : std::string());
                                        out += ':';
                                        encode(out, value.pairs[i].second, depth + 1);
                                }
                                out += '}';
                                break;
                        }
                }

                inline std::string encode(const Value & value)
                {
                        std::string out;
                        encode(out, value);
                        return out;
                }

                struct Parser
                {
                        std::string_view text;
                        size_t at = 0;
                        bool failed = false;

                        void space()
                        {
                                while (at < text.size() && (text[at] == ' ' || text[at] == '\t' || text[at] == '\n' || text[at] == '\r'))
                                {
                                        at++;
                                }
                        }

                        bool eat(char c)
                        {
                                space();
                                if (at < text.size() && text[at] == c)
                                {
                                        at++;
                                        return true;
                                }
                                return false;
                        }

                        uint32_t hex4()
                        {
                                uint32_t code = 0;
                                if (at + 4 > text.size() || std::from_chars(text.data() + at, text.data() + at + 4, code, 16).ptr != text.data() + at + 4)
                                {
                                        failed = true;
                                        return 0;
                                }
                                at += 4;
                                return code;
                        }

                        std::string string()
                        {
                                std::string out;
                                at++;
                                while (at < text.size() && text[at] != '"' && !failed)
                                {
                                        char c = text[at++];
                                        if (c != '\\')
                                        {
                                                out += c;
                                                continue;
                                        }
                                        char escaped = at < text.size() ? text[at++] : '\0';
                                        switch (escaped)
                                        {
                                        case 'n':
                                                out += '\n';
                                                break;
                                        case 't':
                                                out += '\t';
                                                break;
                                        case 'r':
                                                out += '\r';
                                                break;
                                        case 'b':
                                                out += '\b';
                                                break;
                                        case 'f':
                                                out += '\f';
                                                break;
                                        case 'u':
                                        {
                                                uint32_t code = hex4();
                                                if (code >= 0xD800 && code <= 0xDBFF && at + 1 < text.size() && text[at] == '\\' && text[at + 1] == 'u')
                                                {
                                                        at += 2;
                                                        uint32_t low = hex4();
                                                        code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
                                                }
                                                if (code < 0x80)
                                                {
                                                        out += (char)code;
                                                }
                                                else if (code < 0x800)
                                                {
                                                        out += (char)(0xC0 | (code >> 6));
                                                        out += (char)(0x80 | (code & 0x3F));
                                                }
                                                else if (code < 0x10000)
                                                {
                                                        out += (char)(0xE0 | (code >> 12));
                                                        out += (char)(0x80 | ((code >> 6) & 0x3F));
                                                        out += (char)(0x80 | (code & 0x3F));
                                                }
                                                else
                                                {
                                                        out += (char)(0xF0 | (code >> 18));
                                                        out += (char)(0x80 | ((code >> 12) & 0x3F));
                                                        out += (char)(0x80 | ((code >> 6) & 0x3F));
                                                        out += (char)(0x80 | (code & 0x3F));
                                                }
                        
                                                break;
                                        }
                                        default:
                                                out += escaped;
                                        }
                                }
                                failed = failed || at >= text.size();
                                at++;
                                return out;
                        }

                        Value next(int depth = 0)
                        {
                                space();
                                if (at >= text.size() || depth > msgpack::NESTING_MOST)
                                {
                                        failed = true;
                                        return {};
                                }
                                char c = text[at];
                                if (c == '{')
                                {
                                        at++;
                                        Value out = Value::map();
                                        if (eat('}'))
                                        {
                                                return out;
                                        }
                                        do
                                        {
                                                space();
                                                if (at >= text.size() || text[at] != '"')
                                                {
                                                        failed = true;
                                                        return out;
                                                }
                                                std::string key = string();
                                                if (!eat(':'))
                                                {
                                                        failed = true;
                                                        return out;
                                                }
                                                out.pairs.emplace_back(Value(std::move(key)), next(depth + 1));
                                        }
                                        while (!failed && eat(','));
                                        failed = failed || !eat('}');
                                        return out;
                                }
                                if (c == '[')
                                {
                                        at++;
                                        Value out = Value::array();
                                        if (eat(']'))
                                        {
                                                return out;
                                        }
                                        do
                                        {
                                                out.items.push_back(next(depth + 1));
                                        }
                                        while (!failed && eat(','));
                                        failed = failed || !eat(']');
                                        return out;
                                }
                                if (c == '"')
                                {
                                        return Value(string());
                                }
                                for (auto [word, value] : { std::pair<std::string_view, Value>{ "true", Value(true) }, { "false", Value(false) }, { "null", Value() } })
                                {
                                        if (text.substr(at, word.size()) == word)
                                        {
                                                at += word.size();
                                                return value;
                                        }
                                }
                                size_t end = at;
                                bool fraction = false;
                                while (end < text.size() && (std::isdigit((unsigned char)text[end]) || text[end] == '-' || text[end] == '+' || text[end] == '.' || text[end] == 'e' || text[end] == 'E'))
                                {
                                        fraction = fraction || text[end] == '.' || text[end] == 'e' || text[end] == 'E';
                                        end++;
                                }
                                if (end == at)
                                {
                                        failed = true;
                                        return {};
                                }
                                std::string_view digits = text.substr(at, end - at);
                                at = end;
                                if (!fraction)
                                {
                                        int64_t whole = 0;
                                        if (std::from_chars(digits.data(), digits.data() + digits.size(), whole).ec == std::errc())
                                        {
                                                return Value(whole);
                                        }
                                }
                                double number = 0.0;
                                failed = std::from_chars(digits.data(), digits.data() + digits.size(), number).ec != std::errc();
                                return Value(number);
                        }
                };

                inline std::optional<Value> decode(std::string_view text)
                {
                        Parser parser{ text };
                        Value out = parser.next();
                        parser.space();
                        if (parser.failed || parser.at != text.size())
                        {
                                return std::nullopt;
                        }
                        return out;
                }
        }

        inline std::string describe(const Value & value)
        {
                return value.isText() ? value.text : value.kind == Kind::Ref ? "function " + value.text : json::encode(value);
        }

        template<typename T>
        struct Convert
        {
                static T from(const Value & value)
                {
                        if constexpr (std::is_same_v<T, bool>)
                        {
                                return value.asBool();
                        }
                        else if constexpr (std::is_integral_v<T>)
                        {
                                return (T)value.asInt();
                        }
                        else if constexpr (std::is_floating_point_v<T>)
                        {
                                return (T)value.asFloat();
                        }
                        else if constexpr (std::is_same_v<T, std::string>)
                        {
                                return value.isText() || value.kind == Kind::Bytes ? value.text : value.isNil() ? std::string() : describe(value);
                        }
                        else if constexpr (std::is_same_v<T, Vector3>)
                        {
                                return value.asVector3().value_or(Vector3{});
                        }
                        else if constexpr (std::is_same_v<T, Value>)
                        {
                                return value;
                        }
                        else
                        {
                                static_assert(sizeof(T) == 0, "engine::to can't make this type from a Value");
                        }
                }
        };

        template<typename T>
        struct Convert<std::optional<T>>
        {
                static std::optional<T> from(const Value & value)
                {
                        return value.isNil() ? std::nullopt : std::optional<T>(Convert<T>::from(value));
                }
        };

        template<typename T>
        struct Convert<std::vector<T>>
        {
                static std::vector<T> from(const Value & value)
                {
                        std::vector<T> out;
                        for (const Value & item : value.items)
                        {
                                out.push_back(Convert<T>::from(item));
                        }
                        return out;
                }
        };

        template<typename T>
        struct Convert<std::map<std::string, T>>
        {
                static std::map<std::string, T> from(const Value & value)
                {
                        std::map<std::string, T> out;
                        for (const auto & [key, item] : value.pairs)
                        {
                                out[Convert<std::string>::from(key)] = Convert<T>::from(item);
                        }
                        return out;
                }
        };

        template<typename T>
        T to(const Value & value)
        {
                return Convert<std::decay_t<T>>::from(value);
        }

        template<typename T>
        T argument(const Args & args, size_t index)
        {
                static const Value nil;
                return to<T>(index < args.size() ? args[index] : nil);
        }
}
