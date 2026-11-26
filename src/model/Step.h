#ifndef _STEP_H_
#define _STEP_H_

#include "Entity.h"
#include <string>

enum StepType {
  ExplicitStep = 0,
  ImplicitStep = 1
};

enum class ImplicitFormulation {
  RigidViscoplastic = 0,
  J2Elastoplastic = 1
};

inline const char* implicitFormulationToConfigString(ImplicitFormulation formulation)
{
  switch (formulation) {
    case ImplicitFormulation::J2Elastoplastic:
      return "j2_elastoplastic";
    case ImplicitFormulation::RigidViscoplastic:
    default:
      return "rigid_viscoplastic";
  }
}

inline ImplicitFormulation implicitFormulationFromConfigString(const std::string& value)
{
  if (value == "j2_elastoplastic" || value == "j2" || value == "elastoplastic_j2")
    return ImplicitFormulation::J2Elastoplastic;
  return ImplicitFormulation::RigidViscoplastic;
}

class Step : public Entity {
public:
  Step() {
    m_id = 0;
    m_name = "Step-1";
  }

  void setStepType(StepType type) { m_step_type = type; }
  StepType getStepType() const { return m_step_type; }
  bool isImplicit() const { return m_step_type == ImplicitStep; }
  bool usesRigidViscoplasticImplicitSolver() const { return m_implicitFormulation == ImplicitFormulation::RigidViscoplastic; }
  bool usesJ2ImplicitSolver() const { return m_implicitFormulation == ImplicitFormulation::J2Elastoplastic; }

  int m_nproc = 1;
  double m_cflFactor = 0.3;
  bool m_autoTS[3] = {false, false, false};
  bool m_kernelGradCorr = false;
  double m_simTime = 200.0;
  double m_artifViscAlpha = 1.0;
  double m_artifViscBeta = 0.0;
  // Explicit solver stabilization. Defaults match weldform-engine/Domain_d.h.
  double m_stabAlphaFree = 0.0;
  double m_stabAlphaContact = 0.0;
  double m_stabHgCoeffFree = 0.0;
  double m_stabHgCoeffContact = 0.0;
  double m_stabAvCoeffDiv = 0.0;
  double m_stabAvCoeffBulk = 0.0;
  double m_stabLogFactor = 0.0;
  double m_stabPspgScale = 0.0;
  double m_stabPspgBulkFactor = 0.0;
  double m_stabJMin = 0.0;
  double m_stabHgVisc = 0.1;
  double m_stabHgStiff = 0.1;
  double m_outTime = 1.0;
  bool m_fixedTS = false;
  bool m_axiSymmVol = false;
  double m_elemLengthFraction = 0.2;

  ImplicitFormulation m_implicitFormulation = ImplicitFormulation::RigidViscoplastic;
  bool m_implicitProfilingEnabled = false;
  std::string m_implicitType = "Picard";
  double m_velTol = 5e-2;
  // Relative tolerance for the MINI 3D bubble block. If omitted in input,
  // readers initialize it from m_velTol.
  double m_bubbleVelTol = 5e-2;
  double m_pressTol = 10.0;
  double m_forceTol = 10.0;
  double m_divTol = 1.0;
  double m_omegaV = 0.4;
  double m_omegaP = 0.1;
  int m_maxIter = 200;
  double m_timeStepGrowthFactor = 1.2;
  double m_initialTimeStep = 0.0;
  int m_maxStepRetries = 8;
  double m_nonConvergenceCutbackFactor = 0.5;
  bool m_useWeakSprings = false;
  double m_springFactor = 1.0e-7;
  double m_springStiffness = 0.0;
  int m_springMode = 1;
  bool m_rigidModeStabilization = false;
  double m_rigidModeStabilizationFactor = 1.0e-3;
  bool m_rigidModeContactFade = true;
  double m_rigidModeContactFadeScale = 1.0;
  bool m_adaptiveDtLimiter = false;
  double m_adaptiveDtMin = 1.0e-7;
  double m_maxNodalDisplacementPerStep = 0.0005;
  double m_maxEffectiveStrainIncrementPerStep = 0.02;
  bool m_picardUseFixedPointResidual = false;
  bool m_unilateralActiveSetDamping = false;
  bool m_picardStagnationEnabled = false;
  int m_picardStagnationWindow = 10;
  int m_picardStagnationMinIter = 30;
  double m_picardStagnationMinImprovement = 0.05;
  int m_picardStagnationMaxWindows = 2;
  bool m_picardUseAitken = false;
  double m_picardAitkenMinOmega = 0.05;
  double m_picardAitkenMaxOmega = 0.8;
  bool m_picardUseAitkenBubble = false;
  double m_omegaBubble = 0.4;
  double m_picardAitkenBubbleMinOmega = 0.05;
  double m_picardAitkenBubbleMaxOmega = 0.6;
  std::string m_picardAcceleration;
  int m_picardAndersonDepth = 3;
  double m_picardAndersonConditionLimit = 1.0e8;
  double m_picardAndersonCoefficientLimit = 10.0;
  double m_picardAndersonStepFactorLimit = 2.0;
  double m_picardAndersonRejectFactor = 1.25;
  int m_picardAndersonMaxRecoveries = 1;
  int m_picardAndersonRecoveryIterations = 10;
  bool m_picardSmoothViscosity = false;
  double m_picardStrainRateRegularization = 0.001;

  // Optional Johnson-Cook damage configuration for implicit analyses.
  bool m_johnsonCookDamageEnabled = false;
  double m_johnsonCookDamageD1 = 0.0;
  double m_johnsonCookDamageD2 = 0.0;
  double m_johnsonCookDamageD3 = 0.0;
  double m_johnsonCookDamageD4 = 0.0;
  double m_johnsonCookDamageD5 = 0.0;
  double m_johnsonCookDamageReferenceStrainRate = 1.0;
  double m_johnsonCookDamageTransitionTemperature = 0.0;
  double m_johnsonCookDamageMeltingTemperature = 1.0;

protected:
  StepType m_step_type = ExplicitStep;
};

#endif
