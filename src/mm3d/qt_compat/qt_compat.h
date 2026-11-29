// Copyright 2026 DekUI Switch port contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// A small, header-only stand-in for the parts of Qt Core that DekUI's MM3D code uses
// (strings, byte arrays, files, directories, JSON, hashing, UUIDs, dates and a
// QDataStream subset). Switch homebrew has no Qt, so builds without Qt put the
// sibling forwarding headers (<QString>, <QFile>, ...) on the include path instead.
//
// Semantics follow Qt where the mod depends on them. Known differences:
//  * QString stores UTF-8; size()/mid()/left()/indexOf() count bytes, not UTF-16
//    units. The mod uses them on paths, keys and hex text, which are ASCII.
//  * JSON numbers written from doubles keep a fractional part ("1.0") where Qt
//    would write "1". Both parse identically.
//  * QDir listings never include "." or "..".
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cctype>
#include <cinttypes>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <regex>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include <json.hpp>

using qint8 = std::int8_t;
using quint8 = std::uint8_t;
using qint16 = std::int16_t;
using quint16 = std::uint16_t;
using qint32 = std::int32_t;
using quint32 = std::uint32_t;
using qint64 = std::int64_t;
using quint64 = std::uint64_t;
using qsizetype = std::ptrdiff_t;
using qreal = double;
using qlonglong = long long;
using qulonglong = unsigned long long;
using uchar = unsigned char;
using uint = unsigned int;
using ushort = unsigned short;
using ulong = unsigned long;

namespace Qt {
enum DateFormat { TextDate = 0, ISODate = 1, ISODateWithMs = 9 };
enum CaseSensitivity { CaseInsensitive = 0, CaseSensitive = 1 };
enum SplitBehaviorFlags { KeepEmptyParts = 0, SkipEmptyParts = 1 };
using SplitBehavior = SplitBehaviorFlags;
enum TimeSpec { LocalTime = 0, UTC = 1 };
} // namespace Qt

template <typename Enum>
class QFlags {
public:
    constexpr QFlags() = default;
    constexpr QFlags(Enum e) : v{static_cast<int>(e)} {}
    constexpr explicit QFlags(int i) : v{i} {}
    constexpr operator int() const { return v; }
    constexpr QFlags operator|(QFlags o) const { return QFlags(v | o.v); }
    constexpr QFlags operator|(Enum e) const { return QFlags(v | static_cast<int>(e)); }
    constexpr QFlags operator&(QFlags o) const { return QFlags(v & o.v); }
    constexpr QFlags& operator|=(QFlags o) { v |= o.v; return *this; }
    constexpr bool testFlag(Enum e) const {
        const int f = static_cast<int>(e);
        return f == 0 ? v == 0 : (v & f) == f;
    }

private:
    int v{};
};
#define QT_COMPAT_DECLARE_FLAG_OPS(Enum)                                                      \
    constexpr QFlags<Enum> operator|(Enum a, Enum b) {                                       \
        return QFlags<Enum>(static_cast<int>(a) | static_cast<int>(b));                     \
    }

namespace QtCompat::detail {
inline bool IsAbsolute(std::string_view p) {
    if (!p.empty() && p.front() == '/') return true;
    // Horizon device paths: "sdmc:/...", "romfs:/..."
    const auto colon = p.find(':');
    const auto slash = p.find('/');
    return colon != std::string_view::npos && colon > 0 &&
           (slash == std::string_view::npos || colon < slash) &&
           colon + 1 < p.size() && p[colon + 1] == '/';
}
inline std::string CleanPath(std::string p) {
    std::replace(p.begin(), p.end(), '\\', '/');
    if (p.empty()) return p;
    std::string prefix;
    if (const auto colon = p.find(":/"); colon != std::string::npos &&
                                         p.find('/') == colon + 1) {
        prefix = p.substr(0, colon + 2); // "sdmc:/"
        p = p.substr(colon + 2);
    } else if (p.front() == '/') {
        prefix = "/";
        p = p.substr(1);
    }
    std::vector<std::string> parts;
    std::size_t start = 0;
    while (start <= p.size()) {
        const auto end = p.find('/', start);
        std::string part = p.substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (part.empty() || part == ".") {
        } else if (part == "..") {
            if (!parts.empty() && parts.back() != "..") parts.pop_back();
            else if (prefix.empty()) parts.push_back(part);
        } else {
            parts.push_back(std::move(part));
        }
        if (end == std::string::npos) break;
        start = end + 1;
    }
    std::string out = prefix;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (i) out += '/';
        out += parts[i];
    }
    if (out.empty()) return prefix.empty() ? std::string{"."} : prefix;
    return out;
}
inline std::string CurrentDir() {
    std::error_code ec;
    auto p = std::filesystem::current_path(ec);
    std::string s = ec ? std::string{"/"} : p.generic_string();
    return s.empty() ? std::string{"/"} : s;
}
inline std::string Absolute(const std::string& p) {
    if (IsAbsolute(p)) return CleanPath(p);
    return CleanPath(CurrentDir() + "/" + p);
}
// create_directories() can try to mkdir a Horizon device root such as "sdmc:", so
// walk the components ourselves and skip the device prefix.
inline bool MakeDirs(const std::string& path) {
    std::error_code ec;
    if (path.empty() || std::filesystem::is_directory(path, ec)) return !path.empty();
    std::string built;
    std::size_t start = 0;
    if (const auto c = path.find(":/"); c != std::string::npos && path.find('/') == c + 1) {
        built = path.substr(0, c + 2);
        start = c + 2;
    } else if (path.front() == '/') {
        built = "/";
        start = 1;
    }
    while (start < path.size()) {
        const auto end = path.find('/', start);
        const auto part = path.substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (!part.empty()) {
            if (!built.empty() && built.back() != '/') built += '/';
            built += part;
            if (!std::filesystem::is_directory(built, ec)) {
                ec.clear();
                std::filesystem::create_directory(built, ec);
                if (ec && !std::filesystem::is_directory(built, ec)) return false;
            }
        }
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return std::filesystem::is_directory(path, ec);
}
inline bool GlobMatch(std::string_view pattern, std::string_view name, bool icase) {
    const auto eq = [&](char a, char b) {
        return icase ? std::tolower(static_cast<unsigned char>(a)) ==
                           std::tolower(static_cast<unsigned char>(b))
                     : a == b;
    };
    std::size_t p = 0, n = 0, star = std::string_view::npos, mark = 0;
    while (n < name.size()) {
        if (p < pattern.size() && pattern[p] == '[') {
            const auto close = pattern.find(']', p + 1);
            if (close != std::string_view::npos) {
                bool neg = p + 1 < close && (pattern[p + 1] == '!' || pattern[p + 1] == '^');
                bool hit = false;
                for (std::size_t i = p + 1 + (neg ? 1 : 0); i < close; ++i) {
                    if (i + 2 < close && pattern[i + 1] == '-') {
                        hit |= name[n] >= pattern[i] && name[n] <= pattern[i + 2];
                        i += 2;
                    } else {
                        hit |= eq(pattern[i], name[n]);
                    }
                }
                if (hit != neg) { p = close + 1; ++n; continue; }
            }
        } else if (p < pattern.size() && (pattern[p] == '?' || eq(pattern[p], name[n]))) {
            ++p; ++n; continue;
        }
        if (p < pattern.size() && pattern[p] == '*') { star = p++; mark = n; continue; }
        if (star != std::string_view::npos) { p = star + 1; n = ++mark; continue; }
        return false;
    }
    while (p < pattern.size() && pattern[p] == '*') ++p;
    return p == pattern.size();
}
inline std::mt19937_64& Random() {
    static thread_local std::mt19937_64 engine{[] {
        const auto now = static_cast<std::uint64_t>(
            std::chrono::high_resolution_clock::now().time_since_epoch().count());
        int stack_marker = 0;
        const auto address = reinterpret_cast<std::uintptr_t>(&stack_marker);
        unsigned entropy[2]{};
        try {
            // Can throw where the C library has no entropy source (newlib on Horizon).
            std::random_device device;
            entropy[0] = device();
            entropy[1] = device();
        } catch (...) {
        }
        std::seed_seq seq{entropy[0], entropy[1], static_cast<unsigned>(now),
                          static_cast<unsigned>(now >> 32), static_cast<unsigned>(address)};
        return std::mt19937_64{seq};
    }()};
    return engine;
}
template <typename T>
inline bool ParseInteger(std::string_view text, int base, T& out) {
    std::string s{text};
    // Qt trims surrounding whitespace for numeric conversions.
    const auto first = s.find_first_not_of(" \t\r\n\f\v");
    if (first == std::string::npos) return false;
    s = s.substr(first, s.find_last_not_of(" \t\r\n\f\v") - first + 1);
    if (base == 0) {
        base = 10;
        std::string_view body = s;
        if (!body.empty() && (body[0] == '+' || body[0] == '-')) body.remove_prefix(1);
        if (body.size() > 1 && body[0] == '0' && (body[1] == 'x' || body[1] == 'X')) base = 16;
        else if (body.size() > 1 && body[0] == '0') base = 8;
    }
    errno = 0;
    char* end = nullptr;
    if constexpr (std::is_signed_v<T>) {
        const long long v = std::strtoll(s.c_str(), &end, base);
        if (errno || end != s.c_str() + s.size() || v < std::numeric_limits<T>::min() ||
            v > std::numeric_limits<T>::max())
            return false;
        out = static_cast<T>(v);
    } else {
        if (s[0] == '-') return false;
        const unsigned long long v = std::strtoull(s.c_str(), &end, base);
        if (errno || end != s.c_str() + s.size() || v > std::numeric_limits<T>::max())
            return false;
        out = static_cast<T>(v);
    }
    return true;
}
} // namespace QtCompat::detail

// ---------------------------------------------------------------------------
// QByteArray / QByteArrayView
// ---------------------------------------------------------------------------
template <typename T>
class QList;

class QByteArray {
public:
    QByteArray() = default;
    QByteArray(const char* s) : d{s ? s : ""} {}
    QByteArray(const char* s, qsizetype n)
        : d{s ? std::string(s, n < 0 ? std::strlen(s) : static_cast<std::size_t>(n)) : std::string{}} {}
    QByteArray(qsizetype n, char c) : d(static_cast<std::size_t>(std::max<qsizetype>(0, n)), c) {}

    static QByteArray fromStdString(const std::string& s) { QByteArray b; b.d = s; return b; }
    static QByteArray fromRawData(const char* p, qsizetype n) { return QByteArray(p, n); }
    static QByteArray fromHex(const QByteArray& hex) {
        QByteArray out;
        int nibble = -1;
        for (const char c : hex.d) {
            int v;
            if (c >= '0' && c <= '9') v = c - '0';
            else if (c >= 'a' && c <= 'f') v = c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') v = c - 'A' + 10;
            else continue;
            if (nibble < 0) nibble = v;
            else { out.d.push_back(static_cast<char>(nibble << 4 | v)); nibble = -1; }
        }
        return out;
    }
    template <typename T, std::enable_if_t<std::is_integral_v<T>, int> = 0>
    static QByteArray number(T v, int base = 10);

    const std::string& toStdString() const { return d; }
    std::string& StdString() { return d; }
    qsizetype size() const { return static_cast<qsizetype>(d.size()); }
    qsizetype length() const { return size(); }
    qsizetype count() const { return size(); }
    bool isEmpty() const { return d.empty(); }
    bool isNull() const { return d.empty(); }
    char* data() { return d.data(); }
    const char* data() const { return d.data(); }
    const char* constData() const { return d.c_str(); }
    void clear() { d.clear(); }
    void resize(qsizetype n) { d.resize(static_cast<std::size_t>(std::max<qsizetype>(0, n))); }
    void resize(qsizetype n, char c) { d.resize(static_cast<std::size_t>(std::max<qsizetype>(0, n)), c); }
    void reserve(qsizetype n) { d.reserve(static_cast<std::size_t>(std::max<qsizetype>(0, n))); }
    QByteArray& fill(char c, qsizetype n = -1) {
        if (n >= 0) resize(n);
        std::fill(d.begin(), d.end(), c);
        return *this;
    }

    QByteArray& append(const QByteArray& o) { d += o.d; return *this; }
    QByteArray& append(const char* s) { if (s) d += s; return *this; }
    QByteArray& append(const char* s, qsizetype n) { d.append(s, static_cast<std::size_t>(n)); return *this; }
    QByteArray& append(char c) { d.push_back(c); return *this; }
    QByteArray& append(qsizetype n, char c) { d.append(static_cast<std::size_t>(n), c); return *this; }
    QByteArray& prepend(const QByteArray& o) { d.insert(0, o.d); return *this; }
    void push_back(char c) { d.push_back(c); }
    void push_back(const QByteArray& o) { d += o.d; }
    QByteArray& operator+=(const QByteArray& o) { return append(o); }
    QByteArray& operator+=(const char* s) { return append(s); }
    QByteArray& operator+=(char c) { return append(c); }

    char at(qsizetype i) const { return d.at(static_cast<std::size_t>(i)); }
    char& operator[](qsizetype i) { return d[static_cast<std::size_t>(i)]; }
    char operator[](qsizetype i) const { return d[static_cast<std::size_t>(i)]; }
    char front() const { return d.front(); }
    char back() const { return d.back(); }
    char* begin() { return d.data(); }
    char* end() { return d.data() + d.size(); }
    const char* begin() const { return d.data(); }
    const char* end() const { return d.data() + d.size(); }
    const char* cbegin() const { return begin(); }
    const char* cend() const { return end(); }

