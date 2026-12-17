#include "io/InputReader.h"
#include "io/InputWriter.h"
#include "io/ModelReader.h"
#include "io/ModelWriter.h"
#include "model/Model.h"
#include "model/Material.h"
#include "model/Step.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

namespace fs = std::filesystem;
using json = nlohmann::json;

void require(bool condition, const std::string& message)
{
  if (!condition)
    throw std::runtime_error(message);
}

json readJson(const fs::path& path)
{
  std::ifstream input(path);
  require(input.is_open(), "could not open generated JSON: " + path.string());
  json result;
  input >> result;
  return result;
}

void testDefaultsAndLegacyInput(const fs::path& directory)
{
  Model fresh;
  require(!fresh.contactProps().contactActivationRamp, "new cases must default the ramp to disabled");
  require(fresh.contactProps().contactActivationRampWidth == 0.001,
          "new cases must default ramp width to 0.001");

  const fs::path legacyPath = directory / "legacy.wfinput";
  {
    std::ofstream legacy(legacyPath);
    legacy << R"({"Configuration":{"domType":"3D"},"Contact":[{"fricCoeffStatic":0.2}]})";
  }
  Model imported;
  InputReader reader(&imported);
  require(reader.readFromFile(legacyPath.string()), "legacy input should load");
  require(!imported.contactProps().contactActivationRamp,
          "legacy input without the ramp flag must default it to false");
  require(imported.contactProps().contactActivationRampWidth == 0.001,
          "legacy input without the width must default it to 0.001");
}

void testEnabledRoundTripAndPreservation(const fs::path& directory)
{
  const fs::path legacyPath = directory / "legacy_for_roundtrip.wfinput";
  {
    std::ofstream legacy(legacyPath);
    legacy << R"({"Configuration":{"domType":"3D"},"Contact":[{}]})";
  }
  Model model;
  InputReader reader(&model);
  require(reader.readFromFile(legacyPath.string()), "input should load before round-trip");

  ContactProperties& contact = model.contactProps();
  contact.contactActivationRamp = true;
  contact.contactActivationRampWidth = 0.0025;
  InputWriter writer(&model);
  const fs::path enabledPath = directory / "enabled.wfinput";
  require(writer.writeToFile(enabledPath.string()), "enabled input should write");

  const json outputJson = readJson(enabledPath);
  const json& written = outputJson["Contact"][0];
  require(written.contains("contactActivationRamp"), "flag key must keep its exact name");
  require(written.contains("contactActivationRampWidth"), "width key must keep its exact name");
  require(written["contactActivationRamp"].is_boolean() && written["contactActivationRamp"].get<bool>(),
          "flag must serialize as JSON boolean true");
  require(written["contactActivationRampWidth"].is_number() &&
              std::abs(written["contactActivationRampWidth"].get<double>() - 0.0025) < 1e-15,
          "width must serialize as the exact JSON number");

  Model roundTripped;
  InputReader roundTripReader(&roundTripped);
  require(roundTripReader.readFromFile(enabledPath.string()), "generated input should load again");
  require(roundTripped.contactProps().contactActivationRamp, "enabled flag must round-trip");
  require(std::abs(roundTripped.contactProps().contactActivationRampWidth - 0.0025) < 1e-15,
          "width must round-trip");

  require(roundTripped.getStepCount() > 0, "loaded input should contain the active step");
  Step* implicitStep = roundTripped.getStep(0);
  implicitStep->setStepType(ImplicitStep);
  implicitStep->m_rigidModeStabilization = true;
  implicitStep->m_rigidModeStabilizationFactor = 0.002;
  implicitStep->m_rigidModeContactFade = false;
  implicitStep->m_rigidModeContactFadeScale = 1.5;
  InputWriter implicitWriter(&roundTripped);
  const fs::path implicitPath = directory / "enabled_implicit.wfinput";
  require(implicitWriter.writeToFile(implicitPath.string()), "implicit input should write");
  const json implicitJson = readJson(implicitPath);
  const json& implicitSolver = implicitJson["Configuration"]["solver"]["implicit"];
  require(implicitSolver["rigidModeStabilization"].get<bool>(),
          "implicit writer must export rigid-mode stabilization");
  require(std::abs(implicitSolver["rigidModeStabilizationFactor"].get<double>() - 0.002) < 1e-15,
          "implicit writer must export the rigid-mode factor");
  require(!implicitSolver["rigidModeContactFade"].get<bool>(),
          "implicit writer must export the contact-fade flag");
  require(std::abs(implicitSolver["rigidModeContactFadeScale"].get<double>() - 1.5) < 1e-15,
          "implicit writer must export the contact-fade scale");
  const json& implicitContact = implicitJson["Contact"][0];
  require(implicitContact["contactActivationRamp"].is_boolean() &&
              implicitContact["contactActivationRamp"].get<bool>(),
          "implicit writer must preserve the exact boolean field");
  require(implicitContact["contactActivationRampWidth"].is_number() &&
              std::abs(implicitContact["contactActivationRampWidth"].get<double>() - 0.0025) < 1e-15,
          "implicit writer must preserve the exact numeric field");
  Model implicitRoundTripped;
  InputReader implicitReader(&implicitRoundTripped);
  require(implicitReader.readFromFile(implicitPath.string()), "implicit input should load again");
  require(implicitRoundTripped.contactProps().contactActivationRamp &&
              std::abs(implicitRoundTripped.contactProps().contactActivationRampWidth - 0.0025) < 1e-15,
          "implicit input ramp settings must round-trip");
  require(implicitRoundTripped.getStepCount() > 0, "implicit round-trip must contain a step");
  const Step* importedStep = implicitRoundTripped.getStep(0);
  require(importedStep->m_rigidModeStabilization,
          "rigid-mode stabilization must round-trip");
  require(std::abs(importedStep->m_rigidModeStabilizationFactor - 0.002) < 1e-15,
          "rigid-mode factor must round-trip");
  require(!importedStep->m_rigidModeContactFade,
          "contact-fade flag must round-trip");
  require(std::abs(importedStep->m_rigidModeContactFadeScale - 1.5) < 1e-15,
          "contact-fade scale must round-trip");

  ContactProperties& roundTripContact = roundTripped.contactProps();
  roundTripContact.contactActivationRamp = false;
  require(roundTripContact.contactActivationRampWidth == 0.0025,
          "disabling the ramp must preserve its width");
  roundTripContact.contactActivationRamp = true;
  require(roundTripContact.contactActivationRampWidth == 0.0025,
          "re-enabling the ramp must preserve its width");
}

