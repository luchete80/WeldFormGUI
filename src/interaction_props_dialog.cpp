#include "interaction_props_dialog.h"

#include <algorithm>
#include <iostream>
#include <cmath>

#include "imgui.h"
#include "model/Step.h"

using namespace std;

namespace {
bool supportsContactActivationRamp(Model* model)
{
  if (model == nullptr || model->getAnalysisType() != Solid3D || model->getStepCount() <= 0)
    return false;
  Step* step = model->getStep(0);
  return step != nullptr && step->isImplicit() &&
      step->m_implicitFormulation == ImplicitFormulation::RigidViscoplastic;
}
}

void InteractionPropsDialog::Draw()
{
  if (!m_show)
    return;

  ImGui::SetNextWindowSize(ImVec2(560, 520), ImGuiCond_FirstUseEver);
  if (!ImGui::Begin("Interaction Properties", &m_show, ImGuiWindowFlags_NoDocking)) {
    ImGui::End();
    return;
  }

  if (m_model == nullptr) {
    ImGui::TextUnformatted("No active model.");
    ImGui::End();
    return;
  }

  ContactProperties &contact = m_model->contactProps();

  const char* contactModes[] = {"Legacy contact", "Unilateral contact"};
  int contactMode = contact.unilateralContact ? 1 : 0;
  if (ImGui::Combo("Contact mode", &contactMode, contactModes, 2))
    contact.unilateralContact = contactMode == 1;

  ImGui::InputInt("Diagnostic Level (0-2)", &contact.diagnosticLevel);
  contact.diagnosticLevel = std::max(0, std::min(2, contact.diagnosticLevel));
  bool unilateralDiagnostics = contact.unilateralDiagnosticLevel != 0;
  ImGui::Checkbox("Unilateral contact diagnostics", &unilateralDiagnostics);
  contact.unilateralDiagnosticLevel = unilateralDiagnostics ? 1 : 0;
  if (ImGui::IsItemHovered()) {
    ImGui::SetTooltip("Enables diagnostic output for unilateral contact. The setting is retained when legacy contact is selected.");
  }
  ImGui::BeginDisabled(!unilateralDiagnostics);
  ImGui::InputInt("Tracked contact points (0-64)", &contact.unilateralDiagnosticTrackedPoints);
  contact.unilateralDiagnosticTrackedPoints =
      std::max(0, std::min(64, contact.unilateralDiagnosticTrackedPoints));
  ImGui::EndDisabled();
  const char* frictionModes[] = {"shear", "shear/coulomb", "Coulomb"};
  const char* frictionKeys[] = {"shear", "coulomb_tresca", "coulomb"};
  int frictionMode = 0;
  for (int i = 1; i < IM_ARRAYSIZE(frictionKeys); ++i) {
    if (contact.frictionModel == frictionKeys[i])
      frictionMode = i;
  }
  if (ImGui::Combo("Friction model", &frictionMode, frictionModes, IM_ARRAYSIZE(frictionModes)))
    contact.frictionModel = frictionKeys[frictionMode];
  if (frictionMode != 0)
    ImGui::InputDouble("Coulomb friction coeff", &contact.coulombCoefficient, 0.01, 0.1, "%.4f");
  ImGui::InputDouble("Static Friction", &contact.fricCoeffStatic, 0.01, 0.1, "%.4f");
  Step* firstStep = m_model->getStepCount() > 0 ? m_model->getStep(0) : nullptr;
  const bool effectiveStepIsExplicit = firstStep == nullptr || !firstStep->isImplicit();
  if (effectiveStepIsExplicit)
    ImGui::InputDouble("Dynamic Friction (explicit)", &contact.fricCoeffDynamic, 0.01, 0.1, "%.4f");
  ImGui::InputDouble("Friction Reg. Vel. (implicit solver)",
                     &contact.frictionRegularizationVelocity,
                     0.01,
                     0.1,
                     "%.6g");
  ImGui::Checkbox("Auto", &contact.autoPenalty);
  ImGui::BeginDisabled(contact.autoPenalty);
  ImGui::InputDouble("Penalty Factor", &contact.penaltyFactor, 10.0, 100.0, "%.4f");
  ImGui::Checkbox("Use Gap Penalty", &contact.useGapPenalty);
  ImGui::EndDisabled();
  ImGui::InputDouble("Gap Penalty Scale", &contact.gapPenaltyScale, 0.1, 1.0, "%.4f");
  ImGui::BeginDisabled(!contact.autoPenalty);
  ImGui::InputDouble("Auto Factor", &contact.autoFactor, 0.05, 0.1, "%.4f");
  ImGui::EndDisabled();
  ImGui::Checkbox("Heat Conductance", &contact.heatConductance);
  ImGui::BeginDisabled(!contact.heatConductance);
  ImGui::InputDouble("Surface conductance h [W/(m² K)]", &contact.heatCondCoeff, 0.1, 1.0, "%.4f");
  ImGui::EndDisabled();
  ImGui::InputDouble("Constant tool temperature [°C]", &contact.dieTemp, 1.0, 10.0, "%.3f");
  if (!std::isfinite(contact.heatCondCoeff) || contact.heatCondCoeff < 0.0)
    ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.25f, 1.0f), "h must be finite and nonnegative.");
  if (!std::isfinite(contact.dieTemp))
    ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.25f, 1.0f), "Tool temperature must be finite in °C.");
  ImGui::TextDisabled("Initial temperatures are defined in Initial Conditions for a part or node set.");
  ImGui::TextDisabled("Robin heat transfer is not integrated in the Picard solver yet.");
  ImGui::BeginDisabled(!contact.unilateralContact);
  ImGui::InputDouble("Max Penetration Ratio", &contact.maxPenetRatio, 0.01, 0.1, "%.4f");
  ImGui::EndDisabled();
  ImGui::InputDouble("Max Accel", &contact.maxAccel, 1000.0, 10000.0, "%.4f");

  if (supportsContactActivationRamp(m_model)) {
    ImGui::Separator();
    ImGui::Checkbox("Rampa experimental de activación del contacto",
                    &contact.contactActivationRamp);
    if (ImGui::IsItemHovered()) {
      ImGui::SetTooltip("Suaviza la activación de la rigidez normal y la fricción en puntos de Gauss con penetración pequeña. Experimental para el solver implícito 3D MINI.");
    }
    ImGui::BeginDisabled(!contact.contactActivationRamp);
    ImGui::InputDouble("Ancho de rampa (fracción de h_eff)",
                       &contact.contactActivationRampWidth,
                       0.0,
                       0.0,
                       "%.6g");
    ImGui::EndDisabled();
  }

  if (!isContactActivationRampConfigurationValid(contact)) {
    ImGui::TextColored(ImVec4(1.0f, 0.25f, 0.25f, 1.0f),
                       "El ancho debe ser un número finito y mayor que cero mientras la rampa está habilitada.");
  }

  if (ImGui::Button("Close")) {
    m_show = false;
  }

  ImGui::End();
}
