// The whole of what this implementation uses from this system's own interface.
//
// WHY THIS FILE EXISTS, AND WHY IT IS NOT A DEVIATION.
//
// openkal is a specification. It says nothing about how a backend is
// implemented, and the four that exist do it four ways: openkal-linux issues
// this kernel's calls directly, openkal-opensbi issues `ecall` into firmware,
// openkal-macos calls two names it borrows through a stub it wrote itself, and
// this one calls the Win32 API. **Calling the Win32 API is not the question.**
//
// The question is where the DECLARATIONS come from, and until this file they
// came from `<windows.h>` — a vendor SDK that has to be found somewhere. Found
// where? On a machine with a Windows-targeting toolchain payload, the payload's.
// On a machine with a system-wide mingw, that one, at whatever version that
// machine has. On a machine with neither, the build fails naming a header
// rather than a missing dependency.
//
// Measured 2026-08-23, cross-compiling this package with the target side
// coming from packages rather than from a payload:
//
//     win.h:35 → /usr/x86_64-w64-mingw32/include/windows.h
//              → …/xim-x-llvm/…/include/c++/v1/ctype.h
//              → __config:13 '__config_site' file not found
//
// Three layers from the cause, and the cause is that a file belonging to nobody
// was on the search path. On a machine with a DIFFERENT mingw it may silently
// succeed against different declarations, which is the shape of every false
// green this repository has recorded.
//
// AND THE OTHER THREE IMPLEMENTATIONS ALREADY SHOW THE ANSWER. None of them
// takes a vendor SDK: openkal-linux writes the system-call numbers, openkal-
// opensbi writes the SBI extension identifiers, openkal-macos writes a stub
// listing the two names it borrows. This file is that, for this system.
//
// AND HALF OF IT WAS ALREADY WRITTEN. `win.h` beside this file has carried
// the entire NT object-manager layer since it was written, with the reason
// stated: `<winternl.h>` "is present in one toolchain's sources and partial in
// another's". That argument was always the same argument; it had only been
// applied to the half where a toolchain disagreed with another toolchain,
// rather than to the half where a MACHINE disagrees with another machine.
//
// HOW THE LIST WAS OBTAINED
//
// Not by reading the sources. `<windows.h>` was removed and the compiler was
// asked what it then could not resolve; the answer is this file. That is the
// same method openkal-macos used for its stub, and it is preferred for the same
// reason: a reading produces names the configured build never uses, and the
// compiler does not.
#pragma once

// ── the machine's own words ─────────────────────────────────────────────────
//
// Written out rather than taken from a C library. This package is built by
// three toolchains and this file must mean the same thing under all of them,
// and `<windows.h>`'s own spellings are ultimately these.
using BOOL    = int;
using BYTE    = unsigned char;
using WORD    = unsigned short;
using DWORD   = unsigned long;      // `long`, not `int` — this is LLP64
using UINT    = unsigned int;
using ULONG   = unsigned long;
using LONG    = long;
using HANDLE  = void*;
using HLOCAL  = void*;
using LPVOID  = void*;
using LPCVOID = const void*;
using LPWSTR  = wchar_t*;
using LPCWSTR = const wchar_t*;
using LPSTR   = char*;
using LPCSTR  = const char*;

// The calling convention. It is ignored on the 64-bit ABI and load-bearing on
// the 32-bit one, and writing it costs nothing on either — while omitting it
// would make this file wrong for a target it is otherwise correct for.
#define OKW_API __stdcall

// AND WHERE THEY LIVE, WHICH IS NOT AN OPTIMISATION.
//
// Every function below is in a DLL, and `<windows.h>` says so with
// `__declspec(dllimport)`. Omitting it still LINKS: the linker notices the
// symbol resolves through an import library and synthesises a thunk that jumps
// through the import table. The program runs, so nothing here fails — and that
// is exactly why it has to be written rather than discovered.
//
// Measured 2026-08-23. This package's own independence check permits
// `__imp_*` because those names ARE this environment's interface reached
// through its import table, and it rejects everything else because everything
// else would be a C runtime. Declaring these without `dllimport` made the
// objects name them bare, and the check reported twenty-two of this system's
// own functions as symbols the implementation "must not" reference:
//
//     the implementation references a symbol it must not: WriteFile
//     the implementation references a symbol it must not: HeapAlloc
//
// The check was right and the declarations were wrong. It was `<windows.h>`
// that had been supplying this attribute, and replacing that header without it
// changed what the objects say about themselves.
#define OKW_IMPORT __declspec(dllimport)

union LARGE_INTEGER {
    struct { DWORD LowPart; LONG HighPart; } u;
    long long QuadPart;
};

struct FILETIME { DWORD dwLowDateTime; DWORD dwHighDateTime; };

struct SECURITY_ATTRIBUTES {
    DWORD  nLength;
    LPVOID lpSecurityDescriptor;
    BOOL   bInheritHandle;
};

struct OVERLAPPED {
    unsigned long long Internal;
    unsigned long long InternalHigh;
    union {
        struct { DWORD Offset; DWORD OffsetHigh; } u;
        LPVOID Pointer;
    };
    HANDLE hEvent;
};

// THE LAYOUT IS THE CONTRACT. These two are filled in by this package and
// read by the system, so a member of the wrong width does not fail to compile —
// it shifts everything after it. The order is the documented one.
struct STARTUPINFOW {
    DWORD  cb;
    LPWSTR lpReserved;
    LPWSTR lpDesktop;
    LPWSTR lpTitle;
    DWORD  dwX, dwY, dwXSize, dwYSize;
    DWORD  dwXCountChars, dwYCountChars, dwFillAttribute, dwFlags;
    WORD   wShowWindow, cbReserved2;
    BYTE*  lpReserved2;
    HANDLE hStdInput, hStdOutput, hStdError;
};

struct PROCESS_INFORMATION {
    HANDLE hProcess;
    HANDLE hThread;
    DWORD  dwProcessId;
    DWORD  dwThreadId;
};

// The extended form, version 0.13: a STARTUPINFOW with an attribute list
// attached, so that a start can narrow which handles are inherited to a list
// this operation names rather than every inheritable handle of the caller. The
// first member is a STARTUPINFOW so that a pointer to this may be passed where
// CreateProcessW's declaration below still names STARTUPINFOW — the layout
// agrees with `cb' and `EXTENDED_STARTUPINFO_PRESENT' the way the system
// documents it.
struct STARTUPINFOEXW {
    STARTUPINFOW startup;
    LPVOID       lpAttributeList;
};

// ── the constants this package names ────────────────────────────────────────
// NOT `constexpr`. A cast from an integer to a pointer is not a constant
// expression, and the compiler says so — `<windows.h>` spells this as a macro
// for the same reason. `inline const` gives one object across every translation
// unit without claiming something the language does not allow.
inline const HANDLE INVALID_HANDLE_VALUE = reinterpret_cast<HANDLE>(-1);

