// Hides the buttons ToastyReplay adds to the main menu and the pause menu.
// It does not touch ToastyReplay itself, so its keybind keeps working.

#include <Geode/Geode.hpp>
#include <Geode/modify/CCScheduler.hpp>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

#ifdef GEODE_IS_WINDOWS
    #include <windows.h>
#else
    #include <dlfcn.h>
#endif

using namespace geode::prelude;

namespace {

// Matches both the free version and ToastyReplay Pro.
bool mentionsToasty(std::string_view text) {
    std::string lower(text);
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return lower.find("toastyreplay") != std::string::npos;
}

// Is this address inside ToastyReplay's own library file?
bool isToastyAddress(void* address) {
    static std::unordered_map<void*, bool> cache;
    if (!address) return false;
    if (auto it = cache.find(address); it != cache.end()) return it->second;

    bool result = false;
#ifdef GEODE_IS_WINDOWS
    HMODULE module = nullptr;
    if (GetModuleHandleExA(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCSTR>(address), &module
        )) {
        char path[1024] = {};
        auto length = GetModuleFileNameA(module, path, sizeof(path) - 1);
        std::string_view full(path, length);
        result = mentionsToasty(full.substr(full.find_last_of("\\/") + 1));
    }
#else
    Dl_info info {};
    if (dladdr(address, &info) && info.dli_fname) {
        std::string_view full(info.dli_fname);
        result = mentionsToasty(full.substr(full.find_last_of('/') + 1));
    }
#endif
    cache.emplace(address, result);
    return result;
}

// Images that belong to ToastyReplay. Refreshed when a different menu opens,
// and about twice a second after that.
std::unordered_set<CCTexture2D*> const& toastyTextures(CCNode* menu) {
    static std::unordered_set<CCTexture2D*> found;
    static CCNode* lastMenu = nullptr;
    static int framesLeft = 0;
    if (menu == lastMenu && framesLeft-- > 0) return found;
    lastMenu = menu;
    framesLeft = 30;

    found.clear();
    auto* all = CCTextureCache::sharedTextureCache()->snapshotTextures();
    if (!all) return found;
    for (auto [path, texture] : CCDictionaryExt<std::string, CCTexture2D*>(all)) {
        if (mentionsToasty(path)) found.insert(texture);
    }
    return found;
}

bool usesTexture(CCNode* node, std::unordered_set<CCTexture2D*> const& textures) {
    if (textures.empty()) return false;
    if (auto* sprite = typeinfo_cast<CCSprite*>(node)) {
        if (textures.contains(sprite->getTexture())) return true;
    }
    for (auto* child : CCArrayExt<CCNode*>(node->getChildren())) {
        if (usesTexture(child, textures)) return true;
    }
    return false;
}

bool belongsToToasty(CCNode* node, std::unordered_set<CCTexture2D*> const& textures) {
    if (mentionsToasty(std::string_view(node->getID()))) return true;

    // A custom button class defined by ToastyReplay.
    void* vtable = nullptr;
    std::memcpy(&vtable, static_cast<void*>(node), sizeof(vtable));
    if (isToastyAddress(vtable)) return true;

    auto* item = typeinfo_cast<CCMenuItem*>(node);
    if (item) {
        // An ordinary button that runs ToastyReplay's code when clicked.
        void* callback = nullptr;
        std::memcpy(&callback, &item->m_pfnSelector, sizeof(callback));
        if (isToastyAddress(callback)) return true;
    }

    // A button that shows one of ToastyReplay's images.
    return (item || typeinfo_cast<geode::Button*>(node)) && usesTexture(node, textures);
}

void hideIn(CCNode* parent, std::unordered_set<CCTexture2D*> const& textures) {
    bool hidAny = false;
    for (auto* child : CCArrayExt<CCNode*>(parent->getChildren())) {
        // Leave popups alone, otherwise ToastyReplay's own menu would vanish.
        if (!child->isVisible() || typeinfo_cast<FLAlertLayer*>(child)) continue;

        if (belongsToToasty(child, textures)) {
            child->setVisible(false);
            hidAny = true;
            log::info("Hid ToastyReplay button (ID: '{}')", std::string_view(child->getID()));
        }
        else {
            hideIn(child, textures);
        }
    }
    if (hidAny) {
        // Close the gap the button leaves behind.
        if (auto* layout = parent->getLayout<AxisLayout>()) {
            layout->ignoreInvisibleChildren(true);
            parent->updateLayout();
        }
    }
}

void checkScreen(CCNode* node, int depth, bool mainMenu, bool pauseMenu) {
    for (auto* child : CCArrayExt<CCNode*>(node->getChildren())) {
        if ((mainMenu && typeinfo_cast<MenuLayer*>(child)) ||
            (pauseMenu && typeinfo_cast<PauseLayer*>(child))) {
            hideIn(child, toastyTextures(child));
        }
        else if (depth > 0) {
            checkScreen(child, depth - 1, mainMenu, pauseMenu);
        }
    }
}

}

// Runs just before each frame is drawn, so it also catches buttons that are
// added late, whatever order the mods load in.
class $modify(CCScheduler) {
    void update(float dt) {
        CCScheduler::update(dt);

        bool mainMenu = Mod::get()->getSettingValue<bool>("hide-main-menu");
        bool pauseMenu = Mod::get()->getSettingValue<bool>("hide-pause-menu");
        if (!mainMenu && !pauseMenu) return;

        CCNode* scene = CCDirector::sharedDirector()->getRunningScene();
        if (!scene) return;
        // While fading between screens, look at the one coming in.
        if (auto* transition = typeinfo_cast<CCTransitionScene*>(scene)) {
            if (transition->m_pInScene) scene = transition->m_pInScene;
        }
        checkScreen(scene, 1, mainMenu, pauseMenu);
    }
};
