#include "drouin/shapefit.h"

#include <algorithm>
#include <cmath>

namespace drouin {

namespace {

constexpr float kPi = 3.14159265358979f;

// Evenly spaced points along the stroke, so slow parts don't weigh more.
std::vector<Vec2> resample(const std::vector<Vec2>& p, int n, float& length) {
    length = 0;
    for (size_t i = 1; i < p.size(); ++i) length += (p[i] - p[i - 1]).length();
    std::vector<Vec2> out;
    if (p.size() < 2 || length <= 0) return out;
    const float step = length / float(n - 1);
    out.push_back(p[0]);
    float carry = 0;
    for (size_t i = 1; i < p.size() && int(out.size()) < n; ++i) {
        Vec2 a = p[i - 1];
        const Vec2 b = p[i];
        float seg = (b - a).length();
        while (carry + seg >= step && int(out.size()) < n) {
            const float t = (step - carry) / seg;
            a = a + (b - a) * t;
            out.push_back(a);
            seg = (b - a).length();
            carry = 0;
        }
        carry += seg;
    }
    while (int(out.size()) < n) out.push_back(p.back());
    return out;
}

// Solves the 5x5 system m * x = v (Gaussian elimination, partial pivoting).
bool solve5(double m[5][6], double x[5]) {
    for (int c = 0; c < 5; ++c) {
        int piv = c;
        for (int r = c + 1; r < 5; ++r) if (std::fabs(m[r][c]) > std::fabs(m[piv][c])) piv = r;
        if (std::fabs(m[piv][c]) < 1e-12) return false;
        if (piv != c) for (int k = 0; k < 6; ++k) std::swap(m[c][k], m[piv][k]);
        for (int r = c + 1; r < 5; ++r) {
            const double f = m[r][c] / m[c][c];
            for (int k = c; k < 6; ++k) m[r][k] -= f * m[c][k];
        }
    }
    for (int r = 4; r >= 0; --r) {
        double s = m[r][5];
        for (int k = r + 1; k < 5; ++k) s -= m[r][k] * x[k];
        x[r] = s / m[r][r];
    }
    return true;
}

}  // namespace

ShapeFit fitShape(const std::vector<Vec2>& raw, bool strict) {
    ShapeFit fit;
    if (raw.size() < 3) return fit;
    float length = 0;
    const std::vector<Vec2> p = resample(raw, 128, length);
    if (p.size() < 8 || length < 24.0f) return fit;
    const Vec2 s = p.front(), e = p.back();
    const float chord = (e - s).length();

    // ---- straight line: every point close to the chord
    if (chord > length * 0.8f) {
        const Vec2 d = (e - s) * (1.0f / chord);
        float dev = 0;
        for (const Vec2& q : p) {
            const Vec2 r = q - s;
            dev = std::max(dev, std::fabs(r.x * d.y - r.y * d.x));
        }
        if (dev <= std::max(strict ? 2.5f : 4.0f, length * (strict ? 0.025f : 0.045f))) {
            fit.kind = ShapeFit::Line;
            fit.a = s;
            fit.b = e;
            fit.error = dev / length;
            return fit;
        }
    }

    // ---- ellipse: the stroke must (nearly) close on itself
    if (chord > length * (strict ? 0.2f : 0.35f)) return fit;
    // Normalise (centroid, rms radius) for a well-conditioned fit.
    Vec2 c0(0, 0);
    for (const Vec2& q : p) c0 = c0 + q;
    c0 = c0 * (1.0f / float(p.size()));
    double rms = 0;
    for (const Vec2& q : p) rms += double((q - c0).x) * (q - c0).x + double((q - c0).y) * (q - c0).y;
    rms = std::sqrt(rms / double(p.size()));
    if (rms < 4) return fit;
    // Least squares conic: A x² + B xy + C y² + D x + E y = 1
    double m[5][6] = {};
    for (const Vec2& q : p) {
        const double x = (q.x - c0.x) / rms, y = (q.y - c0.y) / rms;
        const double row[5] = {x * x, x * y, y * y, x, y};
        for (int i = 0; i < 5; ++i) {
            for (int j = 0; j < 5; ++j) m[i][j] += row[i] * row[j];
            m[i][5] += row[i];
        }
    }
    double k[5];
    if (!solve5(m, k)) return fit;
    const double A = k[0], B = k[1], C = k[2], D = k[3], E = k[4], F = -1.0;
    if (B * B - 4 * A * C >= 0) return fit;  // not an ellipse
    const double det = 4 * A * C - B * B;
    const double x0 = (B * E - 2 * C * D) / det, y0 = (B * D - 2 * A * E) / det;
    const double th = 0.5 * std::atan2(B, A - C);
    const double ct = std::cos(th), st = std::sin(th);
    const double F0 = A * x0 * x0 + B * x0 * y0 + C * y0 * y0 + D * x0 + E * y0 + F;
    const double Ap = A * ct * ct + B * ct * st + C * st * st;
    const double Cp = A * st * st - B * ct * st + C * ct * ct;
    if (Ap == 0 || Cp == 0 || -F0 / Ap <= 0 || -F0 / Cp <= 0) return fit;
    double rx = std::sqrt(-F0 / Ap) * rms, ry = std::sqrt(-F0 / Cp) * rms;
    if (!std::isfinite(rx) || !std::isfinite(ry) || rx <= 1 || ry <= 1) return fit;
    if (std::max(rx, ry) / std::min(rx, ry) > 8) return fit;
    fit.center = Vec2(float(x0 * rms) + c0.x, float(y0 * rms) + c0.y);
    fit.rx = float(rx);
    fit.ry = float(ry);
    fit.angle = float(th);

    // How well the stroke follows it, and how far around it goes.
    double errSum = 0, errMax = 0, turned = 0, prevA = 0;
    for (size_t i = 0; i < p.size(); ++i) {
        const Vec2 r = p[i] - fit.center;
        const double u = r.x * ct + r.y * st, v = -r.x * st + r.y * ct;
        const double rr = std::sqrt((u / rx) * (u / rx) + (v / ry) * (v / ry));
        const double err = std::fabs(rr - 1.0);
        errSum += err;
        errMax = std::max(errMax, err);
        const double a = std::atan2(v / ry, u / rx);
        if (i == 0) fit.startAngle = float(a);
        else {
            double d = a - prevA;
            while (d > kPi) d -= 2 * kPi;
            while (d < -kPi) d += 2 * kPi;
            turned += d;
        }
        prevA = a;
    }
    fit.error = float(errSum / double(p.size()));
    fit.direction = turned >= 0 ? 1 : -1;
    const double coverage = std::fabs(turned) / (2 * kPi);
    if (coverage < (strict ? 0.9 : 0.75)) return ShapeFit{};
    if (fit.error > (strict ? 0.05 : 0.1) || errMax > (strict ? 0.16 : 0.3)) return ShapeFit{};
    // Nearly round: a perfect circle.
    if (std::min(rx, ry) / std::max(rx, ry) >= 0.85) {
        const float r = float((rx + ry) * 0.5);
        fit.kind = ShapeFit::Circle;
        fit.rx = fit.ry = r;
        const Vec2 r0 = p.front() - fit.center;
        fit.startAngle = std::atan2(r0.y, r0.x) - fit.angle;
    } else {
        fit.kind = ShapeFit::Ellipse;
    }
    return fit;
}

}  // namespace drouin
