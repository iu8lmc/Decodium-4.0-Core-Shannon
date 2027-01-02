#pragma once

#include <QChar>

namespace decodium::cw {

// Internal TX token for the eight-dit error signal. Keep ordinary "HH" and
// punctuation literal, and translate this token only at the keyer boundary.
inline constexpr QChar errorProsign{0xE000};

} // namespace decodium::cw
