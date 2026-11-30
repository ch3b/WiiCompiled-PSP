#pragma once

#include <string_view>

inline bool IsPspSceneArchive(std::string_view path)
{
    auto racePath = path;
    if (racePath.starts_with('/')) racePath.remove_prefix(1);
    if (racePath == "Race/Common.szs" ||
        (racePath.starts_with("Race/Common_") && racePath.ends_with(".szs")) ||
        (racePath.starts_with("Race/Course/") && racePath.ends_with(".szs"))) return true;
    if (path == "/Scene/Model/Driver.szs" || path == "/Scene/Model/Earth.szs" ||
        path == "/Scene/Model/BackModel.szs" ||
        path == "/Scene/Model/MiiBody.szs") return true;
    if (!path.starts_with("/Scene/UI/") || !path.ends_with(".szs")) return false;
    path.remove_prefix(sizeof("/Scene/UI/") - 1);
    path.remove_suffix(sizeof(".szs") - 1);
    if (path.size() >= 2 && path[path.size() - 2] == '_' &&
        std::string_view("EFGIS").find(path.back()) != std::string_view::npos) {
        path.remove_suffix(2);
    }
    return path == "MenuOther" || path == "Title" || path == "MenuSingle" ||
           path == "Race" || path == "Font";
}
