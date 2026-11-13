#include "Analyzer.h"

#include <algorithm>
#include <charconv>
#include <cstdint>

namespace {
    using Semantic::ConstantValue;
    using Semantic::ExactNumber;
    using Semantic::Fraction;
    using Semantic::ValueKind;

    int Digit(char ch) {
        if (ch >= '0' && ch <= '9') return ch - '0';
        if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
        if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
        return -1;
    }

    std::string Trim(std::string value) {
        const auto first = value.find_first_not_of('0');
        if (first == std::string::npos) return "0";
        value.erase(0, first);
        return value;
    }

    int Compare(std::string_view a, std::string_view b) {
        if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
        return a.compare(b);
    }

    std::string Add(std::string_view a, std::string_view b) {
        std::string result;
        std::size_t i = a.size(), j = b.size();
        int carry = 0;
        while (i || j || carry) {
            if (i) carry += a[--i] - '0';
            if (j) carry += b[--j] - '0';
            result.push_back(static_cast<char>('0' + carry % 10));
            carry /= 10;
        }
        std::reverse(result.begin(), result.end());
        return result;
    }

    std::string Subtract(std::string_view a, std::string_view b) {
        std::string result(a);
        std::size_t j = b.size();
        int borrow = 0;
        for (std::size_t i = a.size(); i > 0; --i) {
            int digit = a[i - 1] - '0' - borrow;
            if (j) digit -= b[--j] - '0';
            borrow = digit < 0;
            result[i - 1] = static_cast<char>('0' + digit + 10 * borrow);
        }
        return Trim(std::move(result));
    }

    std::string MultiplySmall(std::string_view a, unsigned factor, std::uint64_t carry = 0) {
        std::string result;
        for (auto digit = a.rbegin(); digit != a.rend(); ++digit) {
            carry += (*digit - '0') * factor;
            result.push_back(static_cast<char>('0' + carry % 10));
            carry /= 10;
        }
        while (carry) {
            result.push_back(static_cast<char>('0' + carry % 10));
            carry /= 10;
        }
        std::reverse(result.begin(), result.end());
        return Trim(std::move(result));
    }

    std::string Multiply(std::string_view a, std::string_view b) {
        std::string result = "0", zeros;
        for (auto digit = b.rbegin(); digit != b.rend(); ++digit) {
            const std::string term = MultiplySmall(a, *digit - '0');
            if (term != "0") result = Add(result, term + zeros);
            zeros += '0';
        }
        return result;
    }

    std::pair<std::string, std::string> Divide(std::string_view a, std::string_view b) {
        std::string quotient;
        std::string remainder = "0";
        for (char digit : a) {
            remainder = Trim(remainder + digit);
            int next = 0;
            while (Compare(remainder, b) >= 0) {
                remainder = Subtract(remainder, b);
                ++next;
            }
            quotient.push_back(static_cast<char>('0' + next));
        }
        return {Trim(std::move(quotient)), std::move(remainder)};
    }

    struct Integer {
        std::string_view magnitude;
        bool negative;
    };

    Integer Split(std::string_view value) {
        const bool negative = !value.empty() && value.front() == '-';
        return {negative ? value.substr(1) : value, negative};
    }

    std::string Sign(std::string value, bool negative) {
        return negative && value != "0" ? "-" + value : value;
    }

    std::string Sum(Integer a, Integer b) {
        if (a.negative == b.negative) return Sign(Add(a.magnitude, b.magnitude), a.negative);
        if (Compare(a.magnitude, b.magnitude) < 0) std::swap(a, b);
        return Sign(Subtract(a.magnitude, b.magnitude), a.negative);
    }

    bool IntKind(ValueKind kind) {
        return kind == ValueKind::Integer || kind == ValueKind::Rune;
    }

    ConstantValue Boolean(bool value) {
        return {ValueKind::Boolean, value ? "true" : "false", true};
    }

