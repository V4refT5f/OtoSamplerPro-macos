#pragma once

#include "EditModel.h"

namespace oto
{
// Fills sd.an: loudness, pitch contour (YIN), waveform overview, pitch marks.
void analyze(SourceData& sd);
}
