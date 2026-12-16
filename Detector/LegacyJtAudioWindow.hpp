#pragma once

#include "Detector/JT9NarrowDecoder.hpp"
#include <QString>
#include <QtGlobal>

namespace decodium::legacyjt {

// JT65 reads the first 52 seconds. JT4 also searches windows starting up to
// eight seconds later, so retain 60 seconds for those fallback windows.
// JT9-1 reads only its narrow FFT window; wide JT9 remains unchanged.
inline int snapshotSamplesForMode(QString const& mode, int availableSamples, int submode = 1)
{
  constexpr int rate = 12000;
  if (mode == QStringLiteral("JT65")) return qMin(availableSamples, 52 * rate);
  if (mode == QStringLiteral("JT4")) return qMin(availableSamples, 60 * rate);
  if (mode == QStringLiteral("JT9") && submode <= 0)
    return qMin(availableSamples, jt9narrow::Downsam9State::kNfft1);
  return availableSamples;
}

} // namespace decodium::legacyjt
