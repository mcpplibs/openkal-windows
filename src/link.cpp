// openkal.link (openkal 0.27, clause 7.22), as this system does it.
//
// A STREAM IS A SOCKET, A MESSAGE A PIPE. A stream is Winsock TCP, or a local stream socket at a name
// (net.cpp); a message shape is a message-mode pipe pair whose handles the receiver duplicates out of
// the sender (channel.cpp, the channel of 0.23.5). The word of a message-shaped link or listener carries
// internal.h's kMessageLink, taken off before the unit of the shape is called. No program of this system
// carries handles beside a stream's bytes, so the shape KAL_LINK_HANDLES alone is not provided.
#include "win.h"
#include "handle.h"
#include "endpoint.h"
#include "internal.h"

namespace {

bool message_shape(kal_uintptr shape) { return (shape & KAL_LINK_MESSAGE) != 0; }
bool known_shape(kal_uintptr shape) { return (shape & ~(KAL_LINK_MESSAGE | KAL_LINK_HANDLES)) == 0; }
bool provided(kal_uintptr shape) { return message_shape(shape) || shape == 0; }

// Exactly one of a name and an endpoint.
int place_kind(const kal_place* at) {
    if (at == nullptr || at->size < sizeof(kal_place)) return -1;
    const bool name = at->name != nullptr || at->len != 0;
    const bool address = at->endpoint != nullptr;
    if (name == address) return -1;
    return name ? 0 : 1;
}

int marked(int e, kal_uintptr& h) {
    if (e == kal_ok) h |= okw::kMessageLink;
    return e;
}

// A pair of connected streams: two sockets over the loopback, which is what this system offers in place
// of a pair of local sockets. The listener is released once the second end is accepted.
int stream_pair(kal_link* a, kal_link* b) {
    kal_endpoint any{};
    any.addr[0] = 127; any.addr[3] = 1; any.addr_len = 4;
    kal_listener l{};
    if (const int e = okw_net_listen(&any, &l); e != kal_ok) return e;
    kal_endpoint at{};
    int e = okw_net_listener_local(l, &at);
    if (e == kal_ok) e = okw_net_connect(&at, a);
    if (e == kal_ok) {
        e = okw_net_accept(l, b);
        if (e != kal_ok) okw_net_close(*a);
    }
    okw_net_close_listener(l);
    return e;
}

}  // namespace

