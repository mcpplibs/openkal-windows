// THE DIRECTORY THIS IMPLEMENTATION SUPPLIES AS `/etc' (0.23.4).
//
// A C library above openkal reads what it knows of the network from files under
// that name --- the name servers, the tables of hosts and services, the roots it
// trusts --- and this system keeps none of them there: it keeps them in its own
// stores and answers from them through its own resolver and its own verifier. A
// program built for openkal therefore found no name server (musl then asks
// 127.0.0.1) and no trust root, and reached no host. Measured on a Windows
// runner (mcpplibs/openkal#73): every request of an ok image ended after thirty
// seconds with no answer, and the same image reached every host within a
// second once these four files were where it looks.
//
// The specification leaves which directories a program receives, and their
// names, to the environment (fs.h, `kal_fs_preopen'), so this environment
// supplies one more: a directory of the user's, named `/etc', holding those
// files in the forms such a library reads, written from this system's state.
//
//     resolv.conf    the name servers of the interfaces that are up, and the
//                    suffixes this system searches
//     hosts          this system's table, and `localhost' where the table does
//                    not name it, since this system resolves that name itself
//     services       this system's table
//     ssl/cert.pem   the roots this system trusts for a server's
//                    authentication, in PEM
//
// WHEN. The first operation of a program that names something beneath the
// directory brings it up to date, and so does one five seconds after the last:
// the names are read from the system each time, the roots when the copy is a
// day old. A program that never reads the directory pays one opening at
// inception. A file is replaced whole --- written beside itself, then renamed
// over --- and only when what it would hold differs, so a reader sees the old
// contents or the new, and a copy this system could not read is left as it was
// rather than emptied.
//
// FROM LIBRARIES NOT EVERY PROGRAM LOADS. The interfaces' table and the
// certificate stores are in iphlpapi and crypt32. They are loaded from this
// system's directory when the directory is first brought up to date, so a
// program that never reads it never maps them.
#include "etc.h"
#include <openkal/env.h>
#include <openkal/memory.h>
#include <openkal/time.h>

namespace {

using okw_u8 = unsigned char;

// What `open' gave, set once before the table holding it is handed out.
void* volatile g_dir = nullptr;
// kal_time_monotonic() + 1 when the directory was last brought up to date;
// zero before the first time.
volatile long long g_refreshed = 0;
SRWLOCK_ g_lock{};

constexpr okw_u64 kNamesPeriod = 5ull * 1000000000ull;                // nanoseconds
constexpr okw_i64 kRootsPeriod = 24ll * 60 * 60 * 10000000;           // hundreds of nanoseconds
// The most name servers such a library reads (musl's MAXNS), and the longest
// search line it keeps (it drops a line of 256 bytes or more).
constexpr unsigned kMaxNameServers = 3;
constexpr okw_uptr kMaxSearch = 255;
constexpr unsigned long kShareAll = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;

// --- text ---------------------------------------------------------------------

// What a file will hold, in storage obtained as it grows.
struct text {
    char* p = nullptr;
    okw_uptr n = 0, cap = 0;
    bool failed = false;

    text() = default;
    text(const text&) = delete;
    text& operator=(const text&) = delete;
    ~text() { if (p) kal_free(p, cap, 1); }

