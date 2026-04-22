#pragma once
#include <vector>
#include <cstddef>

// ---------------------------------------------------------------------------
// Shepp-Logan Phantom
// Classic mathematical head phantom for CT algorithm testing.
// Composed of 10 ellipsoids with different attenuation values.
// Returns normalized float data [0,1] of size N*N*N.
// ---------------------------------------------------------------------------
std::vector<float> generateSheppLogan(int N);
