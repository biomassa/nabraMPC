// juce_core.h - a minimal stand-in for the few JUCE pieces that nabra's Engine.cpp and Specs.cpp use
// (jlimit, jmax, jmin, jassert, a small String). nabraMPC does not link JUCE.
//
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cassert>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <string>

#ifndef jassert
#define jassert(x) assert(x)
#endif

namespace juce {
template <typename T> T jlimit(T lo, T hi, T v) { return v < lo ? lo : (hi < v ? hi : v); }
template <typename T> T jmax(T a, T b) { return a < b ? b : a; }
template <typename T> T jmax(T a, T b, T c) { return jmax(jmax(a, b), c); }
template <typename T> T jmin(T a, T b) { return b < a ? b : a; }

struct String {
    std::string s;
    String() {}
    String(const char* c) : s(c ? c : "") {}
    String(const std::string& x) : s(x) {}
    explicit String(int i) : s(std::to_string(i)) {}
    String operator+(const String& o) const { return String(s + o.s); }
    friend String operator+(const char* a, const String& b) { return String(std::string(a) + b.s); }
    String toLowerCase() const { std::string r = s; for (auto& ch : r) ch = (char)std::tolower((unsigned char)ch); return r; }
    bool equalsIgnoreCase(const String& o) const { return toLowerCase().s == o.toLowerCase().s; }
    String upToFirstOccurrenceOf(const char* t, bool, bool) const { auto p = s.find(t); return p == std::string::npos ? *this : String(s.substr(0, p)); }
    String fromFirstOccurrenceOf(const char* t, bool, bool) const { auto p = s.find(t); return p == std::string::npos ? String() : String(s.substr(p + std::strlen(t))); }
    bool startsWith(const char* t) const { return s.rfind(t, 0) == 0; }
    String substring(int i) const { return i >= (int)s.size() ? String() : String(s.substr((size_t)i)); }
    int getIntValue() const { return std::atoi(s.c_str()); }
    bool operator==(const char* t) const { return s == t; }
};
} // namespace juce
