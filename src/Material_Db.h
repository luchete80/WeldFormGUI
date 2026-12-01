// Material_Db.h
#ifndef _MATERIAL_DB_H_
#define _MATERIAL_DB_H_

#include "Material.h"
#include "io/HenselSpittelJson.h"
#include "io/JohnsonCookDamageJson.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

class Material_Db {
    using Json = nlohmann::json;

    struct DeleteMaterial {
        void operator()(Material_* material) const {
            delete material->getPlastic();
            delete material;
        }
    };
    using OwnedMaterial = std::unique_ptr<Material_, DeleteMaterial>;

public:
    struct Metadata {
        std::string name;
        std::string grade;
        std::string source;
        std::string unsupportedReason;
    };

    void addMaterial(Material_* material) {
        if (!material)
            return;
        materials.reserve(materials.size() + 1);
        metadata.push_back({});
        materials.push_back(material);
    }

    bool isActive() const { return active_db; }
    void setActive(bool value) { active_db = value; }

    const std::vector<Material_*>& getAll() const { return materials; }
    const Metadata& getMetadata(size_t index) const { return metadata.at(index); }

    bool saveToJson(const std::string& filename) const {
        Json entries = Json::array();
        for (size_t i = 0; i < materials.size(); ++i) {
            const auto& info = metadata[i];
            if (!materials[i]) {
                entries.push_back({{"name", info.name}, {"grade", info.grade}, {"source", info.source},
                                   {"unsupportedReason", info.unsupportedReason}});
                continue;
            }
            const auto& material = *materials[i];
            const auto* plastic = material.getPlastic();
            Json entry = {
                {"name", info.name}, {"grade", info.grade}, {"source", info.source},
                {"density", material.getDensityConstant()},
                {"youngsModulus", material.Elastic().E()},
                {"poissonsRatio", material.Elastic().nu()},
                {"yieldStress0", material.yieldStress0},
                {"thermalCond", material.k_T}, {"thermalHeatCap", material.cp_T},
                {"thermalExp", material.exp_T},
                {"plastic_model", plastic ? plastic->getType() : NONE},
                {"strRange", material.strRange},
                {"strdotRange", {material.er_min, material.er_max}},
                {"tempRange", {material.T_min, material.T_max}}
            };
            if (plastic)
                entry["plastic_constants"] = plastic->getPlasticConstants();
            const auto damage = johnson_cook_damage_json::write(&material);
            if (!damage.is_null())
                entry["johnsonCookDamage"] = damage;
            if (material.tabulated_enabled) {
                entry["flowStressTable"] = {
                    {"strainGrid", material.tabulatedStrainGrid},
                    {"strainRateGrid", material.tabulatedRateGrid},
                    {"temperatureGrid", material.tabulatedTemperatureGrid},
                    {"stressValues", material.tabulatedStressValues}
                };
            }
            entries.push_back(std::move(entry));
        }

        std::ofstream file(filename);
        if (!file)
            return false;
        file << Json{{"Materials", std::move(entries)}}.dump(4);
        file.close();
        return static_cast<bool>(file);
    }

