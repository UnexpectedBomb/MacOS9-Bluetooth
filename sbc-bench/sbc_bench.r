#include "Processes.r"
#include "Types.r"

/* canBackground: the second test runs while the user works in other programs. */
resource 'SIZE' (-1) {
    reserved,
    acceptSuspendResumeEvents,
    reserved,
    canBackground,
    multiFinderAware,
    backgroundAndForeground,
    dontGetFrontClicks,
    ignoreChildDiedEvents,
    is32BitCompatible,
    notHighLevelEventAware,
    onlyLocalHLEvents,
    notStationeryAware,
    dontUseTextEditServices,
    notDisplayManagerAware,
    reserved,
    reserved,
    1024 * 1024,
    768 * 1024
};

resource 'vers' (1) { 0x01, 0x00, release, 0x00, verUS, "1.0", "SBC Speed 1.0" };
