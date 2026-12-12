// openkal.conn's message shapes (openkal 0.27, clause 7.22; the channel of 0.26.3), as this system
// does it. conn.cpp dispatches here.
//
// A PAIR OF MESSAGE-MODE PIPES. A message is one write, read as one message;
// a read that stops short of it leaves the rest to the next read of the same
// message, so the header is read first and the caller's bytes straight into its
// buffer after it.
//
// A HANDLE IS TAKEN OUT OF THE SENDER, NOT PUT INTO THE RECEIVER. A pipe names
// the process that opened its other end, and that is the opener still after
// the end was handed on to a started program, so the receiver cannot be
// named from here. So the sender keeps a copy of each handle it sends (the
// caller's stays the caller's), names itself and the copies' values in the
// message, and the receiver duplicates each copy out of the sender with
// DUPLICATE_CLOSE_SOURCE, which releases the sender's copy in the same step.
// Nothing is kept in a table here (clause 7.1). A message never received keeps
// its copies in the sender until the sender ends.
//
//     <count: u32> <sender: u32> { <kind: u32> <value: u64> } x count <the caller's bytes>
//
// A MESSAGE THAT DOES NOT FIT STAYS. A read of no bytes waits for the next
// message and answers ERROR_MORE_DATA without taking any of it; its size and
// its header are then read with PeekNamedPipe, which takes nothing.
#include "win.h"
#include "internal.h"
#include "handle.h"
#include <openkal/conn.h>
#include <openkal/fs.h>
#include <openkal/memory.h>
#include <openkal/random.h>
#include <openkal/stream.h>

namespace {

constexpr kal_uintptr kMaxBytes = 65536;
constexpr kal_uintptr kMaxHandles = 64;
constexpr DWORD kEntry = 4 + 8;                       // kind, value
constexpr DWORD kHead = 8;                            // count, sender
constexpr DWORD kBuffer = kHead + kEntry * kMaxHandles + kMaxBytes;

void put_u32(unsigned char* p, kal_u32 v) { for (int i = 0; i < 4; ++i) p[i] = static_cast<unsigned char>(v >> (8 * i)); }
void put_u64(unsigned char* p, kal_u64 v) { for (int i = 0; i < 8; ++i) p[i] = static_cast<unsigned char>(v >> (8 * i)); }
kal_u32 get_u32(const unsigned char* p) { kal_u32 v = 0; for (int i = 3; i >= 0; --i) v = (v << 8) | p[i]; return v; }
kal_u64 get_u64(const unsigned char* p) { kal_u64 v = 0; for (int i = 7; i >= 0; --i) v = (v << 8) | p[i]; return v; }

bool is_channel(HANDLE h) {
    if (h == nullptr || h == INVALID_HANDLE_VALUE || GetFileType(h) != FILE_TYPE_PIPE) return false;
    DWORD flags = 0;
    return GetNamedPipeInfo(h, &flags, nullptr, nullptr, nullptr) && (flags & PIPE_TYPE_MESSAGE) != 0;
}

// The system's handle a carried handle names, or null when it does not name one.
HANDLE handle_of(const kal_handle& c) {
    switch (c.kind) {
        case KAL_KIND_STREAM:
        case KAL_KIND_STREAM_OWNED: return reinterpret_cast<HANDLE>(c.h);   // a stream is the handle itself
        case KAL_KIND_DIR:
        case KAL_KIND_FILE:    return static_cast<HANDLE>(okw::unpack(c.h));
        case KAL_KIND_CONN: {   // a message-shaped connection; a stream-shaped one travels as its stream
            if (!okw::message_conn(c.h)) return nullptr;
            HANDLE h = static_cast<HANDLE>(okw::unpack(okw::conn_word(c.h)));
            return is_channel(h) ? h : nullptr;
        }
        default:                return nullptr;
    }
}

// The kind a received handle is, given the kind it was sent as: a stream received is the receiver's
// own (openkal 0.27, clause 7.22).
kal_uintptr kind_received(kal_uintptr kind) {
    return kind == KAL_KIND_STREAM || kind == KAL_KIND_STREAM_OWNED ? KAL_KIND_STREAM_OWNED : kind;
}

// The word a received handle becomes: a stream is the handle itself, a connection a message-shaped one's word,
// every other kind a packed handle.
kal_uintptr word_of(kal_uintptr kind, HANDLE h) {
    if (kind_received(kind) == KAL_KIND_STREAM_OWNED) return reinterpret_cast<kal_uintptr>(h);
    const kal_uintptr w = okw::pack(h);
    return kind == KAL_KIND_CONN && w != 0 ? w | okw::kMessageConn : w;
}

// "\\.\pipe\openkal-channel-<process>-<count>", unique while this program runs.
void pipe_name(wchar_t* out) {
    static long counter = 0;
    const unsigned long n = static_cast<unsigned long>(okw::atomic::increment(&counter));
    const wchar_t prefix[] = L"\\\\.\\pipe\\openkal-channel-";
    int at = 0;
    for (const wchar_t* p = prefix; *p; ++p) out[at++] = *p;
    auto put = [&](unsigned long v) {
        wchar_t digits[16];
        int k = 0;
        do { digits[k++] = static_cast<wchar_t>(L'0' + v % 10); v /= 10; } while (v);
        while (k) out[at++] = digits[--k];
    };
    put(GetCurrentProcessId());
    out[at++] = L'-';
    put(n);
    out[at] = 0;
}

}  // namespace

