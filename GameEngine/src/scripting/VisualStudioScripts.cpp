#include "VisualStudioScripts.h"

#define NOMINMAX
#include <Windows.h>
#include <shlwapi.h>
#include <xmllite.h>
#include <wrl/client.h>
#include <fstream>
#include <map>
#include <set>
#include <iomanip>
#include <sstream>
#include <algorithm>
#include <thread>
#include <atomic>
#include <oleauto.h>
#include <stdexcept>

#pragma comment(lib, "XmlLite.lib")
#pragma comment(lib, "Shlwapi.lib")
#pragma comment(lib, "Ole32.lib")
#pragma comment(lib, "OleAut32.lib")

namespace fs = std::filesystem;
namespace scripting::visualstudio {
namespace {
using Microsoft::WRL::ComPtr;
constexpr auto ProjectGuid = "{4ED5A913-0DEF-4426-8D8D-840E3BFD57A1}";
constexpr auto XmlNamespace = L"http://schemas.microsoft.com/developer/msbuild/2003";

struct Handle {
  HANDLE value = nullptr;
  ~Handle() { if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value); }
};

std::string Utf8(std::wstring_view text) {
  const int count = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
  std::string result(count, '\0');
  if (count) WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), count, nullptr, nullptr);
  return result;
}

std::string WindowsError(DWORD error) {
  wchar_t text[1024]{};
  const auto count = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
                                    error, 0, text, static_cast<DWORD>(std::size(text)), nullptr);
  std::wstring_view message(text, count);
  while (!message.empty() && (message.back() == L'\r' || message.back() == L'\n')) message.remove_suffix(1);
  return "Windows error " + std::to_string(error) + (message.empty() ? "" : ": " + Utf8(message));
}

bool Start(const fs::path& tool, const std::vector<std::wstring>& args, const fs::path& directory,
           HANDLE input, HANDLE output, Handle& child, HANDLE job = nullptr) {
  auto command = QuoteArgument(tool.wstring());
  for (const auto& arg : args) command += L" " + QuoteArgument(arg);
  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  if (output) {
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = input;
    startup.hStdOutput = startup.hStdError = output;
  }
  PROCESS_INFORMATION process{};
  if (!CreateProcessW(tool.c_str(), command.data(), nullptr, nullptr, output != nullptr,
      (output ? CREATE_NO_WINDOW : 0) | (job ? CREATE_SUSPENDED : 0), nullptr, directory.c_str(), &startup, &process)) {
    const auto error = GetLastError();
    throw std::runtime_error("Could not start " + Utf8(tool.wstring()) + " (" + WindowsError(error) + ").");
  }
  Handle thread{process.hThread};
  child.value = process.hProcess;
  if (job && (!AssignProcessToJobObject(job, child.value) || ResumeThread(thread.value) == DWORD(-1))) {
    const auto error = GetLastError();
    TerminateProcess(child.value, 1);
    throw std::runtime_error("Could not start MSBuild in its background job (" + WindowsError(error) + ").");
  }
  return true;
}

unsigned Finish(const Handle& child) {
  DWORD code = 1;
  if (WaitForSingleObject(child.value, INFINITE) != WAIT_OBJECT_0 || !GetExitCodeProcess(child.value, &code)) {
    throw std::runtime_error("Could not read the build process exit code.");
  }
  return code;
}

SECURITY_ATTRIBUTES Inheritable{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};