// The two the system's own headers define as macros, written as what they are.
enum : BOOL { FALSE = 0, TRUE = 1 };

enum : DWORD {
    STD_INPUT_HANDLE  = static_cast<DWORD>(-10),
    STD_OUTPUT_HANDLE = static_cast<DWORD>(-11),
    STD_ERROR_HANDLE  = static_cast<DWORD>(-12),

    GENERIC_READ  = 0x80000000u,
    GENERIC_WRITE = 0x40000000u,
    SYNCHRONIZE   = 0x00100000u,

    DELETE        = 0x00010000u,
    FILE_SHARE_READ   = 0x1, FILE_SHARE_WRITE = 0x2, FILE_SHARE_DELETE = 0x4,

    // The access rights this package asks for, and the two composites the
    // system documents. A composite written as its own number rather than
    // assembled here: assembling it would be this file deciding what the system
    // means by "generic read", and it does not get to decide that.
    FILE_READ_DATA        = 0x0001,
    FILE_WRITE_DATA       = 0x0002,
    FILE_APPEND_DATA      = 0x0004,
    FILE_READ_ATTRIBUTES  = 0x0080,
    FILE_WRITE_ATTRIBUTES = 0x0100,
    FILE_GENERIC_READ     = 0x00120089u,
    FILE_GENERIC_WRITE    = 0x00120116u,

    FILE_ATTRIBUTE_DIRECTORY      = 0x10,
    FILE_ATTRIBUTE_READONLY       = 0x1,
    FILE_ATTRIBUTE_REPARSE_POINT  = 0x400,

    FILE_BEGIN = 0, FILE_CURRENT = 1, FILE_END = 2,

    CREATE_UNICODE_ENVIRONMENT = 0x00000400u,
    OPEN_EXISTING     = 3,
    CREATE_NEW        = 1,
    // A file with no name (openkal 0.27, KAL_OPEN_ANONYMOUS): a temporary file
    // removed when its last handle closes.
    FILE_ATTRIBUTE_TEMPORARY   = 0x100,
    FILE_FLAG_DELETE_ON_CLOSE  = 0x04000000u,
    FILE_ATTRIBUTE_NORMAL      = 0x80,
    FILE_FLAG_BACKUP_SEMANTICS = 0x02000000u,
    FILE_LIST_DIRECTORY        = 0x1,
    FILE_NAME_NORMALIZED       = 0x0,
    VOLUME_NAME_DOS            = 0x0,
    FILE_TYPE_DISK             = 0x0001,
    FILE_TYPE_CHAR             = 0x0002,
    FILE_TYPE_PIPE             = 0x0003,

    HANDLE_FLAG_INHERIT   = 0x1,
    STARTF_USESTDHANDLES  = 0x00000100u,

    // For kal_process_spawn: the explicit handle-inheritance list, version
    // 0.13. `EXTENDED_STARTUPINFO_PRESENT' tells CreateProcessW that
    // `STARTUPINFOEXW.lpAttributeList' is populated; the attribute number is the
    // one this system documents for `PROC_THREAD_ATTRIBUTE_HANDLE_LIST'.
    EXTENDED_STARTUPINFO_PRESENT     = 0x00080000u,
    PROC_THREAD_ATTRIBUTE_HANDLE_LIST = 0x00020002u,

    INFINITE       = 0xFFFFFFFFu,
    WAIT_OBJECT_0  = 0x00000000u,
    WAIT_TIMEOUT_  = 0x00000102u,

    CP_UTF8               = 65001,
    MB_ERR_INVALID_CHARS  = 0x8,
};

// The error values this package translates. Only these — openkal's error set
// is closed, and a value with no mapping is reported as `kal_err_io` rather than
// invented, so listing more would be listing names nothing reads.
enum : DWORD {
    ERROR_SUCCESS               = 0,
    ERROR_INVALID_FUNCTION      = 1,
    ERROR_ACCESS_DENIED         = 5,
    ERROR_INVALID_HANDLE        = 6,
    ERROR_NOT_ENOUGH_MEMORY     = 8,
    ERROR_OUTOFMEMORY           = 14,
    ERROR_WRITE_PROTECT         = 19,
    ERROR_SHARING_VIOLATION     = 32,
    ERROR_LOCK_VIOLATION        = 33,
    ERROR_HANDLE_EOF            = 38,
    ERROR_HANDLE_DISK_FULL      = 39,
    ERROR_NOT_SUPPORTED         = 50,
    ERROR_INVALID_PARAMETER     = 87,
    ERROR_CALL_NOT_IMPLEMENTED  = 120,
    ERROR_NEGATIVE_SEEK         = 131,

    // A name that exists and is not a form this loader can start. Version 0.13,
    // kal_err_not_program. Measured under Wine (`kal_process_spawn` upon a text
    // file with no recognised extension): ERROR_BAD_EXE_FORMAT. The second is
    // this loader's documented report for an image built for another processor,
    // which is the same condition under a different cause and has no separate
    // value in openkal's closed set to be folded into.
    ERROR_INVALID_EXE_SIGNATURE      = 191,
    ERROR_EXE_MARKED_INVALID         = 192,
    ERROR_BAD_EXE_FORMAT             = 193,
    ERROR_EXE_MACHINE_TYPE_MISMATCH  = 216,
    ERROR_DISK_FULL             = 112,
    ERROR_INVALID_NAME          = 123,
    ERROR_FILENAME_EXCED_RANGE  = 206,
    ERROR_BROKEN_PIPE           = 109,
    ERROR_OPERATION_ABORTED     = 995,
    ERROR_NO_DATA               = 232,
    ERROR_PIPE_NOT_CONNECTED    = 233,
    ERROR_TIMEOUT               = 1460,
    // The generic report of what WSAEMSGSIZE is upon a synchronous completion.
    // A datagram received through an overlapped WSARecvFrom that does not fit
    // the buffer completes with STATUS_BUFFER_OVERFLOW, and GetOverlappedResult
    // reports that as this value rather than as the Winsock-specific one; only
    // WSAGetLastError, reached on the path that fails immediately, gives the
    // latter. Version 0.13; measured on windows-2022.
    ERROR_MORE_DATA             = 234,
    ERROR_FILE_NOT_FOUND        = 2,
    ERROR_PATH_NOT_FOUND        = 3,
    ERROR_NO_MORE_FILES         = 18,
    ERROR_FILE_EXISTS           = 80,
    ERROR_ALREADY_EXISTS        = 183,
    ERROR_DIRECTORY             = 267,
    ERROR_DIR_NOT_EMPTY         = 145,
    ERROR_IO_PENDING            = 997,
    // A file that holds a mapped view refuses to be shortened (openkal 0.18,
    // openkal.map): kal_err_permission, which map.h names for this refusal.
    ERROR_USER_MAPPED_FILE      = 1224,