    QByteArray mid(qsizetype pos, qsizetype len = -1) const {
        if (pos < 0) { if (len >= 0) len += pos; pos = 0; }
        if (pos >= size() || len == 0) return {};
        return fromStdString(d.substr(static_cast<std::size_t>(pos),
                                      len < 0 ? std::string::npos : static_cast<std::size_t>(len)));
    }
    QByteArray left(qsizetype n) const { return n < 0 ? *this : mid(0, n); }
    QByteArray right(qsizetype n) const { return n >= size() ? *this : mid(size() - std::max<qsizetype>(0, n)); }
    QByteArray first(qsizetype n) const { return left(n); }
    QByteArray last(qsizetype n) const { return right(n); }
    QByteArray sliced(qsizetype pos) const { return mid(pos); }
    QByteArray sliced(qsizetype pos, qsizetype n) const { return mid(pos, n); }
    QByteArray chopped(qsizetype n) const { return left(size() - n); }
    void chop(qsizetype n) { resize(std::max<qsizetype>(0, size() - n)); }
    void truncate(qsizetype n) { if (n < size()) resize(n); }
    bool startsWith(const QByteArray& o) const { return d.compare(0, o.d.size(), o.d) == 0 && d.size() >= o.d.size(); }
    bool startsWith(const char* s) const { return startsWith(QByteArray(s)); }
    bool startsWith(char c) const { return !d.empty() && d.front() == c; }
    bool endsWith(const QByteArray& o) const {
        return d.size() >= o.d.size() && d.compare(d.size() - o.d.size(), o.d.size(), o.d) == 0;
    }
    bool endsWith(const char* s) const { return endsWith(QByteArray(s)); }
    bool endsWith(char c) const { return !d.empty() && d.back() == c; }
    qsizetype indexOf(char c, qsizetype from = 0) const {
        const auto i = d.find(c, static_cast<std::size_t>(std::max<qsizetype>(0, from)));
        return i == std::string::npos ? -1 : static_cast<qsizetype>(i);
    }
    qsizetype indexOf(const QByteArray& o, qsizetype from = 0) const {
        const auto i = d.find(o.d, static_cast<std::size_t>(std::max<qsizetype>(0, from)));
        return i == std::string::npos ? -1 : static_cast<qsizetype>(i);
    }
    qsizetype indexOf(const char* s, qsizetype from = 0) const { return indexOf(QByteArray(s), from); }
    qsizetype lastIndexOf(char c) const {
        const auto i = d.rfind(c);
        return i == std::string::npos ? -1 : static_cast<qsizetype>(i);
    }
    bool contains(char c) const { return indexOf(c) >= 0; }
    bool contains(const QByteArray& o) const { return indexOf(o) >= 0; }
    bool contains(const char* s) const { return indexOf(s) >= 0; }
    qsizetype count(char c) const { return std::count(d.begin(), d.end(), c); }
    QList<QByteArray> split(char sep) const;
    QByteArray trimmed() const {
        const auto a = d.find_first_not_of(" \t\n\r\f\v");
        if (a == std::string::npos) return {};
        return fromStdString(d.substr(a, d.find_last_not_of(" \t\n\r\f\v") - a + 1));
    }
    QByteArray toLower() const {
        QByteArray o = *this;
        for (auto& c : o.d) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return o;
    }
    QByteArray toHex() const {
        static constexpr char digits[] = "0123456789abcdef";
        QByteArray o;
        o.d.reserve(d.size() * 2);
        for (const unsigned char c : d) { o.d.push_back(digits[c >> 4]); o.d.push_back(digits[c & 15]); }
        return o;
    }
    QByteArray& replace(const QByteArray& before, const QByteArray& after) {
        if (before.isEmpty()) return *this;
        std::size_t pos = 0;
        while ((pos = d.find(before.d, pos)) != std::string::npos) {
            d.replace(pos, before.d.size(), after.d);
            pos += after.d.size();
        }
        return *this;
    }
    QByteArray& replace(qsizetype pos, qsizetype len, const char* after, qsizetype alen) {
        return replace(pos, len, QByteArray(after, alen));
    }
    QByteArray& replace(qsizetype pos, qsizetype len, const QByteArray& after) {
        if (pos >= 0 && pos <= size()) d.replace(static_cast<std::size_t>(pos), static_cast<std::size_t>(len), after.d);
        return *this;
    }
    QByteArray& remove(qsizetype pos, qsizetype len) {
        if (pos >= 0 && pos < size()) d.erase(static_cast<std::size_t>(pos), static_cast<std::size_t>(len));
        return *this;
    }
    QByteArray& insert(qsizetype pos, const QByteArray& o) {
        d.insert(static_cast<std::size_t>(std::clamp<qsizetype>(pos, 0, size())), o.d);
        return *this;
    }
    int toInt(bool* ok = nullptr, int base = 10) const { return Convert<int>(ok, base); }
    uint toUInt(bool* ok = nullptr, int base = 10) const { return Convert<uint>(ok, base); }
    qint64 toLongLong(bool* ok = nullptr, int base = 10) const { return Convert<qint64>(ok, base); }
    quint64 toULongLong(bool* ok = nullptr, int base = 10) const { return Convert<quint64>(ok, base); }
    double toDouble(bool* ok = nullptr) const {
        char* end = nullptr;
        const double v = std::strtod(d.c_str(), &end);
        const bool good = !d.empty() && end == d.c_str() + d.size();
        if (ok) *ok = good;
        return good ? v : 0.0;
    }

    friend bool operator==(const QByteArray& a, const QByteArray& b) { return a.d == b.d; }
    friend bool operator!=(const QByteArray& a, const QByteArray& b) { return a.d != b.d; }
    friend bool operator==(const QByteArray& a, const char* b) { return a.d == (b ? b : ""); }
    friend bool operator!=(const QByteArray& a, const char* b) { return !(a == b); }
    friend bool operator==(const char* a, const QByteArray& b) { return b == a; }
    friend bool operator!=(const char* a, const QByteArray& b) { return !(b == a); }
    friend bool operator<(const QByteArray& a, const QByteArray& b) { return a.d < b.d; }
    friend QByteArray operator+(QByteArray a, const QByteArray& b) { return a.append(b); }
    friend QByteArray operator+(QByteArray a, const char* b) { return a.append(b); }
    friend QByteArray operator+(const char* a, const QByteArray& b) { return QByteArray(a).append(b); }
    friend QByteArray operator+(QByteArray a, char b) { return a.append(b); }

private:
    template <typename T>
    T Convert(bool* ok, int base) const {
        T v{};
        const bool good = QtCompat::detail::ParseInteger(d, base, v);
        if (ok) *ok = good;
        return good ? v : T{};
    }
    std::string d;
};

template <typename T, std::enable_if_t<std::is_integral_v<T>, int>>
QByteArray QByteArray::number(T v, int base) {
    if (base < 2 || base > 36) base = 10;
    const bool neg = std::is_signed_v<T> && v < 0;
    unsigned long long u = neg ? 0ULL - static_cast<unsigned long long>(v)
                               : static_cast<unsigned long long>(v);
    std::string s;
    do {
        const int digit = static_cast<int>(u % static_cast<unsigned>(base));
        s.push_back(static_cast<char>(digit < 10 ? '0' + digit : 'a' + digit - 10));
        u /= static_cast<unsigned>(base);
    } while (u);
    if (neg) s.push_back('-');
    std::reverse(s.begin(), s.end());
    return fromStdString(s);
}

class QByteArrayView {
public:
    constexpr QByteArrayView() = default;
    QByteArrayView(const QByteArray& b) : p{b.constData()}, n{b.size()} {}
    QByteArrayView(const char* s) : p{s}, n{s ? static_cast<qsizetype>(std::strlen(s)) : 0} {}
    constexpr QByteArrayView(const char* s, qsizetype len) : p{s}, n{len} {}
    QByteArrayView(const std::string& s) : p{s.data()}, n{static_cast<qsizetype>(s.size())} {}
    const char* data() const { return p; }
    const char* constData() const { return p; }
    qsizetype size() const { return n; }
    bool isEmpty() const { return n == 0; }
    QByteArray toByteArray() const { return QByteArray(p, n); }

private:
    const char* p{};
    qsizetype n{};
};

// ---------------------------------------------------------------------------
// QChar / QLatin1String / QString
// ---------------------------------------------------------------------------
class QChar {
public:
    constexpr QChar() = default;
    constexpr QChar(char c) : c{static_cast<char32_t>(static_cast<unsigned char>(c))} {}
    constexpr QChar(char16_t c) : c{c} {}
    constexpr QChar(char32_t c) : c{c} {}
    constexpr QChar(int c) : c{static_cast<char32_t>(c)} {}
    constexpr char32_t unicode() const { return c; }
    constexpr char toLatin1() const { return c < 256 ? static_cast<char>(c) : '?'; }
    bool isSpace() const { return c < 128 && std::isspace(static_cast<int>(c)); }
    bool isDigit() const { return c >= '0' && c <= '9'; }
    bool isLetter() const { return c < 128 && std::isalpha(static_cast<int>(c)); }
    bool isLetterOrNumber() const { return c < 128 && std::isalnum(static_cast<int>(c)); }
    friend constexpr bool operator==(QChar a, QChar b) { return a.c == b.c; }
    friend constexpr bool operator!=(QChar a, QChar b) { return a.c != b.c; }
    std::string Utf8() const {
        std::string s;
        if (c < 0x80) s.push_back(static_cast<char>(c));
        else if (c < 0x800) { s.push_back(static_cast<char>(0xC0 | (c >> 6))); s.push_back(static_cast<char>(0x80 | (c & 0x3F))); }
        else if (c < 0x10000) { s.push_back(static_cast<char>(0xE0 | (c >> 12))); s.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F))); s.push_back(static_cast<char>(0x80 | (c & 0x3F))); }
        else { s.push_back(static_cast<char>(0xF0 | (c >> 18))); s.push_back(static_cast<char>(0x80 | ((c >> 12) & 0x3F))); s.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F))); s.push_back(static_cast<char>(0x80 | (c & 0x3F))); }
        return s;
    }

private:
    char32_t c{};
};
constexpr QChar QLatin1Char(char c) { return QChar(c); }

struct QLatin1String {
    constexpr QLatin1String() = default;
    explicit QLatin1String(const char* s) : p{s}, n{s ? static_cast<qsizetype>(std::strlen(s)) : 0} {}
    constexpr QLatin1String(const char* s, qsizetype len) : p{s}, n{len} {}
    explicit QLatin1String(const QByteArray& b) : p{b.constData()}, n{b.size()} {}
    const char* data() const { return p; }
    const char* latin1() const { return p; }
    qsizetype size() const { return n; }
    const char* p{};
    qsizetype n{};
};
using QLatin1StringView = QLatin1String;

class QStringList;

class QString {
public:
    QString() = default;
    QString(const char* utf8) : d{utf8 ? utf8 : ""} {}
    QString(QChar c) : d{c.Utf8()} {}
    QString(qsizetype n, QChar c) { for (qsizetype i = 0; i < n; ++i) d += c.Utf8(); }
    QString(QLatin1String s) : d{FromLatin1(s.p, s.n)} {}
    QString(const QByteArray& utf8) : d{utf8.toStdString()} {}
    QString(const char16_t* utf16) { if (utf16) for (; *utf16; ++utf16) d += QChar(*utf16).Utf8(); }

    static QString fromStdString(const std::string& s) { QString q; q.d = s; return q; }
    static QString fromUtf8(const char* s, qsizetype n = -1) {
        QString q;
        if (s) q.d.assign(s, n < 0 ? std::strlen(s) : static_cast<std::size_t>(n));
        return q;
    }
    static QString fromUtf8(const QByteArray& b) { return fromStdString(b.toStdString()); }
    static QString fromUtf8(QByteArrayView b) { return fromUtf8(b.data(), b.size()); }
    static QString fromLatin1(const char* s, qsizetype n = -1) {
        QString q;
        if (s) q.d = FromLatin1(s, n < 0 ? static_cast<qsizetype>(std::strlen(s)) : n);
        return q;
    }
    static QString fromLatin1(const QByteArray& b) { return fromLatin1(b.constData(), b.size()); }
    static QString fromLatin1(QByteArrayView b) { return fromLatin1(b.data(), b.size()); }
    static QString fromLocal8Bit(const QByteArray& b) { return fromUtf8(b); }
    static QString fromLocal8Bit(const char* s, qsizetype n = -1) { return fromUtf8(s, n); }
    template <typename T, std::enable_if_t<std::is_integral_v<T> && !std::is_same_v<T, bool>, int> = 0>
    static QString number(T v, int base = 10) {
        return fromStdString(QByteArray::number(v, base).toStdString());
    }
    static QString number(double v, char format = 'g', int precision = 6) {
        return fromStdString(FormatDouble(v, format, precision));
    }
    static QString number(float v, char format = 'g', int precision = 6) {
        return number(static_cast<double>(v), format, precision);
    }

    const std::string& toStdString() const { return d; }
    QByteArray toUtf8() const { return QByteArray::fromStdString(d); }
    QByteArray toLocal8Bit() const { return toUtf8(); }
    QByteArray toLatin1() const {
        QByteArray out;
        ForEachCodePoint([&](char32_t c) { out.append(static_cast<char>(c < 256 ? c : '?')); });
        return out;
    }
    std::u16string toStdU16String() const {
        std::u16string out;
        ForEachCodePoint([&](char32_t c) {
            if (c >= 0x10000) {
                c -= 0x10000;
                out.push_back(static_cast<char16_t>(0xD800 + (c >> 10)));
                out.push_back(static_cast<char16_t>(0xDC00 + (c & 0x3FF)));
            } else {
                out.push_back(static_cast<char16_t>(c));
            }
        });
        return out;
    }

    bool isEmpty() const { return d.empty(); }
    bool isNull() const { return d.empty(); }
    qsizetype size() const { return static_cast<qsizetype>(d.size()); }
    qsizetype length() const { return size(); }
    qsizetype count() const { return size(); }
    void clear() { d.clear(); }
    void reserve(qsizetype n) { d.reserve(static_cast<std::size_t>(std::max<qsizetype>(0, n))); }
    void resize(qsizetype n, QChar fill = QChar(' ')) {
        if (n < size()) d.resize(static_cast<std::size_t>(std::max<qsizetype>(0, n)));
        else while (size() < n) d += fill.Utf8();
    }
    QChar at(qsizetype i) const { return QChar(d.at(static_cast<std::size_t>(i))); }
    QChar operator[](qsizetype i) const { return at(i); }
    QChar front() const { return at(0); }
    QChar back() const { return at(size() - 1); }
    const char* begin() const { return d.data(); }
    const char* end() const { return d.data() + d.size(); }

    bool startsWith(const QString& s, Qt::CaseSensitivity cs = Qt::CaseSensitive) const {
        return d.size() >= s.d.size() && Equal(std::string_view{d}.substr(0, s.d.size()), s.d, cs);
    }
    bool startsWith(QChar c) const { return startsWith(QString(c)); }
    bool startsWith(const char* s) const { return startsWith(QString(s)); }
    bool endsWith(const QString& s, Qt::CaseSensitivity cs = Qt::CaseSensitive) const {
        return d.size() >= s.d.size() && Equal(std::string_view{d}.substr(d.size() - s.d.size()), s.d, cs);
    }
    bool endsWith(QChar c) const { return endsWith(QString(c)); }
    bool endsWith(const char* s) const { return endsWith(QString(s)); }
    qsizetype indexOf(const QString& s, qsizetype from = 0, Qt::CaseSensitivity cs = Qt::CaseSensitive) const {
        if (from < 0) from = std::max<qsizetype>(0, size() + from);
        if (cs == Qt::CaseSensitive) {
            const auto i = d.find(s.d, static_cast<std::size_t>(from));
            return i == std::string::npos ? -1 : static_cast<qsizetype>(i);
        }
        const auto hay = toLower(), needle = s.toLower();
        const auto i = hay.d.find(needle.d, static_cast<std::size_t>(from));
        return i == std::string::npos ? -1 : static_cast<qsizetype>(i);
    }
    qsizetype indexOf(QChar c, qsizetype from = 0, Qt::CaseSensitivity cs = Qt::CaseSensitive) const {
        return indexOf(QString(c), from, cs);
    }
    qsizetype indexOf(const char* s, qsizetype from = 0) const { return indexOf(QString(s), from); }
    qsizetype lastIndexOf(const QString& s) const {
        const auto i = d.rfind(s.d);
        return i == std::string::npos ? -1 : static_cast<qsizetype>(i);
    }
    qsizetype lastIndexOf(QChar c) const { return lastIndexOf(QString(c)); }
    qsizetype lastIndexOf(const char* s) const { return lastIndexOf(QString(s)); }
    bool contains(const QString& s, Qt::CaseSensitivity cs = Qt::CaseSensitive) const { return indexOf(s, 0, cs) >= 0; }
    bool contains(QChar c, Qt::CaseSensitivity cs = Qt::CaseSensitive) const { return indexOf(c, 0, cs) >= 0; }
    bool contains(const char* s) const { return indexOf(QString(s)) >= 0; }
    qsizetype count(QChar c) const { return count(QString(c)); }
    qsizetype count(const QString& s) const {
        if (s.isEmpty()) return 0;
        qsizetype n = 0;
        for (std::size_t i = d.find(s.d); i != std::string::npos; i = d.find(s.d, i + s.d.size())) ++n;
        return n;
    }

