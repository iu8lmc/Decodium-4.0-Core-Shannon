#ifndef DECODIUM_FT2LINK_PREAMBLE_SEARCH_HPP
#define DECODIUM_FT2LINK_PREAMBLE_SEARCH_HPP

#include <array>
#include <cmath>
#include <complex>
#include <vector>

namespace decodium { namespace ft2link { namespace detail {

// Both 400-baud reference envelopes use three samples per symbol.
// Accumulate the fifteen frequency hypotheses in parallel, preserving
// the symbol order within each bin and the previous tie-breaking order.
template<std::size_t Symbols>
class PreambleSearch {
    using Complex=std::complex<double>;
    using Bins=std::array<double,15>;
    struct Carrier {Bins re{},im{};};
    using Rotations=std::array<Carrier,Symbols>;
    static Rotations const& rotations() {
        static const Rotations table=[]{
            constexpr double pi=3.14159265358979323846;
            Rotations result{};
            for(int f=-7;f<=7;++f) {
                auto step=std::polar(1.,-2*pi*(f*.5)/400.);
                Complex rot(1.,0.);
                for(auto& row:result) {
                    row.re[f+7]=rot.real();
                    row.im[f+7]=rot.imag();
                    rot*=step;
                }
            }
            return result;
        }();
        return table;
    }

    std::vector<Complex> const& matched_;
    std::vector<double> power_;
public:
    PreambleSearch(std::vector<Complex> const& matched,std::size_t maxStart)
        : matched_(matched),power_(maxStart/3+1) {
        for(std::size_t j=0;j<power_.size();++j)
            for(std::size_t k=0;k<Symbols;++k)
                power_[j]+=std::norm(matched_[(j+k)*3]);
    }

    template<class Accept>
    void scan(unsigned char const* phase,Accept accept) const {
        static const std::array<Complex,4> conjugate{{{1,0},{0,-1},{-1,0},{0,1}}};
        auto const& table=rotations();
        for(std::size_t j=0;j<power_.size();++j) {
            double power=power_[j];
            if(!(power>0.) || !std::isfinite(power))continue;
            Bins re{},im{};
            for(std::size_t k=0;k<Symbols;++k) {
                auto value=matched_[(j+k)*3]*conjugate[phase[k]];
                auto const& c=table[k];
                for(std::size_t b=0;b<re.size();++b) {
                    re[b]+=value.real()*c.re[b]-value.imag()*c.im[b];
                    im[b]+=value.real()*c.im[b]+value.imag()*c.re[b];
                }
            }
            for(int f=-7;f<=7;++f) {
                auto score=std::norm(Complex(re[f+7],im[f+7]))/power;
                accept(j*3,f*.5,score);
            }
        }
    }
};

}}}
#endif
