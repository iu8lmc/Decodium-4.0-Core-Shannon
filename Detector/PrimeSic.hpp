#include "PrimeProfile.hpp"
#pragma once
#include <complex>
#include <cstdlib>
namespace prime_sic {
inline bool flag (char const* name)
{
  auto v = std::getenv (name);
  return v && v[0]=='1' && !v[1];
}
inline bool unified ()
{
  auto master = std::getenv ("DECODIUM_FT8_PRIMESYNC_V19");
  return (!master || master[0]!='0') && prime_profile::flag("DECODIUM_PRIME_V30");
}
inline bool aligned () { return unified () && prime_profile::flag("DECODIUM_PRIME_V31"); }
inline bool shortModes () { return unified () || flag ("DECODIUM_PRIME_V29"); }
}
extern "C" bool prime30_ft8 (float*, int const*, float, float, std::complex<float>*);

extern "C" bool prime_ft8_residual_snr (float const*, int const*, float, float, int*, std::complex<float> const*);