void testInvalidWidthsBlockWrites(const fs::path& directory)
{
  Model model;
  ContactProperties& contact = model.contactProps();
  contact.contactActivationRamp = true;
  InputWriter writer(&model);
  const double invalidWidths[] = {
    0.0,
    -0.001,
    std::numeric_limits<double>::infinity(),
    std::numeric_limits<double>::quiet_NaN()
  };
  int index = 0;
  for (double width : invalidWidths) {
    contact.contactActivationRampWidth = width;
    const fs::path output = directory / ("invalid_" + std::to_string(index++) + ".wfinput");
    require(!writer.writeToFile(output.string()), "invalid enabled width must reject input writing");
    require(!fs::exists(output), "invalid enabled width must not produce an input file");
  }
  contact.contactActivationRamp = false;
  contact.contactActivationRampWidth = 0.0;
  const fs::path disabledPath = directory / "disabled_invalid_width.wfinput";
  require(writer.writeToFile(disabledPath.string()), "invalid width is allowed while the ramp is disabled");
}

void testThermalCouplingPersistence(const fs::path& directory)
{
  const fs::path legacyInput = directory / "legacy_thermal.wfinput";
  {
    std::ofstream legacy(legacyInput);
    legacy << R"({"Configuration":{"domType":"3D","thermal":true},"Contact":[{}]})";
  }
  Model imported;
  InputReader inputReader(&imported);
  require(inputReader.readFromFile(legacyInput.string()), "legacy thermal input should load");
  require(std::abs(imported.getPlasticHeatFraction() - 0.9) < 1e-15,
          "legacy input must default plHeatFrac to 0.9");

  imported.setPlasticHeatFraction(0.73);
  Material_* thermalMaterial = new Material_(Elastic_(1000.0, 0.3));
  thermalMaterial->setDensityConstant(1.0);
  thermalMaterial->cp_T = 2.0;
  thermalMaterial->k_T = 0.5;
  imported.addMaterial(thermalMaterial);
  require(imported.getStepCount() > 0, "legacy input should create a step");
  imported.getStep(0)->setStepType(ImplicitStep);
  InputWriter inputWriter(&imported);
  const fs::path generatedInput = directory / "thermal.wfinput";
  require(inputWriter.writeToFile(generatedInput.string()), "thermal input should write");
  const json inputJson = readJson(generatedInput);
  require(std::abs(inputJson["Configuration"]["plHeatFrac"].get<double>() - 0.73) < 1e-15,
          "thermal input must serialize plHeatFrac");
  require(inputJson["Configuration"]["thermal"].get<bool>(),
          "thermal input must preserve the thermal flag");
  require(std::abs(inputJson["Materials"][0]["thermalHeatCap"].get<double>() - 2.0) < 1e-15,
          "thermal input must serialize heat capacity");
  require(std::abs(inputJson["Materials"][0]["thermalCond"].get<double>() - 0.5) < 1e-15,
          "thermal input must serialize conductivity");

  Model inputRoundTrip;
  InputReader inputRoundTripReader(&inputRoundTrip);
  require(inputRoundTripReader.readFromFile(generatedInput.string()), "thermal input should round-trip");
  require(std::abs(inputRoundTrip.getPlasticHeatFraction() - 0.73) < 1e-15,
          "thermal input plHeatFrac must round-trip");

  const fs::path legacyModel = directory / "legacy.wfmodel";
  {
    std::ofstream legacy(legacyModel);
    legacy << R"({"Configuration":{"analysisType":"Solid3D"}})";
  }
  Model modelImported;
  ModelReader modelReader(&modelImported);
  require(modelReader.readFromFile(legacyModel.string()), "legacy model should load");
  require(std::abs(modelImported.getPlasticHeatFraction() - 0.9) < 1e-15,
          "legacy model must default plHeatFrac to 0.9");

  modelImported.setPlasticHeatFraction(0.73);
  ModelWriter modelWriter(modelImported);
  const fs::path generatedModel = directory / "thermal.wfmodel";
  require(modelWriter.writeToFile(generatedModel.string()), "thermal model should write");
  Model modelRoundTrip;
  ModelReader modelRoundTripReader(&modelRoundTrip);
  require(modelRoundTripReader.readFromFile(generatedModel.string()), "thermal model should round-trip");
  require(std::abs(modelRoundTrip.getPlasticHeatFraction() - 0.73) < 1e-15,
          "thermal model plHeatFrac must round-trip");

  const double invalidValues[] = {-0.1, 1.1, std::numeric_limits<double>::quiet_NaN(),
                                  std::numeric_limits<double>::infinity()};
  for (double value : invalidValues) {
    modelImported.setPlasticHeatFraction(value);
    require(std::abs(modelImported.getPlasticHeatFraction() -
                     (std::isfinite(value) ? std::max(0.0, std::min(1.0, value)) : 0.9)) < 1e-15,
            "model setter must sanitize invalid plHeatFrac values");
  }
  imported.m_plastic_heat_fraction = -0.1;
  const fs::path invalidOutput = directory / "invalid_thermal.wfinput";
  require(!inputWriter.writeToFile(invalidOutput.string()),
          "invalid direct plHeatFrac state must block input writing");
}

