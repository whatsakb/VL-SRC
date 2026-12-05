#pragma once
#include <string>
#include <vector>
#include <memory>

// A profile (0x88-byte object, ctor FUN_1401660f0): a name plus the settings JSON produced by
// FUN_1401665b0 ("modules", "macros", "search", "guisettings", "tgx", "tgy", "uuid",
// "is_public", "updated", ...). The ctor snapshots the current settings into the new profile.
struct Profile {
    std::string name;
    bool        isDefault = false;  // +0x20: ctor FUN_1401660f0 param 3 (1 from FUN_140166090 "default")
    bool        isPublic = false;   // +0x68 "is_public" (Public / Private button)
    std::string uuid;               // +0x48 "uuid": FUN_1401678b0 generates one when empty
    unsigned long long updated = 0; // +0x70 "updated": ms since 1970, set on every save
    // +0x28: the in-game GUI's layout -- an opaque C string (strdup, FUN_1402e7c94) from the
    // payload's 110 reply (FUN_1401815d0 -> FUN_140167880) or the profile JSON's "guisettings"
    // (FUN_140166eb0). Written back as "guisettings" by FUN_1401665b0 only when set.
    bool        hasGuiSettings = false;
    std::string guiSettings;
};

// FUN_140165fe0: random v4 UUID string (generator FUN_140167b80, bytes FUN_140167a80,
// version/variant FUN_140168120, text FUN_140165e80).
std::string newProfileUuid();

// Profile list (DAT_1404fdfc8 = FUN_1400115d0(main)): FUN_140158820 add,
// FUN_140158f20 set current, FUN_140158f40 remove, FUN_140004000 current.
// UNVERIFIED: where profiles are stored on disk; we keep one JSON file per profile in
// %APPDATA%\Vape\profiles\, and fall back to a "default" profile. Evidence: the only
// APPDATA strings (0x140425238..) are for \.minecraft\; no profile path string exists.
// FUN_1401582f0 builds a blob {"selecteduuid", "profiles", "global_options", "otherdata",
// "friends"} that FUN_140165780 sends on the server connection as message 0x32 (it creates
// a "default" profile first if there is none); FUN_1401654e0 receives it back (0x33/0x34)
// and loads it with FUN_140158850 / FUN_140159170. So the original keeps profiles on the
// server; a local file, if any, is written by virtualized code.
class Profiles {
public:
    static Profiles& get();

    void init();                                  // scan the profile directory
    std::vector<std::unique_ptr<Profile>>& list() { return m_list; }
    Profile* current() const { return m_current; }

    Profile* add(const std::string& name);        // snapshot current settings, make current
    // FUN_140165780's "no current profile" branch: new "default" (FUN_140166090), added and
    // made current. Does not save (the caller saves). nullptr (nothing created) when a profile
    // named "default" already exists (RECON, see Profiles.cpp).
    Profile* addDefault();
    // "selecteduuid" of the account document (FUN_140158850), read before init().
    void     setSelectedUuid(const std::string& u) { m_selectedUuid = u; }
    void     select(Profile* p);                  // save current, load p
    void     remove(Profile* p);
    void     setPublic(Profile* p, bool v);

    std::string pathOf(const Profile* p) const;

private:
    Profiles() = default;
    std::string dir() const;
    std::vector<std::unique_ptr<Profile>> m_list;
    Profile* m_current = nullptr;
    std::string m_selectedUuid;
};
