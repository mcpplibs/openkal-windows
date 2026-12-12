// openkal.secret on Windows --- Credential Manager (0.23.3, openkal 0.26.2).
//
// THE SYSTEM'S STORE FOR A USER'S SECRETS, REACHED AS EVERY PROGRAM OF IT
// REACHES IT. A generic credential (CRED_TYPE_GENERIC) is a blob kept for the
// user of the logon, encrypted with the user's key, and readable by any program
// that user runs --- which is the line openkal draws (clause 11, entry 67): the
// secret is the user's, not the program's. Nothing here asks a person anything;
// the four calls below never show a dialog.
//
// THE NAME IS ONE STRING HERE, AND IT IS MADE FROM THE TWO PARTS. A credential
// is identified by its target name alone: writing one target name with another
// user name replaces the first credential (measured on Windows Server 2022 and
// 2025). The target is `<service>:<account>' --- the spelling gh's keyring
// library writes for the same pair --- and the user name is the account. Two
// pairs that join to one string ("a:b" with "c", "a" with "b:c") are told apart
// by the user name: a put that would replace another pair's secret is
// kal_err_exists, and a get or a removal of a pair whose target holds another
// pair's secret finds nothing.
//
// KEPT BEYOND THE SESSION. `CRED_PERSIST_LOCAL_MACHINE': the credential stays on
// this machine across logons and is not carried to others with a roaming
// profile, as a secret a program keeps for its user on one machine should not
// be. A logon whose credentials last only as long as itself (CredGetSessionTypes
// answers less for a generic credential) keeps no store this interface opens.
//
// 2560 BYTES. The system's bound on a credential's blob (CRED_MAX_CREDENTIAL_BLOB_SIZE,
// five times 512; measured: 2560 written, 2561 refused with 1783). A longer
// secret is kal_err_no_space.
#if defined(_MSC_VER)
#pragma comment(lib, "advapi32.lib")
#endif

#include "win.h"
#include "internal.h"
#include <openkal/secret.h>


namespace {

constexpr DWORD kGeneric            = CRED_TYPE_GENERIC_;
constexpr DWORD kTypes              = CRED_TYPE_MAXIMUM_;
constexpr DWORD kPersistLocal       = CRED_PERSIST_LOCAL_MACHINE_;
constexpr DWORD kMaxBlob            = CRED_MAX_CREDENTIAL_BLOB_SIZE_;
constexpr DWORD kErrorNotFound      = 1168;   // ERROR_NOT_FOUND
constexpr DWORD kErrorNoLogon       = 1312;   // ERROR_NO_SUCH_LOGON_SESSION
constexpr DWORD kErrorInvalidParam  = 87;     // ERROR_INVALID_PARAMETER
constexpr DWORD kErrorBadUser       = 2202;   // ERROR_BAD_USERNAME
constexpr DWORD kErrorBadStub       = 1783;   // RPC_X_BAD_STUB_DATA: a blob larger than the bound

// UTF-8 text of 1 to 255 bytes with no control character (secret.h).
bool admissible(const char* p, kal_uintptr n) {
    if (p == nullptr || n == 0 || n > KAL_SECRET_NAME_MAX) return false;
    kal_uintptr i = 0;
    while (i < n) {
        const unsigned c = static_cast<unsigned char>(p[i]);
        if (c < 0x20 || c == 0x7f) return false;
        if (c < 0x80) { ++i; continue; }
        unsigned need; unsigned cp, least;
        if (c >= 0xc2 && c <= 0xdf)      { need = 1; cp = c & 0x1f; least = 0x80; }
        else if (c >= 0xe0 && c <= 0xef) { need = 2; cp = c & 0x0f; least = 0x800; }
        else if (c >= 0xf0 && c <= 0xf4) { need = 3; cp = c & 0x07; least = 0x10000; }
        else return false;
        if (n - i - 1 < need) return false;
        for (unsigned k = 1; k <= need; ++k) {
            const unsigned d = static_cast<unsigned char>(p[i + k]);
            if ((d & 0xc0) != 0x80) return false;
            cp = (cp << 6) | (d & 0x3f);
        }
        if (cp < least || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)) return false;
        i += need + 1;
    }
    return true;
}

