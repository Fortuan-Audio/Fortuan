// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Reads Turtle (.ttl), the text format in which an LV2 plug-in describes itself: subjects with predicates and objects.
// Everything a plug-in may write is understood: prefixes, bases, nested [ ... ], lists ( ... ), long strings, escapes, numbers.
// A mistake in a file ends the reading there and keeps what came before it.
#pragma once
#include <cstdint>
#include <cstdlib>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace al::ttl {

struct Node {
    enum Kind { None, Uri, Blank, Text } kind = None;
    std::string v, type, lang;   // type: the data type's address ("" = plain text)
    bool uri() const { return kind == Uri; }
    explicit operator bool() const { return kind != None; }
};
using Props = std::vector<std::pair<std::string, Node>>;

inline const char* const kRdf = "http://www.w3.org/1999/02/22-rdf-syntax-ns#";
inline const char* const kXsd = "http://www.w3.org/2001/XMLSchema#";

// a number whatever the computer's language is (strtod may want a comma)
inline bool number(const std::string& s, double& out) {
    size_t i = 0; bool neg = false, any = false;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) neg = s[i++] == '-';
    double v = 0; int down = 0;
    for (; i < s.size() && s[i] >= '0' && s[i] <= '9'; i++) { v = v * 10 + (s[i] - '0'); any = true; }
    if (i < s.size() && s[i] == '.') for (i++; i < s.size() && s[i] >= '0' && s[i] <= '9'; i++) { if (down < 18) { v = v * 10 + (s[i] - '0'); down++; } any = true; }
    if (!any) return false;
    int e = 0;
    if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
        bool en = false; i++;
        if (i < s.size() && (s[i] == '+' || s[i] == '-')) en = s[i++] == '-';
        for (; i < s.size() && s[i] >= '0' && s[i] <= '9'; i++) if (e < 400) e = e * 10 + (s[i] - '0');
        if (en) e = -e;
    }
    e -= down;
    double p = 1; for (int k = e < 0 ? -e : e; k > 0; k--) p *= 10;
    v = e < 0 ? v / p : v * p;
    out = neg ? -v : v;
    return i == s.size();
}

class Graph {
public:
    std::map<std::string, Props> all;
    std::string wrong;   // the first mistake: file and line

    const Props* of(const std::string& s) const { const auto i = all.find(s); return i == all.end() ? nullptr : &i->second; }
    std::vector<Node> get(const std::string& s, const std::string& p) const {
        std::vector<Node> v;
        if (const Props* o = of(s)) for (auto& e : *o) if (e.first == p) v.push_back(e.second);
        return v;
    }
    Node one(const std::string& s, const std::string& p) const {
        if (const Props* o = of(s)) for (auto& e : *o) if (e.first == p) return e.second;
        return {};
    }
    // a text: the one without a language or in English, before any other
    std::string text(const std::string& s, const std::string& p) const {
        const Node* best = nullptr; int rank = 9;
        const std::vector<Node> v = get(s, p);
        for (const Node& n : v) if (n.kind == Node::Text) { const int r = n.lang.empty() ? 0 : n.lang.compare(0, 2, "en") == 0 ? 1 : 2; if (r < rank) { rank = r; best = &n; } }
        return best ? best->v : std::string();
    }
    bool num(const std::string& s, const std::string& p, double& out) const {
        const Node n = one(s, p);
        if (n.kind != Node::Text) return false;
        if (n.v == "true" || n.v == "false") { out = n.v == "true"; return true; }
        return number(n.v, out);
    }
    bool has(const std::string& s, const std::string& p, const std::string& o) const {
        if (const Props* q = of(s)) for (auto& e : *q) if (e.first == p && e.second.v == o) return true;
        return false;
    }
    bool isA(const std::string& s, const std::string& cls) const { return has(s, std::string(kRdf) + "type", cls); }

    // base: the file's own address (file://...); relative addresses in it start there
    void read(const std::string& text, const std::string& base) {
        s_ = &text; at_ = 0; base_ = base; pre_.clear(); bad_ = false; depth_ = 0;
        if (text.compare(0, 3, "\xEF\xBB\xBF") == 0) at_ = 3;
        while (!bad_) { space(); if (end()) break; statement(); }
        if (bad_ && wrong.empty()) {
            size_t line = 1; for (size_t i = 0; i < at_ && i < text.size(); i++) line += text[i] == '\n';
            wrong = base + ", line " + std::to_string(line);
        }
        s_ = nullptr;
    }

private:
    const std::string* s_ = nullptr; size_t at_ = 0; std::string base_; std::map<std::string, std::string> pre_; bool bad_ = false; int depth_ = 0;
    int next_ = 0;