    QString mid(qsizetype pos, qsizetype len = -1) const {
        if (pos < 0) { if (len >= 0) len += pos; pos = 0; }
        if (pos >= size() || len == 0) return {};
        return fromStdString(d.substr(static_cast<std::size_t>(pos),
                                      len < 0 ? std::string::npos : static_cast<std::size_t>(len)));
    }
    QString left(qsizetype n) const { return n < 0 ? *this : mid(0, n); }
    QString right(qsizetype n) const { return n >= size() ? *this : mid(size() - std::max<qsizetype>(0, n)); }
    QString first(qsizetype n) const { return left(n); }
    QString last(qsizetype n) const { return right(n); }
    QString sliced(qsizetype pos) const { return mid(pos); }
    QString sliced(qsizetype pos, qsizetype n) const { return mid(pos, n); }
    QString chopped(qsizetype n) const { return left(size() - n); }
    void chop(qsizetype n) { d.resize(static_cast<std::size_t>(std::max<qsizetype>(0, size() - n))); }
    void truncate(qsizetype n) { if (n < size()) d.resize(static_cast<std::size_t>(std::max<qsizetype>(0, n))); }
    QString trimmed() const {
        const auto a = d.find_first_not_of(" \t\n\r\f\v");
        if (a == std::string::npos) return {};
        return fromStdString(d.substr(a, d.find_last_not_of(" \t\n\r\f\v") - a + 1));
    }
    QString simplified() const {
        QString out;
        bool space = false;
        for (const char c : trimmed().d) {
            if (std::isspace(static_cast<unsigned char>(c))) { space = true; continue; }
            if (space) { out.d.push_back(' '); space = false; }
            out.d.push_back(c);
        }
        return out;
    }
    QString toLower() const {
        QString o = *this;
        for (auto& c : o.d) if (static_cast<unsigned char>(c) < 128) c = static_cast<char>(std::tolower(c));
        return o;
    }
    QString toUpper() const {
        QString o = *this;
        for (auto& c : o.d) if (static_cast<unsigned char>(c) < 128) c = static_cast<char>(std::toupper(c));
        return o;
    }
    QString& replace(const QString& before, const QString& after, Qt::CaseSensitivity cs = Qt::CaseSensitive) {
        if (before.isEmpty()) return *this;
        qsizetype pos = 0;
        while ((pos = indexOf(before, pos, cs)) >= 0) {
            d.replace(static_cast<std::size_t>(pos), before.d.size(), after.d);
            pos += after.size();
        }
        return *this;
    }
    QString& replace(QChar before, QChar after) { return replace(QString(before), QString(after)); }
    QString& replace(QChar before, const QString& after) { return replace(QString(before), after); }
    QString& replace(qsizetype pos, qsizetype len, const QString& after) {
        if (pos >= 0 && pos <= size()) d.replace(static_cast<std::size_t>(pos), static_cast<std::size_t>(len), after.d);
        return *this;
    }
    QString& remove(const QString& s, Qt::CaseSensitivity cs = Qt::CaseSensitive) { return replace(s, QString{}, cs); }
    QString& remove(QChar c) { return replace(QString(c), QString{}); }
    QString& remove(qsizetype pos, qsizetype len) {
        if (pos >= 0 && pos < size()) d.erase(static_cast<std::size_t>(pos), static_cast<std::size_t>(len));
        return *this;
    }
    QString& insert(qsizetype pos, const QString& s) {
        d.insert(static_cast<std::size_t>(std::clamp<qsizetype>(pos, 0, size())), s.d);
        return *this;
    }
    QString repeated(qsizetype n) const {
        QString o;
        for (qsizetype i = 0; i < n; ++i) o.d += d;
        return o;
    }
    QString leftJustified(qsizetype width, QChar fill = QChar(' '), bool truncate = false) const {
        QString o = *this;
        if (o.size() < width) o.resize(width, fill);
        else if (truncate) o.truncate(width);
        return o;
    }
    QString rightJustified(qsizetype width, QChar fill = QChar(' '), bool truncate = false) const {
        if (size() >= width) return truncate ? left(width) : *this;
        return QString(width - size(), fill) + *this;
    }
    inline QString section(const QString& sep, qsizetype start, qsizetype end = -1) const;
    QString section(QChar sep, qsizetype start, qsizetype end = -1) const { return section(QString(sep), start, end); }
    inline QStringList split(const QString& sep, Qt::SplitBehavior behavior = Qt::KeepEmptyParts,
                             Qt::CaseSensitivity cs = Qt::CaseSensitive) const;
    inline QStringList split(QChar sep, Qt::SplitBehavior behavior = Qt::KeepEmptyParts,
                             Qt::CaseSensitivity cs = Qt::CaseSensitive) const;
    inline QStringList split(const char* sep, Qt::SplitBehavior behavior = Qt::KeepEmptyParts) const;

    int compare(const QString& o, Qt::CaseSensitivity cs = Qt::CaseSensitive) const {
        if (cs == Qt::CaseSensitive) return d.compare(o.d) < 0 ? -1 : d == o.d ? 0 : 1;
        const auto a = toLower(), b = o.toLower();
        return a.d.compare(b.d) < 0 ? -1 : a.d == b.d ? 0 : 1;
    }

    int toInt(bool* ok = nullptr, int base = 10) const { return toUtf8().toInt(ok, base); }
    uint toUInt(bool* ok = nullptr, int base = 10) const { return toUtf8().toUInt(ok, base); }
    long toLong(bool* ok = nullptr, int base = 10) const { return static_cast<long>(toUtf8().toLongLong(ok, base)); }
    ulong toULong(bool* ok = nullptr, int base = 10) const { return static_cast<ulong>(toUtf8().toULongLong(ok, base)); }
    qint64 toLongLong(bool* ok = nullptr, int base = 10) const { return toUtf8().toLongLong(ok, base); }
    quint64 toULongLong(bool* ok = nullptr, int base = 10) const { return toUtf8().toULongLong(ok, base); }
    double toDouble(bool* ok = nullptr) const { return trimmed().toUtf8().toDouble(ok); }
    float toFloat(bool* ok = nullptr) const { return static_cast<float>(toDouble(ok)); }

    // %1..%99 substitution: each arg() replaces the lowest-numbered marker.
    QString arg(const QString& a, int field_width = 0, QChar fill = QChar(' ')) const {
        return Substitute(Pad(a, field_width, fill));
    }
    QString arg(const char* a, int field_width = 0, QChar fill = QChar(' ')) const { return arg(QString(a), field_width, fill); }
    QString arg(QChar a, int field_width = 0, QChar fill = QChar(' ')) const { return arg(QString(a), field_width, fill); }
    QString arg(QLatin1String a, int field_width = 0, QChar fill = QChar(' ')) const { return arg(QString(a), field_width, fill); }
    template <typename T, std::enable_if_t<std::is_integral_v<T> && !std::is_same_v<T, bool> &&
                                               !std::is_same_v<T, char>, int> = 0>
    QString arg(T a, int field_width = 0, int base = 10, QChar fill = QChar(' ')) const {
        return arg(number(a, base), field_width, fill);
    }
    QString arg(double a, int field_width = 0, char format = 'g', int precision = -1,
                QChar fill = QChar(' ')) const {
        return arg(number(a, format, precision < 0 ? 6 : precision), field_width, fill);
    }
    QString arg(bool) const = delete;
    // Multi-argument form: the n-th argument replaces the n-th lowest marker.
    template <typename... Rest,
              std::enable_if_t<(sizeof...(Rest) >= 1) &&
                                   (std::is_convertible_v<const Rest&, QString> && ...),
                               int> = 0>
    QString arg(const QString& a1, const QString& a2, const Rest&... rest) const {
        return SubstituteMany({a1, a2, QString(rest)...});
    }

    QString& append(const QString& s) { d += s.d; return *this; }
    QString& append(QChar c) { d += c.Utf8(); return *this; }
    QString& append(const char* s) { if (s) d += s; return *this; }
    QString& prepend(const QString& s) { d.insert(0, s.d); return *this; }
    void push_back(const QString& s) { d += s.d; }
    void push_back(QChar c) { d += c.Utf8(); }
    QString& operator+=(const QString& s) { d += s.d; return *this; }
    QString& operator+=(QChar c) { d += c.Utf8(); return *this; }
    QString& operator+=(char c) { d.push_back(c); return *this; }
    QString& operator+=(const char* s) { if (s) d += s; return *this; }
    QString& operator+=(QLatin1String s) { d += FromLatin1(s.p, s.n); return *this; }
    QString& operator+=(const QByteArray& s) { d += s.toStdString(); return *this; }

    friend bool operator==(const QString& a, const QString& b) { return a.d == b.d; }
    friend bool operator!=(const QString& a, const QString& b) { return a.d != b.d; }
    friend bool operator<(const QString& a, const QString& b) { return a.d < b.d; }
    friend bool operator>(const QString& a, const QString& b) { return a.d > b.d; }
    friend bool operator<=(const QString& a, const QString& b) { return a.d <= b.d; }
    friend bool operator>=(const QString& a, const QString& b) { return a.d >= b.d; }
    friend bool operator==(const QString& a, const char* b) { return a.d == (b ? b : ""); }
    friend bool operator!=(const QString& a, const char* b) { return !(a == b); }
    friend bool operator==(const char* a, const QString& b) { return b == a; }
    friend bool operator!=(const char* a, const QString& b) { return !(b == a); }
    friend bool operator==(const QString& a, QLatin1String b) { return a == QString(b); }
    friend bool operator!=(const QString& a, QLatin1String b) { return !(a == b); }
    friend bool operator==(const QString& a, QChar b) { return a == QString(b); }
    friend bool operator!=(const QString& a, QChar b) { return !(a == b); }
    friend QString operator+(QString a, const QString& b) { a.d += b.d; return a; }
    friend QString operator+(QString a, const char* b) { return a += b; }
    friend QString operator+(const char* a, const QString& b) { return QString(a) += b; }
    friend QString operator+(QString a, QChar b) { return a += b; }
    friend QString operator+(QChar a, const QString& b) { return QString(a) += b; }
    friend QString operator+(QString a, char b) { return a += b; }
    friend QString operator+(QString a, QLatin1String b) { return a += b; }
    friend QString operator+(QLatin1String a, const QString& b) { return QString(a) += b; }

    template <typename F>
    void ForEachCodePoint(F&& f) const {
        for (std::size_t i = 0; i < d.size();) {
            const unsigned char c = static_cast<unsigned char>(d[i]);
            char32_t cp = c;
            std::size_t n = 1;
            if (c >= 0xF0 && i + 3 < d.size() + 0) { cp = c & 0x07; n = 4; }
            else if (c >= 0xE0) { cp = c & 0x0F; n = 3; }
            else if (c >= 0xC0) { cp = c & 0x1F; n = 2; }
            if (i + n > d.size()) { n = 1; cp = c; }
            for (std::size_t k = 1; k < n; ++k) cp = (cp << 6) | (static_cast<unsigned char>(d[i + k]) & 0x3F);
            f(cp);
            i += n;
        }
    }

private:
    static std::string FromLatin1(const char* s, qsizetype n) {
        std::string out;
        out.reserve(static_cast<std::size_t>(n));
        for (qsizetype i = 0; i < n; ++i) out += QChar(s[i]).Utf8();
        return out;
    }
    static bool Equal(std::string_view a, std::string_view b, Qt::CaseSensitivity cs) {
        if (a.size() != b.size()) return false;
        if (cs == Qt::CaseSensitive) return a == b;
        for (std::size_t i = 0; i < a.size(); ++i)
            if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
                return false;
        return true;
    }
    static std::string FormatDouble(double v, char format, int precision) {
        if (std::isnan(v)) return "nan";
        if (std::isinf(v)) return v < 0 ? "-inf" : "inf";
        char spec[8];
        const char f = (format == 'f' || format == 'F' || format == 'e' || format == 'E' ||
                        format == 'g' || format == 'G')
                           ? format
                           : 'g';
        std::snprintf(spec, sizeof spec, "%%.%d%c", std::clamp(precision, 0, 99), f);
        char buf[512];
        std::snprintf(buf, sizeof buf, spec, v);
        return buf;
    }
    static QString Pad(const QString& s, int width, QChar fill) {
        if (width > 0 && s.size() < width) return QString(width - s.size(), fill) + s;
        if (width < 0 && s.size() < -width) return s + QString(-width - s.size(), fill);
        return s;
    }
    QString SubstituteMany(const std::vector<QString>& values) const {
        std::set<int> markers;
        for (std::size_t i = 0; i + 1 < d.size(); ++i) {
            if (d[i] != '%' || !std::isdigit(static_cast<unsigned char>(d[i + 1]))) continue;
            int n = d[i + 1] - '0';
            if (i + 2 < d.size() && std::isdigit(static_cast<unsigned char>(d[i + 2]))) n = n * 10 + (d[i + 2] - '0');
            if (n >= 1) markers.insert(n);
        }
        std::map<int, const QString*> map;
        std::size_t k = 0;
        for (const int m : markers) { if (k >= values.size()) break; map[m] = &values[k++]; }
        QString out;
        for (std::size_t i = 0; i < d.size(); ++i) {
            if (d[i] == '%' && i + 1 < d.size() && std::isdigit(static_cast<unsigned char>(d[i + 1]))) {
                int n = d[i + 1] - '0';
                std::size_t len = 2;
                if (i + 2 < d.size() && std::isdigit(static_cast<unsigned char>(d[i + 2]))) { n = n * 10 + (d[i + 2] - '0'); len = 3; }
                if (const auto it = map.find(n); it != map.end()) { out.d += it->second->d; i += len - 1; continue; }
            }
            out.d.push_back(d[i]);
        }
        return out;
    }
    QString Substitute(const QString& value) const {
        int lowest = 100;
        for (std::size_t i = 0; i + 1 < d.size(); ++i) {
            if (d[i] != '%' || !std::isdigit(static_cast<unsigned char>(d[i + 1]))) continue;
            int n = d[i + 1] - '0';
            if (i + 2 < d.size() && std::isdigit(static_cast<unsigned char>(d[i + 2]))) n = n * 10 + (d[i + 2] - '0');
            if (n >= 1) lowest = std::min(lowest, n);
        }
        if (lowest == 100) return *this;
        QString out;
        for (std::size_t i = 0; i < d.size(); ++i) {
            if (d[i] == '%' && i + 1 < d.size() && std::isdigit(static_cast<unsigned char>(d[i + 1]))) {
                int n = d[i + 1] - '0';
                std::size_t len = 2;
                if (i + 2 < d.size() && std::isdigit(static_cast<unsigned char>(d[i + 2]))) {
                    n = n * 10 + (d[i + 2] - '0');
                    len = 3;
                }
                if (n == lowest) { out.d += value.d; i += len - 1; continue; }
            }
            out.d.push_back(d[i]);
        }
        return out;
    }
    std::string d;
};

