#pragma once
#include "FtxFt8Coherent.hpp"
#include <algorithm>
#include <cmath>

namespace decodium::prime8 {
// Compute once on the first metric pass. Normalise per symbol so that a
// single strong carrier cannot dominate the three Costas groups.
inline float pilotBonus(const std::complex<float>* bins) {
  using C = std::complex<float>;
  C steps[3]{};
  float share=0;
  for(int g=0;g<3;++g){
    C prev{};
    for(int k=0;k<7;++k){
      const C* row=bins+8*(36*g+k);
      float total=0;
      for(int i=0;i<8;++i) total+=std::norm(row[i]);
      if(!std::isfinite(total)) return 0;
      const C z=row[ft8_coherent::costas[k]];
      const float power=std::norm(z);
      share+=power/(total+1.e-20f);
      const C unit=z/std::sqrt(power+1.e-20f);
      if(k) steps[g]+=unit*std::conj(prev);
      prev=unit;
    }
    steps[g]/=6.f;
  }
  // Phase increments rotate linearly between groups for linear drift.
  // Compare successive increments without unwrapping noisy phase angles.
  const float coherent=std::abs(steps[0]+steps[1]+steps[2])/3.f;
  const float drift=std::abs(steps[1]*std::conj(steps[0])+steps[2]*std::conj(steps[1]))/2.f;
  const float contrast=std::clamp((share/21.f-.125f)*3.f,0.f,1.f);
  return std::clamp(1.5f*coherent+drift+1.5f*contrast,0.f,4.f);
}
}
