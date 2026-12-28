#include "alethia/core/pagerank.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace alethia::core {

std::size_t pagerank_apriori_iterations(double alpha, double eps) {
    if (alpha < 0.0 || alpha >= 1.0) {
        throw std::invalid_argument("alpha must be in [0, 1)");
    }
    if (eps <= 0.0 || eps >= 2.0) {
        throw std::invalid_argument("eps must be in (0, 2)");
    }
    if (alpha == 0.0) {
        return 1;
    }
    const double raw = std::log(eps / 2.0) / std::log(alpha);
    if (raw <= 1.0) {
        return 1;
    }
    return static_cast<std::size_t>(std::ceil(raw));
}

PageRankResult compute_personalized_pagerank(
    const SparseMatrixCSC& q,
    const std::vector<double>& v,
    const PageRankOptions& options) {
    const std::size_t n = q.num_docs;
    if (v.size() != n) {
        throw std::invalid_argument("teleportation vector v size does not match num_docs");
    }
    if (options.alpha < 0.0 || options.alpha >= 1.0) {
        throw std::invalid_argument("alpha must be in [0, 1)");
    }
    if (options.eps <= 0.0) {
        throw std::invalid_argument("eps must be positive");
    }
    if (n == 0) {
        return PageRankResult{};
    }

    double v_sum = 0.0;
    for (double val : v) {
        if (val < 0.0 || !std::isfinite(val)) {
            throw std::invalid_argument("teleportation vector v must have finite non-negative entries");
        }
        v_sum += val;
    }
    if (std::abs(v_sum - 1.0) > 1e-6) {
        throw std::invalid_argument("teleportation vector v must belong to the probability simplex");
    }

    std::vector<double> x = v;
    std::vector<double> y(n, 0.0);
    std::vector<double> x_next(n, 0.0);

    std::size_t iterations = 0;
    double last_delta = 0.0;
    double error_bound = std::numeric_limits<double>::infinity();

    while (iterations < options.max_iterations) {
        std::fill(y.begin(), y.end(), 0.0);

        for (std::size_t j = 0; j < n; ++j) {
            const double xj = x[j];
            if (xj == 0.0) {
                continue;
            }
            for (const auto& entry : q.columns[j]) {
                y[entry.row] += options.alpha * entry.value * xj;
            }
        }

        double y_norm1 = 0.0;
        for (double val : y) {
            y_norm1 += val;
        }
        const double teleport_mass = std::max(0.0, 1.0 - y_norm1);

        double delta = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            x_next[i] = y[i] + teleport_mass * v[i];
            delta += std::abs(x_next[i] - x[i]);
        }

        x.swap(x_next);
        ++iterations;
        last_delta = delta;
        error_bound = (options.alpha * delta) / (1.0 - options.alpha);

        if (error_bound <= options.eps) {
            break;
        }
    }

    return PageRankResult{
        std::move(x),
        iterations,
        last_delta,
        error_bound,
    };
}

} // namespace alethia::core
