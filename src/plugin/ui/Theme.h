#pragma once

#include "../../core/AiEngine.h"

#include "ThemeButtons.h"

/** justComp's colours, icons, buttons and LookAndFeel, on top of the shared just look (ThemeCore.h). */
namespace justcomp::ui
{
struct Palette : BasePalette
{
    static inline const juce::Colour rideGlow{ 0xff7cc4fa };

    /** Per-source colours, the same in every just plug-in (CONVENTIONS.md). */
    static juce::Colour forProfile (SourceProfile p);
};

namespace icons
{
const juce::Path& pulse(); // Live Auto-Ride
} // namespace icons

} // namespace justcomp::ui
