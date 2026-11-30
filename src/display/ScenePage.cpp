#include "common/AppProfile.h"

#if ENABLE_PROJECT_MENUS || ENABLE_COLLECTION_CATALOG || ENABLE_COLLECTION_GAME_EVENTS
#include "common/SdBinaryRead.h"
#include "display/DisplayRect.h"
#include "display/Renderer.h"
#include "display/ScenePage.h"
#include "pet/Pet.h"
#include "resources/AssetResources.h"
#include <string.h>

namespace
{
enum Bank : uint8_t { Roots, Nodes, Plans, References, Brushes, End };
struct Root { uint16_t first, count; };
struct Node { uint16_t plans[4], target; uint8_t action; } __attribute__((packed));
struct Plan { uint16_t first; uint8_t count; } __attribute__((packed));
struct Brush { uint16_t images[4]; DisplayRect rect, crop; uint8_t owner, focus; };
static_assert(sizeof(Node) == 11 && sizeof(Plan) == 3 && sizeof(Brush) == 18, "VPS1 wire records");

class SceneFile
{
public:
    ~SceneFile() { file.close(); }

    bool open(SdFat *sd, const AssetData::RuntimeManifest &manifest)
    {
        uint8_t identity[20];
        if (!sd || !file.open(sd, "/scenes.data", FILE_READ) || !readSdAt(file, 0, identity, sizeof(identity)) ||
            memcmp(identity, "VPS1", 4) || memcmp(identity + 4, manifest.bundleId.bytes, 16) ||
            !readSdAt(file, sizeof(identity), offsets, sizeof(offsets)) ||
            offsets[0] != sizeof(identity) + sizeof(offsets) || offsets[End] != file.fileSize()) return false;
        for (uint8_t bank = 0; bank < End; ++bank)
            if (offsets[bank] > offsets[bank + 1]) return false;
        return true;
    }

    template<typename Row>
    bool read(Bank bank, uint32_t index, Row *rows, uint8_t count = 1)
    {
        const uint32_t available = (offsets[bank + 1] - offsets[bank]) / sizeof(Row);
        return index + count <= available &&
               readSdAt(file, offsets[bank] + index * sizeof(Row), rows, sizeof(Row) * count);
    }

private:
    SdBaseFile file;
    uint32_t offsets[End + 1];
};
}

bool SceneCursor::draw(Renderer &renderer, AssetResources &resources, const AssetData::RuntimeManifest &manifest,
                       uint8_t page, ScenePaint paint, const Pet *collection)
{
    SceneFile bank;
    Root root;
    if (!bank.open(resources.sdCard(), manifest) || !bank.read(Roots, page, &root) || !root.count || root.count > 69) return false;
    if (paint == ScenePaint::Right) position = (position + 1) % root.count;
    if (paint == ScenePaint::Left) position = position ? position - 1 : root.count - 1;
    Node node;
    if (position >= root.count || !bank.read(Nodes, root.first + position, &node) || node.action > 5 ||
        (!page && node.target >= 64 && node.target != 255)) return false;
    target = node.target;
    action = node.action;
    if (paint == ScenePaint::Inspect) return true;
    Plan plan;
    uint16_t refs[17]; // A full grid page has a background, a back cell and 15 item cells.
    if (!bank.read(Plans, node.plans[static_cast<uint8_t>(paint)], &plan) || !plan.count || plan.count > 17 ||
        !bank.read(References, plan.first, refs, plan.count)) return false;
    for (uint8_t i = 0; i < plan.count; ++i)
    {
        Brush brush;
        if (!bank.read(Brushes, refs[i], &brush)) return false;
        const auto &rect = brush.rect;
        const auto &crop = brush.crop;
        if (!rect.w || !rect.h || rect.right() > 128 || rect.bottom() > 160 ||
            (crop.w && (!crop.h || crop.right() > rect.w || crop.bottom() > rect.h))) return false;
        uint8_t variant = brush.focus == position;
#if ENABLE_COLLECTION_CATALOG || ENABLE_COLLECTION_GAME_EVENTS
        if (collection && brush.owner < 64 && collection->isCollectionOwned(brush.owner)) variant += 2;
#else
        (void)collection;
#endif
        const uint16_t image = brush.images[variant];
#if ENABLE_PROJECT_MENUS
        if (!image && page) { renderer.clearMenuBelow(rect.y); continue; }
#endif
        if (!renderer.ShowDataFrame({0, 0, uint16_t(image >> 9), 0, uint16_t(image & 511)},
                                    rect.x, rect.y, 12, rect.w, rect.h, crop.w ? &crop : nullptr)) return false;
    }
    return true;
}
#endif