    bool loadFromJson(const std::string& filename, std::string* error = nullptr) {
        size_t row = 0;
        try {
            std::ifstream file(filename);
            if (!file)
                throw std::runtime_error("Could not open the catalog.");
            const auto root = Json::parse(file);
            const auto& entries = root.is_object() && root.contains("Materials") ? root.at("Materials") : root;
            if (!entries.is_array())
                throw std::runtime_error("Expected an array of materials.");

            std::vector<OwnedMaterial> loaded;
            std::vector<Material_*> view;
            std::vector<Metadata> descriptions;
            loaded.reserve(entries.size());
            view.reserve(entries.size());
            descriptions.reserve(entries.size());
            for (const auto& entry : entries) {
                ++row;
                if (!entry.is_object())
                    throw std::runtime_error("Expected a material object.");
                descriptions.push_back({entry.value("name", std::string{}),
                                        entry.value("grade", std::string{}),
                                        entry.value("source", std::string{}),
                                        entry.value("unsupportedReason", std::string{})});
                if (!descriptions.back().unsupportedReason.empty()) {
                    view.push_back(nullptr);
                    continue;
                }
                loaded.push_back(readMaterial(entry));
                view.push_back(loaded.back().get());
            }
            ownedMaterials.swap(loaded);
            materials.swap(view);
            metadata.swap(descriptions);
            if (error)
                error->clear();
            return true;
        } catch (const std::exception& failure) {
            if (error) {
                *error = row ? "Material " + std::to_string(row) + ": " : "";
                *error += failure.what();
            }
            return false;
        }
    }

private:
    static int readModel(const Json& entry) {
        if (!entry.contains("type"))
            return entry.value("plastic_model", static_cast<int>(NONE));
        const auto type = entry.at("type").get<std::string>();
        if (type == "Elastic") return NONE;
        if (type == "Bilinear") return BILINEAR;
        if (type == "Hollomon") return HOLLOMON;
        if (type == "JohnsonCook") return JOHNSON_COOK;
        if (type == "GMT") return _GMT_;
        if (type == "HenselSpittel1") return HENSEL_SPITTEL_1;
        if (type == "Tabulated") return TABULATED;
        throw std::runtime_error("Unknown material type: " + type);
    }

    static void readTable(const Json& table, Material_& material) {
        material.tabulatedStrainGrid = table.at("strainGrid").get<std::vector<double>>();
        material.tabulatedRateGrid = table.at("strainRateGrid").get<std::vector<double>>();
        material.tabulatedTemperatureGrid = table.at("temperatureGrid").get<std::vector<double>>();
        material.tabulatedStressValues = table.at("stressValues").get<std::vector<double>>();
        const auto validGrid = [](const auto& values) {
            return !values.empty() &&
                   std::all_of(values.begin(), values.end(), [](double value) { return std::isfinite(value); }) &&
                   std::adjacent_find(values.begin(), values.end(), std::greater_equal<double>{}) == values.end();
        };
        const auto& strain = material.tabulatedStrainGrid;
        const auto& rate = material.tabulatedRateGrid;
        const auto& temperature = material.tabulatedTemperatureGrid;
        const auto& stress = material.tabulatedStressValues;
        if (!validGrid(strain) || !validGrid(rate) || !validGrid(temperature) ||
            strain.front() < 0.0 || rate.front() <= 0.0 ||
            stress.size() % strain.size() != 0 ||
            (stress.size() / strain.size()) % rate.size() != 0 ||
            stress.size() / strain.size() / rate.size() != temperature.size() ||
            !std::all_of(stress.begin(), stress.end(), [](double value) { return std::isfinite(value) && value >= 0.0; }))
            throw std::runtime_error("Invalid flowStressTable grids or stress values.");
        material.tabulated_enabled = true;
    }

