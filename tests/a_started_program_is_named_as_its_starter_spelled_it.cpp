// A started program is named as its starter spelled its directories (0.23.2,
// mcpp#1032; openkal clause 7.1).
//
// Under a substituted drive (`subst Q: <dir>', made here as subst makes it, with
// DefineDosDeviceW) a program started directly reads its module's name and its
// working directory under the alias. One started through kal_process_spawn read
// both physically, because the start named its directories by their final
// paths, and an environment that authorises by spelling refused it. A start now
// names a preopen by its own name, and a directory within the working directory
// by the working directory's name and the rest.
//
// This program starts a copy of itself (the relay) with CreateProcessW under the
// alias, so the relay's preopens are made from the alias. The relay starts a
// third copy (the reporter) through kal_process_spawn twice: from its working
// directory and running there, where the module's name and the working
// directory both begin with the alias; and from its working directory running in
// a volume it was given outside it, where the module's name begins with the
// alias and the working directory is that volume's own name.
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include "../src/win32.h"
#include <openkal/fs.h>
#include <openkal/process.h>
#include <openkal/stream.h>
#include <openkal/timeout.h>
#include <openkal/types.h>
import mcpplibs.mtest;

using namespace mcpplibs::mtest;

extern "C" OKW_IMPORT BOOL OKW_API DefineDosDeviceW(DWORD, LPCWSTR, LPCWSTR);

namespace {

constexpr DWORD   kRemoveDefinition = 0x2;                    // DDD_REMOVE_DEFINITION
constexpr kal_u64 kBound = 20000ull * 1000ull * 1000ull;      // twenty seconds

std::string narrow(const wchar_t* w, DWORD n) {
    std::string s;
    for (DWORD i = 0; i < n; ++i) s.push_back(w[i] < 0x80 ? static_cast<char>(w[i]) : '?');
    return s;
}

std::string module_name() {
    wchar_t w[1024];
    const DWORD n = GetModuleFileNameW(nullptr, w, 1024);
    return n && n < 1024 ? narrow(w, n) : std::string{};
}

std::string current_directory() {
    wchar_t w[1024];
    const DWORD n = GetCurrentDirectoryW(1024, w);
    return n && n < 1024 ? narrow(w, n) : std::string{};
}

bool begins_with(const std::string& s, const std::string& prefix) {
    if (s.size() < prefix.size()) return false;
    for (std::size_t i = 0; i < prefix.size(); ++i)
        if ((s[i] | 0x20) != (prefix[i] | 0x20)) return false;
    return true;
}

std::map<std::string, std::string> lines_of(const std::string& text) {
    std::map<std::string, std::string> out;
    std::size_t at = 0;
    while (at < text.size()) {
        std::size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(at, end - at);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::size_t eq = line.find('=');
        if (eq != std::string::npos) out[line.substr(0, eq)] = line.substr(eq + 1);
        at = end + 1;
    }
    return out;
}

// What the reporter writes, started from `base`'s `self' and running in `work'.
std::string report(kal_dir base, const std::string& self, kal_dir work) {
    const std::vector<std::string> command = child_command("report");
    std::vector<const char*> argv;
    std::vector<kal_uintptr> lens;
    for (const auto& a : command) { argv.push_back(a.c_str()); lens.push_back(a.size()); }
    kal_stream mine{}, theirs{};
    if (kal_process_pipe(&mine, &theirs) != kal_ok) return {};
    const kal_spawn_streams streams{ kal_stream{0}, theirs, kal_stream{0} };
    const kal_spawn how{ base, work, nullptr, nullptr, 0, 0 };
    kal_process child{};
    const int spawned = kal_process_spawn(&how, self.data(), self.size(), argv.data(), lens.data(), argv.size(),
                                          nullptr, nullptr, 0, &streams, &child);
    kal_close(kal_handle{KAL_KIND_STREAM_OWNED, (theirs).h});
    std::string out;
    if (spawned == kal_ok) {
        char buf[512];
        for (;;) {
            const kal_intptr got = kal_timeout_read(mine, buf, sizeof buf, kBound);
            if (got <= 0) break;
            out.append(buf, static_cast<std::size_t>(got));
        }
        int status = -1, terminated = -1;
        if (kal_timeout_wait_process(child, kBound, &status, &terminated) != kal_ok) kal_process_terminate(child);
        kal_close(kal_handle{KAL_KIND_PROCESS, (child).h});
    }
    kal_close(kal_handle{KAL_KIND_STREAM_OWNED, (mine).h});
    return out;
}

}  // namespace

child reporter{"report", [](std::vector<std::string>) {
    std::printf("module=%s\ncwd=%s\n", module_name().c_str(), current_directory().c_str());
    std::fflush(stdout);
    return 0;
}};