void testUnilateralContactExportPreservesSettings(const fs::path& directory)
{
  const fs::path sourcePath = directory / "contact_source.wfinput";
  {
    std::ofstream source(sourcePath);
    source << R"({"Configuration":{"domType":"3D"},"Contact":[{}]})";
  }

  struct ContactCase {
    double penaltyFactor;
    bool useGapPenalty;
    double gapPenaltyScale;
    double fricCoeffStatic;
    double frictionRegularizationVelocity;
  };
  const ContactCase cases[] = {
    {50.0, false, 1.0, 0.17, 0.0013},
    {37.0, true, 1.4, 0.23, 0.0021}
  };

  for (int modeIndex = 0; modeIndex < 2; ++modeIndex) {
    const bool unilateral = modeIndex == 1;
    for (int formulationIndex = 0; formulationIndex < 2; ++formulationIndex) {
      const bool implicit = formulationIndex == 1;
      for (std::size_t index = 0; index < sizeof(cases) / sizeof(cases[0]); ++index) {
        Model model;
        InputReader reader(&model);
        require(reader.readFromFile(sourcePath.string()), "contact source input should load");
        ContactProperties& contact = model.contactProps();
        contact.unilateralContact = unilateral;
        contact.autoPenalty = false;
        contact.penaltyFactor = cases[index].penaltyFactor;
        contact.useGapPenalty = cases[index].useGapPenalty;
        contact.gapPenaltyScale = cases[index].gapPenaltyScale;
        contact.fricCoeffStatic = cases[index].fricCoeffStatic;
        contact.frictionRegularizationVelocity = cases[index].frictionRegularizationVelocity;
        if (implicit) {
          require(model.getStepCount() > 0, "contact source input should provide a step");
          model.getStep(0)->setStepType(ImplicitStep);
        }

        const std::string mode = unilateral ? "unilateral" : "legacy";
        const std::string formulation = implicit ? "implicit" : "explicit";
        const fs::path outputPath = directory /
            ("contact_" + mode + "_" + formulation + "_" + std::to_string(index) + ".wfinput");
        InputWriter writer(&model);
        require(writer.writeToFile(outputPath.string()), "contact input should write");
        const json output = readJson(outputPath);
        const json& written = output["Contact"][0];
        require(written["contactNormalMode"].get<std::string>() == mode,
                "contact mode must be preserved in exported input");
        require(std::abs(written["penaltyFactor"].get<double>() - cases[index].penaltyFactor) < 1e-15,
                "penalty factor must be preserved in exported input");
        require(written["useGapPenalty"].get<bool>() == cases[index].useGapPenalty,
                "gap penalty flag must be preserved in exported input");
        require(std::abs(written["gapPenaltyScale"].get<double>() - cases[index].gapPenaltyScale) < 1e-15,
                "gap penalty scale must be preserved in exported input");
        require(std::abs(written["fricCoeffStatic"].get<double>() - cases[index].fricCoeffStatic) < 1e-15,
                "static friction must be preserved in exported input");
        require(std::abs(written["frictionRegularizationVelocity"].get<double>() -
                         cases[index].frictionRegularizationVelocity) < 1e-15,
                "friction regularization velocity must be preserved in exported input");
      }
    }
  }
}

