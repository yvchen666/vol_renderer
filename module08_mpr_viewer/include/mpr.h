#pragma once
#include <glm/glm.hpp>

// ─────────────────────────────────────────────────────────────────────────────
// MPRView — describes one 2D slice view
// ─────────────────────────────────────────────────────────────────────────────
struct MPRView {
    enum class Plane { Axial, Coronal, Sagittal };

    Plane plane        = Plane::Axial;
    float slicePos     = 0.5f;    // [0,1]: normalised position along slice axis
    float windowCenter = 0.5f;    // [0,1]: mapped from HU centre
    float windowWidth  = 1.0f;    // [0,1]: mapped from HU width

    // Returns a 4x4 matrix that transforms a unit quad [-1,1]^2 in clip-space
    // to the corresponding slice plane in normalised texture coordinates [0,1]^3.
    // The translation component encodes the slice position along the view axis.
    glm::mat4 sliceTransform() const;

    // Returns the colour used for the crosshair line drawn inside this view.
    glm::vec3 crosshairColor() const;
};
