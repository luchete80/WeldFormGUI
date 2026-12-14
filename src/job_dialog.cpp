
#include "job_dialog.h"
#include "io/InputWriter.h"
#include "App.h"
#include <iostream>
#include "imgui.h"
#include "implot.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include "ImGuiFileDialog.h"
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <cmath>
#include <algorithm>
#include <cstring>
#include <limits>

using namespace std;
using json = nlohmann::json;
namespace fs = std::filesystem;
namespace {
constexpr double kPicardNormalizedZeroDisplayFloor = 1e-16;

struct NormalizedPicardGetterData {
  const Job::PicardAttempt* attempt;
  int metric;
};

ImPlotPoint normalizedPicardGetter(int index, void* userData) {
  const auto* data = static_cast<const NormalizedPicardGetterData*>(userData);
  const auto& sample = data->attempt->samples[static_cast<size_t>(index)];
  const double value = sample.normalized[static_cast<size_t>(data->metric)];
  // Keep exact zero visible on the logarithmic axis while preserving NaN gaps.
  return ImPlotPoint(sample.iteration, std::max(value, kPicardNormalizedZeroDisplayFloor));
}

std::string modelStem(Model &model) {
  std::string model_name = fs::path(model.getName()).stem().string();
  if (model_name.empty())
    model_name = fs::path(model.getName()).filename().string();
  if (model_name.empty())
    model_name = "model";
  return model_name;
}

fs::path modelOutputPath(Model &model, const std::string &filename) {
  return fs::path(model.getBaseDir()) / filename;
}

bool loadRestartConfigurationFromInput(const std::string& filename,
                                       bool& checkpointEnabled,
                                       int& checkpointInterval,
                                       std::string& checkpointDir,
                                       std::string& checkpointPrefix,
                                       std::string& restartFile,
                                       std::string& resultBaseName,
                                       bool& supportsRestart)
{
  checkpointEnabled = false;
  checkpointInterval = 1;
  checkpointDir = ".";
  checkpointPrefix = "restart_qt";
  restartFile.clear();
  resultBaseName.clear();
  supportsRestart = false;

  if (filename.empty()) {
    return false;
  }

  std::ifstream input(filename);
  if (!input.is_open()) {
    return false;
  }

  try {
    json data;
    input >> data;
    if (!data.contains("Configuration") || !data["Configuration"].is_object()) {
      return false;
    }

    const json& configuration = data["Configuration"];
    if (configuration.value("domType", std::string("3D")) != "3D") {
      return false;
    }

    if (!configuration.contains("solver") || !configuration["solver"].is_object()) {
      return false;
    }

    const json& solver = configuration["solver"];
    if (!solver.contains("implicit") || !solver["implicit"].is_object()) {
      return false;
    }

    supportsRestart = true;
    if (data.contains("BoundaryConditions") && data["BoundaryConditions"].is_array()) {
      for (const json &bc : data["BoundaryConditions"]) {
        if (bc.is_object() && bc.contains("valueAng")) {
          supportsRestart = false;
          checkpointEnabled = false;
          restartFile.clear();
          return true;
        }
      }
    }
    const json& implicit = solver["implicit"];
    checkpointEnabled = implicit.value("checkpointEnabled", false);
    checkpointInterval = std::max(1, implicit.value("checkpointInterval", 1));
    checkpointDir = implicit.value("checkpointDir", std::string("."));
    checkpointPrefix = implicit.value("checkpointPrefix", std::string("restart_qt"));
    restartFile = implicit.value("restartFile", std::string());
    resultBaseName = configuration.value("resultBaseName", std::string());
    return true;
  } catch (...) {
    return false;
  }
}
}

void JobDialog::resetRestartOptions()
{
  m_checkpoint_enabled = false;
  m_checkpoint_interval = 1;
  m_checkpoint_dir = ".";
  m_checkpoint_prefix = "restart_qt";
  m_restart_file.clear();
  m_result_base_name.clear();
  std::snprintf(m_checkpoint_dir_buffer.data(), m_checkpoint_dir_buffer.size(), "%s", m_checkpoint_dir.c_str());
  std::snprintf(m_checkpoint_prefix_buffer.data(), m_checkpoint_prefix_buffer.size(), "%s", m_checkpoint_prefix.c_str());
  m_restart_file_buffer[0] = '\0';
  m_result_base_name_buffer[0] = '\0';
  m_show_restart_files = false;
  m_show_result_files = false;
}

