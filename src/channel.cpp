// openkal.channel (openkal 0.26.3, clause 7.22), as this system does it.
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
#include "handle.h"
#include "endpoint.h"
#include <openkal/channel.h>
#include <openkal/memory.h>
#include <openkal/net.h>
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
HANDLE handle_of(const kal_carried& c) {
    switch (c.kind) {
        case KAL_CARRY_STREAM:  return reinterpret_cast<HANDLE>(c.h);   // a stream is the handle itself
        case KAL_CARRY_DIR:
        case KAL_CARRY_FILE:    return static_cast<HANDLE>(okw::unpack(c.h));
        case KAL_CARRY_CHANNEL: {
            HANDLE h = static_cast<HANDLE>(okw::unpack(c.h));
            return is_channel(h) ? h : nullptr;
        }
        default:                return nullptr;
    }
}

kal_uintptr word_of(kal_uintptr kind, HANDLE h) {
    return kind == KAL_CARRY_STREAM ? reinterpret_cast<kal_uintptr>(h) : okw::pack(h);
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

int kal_channel_pair(kal_channel* a, kal_channel* b) {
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
    *a = kal_channel{ okw::pack(server) };
    *b = kal_channel{ okw::pack(client) };
    return kal_ok;
}

int kal_channel_send(kal_channel c, const void* bytes, kal_uintptr len,
                     const kal_carried* handles, kal_uintptr count) {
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

int kal_channel_receive(kal_channel c, void* bytes, kal_uintptr room, kal_uintptr* len,
                        kal_carried* handles, kal_uintptr slots, kal_uintptr* count) {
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
                CloseHandle(handles[k].kind == KAL_CARRY_STREAM ? reinterpret_cast<HANDLE>(handles[k].h)
                                                                : static_cast<HANDLE>(okw::unpack(handles[k].h)));
            break;
        }
        handles[i] = kal_carried{ kind, word_of(kind, mine) };
    }
    CloseHandle(sender);
    return rc;
}

void kal_channel_close(kal_channel c) {
    HANDLE pipe = static_cast<HANDLE>(okw::unpack(c.h));
    if (!pipe) return;
    okw::retire(c.h);
    CloseHandle(pipe);
}

int kal_channel_limits(kal_uintptr* bytes, kal_uintptr* handles) {
    if (bytes == nullptr || handles == nullptr) return kal_err_invalid;
    *bytes = kMaxBytes;
    *handles = kMaxHandles;
    return kal_ok;
}

kal_stream kal_channel_stream(kal_channel c) {
    return kal_stream{ reinterpret_cast<kal_uintptr>(okw::unpack(c.h)) };
}

int kal_channel_adopt(kal_stream s, kal_channel* out) {
    if (out == nullptr) return kal_err_invalid;
    HANDLE h = reinterpret_cast<HANDLE>(s.h);
    if (!is_channel(h)) return kal_err_invalid;
    *out = kal_channel{ okw::pack(h) };
    return kal_ok;
}

// A CHANNEL REACHED BY A NAME. A local socket here carries no handle, so the
// name is a rendezvous of `kal_net_listen_at''s (net.cpp) over which the
// connector conveys one end of a pair it made, by the rule a message's handles
// follow: it keeps that end, and the acceptor takes it out with
// DUPLICATE_CLOSE_SOURCE. The connector is named by what the socket reports of
// its peer (SIO_AF_UNIX_GETPEERPID), never by what it says, and the acceptor
// checks that the process it opened was created when the connector says it was
// --- a number the system gave to another process since is refused, and nothing
// of that process is touched. The connector's end of the pair is its channel at
// once, so it may send before it is accepted.
//
//     <handle: u64> <the connector's creation time: u64>

}  // extern "C"

