#pragma once
#include <string>
#include <cstdint>
#include <unordered_map>

// Texture manager — mirrors the singleton returned by FUN_140034770 (ctor FUN_1400347e0).
//  * FUN_14003e5e0 loads every UI texture by name at GUI start-up.
//  * FUN_14003e360(mgr, name): FindResourceA(NULL, "<name>_Texture", "PNG"), decode with
//    WIC (CoCreateInstance WICImagingFactory), upload as a GL texture (FUN_14003e140).
//  * FUN_14003ec90(mgr, name) → ImTextureID, FUN_14003ed00(mgr, tex, &w, &h) → pixel size.
// Must be called with the ClickGUI window's GL context current (textures are not shared
// with the overlay context).
class Textures {
public:
    struct Tex { unsigned int id = 0; int w = 0; int h = 0; };

    static Textures& get();

    void loadAll();
    void release();

    // Returns nullptr-texture (id 0) when the name is unknown.
    const Tex& find(const std::string& name) const;
    void* id(const std::string& name) const { return (void*)(uintptr_t)find(name).id; }

private:
    bool load(const std::string& name);
    std::unordered_map<std::string, Tex> m_tex;
    Tex m_none;
};

// Raw bytes of an embedded RCDATA resource (used for the two fonts).
bool loadRcData(const char* name, const void** data, unsigned long* size);
