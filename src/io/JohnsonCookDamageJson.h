#pragma once

#include "Material.h"
#include <nlohmann/json.hpp>

namespace johnson_cook_damage_json {
using Json = nlohmann::json;

inline Json write(const Material_* material)
{
  if (material == nullptr ||
      (!material->johnsonCookDamageConfigured && !material->johnsonCookDamageEnabled))
    return Json();

  return Json{
      {"enabled", material->johnsonCookDamageEnabled},
      {"coupled", material->johnsonCookDamageCoupled},
      {"D1", material->johnsonCookDamageD1},
      {"D2", material->johnsonCookDamageD2},
      {"D3", material->johnsonCookDamageD3},
      {"D4", material->johnsonCookDamageD4},
      {"D5", material->johnsonCookDamageD5},
      {"referenceStrainRate", material->johnsonCookDamageReferenceStrainRate},
      {"transitionTemperature", material->johnsonCookDamageTransitionTemperature},
      {"meltingTemperature", material->johnsonCookDamageMeltingTemperature},
      {"weakeningExponent", material->johnsonCookDamageWeakeningExponent},
      {"damageExponent", material->johnsonCookDamageExponent}};
}

inline bool read(const Json& value, Material_* material)
{
  if (material == nullptr || !value.is_object())
    return false;

  material->johnsonCookDamageConfigured = true;
  material->johnsonCookDamageEnabled = value.value("enabled", false);
  material->johnsonCookDamageCoupled = value.value("coupled", false);
  material->johnsonCookDamageD1 = value.value("D1", 0.0);
  material->johnsonCookDamageD2 = value.value("D2", 0.0);
  material->johnsonCookDamageD3 = value.value("D3", 0.0);
  material->johnsonCookDamageD4 = value.value("D4", 0.0);
  material->johnsonCookDamageD5 = value.value("D5", 0.0);
  material->johnsonCookDamageReferenceStrainRate = value.value("referenceStrainRate", 1.0);
  material->johnsonCookDamageTransitionTemperature = value.value("transitionTemperature", 0.0);
  material->johnsonCookDamageMeltingTemperature = value.value("meltingTemperature", 1.0);
  material->johnsonCookDamageWeakeningExponent = value.value("weakeningExponent", 2.0);
  material->johnsonCookDamageExponent = value.value("damageExponent", 1.0);
  return true;
}

inline bool readMaterial(const Json& materialJson, Material_* material)
{
  return materialJson.is_object() && materialJson.contains("johnsonCookDamage") &&
         read(materialJson["johnsonCookDamage"], material);
}

inline bool readLegacyInput(const Json& root, Material_* material)
{
  if (!root.contains("Configuration") || !root["Configuration"].is_object())
    return false;
  const Json& configuration = root["Configuration"];
  if (!configuration.contains("solver") || !configuration["solver"].is_object())
    return false;
  const Json& solver = configuration["solver"];
  const Json* solverConfig = &solver;
  if (solver.contains("implicit") && solver["implicit"].is_object())
    solverConfig = &solver["implicit"];
  return read(solverConfig->value("johnsonCookDamage", Json()), material);
}

inline bool readLegacyModel(const Json& root, Material_* material)
{
  if (material == nullptr)
    return false;

  if (root.contains("Steps") && root["Steps"].is_array() && !root["Steps"].empty()) {
    const Json& firstStep = root["Steps"][0];
    if (!firstStep.is_object() || !firstStep.contains("implicit") ||
        !firstStep["implicit"].is_object())
      return false;
    const Json& implicit = firstStep["implicit"];
    return read(implicit.value("johnsonCookDamage", Json()), material);
  }

  return readLegacyInput(root, material);
}
}  // namespace johnson_cook_damage_json
