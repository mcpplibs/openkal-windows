// What one unit of this implementation defines for another: the operations each interface's unit
// implements for one kind of resource, which the general operations of openkal 0.27 --- kal_close,
// kal_stream_of, kal_props, and openkal.link --- dispatch to. None begins with `kal_', so none is part
// of the surface (clause 9).
#pragma once
#include "win.h"
#include <openkal.h>

namespace okw {

// THE SHAPE OF A LINK IS IN ITS WORD. A message shape here is a message-mode pipe (channel.cpp) and a
// stream a socket; their releases and their listeners differ (a socket's listener is a socket, a
// message listener the rendezvous's structure), and asking the system which one a handle is would cost
// a call on every operation. The word says it: a packed handle's generation is 24 bits above its low
// half (handle.h) and a pointer is below 2^47, so the top position is never part of either. Every
// operation on a link takes the position off before it unpacks the word, and nothing is kept in a
// table (clause 7.1).
inline constexpr okw_uptr kMessageLink = okw_uptr{1} << 63;
inline bool message_link(okw_uptr h) { return (h & kMessageLink) != 0; }
inline okw_uptr link_word(okw_uptr h) { return h & ~kMessageLink; }

}  // namespace okw

extern "C" {

// fs.cpp
void okw_fs_close_dir(kal_dir d);
void okw_fs_close_file(kal_file f);
kal_stream okw_fs_stream(kal_file f);
// process.cpp
void okw_process_close(kal_process p);
void okw_job_close(kal_job j);
void okw_pipe_close(kal_stream s);
// secret.cpp, datagram.cpp
void okw_secret_close(kal_secret_store s);
void okw_datagram_close(kal_datagram d);

// net.cpp: the stream shape
int okw_net_connect(const kal_endpoint* to, kal_link* out);
int okw_net_listen(const kal_endpoint* local, kal_listener* out);
int okw_net_accept(kal_listener l, kal_link* out);
int okw_net_listen_at(kal_dir base, const char* name, kal_uintptr len, kal_listener* out);
int okw_net_connect_at(kal_dir base, const char* name, kal_uintptr len, kal_link* out);
kal_stream okw_net_stream(kal_link c);
int okw_net_peer(kal_link c, kal_endpoint* out);
int okw_net_local(kal_link c, kal_endpoint* out);
int okw_net_listener_local(kal_listener l, kal_endpoint* out);
int okw_net_shutdown(kal_link c, int direction);
void okw_net_close(kal_link c);
void okw_net_close_listener(kal_listener l);

// channel.cpp: the message shapes (this system has no convention for handles beside a stream's bytes). Each takes a word without
// kMessageLink and gives one without it.
int okw_channel_pair(kal_link* a, kal_link* b);
int okw_channel_send(kal_link c, const void* bytes, kal_uintptr len, const kal_handle* handles, kal_uintptr count);
int okw_channel_receive(kal_link c, void* bytes, kal_uintptr room, kal_uintptr* len,
                        kal_handle* handles, kal_uintptr slots, kal_uintptr* count);
void okw_channel_close(kal_link c);
void okw_channel_listener_close(kal_listener l);
kal_stream okw_channel_stream(kal_link c);
int okw_channel_limits(kal_uintptr* bytes, kal_uintptr* handles);
int okw_channel_adopt(kal_stream s, kal_link* out);
int okw_channel_listen_at(kal_dir base, const char* name, kal_uintptr len, kal_listener* out);
int okw_channel_accept(kal_listener l, kal_link* out);
int okw_channel_connect_at(kal_dir base, const char* name, kal_uintptr len, kal_link* out);

// Each interface's properties (kal_props).
kal_uintptr okw_random_props(void);
kal_uintptr okw_time_props(void);
kal_uintptr okw_process_props(void);
kal_uintptr okw_task_props(void);
kal_uintptr okw_exec_props(void);
kal_uintptr okw_region_props(void);
kal_uintptr okw_prof_props(void);
kal_uintptr okw_debug_props(void);
kal_uintptr okw_datagram_props(void);
kal_uintptr okw_net_props(void);

}
