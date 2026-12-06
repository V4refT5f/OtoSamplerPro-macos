// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <vector>
#include "SampleTypes.h"

namespace oto
{
// Maximum number of Playheads (slices) of one OSC. Slice i is played by key (Root Key + i).
inline constexpr int kMaxSlices = 128;

// Automatic Playhead placement.
// Returns sorted start positions (normalised 0..1 of the sample length), at least one entry.
// sensitivity 0..1: higher = more Playheads.
std::vector<float> detectSlices (const SampleSource& src, float sensitivity);

// Sort, clamp to 0..1, drop positions closer than minGap (normalised) and limit to kMaxSlices. Never returns an empty list
// unless the input was empty.
std::vector<float> sanitizeSlices (std::vector<float> v, float minGap);
}