extern "C" {

int okw_channel_pair(kal_conn* a, kal_conn* b) {
    if (a == nullptr || b == nullptr) return kal_err_invalid;
    wchar_t name[64];
    pipe_name(name);
    HANDLE server = CreateNamedPipeW(name, PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                     PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_REJECT_REMOTE_CLIENTS,
                                     1, kBuffer, kBuffer, 0, nullptr);
    if (server == INVALID_HANDLE_VALUE) return okw::translate_win32(GetLastError());
    HANDLE client = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (client == INVALID_HANDLE_VALUE) {
        const DWORD e = GetLastError();
        CloseHandle(server);
        return okw::translate_win32(e);
    }
    DWORD mode = PIPE_READMODE_MESSAGE;
    if (!SetNamedPipeHandleState(client, &mode, nullptr, nullptr)) {
        const DWORD e = GetLastError();
        CloseHandle(client);
        CloseHandle(server);
        return okw::translate_win32(e);
    }
    *a = kal_conn{ okw::pack(server) };
    *b = kal_conn{ okw::pack(client) };
    return kal_ok;
}

int okw_channel_send(kal_conn c, const void* bytes, kal_uintptr len,
                     const kal_handle* handles, kal_uintptr count) {
    HANDLE pipe = static_cast<HANDLE>(okw::unpack(c.h));
    if (!pipe || (len > 0 && bytes == nullptr) || (count > 0 && handles == nullptr)) return kal_err_invalid;
    if (len > kMaxBytes || count > kMaxHandles) return kal_err_invalid;
    HANDLE sources[kMaxHandles];
    for (kal_uintptr i = 0; i < count; ++i) {
        sources[i] = handle_of(handles[i]);
        if (sources[i] == nullptr || sources[i] == INVALID_HANDLE_VALUE) return kal_err_invalid;
    }
    const DWORD head = kHead + static_cast<DWORD>(count) * kEntry;
    auto* message = static_cast<unsigned char*>(kal_alloc(head + len, 8));
    if (message == nullptr) return kal_err_no_memory;
    struct releaser { void* p; kal_uintptr n; ~releaser() { kal_free(p, n, 8); } } release{ message, head + len };
    HANDLE copies[kMaxHandles];
    kal_uintptr made = 0;
    auto undo = [&] { for (kal_uintptr i = 0; i < made; ++i) CloseHandle(copies[i]); };
    put_u32(message, static_cast<kal_u32>(count));
    put_u32(message + 4, GetCurrentProcessId());
    for (kal_uintptr i = 0; i < count; ++i) {
        if (!DuplicateHandle(GetCurrentProcess(), sources[i], GetCurrentProcess(), &copies[i], 0, FALSE,
                             DUPLICATE_SAME_ACCESS)) {
            const DWORD e = GetLastError();
            undo();
            return okw::translate_win32(e);
        }
        ++made;
        put_u32(message + kHead + i * kEntry, static_cast<kal_u32>(handles[i].kind));
        put_u64(message + kHead + i * kEntry + 4, reinterpret_cast<kal_u64>(copies[i]));
    }
    const auto* from = static_cast<const unsigned char*>(bytes);
    for (kal_uintptr i = 0; i < len; ++i) message[head + i] = from[i];
    DWORD written = 0;
    if (!WriteFile(pipe, message, head + static_cast<DWORD>(len), &written, nullptr)) {
        const DWORD e = GetLastError();
        undo();
        return e == ERROR_BROKEN_PIPE || e == ERROR_NO_DATA ? kal_err_closed : okw::translate_win32(e);
    }
    return written == head + len ? kal_ok : kal_err_io;
}

int okw_channel_receive(kal_conn c, void* bytes, kal_uintptr room, kal_uintptr* len,
                        kal_handle* handles, kal_uintptr slots, kal_uintptr* count) {
    HANDLE pipe = static_cast<HANDLE>(okw::unpack(c.h));
    if (!pipe || len == nullptr || count == nullptr || (room > 0 && bytes == nullptr)
        || (slots > 0 && handles == nullptr))
        return kal_err_invalid;
    // Wait for a message without taking any of it.
    unsigned char none[1];
    DWORD got = 0;
    if (!ReadFile(pipe, none, 0, &got, nullptr)) {
        const DWORD e = GetLastError();
        if (e == ERROR_BROKEN_PIPE) return kal_err_closed;
        if (e != ERROR_MORE_DATA) return okw::translate_win32(e);
    }
    unsigned char head[kHead + kEntry * kMaxHandles];
    DWORD peeked = 0, available = 0, left = 0;
    if (!PeekNamedPipe(pipe, head, sizeof head, &peeked, &available, &left)) {
        const DWORD e = GetLastError();
        return e == ERROR_BROKEN_PIPE ? kal_err_closed : okw::translate_win32(e);
    }
    const DWORD total = peeked + left;
    if (peeked < kHead) return kal_err_io;
    const kal_uintptr n = get_u32(head);
    if (n > kMaxHandles || total < kHead + n * kEntry) return kal_err_io;
    const DWORD head_len = kHead + static_cast<DWORD>(n) * kEntry;
    const kal_uintptr body = total - head_len;
    *len = body;
    *count = n;
    if (body > room || n > slots) return kal_err_no_space;

    // Taken: the header, then the rest of the same message into the caller's buffer.
    DWORD read = 0;
    if (!ReadFile(pipe, head, head_len, &read, nullptr) && GetLastError() != ERROR_MORE_DATA) {
        const DWORD e = GetLastError();
        return e == ERROR_BROKEN_PIPE ? kal_err_closed : okw::translate_win32(e);
    }
    if (read != head_len) return kal_err_io;
    if (body > 0) {
        if (!ReadFile(pipe, bytes, static_cast<DWORD>(body), &read, nullptr) || read != body) return kal_err_io;
    }
    if (n == 0) return kal_ok;
    HANDLE sender = OpenProcess(PROCESS_DUP_HANDLE, FALSE, get_u32(head + 4));
    if (sender == nullptr) return okw::translate_win32(GetLastError());
    int rc = kal_ok;
    for (kal_uintptr i = 0; i < n; ++i) {
        const kal_uintptr kind = get_u32(head + kHead + i * kEntry);
        HANDLE theirs = reinterpret_cast<HANDLE>(get_u64(head + kHead + i * kEntry + 4));
        HANDLE mine = nullptr;
        if (!DuplicateHandle(sender, theirs, GetCurrentProcess(), &mine, 0, FALSE,
                             DUPLICATE_SAME_ACCESS | DUPLICATE_CLOSE_SOURCE)) {
            rc = okw::translate_win32(GetLastError());
            for (kal_uintptr k = 0; k < i; ++k)
                CloseHandle(handles[k].kind == KAL_KIND_STREAM_OWNED
                                ? reinterpret_cast<HANDLE>(handles[k].h)
                                : static_cast<HANDLE>(okw::unpack(okw::conn_word(handles[k].h))));
            break;
        }
        handles[i] = kal_handle{ kind_received(kind), word_of(kind, mine) };
    }
    CloseHandle(sender);
    return rc;
}

void okw_channel_close(kal_conn c) {
    HANDLE pipe = static_cast<HANDLE>(okw::unpack(c.h));
    if (!pipe) return;
    okw::retire(c.h);
    CloseHandle(pipe);
}

int okw_channel_limits(kal_uintptr* bytes, kal_uintptr* handles) {
    if (bytes == nullptr || handles == nullptr) return kal_err_invalid;
    *bytes = kMaxBytes;
    *handles = kMaxHandles;
    return kal_ok;
}

kal_stream okw_channel_stream(kal_conn c) {
    return kal_stream{ reinterpret_cast<kal_uintptr>(okw::unpack(c.h)) };
}

int okw_channel_adopt(kal_stream s, kal_conn* out) {
    if (out == nullptr) return kal_err_invalid;
    HANDLE h = reinterpret_cast<HANDLE>(s.h);
    if (!is_channel(h)) return kal_err_invalid;
    *out = kal_conn{ okw::pack(h) };
    return kal_ok;
}

// A CHANNEL REACHED BY A NAME: a message-mode pipe of its own, whose name the
// listener writes into the file at the name in the directory. Reaching the
// directory is what lets a program read that name, as entry 27 has it, and
// the pipe's own access admits only its creator's user. A connector opens the
// pipe and has its end at once, so it may send before it is accepted; the
// acceptor has the other end of that same instance and opens the next. No
// handle crosses between the two programs here, and nothing is kept in a table:
// a listener is its pipe's name and the one instance it waits on.
//
// Where the listener closes, or its program ends, before it accepted a connector,
// that instance closes and the connector's end reports kal_err_closed, as a
// listening socket's queue does elsewhere. A connector that finds the instance
// taken by one not yet accepted waits for the next. A name left behind finds no
// pipe: kal_err_not_found.

}  // extern "C"

