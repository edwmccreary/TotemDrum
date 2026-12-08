#pragma once

#include "totem/engine/Sample.h"

#include <memory>
#include <vector>

namespace totem::app {

// Synthesised kick, snare, closed hat and open hat, so the apps make sound without sample files.
std::vector<std::shared_ptr<const Sample>> makeDemoKit(int sampleRate);

} // namespace totem::app