    ConstantValue Relation(std::string_view op, int order) {
        if (op == "==") return Boolean(order == 0);
        if (op == "!=") return Boolean(order != 0);
        if (op == "<") return Boolean(order < 0);
        if (op == "<=") return Boolean(order <= 0);
        if (op == ">") return Boolean(order > 0);
        if (op == ">=") return Boolean(order >= 0);
        return {};
    }

    Fraction Reduce(std::string numerator, std::string denominator) {
        if (numerator == "0") return {};
        if (denominator == "1") return {std::move(numerator), "1"};
        const auto number = Split(numerator);
        std::string a(number.magnitude);
        std::string b(denominator);
        while (b != "0") {
            auto remainder = Divide(a, b).second;
            a = std::move(b);
            b = std::move(remainder);
        }
        if (a == "1") return {std::move(numerator), std::move(denominator)};
        return {Sign(Divide(number.magnitude, a).first, number.negative), Divide(denominator, a).first};
    }

    std::string ScaleBinary(std::string value, int exponent) {
        while (exponent > 0) {
            const int step = std::min(exponent, 27);
            value = MultiplySmall(value, 1u << step);
            exponent -= step;
        }
        return value;
    }

    std::optional<Fraction> ReadFraction(std::string_view source) {
        std::string spelling;
        for (const char ch : source) if (ch != '_') spelling += ch;
        if (spelling.size() > 4096) return std::nullopt;
        std::string_view digits(spelling);
        unsigned base = 10;
        if (digits.size() > 1 && digits.front() == '0') {
            switch (digits[1]) {
                case 'x': case 'X': base = 16; break;
                case 'b': case 'B': base = 2; break;
                case 'o': case 'O': base = 8; break;
                default: break;
            }
            if (base != 10) digits.remove_prefix(2);
        }
        int exponent = 0;
        const auto separator = digits.find_first_of(base == 16 ? "pP" : "eE");
        if (separator != std::string_view::npos) {
            auto suffix = digits.substr(separator + 1);
            if (!suffix.empty() && suffix.front() == '+') suffix.remove_prefix(1);
            const auto parsed = std::from_chars(suffix.data(), suffix.data() + suffix.size(), exponent);
            if (parsed.ec != std::errc{} || parsed.ptr != suffix.data() + suffix.size()
                || exponent < -4096 || exponent > 4096) return std::nullopt;
            digits = digits.substr(0, separator);
        }
        const auto point = digits.find('.');
        if (point != std::string_view::npos) {
            const auto places = static_cast<int>(digits.size() - point - 1);
            exponent -= places * (base == 16 ? 4 : 1);
        }
        std::string numerator = "0";
        for (const char ch : digits) {
            if (ch == '.') continue;
            const int digit = Digit(ch);
            if (digit < 0 || static_cast<unsigned>(digit) >= base) return std::nullopt;
            numerator = MultiplySmall(numerator, base, digit);
        }
        if (numerator == "0") return Fraction{};
        if (exponent < -4096) return std::nullopt;
        std::string denominator = "1";
        auto& scaled = exponent < 0 ? denominator : numerator;
        const int places = exponent < 0 ? -exponent : exponent;
        if (base == 10) scaled.append(places, '0');
        else scaled = ScaleBinary(std::move(scaled), places);
        return Reduce(std::move(numerator), std::move(denominator));
    }

    std::string FractionText(const Fraction& value) {
        if (value.denominator == "1") return value.numerator;
        const auto number = Split(value.numerator);
        auto [whole, remainder] = Divide(number.magnitude, value.denominator);
        std::string decimal = (number.negative ? "-" : "") + whole + ".";
        for (int digit = 0; digit < 24 && remainder != "0"; ++digit) {
            auto [next, rest] = Divide(remainder + '0', value.denominator);
            decimal += next;
            remainder = std::move(rest);
        }
        return remainder == "0" ? decimal : value.numerator + "/" + value.denominator;
    }