std::string Discover(const fs::path& vswhere, bool requireIde, std::stop_token stop) {
  Handle read, write, child;
  if (!CreatePipe(&read.value, &write.value, &Inheritable, 0) ||
      !SetHandleInformation(read.value, HANDLE_FLAG_INHERIT, 0)) return {};
  Handle input{CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &Inheritable,
                          OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
  if (input.value == INVALID_HANDLE_VALUE) return {};
  std::vector<std::wstring> args{L"-latest", L"-version", L"[17.0,18.0)", L"-products"};
  if (requireIde) args.insert(args.end(), {L"Microsoft.VisualStudio.Product.Community", L"Microsoft.VisualStudio.Product.Professional",
                                           L"Microsoft.VisualStudio.Product.Enterprise"});
  else args.push_back(L"*");
  args.insert(args.end(), {L"-requires", L"Microsoft.VisualStudio.Component.VC.Tools.x86.x64", L"Microsoft.Component.MSBuild",
                            L"-property", L"installationPath", L"-utf8"});
  if (!Start(vswhere, args, vswhere.parent_path(), input.value, write.value, child)) return {};
  CloseHandle(write.value);
  write.value = nullptr;
  std::string result;
  char chunk[1024];
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
  while (true) {
    if (stop.stop_requested() || std::chrono::steady_clock::now() >= deadline) {
      TerminateProcess(child.value, 1);
      throw std::runtime_error("Visual Studio discovery cancelled or timed out.");
    }
    DWORD available = 0;
    if (PeekNamedPipe(read.value, nullptr, 0, nullptr, &available, nullptr) && available) {
      DWORD count = 0;
      if (ReadFile(read.value, chunk, (std::min)(available, DWORD(sizeof(chunk))), &count, nullptr)) result.append(chunk, count);
      continue;
    }
    if (WaitForSingleObject(child.value, 30) == WAIT_OBJECT_0) {
      // A child can exit between PeekNamedPipe and WaitForSingleObject.
      if (PeekNamedPipe(read.value, nullptr, 0, nullptr, &available, nullptr) && available) continue;
      break;
    }
  }
  if (Finish(child) != 0) return {};
  if (result.starts_with("\xef\xbb\xbf")) result.erase(0, 3);
  while (!result.empty() && (result.back() == '\r' || result.back() == '\n')) result.pop_back();
  return result;
}

void Check(HRESULT result) {
  if (FAILED(result)) throw std::runtime_error("Could not write Visual Studio project XML.");
}

class Xml {
public:
  Xml() {
    mStream.Attach(SHCreateMemStream(nullptr, 0));
    if (!mStream) throw std::runtime_error("Could not allocate project XML stream.");
    Check(CreateXmlWriter(__uuidof(IXmlWriter), reinterpret_cast<void**>(mWriter.GetAddressOf()), nullptr));
    Check(mWriter->SetOutput(mStream.Get()));
    Check(mWriter->SetProperty(XmlWriterProperty_Indent, TRUE));
    Check(mWriter->WriteStartDocument(XmlStandalone_Omit));
  }
  void Begin(const wchar_t* name) { Check(mWriter->WriteStartElement(nullptr, name, XmlNamespace)); }
  void Attribute(const wchar_t* name, const wchar_t* value) { Check(mWriter->WriteAttributeString(nullptr, name, nullptr, value)); }
  void Value(const wchar_t* name, const wchar_t* value) { Check(mWriter->WriteElementString(nullptr, name, XmlNamespace, value)); }
  void End() { Check(mWriter->WriteEndElement()); }
  void Text(const wchar_t* text) { Check(mWriter->WriteString(text)); }
  void Comment(const wchar_t* text) { Check(mWriter->WriteComment(text)); }
  std::string Finish() {
    Check(mWriter->WriteEndDocument());
    Check(mWriter->Flush());
    STATSTG stat{};
    Check(mStream->Stat(&stat, STATFLAG_NONAME));
    if (stat.cbSize.HighPart) throw std::runtime_error("Project XML is too large.");
    Check(mStream->Seek({}, STREAM_SEEK_SET, nullptr));
    std::string bytes(stat.cbSize.LowPart, '\0');
    ULONG count;
    Check(mStream->Read(bytes.data(), stat.cbSize.LowPart, &count));
    if (count != bytes.size()) throw std::runtime_error("Could not read generated XML.");
    return bytes;
  }
private:
  ComPtr<IStream> mStream;
  ComPtr<IXmlWriter> mWriter;
};

std::wstring MSBuildLiteral(const fs::path& path) {
  std::wstring result;
  for (auto ch : path.wstring()) {
    if (std::wstring_view(L"%$@'();?*").find(ch) != std::wstring_view::npos) {
      constexpr auto hex = L"0123456789ABCDEF";
      result += {L'%', hex[ch >> 4], hex[ch & 15]};
    } else result += ch;
  }
  return result;
}

void VerifyGeneratedDestination(const fs::path& path) {
  if (!fs::exists(path)) return;
  std::ifstream input(path, std::ios::binary);
  const std::string existing(std::istreambuf_iterator<char>(input), {});
  if (!input || existing.find(ProjectGuid) == std::string::npos) {
    throw std::runtime_error("A non-engine GameScripts.sln or GameScripts.vcxproj already exists; it was not overwritten.");
  }
}

void WriteGenerated(const fs::path& path, const std::string& value) {
  { std::ifstream input(path, std::ios::binary);
    if (input && std::string(std::istreambuf_iterator<char>(input), {}) == value) return; }
  auto temporary = path;
  temporary += L".generating";
  std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
  output << value;
  output.close();
  if (!output || !MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
    throw std::runtime_error("Could not replace the generated Visual Studio project files.");
  }
}

void Import(Xml& xml, const wchar_t* file) {
  xml.Begin(L"Import"); xml.Attribute(L"Project", file); xml.End();
}

bool IsHeader(const fs::path& file) {
  return CompareStringOrdinal(file.extension().c_str(), -1, L".cpp", -1, TRUE) != CSTR_EQUAL;
}

std::uint64_t StableKey(std::wstring_view path, std::uint64_t seed = 14695981039346656037ull) {
  for (const wchar_t part : path) { seed = (seed ^ (part & 255)) * 1099511628211ull; seed = (seed ^ (part >> 8)) * 1099511628211ull; }
  return seed;
}
std::wstring Hex(std::uint64_t value) {
  std::wostringstream text;
  text << std::hex << std::setfill(L'0') << std::setw(16) << value;
  return text.str();
}
std::wstring FilterGuid(const std::wstring& folder) {
  auto key = Hex(StableKey(folder)) + Hex(StableKey(folder, 1099511628211ull));
  key[12] = L'5'; key[16] = L'a';
  return L"{" + key.substr(0, 8) + L"-" + key.substr(8, 4) + L"-" + key.substr(12, 4) + L"-" +
         key.substr(16, 4) + L"-" + key.substr(20) + L"}";
}

} // namespace

