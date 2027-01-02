#pragma once

namespace decodium::cw {

// Keep the controller's duration check in sync with the audio TX safety cap.
inline constexpr int maxCwAudioMs = 35000;

} // namespace decodium::cw
