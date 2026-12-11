// What openkal-windows 0.23.5 does for openkal 0.26.3.
//
// A UNIT IN THE TERMINAL'S FOREGROUND (clause 7.20): a console has no foreground
// group, so the flag asks for nothing but its unit and the operation answers only
// whether it was given a terminal. A PROGRAM WITHOUT A CONTROLLING TERMINAL
// (clause 7.21): started detached from the console; the refusals are those of
// every system.
#include <cstring>
#include <string>
#include <vector>
#include "../src/win32.h"
#include <openkal/env.h>
#include <openkal/fs.h>
#include <openkal/process.h>
#include <openkal/stream.h>
#include <openkal/types.h>
import mcpplibs.mtest;

using namespace mcpplibs::mtest;

namespace {

kal_uintptr length(const char* s) { return std::strlen(s); }

char g_self[1024];
char g_dir[1024];
char g_volume_name[3];

bool locate_self(kal_dir* volume) {
    char image[1024];
    const kal_intptr n = kal_env_image(image, sizeof image - 1);
    if (n < 4 || image[1] != ':' || (image[2] != '\\' && image[2] != '/')) return false;
    image[n] = '\0';
    for (kal_intptr i = 3; i <= n; ++i) g_self[i - 3] = image[i] == '\\' ? '/' : image[i];
    std::strcpy(g_dir, g_self);
    char* slash = std::strrchr(g_dir, '/');
    if (slash) *slash = '\0'; else g_dir[0] = '\0';
    const kal_uintptr count = kal_fs_preopen_count();
    for (kal_uintptr i = 0; i < count; ++i) {
        char name[16]{}; kal_uintptr len = 0; kal_dir d{};
        if (kal_fs_preopen(i, &d, name, sizeof name, &len) != kal_ok) continue;
        if (len == 2 && name[1] == ':' && (name[0] | 0x20) == (image[0] | 0x20)) {
            *volume = d;
            g_volume_name[0] = name[0]; g_volume_name[1] = ':'; g_volume_name[2] = '\0';
            return true;
        }
    }
    return false;
}

// Starts this program as `errand' in `unit' (null: none), with `flags'; the
// start's answer, and the status in `status'.
int start(kal_dir volume, const char* errand, kal_job* unit, kal_uintptr flags, int& status) {
    const std::vector<std::string> command = child_command(errand);
    std::vector<const char*> argv;
    std::vector<kal_uintptr> lens;
    for (const auto& a : command) { argv.push_back(a.c_str()); lens.push_back(a.size()); }
    const kal_spawn how{ volume, volume, unit, nullptr, 0, flags };
    kal_process p{};
    const int e = kal_process_spawn(&how, g_self, length(g_self), argv.data(), lens.data(), argv.size(),
                                    nullptr, nullptr, 0, nullptr, &p);
    if (e != kal_ok) return e;
    int terminated = 0;
    kal_process_wait(p, &status, &terminated);
    kal_process_close(p);
    if (terminated) status = -2;
    return e;
}

constexpr kal_uintptr kNulls = KAL_SPAWN_NULL_IN | KAL_SPAWN_NULL_OUT | KAL_SPAWN_NULL_ERR;
}  // namespace

child exit_33{"exit-33", [](std::vector<std::string>) { return 33; }};

UTest openkal_0_27_test{"openkal_0_27", [] {
    kal_dir volume{};
    if (!locate_self(&volume)) skip("this program's own name could not be expressed against a volume");
    expect((kal_process_props() & KAL_PROCESS_PROP_FOREGROUND) != 0) << "KAL_PROCESS_PROP_FOREGROUND is claimed";
    expect((kal_process_props() & KAL_PROCESS_PROP_NO_TERMINAL) != 0) << "KAL_PROCESS_PROP_NO_TERMINAL is claimed";
    int status = -1;
    expect(start(volume, "exit-33", nullptr, KAL_SPAWN_NO_TERMINAL | kNulls, status) == kal_ok && status == 33)
        << "a program is started detached from the console, and runs";
    kal_job made{};
    expect(start(volume, "exit-33", &made, KAL_SPAWN_NO_TERMINAL | kNulls, status) == kal_ok && made.h != 0)
        << "it may form a new unit";
    if (made.h != 0) {
        kal_job joined = made;
        expect(start(volume, "exit-33", &joined, KAL_SPAWN_NO_TERMINAL | kNulls, status) == kal_err_invalid)
            << "and may not join one that exists, as on every system";
        kal_process_job_close(made);
    }
    kal_job unit{};
    expect(start(volume, "exit-33", &unit, KAL_SPAWN_NO_TERMINAL | KAL_SPAWN_FOREGROUND | kNulls, status)
           == kal_err_invalid) << "nor hold a foreground";
    expect(start(volume, "exit-33", nullptr, KAL_SPAWN_FOREGROUND | kNulls, status) == kal_err_invalid)
        << "a foreground asked for without a unit is invalid";
    kal_job held{};
    status = -1;
    expect(start(volume, "exit-33", &held, KAL_SPAWN_FOREGROUND | kNulls, status) == kal_ok && status == 33)
        << "a unit given the foreground of a console starts and runs";
    if (held.h != 0) kal_process_job_close(held);
    void* r = nullptr; void* w = nullptr;
    if (CreatePipe(&r, &w, nullptr, 0)) {
        expect(kal_process_job_foreground(kal_stream{reinterpret_cast<kal_uintptr>(r)}, nullptr) == kal_err_invalid)
            << "the foreground of a stream that is not a terminal is invalid";
        CloseHandle(r); CloseHandle(w);
    }
}};