void testUnilateralActiveSetDampingPersistence(const fs::path& directory)
{
  const fs::path source = directory / "damping_source.wfinput";
  {
    std::ofstream input(source);
    input << R"({"Configuration":{"domType":"3D"},"Contact":[{}]})";
  }
  Model model;
  InputReader reader(&model);
  require(reader.readFromFile(source.string()), "damping source input should load");
  require(model.getStepCount() > 0, "damping input should create a step");
  Step* step = model.getStep(0);
  step->setStepType(ImplicitStep);
  require(!step->m_unilateralActiveSetDamping,
          "new and imported legacy steps default damping to false");

  for (bool enabled : {false, true}) {
    step->m_unilateralActiveSetDamping = enabled;
    const fs::path output = directory /
        (enabled ? "damping_enabled.wfinput" : "damping_disabled.wfinput");
    InputWriter writer(&model);
    require(writer.writeToFile(output.string()), "damping input should write");
    const json exported = readJson(output);
    const json& setting = exported["Configuration"]["solver"]["implicit"]
                                 ["unilateralActiveSetDamping"];
    require(setting.is_boolean() && setting.get<bool>() == enabled,
            "input writer must always export the damping boolean");
    Model roundTrip;
    InputReader roundTripReader(&roundTrip);
    require(roundTripReader.readFromFile(output.string()), "damping input should round-trip");
    require(roundTrip.getStep(0)->m_unilateralActiveSetDamping == enabled,
            "input reader must preserve damping state");
  }

  const fs::path legacy = directory / "damping_legacy.wfinput";
  {
    std::ofstream input(legacy);
    input << R"({"Configuration":{"domType":"3D","solver":{"implicit":{}}},"Contact":[{}]})";
  }
  Model legacyModel;
  InputReader legacyReader(&legacyModel);
  require(legacyReader.readFromFile(legacy.string()), "legacy implicit input should load");
  require(!legacyModel.getStep(0)->m_unilateralActiveSetDamping,
          "legacy implicit input without the setting defaults to false");

  step->m_unilateralActiveSetDamping = true;
  const fs::path project = directory / "damping.wfmodel";
  ModelWriter writer(model);
  require(writer.writeToFile(project.string()), "damping project should write");
  Model projectRoundTrip;
  ModelReader projectReader(&projectRoundTrip);
  require(projectReader.readFromFile(project.string()), "damping project should round-trip");
  require(projectRoundTrip.getStepCount() > 0 &&
              projectRoundTrip.getStep(0)->m_unilateralActiveSetDamping,
          "project reader and writer must preserve damping state");
}

