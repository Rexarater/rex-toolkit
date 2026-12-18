#pragma once

namespace rex
{
struct MacroShortcuts
{
    bool record, play, stop;
};

// Keep stop available when the user navigates away during an active session.
// Idle pages and the notification area must not own any global shortcuts.
constexpr MacroShortcuts ActiveMacroShortcuts(bool pageOpen, bool inTray, bool overlayOpen,
    bool recording, bool playing)
{
    const bool controls = (pageOpen && !inTray) || overlayOpen;
    return {recording || (controls && !playing), controls && !recording && !playing, recording || playing};
}
}