#define QStringLiteral(str) QString::fromUtf8(str)
#define QByteArrayLiteral(str) QByteArray(str)

template <>
struct std::hash<QString> {
    std::size_t operator()(const QString& s) const noexcept { return std::hash<std::string>{}(s.toStdString()); }
};
template <>
struct std::hash<QByteArray> {
    std::size_t operator()(const QByteArray& s) const noexcept { return std::hash<std::string>{}(s.toStdString()); }
};
inline std::size_t qHash(const QString& s, std::size_t seed = 0) { return std::hash<QString>{}(s) ^ seed; }

// ---------------------------------------------------------------------------
// Containers
// ---------------------------------------------------------------------------
template <typename T>
class QList : public std::vector<T> {
public:
    using Base = std::vector<T>;
    using Base::Base;
    QList() = default;
    QList(std::initializer_list<T> init) : Base(init) {}
    qsizetype size() const { return static_cast<qsizetype>(Base::size()); }
    qsizetype count() const { return size(); }
    qsizetype length() const { return size(); }
    bool isEmpty() const { return Base::empty(); }
    void append(const T& v) { Base::push_back(v); }
    void append(T&& v) { Base::push_back(std::move(v)); }
    void append(const QList& o) { Base::insert(Base::end(), o.begin(), o.end()); }
    void prepend(const T& v) { Base::insert(Base::begin(), v); }
    QList& operator<<(const T& v) { Base::push_back(v); return *this; }
    QList& operator<<(const QList& o) { append(o); return *this; }
    QList& operator+=(const T& v) { Base::push_back(v); return *this; }
    QList& operator+=(const QList& o) { append(o); return *this; }
    const T& at(qsizetype i) const { return Base::at(static_cast<std::size_t>(i)); }
    T& operator[](qsizetype i) { return Base::operator[](static_cast<std::size_t>(i)); }
    const T& operator[](qsizetype i) const { return Base::operator[](static_cast<std::size_t>(i)); }
    T value(qsizetype i, const T& def = T{}) const { return i >= 0 && i < size() ? at(i) : def; }
    T& first() { return Base::front(); }
    const T& first() const { return Base::front(); }
    T& last() { return Base::back(); }
    const T& last() const { return Base::back(); }
    bool contains(const T& v) const { return std::find(Base::begin(), Base::end(), v) != Base::end(); }
    qsizetype indexOf(const T& v, qsizetype from = 0) const {
        for (qsizetype i = std::max<qsizetype>(0, from); i < size(); ++i) if (at(i) == v) return i;
        return -1;
    }
    void removeAt(qsizetype i) { Base::erase(Base::begin() + i); }
    void removeFirst() { Base::erase(Base::begin()); }
    void removeLast() { Base::pop_back(); }
    bool removeOne(const T& v) {
        const auto it = std::find(Base::begin(), Base::end(), v);
        if (it == Base::end()) return false;
        Base::erase(it);
        return true;
    }
    qsizetype removeAll(const T& v) {
        const auto before = size();
        Base::erase(std::remove(Base::begin(), Base::end(), v), Base::end());
        return before - size();
    }
    T takeFirst() { T v = std::move(Base::front()); removeFirst(); return v; }
    T takeLast() { T v = std::move(Base::back()); removeLast(); return v; }
    T takeAt(qsizetype i) { T v = std::move((*this)[i]); removeAt(i); return v; }
    QList mid(qsizetype pos, qsizetype len = -1) const {
        QList out;
        for (qsizetype i = std::max<qsizetype>(0, pos); i < size() && (len < 0 || i < pos + len); ++i) out.append(at(i));
        return out;
    }
};

inline QList<QByteArray> QByteArray::split(char sep) const {
    QList<QByteArray> out;
    std::size_t start = 0;
    while (true) {
        const auto end = d.find(sep, start);
        out.append(fromStdString(d.substr(start, end == std::string::npos ? std::string::npos : end - start)));
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return out;
}

class QStringList : public QList<QString> {
public:
    using QList<QString>::QList;
    QStringList() = default;
    QStringList(std::initializer_list<QString> init) : QList<QString>(init) {}
    QStringList(const QString& s) { append(s); }
    QStringList(const QList<QString>& l) : QList<QString>(l) {}
    QStringList& operator<<(const QString& v) { append(v); return *this; }
    QStringList& operator<<(const QStringList& o) { append(o); return *this; }
    friend QStringList operator+(QStringList a, const QStringList& b) { a.append(b); return a; }
    QString join(const QString& sep) const {
        QString out;
        for (qsizetype i = 0; i < size(); ++i) { if (i) out += sep; out += at(i); }
        return out;
    }
    QString join(QChar sep) const { return join(QString(sep)); }
    QString join(const char* sep) const { return join(QString(sep)); }
    bool contains(const QString& s, Qt::CaseSensitivity cs = Qt::CaseSensitive) const {
        for (const auto& v : *this) if (v.compare(s, cs) == 0) return true;
        return false;
    }
    QStringList filter(const QString& s, Qt::CaseSensitivity cs = Qt::CaseSensitive) const {
        QStringList out;
        for (const auto& v : *this) if (v.contains(s, cs)) out.append(v);
        return out;
    }
};

inline QStringList QString::split(const QString& sep, Qt::SplitBehavior behavior, Qt::CaseSensitivity cs) const {
    QStringList out;
    if (sep.isEmpty()) {
        ForEachCodePoint([&](char32_t c) { out.append(QString(QChar(c))); });
        return out;
    }
    qsizetype start = 0;
    while (true) {
        const qsizetype end = indexOf(sep, start, cs);
        QString part = mid(start, end < 0 ? -1 : end - start);
        if (!(behavior == Qt::SkipEmptyParts && part.isEmpty())) out.append(part);
        if (end < 0) break;
        start = end + sep.size();
        if (start > size()) break;
        if (start == size()) {
            if (behavior != Qt::SkipEmptyParts) out.append(QString{});
            break;
        }
    }
    return out;
}
// Qt semantics: fields are numbered from 0; negative indices count from the end.
inline QString QString::section(const QString& sep, qsizetype start, qsizetype end) const {
    const QStringList fields = split(sep);
    const qsizetype n = fields.size();
    if (start < 0) start += n;
    if (end < 0) end += n;
    start = std::max<qsizetype>(0, start);
    end = std::min<qsizetype>(n - 1, end);
    if (start > end) return {};
    QString out;
    for (qsizetype i = start; i <= end; ++i) { if (i > start) out += sep; out += fields.at(i); }
    return out;
}
inline QStringList QString::split(QChar sep, Qt::SplitBehavior behavior, Qt::CaseSensitivity cs) const {
    return split(QString(sep), behavior, cs);
}
inline QStringList QString::split(const char* sep, Qt::SplitBehavior behavior) const {
    return split(QString(sep), behavior);
}

template <typename T>
class QSet : public std::set<T> {
public:
    using std::set<T>::set;
    QSet() = default;
    QSet(std::initializer_list<T> init) : std::set<T>(init) {}
    bool contains(const T& v) const { return this->find(v) != this->end(); }
    bool remove(const T& v) { return this->erase(v) > 0; }
    qsizetype size() const { return static_cast<qsizetype>(std::set<T>::size()); }
    qsizetype count() const { return size(); }
    bool isEmpty() const { return this->empty(); }
    QSet& operator<<(const T& v) { this->insert(v); return *this; }
    QList<T> values() const { return QList<T>(this->begin(), this->end()); }
};

// Iteration follows Qt: range-for yields mapped values; iterators expose key()/value().
template <typename K, typename V>
class QMap {
    using Map = std::map<K, V>;

public:
    template <typename It, typename Ref>
    class Iterator {
    public:
        Iterator() = default;
        explicit Iterator(It i) : it{i} {}
        const K& key() const { return it->first; }
        Ref value() const { return it->second; }
        Ref operator*() const { return it->second; }
        auto operator->() const { return &it->second; }
        Iterator& operator++() { ++it; return *this; }
        Iterator operator++(int) { auto t = *this; ++it; return t; }
        Iterator& operator--() { --it; return *this; }
        bool operator==(const Iterator& o) const { return it == o.it; }
        bool operator!=(const Iterator& o) const { return it != o.it; }
        It it{};
    };
    using iterator = Iterator<typename Map::iterator, V&>;
    using const_iterator = Iterator<typename Map::const_iterator, const V&>;

    QMap() = default;
    QMap(std::initializer_list<std::pair<K, V>> init) { for (const auto& [k, v] : init) m[k] = v; }
    iterator insert(const K& k, const V& v) { m[k] = v; return iterator{m.find(k)}; }
    V value(const K& k, const V& def = V{}) const {
        const auto it = m.find(k);
        return it == m.end() ? def : it->second;
    }
    bool contains(const K& k) const { return m.find(k) != m.end(); }
    qsizetype remove(const K& k) { return static_cast<qsizetype>(m.erase(k)); }
    V take(const K& k) { V v = value(k); m.erase(k); return v; }
    V& operator[](const K& k) { return m[k]; }
    V operator[](const K& k) const { return value(k); }
    qsizetype size() const { return static_cast<qsizetype>(m.size()); }
    qsizetype count() const { return size(); }
    bool isEmpty() const { return m.empty(); }
    void clear() { m.clear(); }
    QList<K> keys() const { QList<K> out; for (const auto& p : m) out.append(p.first); return out; }
    QList<V> values() const { QList<V> out; for (const auto& p : m) out.append(p.second); return out; }
    iterator begin() { return iterator{m.begin()}; }
    iterator end() { return iterator{m.end()}; }
    const_iterator begin() const { return const_iterator{m.begin()}; }
    const_iterator end() const { return const_iterator{m.end()}; }
    const_iterator cbegin() const { return begin(); }
    const_iterator cend() const { return end(); }
    const_iterator constBegin() const { return begin(); }
    const_iterator constEnd() const { return end(); }
    iterator find(const K& k) { return iterator{m.find(k)}; }
    const_iterator find(const K& k) const { return const_iterator{m.find(k)}; }
    const_iterator constFind(const K& k) const { return find(k); }
    iterator erase(iterator it) { return iterator{m.erase(it.it)}; }
    const Map& StdMap() const { return m; }
    friend bool operator==(const QMap& a, const QMap& b) { return a.m == b.m; }
    friend bool operator!=(const QMap& a, const QMap& b) { return a.m != b.m; }

private:
    Map m;
};

// ---------------------------------------------------------------------------
// Environment / endianness
// ---------------------------------------------------------------------------
inline QString qEnvironmentVariable(const char* name, const QString& def = {}) {
    const char* v = std::getenv(name);
    return v ? QString::fromUtf8(v) : def;
}
inline bool qEnvironmentVariableIsSet(const char* name) { return std::getenv(name) != nullptr; }
inline bool qEnvironmentVariableIsEmpty(const char* name) {
    const char* v = std::getenv(name);
    return !v || !*v;
}
inline QByteArray qgetenv(const char* name) {
    const char* v = std::getenv(name);
    return v ? QByteArray(v) : QByteArray{};
}

template <typename T>
inline T qFromLittleEndian(const void* src) {
    static_assert(std::is_trivially_copyable_v<T>);
    std::array<unsigned char, sizeof(T)> b;
    std::memcpy(b.data(), src, sizeof(T));
    std::make_unsigned_t<std::conditional_t<std::is_integral_v<T>, T, std::uint64_t>> v{};
    if constexpr (std::is_integral_v<T>) {
        for (std::size_t i = 0; i < sizeof(T); ++i) v |= static_cast<decltype(v)>(b[i]) << (8 * i);
        return static_cast<T>(v);
    } else {
        T out;
        std::memcpy(&out, b.data(), sizeof(T));
        return out;
    }
}
template <typename T>
inline void qToLittleEndian(T value, void* dest) {
    static_assert(std::is_integral_v<T>);
    auto u = static_cast<std::make_unsigned_t<T>>(value);
    auto* out = static_cast<unsigned char*>(dest);
    for (std::size_t i = 0; i < sizeof(T); ++i) out[i] = static_cast<unsigned char>(u >> (8 * i));
}
template <typename T>
inline T qFromBigEndian(const void* src) {
    static_assert(std::is_integral_v<T>);
    const auto* b = static_cast<const unsigned char*>(src);
    std::make_unsigned_t<T> v{};
    for (std::size_t i = 0; i < sizeof(T); ++i) v = static_cast<decltype(v)>(v << 8 | b[i]);
    return static_cast<T>(v);
}
template <typename T>
inline void qToBigEndian(T value, void* dest) {
    static_assert(std::is_integral_v<T>);
    auto u = static_cast<std::make_unsigned_t<T>>(value);
    auto* out = static_cast<unsigned char*>(dest);
    for (std::size_t i = 0; i < sizeof(T); ++i) out[sizeof(T) - 1 - i] = static_cast<unsigned char>(u >> (8 * i));
}

// ---------------------------------------------------------------------------
// Date and time
// ---------------------------------------------------------------------------
class QDateTime {
public:
    QDateTime() = default;
    static qint64 currentMSecsSinceEpoch() {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::system_clock::now().time_since_epoch())
            .count();
    }
    static qint64 currentSecsSinceEpoch() { return currentMSecsSinceEpoch() / 1000; }
    static QDateTime currentDateTime() { return QDateTime(currentMSecsSinceEpoch(), false); }
    static QDateTime currentDateTimeUtc() { return QDateTime(currentMSecsSinceEpoch(), true); }
    static QDateTime fromMSecsSinceEpoch(qint64 ms) { return QDateTime(ms, false); }
    static QDateTime fromSecsSinceEpoch(qint64 s) { return QDateTime(s * 1000, false); }
    bool isValid() const { return valid; }
    qint64 toMSecsSinceEpoch() const { return ms; }
    qint64 toSecsSinceEpoch() const { return ms / 1000; }
    QDateTime toUTC() const { return QDateTime(ms, true); }
    QDateTime toLocalTime() const { return QDateTime(ms, false); }
    QDateTime addMSecs(qint64 v) const { return QDateTime(ms + v, utc); }
    QDateTime addSecs(qint64 v) const { return QDateTime(ms + v * 1000, utc); }
    qint64 msecsTo(const QDateTime& o) const { return o.ms - ms; }
    qint64 secsTo(const QDateTime& o) const { return (o.ms - ms) / 1000; }

    QString toString(Qt::DateFormat format = Qt::TextDate) const {
        if (!valid) return {};
        if (format == Qt::ISODateWithMs) return toString("yyyy-MM-ddTHH:mm:ss.zzz") + (utc ? "Z" : "");
        return toString("yyyy-MM-ddTHH:mm:ss") + (utc ? "Z" : "");
    }
    QString toString(const QString& format) const {
        if (!valid) return {};
        const std::tm t = Parts();
        const int millis = static_cast<int>(((ms % 1000) + 1000) % 1000);
        const std::string& f = format.toStdString();
        std::string out;
        const auto pad = [&](int v, int width) {
            char buf[16];
            std::snprintf(buf, sizeof buf, "%0*d", width, v);
            out += buf;
        };
        for (std::size_t i = 0; i < f.size();) {
            const auto run = [&](char c) {
                std::size_t n = 0;
                while (i + n < f.size() && f[i + n] == c) ++n;
                return n;
            };
            const char c = f[i];
            if (c == '\'') {
                const auto close = f.find('\'', i + 1);
                out += f.substr(i + 1, close == std::string::npos ? std::string::npos : close - i - 1);
                i = close == std::string::npos ? f.size() : close + 1;
                continue;
            }
            const std::size_t n = run(c);
            switch (c) {
            case 'y': if (n >= 4) { pad(t.tm_year + 1900, 4); i += 4; } else { pad((t.tm_year + 1900) % 100, 2); i += 2; } continue;
            case 'M': pad(t.tm_mon + 1, n >= 2 ? 2 : 1); i += std::min<std::size_t>(n, 2); continue;
            case 'd': pad(t.tm_mday, n >= 2 ? 2 : 1); i += std::min<std::size_t>(n, 2); continue;
            case 'H': case 'h': pad(c == 'h' && !(t.tm_hour % 12) ? 12 : c == 'h' ? t.tm_hour % 12 : t.tm_hour, n >= 2 ? 2 : 1); i += std::min<std::size_t>(n, 2); continue;
            case 'm': pad(t.tm_min, n >= 2 ? 2 : 1); i += std::min<std::size_t>(n, 2); continue;
            case 's': pad(t.tm_sec, n >= 2 ? 2 : 1); i += std::min<std::size_t>(n, 2); continue;
            case 'z': if (n >= 3) { pad(millis, 3); i += 3; } else { pad(millis, 1); i += 1; } continue;
            default: out.push_back(c); ++i; continue;
            }
        }
        return QString::fromStdString(out);
    }
    QString toString(const char* format) const { return toString(QString(format)); }
    friend bool operator<(const QDateTime& a, const QDateTime& b) { return a.ms < b.ms; }
    friend bool operator==(const QDateTime& a, const QDateTime& b) { return a.ms == b.ms; }

private:
    QDateTime(qint64 msecs, bool is_utc) : ms{msecs}, utc{is_utc}, valid{true} {}
    std::tm Parts() const {
        const std::time_t secs = static_cast<std::time_t>(ms >= 0 ? ms / 1000 : (ms - 999) / 1000);
        std::tm t{};
        if (utc) gmtime_r(&secs, &t);
        else localtime_r(&secs, &t);
        return t;
    }
    qint64 ms{};
    bool utc{};
    bool valid{};
};

