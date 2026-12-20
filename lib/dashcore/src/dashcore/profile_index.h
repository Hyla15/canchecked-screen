#pragma once

#include <string>
#include <vector>

// /profiles/index.json: the list of profiles and which of them is active.
//   {"schema":1,"active":"me442","profiles":[{"id":"me442","name":"ME442 (MX-5 NB)"}]}

namespace dash {

constexpr int kProfileIndexSchema = 1;

struct ProfileIndexEntry {
    std::string id;
    std::string name;
};

struct ProfileIndex {
    std::string active;
    std::vector<ProfileIndexEntry> profiles;
};

// Reads the list; entries without a valid id are left out. False, with a whole sentence in `err`,
// for text that is no list, and for a list without a profile: the active one cannot be deleted, so
// that is damage, and not a reason to clear away the profiles that are there. What newer firmware
// wrote (a `schema` above kProfileIndexSchema) is the caller's to refuse.
bool parseProfileIndex(const std::string& text, ProfileIndex& out, int& schema, std::string& err);

std::string serializeProfileIndex(const ProfileIndex& index);

// For a list that is built again from the profiles that are `there` (at least one): which was
// active, as far as the damaged text still says; otherwise `standard`, or else the first.
std::string activeBeforeDamage(const std::string& damaged, const std::vector<ProfileIndexEntry>& there,
                               const std::string& standard);

}  // namespace dash
