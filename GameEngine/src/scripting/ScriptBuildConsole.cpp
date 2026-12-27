#include "ScriptBuildConsole.h"

#include <charconv>
#include <regex>

namespace scripting {
BuildMessage ParseBuildMessage(std::string text, const std::filesystem::path& project) {
  // MSVC: <path>(line[,column]): warning Cnnnn: ... [project.vcxproj].
  // Linker/MSBuild diagnostics without a source location still retain their severity.
  static const std::regex diagnostic(R"((?:^|:\s*)(fatal error|error|fehler|warning|warnung)(?:\s+[A-Z]+[0-9]+)?\s*:)", std::regex::icase);
  static const std::regex location(R"(^\s*(?:\d+>)?\s*(.+)\((\d+)(?:,\s*\d+)*\)\s*:\s*$)");
  BuildMessage message;
  message.text = std::move(text);
  std::smatch match;
  if (!std::regex_search(message.text, match, diagnostic)) return message;
  auto word = match[1].str();
  for (auto& ch : word) if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
  message.severity = word == "warning" || word == "warnung" ? BuildSeverity::Warning : BuildSeverity::Error;
  if (match.position() == 0) return message;
  const auto prefix = message.text.substr(0, match.position() + 1);
  if (std::regex_match(prefix, match, location)) {
    auto name = match[1].str();
    if (name.size() >= 2 && name.front() == '"' && name.back() == '"') name = name.substr(1, name.size() - 2);
    message.file = std::filesystem::path(std::u8string(name.begin(), name.end()));
    if (message.file.is_relative()) message.file = project / message.file;
    message.file = message.file.lexically_normal();
    const auto line = match[2].str();
    std::from_chars(line.data(), line.data() + line.size(), message.line);
  }
  return message;
}
} // namespace scripting
