// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// The helper computer's network (docs/native-ui/helper.md): TCP for the plug-ins, one UDP question to find helpers. IPv4, and only
// addresses of this computer or of a home or studio network. Blocking calls on threads of their own: nothing here polls.
#pragma once
#include <cstdint>
#include <cstring>
#include <random>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif
#include "../../model/sha256.h"

namespace al::net {
#ifdef _WIN32
using Sock = SOCKET;
constexpr Sock kNone = INVALID_SOCKET;
inline void start() { static const bool s = [] { WSADATA d; return WSAStartup(MAKEWORD(2, 2), &d) == 0; }(); (void)s; }
inline void shut(Sock s) { if (s != kNone) shutdown(s, SD_BOTH); }
inline void close(Sock s) { if (s != kNone) closesocket(s); }
inline void blocking(Sock s, bool on) { u_long no = on ? 0 : 1; ioctlsocket(s, FIONBIO, &no); }
#else
using Sock = int;
constexpr Sock kNone = -1;
inline void start() {}
inline void shut(Sock s) { if (s != kNone) shutdown(s, SHUT_RDWR); }
inline void close(Sock s) { if (s != kNone) ::close(s); }
inline void blocking(Sock s, bool on) { const int f = fcntl(s, F_GETFL); fcntl(s, F_SETFL, on ? f & ~O_NONBLOCK : f | O_NONBLOCK); }
#endif

inline bool homeAddress(uint32_t a) {   // host byte order
    return (a >> 24) == 127 || (a >> 24) == 10 || (a >> 20) == 0xAC1 || (a >> 16) == 0xC0A8 || (a >> 16) == 0xA9FE;
}
inline void ready(Sock s) {
    const int on = 1;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char*)&on, sizeof on);
    setsockopt(s, SOL_SOCKET, SO_KEEPALIVE, (const char*)&on, sizeof on);
#ifdef __APPLE__
    setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
#endif
#ifndef _WIN32
    fcntl(s, F_SETFD, FD_CLOEXEC);
#else
    SetHandleInformation((HANDLE)s, HANDLE_FLAG_INHERIT, 0);
#endif
}
// how long a read or a send may take, 0 = as long as it takes
inline void limit(Sock s, int ms) {
#ifdef _WIN32
    const DWORD t = (DWORD)ms;
#else
    const timeval t{ms / 1000, (ms % 1000) * 1000};
#endif
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&t, sizeof t);
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char*)&t, sizeof t);
}
inline bool sendAll(Sock s, const void* d, size_t n) {
    for (size_t at = 0; at < n;) {
#if defined(_WIN32) || defined(__APPLE__)
        const auto k = send(s, (const char*)d + at, (int)(n - at), 0);
#else
        const auto k = send(s, (const char*)d + at, n - at, MSG_NOSIGNAL);
#endif
        if (k <= 0) return false;
        at += (size_t)k;
    }
    return true;
}
inline bool readAll(Sock s, void* to, size_t n) {
    for (size_t at = 0; at < n;) {
        const auto k = recv(s, (char*)to + at, (int)(n - at), 0);
        if (k <= 0) return false;
        at += (size_t)k;
    }
    return true;
}
inline Sock connectTo(const std::string& host, int port, int ms) {
    start();
    addrinfo hint{}, *got = nullptr; hint.ai_family = AF_INET; hint.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hint, &got) || !got) return kNone;
    Sock s = kNone;
    if (homeAddress(ntohl(((sockaddr_in*)got->ai_addr)->sin_addr.s_addr))) s = socket(AF_INET, SOCK_STREAM, 0);
    if (s != kNone) {
        ready(s); blocking(s, false);
        connect(s, got->ai_addr, (int)got->ai_addrlen);
        fd_set w, e; FD_ZERO(&w); FD_ZERO(&e); FD_SET(s, &w); FD_SET(s, &e);
        timeval t{ms / 1000, (ms % 1000) * 1000};
        int err = 0; socklen_t len = sizeof err;
        if (select((int)s + 1, nullptr, &w, &e, &t) != 1 || !FD_ISSET(s, &w) || getsockopt(s, SOL_SOCKET, SO_ERROR, (char*)&err, &len) || err) { close(s); s = kNone; }
        else blocking(s, true);
    }
    freeaddrinfo(got);
    return s;
}
// a socket that listens (udp: that hears), or kNone when the port is taken
inline Sock openAt(int port, bool udp) {
    start();
    const Sock s = socket(AF_INET, udp ? SOCK_DGRAM : SOCK_STREAM, 0);
    if (s == kNone) return s;
    const int on = 1;
#ifndef _WIN32
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    fcntl(s, F_SETFD, FD_CLOEXEC);
#else
    (void)on; SetHandleInformation((HANDLE)s, HANDLE_FLAG_INHERIT, 0);
#endif
    sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = htons((uint16_t)port); a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(s, (sockaddr*)&a, sizeof a) || (!udp && listen(s, 16))) { close(s); return kNone; }
    return s;
}
inline std::string thisName() { start(); char n[256] = {}; gethostname(n, sizeof n - 1); std::string s = n; const size_t d = s.find('.'); return d == std::string::npos ? s : s.substr(0, d); }
// asks the whole network who helps; each answer as "name\taddress"
inline std::vector<std::string> findHelpers(int port, int ms) {
    start();
    std::vector<std::string> found;
    const Sock s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s == kNone) return found;
    const int on = 1; setsockopt(s, SOL_SOCKET, SO_BROADCAST, (const char*)&on, sizeof on);
    std::vector<uint32_t> to{htonl(INADDR_BROADCAST)};
