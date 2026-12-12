// openkal.secret on Windows (0.23.3, openkal 0.26.2): what the conformance
// suite does not observe because it is this system's --- the bound of 2560
// bytes, the target name and persistence a secret is written with, and two
// pairs that one target name would join. The store is the runner's own (a
// machine that exists for the run); every name here is this run's.
#include <cstdio>
#include <cstring>
#include <string>
#include "../src/win32.h"
#include <openkal/stream.h>
#include <openkal/secret.h>
#include <openkal/types.h>
import mcpplibs.mtest;

using namespace mcpplibs::mtest;

namespace {

std::wstring widen(const std::string& s) {
    std::wstring w(s.size(), L'\0');
    for (std::size_t i = 0; i < s.size(); ++i) w[i] = static_cast<wchar_t>(static_cast<unsigned char>(s[i]));
    return w;
}

}  // namespace

UTest secret_store_test{"secret_store", [] {
    kal_secret_store s{};
    const int rc = kal_secret_open(&s);
    expect(eq(rc, static_cast<int>(kal_ok))) << "the logon's credential store opens";
    if (rc != kal_ok) return;

    const std::string service = "openkal-windows-test";
    const std::string account = "acct-" + std::to_string(GetCurrentProcessId());

    // The bound the system keeps: 2560 bytes are kept, 2561 are not.
    std::string blob(2560, 'b');
    expect(eq(kal_secret_put(s, service.data(), service.size(), account.data(), account.size(), blob.data(), blob.size()),
              static_cast<int>(kal_ok))) << "a secret of 2560 bytes is kept";
    blob.push_back('c');
    expect(eq(kal_secret_put(s, service.data(), service.size(), account.data(), account.size(), blob.data(), blob.size()),
              static_cast<int>(kal_err_no_space))) << "one of 2561 bytes is kal_err_no_space";

    // What was written: the target `<service>:<account>', the account as the
    // user name, a generic credential kept on this machine.
    const std::wstring target = widen(service + ":" + account);
    CREDENTIALW_* c = nullptr;
    expect(CredReadW(target.c_str(), CRED_TYPE_GENERIC_, 0, &c) != 0) << "the credential is found under <service>:<account>";
    if (c) {
        expect(c->UserName != nullptr && widen(account) == c->UserName) << "its user name is the account";
        expect(eq(static_cast<unsigned>(c->Persist), static_cast<unsigned>(CRED_PERSIST_LOCAL_MACHINE_)))
            << "it is kept on this machine (CRED_PERSIST_LOCAL_MACHINE)";
        expect(eq(static_cast<unsigned>(c->CredentialBlobSize), 2560u)) << "the refused put left the kept secret as it was";
        CredFree(c);
    }

    // Two pairs one target name would join: the second is refused, not written
    // over the first; reading and removing it find nothing.
    const std::string s1 = service + ":x", a1 = account;
    const std::string s2 = service, a2 = "x:" + account;
    expect(eq(kal_secret_put(s, s1.data(), s1.size(), a1.data(), a1.size(), "one", 3), static_cast<int>(kal_ok)))
        << "the first pair is put";
    expect(eq(kal_secret_put(s, s2.data(), s2.size(), a2.data(), a2.size(), "two", 3), static_cast<int>(kal_err_exists)))
        << "the second pair, joined to the same target name, is kal_err_exists";
    char buf[16];
    expect(eq(kal_secret_get(s, s2.data(), s2.size(), a2.data(), a2.size(), buf, sizeof buf), -static_cast<kal_intptr>(kal_err_not_found)))
        << "the second pair has no secret";
    expect(eq(kal_secret_remove(s, s2.data(), s2.size(), a2.data(), a2.size()), static_cast<int>(kal_err_not_found)))
        << "and removing it removes nothing";
    const kal_intptr first = kal_secret_get(s, s1.data(), s1.size(), a1.data(), a1.size(), buf, sizeof buf);
    expect(first == 3 && std::memcmp(buf, "one", 3) == 0) << "the first pair's secret is as it was put";

    kal_secret_remove(s, s1.data(), s1.size(), a1.data(), a1.size());
    expect(eq(kal_secret_remove(s, service.data(), service.size(), account.data(), account.size()), static_cast<int>(kal_ok)))
        << "the secret is removed";
    expect(CredReadW(target.c_str(), CRED_TYPE_GENERIC_, 0, &c) == 0) << "and the credential is gone";

    kal_close(kal_handle{KAL_KIND_SECRET, (s).h});
    char again[4];
    expect(eq(kal_secret_get(s, service.data(), service.size(), account.data(), account.size(), again, sizeof again),
              -static_cast<kal_intptr>(kal_err_invalid))) << "a closed store is not a store";
}};