    // For openkal.exec.
    MEM_COMMIT   = 0x00001000u,
    MEM_RESERVE  = 0x00002000u,
    MEM_RELEASE  = 0x00008000u,
    PAGE_READWRITE      = 0x04u,
    PAGE_EXECUTE_READ   = 0x20u,

    // For openkal.map.
    PAGE_READONLY       = 0x02u,
    PAGE_WRITECOPY      = 0x08u,
    FILE_MAP_COPY       = 0x0001u,
    FILE_MAP_WRITE      = 0x0002u,
    FILE_MAP_READ       = 0x0004u,
};

// ── the functions ───────────────────────────────────────────────────────────
extern "C" {

OKW_IMPORT HANDLE OKW_API GetStdHandle(DWORD);
OKW_IMPORT BOOL   OKW_API CloseHandle(HANDLE);
OKW_IMPORT DWORD  OKW_API GetLastError(void);
OKW_IMPORT void   OKW_API SetLastError(DWORD);
OKW_IMPORT DWORD  OKW_API GetFileType(HANDLE);
OKW_IMPORT BOOL   OKW_API SetHandleInformation(HANDLE, DWORD, DWORD);
OKW_IMPORT BOOL   OKW_API GetHandleInformation(HANDLE, DWORD*);
// For kal_process_pipe. The security attributes decide whether the ends are
// inheritable, which is what makes one of them able to cross a spawn.
OKW_IMPORT BOOL   OKW_API CreatePipe(HANDLE*, HANDLE*, SECURITY_ATTRIBUTES*, DWORD);
// How many bytes a pipe has without taking them, which is the one readiness
// enquiry on this system that is not `WSAPoll'. src/timeout.cpp says why both
// are needed.
OKW_IMPORT BOOL   OKW_API PeekNamedPipe(HANDLE, LPVOID, DWORD, DWORD*, DWORD*, DWORD*);
// openkal.channel (0.23.5, openkal 0.26.3): a pair of message-mode pipes.
OKW_IMPORT HANDLE OKW_API CreateNamedPipeW(LPCWSTR, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD,
                                           SECURITY_ATTRIBUTES*);
OKW_IMPORT BOOL   OKW_API SetNamedPipeHandleState(HANDLE, DWORD*, DWORD*, DWORD*);
OKW_IMPORT BOOL   OKW_API GetNamedPipeInfo(HANDLE, DWORD*, DWORD*, DWORD*, DWORD*);
// A channel reached by a name (0.23.5, openkal 0.26.3): the instance a listener
// waits on, and a connector that waits for one.
OKW_IMPORT BOOL   OKW_API ConnectNamedPipe(HANDLE, OVERLAPPED*);
OKW_IMPORT BOOL   OKW_API WaitNamedPipeW(LPCWSTR, DWORD);
inline constexpr DWORD PIPE_UNLIMITED_INSTANCES      = 255u;
inline constexpr DWORD NMPWAIT_WAIT_FOREVER          = 0xffffffffu;
inline constexpr DWORD ERROR_PIPE_CONNECTED          = 535u;
inline constexpr DWORD ERROR_PIPE_BUSY               = 231u;
inline constexpr DWORD PIPE_ACCESS_DUPLEX            = 0x00000003u;
inline constexpr DWORD FILE_FLAG_FIRST_PIPE_INSTANCE = 0x00080000u;
inline constexpr DWORD PIPE_TYPE_MESSAGE             = 0x00000004u;
inline constexpr DWORD PIPE_READMODE_MESSAGE         = 0x00000002u;
inline constexpr DWORD PIPE_REJECT_REMOTE_CLIENTS    = 0x00000008u;
inline constexpr DWORD PIPE_SERVER_END               = 0x00000001u;
OKW_IMPORT BOOL   OKW_API GetConsoleMode(HANDLE, DWORD*);
OKW_IMPORT BOOL   OKW_API SetConsoleMode(HANDLE, DWORD);

// The console's dimensions, for openkal.terminal. The structure is this
// environment's and is declared here for the reason every other structure in
// this file is: it belongs to the environment rather than to a C library, and
// this implementation has none to take it from.
struct COORD_ { short X; short Y; };
struct SMALL_RECT_ { short Left; short Top; short Right; short Bottom; };
struct CONSOLE_SCREEN_BUFFER_INFO_ {
    COORD_      dwSize;
    COORD_      dwCursorPosition;
    unsigned short wAttributes;
    SMALL_RECT_ srWindow;
    COORD_      dwMaximumWindowSize;
};
OKW_IMPORT BOOL OKW_API GetConsoleScreenBufferInfo(HANDLE, CONSOLE_SCREEN_BUFFER_INFO_*);

OKW_IMPORT BOOL   OKW_API ReadFile(HANDLE, LPVOID, DWORD, DWORD*, OVERLAPPED*);
OKW_IMPORT BOOL   OKW_API WriteFile(HANDLE, LPCVOID, DWORD, DWORD*, OVERLAPPED*);
OKW_IMPORT BOOL   OKW_API FlushFileBuffers(HANDLE);
// For a transfer upon an overlapped socket, version 0.13: an event of its own
// and a synchronous wait for the one operation that used it, so that two
// directions of a connection do not contend for one handle-wide completion
// signal. src/net.cpp and src/datagram.cpp say why the socket is overlapped at
// all.
OKW_IMPORT HANDLE OKW_API CreateEventW(SECURITY_ATTRIBUTES*, BOOL, BOOL, LPCWSTR);
OKW_IMPORT BOOL   OKW_API GetOverlappedResult(HANDLE, OVERLAPPED*, DWORD*, BOOL);
OKW_IMPORT BOOL   OKW_API CancelIoEx(HANDLE, OVERLAPPED*);
OKW_IMPORT BOOL   OKW_API SetFilePointerEx(HANDLE, LARGE_INTEGER, LARGE_INTEGER*, DWORD);
OKW_IMPORT HANDLE OKW_API CreateFileW(LPCWSTR, DWORD, DWORD, SECURITY_ATTRIBUTES*,
                           DWORD, DWORD, HANDLE);
OKW_IMPORT DWORD  OKW_API GetFinalPathNameByHandleW(HANDLE, LPWSTR, DWORD, DWORD);
OKW_IMPORT DWORD  OKW_API GetLogicalDriveStringsW(DWORD, LPWSTR);
OKW_IMPORT DWORD  OKW_API GetCurrentDirectoryW(DWORD, LPWSTR);
OKW_IMPORT DWORD  OKW_API GetTempPathW(DWORD, LPWSTR);

OKW_IMPORT HANDLE OKW_API GetProcessHeap(void);
OKW_IMPORT LPVOID OKW_API HeapAlloc(HANDLE, DWORD, unsigned long long);
OKW_IMPORT BOOL   OKW_API HeapFree(HANDLE, DWORD, LPVOID);
OKW_IMPORT HLOCAL OKW_API LocalFree(HLOCAL);

OKW_IMPORT LPWSTR OKW_API GetCommandLineW(void);
OKW_IMPORT LPWSTR OKW_API GetEnvironmentStringsW(void);
OKW_IMPORT BOOL   OKW_API FreeEnvironmentStringsW(LPWSTR);

OKW_IMPORT BOOL   OKW_API CreateProcessW(LPCWSTR, LPWSTR, SECURITY_ATTRIBUTES*,
                              SECURITY_ATTRIBUTES*, BOOL, DWORD, LPVOID,
                              LPCWSTR, STARTUPINFOW*, PROCESS_INFORMATION*);
OKW_IMPORT BOOL   OKW_API GetExitCodeProcess(HANDLE, DWORD*);
OKW_IMPORT BOOL   OKW_API TerminateProcess(HANDLE, UINT);

// The explicit handle-inheritance list, version 0.13. `lpSize' is filled by a
// first call with a null list and consulted by a second that allocates a
// buffer of that size; `UpdateProcThreadAttribute' then attaches the array of
// handles this operation placed, under `PROC_THREAD_ATTRIBUTE_HANDLE_LIST'.
using LPPROC_THREAD_ATTRIBUTE_LIST = void*;
OKW_IMPORT BOOL OKW_API InitializeProcThreadAttributeList(
    LPPROC_THREAD_ATTRIBUTE_LIST, DWORD, DWORD, unsigned long long*);
OKW_IMPORT BOOL OKW_API UpdateProcThreadAttribute(
    LPPROC_THREAD_ATTRIBUTE_LIST, DWORD, unsigned long long, LPVOID,
    unsigned long long, LPVOID, unsigned long long*);
OKW_IMPORT void OKW_API DeleteProcThreadAttributeList(LPPROC_THREAD_ATTRIBUTE_LIST);

// openkal 0.11: the unit a set of started programs forms. A job object ends its
// members as one, which is what `kal_process_job_terminate' is.
//
// NO `SetInformationJobObject' HERE, AND ITS ABSENCE IS THE DESIGN. The limit
// that ends members when the last handle closes --- JOB_OBJECT_LIMIT_KILL_ON_JOB_
// CLOSE --- is exactly what must NOT be set: `okw_job_close' releases and
// does not end, because where a unit is a process group closing is releasing a
// number. Not declaring the call is how that stays true by construction.
OKW_IMPORT HANDLE OKW_API CreateJobObjectW(SECURITY_ATTRIBUTES*, LPCWSTR);
OKW_IMPORT HANDLE OKW_API OpenJobObjectW(DWORD, BOOL, LPCWSTR);
OKW_IMPORT BOOL   OKW_API AssignProcessToJobObject(HANDLE, HANDLE);
OKW_IMPORT BOOL   OKW_API TerminateJobObject(HANDLE, UINT);

// openkal 0.11: the word set when this program is asked to end. The routine runs
// on a context this environment starts, which is why the interface is a word and
// not a disposition --- see kal_process_stop_requested.
OKW_IMPORT BOOL   OKW_API SetConsoleCtrlHandler(BOOL (OKW_API*)(DWORD), BOOL);
OKW_IMPORT HANDLE OKW_API GetCurrentProcess(void);
OKW_IMPORT DWORD  OKW_API WaitForSingleObject(HANDLE, DWORD);

OKW_IMPORT HANDLE OKW_API CreateThread(SECURITY_ATTRIBUTES*, unsigned long long,
                            DWORD (OKW_API*)(LPVOID), LPVOID, DWORD, DWORD*);
OKW_IMPORT DWORD  OKW_API GetCurrentThreadId(void);
OKW_IMPORT void   OKW_API Sleep(DWORD);
OKW_IMPORT BOOL   OKW_API SwitchToThread(void);

// The stack the CALLING thread runs on, for openkal 0.15's `kal_task_stack'.
//
// IT TAKES NO THREAD AND CANNOT FAIL. There is no other thread to ask about and
// no error to report: the loader built the stack of the thread that is asking,
// and this call answers it. Windows 8 and later, which is below every target
// this ecosystem names; the alternative reads the thread environment block with
// inline assembly or an intrinsic under three toolchains, and would be the
// first of either in this package.
//
// WHICH BOUND IT ANSWERS IS NOT PUBLISHED. Wine implements it as the
// reservation (`DeallocationStack' and `StackBase'), and WebKit reads it as the
// OS-maintained limits; that is what the call is taken to mean here, and the
// conformance suite observes the part a caller depends on --- that the region
// contains the stack of the thread that asked.
OKW_IMPORT void   OKW_API GetCurrentThreadStackLimits(unsigned long long*,
                                                     unsigned long long*);

// The address-based wait, which is what openkal.task's suspension primitive
// rests on here. In `API-MS-Win-Core-Synch-l1-2-0`, which is why the link
// line names `-lsynchronization` rather than only `-lkernel32`.
OKW_IMPORT BOOL   OKW_API WaitOnAddress(volatile void*, void*, unsigned long long, DWORD);
// For kal_process_spawn: one start at a time marks handles for inheritance. A
// slim lock is one pointer and all-zero is unlocked, so a static one needs no
// initialisation that runs.
struct SRWLOCK_ { LPVOID Ptr; };
OKW_IMPORT void   OKW_API AcquireSRWLockExclusive(SRWLOCK_*);
OKW_IMPORT void   OKW_API ReleaseSRWLockExclusive(SRWLOCK_*);
// Shared, and without waiting, for a fault's report (0.23): a context that
// faulted while another held the lock reports less rather than not at all.
OKW_IMPORT unsigned char OKW_API TryAcquireSRWLockShared(SRWLOCK_*);
OKW_IMPORT void   OKW_API ReleaseSRWLockShared(SRWLOCK_*);
OKW_IMPORT void   OKW_API WakeByAddressSingle(void*);
OKW_IMPORT void   OKW_API WakeByAddressAll(void*);

OKW_IMPORT void   OKW_API GetSystemTimePreciseAsFileTime(FILETIME*);
OKW_IMPORT BOOL   OKW_API QueryPerformanceCounter(LARGE_INTEGER*);
OKW_IMPORT BOOL   OKW_API QueryPerformanceFrequency(LARGE_INTEGER*);

OKW_IMPORT int    OKW_API MultiByteToWideChar(UINT, DWORD, LPCSTR, int, LPWSTR, int);
OKW_IMPORT int    OKW_API WideCharToMultiByte(UINT, DWORD, LPCWSTR, int, LPSTR, int,
                                   LPCSTR, BOOL*);

// Memory a program may execute, for openkal.exec. The reservation and the
// change of protection are two calls here as they are on every system this
// specification targets, and the third is the one that matters on a processor
// whose instruction path does not see the data path's writes.
OKW_IMPORT LPVOID OKW_API VirtualAlloc(LPVOID, unsigned long long, DWORD, DWORD);

// A part of a file in the address space, for openkal.map. The section object
// is closed as soon as its view exists, which keeps it alive; a view is
// released by its address alone.
OKW_IMPORT HANDLE OKW_API CreateFileMappingW(HANDLE, SECURITY_ATTRIBUTES*, DWORD, DWORD, DWORD, LPCWSTR);
OKW_IMPORT LPVOID OKW_API MapViewOfFile(HANDLE, DWORD, DWORD, DWORD, unsigned long long);
OKW_IMPORT BOOL   OKW_API UnmapViewOfFile(LPCVOID);
OKW_IMPORT BOOL   OKW_API FlushViewOfFile(LPCVOID, unsigned long long);

// What this system reports about itself. Only two fields are read and the rest
// are named so that the record has the layout the system writes.
struct SYSTEM_INFO {
    DWORD  dwOemId;
    DWORD  dwPageSize;
    LPVOID lpMinimumApplicationAddress;
    LPVOID lpMaximumApplicationAddress;
    unsigned long long dwActiveProcessorMask;
    DWORD  dwNumberOfProcessors;
    DWORD  dwProcessorType;
    DWORD  dwAllocationGranularity;
    unsigned short wProcessorLevel;
    unsigned short wProcessorRevision;
};
OKW_IMPORT void OKW_API GetSystemInfo(SYSTEM_INFO*);
// The calling thread's claim on the processors (kal_task_set_priority), and the
// physical cores beneath the processors this program may run on (kal_task_cores).
OKW_IMPORT HANDLE OKW_API GetCurrentThread(void);
OKW_IMPORT BOOL   OKW_API SetThreadPriority(HANDLE, int);
OKW_IMPORT BOOL   OKW_API GetProcessAffinityMask(HANDLE, unsigned long long*, unsigned long long*);
OKW_IMPORT BOOL   OKW_API GetLogicalProcessorInformationEx(int, void*, DWORD*);
OKW_IMPORT BOOL   OKW_API VirtualProtect(LPVOID, unsigned long long, DWORD, DWORD*);
OKW_IMPORT BOOL   OKW_API VirtualFree(LPVOID, unsigned long long, DWORD);
OKW_IMPORT BOOL   OKW_API FlushInstructionCache(HANDLE, LPCVOID, unsigned long long);

// From shell32, and the only name this package takes from it.
OKW_IMPORT LPWSTR* OKW_API CommandLineToArgvW(LPCWSTR, int*);

// Reaching a library by name at run time, which is how this implementation
// obtains the network interface. src/endpoint.h says why it is not linked.
OKW_IMPORT HANDLE OKW_API LoadLibraryW(LPCWSTR);
OKW_IMPORT void*  OKW_API GetProcAddress(HANDLE, LPCSTR);
// A library of this system's that not every program loads, from this system's
// directory alone, and the directory itself, where its tables are (src/etc.cpp,
// 0.23.4).
OKW_IMPORT HANDLE OKW_API LoadLibraryExW(LPCWSTR, HANDLE, DWORD);
OKW_IMPORT UINT   OKW_API GetSystemDirectoryW(LPWSTR, UINT);

// ── openkal 0.17 ────────────────────────────────────────────────────────────
//
// The image this program was started from (kal_env_image).
OKW_IMPORT DWORD  OKW_API GetModuleFileNameW(HANDLE, LPWSTR, DWORD);
// A program found by its identifier, and what is known of one (kal_process_*).
OKW_IMPORT HANDLE OKW_API OpenProcess(DWORD, BOOL, DWORD);
OKW_IMPORT DWORD  OKW_API GetProcessId(HANDLE);
OKW_IMPORT DWORD  OKW_API GetCurrentProcessId(void);
OKW_IMPORT BOOL   OKW_API ProcessIdToSessionId(DWORD, DWORD*);
OKW_IMPORT BOOL   OKW_API GetProcessTimes(HANDLE, FILETIME*, FILETIME*, FILETIME*, FILETIME*);
OKW_IMPORT void   OKW_API ExitProcess(UINT);
// A job that ends its member when the last handle to it closes (K5).
OKW_IMPORT BOOL   OKW_API SetInformationJobObject(HANDLE, int, LPVOID, DWORD);
// Links: a junction is a reparse point set by a control code; a symbolic link
// is created by name (K4).
OKW_IMPORT BOOL   OKW_API DeviceIoControl(HANDLE, DWORD, LPVOID, DWORD, LPVOID, DWORD, DWORD*, OVERLAPPED*);
OKW_IMPORT unsigned char OKW_API CreateSymbolicLinkW(LPCWSTR, LPCWSTR, DWORD);
// Volumes mounted after inception (K9).
OKW_IMPORT DWORD  OKW_API GetLogicalDrives(void);
OKW_IMPORT DWORD  OKW_API ResumeThread(HANDLE);
// What is written to an interactive console, as the characters it is (K10).
OKW_IMPORT BOOL   OKW_API WriteConsoleW(HANDLE, LPCVOID, DWORD, DWORD*, LPVOID);

enum : DWORD {
    PROCESS_QUERY_LIMITED_INFORMATION = 0x1000u,
    ENABLE_VIRTUAL_TERMINAL_PROCESSING = 0x0004u,
    DISABLE_NEWLINE_AUTO_RETURN = 0x0008u,   // a line feed written does not return (openkal 0.26.4)
    FSCTL_SET_REPARSE_POINT = 0x000900A4u,
    FSCTL_GET_REPARSE_POINT = 0x000900A8u,
    IO_REPARSE_TAG_MOUNT_POINT = 0xA0000003u,
    IO_REPARSE_TAG_SYMLINK     = 0xA000000Cu,
    SYMBOLIC_LINK_FLAG_DIRECTORY = 0x1u,
    SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE = 0x2u,
    ERROR_PRIVILEGE_NOT_HELD = 1314u,
    STATUS_CONTROL_C_EXIT_ = 0xC000013Au,
};

// JOBOBJECT_EXTENDED_LIMIT_INFORMATION, for one field of it.
struct JOB_LIMITS {
    long long PerProcessUserTimeLimit;
    long long PerJobUserTimeLimit;
    DWORD LimitFlags;
    unsigned long long MinimumWorkingSetSize;
    unsigned long long MaximumWorkingSetSize;
    DWORD ActiveProcessLimit;
    unsigned long long Affinity;
    DWORD PriorityClass;
    DWORD SchedulingClass;
    unsigned long long IoCounters[6];
    unsigned long long ProcessMemoryLimit;
    unsigned long long JobMemoryLimit;
    unsigned long long PeakProcessMemoryUsed;
    unsigned long long PeakJobMemoryUsed;
};
static_assert(sizeof(JOB_LIMITS) == 144, "JOBOBJECT_EXTENDED_LIMIT_INFORMATION");
inline constexpr int  JobObjectExtendedLimitInformation_ = 9;
inline constexpr DWORD JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE_ = 0x2000u;

// ── openkal 0.20: what a program and a unit use, and a limit on a unit ──────
//
// A program's memory is its commit charge (PROCESS_MEMORY_COUNTERS_EX), which is
// also what a job counts and limits; a unit's is the job's own count. The
// ceiling is the job's, and the job reports reaching it on a completion port.
struct PROCESS_MEMORY_COUNTERS_EX_ {
    DWORD cb;
    DWORD PageFaultCount;
    unsigned long long PeakWorkingSetSize, WorkingSetSize;
    unsigned long long QuotaPeakPagedPoolUsage, QuotaPagedPoolUsage;
    unsigned long long QuotaPeakNonPagedPoolUsage, QuotaNonPagedPoolUsage;
    unsigned long long PagefileUsage, PeakPagefileUsage, PrivateUsage;
};
static_assert(sizeof(PROCESS_MEMORY_COUNTERS_EX_) == 80, "PROCESS_MEMORY_COUNTERS_EX");
struct JOB_ACCOUNTING_ {
    long long TotalUserTime, TotalKernelTime, ThisPeriodTotalUserTime, ThisPeriodTotalKernelTime;
    DWORD TotalPageFaultCount, TotalProcesses, ActiveProcesses, TotalTerminatedProcesses;
};
static_assert(sizeof(JOB_ACCOUNTING_) == 48, "JOBOBJECT_BASIC_ACCOUNTING_INFORMATION");
struct JOB_VIOLATION_ {
    DWORD LimitFlags, ViolationLimitFlags;
    unsigned long long IoReadBytes, IoReadBytesLimit, IoWriteBytes, IoWriteBytesLimit;
    long long PerJobUserTime, PerJobUserTimeLimit;
    unsigned long long JobMemory, JobMemoryLimit;
    int RateControlTolerance, RateControlToleranceLimit;
};
static_assert(sizeof(JOB_VIOLATION_) == 80, "JOBOBJECT_LIMIT_VIOLATION_INFORMATION");
struct JOB_PORT_ { LPVOID CompletionKey; HANDLE CompletionPort; };
inline constexpr int  JobObjectBasicAccountingInformation_ = 1;
inline constexpr int  JobObjectAssociateCompletionPortInformation_ = 7;
inline constexpr int  JobObjectLimitViolationInformation_ = 13;
inline constexpr DWORD JOB_OBJECT_LIMIT_JOB_MEMORY_ = 0x200u;
inline constexpr DWORD JOB_OBJECT_MSG_JOB_MEMORY_LIMIT_ = 10u;
OKW_IMPORT BOOL   OKW_API QueryInformationJobObject(HANDLE, int, LPVOID, DWORD, DWORD*);
OKW_IMPORT BOOL   OKW_API IsProcessInJob(HANDLE, HANDLE, BOOL*);
OKW_IMPORT BOOL   OKW_API K32GetProcessMemoryInfo(HANDLE, PROCESS_MEMORY_COUNTERS_EX_*, DWORD);
OKW_IMPORT HANDLE OKW_API CreateIoCompletionPort(HANDLE, HANDLE, unsigned long long, DWORD);
OKW_IMPORT BOOL   OKW_API GetQueuedCompletionStatus(HANDLE, DWORD*, unsigned long long*, OVERLAPPED**, DWORD);

// ── openkal 0.23 ────────────────────────────────────────────────────────────
//
// A handle granted to a started program is a duplicate made inheritable for
// the one start, and named in the start's explicit list (kal_process_spawn).
OKW_IMPORT BOOL   OKW_API DuplicateHandle(HANDLE, HANDLE, HANDLE, HANDLE*, DWORD, BOOL, DWORD);
inline constexpr DWORD DUPLICATE_SAME_ACCESS = 0x2u;
inline constexpr DWORD DUPLICATE_CLOSE_SOURCE = 0x1u;
inline constexpr DWORD PROCESS_DUP_HANDLE     = 0x0040u;

// What the machine has, and what it can give now (kal_memory_info).
struct MEMORYSTATUSEX_ {
    DWORD dwLength;
    DWORD dwMemoryLoad;
    unsigned long long ullTotalPhys, ullAvailPhys, ullTotalPageFile, ullAvailPageFile;
    unsigned long long ullTotalVirtual, ullAvailVirtual, ullAvailExtendedVirtual;
};
static_assert(sizeof(MEMORYSTATUSEX_) == 64, "MEMORYSTATUSEX");
OKW_IMPORT BOOL   OKW_API GlobalMemoryStatusEx(MEMORYSTATUSEX_*);

// Where an address lies, and what is there (kal_exec_*, the fault report).
struct MEMORY_BASIC_INFORMATION_ {
    LPVOID BaseAddress;
    LPVOID AllocationBase;
    DWORD  AllocationProtect;
    WORD   PartitionId;
    unsigned long long RegionSize;
    DWORD  State;
    DWORD  Protect;
    DWORD  Type;
};
static_assert(sizeof(MEMORY_BASIC_INFORMATION_) == 48, "MEMORY_BASIC_INFORMATION");
OKW_IMPORT unsigned long long OKW_API VirtualQuery(LPCVOID, MEMORY_BASIC_INFORMATION_*, unsigned long long);
inline constexpr DWORD MEM_IMAGE_  = 0x1000000u;
inline constexpr DWORD PAGE_NOACCESS = 0x01u;
inline constexpr DWORD PAGE_EXECUTE_READWRITE = 0x40u;
inline constexpr DWORD FILE_EXECUTE_ = 0x20u;
// Memory read where it may not be there: a frame of a broken chain is refused
// rather than read (the fault report, samples).
OKW_IMPORT BOOL   OKW_API ReadProcessMemory(HANDLE, LPCVOID, LPVOID, unsigned long long, unsigned long long*);
// The file a view of a file maps, in the object manager's spelling of its name.
OKW_IMPORT DWORD  OKW_API K32GetMappedFileNameW(HANDLE, LPVOID, LPWSTR, DWORD);

// THE FAULT REPORT is the filter this system calls for an exception no
// handler took --- a fault that ends the program --- and not a first look at
// every exception: a program that takes an access of its own on purpose
// (a guard page, a probe) is not reported.
struct EXCEPTION_RECORD_ {
    DWORD ExceptionCode;
    DWORD ExceptionFlags;
    EXCEPTION_RECORD_* ExceptionRecord;
    LPVOID ExceptionAddress;
    DWORD NumberParameters;
    unsigned long long ExceptionInformation[15];
};
struct EXCEPTION_POINTERS_ { EXCEPTION_RECORD_* ExceptionRecord; void* ContextRecord; };
using TOP_LEVEL_FILTER_ = long (OKW_API*)(EXCEPTION_POINTERS_*);
OKW_IMPORT TOP_LEVEL_FILTER_ OKW_API SetUnhandledExceptionFilter(TOP_LEVEL_FILTER_);
// TOUCHES: a first look at the one exception that is a touch being recorded ---
// an execution of a page made not executable for it --- which is resolved and
// the program continues; every other exception passes on.
OKW_IMPORT LPVOID OKW_API AddVectoredExceptionHandler(ULONG, TOP_LEVEL_FILTER_);
OKW_IMPORT ULONG  OKW_API RemoveVectoredExceptionHandler(LPVOID);

// SAMPLES: a context of this program's own that suspends each of the others
// and reads where it stands.
OKW_IMPORT HANDLE OKW_API OpenThread(DWORD, BOOL, DWORD);
OKW_IMPORT DWORD  OKW_API SuspendThread(HANDLE);
OKW_IMPORT BOOL   OKW_API GetThreadContext(HANDLE, void*);
OKW_IMPORT BOOL   OKW_API QueryThreadCycleTime(HANDLE, unsigned long long*);
OKW_IMPORT BOOL   OKW_API GetThreadTimes(HANDLE, FILETIME*, FILETIME*, FILETIME*, FILETIME*);
OKW_IMPORT HANDLE OKW_API CreateToolhelp32Snapshot(DWORD, DWORD);
struct THREADENTRY32_ {
    DWORD dwSize, cntUsage, th32ThreadID, th32OwnerProcessID;
    LONG  tpBasePri, tpDeltaPri;
    DWORD dwFlags;
};
OKW_IMPORT BOOL   OKW_API Thread32First(HANDLE, THREADENTRY32_*);
OKW_IMPORT BOOL   OKW_API Thread32Next(HANDLE, THREADENTRY32_*);
OKW_IMPORT HANDLE OKW_API CreateWaitableTimerExW(SECURITY_ATTRIBUTES*, LPCWSTR, DWORD, DWORD);
OKW_IMPORT BOOL   OKW_API SetWaitableTimer(HANDLE, const LARGE_INTEGER*, LONG, void*, LPVOID, BOOL);
inline constexpr DWORD THREAD_SUSPEND_RESUME_ = 0x0002u;
inline constexpr DWORD THREAD_GET_CONTEXT_    = 0x0008u;
inline constexpr DWORD THREAD_QUERY_LIMITED_INFORMATION_ = 0x0800u;
inline constexpr DWORD TH32CS_SNAPTHREAD_     = 0x00000004u;
inline constexpr DWORD CREATE_WAITABLE_TIMER_HIGH_RESOLUTION_ = 0x00000002u;
inline constexpr DWORD TIMER_ALL_ACCESS_      = 0x001F0003u;

// ── ntdll ───────────────────────────────────────────────────────────────────
//
// The object-manager entry points. Their STRUCTURES are declared in win.h and
// have been since this package was written, for the reason recorded there;
// these are the calls that take them.
OKW_IMPORT DWORD OKW_API RtlNtStatusToDosError(long);
// The program that started this one, for a grant's variable (0.23): the record
// this system keeps of a process, whose sixth word is its parent's identifier.
OKW_IMPORT long  OKW_API NtQueryInformationProcess(HANDLE, int, LPVOID, ULONG, ULONG*);

// ── advapi32: the user's credential store (openkal 0.26.2) ──────────────────
//
// A generic credential, written, read, deleted and released, and what the logon
// keeps one for (src/secret.cpp). The layout is wincred.h's CREDENTIALW, field
// for field: the system reads it, so a member of the wrong width shifts the
// rest rather than failing to compile.
struct CREDENTIALW_ {
    DWORD    Flags;
    DWORD    Type;
    LPWSTR   TargetName;
    LPWSTR   Comment;
    FILETIME LastWritten;
    DWORD    CredentialBlobSize;
    BYTE*    CredentialBlob;
    DWORD    Persist;
    DWORD    AttributeCount;
    void*    Attributes;
    LPWSTR   TargetAlias;
    LPWSTR   UserName;
};
OKW_IMPORT BOOL OKW_API CredWriteW(CREDENTIALW_*, DWORD);
OKW_IMPORT BOOL OKW_API CredReadW(LPCWSTR, DWORD, DWORD, CREDENTIALW_**);
OKW_IMPORT BOOL OKW_API CredDeleteW(LPCWSTR, DWORD, DWORD);
OKW_IMPORT void OKW_API CredFree(void*);
OKW_IMPORT BOOL OKW_API CredGetSessionTypes(DWORD, DWORD*);
inline constexpr DWORD CRED_TYPE_GENERIC_             = 1;
inline constexpr DWORD CRED_TYPE_MAXIMUM_             = 7;
inline constexpr DWORD CRED_PERSIST_LOCAL_MACHINE_    = 2;
inline constexpr DWORD CRED_MAX_CREDENTIAL_BLOB_SIZE_ = 2560;

}  // extern "C"