    bool end() const { return at_ >= s_->size(); }
    char c(size_t k = 0) const { return at_ + k < s_->size() ? (*s_)[at_ + k] : 0; }
    void fail() { bad_ = true; }
    void space() {
        while (!end()) {
            const char x = c();
            if (x == '#') { while (!end() && c() != '\n') at_++; }
            else if (x == ' ' || x == '\t' || x == '\r' || x == '\n') at_++;
            else break;
        }
    }
    bool take(char x) { space(); if (c() != x) return false; at_++; return true; }
    bool word(const char* w) {   // not case sensitive, and not the start of a longer one
        size_t n = 0;
        for (; w[n]; n++) if ((c(n) | 32) != (w[n] | 32)) return false;
        const char x = c(n);
        if (!(x == ' ' || x == '\t' || x == '\r' || x == '\n' || x == '<')) return false;
        at_ += n; return true;
    }
    void statement() {
        const bool dot = c() == '@';
        const size_t was = at_;
        if (dot) at_++;
        if (word("prefix")) {
            space(); std::string name; while (!end() && c() != ':' && c() != ' ') name += (*s_)[at_++];
            if (!take(':')) return fail();
            space(); if (c() != '<') return fail();
            pre_[name] = address();
            if (dot && !take('.')) fail();
            return;
        }
        if (word("base")) {
            space(); if (c() != '<') return fail();
            base_ = address();
            if (dot && !take('.')) fail();
            return;
        }
        at_ = was;
        if (dot) return fail();
        const bool own = c() == '[';
        const Node s = object();
        if (bad_ || (s.kind != Node::Uri && s.kind != Node::Blank)) return fail();
        space();
        if (!(own && c() == '.')) list(s.v);
        if (!bad_ && !take('.')) fail();
    }
    void list(const std::string& subject) {   // predicate object, object; predicate object ...
        for (;;) {
            space();
            if (c() == '.' || c() == ']' || end()) return;
            if (c() == ';') { at_++; continue; }
            std::string p;
            if (c() == 'a' && (c(1) == ' ' || c(1) == '\t' || c(1) == '\r' || c(1) == '\n' || c(1) == '<' || c(1) == '[')) { at_++; p = std::string(kRdf) + "type"; }
            else { const Node n = object(); if (!n.uri()) return fail(); p = n.v; }
            do {
                Node o = object();
                if (bad_) return;
                all[subject].emplace_back(p, std::move(o));
            } while (take(','));
            space();
            if (c() == ';') continue;
            return;
        }
    }
    Node blank() { Node n; n.kind = Node::Blank; n.v = "_:n" + std::to_string(next_++); return n; }
    Node object() {
        space();
        Node n;
        const char x = c();
        if (x == '<') { n.v = address(); n.kind = Node::Uri; return n; }
        if (x == '[') {
            if (++depth_ > 200) { fail(); return n; }
            at_++; n = blank(); all[n.v]; list(n.v); if (!take(']')) fail(); depth_--; return n;
        }
        if (x == '(') {   // a list: its members as rdf:_1, rdf:_2 and so on
            if (++depth_ > 200) { fail(); return n; }
            at_++; n = blank(); all[n.v];
            for (int i = 1; !bad_ && !take(')'); i++) { if (end()) { fail(); break; } Node o = object(); all[n.v].emplace_back(std::string(kRdf) + "_" + std::to_string(i), std::move(o)); }
            depth_--; return n;
        }
        if (x == '"' || x == '\'') return quoted();
        if ((x >= '0' && x <= '9') || x == '+' || x == '-' || (x == '.' && c(1) >= '0' && c(1) <= '9')) {
            bool dec = false, ex = false;
            for (;; at_++) {
                const char y = c();
                if ((y >= '0' && y <= '9') || y == '+' || y == '-') {}
                else if (y == '.' && c(1) >= '0' && c(1) <= '9') dec = true;
                else if (y == '.' && (c(1) == 'e' || c(1) == 'E')) dec = true;
                else if (y == 'e' || y == 'E') ex = true;
                else break;
                n.v += y;
            }
            n.kind = Node::Text; n.type = std::string(kXsd) + (ex ? "double" : dec ? "decimal" : "integer");
            return n;
        }
        if (x == '_' && c(1) == ':') { at_ += 2; n.kind = Node::Blank; n.v = "_:" + base_ + "#" + name(); return n; }
        return prefixed();
    }
    Node prefixed() {
        Node n;
        std::string p;   // prefix:name, true or false
        while (!end() && c() != ':' && letter(c())) p += (*s_)[at_++];
        if (c() != ':') {
            if (p == "true" || p == "false") { n.kind = Node::Text; n.v = p; n.type = std::string(kXsd) + "boolean"; return n; }
            fail(); return n;
        }
        at_++;
        const auto i = pre_.find(p);
        if (i == pre_.end()) { fail(); return n; }
        n.kind = Node::Uri; n.v = i->second + name();
        return n;
    }
    static bool letter(char y) { return (y >= 'a' && y <= 'z') || (y >= 'A' && y <= 'Z') || (y >= '0' && y <= '9') || y == '_' || y == '-' || y == '.' || (y & 0x80); }
    std::string name() {
        std::string o;
        for (; !end(); at_++) {
            const char y = c();
            if (y == '\\' && c(1)) { at_++; o += c(); }
            else if (y == '.' ? letter(c(1)) || c(1) == ':' || c(1) == '%' : letter(y) || y == ':' || y == '%') o += y;   // (a dot at the end is the statement's)
            else break;
        }
        return o;
    }
    static void put(std::string& o, uint32_t u) {
        if (u < 0x80) o += (char)u;
        else if (u < 0x800) { o += (char)(0xC0 | u >> 6); o += (char)(0x80 | (u & 63)); }
        else if (u < 0x10000) { o += (char)(0xE0 | u >> 12); o += (char)(0x80 | (u >> 6 & 63)); o += (char)(0x80 | (u & 63)); }
        else if (u < 0x110000) { o += (char)(0xF0 | u >> 18); o += (char)(0x80 | (u >> 12 & 63)); o += (char)(0x80 | (u >> 6 & 63)); o += (char)(0x80 | (u & 63)); }
    }
    void escape(std::string& o) {   // at the character after the backslash
        const char y = c(); at_++;
        switch (y) {
            case 't': o += '\t'; break; case 'n': o += '\n'; break; case 'r': o += '\r'; break; case 'b': o += '\b'; break; case 'f': o += '\f'; break;
            case 'u': case 'U': {
                uint32_t u = 0;
                for (int k = y == 'u' ? 4 : 8; k > 0; k--, at_++) { const char h = c(); const int d = h >= '0' && h <= '9' ? h - '0' : (h | 32) >= 'a' && (h | 32) <= 'f' ? (h | 32) - 'a' + 10 : -1; if (d < 0) return fail(); u = u << 4 | (uint32_t)d; }
                put(o, u); break;
            }
            default: o += y;
        }
    }
    Node quoted() {
        Node n; n.kind = Node::Text;
        const char q = c(); const bool big = c(1) == q && c(2) == q;
        at_ += big ? 3 : 1;
        for (;;) {
            if (end()) { fail(); return n; }
            const char y = c();
            if (y == '\\') { at_++; escape(n.v); if (bad_) return n; continue; }
            if (y == q && (!big || (c(1) == q && c(2) == q && c(3) != q))) { at_ += big ? 3 : 1; break; }
            n.v += y; at_++;
        }
        if (c() == '@') { at_++; while (!end() && (letter(c()) && c() != '.')) n.lang += (*s_)[at_++]; }
        else if (c() == '^' && c(1) == '^') {
            at_ += 2;
            space();
            if (c() == '<') n.type = address();
            else {
                const Node type = prefixed();
                if (!type.uri()) fail();
                else n.type = type.v;
            }
        }
        return n;
    }
    std::string address() {   // <...>, made whole
        std::string o; at_++;
        for (; !end() && c() != '>'; at_++) { if (c() == '\\') { at_++; escape(o); at_--; if (bad_) return o; } else o += c(); }
        if (end()) { fail(); return o; }
        at_++;
        const size_t colon = o.find(':'), cut = o.find_first_of("/?#");
        if (colon != std::string::npos && (cut == std::string::npos || colon < cut)) return o;
        const std::string b = base_.substr(0, base_.find('#'));
        if (o.empty()) return b;
        if (o[0] == '#') return b + o;
        const size_t host = b.find("://"), root = host == std::string::npos ? 0 : b.find('/', host + 3);
        if (o[0] == '/') return b.substr(0, root == std::string::npos ? b.size() : root) + o;
        std::string dir = b.substr(0, b.rfind('/') + 1);
        for (;;) {
            if (o.compare(0, 2, "./") == 0) o.erase(0, 2);
            else if (o.compare(0, 3, "../") == 0 && root != std::string::npos && dir.size() > root + 1) { o.erase(0, 3); dir.resize(dir.rfind('/', dir.size() - 2) + 1); }
            else break;
        }
        return dir + o;
    }
};

}  // namespace al::ttl