void JobDialog::loadRestartOptionsFromJob(const Job* job)
{
  if (job == nullptr) {
    resetRestartOptions();
    return;
  }

  m_checkpoint_enabled = job->getCheckpointEnabled();
  m_checkpoint_interval = std::max(1, job->getCheckpointInterval());
  m_checkpoint_dir = job->getCheckpointDir().empty() ? "." : job->getCheckpointDir();
  m_checkpoint_prefix = job->getCheckpointPrefix().empty() ? "restart_qt" : job->getCheckpointPrefix();
  m_restart_file = job->getRestartFile();
  m_result_base_name = job->getResultBaseName();
  std::snprintf(m_checkpoint_dir_buffer.data(), m_checkpoint_dir_buffer.size(), "%s", m_checkpoint_dir.c_str());
  std::snprintf(m_checkpoint_prefix_buffer.data(), m_checkpoint_prefix_buffer.size(), "%s", m_checkpoint_prefix.c_str());
  std::snprintf(m_restart_file_buffer.data(), m_restart_file_buffer.size(), "%s", m_restart_file.c_str());
  std::snprintf(m_result_base_name_buffer.data(), m_result_base_name_buffer.size(), "%s", m_result_base_name.c_str());
}

void JobDialog::loadRestartOptionsFromInputFile()
{
  bool supportsRestart = false;
  if (!loadRestartConfigurationFromInput(m_filename,
                                         m_checkpoint_enabled,
                                         m_checkpoint_interval,
                                         m_checkpoint_dir,
                                         m_checkpoint_prefix,
                                         m_restart_file,
                                         m_result_base_name,
                                         supportsRestart)) {
    resetRestartOptions();
    return;
  }

  std::snprintf(m_checkpoint_dir_buffer.data(), m_checkpoint_dir_buffer.size(), "%s", m_checkpoint_dir.c_str());
  std::snprintf(m_checkpoint_prefix_buffer.data(), m_checkpoint_prefix_buffer.size(), "%s", m_checkpoint_prefix.c_str());
  std::snprintf(m_restart_file_buffer.data(), m_restart_file_buffer.size(), "%s", m_restart_file.c_str());
  std::snprintf(m_result_base_name_buffer.data(), m_result_base_name_buffer.size(), "%s", m_result_base_name.c_str());
}

bool JobDialog::inputSupportsImplicit3DRestart() const
{
  bool checkpointEnabled = false;
  int checkpointInterval = 1;
  std::string checkpointDir;
  std::string checkpointPrefix;
  std::string restartFile;
  std::string resultBaseName;
  bool supportsRestart = false;
  loadRestartConfigurationFromInput(m_filename,
                                    checkpointEnabled,
                                    checkpointInterval,
                                    checkpointDir,
                                    checkpointPrefix,
                                    restartFile,
                                    resultBaseName,
                                    supportsRestart);
  return supportsRestart;
}