namespace {

constexpr kal_uintptr kKeyLength = 32;   // the pipe's name after its prefix: 16 random bytes, in hex
constexpr wchar_t kRendezvous[] = L"\\\\.\\pipe\\openkal-rendezvous-";

struct listener_state {
    wchar_t name[96];
    HANDLE waiting;
};

void rendezvous_name(const char* key, wchar_t* out) {
    int at = 0;
    for (const wchar_t* p = kRendezvous; *p; ++p) out[at++] = *p;
    for (kal_uintptr i = 0; i < kKeyLength; ++i) out[at++] = static_cast<wchar_t>(key[i]);
    out[at] = 0;
}

bool hex_key(const char* key, kal_uintptr n) {
    if (n != kKeyLength) return false;
    for (kal_uintptr i = 0; i < n; ++i) {
        const char c = key[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
}

HANDLE instance(const wchar_t* name, bool first) {
    return CreateNamedPipeW(name, PIPE_ACCESS_DUPLEX | (first ? FILE_FLAG_FIRST_PIPE_INSTANCE : 0u),
                            PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_REJECT_REMOTE_CLIENTS,
                            PIPE_UNLIMITED_INSTANCES, kBuffer, kBuffer, 0, nullptr);
}

}  // namespace

extern "C" {

int okw_channel_listen_at(kal_dir base, const char* name, kal_uintptr len, kal_listener* out) {
    if (out == nullptr || name == nullptr || len == 0) return kal_err_invalid;
    for (kal_uintptr i = 0; i < len; ++i) if (name[i] == '/' || name[i] == '\\') return kal_err_invalid;
    if ((kal_fs_props(base) & KAL_FS_PROP_LOCAL_ENDPOINT) == 0) return kal_err_not_supported;
    unsigned char bytes[kKeyLength / 2];
    if (const int rc = kal_random_fill(bytes, sizeof bytes); rc != kal_ok) return rc;
    char key[kKeyLength];
    for (kal_uintptr i = 0; i < sizeof bytes; ++i) {
        key[2 * i] = "0123456789abcdef"[bytes[i] >> 4];
        key[2 * i + 1] = "0123456789abcdef"[bytes[i] & 15];
    }
    auto* l = static_cast<listener_state*>(kal_alloc(sizeof(listener_state), alignof(listener_state)));
    if (l == nullptr) return kal_err_no_memory;
    rendezvous_name(key, l->name);
    l->waiting = instance(l->name, true);
    if (l->waiting == INVALID_HANDLE_VALUE) {
        const DWORD e = GetLastError();
        kal_free(l, sizeof(listener_state), alignof(listener_state));
        return okw::translate_win32(e);
    }
    // The name, created where it is not: one that is there is kal_err_exists.
    kal_file f{};
    int rc = kal_fs_open(base, name, len, KAL_OPEN_WRITE | KAL_OPEN_CREATE | KAL_OPEN_EXCLUSIVE, &f);
    if (rc == kal_ok) {
        rc = kal_stream_write(okw_fs_stream(f), key, kKeyLength) == static_cast<kal_intptr>(kKeyLength) ? kal_ok
                                                                                                         : kal_err_io;
        okw_fs_close_file(f);
        if (rc != kal_ok) kal_fs_remove(base, name, len);
    }
    if (rc != kal_ok) {
        CloseHandle(l->waiting);
        kal_free(l, sizeof(listener_state), alignof(listener_state));
        return rc;
    }
    out->h = reinterpret_cast<kal_uintptr>(l);
    return kal_ok;
}

int okw_channel_accept(kal_listener lh, kal_conn* out) {
    auto* l = reinterpret_cast<listener_state*>(lh.h);
    if (l == nullptr || out == nullptr) return kal_err_invalid;
    if (l->waiting == nullptr) return kal_err_io;        // the next instance could not be made
    // A connector that came before this call is connected already; one that came
    // and went is too, and its end reports the close.
    if (!ConnectNamedPipe(l->waiting, nullptr)) {
        const DWORD e = GetLastError();
        if (e != ERROR_PIPE_CONNECTED && e != ERROR_NO_DATA) return okw::translate_win32(e);
    }
    HANDLE accepted = l->waiting;
    // The next, before this one is handed over: while it is made, a connector
    // finds the pipe busy and waits rather than finding no pipe.
    l->waiting = instance(l->name, false);
    if (l->waiting == INVALID_HANDLE_VALUE) l->waiting = nullptr;
    *out = kal_conn{ okw::pack(accepted) };
    if (out->h == 0) {
        CloseHandle(accepted);
        return kal_err_no_memory;
    }
    return kal_ok;
}

int okw_channel_connect_at(kal_dir base, const char* name, kal_uintptr len, kal_conn* out) {
    if (out == nullptr || name == nullptr || len == 0) return kal_err_invalid;
    for (kal_uintptr i = 0; i < len; ++i) if (name[i] == '/' || name[i] == '\\') return kal_err_invalid;
    if ((kal_fs_props(base) & KAL_FS_PROP_LOCAL_ENDPOINT) == 0) return kal_err_not_supported;
    kal_file f{};
    if (const int rc = kal_fs_open(base, name, len, KAL_OPEN_READ, &f); rc != kal_ok)
        return rc == kal_err_not_found ? kal_err_not_found : rc;
    char key[kKeyLength + 1];
    const kal_intptr n = kal_fs_read_at(f, key, sizeof key, 0);
    okw_fs_close_file(f);
    if (n < 0 || !hex_key(key, static_cast<kal_uintptr>(n))) return kal_err_not_found;   // not a channel's name
    wchar_t pipe[96];
    rendezvous_name(key, pipe);
    for (;;) {
        HANDLE h = CreateFileW(pipe, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            DWORD mode = PIPE_READMODE_MESSAGE;
            if (!SetNamedPipeHandleState(h, &mode, nullptr, nullptr)) {
                const DWORD e = GetLastError();
                CloseHandle(h);
                return okw::translate_win32(e);
            }
            *out = kal_conn{ okw::pack(h) };
            if (out->h == 0) {
                CloseHandle(h);
                return kal_err_no_memory;
            }
            return kal_ok;
        }
        const DWORD e = GetLastError();
        if (e == ERROR_FILE_NOT_FOUND) return kal_err_not_found;   // nothing listens: a name left behind
        if (e != ERROR_PIPE_BUSY) return okw::translate_win32(e);
        // Taken by a connector not yet accepted: wait for the next instance.
        if (!WaitNamedPipeW(pipe, NMPWAIT_WAIT_FOREVER) && GetLastError() == ERROR_FILE_NOT_FOUND)
            return kal_err_not_found;
    }
}

void okw_channel_listener_close(kal_listener lh) {
    auto* l = reinterpret_cast<listener_state*>(lh.h);
    if (l == nullptr) return;
    if (l->waiting != nullptr) CloseHandle(l->waiting);
    kal_free(l, sizeof(listener_state), alignof(listener_state));
}

}  // extern "C"
