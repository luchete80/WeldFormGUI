#ifndef _MATERIAL_DIALOG_H_
#define _MATERIAL_DIALOG_H_


#include "Material.h"
#include "Dialog.h"
#include "Material_Db.h"

#include <array>

//SAME DIALOG FROM CREATE AND EDIT MATERIAL
// IS BASICALLY THE SAME 
struct MaterialDialog:
public Dialog{
  struct TabulatedRow {
    double strain = 0.0;
    double strain_rate = 1.0e-3;
    double temperature = 20.0;
    double stress = 0.0;
  };
  
  bool m_initiated = false; /// FOR FIRST CREATED
  
  //void    AddLog(const char* fmt, ...);
  double m_density_const; //TODO; CHANGE TO VECTOR (TEMP FUNCTION)
  double m_elastic_const;
  double m_poisson_const;
  
  bool cancel_action;
  bool create_material;
  int m_selected_model; //PLASTIC
  
  Plastic_ *m_pl = nullptr;
  void InitFromMaterial(const Material_* mat);
  
  //// TO EDIT INTENALLY WHEN OPEN
  double bilinear_sy0;
  double bilinear_Et;

  double hollomon_K;
  double hollomon_n;
  double m_k_T, m_cp_T;
  bool m_thermal_coupling = false;
  double m_yield_stress0;
  double m_strain_range_min;
  double m_strain_range_max;
  double m_strain_rate_range_min;
  double m_strain_rate_range_max;
  double m_temperature_range_min;
  double m_temperature_range_max;
  double m_plot_temperature;
  double m_plot_strain;

  double jc_B, jc_n, jc_C, jc_eps0, jc_m, jc_Tm, jc_Tt;
  double gmt_C1, gmt_C2;
  double gmt_n1, gmt_n2, gmt_m1, gmt_m2, gmt_I1, gmt_I2;
  double hs_A = 1.0, hs_m1 = 0.0, hs_m2 = 0.0, hs_m3 = 0.0, hs_m4 = 0.0;
  std::string m_hs_validation_error;
  std::array<char, 256> m_catalog_filter = {};
  std::string m_catalog_filename;
  std::string m_catalog_error;
  int m_catalog_selection = -1;
  bool m_catalog_material_applied = false;
  bool m_catalog_damage_configured = false;
  double m_catalog_thermal_expansion = 0.0;
  std::array<char, 512> m_tabulated_csv_path = {};
  std::string m_tabulated_csv_error;
  bool m_tabulated_export_csv_reference = false;
  std::vector<double> m_tabulated_strain_grid;
  std::vector<double> m_tabulated_rate_grid;
  std::vector<double> m_tabulated_temperature_grid;
  std::vector<double> m_tabulated_stress_values;
  std::vector<TabulatedRow> m_tabulated_rows;
  bool m_tabulated_rows_dirty = false;
  bool m_jc_damage_enabled = false, m_jc_damage_coupled = false;
  std::string m_jc_damage_validation_error;
  double m_jc_damage_D1 = 0.0, m_jc_damage_D2 = 0.0, m_jc_damage_D3 = 0.0;
  double m_jc_damage_D4 = 0.0, m_jc_damage_D5 = 0.0;
  double m_jc_damage_reference_rate = 1.0, m_jc_damage_transition_temperature = 0.0;
  double m_jc_damage_melting_temperature = 1.0;
  double m_jc_damage_weakening_exponent = 2.0, m_jc_damage_exponent = 1.0;

  std::vector<double> m_pl_const;
  GMT m_gmt;
  
  Material_ *m_temp_mat = nullptr;  // material temporal
  
  const bool & isMaterialCreated()const{return create_material;}
  void   Draw(const char* title, bool* p_open = NULL, Material_* mat = NULL,Material_Db *mat_db = nullptr);  
};


//Returns true if NEW material is created or if changes are saved, if no
//if no material is created, pointer is null
Material_ ShowCreateMaterialDialog(bool* p_open, MaterialDialog *, bool* ret, Material_Db * = nullptr);
bool ShowEditMaterialDialog(bool* p_open, MaterialDialog *, Material_ *, Material_Db *);


#endif
