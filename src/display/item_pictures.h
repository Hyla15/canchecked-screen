#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "app/psram.h"
#include "storage/fs_util.h"

// An uploaded picture for a place on a page of your own, as it is on the panel (turned with the screen):
// each pixel the number of a colour.
struct ItemPicture {
    uint8_t id = 0;
    bool pending = true;     // still to be read; without `px` after that: it is no good
    psram::Ptr<uint8_t> px;
    int16_t w = 0, h = 0;
    std::vector<uint16_t> colors;  // in the panel's byte order
    std::vector<uint8_t> seen;     // how much of each colour is seen, 0..255
};

// The pictures of the page that is shown. They are read after the page is up, a piece after each update,
// so that the numbers go on; when that page is built again (the pixel shift) they are still there.
class ItemPictures {
public:
    // Keeps those with `ids`, and begins to read what is not there. `files`: app::requests.backgrounds, to
    // read all of them again after an upload; `rotation`: that of the screen.
    void show(const std::vector<uint8_t>& ids, uint32_t files, uint8_t rotation);
    // One of those; stays where it is until the next show().
    const ItemPicture* find(uint8_t id) const;
    // Reads on until about `untilUs` (micros()), a little at least. False when there is nothing to read.
    bool loadMore(uint32_t untilUs);
    size_t memoryBytes() const;

private:
    void unpack(ItemPicture& picture);

    std::vector<std::unique_ptr<ItemPicture>> pictures_;
    storage::PieceReader reader_;  // of the first that is pending
    uint32_t files_ = 0;
    uint8_t rotation_ = 0;
};
