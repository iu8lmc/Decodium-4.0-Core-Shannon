.pragma library

// SSB remains the radio and settings identifier for the shared voice window.
function workspace(mode) {
    return mode === "SSB" ? "Voice" : mode
}

function voiceModes(rade) {
    return rade && rade.available ? "SSB / FreeDV" : "SSB"
}
