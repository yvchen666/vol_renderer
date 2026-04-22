#include "tf_editor.h"
#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <cstring>

// ─────────────────────────────────────────────────────────────────────────────
// Constructor — default transfer function
// ─────────────────────────────────────────────────────────────────────────────
TFEditor::TFEditor()
{
    loadPreset("Bone");
}

// ─────────────────────────────────────────────────────────────────────────────
// Control-point management
// ─────────────────────────────────────────────────────────────────────────────
void TFEditor::addPoint(float pos, glm::vec4 color)
{
    TFControlPoint cp;
    cp.pos   = pos;
    cp.color = color;
    points.push_back(cp);
    sortPoints();
}

void TFEditor::removePoint(int index)
{
    if (index < 0 || index >= (int)points.size()) return;
    // Never remove first or last point
    if (points.size() <= 2) return;
    if (index == 0 || index == (int)points.size()-1) return;
    points.erase(points.begin() + index);
}

void TFEditor::sortPoints()
{
    std::sort(points.begin(), points.end(),
              [](const TFControlPoint& a, const TFControlPoint& b){
                  return a.pos < b.pos;
              });
}

// ─────────────────────────────────────────────────────────────────────────────
// Bake — linear interpolation to 256-entry RGBA LUT
// ─────────────────────────────────────────────────────────────────────────────
std::array<glm::vec4, 256> TFEditor::bake() const
{
    std::array<glm::vec4, 256> lut;

    if (points.empty()) {
        for (auto& c : lut) c = glm::vec4(0.f);
        return lut;
    }
    if (points.size() == 1) {
        for (auto& c : lut) c = points[0].color;
        return lut;
    }

    for (int i = 0; i < 256; ++i) {
        float t = (float)i / 255.f;

        // Find segment
        if (t <= points.front().pos) {
            lut[i] = points.front().color;
            continue;
        }
        if (t >= points.back().pos) {
            lut[i] = points.back().color;
            continue;
        }

        // Binary search for surrounding points
        int lo = 0, hi = (int)points.size() - 1;
        while (hi - lo > 1) {
            int mid = (lo + hi) / 2;
            if (points[mid].pos <= t) lo = mid;
            else hi = mid;
        }

        float span = points[hi].pos - points[lo].pos;
        float alpha = (span > 1e-6f) ? (t - points[lo].pos) / span : 0.f;
        lut[i] = glm::mix(points[lo].color, points[hi].color, alpha);
    }
    return lut;
}

