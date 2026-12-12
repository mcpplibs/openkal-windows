// `/etc' (0.23.4): the directory this implementation supplies under that name,
// holding what a C library above openkal reads of the network --- this system's
// name servers, its hosts table, its trust roots --- written from this system's
// own state (src/etc.cpp).
//
// Observed from copies of this program started with LOCALAPPDATA naming a
// directory of this test's, so that the user's own directory is not written. A
// copy finds `/etc' among its preopens and, beneath it, name servers, a hosts
// table that maps localhost and the roots in PEM; the files are beneath the
// directory the variable names; a second copy rewrites none of them, since
// nothing they are written from changed; and a copy started without the variable
// has no `/etc', which is the table this implementation supplied before.
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>
#include "../src/win32.h"
#include <openkal/stream.h>
#include <openkal/env.h>
#include <openkal/fs.h>
#include <openkal/process.h>
#include <openkal/timeout.h>
#include <openkal/types.h>
import mcpplibs.mtest;

using namespace mcpplibs::mtest;

namespace {

// A copy may export this system's roots, which is the slowest thing it does.
constexpr kal_u64 kBound = 60ull * 1000ull * 1000ull * 1000ull;

bool preopen_named(const char* want, kal_dir* out) {
    const kal_uintptr count = kal_fs_preopen_count();
    for (kal_uintptr i = 0; i < count; ++i) {
        char name[64];
        kal_uintptr len = 0;
        kal_dir d{};
        if (kal_fs_preopen(i, &d, name, sizeof name, &len) != kal_ok || len >= sizeof name) continue;
        if (len == std::strlen(want) && std::memcmp(name, want, len) == 0) { *out = d; return true; }
    }
    return false;
}

bool slurp(kal_dir dir, const char* name, std::string& out) {
    kal_file f{};
    if (kal_fs_open(dir, name, std::strlen(name), KAL_OPEN_READ, &f) != kal_ok) return false;
    std::vector<char> buf(1 << 16);
    kal_u64 at = 0;
    for (;;) {
        const kal_intptr n = kal_fs_read_at(f, buf.data(), buf.size(), at);
        if (n < 0) { kal_close(kal_handle{KAL_KIND_FILE, (f).h}); return false; }
        if (n == 0) break;
        out.append(buf.data(), static_cast<std::size_t>(n));
        at += static_cast<kal_u64>(n);
    }
    kal_close(kal_handle{KAL_KIND_FILE, (f).h});
    return true;
}

// This program's own name against the volume it is on (the volume found among
// the preopens by its name, "X:"); false for a name this test does not express.
bool locate_self(kal_dir* volume, std::string& relative) {
    wchar_t wide[1024];
    const DWORD n = GetModuleFileNameW(nullptr, wide, 1024);
    if (n < 4 || n >= 1024 || wide[1] != L':' || wide[2] != L'\\') return false;
    for (DWORD i = 3; i < n; ++i) {
        if (wide[i] >= 0x80) return false;
        relative.push_back(wide[i] == L'\\' ? '/' : static_cast<char>(wide[i]));
    }
    const char letter[3] = { static_cast<char>(wide[0]), ':', 0 };
    const kal_uintptr count = kal_fs_preopen_count();
    for (kal_uintptr i = 0; i < count; ++i) {
        char name[16];
        kal_uintptr len = 0;
        kal_dir d{};
        if (kal_fs_preopen(i, &d, name, sizeof name, &len) != kal_ok) continue;
        if (len == 2 && name[1] == ':' && (name[0] | 0x20) == (letter[0] | 0x20)) { *volume = d; return true; }
    }
    return false;
}

// This program's environment less the test runner's report and the names
// given, which a copy must not inherit.
std::vector<std::string> environment_without(std::initializer_list<const char*> names) {
    std::vector<std::string> out;
    for (kal_uintptr i = 0; i < kal_env_var_count(); ++i) {
        char name[512];
        const kal_intptr n = kal_env_var_at(i, name, sizeof name);
        if (n <= 0 || static_cast<kal_uintptr>(n) >= sizeof name) continue;
        const std::string key(name, static_cast<std::size_t>(n));
        bool dropped = key == "MTEST_REPORT" || key == "MTEST_PROTOCOL";
        for (const char* d : names) {
            if (key.size() != std::strlen(d)) continue;
            bool same = true;
            for (std::size_t k = 0; same && k < key.size(); ++k)
                same = (key[k] | 0x20) == (d[k] | 0x20);   // this system's names ignore case
            dropped = dropped || same;
        }
        if (dropped) continue;
        const kal_intptr v = kal_env_var(key.data(), key.size(), nullptr, 0);
        if (v < 0) continue;
        std::string value(static_cast<std::size_t>(v), '\0');
        if (v > 0) kal_env_var(key.data(), key.size(), value.data(), value.size());
        out.push_back(key + "=" + value);
    }
    return out;
}

// Starts a copy of this program for `errand' with `environment' and returns its
// status, or -1 where it did not start or did not end within the bound.
int run(kal_dir volume, const std::string& self, const char* errand, const std::vector<std::string>& environment) {
    const std::vector<std::string> command = child_command(errand);
    std::vector<const char*> argv;
    std::vector<kal_uintptr> lens;
    for (const auto& a : command) { argv.push_back(a.c_str()); lens.push_back(a.size()); }
    std::vector<const char*> envp;
    std::vector<kal_uintptr> elens;
    for (const auto& e : environment) { envp.push_back(e.c_str()); elens.push_back(e.size()); }
    const kal_spawn how{ volume, volume, nullptr, nullptr, 0, 0 };
    kal_process child{};
    if (kal_process_spawn(&how, self.data(), self.size(), argv.data(), lens.data(), argv.size(),
                          envp.data(), elens.data(), envp.size(), nullptr, &child) != kal_ok)
        return -1;
    int status = -1, terminated = -1;
    if (kal_timeout_wait_process(child, kBound, &status, &terminated) != kal_ok) {
        kal_process_terminate(child);
        status = -1;
    }
    kal_close(kal_handle{KAL_KIND_PROCESS, (child).h});
    return terminated == 0 ? status : -1;
}

// When `name' beneath `base' was last written; zero where it is absent.
kal_u64 written(kal_dir base, const std::string& name) {
    kal_node_info info{};
    info.self_size = sizeof info;
    if (kal_fs_info(base, name.data(), name.size(), 0, KAL_INFO_KIND | KAL_INFO_MODIFIED, &info) != kal_ok
        || info.kind != kal_node_file || (info.present & KAL_INFO_MODIFIED) == 0)
        return 0;
    return info.modified_ns;
}

void remove_tree(kal_dir base, const std::string& name) {
    kal_dir d{};
    if (kal_fs_open_dir(base, name.data(), name.size(), &d) == kal_ok) {
        std::vector<std::pair<std::string, int>> entries;
        kal_uintptr it = 0;
        if (kal_fs_list_begin(d, &it) == kal_ok) {
            char n[512];
            kal_uintptr len = 0;
            int kind = 0;
            while (kal_fs_list_next(d, &it, n, sizeof n, &len, &kind) == kal_ok && len > 0 && len < sizeof n)
                entries.emplace_back(std::string(n, len), kind);
        }
        for (const auto& [entry, kind] : entries) {
            if (entry == "." || entry == "..") continue;
            if (kind == kal_node_directory) remove_tree(d, entry);
            else kal_fs_remove(d, entry.data(), entry.size());
        }
        kal_close(kal_handle{KAL_KIND_DIR, (d).h});
    }
    kal_fs_remove(base, name.data(), name.size());
}

}  // namespace

