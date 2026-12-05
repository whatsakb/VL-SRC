#pragma once
#include "../PayloadModule.h"

namespace payload {

// Module id 0xb. No settings (verified both sides). Vtable slot 10 only.
class Sprint : public PayloadModule {
public:
    Sprint() : PayloadModule(0xb) {}
    void onClientTick(JNIEnv* env) override;   // slot 10, FUN_1800e5590
};

} // namespace payload