void  JobDialog::Draw(){

  ImGui::SetNextWindowSize(ImVec2(500, 400), ImGuiCond_FirstUseEver);
  create_entity = false;
  //create_job = false; 
  const char *title = m_edit_mode ? "Edit Job" : "Create Job";
  if (!ImGui::Begin(title, nullptr, ImGuiWindowFlags_NoDocking))
  {
      cout << "error drawing" <<endl;
      ImGui::End();
      return;
  }
  //cout << "drawing "<<endl;
  //Vec3_t size;
  ImGui::Text("Path: %s", m_filename.empty() ? "<empty>" : m_filename.c_str());

  const char* solverEditionLabels[] = {"Auto", "Student", "Full"};
  ImGui::Combo("Solver edition", &m_solver_edition, solverEditionLabels, IM_ARRAYSIZE(solverEditionLabels));
  ImGui::TextDisabled("Auto uses environment/default binary selection");

  if (!m_input_write_error.empty()) {
    ImGui::TextColored(ImVec4(1.0f, 0.25f, 0.25f, 1.0f), "%s", m_input_write_error.c_str());
  }

  if (!m_edit_mode && ImGui::Button("From Model")){
    m_input_write_error.clear();
    Model &model = getApp().getActiveModel();
    if (model.getHasName()) {
      fs::path input_path = modelOutputPath(model, modelStem(model) + ".wfinput");
      m_filename = input_path.string();
      InputWriter writer(&model);
      if (!writer.writeToFile(input_path.string())) {
        if (!isContactActivationRampConfigurationValid(model.contactProps())) {
          m_input_write_error = "El ancho de la rampa de activación debe ser finito y mayor que cero.";
        } else {
          m_input_write_error = "No se pudo escribir el input JSON; revise la consola para más detalles.";
        }
      } else {
        Job tempJob(m_filename);
        tempJob.setCheckpointEnabled(m_checkpoint_enabled);
        tempJob.setCheckpointInterval(m_checkpoint_interval);
        tempJob.setCheckpointDir(m_checkpoint_dir);
        tempJob.setCheckpointPrefix(m_checkpoint_prefix);
        tempJob.setRestartFile(m_restart_file);
        tempJob.setResultBaseName(m_result_base_name);
        if (!tempJob.applyRestartSettingsToInput()) {
          m_input_write_error = "No se pudieron aplicar los settings al input; revise restartFile y el archivo.";
        } else {
          create_entity = true;
          m_edit_mode = false;
          m_job = nullptr;
          m_show = false;
          cout << "Created input from model: " << m_filename << endl;
        }
      }
    } else {
      cout << "File has not name." << endl;
    }
  }

  if (!m_edit_mode)
    ImGui::SameLine();

  if (ImGui::Button("Choose File")){
    ImGuiFileDialog::Instance()->OpenDialog("ChooseFileDlgImportJob", "Choose File", ".wfinput,.json,.k", ".");
    show_job_files = true;
  }
      
  if (show_job_files) {
    if (ImGuiFileDialog::Instance()->Display("ChooseFileDlgImportJob", ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking))
    {
      if (ImGuiFileDialog::Instance()->IsOk())
      {
        m_filename = ImGuiFileDialog::Instance()->GetFilePathName();
        loadRestartOptionsFromInputFile();
        if (m_edit_mode && m_job != nullptr)
          m_job->setPathFile(m_filename);
        cout << "file path name "<<m_filename<<endl;
      }
      
      ImGuiFileDialog::Instance()->Close();
      show_job_files = false;
    }
  }

  const bool supportsRestartFromModel = [&]() {
    if (m_edit_mode || !m_filename.empty()) {
      return false;
    }

    Model &model = getApp().getActiveModel();
    if (model.getStepCount() <= 0) {
      return false;
    }

    Step* step = model.getStep(0);
    if (step == nullptr || !step->isImplicit() || model.getAnalysisType() != Solid3D) return false;
    for (int i = 0; i < model.getBCCount(); ++i)
      if (model.getBC(i) != nullptr && model.getBC(i)->hasAngularMotion()) return false;
    return true;
  }();
  const bool supportsRestartFromInput = !m_filename.empty() && inputSupportsImplicit3DRestart();
  const bool supportsRestart = supportsRestartFromModel || supportsRestartFromInput;

  ImGui::Separator();
  ImGui::TextUnformatted("Restart / checkpoint");
  ImGui::TextDisabled("Available only for implicit 3D jobs (weldform_imp_3d).");
  if (m_filename.empty()) {
    ImGui::TextDisabled("Create or choose a job input first.");
  }

  if (!supportsRestart) {
    ImGui::BeginDisabled();
  }

  ImGui::Checkbox("Generate checkpoint", &m_checkpoint_enabled);
  if (m_checkpoint_enabled) {
    if (m_checkpoint_interval < 1)
      m_checkpoint_interval = 1;
    ImGui::InputInt("Checkpoint interval", &m_checkpoint_interval);
    if (m_checkpoint_interval < 1)
      m_checkpoint_interval = 1;
    if (ImGui::InputText("Checkpoint dir", m_checkpoint_dir_buffer.data(), m_checkpoint_dir_buffer.size())) {
      m_checkpoint_dir = m_checkpoint_dir_buffer.data();
    }
    ImGui::TextDisabled("Use . to write restart files in the run directory.");
    if (ImGui::InputText("Checkpoint prefix", m_checkpoint_prefix_buffer.data(), m_checkpoint_prefix_buffer.size())) {
      m_checkpoint_prefix = m_checkpoint_prefix_buffer.data();
    }
  }

  ImGui::Separator();
  ImGui::TextUnformatted("Restart run");
  if (ImGui::InputText("Restart file", m_restart_file_buffer.data(), m_restart_file_buffer.size())) {
    m_restart_file = m_restart_file_buffer.data();
  }
  ImGui::SameLine();
  if (ImGui::Button("Browse restart")) {
    ImGuiFileDialog::Instance()->OpenDialog("ChooseFileDlgRestartWfrst", "Choose Restart File", ".wfrst,.WFRST", ".");
    m_show_restart_files = true;
  }
  ImGui::SameLine();
  if (ImGui::Button("Clear restart")) {
    m_restart_file.clear();
    m_restart_file_buffer[0] = '\0';
  }
  ImGui::TextDisabled("When set, exported as Configuration.solver.implicit.restartFile.");
  if (ImGui::InputText("Result base name", m_result_base_name_buffer.data(), m_result_base_name_buffer.size())) {
    m_result_base_name = m_result_base_name_buffer.data();
  }
  ImGui::SameLine();
  if (ImGui::Button("Use .wfresult")) {
    ImGuiFileDialog::Instance()->OpenDialog("ChooseFileDlgRestartResult", "Choose Result File", ".wfresult", ".");
    m_show_result_files = true;
  }
  ImGui::SameLine();
  if (ImGui::Button("Clear result name")) {
    m_result_base_name.clear();
    m_result_base_name_buffer[0] = '\0';
  }
  ImGui::TextDisabled("Writes Configuration.resultBaseName. Choosing a .wfresult uses its filename without extension.");

  if (!supportsRestart) {
    ImGui::EndDisabled();
  }

  if (m_show_restart_files) {
    if (ImGuiFileDialog::Instance()->Display("ChooseFileDlgRestartWfrst", ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking)) {
      if (ImGuiFileDialog::Instance()->IsOk()) {
        m_restart_file = ImGuiFileDialog::Instance()->GetFilePathName();
        std::snprintf(m_restart_file_buffer.data(), m_restart_file_buffer.size(), "%s", m_restart_file.c_str());
      }
      ImGuiFileDialog::Instance()->Close();
      m_show_restart_files = false;
    }
  }
  if (m_show_result_files) {
    if (ImGuiFileDialog::Instance()->Display("ChooseFileDlgRestartResult", ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking)) {
      if (ImGuiFileDialog::Instance()->IsOk()) {
        const fs::path resultPath(ImGuiFileDialog::Instance()->GetFilePathName());
        m_result_base_name = resultPath.stem().string();
        std::snprintf(m_result_base_name_buffer.data(), m_result_base_name_buffer.size(), "%s", m_result_base_name.c_str());
      }
      ImGuiFileDialog::Instance()->Close();
      m_show_result_files = false;
    }
  }

  if (!m_edit_mode && m_filename.empty()) {
    ImGui::BeginDisabled();
  }
  if (!m_edit_mode && ImGui::Button("Create")) {
    create_entity = true;
    m_show = false;
  }
  if (!m_edit_mode && m_filename.empty()) {
    ImGui::EndDisabled();
  }
  if (m_edit_mode && m_filename.empty()) {
    ImGui::BeginDisabled();
  }
  if (m_edit_mode && ImGui::Button("Save")) {
    bool saveSucceeded = true;
    if (m_job != nullptr) {
      m_job->setPathFile(m_filename);
      m_job->setSolverEditionOverride(static_cast<Job::SolverEdition>(m_solver_edition));
      m_job->setCheckpointEnabled(supportsRestart ? m_checkpoint_enabled : false);
      m_job->setCheckpointInterval(m_checkpoint_interval);
      m_job->setCheckpointDir(m_checkpoint_dir);
      m_job->setCheckpointPrefix(m_checkpoint_prefix);
      m_job->setRestartFile(supportsRestart ? m_restart_file : std::string());
      m_job->setResultBaseName(supportsRestart ? m_result_base_name : std::string());
      if (!m_job->applyRestartSettingsToInput()) {
        m_input_write_error = "No se pudieron aplicar los settings al input; revise restartFile y el archivo.";
        saveSucceeded = false;
      }
    }
    if (saveSucceeded) {
      m_edit_mode = false;
      m_job = nullptr;
      m_show = false;
    }
  }
  if (m_edit_mode && m_filename.empty()) {
    ImGui::EndDisabled();
  }
  if (((m_edit_mode && m_job != nullptr) || !m_filename.empty()) && m_open_results) {
    ImGui::SameLine();
    if (ImGui::Button("Load Results")) {
      if (m_edit_mode && m_job != nullptr) {
        m_open_results(m_job);
      } else if (!m_filename.empty()) {
        Job tempJob;
        tempJob.setPathFile(m_filename);
        m_open_results(&tempJob);
      }
    }
  }
  ImGui::SameLine();
  if (ImGui::Button("Cancel")) {
    cancel_action = false; //REMOVE
    m_edit_mode = false;
    m_job = nullptr;
    m_show=false;
  }

  ImGui::End();
}