Installation Find(std::stop_token stop) {
  wchar_t programFiles[32768];
  const auto count = GetEnvironmentVariableW(L"ProgramFiles(x86)", programFiles, static_cast<DWORD>(std::size(programFiles)));
  if (!count || count >= std::size(programFiles)) return {};
  const auto vswhere = fs::path(programFiles) / L"Microsoft Visual Studio/Installer/vswhere.exe";
  if (!fs::is_regular_file(vswhere)) return {};
  auto path = Discover(vswhere, true, stop);
  if (path.empty()) path = Discover(vswhere, false, stop);
  if (path.empty()) return {};
  const fs::path install(std::u8string(path.begin(), path.end()));
  auto msbuild = install / L"MSBuild/Current/Bin/amd64/MSBuild.exe";
  if (!fs::is_regular_file(msbuild)) msbuild = install / L"MSBuild/Current/Bin/MSBuild.exe";
  auto devenv = install / L"Common7/IDE/devenv.exe";
  return {fs::is_regular_file(msbuild) ? msbuild : fs::path{}, fs::is_regular_file(devenv) ? devenv : fs::path{}};
}

// Pass a quoted argument vector directly to CreateProcess, without an intermediate shell.
std::string DecodeBuildOutput(std::string_view bytes) {
  if (bytes.starts_with("\xef\xbb\xbf")) bytes.remove_prefix(3);
  if (bytes.empty()) return {};
  if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0) > 0) {
    return std::string(bytes);
  }
  const auto codePage = GetOEMCP();
  const int count = MultiByteToWideChar(codePage, 0, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
  std::wstring decoded(count, L'\0');
  if (count) MultiByteToWideChar(codePage, 0, bytes.data(), static_cast<int>(bytes.size()), decoded.data(), count);
  return Utf8(decoded);
}

std::wstring QuoteArgument(std::wstring_view argument) {
  if (!argument.empty() && argument.find_first_of(L" \t\n\v\"") == std::wstring_view::npos) return std::wstring(argument);
  std::wstring result = L"\"";
  unsigned backslashes = 0;
  for (const wchar_t c : argument) {
    if (c == L'\\') { ++backslashes; continue; }
    result.append(backslashes * (c == L'"' ? 2 : 1) + (c == L'"'), L'\\');
    backslashes = 0;
    result.push_back(c);
  }
  result.append(backslashes * 2, L'\\');
  return result + L'"';
}

bool SameSolution(const fs::path& actual, const fs::path& requested) {
  if (!actual.is_absolute() || !requested.is_absolute()) return false;
  std::error_code ec;
  const auto a = fs::weakly_canonical(actual, ec);
  if (ec) return false;
  const auto b = fs::weakly_canonical(requested, ec);
  return !ec && CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}

