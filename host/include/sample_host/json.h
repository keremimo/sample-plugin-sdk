// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Just enough JSON for the SDK's files (page files, screen.json): walks an object's members and reads their strings and
// integers; anything else is skipped. No allocation beyond the strings read, nesting limited to 32.
#pragma once
#include <string>
#include <string_view>

namespace sample_host::json {

// Just enough JSON to walk an object's members and read their strings and integers; anything else is skipped.
struct Reader {
    std::string_view s;
    size_t at = 0;
    unsigned depth = 0;

    void space() { while (at < s.size() && (s[at] == ' ' || s[at] == '\n' || s[at] == '\r' || s[at] == '\t')) ++at; }
    bool peek(char c) { space(); return at < s.size() && s[at] == c; }
    bool eat(char c) { if (!peek(c)) return false; ++at; return true; }
    bool string(std::string* out) {
        if (!eat('"')) return false;
        while (at < s.size() && s[at] != '"') {
            char c = s[at++];
            if (c == '\\') {
                if (at >= s.size()) return false;
                char e = s[at++];
                if (e == 'u') { at += 4; c = '?'; } // names here are ASCII
                else c = e == 'n' ? '\n' : e == 't' ? '\t' : e;
            } else if (static_cast<unsigned char>(c) < 0x20) {
                return false; // the end of the library's string, or not JSON
            }
            if (out) out->push_back(c);
        }
        return eat('"');
    }
    bool number(long* out) {
        space();
        size_t from = at;
        bool minus = at < s.size() && s[at] == '-';
        if (minus) ++at;
        long value = 0;
        bool digits = false;
        while (at < s.size() && s[at] >= '0' && s[at] <= '9') { value = value * 10 + (s[at++] - '0'); digits = true; if (value > 1000000) value = 1000000; }
        while (at < s.size() && (s[at] == '.' || s[at] == 'e' || s[at] == 'E' || s[at] == '+' || s[at] == '-' || (s[at] >= '0' && s[at] <= '9'))) ++at;
        if (!digits) { at = from; return false; }
        if (out) *out = minus ? -value : value;
        return true;
    }
    bool word(const char* w) {
        space();
        std::string_view v(w);
        if (s.substr(at, v.size()) != v) return false;
        at += v.size();
        return true;
    }
    bool skip() { // any value
        if (peek('"')) return string(nullptr);
        if (peek('{')) return object([&](const std::string&) { return skip(); });
        if (peek('[')) {
            if (++depth > 32) return false;
            ++at;
            if (!eat(']')) {
                do { if (!skip()) return false; } while (eat(','));
                if (!eat(']')) return false;
            }
            --depth;
            return true;
        }
        if (word("true") || word("false") || word("null")) return true;
        return number(nullptr);
    }
    // Calls member(key) at each member's value; member reads (or skips) it.
    template <class Member>
    bool object(Member&& member) {
        if (++depth > 32 || !eat('{')) return false;
        if (!eat('}')) {
            do {
                std::string key;
                if (!string(&key) || !eat(':') || !member(key)) return false;
            } while (eat(','));
            if (!eat('}')) return false;
        }
        --depth;
        return true;
    }
};

// Calls each() at each element of an array; anything else is skipped.
template <class Each> bool array(Reader& r, Each each) {
    if (!r.peek('[')) return r.skip();
    if (++r.depth > 32) return false;
    r.eat('[');
    if (!r.eat(']')) {
        do { if (!each()) return false; } while (r.eat(','));
        if (!r.eat(']')) return false;
    }
    --r.depth;
    return true;
}

} // namespace sample_host::json
