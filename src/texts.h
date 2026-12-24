// The words of this program's own in the menu, in the menu's languages.
#pragma once

#include "common.h"

namespace pogue::texts {

enum Text { SCREENS, AUTOMATIC, ABOVE, BESIDE, LARGE, WINDOWS, SWAP, CLOSE_LID, OPEN_LID, COUNT };

// `wanted`: the menu's language if it was given one, else empty for the desktop's
void Choose(const std::string& wanted);
const char* Say(Text text);
// Such as "pt-BR"
const char* Language();

} // namespace pogue::texts