// ---------------------------------------------------------------------------
// Hashing / UUIDs
// ---------------------------------------------------------------------------
namespace QtCompat::detail {
class Sha256 {
public:
    void Add(const unsigned char* p, std::size_t n) {
        total += n;
        while (n) {
            const std::size_t take = std::min(n, std::size_t{64} - fill);
            std::memcpy(block.data() + fill, p, take);
            fill += take; p += take; n -= take;
            if (fill == 64) { Compress(); fill = 0; }
        }
    }
    std::array<unsigned char, 32> Finish() {
        const std::uint64_t bits = total * 8;
        const unsigned char one = 0x80, zero = 0;
        Add(&one, 1);
        while (fill != 56) Add(&zero, 1);
        unsigned char len[8];
        for (int i = 0; i < 8; ++i) len[i] = static_cast<unsigned char>(bits >> (56 - 8 * i));
        Add(len, 8);
        std::array<unsigned char, 32> out;
        for (int i = 0; i < 8; ++i)
            for (int j = 0; j < 4; ++j) out[i * 4 + j] = static_cast<unsigned char>(h[i] >> (24 - 8 * j));
        return out;
    }

private:
    static std::uint32_t R(std::uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
    void Compress() {
        static constexpr std::uint32_t k[64] = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
            0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
            0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
            0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
            0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
            0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
            0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
            0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
        std::uint32_t w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = std::uint32_t{block[i * 4]} << 24 | std::uint32_t{block[i * 4 + 1]} << 16 |
                   std::uint32_t{block[i * 4 + 2]} << 8 | block[i * 4 + 3];
        for (int i = 16; i < 64; ++i) {
            const auto s0 = R(w[i - 15], 7) ^ R(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const auto s1 = R(w[i - 2], 17) ^ R(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        auto a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            const auto t1 = hh + (R(e, 6) ^ R(e, 11) ^ R(e, 25)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
            const auto t2 = (R(a, 2) ^ R(a, 13) ^ R(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }
    std::array<std::uint32_t, 8> h{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                   0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    std::array<unsigned char, 64> block{};
    std::size_t fill{};
    std::uint64_t total{};
};
} // namespace QtCompat::detail

class QCryptographicHash {
public:
    enum Algorithm { Sha256 = 4 };
    explicit QCryptographicHash(Algorithm) {}
    void addData(QByteArrayView data) {
        sha.Add(reinterpret_cast<const unsigned char*>(data.data()), static_cast<std::size_t>(data.size()));
    }
    void addData(const char* data, qsizetype n) { addData(QByteArrayView(data, n)); }
    QByteArray result() {
        if (!done) { digest = sha.Finish(); done = true; }
        return QByteArray(reinterpret_cast<const char*>(digest.data()), 32);
    }
    void reset() { sha = {}; done = false; }
    static QByteArray hash(QByteArrayView data, Algorithm a) {
        QCryptographicHash h(a);
        h.addData(data);
        return h.result();
    }
    static QByteArray hash(const QByteArray& data, Algorithm a) { return hash(QByteArrayView(data), a); }

private:
    QtCompat::detail::Sha256 sha;
    std::array<unsigned char, 32> digest{};
    bool done{};
};

class QUuid {
public:
    enum StringFormat { WithBraces = 0, WithoutBraces = 1, Id128 = 3 };
    QUuid() = default;
    explicit QUuid(const QString& text) { Parse(text.toStdString()); }
    explicit QUuid(const char* text) { Parse(text ? text : ""); }
    static QUuid createUuid() {
        QUuid u;
        auto& rng = QtCompat::detail::Random();
        for (int i = 0; i < 16; i += 8) {
            const std::uint64_t v = rng();
            for (int j = 0; j < 8; ++j) u.b[i + j] = static_cast<unsigned char>(v >> (8 * j));
        }
        u.b[6] = static_cast<unsigned char>((u.b[6] & 0x0F) | 0x40); // version 4
        u.b[8] = static_cast<unsigned char>((u.b[8] & 0x3F) | 0x80); // RFC 4122 variant
        return u;
    }
    static QUuid fromRfc4122(QByteArrayView bytes) {
        QUuid u;
        if (bytes.size() == 16) std::memcpy(u.b.data(), bytes.data(), 16);
        return u;
    }
    bool isNull() const { return std::all_of(b.begin(), b.end(), [](unsigned char c) { return c == 0; }); }
    QByteArray toRfc4122() const { return QByteArray(reinterpret_cast<const char*>(b.data()), 16); }
    QString toString(StringFormat format = WithBraces) const {
        static constexpr char digits[] = "0123456789abcdef";
        std::string s;
        for (int i = 0; i < 16; ++i) {
            if (format != Id128 && (i == 4 || i == 6 || i == 8 || i == 10)) s.push_back('-');
            s.push_back(digits[b[i] >> 4]);
            s.push_back(digits[b[i] & 15]);
        }
        return QString::fromStdString(format == WithBraces ? "{" + s + "}" : s);
    }
    friend bool operator==(const QUuid& a, const QUuid& c) { return a.b == c.b; }
    friend bool operator!=(const QUuid& a, const QUuid& c) { return a.b != c.b; }

private:
    void Parse(std::string s) {
        if (s.size() == 38 && s.front() == '{' && s.back() == '}') s = s.substr(1, 36);
        if (s.size() != 36 || s[8] != '-' || s[13] != '-' || s[18] != '-' || s[23] != '-') return;
        std::array<unsigned char, 16> out{};
        int n = 0;
        for (std::size_t i = 0; i < s.size(); ++i) {
            if (i == 8 || i == 13 || i == 18 || i == 23) continue;
            const char c = s[i];
            int v;
            if (c >= '0' && c <= '9') v = c - '0';
            else if (c >= 'a' && c <= 'f') v = c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') v = c - 'A' + 10;
            else return;
            out[n / 2] = static_cast<unsigned char>(n % 2 ? out[n / 2] | v : v << 4);
            ++n;
        }
        b = out;
    }
    std::array<unsigned char, 16> b{};
};

// ---------------------------------------------------------------------------
// Regular expressions (ECMAScript grammar; adequate for the simple patterns used)
// ---------------------------------------------------------------------------
class QRegularExpressionMatch {
public:
    bool hasMatch() const { return matched; }
    QString captured(int n = 0) const {
        return n >= 0 && static_cast<std::size_t>(n) < groups.size() ? QString::fromStdString(groups[n]) : QString{};
    }
    bool matched{};
    std::vector<std::string> groups;
};
class QRegularExpression {
public:
    enum PatternOption { NoPatternOption = 0, CaseInsensitiveOption = 1 };
    QRegularExpression() = default;
    explicit QRegularExpression(const QString& pattern, int options = NoPatternOption) {
        try {
            re.emplace(pattern.toStdString(), (options & CaseInsensitiveOption)
                                                  ? std::regex::ECMAScript | std::regex::icase
                                                  : std::regex::ECMAScript);
        } catch (const std::regex_error&) {
            re.reset();
        }
    }
    bool isValid() const { return re.has_value(); }
    QRegularExpressionMatch match(const QString& subject) const {
        QRegularExpressionMatch m;
        if (!re) return m;
        std::smatch sm;
        const std::string& s = subject.toStdString();
        if (std::regex_search(s, sm, *re)) {
            m.matched = true;
            for (const auto& g : sm) m.groups.push_back(g.str());
        }
        return m;
    }

private:
    std::optional<std::regex> re;
};

// ---------------------------------------------------------------------------
// Files
// ---------------------------------------------------------------------------
class QIODevice {
public:
    enum OpenModeFlag {
        NotOpen = 0, ReadOnly = 1, WriteOnly = 2, ReadWrite = 3, Append = 4, Truncate = 8,
        Text = 16, Unbuffered = 32, NewOnly = 64, ExistingOnly = 128
    };
    using OpenMode = QFlags<OpenModeFlag>;

    virtual ~QIODevice() = default;
    virtual bool open(OpenMode mode) = 0;
    virtual void close() = 0;
    bool isOpen() const { return mode_ != NotOpen; }
    bool isReadable() const { return (int(mode_) & ReadOnly) != 0; }
    bool isWritable() const { return (int(mode_) & WriteOnly) != 0; }
    OpenMode openMode() const { return mode_; }
    QString errorString() const { return error_.isEmpty() ? QString("Unknown error") : error_; }

    virtual qint64 read(char* data, qint64 max) = 0;
    virtual qint64 write(const char* data, qint64 n) = 0;
    virtual bool atEnd() const = 0;
    virtual qint64 size() const = 0;
    virtual qint64 pos() const = 0;
    virtual bool seek(qint64 pos) = 0;

    QByteArray read(qint64 max) {
        QByteArray out(static_cast<qsizetype>(std::max<qint64>(0, max)), '\0');
        const qint64 n = read(out.data(), max);
        out.resize(static_cast<qsizetype>(std::max<qint64>(0, n)));
        return out;
    }
    QByteArray readAll() {
        QByteArray out;
        char buf[65536];
        while (true) {
            const qint64 n = read(buf, sizeof buf);
            if (n <= 0) break;
            out.append(buf, static_cast<qsizetype>(n));
        }
        return out;
    }
    QByteArray readLine(qint64 max = 0) {
        QByteArray out;
        char c;
        while ((max <= 0 || out.size() < max) && read(&c, 1) == 1) {
            out.append(c);
            if (c == '\n') break;
        }
        return out;
    }
    qint64 write(const QByteArray& b) { return write(b.constData(), b.size()); }
    qint64 write(const char* s) { return write(s, static_cast<qint64>(std::strlen(s))); }
    qint64 write(QByteArrayView b) { return write(b.data(), b.size()); }

protected:
    OpenMode mode_{NotOpen};
    QString error_;
};
QT_COMPAT_DECLARE_FLAG_OPS(QIODevice::OpenModeFlag)

class QDir;

class QFile : public QIODevice {
public:
    QFile() = default;
    explicit QFile(const QString& name) : name_{name} {}
    ~QFile() override { close(); }
    QFile(const QFile&) = delete;
    QFile& operator=(const QFile&) = delete;

    QString fileName() const { return name_; }
    void setFileName(const QString& name) { close(); name_ = name; }

    bool open(OpenMode mode) override {
        close();
        const int m = int(mode);
        const bool read = m & ReadOnly, write = m & WriteOnly, append = m & Append;
        const std::string& path = name_.toStdString();
        if ((m & NewOnly) && exists(name_)) { error_ = "File exists"; return false; }
        if ((m & ExistingOnly) && !exists(name_)) { error_ = "No such file"; return false; }
        const char* fm = "rb";
        if (append) fm = read ? "a+b" : "ab";
        else if (read && write) fm = exists(name_) && !(m & Truncate) ? "r+b" : "w+b";
        else if (write) fm = "wb";
        f_ = std::fopen(path.c_str(), fm);
        if (!f_) { error_ = QString::fromUtf8(std::strerror(errno)); return false; }
        mode_ = mode;
        return true;
    }
    void close() override {
        if (f_) std::fclose(f_);
        f_ = nullptr;
        mode_ = NotOpen;
    }
    bool flush() { return f_ && std::fflush(f_) == 0; }
    qint64 read(char* data, qint64 max) override {
        if (!f_ || max <= 0) return f_ ? 0 : -1;
        return static_cast<qint64>(std::fread(data, 1, static_cast<std::size_t>(max), f_));
    }
    using QIODevice::read;
    qint64 write(const char* data, qint64 n) override {
        if (!f_ || !isWritable()) return -1;
        const auto w = std::fwrite(data, 1, static_cast<std::size_t>(n), f_);
        if (static_cast<qint64>(w) != n) { error_ = "Write failed"; return w ? static_cast<qint64>(w) : -1; }
        return n;
    }
    using QIODevice::write;
    bool atEnd() const override {
        if (!f_) return true;
        const long cur = std::ftell(f_);
        return cur >= 0 && static_cast<qint64>(cur) >= size();
    }
    qint64 size() const override {
        std::error_code ec;
        const auto s = std::filesystem::file_size(name_.toStdString(), ec);
        if (f_) {
            const long cur = std::ftell(f_);
            std::fseek(f_, 0, SEEK_END);
            const long end = std::ftell(f_);
            std::fseek(f_, cur, SEEK_SET);
            return end;
        }
        return ec ? 0 : static_cast<qint64>(s);
    }
    qint64 pos() const override { return f_ ? std::ftell(f_) : 0; }
    bool seek(qint64 p) override { return f_ && std::fseek(f_, static_cast<long>(p), SEEK_SET) == 0; }

    bool exists() const { return exists(name_); }
    bool remove() { close(); return remove(name_); }
    bool rename(const QString& to) {
        close();
        if (!rename(name_, to)) return false;
        name_ = to;
        return true;
    }
    bool copy(const QString& to) const { return copy(name_, to); }
    bool link(const QString& to) const { return link(name_, to); }
    static bool link(const QString& target, const QString& link_name) {
        std::error_code ec;
        std::filesystem::create_symlink(target.toStdString(), link_name.toStdString(), ec);
        return !ec;
    }

    static bool exists(const QString& path) {
        std::error_code ec;
        return !path.isEmpty() && std::filesystem::exists(path.toStdString(), ec);
    }
    static bool remove(const QString& path) {
        std::error_code ec;
        if (std::filesystem::is_directory(path.toStdString(), ec)) return false;
        return std::filesystem::remove(path.toStdString(), ec) && !ec;
    }
    // Like Qt: never overwrites an existing destination.
    static bool copy(const QString& from, const QString& to) {
        std::error_code ec;
        if (exists(to) || !std::filesystem::is_regular_file(from.toStdString(), ec)) return false;
        return std::filesystem::copy_file(from.toStdString(), to.toStdString(), ec) && !ec;
    }
    static bool rename(const QString& from, const QString& to) {
        std::error_code ec;
        if (exists(to) || !exists(from)) return false;
        std::filesystem::rename(from.toStdString(), to.toStdString(), ec);
        return !ec;
    }
    static bool ReplaceFile(const std::string& from, const std::string& to) {
        std::error_code ec;
        std::filesystem::rename(from, to, ec);
        if (!ec) return true;
        // FAT volumes may refuse to rename over an existing file.
        std::filesystem::remove(to, ec);
        ec.clear();
        std::filesystem::rename(from, to, ec);
        return !ec;
    }

private:
    QString name_;
    mutable std::FILE* f_{};
};

// Buffers in memory; commit() writes a sibling temporary file and moves it into place.
class QSaveFile : public QIODevice {
public:
    explicit QSaveFile(const QString& name) : name_{name} {}
    ~QSaveFile() override = default;
    QString fileName() const { return name_; }
    void setFileName(const QString& name) { name_ = name; }
    bool open(OpenMode mode) override {
        if (!(int(mode) & WriteOnly) || (int(mode) & Append)) { error_ = "Unsupported mode"; return false; }
        buffer_.clear();
        failed_ = false;
        mode_ = mode;
        return true;
    }
    void close() override {} // Qt forbids close(); commit() or destruction ends the write.
    qint64 read(char*, qint64) override { return -1; }
    using QIODevice::read;
    qint64 write(const char* data, qint64 n) override {
        if (!isOpen() || n < 0) return -1;
        buffer_.append(data, static_cast<qsizetype>(n));
        return n;
    }
    using QIODevice::write;
    bool atEnd() const override { return true; }
    qint64 size() const override { return buffer_.size(); }
    qint64 pos() const override { return buffer_.size(); }
    bool seek(qint64) override { return false; }
    void cancelWriting() { failed_ = true; }
    void setDirectWriteFallback(bool) {}
    bool commit() {
        if (!isOpen()) return false;
        mode_ = NotOpen;
        if (failed_) return false;
        const std::string target = name_.toStdString();
        const std::string temp = target + ".tmp" + std::to_string(QtCompat::detail::Random()() % 1000000);
        std::FILE* f = std::fopen(temp.c_str(), "wb");
        if (!f) { error_ = QString::fromUtf8(std::strerror(errno)); return false; }
        const bool wrote = std::fwrite(buffer_.constData(), 1, static_cast<std::size_t>(buffer_.size()), f) ==
                           static_cast<std::size_t>(buffer_.size());
        const bool flushed = std::fflush(f) == 0;
        const bool closed = std::fclose(f) == 0;
        if (!wrote || !flushed || !closed || !QFile::ReplaceFile(temp, target)) {
            std::error_code ec;
            std::filesystem::remove(temp, ec);
            error_ = "Could not write " + name_;
            return false;
        }
        return true;
    }

private:
    QString name_;
    QByteArray buffer_;
    bool failed_{};
};

class QFileInfo {
public:
    QFileInfo() = default;
    QFileInfo(const QString& path) : p{path} {}
    QFileInfo(const char* path) : p{path} {}
    QFileInfo(const QFile& f) : p{f.fileName()} {}
    inline QFileInfo(const QDir& dir, const QString& name);

    bool exists() const { return exists(p); }
    static bool exists(const QString& path) { return QFile::exists(path); }
    bool isFile() const { std::error_code ec; return std::filesystem::is_regular_file(Std(), ec); }
    bool isDir() const { std::error_code ec; return std::filesystem::is_directory(Std(), ec); }
    bool isSymLink() const { std::error_code ec; return !p.isEmpty() && std::filesystem::is_symlink(std::filesystem::symlink_status(Std(), ec)); }
    bool isReadable() const { return exists(); }
    bool isWritable() const { return exists(); }
    bool isAbsolute() const { return QtCompat::detail::IsAbsolute(p.toStdString()); }
    bool isRelative() const { return !isAbsolute(); }
    qint64 size() const { std::error_code ec; const auto s = std::filesystem::file_size(Std(), ec); return ec ? 0 : static_cast<qint64>(s); }
    QString filePath() const { return p; }
    QString fileName() const {
        const auto& s = p.toStdString();
        const auto slash = s.find_last_of('/');
        return QString::fromStdString(slash == std::string::npos ? s : s.substr(slash + 1));
    }
    QString path() const {
        const auto& s = p.toStdString();
        const auto slash = s.find_last_of('/');
        if (slash == std::string::npos) return ".";
        if (slash == 0) return "/";
        if (s[slash - 1] == ':') return QString::fromStdString(s.substr(0, slash + 1));
        return QString::fromStdString(s.substr(0, slash));
    }
    QString absoluteFilePath() const { return QString::fromStdString(QtCompat::detail::Absolute(p.toStdString())); }
    QString absolutePath() const { return QFileInfo(absoluteFilePath()).path(); }
    QString canonicalFilePath() const { return exists() ? absoluteFilePath() : QString{}; }
    QString canonicalPath() const { return exists() ? absolutePath() : QString{}; }
    QString baseName() const { const auto n = fileName(); const auto i = n.indexOf('.'); return i < 0 ? n : n.left(i); }
    QString completeBaseName() const { const auto n = fileName(); const auto i = n.lastIndexOf('.'); return i < 0 ? n : n.left(i); }
    QString suffix() const { const auto n = fileName(); const auto i = n.lastIndexOf('.'); return i < 0 ? QString{} : n.mid(i + 1); }
    QString completeSuffix() const { const auto n = fileName(); const auto i = n.indexOf('.'); return i < 0 ? QString{} : n.mid(i + 1); }
    inline QDir dir() const;
    inline QDir absoluteDir() const;
    QDateTime lastModified() const {
        std::error_code ec;
        const auto t = std::filesystem::last_write_time(Std(), ec);
        if (ec) return {};
        const auto sys = std::chrono::time_point_cast<std::chrono::milliseconds>(
            t - std::filesystem::file_time_type::clock::now() + std::chrono::system_clock::now());
        return QDateTime::fromMSecsSinceEpoch(sys.time_since_epoch().count());
    }
    void refresh() {}

private:
    std::filesystem::path Std() const { return std::filesystem::path(p.toStdString()); }
    QString p;
};

class QDir {
public:
    enum Filter {
        Dirs = 0x001, Files = 0x002, Drives = 0x004, NoSymLinks = 0x008, AllEntries = Dirs | Files | Drives,
        TypeMask = 0x00f, Readable = 0x010, Writable = 0x020, Executable = 0x040, Modified = 0x080,
        Hidden = 0x100, System = 0x200, AllDirs = 0x400, CaseSensitive = 0x800, NoDot = 0x2000,
        NoDotDot = 0x4000, NoDotAndDotDot = NoDot | NoDotDot, NoFilter = -1
    };
    using Filters = QFlags<Filter>;
    enum SortFlag {
        Name = 0x00, Time = 0x01, Size = 0x02, Unsorted = 0x03, SortByMask = 0x03, DirsFirst = 0x04,
        Reversed = 0x08, IgnoreCase = 0x10, DirsLast = 0x20, LocaleAware = 0x40, Type = 0x80, NoSort = -1
    };
    using SortFlags = QFlags<SortFlag>;

    QDir() : p{"."} {}
    QDir(const QString& path) : p{path.isEmpty() ? QString(".") : path} {}
    QDir(const char* path) : QDir(QString(path)) {}

    QString path() const { return p; }
    void setPath(const QString& path) { p = path.isEmpty() ? QString(".") : path; }
    QString absolutePath() const { return QString::fromStdString(QtCompat::detail::Absolute(p.toStdString())); }
    QString canonicalPath() const { return exists() ? absolutePath() : QString{}; }
    QString dirName() const { return QFileInfo(QString::fromStdString(QtCompat::detail::CleanPath(p.toStdString()))).fileName(); }
    QString filePath(const QString& name) const {
        if (QtCompat::detail::IsAbsolute(name.toStdString())) return name;
        if (p == ".") return name;
        return p.endsWith('/') ? p + name : p + "/" + name;
    }
    QString absoluteFilePath(const QString& name) const {
        if (QtCompat::detail::IsAbsolute(name.toStdString())) return name;
        return QString::fromStdString(QtCompat::detail::CleanPath(absolutePath().toStdString() + "/" + name.toStdString()));
    }
    QString relativeFilePath(const QString& file) const {
        const auto base = Segments(absolutePath().toStdString());
        const auto target = Segments(QtCompat::detail::Absolute(file.toStdString()));
        if (base.first != target.first) return file;
        std::size_t common = 0;
        while (common < base.second.size() && common < target.second.size() &&
               base.second[common] == target.second[common])
            ++common;
        std::string out;
        for (std::size_t i = common; i < base.second.size(); ++i) out += out.empty() ? ".." : "/..";
        for (std::size_t i = common; i < target.second.size(); ++i) {
            if (!out.empty()) out += '/';
            out += target.second[i];
        }
        return QString::fromStdString(out);
    }
    bool exists() const { std::error_code ec; return std::filesystem::is_directory(p.toStdString(), ec); }
    bool exists(const QString& name) const { return QFile::exists(filePath(name)); }
    bool isReadable() const { return exists(); }
    bool isRoot() const { const auto c = QtCompat::detail::CleanPath(absolutePath().toStdString()); return c == "/" || (c.size() >= 2 && c.back() == '/' ); }
    bool isAbsolute() const { return QtCompat::detail::IsAbsolute(p.toStdString()); }
    bool mkdir(const QString& name) const {
        std::error_code ec;
        return std::filesystem::create_directory(filePath(name).toStdString(), ec) && !ec;
    }
    bool mkpath(const QString& path) const {
        return QtCompat::detail::MakeDirs(filePath(path).toStdString());
    }
    bool rmdir(const QString& name) const {
        std::error_code ec;
        return std::filesystem::is_directory(filePath(name).toStdString(), ec) &&
               std::filesystem::remove(filePath(name).toStdString(), ec) && !ec;
    }
    bool remove(const QString& name) const { return QFile::remove(filePath(name)); }
    bool rename(const QString& from, const QString& to) const {
        std::error_code ec;
        if (QFile::exists(filePath(to))) return false;
        std::filesystem::rename(filePath(from).toStdString(), filePath(to).toStdString(), ec);
        return !ec;
    }
    bool removeRecursively() const {
        if (!exists()) return true;
        std::error_code ec;
        std::filesystem::remove_all(p.toStdString(), ec);
        return !ec && !exists();
    }
    bool cd(const QString& name) {
        const QDir next(QString::fromStdString(QtCompat::detail::CleanPath(filePath(name).toStdString())));
        if (!next.exists()) return false;
        p = next.p;
        return true;
    }
    bool cdUp() { return cd(".."); }

    QStringList entryList(Filters filters = Filters(NoFilter), SortFlags sort = SortFlags(NoSort)) const {
        return entryList({}, filters, sort);
    }
    QStringList entryList(const QStringList& name_filters, Filters filters = Filters(NoFilter),
                          SortFlags sort = SortFlags(NoSort)) const {
        QStringList out;
        for (const auto& e : Entries(name_filters, filters, sort)) out.append(QString::fromStdString(e.name));
        return out;
    }
    QList<QFileInfo> entryInfoList(Filters filters = Filters(NoFilter), SortFlags sort = SortFlags(NoSort)) const {
        return entryInfoList({}, filters, sort);
    }
    QList<QFileInfo> entryInfoList(const QStringList& name_filters, Filters filters = Filters(NoFilter),
                                   SortFlags sort = SortFlags(NoSort)) const {
        QList<QFileInfo> out;
        for (const auto& e : Entries(name_filters, filters, sort)) out.append(QFileInfo(filePath(QString::fromStdString(e.name))));
        return out;
    }

    static QString cleanPath(const QString& path) { return QString::fromStdString(QtCompat::detail::CleanPath(path.toStdString())); }
    static QString fromNativeSeparators(const QString& path) { QString o = path; return o.replace('\\', '/'); }
    static QString toNativeSeparators(const QString& path) { return path; }
    static QString currentPath() { return QString::fromStdString(QtCompat::detail::CurrentDir()); }
    static QString homePath() {
        const char* home = std::getenv("HOME");
        return home ? QString::fromUtf8(home) : currentPath();
    }
    static QString tempPath() { return homePath(); }
    static QChar separator() { return QChar('/'); }
    static bool isAbsolutePath(const QString& path) { return QtCompat::detail::IsAbsolute(path.toStdString()); }
    static bool isRelativePath(const QString& path) { return !isAbsolutePath(path); }
    static QDir current() { return QDir(currentPath()); }

    // Shared with QDirIterator.
    static bool Accept(const std::filesystem::directory_entry& entry, const QStringList& name_filters,
                       int filters) {
        if (filters == NoFilter) filters = AllEntries;
        std::error_code ec;
        const std::string name = entry.path().filename().string();
        if (name == "." || name == "..") return false;
        if (!(filters & Hidden) && !name.empty() && name[0] == '.') return false;
        const bool symlink = entry.is_symlink(ec);
        if ((filters & NoSymLinks) && symlink) return false;
        const bool is_dir = entry.is_directory(ec);
        const bool is_file = !is_dir && (entry.is_regular_file(ec) || ((filters & System) && entry.exists(ec)));
        if (is_dir) {
            if (!(filters & (Dirs | AllDirs))) return false;
            if ((filters & AllDirs)) return true; // AllDirs ignores name filters
        } else if (is_file) {
            if (!(filters & Files)) return false;
        } else {
            return false;
        }
        if (name_filters.isEmpty()) return true;
        const bool icase = !(filters & CaseSensitive);
        for (const auto& f : name_filters)
            if (QtCompat::detail::GlobMatch(f.toStdString(), name, icase)) return true;
        return false;
    }

private:
    struct Entry {
        std::string name;
        bool dir;
        std::uintmax_t size;
        std::filesystem::file_time_type time;
    };
    std::vector<Entry> Entries(const QStringList& name_filters, int filters, int sort) const {
        std::vector<Entry> out;
        std::error_code ec;
        std::filesystem::directory_iterator it(p.toStdString(), ec), end;
        for (; !ec && it != end; it.increment(ec)) {
            if (!Accept(*it, name_filters, filters)) continue;
            std::error_code e2;
            Entry e{it->path().filename().string(), it->is_directory(e2), 0, {}};
            if (!e.dir) e.size = it->file_size(e2);
            e.time = it->last_write_time(e2);
            out.push_back(std::move(e));
        }
        if (sort == NoSort) sort = Name | IgnoreCase;
        if ((sort & SortByMask) != Unsorted) {
            const bool icase = sort & IgnoreCase;
            const auto lower = [](std::string s) {
                for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                return s;
            };
            std::stable_sort(out.begin(), out.end(), [&](const Entry& a, const Entry& b) {
                if ((sort & DirsFirst) && a.dir != b.dir) return a.dir;
                if ((sort & DirsLast) && a.dir != b.dir) return b.dir;
                switch (sort & SortByMask) {
                case Time: if (a.time != b.time) return a.time > b.time; break;
                case Size: if (a.size != b.size) return a.size > b.size; break;
                default: break;
                }
                return icase ? lower(a.name) < lower(b.name) : a.name < b.name;
            });
            if (sort & Reversed) std::reverse(out.begin(), out.end());
        }
        return out;
    }
    static std::pair<std::string, std::vector<std::string>> Segments(const std::string& abs) {
        std::string clean = QtCompat::detail::CleanPath(abs);
        std::string prefix;
        if (const auto c = clean.find(":/"); c != std::string::npos && clean.find('/') == c + 1) {
            prefix = clean.substr(0, c + 2);
            clean = clean.substr(c + 2);
        } else if (!clean.empty() && clean[0] == '/') {
            prefix = "/";
            clean = clean.substr(1);
        }
        std::vector<std::string> parts;
        std::size_t start = 0;
        while (start < clean.size()) {
            const auto e = clean.find('/', start);
            parts.push_back(clean.substr(start, e == std::string::npos ? std::string::npos : e - start));
            if (e == std::string::npos) break;
            start = e + 1;
        }
        return {prefix, parts};
    }
    QString p;
};
QT_COMPAT_DECLARE_FLAG_OPS(QDir::Filter)
QT_COMPAT_DECLARE_FLAG_OPS(QDir::SortFlag)

inline QFileInfo::QFileInfo(const QDir& dir, const QString& name) : p{dir.filePath(name)} {}
inline QDir QFileInfo::dir() const { return QDir(path()); }
inline QDir QFileInfo::absoluteDir() const { return QDir(absolutePath()); }

class QDirIterator {
public:
    enum IteratorFlag { NoIteratorFlags = 0, FollowSymlinks = 1, Subdirectories = 2 };
    using IteratorFlags = QFlags<IteratorFlag>;

    QDirIterator(const QString& path, IteratorFlags flags = NoIteratorFlags)
        : QDirIterator(path, {}, QDir::Filters(QDir::NoFilter), flags) {}
    QDirIterator(const QString& path, QDir::Filters filters, IteratorFlags flags = NoIteratorFlags)
        : QDirIterator(path, {}, filters, flags) {}
    QDirIterator(const QString& path, const QStringList& name_filters,
                 QDir::Filters filters = QDir::Filters(QDir::NoFilter), IteratorFlags flags = NoIteratorFlags) {
        const std::string root = path.toStdString();
        const bool recursive = int(flags) & Subdirectories;
        int f = int(filters);
        if (f == QDir::NoFilter) f = QDir::AllEntries;
        std::error_code ec;
        const auto prefix = root.empty() || root.back() == '/' ? root : root + "/";
        if (recursive) {
            std::filesystem::recursive_directory_iterator it(root, ec), end;
            for (; !ec && it != end; it.increment(ec)) {
                const std::string name = it->path().filename().string();
                std::error_code e2;
                // Do not descend into hidden directories unless hidden entries were requested.
                if (it->is_directory(e2) && !(f & QDir::Hidden) && !name.empty() && name[0] == '.')
                    it.disable_recursion_pending();
                if (QDir::Accept(*it, name_filters, f)) {
                    // Plain prefix stripping: fs::relative canonicalizes, which device paths lack.
                    std::string full = it->path().generic_string();
                    std::string rel = full.rfind(root, 0) == 0 ? full.substr(root.size()) : full;
                    while (!rel.empty() && rel.front() == '/') rel.erase(0, 1);
                    entries_.push_back(prefix + rel);
                }
            }
        } else {
            std::filesystem::directory_iterator it(root, ec), end;
            for (; !ec && it != end; it.increment(ec))
                if (QDir::Accept(*it, name_filters, f))
                    entries_.push_back(prefix + it->path().filename().string());
        }
        path_ = path;
    }
    bool hasNext() const { return index_ < entries_.size(); }
    QString next() {
        current_ = QString::fromStdString(entries_.at(index_++));
        return current_;
    }
    QString filePath() const { return current_; }
    QString fileName() const { return QFileInfo(current_).fileName(); }
    QFileInfo fileInfo() const { return QFileInfo(current_); }
    QString path() const { return path_; }

private:
    std::vector<std::string> entries_;
    std::size_t index_{};
    QString current_, path_;
};
QT_COMPAT_DECLARE_FLAG_OPS(QDirIterator::IteratorFlag)

class QTemporaryDir {
public:
    QTemporaryDir() : QTemporaryDir(QDir::tempPath() + "/qt_temp-XXXXXX") {}
    explicit QTemporaryDir(const QString& template_path) {
        std::string t = template_path.toStdString();
        if (t.find("XXXXXX") == std::string::npos) t += "-XXXXXX";
        static constexpr char chars[] = "abcdefghijklmnopqrstuvwxyz0123456789";
        for (int attempt = 0; attempt < 64; ++attempt) {
            std::string candidate = t;
            const auto at = candidate.rfind("XXXXXX");
            for (int i = 0; i < 6; ++i) candidate[at + i] = chars[QtCompat::detail::Random()() % 36];
            std::error_code ec;
            if (std::filesystem::create_directory(candidate, ec) && !ec) {
                path_ = QString::fromStdString(candidate);
                break;
            }
        }
    }
    ~QTemporaryDir() { if (auto_remove_) remove(); }
    QTemporaryDir(const QTemporaryDir&) = delete;
    QTemporaryDir& operator=(const QTemporaryDir&) = delete;
    bool isValid() const { return !path_.isEmpty(); }
    QString path() const { return path_; }
    QString filePath(const QString& name) const { return QDir(path_).filePath(name); }
    bool autoRemove() const { return auto_remove_; }
    void setAutoRemove(bool b) { auto_remove_ = b; }
    bool remove() {
        if (path_.isEmpty()) return false;
        const bool ok = QDir(path_).removeRecursively();
        if (ok) path_.clear();
        return ok;
    }
    QString errorString() const { return isValid() ? QString{} : QString("Could not create temporary directory"); }

private:
    QString path_;
    bool auto_remove_{true};
};

// Single-process lock file: exclusive creation, with stale locks reclaimed by age.
class QLockFile {
public:
    explicit QLockFile(const QString& path) : path_{path} {}
    ~QLockFile() { unlock(); }
    QLockFile(const QLockFile&) = delete;
    QLockFile& operator=(const QLockFile&) = delete;
    bool lock() { return tryLock(-1); }
    bool tryLock(int timeout_ms = 0) {
        if (locked_) return true;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(std::max(0, timeout_ms));
        while (true) {
            if (std::FILE* f = std::fopen(path_.toStdString().c_str(), "wx")) {
                std::fputs("dekui\n", f);
                std::fclose(f);
                locked_ = true;
                return true;
            }
            if (Stale()) {
                QFile::remove(path_);
                continue;
            }
            if (timeout_ms >= 0 && std::chrono::steady_clock::now() >= deadline) return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }
    void unlock() {
        if (!locked_) return;
        QFile::remove(path_);
        locked_ = false;
    }
    bool isLocked() const { return locked_; }
    void setStaleLockTime(int ms) { stale_ms_ = ms; }
    int staleLockTime() const { return stale_ms_; }
    bool removeStaleLockFile() { return Stale() && QFile::remove(path_); }

private:
    bool Stale() const {
        if (stale_ms_ <= 0) return false;
        const auto modified = QFileInfo(path_).lastModified();
        return modified.isValid() &&
               QDateTime::currentMSecsSinceEpoch() - modified.toMSecsSinceEpoch() > stale_ms_;
    }
    QString path_;
    bool locked_{};
    int stale_ms_{30000};
};

// Big-endian QDataStream subset (integers and raw bytes), byte-compatible with Qt.
class QDataStream {
public:
    enum Version { Qt_5_15 = 20, Qt_6_0 = 20 };
    enum Status { Ok = 0, ReadPastEnd = 1, ReadCorruptData = 2, WriteFailed = 3 };
    enum ByteOrder { BigEndian = 0, LittleEndian = 1 };

    explicit QDataStream(const QByteArray& data) : in_{data} {}
    QDataStream(QByteArray* data, QIODevice::OpenMode mode) : out_{data} {
        if (out_ && !(int(mode) & QIODevice::Append)) out_->clear();
    }
    void setVersion(int v) { version_ = v; }
    int version() const { return version_; }
    void setByteOrder(ByteOrder o) { order_ = o; }
    Status status() const { return status_; }
    void setStatus(Status s) { if (status_ == Ok) status_ = s; }
    void resetStatus() { status_ = Ok; }
    bool atEnd() const { return out_ || pos_ >= in_.size(); }

    int readRawData(char* data, int len) {
        if (out_ || len < 0) return -1;
        const qsizetype n = std::min<qsizetype>(len, in_.size() - pos_);
        if (n > 0) std::memcpy(data, in_.constData() + pos_, static_cast<std::size_t>(n));
        pos_ += std::max<qsizetype>(0, n);
        return static_cast<int>(std::max<qsizetype>(0, n));
    }
    int writeRawData(const char* data, int len) {
        if (!out_ || len < 0) { setStatus(WriteFailed); return -1; }
        out_->append(data, len);
        return len;
    }

    template <typename T, std::enable_if_t<std::is_integral_v<T>, int> = 0>
    QDataStream& operator<<(T v) {
        unsigned char b[sizeof(T)];
        if (order_ == BigEndian) qToBigEndian(v, b);
        else qToLittleEndian(v, b);
        writeRawData(reinterpret_cast<const char*>(b), sizeof(T));
        return *this;
    }
    template <typename T, std::enable_if_t<std::is_integral_v<T>, int> = 0>
    QDataStream& operator>>(T& v) {
        unsigned char b[sizeof(T)];
        if (readRawData(reinterpret_cast<char*>(b), sizeof(T)) != static_cast<int>(sizeof(T))) {
            v = 0;
            setStatus(ReadPastEnd);
            return *this;
        }
        v = order_ == BigEndian ? qFromBigEndian<T>(b) : qFromLittleEndian<T>(b);
        return *this;
    }

private:
    QByteArray in_;
    QByteArray* out_{};
    qsizetype pos_{};
    int version_{Qt_6_0};
    Status status_{Ok};
    ByteOrder order_{BigEndian};
};

// ---------------------------------------------------------------------------
// JSON (backed by nlohmann::json; object keys stay sorted like Qt's QJsonObject)
// ---------------------------------------------------------------------------
class QJsonArray;
class QJsonObject;
class QJsonValueRef;

class QJsonValue {
public:
    enum Type { Null = 0x0, Bool = 0x1, Double = 0x2, String = 0x3, Array = 0x4, Object = 0x5, Undefined = 0x80 };
    using Json = nlohmann::json;

    QJsonValue(Type t = Null) : undefined{t == Undefined} {
        switch (t) {
        case Bool: j = false; break;
        case Double: j = 0.0; break;
        case String: j = ""; break;
        case Array: j = Json::array(); break;
        case Object: j = Json::object(); break;
        default: break;
        }
    }
    QJsonValue(std::nullptr_t) {}
    QJsonValue(bool b) : j(b) {}
    QJsonValue(double d) : j(d) {}
    QJsonValue(float d) : j(static_cast<double>(d)) {}
    template <typename T, std::enable_if_t<std::is_integral_v<T> && !std::is_same_v<T, bool> &&
                                               !std::is_same_v<T, char>, int> = 0>
    QJsonValue(T v) : j(static_cast<double>(v)) {}
    QJsonValue(const QString& s) : j(s.toStdString()) {}
    QJsonValue(const char* s) : j(std::string(s ? s : "")) {}
    QJsonValue(QLatin1String s) : j(QString(s).toStdString()) {}
    inline QJsonValue(const QJsonArray& a);
    inline QJsonValue(const QJsonObject& o);
    inline QJsonValue(const QJsonValueRef& r);
    static QJsonValue FromJson(const Json& v) { QJsonValue q; q.j = v; return q; }
    static QJsonValue UndefinedValue() { return QJsonValue(Undefined); }

    Type type() const {
        if (undefined) return Undefined;
        switch (j.type()) {
        case Json::value_t::boolean: return Bool;
        case Json::value_t::number_float:
        case Json::value_t::number_integer:
        case Json::value_t::number_unsigned: return Double;
        case Json::value_t::string: return String;
        case Json::value_t::array: return Array;
        case Json::value_t::object: return Object;
        default: return Null;
        }
    }
    bool isNull() const { return type() == Null; }
    bool isUndefined() const { return undefined; }
    bool isBool() const { return type() == Bool; }
    bool isDouble() const { return type() == Double; }
    bool isString() const { return type() == String; }
    bool isArray() const { return type() == Array; }
    bool isObject() const { return type() == Object; }

    bool toBool(bool def = false) const { return isBool() ? j.get<bool>() : def; }
    double toDouble(double def = 0) const { return isDouble() ? j.get<double>() : def; }
    int toInt(int def = 0) const {
        if (!isDouble()) return def;
        if (j.is_number_integer()) {
            const auto v = j.get<std::int64_t>();
            return v >= std::numeric_limits<int>::min() && v <= std::numeric_limits<int>::max() ? static_cast<int>(v) : def;
        }
        if (j.is_number_unsigned()) {
            const auto v = j.get<std::uint64_t>();
            return v <= static_cast<std::uint64_t>(std::numeric_limits<int>::max()) ? static_cast<int>(v) : def;
        }
        const double d = j.get<double>();
        return std::isfinite(d) && std::floor(d) == d && d >= std::numeric_limits<int>::min() &&
                       d <= std::numeric_limits<int>::max()
                   ? static_cast<int>(d)
                   : def;
    }
    qint64 toInteger(qint64 def = 0) const {
        if (!isDouble()) return def;
        if (j.is_number_integer()) return j.get<std::int64_t>();
        if (j.is_number_unsigned()) {
            const auto v = j.get<std::uint64_t>();
            return v <= static_cast<std::uint64_t>(std::numeric_limits<qint64>::max()) ? static_cast<qint64>(v) : def;
        }
        const double d = j.get<double>();
        return std::isfinite(d) && std::floor(d) == d && std::abs(d) < 9.2e18 ? static_cast<qint64>(d) : def;
    }
    QString toString(const QString& def = {}) const { return isString() ? QString::fromStdString(j.get<std::string>()) : def; }
    inline QJsonArray toArray() const;
    inline QJsonArray toArray(const QJsonArray& def) const;
    inline QJsonObject toObject() const;
    inline QJsonObject toObject(const QJsonObject& def) const;
    inline QJsonValue operator[](const QString& key) const;
    inline QJsonValue operator[](const char* key) const;
    inline QJsonValue operator[](qsizetype i) const;

    const Json& JsonData() const { return j; }
    friend bool operator==(const QJsonValue& a, const QJsonValue& b) {
        if (a.undefined || b.undefined) return a.undefined == b.undefined;
        if (a.isDouble() && b.isDouble()) return a.j.get<double>() == b.j.get<double>();
        return a.j == b.j;
    }
    friend bool operator!=(const QJsonValue& a, const QJsonValue& b) { return !(a == b); }

protected:
    Json j;
    bool undefined{};
};

// Writes through to an element of a parent object or array.
class QJsonValueRef {
public:
    explicit QJsonValueRef(nlohmann::json* target) : t{target} {}
    QJsonValueRef& operator=(const QJsonValue& v) {
        *t = v.JsonData();
        return *this;
    }
    QJsonValueRef& operator=(const QJsonValueRef& o) { return *this = QJsonValue(o); }
    operator QJsonValue() const { return QJsonValue::FromJson(*t); }
    QJsonValue::Type type() const { return QJsonValue(*this).type(); }
    bool isNull() const { return QJsonValue(*this).isNull(); }
    bool isUndefined() const { return false; }
    bool isBool() const { return QJsonValue(*this).isBool(); }
    bool isDouble() const { return QJsonValue(*this).isDouble(); }
    bool isString() const { return QJsonValue(*this).isString(); }
    bool isArray() const { return QJsonValue(*this).isArray(); }
    bool isObject() const { return QJsonValue(*this).isObject(); }
    bool toBool(bool def = false) const { return QJsonValue(*this).toBool(def); }
    double toDouble(double def = 0) const { return QJsonValue(*this).toDouble(def); }
    int toInt(int def = 0) const { return QJsonValue(*this).toInt(def); }
    qint64 toInteger(qint64 def = 0) const { return QJsonValue(*this).toInteger(def); }
    QString toString(const QString& def = {}) const { return QJsonValue(*this).toString(def); }
    inline QJsonArray toArray() const;
    inline QJsonObject toObject() const;
    nlohmann::json* Target() const { return t; }

private:
    nlohmann::json* t;
};
inline QJsonValue::QJsonValue(const QJsonValueRef& r) : j(*r.Target()) {}

class QJsonArray {
public:
    using Json = nlohmann::json;
    QJsonArray() : j(Json::array()) {}
    QJsonArray(std::initializer_list<QJsonValue> init) : j(Json::array()) {
        for (const auto& v : init) append(v);
    }
    static QJsonArray FromJson(const Json& v) { QJsonArray a; if (v.is_array()) a.j = v; return a; }
    static QJsonArray fromStringList(const QStringList& list) {
        QJsonArray a;
        for (const auto& s : list) a.append(s);
        return a;
    }

    template <bool Const>
    class Iterator {
    public:
        using JsonIt = std::conditional_t<Const, Json::const_iterator, Json::iterator>;
        using Ref = std::conditional_t<Const, QJsonValue, QJsonValueRef>;
        using iterator_category = std::forward_iterator_tag;
        using value_type = QJsonValue;
        using difference_type = std::ptrdiff_t;
        using pointer = void;
        using reference = Ref;
        Iterator() = default;
        explicit Iterator(JsonIt i) : it{i} {}
        Ref operator*() const {
            if constexpr (Const) return QJsonValue::FromJson(*it);
            else return QJsonValueRef(&*it);
        }
        Iterator& operator++() { ++it; return *this; }
        Iterator operator++(int) { auto c = *this; ++it; return c; }
        bool operator==(const Iterator& o) const { return it == o.it; }
        bool operator!=(const Iterator& o) const { return it != o.it; }
        JsonIt it{};
    };
    using iterator = Iterator<false>;
    using const_iterator = Iterator<true>;

    qsizetype size() const { return static_cast<qsizetype>(j.size()); }
    qsizetype count() const { return size(); }
    bool isEmpty() const { return j.empty(); }
    void append(const QJsonValue& v) { j.push_back(v.JsonData()); }
    void push_back(const QJsonValue& v) { append(v); }
    void prepend(const QJsonValue& v) { j.insert(j.begin(), v.JsonData()); }
    void insert(qsizetype i, const QJsonValue& v) { j.insert(j.begin() + i, v.JsonData()); }
    void removeAt(qsizetype i) { if (i >= 0 && i < size()) j.erase(static_cast<std::size_t>(i)); }
    void removeFirst() { removeAt(0); }
    void removeLast() { removeAt(size() - 1); }
    QJsonValue takeAt(qsizetype i) { auto v = at(i); removeAt(i); return v; }
    void replace(qsizetype i, const QJsonValue& v) { if (i >= 0 && i < size()) j[static_cast<std::size_t>(i)] = v.JsonData(); }
    QJsonValue at(qsizetype i) const {
        return i >= 0 && i < size() ? QJsonValue::FromJson(j[static_cast<std::size_t>(i)]) : QJsonValue::UndefinedValue();
    }
    QJsonValue operator[](qsizetype i) const { return at(i); }
    QJsonValueRef operator[](qsizetype i) { return QJsonValueRef(&j[static_cast<std::size_t>(i)]); }
    QJsonValue first() const { return at(0); }
    QJsonValue last() const { return at(size() - 1); }
    bool contains(const QJsonValue& v) const {
        for (qsizetype i = 0; i < size(); ++i) if (at(i) == v) return true;
        return false;
    }
    QJsonArray& operator+=(const QJsonValue& v) { append(v); return *this; }
    QJsonArray& operator<<(const QJsonValue& v) { append(v); return *this; }
    iterator begin() { return iterator(j.begin()); }
    iterator end() { return iterator(j.end()); }
    const_iterator begin() const { return const_iterator(j.cbegin()); }
    const_iterator end() const { return const_iterator(j.cend()); }
    const_iterator cbegin() const { return begin(); }
    const_iterator cend() const { return end(); }
    const_iterator constBegin() const { return begin(); }
    const_iterator constEnd() const { return end(); }
    QStringList ToStringList() const {
        QStringList out;
        for (qsizetype i = 0; i < size(); ++i) out.append(at(i).toString());
        return out;
    }
    const Json& JsonData() const { return j; }
    friend bool operator==(const QJsonArray& a, const QJsonArray& b) { return a.j == b.j; }
    friend bool operator!=(const QJsonArray& a, const QJsonArray& b) { return a.j != b.j; }

private:
    Json j;
};

class QJsonObject {
public:
    using Json = nlohmann::json;
    QJsonObject() : j(Json::object()) {}
    QJsonObject(std::initializer_list<std::pair<QString, QJsonValue>> init) : j(Json::object()) {
        for (const auto& [k, v] : init) insert(k, v);
    }
    static QJsonObject FromJson(const Json& v) { QJsonObject o; if (v.is_object()) o.j = v; return o; }

    template <bool Const>
    class Iterator {
    public:
        using JsonIt = std::conditional_t<Const, Json::const_iterator, Json::iterator>;
        using Ref = std::conditional_t<Const, QJsonValue, QJsonValueRef>;
        Iterator() = default;
        explicit Iterator(JsonIt i) : it{i} {}
        QString key() const { return QString::fromStdString(it.key()); }
        Ref value() const {
            if constexpr (Const) return QJsonValue::FromJson(it.value());
            else return QJsonValueRef(&it.value());
        }
        Ref operator*() const { return value(); }
        Iterator& operator++() { ++it; return *this; }
        Iterator operator++(int) { auto c = *this; ++it; return c; }
        bool operator==(const Iterator& o) const { return it == o.it; }
        bool operator!=(const Iterator& o) const { return it != o.it; }
        JsonIt it{};
    };
    using iterator = Iterator<false>;
    using const_iterator = Iterator<true>;

    qsizetype size() const { return static_cast<qsizetype>(j.size()); }
    qsizetype count() const { return size(); }
    qsizetype length() const { return size(); }
    bool isEmpty() const { return j.empty(); }
    QStringList keys() const {
        QStringList out;
        for (auto it = j.begin(); it != j.end(); ++it) out.append(QString::fromStdString(it.key()));
        return out;
    }
    bool contains(const QString& key) const { return j.contains(key.toStdString()); }
    QJsonValue value(const QString& key) const {
        const auto it = j.find(key.toStdString());
        return it == j.end() ? QJsonValue::UndefinedValue() : QJsonValue::FromJson(*it);
    }
    QJsonValue value(const char* key) const { return value(QString(key)); }
    QJsonValue operator[](const QString& key) const { return value(key); }
    QJsonValue operator[](const char* key) const { return value(QString(key)); }
    QJsonValueRef operator[](const QString& key) { return QJsonValueRef(&j[key.toStdString()]); }
    QJsonValueRef operator[](const char* key) { return (*this)[QString(key)]; }
    iterator insert(const QString& key, const QJsonValue& v) {
        if (v.isUndefined()) { remove(key); return end(); }
        j[key.toStdString()] = v.JsonData();
        return iterator(j.find(key.toStdString()));
    }
    void remove(const QString& key) { j.erase(key.toStdString()); }
    QJsonValue take(const QString& key) { auto v = value(key); remove(key); return v; }
    iterator find(const QString& key) { return iterator(j.find(key.toStdString())); }
    const_iterator find(const QString& key) const { return const_iterator(j.find(key.toStdString())); }
    const_iterator constFind(const QString& key) const { return find(key); }
    iterator erase(iterator it) { return iterator(j.erase(it.it)); }
    iterator begin() { return iterator(j.begin()); }
    iterator end() { return iterator(j.end()); }
    const_iterator begin() const { return const_iterator(j.cbegin()); }
    const_iterator end() const { return const_iterator(j.cend()); }
    const_iterator cbegin() const { return begin(); }
    const_iterator cend() const { return end(); }
    const_iterator constBegin() const { return begin(); }
    const_iterator constEnd() const { return end(); }
    const Json& JsonData() const { return j; }
    friend bool operator==(const QJsonObject& a, const QJsonObject& b) { return a.j == b.j; }
    friend bool operator!=(const QJsonObject& a, const QJsonObject& b) { return a.j != b.j; }

private:
    Json j;
};

inline QJsonValue::QJsonValue(const QJsonArray& a) : j(a.JsonData()) {}
inline QJsonValue::QJsonValue(const QJsonObject& o) : j(o.JsonData()) {}
inline QJsonArray QJsonValue::toArray() const { return isArray() ? QJsonArray::FromJson(j) : QJsonArray{}; }
inline QJsonArray QJsonValue::toArray(const QJsonArray& def) const { return isArray() ? QJsonArray::FromJson(j) : def; }
inline QJsonObject QJsonValue::toObject() const { return isObject() ? QJsonObject::FromJson(j) : QJsonObject{}; }
inline QJsonObject QJsonValue::toObject(const QJsonObject& def) const { return isObject() ? QJsonObject::FromJson(j) : def; }
inline QJsonValue QJsonValue::operator[](const QString& key) const { return toObject().value(key); }
inline QJsonValue QJsonValue::operator[](const char* key) const { return toObject().value(QString(key)); }
inline QJsonValue QJsonValue::operator[](qsizetype i) const { return toArray().at(i); }
inline QJsonArray QJsonValueRef::toArray() const { return QJsonValue(*this).toArray(); }
inline QJsonObject QJsonValueRef::toObject() const { return QJsonValue(*this).toObject(); }

struct QJsonParseError {
    enum ParseError {
        NoError = 0, UnterminatedObject, MissingNameSeparator, UnterminatedArray, MissingValueSeparator,
        IllegalValue, TerminationByNumber, IllegalNumber, IllegalEscapeSequence, IllegalUTF8String,
        UnterminatedString, MissingObject, DeepNesting, DocumentTooLarge, GarbageAtEnd
    };
    QString errorString() const { return error == NoError ? QString("no error occurred") : message; }
    ParseError error{NoError};
    int offset{};
    QString message;
};

class QJsonDocument {
public:
    enum JsonFormat { Indented = 0, Compact = 1 };
    using Json = nlohmann::json;
    QJsonDocument() = default;
    explicit QJsonDocument(const QJsonObject& o) : j(o.JsonData()) {}
    explicit QJsonDocument(const QJsonArray& a) : j(a.JsonData()) {}

    static QJsonDocument fromJson(const QByteArray& text, QJsonParseError* error = nullptr) {
        QJsonDocument doc;
        try {
            Json parsed = Json::parse(text.toStdString());
            if (!parsed.is_object() && !parsed.is_array()) {
                if (error) { error->error = QJsonParseError::IllegalValue; error->offset = 0; error->message = "illegal value"; }
                return doc;
            }
            doc.j = std::move(parsed);
            if (error) *error = {};
        } catch (const Json::parse_error& e) {
            if (error) {
                error->error = QJsonParseError::IllegalValue;
                error->offset = static_cast<int>(e.byte);
                error->message = QString::fromUtf8(e.what());
            }
        }
        return doc;
    }
    QByteArray toJson(JsonFormat format = Indented) const {
        if (j.is_null()) return format == Indented ? QByteArray("{\n}\n") : QByteArray("{}");
        const auto text = j.dump(format == Indented ? 4 : -1, ' ', false, Json::error_handler_t::replace);
        return QByteArray::fromStdString(format == Indented ? text + "\n" : text);
    }
    bool isNull() const { return j.is_null(); }
    bool isEmpty() const { return j.is_null() || j.empty(); }
    bool isObject() const { return j.is_object(); }
    bool isArray() const { return j.is_array(); }
    QJsonObject object() const { return QJsonObject::FromJson(j); }
    QJsonArray array() const { return QJsonArray::FromJson(j); }
    void setObject(const QJsonObject& o) { j = o.JsonData(); }
    void setArray(const QJsonArray& a) { j = a.JsonData(); }
    QJsonValue operator[](const QString& key) const { return object().value(key); }

private:
    Json j;
};
