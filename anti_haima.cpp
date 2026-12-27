// anti_haima.cpp - Auto kill gms.exe, gss.exe, at attached conhost.exe
// Target: Windows 10/11 x64, MSVC C++20
// Build: cl /nologo /std:c++20 /EHsc /O2 /MT anti_haima.cpp /link ntdll.lib

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <winternl.h>
#include <iostream>
#include <string>
#include <vector>
#include <unordered_set>
#include <thread>
#include <chrono>
#include <algorithm>

#pragma comment(lib, "ntdll.lib")

typedef NTSTATUS(NTAPI* NtQueryInformationProcessFn)(
    HANDLE, PROCESSINFOCLASS, PVOID, ULONG, PULONG);

struct PROCESS_BASIC_INFORMATION_EX {
    NTSTATUS ExitStatus;
    PPEB PebBaseAddress;
    ULONG_PTR AffinityMask;
    KPRIORITY BasePriority;
    ULONG_PTR UniqueProcessId;
    ULONG_PTR InheritedFromUniqueProcessId;
};

static DWORD get_parent_pid(DWORD pid) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return 0;
    PROCESS_BASIC_INFORMATION_EX pbi{};
    ULONG ret = 0;
    auto fn = (NtQueryInformationProcessFn)GetProcAddress(
        GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess");
    if (!fn) { CloseHandle(h); return 0; }
    NTSTATUS st = fn(h, ProcessBasicInformation, &pbi, sizeof(pbi), &ret);
    CloseHandle(h);
    if (st < 0) return 0;
    return (DWORD)pbi.InheritedFromUniqueProcessId;
}

static std::wstring get_process_name(DWORD pid) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return L"";
    wchar_t buf[MAX_PATH]{};
    DWORD size = MAX_PATH;
    std::wstring name;
    if (QueryFullProcessImageNameW(h, 0, buf, &size)) {
        std::wstring full(buf);
        auto pos = full.find_last_of(L"\\/");
        name = (pos == std::wstring::npos) ? full : full.substr(pos + 1);
    }
    CloseHandle(h);
    return name;
}

struct ProcInfo { DWORD pid; DWORD ppid; std::wstring name; };

static std::vector<ProcInfo> enumerate_processes() {
    std::vector<ProcInfo> out;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return out;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            out.push_back({pe.th32ProcessID, pe.th32ParentProcessID, pe.szExeFile});
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return out;
}

static bool kill_pid(DWORD pid) {
    HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
    if (!h) return false;
    BOOL ok = TerminateProcess(h, 1);
    CloseHandle(h);
    return ok != 0;
}

int main() {
    SetConsoleOutputCP(CP_UTF8);
    std::cout << "==== ANTI HAIMA AUTO KILL ====\n";

    std::unordered_set<DWORD> killed_targets;

    while (true) {
        auto procs = enumerate_processes();

        std::vector<DWORD> targets;
        for (const auto& p : procs) {
            if (_wcsicmp(p.name.c_str(), L"gms.exe") == 0 ||
                _wcsicmp(p.name.c_str(), L"gss.exe") == 0) {
                targets.push_back(p.pid);
            }
        }

        for (const auto& p : procs) {
            if (_wcsicmp(p.name.c_str(), L"conhost.exe") == 0) {
                if (killed_targets.count(p.ppid) ||
                    std::find(targets.begin(), targets.end(), p.ppid) != targets.end()) {
                    targets.push_back(p.pid);
                } else {
                    DWORD ppid = get_parent_pid(p.pid);
                    for (const auto& q : procs) {
                        if (q.pid == ppid &&
                            (_wcsicmp(q.name.c_str(), L"gms.exe") == 0 ||
                             _wcsicmp(q.name.c_str(), L"gss.exe") == 0)) {
                            targets.push_back(p.pid);
                            break;
                        }
                    }
                }
            }
        }

        for (DWORD pid : targets) {
            if (kill_pid(pid)) {
                killed_targets.insert(pid);
                std::wcout << L"[KILL] PID=" << pid << L" name="
                           << get_process_name(pid) << L"\n";
            }
        }

        if (targets.empty()) {
            if (!killed_targets.empty()) {
                std::cout << "[+] Targets cleared. Waiting 2s for respawn...\n";
                killed_targets.clear();
                std::this_thread::sleep_for(std::chrono::seconds(2));
            } else {
                std::this_thread::sleep_for(std::chrono::seconds(1));
            }
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
        }
    }
    return 0;
}