// ── reached at run time: what a system of a given version has ───────────────
//
// THE PLACEHOLDERS OF A RESERVATION (Windows 10 1803), the enquiry by name
// (1709), the gathering of a range's pages (8) and a program's memory priority
// (8) are in this system's newer libraries. Taken from the library at the first
// use, so that a program built here starts on a system without them; where a
// name is absent, the position it would answer is not claimed.
using pfn_VirtualAlloc2_ = LPVOID (OKW_API*)(HANDLE, LPVOID, unsigned long long, ULONG, ULONG, void*, ULONG);
using pfn_MapViewOfFile3_ = LPVOID (OKW_API*)(HANDLE, HANDLE, LPVOID, unsigned long long, unsigned long long,
                                              ULONG, ULONG, void*, ULONG);
using pfn_UnmapViewOfFile2_ = BOOL (OKW_API*)(HANDLE, LPVOID, ULONG);
using pfn_VirtualFreeEx_ = BOOL (OKW_API*)(HANDLE, LPVOID, unsigned long long, DWORD);
struct WIN32_MEMORY_RANGE_ENTRY_ { LPVOID VirtualAddress; unsigned long long NumberOfBytes; };
using pfn_PrefetchVirtualMemory_ = BOOL (OKW_API*)(HANDLE, unsigned long long, WIN32_MEMORY_RANGE_ENTRY_*, ULONG);
using pfn_SetProcessInformation_ = BOOL (OKW_API*)(HANDLE, int, LPVOID, DWORD);
using pfn_NtQueryInformationByName_ = long (OKW_API*)(void* attributes, void* status, void* info, ULONG length, int cls);
// Constants and not enumerators: each is combined with this file's older
// constants, and two enumerations are not combined.
inline constexpr DWORD MEM_RESERVE_PLACEHOLDER_  = 0x00040000u;
inline constexpr DWORD MEM_REPLACE_PLACEHOLDER_  = 0x00004000u;
inline constexpr DWORD MEM_PRESERVE_PLACEHOLDER_ = 0x00000002u;

