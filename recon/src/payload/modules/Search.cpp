// Payload-side Search -- module id 0x8.
//
// slot 1 (FUN_1800e5450): running (+0x288) = true; start two threads.
// slot 3 (FUN_1800e54c0, disasm): running = false.
//
// FUN_1800e52e0 (scan thread): every 100 ms while running, FUN_1800e4520:
//   cube dx, dz, dy in [-Range, Range) around (int)player.pos (y innermost, then z, then x),
//   aborting when the module is disabled; for each non-zero block id that matches an ENABLED
//   search block, not already listed, closer than Range (FUN_18013d690) and exposed
//   (FUN_1800e4160): append {pos, colour, id, argb}.
// FUN_1800e5350 (maintenance thread): every 100 ms while running, FUN_1800e4a00:
//   - Only caves toggled (vs a function static initialised on the first call), or the
//     world's toString() no longer containing the remembered one (DAT_1802d7170) -> clear
//     the list. A resized search list (+0x18) also clears it, before the player check.
//   - drop entries whose block id changed or that are now beyond Range (dist cached +0x20).
//   - rescan a 14x14x14 cube (-7..6; `do .. while (i < 7)`) around the player: any block id in the search list,
//     exposed, not listed -> append (no Range test here, and no enabled test).
//   On exit both threads detach; the maintenance thread clears the list.
// FUN_1800e4160 (exposed): Only caves off -> true; else true if any of the 6 neighbours
//   (table DAT_1801f0340) has an id in {0, 8, 9, 30} (air, flowing water, water, web --
//   set built by FUN_1800022d0).
//
// slot 7 (FUN_1800e4210): PushLocalFrame(1000); render-state setup FUN_18015ff60; for each
// entry, refresh colour/visibility from the search list (argb too in overlay mode); skip
// entries whose block is disabled there; draw:
//   normal : FUN_180160a10 -- a 1x1x1 line box (24-vertex GL_LINES array) at the block,
//            camera-relative, colour r,g,b alpha 255.
//   overlay: FUN_180160890 -- project the block centre to window coords (gluProject on the
//            current matrices) into +0x28..+0x38 for the exe's external overlay feed.
// then restore: (> 0x22 glPopMatrix), depth mask on, depth test + texture on, lighting back
// if it was on, line smooth + blend off, glPopMatrix; PopLocalFrame.
#include "Search.h"
#include "ModuleUtil.h"
#include "../RenderState.h"
#include "../Api.h"
#include "../Bridge.h"
#include "../Helpers.h"
#include <windows.h>
#include <GL/gl.h>
#include <cmath>

