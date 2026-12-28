// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 DQ8 Native Recomp contributors
#include "launcher/process.hpp"
#include "util/files.hpp"

#include <thread>

#define NOMINMAX
#include <windows.h>

namespace alchemy::launcher {
namespace {
struct Handle {
    HANDLE h = nullptr;
    ~Handle() { close(); }
    void close() { if (h) CloseHandle(h), h = nullptr; }
};
std::wstring quoted(const std::wstring &s) {
    if (!s.empty() && s.find_first_of(L" \t\"") == std::wstring::npos) return s;
    std::wstring o = L"\"";
    std::size_t slashes = 0;
    for (const wchar_t c : s) {
        if (c == L'\\') { ++slashes; continue; }
        o.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\'), slashes = 0, o += c;
    }
    return o.append(slashes * 2, L'\\') + L"\"";
}
std::wstring line_of(const std::filesystem::path &program, const std::vector<std::string> &args) {
    std::wstring s = quoted(program.wstring());
    for (const auto &a : args) s += L' ' + quoted(util::from_utf8(a).wstring());
    return s;
}
// Variables ajenas que cambian lo que hacen Python, Clang o el enlazador.
bool foreign(const wchar_t *e) {
    if (!_wcsnicmp(e, L"PYTHON", 6)) return true;
    for (const wchar_t *name : {L"CPATH=", L"C_INCLUDE_PATH=", L"CPLUS_INCLUDE_PATH=", L"INCLUDE=", L"EXTERNAL_INCLUDE=", L"LIB=", L"LIBPATH=", L"CL=", L"_CL_=", L"LINK=", L"_LINK_=", L"LLD_VERSION=", L"CCC_OVERRIDE_OPTIONS=", L"COMPILER_PATH=", L"SOURCE_DATE_EPOCH=", L"CLANG_CONFIG_FILE_SYSTEM_DIR=", L"CLANG_CONFIG_FILE_USER_DIR="})
        if (!_wcsnicmp(e, name, wcslen(name))) return true;
    return false;
}
// El entorno de este proceso con otro PATH, y Python escribiendo en UTF-8 y sin guardar la salida.
std::wstring environment(const std::vector<std::filesystem::path> &first) {
    std::wstring block, path;
    for (const auto &p : first) path += p.wstring() + L';';
    wchar_t *all = GetEnvironmentStringsW();
    for (const wchar_t *e = all; *e; e += wcslen(e) + 1) {
        if (!_wcsnicmp(e, L"PATH=", 5)) path += e + 5;
        else if (!foreign(e)) block += e, block += L'\0';
    }
    FreeEnvironmentStringsW(all);
    for (const std::wstring &e : {L"PATH=" + path, std::wstring(L"PYTHONUTF8=1"), std::wstring(L"PYTHONUNBUFFERED=1")}) block += e, block += L'\0';
    return block + L'\0';
}
}

int run_process(const Command &c, const std::function<void(const std::string &)> &line, const std::atomic<bool> &cancel) {
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    Handle read, write, null, job, process, thread;
    if (!CreatePipe(&read.h, &write.h, &sa, 1 << 16)) return -1;
    SetHandleInformation(read.h, HANDLE_FLAG_INHERIT, 0);
    null.h = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    job.h = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit{};
    limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job.h, JobObjectExtendedLimitInformation, &limit, sizeof limit);
    STARTUPINFOW si{};
    si.cb = sizeof si, si.dwFlags = STARTF_USESTDHANDLES, si.hStdInput = null.h, si.hStdOutput = si.hStdError = write.h;
    PROCESS_INFORMATION pi{};
    std::wstring command = line_of(c.program, c.args), env = environment(c.path);
    const DWORD flags = CREATE_NO_WINDOW | CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT | (c.low_priority ? BELOW_NORMAL_PRIORITY_CLASS : 0u);
    if (!CreateProcessW(c.program.c_str(), command.data(), nullptr, nullptr, TRUE, flags, env.data(), c.folder.empty() ? nullptr : c.folder.c_str(), &si, &pi)) return -1;
    process.h = pi.hProcess, thread.h = pi.hThread;
    AssignProcessToJobObject(job.h, pi.hProcess);
    ResumeThread(pi.hThread);
    write.close();
    std::atomic<bool> over{false};
    std::thread watch([&] {  // leer de la tubería bloquea: quien corta es este hilo
        while (!over) {
            if (cancel) return void(TerminateJobObject(job.h, 1));
            Sleep(50);
        }
    });
    std::string text;
    char buffer[4096];
    for (DWORD n = 0; ReadFile(read.h, buffer, sizeof buffer, &n, nullptr) && n;)
        for (DWORD i = 0; i < n; ++i) {
            if (buffer[i] != '\n' && buffer[i] != '\r') text += buffer[i];
            else if (!text.empty()) line(text), text.clear();
        }
    if (!text.empty()) line(text);
    WaitForSingleObject(process.h, INFINITE);
    over = true, watch.join();
    DWORD code = 1;
    GetExitCodeProcess(process.h, &code);
    return cancel ? -1 : static_cast<int>(code);
}

bool launch_process(const std::filesystem::path &program, const std::vector<std::string> &args, const std::filesystem::path &folder) {
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    std::wstring command = line_of(program, args);
    if (!CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, folder.c_str(), &si, &pi)) return false;
    CloseHandle(pi.hThread), CloseHandle(pi.hProcess);
    return true;
}

bool managed() {
    wchar_t v[8];
    return GetEnvironmentVariableW(L"RECOMPLAUNCHER", v, 8) == 1 && v[0] == L'1';
}

std::filesystem::path data_folder(const std::filesystem::path &otherwise) {
    std::wstring v(32768, L'\0');
    v.resize(managed() ? GetEnvironmentVariableW(L"RECOMPLAUNCHER_DATA", v.data(), static_cast<DWORD>(v.size())) : 0);
    return v.empty() ? otherwise : std::filesystem::absolute(v);
}

}
