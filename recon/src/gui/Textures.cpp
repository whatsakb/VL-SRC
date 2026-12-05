#include "Textures.h"
#include <windows.h>
#include <wincodec.h>
#include <GL/gl.h>
#include <vector>
#include <cctype>

#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif

Textures& Textures::get() {
    static Textures t;
    return t;
}

// Names exactly as FUN_14003e5e0 passes them (resource lookup is case-insensitive).
static const char* kTextureNames[] = {
    "Add", "AimAssist", "AimAssist_Small", "ArrowUp", "Arrow", "AutoArmor", "AutoArmor_Small",
    "AutoClicker", "AutoClicker_Small", "Back", "Bind", "Blink", "Blink_Small", "Check",
    "ChestSteal", "ChestSteal_Small", "ColorSettings", "Color_Back", "Combat", "Contract",
    "Copy", "Cover", "Dashes", "DCDelay", "Delay", "DeleteSmall", "Delete", "Diamond",
    "Downloads", "Edit_Bind", "Edit", "ESP", "ESP_Small", "Favorites", "Favorite", "Friends",
    "Fullbright", "Fullbright_Small", "Globe", "Group", "Gui_Nipple", "Hitboxes",
    "Hitboxes_Small", "Home", "JumpReset", "JumpReset_Small", "LeftArrow", "LogoFeather",
    "Logo_Small", "Logo", "Macros", "Magnify", "Mask_Bottom", "Mask_Top", "Minimize",
    "ModShadow", "Nametags", "Nametags_Small", "Opacity_Back", "Opacity_Gradient", "Profiles",
    "Rainbow", "Range", "Reach", "Reach_Small", "Rect", "Reenable_Def", "Reenable_Hover",
    "Refill", "Refill_Small", "Render", "Reorder", "RightArrow", "RightClicker",
    "RightClicker_Small", "Saturation", "Scaffold", "Scaffold_Small", "Search", "Search_Small",
    "Settings", "Sprint", "Sprint_Small", "StorageESP", "StorageESP_Small", "Switch", "Sync",
    "Sync_Enabled_1", "Sync_Enabled_2", "Throwpot", "Throwpot_Small", "ToggleBack",
    "ToggleFill", "Tracers", "Tracers_Small", "Updated", "Utility", "Velocity",
    "Velocity_Small", "VertLine", "Vibrance", "WTap", "WTap_Small",
};

static std::string lower(std::string s) {
    for (auto& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

bool loadRcData(const char* name, const void** data, unsigned long* size) {
    HRSRC r = FindResourceA(nullptr, name, MAKEINTRESOURCEA(10) /* RT_RCDATA */);
    if (!r) return false;
    HGLOBAL g = LoadResource(nullptr, r);
    if (!g) return false;
    *data = LockResource(g);
    *size = SizeofResource(nullptr, r);
    return *data != nullptr;
}

bool Textures::load(const std::string& name) {
    std::string resName = name + "_Texture";
    HRSRC r = FindResourceA(nullptr, resName.c_str(), "PNG");
    if (!r) return false;
    HGLOBAL g = LoadResource(nullptr, r);
    void* bytes = g ? LockResource(g) : nullptr;
    DWORD size = SizeofResource(nullptr, r);
    if (!bytes || !size) return false;

    IWICImagingFactory* factory = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory))))
        return false;

    bool ok = false;
    IWICStream* stream = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* conv = nullptr;
    UINT w = 0, h = 0;
    std::vector<unsigned char> pixels;

    if (SUCCEEDED(factory->CreateStream(&stream)) &&
        SUCCEEDED(stream->InitializeFromMemory((BYTE*)bytes, size)) &&
        SUCCEEDED(factory->CreateDecoderFromStream(stream, nullptr,
                                                   WICDecodeMetadataCacheOnLoad, &decoder)) &&
        SUCCEEDED(decoder->GetFrame(0, &frame)) &&
        SUCCEEDED(factory->CreateFormatConverter(&conv)) &&
        SUCCEEDED(conv->Initialize(frame, GUID_WICPixelFormat32bppRGBA,
                                   WICBitmapDitherTypeNone, nullptr, 0.0,
                                   WICBitmapPaletteTypeCustom)) &&
        SUCCEEDED(conv->GetSize(&w, &h))) {
        pixels.resize((size_t)w * h * 4);
        ok = SUCCEEDED(conv->CopyPixels(nullptr, w * 4, (UINT)pixels.size(), pixels.data()));
    }
    if (conv) conv->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    if (stream) stream->Release();
    factory->Release();
    if (!ok) return false;

    // FUN_14003e140, in its order: glEnable(TEXTURE_2D), gen, bind, UNPACK_ALIGNMENT 1,
    // MIN/MAG LINEAR, WRAP_S/T CLAMP_TO_EDGE, glTexImage2D(RGBA, w, h, RGBA, UNSIGNED_BYTE).
    // (The original decodes with LodePNG, colour type 6 / 8 bit = the same non-premultiplied
    // RGBA bytes WIC's 32bppRGBA conversion yields.)
    GLuint id = 0;
    glEnable(GL_TEXTURE_2D);
    glGenTextures(1, &id);
    glBindTexture(GL_TEXTURE_2D, id);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, (GLsizei)w, (GLsizei)h, 0, GL_RGBA,
                 GL_UNSIGNED_BYTE, pixels.data());

    m_tex[lower(name)] = Tex{ id, (int)w, (int)h };
    return true;
}

void Textures::loadAll() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    for (const char* n : kTextureNames) load(n);
}

void Textures::release() {
    for (auto& kv : m_tex) glDeleteTextures(1, &kv.second.id);
    m_tex.clear();
}

const Textures::Tex& Textures::find(const std::string& name) const {
    auto it = m_tex.find(lower(name));
    return it == m_tex.end() ? m_none : it->second;
}