// ── ws2_32: this system's network interface ─────────────────────────────────
//
// NOT DECLARED AS IMPORTS AND NOT LINKED, AND THE REASON IS A COLLISION
// RATHER THAN A PREFERENCE.
//
// This library's names ARE the BSD names --- `bind', `listen', `accept',
// `connect'. So does the C library above this implementation: openkal-musl
// compiles musl's own `src/network/*.c', which define those names and route
// them through this port. Naming `-lws2_32' on the link line puts BOTH
// definitions in one program:
//
//     ld.exe: libws2_32.a(libws2_32s00165.o): multiple definition of `connect';
//             musl/src/network/connect.o: first defined here
//
// Measured on the first run of this change, on the GNU/PE row of the C
// library's own continuous integration. It is not an ordering problem: an
// import library's member defines the thunk AND the `__imp_' pointer together,
// so reaching for either brings both.
//
// THE NAMES ARE THEREFORE REACHED AT RUN TIME, THROUGH THE LIBRARY'S OWN
// LOADER. Nothing of ws2_32 enters this program's symbol table, so the C
// library above keeps its `bind' and this implementation still reaches the
// system's. `ws2_32.dll' is a core component of every installation of this
// system, and src/endpoint.h states what happens if it is somehow absent.
//
// AND THREE CONSTANTS DIFFER FROM THE OTHER SYSTEMS' WITHOUT ANNOUNCING IT:
// `AF_INET6' is 23 here, 30 on macOS and 10 on Linux; `SOL_SOCKET' is 0xffff
// here and on macOS and 1 on Linux; and this system's `poll' has no bit named
// POLLIN --- what it has is POLLRDNORM, and a caller that passed the Linux
// value would be asking about out-of-band data.
//
// A socket address here has no length byte, unlike macOS: the family occupies
// two bytes, as on Linux.

