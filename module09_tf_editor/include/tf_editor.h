#pragma once
#include <vector>
#include <array>
#include <string>
#include <glm/glm.hpp>

// ─────────────────────────────────────────────────────────────────────────────
// TFControlPoint — one control point on the transfer function curve
// ─────────────────────────────────────────────────────────────────────────────
struct TFControlPoint {
    float      pos;    // [0,1]: normalised density (intensity) position
    glm::vec4  color;  // rgba in [0,1]: colour and opacity at this point
};

// ─────────────────────────────────────────────────────────────────────────────
// TFEditor — manages a transfer function and provides ImGui widgets
// ─────────────────────────────────────────────────────────────────────────────
struct TFEditor {
    std::vector<TFControlPoint> points;

    // Histogram of the volume (256 buckets, normalised to [0,1])
    std::array<float, 256> histogram{};

    // Active preset name
    std::string presetName = "Custom";

    TFEditor();

    // ── Control-point management ──────────────────────────────────────────
    // Add / remove points (sorted by pos)
    void addPoint(float pos, glm::vec4 color);
    void removePoint(int index);
    void sortPoints();  // keep sorted by pos

    // ── Baking ────────────────────────────────────────────────────────────
    // Piecewise-linear interpolation → 256-entry RGBA LUT
    std::array<glm::vec4, 256> bake() const;

    // ── Presets ───────────────────────────────────────────────────────────
    void loadPreset(const std::string& name);

    // ── File I/O ──────────────────────────────────────────────────────────
    void saveToFile(const char* path) const;
    void loadFromFile(const char* path);

    // ── Histogram ─────────────────────────────────────────────────────────
    // Compute histogram from raw volume data (values in [0,1])
    void computeHistogram(const std::vector<float>& vol);

    // ── ImGui rendering ───────────────────────────────────────────────────
    // Draw the TF editor panel (call inside an ImGui window).
    // Returns true when the TF has been modified and needs rebaking.
    bool renderUI();

private:
    int  m_dragIndex = -1;    // index of point being dragged
    bool m_showColorPicker = false;
    int  m_colorEditIndex  = -1;
};
