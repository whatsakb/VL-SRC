#pragma once
// Macro executor: message 106 -> FUN_180137c70 -> thread FUN_180137110. §32.
#include <string>
#include <vector>

namespace payload {

// FUN_180137c70: one batch at a time. DAT_1802d6f25 is set atomically here and cleared at
// the end of the executor thread; a 106 arriving while a batch runs is dropped.
void fireMacros(const std::vector<std::string>& ids);

} // namespace payload
