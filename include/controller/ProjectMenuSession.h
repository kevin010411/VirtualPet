#pragma once

#include "common/AppProfile.h"
#if ENABLE_PROJECT_MENUS
#include "display/ScenePage.h"

class Renderer;
class AssetResources;

namespace AssetData { struct RuntimeManifest; }

class ProjectMenuSession
{
public:
    enum class Kind : uint8_t { None, UserAction, SystemCommand, Menu, TextCard, Back };
    struct Entry
    {
        Kind kind = Kind::None;
        uint16_t target = 0;
    };

    ProjectMenuSession(Renderer &renderer, AssetResources &resources, const AssetData::RuntimeManifest &manifest);
    bool open(uint8_t menu);
    bool redraw();
    bool move(bool forward);
    bool confirm(Entry &entry);
    bool back();
    bool active() const { return depth != 0; }
    void close();

private:
    struct Cursor { uint8_t menu, position; };
    bool paint(ScenePaint phase);
    bool pop();

    Renderer &renderer;
    AssetResources &resources;
    SceneCursor current;
    const AssetData::RuntimeManifest &manifest;
    Cursor stack[16] = {};
    uint8_t depth = 0;
    uint16_t card = 0xffffU;
};
#endif
