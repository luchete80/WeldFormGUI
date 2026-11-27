#include "io/JohnsonCookDamageJson.h"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
void require(bool condition, const std::string& message)
{
  if (!condition)
    throw std::runtime_error(message);
}
}

int main()
{
  try {
    Material_ material;
    require(johnson_cook_damage_json::write(&material).is_null(),
            "unconfigured material should omit optional damage JSON");

    Material_ defaults;
    require(johnson_cook_damage_json::read({{"enabled", true}}, &defaults),
            "read minimal enabled damage config");
    require(defaults.johnsonCookDamageEnabled && !defaults.johnsonCookDamageCoupled &&
                defaults.johnsonCookDamageWeakeningExponent == 2.0 &&
                defaults.johnsonCookDamageExponent == 1.0,
            "apply optional coupling and exponent defaults");

    const nlohmann::json configured = {
        {"enabled", false}, {"coupled", true}, {"D1", 0.4},
        {"weakeningExponent", 2.5}, {"damageExponent", 1.5}};
    require(johnson_cook_damage_json::read(configured, &material), "read damage object");
    require(material.johnsonCookDamageConfigured && !material.johnsonCookDamageEnabled,
            "preserve configured disabled state");
    require(material.johnsonCookDamageCoupled && material.johnsonCookDamageD1 == 0.4,
            "read coupling and Johnson-Cook constants");
    require(material.johnsonCookDamageWeakeningExponent == 2.5 &&
                material.johnsonCookDamageExponent == 1.5,
            "read exponents");
    const auto roundTrip = johnson_cook_damage_json::write(&material);
    require(roundTrip["enabled"] == false && roundTrip["coupled"] == true &&
                roundTrip["D1"] == 0.4 && roundTrip["D2"] == 0.0 &&
                roundTrip["weakeningExponent"] == 2.5 && roundTrip["damageExponent"] == 1.5,
            "write configured disabled damage settings");

    Material_ legacyMaterial;
    const nlohmann::json legacy = {
        {"Steps", nlohmann::json::array({
            {{"implicit", {{"johnsonCookDamage", {{"enabled", false}, {"D1", 0.2}}}}}},
            {{"implicit", {{"johnsonCookDamage", {{"enabled", true}, {"D1", 0.7},
                                                        {"coupled", true}, {"damageExponent", 2.0}}}}}}
        })}};
    require(johnson_cook_damage_json::readLegacyModel(legacy, &legacyMaterial),
            "read legacy model damage");
    require(legacyMaterial.johnsonCookDamageConfigured && !legacyMaterial.johnsonCookDamageEnabled &&
                legacyMaterial.johnsonCookDamageD1 == 0.2,
            "preserve the first active step configuration");

    Material_ disabledLegacy;
    const nlohmann::json noEnabled = {
        {"Steps", nlohmann::json::array({
            {{"implicit", {{"johnsonCookDamage", {{"enabled", false}, {"D1", 0.3},
                                                        {"coupled", true}, {"weakeningExponent", 3.0}}}}}}
        })}};
    require(johnson_cook_damage_json::readLegacyModel(noEnabled, &disabledLegacy),
            "read disabled legacy config");
    require(disabledLegacy.johnsonCookDamageConfigured && !disabledLegacy.johnsonCookDamageEnabled &&
                disabledLegacy.johnsonCookDamageD1 == 0.3 && disabledLegacy.johnsonCookDamageCoupled &&
                disabledLegacy.johnsonCookDamageWeakeningExponent == 3.0,
            "preserve disabled legacy settings");

    Material_ legacyInput;
    const nlohmann::json input = {
        {"Configuration", {{"solver", {{"implicit", {{"johnsonCookDamage",
            {{"enabled", false}, {"D1", 0.9}, {"coupled", true}, {"damageExponent", 2.0}}}}}}}}}};
    require(johnson_cook_damage_json::readLegacyInput(input, &legacyInput), "read legacy input damage");
    require(legacyInput.johnsonCookDamageConfigured && !legacyInput.johnsonCookDamageEnabled &&
                legacyInput.johnsonCookDamageD1 == 0.9 && legacyInput.johnsonCookDamageCoupled &&
                legacyInput.johnsonCookDamageExponent == 2.0,
            "legacy input values round trip directly into material");

    Material_ flatLegacyInput;
    const nlohmann::json flatInput = {
        {"Configuration", {{"solver", {{"johnsonCookDamage",
            {{"enabled", true}, {"coupled", true}, {"damageExponent", 2.0}}}}}}}};
    require(johnson_cook_damage_json::readLegacyInput(flatInput, &flatLegacyInput) &&
                flatLegacyInput.johnsonCookDamageEnabled && flatLegacyInput.johnsonCookDamageCoupled &&
                flatLegacyInput.johnsonCookDamageExponent == 2.0,
            "read legacy flat solver config");

    std::cout << "Johnson-Cook damage JSON checks passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
