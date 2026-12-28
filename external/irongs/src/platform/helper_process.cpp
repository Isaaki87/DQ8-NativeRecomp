// SPDX-License-Identifier: Apache-2.0
#include "helper_process.hpp"

#include <chrono>
#include <map>
#include <thread>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
#endif

namespace irongs::platform {
#ifdef _WIN32
namespace {
std::wstring Wide(const std::string &text) {
    if (text.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), n);
    return out;
}
// One argument as CommandLineToArgvW and the C runtime read it back.
std::wstring Quoted(const std::wstring &text) {
    std::wstring out = L"\"";
    std::size_t slashes = 0;
    for (const wchar_t c : text) {
        if (c == L'\\') {
            ++slashes;
            continue;
        }
        out.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        slashes = 0;
        out += c;
    }
    out.append(slashes * 2, L'\\');
    return out + L"\"";
}
struct NoCase {
    bool operator()(const std::wstring &a, const std::wstring &b) const { return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN; }
};
}  // namespace
HelperRun RunHelper(const std::filesystem::path &program, const std::vector<std::string> &arguments,
                    const std::vector<std::pair<std::string, std::string>> &extra, const std::atomic<bool> &cancel, unsigned timeoutMs) {
    HelperRun run;
    std::wstring command = Quoted(program.wstring());
    for (const std::string &a : arguments) command += L" " + Quoted(Wide(a));
    std::map<std::wstring, std::wstring, NoCase> variables;
    if (wchar_t *block = GetEnvironmentStringsW()) {
        for (const wchar_t *at = block; *at; at += wcslen(at) + 1) {
            const std::wstring line = at;
            const std::size_t equals = line.find(L'=', 1);
            if (equals != std::wstring::npos) variables[line.substr(0, equals)] = line.substr(equals + 1);
        }
        FreeEnvironmentStringsW(block);
    }
    for (const auto &[name, value] : extra) variables[Wide(name)] = Wide(value);
    std::wstring environment;
    for (const auto &[name, value] : variables) environment += name + L"=" + value + L'\0';
    environment += L'\0';
    const HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof limits);
    }
    STARTUPINFOW startup{};
    startup.cb = sizeof startup;
    PROCESS_INFORMATION process{};
    if (CreateProcessW(program.wstring().c_str(), command.data(), nullptr, nullptr, FALSE,
                       CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | CREATE_SUSPENDED | BELOW_NORMAL_PRIORITY_CLASS, environment.data(), nullptr, &startup, &process)) {
        run.started = true;
        if (job) AssignProcessToJobObject(job, process.hProcess);
        ResumeThread(process.hThread);
        const auto began = std::chrono::steady_clock::now();
        for (;;) {
            if (WaitForSingleObject(process.hProcess, 50) == WAIT_OBJECT_0) {
                DWORD code = 0;
                GetExitCodeProcess(process.hProcess, &code);
                run.finished = true;
                run.code = code;
                break;
            }
            if (cancel.load() || std::chrono::steady_clock::now() - began > std::chrono::milliseconds(timeoutMs)) {
                TerminateProcess(process.hProcess, 1);
                WaitForSingleObject(process.hProcess, 5000);
                break;
            }
        }
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
    if (job) CloseHandle(job);
    return run;
}
#else
HelperRun RunHelper(const std::filesystem::path &program, const std::vector<std::string> &arguments,
                    const std::vector<std::pair<std::string, std::string>> &extra, const std::atomic<bool> &cancel, unsigned timeoutMs) {
    HelperRun run;
    std::map<std::string, std::string> variables;
    for (char **at = environ; at && *at; ++at) {
        const std::string line = *at;
        const std::size_t equals = line.find('=');
        if (equals != std::string::npos) variables[line.substr(0, equals)] = line.substr(equals + 1);
    }
    for (const auto &[name, value] : extra) variables[name] = value;
    std::vector<std::string> lines, words{program.string()};
    for (const auto &[name, value] : variables) lines.push_back(name + "=" + value);
    words.insert(words.end(), arguments.begin(), arguments.end());
    std::vector<char *> env, argv;
    for (std::string &line : lines) env.push_back(line.data());
    for (std::string &word : words) argv.push_back(word.data());
    env.push_back(nullptr);
    argv.push_back(nullptr);
    pid_t child = 0;
    if (posix_spawn(&child, words[0].c_str(), nullptr, nullptr, argv.data(), env.data()) != 0) return run;
    run.started = true;
    const auto began = std::chrono::steady_clock::now();
    for (;;) {
        int status = 0;
        const pid_t done = waitpid(child, &status, WNOHANG);
        if (done == child) {
            run.finished = true;
            run.code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
            return run;
        }
        if (done < 0) return run;
        if (cancel.load() || std::chrono::steady_clock::now() - began > std::chrono::milliseconds(timeoutMs)) {
            kill(child, SIGKILL);
            waitpid(child, &status, 0);
            return run;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}
#endif
}  // namespace irongs::platform
