#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace scripting {
enum class BuildSeverity { Info, Warning, Error };
struct BuildMessage {
  BuildSeverity severity = BuildSeverity::Info;
  std::string text;
  std::filesystem::path file;
  int line = 0;
};
BuildMessage ParseBuildMessage(std::string text, const std::filesystem::path& project);
} // namespace scripting
