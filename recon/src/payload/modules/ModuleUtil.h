#pragma once
// Small JNI helpers shared by Throwpot / Refill / Search / Fullbright / JumpReset. Each wraps
// one LiteDLL.dll function (address given). Local to modules/ because the shared Helpers.*
// were out of scope for this batch; candidates to move into Helpers.{h,cpp}.
#include "../Jni.h"
#include <string>
#include <vector>

namespace payload {
namespace mu {

// Minecraft.getMinecraft() and the usual first hops (accessor 0).
jobject minecraft(JNIEnv* env);                       // FUN_1800ef370(acc0 +0xd0)
jobject field(JNIEnv* env, jobject o, jfieldID f);    // GetObjectField (JNI 0x2f8)

// Object.toString() into a std::string (accessor 23 +0x10, GetStringUTFRegion).
std::string str(JNIEnv* env, jobject o);
// java/lang/String -> std::string.
std::string jstring2s(JNIEnv* env, jstring s);

// FUN_180141490: the player's main inventory as one ItemStack per slot (0-8 hotbar, 9-35
// main). Legacy: InventoryPlayer.mainInventory (acc 6 +0x10) is an ItemStack[]. Modern:
// a NonNullList, which the original turns into an array through accessor 47 +0x18
// (List.toArray) -- here List.toArray() resolved by name (same method).
std::vector<JniRef> inventoryStacks(JNIEnv* env, jobject player);

// java/util/List get(int) / size() -- the original's accessors 17 (+0x20, "(I)Ljava/lang/
// Object;") and 47 (+0x20) (both in generated/ApiTable.inc); resolved by name here, which
// binds the same java/util/List methods.
jobject listGet(JNIEnv* env, jobject list, int i);
int     listSize(JNIEnv* env, jobject list);

// FUN_1800fba40: true for an instant-health SPLASH potion. Item instanceof ItemPotion
// (class +0x120), then any of: first effect's toString contains "heal" AND "Splash" /
// item unlocalized name (acc 8 +0x18) contains "splash" / display name (FUN_1801424e0)
// contains "Splash Potion of Heal". The effect list is ItemPotion.getEffects(ItemStack)
// (accessor 24 +0x10).
bool isHealPotion(JNIEnv* env, jobject stack);
// FUN_1800fbfd0: stack.getItem() instanceof ItemSoup (class +0x128).
bool isSoup(JNIEnv* env, jobject stack);
// The first potion effect's toString(), as used by Throwpot to size the heal (" x " => II).
// Original: inline in FUN_1800e76b0 (0x1800e7d35..0x1800e7ecf) -- getEffects(item, stack)
// on the item Throwpot already holds (0x1800e7be8), no List.size test, get(0), toString.
std::string firstEffectString(JNIEnv* env, jobject item, jobject stack);
// Same, but fetches the item itself: one getItem more than the original makes.
std::string firstEffectString(JNIEnv* env, jobject stack);
// FUN_1801424e0(stack, buf, 0): ItemStack.getDisplayName (acc 7 +0x28).
std::string displayName(JNIEnv* env, jobject stack);

// FUN_18013b130 / FUN_18013b1f0 for a KeyBinding object (legacy keyCode path, as Sprint).
void setKeyState(JNIEnv* env, jobject keyBinding, bool down);
void keyTick(JNIEnv* env, jobject keyBinding);

// FUN_1800fc0f0: mc.currentScreen != null && instanceof GuiContainer (class +0x130).
bool containerOpen(JNIEnv* env);

// FUN_1800fc7f0(env, world, x, y, z): numeric block id at a position.
//   < 0xe   : Block.getIdFromBlock(world.getBlock(x,y,z))                  acc 10 +0x38, 28 +0x18
//   <= 0x19 : getIdFromBlock(world.getBlockState(new BlockPos(x,y,z)).getBlock())
//             acc 18 +0x18 <init>(III), 10 +0x40, 27 +0x10, 28 +0x18
//   > 0x19  : Registry.BLOCK.getId(block)                                   acc 78 +0x10, 79 +0x10
int blockIdAt(JNIEnv* env, jobject world, int x, int y, int z);

// GameSettings.gammaSetting (acc 22 +0x40): float field before 0x1a, double after.
float getGamma(JNIEnv* env, jobject settings);
void  setGamma(JNIEnv* env, jobject settings, float v);

// FUN_180155b40(x, y, ms): moves the real cursor to client point (x, y) of the foreground
// window along a quadratic Bezier with a randomised control point, one SetCursorPos per 1 ms
// step, then snaps to the target.
void moveCursor(int x, int y, int durationMs);

} // namespace mu
} // namespace payload