void testSymmetryOutputPersistence(const fs::path& directory)
{
  const fs::path source = directory / "symmetry_source.wfinput";
  {
    std::ofstream input(source);
    input << R"({"Configuration":{"domType":"3D","solver":{"implicit":{"type":"picard"}}}})";
  }
  Model model;
  InputReader reader(&model);
  require(reader.readFromFile(source.string()), "symmetry source should load");
  Step* step = model.getStep(0);
  require(step && !step->m_implicitFullSymmetryOutput,
          "legacy input must default to sector output");

  const fs::path output = directory / "symmetry_export.wfinput";
  InputWriter writer(&model);
  require(writer.writeToFile(output.string()), "default sector should export");
  const json sector = readJson(output);
  require(!sector.at("Configuration").at("solver").at("implicit").contains("symmetryOutput"),
          "sector must preserve the historical input schema");

  step->m_implicitFullSymmetryOutput = true;
  require(writer.writeToFile(output.string()), "total symmetry output should export");
  json total = readJson(output);
  auto& implicit = total.at("Configuration").at("solver").at("implicit");
  require(implicit.at("symmetryOutput") == "full", "total must export as full");
  implicit.erase("symmetryOutput");
  require(total == sector, "total may change only the symmetry option in the input");

  Model imported;
  InputReader importer(&imported);
  require(importer.readFromFile(output.string()) &&
              imported.getStep(0)->m_implicitFullSymmetryOutput,
          "full input must restore the setting");

  const fs::path project = directory / "symmetry_export.wfmodel";
  ModelWriter projectWriter(model);
  require(projectWriter.writeToFile(project.string()), "full project should save");
  Model reopened;
  ModelReader projectReader(&reopened);
  require(projectReader.readFromFile(project.string()) &&
              reopened.getStep(0)->m_implicitFullSymmetryOutput,
          "full project must restore the setting");

  step->m_implicitFullSymmetryOutput = false;
  require(writer.writeToFile(output.string()), "switching back to sector should export");
  require(readJson(output) == sector, "switching back to sector must restore the original input");
}

