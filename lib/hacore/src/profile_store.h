#pragma once
// Saving and loading the profile so that losing power in the middle of a save cannot lose it. The two-slot files
// ("profile.a", "profile.b") and how they survive an interrupted write are described in slot_store.h.
#include "profile.h"
#include "slot_store.h"

namespace hacore {

LoadStatus profile_load(Storage& st, Profile& out, StoreInfo* info = nullptr);
// False when the write failed or did not read back intact (the previous copy is then still the newest), or when the newest
// copy on flash is TooNew.
bool profile_save(Storage& st, const Profile& p, StoreInfo* info = nullptr);
// Deletes both slots (true when both are gone). A copy from newer firmware is deleted too: this is the factory reset.
bool profile_erase(Storage& st);

}  // namespace hacore
