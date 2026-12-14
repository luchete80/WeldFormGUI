#include "Job.h"
#include "io/ExportGeneration.h"
#include <cstdlib>

#include <iostream>
#include <iomanip>
#include <fstream>
#include <filesystem>
#include <deque>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <cctype>
#include <sstream>
#include <set>
#include <vector>
#include <utility>
#include <chrono>
#include <cmath>
#include <limits>

#ifdef _WIN32
#include "common/platform/WindowsHeaders.h"
#else
#include <cerrno>
#include <csignal>
#include <unistd.h>
#endif

using namespace std;
using json = nlohmann::json;
namespace fs = std::filesystem;

namespace {
std::string makePathRelativeTo(const fs::path& path, const fs::path& baseDir)
{
  if (path.empty()) {
    return {};
  }

  std::error_code ec;
  const fs::path normalizedPath = path.lexically_normal();
  const fs::path normalizedBase = baseDir.empty() ? fs::path(".") : baseDir.lexically_normal();
  const fs::path relativePath = fs::relative(normalizedPath, normalizedBase, ec);
  if (!ec && !relativePath.empty()) {
    return relativePath.generic_string();
  }

  return normalizedPath.generic_string();
}

std::string toLowerCopy(std::string value)
{
  std::transform(value.begin(), value.end(), value.begin(),
                 [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
  return value;
}

bool envVarEnabled(const char* name, bool defaultValue = false)
{
  const char* value = std::getenv(name);
  if (value == nullptr) {
    return defaultValue;
  }

  const std::string normalized = toLowerCopy(value);
  return normalized == "1" || normalized == "true" || normalized == "yes" || normalized == "on";
}

int envVarInt(const char* name, int defaultValue)
{
  const char* value = std::getenv(name);
  if (value == nullptr) {
    return defaultValue;
  }

  try {
    return std::stoi(value);
  } catch (...) {
    return defaultValue;
  }
}

int countBdfNodes(const fs::path& path)
{
  std::ifstream file(path);
  if (!file.is_open()) {
    return -1;
  }

  int count = 0;
  std::string line;
  while (std::getline(file, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }

    if (line.rfind("GRID", 0) == 0 || line.rfind("GRID*", 0) == 0) {
      ++count;
    }
  }

  return count;
}

fs::path executableDirectory()
{
#ifdef _WIN32
  std::vector<char> buffer(MAX_PATH, '\0');
  DWORD length = 0;
  while (true) {
    length = GetModuleFileNameA(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (length == 0) {
      return {};
    }
    if (length < buffer.size() - 1) {
      break;
    }
    buffer.resize(buffer.size() * 2, '\0');
  }
  return fs::path(std::string(buffer.data(), length)).parent_path();
#else
  std::vector<char> buffer(1024, '\0');
  while (true) {
    const ssize_t length = ::readlink("/proc/self/exe", buffer.data(), buffer.size() - 1);
    if (length < 0) {
      return {};
    }
    if (length < static_cast<ssize_t>(buffer.size() - 1)) {
      return fs::path(std::string(buffer.data(), static_cast<std::size_t>(length))).parent_path();
    }
    buffer.resize(buffer.size() * 2, '\0');
  }
#endif
}

std::vector<fs::path> solverSearchDirectories(const fs::path& jobDirectory)
{
  std::vector<fs::path> directories;
  const fs::path exeDir = executableDirectory();
  const fs::path cwd = fs::current_path();

  if (!exeDir.empty()) {
    directories.push_back(exeDir / "solvers");
    directories.push_back(exeDir.parent_path() / "solvers");
  }

  directories.push_back(cwd / "solvers");
  directories.push_back(cwd.parent_path() / "WeldFormGUI" / "solvers");

  if (!jobDirectory.empty()) {
    directories.push_back(jobDirectory / "solvers");
  }

  std::vector<fs::path> uniqueDirectories;
  std::set<std::string> seen;
  for (const fs::path& directory : directories) {
    if (directory.empty()) {
      continue;
    }

    const fs::path keyPath = directory.lexically_normal();
    const std::string key = keyPath.string();
    if (seen.insert(key).second) {
      uniqueDirectories.push_back(keyPath);
    }
  }

  return uniqueDirectories;
}

std::vector<fs::path> solverCandidatePaths(const std::string& solverName,
                                           const fs::path& jobDirectory)
{
  std::vector<fs::path> candidates;
  for (const fs::path& directory : solverSearchDirectories(jobDirectory)) {
#ifdef _WIN32
    candidates.push_back(directory / (solverName + ".exe"));
#endif
    candidates.push_back(directory / solverName);
  }
  return candidates;
}

fs::path resolveSolverExecutablePath(const std::string& solverName,
                                     const fs::path& jobDirectory)
{
  for (const fs::path& candidate : solverCandidatePaths(solverName, jobDirectory)) {
    if (fs::exists(candidate)) {
      return candidate;
    }
  }
  return {};
}

fs::path findResultsJsonForJobPath(const std::string& jobPath)
{
  if (jobPath.empty()) {
    return {};
  }

  const fs::path runPath(jobPath);
  const fs::path runDir = runPath.parent_path();
  const std::string stem = runPath.stem().string();

  std::vector<fs::path> candidates;
  if (runPath.extension() == ".wfinput") {
    candidates.push_back(runDir / (runPath.stem().string() + ".wfresult"));
  }
  candidates.push_back(runDir / (stem + ".wfresult"));
  candidates.push_back(runDir / "modelo.wfresult");

  for (const fs::path& candidate : candidates) {
    if (fs::exists(candidate)) {
      return candidate;
    }
  }

  return {};
}

double readLastResultTime(const fs::path& resultsPath)
{
  if (resultsPath.empty() || !fs::exists(resultsPath)) {
    return 0.0;
  }

  std::ifstream file(resultsPath);
  if (!file.is_open()) {
    return 0.0;
  }

  try {
    json data;
    file >> data;

    if (!data.contains("vtk_files") || !data["vtk_files"].is_array()) {
      return 0.0;
    }

    double lastTime = 0.0;
    for (const auto& entry : data["vtk_files"]) {
      if (!entry.contains("time")) {
        continue;
      }
      try {
        lastTime = entry["time"].get<double>();
      } catch (...) {
        continue;
      }
    }

    return lastTime;
  } catch (...) {
    return 0.0;
  }
}

std::string joinPathsForLog(const std::vector<fs::path>& paths)
{
  if (paths.empty()) {
    return "<none>";
  }

  std::ostringstream stream;
  for (std::size_t i = 0; i < paths.size(); ++i) {
    if (i > 0) {
      stream << "; ";
    }
    stream << paths[i].string();
  }
  return stream.str();
}

#ifdef _WIN32
std::string formatWindowsErrorMessage(DWORD errorCode)
{
  if (errorCode == 0) {
    return "unknown error";
  }

  LPSTR buffer = nullptr;
  const DWORD flags = FORMAT_MESSAGE_ALLOCATE_BUFFER |
                      FORMAT_MESSAGE_FROM_SYSTEM |
                      FORMAT_MESSAGE_IGNORE_INSERTS;
  const DWORD length = FormatMessageA(flags,
                                      nullptr,
                                      errorCode,
                                      MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                                      reinterpret_cast<LPSTR>(&buffer),
                                      0,
                                      nullptr);
  if (length == 0 || buffer == nullptr) {
    return "error code " + std::to_string(errorCode);
  }

  std::string message(buffer, length);
  LocalFree(buffer);
  while (!message.empty() &&
         (message.back() == '\r' || message.back() == '\n' || message.back() == ' ')) {
    message.pop_back();
  }
  return message;
}
#endif
}


Job::Job(std::string str){
  m_path_file = str;
  loadRestartSettingsFromInput();
  cout << "path "<<str<<endl;
}

std::string Job::getDisplayName() const
{
  if (m_path_file.empty()) {
    return "Unnamed Job";
  }

  const fs::path jobPath(m_path_file);
  const std::string stem = jobPath.stem().string();
  if (!stem.empty()) {
    return stem;
  }

  const std::string filename = jobPath.filename().string();
  return filename.empty() ? m_path_file : filename;
}

fs::path Job::getJobDirectory() const{
  fs::path input_path(m_path_file);
  fs::path dir = input_path.parent_path();
  return dir.empty() ? fs::path(".") : dir;
}

fs::path Job::getLogFilePath() const{
  return getJobDirectory() / "log.txt";
}

namespace {
fs::path getEarlyLogPathForJobFile(const std::string& jobFilePath)
{
  fs::path input_path(jobFilePath);
  fs::path dir = input_path.parent_path();
  if (dir.empty())
    dir = ".";
  std::string stem = input_path.stem().string();
  if (stem.empty())
    stem = "job";
  return dir / (stem + "_launch.log");
}
}

fs::path Job::getTempLogPath() const{
  fs::path input_path(m_path_file);
  std::string stem = input_path.stem().string();
  if (stem.empty())
    stem = "job";
  return getJobDirectory() / (stem + "_log_snapshot.tmp");
}

fs::path Job::getPidFilePath() const{
  fs::path input_path(m_path_file);
  std::string stem = input_path.stem().string();
  if (stem.empty())
    stem = "job";
  return getJobDirectory() / (stem + ".pid");
}

int Job::getPid() const{
  if (m_pid > 0)
    return m_pid;

  const fs::path pid_path = getPidFilePath();
  if (!fs::exists(pid_path))
    return -1;

  std::ifstream file(pid_path);
  int pid = -1;
  if (!(file >> pid))
    return -1;

  return pid;
}

bool Job::isRunning() const
{
  const int pid = getPid();
  if (pid <= 0) {
    return false;
  }

#ifdef _WIN32
  HANDLE processHandle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,
                                     FALSE,
                                     static_cast<DWORD>(pid));
  if (processHandle == nullptr) {
    return false;
  }

  DWORD exitCode = 0;
  const bool running =
      GetExitCodeProcess(processHandle, &exitCode) &&
      exitCode == STILL_ACTIVE;
  CloseHandle(processHandle);
  if (!running) {
    std::remove(getPidFilePath().string().c_str());
    m_pid = -1;
  }
  return running;
#else
  const fs::path proc_stat_path = fs::path("/proc") / std::to_string(pid) / "stat";
  if (fs::exists(proc_stat_path)) {
    std::ifstream stat_file(proc_stat_path);
    std::string stat_line;
    std::getline(stat_file, stat_line);
    const std::size_t close_paren = stat_line.rfind(')');
    if (close_paren != std::string::npos && close_paren + 2 < stat_line.size()) {
      const char state = stat_line[close_paren + 2];
      if (state == 'Z' || state == 'X') {
        std::remove(getPidFilePath().string().c_str());
        m_pid = -1;
        return false;
      }
    }
  }

  const int result = kill(pid, 0);
  if (result == 0) {
    return true;
  }
  const bool running = errno != ESRCH;
  if (!running) {
    std::remove(getPidFilePath().string().c_str());
    m_pid = -1;
  }
  return running;
#endif
}

fs::path Job::getResultsFilePath() const
{
  return findResultsJsonForJobPath(m_path_file);
}

double Job::getExpectedSimTime() const
{
  const std::optional<json> input = loadInputJson();
  if (!input.has_value() || !input->contains("Configuration")) {
    return 0.0;
  }

  try {
    return (*input)["Configuration"].value("simTime", 0.0);
  } catch (...) {
    return 0.0;
  }
}

double Job::getCurrentResultTime() const
{
  return readLastResultTime(getResultsFilePath());
}

float Job::getEstimatedProgress() const
{
  const double simTime = getExpectedSimTime();
  if (simTime <= 0.0) {
    return 0.0f;
  }

  const float progress = static_cast<float>(getCurrentResultTime() / simTime);
  return std::clamp(progress, 0.0f, 1.0f);
}

bool Job::isImplicit() const{
  std::optional<json> input = loadInputJson();
  if (!input.has_value())
    return false;

  if (!input->contains("Configuration"))
    return false;

  const auto &conf = (*input)["Configuration"];
  if (!conf.contains("solver"))
    return false;

  if (conf["solver"].is_object() && conf["solver"].contains("implicit"))
    return true;

  return false;
}

bool Job::supportsImplicit3DRestart() const
{
  const SolverInputInfo info = inspectSolverInput();
  if (!info.implicit || !info.is3D) return false;
  const std::optional<json> input = loadInputJson();
  if (input.has_value() && input->contains("BoundaryConditions") && input->at("BoundaryConditions").is_array()) {
    for (const json &bc : input->at("BoundaryConditions"))
      if (bc.is_object() && bc.contains("valueAng")) return false;
  }
  return true;
}

bool Job::loadRestartSettingsFromInput()
{
  m_checkpoint_enabled = false;
  m_checkpoint_interval = 1;
  m_checkpoint_dir = ".";
  m_checkpoint_prefix = "restart_qt";
  m_restart_file.clear();
  m_result_base_name.clear();

  const std::optional<json> input = loadInputJson();
  if (!input.has_value() || !input->contains("Configuration")) {
    return false;
  }

  const json& configuration = (*input)["Configuration"];
  if (!configuration.contains("solver") || !configuration["solver"].is_object()) {
    return false;
  }

  const json& solver = configuration["solver"];
  if (!solver.contains("implicit") || !solver["implicit"].is_object()) {
    return false;
  }

  const json& implicit = solver["implicit"];
  m_checkpoint_enabled = implicit.value("checkpointEnabled", false);
  m_checkpoint_interval = std::max(1, implicit.value("checkpointInterval", 1));
  m_checkpoint_dir = implicit.value("checkpointDir", std::string("."));
  m_checkpoint_prefix = implicit.value("checkpointPrefix", std::string("restart_qt"));
  m_restart_file = implicit.value("restartFile", std::string());
  m_result_base_name = configuration.value("resultBaseName", std::string());
  return true;
}

bool Job::applyRestartSettingsToInput() const
{
  const std::optional<json> input = loadInputJson();
  if (!input.has_value()) {
    return false;
  }

  json updated = *input;
  bool hasAngularMotion = false;
  if (updated.contains("BoundaryConditions") && updated["BoundaryConditions"].is_array()) {
    for (const json &bc : updated["BoundaryConditions"])
      hasAngularMotion = hasAngularMotion || (bc.is_object() && bc.contains("valueAng"));
  }
  if (hasAngularMotion && (m_checkpoint_enabled || !m_restart_file.empty())) {
    std::cerr << "[Job] Restart and checkpoints are unsupported for angular tool motion." << std::endl;
    return false;
  }
  if (!m_restart_file.empty() && updated.contains("DomainBlocks") &&
      updated["DomainBlocks"].is_array()) {
    for (const json& block : updated["DomainBlocks"]) {
      if (block.is_object() && block.contains("initialStateFile"))
        return false;
    }
  }
  if (!updated.contains("Configuration") || !updated["Configuration"].is_object()) {
    return false;
  }

  json& configuration = updated["Configuration"];
  const std::string domType = configuration.value("domType", std::string("3D"));
  if (domType != "3D") {
    return false;
  }

  if (!configuration.contains("solver") || !configuration["solver"].is_object()) {
    return false;
  }

  json& solver = configuration["solver"];
  if (!solver.contains("implicit") || !solver["implicit"].is_object()) {
    return false;
  }

  json& implicit = solver["implicit"];
  if (hasAngularMotion) {
    const bool existingRestart = implicit.contains("restartFile") &&
        (!implicit["restartFile"].is_string() || !implicit["restartFile"].get<std::string>().empty());
    const bool existingCheckpointEnabled = implicit.value("checkpointEnabled", false);
    const bool existingCheckpointInterval = implicit.contains("checkpointInterval") &&
        (!implicit["checkpointInterval"].is_number_integer() || implicit["checkpointInterval"].get<long long>() > 0);
    const bool existingCheckpointStop = implicit.contains("checkpointStopTime") &&
        (!implicit["checkpointStopTime"].is_number() || implicit["checkpointStopTime"].get<double>() >= 0.0);
    if (existingRestart || existingCheckpointEnabled || existingCheckpointInterval || existingCheckpointStop ||
        m_checkpoint_enabled || !m_restart_file.empty()) {
      std::cerr << "[Job] Restart and checkpoint settings are unsupported for angular tool motion." << std::endl;
      return false;
    }
  }
  if (m_checkpoint_enabled) {
    implicit["checkpointEnabled"] = true;
    implicit["checkpointInterval"] = std::max(1, m_checkpoint_interval);
    implicit["checkpointDir"] = m_checkpoint_dir.empty() ? "." : m_checkpoint_dir;
    implicit["checkpointPrefix"] = m_checkpoint_prefix.empty() ? "restart_qt" : m_checkpoint_prefix;
  } else {
    implicit.erase("checkpointEnabled");
    implicit.erase("checkpointInterval");
    implicit.erase("checkpointDir");
    implicit.erase("checkpointPrefix");
  }

  if (!m_restart_file.empty()) {
    implicit["restartFile"] = makePathRelativeTo(fs::path(m_restart_file), getJobDirectory());
  } else {
    implicit.erase("restartFile");
  }

  if (!m_result_base_name.empty()) {
    configuration["resultBaseName"] = m_result_base_name;
  } else {
    configuration.erase("resultBaseName");
  }

  const fs::path inputPath(m_path_file);
  const fs::path temporaryPath = inputPath.parent_path() /
      (inputPath.filename().string() + ".tmp.job." + std::to_string(
          std::chrono::steady_clock::now().time_since_epoch().count()));
  std::string diagnostic;
  if (!WriteJsonAndPublish(updated, temporaryPath, inputPath, &diagnostic)) {
    std::cerr << "[Job] Could not atomically update input settings: " << diagnostic << std::endl;
    return false;
  }
  return true;
}

std::optional<json> Job::loadInputJson() const
{
  std::ifstream file(m_path_file);
  if (!file.is_open()) {
    return std::nullopt;
  }

  try {
    json j;
    file >> j;
    return j;
  } catch (...) {
    return std::nullopt;
  }
}

Job::SolverInputInfo Job::inspectSolverInput() const
{
  SolverInputInfo info;

  std::optional<json> input = loadInputJson();
  if (!input.has_value()) {
    return info;
  }

  if (input->contains("Configuration")) {
    const auto& conf = (*input)["Configuration"];
    info.thermal = conf.value("thermal", false);
    const std::string domType = conf.value("domType", "3D");
    info.is3D = (domType == "3D");
    if (conf.contains("solver") &&
        conf["solver"].is_object() &&
        conf["solver"].contains("implicit")) {
      info.implicit = true;
      const json& implicit = conf["solver"]["implicit"];
      info.implicitFormulation =
          implicitFormulationFromConfigString(implicit.value("formulation", std::string("rigid_viscoplastic")));
    }
  }

  int totalNodes = 0;
  bool countedAny = false;
  const fs::path inputDir = getJobDirectory();

  auto accumulateNodesFromBlocks = [&](const char* key) {
    if (!input->contains(key) || !(*input)[key].is_array()) {
      return;
    }

    for (const auto& block : (*input)[key]) {
      if (!block.is_object() || !block.contains("fileName") || !block["fileName"].is_string()) {
        continue;
      }

      const fs::path meshPath = inputDir / block["fileName"].get<std::string>();
      const int blockNodes = countBdfNodes(meshPath);
      if (blockNodes >= 0) {
        totalNodes += blockNodes;
        countedAny = true;
      }
    }
  };

  accumulateNodesFromBlocks("DomainBlocks");
  accumulateNodesFromBlocks("RigidBodies");

  if (countedAny) {
    info.nodeCount = totalNodes;
  }

  return info;
}

Job::SolverEdition Job::getRequestedSolverEdition() const
{
  if (m_solver_edition_override != SolverEdition::Auto) {
    return m_solver_edition_override;
  }

  const char* editionEnv = std::getenv("WELDFORM_SOLVER_EDITION");
  if (editionEnv == nullptr) {
    return SolverEdition::Auto;
  }

  const std::string edition = toLowerCopy(editionEnv);
  if (edition == "full") {
    return SolverEdition::Full;
  }
  if (edition == "std" || edition == "student") {
    return SolverEdition::Std;
  }
  return SolverEdition::Auto;
}

std::string Job::getSolverBinaryName(const SolverInputInfo& info) const
{
  std::string baseName = "weldform_exp";
  if (info.implicit) {
    if (info.implicitFormulation == ImplicitFormulation::J2Elastoplastic) {
      baseName = "weldform_imp_ep";
    } else {
      baseName = info.is3D ? "weldform_imp_3d" : "weldform_imp";
    }
  }
  const SolverEdition requestedEdition = getRequestedSolverEdition();

  const auto existsForCurrentPlatform = [&](const std::string& binaryName) {
    return !resolveSolverExecutablePath(binaryName, getJobDirectory()).empty();
  };

  if (requestedEdition == SolverEdition::Full) {
    return baseName;
  }

  if (requestedEdition == SolverEdition::Std) {
    return baseName + "_std";
  }

  if (existsForCurrentPlatform(baseName)) {
    return baseName;
  }

  return baseName + "_std";
}

bool Job::validateSolverSelection(const SolverInputInfo& info,
                                  SolverEdition edition,
                                  const std::string& solverName) const
{
  const fs::path solverExecutable = resolveSolverExecutablePath(solverName, getJobDirectory());
  const bool solverExists = !solverExecutable.empty();

  const auto persistLogMessage = [&](const std::vector<std::string>& lines) {
    const fs::path logPath = getLogFilePath();
    std::error_code ec;
    const fs::path parent = logPath.parent_path();
    if (!parent.empty()) {
      fs::create_directories(parent, ec);
    }

    std::ofstream logFile(logPath, std::ios::out | std::ios::trunc);
    if (!logFile.is_open()) {
      return;
    }

    for (const std::string& line : lines) {
      logFile << line << '\n';
    }
    logFile.flush();
  };

  if (!solverExists) {
    const std::string line1 = "[Job::Run] Solver binary not found: " + solverName;
    const std::string line2 =
        "[Job::Run] Searched: " +
        joinPathsForLog(solverCandidatePaths(solverName, getJobDirectory()));
    std::cout << line1 << std::endl;
    std::cout << line2 << std::endl;
    persistLogMessage({line1, line2});
    return false;
  }

  const bool isStdEdition =
      edition == SolverEdition::Std ||
      (edition == SolverEdition::Auto && solverName.size() >= 4 &&
       solverName.substr(solverName.size() - 4) == "_std");

  if (!isStdEdition) {
    return true;
  }

  const bool allowThermalInStd = envVarEnabled("WELDFORM_STD_ALLOW_THERMAL", false);
  const int stdNodeLimit = envVarInt("WELDFORM_STD_NODE_LIMIT", 500);

  if (info.thermal && !allowThermalInStd) {
    const std::string line1 =
        "[Job::Run] Thermal coupling is disabled for student solver edition.";
    const std::string line2 =
        "[Job::Run] Set WELDFORM_STD_ALLOW_THERMAL=1 to enable it.";
    std::cout << line1 << std::endl;
    std::cout << line2 << std::endl;
    persistLogMessage({line1, line2});
    return false;
  }

  if (info.nodeCount > stdNodeLimit) {
    const std::string line1 =
        "[Job::Run] Student solver node limit exceeded. Nodes=" +
        std::to_string(info.nodeCount) + ", limit=" + std::to_string(stdNodeLimit);
    const std::string line2 =
        "[Job::Run] Set WELDFORM_SOLVER_EDITION=full or increase "
        "WELDFORM_STD_NODE_LIMIT if appropriate.";
    std::cout << line1 << std::endl;
    std::cout << line2 << std::endl;
    persistLogMessage({line1, line2});
    return false;
  }

  return true;
}

int Job::Run(){
  int returnCode = -1;
  if (!m_restart_file.empty()) {
    const std::optional<json> input = loadInputJson();
    if (input.has_value() && input->contains("DomainBlocks") &&
        input->at("DomainBlocks").is_array()) {
      for (const json& block : input->at("DomainBlocks")) {
        if (block.is_object() && block.contains("initialStateFile")) {
          const std::string message =
              "[Job::Run] An initial-state sidecar cannot be combined with restartFile.";
          std::cerr << message << std::endl;
          const fs::path logPath = getLogFilePath();
          std::error_code logError;
          if (!logPath.parent_path().empty()) {
            fs::create_directories(logPath.parent_path(), logError);
          }
          std::ofstream logFile(logPath, std::ios::out | std::ios::trunc);
          if (logFile.is_open()) {
            logFile << message << '\n';
          }
          return -1;
        }
      }
    }
  }
  if (!applyRestartSettingsToInput()) {
    const std::optional<json> input = loadInputJson();
    if (input.has_value() && input->contains("BoundaryConditions") && input->at("BoundaryConditions").is_array())
      for (const json &bc : input->at("BoundaryConditions"))
        if (bc.is_object() && bc.contains("valueAng")) return -1;
  }
  const SolverInputInfo inputInfo = inspectSolverInput();
  const SolverEdition requestedEdition = getRequestedSolverEdition();
  const std::string solver_name = getSolverBinaryName(inputInfo);
  const std::string pid_path = getPidFilePath().string();
  const fs::path absolute_input_path = fs::absolute(fs::path(m_path_file));

  if (!validateSolverSelection(inputInfo, requestedEdition, solver_name)) {
    return -1;
  }

  std::cout << "[Job::Run] Solver selection: "
            << (inputInfo.implicit ? "implicit" : "explicit")
            << ", edition=" << (solver_name.find("_std") != std::string::npos ? "std" : "full")
            << ", thermal=" << (inputInfo.thermal ? "on" : "off");
  if (inputInfo.nodeCount >= 0) {
    std::cout << ", nodes=" << inputInfo.nodeCount;
  }
  std::cout << std::endl;

  const fs::path out_path =
      fs::path(m_path_file.substr(0, m_path_file.find_last_of(".") + 1) + "out");
  std::error_code remove_ec;
  fs::remove(out_path, remove_ec);

  std::remove(pid_path.c_str());
  m_pid = -1;

  #ifdef _WIN32
  const fs::path solver_executable = resolveSolverExecutablePath(solver_name, getJobDirectory());
  const fs::path solver_working_dir =
      solver_executable.has_parent_path() ? solver_executable.parent_path() : fs::current_path();
  const fs::path early_log_path = getEarlyLogPathForJobFile(m_path_file);

  SECURITY_ATTRIBUTES sa{};
  sa.nLength = sizeof(sa);
  sa.bInheritHandle = TRUE;

  HANDLE early_log_handle = CreateFileA(
      early_log_path.string().c_str(),
      GENERIC_WRITE,
      FILE_SHARE_READ,
      &sa,
      CREATE_ALWAYS,
      FILE_ATTRIBUTE_NORMAL,
      nullptr);
  if (early_log_handle == INVALID_HANDLE_VALUE) {
    cout << "[Job::Run] Could not open early launch log: "
         << early_log_path.string() << endl;
    return -1;
  }

  STARTUPINFOA si{};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESTDHANDLES;
  si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
  si.hStdOutput = early_log_handle;
  si.hStdError = early_log_handle;

  PROCESS_INFORMATION pi{};
  std::string command_line =
      "\"" + solver_executable.string() + "\" \"" + absolute_input_path.string() + "\"";
  std::vector<char> command_buffer(command_line.begin(), command_line.end());
  command_buffer.push_back('\0');

  std::string working_dir = solver_working_dir.string();
  cout << "[Job::Run] Launching solver: " << solver_executable.string() << endl;
  cout << "[Job::Run] Working directory: " << working_dir << endl;
  cout << "[Job::Run] Input file: " << absolute_input_path.string() << endl;
  cout << "[Job::Run] Early output log: " << early_log_path.string() << endl;
  const BOOL created = CreateProcessA(
      nullptr,
      command_buffer.data(),
      nullptr,
      nullptr,
      TRUE,
      CREATE_NO_WINDOW,
      nullptr,
      working_dir.empty() ? nullptr : working_dir.c_str(),
      &si,
      &pi);

  CloseHandle(early_log_handle);

  if (!created) {
    const DWORD errorCode = GetLastError();
    const std::string line1 =
        "[Job::Run] CreateProcess failed for " + solver_executable.string();
    const std::string line2 =
        "[Job::Run] Windows error " + std::to_string(errorCode) + ": " +
        formatWindowsErrorMessage(errorCode);
    const std::string line3 = "[Job::Run] Working directory: " + working_dir;
    const std::string line4 = "[Job::Run] Command line: " + command_line;
    cout << line1 << endl;
    cout << line2 << endl;
    cout << line3 << endl;
    cout << line4 << endl;
    std::ofstream logFile(getLogFilePath(), std::ios::out | std::ios::trunc);
    if (logFile.is_open()) {
      logFile << line1 << '\n'
              << line2 << '\n'
              << line3 << '\n'
              << line4 << '\n';
    }
    return -1;
  }

  m_pid = static_cast<int>(pi.dwProcessId);
  cout << "[Job::Run] Started PID " << m_pid << " for " << m_path_file << endl;
  std::ofstream pid_file(pid_path, std::ios::out | std::ios::trunc);
  if (pid_file.is_open()) {
    pid_file << m_pid;
  }

  CloseHandle(pi.hThread);
  Sleep(250);
  DWORD exitCode = STILL_ACTIVE;
  if (GetExitCodeProcess(pi.hProcess, &exitCode)) {
    if (exitCode != STILL_ACTIVE) {
      cout << "[Job::Run] Process exited immediately with code " << exitCode << endl;
      std::ofstream logFile(getLogFilePath(), std::ios::out | std::ios::trunc);
      if (logFile.is_open()) {
        logFile << "[Job::Run] Process exited immediately with code "
                << exitCode << '\n';
        logFile << "[Job::Run] Solver: " << solver_executable.string() << '\n';
        logFile << "[Job::Run] Working directory: " << working_dir << '\n';
        logFile << "[Job::Run] Input file: " << absolute_input_path.string() << '\n';
        logFile << "[Job::Run] Early output log: " << early_log_path.string() << '\n';
        std::ifstream earlyLog(early_log_path);
        if (earlyLog.is_open()) {
          logFile << "[Job::Run] Solver stdout/stderr follows:" << '\n';
          std::string earlyLine;
          while (std::getline(earlyLog, earlyLine)) {
            if (!earlyLine.empty() && earlyLine.back() == '\r') {
              earlyLine.pop_back();
            }
            logFile << earlyLine << '\n';
          }
        } else {
          logFile << "[Job::Run] Solver stdout/stderr not available." << '\n';
        }
      }
    }
  }
  CloseHandle(pi.hProcess);
  returnCode = 0;
  #elif linux
  std::string str =
      "sh -c 'nohup solvers/" + solver_name + " \"" + m_path_file +
      "\" >/dev/null 2>&1 & echo $! > \"" + pid_path + "\"'";
  returnCode = system(str.c_str());
  #endif

  m_pid = getPid();
  return returnCode; 
  
}

bool Job::Stop(){
  const int pid = getPid();
  if (pid <= 0) {
    cout << "[Job::Stop] No valid PID available for " << m_path_file << endl;
    return false;
  }

  #ifdef _WIN32
  HANDLE processHandle = OpenProcess(PROCESS_TERMINATE |
                                     PROCESS_QUERY_LIMITED_INFORMATION |
                                     SYNCHRONIZE,
                                     FALSE,
                                     static_cast<DWORD>(pid));
  if (processHandle == nullptr) {
    const DWORD errorCode = GetLastError();
    cout << "[Job::Stop] OpenProcess failed for PID " << pid
         << " (" << errorCode << ": " << formatWindowsErrorMessage(errorCode) << ")" << endl;
    return false;
  }

  DWORD exitCode = STILL_ACTIVE;
  if (GetExitCodeProcess(processHandle, &exitCode) && exitCode != STILL_ACTIVE) {
    CloseHandle(processHandle);
    std::remove(getPidFilePath().string().c_str());
    m_pid = -1;
    cout << "[Job::Stop] PID " << pid << " was already stopped for " << m_path_file << endl;
    return true;
  }

  if (!TerminateProcess(processHandle, 1)) {
    const DWORD errorCode = GetLastError();
    CloseHandle(processHandle);
    cout << "[Job::Stop] TerminateProcess failed for PID " << pid
         << " (" << errorCode << ": " << formatWindowsErrorMessage(errorCode) << ")" << endl;
    return false;
  }

  const DWORD waitResult = WaitForSingleObject(processHandle, 2000);
  CloseHandle(processHandle);
  if (waitResult != WAIT_OBJECT_0) {
    cout << "[Job::Stop] Process " << pid
         << " did not exit within timeout after termination request." << endl;
    return false;
  }
  #elif linux
  std::string str = "kill -TERM " + std::to_string(pid);
  const int returnCode = system(str.c_str());
  if (returnCode != 0) {
    cout << "[Job::Stop] Failed to stop PID " << pid << " for " << m_path_file << endl;
    return false;
  }
  #endif

  std::remove(getPidFilePath().string().c_str());
  m_pid = -1;
  cout << "[Job::Stop] Stopped PID " << pid << " for " << m_path_file << endl;
  return true;
}
namespace {
constexpr double unavailablePicardValue = std::numeric_limits<double>::quiet_NaN();

struct PicardCriteria {
  double velocity = unavailablePicardValue;
  double bubble = unavailablePicardValue;
  double pressure = unavailablePicardValue;
  double divergence = unavailablePicardValue;
  double warmup = unavailablePicardValue;
  bool fixedPointResidual = false;
};

double picardMetric(const char* line, const char* label) {
  const char* field = std::strstr(line, label);
  double value;
  if (field && std::sscanf(field + std::strlen(label), "%lf", &value) == 1 &&
      std::isfinite(value))
    return value;
  return unavailablePicardValue;
}

double picardRatio(double metric, double tolerance) {
  if (!std::isfinite(metric) || metric < 0.0 ||
      !std::isfinite(tolerance) || tolerance <= 0.0)
    return unavailablePicardValue;
  const double ratio = metric / tolerance;
  return std::isfinite(ratio) ? ratio : unavailablePicardValue;
}

double picardTolerance3D(double tolerance) {
  return tolerance <= 0.0 ? 1.0e-8 : tolerance;
}

void readPicardLine(const char* line, int& step, int& attempt, bool& newAttempt,
                    PicardCriteria& criteria,
                    std::vector<Job::PicardAttempt>& history) {
  if (std::strncmp(line, "Solver params: ", 15) == 0) {
    criteria.velocity = picardMetric(line, "Solver params: velTol=");
    criteria.pressure = picardMetric(line, ", pressTol=");
    criteria.divergence = picardMetric(line, ", divTol=");
    criteria.warmup = picardMetric(line, ", picardWarmupIter=");
    criteria.bubble = picardMetric(line, ", bubbleVelTol=");
    criteria.fixedPointResidual =
        std::strstr(line, ", picardUseFixedPointResidual=true") != nullptr;
    return;
  }

  int stepNumber;
  int attemptNumber = 1;
  // Older MINI3D logs omit the attempt number.
  if (std::sscanf(line, " --- MINI 3D step %d attempt %d", &stepNumber, &attemptNumber) >= 1) {
    step = stepNumber;
    attempt = attemptNumber;
    newAttempt = true;
    return;
  }
  if (std::sscanf(line, " --- PASO %d/", &stepNumber) == 1) {
    attempt = step == stepNumber ? attempt + 1 : 1;
    step = stepNumber;
    newAttempt = true;
    return;
  }

  Job::PicardSample sample{};
  sample.bubble = unavailablePicardValue;
  int iteration;
  bool relativeVelocity = true;
  const bool is3D = std::sscanf(line, " MINI3D Picard %d:", &iteration) == 1;
  if (is3D) {
    if (!std::strstr(line, ", div_l2="))
      return;
    relativeVelocity = std::strstr(line, ", dv_rel=") != nullptr;
    sample.velocity = picardMetric(line, relativeVelocity ? ", dv_rel=" : ": |dv|_inf=");
    sample.bubble = picardMetric(line, criteria.fixedPointResidual ? ", r_fp_b_rel=" : ", db_rel=");
    sample.pressure = picardMetric(line, ", dp_rel=");
    sample.divergence = picardMetric(line, ", div_l2=");
  } else {
    if (std::sscanf(line, " Iter %d: dv=%lf, dp=%lf, div(v)=%lf",
                    &iteration, &sample.velocity, &sample.pressure, &sample.divergence) != 4)
      return;
    for (double* value : {&sample.velocity, &sample.pressure, &sample.divergence}) {
      if (!std::isfinite(*value))
        *value = std::numeric_limits<double>::quiet_NaN();
    }
  }
  if (iteration < 1)
    return;
  sample.iteration = iteration;
  double velocityCriterion = relativeVelocity ? sample.velocity : unavailablePicardValue;
  double pressureTolerance = step == 1 ? 1.0
      : (step > 1 ? criteria.pressure : unavailablePicardValue);
  double divergenceTolerance = criteria.divergence;
  double bubbleTolerance = unavailablePicardValue;
  if (is3D) {
    if (criteria.fixedPointResidual)
      velocityCriterion = picardMetric(line, ", r_fp_v_rel=");
    // MINI3D delays the pressure and divergence checks during Picard warmup.
    const bool checkingPressureAndDivergence = iteration >= criteria.warmup;
    if (checkingPressureAndDivergence)
      bubbleTolerance = criteria.bubble;
    pressureTolerance = checkingPressureAndDivergence
        ? picardTolerance3D(criteria.pressure) : unavailablePicardValue;
    divergenceTolerance = checkingPressureAndDivergence
        ? picardTolerance3D(criteria.divergence) : unavailablePicardValue;
  }
  sample.normalized = {picardRatio(velocityCriterion, criteria.velocity),
                       picardRatio(sample.pressure, pressureTolerance),
                       picardRatio(sample.divergence, divergenceTolerance),
                       picardRatio(sample.bubble, bubbleTolerance)};
  if (newAttempt || history.empty() || history.back().is3D != is3D ||
      sample.iteration <= history.back().samples.back().iteration) {
    history.push_back({step, attempt, is3D, relativeVelocity, criteria.fixedPointResidual, {}});
    newAttempt = false;
  }
  history.back().samples.push_back(sample);
}
}

void Job::UpdateOutput(int max_lines, std::vector<PicardAttempt>* picard){
  m_log = "";

  const fs::path log_path = getLogFilePath();
  const fs::path temp_path = getTempLogPath();
  const fs::path early_log_path = getEarlyLogPathForJobFile(m_path_file);
  const fs::path source_path = fs::exists(log_path) ? log_path : early_log_path;

  if (!fs::exists(source_path)) {
    if (picard)
      picard->clear();
    if (getPid() > 0) {
      m_log = "[Job::Run] Solver started. Waiting for output...\n";
    } else {
      m_log = "[Job::Run] No solver output available yet.\n";
    }
    return;
  }

  try {
    fs::copy_file(source_path, temp_path, fs::copy_options::overwrite_existing);
  } catch (const std::exception& e) {
    return;
  }

  ifstream file(temp_path);
  if (!file.is_open()) {
    return;
  }

  std::vector<PicardAttempt> history;
  int step = 0;
  int attempt = 0;
  bool newAttempt = false;
  PicardCriteria criteria;
  string line;
  std::deque<std::string> last_lines;
  while (getline(file, line)) {
    if (!line.empty() && line.back() == '\r')
      line.pop_back();
    if (picard && !file.eof())
      readPicardLine(line.c_str(), step, attempt, newAttempt, criteria, history);
    if (max_lines > 0) {
      last_lines.push_back(line);
      if ((int)last_lines.size() > max_lines)
        last_lines.pop_front();
    } else {
      m_log += line + "\n";
    }
  }

  if (max_lines > 0) {
    for (const auto& buffered_line : last_lines)
      m_log += buffered_line + "\n";
  }
  if (picard && !file.bad())
    *picard = std::move(history);
}

void Job::Draw(){
  // if (!ImGui::Begin(title, p_open))
  // {
      // ImGui::End();
      // return;
  // }
 // ImGui::InputDouble("Density ", &m_density_const, 0.00f, 1.0f, "%.4f");  
}


// tasklist /V /FI "WindowTitle eq service1*"
// tasklist /V /FI "WindowTitle eq service2*"
// Kill the processes:

// taskkill /FI "WindowTitle eq service1*" /T /F
// taskkill /FI "WindowTitle eq service2*" /T /F

// This will run my_command saving all output into my.log (in a script, $! represents the PID of the last process executed). The 2 is the file descriptor for standard error (stderr) and 2>&1 tells the shell to route standard error output to the standard output (file descriptor 1). It requires &1 so that the shell knows it's a file descriptor in that context instead of just a file named 1. The 2>&1 is needed to capture any error messages that normally are written to standard error into our my.log file (which is coming from standard output). See I/O Redirection for more details on handling I/O redirection with the shell.

// If the command sends output on a regular basis, you can check the output occasionally with tail my.log, or if you want to follow it "live" you can use tail -f my.log. Finally, if you need to kill the process, you can do it via:

// kill -9 `cat save_pid.txt`
// rm save_pid.txt