    ConstantValue Number(ValueKind kind, ExactNumber value) {
        auto text = FractionText(value.real);
        if (kind == ValueKind::Complex) {
            auto imaginary = FractionText(value.imaginary);
            if (value.real.numerator == "0") text = imaginary + "i";
            else text += (imaginary.front() == '-' ? "" : "+") + imaginary + "i";
        }
        return {kind, std::move(text), true, std::move(value)};
    }

    ExactNumber AsNumber(const ConstantValue& value) {
        if (value.exact) return *value.exact;
        return {{value.value, "1"}, {}};
    }

    std::string SignedProduct(std::string_view left, std::string_view right) {
        const auto a = Split(left);
        const auto b = Split(right);
        return Sign(Multiply(a.magnitude, b.magnitude), a.negative != b.negative);
    }

    Fraction AddFraction(const Fraction& left, const Fraction& right, bool subtract = false) {
        const auto a = SignedProduct(left.numerator, right.denominator);
        const auto b = SignedProduct(right.numerator, left.denominator);
        auto rightTerm = Split(b);
        rightTerm.negative ^= subtract;
        return Reduce(Sum(Split(a), rightTerm), Multiply(left.denominator, right.denominator));
    }

    Fraction MultiplyFraction(const Fraction& left, const Fraction& right) {
        return Reduce(SignedProduct(left.numerator, right.numerator), Multiply(left.denominator, right.denominator));
    }

    Fraction DivideFraction(const Fraction& left, const Fraction& right) {
        const auto a = Split(left.numerator);
        const auto b = Split(right.numerator);
        return Reduce(Sign(Multiply(a.magnitude, right.denominator), a.negative != b.negative),
                      Multiply(left.denominator, b.magnitude));
    }

    bool WithinArithmeticLimit(const ExactNumber& value) {
        return value.real.numerator.size() <= 4096 && value.real.denominator.size() <= 4096
            && value.imaginary.numerator.size() <= 4096 && value.imaginary.denominator.size() <= 4096;
    }

    ConstantValue Fractions(std::string_view op, const ConstantValue& left, const ConstantValue& right) {
        const auto kind = std::max(left.kind, right.kind);
        const auto a = AsNumber(left);
        const auto b = AsNumber(right);
        if (!WithinArithmeticLimit(a) || !WithinArithmeticLimit(b)) return {kind, {}, false};
        if (op == "+" || op == "-") {
            return Number(kind, {AddFraction(a.real, b.real, op == "-"), AddFraction(a.imaginary, b.imaginary, op == "-")});
        }
        if (op == "*") {
            return Number(kind, {AddFraction(MultiplyFraction(a.real, b.real), MultiplyFraction(a.imaginary, b.imaginary), true),
                                 AddFraction(MultiplyFraction(a.real, b.imaginary), MultiplyFraction(a.imaginary, b.real))});
        }
        if (op == "/" && !Semantic::ZeroConstant(right)) {
            if (kind == ValueKind::Float) return Number(kind, {DivideFraction(a.real, b.real), {}});
            const auto denominator = AddFraction(MultiplyFraction(b.real, b.real), MultiplyFraction(b.imaginary, b.imaginary));
            const auto real = AddFraction(MultiplyFraction(a.real, b.real), MultiplyFraction(a.imaginary, b.imaginary));
            const auto imaginary = AddFraction(MultiplyFraction(a.imaginary, b.real), MultiplyFraction(a.real, b.imaginary), true);
            return Number(kind, {DivideFraction(real, denominator), DivideFraction(imaginary, denominator)});
        }
        if (kind == ValueKind::Complex) {
            if (op != "==" && op != "!=") return {};
            const bool equal = a.real.numerator == b.real.numerator && a.real.denominator == b.real.denominator
                && a.imaginary.numerator == b.imaginary.numerator && a.imaginary.denominator == b.imaginary.denominator;
            return Boolean(op == "==" ? equal : !equal);
        }
        const auto difference = AddFraction(a.real, b.real, true);
        return Relation(op, difference.numerator == "0" ? 0 : Split(difference.numerator).negative ? -1 : 1);
    }

