#pragma once

#include <atomic>
#include "EditModel.h"

namespace oto
{
// Renders the edited sample (pitch / dynamics / formant lines + time map) with TD-PSOLA.
// Returns nullptr when cancelled or when the input is invalid.
std::shared_ptr<juce::AudioBuffer<float>> renderEdit(const SourceData& sd,
                                                     const EditState& es,
                                                     const std::atomic<bool>* cancel);
}
