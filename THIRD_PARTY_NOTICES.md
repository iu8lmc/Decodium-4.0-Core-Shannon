# Third-party notices

## SGP4 implementation

`src/services/satellite/sgp4/SGP4.cpp` and `SGP4.h` contain the C++ SGP4
implementation derived from the reference implementation by David Vallado,
distributed with the accompanying source comments and attribution. Decodium
keeps the implementation isolated in the `decodium_sgp4` namespace and uses it
for TLE parsing and orbital propagation.

Reference material:

- https://celestrak.org/software/vallado-sw.php
- https://github.com/rirze/sgp4-cpp

## FT8 and FT4 frequency recovery

`Detector/FtxFrequencyRecovery.hpp` incorporates GPL-3.0-or-later code from
NBMODES-IC8TEM v1.9.0, itself derived from MSHV-IC8TEM-2 and MadModem by
Lucian-Ioan Papadopol IZ6NNH. The original source credits MadModem's
`modems/ft8/Ft8RxDecoder.cpp` and `dsp/gpu/FtSyncCompute.cpp` for the algorithm.
Sources: https://github.com/ic8tem/NBMODES-IC8TEM and
https://github.com/l-papadopol/MM. The project is distributed under GPL-3.0-or-later.