// ─────────────────────────────────────────────────────────────────────────────
// Presets
// ─────────────────────────────────────────────────────────────────────────────
void TFEditor::loadPreset(const std::string& name)
{
    points.clear();
    presetName = name;

    if (name == "Bone") {
        // Dark background → translucent soft tissue → opaque bone
        points.push_back({0.00f, {0.0f, 0.0f, 0.0f, 0.00f}});
        points.push_back({0.20f, {0.2f, 0.1f, 0.1f, 0.02f}});
        points.push_back({0.40f, {0.6f, 0.4f, 0.2f, 0.10f}});
        points.push_back({0.60f, {0.9f, 0.8f, 0.6f, 0.40f}});
        points.push_back({0.80f, {1.0f, 1.0f, 0.9f, 0.80f}});
        points.push_back({1.00f, {1.0f, 1.0f, 1.0f, 1.00f}});
    }
    else if (name == "Soft Tissue") {
        points.push_back({0.00f, {0.0f, 0.0f, 0.0f, 0.00f}});
        points.push_back({0.25f, {0.0f, 0.0f, 0.0f, 0.00f}});
        points.push_back({0.35f, {0.8f, 0.4f, 0.3f, 0.30f}});
        points.push_back({0.55f, {0.9f, 0.6f, 0.5f, 0.60f}});
        points.push_back({0.70f, {1.0f, 0.8f, 0.7f, 0.50f}});
        points.push_back({1.00f, {1.0f, 0.9f, 0.8f, 0.20f}});
    }
    else if (name == "Rainbow") {
        points.push_back({0.00f, {0.0f, 0.0f, 0.0f, 0.00f}});
        points.push_back({0.20f, {0.0f, 0.0f, 1.0f, 0.30f}});
        points.push_back({0.40f, {0.0f, 1.0f, 1.0f, 0.40f}});
        points.push_back({0.60f, {0.0f, 1.0f, 0.0f, 0.50f}});
        points.push_back({0.80f, {1.0f, 1.0f, 0.0f, 0.60f}});
        points.push_back({1.00f, {1.0f, 0.0f, 0.0f, 0.80f}});
    }
    else if (name == "MRI") {
        points.push_back({0.00f, {0.0f, 0.0f, 0.0f, 0.00f}});
        points.push_back({0.15f, {0.0f, 0.0f, 0.0f, 0.00f}});
        points.push_back({0.30f, {0.4f, 0.2f, 0.5f, 0.15f}});
        points.push_back({0.50f, {0.7f, 0.5f, 0.8f, 0.35f}});
        points.push_back({0.70f, {0.9f, 0.8f, 1.0f, 0.55f}});
        points.push_back({1.00f, {1.0f, 1.0f, 1.0f, 0.70f}});
    }
    else {
        // Custom / fallback: simple ramp
        points.push_back({0.00f, {0.0f, 0.0f, 0.0f, 0.00f}});
        points.push_back({1.00f, {1.0f, 1.0f, 1.0f, 1.00f}});
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// File I/O — simple text format:
//   # comment
//   pos r g b a
// ─────────────────────────────────────────────────────────────────────────────
void TFEditor::saveToFile(const char* path) const
{
    std::ofstream f(path);
    if (!f.is_open()) { fprintf(stderr,"Cannot write TF: %s\n", path); return; }
    f << "# Transfer Function — vol_renderer module09\n";
    f << "# pos r g b a\n";
    for (const auto& cp : points) {
        f << cp.pos << " "
          << cp.color.r << " "
          << cp.color.g << " "
          << cp.color.b << " "
          << cp.color.a << "\n";
    }
}

void TFEditor::loadFromFile(const char* path)
{
    std::ifstream f(path);
    if (!f.is_open()) { fprintf(stderr,"Cannot read TF: %s\n", path); return; }
    points.clear();
    presetName = "Custom";
    std::string line;
    while (std::getline(f, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream ss(line);
        TFControlPoint cp;
        ss >> cp.pos >> cp.color.r >> cp.color.g >> cp.color.b >> cp.color.a;
        points.push_back(cp);
    }
    sortPoints();
    if (points.empty()) loadPreset("Bone");
}

// ─────────────────────────────────────────────────────────────────────────────
// Histogram
// ─────────────────────────────────────────────────────────────────────────────
void TFEditor::computeHistogram(const std::vector<float>& vol)
{
    histogram.fill(0.f);
    for (float v : vol) {
        int bin = (int)(v * 255.f);
        bin = std::max(0, std::min(255, bin));
        histogram[bin] += 1.f;
    }
    // Normalise to [0,1] with log scale for better visibility
    float maxH = 1.f;
    for (float h : histogram) maxH = std::max(maxH, h);
    for (float& h : histogram) {
        h = h / maxH;
        h = std::log(1.f + h * 100.f) / std::log(101.f); // log compression
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// renderUI
// ─────────────────────────────────────────────────────────────────────────────
bool TFEditor::renderUI()
{
    bool modified = false;

    // ── Preset dropdown ──────────────────────────────────────────────────
    static const char* presetNames[] = {"Bone","Soft Tissue","Rainbow","MRI","Custom"};
    int currentPreset = 4; // Custom by default
    for (int i = 0; i < 4; ++i) {
        if (presetName == presetNames[i]) { currentPreset = i; break; }
    }
    if (ImGui::Combo("Preset##TF", &currentPreset, presetNames, 5)) {
        if (currentPreset < 4) {
            loadPreset(presetNames[currentPreset]);
            modified = true;
        }
    }

    ImGui::Separator();

    // ── TF canvas ────────────────────────────────────────────────────────
    ImVec2 canvasPos  = ImGui::GetCursorScreenPos();
    ImVec2 canvasSize = ImVec2(ImGui::GetContentRegionAvail().x, 150.f);
    float  cW = canvasSize.x, cH = canvasSize.y;

    ImDrawList* draw = ImGui::GetWindowDrawList();

    // Background
    draw->AddRectFilled(canvasPos,
                        ImVec2(canvasPos.x + cW, canvasPos.y + cH),
                        IM_COL32(30, 30, 30, 255));
    draw->AddRect(canvasPos,
                  ImVec2(canvasPos.x + cW, canvasPos.y + cH),
                  IM_COL32(80, 80, 80, 255));

    // ── Histogram bars (grey) ────────────────────────────────────────────
    float barW = cW / 256.f;
    for (int i = 0; i < 256; ++i) {
        float h = histogram[i] * cH;
        if (h < 1.f) continue;
        float x0 = canvasPos.x + i * barW;
        float y0 = canvasPos.y + cH - h;
        float x1 = x0 + barW + 0.5f;
        float y1 = canvasPos.y + cH;
        draw->AddRectFilled(ImVec2(x0,y0), ImVec2(x1,y1), IM_COL32(100,100,100,120));
    }

    // ── Baked TF gradient strip (height = 16px at top of canvas) ─────────
    auto lut = bake();
    float stripH = 18.f;
    for (int i = 0; i < 256; ++i) {
        glm::vec4 c = lut[i];
        ImU32 col = IM_COL32(
            (int)(c.r * 255), (int)(c.g * 255),
            (int)(c.b * 255), (int)(c.a * 255));
        float x0 = canvasPos.x + i * barW;
        draw->AddRectFilled(ImVec2(x0, canvasPos.y),
                            ImVec2(x0 + barW + 0.5f, canvasPos.y + stripH), col);
    }

    // ── Opacity curve ────────────────────────────────────────────────────
    // Draw line segments connecting alpha values
    for (size_t i = 1; i < 256; ++i) {
        float x0 = canvasPos.x + (i-1) * barW + barW*0.5f;
        float y0 = canvasPos.y + cH - lut[i-1].a * (cH - stripH - 2.f) - 2.f;
        float x1 = canvasPos.x + i * barW + barW*0.5f;
        float y1 = canvasPos.y + cH - lut[i  ].a * (cH - stripH - 2.f) - 2.f;
        draw->AddLine(ImVec2(x0,y0), ImVec2(x1,y1), IM_COL32(255,255,100,200), 1.5f);
    }

    // ── Control-point circles ────────────────────────────────────────────
    const float R = 6.f;
    for (int i = 0; i < (int)points.size(); ++i) {
        const auto& cp = points[i];
        float x = canvasPos.x + cp.pos * cW;
        float y = canvasPos.y + cH - cp.color.a * (cH - stripH - 2.f) - 2.f;
        ImU32 fill = IM_COL32(
            (int)(cp.color.r*255), (int)(cp.color.g*255),
            (int)(cp.color.b*255), 255);
        ImU32 outline = (i == m_dragIndex) ?
            IM_COL32(255,255,255,255) : IM_COL32(200,200,200,200);
        draw->AddCircleFilled(ImVec2(x,y), R, fill);
        draw->AddCircle(ImVec2(x,y), R, outline, 16, 1.5f);
    }

    // Invisible button over canvas to capture interactions
    ImGui::InvisibleButton("##tfCanvas", canvasSize);
    bool hovered = ImGui::IsItemHovered();
    bool lmbDown = ImGui::IsMouseDown(ImGuiMouseButton_Left);
    bool lmbClick = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    bool rmbClick = ImGui::IsMouseClicked(ImGuiMouseButton_Right);
    ImVec2 mouse  = ImGui::GetMousePos();

    // Convert mouse position to canvas-local [0,1]
    float mx = (mouse.x - canvasPos.x) / cW;
    float my = 1.f - (mouse.y - canvasPos.y - 2.f) / (cH - stripH - 2.f);
    mx = std::max(0.f, std::min(1.f, mx));
    my = std::max(0.f, std::min(1.f, my));

    // Find nearest control point (for drag / delete)
    auto nearestCP = [&]() -> int {
        float minDist = 20.f; // pixels
        int best = -1;
        for (int i = 0; i < (int)points.size(); ++i) {
            float cpX = canvasPos.x + points[i].pos * cW;
            float cpY = canvasPos.y + cH - points[i].color.a * (cH - stripH - 2.f) - 2.f;
            float dx = mouse.x - cpX, dy = mouse.y - cpY;
            float dist = std::sqrt(dx*dx + dy*dy);
            if (dist < minDist) { minDist = dist; best = i; }
        }
        return best;
    };

    if (hovered) {
        if (lmbClick) {
            int hit = nearestCP();
            if (hit >= 0) {
                m_dragIndex = hit;
            } else {
                // Add new point
                glm::vec4 newColor = glm::vec4(mx, 1.f-mx, 0.5f, my);
                addPoint(mx, newColor);
                modified = true;
                m_dragIndex = -1;
            }
        }
        if (rmbClick) {
            int hit = nearestCP();
            if (hit > 0 && hit < (int)points.size()-1) {
                // Open colour picker for this point
                m_colorEditIndex = hit;
                m_showColorPicker = true;
            }
        }
    }

    if (m_dragIndex >= 0 && lmbDown) {
        // Allow horizontal drag (don't move endpoints)
        if (m_dragIndex > 0 && m_dragIndex < (int)points.size()-1) {
            points[m_dragIndex].pos = mx;
        }
        // Always allow vertical (alpha) drag
        points[m_dragIndex].color.a = my;
        sortPoints();
        modified = true;
    }
    if (!lmbDown) m_dragIndex = -1;

    ImGui::Spacing();

    // ── Colour picker popup ───────────────────────────────────────────────
    if (m_showColorPicker && m_colorEditIndex >= 0 &&
        m_colorEditIndex < (int)points.size())
    {
        ImGui::OpenPopup("##colorPicker");
        m_showColorPicker = false;
    }
    if (ImGui::BeginPopup("##colorPicker")) {
        if (m_colorEditIndex >= 0 && m_colorEditIndex < (int)points.size()) {
            ImGui::Text("Edit Control Point Color");
            glm::vec4& c = points[m_colorEditIndex].color;
            float col4[4] = {c.r, c.g, c.b, c.a};
            if (ImGui::ColorPicker4("##cp_color", col4,
                ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_NoSidePreview))
            {
                c = glm::vec4(col4[0], col4[1], col4[2], col4[3]);
                modified = true;
            }
            if (ImGui::Button("Close")) {
                ImGui::CloseCurrentPopup();
                m_colorEditIndex = -1;
            }
        }
        ImGui::EndPopup();
    }

    // ── Control-point list (text) ─────────────────────────────────────────
    ImGui::Separator();
    ImGui::Text("Control Points (%zu)", points.size());
    ImGui::BeginChild("##cpList", ImVec2(0, 90), true);
    for (int i = 0; i < (int)points.size(); ++i) {
        const auto& cp = points[i];
        ImGui::Text("[%d] pos=%.3f  rgba=(%.2f, %.2f, %.2f, %.2f)",
                    i, cp.pos, cp.color.r, cp.color.g, cp.color.b, cp.color.a);
        if (i > 0 && i < (int)points.size()-1) {
            ImGui::SameLine();
            char buf[32]; snprintf(buf, sizeof(buf), "Del##%d", i);
            if (ImGui::SmallButton(buf)) {
                removePoint(i);
                modified = true;
                break; // avoid iterator invalidation
            }
        }
    }
    ImGui::EndChild();

    // ── File I/O buttons ──────────────────────────────────────────────────
    ImGui::Separator();
    if (ImGui::Button("Save TF")) saveToFile("transfer_function.tf");
    ImGui::SameLine();
    if (ImGui::Button("Load TF")) { loadFromFile("transfer_function.tf"); modified = true; }
    ImGui::SameLine();
    if (ImGui::Button("Reset")) { loadPreset("Bone"); modified = true; }

    return modified;
}
