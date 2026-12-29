#include "pitch_control.h"

#include <limits>

namespace nikolai {

bool SetPitchCoefficient(PitchControlState& state, int coefficient,
                         std::string& error) {
    // Match the original setter's arithmetic while guarding the only
    // undefined case in the portable representation.
    if (coefficient == std::numeric_limits<int>::min()) {
        error = "pitch coefficient is outside the portable integer range";
        return false;
    }
    state.coefficient = coefficient;
    state.internalDelta = coefficient - 100;
    return true;
}

} // namespace nikolai
