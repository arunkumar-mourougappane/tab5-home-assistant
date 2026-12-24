#include "profile_store.h"

namespace hacore {
namespace {

const SlotSpec kSpec = {"profile.a", "profile.b", "TAB5P1 "};

SlotParse map(ParseResult r) { return r == ParseResult::Ok ? SlotParse::Ok : r == ParseResult::TooNew ? SlotParse::TooNew : SlotParse::Invalid; }

}  // namespace

LoadStatus profile_load(Storage& st, Profile& out, StoreInfo* info) {
  return slot_load(st, kSpec, [&](const std::string& json) {
    Profile p;
    const ParseResult r = profile_parse(json.c_str(), p);
    if (r == ParseResult::Ok) out = std::move(p);
    return map(r);
  }, info);
}

bool profile_save(Storage& st, const Profile& p, StoreInfo* info) {
  return slot_save(st, kSpec, [](const std::string& json) {
    Profile scratch;
    return map(profile_parse(json.c_str(), scratch));
  }, profile_serialize(p), info);
}

bool profile_erase(Storage& st) { return slot_erase(st, kSpec); }

}  // namespace hacore
