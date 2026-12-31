#pragma once

#include <glm/glm.hpp>
#include <imgui.h>

struct GLFWwindow;

namespace onora::editor {

namespace icons {

inline constexpr const char* kPlay = "\uf04b";
inline constexpr const char* kPause = "\uf04c";
inline constexpr const char* kStop = "\uf04d";
inline constexpr const char* kCube = "\uf1b2";
inline constexpr const char* kCamera = "\uf03d";
inline constexpr const char* kSun = "\uf185";
inline constexpr const char* kLight = "\uf0eb";
inline constexpr const char* kGear = "\uf013";
inline constexpr const char* kFolder = "\uf07b";
inline constexpr const char* kFolderOpen = "\uf07c";
inline constexpr const char* kFile = "\uf15b";
inline constexpr const char* kSearch = "\uf002";
inline constexpr const char* kReset = "\uf021";
inline constexpr const char* kSelect = "\uf245";
inline constexpr const char* kMove = "\uf0b2";
inline constexpr const char* kRotate = "\uf01e";
inline constexpr const char* kScale = "\uf065";
inline constexpr const char* kHierarchy = "\uf0e8";
inline constexpr const char* kInspector = "\uf0ae";
inline constexpr const char* kChart = "\uf080";
inline constexpr const char* kClock = "\uf017";
inline constexpr const char* kLayers = "\uf24c";
inline constexpr const char* kGpu = "\uf2db";

}  // namespace icons

namespace palette {

inline constexpr ImU32 kBgVoid = IM_COL32(6, 6, 7, 255);
inline constexpr ImU32 kBgPanel = IM_COL32(12, 12, 13, 255);
inline constexpr ImU32 kBgWell = IM_COL32(8, 8, 9, 255);
inline constexpr ImU32 kBgHover = IM_COL32(28, 28, 31, 255);
inline constexpr ImU32 kBgActive = IM_COL32(40, 40, 44, 255);
inline constexpr ImU32 kBorder = IM_COL32(26, 26, 29, 255);
inline constexpr ImU32 kBorderFocus = IM_COL32(219, 222, 225, 255);
inline constexpr ImU32 kTextPrimary = IM_COL32(242, 243, 245, 255);
inline constexpr ImU32 kTextSecondary = IM_COL32(181, 186, 193, 255);
inline constexpr ImU32 kTextMuted = IM_COL32(128, 132, 142, 255);
inline constexpr ImU32 kAccent = IM_COL32(242, 243, 245, 255);
inline constexpr ImU32 kAccentHover = IM_COL32(255, 255, 255, 255);
inline constexpr ImU32 kPlayGreen = IM_COL32(62, 196, 134, 255);
inline constexpr ImU32 kStopRed = IM_COL32(224, 82, 82, 255);
inline constexpr ImU32 kWarnAmber = IM_COL32(229, 174, 62, 255);

}  // namespace palette

void applyEditorTheme(GLFWwindow* window);

auto uiFont() -> ImFont*;
auto monoFont() -> ImFont*;

void sectionLabel(const char* label);
auto actionButton(const char* label, float width = 0.0F, bool danger = false) -> bool;
auto fullWidthButton(const char* label, bool danger = false) -> bool;
auto drawVec3Control(const char* label, glm::vec3& values, float resetValue = 0.0F, float speed = 0.05F,
                     float columnWidth = 88.0F) -> bool;

}  // namespace onora::editor