namespace {
struct Apartment {
  HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  bool canCancel = SUCCEEDED(result) && SUCCEEDED(CoEnableCallCancellation(nullptr));
  ~Apartment() { if (canCancel) CoDisableCallCancellation(nullptr); if (SUCCEEDED(result)) CoUninitialize(); }
};
struct Variant {
  VARIANT value{};
  ~Variant() { VariantClear(&value); }
};
HRESULT Dispatch(IDispatch* object, const wchar_t* name, WORD flags, Variant& result, VARIANT* args = nullptr, UINT count = 0) {
  LPOLESTR member = const_cast<LPOLESTR>(name);
  DISPID id;
  auto hr = object->GetIDsOfNames(IID_NULL, &member, 1, LOCALE_USER_DEFAULT, &id);
  if (FAILED(hr)) return hr;
  DISPPARAMS parameters{args, nullptr, count, 0};
  return object->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, flags, &parameters, &result.value, nullptr, nullptr);
}
ComPtr<IDispatch> DispatchObject(IDispatch* object, const wchar_t* name) {
  Variant result;
  if (SUCCEEDED(Dispatch(object, name, DISPATCH_PROPERTYGET, result)) && result.value.vt == VT_DISPATCH) {
    return ComPtr<IDispatch>(result.value.pdispVal);
  }
  return {};
}

// Only a VS 2022 DTE reporting the requested full solution path is eligible.
// A temporarily unreachable DTE is retried rather than used as a fallback.
ComPtr<IDispatch> FindDte(const fs::path& solution, std::stop_token stop, bool& busy) {
  busy = false;
  ComPtr<IRunningObjectTable> table;
  ComPtr<IEnumMoniker> entries;
  ComPtr<IBindCtx> bind;
  if (FAILED(GetRunningObjectTable(0, table.GetAddressOf())) || FAILED(table->EnumRunning(entries.GetAddressOf())) ||
      FAILED(CreateBindCtx(0, bind.GetAddressOf()))) return {};
  while (!stop.stop_requested()) {
    ComPtr<IMoniker> entry;
    if (entries->Next(1, entry.GetAddressOf(), nullptr) != S_OK) break;
    LPOLESTR raw = nullptr;
    const auto display = entry->GetDisplayName(bind.Get(), nullptr, &raw);
    const bool isVs2022 = SUCCEEDED(display) && raw && std::wstring_view(raw).starts_with(L"!VisualStudio.DTE.17.0:");
    CoTaskMemFree(raw);
    if (!isVs2022) continue;
    ComPtr<IUnknown> instance;
    ComPtr<IDispatch> dte;
    if (FAILED(table->GetObject(entry.Get(), instance.GetAddressOf())) || FAILED(instance.As(&dte))) { busy = true; continue; }
    auto opened = DispatchObject(dte.Get(), L"Solution");
    Variant fullName;
    if (!opened || FAILED(Dispatch(opened.Get(), L"FullName", DISPATCH_PROPERTYGET, fullName))) { busy = true; continue; }
    if (fullName.value.vt == VT_BSTR && fullName.value.bstrVal && SameSolution(fullName.value.bstrVal, solution)) return dte;
  }
  return {};
}

HRESULT OpenFile(IDispatch* dte, const fs::path& file, int line, bool& fileOpened) {
  auto operations = DispatchObject(dte, L"ItemOperations");
  if (!operations) return RPC_E_CALL_REJECTED;
  VARIANT args[2]{}; // IDispatch arguments are reversed.
  args[0].vt = VT_BSTR;
  args[0].bstrVal = SysAllocString(L"{00000000-0000-0000-0000-000000000000}"); // primary view
  args[1].vt = VT_BSTR;
  args[1].bstrVal = SysAllocString(file.c_str());
  Variant window;
  const auto hr = args[0].bstrVal && args[1].bstrVal ? Dispatch(operations.Get(), L"OpenFile", DISPATCH_METHOD, window, args, 2) : E_OUTOFMEMORY;
  VariantClear(&args[0]); VariantClear(&args[1]);
  // Some DTE versions return no Window even though they activate the document.
  // Verify the exact path reported by DTE rather than inferring success from Invoke.
  auto document = window.value.vt == VT_DISPATCH && window.value.pdispVal ?
      DispatchObject(window.value.pdispVal, L"Document") : ComPtr<IDispatch>{};
  if (!document) document = DispatchObject(dte, L"ActiveDocument");
  Variant name;
  if (!document || FAILED(Dispatch(document.Get(), L"FullName", DISPATCH_PROPERTYGET, name)) ||
      name.value.vt != VT_BSTR || !name.value.bstrVal || !SameSolution(name.value.bstrVal, file)) {
    return FAILED(hr) ? hr : E_FAIL;
  }
  fileOpened = true;
  if (line <= 0) return S_OK;
  auto selection = DispatchObject(document.Get(), L"Selection");
  if (!selection) return RPC_E_CALL_REJECTED;
  VARIANT location[2]{};
  location[0].vt = VT_BOOL; location[0].boolVal = VARIANT_FALSE;
  location[1].vt = VT_I4; location[1].lVal = line;
  Variant result;
  const auto jump = Dispatch(selection.Get(), L"GotoLine", DISPATCH_METHOD, result, location, 2);
  if (FAILED(jump)) return jump;
  Variant current;
  const auto read = Dispatch(selection.Get(), L"CurrentLine", DISPATCH_PROPERTYGET, current);
  if (FAILED(read)) return read;
  return current.value.vt == VT_I4 && current.value.lVal == line ? S_OK : E_FAIL;
}
} // namespace