void testUnilateralDiagnosticSettings(const fs::path& directory)
{
  Model fresh;
  require(fresh.contactProps().unilateralDiagnosticLevel == 0,
          "unilateral diagnostic level must default to disabled");
  require(fresh.contactProps().unilateralDiagnosticTrackedPoints == 8,
          "unilateral diagnostic tracked-point count must default to 8");

  const fs::path source = directory / "unilateral_diagnostic_source.wfinput";
  {
    std::ofstream input(source);
    input << R"({"Configuration":{"domType":"3D"},"Contact":[{}]})";
  }
  Model model;
  InputReader reader(&model);
  require(reader.readFromFile(source.string()), "unilateral diagnostic source should load");
  model.contactProps().unilateralContact = false;
  model.contactProps().unilateralDiagnosticLevel = 1;
  model.contactProps().unilateralDiagnosticTrackedPoints = 23;

  for (bool implicit : {false, true}) {
    model.getStep(0)->setStepType(implicit ? ImplicitStep : ExplicitStep);
    const fs::path output = directory /
        (implicit ? "unilateral_diagnostic_implicit.wfinput" : "unilateral_diagnostic_explicit.wfinput");
    InputWriter writer(&model);
    require(writer.writeToFile(output.string()), "unilateral diagnostic input should write");
    const json contact = readJson(output)["Contact"][0];
    require(contact["unilateralDiagnosticLevel"] == 1 &&
                contact["unilateralDiagnosticTrackedPoints"] == 23,
            "both input writer paths must preserve unilateral diagnostic settings in legacy mode");
    Model imported;
    InputReader inputReader(&imported);
    require(inputReader.readFromFile(output.string()), "unilateral diagnostic input should round-trip");
    require(imported.contactProps().unilateralDiagnosticLevel == 1 &&
                imported.contactProps().unilateralDiagnosticTrackedPoints == 23,
            "input reader must preserve unilateral diagnostic settings");
  }

  const fs::path project = directory / "unilateral_diagnostic.wfmodel";
  ModelWriter modelWriter(model);
  require(modelWriter.writeToFile(project.string()), "unilateral diagnostic project should write");
  const json projectContact = readJson(project)["Contact"][0];
  require(projectContact["unilateralDiagnosticLevel"] == 1 &&
              projectContact["unilateralDiagnosticTrackedPoints"] == 23,
          "project writer must preserve unilateral diagnostic settings in legacy mode");
  Model projectRoundTrip;
  ModelReader projectReader(&projectRoundTrip);
  require(projectReader.readFromFile(project.string()), "unilateral diagnostic project should round-trip");
  require(projectRoundTrip.contactProps().unilateralDiagnosticLevel == 1 &&
              projectRoundTrip.contactProps().unilateralDiagnosticTrackedPoints == 23,
          "project reader must preserve unilateral diagnostic settings");

  const fs::path contactless = directory / "unilateral_diagnostic_contactless.wfinput";
  {
    std::ofstream input(contactless);
    input << R"({"Configuration":{"domType":"3D"}})";
  }
  model.contactProps().unilateralDiagnosticLevel = 1;
  model.contactProps().unilateralDiagnosticTrackedPoints = 41;
  require(reader.readFromFile(contactless.string()), "contactless input should load into a reused model");
  require(model.contactProps().unilateralDiagnosticLevel == 0 &&
              model.contactProps().unilateralDiagnosticTrackedPoints == 8,
          "input reader must reset unilateral diagnostic defaults when Contact is absent");
  const fs::path contactlessProject = directory / "unilateral_diagnostic_contactless.wfmodel";
  {
    std::ofstream projectFile(contactlessProject);
    projectFile << R"({"Configuration":{"analysisType":"Solid3D"}})";
  }
  projectRoundTrip.contactProps().unilateralDiagnosticLevel = 1;
  projectRoundTrip.contactProps().unilateralDiagnosticTrackedPoints = 41;
  require(projectReader.readFromFile(contactlessProject.string()),
          "contactless project should load into a reused model");
  require(projectRoundTrip.contactProps().unilateralDiagnosticLevel == 0 &&
              projectRoundTrip.contactProps().unilateralDiagnosticTrackedPoints == 8,
          "project reader must reset unilateral diagnostic defaults when Contact is absent");

  const fs::path invalidInput = directory / "unilateral_diagnostic_clamp.wfinput";
  {
    std::ofstream input(invalidInput);
    input << R"({"Configuration":{"domType":"3D"},"Contact":[{"unilateralDiagnosticLevel":9,"unilateralDiagnosticTrackedPoints":999}]})";
  }
  Model clamped;
  InputReader clampReader(&clamped);
  require(clampReader.readFromFile(invalidInput.string()), "out-of-range diagnostic input should load");
  require(clamped.contactProps().unilateralDiagnosticLevel == 1 &&
              clamped.contactProps().unilateralDiagnosticTrackedPoints == 64,
          "input reader must clamp unilateral diagnostic values to their supported ranges");

  const fs::path invalidProject = directory / "unilateral_diagnostic_clamp.wfmodel";
  {
    std::ofstream projectFile(invalidProject);
    projectFile << R"({"Configuration":{"analysisType":"Solid3D"},"Contact":[{"unilateralDiagnosticLevel":-9,"unilateralDiagnosticTrackedPoints":-20}]})";
  }
  Model clampedProject;
  ModelReader clampProjectReader(&clampedProject);
  require(clampProjectReader.readFromFile(invalidProject.string()), "out-of-range diagnostic project should load");
  require(clampedProject.contactProps().unilateralDiagnosticLevel == 0 &&
              clampedProject.contactProps().unilateralDiagnosticTrackedPoints == 0,
          "project reader must clamp negative unilateral diagnostic values to zero");
}

