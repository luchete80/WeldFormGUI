// Material_Db.h
#ifndef _MATERIAL_DB_H_
#define _MATERIAL_DB_H_

#include "Material.h"
#include <vector>
#include <string>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include "io/HenselSpittelJson.h"
#include <cmath>
#include <utility>

using json = nlohmann::json;

class Material_Db {
private:
    std::vector<Material_*> materials;
    bool active_db = true;

public:
    Material_Db() {}

    void addMaterial(Material_*m) {
        materials.push_back(m);
    }

    bool isActive() const { return active_db; }
    void setActive(bool val) { active_db = val; }

    const std::vector<Material_*>& getAll() const { return materials; }

    // --- Guardar a JSON ---
    bool saveToJson(const std::string& filename) const {
        json j;
        j["Materials"] = json::array();

        for (auto& m : materials) {
            json jm;
            jm["density"] = m->getDensityConstant();
            if (m->Material_model == HENSEL_SPITTEL_1 && m->isPlastic() && m->getPlastic()) {
                jm["plastic_model"] = HENSEL_SPITTEL_1;
                jm["plastic_constants"] = std::vector<double>{m->hs_A,m->hs_m1,m->hs_m2,m->hs_m3,m->hs_m4};
                jm["strRange"] = {m->e_min,m->e_max}; jm["strdotRange"] = {m->er_min,m->er_max}; jm["tempRange"] = {m->T_min,m->T_max};
            }

            if (m->isPlastic() && m->getPlastic()) {
                jm["plastic_model"] = m->getPlastic()->getType();
                jm["plastic_constants"] = m->getPlastic()->getPlasticConstants();
            } else {
                jm["plastic_model"] = 0;
            }
            j["Materials"].push_back(jm);
        }

        std::ofstream f(filename);
        if (!f.is_open()) return false;
        f << j.dump(4);
        f.close();
        return true;
    }

    // --- Cargar desde JSON ---
    bool loadFromJson(const std::string& filename) {
        std::ifstream f(filename);
        if (!f.is_open()) return false;
        json j;
        f >> j;
        f.close();

        if (!j.contains("Materials")) return false;

        materials.clear();
        for (auto& jm : j["Materials"]) {
            Material_* m = new Material_();
            if (jm.contains("density"))
                m->setDensityConstant(jm["density"].get<double>());

            int model = jm.value("plastic_model", 0);
            if (model != 0) {
                Plastic_* p = nullptr;
                std::vector<double> c;
                try {
                if (jm.contains("plastic_constants"))
                    { if (!jm["plastic_constants"].is_array()) { delete m; return false; } c = jm["plastic_constants"].get<std::vector<double>>(); }

                switch (model) {
                    case HENSEL_SPITTEL_1:
                        if (c.size()!=5) { delete m; return false; }
                        for(double v:c) if(!std::isfinite(v)) { delete m; return false; }
                        if(c[0]<=0) { delete m; return false; }
                        { std::string error; std::pair<double,double> a,b,t;
                          if(!hsjson::readPair(jm,"strRange",1e-8,1e10,true,a,error)||!hsjson::readPair(jm,"strdotRange",1e-8,1e10,true,b,error)||!hsjson::readPair(jm,"tempRange",-1e10,1e10,false,t,error)){delete m;return false;}
                          m->Init_HenselSpittel1(m->Elastic(),c[0],c[1],c[2],c[3],c[4],a.first,a.second,b.first,b.second,t.first,t.second); }
                        p = new HenselSpittel1(c[0],c[1],c[2],c[3],c[4]); break;
                    case BILINEAR:
                        if (c.size() >= 2) p = new Bilinear(c[0], c[1]);
                        break;
                    case HOLLOMON:
                        if (c.size() >= 2) p = new Hollomon(c[0], c[1]);
                        break;
                    case _GMT_:
                        if (c.size() >= 6)
                            p = new GMT(c[0], c[1], 0, 0, c[2], c[3], c[4], c[5]);
                        break;
                    case JOHNSON_COOK:
                        p = new JohnsonCook();
                        break;
                }
                if (p) {
                    m->m_plastic = p;
                    m->m_isplastic = true;
                }
                } catch (...) { delete m; return false; }
            }
            materials.push_back(m);
        }
        return true;
    }
};

#endif

