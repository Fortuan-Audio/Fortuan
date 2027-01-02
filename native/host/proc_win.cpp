// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// task NB N3 W4: child processes on Windows for the VST3 scanner and the probe (see proc_win.h).
#include "proc_win.h"
#include "scan_limits.h"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <stdio.h>
#include <stdlib.h>
#include <algorithm>
#include <chrono>
#include <mutex>

namespace alwinproc {

static std::wstring wide(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

// one argument quoted as CommandLineToArgvW and the C runtime read it back
static std::wstring quote(const std::wstring& a) {
    if (!a.empty() && a.find_first_of(L" \t\n\v\"") == std::wstring::npos) return a;
    std::wstring q = L"\"";
    for (size_t i = 0;; i++) {
        size_t bs = 0;
        while (i < a.size() && a[i] == L'\\') { bs++; i++; }
        if (i == a.size()) { q.append(bs * 2, L'\\'); break; }
        if (a[i] == L'"') { q.append(bs * 2 + 1, L'\\'); q += L'"'; }
        else { q.append(bs, L'\\'); q += a[i]; }
    }
    return q + L"\"";
}

ChildResult run(const std::string& exe, const std::vector<std::string>& args, int timeoutSeconds, bool captureOut, const std::function<bool()>& stopped) {
    ChildResult r;
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    HANDLE rd = nullptr, wr = nullptr;
    static std::mutex start;   // children started side by side: none may inherit another one's pipe
    std::unique_lock<std::mutex> one(start);
    if (captureOut) {
        if (!CreatePipe(&rd, &wr, &sa, 0)) { if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul); return r; }
        SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);   // only the write end goes to the child
    }
    std::wstring cmd = quote(wide(exe));
    for (auto& a : args) cmd += L" " + quote(wide(a));
    STARTUPINFOW si{}; si.cb = sizeof si; si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = nul; si.hStdOutput = captureOut ? wr : nul; si.hStdError = nul;
    PROCESS_INFORMATION pi{};
    std::wstring exeW = wide(exe);
    BOOL ok = CreateProcessW(exeW.c_str(), &cmd[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS, nullptr, nullptr, &si, &pi);
    if (wr) CloseHandle(wr);
    one.unlock();   // the child holds its own copy: the pipe ends when the child (and anything it handed it to) ends
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    if (!ok) { if (rd) CloseHandle(rd); return r; }
    r.started = true;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(timeoutSeconds);
    DWORD w = WAIT_TIMEOUT;
    if (!rd && !stopped) {
        w = WaitForSingleObject(pi.hProcess, timeoutSeconds > 0 ? (DWORD)timeoutSeconds * 1000u : INFINITE);
    } else {
        while (true) {
            w = WaitForSingleObject(pi.hProcess, 0);
            if (w == WAIT_FAILED) break;
            // Read only available bytes. A helper can still hold stdout when the scanner exits.
            DWORD ready = 0, n = 0;
            char buf[4096];
            if (rd && PeekNamedPipe(rd, nullptr, 0, nullptr, &ready, nullptr) && ready)
                ReadFile(rd, buf, (std::min)(ready, (DWORD)sizeof buf), &n, nullptr);
            if (n) {
                if (r.out.size() + n > al::kScannerOutputBytes) { r.outputTooLarge = true; r.out.clear(); break; }
                r.out.append(buf, n);
            } else if (w == WAIT_OBJECT_0) {
                break;
            }
            if ((timeoutSeconds > 0 && std::chrono::steady_clock::now() >= deadline) || (stopped && stopped())) {
                w = WAIT_TIMEOUT;
                break;
            }
            if (!n && w != WAIT_OBJECT_0 && WaitForSingleObject(pi.hProcess, rd ? 10 : 50) == WAIT_FAILED) {
                w = WAIT_FAILED;
                break;
            }
        }
    }
    r.timedOut = w == WAIT_TIMEOUT && !r.outputTooLarge;
    if (w != WAIT_OBJECT_0) { TerminateProcess(pi.hProcess, 0xA1A1); WaitForSingleObject(pi.hProcess, 5000); }
    DWORD code = 0; GetExitCodeProcess(pi.hProcess, &code); r.exitCode = code;
    r.crashed = !r.timedOut && code >= 0xC0000000u;   // an exception; abort() ends with 3, which the caller tells apart
    if (rd) CloseHandle(rd);
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    std::string clean; clean.reserve(r.out.size());
    for (char c : r.out) if (c != '\r') clean += c;
    r.out.swap(clean);
    return r;
}

void quietChild() {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
#ifdef _MSC_VER
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
    _setmode(_fileno(stdout), _O_BINARY);
}

}  // namespace alwinproc
