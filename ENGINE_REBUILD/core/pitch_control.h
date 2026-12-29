#pragma once

#include <string>

namespace nikolai {

// State shared by the portable core and future host adapters.  The original
// CWpsolaThread keeps the public coefficient and the internal delta separate:
// wpsolaSetPitchCoef(500) stores 500 and sends 400 (= 500 - 100).
struct PitchControlState {
    int coefficient = 100;
    int internalDelta = 0;
};

bool SetPitchCoefficient(PitchControlState& state, int coefficient,
                         std::string& error);

} // namespace nikolai
