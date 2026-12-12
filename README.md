# openkal-windows

An implementation of [openkal](https://github.com/mcpplibs/openkal) for Windows.

```toml
[dependencies]
openkal = "0.27.0"

[target.'cfg(windows)'.dependencies]
openkal-windows = "0.24.0"
```

Its purpose is as much to test the specification as to be used. openkal was
drawn against systems that share an ancestry; a third implementation on a system
that shares none of it is what turns "this interface is not Unix's shape" from a
claim into an observation.


## What 0.24.0 changes (openkal 0.27)

openkal 0.27 converges the surface (its `docs/model.md` is the model, `docs/migration/0.27.md` the
names), and this implementation follows it; nothing behaves differently.

- **One release and one stream view** (`src/handle.cpp`): `kal_close` and `kal_stream_of` dispatch on
  the handle's kind, and a connection or listener on its shape. An owned stream (`KAL_KIND_STREAM_OWNED`) is a
  pipe's end or a stream received.
- **One enquiry of properties** (`src/version.cpp`): `kal_props(KAL_IFACE_*)`.
- **`openkal.conn`** (`src/conn.cpp`). A stream is a Winsock socket --- TCP, or a local stream socket at
  a name --- and a pair of streams two sockets over the loopback; a message shape is 0.23.5's
  message-mode pipe pair. A message-shaped connection's word carries the top position, which neither a packed
  handle nor a pointer uses (`src/internal.h`); nothing is kept in a table. No program of this system
  carries handles beside a stream's bytes, so `KAL_CONN_PROP_STREAM_HANDLES` is withheld and that shape
  refused; a pipe ends whole, so a message connection is not half-closed.
- **A file with no name** (`KAL_OPEN_ANONYMOUS`): a temporary file this system removes with its last
  handle, opened sharing nothing, so no other program opens it by its name. A section the paging file
  backs would need its length before `kal_fs_truncate` gives one.
- **The pipe** is `kal_process_pipe`, and `KAL_PROCESS_PROP_PIPE`.

The sections below use the names of the openkal each version was written against.

## What 0.23.6 adds (openkal 0.26.4)

`KAL_TERM_PASS_OUTPUT`, on a console's output handle: a line feed written moves down and does
not return to the line's start (`DISABLE_NEWLINE_AUTO_RETURN`), which this console does only
while it interprets sequences, so the position is reported only together with
`KAL_TERM_SEQUENCES`; a console that refuses the bit reads back as clear. A session that relays
the terminal its command runs on needs it.

## What 0.23.5 adds (openkal 0.26.3)

**A unit in the terminal's foreground.** A console has no foreground group: every
program attached to it reads and writes it. `KAL_SPAWN_FOREGROUND` therefore asks for
nothing here but the unit it needs, and `kal_process_job_foreground` answers only
whether it was given a console (clause 7.20). **A program without a controlling
terminal.** `KAL_SPAWN_NO_TERMINAL` starts the program detached from the console
(`DETACHED_PROCESS`); a console handle among its streams, a foreground beside it and a
unit that exists are refused, as on every system (clause 7.21).

**A channel that carries handles** (`openkal.channel`, clause 7.22). A pair of
message-mode pipes: a message is one write, read as one message, the header first
and the caller's bytes straight after it. A handle is taken out of the sender rather
than put into the receiver, because a pipe names the process that opened its far end
and that is the opener still after the end was handed to a started program: the
sender keeps a copy of each handle and names itself in the message, and the receiver
duplicates each copy out of it with `DUPLICATE_CLOSE_SOURCE`. A read of no bytes
waits for the next message without taking it, and `PeekNamedPipe` measures it, so a
message that does not fit stays. **`KAL_PROCESS_PROP_UNIT_HELD` is claimed**: a unit
is a job, and no breakaway is ever allowed from one. Observed across a start in
`tests/openkal_0_27.cpp`. **Reached by a name** (`kal_channel_listen_at`,
`kal_channel_accept`, `kal_channel_connect_at`): a message-mode pipe of the
listener's own with a random name, written into the file at the name, so reaching
the directory is what lets a program open it; a connector has its end at once, and
one never accepted reports the close when the listener closes or its program ends.

## What 0.23.4 adds

**`/etc`, a directory this environment supplies among the preopens**
(mcpplibs/openkal#73). A C library above openkal reads what it knows of the network
from files under that name --- musl's resolver `/etc/resolv.conf` and `/etc/hosts`,
a TLS library its roots from `/etc/ssl/cert.pem` --- and this system keeps none of
them there. A program in an ok image therefore asked 127.0.0.1 for every name and
trusted no root: measured on a Windows runner, each request ended after thirty
seconds with no answer, and the same image reached every host within a second once
the files were where it looks.

The directory is `%LOCALAPPDATA%\openkal\etc`, the user's, supplied as `/etc` after
the volumes and `//`, so that no position given before moves. It holds:

| File | Written from |
|---|---|
| `resolv.conf` | the name servers of the interfaces that are up (`GetAdaptersAddresses`), by interface metric, at most three, the IPv4 ones alone where there is one; the machine's DNS suffix and the interfaces' as `search` |
| `hosts` | `drivers\etc\hosts` in the system directory, and `localhost` (`127.0.0.1`, `::1`) where that table does not map it, since this system resolves the name itself |
| `services` | `drivers\etc\services` in the system directory |
| `ssl/cert.pem` | the roots this system trusts for a server's authentication --- the user's trusted roots and the machine's third-party roots, less the disallowed --- in PEM |

The first operation that names something beneath `/etc` brings it up to date, and
so does one five seconds after the last; the roots are exported again when the copy
is a day old, or at once when `ssl/cert.pem` is deleted. A root this system fetches
only when a chain needs it is in the bundle once it has been fetched. A file is
replaced whole, and only when what it would hold differs; a table this system could
not read leaves its copy as it was. A program that never reads `/etc` pays one
opening at inception: iphlpapi and crypt32 are loaded, from the system directory
alone, only when it does. A logon without `LOCALAPPDATA`, or where the directory
cannot be made, has the table of 0.23.3, and a program started with grants has its
grants alone, as before.

The specification is unchanged: it leaves the set of preopens and their names to
the environment (`kal_fs_preopen`). `tests/etc_is_written_from_the_system.cpp`
starts copies of itself with `LOCALAPPDATA` naming a directory of the test's, and
observes the four files, that a second copy rewrites none of them, and that a copy
without the variable has no `/etc`.

## What 0.23.3 adds (openkal 0.26.2)

**`openkal.secret`, through Credential Manager.** A secret is a generic credential
of the user's logon (`CredWriteW`, `CredReadW`, `CredDeleteW`, from advapi32, named
in `port/advapi32.def` for a link without the vendor's libraries), kept on this
machine (`CRED_PERSIST_LOCAL_MACHINE`) and readable by the user's programs, which
is the line openkal draws: the secret is the user's, not the program's. Nothing
shows a dialog.

A credential is identified by its target name alone --- measured on Windows
Server 2022 and 2025: one target written with another user name replaces the
first --- so the target is `<service>:<account>`, the spelling gh's keyring
library writes for the same pair, and the user name is the account. Two pairs
that join to one target are told apart by the user name: the second is
`kal_err_exists` to put and has no secret to get or remove. A blob is at most 2560
bytes (2561 is refused by the system), so a longer secret is `kal_err_no_space`. A
logon that keeps generic credentials only for itself, or not at all
(`CredGetSessionTypes`), has no store this interface opens: `kal_err_not_found`.
`tests/secret_store.cpp` observes the bound, the target, the persistence and the
two pairs; the conformance suite's `secret` section runs against the runner's own
store.

## What 0.23.2 changes

**A started program is named as its starter spelled its directories** (mcpp#1032).
A start named the image's directory and the working directory by the final paths
the system reports for their handles, which are physical: under a substituted
drive a program started through `kal_process_spawn` read its module's name and its
working directory physically, while the same program started directly read them
under the drive its starter used, and an environment that authorises by spelling
refused it. A directory is now named, in order, by the name it was preopened under;
within the working directory, by the working directory's name and the rest of the
path; and otherwise by the final path, as before. A name from the first two is used
only when it opens the same object (volume serial number and file index), so a
directory renamed since it was preopened is named by its final path. No name is
kept for a handle (clause 7.1). `tests/a_started_program_is_named_as_its_starter_spelled_it.cpp`
substitutes a drive and observes both directories.

**A start that states no preference leaves the environment as it was given**
(openkal 0.26.1, clause 7.17). A start removed every `KAL_RESOURCES` variable the
caller gave and wrote this process's own preference where it was not balanced; the
variable is now written only for a start that states a preference. The low memory
priority a starter sets for economy follows the same preference: the one the given
environment carries, so a caller that composes an environment naming economy holds
a program that does not read the preference to it.

## What 0.23.1 corrects

A program for whose arguments and variables there is no memory, or whose command
line the environment cannot divide, ends with that reason on standard error.
Until 0.23.0 it ran with the empty first argument alone and no variable, and was
not told: a program then acted on a vector and an environment it was never given.

## What 0.23 changes (openkal 0.26)

**A unit's reference names its boot and its session** (clause 7.18). A unit is a
named job in the session's namespace, and its reference (`W2`) adds the count of
boots the system's loader keeps and the session. A reference of another boot is
`empty`. A reference of another session, and one whose name the system no longer
keeps --- it drops a job's name with its last handle, whether or not a member
remains --- are refused by `kal_process_job_open` with `kal_err_not_supported`:
neither can be opened however long the caller waits, where both were a name that
is not there. A reference in the earlier form (`W1`) is answered by its name as
before. `KAL_PROCESS_PROP_JOB_OBSERVE` is claimed where the session can be read
and two handles compared. `tests/a_unit_reference_names_its_boot_and_session.cpp`.

**A start is bounded by the system alone** (clause 7.6). A started program read
its arguments and variables into fixed tables --- 256 arguments, 512 variables,
64 KiB of text --- and what did not fit was left out without a report: a program
given two thousand arguments counted 255. Both vectors are measured and held in
allocations of their size. A command line beyond the 32,767 units the system
takes is `kal_err_no_space`, as before.

## What 0.22.2 corrects

The manifest declares `openkal = "^0.25.0"`. An implementation written against a
patch release of the specification conforms to every later patch of that minor
version (openkal clause 8); with an exact version, a consumer that names openkal
0.25.1 could not resolve with this implementation.

## What 0.22.1 corrects

**A handle is retired before its value is closed.** A connection, a listener and a
datagram socket were closed first and retired second. The system gives a closed
value to the next handle made in any context, so a file opened by another context
between the two took the value with the generation the socket's handle still had,
and the retire then made the file's handle stale: its stream was no stream and its
reads returned nothing of the file (openkal-linux#53; this implementation has the
same construction). The three releases retire and then close, as a file's and a
directory's do. A generation is read and advanced through the atomic operations.

## What 0.22 corrects

**A node has one identity, however it was reached.** The identity `kal_fs_info`
and `kal_fs_file_info` report is the volume's serial number and the file's index.
A handle's volume is asked `FileFsVolumeInformation`, whose serial number is 32
bits; a name, where the system has Windows 11 24H2's `FileStatBasicInformation`,
was answered with that record's serial number, the 64 bits the file system keeps.
On builds 26100 and later a file that was open and the same file asked about by
name were therefore two nodes, and a program that keys a table of files by
identity held one file twice. The handle's word is the identity's, as it is on
every earlier system and in a listing; the record's word is translated to it
through what is learned by opening one node of each volume, so an enquiry by
name stays one request after the first of a volume. Nothing is assumed about how
the two numbers relate. (Found as mcpp-language-server issue 86: clangd as an ok
image ended in its include analysis on Windows 11 24H2 alone.)

**A closed attenuation gives its place back.** `kal_fs_dir_attenuate` keeps 64
trees for the life of the program. A tree's place was taken by every attenuation
and returned by none, so the 65th was refused with `kal_err_no_memory` however
many had been closed --- a program granting three read-only directories to each
program it starts was refused its 22nd start. A tree that keeps no record gives
its place back when its last handle closes; one that keeps a record holds it
until the program ends, which is when its record is ended. The 64 now bound the
trees held at once.

CI gains a row on `windows-2025` (build 26100), the system the first of these
could be seen on.

## What 0.21 adds (openkal 0.25)

**A second name for a file** (`kal_fs_hard_link`) is the link record of
`NtSetInformationFile`, which has the rename record's layout; the file is opened by
its name without following a final link, as `CreateHardLinkW` opens it.
`KAL_FS_PROP_HARD_LINKS` is claimed where the volume reports
`FILE_SUPPORTS_HARD_LINKS`. A directory is refused with `kal_err_is_directory`
before the call, and a name on another volume (`STATUS_NOT_SAME_DEVICE`) with
`kal_err_not_supported`.

**The requests to end are counted.** The console control routine adds one to the
stop word for each event, atomically because events may overlap, and skips zero
when the count wraps.

## Observable process units

The process interface provides the OpenKal 0.24 declared-unit operations.
Observation retains the original named-job handle and queries its active
membership. A name the system dropped with its last handle is refused by
`kal_process_job_open` with `kal_err_not_supported` (0.23.0): it is not evidence
that the members have ended, and it cannot be opened again.
Retirement checks the live continuation identity and requires that no external
member remains. Closing an observation handle does not terminate the unit.

## What this environment settles

**The file interface is not a Unix shape.** openkal has no global namespace of
paths: every operation is relative to a directory the program holds. That was
chosen because a global namespace is unavailable in a capability-based kernel,
and the obvious objection is that no ordinary system works that way either.

This one does. Win32 has no operation that opens a name relative to a directory
handle — and the object manager Win32 is built upon does: `NtCreateFile` takes a
root directory in its object attributes and a name relative to it, and refuses a
name that leaves it. This implementation is written one layer below the
interface most programs on this system use, and there is nothing to resolve.

An implementation written on Win32 alone would have to recover each directory's
path with `GetFinalPathNameByHandleW` and concatenate, which is a name resolver
inside an implementation and is what clause 7.1 excludes. The interface asked
for the operation this system already had.

**A declined interface is a legitimate outcome, and this system is where that
stops being theory.** `openkal.space` starts a context in a copy of the calling
address space. There is no primitive here that does it: `CreateProcessW` starts
a *named program*, which is `openkal.process` and is a different operation.
Clause 3 says an implementation provides an interface in whole or not at all,
and this implementation provides fourteen of the fifteen — so a program that
calls `kal_space_start` fails at the **link**, naming the operation, which is
clause 6.1's report and is the loudest one available.

Constructing a copy out of `CreateProcessW` plus a mechanism for carrying the
caller's memory across would be the simulation clause 3.1 forbids: it would be
present, it would look like the operation, and what it produced would not be a
copy of the caller.

**Duplication of the calling image is not a Unix preference.** `openkal.process`
starts a program and does not duplicate one, and the specification's reason is
that duplication cannot be performed faithfully everywhere. This system has no
such operation at all, so an interface that offered one would have obliged this
implementation to construct it out of nothing. `CreateProcessW` is the composite
`kal_process_spawn` already is.

**The suspension primitive is the shape of the thing.** `kal_task_wait` compares
a word with an expected value and suspends without an intervening opportunity
for the value to change unobserved. It was drawn from one kernel's futex. This
system offers `WaitOnAddress`, which is the same operation, under a different
name, with no shared ancestry. A mutex built above it in the conformance suite
loses none of eighty thousand increments.

## Where this system differs, and what each difference demonstrates

**Names are compared without regard to case.** `kal_fs_props` therefore does not
report `prop_case_sensitive`. A program that creates two names differing only in
case succeeds on the Linux implementation and not on this one, and no operation
could have told it which system it was on. This is what clause 6.2's properties
are for.

**The monotonic source continues while the machine is suspended.** The Linux
implementation's stops. `prop_monotonic_suspends` reports which, and a program
measuring an interval across a suspension needs to know.

**A status does not say whether the program chose it.** This system reports one
number and does not distinguish a program that returned it from a program that
was stopped. The implementation supplies a value for termination that an
ordinary program does not return, so the two remain distinguishable — which is
what the interface requires and all that it requires.

**Handles are not small integers.** Clause 6.6 requires that a released handle
not be treated as valid, and recommends dividing the word into an index and a
generation. The construction here is the same one the Linux implementation uses,
with the environment's handle recovered arithmetically from the word: it is not
a translation table, because no lookup decides what a word refers to. The bound
is stated in `src/handle.h`, and a handle beyond it is carried without a
generation rather than refused.

## No C runtime

An implementation is selected by the program, and the program may itself supply
the facilities the implementation would otherwise borrow. If it does, and the
names agree, the implementation's calls resolve to the program's and the
program's resolve back to the implementation.

This implementation therefore uses this environment's own interfaces and no C
runtime symbol at all. CI asserts it against the objects: the only undefined
names are Win32 imports, the object manager's, the suspension primitive's, and
this implementation's own.

## The `standalone` feature

Whether this implementation is the whole of the program's environment.
Ordinarily a program already carries a runtime that has received control from
the loader, and this implementation adds nothing. Where it does not, the entry
point is this implementation's and the link line names it — which is one
function here, because this environment's loader has already established the
argument vector, the named values and thread-local storage before it transfers
control.

## Interfaces provided

Fourteen of the fifteen. `openkal.space` is declined, for the reason above.

The four that openkal 0.8 added and this implementation now provides:

| | on this system |
| --- | --- |
| `openkal.net` | Winsock, started once at the first socket and never stopped. Every socket is made with `WSA_FLAG_OVERLAPPED`, and version 0.13 requires it: a synchronous socket shares one completion event between its two directions, so a read waiting in one thread held back a write from another on the same connection. The transfer operations issue `ReadFile`/`WriteFile` with an `OVERLAPPED` of their own and wait for it, so the two directions no longer contend for one event. A connection's stream placed in `kal_spawn_streams` reaches the started program as an overlapped handle: a program on this implementation transfers upon it correctly, and a program that issues synchronous `ReadFile`/`WriteFile` upon an inherited handle without an `OVERLAPPED` is outside what the system defines for a socket. A caller that starts such a program relays the connection through a channel (`kal_process_channel`) instead |
| `openkal.datagram` | the same calls with `SOCK_DGRAM`, `WSASendTo`/`WSARecvFrom` with their own `OVERLAPPED` for the same reason. This system reports a truncated message as a **failure** where the other two truncate silently; the bytes that fit are delivered either way, and the interface says the excess is lost |
| `openkal.timeout` | `WSAPoll`, which answers for sockets and for nothing else. A bounded read of a stream that is not a socket reports `kal_err_not_supported` — which the interface's own header anticipates in terms. `kal_timeout_wait_process` is the one operation of the interface this system provides **directly**, because a bounded wait upon an object is the primitive here |
| `openkal.exec` | `VirtualAlloc` writable, `VirtualProtect` executable, `FlushInstructionCache`. The third call is not optional and the other two systems' implementations do not need to make it explicit |

## The region a context stands on

`kal_task_stack` reports the stack of the calling context, and this
implementation answers it with one call of this environment's own:
`GetCurrentThreadStackLimits`. Every context here is a thread this system built
--- the first one included --- so there is no record to keep and nothing to
measure, and the call cannot fail.

The call is Windows 8 and later, which is below every target this ecosystem
names. The alternative reads the thread environment block with inline assembly
or an intrinsic under three toolchains, and would be the first of either in this
package.

Which bound it answers is not published: Wine implements it as the reservation
(`DeallocationStack` and `StackBase`) and WebKit reads it as the OS-maintained
limits. That is what it is taken to mean here, and what the conformance suite
observes is the part a caller depends on rather than the choice between the
two: the region contains the stack of the thread that asked. It is measured on
this system's own runner and again under Wine on a Linux one.

## Version 0.19 (openkal 0.23)

**A region at an address.** `kal_exec_alloc_at` reserves at the address, and
nothing where anything is there or the address is not a multiple of the
sixty-four kibibytes of reservation. `KAL_EXEC_PROP_PLACE` is claimed.

**A part of a region is a file's** (`KAL_EXEC_PROP_FILE`, where the system has
placeholders: Windows 10 1803). A region is a placeholder replaced by a view of a
section of the paging file of the region's size. A part made a file's is the
view unmapped back to a placeholder, split, the part replaced by a view of the
file and the rest by views of the same section at the same offsets, which hold
what they held; the region is a short table of those views. Views are placed in
sixty-four kibibytes, so a part not at that granularity is `kal_err_not_supported`
and the region is unchanged. `KAL_EXEC_MAP_PREFETCH` is `PrefetchVirtualMemory`.
`kal_exec_seal_part` makes a part read-only; `KAL_EXEC_PROP_SEAL_FOREVER` is not
claimed, because the holder of a view can always change its protection.

**Grants.** `KAL_PROCESS_PROP_GRANT_DIR` is claimed. A grant is a duplicate of the
caller's handle, inheritable for the one start and named in its explicit list;
an inherited handle keeps its value, and the started program learns the values,
the names and what each carries from `KAL_PREOPENS` and `KAL_GRANT_RIGHTS`, read
only where the number in them is the program that started it. A grant is made
uninheritable as it is taken over. `KAL_SPAWN_CONFINE` is refused: this system
holds a program to directories only through the files' security descriptors,
which a start does not change.

**Attenuation and records** (`kal_fs_dir_attenuate`): the table of the other two
implementations, indexed by a handle's slot. A listing answers that a name is
absent only where no other spelling could reach an entry: a name of ASCII with
no `~` (a short name the listing does not report), in a directory whose entries
are ASCII. A record is appended through a handle of its own opened with
`FILE_APPEND_DATA`, and ended by `kal_exit` or the runtime's terminators.

**One request where the system has one.** A listing reads
`FileIdFullDirectoryInformation`, whose records carry each entry's size, times,
attributes and identity (`kal_fs_list_next_info`; `KAL_FS_PROP_LIST_INFO` where
the volume states `FILE_SUPPORTS_OPEN_BY_FILE_ID`). `kal_fs_info` asks
`NtQueryInformationByName` for the node's record --- with the volume's serial
number from 24H2 (`FileStatBasicInformation`), and otherwise
(`FileStatInformation`, 1709) with the base directory's for a name of one
component --- and opens the node where the record cannot answer: a link to be
resolved, an identity across components, a volume that refuses the record.

**Observation.** A fault no handler takes is reported, by the filter this system
calls before it ends the program, with each frame's file, offset and symbol: the
file a part of a region maps (an ELF image) or the module (a PE image, from its
COFF symbol table). Samples are taken by a context of the program's own that
suspends each other context that used the processor since the last tick.
Touches are a part's execution taken away and given back, page by page, by a
first look at the access violations of the kind that executes.
`kal_process_info` reports page faults as one count, `faults_minor`.
`kal_process_wait` reports a program this system ended for a fault as
terminated. A preference for economy lowers the started program's memory
priority; `kal_memory_info` is `GlobalMemoryStatusEx` within the job's limits.

## Version 0.18 (openkal 0.22)

**The null device at a position.** `KAL_SPAWN_NULL_IN`, `KAL_SPAWN_NULL_OUT` and
`KAL_SPAWN_NULL_ERR` place `NUL` at the started program's standard input, output
or error; `KAL_PROCESS_PROP_NULL_STREAMS` is claimed. The device is opened for the
start, placed and made inheritable as a caller's stream is, and released after
it, so the caller holds no handle for it. A flag beside a stream at the same
position is `kal_err_invalid`. Measured on this system's runner and under Wine.

## Version 0.17 (openkal 0.21)

**Instructions from a file are not provided.** `kal_exec_map_part` reports
`kal_err_not_supported` and `KAL_EXEC_PROP_FILE` is not claimed: this system maps
a view of a file only where nothing is mapped, and a part of a reservation
becomes a view (`MapViewOfFile3` with `MEM_REPLACE_PLACEHOLDER`) only where the
reservation was made of placeholders and the part split from it before anything
was committed there. A region would then be a set of pieces released one by
one, and this implementation would keep the table of them (clause 7.1). A
loader copies the file's bytes. An ended program's processor time was already
reported: the process object keeps it while the handle is held.

## Version 0.16 (openkal 0.20)

**Transfers at an offset go through a second handle.** A transfer given an offset
on a handle opened for sequential transfer moves that handle's position here, and
the specification says the position is neither used nor moved. Keeping a position
of this implementation's own would part it from the system's, which the programs
the file is given to share. So the file is opened a second time, relative to the
first handle and with exactly its access, when the first transfer at an offset
needs it; every transfer at an offset goes through that handle, whose position
nothing observes, and it is closed with the file.

**Regions** are this system's reservation calls, from which the interface's shape
comes: `VirtualAlloc` reserves and commits, `VirtualFree` decommits and releases
whole, `MEM_RESET` discards. Backing is charged apart from reservation, so
`KAL_REGION_PROP_OVERCOMMIT` is not claimed. An alignment coarser than 64 KiB is
reserved wide, released, and reserved again at the aligned address, repeated if
another context took it meanwhile.

**What a program and a unit use** is the commit charge, which is what a job
counts and limits: `K32GetProcessMemoryInfo` for a program (kept by the process
object after the program ends, while the handle is held) and the job's own
`ActiveProcesses` and `JobMemory` for a unit.

**A limit on a unit is the job's** (`KAL_PROCESS_PROP_JOB_LIMIT_HARD`):
`JOB_OBJECT_LIMIT_JOB_MEMORY` refuses an allocation that would take the job over
its limit. The specification states that the whole unit ends, and the job alone
only refuses, so each limited job reports to one completion port and a context
started with the first limit ends a job when it reports reaching its limit. A
program that ended because an allocation was refused, before the rest of its job
was ended, is told apart by the job's record of the violation; `kal_process_wait`
reports both with `KAL_TERMINATED_LIMIT`.

**A unit's termination is reported as one.** `kal_process_job_terminate` ends the
job with the number `kal_process_terminate` uses, so its programs are reported as
ended rather than as having returned 15, which they were until 0.16.

## Version 0.13

**A name that exists and is not a form this environment can start.**
`CreateProcessW` reports `ERROR_BAD_EXE_FORMAT` for an image whose header this
loader does not recognise and `ERROR_EXE_MACHINE_TYPE_MISMATCH` for one built for
a different processor; both arrive here as `kal_err_not_program` rather than
`kal_err_io`, which is what let a caller distinguish a name that is not there
from one that is and cannot be started.

**Whether a node may be started is not recorded on this system's ordinary
volumes.** `kal_fs_set_executable_at` validates its arguments as its siblings do
and reports `kal_err_not_supported`; `KAL_FS_PROP_EXECUTABLE` is not claimed, and
`kal_fs_info`/`kal_fs_file_info` never set `KAL_INFO_EXECUTABLE`. Whether a
name may be started here is decided by its form when it is started, not read
from a property a volume stores.

**A spawn inherits only the handles it placed.** `CreateProcessW` with
inheritance enabled hands the started program every inheritable handle of this
process, not only the ones a caller named — a defect distinct from the
specification, found by a detached child that kept a starter's standard output
open long after the starter had gone. The fix is `STARTUPINFOEXW` with a
`PROC_THREAD_ATTRIBUTE_HANDLE_LIST` naming exactly the deduplicated, non-null
standard handles this operation placed; a handle the caller made inheritable for
some other reason and did not place is no longer inherited.

## Verification

The conformance suite in the specification package, built for this target. The
feature set is enumerated rather than `optional`, and the difference is the one
interface this implementation declines: a set demanding `space` would fail to
link naming `kal_space_start` rather than report an observation.

```bash
git clone https://github.com/mcpplibs/openkal .spec
bash .spec/tools/run-conformance.sh openkal-windows . \
  full,exec,random,terminal,net,datagram,timeout --target x86_64-windows-gnu
```

## Toolchains

`x86_64-windows-gnu` (GCC producing PE), and the MSVC ABI through `llvm`. The
implementation uses no GNU extension.

## This package takes no vendor SDK, on either side

The object manager's declarations were written out in `src/win.h` from the
beginning, with the reason recorded there: `<winternl.h>` is complete in one
toolchain's sources and partial in another's. That argument was always the same
argument, and it had only been applied to the half where one toolchain disagrees
with another rather than to the half where one MACHINE disagrees with another.

**Declarations.** `src/win32.h` now declares the whole of what this
implementation calls — forty-seven functions and the types and constants they
need — so nothing here opens `<windows.h>`. The list was not read out of the
sources: the header was removed and the compiler was asked what was missing.
Each name carries `__declspec(dllimport)`, which is not an optimisation — it is
what makes the objects say that these are this environment's interfaces reached
through its import table, and this package's own independence check reads exactly
that.

**Where they live.** `port/*.def` names the library each of those forty-five
symbols is exported from, and the build program turns them into import libraries.
An import library is a list of names rather than code, which is why generating
one is a complete substitute rather than an approximation. The DLL each name
belongs to was read out of the corresponding mingw import library rather than
assumed — `WaitOnAddress` and its two neighbours are **not** in `kernel32.dll`,
and putting them there produces an import table that links and then fails to
bind.

**Supplied only where the system's own are absent.** On this system they are
present, they are the vendor's, and they list every name rather than the
forty-five this implementation calls; `-L` is searched first, so supplying ours
there would shadow them and a consumer calling a forty-sixth would be told there
is no such name.

Measured 2026-08-22, on a clean continuous-integration runner, after every
object had compiled:

```
lld: error: unable to find library -lkernel32
```

The compile had been free of a vendor SDK since `win32.h`; the link had not.

## License

Apache-2.0.