#ifndef _WIN32
    ifaddrs* all = nullptr;   // every network's own broadcast address: a cable beside the Wi-Fi is found too
    if (getifaddrs(&all) == 0) {
        for (ifaddrs* i = all; i; i = i->ifa_next)
            if (i->ifa_addr && i->ifa_addr->sa_family == AF_INET && (i->ifa_flags & IFF_BROADCAST) && i->ifa_broadaddr) to.push_back(((sockaddr_in*)i->ifa_broadaddr)->sin_addr.s_addr);
        freeifaddrs(all);
    }
#endif
    for (uint32_t ip : to) {
        sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = htons((uint16_t)port); a.sin_addr.s_addr = ip;
        sendto(s, "fortuan-helper?", 15, 0, (sockaddr*)&a, sizeof a);
    }
    limit(s, ms);
    for (int i = 0; i < 64; i++) {
        char b[300] = {}; sockaddr_in from{}; socklen_t len = sizeof from;
        const auto k = recvfrom(s, b, sizeof b - 1, 0, (sockaddr*)&from, &len);
        if (k <= 0) break;
        if (std::strncmp(b, "fortuan-helper!", 15) || !homeAddress(ntohl(from.sin_addr.s_addr))) continue;
        char ip[64] = {}; inet_ntop(AF_INET, &from.sin_addr, ip, sizeof ip);
        const std::string one = std::string(b + 15, (size_t)k - 15) + "\t" + ip;
        bool have = false; for (auto& f : found) have |= f == one;
        if (!have) found.push_back(one);
    }
    close(s);
    return found;
}
// a code to type: 12 letters and digits that can't be taken for one another (60 bits)
inline std::string newKey() {
    static const char* abc = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
    std::random_device r; std::string k;
    for (int i = 0; i < 12; i++) k += abc[r() % 32];
    return k;
}
inline std::string tidyKey(const std::string& k) {   // as typed: spaces, dashes and small letters are fine
    std::string o;
    for (char c : k) if (c != ' ' && c != '-') o += c >= 'a' && c <= 'z' ? char(c - 32) : c;
    return o;
}
// what each side proves it knows the code with, without sending it (HMAC-SHA-256)
inline std::string proof(const std::string& key, const std::string& said) {
    uint8_t in[64] = {}, out[64], d[32];
    std::memcpy(in, key.data(), key.size() < 64 ? key.size() : 64);
    for (int i = 0; i < 64; i++) { out[i] = in[i] ^ 0x5c; in[i] ^= 0x36; }
    fm::Sha256 a; a.update(in, 64); a.update(said.data(), said.size()); a.digest(d);
    fm::Sha256 b; b.update(out, 64); b.update(d, 32); b.digest(d);
    return std::string((const char*)d, 32);
}
inline std::string nonce() { std::random_device r; std::string n(16, 0); for (char& c : n) c = (char)r(); return n; }
}  // namespace al::net
