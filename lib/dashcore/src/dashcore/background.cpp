#include "background.h"

#include <cstring>
#include <initializer_list>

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
    if (name == nullptr) return false;
    for (BackgroundType t : {BackgroundType::Theme, BackgroundType::Picture, BackgroundType::Gif}) {
        if (std::strcmp(name, backgroundTypeName(t)) == 0) {
            out = t;
            return true;
        }
    }
    return false;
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
    if (name == nullptr) return false;
    for (Animal a : {Animal::Raccoon, Animal::Cat, Animal::Monkey}) {
        if (std::strcmp(name, animalName(a)) == 0) {
            out = a;
            return true;
        }
    }
    return false;
}

bool PageBackground::operator==(const PageBackground& o) const {
    if (type != o.type || animal != o.animal) return false;
    if (animal != Animal::None && animalSize != o.animalSize) return false;
    const bool file1 = type == BackgroundType::Picture || type == BackgroundType::Gif;
    return !file1 || (file == o.file && darken == o.darken);
}

bool backgroundStill(const StillWhileDriving& s, bool haveSpeed, float speed, bool haveRpm, float rpm) {
    if (!s.enabled) return false;
    if (haveSpeed) return speed > float(s.speed);
    return haveRpm && rpm > float(s.rpm);
}

}  // namespace dash
