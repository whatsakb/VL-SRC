#pragma once
// The payload's two shared item-list matchers. A list is a whitelist-type setting (message
// 111): +0x230..+0x238 = lower-cased entries (Setting::items). Neither function reads the
// list's enabled flag (+0x228); callers check it.
//
// Keywords recognised in both:  "hand"  "swords" (class +0x100)  "shovels" (+0x2d0)
//   "axes" (+0x108)  "pickaxes" (+0x2d8)  "blocks" (+0x2e0)  -- the category flags are set by
// an EXACT entry match; the class test is IsInstanceOf on stack.getItem() (acc 7 +0x20).
#include "../PayloadModule.h"

namespace payload {
namespace itemfilter {

// FUN_1801426e0 (ItemStack holder vtable[0]): null, toString() (acc 23 +0x10) containing
// "tile.air", or display name == "Air".
bool stackEmpty(JNIEnv* env, jobject stack);

// FUN_1801424e0(stack, buf, 0): < 0x1a getDisplayName String (acc 7 +0x28), else
// getDisplayName text (acc 7 +0x40) -> getString (acc 31 +0x10). Not stripped.
std::string displayName(JNIEnv* env, jobject stack);

// FUN_1800fa7f0(env, player, list): the HELD item.
//   empty list -> true
//   "slotN" (any entry containing "slot", longer than 5 chars, strtol(entry+5) fully parsed):
//       inventory.currentItem + 1 == N -> true immediately (checked inside the entry loop)
//   held stack (acc 4 +0x58) empty -> the "hand" flag
//   getItem() null -> false
//   category class match -> true
//   lower(displayName) equals an entry -> true
//   "%i" of Item.getIdFromItem(item) (acc 8 +0x30, static) equals an entry -> true
//   else false. A null player -> false.
bool heldWhitelisted(JNIEnv* env, jobject player, const Setting& list);

// FUN_1800fb020(env, stack, list): the same keyword scan on a given STACK.
//   stack empty -> the "hand" flag (an empty list therefore gives false)
//   getItem() null -> false
//   category class match -> true
//   lower(displayName) equals an entry -> true
//   else false. "slotN" entries are parsed but never used, and there is no id match.
bool stackListed(JNIEnv* env, jobject stack, const Setting& list);

} // namespace itemfilter
} // namespace payload
