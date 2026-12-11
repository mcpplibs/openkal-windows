// What openkal-windows 0.23.5 does for openkal 0.26.3.
//
// A UNIT IN THE TERMINAL'S FOREGROUND (clause 7.20): a console has no foreground
// group, so the flag asks for nothing but its unit and the operation answers only
// whether it was given a terminal. A PROGRAM WITHOUT A CONTROLLING TERMINAL
// (clause 7.21): started detached from the console; the refusals are those of
// every system. A CHANNEL (clause 7.22) across a start: one end where a stream
// goes, taken back by the started program, which answers through a stream it
// receives on it; a job holds its members (KAL_PROCESS_PROP_UNIT_HELD).
#include <cstring>
#include <string>
#include <vector>
#include "../src/win32.h"
#include <openkal/env.h>
#include <openkal/fs.h>
#include <openkal/process.h>
#include <openkal/stream.h>
#include <openkal/types.h>
#include <openkal/channel.h>
#include <openkal/version.h>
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

// Takes its input as a channel, receives a stream with a message, and writes the
// answer through the stream it was given.
child channel_echo{"channel-echo", [](std::vector<std::string>) {
    kal_channel ch{};
    if (kal_channel_adopt(kal_stdin(), &ch) != kal_ok) return 41;
    char buf[16];
    kal_carried got[1]{};
    kal_uintptr len = 0, count = 0;
    if (kal_channel_receive(ch, buf, sizeof buf, &len, got, 1, &count) != kal_ok) return 42;
    if (len != 4 || count != 1 || got[0].kind != KAL_CARRY_STREAM) return 43;
    const kal_stream answer{ got[0].h };
    if (kal_stream_write(answer, "pong", 4) != 4) return 44;
    kal_process_channel_close(answer);
    kal_channel_close(ch);
    return 0;
}};

// A channel reached by a name, each step's answer printed: the system's own
// local sockets and the handshake over them (openkal 0.26.3).
UTest channel_rendezvous_test{"channel_rendezvous", [] {
    kal_dir here{};
    kal_uintptr used = 0;
    kal_fs_preopen(0, &here, nullptr, 0, &used);   // the directory the program was started in
    const char name[] = "okw-channel-rendezvous";
    const kal_uintptr len = sizeof name - 1;
    if ((kal_fs_props(here) & KAL_FS_PROP_LOCAL_ENDPOINT) == 0) {
        std::printf("  (the working directory holds no local endpoint)\n");
        return;
    }
    kal_fs_remove(here, name, len);
    kal_channel_listener l{};
    const int lr = kal_channel_listen_at(here, name, len, &l);
    std::printf("  listen_at %d\n", lr);
    expect(fatal(lr == kal_ok)) << "a listener at a name";
    kal_channel c{}, s{};
    const int cr = kal_channel_connect_at(here, name, len, &c);
    std::printf("  connect_at %d\n", cr);
    expect(fatal(cr == kal_ok)) << "a connection at the name";
    const int sr = kal_channel_send(c, "hi", 2, nullptr, 0);
    std::printf("  send before accept %d\n", sr);
    const int ar = kal_channel_accept(l, &s);
    std::printf("  accept %d\n", ar);
    expect(ar == kal_ok) << "the listener accepts the connector";
    if (ar == kal_ok) {
        char buf[8];
        kal_uintptr n = 0, count = 0;
        const int rr = kal_channel_receive(s, buf, sizeof buf, &n, nullptr, 0, &count);
        std::printf("  receive %d (%u bytes)\n", rr, static_cast<unsigned>(n));
        expect(rr == kal_ok && n == 2) << "what was sent before is received";
        kal_channel_close(s);
    }
    kal_channel_close(c);
    kal_channel_listener_close(l);
    kal_fs_remove(here, name, len);
}};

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

    // A channel across a start.
    expect((kal_interfaces() & KAL_IFACE_CHANNEL) != 0) << "openkal.channel is provided";
    expect((kal_process_props() & KAL_PROCESS_PROP_UNIT_HELD) != 0) << "a job holds its members";
    {
        kal_channel a{}, b{};
        expect(fatal(kal_channel_pair(&a, &b) == kal_ok)) << "a pair is made";
        const std::vector<std::string> command = child_command("channel-echo");
        std::vector<const char*> argv;
        std::vector<kal_uintptr> lens;
        for (const auto& x : command) { argv.push_back(x.c_str()); lens.push_back(x.size()); }
        const kal_spawn how{ volume, volume, nullptr, nullptr, 0, KAL_SPAWN_NULL_OUT | KAL_SPAWN_NULL_ERR };
        const kal_spawn_streams given{ kal_channel_stream(b), {0}, {0} };
        kal_process q{};
        expect(fatal(kal_process_spawn(&how, g_self, length(g_self), argv.data(), lens.data(), argv.size(),
                                       nullptr, nullptr, 0, &given, &q) == kal_ok))
            << "a program is started with a channel for its input";
        kal_channel_close(b);
        kal_stream mine{}, theirs{};
        expect(fatal(kal_process_channel(&mine, &theirs) == kal_ok));
        const kal_carried sent{ KAL_CARRY_STREAM, theirs.h };
        expect(kal_channel_send(a, "ping", 4, &sent, 1) == kal_ok) << "a stream is sent to it on the channel";
        kal_process_channel_close(theirs);
        char answer[8] = {};
        const kal_intptr n = kal_stream_read(mine, answer, sizeof answer);
        expect(n == 4 && std::string(answer, 4) == "pong")
            << "the started program took its input as the channel and answered through the stream it received";
        int st = -1, terminated = 0;
        kal_process_wait(q, &st, &terminated);
        kal_process_close(q);
        expect(st == 0 && !terminated) << "and it ended well (" << st << ")";
        kal_process_channel_close(mine);
        kal_channel_close(a);
    }

    void* r = nullptr; void* w = nullptr;
    if (CreatePipe(&r, &w, nullptr, 0)) {
        expect(kal_process_job_foreground(kal_stream{reinterpret_cast<kal_uintptr>(r)}, nullptr) == kal_err_invalid)
            << "the foreground of a stream that is not a terminal is invalid";
        CloseHandle(r); CloseHandle(w);
    }
}};