// The started side: what `/etc' holds. Each refusal is a status of its own.
child etc_read{"etc-read", [](std::vector<std::string>) {
    kal_dir etc{};
    if (!preopen_named("/etc", &etc)) return 10;
    std::string resolv, hosts, roots;
    if (!slurp(etc, "resolv.conf", resolv)) return 11;
    if (!slurp(etc, "hosts", hosts)) return 12;
    if (!slurp(etc, "ssl/cert.pem", roots)) return 13;
    // Every line a comment, a name server or the search line, and at least one
    // name server: a machine that runs this test is on a network.
    std::size_t servers = 0;
    for (std::size_t i = 0; i < resolv.size();) {
        std::size_t e = resolv.find('\n', i);
        if (e == std::string::npos) e = resolv.size();
        const std::string line = resolv.substr(i, e - i);
        if (line.rfind("nameserver ", 0) == 0) ++servers;
        else if (!line.empty() && line[0] != '#' && line.rfind("search ", 0) != 0) return 14;
        i = e + 1;
    }
    if (servers == 0 || servers > 3) return 15;
    if (hosts.find("localhost") == std::string::npos) return 16;
    if (roots.rfind("-----BEGIN CERTIFICATE-----\n", 0) != 0
        || roots.find("-----END CERTIFICATE-----\n") == std::string::npos)
        return 17;
    return 0;
}};

// The started side, without LOCALAPPDATA: the table as it was before.
child etc_absent{"etc-absent", [](std::vector<std::string>) {
    kal_dir etc{};
    return preopen_named("/etc", &etc) ? 20 : 0;
}};

UTest etc_is_written_from_the_system_test{"etc_is_written_from_the_system", [] {
    kal_dir volume{};
    std::string self;
    if (!locate_self(&volume, self)) skip("this program's own name could not be expressed against a volume");

    // A directory of this test's beneath the working directory, named by the
    // working directory's own name.
    kal_dir work{};
    char wname[1024];
    kal_uintptr wlen = 0;
    if (kal_fs_preopen(0, &work, wname, sizeof wname, &wlen) != kal_ok || wlen == 0 || wlen >= sizeof wname)
        skip("the working directory has no name this test can use");
    const std::string mine = "etc-test-" + std::to_string(GetCurrentProcessId());
    remove_tree(work, mine);
    expect(fatal(kal_fs_mkdir(work, mine.data(), mine.size()) == kal_ok)) << "a directory of this test's is made";
    std::string local(wname, wlen);
    local += "/" + mine;
    for (char& c : local) if (c == '/') c = '\\';

    std::vector<std::string> environment = environment_without({ "LOCALAPPDATA" });
    environment.push_back("LOCALAPPDATA=" + local);

    expect(eq(run(volume, self, "etc-read", environment), 0))
        << "a copy reads name servers, a hosts table that maps localhost and the roots beneath /etc";

    const std::string at = mine + "/openkal/etc/";
    const char* const files[3] = { "resolv.conf", "hosts", "ssl/cert.pem" };
    kal_u64 first[3];
    for (int i = 0; i < 3; ++i) {
        first[i] = written(work, at + files[i]);
        expect(first[i] != 0u) << files[i] << " is beneath the directory LOCALAPPDATA names";
    }

    expect(eq(run(volume, self, "etc-read", environment), 0)) << "a second copy reads the same";
    for (int i = 0; i < 3; ++i)
        expect(eq(written(work, at + files[i]), first[i]))
            << files[i] << " is not written again when nothing it is written from changed";

    expect(eq(run(volume, self, "etc-absent", environment_without({ "LOCALAPPDATA" })), 0))
        << "a copy started without LOCALAPPDATA has no /etc";

    remove_tree(work, mine);
    std::printf("openkal-windows: /etc is written from the system\n");
}};