void JobShowDialog::RefreshOutput() {
  m_is_implicit = m_job->isImplicit();
  if (!m_is_implicit)
    m_picard_history.clear();
  m_job->UpdateOutput(m_max_visible_lines, m_is_implicit ? &m_picard_history : nullptr);
}

void JobShowDialog::DrawPicardConvergence(const ImVec2& monitorPosition, float monitorWidth) {
  if (!m_is_implicit || !m_show_picard || !m_show)
    return;

  constexpr float width = 560.0f;
  const auto* viewport = ImGui::GetMainViewport();
  const float right = monitorPosition.x + monitorWidth + 8.0f;
  const float left = monitorPosition.x - width - 8.0f;
  const float rightEdge = viewport->WorkPos.x + viewport->WorkSize.x;
  const float x = right + width <= rightEdge ? right : std::max(left, viewport->WorkPos.x);
  ImGui::SetNextWindowPos(ImVec2(x, monitorPosition.y), ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowSize(ImVec2(width, 540.0f), ImGuiCond_FirstUseEver);
  if (ImGui::Begin("Picard Convergence", &m_show_picard, ImGuiWindowFlags_NoDocking)) {
    if (m_picard_history.empty()) {
      ImGui::TextUnformatted("No Picard iterations in the solver log yet.");
    } else {
      ImGui::Checkbox("Follow latest attempt", &m_follow_picard);
      const char* plotModes[] = {"Separate graphs", "Normalized (one graph)"};
      ImGui::Combo("Plot", &m_picard_plot_mode, plotModes, IM_ARRAYSIZE(plotModes));
      const int latest = static_cast<int>(m_picard_history.size()) - 1;
      m_picard_attempt = m_follow_picard ? latest : std::clamp(m_picard_attempt, 0, latest);
      int selection = m_picard_attempt + 1;
      if (ImGui::SliderInt("Logged attempt", &selection, 1, latest + 1)) {
        m_picard_attempt = selection - 1;
        m_follow_picard = m_picard_attempt == latest;
      }
      const auto& attempt = m_picard_history[m_picard_attempt];
      if (attempt.step > 0)
        ImGui::Text("Time step %d, attempt %d", attempt.step, attempt.attempt);
      const bool hasBubble = attempt.is3D &&
          std::any_of(attempt.samples.begin(), attempt.samples.end(),
                      [](const Job::PicardSample& sample) { return std::isfinite(sample.bubble); });
      const auto& first = attempt.samples.front();
      const int count = static_cast<int>(attempt.samples.size());
      if (m_picard_plot_mode == 0) {
        const auto drawMetric = [&](const char* title, const char* units, const double* values) {
          if (ImPlot::BeginPlot(title, ImVec2(-1.0f, 144.0f), ImPlotFlags_NoLegend)) {
            ImPlot::SetupAxes("Picard iteration", units, ImPlotAxisFlags_AutoFit,
                             ImPlotAxisFlags_AutoFit);
            ImPlot::SetupAxisFormat(ImAxis_Y1, "%.2e");
            ImPlot::PlotLine(title, &first.iteration, values, count,
                            {ImPlotProp_Stride, sizeof(Job::PicardSample),
                             ImPlotProp_Marker, ImPlotMarker_Circle});
            ImPlot::EndPlot();
          }
        };
        drawMetric("Velocity convergence",
                   attempt.relativeVelocity ? "Relative change" : "Change (inf norm)",
                   &first.velocity);
        if (hasBubble)
          drawMetric("Bubble convergence",
                     attempt.fixedPointResidual ? "Relative fixed-point residual" : "Relative change",
                     &first.bubble);
        drawMetric("Pressure convergence", "Relative change", &first.pressure);
        drawMetric("Velocity divergence", attempt.is3D ? "L2 norm" : "Average",
                   &first.divergence);
      } else {
        double low = 1.0;
        double high = 1.0;
        bool hasRatios = false;
        for (const auto& sample : attempt.samples) {
          for (double ratio : sample.normalized) {
            if (std::isfinite(ratio)) {
              hasRatios = true;
              low = std::min(low, std::max(ratio, kPicardNormalizedZeroDisplayFloor));
              high = std::max(high, ratio);
            }
          }
        }
        if (!hasRatios) {
          ImGui::TextUnformatted("No tolerance ratios available for this attempt.");
        } else {
          ImGui::TextUnformatted("Gaps indicate inactive criteria or missing log data.");
          ImGui::Text("Ratios below %.0e are drawn at that level.", kPicardNormalizedZeroDisplayFloor);
        }
        if (hasRatios && ImPlot::BeginPlot("Normalized Picard ratios", ImVec2(-1.0f, 390.0f))) {
          ImPlot::SetupAxes("Picard iteration", "Metric / tolerance", ImPlotAxisFlags_AutoFit);
          ImPlot::SetupAxisScale(ImAxis_Y1, ImPlotScale_Log10);
          // Pad in log space so linear fitting cannot push the lower bound to zero.
          ImPlot::SetupAxisLimits(ImAxis_Y1, low / 2.0,
                                 std::min(high, std::numeric_limits<double>::max() / 2.0) * 2.0,
                                 ImGuiCond_Always);
          ImPlot::SetupAxisFormat(ImAxis_Y1, "%.1e");
          NormalizedPicardGetterData getterData{&attempt, 0};
          ImPlot::PlotLineG("Velocity", normalizedPicardGetter, &getterData, count,
                           {ImPlotProp_Marker, ImPlotMarker_Circle});
          getterData.metric = 1;
          ImPlot::PlotLineG("Pressure", normalizedPicardGetter, &getterData, count,
                           {ImPlotProp_Marker, ImPlotMarker_Circle});
          getterData.metric = 2;
          ImPlot::PlotLineG("Divergence", normalizedPicardGetter, &getterData, count,
                           {ImPlotProp_Marker, ImPlotMarker_Circle});
          if (hasBubble) {
            getterData.metric = 3;
            ImPlot::PlotLineG("Bubble", normalizedPicardGetter, &getterData, count,
                             {ImPlotProp_Marker, ImPlotMarker_Circle});
          }
          const double threshold = 1.0;
          ImPlot::PlotInfLines("Tolerance", &threshold, 1,
                              {ImPlotProp_Flags, ImPlotInfLinesFlags_Horizontal});
          ImPlot::EndPlot();
        }
      }
    }
  }
  ImGui::End();
}

void JobShowDialog::Draw(){
  if (!m_job)
    return;
  double now = ImGui::GetTime();
  if (m_job != m_last_job) {
    m_last_job = m_job;
    m_last_refresh_time = -1.0;
    m_follow_log = true;
    m_show_picard = true;
    m_follow_picard = true;
    m_picard_history.clear();
  }
  const double refreshInterval = m_is_implicit ? 0.25 : 1.0;
  if (m_last_refresh_time < 0.0 || (now - m_last_refresh_time) >= refreshInterval) {
    m_last_refresh_time = now;
    RefreshOutput();
  }

  ImGui::SetNextWindowSize(ImVec2(500, 400), ImGuiCond_FirstUseEver);
  const bool monitorVisible = ImGui::Begin("Job Progress", nullptr, ImGuiWindowFlags_NoDocking);
  const ImVec2 monitorPosition = ImGui::GetWindowPos();
  const float monitorWidth = ImGui::GetWindowWidth();
  if (!monitorVisible) {
    ImGui::End();
    DrawPicardConvergence(monitorPosition, monitorWidth);
    return;
  }

  //cout << "viewing"<<endl;
  string str = m_job->getPathFile();
  ImGui::Text("Path: %s", str.c_str()  );
  ImGui::SetNextItemWidth(120.0f);
  if (ImGui::InputInt("Visible lines", &m_max_visible_lines)) {
    if (m_max_visible_lines < 1)
      m_max_visible_lines = 1;
    m_last_refresh_time = now;
    RefreshOutput();
  }
  if (m_is_implicit) {
    ImGui::SameLine();
    ImGui::Checkbox("Picard convergence", &m_show_picard);
  }
  

  str = m_job->getLog();

  const double simTime = m_job->getExpectedSimTime();
  const fs::path resultsPath = m_job->getResultsFilePath();
  const double currentTime = m_job->getCurrentResultTime();
  const float progress = m_job->getEstimatedProgress();

  ImGui::Separator();
  ImGui::Text("Estimated progress");
  ImGui::ProgressBar(progress, ImVec2(-1.0f, 0.0f));
  if (simTime > 0.0) {
    ImGui::Text("%.4f / %.4f time", currentTime, simTime);
  } else {
    ImGui::TextUnformatted("No se pudo estimar el tiempo total del step.");
  }
  if (!resultsPath.empty()) {
    ImGui::Text("Results: %s", resultsPath.string().c_str());
  } else {
    ImGui::TextUnformatted("Results: waiting for *.wfresult");
  }
  ImGui::Separator();

  //ImGui::Text("State %s", str.c_str()  );  

  ImGui::BeginChild("JobLogBuffer", ImVec2(0, -ImGui::GetFrameHeightWithSpacing()), true, ImGuiWindowFlags_HorizontalScrollbar);
  const float scrollY = ImGui::GetScrollY();
  const float scrollMaxY = ImGui::GetScrollMaxY();
  const bool wasAtBottom = scrollMaxY <= 0.0f || scrollY >= (scrollMaxY - 5.0f);
  const bool userInteractingWithScroll =
      ImGui::IsWindowHovered() &&
      (ImGui::GetIO().MouseWheel != 0.0f || ImGui::IsMouseDragging(ImGuiMouseButton_Left));

  if (userInteractingWithScroll && !wasAtBottom)
    m_follow_log = false;

  ImGui::PushTextWrapPos();
  ImGui::TextUnformatted(str.c_str());
  ImGui::PopTextWrapPos();

  if (m_follow_log && !userInteractingWithScroll) {
    ImGui::SetScrollHereY(1.0f);
  } else if (!userInteractingWithScroll) {
    const float currentScrollY = ImGui::GetScrollY();
    const float currentScrollMaxY = ImGui::GetScrollMaxY();
    if (currentScrollMaxY <= 0.0f || currentScrollY >= (currentScrollMaxY - 5.0f))
      m_follow_log = true;
  }

  ImGui::EndChild();
  
  if (ImGui::Button("Close")){
    m_last_refresh_time = -1.0;
    m_follow_log = true;
    m_show=false;
  }
  ImGui::SameLine();
  if (ImGui::Button("Stop Run")) {
    if (m_job != nullptr) {
      m_job->Stop();
      RefreshOutput();
    }
  }
  ImGui::SameLine();
  const bool canLoadResults = m_open_results && !resultsPath.empty();
  if (!canLoadResults)
    ImGui::BeginDisabled();
  if (ImGui::Button("Load Results")) {
    if (!resultsPath.empty()) {
      // cout << "[job-dialog] load results requested for " << resultsPath.string() << endl;
      m_job->UpdateOutput(m_max_visible_lines);
      m_open_results(m_job);
      m_last_refresh_time = -1.0;
      m_show = false;
    } else {
      // cout << "[job-dialog] load results requested but no results json detected yet" << endl;
    }
  }
  if (!canLoadResults)
    ImGui::EndDisabled();

  ImGui::End();
  DrawPicardConvergence(monitorPosition, monitorWidth);
}
/*
void JobShowDialog::Draw(const char* title, bool* p_open, Job *job){


}
*/

// Job ShowCreateJobDialog(bool* p_open, JobDialog *jobdlg, bool* ret){
  // Job job;

  // jobdlg->Draw("Job", p_open);
  
  // return job;
// }

// //SAME DIALOG FROM CREATE AND EDIT MATERIAL
// // IS BASICALLY THE SAME 
// struct MaterialDialog{
  
  // //void    AddLog(const char* fmt, ...);
  // double m_density_const; //TODO; CHANGE TO VECTOR (TEMP FUNCTION)
  // double m_elastic_const;
  // double m_poisson_const;
  
  // bool cancel_action;
  // bool create_material;
  
  // const bool & isJobCreated()const{return create_material;}
  // void   Draw(const char* title, bool* p_open = NULL, Material_* mat = NULL);  
// };

// //Returns true if NEW material is created or if changes are saved, if no
// //if no material is created, pointer is null
// Material_ ShowCreateMaterialDialog(bool* p_open, MaterialDialog *, bool* ret);
// bool ShowEditMaterialDialog(bool* p_open, MaterialDialog *, Material_ *);


//template  void EntityDialog<Job>:: Draw(const char* title, bool* p_open, Job *mat);