    std::optional<Fraction> RoundBinary(const Fraction& value, int precision, int minimumExponent, int maximumExponent) {
        if (value.numerator == "0") return value;
        const auto number = Split(value.numerator);
        int low = minimumExponent;
        int high = maximumExponent;
        while (low < high) {
            const int midpoint = low + (high - low + 1) / 2;
            const auto left = ScaleBinary(std::string(number.magnitude), std::max(0, -midpoint));
            const auto right = ScaleBinary(value.denominator, std::max(0, midpoint));
            if (Compare(left, right) >= 0) low = midpoint;
            else high = midpoint - 1;
        }
        // Subnormals use the same step as the smallest normal binade.
        const int unitExponent = low - (precision - 1);
        const auto scaled = ScaleBinary(std::string(number.magnitude), std::max(0, -unitExponent));
        const auto divisor = ScaleBinary(value.denominator, std::max(0, unitExponent));
        auto [rounded, remainder] = Divide(scaled, divisor);
        const int half = Compare(MultiplySmall(remainder, 2), divisor);
        if (half > 0 || (half == 0 && (rounded.back() - '0') % 2)) rounded = Add(rounded, "1");
        if (low == maximumExponent && Compare(rounded, ScaleBinary("1", precision)) >= 0) return std::nullopt;
        return Reduce(Sign(ScaleBinary(std::move(rounded), std::max(0, unitExponent)), number.negative),
                      ScaleBinary("1", std::max(0, -unitExponent)));
    }

    ConstantValue Integers(std::string_view op, const ConstantValue& left, const ConstantValue& right) {
        const Integer a = Split(left.value), b = Split(right.value);
        const ValueKind kind = left.kind == ValueKind::Rune || right.kind == ValueKind::Rune
            ? ValueKind::Rune : ValueKind::Integer;
        if (op == "+") return {kind, Sum(a, b), true};
        if (op == "-") return {kind, Sum(a, {b.magnitude, !b.negative}), true};
        // Limit expensive operations, never truncate a result.
        if (a.magnitude.size() > 4096 || b.magnitude.size() > 4096) return {kind, {}, false};
        if (op == "*") return {kind, Sign(Multiply(a.magnitude, b.magnitude), a.negative != b.negative), true};
        if ((op == "/" || op == "%") && b.magnitude != "0") {
            auto [q, r] = Divide(a.magnitude, b.magnitude);
            return {kind, op == "/" ? Sign(q, a.negative != b.negative) : Sign(r, a.negative), true};
        }
        if ((op == "<<" || op == ">>") && !b.negative && b.magnitude.size() <= 4) {
            unsigned count = 0;
            for (const char digit : b.magnitude) count = count * 10 + digit - '0';
            if (count > 4096) return {left.kind, {}, false};
            std::string magnitude(a.magnitude);
            while (count--) {
                if (op == "<<") magnitude = MultiplySmall(magnitude, 2);
                else {
                    auto [q, r] = Divide(magnitude, "2");
                    magnitude = a.negative && r != "0" ? Add(q, "1") : q;
                }
            }
            return {left.kind, Sign(std::move(magnitude), a.negative), true};
        }
        const int order = a.negative != b.negative ? (a.negative ? -1 : 1)
            : Compare(a.magnitude, b.magnitude) * (a.negative ? -1 : 1);
        auto comparison = Relation(op, order);
        return comparison.known ? comparison : ConstantValue{kind, {}, false};
    }

    void AppendUtf8(std::string& text, std::uint32_t value) {
        if (value <= 0x7f) {
            text += static_cast<char>(value);
        } else if (value <= 0x7ff) {
            text += static_cast<char>(0xc0 | (value >> 6));
            text += static_cast<char>(0x80 | (value & 0x3f));
        } else if (value <= 0xffff) {
            text += static_cast<char>(0xe0 | (value >> 12));
            text += static_cast<char>(0x80 | ((value >> 6) & 0x3f));
            text += static_cast<char>(0x80 | (value & 0x3f));
        } else {
            text += static_cast<char>(0xf0 | (value >> 18));
            text += static_cast<char>(0x80 | ((value >> 12) & 0x3f));
            text += static_cast<char>(0x80 | ((value >> 6) & 0x3f));
            text += static_cast<char>(0x80 | (value & 0x3f));
        }
    }
}

