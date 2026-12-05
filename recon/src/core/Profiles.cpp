#include <random>
#include "Profiles.h"
#include "Config.h"
#include <windows.h>
#include <algorithm>

Profiles& Profiles::get() {
    static Profiles p;
    return p;
}

std::string Profiles::dir() const {
    char appdata[MAX_PATH] = {};
    if (!GetEnvironmentVariableA("APPDATA", appdata, MAX_PATH)) return {};
    std::string d = std::string(appdata) + "\\Vape";
    CreateDirectoryA(d.c_str(), nullptr);
    d += "\\profiles";
    CreateDirectoryA(d.c_str(), nullptr);
    return d;
}

std::string Profiles::pathOf(const Profile* p) const {
    return p ? dir() + "\\" + p->name : std::string();
}

void Profiles::init() {
    m_list.clear();
    m_current = nullptr;
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA((dir() + "\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            auto p = std::make_unique<Profile>();
            p->name = fd.cFileName;
            m_list.push_back(std::move(p));
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    const bool created = m_list.empty();
    if (created) {
        // RECON: first run. The original gets its list from the account document and, with
        // none, creates "default" on the first upload (FUN_140165780 -> FUN_140166090).
        auto p = std::make_unique<Profile>();
        p->name = "default";
        p->isDefault = true;
        m_list.push_back(std::move(p));
        m_current = m_list.front().get();
        // Carry over a pre-profiles config (%APPDATA%\Vape\guisettings) or write the defaults
        // now, so the profile exists on disk even if the process never exits cleanly.
        const std::string legacy = dir() + "\\..\\guisettings";
        if (!CopyFileA(legacy.c_str(), pathOf(m_current).c_str(), TRUE))
            Config::get().save();
    }
    for (auto& p : m_list) Config::get().readProfileMeta(pathOf(p.get()), p->isPublic, p->uuid);
    // FUN_140158850 builds the list by iterating the account document's "profiles" object,
    // which is keyed by uuid (FUN_1401582f0) and std::map-backed: the list comes out sorted by
    // uuid. The profile whose uuid equals "selecteduuid" is made current (FUN_140158f20) and
    // loaded (FUN_140166eb0; here by main.cpp's Config::load).
    std::stable_sort(m_list.begin(), m_list.end(),
                     [](const std::unique_ptr<Profile>& a, const std::unique_ptr<Profile>& b) {
                         return a->uuid < b->uuid;
                     });
    m_current = nullptr;
    for (auto& p : m_list)
        if (!m_selectedUuid.empty() && p->uuid == m_selectedUuid) m_current = p.get();
    // RECON: no account stand-in / no match (older recon data) -> the first profile, instead
    // of the original's "no current profile".
    if (!m_current) m_current = m_list.front().get();
}

Profile* Profiles::addDefault() {
    // RECON: file-per-name storage cannot hold a second profile named "default" (the original
    // creates a separate object with its own uuid). Rather than overwrite the existing
    // "default" file, nothing is created and the caller skips the save (the original never
    // saves on exit, which is where this is reached: current profile deleted, then exit).
    for (auto& p : m_list)
        if (p->name == "default") return nullptr;
    auto p = std::make_unique<Profile>();
    p->name = "default";
    p->isDefault = true;
    Profile* raw = p.get();
    m_list.push_back(std::move(p));
    m_current = raw;
    return raw;
}

// FUN_140162550: new profile from the "addprofile" input; FUN_1401660f0 serializes the
// current settings into it, then the list adds it and makes it current. No empty-name check.
Profile* Profiles::add(const std::string& name) {
    auto p = std::make_unique<Profile>();
    p->name = name;
    Profile* raw = p.get();
    m_list.push_back(std::move(p));
    m_current = raw;
    Config::get().save();
    return raw;
}

// FUN_140162320 result 1: save the current profile (FUN_1401665b0), load the clicked one
// (FUN_140166eb0), make it current (FUN_140158f20). The recon makes it current first because
// Config::load reads the current profile's file.
void Profiles::select(Profile* p) {
    if (!p) return;
    if (m_current) Config::get().save();
    m_current = p;
    Config::get().load();
}

// FUN_140162320 result 2 -> FUN_140158f40 after the grid loop: the list is rebuilt without p,
// current cleared when it was p, the object deleted (FUN_1401590f0). No save. The file delete
// is the recon's local storage.
void Profiles::remove(Profile* p) {
    if (!p) return;
    DeleteFileA(pathOf(p).c_str());
    if (m_current == p) m_current = nullptr;
    m_list.erase(std::remove_if(m_list.begin(), m_list.end(),
                                [&](const std::unique_ptr<Profile>& x) { return x.get() == p; }),
                 m_list.end());
}

// FUN_140162320 result 3: FUN_140167a50(p, !flag) (+0x68 and FUN_140166ce0 on p), then
// DAT_1404fdc79 = 1 and the timer DAT_1404fdd48 is reset; the sync thread FUN_140162d30 runs
// FUN_140165780 3 s later, which saves the CURRENT profile (FUN_1401665b0) and uploads the
// account document. RECON: done at once, without the delay or the upload.
void Profiles::setPublic(Profile* p, bool v) {
    if (!p) return;
    p->isPublic = v;
    if (p != m_current) Config::get().writeProfileMeta(p);
    Config::get().save();
}

// FUN_140165fe0. FUN_140167b80 builds a 0x9e0-byte generator object around a Mersenne
// Twister (FUN_140167c20 / FUN_140168230 seed it; UNSURE: exact seeding, a std::random_device
// seed_seq here). FUN_140167a80: 16 bytes, each 32-bit draw (FUN_140167cb0) supplying four
// bytes low byte first. FUN_140168120: byte 8 = (b & 0xbf) | 0x80, byte 6 = (b & 0x4f) | 0x40
// (0x4f as in the binary). FUN_140165e80: two lower-case hex digits per byte (FUN_140165e50:
// '0'+n / 'a'-10+n), '-' after bytes 3, 5, 7 and 9.
std::string newProfileUuid() {
    static std::mt19937 gen = [] {
        std::random_device rd;
        std::seed_seq seq{ rd(), rd(), rd(), rd(), rd(), rd(), rd(), rd() };
        return std::mt19937(seq);
    }();
    unsigned char b[16];
    unsigned int r = gen();
    for (int i = 0, k = 0; i < 16; ++i, ++k) {
        if (k == 4) { r = gen(); k = 0; }
        b[i] = static_cast<unsigned char>(r >> (k * 8));
    }
    b[8] = static_cast<unsigned char>((b[8] & 0xbf) | 0x80);
    b[6] = static_cast<unsigned char>((b[6] & 0x4f) | 0x40);
    auto hex = [](unsigned n) { return static_cast<char>(n < 10 ? n + 0x30 : n + 0x57); };
    std::string out;
    out.reserve(0x24);
    for (int i = 0; i < 16; ++i) {
        out += hex(b[i] >> 4);
        out += hex(b[i] & 0xf);
        if (i == 3 || i == 5 || i == 7 || i == 9) out += '-';
    }
    return out;
}
