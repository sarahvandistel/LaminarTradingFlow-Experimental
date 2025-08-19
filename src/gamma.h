#pragma once
#include <cmath>
#include <algorithm>

namespace bs {
    inline double norm_pdf(double x) { return std::exp(-0.5*x*x) / std::sqrt(2.0*M_PI); }

    // T in years, sigma > 0, S > 0, K > 0; q dividend yield (0 for index), r risk-free
    inline double gamma(double S, double K, double r, double q, double sigma, double T) {
        if (S <= 0 || K <= 0 || sigma <= 0 || T <= 0) return 0.0;
        const double sqrtT = std::sqrt(T);
        const double d1 = (std::log(S/K) + (r - q + 0.5*sigma*sigma)*T) / (sigma*sqrtT);
        return std::exp(-q*T) * norm_pdf(d1) / (S * sigma * sqrtT);
    }
}