    bool room(okw_uptr more) {
        if (failed) return false;
        if (more <= cap - n) return true;
        okw_uptr c = cap ? cap : 1024;
        while (c - n < more) c *= 2;
        char* q = static_cast<char*>(kal_alloc(c, 1));
        if (!q) { failed = true; return false; }
        for (okw_uptr i = 0; i < n; ++i) q[i] = p[i];
        if (p) kal_free(p, cap, 1);
        p = q;
        cap = c;
        return true;
    }
    void put(const char* s, okw_uptr len) {
        if (!room(len)) return;
        for (okw_uptr i = 0; i < len; ++i) p[n + i] = s[i];
        n += len;
    }
    void put(const char* s) { put(s, okw::length(s)); }
    void put(char c) { put(&c, 1); }
    void decimal(unsigned v) {
        char b[12]; int k = 0;
        do { b[k++] = static_cast<char>('0' + v % 10); v /= 10; } while (v);
        while (k) put(b[--k]);
    }
    void hex(unsigned v) {
        char b[8]; int k = 0;
        do { b[k++] = "0123456789abcdef"[v & 15]; v >>= 4; } while (v);
        while (k) put(b[--k]);
    }
};

// --- the directory's files ----------------------------------------------------

// A name beneath a directory, as the object manager takes it; with a suffix for
// the name a file is written under beside the one it replaces.
struct name16 {
    wchar_t buffer[64];
    okw::unicode_string string;
    explicit name16(const wchar_t* a, const wchar_t* b = nullptr) {
        unsigned k = 0;
        for (const wchar_t* q = a; *q && k < 63; ++q) buffer[k++] = *q;
        for (const wchar_t* q = b; q && *q && k < 63; ++q) buffer[k++] = *q;
        buffer[k] = 0;
        string.length = string.maximum = static_cast<unsigned short>(k * sizeof(wchar_t));
        string.buffer = buffer;
    }
};

long open_in(void* dir, const name16& name, unsigned long access, unsigned long disposition,
             unsigned long options, unsigned long share, void** out) {
    okw::object_attributes attrs{};
    attrs.length = sizeof attrs;
    attrs.root_directory = dir;
    attrs.object_name = const_cast<okw::unicode_string*>(&name.string);
    attrs.attributes = okw::obj_case_insensitive;
    okw::io_status_block status{};
    return okw::NtCreateFile(out, access | SYNCHRONIZE, &attrs, &status, nullptr, FILE_ATTRIBUTE_NORMAL,
                             share, disposition, options | okw::file_synchronous_io_nonalert, nullptr, 0);
}

// A directory beneath `dir', made where it is absent.
void* subdirectory(void* dir, const wchar_t* name) {
    void* h = nullptr;
    return okw::ok(open_in(dir, name16(name), FILE_LIST_DIRECTORY | GENERIC_READ, okw::file_open_if,
                           okw::file_directory_file, kShareAll, &h)) ? h : nullptr;
}

// The whole of a file opened for reading.
bool read_all(void* h, text& out) {
    okw::io_status_block s{};
    okw::file_standard_information standard{};
    if (!okw::ok(okw::NtQueryInformationFile(h, &s, &standard, sizeof standard,
                                             okw::file_standard_information_class)))
        return false;
    // The files read here are tables of some kilobytes and a bundle of roots of
    // about one megabyte; a file beyond this bound is none of them.
    if (standard.end_of_file < 0 || standard.end_of_file > (16ll << 20)) return false;
    const okw_uptr size = static_cast<okw_uptr>(standard.end_of_file);
    if (!out.room(size)) return false;
    okw_uptr got = 0;
    while (got < size) {
        DWORD k = 0;
        if (!ReadFile(h, out.p + out.n + got, static_cast<DWORD>(size - got), &k, nullptr) || k == 0) break;
        got += k;
    }
    out.n += got;
    return got == size;
}

// Whether `name' beneath `dir' holds exactly `want'.
bool holds(void* dir, const wchar_t* name, const text& want) {
    void* h = nullptr;
    if (!okw::ok(open_in(dir, name16(name), FILE_GENERIC_READ, okw::file_open,
                         okw::file_non_directory_file, kShareAll, &h)))
        return false;
    text have;
    bool same = read_all(h, have) && have.n == want.n;
    for (okw_uptr i = 0; same && i < want.n; ++i) same = have.p[i] == want.p[i];
    okw::NtClose(h);
    return same;
}

// The renaming record of the extended class (Windows 10 1709), whose flags let
// a name another handle holds open be replaced; the record of the older class
// is refused then, and is the same record with one byte for its flag.
struct file_rename_information_ex {
    unsigned long flags;
    void*         root_directory;
    unsigned long file_name_length;
    wchar_t       file_name[1];
};
static_assert(sizeof(file_rename_information_ex) == sizeof(okw::file_rename_information),
              "the two renaming records have one layout");
constexpr int file_rename_information_ex_class = 65;
constexpr unsigned long rename_replace_if_exists = 0x1, rename_posix_semantics = 0x2;

// `name' beneath `dir' replaced whole by `t': written under a name of this
// thread's beside it, then renamed over it. Where either fails the name keeps
// what it held and what was written beside it is removed.
void replace(void* dir, const wchar_t* name, const text& t) {
    if (t.failed) return;
    wchar_t suffix[32];
    unsigned k = 0;
    const auto digits = [&](unsigned long v) {
        wchar_t b[12]; int m = 0;
        do { b[m++] = static_cast<wchar_t>(L'0' + v % 10); v /= 10; } while (v);
        while (m) suffix[k++] = b[--m];
    };
    suffix[k++] = L'.';
    digits(GetCurrentProcessId());
    suffix[k++] = L'-';
    digits(GetCurrentThreadId());
    for (const wchar_t* q = L".new"; *q; ++q) suffix[k++] = *q;
    suffix[k] = 0;

    void* h = nullptr;
    if (!okw::ok(open_in(dir, name16(name, suffix), FILE_GENERIC_WRITE | DELETE, okw::file_overwrite_if,
                         okw::file_non_directory_file, 0, &h)))
        return;
    okw_uptr put = 0;
    while (put < t.n) {
        const okw_uptr left = t.n - put;
        DWORD wrote = 0;
        if (!WriteFile(h, t.p + put, static_cast<DWORD>(left > 0x40000000u ? 0x40000000u : left), &wrote, nullptr)
            || wrote == 0)
            break;
        put += wrote;
    }
    bool renamed = false;
    if (put == t.n) {
        const name16 target(name);
        alignas(8) unsigned char record[sizeof(file_rename_information_ex) + sizeof target.buffer];
        auto* ex = reinterpret_cast<file_rename_information_ex*>(record);
        ex->flags = rename_replace_if_exists | rename_posix_semantics;
        ex->root_directory = dir;
        ex->file_name_length = target.string.length;
        for (unsigned i = 0; i < target.string.length / sizeof(wchar_t); ++i) ex->file_name[i] = target.buffer[i];
        const unsigned long size = static_cast<unsigned long>(sizeof(file_rename_information_ex)
                                                              + target.string.length);
        okw::io_status_block s{};
        long r = okw::NtSetInformationFile(h, &s, ex, size, file_rename_information_ex_class);
        constexpr long invalid_info_class = static_cast<long>(0xC0000003);
        constexpr long invalid_parameter  = static_cast<long>(0xC000000D);
        constexpr long not_supported      = static_cast<long>(0xC00000BB);
        if (r == invalid_info_class || r == invalid_parameter || r == not_supported
            || r == okw::status_not_implemented) {
            // The older record's one byte is the low byte of the flags word.
            ex->flags = rename_replace_if_exists;
            r = okw::NtSetInformationFile(h, &s, record, size, okw::file_rename_information_class);
        }
        renamed = okw::ok(r);
    }
    if (!renamed) {
        okw::io_status_block s{};
        okw::file_disposition_information gone{ 1 };
        okw::NtSetInformationFile(h, &s, &gone, sizeof gone, okw::file_disposition_information_class);
    }
    okw::NtClose(h);
}

// How long ago `name' beneath `dir' was written, in hundreds of nanoseconds;
// negative where it is absent. A time after now --- a clock set back since ---
// is not taken for a recent one.
okw_i64 age(void* dir, const wchar_t* name) {
    void* h = nullptr;
    if (!okw::ok(open_in(dir, name16(name), FILE_READ_ATTRIBUTES, okw::file_open,
                         okw::file_non_directory_file, kShareAll, &h)))
        return -1;
    okw::io_status_block s{};
    okw::file_basic_information basic{};
    const bool known = okw::ok(okw::NtQueryInformationFile(h, &s, &basic, sizeof basic,
                                                           okw::file_basic_information_class));
    okw::NtClose(h);
    if (!known) return -1;
    FILETIME now{};
    GetSystemTimePreciseAsFileTime(&now);
    const okw_i64 t = static_cast<okw_i64>((static_cast<okw_u64>(now.dwHighDateTime) << 32) | now.dwLowDateTime);
    return t >= basic.last_write_time ? t - basic.last_write_time : kRootsPeriod;
}

// --- this system's own ----------------------------------------------------------

// A name in one of this system's libraries that not every program loads,
// loaded from this system's directory and from nowhere else: neither library
// is one the loader keeps by name, and one found by searching could be any file
// of that name placed before it.
void* library_function(const wchar_t* library, const char* name) {
    constexpr DWORD load_library_search_system32 = 0x00000800;
    HANDLE lib = LoadLibraryExW(library, nullptr, load_library_search_system32);
    return lib ? GetProcAddress(lib, name) : nullptr;
}

// One of this system's tables, `drivers\etc\<name>' in its directory: 1 read,
// 0 absent, -1 present and not read.
int system_table(const wchar_t* name, text& out) {
    wchar_t path[320];
    const DWORD n = GetSystemDirectoryW(path, 260);
    if (n == 0 || n >= 260) return -1;
    okw_uptr k = n;
    for (const wchar_t* q = L"\\drivers\\etc\\"; *q; ++q) path[k++] = *q;
    for (const wchar_t* q = name; *q && k < 319; ++q) path[k++] = *q;
    path[k] = 0;
    HANDLE h = CreateFileW(path, GENERIC_READ, kShareAll, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        const DWORD e = GetLastError();
        return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND ? 0 : -1;
    }
    const bool read = read_all(h, out);
    CloseHandle(h);
    return read ? 1 : -1;
}

// --- resolv.conf ----------------------------------------------------------------

// The records GetAdaptersAddresses writes, as far as they are read here. The
// layout is the one iphlpapi's own header declares for 64-bit code
// (IP_ADAPTER_DNS_SERVER_ADDRESS_XP, IP_ADAPTER_ADDRESSES_LH as far as
// Ipv6Metric), measured against it: the server's address at 16, the servers at
// 48, the suffix at 56, the kind at 100, the state at 104, the metrics at 216
// and 220.
struct name_server_record {
    unsigned long length, reserved;
    name_server_record* next;
    const okw_u8* address;          // SOCKET_ADDRESS
    int address_length;
};
static_assert(sizeof(name_server_record) == 32, "IP_ADAPTER_DNS_SERVER_ADDRESS_XP");

struct interface_record {
    unsigned long length, index;
    interface_record* next;
    char* adapter_name;
    void* first_unicast;
    void* first_anycast;
    void* first_multicast;
    name_server_record* first_name_server;
    wchar_t* dns_suffix;
    wchar_t* description;
    wchar_t* friendly_name;
    okw_u8 physical_address[8];
    unsigned long physical_address_length;
    unsigned long flags;
    unsigned long mtu;
    unsigned long kind;             // IfType
    int state;                      // OperStatus
    unsigned long ipv6_index;
    unsigned long zone_indices[16];
    void* first_prefix;
    okw_u64 transmit_speed, receive_speed;
    void* first_wins_server;
    void* first_gateway;
    unsigned long ipv4_metric, ipv6_metric;
};
static_assert(sizeof(interface_record) == 224, "IP_ADAPTER_ADDRESSES_LH as far as Ipv6Metric");

using get_adapters_addresses_fn = unsigned long (OKW_API*)(unsigned long, unsigned long, void*, void*,
                                                           unsigned long*);
using get_computer_name_ex_fn = BOOL (OKW_API*)(int, wchar_t*, DWORD*);

struct name_server { okw_u8 family; okw_u8 bytes[16]; unsigned long metric; };

// A suffix added to the search line: once, in the characters a name of the
// network has, and only while the line stays within what a library keeps. A
// final dot is dropped, and a suffix that is nothing else --- the root, which
// Wine reports for a host that searches none --- is not one.
void add_suffix(char* line, okw_uptr& len, const wchar_t* s) {
    okw_uptr n = 0;
    while (s[n]) ++n;
    while (n > 0 && s[n - 1] == L'.') --n;
    if (n == 0 || n > kMaxSearch) return;
    char a[kMaxSearch + 1];
    for (okw_uptr i = 0; i < n; ++i) {
        wchar_t c = s[i];
        if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c + 32);
        if (!((c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9') || c == L'-' || c == L'.' || c == L'_'))
            return;
        a[i] = static_cast<char>(c);
    }
    for (okw_uptr i = 0; i < len;) {
        okw_uptr j = i;
        while (j < len && line[j] != ' ') ++j;
        bool same = j - i == n;
        for (okw_uptr m = 0; same && m < n; ++m) same = line[i + m] == a[m];
        if (same) return;
        i = j + 1;
    }
    if (len + (len ? 1 : 0) + n > kMaxSearch) return;
    if (len) line[len++] = ' ';
    for (okw_uptr i = 0; i < n; ++i) line[len++] = a[i];
}

// This system's name servers and the suffixes it searches, as resolv.conf.
// False where the system could not be asked, and the copy is then left as it is.
bool name_servers(text& out) {
    const auto get = reinterpret_cast<get_adapters_addresses_fn>(
        library_function(L"iphlpapi.dll", "GetAdaptersAddresses"));
    if (!get) return false;

    char search[kMaxSearch + 1];
    okw_uptr search_len = 0;
    // The machine's own suffix first, as this system searches it first.
    if (const auto own = reinterpret_cast<get_computer_name_ex_fn>(
            okw::system_function(L"kernel32.dll", "GetComputerNameExW"))) {
        wchar_t domain[256];
        DWORD n = 255;
        if (own(2 /* ComputerNameDnsDomain */, domain, &n) && n < 256) {
            domain[n] = 0;
            add_suffix(search, search_len, domain);
        }
    }

    // Neither the unicast, anycast nor multicast addresses, nor the names shown
    // to a person: the servers and the suffixes are what is read.
    constexpr unsigned long kFlags = 0x1 | 0x2 | 0x4 | 0x20;
    constexpr unsigned long kBufferOverflow = 111;   // ERROR_BUFFER_OVERFLOW
    unsigned long size = 16 * 1024;
    void* records = nullptr;
    okw_uptr held = 0;
    unsigned long r = kBufferOverflow;
    for (int attempt = 0; attempt < 4 && r == kBufferOverflow; ++attempt) {
        if (records) kal_free(records, held, 8);
        held = size;
        records = kal_alloc(held, 8);
        if (!records) return false;
        r = get(0 /* AF_UNSPEC */, kFlags, nullptr, records, &size);
    }
    constexpr unsigned long kNoData = 232;   // ERROR_NO_DATA: no interface at all
    if (r != 0 && r != kNoData) {
        kal_free(records, held, 8);
        return false;
    }

    name_server found[16];
    unsigned count = 0;
    for (auto* a = r == 0 ? static_cast<const interface_record*>(records) : nullptr; a; a = a->next) {
        if (a->state != 1 /* IfOperStatusUp */ || a->kind == 24 /* software loopback */) continue;
        bool serves = false;
        for (const name_server_record* d = a->first_name_server; d; d = d->next) {
            if (!d->address || d->address_length < 2) continue;
            name_server s;
            const unsigned family = d->address[0] | (static_cast<unsigned>(d->address[1]) << 8);
            if (family == 2 && d->address_length >= 8) {                 // AF_INET
                s.family = 4;
                for (int i = 0; i < 16; ++i) s.bytes[i] = i < 4 ? d->address[4 + i] : 0;
                s.metric = a->ipv4_metric;
            } else if (family == 23 && d->address_length >= 24) {        // AF_INET6
                s.family = 6;
                for (int i = 0; i < 16; ++i) s.bytes[i] = d->address[8 + i];
                // Link-local (fe80::/10) means nothing without its interface,
                // and site-local (fec0::/10) is what this system lists for an
                // interface given no server; neither is written.
                if (s.bytes[0] == 0xfe && (s.bytes[1] & 0x80) != 0) continue;
                s.metric = a->ipv6_metric;
            } else {
                continue;
            }
            bool unspecified = true;
            for (int i = 0; i < 16; ++i) unspecified = unspecified && s.bytes[i] == 0;
            if (unspecified) continue;
            serves = true;
            bool seen = false;
            for (unsigned i = 0; i < count && !seen; ++i) {
                seen = found[i].family == s.family;
                for (int b = 0; seen && b < 16; ++b) seen = found[i].bytes[b] == s.bytes[b];
            }
            if (!seen && count < 16) found[count++] = s;
        }
        if (serves && a->dns_suffix) add_suffix(search, search_len, a->dns_suffix);
    }
    kal_free(records, held, 8);

    // In the order this system asks them: by the metric of the interface each
    // came from, and in the interface's own order within it.
    for (unsigned i = 1; i < count; ++i) {
        const name_server s = found[i];
        unsigned j = i;
        while (j > 0 && found[j - 1].metric > s.metric) { found[j] = found[j - 1]; --j; }
        found[j] = s;
    }
    // IPV4 ALONE WHERE THERE IS ONE. A library given a server of each family asks
    // all of them from one IPv6 socket, the IPv4 ones mapped into it, and a
    // socket of this system's carries IPv6 alone unless it is told otherwise ---
    // so a file naming both could leave the IPv4 servers unasked.
    bool ipv4 = false;
    for (unsigned i = 0; i < count; ++i) ipv4 = ipv4 || found[i].family == 4;

    out.put("# This system's name servers, written by openkal-windows.\n");
    unsigned written = 0;
    for (unsigned i = 0; i < count && written < kMaxNameServers; ++i) {
        if ((found[i].family == 4) != ipv4) continue;
        out.put("nameserver ");
        if (found[i].family == 4) {
            for (int b = 0; b < 4; ++b) { if (b) out.put('.'); out.decimal(found[i].bytes[b]); }
        } else {
            for (int g = 0; g < 8; ++g) {
                if (g) out.put(':');
                out.hex((static_cast<unsigned>(found[i].bytes[2 * g]) << 8) | found[i].bytes[2 * g + 1]);
            }
        }
        out.put('\n');
        ++written;
    }
    if (written == 0) out.put("# This system names no name server.\n");
    if (search_len) { out.put("search "); out.put(search, search_len); out.put('\n'); }
    return !out.failed;
}

// --- hosts ----------------------------------------------------------------------

// Whether a table maps `localhost': a line whose fields after the address name
// it, outside a comment.
bool maps_localhost(const text& t) {
    const auto blank = [](char c) { return c == ' ' || c == '\t' || c == '\r'; };
    for (okw_uptr i = 0; i < t.n;) {
        okw_uptr end = i;
        while (end < t.n && t.p[end] != '\n') ++end;
        okw_uptr stop = i;
        while (stop < end && t.p[stop] != '#') ++stop;
        unsigned field = 0;
        for (okw_uptr k = i; k < stop;) {
            while (k < stop && blank(t.p[k])) ++k;
            const okw_uptr s = k;
            while (k < stop && !blank(t.p[k])) ++k;
            if (k == s) break;
            if (field++ > 0 && k - s == 9) {
                bool same = true;
                for (okw_uptr m = 0; same && m < 9; ++m) {
                    char c = t.p[s + m];
                    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
                    same = c == "localhost"[m];
                }
                if (same) return true;
            }
        }
        i = end + 1;
    }
    return false;
}

// This system's table of hosts, and `localhost' where the table does not map
// it: this system resolves that name itself (its own table says so), and a
// library above openkal asks a name server for it otherwise. False where the
// table could not be read.
bool hosts(text& out) {
    text table;
    const int r = system_table(L"hosts", table);
    if (r < 0) return false;
    if (table.n) {
        out.put(table.p, table.n);
        if (table.p[table.n - 1] != '\n') out.put('\n');
    }
    if (!maps_localhost(table))
        out.put("# localhost, which this system resolves itself\n127.0.0.1 localhost\n::1 localhost\n");
    return !out.failed && !table.failed;
}

// --- ssl/cert.pem ---------------------------------------------------------------

struct certificate {                // CERT_CONTEXT
    unsigned long encoding;
    const okw_u8* encoded;
    unsigned long encoded_length;
    void* info;
    void* store;
};
static_assert(sizeof(certificate) == 40, "CERT_CONTEXT");
struct key_usage { unsigned long count; char** identifiers; };   // CERT_ENHKEY_USAGE

struct crypt {
    void* (OKW_API* open_store)(const char*, unsigned long, void*, unsigned long, const void*) = nullptr;
    BOOL (OKW_API* close_store)(void*, unsigned long) = nullptr;
    const certificate* (OKW_API* next)(void*, const certificate*) = nullptr;
    const certificate* (OKW_API* find)(void*, unsigned long, unsigned long, unsigned long, const void*,
                                       const certificate*) = nullptr;
    BOOL (OKW_API* release)(const certificate*) = nullptr;
    BOOL (OKW_API* usage)(const certificate*, unsigned long, key_usage*, DWORD*) = nullptr;

    bool load() {
        const auto f = [](const char* name) { return library_function(L"crypt32.dll", name); };
        open_store  = reinterpret_cast<decltype(open_store)>(f("CertOpenStore"));
        close_store = reinterpret_cast<decltype(close_store)>(f("CertCloseStore"));
        next        = reinterpret_cast<decltype(next)>(f("CertEnumCertificatesInStore"));
        find        = reinterpret_cast<decltype(find)>(f("CertFindCertificateInStore"));
        release     = reinterpret_cast<decltype(release)>(f("CertFreeCertificateContext"));
        usage       = reinterpret_cast<decltype(usage)>(f("CertGetEnhancedKeyUsage"));
        return open_store && close_store && next && find && release && usage;
    }

    // A system store, opened to be read: the user's (0x10000) or the
    // machine's (0x20000).
    void* store(unsigned long where, const wchar_t* name) const {
        constexpr unsigned long read_only = 0x8000, existing = 0x4000;
        return open_store(reinterpret_cast<const char*>(10) /* CERT_STORE_PROV_SYSTEM_W */, 0, nullptr,
                          where | read_only | existing, name);
    }

    bool contains(void* s, const certificate* c) const {
        if (!s) return false;
        const certificate* found = find(s, 0x1 | 0x10000 /* X509 | PKCS#7 */, 0, 0xd0000 /* CERT_FIND_EXISTING */,
                                        c, nullptr);
        if (!found) return false;
        release(found);
        return true;
    }

    // Whether this system trusts the root for a server's authentication: one
    // that states no usage serves every one, and one that states some must name
    // it.
    bool for_servers(const certificate* c) const {
        DWORD size = 0;
        if (!usage(c, 0, nullptr, &size) || size < sizeof(key_usage)) return false;
        const okw_uptr held = size;
        auto* u = static_cast<key_usage*>(kal_alloc(held, 8));
        if (!u) return false;
        bool yes = false;
        if (usage(c, 0, u, &size)) {
            constexpr DWORD crypt_e_not_found = 0x80092004u;
            if (u->count == 0) yes = GetLastError() == crypt_e_not_found;
            for (unsigned long i = 0; i < u->count && !yes; ++i) {
                const char* id = u->identifiers[i];
                const char* want = "1.3.6.1.5.5.7.3.1";   // the server's authentication
                okw_uptr k = 0;
                while (id[k] && id[k] == want[k]) ++k;
                yes = id[k] == 0 && want[k] == 0;
            }
        }
        kal_free(u, held, 8);
        return yes;
    }
};

void pem(text& out, const okw_u8* der, okw_uptr n) {
    static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    out.put("-----BEGIN CERTIFICATE-----\n");
    okw_uptr column = 0;
    for (okw_uptr i = 0; i < n; i += 3) {
        const unsigned v = (static_cast<unsigned>(der[i]) << 16)
                         | (i + 1 < n ? static_cast<unsigned>(der[i + 1]) << 8 : 0u)
                         | (i + 2 < n ? static_cast<unsigned>(der[i + 2]) : 0u);
        const char quad[4] = { alphabet[(v >> 18) & 63], alphabet[(v >> 12) & 63],
                               i + 1 < n ? alphabet[(v >> 6) & 63] : '=',
                               i + 2 < n ? alphabet[v & 63] : '=' };
        out.put(quad, 4);
        if ((column += 4) == 64) { out.put('\n'); column = 0; }
    }
    if (column) out.put('\n');
    out.put("-----END CERTIFICATE-----\n");
}

// The roots this system trusts for a server's authentication: the user's
// trusted roots, which hold the machine's, then the machine's third-party roots
// that are not among them, less any this system disallows. False where none
// could be read, and the copy is then left as it is.
//
// A store is opened only where it exists. A logon whose own stores were never
// made --- measured under Wine, where the user's are absent until written ---
// is given the machine's.
bool roots(text& out) {
    crypt c;
    if (!c.load()) return false;
    constexpr unsigned long user = 0x10000, machine = 0x20000;
    void* trusted = c.store(user, L"ROOT");
    if (!trusted) trusted = c.store(machine, L"ROOT");
    void* third_party = c.store(machine, L"AuthRoot");
    void* disallowed = c.store(user, L"Disallowed");
    if (!disallowed) disallowed = c.store(machine, L"Disallowed");
    unsigned count = 0;
    void* const stores[2] = { trusted, third_party };
    for (int s = 0; s < 2; ++s) {
        if (!stores[s]) continue;
        for (const certificate* cert = c.next(stores[s], nullptr); cert; cert = c.next(stores[s], cert)) {
            if (s == 1 && c.contains(trusted, cert)) continue;
            if (c.contains(disallowed, cert) || !c.for_servers(cert)) continue;
            pem(out, cert->encoded, cert->encoded_length);
            ++count;
        }
    }
    void* const opened[3] = { trusted, third_party, disallowed };
    for (int s = 0; s < 3; ++s) if (opened[s]) c.close_store(opened[s], 0);
    return count > 0 && !out.failed;
}

// --- bringing the directory up to date ------------------------------------------

void refresh(void* dir) {
    {
        text t;
        if (name_servers(t) && !holds(dir, L"resolv.conf", t)) replace(dir, L"resolv.conf", t);
    }
    {
        text t;
        if (hosts(t) && !holds(dir, L"hosts", t)) replace(dir, L"hosts", t);
    }
    {
        text t;
        if (system_table(L"services", t) > 0 && !holds(dir, L"services", t)) replace(dir, L"services", t);
    }
    if (void* ssl = subdirectory(dir, L"ssl")) {
        const okw_i64 a = age(ssl, L"cert.pem");
        if (a < 0 || a >= kRootsPeriod) {
            text t;
            if (roots(t)) replace(ssl, L"cert.pem", t);
        }
        okw::NtClose(ssl);
    }
}

}  // namespace

namespace okw::etc {

void* open() {
    // The logon's local application data, as the environment names it.
    char value[1024];
    const kal_intptr n = kal_env_var("LOCALAPPDATA", 12, value, sizeof value);
    if (n <= 0 || static_cast<kal_uintptr>(n) >= sizeof value) return nullptr;
    wchar_t wide[1024];
    const int w = MultiByteToWideChar(CP_UTF8, 0, value, static_cast<int>(n), wide, 1023);
    if (w <= 0) return nullptr;
    wide[w] = 0;
    HANDLE base = CreateFileW(wide, FILE_LIST_DIRECTORY | GENERIC_READ, kShareAll, nullptr, OPEN_EXISTING,
                              FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (base == INVALID_HANDLE_VALUE) return nullptr;
    void* ours = subdirectory(base, L"openkal");
    CloseHandle(base);
    if (!ours) return nullptr;
    void* etc = subdirectory(ours, L"etc");
    okw::NtClose(ours);
    if (etc) g_dir = etc;
    return etc;
}

void before(void* root) {
    if (root == nullptr || root != g_dir) return;
    const long long last = okw::atomic::load(&g_refreshed);
    if (last != 0 && kal_time_monotonic() + 1 - static_cast<okw_u64>(last) < kNamesPeriod) return;
    AcquireSRWLockExclusive(&g_lock);
    // Another context may have brought it up to date while this one waited.
    if (okw::atomic::load(&g_refreshed) == last) {
        refresh(root);
        okw::atomic::store(&g_refreshed, static_cast<long long>(kal_time_monotonic() + 1));
    }
    ReleaseSRWLockExclusive(&g_lock);
}

}  // namespace okw::etc
