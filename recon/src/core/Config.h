#pragma once
#include <string>
#include <sstream>
#include <map>

// Serializes/deserializes the current profile (Profiles.h) to/from its local file.
// Root keys written by FUN_1401665b0 + FUN_140166ce0: "macros", "search", "modules", "tgx",
// "tgy", "guisettings" (only when profile+0x28 is set), "original_uuid" (only when the old
// profile JSON has one), "is_public", "uuid", "name", "updated". nlohmann objects are
// std::map-backed (operator[] FUN_14001fa40 -> FUN_1400202f0 -> tree insert FUN_140020a60),
// so every object is written key-sorted; the recon writes its objects the same way.
class Config {
public:
    static Config& get();

    void save();
    void load();

    // GUI text position (persisted under "guisettings")
    std::string serializeGuiSettings() const;
    void        parseGuiSettings(const std::string& s);

    bool readPublicFlag(const std::string& path);
    // "is_public" and "uuid" of a profile file (the profile metadata FUN_140166ce0 writes).
    void readProfileMeta(const std::string& path, bool& isPublic, std::string& uuid);
    // FUN_140167a50 -> FUN_140166ce0 on a profile that is not current: rewrites "is_public",
    // "uuid", "name" and "updated" in that profile's file.
    void writeProfileMeta(struct Profile* p);

    // Account-level stand-in: {"otherdata": {"global_options": ...}} (FUN_1401582f0 /
    // FUN_140158850; the global entry's FUN_140032370 / FUN_140032530 incl. "enabled_states").
    void saveAccount();
    void loadAccount();

    static std::string jsonString(const std::string& s);
    static std::string jsonBool(bool v);
    static std::string jsonInt(int v);
    // nlohmann stores a float as a double and dumps it round-trip; "%.9g" round-trips a float.
    static std::string jsonFloat(float v);

private:
    Config() = default;

    static std::string getPath();
    static std::string accountPath();
    static std::string moduleJson(class Module* mod);                       // FUN_1400b2790
    static void        loadModule(class Module* mod, const std::string& j); // FUN_1400b2ed0
    static std::string globalOptionsJson();                                 // FUN_140032370
    void saveRest(std::map<std::string, std::string>& root);
    void loadRest(const std::string& json, const std::string& modules);
    static std::string escapeJson(const std::string& s);
    static bool  readFile(const std::string& path, std::string& out);
    static bool  writeFile(const std::string& path, const std::string& data);

    // Minimal JSON value extractor: finds "key": <value> in flat JSON
    static bool   jsonGetBool(const std::string& json, const std::string& key, bool& out);
    static bool   jsonGetInt (const std::string& json, const std::string& key, int&  out);
    static bool   jsonGetFloat(const std::string& json, const std::string& key, float& out);
    static bool   jsonGetString(const std::string& json, const std::string& key, std::string& out);
};