void testFrictionModels(const fs::path& directory)
{
  Model model;
  require(model.contactProps().frictionModel == "shear", "new models must use shear friction");
  require(model.contactProps().coulombCoefficient == 0.3, "default Coulomb coefficient must be 0.3");
  const fs::path source = directory / "friction_source.wfinput";
  {
    std::ofstream input(source);
    input << R"({"Configuration":{"domType":"3D"},"Contact":[{}]})";
  }
  InputReader reader(&model);
  require(reader.readFromFile(source.string()), "friction source should load");
  InputWriter reusedInputWriter(&model);
  ModelWriter reusedModelWriter(model);
  for (const std::string mode : {"coulomb_tresca", "coulomb"}) {
    const fs::path coulombInput = directory / ("reused_" + mode + ".wfinput");
    const fs::path shearInput = directory / "reused_shear.wfinput";
    const fs::path coulombModel = directory / ("reused_" + mode + ".wfmodel");
    const fs::path shearModel = directory / "reused_shear.wfmodel";
    model.contactProps().frictionModel = mode;
    require(reusedInputWriter.writeToFile(coulombInput.string()), "reused input writer should write Coulomb mode");
    require(reusedModelWriter.writeToFile(coulombModel.string()), "reused project writer should write Coulomb mode");
    model.contactProps().frictionModel = "shear";
    require(reusedInputWriter.writeToFile(shearInput.string()), "reused input writer should write shear mode");
    require(reusedModelWriter.writeToFile(shearModel.string()), "reused project writer should write shear mode");
    require(readJson(coulombInput)["Contact"][0].contains("coulombCoefficient"),
            "reused input writer must emit Coulomb coefficient in Coulomb-based modes");
    require(!readJson(shearInput)["Contact"][0].contains("coulombCoefficient"),
            "reused input writer must clear Coulomb coefficient in shear mode");
    require(readJson(coulombModel)["Contact"][0].contains("coulombCoefficient"),
            "reused project writer must emit Coulomb coefficient in Coulomb-based modes");
    require(!readJson(shearModel)["Contact"][0].contains("coulombCoefficient"),
            "reused project writer must clear Coulomb coefficient in shear mode");
  }
  for (const std::string mode : {"shear", "coulomb_tresca", "coulomb"}) {
    const bool usesCoulomb = mode != "shear";
    const double expectedCoefficient = usesCoulomb ? 0.42 : 0.3;
    model.contactProps().frictionModel = mode;
    model.contactProps().fricCoeffStatic = 0.5;
    model.contactProps().fricCoeffDynamic = 0.27;
    model.contactProps().coulombCoefficient = 0.42;
    for (bool implicit : {false, true}) {
      model.getStep(0)->setStepType(implicit ? ImplicitStep : ExplicitStep);
      const fs::path output = directory / (mode + (implicit ? "_implicit" : "_explicit") + ".wfinput");
      InputWriter writer(&model);
      require(writer.writeToFile(output.string()), "friction input should write");
      const json contact = readJson(output)["Contact"][0];
      require(contact["frictionModel"] == mode && contact["fricCoeffStatic"] == 0.5,
              "both input writers must preserve friction model and static friction");
      require(contact.contains("fricCoeffDynamic") && contact["fricCoeffDynamic"].get<double>() == 0.27,
              "both input writers must preserve dynamic friction");
      require(usesCoulomb == contact.contains("coulombCoefficient"),
              "input writers must emit Coulomb coefficient only for Coulomb-based modes");
      if (usesCoulomb)
        require(contact["coulombCoefficient"] == expectedCoefficient, "Coulomb-based modes must preserve the coefficient");
      Model imported;
      InputReader inputReader(&imported);
      require(inputReader.readFromFile(output.string()), "friction input should round-trip");
      require(imported.contactProps().frictionModel == mode &&
                  imported.contactProps().fricCoeffStatic == 0.5 &&
                  imported.contactProps().fricCoeffDynamic == 0.27 &&
                  imported.contactProps().coulombCoefficient == expectedCoefficient,
              "input reader must preserve friction settings");
    }
    const fs::path output = directory / (mode + ".wfmodel");
    ModelWriter writer(model);
    require(writer.writeToFile(output.string()), "friction model should write");
    const json contact = readJson(output)["Contact"][0];
    require(contact["frictionModel"] == mode && contact["fricCoeffStatic"] == 0.5,
            "project writer must preserve friction model and static friction");
    require(contact.contains("fricCoeffDynamic") && contact["fricCoeffDynamic"].get<double>() == 0.27,
            "project writer must preserve dynamic friction");
    require(usesCoulomb == contact.contains("coulombCoefficient"),
            "project writer must emit Coulomb coefficient only for Coulomb-based modes");
    if (usesCoulomb)
      require(contact["coulombCoefficient"] == expectedCoefficient, "Coulomb-based modes must preserve the coefficient");
    Model imported;
    ModelReader modelReader(&imported);
    require(modelReader.readFromFile(output.string()), "friction model should round-trip");
    require(imported.contactProps().frictionModel == mode &&
                imported.contactProps().fricCoeffStatic == 0.5 &&
                imported.contactProps().fricCoeffDynamic == 0.27 &&
                imported.contactProps().coulombCoefficient == expectedCoefficient,
            "project reader must preserve friction settings");
  }
  for (bool withContact : {false, true}) {
    const fs::path legacy = directory / "friction_legacy.json";
    {
      std::ofstream output(legacy);
      output << (withContact ? R"({"Contact":[{}]})" : "{}");
    }
    model.contactProps().frictionModel = "coulomb_tresca";
    model.contactProps().coulombCoefficient = 0.8;
    require(reader.readFromFile(legacy.string()), "legacy input should load into reused model");
    require(model.contactProps().frictionModel == "shear" && model.contactProps().coulombCoefficient == 0.3,
            "legacy input must reset friction defaults even without Contact");
    model.contactProps().frictionModel = "coulomb_tresca";
    model.contactProps().coulombCoefficient = 0.8;
    ModelReader modelReader(&model);
    require(modelReader.readFromFile(legacy.string()), "legacy project should load into reused model");
    require(model.contactProps().frictionModel == "shear" && model.contactProps().coulombCoefficient == 0.3,
            "legacy project must reset friction defaults even without Contact");
  }

  const fs::path legacyStaticInput = directory / "friction_legacy_static.wfinput";
  {
    std::ofstream output(legacyStaticInput);
    output << R"({"Contact":[{"fricCoeffStatic":0.41}]})";
  }
  require(reader.readFromFile(legacyStaticInput.string()), "legacy input with static friction should load");
  require(model.contactProps().fricCoeffStatic == 0.41 && model.contactProps().fricCoeffDynamic == 0.41,
          "legacy input without dynamic friction must fall back to static friction");
  const fs::path legacyStaticModel = directory / "friction_legacy_static.wfmodel";
  {
    std::ofstream output(legacyStaticModel);
    output << R"({"Contact":[{"fricCoeffStatic":0.41}]})";
  }
  ModelReader legacyModelReader(&model);
  require(legacyModelReader.readFromFile(legacyStaticModel.string()), "legacy project with static friction should load");
  require(model.contactProps().fricCoeffStatic == 0.41 && model.contactProps().fricCoeffDynamic == 0.41,
          "legacy project without dynamic friction must fall back to static friction");
}

int main(int argc, char** argv)
{
  const auto nonce = std::chrono::high_resolution_clock::now().time_since_epoch().count();
  const fs::path directory = fs::temp_directory_path() /
      ("wfg_contact_activation_ramp_" + std::to_string(nonce));
  try {
    fs::create_directories(directory);
    if (argc == 2 && std::string(argv[1]) == "--friction-only") {
      testFrictionModels(directory);
      fs::remove_all(directory);
      std::cout << "Friction model IO tests passed.\n";
      return 0;
    }
    testDefaultsAndLegacyInput(directory);
    testFrictionModels(directory);
    testUnilateralContactExportPreservesSettings(directory);
    testUnilateralActiveSetDampingPersistence(directory);
    testSymmetryOutputPersistence(directory);
    testUnilateralDiagnosticSettings(directory);
    testEnabledRoundTripAndPreservation(directory);
    testInvalidWidthsBlockWrites(directory);
    testThermalCouplingPersistence(directory);
    fs::remove_all(directory);
    std::cout << "Contact activation ramp IO tests passed.\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