// The two strings the system is given: `<service>:<account>' and the account.
// Each part is at most 255 bytes, so at most 255 units of this environment's.
struct names {
    wchar_t target[KAL_SECRET_NAME_MAX * 2 + 2];
    wchar_t user[KAL_SECRET_NAME_MAX + 1];
    bool ok = false;
    names(const char* service, kal_uintptr sn, const char* account, kal_uintptr an) {
        const int s = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, service, static_cast<int>(sn),
                                          target, static_cast<int>(KAL_SECRET_NAME_MAX));
        if (s <= 0) return;
        target[s] = L':';
        const int a = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, account, static_cast<int>(an),
                                          target + s + 1, static_cast<int>(KAL_SECRET_NAME_MAX));
        if (a <= 0) return;
        target[s + 1 + a] = 0;
        for (int k = 0; k < a; ++k) user[k] = target[s + 1 + k];
        user[a] = 0;
        ok = true;
    }
};

bool same(const wchar_t* a, const wchar_t* b) {
    if (a == nullptr || b == nullptr) return false;
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

int translate(DWORD e) {
    switch (e) {
        case kErrorNotFound: case kErrorNoLogon:            return kal_err_not_found;
        case ERROR_ACCESS_DENIED:                           return kal_err_permission;
        case kErrorInvalidParam: case kErrorBadUser:        return kal_err_invalid;
        case ERROR_NOT_ENOUGH_MEMORY: case ERROR_OUTOFMEMORY: return kal_err_no_memory;
        case kErrorBadStub:                                 return kal_err_no_space;
        default:                                            return kal_err_io;
    }
}

// The credential the target names, or null with the system's error.
CREDENTIALW_* read_target(const names& n, DWORD& error) {
    CREDENTIALW_* c = nullptr;
    if (CredReadW(n.target, kGeneric, 0, &c)) return c;
    error = GetLastError();
    return nullptr;
}

// A credential the system handed back is released with its blob overwritten:
// the blob is in this process's memory until the release.
void release(CREDENTIALW_* c) {
    if (c == nullptr) return;
    auto* b = reinterpret_cast<volatile BYTE*>(c->CredentialBlob);
    for (DWORD i = 0; b && i < c->CredentialBlobSize; ++i) b[i] = 0;
    CredFree(c);
}

// --- the stores ------------------------------------------------------------------
//
// A store holds nothing of the system's: every call above takes the user's
// logon from the calling thread. The handle is a slot and a generation all the
// same (clause 7.2), so that a store closed in one place and used in another is
// found stale rather than answered for.
constexpr int      kSlots = 16;
constexpr unsigned kIndexBits = 5;

// Words of every context (win.h's okw::atomic, which each compiler spells as
// its own instructions). A slot is taken by exchanging one into `open': the
// context that found zero there has it.
struct slot { volatile long long generation; volatile long long open; };
slot g_slots[kSlots];

bool live(kal_secret_store s) {
    const kal_uintptr index = s.h & ((kal_uintptr{1} << kIndexBits) - 1u);
    if (index == 0 || index > kSlots) return false;
    slot& sl = g_slots[index - 1];
    return okw::atomic::load(&sl.open) == 1 &&
           static_cast<kal_uintptr>(okw::atomic::load(&sl.generation)) == (s.h >> kIndexBits);
}

}  // namespace