OpenResult Open(const Installation& tools, const fs::path& solution, const fs::path& file,
                int line, std::stop_token stop, std::chrono::milliseconds timeout) {
  if (!solution.is_absolute() || !fs::is_regular_file(solution) ||
      (!file.empty() && (!file.is_absolute() || !fs::is_regular_file(file)))) {
    return {OpenStatus::Failed, "The solution or script file does not exist at its absolute path."};
  }
  if (stop.stop_requested()) return {OpenStatus::Cancelled, "Visual Studio request cancelled."};
  Apartment com;
  if (FAILED(com.result)) return {OpenStatus::Failed, "Could not initialize COM for Visual Studio (HRESULT " + std::to_string(com.result) + ")."};
  const auto start = std::chrono::steady_clock::now();
  const auto deadline = start + timeout;
  const auto thread = GetCurrentThreadId();
  // Cancel an outstanding COM call as well as bounding the retry loop. Never run on the renderer thread.
  std::atomic_bool finished = false;
  std::jthread watchdog([&](std::stop_token done) {
    while (!done.stop_requested() && !finished.load() && !stop.stop_requested() && std::chrono::steady_clock::now() < deadline) {
      std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
    if (com.canCancel && !done.stop_requested() && !finished.load()) CoCancelCall(thread, 0);
  });
  Handle process;
  bool started = false, matched = false, opened = false;
  HRESULT last = S_OK;
  while (!stop.stop_requested() && std::chrono::steady_clock::now() < deadline) {
    bool busy = false;
    auto dte = FindDte(solution, stop, busy);
    if (stop.stop_requested() || std::chrono::steady_clock::now() >= deadline) break;
    if (dte) {
      matched = true;
      if (file.empty()) {
        if (auto window = DispatchObject(dte.Get(), L"MainWindow")) {
          Variant ignore;
          Dispatch(window.Get(), L"Activate", DISPATCH_METHOD, ignore);
        }
        return {OpenStatus::SolutionOpened, "Confirmed GameScripts.sln in Visual Studio 2022."};
      }
      last = OpenFile(dte.Get(), file, line, opened);
      if (SUCCEEDED(last) && opened) return {OpenStatus::FileOpened, "Opened the script in the matching Visual Studio solution."};
    } else if (!started && !matched && (!busy || std::chrono::steady_clock::now() - start > std::chrono::seconds(3))) {
      if (tools.devenv.empty()) {
        return {OpenStatus::Failed, tools.msbuild.empty() ? "Visual Studio 2022 was not found." :
                                                          "Only Visual Studio Build Tools were found; the IDE is required to open files."};
      }
      // Pass only the solution. File paths and line numbers go through COM, not /Command.
      Start(tools.devenv, {solution.wstring()}, solution.parent_path(), nullptr, nullptr, process);
      started = true;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
  }
  finished = true;
  if (stop.stop_requested()) return {OpenStatus::Cancelled, "Visual Studio request cancelled."};
  if (opened) return {OpenStatus::FileOpened, "Opened the script, but Visual Studio did not confirm the requested line."};
  const auto detail = FAILED(last) ? " (HRESULT " + std::to_string(last) + ")" : "";
  return {started ? OpenStatus::Started : OpenStatus::Failed,
          (started ? "Visual Studio started, but opening the solution or file was not confirmed before timeout" :
                      "Visual Studio did not confirm opening the requested file before timeout") + detail +
          ". Check for IDE dialogs and retry with both applications at the same elevation."};
}

unsigned Build(const Installation& tools, const fs::path& project,
               const std::wstring& configuration, const std::wstring& platform, const fs::path& log,
               std::stop_token stop, const std::function<void()>& progress, bool rebuild) {
  Handle output{CreateFileW(log.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &Inheritable,
                            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr)};
  Handle input{CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &Inheritable,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
  Handle job{CreateJobObjectW(nullptr, nullptr)}, child;
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
  limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
  if (!job.value || !SetInformationJobObject(job.value, JobObjectExtendedLimitInformation, &limits, sizeof(limits))) {
    throw std::runtime_error("Could not configure the MSBuild job (" + WindowsError(GetLastError()) + ").");
  }
  if (output.value == INVALID_HANDLE_VALUE || input.value == INVALID_HANDLE_VALUE) {
    throw std::runtime_error("Could not open the build log or standard input.");
  }
  if (stop.stop_requested()) throw std::runtime_error("Script build cancelled.");
  Start(tools.msbuild, {project.wstring(), L"/nologo", L"/m", L"/nr:false", rebuild ? L"/t:Rebuild" : L"/t:Build",
       L"/p:Configuration=" + configuration, L"/p:Platform=" + platform}, project.parent_path(), input.value, output.value, child, job.value);
  while (true) {
    if (stop.stop_requested()) {
      TerminateJobObject(job.value, 1);
      WaitForSingleObject(child.value, 5000);
      throw std::runtime_error("Script build cancelled.");
    }
    const auto wait = WaitForSingleObject(child.value, 125);
    if (progress) progress();
    if (wait == WAIT_OBJECT_0) return Finish(child);
    if (wait != WAIT_TIMEOUT) throw std::runtime_error("Could not wait for MSBuild (" + WindowsError(GetLastError()) + ").");
  }
}

void GenerateDebugProfile(const fs::path& file, const fs::path& executable, const fs::path& workingDirectory) {
  Xml xml;
  xml.Begin(L"Project");
  xml.Begin(L"PropertyGroup");
  xml.Value(L"LocalDebuggerCommand", MSBuildLiteral(executable).c_str());
  xml.Value(L"LocalDebuggerWorkingDirectory", MSBuildLiteral(workingDirectory).c_str());
  xml.Value(L"DebuggerFlavor", L"WindowsLocalDebugger");
  xml.End(); xml.End();
  const auto content = xml.Finish();
  Handle handle{CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr)};
  if (handle.value == INVALID_HANDLE_VALUE) throw std::runtime_error("Could not create debugger profile (" + WindowsError(GetLastError()) + ").");
  DWORD written = 0;
  if (!WriteFile(handle.value, content.data(), static_cast<DWORD>(content.size()), &written, nullptr) || written != content.size()) {
    throw std::runtime_error("Could not write complete debugger profile.");
  }
}

void Generate(const fs::path& projectRoot, const fs::path& sdk, const std::vector<fs::path>& files) {
  // Use one engine-owned project per solution. The GUID is stable across regeneration.
  const std::wstring guid(ProjectGuid, ProjectGuid + std::char_traits<char>::length(ProjectGuid));
  const auto relativeSdk = sdk.lexically_relative(projectRoot);
  const auto sdkPath = MSBuildLiteral(relativeSdk.empty() ? sdk : relativeSdk);
  const auto sdkInclude = relativeSdk.empty() ? sdkPath : L"$(ProjectDir)" + sdkPath;
  Xml xml;
  xml.Begin(L"Project"); xml.Attribute(L"DefaultTargets", L"Build");
  xml.Begin(L"ItemGroup"); xml.Attribute(L"Label", L"ProjectConfigurations");
  for (const auto* config : {L"Debug", L"Release"}) for (const auto* platform : {L"x64", L"Win32"}) {
    xml.Begin(L"ProjectConfiguration"); xml.Attribute(L"Include", (std::wstring(config) + L"|" + platform).c_str());
    xml.Value(L"Configuration", config); xml.Value(L"Platform", platform); xml.End();
  }
  xml.End();
  xml.Begin(L"PropertyGroup"); xml.Attribute(L"Label", L"Globals");
  xml.Value(L"ProjectGuid", guid.c_str()); xml.Value(L"Keyword", L"Win32Proj");
  xml.Value(L"WindowsTargetPlatformVersion", L"10.0"); xml.Value(L"RootNamespace", L"GameScripts"); xml.End();
  Import(xml, L"$(VCTargetsPath)\\Microsoft.Cpp.Default.props");
  for (const auto* config : {L"Debug", L"Release"}) {
    const bool debug = std::wstring_view(config) == L"Debug";
    xml.Begin(L"PropertyGroup"); xml.Attribute(L"Label", L"Configuration");
    xml.Attribute(L"Condition", (std::wstring(L"'$(Configuration)'=='") + config + L"'").c_str());
    xml.Value(L"ConfigurationType", L"DynamicLibrary"); xml.Value(L"UseDebugLibraries", debug ? L"true" : L"false");
    xml.Value(L"PlatformToolset", L"v143"); xml.Value(L"CharacterSet", L"Unicode"); xml.End();
  }
  Import(xml, L"$(VCTargetsPath)\\Microsoft.Cpp.props");
  xml.Begin(L"PropertyGroup");
  xml.Value(L"OutDir", L"$(ProjectDir)Build\\Scripts\\$(Platform)\\$(Configuration)\\");
  xml.Value(L"IntDir", L"$(OutDir)obj\\"); xml.Value(L"TargetName", L"GameScripts");
  xml.Value(L"ScriptBuildReceipt", L"$(OutDir)GameScripts.succeeded");
  xml.Value(L"DisableFastUpToDateCheck", L"true");
  xml.Value(L"GameEngineScriptSdk", sdkInclude.c_str());
  xml.End();
  xml.Begin(L"PropertyGroup"); xml.Attribute(L"Condition", L"'$(ScriptGlm)'=='' And '$(VULKAN_SDK)'!=''");
  xml.Value(L"ScriptGlm", L"$(VULKAN_SDK)\\Include"); xml.End();
  xml.Begin(L"PropertyGroup"); xml.Attribute(L"Condition", L"'$(GAMEENGINE_GLM_INCLUDE)'!=''");
  xml.Value(L"ScriptGlm", L"$(GAMEENGINE_GLM_INCLUDE)"); xml.End();
  xml.Begin(L"ItemDefinitionGroup"); xml.Begin(L"ClCompile");
  xml.Value(L"LanguageStandard", L"stdcpp20"); xml.Value(L"ExceptionHandling", L"Sync");
  xml.Value(L"DebugInformationFormat", L"ProgramDatabase");
  xml.Value(L"AdditionalOptions", L"/utf-8 /FC %(AdditionalOptions)");
  xml.Begin(L"ForcedIncludeFiles"); xml.Attribute(L"Condition", L"'$(DesignTimeBuild)'!='true'");
  // Written by ScriptBuild.targets before ClCompile.
  xml.Text(L"$(IntDir)ScriptBuildIdentity.h;%(ForcedIncludeFiles)"); xml.End();

  xml.Value(L"PreprocessorDefinitions", L"GLM_ENABLE_EXPERIMENTAL;NOMINMAX;WIN32_LEAN_AND_MEAN;%(PreprocessorDefinitions)");
  xml.Value(L"AdditionalIncludeDirectories", (sdkInclude + L";$(ProjectDir)Assets\\Scripts;$(ScriptGlm);%(AdditionalIncludeDirectories)").c_str());
  xml.End();
  xml.Begin(L"Link");
  xml.Value(L"GenerateDebugInformation", L"true");
  xml.Value(L"ProgramDatabaseFile", L"$(OutDir)GameScripts.pdb");
  xml.Value(L"AdditionalOptions", L"/PDBALTPATH:%25_PDB%25 %(AdditionalOptions)");
  xml.End(); xml.End();
  for (const auto* config : {L"Debug", L"Release"}) {
    const bool debug = std::wstring_view(config) == L"Debug";
    xml.Begin(L"ItemDefinitionGroup"); xml.Attribute(L"Condition", (std::wstring(L"'$(Configuration)'=='") + config + L"'").c_str());
    xml.Begin(L"ClCompile");
    xml.Value(L"RuntimeLibrary", debug ? L"MultiThreadedDebugDLL" : L"MultiThreadedDLL");
    xml.End(); xml.End();
  }
  xml.Begin(L"Import"); xml.Attribute(L"Project", L"$(ProjectDir)GameScripts.props");
  xml.Attribute(L"Condition", L"Exists('$(ProjectDir)GameScripts.props')"); xml.End();
  xml.Begin(L"ItemGroup");
  std::set<std::wstring> objects;
  for (const auto& file : files) {
    const auto relative = file.lexically_relative(projectRoot);
    xml.Begin(IsHeader(file) ? L"ClInclude" : L"ClCompile");
    xml.Attribute(L"Include", MSBuildLiteral(relative).c_str());
    if (!IsHeader(file)) {
      const auto key = Hex(StableKey(relative.generic_wstring()));
      if (!objects.insert(key).second) throw std::runtime_error("Object file key collision in script sources.");
      xml.Value(L"ObjectFileName", (L"$(IntDir)script_" + key + L".obj").c_str());
    }
    xml.End();
  }
  const auto entry = sdkPath + L"\\ScriptModuleEntry.cpp";
  xml.Begin(L"ClCompile"); xml.Attribute(L"Include", entry.c_str()); xml.End();
  xml.End();
  Import(xml, L"$(VCTargetsPath)\\Microsoft.Cpp.targets");
  Import(xml, L"$(GameEngineScriptSdk)\\ScriptBuild.targets");
  xml.End();

  Xml filters;
  filters.Begin(L"Project");
  filters.Comment(guid.c_str());
  std::map<std::wstring, std::wstring> folders;
  const fs::path scripts = projectRoot / "Assets/Scripts";
  const auto folderFor = [&](const fs::path& file) {
    const auto relative = file.parent_path().lexically_relative(scripts);
    return relative == L"." ? std::wstring(L"Scripts") : (fs::path(L"Scripts") / relative).wstring();
  };
  folders.emplace(L"Engine SDK", FilterGuid(L"Engine SDK"));
  for (const auto& file : files) {
    for (fs::path folder(folderFor(file)); !folder.empty(); folder = folder.parent_path()) {
      folders.try_emplace(folder.wstring(), FilterGuid(folder.generic_wstring()));
    }
  }
  filters.Begin(L"ItemGroup");
  for (const auto& [folder, id] : folders) {
    filters.Begin(L"Filter"); filters.Attribute(L"Include", MSBuildLiteral(folder).c_str()); filters.Value(L"UniqueIdentifier", id.c_str()); filters.End();
  }
  filters.End();
  filters.Begin(L"ItemGroup");
  for (const auto& file : files) {
    filters.Begin(IsHeader(file) ? L"ClInclude" : L"ClCompile");
    filters.Attribute(L"Include", MSBuildLiteral(file.lexically_relative(projectRoot)).c_str());
    filters.Value(L"Filter", MSBuildLiteral(folderFor(file)).c_str()); filters.End();
  }
  filters.Begin(L"ClCompile"); filters.Attribute(L"Include", entry.c_str()); filters.Value(L"Filter", L"Engine SDK"); filters.End();
  filters.End(); filters.End();
  auto filterText = filters.Finish();
  auto project = xml.Finish();

  std::string solution = "Microsoft Visual Studio Solution File, Format Version 12.00\r\n"
      "# Visual Studio Version 17\r\n"
      "Project(\"{BC8A1FFA-BEE3-4634-8014-F334798102B3}\") = \"GameScripts\", \"GameScripts.vcxproj\", \"";
  solution += std::string(ProjectGuid) + "\"\r\nEndProject\r\nGlobal\r\n\tGlobalSection(SolutionConfigurationPlatforms) = preSolution\r\n";
  for (const auto* config : {"Debug|x64", "Release|x64", "Debug|Win32", "Release|Win32"}) {
    solution += std::string("\t\t") + config + " = " + config + "\r\n";
  }
  solution += "\tEndGlobalSection\r\n\tGlobalSection(ProjectConfigurationPlatforms) = postSolution\r\n";
  for (const auto* config : {"Debug|x64", "Release|x64", "Debug|Win32", "Release|Win32"}) {
    for (const auto* kind : {".ActiveCfg", ".Build.0"}) solution += std::string("\t\t") + ProjectGuid + '.' + config + kind + " = " + config + "\r\n";
  }
  solution += "\tEndGlobalSection\r\nEndGlobal\r\n";
  VerifyGeneratedDestination(projectRoot / "GameScripts.vcxproj");
  VerifyGeneratedDestination(projectRoot / "GameScripts.sln");
  VerifyGeneratedDestination(projectRoot / "GameScripts.vcxproj.filters");
  WriteGenerated(projectRoot / "GameScripts.vcxproj.filters", filterText);
  WriteGenerated(projectRoot / "GameScripts.vcxproj", project);
  WriteGenerated(projectRoot / "GameScripts.sln", solution);
}

} // namespace scripting::visualstudio
