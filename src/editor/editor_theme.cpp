#include "editor/editor_theme.hpp"

#include <cmath>

#include <GLFW/glfw3.h>
#include <algorithm>
#include <filesystem>
#include <imgui_internal.h>
#include <print>
#include <string>
#include <vector>

namespace onora::editor {

namespace {

ImFont* gUiFont = nullptr;
ImFont* gMonoFont = nullptr;

auto withAlpha(const ImU32 col, const int alpha) -> ImVec4 {
    const ImU32 masked = (col & 0x00FFFFFFU) | (static_cast<ImU32>(alpha) << 24U);
    return ImColor(masked).Value;
}

auto findFirstExisting(const std::vector<std::string>& candidates) -> std::string {
    std::error_code ec;
    for (const auto& path : candidates) {
        if (!path.empty() && std::filesystem::is_regular_file(path, ec)) {
            return path;
        }
    }
    return {};
}

const ImWchar kIconRanges[] = {0xf000, 0xf2ff, 0};

}  // namespace

void applyEditorTheme(GLFWwindow* window) {
    float scaleX = 1.0F;
    float scaleY = 1.0F;
    if (window != nullptr) {
        glfwGetWindowContentScale(window, &scaleX, &scaleY);
    }
    const float scale = std::max({scaleX, scaleY, 1.0F});

    ImGuiStyle& s = ImGui::GetStyle();
    s = ImGuiStyle{};

    s.WindowRounding = 2.0F;
    s.ChildRounding = 2.0F;
    s.FrameRounding = 3.0F;
    s.PopupRounding = 3.0F;
    s.ScrollbarRounding = 2.0F;
    s.GrabRounding = 2.0F;
    s.TabRounding = 2.0F;
    s.TabBarBorderSize = 1.0F;
    s.TabBarOverlineSize = 2.0F;

    s.WindowBorderSize = 1.0F;
    s.ChildBorderSize = 1.0F;
    s.FrameBorderSize = 1.0F;
    s.PopupBorderSize = 1.0F;

    s.WindowPadding = ImVec2{8.0F, 8.0F};
    s.FramePadding = ImVec2{8.0F, 4.0F};
    s.CellPadding = ImVec2{6.0F, 3.0F};
    s.ItemSpacing = ImVec2{6.0F, 5.0F};
    s.ItemInnerSpacing = ImVec2{5.0F, 4.0F};
    s.IndentSpacing = 16.0F;
    s.ScrollbarSize = 9.0F;
    s.GrabMinSize = 8.0F;
    s.WindowMenuButtonPosition = ImGuiDir_None;
    s.DockingSeparatorSize = 1.0F;

    ImVec4* c = s.Colors;
    c[ImGuiCol_Text] = ImColor(palette::kTextPrimary);
    c[ImGuiCol_TextDisabled] = ImColor(palette::kTextMuted);
    c[ImGuiCol_WindowBg] = ImColor(palette::kBgPanel);
    c[ImGuiCol_ChildBg] = ImColor(palette::kBgVoid);
    c[ImGuiCol_PopupBg] = ImColor(palette::kBgWell);
    c[ImGuiCol_Border] = ImColor(palette::kBorder);
    c[ImGuiCol_BorderShadow] = ImVec4{0.0F, 0.0F, 0.0F, 0.0F};

    c[ImGuiCol_FrameBg] = ImColor(palette::kBgWell);
    c[ImGuiCol_FrameBgHovered] = ImColor(palette::kBgHover);
    c[ImGuiCol_FrameBgActive] = ImColor(palette::kBgActive);

    c[ImGuiCol_TitleBg] = ImColor(palette::kBgVoid);
    c[ImGuiCol_TitleBgActive] = ImColor(palette::kBgVoid);
    c[ImGuiCol_TitleBgCollapsed] = ImColor(palette::kBgVoid);
    c[ImGuiCol_MenuBarBg] = ImColor(palette::kBgVoid);

    c[ImGuiCol_ScrollbarBg] = ImColor(palette::kBgVoid);
    c[ImGuiCol_ScrollbarGrab] = ImColor(IM_COL32(48, 48, 56, 255));
    c[ImGuiCol_ScrollbarGrabHovered] = ImColor(IM_COL32(72, 72, 84, 255));
    c[ImGuiCol_ScrollbarGrabActive] = ImColor(palette::kAccent);

    c[ImGuiCol_CheckMark] = ImColor(palette::kAccent);
    c[ImGuiCol_SliderGrab] = ImColor(palette::kTextSecondary);
    c[ImGuiCol_SliderGrabActive] = ImColor(palette::kAccent);

    c[ImGuiCol_Button] = ImColor(palette::kBgWell);
    c[ImGuiCol_ButtonHovered] = ImColor(palette::kBgHover);
    c[ImGuiCol_ButtonActive] = ImColor(palette::kBgActive);

    c[ImGuiCol_Header] = withAlpha(palette::kAccent, 38);
    c[ImGuiCol_HeaderHovered] = ImColor(palette::kBgHover);
    c[ImGuiCol_HeaderActive] = withAlpha(palette::kAccent, 68);

    c[ImGuiCol_Separator] = ImColor(palette::kBorder);
    c[ImGuiCol_SeparatorHovered] = ImColor(palette::kBorderFocus);
    c[ImGuiCol_SeparatorActive] = ImColor(palette::kAccent);

    c[ImGuiCol_ResizeGrip] = ImVec4{0.0F, 0.0F, 0.0F, 0.0F};
    c[ImGuiCol_ResizeGripHovered] = withAlpha(palette::kAccent, 120);
    c[ImGuiCol_ResizeGripActive] = ImColor(palette::kAccent);

    c[ImGuiCol_Tab] = ImColor(palette::kBgVoid);
    c[ImGuiCol_TabHovered] = ImColor(palette::kBgHover);
    c[ImGuiCol_TabSelected] = ImColor(palette::kBgPanel);
    c[ImGuiCol_TabSelectedOverline] = ImColor(palette::kAccent);
    c[ImGuiCol_TabDimmed] = ImColor(palette::kBgVoid);
    c[ImGuiCol_TabDimmedSelected] = ImColor(palette::kBgPanel);
    c[ImGuiCol_TabDimmedSelectedOverline] = ImVec4{0.0F, 0.0F, 0.0F, 0.0F};

    c[ImGuiCol_DockingPreview] = withAlpha(palette::kAccent, 95);
    c[ImGuiCol_DockingEmptyBg] = ImColor(palette::kBgVoid);

    c[ImGuiCol_TableHeaderBg] = ImColor(palette::kBgWell);
    c[ImGuiCol_TableBorderStrong] = ImColor(palette::kBorder);
    c[ImGuiCol_TableBorderLight] = ImColor(IM_COL32(28, 28, 34, 255));
    c[ImGuiCol_TableRowBg] = ImVec4{0.0F, 0.0F, 0.0F, 0.0F};
    c[ImGuiCol_TableRowBgAlt] = ImVec4{1.0F, 1.0F, 1.0F, 0.018F};

    c[ImGuiCol_PlotLines] = ImColor(palette::kAccent);
    c[ImGuiCol_PlotLinesHovered] = ImColor(palette::kAccentHover);
    c[ImGuiCol_PlotHistogram] = ImColor(palette::kAccent);
    c[ImGuiCol_TextSelectedBg] = withAlpha(palette::kAccent, 85);
    c[ImGuiCol_NavHighlight] = ImColor(palette::kAccent);
    c[ImGuiCol_DragDropTarget] = ImColor(palette::kAccent);

    s.ScaleAllSizes(scale);

    ImGuiIO& io = ImGui::GetIO();
    const float fontSize = 14.5F * scale;
    const std::string textPath = findFirstExisting({
        "assets/fonts/text.ttf",
        "/usr/share/fonts/Adwaita/AdwaitaSans-Regular.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    });
    const std::string monoPath = findFirstExisting({
        "assets/fonts/mono.ttf",
        "/usr/share/fonts/TTF/JetBrainsMonoNerdFont-Regular.ttf",
        "/usr/share/fonts/TTF/JetBrainsMono-Regular.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
    });

    ImFontConfig cfg;
    cfg.OversampleH = 2;
    cfg.OversampleV = 1;
    cfg.PixelSnapH = false;

    if (!textPath.empty()) {
        gUiFont = io.Fonts->AddFontFromFileTTF(textPath.c_str(), fontSize, &cfg);
    } else {
        std::println(stderr, "editor: UI font not found, falling back to default");
        gUiFont = io.Fonts->AddFontDefault();
    }

    if (!monoPath.empty()) {
        ImFontConfig iconCfg;
        iconCfg.MergeMode = true;
        iconCfg.PixelSnapH = true;
        iconCfg.GlyphOffset = ImVec2{0.0F, 0.0F};
        io.Fonts->AddFontFromFileTTF(monoPath.c_str(), fontSize, &iconCfg, kIconRanges);
        gMonoFont = io.Fonts->AddFontFromFileTTF(monoPath.c_str(), fontSize * 0.90F, &cfg);
    }
}

auto uiFont() -> ImFont* {
    return gUiFont;
}

auto monoFont() -> ImFont* {
    return gMonoFont;
}

void sectionLabel(const char* label) {
    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Text, ImColor(palette::kTextSecondary).Value);
    ImGui::TextUnformatted(label);
    ImGui::PopStyleColor();
    ImGui::Separator();
}

auto drawVec3Control(const char* label, glm::vec3& values, const float resetValue, const float speed,
                     const float columnWidth) -> bool {
    bool changed = false;
    ImGui::PushID(label);

    if (ImGui::BeginTable("##vec3", 2, ImGuiTableFlags_SizingFixedFit)) {
        ImGui::TableSetupColumn("##label", ImGuiTableColumnFlags_WidthFixed, columnWidth);
        ImGui::TableSetupColumn("##values", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::AlignTextToFramePadding();
        ImGui::PushStyleColor(ImGuiCol_Text, ImColor(palette::kTextSecondary).Value);
        ImGui::TextUnformatted(label);
        ImGui::PopStyleColor();

        ImGui::TableSetColumnIndex(1);
        const float lineHeight = ImGui::GetFontSize() + (ImGui::GetStyle().FramePadding.y * 2.0F);
        const ImVec2 stripSize{3.0F, lineHeight};
        const float totalWidth = ImGui::GetContentRegionAvail().x;
        const float dragWidth = std::max((totalWidth - (stripSize.x * 3.0F) - 18.0F) / 3.0F, 36.0F);

        auto axis = [&](const char* id, float& component, const ImU32 barColor) {
            ImGui::PushID(id);
            ImGui::PushStyleColor(ImGuiCol_Button, ImColor(barColor).Value);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImColor(barColor).Value);
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImColor(barColor).Value);
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2{0.0F, 0.0F});
            if (ImGui::Button("##bar", stripSize)) {
                component = resetValue;
                changed = true;
            }
            ImGui::PopStyleVar();
            ImGui::PopStyleColor(3);
            ImGui::SameLine(0.0F, 2.0F);
            ImGui::SetNextItemWidth(dragWidth);
            if (monoFont() != nullptr) {
                ImGui::PushFont(monoFont());
            }
            if (ImGui::DragFloat("##val", &component, speed, 0.0F, 0.0F, "%.2f")) {
                changed = true;
            }
            if (monoFont() != nullptr) {
                ImGui::PopFont();
            }
            ImGui::PopID();
        };

        axis("X", values.x, IM_COL32(204, 68, 72, 255));
        ImGui::SameLine(0.0F, 4.0F);
        axis("Y", values.y, IM_COL32(72, 172, 92, 255));
        ImGui::SameLine(0.0F, 4.0F);
        axis("Z", values.z, IM_COL32(68, 128, 214, 255));

        ImGui::EndTable();
    }

    ImGui::PopID();
    return changed;
}

}  // namespace onora::editor
