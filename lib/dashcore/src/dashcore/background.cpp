#include "background.h"

#include "text_util.h"

namespace dash {

const char* backgroundTypeName(BackgroundType t) {
    switch (t) {
        case BackgroundType::Picture: return "picture";
        case BackgroundType::Gif: return "gif";
        case BackgroundType::Theme: break;
    }
    return "theme";
}

bool backgroundTypeFromName(const char* name, BackgroundType& out) {
    return enumFromName(name, backgroundTypeName, 0, size_t(BackgroundType::Gif) + 1, out);
}

const char* animalName(Animal a) {
    switch (a) {
        case Animal::Raccoon: return "raccoon";
        case Animal::Cat: return "cat";
        case Animal::Monkey: return "monkey";
        case Animal::None: break;
    }
    return "";
}

bool animalFromName(const char* name, Animal& out) {
    // Not None: it has no name.
    return enumFromName(name, animalName, size_t(Animal::Raccoon), size_t(Animal::Monkey) + 1, out);
}

bool PageBackground::operator==(const PageBackground& o) const {
    if (type != o.type || animal != o.animal) return false;
    if (animal != Animal::None && animalSize != o.animalSize) return false;
    return !hasPicture() || (file == o.file && darken == o.darken);
}

bool backgroundStill(const StillWhileDriving& s, bool haveSpeed, float speed, bool haveRpm, float rpm) {
    if (!s.enabled) return false;
    if (haveSpeed) return speed > float(s.speed);
    return haveRpm && rpm > float(s.rpm);
}

}  // namespace dash
