#include "Theme.h"

#include <BinaryData.h>

#include <algorithm>
#include <cmath>

namespace justcomp::ui
{
juce::Colour Palette::forProfile (SourceProfile p) { return juce::Colour (profileColour (p)); }

namespace icons
{
// Phosphor Icons (MIT, 256x256 Light weight)
const juce::Path& pulse()
{
    // pulse / activity waveform (light)
    static const auto p = phosphor ("M238,128a6,6,0,0,1-6,6H203.49l-38.15,70.85a6,6,0,0,1-10.76-.41L95.79,57.46,61.34,"
                                    "130.55A6,6,0,0,1,55.91,134H24a6,6,0,0,1,0-12H52.09L90.58,40.45a6,6,0,0,1,11,."
                                    "29l59.13,147.82,33.95-63.05A6,6,0,0,1,200,122h32A6,6,0,0,1,238,128Z");
    return p;
}
} // namespace icons

} // namespace justcomp::ui