namespace payload {

// DAT_1802d6f06: the only synchronisation the original has around +0x278. Writers: FUN_1800e4a00
// sets it around the world / Only-caves clear (1 at 0x1800e4da2, 0 at 0x1800e4dfc) and
// FUN_1800e5350 around the thread-exit clear (1 at 0x1800e53ab, 0 at 0x1800e5438). Its one
// reader is slot 7 (0x1800e42b4), re-read per entry, which skips the entry while it is set.
// Nothing else touches it: the resized-list clear (0x1800e4c67), the stale-entry erase, the
// appends of both threads, the GUI clear and the overlay copy (FUN_18015bfd0) run with no flag
// and no lock (no critical section / mutex / SRW call in any of those functions), so the
// list is shared unsynchronised between the render thread and the two worker threads, as in
// the original (same std::list at +0x278, size +0x280). The original byte is a plain global;
// std::atomic<bool> stands in for it so the compiler cannot cache the per-entry read.
static std::atomic<bool> g_searchClearing{false};

std::vector<int> Search::overlayWords() {
    auto* self = static_cast<Search*>(findModule(0x8));
    std::vector<int> w{0};
    if (!self) return w;
    for (const Found& f : self->m_found) {
        if (!f.visible) continue;
        w.push_back(static_cast<int>(f.sx));
        w.push_back(static_cast<int>(f.sy));
        w.push_back(static_cast<int>(f.sz));
        w.push_back(static_cast<int>(f.dist));
        w.push_back(static_cast<int>(f.argb));
        ++w[0];
    }
    return w;
}

Search::Search() : PayloadModule(0x8) {
    m_overlay.type = Setting::Bool;   m_overlay.idx = 0;   m_overlay.bValue = false;
    m_onlyCaves.type = Setting::Bool; m_onlyCaves.idx = 1; m_onlyCaves.bValue = false;
    m_range.type = Setting::Int;      m_range.idx = 0;     m_range.iValue = 50;
    addSetting(&m_overlay);
    addSetting(&m_onlyCaves);
    addSetting(&m_range);
}

void Search::onEnableJni(JNIEnv*) {
    m_running = true;
    HANDLE h = static_cast<HANDLE>(trackedThread(&Search::maintainThunk, this));
    if (h) CloseHandle(h);
    h = static_cast<HANDLE>(trackedThread(&Search::scanThunk, this));
    if (h) CloseHandle(h);
}

void Search::onDisableJni(JNIEnv*) { m_running = false; }

unsigned long __stdcall Search::maintainThunk(void* p) {
    auto* self = static_cast<Search*>(p);
    JNIEnv* env = nullptr;
    if (!g_vm || g_vm->AttachCurrentThread(reinterpret_cast<void**>(&env), nullptr) != JNI_OK)
        return 0;
    while (self->m_running) { Sleep(100); self->maintain(env); }
    g_searchClearing = true;    // 0x1800e53ab
    self->m_found.clear();      // entries freed one by one, then FUN_1800e5500
    g_searchClearing = false;   // 0x1800e5438
    g_vm->DetachCurrentThread();
    return 0;
}

unsigned long __stdcall Search::scanThunk(void* p) {
    auto* self = static_cast<Search*>(p);
    JNIEnv* env = nullptr;
    if (!g_vm || g_vm->AttachCurrentThread(reinterpret_cast<void**>(&env), nullptr) != JNI_OK)
        return 0;
    while (self->m_running) { Sleep(100); self->scan(env); }
    g_vm->DetachCurrentThread();
    return 0;
}

static const int kNeighbours[6][3] = {   // DAT_1801f0340
    {0, 1, 0}, {0, -1, 0}, {1, 0, 0}, {-1, 0, 0}, {0, 0, 1}, {0, 0, -1}};

bool Search::exposed(JNIEnv* env, jobject world, int x, int y, int z) const {
    if (!m_onlyCaves.bValue) return true;
    for (const auto& n : kNeighbours) {
        const int id = mu::blockIdAt(env, world, x + n[0], y + n[1], z + n[2]);
        if (id == 0 || id == 8 || id == 9 || id == 30) return true;
    }
    return false;
}

bool Search::listed(int x, int y, int z) {
    for (const Found& f : m_found) if (f.x == x && f.y == y && f.z == z) return true;
    return false;
}

static void playerPos(JNIEnv* env, jobject p, double& x, double& y, double& z) {
    // FUN_18013c030 / FUN_18013c1a0 / FUN_18013c4c0: > 0x22 getPositionVec() (acc 2 +0x178)
    // -> Vec3 acc 14 +0x10/+0x18/+0x20; else posX/Y/Z (acc 2 +0x20/+0x28/+0x30).
    if (g_api.version() > 0x22) {
        jobject v = env->CallObjectMethod(p, g_api.m(2, 0x178));
        x = v ? env->GetDoubleField(v, g_api.f(14, 0x10)) : 0.0;
        y = v ? env->GetDoubleField(v, g_api.f(14, 0x18)) : 0.0;
        z = v ? env->GetDoubleField(v, g_api.f(14, 0x20)) : 0.0;
        if (v) env->DeleteLocalRef(v);
        return;
    }
    x = env->GetDoubleField(p, g_api.f(2, 0x20));
    y = env->GetDoubleField(p, g_api.f(2, 0x28));
    z = env->GetDoubleField(p, g_api.f(2, 0x30));
}

// FUN_18013d690(player, x, y, z): re-reads the player position itself (FUN_18013c030 / 1a0 /
// 4c0 at 0x18013d6b9..0x18013d6d9), sums dy^2 + dx^2 + dz^2 in double, returns (float)sqrt.
static float distTo(JNIEnv* env, jobject p, double x, double y, double z) {
    double px, py, pz;
    playerPos(env, p, px, py, pz);
    const double dx = px - x, dy = py - y, dz = pz - z;
    return static_cast<float>(std::sqrt(dy * dy + dx * dx + dz * dz));
}

// Packing as at 0x1800e48c3 / 0x1800e512b / 0x1800e4321: ((b | 0xffffff00) << 8 | g) << 8 | r
// -- only b is confined to 8 bits; g and r are OR'd in unmasked.
static unsigned packArgb(int r, int g, int b) {
    return (((static_cast<unsigned>(b) | 0xffffff00u) << 8 | static_cast<unsigned>(g)) << 8) |
           static_cast<unsigned>(r);
}

static Search::Found makeFound(int x, int y, int z, int id, int r, int g, int b) {
    Search::Found f{};
    f.x = x; f.y = y; f.z = z; f.r = r; f.g = g; f.b = b; f.blockId = id;
    f.argb = packArgb(r, g, b);
    f.visible = true;   // RECON: the original leaves +0x20..+0x47 uninitialised (malloc)
    return f;
}

void Search::scan(JNIEnv* env) {
    env->PushLocalFrame(1000);
    JniRef mc(env, mu::minecraft(env));
    JniRef world(env, mu::field(env, mc.get(), g_api.f(0, 0x20)));
    JniRef player(env, mu::field(env, mc.get(), g_api.f(0, 0x18)));
    if (!world.isNull() && !player.isNull()) {
        const int R = m_range.iValue;
        for (int dx = -R; dx < R; ++dx)
        for (int dz = -R; dz < R; ++dz)
        for (int dy = -R; dy < R; ++dy) {
            // 0x1800e476b: disabled mid-scan jumps past the PopLocalFrame (0x1800e4991) straight
            // to the holder cleanup -- the local frame is left pushed (the thread then exits and
            // detaches). Kept as in the original.
            if (!enabled()) return;
            double px, py, pz;
            playerPos(env, player.get(), px, py, pz);
            const int x = static_cast<int>(px) + dx, y = static_cast<int>(py) + dy,
                      z = static_cast<int>(pz) + dz;
            const int id = mu::blockIdAt(env, world.get(), x, y, z);
            if (id == 0) continue;
            const SearchBlock* hit = nullptr;
            for (const SearchBlock& sb : g_searchBlocks)
                if (sb.enabled && sb.blockId == id) hit = &sb;
            if (!hit) continue;
            if (listed(x, y, z)) continue;
            if (distTo(env, player.get(), x, y, z) < static_cast<float>(R) &&
                exposed(env, world.get(), x, y, z))
                m_found.push_back(makeFound(x, y, z, id, hit->r, hit->g, hit->b));
        }
    }
    env->PopLocalFrame(nullptr);
}

void Search::maintain(JNIEnv* env) {
    static bool s_init = false;                          // DAT_18a2f8f58 (thread-safe static)
    if (!s_init) { m_lastOnlyCaves = m_onlyCaves.bValue; s_init = true; }
    const bool cavesChanged = m_lastOnlyCaves != m_onlyCaves.bValue;
    m_lastOnlyCaves = m_onlyCaves.bValue;
    env->PushLocalFrame(1000);
    JniRef mc(env, mu::minecraft(env));
    JniRef world(env, mu::field(env, mc.get(), g_api.f(0, 0x20)));
    JniRef player(env, mu::field(env, mc.get(), g_api.f(0, 0x18)));
    // FUN_1800e4a00 @0x1800e4c67: a resized search list (+0x18, set by FUN_1801621d0) clears
    // the found list after mc / world / player are fetched but before their null test; the
    // flag is reset.
    // No DAT_1802d6f06 here. (The original frees only the 0x18-byte nodes on this path, not
    // the 0x48-byte entries they point to; the recon's by-value entries go with the nodes.)
    if (g_searchBlocksResized.exchange(false))
        m_found.clear();
    if (!player.isNull() && !world.isNull()) {
        const std::string name = mu::str(env, world.get());
        if (m_worldName.empty()) m_worldName = name;
        if (name.find(m_worldName) == std::string::npos || cavesChanged) {
            g_searchClearing = true;    // 0x1800e4da2
            m_found.clear();            // entries (0x48) freed, then the nodes (0x18)
            // NOTE: the original drops the flag (0x1800e4dfc) after freeing the nodes but before
            // relinking the head and zeroing the size (0x1800e4e03..0x1800e4e11); std::list::clear
            // does all of that inside, so here the flag drops after the relink.
            g_searchClearing = false;
        }
        m_worldName = name;

        for (auto it = m_found.begin(); it != m_found.end();) {
            const int id = mu::blockIdAt(env, world.get(), it->x, it->y, it->z);
            bool drop = id != it->blockId;
            if (!drop) {
                it->dist = distTo(env, player.get(), it->x, it->y, it->z);   // float -> +0x20
                drop = static_cast<double>(m_range.iValue) < it->dist;
            }
            it = drop ? m_found.erase(it) : std::next(it);
        }
        for (int dx = -7; dx < 7; ++dx)                  // FUN_1800e4a00 lines 246-345
        for (int dz = -7; dz < 7; ++dz)
        for (int dy = -7; dy < 7; ++dy) {
            // 0x1800e500b -> 0x1800e5285: as in scan(), returns without PopLocalFrame.
            if (!enabled()) return;
            // The position is re-read for every block (0x1800e5019..0x1800e5035).
            double px, py, pz;
            playerPos(env, player.get(), px, py, pz);
            const int x = static_cast<int>(px) + dx, y = static_cast<int>(py) + dy,
                      z = static_cast<int>(pz) + dz;
            const int id = mu::blockIdAt(env, world.get(), x, y, z);
            if (id == 0) continue;
            const SearchBlock* hit = nullptr;
            for (const SearchBlock& sb : g_searchBlocks) if (sb.blockId == id) hit = &sb;
            if (!hit) continue;
            if (listed(x, y, z)) continue;
            if (exposed(env, world.get(), x, y, z))
                m_found.push_back(makeFound(x, y, z, id, hit->r, hit->g, hit->b));
        }
    }
    env->PopLocalFrame(nullptr);
}

// slot 7 -- FUN_1800e4210. No Minecraft fetch here: FUN_18015ff60 does all of the setup.
void Search::onRender3D(JNIEnv* env, void*) {
    env->PushLocalFrame(1000);
    RenderState& rs = RenderState::instance();
    rs.begin(env);                                         // FUN_18015ff60

    const bool overlay = m_overlay.bValue;                 // read once (0x1800e426a)
    {
        // Per entry (the back-edge at 0x1800e4459 returns to the flag test): skipped while
        // DAT_1802d6f06 is set (0x1800e42b4). The original also skips a null entry pointer
        // (0x1800e42c5); the recon's entries are stored by value, so there is none.
        for (Found& f : m_found) {
            if (g_searchClearing) continue;
            bool skip = false;
            for (const SearchBlock& sb : g_searchBlocks) {
                if (sb.blockId != f.blockId) continue;
                f.r = sb.r; f.g = sb.g; f.b = sb.b; f.visible = sb.enabled;
                if (overlay) f.argb = packArgb(sb.r, sb.g, sb.b);
                if (!sb.enabled) skip = true;
            }
            if (skip) continue;
            if (!overlay)   // FUN_180160a10(rs, x, y, z, r, g, b, 1, 1, 1, 0xff)
                rs.drawOutlineBox(f.x, f.y, f.z, f.r, f.g, f.b, 1.0, 1.0, 1.0, 0xff);
            else            // FUN_180160890(rs, x + .5, y + .5, z + .5, &+0x28, &+0x30, &+0x38)
                rs.project(f.x + 0.5, f.y + 0.5, f.z + 0.5, f.sx, f.sy, f.sz);
        }
    }

    if (g_api.version() > 0x22) glPopMatrix();
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_TEXTURE_2D);
    if (rs.lightingWasOn()) glEnable(GL_LIGHTING);
    glDisable(GL_LINE_SMOOTH);
    glDisable(GL_BLEND);
    glPopMatrix();
    env->PopLocalFrame(nullptr);
}

} // namespace payload