// Started under the alias, in the directory its file is in: its working
// directory is its first preopen, named as the alias. args[0] is the alias's
// drive ("Q:"), args[1] the program's file name.
child relay{"relay", [](std::vector<std::string> args) {
    if (args.size() != 2 || args[0].size() != 2) return 2;
    kal_dir work{};
    char wname[1024];
    kal_uintptr wlen = 0;
    if (kal_fs_preopen(0, &work, wname, sizeof wname, &wlen) != kal_ok || wlen == 0 || wlen >= sizeof wname) return 3;
    const std::string here(wname, wlen);
    const std::string self = args[1];
    std::printf("work=%s\nrelay.module=%s\nrelay.cwd=%s\n", here.c_str(), module_name().c_str(),
                current_directory().c_str());
    for (const auto& [k, v] : lines_of(report(work, self, work))) std::printf("inside.%s=%s\n", k.c_str(), v.c_str());
    for (kal_uintptr i = 1; i < kal_fs_preopen_count(); ++i) {
        kal_dir d{};
        char name[16];
        kal_uintptr len = 0;
        if (kal_fs_preopen(i, &d, name, sizeof name, &len) != kal_ok || len != 2 || name[1] != ':') continue;
        if ((name[0] | 0x20) == (args[0][0] | 0x20)) continue;
        std::printf("outside.volume=%c:\n", name[0]);
        for (const auto& [k, v] : lines_of(report(work, self, d))) std::printf("outside.%s=%s\n", k.c_str(), v.c_str());
        break;
    }
    std::fflush(stdout);
    return 0;
}};

UTest named_as_spelled{"a_started_program_is_named_as_its_starter_spelled_it", [] {
    wchar_t module[1024];
    const DWORD n = GetModuleFileNameW(nullptr, module, 1024);
    if (n == 0 || n >= 1024) skip("this program's own name could not be read");
    DWORD slash = n;
    while (slash > 0 && module[slash - 1] != L'\\') --slash;
    if (slash < 2) skip("this program's name has no directory");
    std::wstring directory(module, slash - 1), base(module + slash, n - slash);

    const DWORD drives = GetLogicalDrives();
    wchar_t letter = 0;
    for (wchar_t c = L'Q'; c <= L'Y' && !letter; ++c)
        if (!(drives & (1ul << (c - L'A')))) letter = c;
    if (!letter) skip("no drive letter is free to substitute");
    const wchar_t drive[3] = { letter, L':', 0 };
    if (!DefineDosDeviceW(0, drive, directory.c_str())) skip("a drive letter could not be substituted");
    struct undo {
        const wchar_t* drive; const wchar_t* target;
        ~undo() { DefineDosDeviceW(kRemoveDefinition, drive, target); }
    } guard{ drive, directory.c_str() };

    const std::string alias{ static_cast<char>(letter), ':' };
    std::string base_name;
    for (wchar_t c : base) base_name.push_back(c < 0x80 ? static_cast<char>(c) : '?');
    const std::vector<std::string> command = child_command("relay", std::vector<std::string>{ alias, base_name });
    std::wstring image = std::wstring(drive) + L"\\" + base;
    std::wstring line = L"\"" + image + L"\"";
    for (std::size_t i = 1; i < command.size(); ++i) {
        line += L" \"";
        for (char c : command[i]) line.push_back(static_cast<wchar_t>(static_cast<unsigned char>(c)));
        line += L"\"";
    }
    const std::wstring cwd = std::wstring(drive) + L"\\";

    SECURITY_ATTRIBUTES sa{ sizeof sa, nullptr, TRUE };
    HANDLE read_end = nullptr, write_end = nullptr;
    if (!CreatePipe(&read_end, &write_end, &sa, 0)) skip("a pipe could not be made");
    SetHandleInformation(read_end, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = write_end;
    si.hStdError = write_end;
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> mutable_line(line.begin(), line.end());
    mutable_line.push_back(0);
    const BOOL started = CreateProcessW(image.c_str(), mutable_line.data(), nullptr, nullptr, TRUE, 0, nullptr,
                                        cwd.c_str(), &si, &pi);
    CloseHandle(write_end);
    if (!started) { CloseHandle(read_end); skip("this program could not be started under the substituted drive"); }
    std::string out;
    char buf[512];
    DWORD got = 0;
    while (ReadFile(read_end, buf, sizeof buf, &got, nullptr) && got > 0) out.append(buf, got);
    WaitForSingleObject(pi.hProcess, 30000);
    DWORD status = 1;
    GetExitCodeProcess(pi.hProcess, &status);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(read_end);
    std::printf("%s", out.c_str());

    const auto seen = lines_of(out);
    expect(status == 0) << "the relay ran (status " << status << ")";
    const std::string prefix = alias + "\\";
    expect(begins_with(seen.count("work") ? seen.at("work") : "", alias))
        << "the relay's working directory is named as it was started in";
    expect(begins_with(seen.count("inside.module") ? seen.at("inside.module") : "", prefix))
        << "a program started from a preopen is named by the preopen's name";
    expect(begins_with(seen.count("inside.cwd") ? seen.at("inside.cwd") : "", prefix))
        << "a program running in the working directory runs in it as its starter named it";
    if (seen.count("outside.volume")) {
        expect(begins_with(seen.count("outside.module") ? seen.at("outside.module") : "", prefix))
            << "a program running elsewhere is still named from its starter's preopen";
        expect(begins_with(seen.count("outside.cwd") ? seen.at("outside.cwd") : "", seen.at("outside.volume")))
            << "a directory outside the working directory is named by its own preopen's name";
    }
}};