// UINT_PTR on this ABI. It is a handle value and is used as one below.
using SOCKET = unsigned long long;

inline const SOCKET INVALID_SOCKET = static_cast<SOCKET>(-1);

enum : int {
    AF_INET_ = 2, AF_INET6_ = 23,
    SOCK_STREAM_ = 1, SOCK_DGRAM_ = 2,
    IPPROTO_TCP_ = 6, IPPROTO_UDP_ = 17,
    SD_RECEIVE_ = 0, SD_SEND_ = 1, SD_BOTH_ = 2,
    // Version 0.13: every socket this implementation makes is overlapped, so
    // that its two directions transfer through their own OVERLAPPED rather than
    // contend for the one completion event a synchronous handle has.
    WSA_FLAG_OVERLAPPED_ = 0x01,
};

// What this system's `poll' names its bits. POLLRDNORM and POLLWRNORM are what
// "there is ordinary data to read" and "an ordinary write would proceed" are
// called here; POLLIN as a name exists and includes a band this implementation
// has no operation for.
enum : short {
    POLLRDNORM_ = 0x0100, POLLWRNORM_ = 0x0010,
    POLLERR_ = 0x0001, POLLHUP_ = 0x0002, POLLNVAL_ = 0x0004,
};

struct WSAPOLLFD_ { SOCKET fd; short events; short revents; };

