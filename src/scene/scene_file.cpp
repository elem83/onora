#include "scene_file.h"

#include <fstream>
#include <sstream>

auto loadSceneFile(const std::string& path, SceneFile& out, std::string& err) -> bool {
    std::ifstream f(path);
    if (!f) {
        err = "cannot open " + path;
        return false;
    }
    std::stringstream ss;
    ss << f.rdbuf();
    std::string json = ss.str();
    auto ec = glz::read_json(out, json);
    if (ec) {
        err = glz::format_error(ec, json);
        return false;
    }
    return true;
}

auto saveSceneFile(const std::string& path, const SceneFile& scene, std::string& err) -> bool {
    auto json = glz::write_json(scene);
    if (!json) {
        err = "write_json failed";
        return false;
    }
    std::ofstream f(path);
    if (!f) {
        err = "cannot write " + path;
        return false;
    }
    f << json.value();
    return true;
}
