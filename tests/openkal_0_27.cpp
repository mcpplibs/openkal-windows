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
#include <openkal/link.h>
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
    kal_close(kal_handle{KAL_KIND_PROCESS, (p).h});
    if (terminated) status = -2;
    return e;
}

constexpr kal_uintptr kNulls = KAL_SPAWN_NULL_IN | KAL_SPAWN_NULL_OUT | KAL_SPAWN_NULL_ERR;
}  // namespace

child exit_33{"exit-33", [](std::vector<std::string>) { return 33; }};

constexpr kal_uintptr kMessages = KAL_LINK_MESSAGE | KAL_LINK_HANDLES;

int send(kal_link l, const char* bytes, kal_uintptr len, kal_handle* handles, kal_uintptr count) {
    const kal_message m{ sizeof(kal_message), const_cast<char*>(bytes), len, handles, count };
    kal_uintptr sent = 0;
    return kal_link_send(l, &m, &sent);
}
void close_link(kal_link l) { kal_close(kal_handle{ KAL_KIND_LINK, l.h }); }

// Takes its input as a message link, receives a stream with a message, and writes
// the answer through the stream it was given.
child channel_echo{"channel-echo", [](std::vector<std::string>) {
    kal_link ch{};
    if (kal_link_adopt(kal_stdin(), kMessages, &ch) != kal_ok) return 41;
    char buf[16];
    kal_handle got[1]{};
    kal_message m{ sizeof(kal_message), buf, sizeof buf, got, 1 };
    if (kal_link_receive(ch, &m) != kal_ok) return 42;
    if (m.len != 4 || m.count != 1 || got[0].kind != KAL_KIND_STREAM_OWNED) return 43;
    if (kal_stream_write(kal_stream_of(got[0]), "pong", 4) != 4) return 44;
    kal_close(got[0]);
    close_link(ch);
    return 0;
}};

// A message link reached by a name (openkal 0.27; the channel of 0.26.3): a pipe of the listener's own,
// named in the file at the name; a connector sends before it is accepted.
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
    const kal_place at{ sizeof(kal_place), here, name, len, nullptr };
    kal_listener l{};
    const int lr = kal_link_listen(kMessages, &at, &l);
    expect(fatal(lr == kal_ok)) << "a listener at a name";
    kal_link c{}, s{};
    const int cr = kal_link_connect(kMessages, &at, &c);
    expect(fatal(cr == kal_ok)) << "a connection at the name";
    expect(send(c, "hi", 2, nullptr, 0) == kal_ok) << "a connector sends before it is accepted";
    const int ar = kal_link_accept(l, &s);
    expect(ar == kal_ok) << "the listener accepts the connector";
    if (ar == kal_ok) {
        char buf[8];
        kal_message m{ sizeof(kal_message), buf, sizeof buf, nullptr, 0 };
        const int rr = kal_link_receive(s, &m);
        expect(rr == kal_ok && m.len == 2) << "what was sent before is received";
        close_link(s);
    }
    close_link(c);
    kal_close(kal_handle{ KAL_KIND_LISTENER, l.h });
    kal_fs_remove(here, name, len);
}};

UTest openkal_0_27_test{"openkal_0_27", [] {
    kal_dir volume{};
    if (!locate_self(&volume)) skip("this program's own name could not be expressed against a volume");
    expect((kal_props(KAL_IFACE_PROCESS) & KAL_PROCESS_PROP_FOREGROUND) != 0) << "KAL_PROCESS_PROP_FOREGROUND is claimed";
    expect((kal_props(KAL_IFACE_PROCESS) & KAL_PROCESS_PROP_NO_TERMINAL) != 0) << "KAL_PROCESS_PROP_NO_TERMINAL is claimed";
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
        kal_close(kal_handle{KAL_KIND_JOB, (made).h});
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
    if (held.h != 0) kal_close(kal_handle{KAL_KIND_JOB, (held).h});

    // A message link across a start.
    expect((kal_interfaces() & KAL_IFACE_LINK) != 0) << "openkal.link is provided";
    expect((kal_props(KAL_IFACE_PROCESS) & KAL_PROCESS_PROP_UNIT_HELD) != 0) << "a job holds its members";
    {
        kal_link a{}, b{};
        expect(fatal(kal_link_pair(kMessages, &a, &b) == kal_ok)) << "a pair is made";
        const std::vector<std::string> command = child_command("channel-echo");
        std::vector<const char*> argv;
        std::vector<kal_uintptr> lens;
        for (const auto& x : command) { argv.push_back(x.c_str()); lens.push_back(x.size()); }
        const kal_spawn how{ volume, volume, nullptr, nullptr, 0, KAL_SPAWN_NULL_OUT | KAL_SPAWN_NULL_ERR };
        const kal_spawn_streams given{ kal_stream_of(kal_handle{ KAL_KIND_LINK, b.h }), {0}, {0} };
        kal_process q{};
        expect(fatal(kal_process_spawn(&how, g_self, length(g_self), argv.data(), lens.data(), argv.size(),
                                       nullptr, nullptr, 0, &given, &q) == kal_ok))
            << "a program is started with a link for its input";
        close_link(b);
        kal_stream mine{}, theirs{};
        expect(fatal(kal_process_pipe(&mine, &theirs) == kal_ok));
        kal_handle sent{ KAL_KIND_STREAM_OWNED, theirs.h };
        expect(send(a, "ping", 4, &sent, 1) == kal_ok) << "a stream is sent to it on the link";
        kal_close(kal_handle{KAL_KIND_STREAM_OWNED, (theirs).h});
        char answer[8] = {};
        const kal_intptr n = kal_stream_read(mine, answer, sizeof answer);
        expect(n == 4 && std::string(answer, 4) == "pong")
            << "the started program took its input as the link and answered through the stream it received";
        int st = -1, terminated = 0;
        kal_process_wait(q, &st, &terminated);
        kal_close(kal_handle{KAL_KIND_PROCESS, (q).h});
        expect(st == 0 && !terminated) << "and it ended well (" << st << ")";
        kal_close(kal_handle{KAL_KIND_STREAM_OWNED, (mine).h});
        close_link(a);
    }

    void* r = nullptr; void* w = nullptr;
    if (CreatePipe(&r, &w, nullptr, 0)) {
        expect(kal_process_job_foreground(kal_stream{reinterpret_cast<kal_uintptr>(r)}, nullptr) == kal_err_invalid)
            << "the foreground of a stream that is not a terminal is invalid";
        CloseHandle(r); CloseHandle(w);
    }
}};