// This system's socket addresses. The family occupies two bytes and the
// structure carries no length of its own.
struct ksockaddr_in {
    unsigned short family;
    unsigned short port;        // network order
    DWORD          addr;        // network order
    unsigned char  zero[8];
};

struct ksockaddr_in6 {
    unsigned short family;
    unsigned short port;        // network order
    DWORD          flowinfo;
    unsigned char  addr[16];
    DWORD          scope_id;
};

struct ksockaddr_storage { unsigned char pad[128]; };

// One buffer, for the overlapped forms of send and receive. Version 0.13.
struct WSABUF_ { DWORD len; char* buf; };

// The shapes of the calls, so that a pointer obtained at run time is still
// type-checked. THE LAYOUT RULE OF THIS FILE APPLIES HERE TOO: a signature
// that is wrong does not fail to compile, because nothing checks it against the
// system --- it produces a call with the wrong arguments in the wrong places.
using pfn_WSAStartup      = int    (OKW_API*)(WORD, void*);
using pfn_WSAGetLastError = int    (OKW_API*)(void);
using pfn_WSASocketW      = SOCKET (OKW_API*)(int, int, int, void*, unsigned, DWORD);
using pfn_closesocket     = int    (OKW_API*)(SOCKET);
using pfn_bind            = int    (OKW_API*)(SOCKET, const void*, int);
using pfn_listen          = int    (OKW_API*)(SOCKET, int);
using pfn_accept          = SOCKET (OKW_API*)(SOCKET, void*, int*);
using pfn_connect         = int    (OKW_API*)(SOCKET, const void*, int);
using pfn_shutdown        = int    (OKW_API*)(SOCKET, int);
using pfn_getsockname     = int    (OKW_API*)(SOCKET, void*, int*);
using pfn_getpeername     = int    (OKW_API*)(SOCKET, void*, int*);
using pfn_sendto          = int    (OKW_API*)(SOCKET, const char*, int, int, const void*, int);
using pfn_recvfrom        = int    (OKW_API*)(SOCKET, char*, int, int, void*, int*);
using pfn_WSAPoll         = int    (OKW_API*)(WSAPOLLFD_*, ULONG, int);
// Version 0.13: the overlapped forms, so that a datagram socket's send and
// receive transfer through their own OVERLAPPED rather than the one completion
// event a synchronous handle's `sendto'/`recvfrom' would contend upon.
using pfn_WSASendTo   = int (OKW_API*)(SOCKET, WSABUF_*, DWORD, DWORD*, DWORD,
                                       const void*, int, OVERLAPPED*, LPVOID);
using pfn_WSARecvFrom = int (OKW_API*)(SOCKET, WSABUF_*, DWORD, DWORD*, DWORD*,
                                       void*, int*, OVERLAPPED*, LPVOID);
