#include "win.h"
#include "internal.h"
#include "endpoint.h"
#include <openkal/timeout.h>
#include <openkal/process.h>

namespace okw { void* process_handle(kal_process p); }

// openkal.timeout on this system.
//
// THE BOUND IS APPLIED BEFORE THE OPERATION AND NOT DURING IT, which is what
// clause 6.3 leaves an implementation able to do: `WSAPoll' reports whether a
// socket would transfer without blocking, so a bounded read is a bounded wait
// for readiness followed by the ordinary read.
//
// AND NO SINGLE CALL ANSWERS FOR EVERY RESOURCE HERE, WHICH IS THE ONE
// PLACE THIS SYSTEM DIFFERS FROM THE OTHER TWO IN KIND RATHER THAN IN SPELLING.
//
// There, one call answers for every descriptor. Here a socket, a pipe and a
// file are different kinds of object: `WSAPoll' takes only the first, a pipe is
// asked with `PeekNamedPipe', and a file is always ready because a read from
// one does not wait. Three enquiries, one per kind, chosen by asking what the
// handle is.
//
// AND THE PIPE IS NOT OPTIONAL. `openkal.process' makes a channel out of a
// pipe here, so a C library above this implementation reaches `poll' and
// `select' upon one --- and a `select' that reported `kal_err_not_supported'
// for a pipe would make every program that waits on a subprocess's output stop.
// Measured: openkal-musl's own network probe, on the row that builds for this
// system, reported `select reports the read end ready (errno=38)'.
//
// A SOCKET ALSO REPORTS `FILE_TYPE_PIPE', so the socket enquiry is made
// FIRST and the file type only decides what a non-socket is.
//
// ⇒ What remains unbounded is a character device --- a console --- and
// `kal_err_not_supported' is what this interface states for a resource an
// implementation does not cover: "AN IMPLEMENTATION MAY PROVIDE THIS FOR SOME
// OF ITS RESOURCES AND NOT OTHERS, and reports kal_err_not_supported for the
// rest. That is not the defect clause 6.4 describes."

