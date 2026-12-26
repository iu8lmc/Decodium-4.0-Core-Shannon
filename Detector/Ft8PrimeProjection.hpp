#pragma once

#include <array>
#include <cmath>
#include <complex>
#include <cstring>

namespace decodium::prime8::projection {

using Complex = std::complex<float>;
using Symbols = Complex[3][7];
using Magnitudes = float[3][17];

// Contiguous slopes let each lane follow one hypothesis in symbol order.
struct Rotations
{
  float re[7][17];
  float im[7][17];

  explicit Rotations (std::array<double, 17> const& slopes)
  {
    for (int s = 0; s < 7; ++s)
      for (int k = 0; k < 17; ++k)
        {
          double const phase = -s * slopes[k];
          re[s][k] = static_cast<float> (std::cos (phase));
          im[s][k] = static_cast<float> (std::sin (phase));
        }
  }
};

inline float scalar (Complex const* group, Rotations const& r, int k)
{
  Complex z {};
  for (int s = 0; s < 7; ++s)
    z += group[s] * Complex (r.re[s][k], r.im[s][k]);
  return std::abs (z);
}

// GCC on AArch64 can contract different complex products in SIMD and
// scalar code. Keep the scalar path there and on x86 FMA builds.
#if (defined(__GNUC__) || defined(__clang__)) && !defined(__FAST_MATH__) \
  && ((defined(__aarch64__) && defined(__ARM_NEON) && defined(__clang__)) \
      || (defined(__x86_64__) && defined(__SSE2__) && !defined(__FMA__)))
// Use the same arithmetic on NEON, SSE2 and AVX. Never fuse a multiply
// with an add, and keep the original scalar complex magnitude rounding.
template<typename V>
__attribute__((always_inline)) inline void lanes (Symbols const& z, Rotations const& r, Magnitudes& out)
{
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
  constexpr int width = sizeof (V) / sizeof (float);
  for (int g = 0; g < 3; ++g)
    {
      float real[16], imag[16];
      for (int k = 0; k < 16; k += width)
        {
          V re {}, im {};
          for (int s = 0; s < 7; ++s)
            {
              V c, t;
              std::memcpy (&c, &r.re[s][k], sizeof (c));
              std::memcpy (&t, &r.im[s][k], sizeof (t));
              float const x = z[g][s].real (), y = z[g][s].imag ();
              re += x * c - y * t;
              im += y * c + x * t;
            }
          std::memcpy (&real[k], &re, sizeof (re));
          std::memcpy (&imag[k], &im, sizeof (im));
        }
      for (int k = 0; k < 16; ++k)
        out[g][k] = std::abs (Complex (real[k], imag[k]));
      out[g][16] = scalar (z[g], r, 16);
    }
}

#if defined(__x86_64__)
// Only floating-point instructions are needed, so AVX2 CPUs share the AVX path.
__attribute__((target("avx"))) inline void avx (Symbols const& z, Rotations const& r, Magnitudes& out)
{
  using Float8 = float __attribute__((vector_size(32)));
  lanes<Float8> (z, r, out);
}
#endif

inline void calculate (Symbols const& z, Rotations const& r, Magnitudes& out)
{
#if defined(__x86_64__)
  // The compiler's AVX probe includes OS support for the XMM/YMM state.
  if (__builtin_cpu_supports ("avx"))
    return avx (z, r, out);
#endif
  using Float4 = float __attribute__((vector_size(16)));
  lanes<Float4> (z, r, out);
}

#else
inline void calculate (Symbols const& z, Rotations const& r, Magnitudes& out)
{
  for (int g = 0; g < 3; ++g)
    for (int k = 0; k < 17; ++k)
      out[g][k] = scalar (z[g], r, k);
}
#endif

} // namespace decodium::prime8::projection
