#include "editor/command_palette.hpp"

#include "editor/editor_theme.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <imgui.h>
#include <string_view>

namespace onora::editor {
namespace {

auto toLower(std::string_view s) -> std::string {
    std::string out;
    out.reserve(s.size());
    for (const char c : s) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

auto matchesQuery(const PaletteItem& item, const std::string& lowerQuery) -> bool {
    if (lowerQuery.empty()) {
        return true;
    }
    const std::string hay = toLower(item.category + " " + item.label + " " + item.detail);
    size_t start = 0;
    while (start < lowerQuery.size()) {
        const size_t space = lowerQuery.find(' ', start);
        const std::string_view token = space == std::string::npos
                                           ? std::string_view{lowerQuery}.substr(start)
                                           : std::string_view{lowerQuery}.substr(start, space - start);
        if (!token.empty() && hay.find(token) == std::string::npos) {
            return false;
        }
        if (space == std::string::npos) {
            break;
        }
        start = space + 1;
    }
    return true;
}

}

void CommandPalette::open() {
    open_ = true;
    focusInput_ = true;
    query_[0] = '\0';
    selectedIndex_ = 0;
}

void CommandPalette::close() {
    open_ = false;
    focusInput_ = false;
}

void CommandPalette::toggle() {
    if (open_) {
        close();
    } else {
        open();
    }
}

void CommandPalette::setItems(std::vector<PaletteItem> items) {
    items_ = std::move(items);
}

void CommandPalette::draw() {
    if (!open_) {
        return;
    }

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float width = std::min(620.0F, vp->WorkSize.x * 0.75F);
    const float height = std::min(420.0F, vp->WorkSize.y * 0.65F);
    const ImVec2 pos{
        vp->WorkPos.x + (vp->WorkSize.x - width) * 0.5F,
        vp->WorkPos.y + vp->WorkSize.y * 0.14F,
    };

    ImGui::SetNextWindowPos(pos, ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2{width, height}, ImGuiCond_Always);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImColor(palette::kBgPanel).Value);
    ImGui::PushStyleColor(ImGuiCol_Border, ImColor(palette::kBorderFocus).Value);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 6.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{12.0F, 10.0F});

    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                   ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                                   ImGuiWindowFlags_NoSavedSettings;

    if (ImGui::Begin("##OnoraCommandPalette", &open_, flags)) {
        if (focusInput_) {
            ImGui::SetKeyboardFocusHere();
            focusInput_ = false;
        }
        ImGui::SetNextItemWidth(-1.0F);
        const bool entered = ImGui::InputTextWithHint(
            "##paletteQuery", "Search commands, entities, assets... (Esc to close)", query_, sizeof(query_),
            ImGuiInputTextFlags_EnterReturnsTrue);

        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            close();
            ImGui::End();
            ImGui::PopStyleVar(3);
            ImGui::PopStyleColor(2);
            return;
        }

        const std::string lowerQuery = toLower(query_);
        std::vector<size_t> filtered;
        filtered.reserve(items_.size());
        for (size_t i = 0; i < items_.size(); ++i) {
            if (matchesQuery(items_[i], lowerQuery)) {
                filtered.push_back(i);
            }
        }

        if (filtered.empty()) {
            selectedIndex_ = 0;
        } else {
            if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, true)) {
                selectedIndex_ = (selectedIndex_ + 1) % static_cast<int>(filtered.size());
            } else if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, true)) {
                selectedIndex_ = selectedIndex_ <= 0 ? static_cast<int>(filtered.size()) - 1 : selectedIndex_ - 1;
            }
            if (selectedIndex_ >= static_cast<int>(filtered.size())) {
                selectedIndex_ = 0;
            }
        }

        ImGui::Separator();

        std::function<void()> pendingAction;
        if (ImGui::BeginChild("##paletteList", ImVec2{0.0F, 0.0F}, false)) {
            if (filtered.empty()) {
                ImGui::TextDisabled("No matches for '%s'", query_);
            } else {
                const int maxVisible = std::min<int>(static_cast<int>(filtered.size()), 60);
                for (int row = 0; row < maxVisible; ++row) {
                    const PaletteItem& item = items_[filtered[static_cast<size_t>(row)]];
                    const bool selected = row == selectedIndex_;
                    ImGui::PushID(row);
                    const std::string rowLabel = "##row";
                    if (ImGui::Selectable(rowLabel.c_str(), selected, ImGuiSelectableFlags_SpanAllColumns,
                                          ImVec2{0.0F, 24.0F})) {
                        pendingAction = item.action;
                    }
                    if (selected) {
                        ImGui::SetItemDefaultFocus();
                    }
                    ImGui::SameLine(8.0F);
                    ImGui::TextColored(ImColor(palette::kAccent).Value, "[%s]", item.category.c_str());
                    ImGui::SameLine(104.0F);
                    ImGui::TextUnformatted(item.label.c_str());
                    if (!item.detail.empty()) {
                        ImGui::SameLine();
                        ImGui::TextDisabled("  %s", item.detail.c_str());
                    }
                    if (!item.shortcut.empty()) {
                        const float rightX = ImGui::GetWindowWidth() - ImGui::CalcTextSize(item.shortcut.c_str()).x - 16.0F;
                        if (rightX > ImGui::GetCursorPosX()) {
                            ImGui::SameLine(rightX);
                            ImGui::TextDisabled("%s", item.shortcut.c_str());
                        }
                    }
                    ImGui::PopID();
                }
            }
        }
        ImGui::EndChild();

        if (entered && !filtered.empty()) {
            pendingAction = items_[filtered[static_cast<size_t>(selectedIndex_)]].action;
        }
        if (pendingAction) {
            close();
            pendingAction();
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(2);
}

}