extern "C" {

int kal_secret_open(kal_secret_store* out) {
    if (out == nullptr) return kal_err_invalid;
    // What this logon keeps a generic credential for: nothing at all, or only
    // until it ends, is no store a later session reads.
    DWORD persist[kTypes] = {};
    if (!CredGetSessionTypes(kTypes, persist)) return translate(GetLastError());
    if (persist[kGeneric] < kPersistLocal) return kal_err_not_found;
    for (int k = 0; k < kSlots; ++k) {
        if (okw::atomic::exchange(&g_slots[k].open, 1) == 0) {
            const long long g = okw::atomic::load(&g_slots[k].generation);
            out->h = (static_cast<kal_uintptr>(g) << kIndexBits) | static_cast<kal_uintptr>(k + 1);
            return kal_ok;
        }
    }
    return kal_err_no_memory;
}

void okw_secret_close(kal_secret_store s) {
    if (!live(s)) return;
    slot& sl = g_slots[(s.h & ((kal_uintptr{1} << kIndexBits) - 1u)) - 1];
    okw::atomic::fetch_add(&sl.generation, 1);
    okw::atomic::store(&sl.open, 0);
}

int kal_secret_put(kal_secret_store s, const char* service, kal_uintptr sn, const char* account, kal_uintptr an,
                   const void* secret, kal_uintptr len) {
    if (!admissible(service, sn) || !admissible(account, an) || (secret == nullptr && len != 0)) return kal_err_invalid;
    if (!live(s)) return kal_err_invalid;
    if (len > kMaxBlob) return kal_err_no_space;
    const names n(service, sn, account, an);
    if (!n.ok) return kal_err_invalid;
    DWORD error = 0;
    if (CREDENTIALW_* existing = read_target(n, error)) {
        const bool ours = same(existing->UserName, n.user);
        release(existing);
        if (!ours) return kal_err_exists;
    } else if (error != kErrorNotFound) {
        return translate(error);
    }
    CREDENTIALW_ c{};
    c.Type               = kGeneric;
    c.TargetName         = const_cast<LPWSTR>(n.target);
    c.UserName           = const_cast<LPWSTR>(n.user);
    c.CredentialBlobSize = static_cast<DWORD>(len);
    c.CredentialBlob     = static_cast<BYTE*>(const_cast<void*>(secret));
    c.Persist            = kPersistLocal;
    if (!CredWriteW(&c, 0)) return translate(GetLastError());
    return kal_ok;
}

kal_intptr kal_secret_get(kal_secret_store s, const char* service, kal_uintptr sn, const char* account, kal_uintptr an,
                          void* out, kal_uintptr cap) {
    if (!admissible(service, sn) || !admissible(account, an) || (out == nullptr && cap != 0)) return -kal_err_invalid;
    if (!live(s)) return -kal_err_invalid;
    const names n(service, sn, account, an);
    if (!n.ok) return -kal_err_invalid;
    DWORD error = 0;
    CREDENTIALW_* c = read_target(n, error);
    if (c == nullptr) return -translate(error);
    if (!same(c->UserName, n.user)) { release(c); return -kal_err_not_found; }
    const kal_uintptr length = c->CredentialBlobSize;
    const kal_uintptr k = length < cap ? length : cap;
    auto* to = static_cast<unsigned char*>(out);
    for (kal_uintptr i = 0; i < k; ++i) to[i] = c->CredentialBlob[i];
    release(c);
    return static_cast<kal_intptr>(length);
}

int kal_secret_remove(kal_secret_store s, const char* service, kal_uintptr sn, const char* account, kal_uintptr an) {
    if (!admissible(service, sn) || !admissible(account, an)) return kal_err_invalid;
    if (!live(s)) return kal_err_invalid;
    const names n(service, sn, account, an);
    if (!n.ok) return kal_err_invalid;
    DWORD error = 0;
    CREDENTIALW_* c = read_target(n, error);
    if (c == nullptr) return translate(error);
    const bool ours = same(c->UserName, n.user);
    release(c);
    if (!ours) return kal_err_not_found;
    if (!CredDeleteW(n.target, kGeneric, 0)) return translate(GetLastError());
    return kal_ok;
}

}  // extern "C"