    static OwnedMaterial readMaterial(const Json& entry) {
        const int model = readModel(entry);
        const bool isHs = model == HENSEL_SPITTEL_1;
        const double young = entry.value("youngsModulus", 2.1e11);
        const double poisson = entry.value("poissonsRatio", 0.3);
        const double density = entry.contains("density0") ?
            entry.at("density0").get<double>() : entry.value("density", 1.0);
        if (young < 0.0 || poisson <= -1.0 || poisson >= 0.5 || density < 0.0 ||
            (entry.contains("density0") && (density == 0.0 || young == 0.0)))
            throw std::runtime_error("Invalid density, Young's modulus, or Poisson's ratio.");
        const Elastic_ elastic(young, poisson);
        OwnedMaterial material(new Material_(elastic));
        material->setDensityConstant(density);
        material->yieldStress0 = entry.value("yieldStress0", material->yieldStress0);
        material->k_T = entry.value("thermalCond", material->k_T);
        material->cp_T = entry.value("thermalHeatCap", material->cp_T);
        material->exp_T = entry.value("thermalExp", material->exp_T);
        if (entry.contains("johnsonCookDamage") && !johnson_cook_damage_json::readMaterial(entry, material.get()))
            throw std::runtime_error("Expected a johnsonCookDamage object.");

        std::string rangeError;
        std::pair<double, double> strain, rate, temperature;
        if (!hsjson::readPair(entry, "strRange", isHs ? 1e-8 : 0.0, isHs ? 1e10 : 0.65, isHs, strain, rangeError) ||
            !hsjson::readPair(entry, "strdotRange", isHs ? 1e-8 : 1e-3, isHs ? 1e10 : 1e1, isHs, rate, rangeError) ||
            !hsjson::readPair(entry, "tempRange", isHs ? -1e10 : 20.0, isHs ? 1e10 : 1000.0, false, temperature, rangeError))
            throw std::runtime_error(rangeError);
        material->e_min = strain.first;
        material->e_max = strain.second;
        material->strRange = {strain.first, strain.second};
        material->er_min = rate.first;
        material->er_max = rate.second;
        material->T_min = temperature.first;
        material->T_max = temperature.second;

        auto constants = entry.contains("const") ? entry.at("const").get<std::vector<double>>() :
            entry.value("plastic_constants", std::vector<double>{});
        const auto requireConstants = [&](size_t count) {
            if (constants.size() != count || !std::all_of(constants.begin(), constants.end(),
                [](double value) { return std::isfinite(value); }))
                throw std::runtime_error("Expected " + std::to_string(count) + " finite plastic constants.");
        };
        switch (model) {
            case NONE:
                break;
            case BILINEAR:
                requireConstants(2);
                material->m_plastic = new Bilinear(constants[0], constants[1]);
                break;
            case HOLLOMON:
                requireConstants(2);
                material->InitHollomon(elastic, material->yieldStress0, constants[0], constants[1]);
                material->m_plastic = new Hollomon(constants[0], constants[1]);
                break;
            case JOHNSON_COOK:
                requireConstants(7);
                if (constants[3] <= 0.0)
                    throw std::runtime_error("JohnsonCook requires a positive reference strain rate.");
                material->Init_JohnsonCook(elastic, material->yieldStress0, constants[0], constants[1],
                    constants[2], constants[3], constants[4], constants[5], constants[6]);
                material->m_plastic = new JohnsonCook(constants[0], constants[1], constants[2], constants[3],
                    constants[4], constants[5], constants[6], material->yieldStress0);
                break;
            case _GMT_:
                if (!entry.contains("const") && constants.size() == 6)
                    constants.insert(constants.begin() + 2, {0.0, 0.0});
                requireConstants(8);
                material->Init_GMT(elastic, constants[0], constants[1], constants[2], constants[3],
                    constants[4], constants[5], constants[6], constants[7], strain.first, strain.second,
                    rate.first, rate.second, temperature.first, temperature.second);
                material->m_plastic = new GMT(constants[0], constants[1], constants[2], constants[3],
                    constants[4], constants[5], constants[6], constants[7], strain.first, strain.second,
                    rate.first, rate.second, temperature.first, temperature.second);
                break;
            case HENSEL_SPITTEL_1:
                requireConstants(5);
                if (constants[0] <= 0.0)
                    throw std::runtime_error("HenselSpittel1 requires positive A.");
                material->Init_HenselSpittel1(elastic, constants[0], constants[1], constants[2], constants[3],
                    constants[4], strain.first, strain.second, rate.first, rate.second, temperature.first, temperature.second);
                material->m_plastic = new HenselSpittel1(constants[0], constants[1], constants[2], constants[3], constants[4]);
                break;
            case TABULATED:
                readTable(entry.at("flowStressTable"), *material);
                material->m_plastic = new Tabulated();
                break;
            default:
                throw std::runtime_error("Unknown plastic_model: " + std::to_string(model));
        }
        material->Material_model = model;
        material->m_isplastic = material->m_plastic != nullptr;
        return material;
    }

    std::vector<OwnedMaterial> ownedMaterials;
    std::vector<Material_*> materials;
    std::vector<Metadata> metadata;
    bool active_db = true;
};

#endif
