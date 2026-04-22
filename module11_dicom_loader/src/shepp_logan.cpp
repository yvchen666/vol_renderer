// shepp_logan.cpp — Classic Shepp-Logan head phantom generator
// Reference: Shepp & Logan, "The Fourier Reconstruction of a Head Section",
//            IEEE Trans. Nuclear Science, 1974.
//
// The phantom consists of 10 ellipsoids (actually elliptic cylinders in 2D,
// extended to 3D as ellipsoids) with different attenuation values.
// The result models a simplified human head cross-section.

#include "shepp_logan.h"
#include <cmath>
#include <algorithm>

namespace {

// Each ellipsoid is defined by:
//   center (cx, cy, cz), semi-axes (a, b, c),
//   rotation angle theta around Z axis (degrees),
//   and attenuation value rho.
struct Ellipsoid {
    double cx, cy, cz;   // center in [-1,1]^3
    double a, b, c;      // semi-axes
    double theta;        // rotation around Z (degrees)
    double rho;          // density value (can be negative = subtract)
};

// Classic Shepp-Logan parameter table (2D extended to 3D)
// Values from the original 1974 paper + 3D extension
static const Ellipsoid kEllipsoids[] = {
    // cx      cy     cz    a       b      c     theta   rho
    {  0.0,   0.0,   0.0,  0.69,  0.92,  0.9,    0.0,  2.00},  // outer skull
    {  0.0,  -0.0184, 0.0, 0.6624, 0.874, 0.88,  0.0, -0.98},  // brain
    {  0.22,  0.0,   0.0,  0.11,  0.31,  0.21, -18.0, -0.02},  // right eye socket
    { -0.22,  0.0,   0.0,  0.16,  0.41,  0.22,  18.0, -0.02},  // left eye socket
    {  0.0,   0.35,  0.0,  0.21,  0.25,  0.35,   0.0,  0.01},  // ventricle
    {  0.0,   0.1,   0.0,  0.046, 0.046, 0.046,  0.0,  0.01},  // small detail
    {  0.0,  -0.1,   0.0,  0.046, 0.046, 0.046,  0.0,  0.01},  // small detail
    { -0.08, -0.605, 0.0,  0.046, 0.023, 0.02,   0.0,  0.01},  // nose bridge
    {  0.0,  -0.605, 0.0,  0.023, 0.023, 0.02,   0.0,  0.01},  // nasal cavity
    {  0.06, -0.605, 0.0,  0.023, 0.046, 0.02,   0.0,  0.01},  // nasal cavity
};
static const int kNumEllipsoids = 10;

} // anonymous namespace

std::vector<float> generateSheppLogan(int N) {
    std::vector<float> vol(size_t(N) * N * N, 0.0f);

    const double dn = double(N);

    for (int iz = 0; iz < N; ++iz) {
        double z = (iz + 0.5) / dn * 2.0 - 1.0;  // [-1, 1]
        for (int iy = 0; iy < N; ++iy) {
            double y = (iy + 0.5) / dn * 2.0 - 1.0;
            for (int ix = 0; ix < N; ++ix) {
                double x = (ix + 0.5) / dn * 2.0 - 1.0;

                double val = 0.0;
                for (int e = 0; e < kNumEllipsoids; ++e) {
                    const Ellipsoid& el = kEllipsoids[e];

                    // Translate to ellipsoid center
                    double dx = x - el.cx;
                    double dy = y - el.cy;
                    double dz = z - el.cz;

                    // Rotate in XY plane
                    double cosT = cos(el.theta * M_PI / 180.0);
                    double sinT = sin(el.theta * M_PI / 180.0);
                    double rx =  cosT * dx + sinT * dy;
                    double ry = -sinT * dx + cosT * dy;
                    double rz = dz;

                    // Ellipsoid equation: (rx/a)^2 + (ry/b)^2 + (rz/c)^2 <= 1
                    double f = (rx / el.a) * (rx / el.a)
                             + (ry / el.b) * (ry / el.b)
                             + (rz / el.c) * (rz / el.c);
                    if (f <= 1.0) {
                        val += el.rho;
                    }
                }

                // Clamp to [0,1]
                vol[iz * N * N + iy * N + ix] = float(std::clamp(val, 0.0, 2.0) / 2.0);
            }
        }
    }

    return vol;
}
