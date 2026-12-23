#include "item_pictures.h"

#include <algorithm>
#include <string>

#include "app/app_state.h"
#include "backdrop.h"
#include "dashcore/boot_anim.h"
#include "dashcore/pixels.h"

void ItemPictures::show(const std::vector<uint8_t>& ids, uint32_t files, uint8_t rotation) {
    reader_.stop();
    if (files != files_ || rotation != rotation_) pictures_.clear();
    files_ = files;
    rotation_ = rotation;
    pictures_.erase(std::remove_if(pictures_.begin(), pictures_.end(),
                                   [&](const std::unique_ptr<ItemPicture>& p) { return std::find(ids.begin(), ids.end(), p->id) == ids.end(); }),
                    pictures_.end());
    for (const uint8_t id : ids) {
        if (find(id) != nullptr) continue;
        pictures_.push_back(std::make_unique<ItemPicture>());
        pictures_.back()->id = id;
    }
}

const ItemPicture* ItemPictures::find(uint8_t id) const {
    for (const auto& p : pictures_) {
        if (p->id == id) return p.get();
    }
    return nullptr;
}

bool ItemPictures::loadMore(uint32_t untilUs) {
    const auto next = std::find_if(pictures_.begin(), pictures_.end(), [](const std::unique_ptr<ItemPicture>& p) { return p->pending; });
    if (next == pictures_.end()) return false;
    ItemPicture& p = **next;
    std::string why;
    if ((!reader_.active() && !reader_.begin(backdrop::filePath(p.id), dash::kMaxUploadedAnimBytes, why)) ||
        !reader_.next(storage::pieceUntil(untilUs), why)) {
        app::logf("[display] picture %u %s", unsigned(p.id), why.c_str());
        reader_.stop();
        p.pending = false;
        return true;
    }
    if (reader_.done()) {
        unpack(p);
        reader_.stop();
        p.pending = false;
    }
    return true;
}

// The first frame of the file that has been read, into `picture`.
void ItemPictures::unpack(ItemPicture& picture) {
    auto anim = std::make_unique<dash::BootAnim>();  // too large for the stack
    std::string why;
    if (!dash::parseBootAnim(reader_.data(), reader_.size(), *anim, why)) {
        app::logf("[display] picture %u is unusable: %s", unsigned(picture.id), why.c_str());
        return;
    }
    const size_t count = size_t(anim->width) * anim->height;
    psram::Ptr<uint8_t> px = psram::alloc<uint8_t>(count);
    if (!px) {
        app::logf("[display] no memory for picture %u", unsigned(picture.id));
        return;
    }
    if (!dash::unpackBootAnimFrame(*anim, 0, rotation_, px.get(), nullptr)) {
        app::logf("[display] picture %u is broken", unsigned(picture.id));
        return;
    }
    const bool turned = rotation_ & 1;
    picture.w = int16_t(turned ? anim->height : anim->width);
    picture.h = int16_t(turned ? anim->width : anim->height);
    picture.colors.resize(anim->paletteCount);
    picture.seen.resize(anim->paletteCount);
    for (size_t i = 0; i < picture.colors.size(); ++i) {
        picture.colors[i] = dash::panelColor(anim->palette[i]);
        picture.seen[i] = anim->seen ? anim->seen[i] : 255;
    }
    picture.px = std::move(px);
}

size_t ItemPictures::memoryBytes() const {
    size_t n = reader_.active() ? reader_.size() : 0;
    for (const auto& p : pictures_) {
        if (p->px) n += size_t(p->w) * p->h;
    }
    return n;
}