namespace {

constexpr DWORD kSioAfUnixGetPeerPid = 0x58000100;   // _WSAIOR(IOC_VENDOR, 256)

kal_u64 created(HANDLE process) {
    FILETIME c{}, e{}, k{}, u{};
    if (!GetProcessTimes(process, &c, &e, &k, &u)) return 0;
    return (static_cast<kal_u64>(c.dwHighDateTime) << 32) | c.dwLowDateTime;
}

bool exactly(kal_stream s, void* buf, kal_uintptr n, bool write) {
    auto* p = static_cast<unsigned char*>(buf);
    kal_uintptr done = 0;
    while (done < n) {
        const kal_intptr r = write ? kal_stream_write(s, p + done, n - done) : kal_stream_read(s, p + done, n - done);
        if (r <= 0) return false;
        done += static_cast<kal_uintptr>(r);
    }
    return true;
}

}  // namespace

extern "C" {

int kal_channel_listen_at(kal_dir base, const char* name, kal_uintptr len, kal_channel_listener* out) {
    if (out == nullptr) return kal_err_invalid;
    kal_net_listener l{};
    const int rc = kal_net_listen_at(base, name, len, &l);
    if (rc == kal_ok) out->h = l.h;
    return rc;
}

int kal_channel_accept(kal_channel_listener l, kal_channel* out) {
    if (out == nullptr) return kal_err_invalid;
    auto* n = okw::net_or_null();
    if (n == nullptr) return kal_err_io;
    kal_net_conn conn{};
    if (const int rc = kal_net_accept(kal_net_listener{ l.h }, &conn); rc != kal_ok) return rc;
    // A connector that said nothing usable is this call's error; the listener
    // stays, and the next call accepts the next connector.
    unsigned char said[16];
    DWORD pid = 0, got = 0;
    const bool heard = exactly(kal_net_stream(conn), said, sizeof said, false);
    const bool named = n->ioctl(okw::unpack_socket(conn.h), kSioAfUnixGetPeerPid, nullptr, 0, &pid, sizeof pid,
                                &got, nullptr, nullptr) == 0 && got == sizeof pid && pid != 0;
    const int wsa = named ? 0 : (n->last_error ? n->last_error() : 0);
    kal_net_close(conn);
    if (!heard) return kal_err_io;
    if (!named) return wsa != 0 ? okw::translate_win32(static_cast<DWORD>(wsa)) : kal_err_io;
    HANDLE connector = OpenProcess(PROCESS_DUP_HANDLE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (connector == nullptr) return okw::translate_win32(GetLastError());
    if (created(connector) != get_u64(said + 8)) {
        CloseHandle(connector);
        return kal_err_not_found;   // the number names another process now: the connector has ended
    }
    HANDLE mine = nullptr;
    const bool taken = DuplicateHandle(connector, reinterpret_cast<HANDLE>(get_u64(said)), GetCurrentProcess(), &mine,
                                       0, FALSE, DUPLICATE_SAME_ACCESS | DUPLICATE_CLOSE_SOURCE);
    const DWORD e = taken ? 0 : GetLastError();
    CloseHandle(connector);
    if (!taken) return okw::translate_win32(e);
    if (!is_channel(mine)) {
        CloseHandle(mine);
        return kal_err_invalid;
    }
    *out = kal_channel{ okw::pack(mine) };
    return kal_ok;
}

int kal_channel_connect_at(kal_dir base, const char* name, kal_uintptr len, kal_channel* out) {
    if (out == nullptr) return kal_err_invalid;
    kal_net_conn conn{};
    if (const int rc = kal_net_connect_at(base, name, len, &conn); rc != kal_ok) return rc;
    kal_channel mine{}, theirs{};
    if (const int rc = kal_channel_pair(&mine, &theirs); rc != kal_ok) {
        kal_net_close(conn);
        return rc;
    }
    unsigned char say[16];
    put_u64(say, reinterpret_cast<kal_u64>(okw::unpack(theirs.h)));
    put_u64(say + 8, created(GetCurrentProcess()));
    const bool said = exactly(kal_net_stream(conn), say, sizeof say, true);
    kal_net_close(conn);
    if (!said) {
        kal_channel_close(theirs);
        kal_channel_close(mine);
        return kal_err_io;
    }
    // `theirs' stays open here, without its word, until the acceptor takes it out.
    okw::retire(theirs.h);
    *out = mine;
    return kal_ok;
}

void kal_channel_listener_close(kal_channel_listener l) { kal_net_close_listener(kal_net_listener{ l.h }); }

}  // extern "C"
