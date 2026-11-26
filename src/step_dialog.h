#ifndef _STEP_DIALOG_H_
#define _STEP_DIALOG_H_

#include "Dialog.h"
#include "model/Step.h"

struct StepDialog {
  bool m_initialized = false;
  bool m_cancelled = false;
  bool m_saved = false;

  int m_step_type = ExplicitStep;
  char m_name[128] = "Step-1";

  int m_nproc = 1;
  double m_cflFactor = 0.3;
  bool m_autoTS[3] = {false, false, false};
  bool m_kernelGradCorr = false;
  double m_simTime = 200.0;
  double m_artifViscAlpha = 1.0;
  double m_artifViscBeta = 0.0;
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

  int m_implicit_formulation = static_cast<int>(ImplicitFormulation::RigidViscoplastic);
  bool m_implicitProfilingEnabled = false;
  char m_implicit_type[128] = "Picard";
  double m_velTol = 5e-2;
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
  bool m_picardSmoothViscosity = false;
  double m_picardStrainRateRegularization = 0.001;

  bool m_johnsonCookDamageEnabled = false;
  double m_johnsonCookDamageD1 = 0.0, m_johnsonCookDamageD2 = 0.0;
  double m_johnsonCookDamageD3 = 0.0, m_johnsonCookDamageD4 = 0.0, m_johnsonCookDamageD5 = 0.0;
  double m_johnsonCookDamageReferenceStrainRate = 1.0;
  double m_johnsonCookDamageTransitionTemperature = 0.0;
  double m_johnsonCookDamageMeltingTemperature = 1.0;
  bool m_showJohnsonCookDamageDialog = false;

  void InitFromStep(Step *step);
  void Draw(const char* title, bool* p_open = nullptr, Step* step = nullptr, bool is3D = true);
};

bool ShowEditStepDialog(bool* p_open, StepDialog *stepdlg, Step *step, bool is3D = true);

#endif
