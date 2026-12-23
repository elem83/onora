#pragma once

#include <functional>
#include <string>
#include <vector>

namespace onora::editor {

struct PaletteItem {
    std::string category;
    std::string label;
    std::string detail;
    std::string shortcut;
    std::function<void()> action;
};

class CommandPalette {
   public:
    void open();
    void close();
    void toggle();
    [[nodiscard]] auto isOpen() const -> bool { return open_; }

    void setItems(std::vector<PaletteItem> items);
    void draw();

   private:
    bool open_ = false;
    bool focusInput_ = false;
    char query_[128]{};
    int selectedIndex_ = 0;
    std::vector<PaletteItem> items_;
};

}
