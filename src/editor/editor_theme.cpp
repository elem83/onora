#include "editor/editor_theme.hpp"

#include <cmath>

#include <GLFW/glfw3.h>
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <imgui_internal.h>
#include <print>
#include <simdjson.h>
#include <string>
#include <string_view>
#include <vector>

namespace onora::editor {

namespace {

ImFont* gUiFont = nullptr;
ImFont* gMonoFont = nullptr;

struct ThemeColors {
    ImU32 bgVoid = palette::kBgVoid;
    ImU32 bgPanel = palette::kBgPanel;
    ImU32 bgWell = palette::kBgWell;
    ImU32 bgHover = palette::kBgHover;
    ImU32 bgActive = palette::kBgActive;
    ImU32 border = palette::kBorder;
    ImU32 borderFocus = palette::kBorderFocus;
    ImU32 textPrimary = palette::kTextPrimary;
    ImU32 textSecondary = palette::kTextSecondary;
    ImU32 textMuted = palette::kTextMuted;
    ImU32 accent = palette::kAccent;
    ImU32 accentHover = palette::kAccentHover;
};

auto parseHexColor(std::string_view hex, const ImU32 fallback) -> ImU32 {
    if (hex.size() != 7 || hex[0] != '#') {
        return fallback;
    }
    char buf[7];
    for (size_t i = 0; i < 6; ++i) {
        buf[i] = hex[i + 1];
    }
    buf[6] = '\0';
    char* end = nullptr;
    const unsigned long rgb = std::strtoul(buf, &end, 16);
    if (end != buf + 6) {
        return fallback;
    }
    const ImU32 r = static_cast<ImU32>((rgb >> 16U) & 0xFFU);
    const ImU32 g = static_cast<ImU32>((rgb >> 8U) & 0xFFU);
    const ImU32 b = static_cast<ImU32>(rgb & 0xFFU);
    return IM_COL32(r, g, b, 255);
}

auto loadDesignTokens() -> ThemeColors {
    ThemeColors t;
    std::error_code ec;
    const std::filesystem::path tokenPath = "assets/design-tokens.json";
    if (!std::filesystem::is_regular_file(tokenPath, ec)) {
        return t;
    }
    simdjson::dom::parser parser;
    simdjson::dom::element doc;
    if (parser.load(tokenPath.string()).get(doc) != simdjson::SUCCESS) {
        return t;
    }
    simdjson::dom::element colors;
    if (doc["editorColors"].get(colors) != simdjson::SUCCESS &&
        doc["colors"].get(colors) != simdjson::SUCCESS) {
        return t;
    }
    auto apply = [&](const char* key, ImU32& target) {
        std::string_view hex;
        if (colors[key].get(hex) == simdjson::SUCCESS) {
            target = parseHexColor(hex, target);
        }
    };
    apply("bgVoid", t.bgVoid);
    apply("bgPanel", t.bgPanel);
    apply("bgWell", t.bgWell);
    apply("bgHover", t.bgHover);
    apply("bgActive", t.bgActive);
    apply("border", t.border);
    apply("borderFocus", t.borderFocus);
    apply("textPrimary", t.textPrimary);
    apply("textSecondary", t.textSecondary);
    apply("textMuted", t.textMuted);
    apply("accent", t.accent);
    apply("accentHover", t.accentHover);
    return t;
}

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
    s.ButtonTextAlign = ImVec2{0.5F, 0.5F};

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

    const ThemeColors t = loadDesignTokens();
    ImVec4* c = s.Colors;
    c[ImGuiCol_Text] = ImColor(t.textPrimary);
    c[ImGuiCol_TextDisabled] = ImColor(t.textMuted);
    c[ImGuiCol_WindowBg] = ImColor(t.bgPanel);
    c[ImGuiCol_ChildBg] = ImColor(t.bgVoid);
    c[ImGuiCol_PopupBg] = ImColor(t.bgWell);
    c[ImGuiCol_Border] = ImColor(t.border);
    c[ImGuiCol_BorderShadow] = ImVec4{0.0F, 0.0F, 0.0F, 0.0F};

    c[ImGuiCol_FrameBg] = ImColor(t.bgWell);
    c[ImGuiCol_FrameBgHovered] = ImColor(t.bgHover);
    c[ImGuiCol_FrameBgActive] = ImColor(t.bgActive);

