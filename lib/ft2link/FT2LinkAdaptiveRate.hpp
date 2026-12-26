#ifndef DECODIUM_FT2LINK_ADAPTIVE_RATE_HPP
#define DECODIUM_FT2LINK_ADAPTIVE_RATE_HPP
#include <cstddef>
namespace decodium { namespace ft2link {
class AdaptiveRate {
public:
 AdaptiveRate(bool wide, int recentMode, std::size_t bodyBytes, bool qam1024=false);
 static int select(double snr, bool wide);
 int retryMode(int retry, bool opening) const;
 void confirmed(double snr, int usedMode, int retry, bool opening);
 int chosen() const { return chosen_; }
private:
 bool wide_; int maximum_; int ceiling_; int chosen_; int clean_ {0}; int cooldown_ {3}; int lastMiss_ {-1};
};
}}
#endif