std::optional<std::string> Semantic::DecodeString(const AstNode& node) {
    const auto text = std::string_view(node.text).substr(1, node.text.size() - 2);
    std::string result;
    if (node.kind == K::RawStringLiteral) {
        for (char ch : text) if (ch != '\r') result += ch;
        return result;
    }

    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '\\') {
            result += text[i];
            continue;
        }
        if (++i == text.size()) return std::nullopt;
        switch (text[i]) {
            case 'a': result += '\a'; continue;
            case 'b': result += '\b'; continue;
            case 'f': result += '\f'; continue;
            case 'n': result += '\n'; continue;
            case 'r': result += '\r'; continue;
            case 't': result += '\t'; continue;
            case 'v': result += '\v'; continue;
            case '\\': case '"': result += text[i]; continue;
            default: break;
        }
        const char prefix = text[i];
        const bool unicode = prefix == 'u' || prefix == 'U';
        const bool octal = prefix >= '0' && prefix <= '7';
        unsigned digits = prefix == 'U' ? 8 : prefix == 'u' ? 4 : octal ? 3 : 2;
        if (octal) --i;
        std::uint32_t value = 0;
        while (digits--) {
            if (++i >= text.size()) return std::nullopt;
            const int digit = Digit(text[i]);
            if (digit < 0 || (octal && digit >= 8)) return std::nullopt;
            value = value * (octal ? 8 : 16) + digit;
        }
        if (unicode) AppendUtf8(result, value);
        else result += static_cast<char>(value);
    }
    return result;
}

ConstantValue Semantic::Literal(const AstNode& node) {
    unsigned base = 10;
    std::size_t start = 0;
    switch (node.kind) {
        case K::DecimalLiteral: break;
        case K::BinaryLiteral: base = 2; start = 2; break;
        case K::OctalLiteral:
            base = 8;
            start = node.text.size() > 1 && (node.text[1] == 'o' || node.text[1] == 'O') ? 2 : 0;
            break;
        case K::HexLiteral: base = 16; start = 2; break;
        case K::RuneLiteral:
            return node.runeValue ? ConstantValue{ValueKind::Rune, std::to_string(*node.runeValue), true}
                                  : ConstantValue{ValueKind::Rune, {}, false};
        case K::FloatLiteral: case K::HexFloatLiteral: case K::ImaginaryLiteral: {
            const bool imaginary = node.kind == K::ImaginaryLiteral;
            const auto kind = imaginary ? ValueKind::Complex : ValueKind::Float;
            const auto digits = std::string_view(node.text).substr(0, node.text.size() - imaginary);
            auto fraction = ReadFraction(digits);
            if (!fraction) return {kind, {}, false};
            return Number(kind, imaginary ? ExactNumber{{}, std::move(*fraction)} : ExactNumber{std::move(*fraction), {}});
        }
        case K::StringLiteral: case K::RawStringLiteral: {
            auto text = DecodeString(node);
            return {ValueKind::String, text.value_or(""), text.has_value()};
        }
        default: return {};
    }
    std::string value = "0";
    if (node.text.size() - start > 8192) return {ValueKind::Integer, {}, false};
    for (; start < node.text.size(); ++start) {
        if (node.text[start] != '_') value = MultiplySmall(value, base, Digit(node.text[start]));
    }
    return {ValueKind::Integer, std::move(value), true};
}