    c[ImGuiCol_TitleBg] = ImColor(t.bgVoid);
    c[ImGuiCol_TitleBgActive] = ImColor(t.bgVoid);
    c[ImGuiCol_TitleBgCollapsed] = ImColor(t.bgVoid);
    c[ImGuiCol_MenuBarBg] = ImColor(t.bgVoid);

    c[ImGuiCol_ScrollbarBg] = ImColor(t.bgVoid);
    c[ImGuiCol_ScrollbarGrab] = ImColor(IM_COL32(38, 38, 42, 255));
    c[ImGuiCol_ScrollbarGrabHovered] = ImColor(IM_COL32(56, 56, 62, 255));
    c[ImGuiCol_ScrollbarGrabActive] = ImColor(t.accent);

    c[ImGuiCol_CheckMark] = ImColor(t.accent);
    c[ImGuiCol_SliderGrab] = ImColor(t.textSecondary);
    c[ImGuiCol_SliderGrabActive] = ImColor(t.accent);

    c[ImGuiCol_Button] = ImColor(t.bgWell);
    c[ImGuiCol_ButtonHovered] = ImColor(t.bgHover);
    c[ImGuiCol_ButtonActive] = ImColor(t.bgActive);

    c[ImGuiCol_Header] = withAlpha(t.accent, 38);
    c[ImGuiCol_HeaderHovered] = ImColor(t.bgHover);
    c[ImGuiCol_HeaderActive] = withAlpha(t.accent, 68);

    c[ImGuiCol_Separator] = ImColor(t.border);
    c[ImGuiCol_SeparatorHovered] = ImColor(t.borderFocus);
    c[ImGuiCol_SeparatorActive] = ImColor(t.accent);

    c[ImGuiCol_ResizeGrip] = ImVec4{0.0F, 0.0F, 0.0F, 0.0F};
    c[ImGuiCol_ResizeGripHovered] = withAlpha(t.accent, 120);
    c[ImGuiCol_ResizeGripActive] = ImColor(t.accent);

    c[ImGuiCol_Tab] = ImColor(t.bgVoid);
    c[ImGuiCol_TabHovered] = ImColor(t.bgHover);
    c[ImGuiCol_TabSelected] = ImColor(t.bgPanel);
    c[ImGuiCol_TabSelectedOverline] = ImColor(t.accent);
    c[ImGuiCol_TabDimmed] = ImColor(t.bgVoid);
    c[ImGuiCol_TabDimmedSelected] = ImColor(t.bgPanel);
    c[ImGuiCol_TabDimmedSelectedOverline] = ImVec4{0.0F, 0.0F, 0.0F, 0.0F};

    c[ImGuiCol_DockingPreview] = withAlpha(t.accent, 95);
    c[ImGuiCol_DockingEmptyBg] = ImColor(t.bgVoid);

    c[ImGuiCol_TableHeaderBg] = ImColor(t.bgWell);
    c[ImGuiCol_TableBorderStrong] = ImColor(t.border);
    c[ImGuiCol_TableBorderLight] = ImColor(IM_COL32(24, 24, 27, 255));
    c[ImGuiCol_TableRowBg] = ImVec4{0.0F, 0.0F, 0.0F, 0.0F};
    c[ImGuiCol_TableRowBgAlt] = ImVec4{1.0F, 1.0F, 1.0F, 0.018F};

    c[ImGuiCol_PlotLines] = ImColor(t.accent);
    c[ImGuiCol_PlotLinesHovered] = ImColor(t.accentHover);
    c[ImGuiCol_PlotHistogram] = ImColor(t.accent);
    c[ImGuiCol_TextSelectedBg] = withAlpha(t.accent, 85);
    c[ImGuiCol_NavHighlight] = ImColor(t.accent);
    c[ImGuiCol_DragDropTarget] = ImColor(t.accent);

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

auto actionButton(const char* label, const float width, const bool danger) -> bool {
    if (danger) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImColor(palette::kStopRed).Value);
    }
    const bool pressed = ImGui::Button(label, ImVec2{width, ImGui::GetFrameHeight()});
    if (danger) {
        ImGui::PopStyleColor();
    }
    return pressed;
}

auto fullWidthButton(const char* label, const bool danger) -> bool {
    return actionButton(label, std::max(ImGui::GetContentRegionAvail().x, 80.0F), danger);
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