extern "C" {

int kal_link_pair(kal_uintptr shape, kal_link* a, kal_link* b) {
    if (!known_shape(shape) || a == nullptr || b == nullptr) return kal_err_invalid;
    if (!provided(shape)) return kal_err_not_supported;
    if (!message_shape(shape)) return stream_pair(a, b);
    const int e = okw_channel_pair(a, b);
    if (e == kal_ok) { a->h |= okw::kMessageLink; b->h |= okw::kMessageLink; }
    return e;
}

int kal_link_listen(kal_uintptr shape, const kal_place* at, kal_listener* out) {
    if (!known_shape(shape) || out == nullptr) return kal_err_invalid;
    if (!provided(shape)) return kal_err_not_supported;
    switch (place_kind(at)) {
        case 0: return message_shape(shape) ? marked(okw_channel_listen_at(at->dir, at->name, at->len, out), out->h)
                                            : okw_net_listen_at(at->dir, at->name, at->len, out);
        case 1: return shape == 0 ? okw_net_listen(at->endpoint, out) : kal_err_not_supported;
        default: return kal_err_invalid;
    }
}

int kal_link_accept(kal_listener l, kal_link* out) {
    if (out == nullptr) return kal_err_invalid;
    if (okw::message_link(l.h)) return marked(okw_channel_accept(kal_listener{ okw::link_word(l.h) }, out), out->h);
    return okw_net_accept(l, out);
}

int kal_link_connect(kal_uintptr shape, const kal_place* at, kal_link* out) {
    if (!known_shape(shape) || out == nullptr) return kal_err_invalid;
    if (!provided(shape)) return kal_err_not_supported;
    switch (place_kind(at)) {
        case 0: return message_shape(shape) ? marked(okw_channel_connect_at(at->dir, at->name, at->len, out), out->h)
                                            : okw_net_connect_at(at->dir, at->name, at->len, out);
        case 1: return shape == 0 ? okw_net_connect(at->endpoint, out) : kal_err_not_supported;
        default: return kal_err_invalid;
    }
}

int kal_link_adopt(kal_stream s, kal_uintptr shape, kal_link* out) {
    if (!known_shape(shape) || out == nullptr) return kal_err_invalid;
    if (!provided(shape)) return kal_err_not_supported;
    if (message_shape(shape)) return marked(okw_channel_adopt(s, out), out->h);
    // A stream taken as the link it is: a socket this program was given.
    if (s.h == 0 || GetFileType(reinterpret_cast<HANDLE>(s.h)) != FILE_TYPE_PIPE) return kal_err_invalid;
    out->h = okw::pack(reinterpret_cast<HANDLE>(s.h));
    return out->h == 0 ? kal_err_invalid : kal_ok;
}

int kal_link_send(kal_link l, const kal_message* m, kal_uintptr* sent) {
    if (m == nullptr || sent == nullptr || m->size < sizeof(kal_message)) return kal_err_invalid;
    if (okw::message_link(l.h)) {
        const int e = okw_channel_send(kal_link{ okw::link_word(l.h) }, m->bytes, m->len, m->handles, m->count);
        *sent = e == kal_ok ? m->len : 0;
        return e;
    }
    if (m->count != 0) return kal_err_not_supported;   // no handles beside a stream's bytes here
    const kal_intptr n = kal_stream_write(okw_net_stream(l), m->bytes, m->len);
    if (n < 0) { *sent = 0; return static_cast<int>(-n); }
    *sent = static_cast<kal_uintptr>(n);
    return kal_ok;
}

int kal_link_receive(kal_link l, kal_message* m) {
    if (m == nullptr || m->size < sizeof(kal_message)) return kal_err_invalid;
    kal_uintptr got = 0, count = 0;
    int e;
    if (okw::message_link(l.h)) {
        e = okw_channel_receive(kal_link{ okw::link_word(l.h) }, m->bytes, m->len, &got, m->handles, m->count, &count);
    } else {
        const kal_intptr n = kal_stream_read(okw_net_stream(l), m->bytes, m->len);
        e = n < 0 ? static_cast<int>(-n) : kal_ok;
        got = n < 0 ? 0 : static_cast<kal_uintptr>(n);
    }
    if (e == kal_ok || e == kal_err_no_space) {
        m->len = got;
        m->count = count;
    }
    return e;
}

int kal_link_shutdown(kal_link l, int direction) {
    if (okw::message_link(l.h)) return kal_err_not_supported;   // a pipe ends whole
    return okw_net_shutdown(l, direction);
}

int kal_link_endpoint(kal_handle h, int which, kal_endpoint* out) {
    if (out == nullptr) return kal_err_invalid;
    if (okw::message_link(h.h)) return kal_err_not_supported;   // a pipe has no address
    if (h.kind == KAL_KIND_LINK) {
        if (which == KAL_LINK_PEER) return okw_net_peer(kal_link{ h.h }, out);
        if (which == KAL_LINK_LOCAL) return okw_net_local(kal_link{ h.h }, out);
        return kal_err_invalid;
    }
    if (h.kind == KAL_KIND_LISTENER && which == KAL_LINK_LOCAL) return okw_net_listener_local(kal_listener{ h.h }, out);
    return kal_err_invalid;
}

int kal_link_limits(kal_uintptr shape, kal_uintptr* bytes, kal_uintptr* handles) {
    if (!known_shape(shape) || bytes == nullptr || handles == nullptr) return kal_err_invalid;
    if (!provided(shape)) return kal_err_not_supported;
    if (message_shape(shape)) {
        const int e = okw_channel_limits(bytes, handles);
        if (e == kal_ok && (shape & KAL_LINK_HANDLES) == 0) *handles = 0;
        return e;
    }
    *bytes = ~kal_uintptr{0};
    *handles = 0;
    return kal_ok;
}

}  // extern "C"