ConstantValue Semantic::ConstantUnary(std::string_view op, const ConstantValue& value) {
    if (!value.known) return value;
    if (op == "!" && value.kind == ValueKind::Boolean) return Boolean(value.value == "false");
    if (IntKind(value.kind)) {
        const auto number = Split(value.value);
        if (op == "+") return value;
        if (op == "-") return {value.kind, Sign(std::string(number.magnitude), !number.negative), true};
    }
    if (value.exact && (op == "+" || op == "-")) {
        auto number = *value.exact;
        if (op == "-") {
            for (auto* fraction : {&number.real, &number.imaginary}) {
                const auto sign = Split(fraction->numerator);
                fraction->numerator = Sign(std::string(sign.magnitude), !sign.negative);
            }
        }
        return Number(value.kind, std::move(number));
    }
    return {value.kind, {}, false};
}

ConstantValue Semantic::ConstantBinary(std::string_view op, const ConstantValue& left, const ConstantValue& right) {
    if (!left.known || !right.known) return {};
    if (IntKind(left.kind) && IntKind(right.kind)) return Integers(op, left, right);
    if ((left.exact || IntKind(left.kind)) && (right.exact || IntKind(right.kind))) {
        return Fractions(op, left, right);
    }
    if (left.kind != right.kind) return {};
    if (left.kind == ValueKind::String) {
        if (op == "+") return {ValueKind::String, left.value + right.value, true};
        return Relation(op, left.value.compare(right.value));
    }
    if (left.kind == ValueKind::Boolean) {
        if (op == "&&") return Boolean(left.value == "true" && right.value == "true");
        if (op == "||") return Boolean(left.value == "true" || right.value == "true");
        if (op == "==" || op == "!=") return Relation(op, left.value.compare(right.value));
    }
    return {};
}

bool Semantic::FitsInteger(std::string_view value, std::string_view type) {
    const auto number = Split(value);
    if (type == "uint8") return !number.negative && Compare(number.magnitude, "255") <= 0;
    if (type == "uint16") return !number.negative && Compare(number.magnitude, "65535") <= 0;
    if (type == "uint32") return !number.negative && Compare(number.magnitude, "4294967295") <= 0;
    if (type == "uint64") return !number.negative && Compare(number.magnitude, "18446744073709551615") <= 0;
    if (type == "int8") return Compare(number.magnitude, number.negative ? "128" : "127") <= 0;
    if (type == "int16") return Compare(number.magnitude, number.negative ? "32768" : "32767") <= 0;
    if (type == "int32") return Compare(number.magnitude, number.negative ? "2147483648" : "2147483647") <= 0;
    if (type == "int64") return Compare(number.magnitude, number.negative ? "9223372036854775808" : "9223372036854775807") <= 0;
    return true;
}

bool Semantic::ZeroConstant(const ConstantValue& value) {
    if (!value.known) return false;
    if (value.exact) return value.exact->real.numerator == "0" && value.exact->imaginary.numerator == "0";
    return IntKind(value.kind) && value.value == "0";
}

std::optional<std::string> Semantic::IntegralValue(const ConstantValue& value) {
    if (!value.known) return std::nullopt;
    if (IntKind(value.kind)) return value.value;
    if (value.exact && value.exact->imaginary.numerator == "0" && value.exact->real.denominator == "1") {
        return value.exact->real.numerator;
    }
    return std::nullopt;
}

bool Semantic::IsFloatingType(std::string_view type) {
    return type == "float32" || type == "float64" || type == "complex64" || type == "complex128";
}

std::optional<ConstantValue> Semantic::RoundNumeric(const ConstantValue& value, std::string_view type) {
    const bool complex = type == "complex64" || type == "complex128";
    const bool single = type == "float32" || type == "complex64";
    auto number = AsNumber(value);
    if (!complex && number.imaginary.numerator != "0") return std::nullopt;
    for (auto* component : {&number.real, &number.imaginary}) {
        auto rounded = RoundBinary(*component, single ? 24 : 53, single ? -126 : -1022, single ? 127 : 1023);
        if (!rounded) return std::nullopt;
        *component = std::move(*rounded);
    }
    return Number(complex ? ValueKind::Complex : ValueKind::Float, std::move(number));
}