namespace {

// A duration of zero denotes no bound, which is the convention kal_task_wait
// establishes. `WSAPoll' expresses that with a negative number.
//
// A BOUND SHORTER THAN A MILLISECOND ROUNDS UP TO ONE AND NOT DOWN TO NONE.
// Rounding down would turn a wait into a poll, and the header is explicit: a
// caller that asks for less is not refused and does not get less.
int bound_ms(kal_u64 ns) {
    if (ns == 0) return -1;
    kal_u64 ms = ns / 1000000ull;
    if (ms == 0) ms = 1;
    if (ms > 0x7fffffffull) ms = 0x7fffffffull;
    return static_cast<int>(ms);
}

// Whether this word names a socket, which is the first question because a
// socket also reports `FILE_TYPE_PIPE'.
//
// THE TEST IS THAT `getsockname' SUCCEEDS, AND NOT THAT IT FAILED FOR SOME
// PARTICULAR REASON. The first form of this function read "it is a socket
// unless the failure was WSAENOTSOCK", which makes the answer depend on which
// error a system chooses for a handle that is not one --- and Wine does not
// choose the same one. Every socket this implementation hands out has been
// connected, bound or accepted, so `getsockname' succeeds upon all of them;
// anything it cannot answer for is treated as not a socket, and the file type
// then decides.
bool is_socket(SOCKET s) {
    auto* n = okw::net_or_null();
    if (n == nullptr) return false;
    ksockaddr_storage ss{};
    int len = static_cast<int>(sizeof ss);
    return n->sockname(s, &ss, &len) == 0;
}

enum class shape { socket, pipe, ready, none };

shape shape_of(SOCKET raw) {
    if (is_socket(raw)) return shape::socket;
    switch (GetFileType(reinterpret_cast<HANDLE>(raw))) {
        case FILE_TYPE_PIPE: return shape::pipe;
        case FILE_TYPE_DISK: return shape::ready;   // a read from a file does not wait
        default:             return shape::none;    // a console, or nothing at all
    }
}

// Waits for one socket. Reports kal_ok when it is ready, kal_err_again when the
// bound expired, and a translated error otherwise.
int await(SOCKET s, short events, kal_u64 ns) {
    auto* n = okw::net_or_null();
    if (n == nullptr) return kal_err_not_supported;
    WSAPOLLFD_ p{ s, events, 0 };
    const int r = n->poll(&p, 1, bound_ms(ns));
    // THE REAL ERROR IS KEPT HERE AND NARROWED IN `await_stream'. This
    // function is reached with a socket this implementation made --- from
    // `kal_timeout_accept' and `kal_timeout_recv_from', where the resource is
    // known --- so a failure carries information a caller can act upon. It is
    // reached with a caller's stream through `await_stream', where the resource
    // is not known, and that is where the answer is narrowed to the set the
    // interface defines.
    if (r < 0) return okw::last_socket_error();
    if (r == 0) return kal_err_again;   // the bound expired
    // A socket reported as failed or hung up is ready in the sense that the
    // operation which follows will not wait: it will report what happened.
    return kal_ok;
}

// Waits for a pipe to have bytes, without taking them.
//
// `PeekNamedPipe' IS THE ONE NON-DESTRUCTIVE READINESS ENQUIRY IN THIS WHOLE
// ECOSYSTEM, and it is why this implementation needs no read-ahead where the
// port above it does. It reports how many bytes are there and takes none.
//
// A CLOSED WRITING END IS READY AND NOT AN ERROR. The call then fails with
// `ERROR_BROKEN_PIPE', and a read that follows reports the end of input without
// waiting --- which is what readiness asserts. Reporting the failure here would
// make a program that reads until end-of-input wait for ever instead.
//
// THE BOUND IS MEASURED, NOT COUNTED (0.13.3). The loop counted its sleeps as
// milliseconds, and `Sleep(1)' sleeps until the next tick of the system's timer
// --- 15.6 ms by default --- so a 100 ms bound waited about a second and a
// half. Measured through mcpplibs.os: a program whose bounded read of 100 ms
// should have expired received input written 400 ms after it began. The time
// passed is read from the performance counter.
int await_pipe(HANDLE h, kal_u64 ns) {
    const int ms = bound_ms(ns);
    LARGE_INTEGER frequency{}, started{};
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&started);
    auto waited_ms = [&]() -> kal_u64 {
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        if (frequency.QuadPart <= 0) return static_cast<kal_u64>(ms);
        return static_cast<kal_u64>(now.QuadPart - started.QuadPart) * 1000u
             / static_cast<kal_u64>(frequency.QuadPart);
    };
    for (;;) {
        DWORD available = 0;
        if (!PeekNamedPipe(h, nullptr, 0, nullptr, &available, nullptr)) {
            const DWORD e = GetLastError();
            if (e == ERROR_BROKEN_PIPE || e == ERROR_PIPE_NOT_CONNECTED) return kal_ok;
            // A FAILURE OF THE ENQUIRY IS NOT AN ERROR OF THE TRANSFER, and
            // reporting it as one would put this operation's answer outside the
            // set the interface defines for it. What this call could not do is
            // BOUND the operation; the transfer that follows reports whatever
            // is wrong with the resource, in the words it already uses.
            return kal_err_not_supported;
        }
        if (available > 0) return kal_ok;
        if (ms == 0) return kal_err_again;
        if (ms > 0 && waited_ms() >= static_cast<kal_u64>(ms)) return kal_err_again;
        // The interval this interface reports as its granularity, so the cost of
        // the loop is the number already stated rather than a second one.
        Sleep(1);
    }
}

// EVERY PATH OUT OF THIS FUNCTION IS ONE OF THREE: kal_ok, kal_err_again,
// kal_err_not_supported.
//
// That is the set `openkal.timeout' defines for the WAIT it adds, and keeping
// to it is what makes a bounded operation distinguishable from an ordinary one.
// An error belonging to the RESOURCE --- an invalid handle, a reset connection
// --- is the transfer's to report, and the transfer follows this call.
//
// MEASURED TWICE, BOTH TIMES AS THE SAME SHAPE. An earlier form returned
// `kal_err_invalid' for a handle of zero; a later one returned whatever
// `PeekNamedPipe' or `WSAPoll' had failed with. The conformance suite reported
// both as "a bounded read reports success, an expiry, or a refusal" not
// holding, and the second time only under Wine --- which is to say, only where
// the system chose a different error for the same condition.
int await_stream(kal_stream s, short events, kal_u64 ns) {
    // ONE REASON TO REFUSE, AND NOT TWO. An earlier form answered a null or
    // invalid handle with `kal_err_invalid' and everything else with
    // `kal_err_not_supported', and the conformance suite reported both bounded
    // reads of the standard input as not holding: a run whose standard input is
    // not attached has a handle of zero, and the suite's list of admissible
    // answers is the interface's --- success, an expiry, or a refusal.
    //
    // The early return was answering a DIFFERENT QUESTION. "Is this handle
    // valid" is what the unbounded operation answers; what this interface
    // answers is whether this implementation can bound an operation upon this
    // resource.
    const SOCKET raw = static_cast<SOCKET>(s.h);
    switch (shape_of(raw)) {
        case shape::socket: {
            const int r = await(raw, events, ns);
            // Narrowed here and not in `await': see the note there.
            return (r == kal_ok || r == kal_err_again) ? r : kal_err_not_supported;
        }
        case shape::pipe:
            // Writability is not enquired of: this system has no call that
            // reports whether a pipe would accept bytes without blocking, and a
            // write to one completes or reports. openkal-musl's okm_poll.c
            // records the same answer for the same reason.
            if (events == POLLWRNORM_) return kal_ok;
            return await_pipe(reinterpret_cast<HANDLE>(raw), ns);
        case shape::ready:  return kal_ok;
        case shape::none:   return kal_err_not_supported;
    }
    return kal_err_not_supported;
}

}  // namespace

