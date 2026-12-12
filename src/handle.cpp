// The operations every handle has (openkal 0.27): its release and its stream, dispatched on its kind
// to the unit of the interface the kind belongs to. A connection and a listener are dispatched on their shape
// too: a message shape is a pipe, a stream a socket (internal.h).
#include "win.h"
#include "internal.h"

extern "C" {

void kal_close(kal_handle h) {
    const kal_uintptr word = okw::conn_word(h.h);
    switch (h.kind) {
        case KAL_KIND_DIR:          okw_fs_close_dir(kal_dir{ h.h }); return;
        case KAL_KIND_FILE:         okw_fs_close_file(kal_file{ h.h }); return;
        case KAL_KIND_CONN:
            if (okw::message_conn(h.h)) okw_channel_close(kal_conn{ word });
            else okw_net_close(kal_conn{ word });
            return;
        case KAL_KIND_LISTENER:
            if (okw::message_conn(h.h)) okw_channel_listener_close(kal_listener{ word });
            else okw_net_close_listener(kal_listener{ word });
            return;
        case KAL_KIND_PROCESS:      okw_process_close(kal_process{ h.h }); return;
        case KAL_KIND_JOB:          okw_job_close(kal_job{ h.h }); return;
        case KAL_KIND_SECRET:       okw_secret_close(kal_secret_store{ h.h }); return;
        case KAL_KIND_DATAGRAM:     okw_datagram_close(kal_datagram{ h.h }); return;
        case KAL_KIND_STREAM_OWNED: okw_pipe_close(kal_stream{ h.h }); return;
        default: return;   // a borrowed stream, or a kind this version does not assign
    }
}

kal_stream kal_stream_of(kal_handle h) {
    switch (h.kind) {
        case KAL_KIND_FILE: return okw_fs_stream(kal_file{ h.h });
        case KAL_KIND_CONN:
            return okw::message_conn(h.h) ? okw_channel_stream(kal_conn{ okw::conn_word(h.h) })
                                          : okw_net_stream(kal_conn{ h.h });
        case KAL_KIND_STREAM:
        case KAL_KIND_STREAM_OWNED: return kal_stream{ h.h };
        default: return kal_stream{ ~kal_uintptr{0} };   // every operation on it is invalid
    }
}

}  // extern "C"
