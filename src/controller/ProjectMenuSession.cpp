#include "controller/ProjectMenuSession.h"

#if ENABLE_PROJECT_MENUS
#include "display/Renderer.h"

ProjectMenuSession::ProjectMenuSession(Renderer &rendererRef, AssetResources &resourcesRef,
                                       const AssetData::RuntimeManifest &manifestRef)
    : renderer(rendererRef), resources(resourcesRef), manifest(manifestRef)
{
}

void ProjectMenuSession::close()
{
    depth = 0;
    card = 0xffffU;
}

bool ProjectMenuSession::pop()
{
    if (card != 0xffffU)
        card = 0xffffU;
    else
        --depth;
    return active();
}

bool ProjectMenuSession::back()
{
    return !pop() || redraw();
}

bool ProjectMenuSession::open(uint8_t menu)
{
    close();
    stack[depth++] = {menu, 0};
    return redraw();
}

bool ProjectMenuSession::move(bool forward)
{
    return card != 0xffffU || paint(forward ? ScenePaint::Right : ScenePaint::Left);
}

bool ProjectMenuSession::paint(ScenePaint phase)
{
    Cursor &cursor = stack[depth - 1];
    current.position = cursor.position;
    const bool ok = current.draw(renderer, resources, manifest, cursor.menu + 1, phase);
    cursor.position = current.position;
    return ok;
}

bool ProjectMenuSession::confirm(Entry &entry)
{
    if (card != 0xffffU) return back();
    if (!paint(ScenePaint::Inspect)) return false;
    const Kind kind = static_cast<Kind>(current.action);
    const uint16_t target = current.target;
    switch (kind)
    {
    case Kind::Back:
        return back();
    case Kind::Menu:
        if (target >= 16 || depth == sizeof(stack) / sizeof(stack[0])) return false;
        stack[depth++] = {static_cast<uint8_t>(target), 0};
        return redraw();
    case Kind::TextCard:
        if (!target || target > AssetData::kMaxRuntimeAnimationId) return false;
        card = target;
        return redraw();
    case Kind::UserAction:
    case Kind::SystemCommand:
        entry = {kind, target};
        break;
    case Kind::None:
        break;
    }
    return true;
}

bool ProjectMenuSession::redraw()
{
    if (card == 0xffffU) return paint(ScenePaint::Full);
    return renderer.ShowDataFrame({0, 0, card, 0, 0}, 0, 0, 12, 128, 160);
}
#endif