extern "C" {

kal_intptr kal_timeout_read(kal_stream s, void* buf, kal_uintptr len, kal_u64 ns) {
    // A transfer of zero bytes does not wait and is not bounded. Waiting first
    // would turn a call that always succeeds into one that can expire.
    if (len == 0) return 0;
    // A socket whose read direction this program ended is at its end, at
    // once: the system reports no readiness for it (src/net.cpp).
    if (shape_of(static_cast<SOCKET>(s.h)) == shape::socket && okw::read_ended(static_cast<SOCKET>(s.h)))
        return 0;

    if (const int rc = await_stream(s, POLLRDNORM_, ns); rc != kal_ok)
        return -rc;
    return kal_stream_read(s, buf, len);
}

kal_intptr kal_timeout_write(kal_stream s, const void* buf, kal_uintptr len, kal_u64 ns) {
    if (len == 0) return 0;

    if (const int rc = await_stream(s, POLLWRNORM_, ns); rc != kal_ok)
        return -rc;
    return kal_stream_write(s, buf, len);
}

int kal_timeout_accept(kal_listener l, kal_u64 ns, kal_link* out) {
    if (out == nullptr) return kal_err_invalid;
    if (okw::message_link(l.h)) return kal_err_not_supported;   // a pipe's rendezvous is waited on whole
    const SOCKET s = okw::unpack_socket(l.h);
    if (s == INVALID_SOCKET) return kal_err_invalid;

    if (const int rc = await(s, POLLRDNORM_, ns); rc != kal_ok) return rc;
    return okw_net_accept(l, out);
}

kal_intptr kal_timeout_recv_from(kal_datagram d, void* buf, kal_uintptr len,
                                 kal_endpoint* from, kal_u64 ns) {
    const SOCKET s = okw::unpack_socket(d.h);
    if (s == INVALID_SOCKET) return -kal_err_invalid;

    if (const int rc = await(s, POLLRDNORM_, ns); rc != kal_ok) return -rc;
    return kal_datagram_recv_from(d, buf, len, from);
}

int kal_timeout_wait_process(kal_process p, kal_u64 ns, int* status, int* terminated) {
    // THE WORD'S KIND DECIDES WHAT IT NAMES (0.13.2). A program started with a
    // bound lifetime is named by its record, and reading the word as a handle
    // waited upon nothing: every bounded wait for such a program failed, so a
    // caller bounding it waited without a bound or not at all.
    void* h = okw::process_handle(p);
    if (h == nullptr) return kal_err_invalid;

    // THE ONE OPERATION OF THIS INTERFACE THIS SYSTEM PROVIDES DIRECTLY. The
    // other two poll a child in a loop because neither has a bounded wait for
    // one; here waiting upon an object with a bound IS the primitive, and the
    // bound is stated in the same milliseconds `WSAPoll' takes.
    const DWORD r = WaitForSingleObject(h, ns == 0 ? INFINITE
                                                   : static_cast<DWORD>(bound_ms(ns)));
    if (r == WAIT_TIMEOUT_) return kal_err_again;
    if (r != WAIT_OBJECT_0) return okw::translate_win32(GetLastError());

    // The program has ended, and what it ended with is read as an unbounded
    // wait reads it (process.cpp), so that the two report one program alike:
    // until 0.19.0 this one called every end a returned number, where the
    // other told the numbers this system gives a program it ended apart.
    return kal_process_wait(p, status, terminated);
}

// The bound this system distinguishes. Both `WSAPoll' and the wait upon an
// object state theirs in milliseconds, and there is no call here that takes
// less --- so a millisecond is what an implementation can honestly report.
kal_u64 kal_timeout_granularity(void) { return 1000000u; }

}  // extern "C"
