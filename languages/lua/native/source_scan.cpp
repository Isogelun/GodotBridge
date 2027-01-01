#include "source_scan.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace gb::lua {

namespace {

enum class Tok {
    Ident,
    Number,
    String,
    Symbol,
};

struct Token {
    Tok kind = Tok::Symbol;
    std::string_view text; /* 标识符和符号的原文 */
    std::string value;     /* 字符串字面量解码后的内容 */
    int64_t integer = 0;
    double number = 0.0;
    bool is_integer = false;
    int line = 0;

    bool is(std::string_view symbol) const { return kind == Tok::Symbol && text == symbol; }
    bool is_ident(std::string_view name) const { return kind == Tok::Ident && text == name; }
};

bool is_alpha(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

bool is_digit(char c)
{
    return c >= '0' && c <= '9';
}

bool is_alnum(char c)
{
    return is_alpha(c) || is_digit(c);
}

int hex_value(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

/* 读取 Lua 词法单元。遇到未结束的字符串或注释时停止并报告失败。 */
class Lexer {
public:
    Lexer(const char *data, size_t size) : src_(data, size) {}

    /* 返回 false 表示到达文件末尾或出错，出错原因见 error()。 */
    bool next(Token &out)
    {
        while (true) {
            skip_space();
            if (pos_ >= src_.size()) {
                return false;
            }
            if (src_[pos_] == '-' && pos_ + 1 < src_.size() && src_[pos_ + 1] == '-') {
                if (!skip_comment()) {
                    return false;
                }
                continue;
            }
            return read_token(out);
        }
    }

    const std::string &error() const { return error_; }

private:
    bool fail(std::string message)
    {
        error_ = std::move(message) + " at line " + std::to_string(line_);
        return false;
    }

    void skip_space()
    {
        while (pos_ < src_.size()) {
            const char c = src_[pos_];
            if (c == '\n') {
                ++line_;
                ++pos_;
            } else if (c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    /* 返回长括号的等号数量，不是长括号时返回 -1。位置保持在 '[' 上。 */
    int long_bracket_level() const
    {
        if (pos_ >= src_.size() || src_[pos_] != '[') {
            return -1;
        }
        size_t i = pos_ + 1;
        while (i < src_.size() && src_[i] == '=') {
            ++i;
        }
        if (i < src_.size() && src_[i] == '[') {
            return static_cast<int>(i - pos_ - 1);
        }
        return -1;
    }

    bool skip_long(int level, bool is_comment)
    {
        const std::string close = "]" + std::string(static_cast<size_t>(level), '=') + "]";
        const size_t start = pos_;
        pos_ += 2 + static_cast<size_t>(level);
        if (!is_comment && pos_ < src_.size() && src_[pos_] == '\n') {
            ++line_;
            ++pos_;
        }
        const size_t end = src_.find(close, pos_);
        if (end == std::string_view::npos) {
            pos_ = start;
            return fail("unterminated long bracket");
        }
        for (size_t i = pos_; i < end; ++i) {
            if (src_[i] == '\n') {
                ++line_;
            }
        }
        pos_ = end + close.size();
        return true;
    }

    bool skip_comment()
    {
        pos_ += 2;
        const int level = long_bracket_level();
        if (level >= 0) {
            return skip_long(level, true);
        }
        while (pos_ < src_.size() && src_[pos_] != '\n') {
            ++pos_;
        }
        return true;
    }

    bool read_token(Token &out)
    {
        const char c = src_[pos_];
        out = Token{};
        out.line = line_;

        if (is_alpha(c)) {
            const size_t start = pos_++;
            while (pos_ < src_.size() && is_alnum(src_[pos_])) {
                ++pos_;
            }
            out.kind = Tok::Ident;
            out.text = src_.substr(start, pos_ - start);
            return true;
        }
        if (is_digit(c) || (c == '.' && pos_ + 1 < src_.size() && is_digit(src_[pos_ + 1]))) {
            return read_number(out);
        }
        if (c == '"' || c == '\'') {
            return read_quoted(out, c);
        }
        if (c == '[') {
            const int level = long_bracket_level();
            if (level >= 0) {
                const size_t start = pos_;
                if (!skip_long(level, false)) {
                    return false;
                }
                out.kind = Tok::String;
                const size_t begin = start + 2 + static_cast<size_t>(level);
                out.value.assign(src_.substr(begin, pos_ - begin - 2 - static_cast<size_t>(level)));
                return true;
            }
        }
        static constexpr const char *kSymbols[] = {"...", "..", "==", "~=", "<=", ">=", "<<", ">>", "//", "::"};
        for (const char *symbol : kSymbols) {
            const size_t length = std::strlen(symbol);
            if (src_.compare(pos_, length, symbol) == 0) {
                out.kind = Tok::Symbol;
                out.text = src_.substr(pos_, length);
                pos_ += length;
                return true;
            }
        }
        out.kind = Tok::Symbol;
        out.text = src_.substr(pos_, 1);
        ++pos_;
        return true;
    }

    bool read_number(Token &out)
    {
        const size_t start = pos_;
        bool is_float = false;
        bool hexadecimal = false;
        if (src_[pos_] == '0' && pos_ + 1 < src_.size() && (src_[pos_ + 1] == 'x' || src_[pos_ + 1] == 'X')) {
            hexadecimal = true;
            pos_ += 2;
            while (pos_ < src_.size() && hex_value(src_[pos_]) >= 0) {
                ++pos_;
            }
            if (pos_ < src_.size() && src_[pos_] == '.') {
                is_float = true;
                ++pos_;
                while (pos_ < src_.size() && hex_value(src_[pos_]) >= 0) {
                    ++pos_;
                }
            }
            if (pos_ < src_.size() && (src_[pos_] == 'p' || src_[pos_] == 'P')) {
                is_float = true;
                ++pos_;
                if (pos_ < src_.size() && (src_[pos_] == '+' || src_[pos_] == '-')) {
                    ++pos_;
                }
                while (pos_ < src_.size() && is_digit(src_[pos_])) {
                    ++pos_;
                }
            }
        } else {
            while (pos_ < src_.size() && is_digit(src_[pos_])) {
                ++pos_;
            }
            if (pos_ < src_.size() && src_[pos_] == '.') {
                is_float = true;
                ++pos_;
                while (pos_ < src_.size() && is_digit(src_[pos_])) {
                    ++pos_;
                }
            }
            if (pos_ < src_.size() && (src_[pos_] == 'e' || src_[pos_] == 'E')) {
                is_float = true;
                ++pos_;
                if (pos_ < src_.size() && (src_[pos_] == '+' || src_[pos_] == '-')) {
                    ++pos_;
                }
                while (pos_ < src_.size() && is_digit(src_[pos_])) {
                    ++pos_;
                }
            }
        }
        const std::string text(src_.substr(start, pos_ - start));
        out.kind = Tok::Number;
        out.text = src_.substr(start, pos_ - start);
        if (!is_float) {
            out.integer = static_cast<int64_t>(std::strtoll(text.c_str(), nullptr, hexadecimal ? 16 : 10));
            out.is_integer = true;
        } else {
            out.number = std::strtod(text.c_str(), nullptr);
        }
        return true;
    }

    void utf8_encode(std::string &out, uint32_t code)
    {
        if (code < 0x80) {
            out.push_back(static_cast<char>(code));
        } else if (code < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (code >> 6)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
        } else if (code < 0x10000) {
            out.push_back(static_cast<char>(0xE0 | (code >> 12)));
            out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (code >> 18)));
            out.push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
        }
    }

    int read_hex_escape()
    {
        if (pos_ + 2 > src_.size()) {
            return -1;
        }
        const int high = hex_value(src_[pos_]);
        const int low = hex_value(src_[pos_ + 1]);
        if (high < 0 || low < 0) {
            return -1;
        }
        pos_ += 2;
        return (high << 4) | low;
    }

    bool read_quoted(Token &out, char quote)
    {
        const int start_line = line_;
        ++pos_;
        while (pos_ < src_.size()) {
            const char c = src_[pos_++];
            if (c == quote) {
                out.kind = Tok::String;
                return true;
            }
            if (c == '\n') {
                ++line_;
                continue;
            }
            if (c != '\\') {
                out.value.push_back(c);
                continue;
            }
            if (pos_ >= src_.size()) {
                break;
            }
            const char escape = src_[pos_++];
            switch (escape) {
            case 'a': out.value.push_back('\a'); break;
            case 'b': out.value.push_back('\b'); break;
            case 'f': out.value.push_back('\f'); break;
            case 'n': out.value.push_back('\n'); break;
            case 'r': out.value.push_back('\r'); break;
            case 't': out.value.push_back('\t'); break;
            case 'v': out.value.push_back('\v'); break;
            case '\\': out.value.push_back('\\'); break;
            case '"': out.value.push_back('"'); break;
            case '\'': out.value.push_back('\''); break;
            case '\n': ++line_; break;
            case '\r':
                if (pos_ < src_.size() && src_[pos_] == '\n') {
                    ++pos_;
                }
                ++line_;
                break;
            case 'z':
                while (pos_ < src_.size() && (src_[pos_] == ' ' || src_[pos_] == '\t' || src_[pos_] == '\n' ||
                                              src_[pos_] == '\r' || src_[pos_] == '\f' || src_[pos_] == '\v')) {
                    if (src_[pos_] == '\n') {
                        ++line_;
                    }
                    ++pos_;
                }
                break;
            case 'x': {
                const int value = read_hex_escape();
                if (value < 0) {
                    return fail("invalid hexadecimal escape");
                }
                out.value.push_back(static_cast<char>(value));
                break;
            }
            case 'u': {
                if (pos_ >= src_.size() || src_[pos_] != '{') {
                    return fail("invalid unicode escape");
                }
                ++pos_;
                uint32_t code = 0;
                int digits = 0;
                while (pos_ < src_.size() && src_[pos_] != '}') {
                    const int digit = hex_value(src_[pos_]);
                    if (digit < 0 || digits >= 8) {
                        return fail("invalid unicode escape");
                    }
                    code = (code << 4) | static_cast<uint32_t>(digit);
                    ++digits;
                    ++pos_;
                }
                if (pos_ >= src_.size() || digits == 0 || code > 0x7FFFFFFF) {
                    return fail("invalid unicode escape");
                }
                ++pos_;
                utf8_encode(out.value, code);
                break;
            }
            default:
                if (is_digit(escape)) {
                    int value = escape - '0';
                    int digits = 1;
                    while (digits < 3 && pos_ < src_.size() && is_digit(src_[pos_])) {
                        value = value * 10 + (src_[pos_] - '0');
                        ++digits;
                        ++pos_;
                    }
                    if (value > 255) {
                        return fail("invalid decimal escape");
                    }
                    out.value.push_back(static_cast<char>(value));
                } else {
                    return fail("invalid escape sequence");
                }
                break;
            }
        }
        line_ = start_line;
        return fail("unterminated string");
    }

    std::string_view src_;
    size_t pos_ = 0;
    int line_ = 1;
    std::string error_;
};

struct ClassInfo {
    std::string type_name;
    std::string native_base;
    std::string base_script;
};

struct ScannedProperty {
    std::string type_name;
    std::string name;
    GB_Value default_value{};
    /* 字符串默认值的存储，default_value.data.string 指向这里。 */
    std::string text;
    int line = 0;
};

struct ScannedMethod {
    std::string type_name;
    std::string name;
    int parameter_count = -1;
    int line = 0;
    std::vector<std::string> parameters;
};

struct ScanResult {
    std::unordered_map<std::string, ClassInfo> classes;
    std::vector<ScannedProperty> properties;
    std::vector<ScannedMethod> methods;
    std::vector<ScannedMethod> signals;
    std::string returned;
    std::string error;
};

bool to_value(const Token &token, GB_Value &out)
{
    out = GB_Value{};
    switch (token.kind) {
    case Tok::Number:
        if (token.is_integer) {
            out.type = GB_TYPE_INT;
            out.data.int_value = token.integer;
        } else {
            out.type = GB_TYPE_FLOAT;
            out.data.float_value = token.number;
        }
        return true;
    case Tok::String:
        out.type = GB_TYPE_STRING;
        /* 字符串只在扫描结果中短暂存活，由调用方立即复制。 */
        out.data.string = GB_Str{token.value.data(), static_cast<uint64_t>(token.value.size())};
        return true;
    default:
        return false;
    }
}

/* 字面量转为值。字符串内容复制到 out_text，value.data.string 指向 out_text。 */
bool literal_value(const std::vector<Token> &tokens, size_t index, GB_Value &out, std::string &out_text)
{
    if (index >= tokens.size()) {
        return false;
    }
    const Token &token = tokens[index];
    if (token.is("-") && index + 1 < tokens.size() && tokens[index + 1].kind == Tok::Number) {
        if (!to_value(tokens[index + 1], out)) {
            return false;
        }
        if (out.type == GB_TYPE_INT) {
            out.data.int_value = -out.data.int_value;
        } else {
            out.data.float_value = -out.data.float_value;
        }
        return true;
    }
    if (token.is_ident("true") || token.is_ident("false")) {
        out = GB_Value{};
        out.type = GB_TYPE_BOOL;
        out.data.bool_value = token.is_ident("true") ? 1 : 0;
        return true;
    }
    if (!to_value(token, out)) {
        return false;
    }
    if (out.type == GB_TYPE_STRING) {
        out_text = token.value;
        out.data.string = GB_Str{out_text.data(), static_cast<uint64_t>(out_text.size())};
    }
    return true;
}

/* 返回错误文本；空字符串表示扫描完成。 */
std::string run(const char *data, size_t size, ScanResult &result)
{
    Lexer lexer(data, size);
    std::vector<Token> tokens;
    Token token;
    while (lexer.next(token)) {
        tokens.push_back(token);
    }
    if (!lexer.error().empty()) {
        return lexer.error();
    }

    auto class_of = [&](const Token &t) -> ClassInfo * {
        const auto it = result.classes.find(std::string(t.text));
        return it == result.classes.end() ? nullptr : &it->second;
    };

    int depth = 0;
    for (size_t i = 0; i < tokens.size(); ++i) {
        const Token &t = tokens[i];
        if (t.kind != Tok::Ident) {
            continue;
        }
        if (t.text == "function") {
            /* 顶层：function Name:method(  /  function Name.method( */
            if (depth == 0 && i + 4 < tokens.size() && tokens[i + 1].kind == Tok::Ident &&
                (tokens[i + 2].is(":") || tokens[i + 2].is(".")) && tokens[i + 3].kind == Tok::Ident &&
                tokens[i + 4].is("(")) {
                if (ClassInfo *info = class_of(tokens[i + 1])) {
                    ScannedMethod method;
                    method.type_name = info->type_name;
                    method.name = std::string(tokens[i + 3].text);
                    method.line = tokens[i + 3].line;
                    int parentheses = 1;
                    int parameters = 0;
                    bool named = false;
                    for (size_t j = i + 5; j < tokens.size() && parentheses > 0; ++j) {
                        const Token &p = tokens[j];
                        if (p.is("(")) {
                            ++parentheses;
                        } else if (p.is(")")) {
                            --parentheses;
                        } else if (parentheses == 1 && p.is(",")) {
                            ++parameters;
                            named = false;
                        } else if (parentheses == 1 && !named) {
                            named = true;
                        }
                    }
                    method.parameter_count = named ? parameters + 1 : parameters;
                    result.methods.push_back(std::move(method));
                }
            }
            ++depth;
            continue;
        }
        if (t.text == "if" || t.text == "do" || t.text == "repeat") {
            ++depth;
            continue;
        }
        if (t.text == "end" || t.text == "until") {
            if (depth > 0) {
                --depth;
            }
            continue;
        }
        if (depth != 0) {
            continue;
        }

        /* local Name = class("TypeName"[, base]) */
        if (t.text == "local" && i + 4 < tokens.size() && tokens[i + 1].kind == Tok::Ident &&
            tokens[i + 2].is("=") && tokens[i + 3].is_ident("class") && tokens[i + 4].is("(") &&
            i + 5 < tokens.size() && tokens[i + 5].kind == Tok::String) {
            auto &info = result.classes[std::string(tokens[i + 1].text)];
            info.type_name = tokens[i + 5].value;
            if (i + 7 < tokens.size() && tokens[i + 6].is(",")) {
                if (tokens[i + 7].kind == Tok::String) {
                    info.native_base = tokens[i + 7].value;
                } else if (i + 10 < tokens.size() && tokens[i + 7].is_ident("require") &&
                           tokens[i + 8].is("(") && tokens[i + 9].kind == Tok::String && tokens[i + 10].is(")")) {
                    info.base_script = tokens[i + 9].value;
                }
            }
            continue;
        }
        if (i + 6 < tokens.size() && tokens[i + 1].is(".") && tokens[i + 2].kind == Tok::Ident &&
            tokens[i + 3].is("=") && tokens[i + 4].is_ident("signal") && tokens[i + 5].is("(") && class_of(t)) {
            ScannedMethod signal;
            signal.type_name = class_of(t)->type_name;
            signal.name = tokens[i + 2].text;
            signal.line = t.line;
            size_t j = i + 6;
            while (j < tokens.size() && tokens[j].kind == Tok::String) {
                signal.parameters.push_back(tokens[j++].value);
                if (j >= tokens.size() || !tokens[j].is(",")) break;
                ++j;
            }
            if (j >= tokens.size() || !tokens[j].is(")")) return "Expected literal signal argument names";
            result.signals.push_back(std::move(signal));
            continue;
        }
        /* Name.field = export(<literal>) */
        if (i + 6 < tokens.size() && tokens[i + 1].is(".") && tokens[i + 2].kind == Tok::Ident &&
            tokens[i + 3].is("=") && tokens[i + 4].is_ident("export") && tokens[i + 5].is("(")) {
            const auto *info = class_of(t);
            if (!info) continue;
            ScannedProperty property;
            property.type_name = info->type_name;
            property.name = tokens[i + 2].text;
            property.line = tokens[i + 2].line;
            const Token &value = tokens[i + 6];
            const size_t close = i + (value.is("-") ? 8 : 7);
            if (i + 9 < tokens.size() && tokens[i + 7].is("(") && tokens[i + 8].is(")") &&
                tokens[i + 9].is(")") && (value.is_ident("Array") || value.is_ident("Dictionary"))) {
                property.default_value.type = value.is_ident("Array") ? GB_TYPE_EMPTY_ARRAY : GB_TYPE_EMPTY_DICTIONARY;
            } else if (i + 7 < tokens.size() && value.is_ident("Resource") && tokens[i + 7].is(")")) {
                property.default_value.type = GB_TYPE_NULL_RESOURCE;
            } else if (close >= tokens.size() || !tokens[close].is(")") ||
                       !literal_value(tokens, i + 6, property.default_value, property.text)) {
                continue;
            }
            result.properties.push_back(std::move(property));
            continue;
        }
        /* return Name */
        if (t.text == "return" && i + 1 < tokens.size() && tokens[i + 1].kind == Tok::Ident) {
            result.returned = std::string(tokens[i + 1].text);
        }
    }
    return std::string();
}

} // namespace

GB_Status scan_source(const char *data, size_t size, GB_DeclarationVisitor visitor, void *user_data)
{
    if (visitor == nullptr) {
        return GB_ERROR_INVALID_ARGUMENT;
    }
    ScanResult result;
    const std::string error = run(data, size, result);
    if (!error.empty()) {
        GB_Declaration diagnostic{};
        diagnostic.kind = GB_DECLARATION_ERROR;
        diagnostic.data.error.message = {error.data(), error.size()};
        visitor(user_data, &diagnostic);
        return GB_ERROR_INVALID_MODULE;
    }

    auto it = result.classes.find(result.returned);
    if (it == result.classes.end()) return GB_OK; // Plain require() module.
    const auto &info = it->second;
    const auto &type_name = info.type_name;

    const auto to_str = [](const std::string &text) {
        return GB_Str{text.data(), static_cast<uint64_t>(text.size())};
    };
    GB_Declaration cls{};
    cls.kind = GB_DECLARATION_CLASS;
    cls.data.script_class = {to_str(type_name), to_str(info.native_base), to_str(info.base_script)};
    if (visitor(user_data, &cls)) return GB_OK;
    for (const auto &signal : result.signals) {
        if (signal.type_name != type_name) continue;
        std::vector<GB_Str> names;
        for (const auto &name : signal.parameters) names.push_back(to_str(name));
        GB_Declaration decl{};
        decl.kind = GB_DECLARATION_SIGNAL;
        decl.data.signal = {to_str(signal.name), names.data(), static_cast<uint32_t>(names.size()), signal.line};
        if (visitor(user_data, &decl)) return GB_OK;
    }
    for (const ScannedProperty &property : result.properties) {
        if (property.type_name != type_name) {
            continue;
        }
        GB_PropertyDecl decl{to_str(property.type_name), to_str(property.name), property.default_value, property.line};
        /* 容器移动后重新指向字符串存储，短字符串可能位于对象内部。 */
        if (decl.default_value.type == GB_TYPE_STRING) {
            decl.default_value.data.string = GB_Str{property.text.data(), static_cast<uint64_t>(property.text.size())};
        }
        GB_Declaration declaration{};
        declaration.kind = GB_DECLARATION_PROPERTY;
        declaration.data.property = decl;
        if (visitor(user_data, &declaration) != 0) {
            return GB_OK;
        }
    }
    for (const ScannedMethod &method : result.methods) {
        if (method.type_name != type_name) {
            continue;
        }
        GB_Declaration declaration{};
        declaration.kind = GB_DECLARATION_METHOD;
        declaration.data.method =
            GB_MethodDecl{to_str(method.type_name), to_str(method.name), method.parameter_count, method.line};
        if (visitor(user_data, &declaration) != 0) {
            return GB_OK;
        }
    }
    return GB_OK;
}

} // namespace gb::lua
