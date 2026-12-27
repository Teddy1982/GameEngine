#pragma once

#include <filesystem>
#include <functional>
#include <chrono>
#include <stop_token>
#include <string_view>
#include <string>
#include <vector>

namespace scripting::visualstudio {

struct Installation {
  std::filesystem::path msbuild;
  std::filesystem::path devenv;
};

Installation Find(std::stop_token stop = {});
enum class OpenStatus { Failed, Started, SolutionOpened, FileOpened, Cancelled };
struct OpenResult { OpenStatus status; std::string message; };
// Blocking worker API. An IDE launch is not confirmation that the requested file opened.
OpenResult Open(const Installation& tools, const std::filesystem::path& solution, const std::filesystem::path& file,
                int line = 0, std::stop_token stop = {}, std::chrono::milliseconds timeout = std::chrono::seconds(25));
std::string DecodeBuildOutput(std::string_view bytes);
std::wstring QuoteArgument(std::wstring_view argument);
bool SameSolution(const std::filesystem::path& actual, const std::filesystem::path& requested);
unsigned Build(const Installation& tools, const std::filesystem::path& project,
               const std::wstring& configuration, const std::wstring& platform, const std::filesystem::path& log,
               std::stop_token stop = {}, const std::function<void()>& progress = {}, bool rebuild = false);
void GenerateDebugProfile(const std::filesystem::path& file, const std::filesystem::path& executable,
                          const std::filesystem::path& workingDirectory);
void Generate(const std::filesystem::path& projectRoot, const std::filesystem::path& sdk,
              const std::vector<std::filesystem::path>& files);

} // namespace scripting::visualstudio
