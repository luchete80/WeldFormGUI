
#include "JohnsonCookDamageJson.h"
#include "ModelWriter.h"
#include "Model.h"
#include "Part.h"
#include <iostream>
#include <fstream>
#include <iomanip> //setw
#include <filesystem>
#include <system_error>
#include <cmath>
#include <algorithm>
#include "Material.h"
#include "Section.h"
#include "Geom.h"
#include "Node.h"

#include <nlohmann/json.hpp>
#include "json_io.h"
#include "BoundaryCondition.h"
#include "InitialCondition.h"
#include "Step.h"
#include "InitialStateMaterialPolicy.h"
#include "InitialStateHistoryJson.h"
#include "ExportGeneration.h"

using json = nlohmann::json;

namespace {
std::string persistedImplicitSolverType(const Step* step)
{
  if (step == nullptr)
    return "picard";
  if (step->m_implicitFormulation == ImplicitFormulation::J2Elastoplastic)
    return "j2";
  return step->m_implicitType;
}
}

ModelWriter::ModelWriter(Model& model) : m_model(model) {}


//~ void to_json(json& j, const Vec3& v) {
    //~ j = json{v.x, v.y, v.z};
//~ }


bool ModelWriter::writeToFile(std::string fname){
  using std::cout;
  using std::endl;

  namespace fs = std::filesystem;
  const ContactProperties& thermalContact = m_model.contactProps();
  if (!std::isfinite(thermalContact.heatCondCoeff) || thermalContact.heatCondCoeff < 0.0) {
    std::cerr << "ERROR: surface heat conductance h must be finite and nonnegative (W/(m² K))." << std::endl;
    return false;
  }
  if (!std::isfinite(thermalContact.dieTemp)) {
    std::cerr << "ERROR: constant tool temperature must be finite (°C)." << std::endl;
    return false;
  }
  for (int i = 0; i < m_model.getICCount(); ++i) {
    InitialCondition* ic = m_model.getIC(i);
    if (ic != nullptr && ic->getType() == TempIC && !std::isfinite(ic->getValueX())) {
      std::cerr << "ERROR: initial temperature " << i << " must be finite (°C)." << std::endl;
      return false;
    }
  }
  if (!isContactActivationRampConfigurationValid(m_model.contactProps())) {
    std::cerr << "ERROR: contactActivationRampWidth must be finite and greater than zero when contactActivationRamp is enabled." << std::endl;
    return false;
  }
  for (int bcIndex = 0; bcIndex < m_model.getBCCount(); ++bcIndex) {
    const BoundaryCondition* bc = m_model.getBC(bcIndex);
    if (bc == nullptr || !bc->hasAngularMotion())
      continue;
    std::string angularError;
    if (!bc->isAngularMotionValid(&angularError)) {
      std::cerr << "ERROR: cannot save angular BC for target " << bc->getTargetId()
                << ": " << angularError << "." << std::endl;
      return false;
    }
  }
  json m_json;

  std::map<int, json> initialStateByPartId;
  try {
    for (int partIndex = 0; partIndex < m_model.getPartCount(); ++partIndex) {
      Part* part = m_model.getPart(partIndex);
      if (part == nullptr || part->getMesh() == nullptr) continue;
      Mesh* mesh = part->getMesh();
      const auto& provenance = mesh->getInitialStateProvenance();
      if (mesh->hasInitialPlasticStrainHistory() ||
          (provenance && provenance->importedFromVtk)) {
        initialStateByPartId.emplace(part->getId(), SerializeInitialStateMesh(*mesh));
      }
    }
  } catch (const std::exception& error) {
    std::cerr << "ERROR: cannot persist initial-state mesh data: " << error.what() << std::endl;
    return false;
  }
  
  //json j;
	//i >> j;

/*
	nlohmann::json m_config 		= j["Configuration"];
	nlohmann::json material 	= j["Materials"];
	nlohmann::json domblock 	= j["DomainBlocks"];
	nlohmann::json domzones 	= j["DomainZones"];
	nlohmann::json amplitudes 	= j["Amplitudes"];
	nlohmann::json rigbodies 		= j["RigidBodies"];
  nlohmann::json contact_ 		= j["Contact"];
	nlohmann::json bcs 			= j["BoundaryConditions"];
	nlohmann::json ics 			= j["InitialConditions"];
*/
  std::string filename = m_model.getName();
  const std::string resourceStem = fs::path(filename).stem().string();
  fs::path json_path(fname);
  fs::path json_dir = json_path.has_parent_path() ? json_path.parent_path() : fs::path(".");
  ExportGenerationDirectory generation;
  std::string generationError;
  if (!generation.create(json_dir, resourceStem, &generationError)) {
    std::cerr << "ERROR: " << generationError << std::endl;
    return false;
  }
  std::vector<std::pair<Part*, std::string>> pendingMeshSourceUpdates;
  if (!m_model.getHasName()) cout << "Not has name!"<<endl;
  std::cout << "Writing to file: " << filename << std::endl;

  //cout << "Exporting Model "<< <<"to json "<<endl;

/*  
  ostringstream oss;
  
  oss << "\"Configuration\":{ \" "            <<endl<<
           "  \"particleRadius\": 0.001,"       <<endl<<      //
           "  \"hFactor\": 1.2,\""              <<endl<<
           "  \"cflMethod\": 1, "               <<endl<< 
           "  \"cflFactor\": 0.4,"              <<endl<<
           "  \"sumType\": \"Nishimura\","      <<endl<<
           "  \"autoTS\": [false,false,false]," <<endl<<
           "  \"simTime\": 5.0e-7,"             <<endl<<
           "  \"artifViscAlpha\": 1.0,"         <<endl<<
           "  \"outTime\": 1.94e-7 "            <<endl<<
           "},"                                 <<endl;
  
  //Can be maintained a Domain Block??
  oss << "\"Materials\":"                        <<endl<< 
         "[{"                                    <<endl<<
         "}],"                                   <<endl;

  oss << "\"DomainBlocks\":"                     <<endl<< 
         "[{"                                    <<endl<<
         "}],"                                   <<endl;

  //Loop trough sets
  oss << "\"DomainZones\":"                      <<endl<< 
         "[{"                                    <<endl<<
         "}],"                                   <<endl;  
  
  oss << "\"Amplitudes\":"                      <<endl<< 
         "[{"                                    <<endl<<
         "}],"                                   <<endl;  
    
  oss << "\"BoundaryConditions\":"               <<endl<< 
         "[{"                                    <<endl<<
         "}],"                                   <<endl;  
  
  oss << "}"                                   <<endl;    

	of << oss.str();
*/  
  cout << "Saving model/s"<<endl;
  
  m_json["Configuration"]["modelType"] = "SPH";
  m_json["Configuration"]["solver"]    = "WeldForm";
  switch (m_model.getAnalysisType()) {
    case PlaneStress2D:
      m_json["Configuration"]["analysisType"] = "PlaneStress2D";
      break;
    case PlaneStrain2D:
      m_json["Configuration"]["analysisType"] = "PlaneStrain2D";
      break;
    case Axisymmetric2D:
      m_json["Configuration"]["analysisType"] = "Axisymmetric2D";
      break;
    case Solid3D:
    default:
      m_json["Configuration"]["analysisType"] = "Solid3D";
      break;
  }
  m_json["Configuration"]["twoDMeshGenerator"] =
    (m_model.getTwoDMeshGenerator() == MeshGeneratorGmsh) ? "gmsh" : "mesh-adapt";
  
  if (m_model.m_thermal_coupling)
    m_json["Configuration"]["thermal"] = true; 
  m_json["Configuration"]["plHeatFrac"] = m_model.getPlasticHeatFraction();

  m_json["Contact"] = json::array();
  m_json["Contact"].push_back({
    {"contactNormalMode", m_model.contactProps().unilateralContact ? "unilateral" : "legacy"},
    {"auto", m_model.contactProps().autoPenalty},
    {"autoFactor", m_model.contactProps().autoFactor},
    {"contactActivationRamp", m_model.contactProps().contactActivationRamp},
    {"contactActivationRampWidth", m_model.contactProps().contactActivationRampWidth},
    {"diagnosticLevel", m_model.contactProps().diagnosticLevel},
    {"unilateralDiagnosticLevel", m_model.contactProps().unilateralDiagnosticLevel},
    {"unilateralDiagnosticTrackedPoints", m_model.contactProps().unilateralDiagnosticTrackedPoints},
    {"frictionModel", m_model.contactProps().frictionModel},
    {"fricCoeffStatic", m_model.contactProps().fricCoeffStatic},
    {"fricCoeffDynamic", m_model.contactProps().fricCoeffDynamic},
    {"frictionRegularizationVelocity", m_model.contactProps().frictionRegularizationVelocity},
    {"gapPenaltyScale", m_model.contactProps().gapPenaltyScale},
    {"heatCondCoeff", m_model.contactProps().heatCondCoeff},
    {"heatConductance", m_model.contactProps().heatConductance},
    {"dieTemp", m_model.contactProps().dieTemp},
    {"maxAccel", m_model.contactProps().maxAccel},
    {"maxPenetRatio", m_model.contactProps().maxPenetRatio},
    {"penaltyFactor", m_model.contactProps().penaltyFactor},
    {"useGapPenalty", m_model.contactProps().useGapPenalty}
  });
  if (m_model.contactProps().frictionModel == "coulomb" ||
      m_model.contactProps().frictionModel == "coulomb_tresca")
    m_json["Contact"][0]["coulombCoefficient"] = m_model.contactProps().coulombCoefficient;
  
  //SHOULD BE AT SPH
  //m_json["Configuration"]["hFactor"] = 1.2;
  m_json["Configuration"]["SPH"]["hFactor"] = 1.2;
  
  if (m_model.getMaterialCount()>0){
    cout << "Writing materials .."<<endl;
    m_json["Materials"]["density0"]      = m_model.getMaterial(0)->getDensityConstant();  
    m_json["Materials"]["poissonsRatio"] = m_model.getMaterial(0)->Elastic().nu();  
    m_json["Materials"]["youngsModulus"] = m_model.getMaterial(0)->Elastic().E();  
    m_json["Materials"]["yieldStress0"] = m_model.getMaterial(0)->yieldStress0;
    if (m_model.getMaterial(0)->strRange.size() >= 2)
      m_json["Materials"]["strRange"] = {m_model.getMaterial(0)->strRange[0], m_model.getMaterial(0)->strRange[1]};
    const auto damageJson = johnson_cook_damage_json::write(m_model.getMaterial(0));
    if (!damageJson.is_null()) m_json["Materials"]["johnsonCookDamage"] = damageJson;
    if (m_model.m_thermal_coupling){
      m_json["Materials"]["thermalCond"] = m_model.getMaterial(0)->k_T;  
      m_json["Materials"]["thermalHeatCap"] = m_model.getMaterial(0)->cp_T;        
    }
    
    cout << "Done."<<endl;
  }

  if (m_model.getSectionCount() > 0) {
    m_json["Sections"] = json::array();
    for (int i = 0; i < m_model.getSectionCount(); ++i) {
      Section* section = m_model.getSection(i);
      if (section == nullptr) {
        continue;
      }

      json jsection;
      jsection["id"] = section->getId();
      jsection["name"] = section->getName();
      jsection["materialIndex"] = section->getMaterialIndex();
      jsection["intendedElementType"] = section->getIntendedElementType();
      jsection["thickness"] = section->getThickness();
      m_json["Sections"].push_back(jsection);
    }
  }


  cout << "Loop thorough " <<m_model.getPartCount()<<" parts..."<<endl;
  int i = 0;
  for (std::vector<Part*>::iterator it = m_model.m_part.begin(); it != m_model.m_part.end(); ++it){
   Part* part = *it;

      json jpart;
      jpart["id"] = part->getId();

      //if (!part->getName().empty())
          jpart["name"] = part->getName();
      jpart["sectionId"] = part->getSectionId();
      //else
      //    jpart["name"] = "Part_" + std::to_string(part->getId());
          
      //~ jpart["name"] = part->getName();
      //~ jpart["material"] = part->getMaterialName();

      //~ // Mesh
      //~ jpart["mesh"] = json::object();
      //~ jpart["mesh"]["nodes"] = json::array();
      //~ for (auto& node : part->getNodes()) {
          //~ jpart["mesh"]["nodes"].push_back({node.x, node.y, node.z});
      //~ }
      if (part->getMesh() != nullptr){
      //~ jpart["mesh"]["elements"] = json::array();
      //~ for (auto& elem : part->getElements()) {
          //~ json jelem;
          //~ jelem["id"] = elem.id;
          //~ jelem["type"] = elem.type;
          //~ jelem["connectivity"] = elem.connectivity; // suponiendo que es vector<int>
          //~ jpart["mesh"]["elements"].push_back(jelem);
      //~ }
    }
      if (part->getType() == Rigid){
        jpart["isRigid"] = true;
        jpart["flipNormals"] = part->getFlipNormals();
        if (!part->getNormalOrientation().empty())
          jpart["normalOrientation"] = part->getNormalOrientation();
        jpart["orientPoint"] = writeVector(part->getOrientPoint());
        cout << "Part "<<i << " is rigid"<<endl;
      } else {
        jpart["isRigid"] = false;
        
        }
      
      //~ else 
        //~ jpart["isRigid"] = false;
      //~ // Geometry (si existe)
      if (part->isGeom()) {
          const std::string step_filename =
              resourceStem + "_part_" + std::to_string(part->getId()) + ".step";
          fs::path geom_path = generation.path() / step_filename;

          const std::string previousGeomPath = part->getGeom()->getName();
          bool exportedStep = false;
          try {
            part->getGeom()->setFileName(geom_path.string());
            exportedStep = part->getGeom()->ExportSTEP();
          } catch (const std::exception& error) {
            part->getGeom()->setFileName(previousGeomPath);
            std::cerr << "ERROR: geometry STEP export threw: " << error.what() << std::endl;
            return false;
          } catch (...) {
            part->getGeom()->setFileName(previousGeomPath);
            std::cerr << "ERROR: geometry STEP export failed with an unknown exception." << std::endl;
            return false;
          }
          part->getGeom()->setFileName(previousGeomPath);
          std::error_code stepError;
          if (!exportedStep || !fs::is_regular_file(geom_path, stepError) || stepError ||
              fs::file_size(geom_path, stepError) == 0 || stepError) {
            std::cerr << "ERROR: failed to export geometry STEP: " << geom_path << std::endl;
            return false;
          }

          cout << "Part has geom"<<endl;
          std::string relativeGeomPath;
          if (!ExportGenerationRelativePath(geom_path, json_path, relativeGeomPath, &generationError)) {
            std::cerr << "ERROR: " << generationError << std::endl;
            return false;
          }
          jpart["geometry"]["source"] = relativeGeomPath;
          jpart["geometry"]["origin"] = writeVector(part->getGeom()->getOrigin());
          //jpart["geometry"]["representation"] = "BRep";
          //~ jpart["geometry"]["bounding_box"] = {
              //~ {part->getBBoxMinX(), part->getBBoxMinY(), part->getBBoxMinZ()},
              //~ {part->getBBoxMaxX(), part->getBBoxMaxY(), part->getBBoxMaxZ()}
          //~ };

      } 
      if (part->getMesh() != nullptr) {
        cout << "Part "<<i << " is meshed."<<endl;
        const bool use_bdf_mesh = true;
        const std::string meshname =
            resourceStem + "_part_" + std::to_string(part->getId()) + ".bdf";
        fs::path mesh_path = generation.path() / meshname;
        std::string relativeMeshPath;
        if (!ExportGenerationRelativePath(mesh_path, json_path, relativeMeshPath, &generationError)) {
          std::cerr << "ERROR: " << generationError << std::endl;
          return false;
        }
        jpart["mesh"]["source"] = relativeMeshPath;
        const auto state = initialStateByPartId.find(part->getId());
        if (state != initialStateByPartId.end())
          jpart["mesh"]["initialState"] = state->second;

        cout << "Exporting current mesh to Nastran..."<<endl;
        if (!part->getMesh()->exportToNASTRAN(
                mesh_path.string(), MeshNastranExportPurpose::ProjectSnapshot)) {
          std::cerr << "ERROR: failed to export project mesh snapshot: " << mesh_path << std::endl;
          return false;
        }
        pendingMeshSourceUpdates.emplace_back(part, mesh_path.string());

        if (m_model.getPrevName()!=m_model.getName()){
         std::string kname = (generation.path() /
             (resourceStem+"_part_" + std::to_string(i) + ".k")).string();
            cout << "Exporting to LSDyna..."<<endl;
            if (!part->getMesh()->exportToLSDYNA(kname)) {
              std::cerr << "ERROR: failed to export LSDYNA generation resource: " << kname << std::endl;
              return false;
            }
        
        }// IF NAME CHANGED
      } else {
          cout << "Part "<<i << " is not meshed."<<endl;
      }

      m_json["model"]["parts"].push_back(jpart);
      
      i++;
    
  }//PART

  int totalNodeSets = 0;
  for (int partIndex = 0; partIndex < m_model.getPartCount(); ++partIndex) {
    Part* part = m_model.getPart(partIndex);
    if (part == nullptr || part->getMesh() == nullptr) {
      continue;
    }

    Mesh* mesh = part->getMesh();
    for (int setIndex = 0; setIndex < mesh->getNodeSetCount(); ++setIndex) {
      const NodeSet& nodeSet = mesh->getNodeSet(setIndex);

      json jset;
      jset["id"] = nodeSet.getId();
      jset["label"] = nodeSet.getLabel();
      jset["partId"] = part->getId();
      jset["nodeIds"] = json::array();

      for (int nodeIndex = 0; nodeIndex < nodeSet.getItemCount(); ++nodeIndex) {
        const Node* node = nodeSet.getItem(nodeIndex);
        if (node != nullptr) {
          jset["nodeIds"].push_back(node->getId());
        }
      }

      m_json["NodeSets"].push_back(jset);
      totalNodeSets++;
    }
  }

  if (totalNodeSets > 0) {
    std::cout << "Done writing " << totalNodeSets << " node sets." << std::endl;
  }

  int totalElementSets = 0;
  for (int partIndex = 0; partIndex < m_model.getPartCount(); ++partIndex) {
    Part* part = m_model.getPart(partIndex);
    if (part == nullptr || part->getMesh() == nullptr) {
      continue;
    }

    Mesh* mesh = part->getMesh();
    for (int setIndex = 0; setIndex < mesh->getElementSetCount(); ++setIndex) {
      const ElementSet& elementSet = mesh->getElementSet(setIndex);

      json jset;
      jset["id"] = elementSet.getId();
      jset["label"] = elementSet.getLabel();
      jset["partId"] = part->getId();
      jset["elementIds"] = json::array();

      for (int elementIndex = 0; elementIndex < elementSet.getItemCount(); ++elementIndex) {
        const Element* element = elementSet.getItem(elementIndex);
        if (element != nullptr) {
          jset["elementIds"].push_back(element->getId());
        }
      }

      m_json["ElementSets"].push_back(jset);
      totalElementSets++;
    }
  }

  if (totalElementSets > 0) {
    std::cout << "Done writing " << totalElementSets << " element sets." << std::endl;
  }

  int totalFaceSets = 0;
  for (int partIndex = 0; partIndex < m_model.getPartCount(); ++partIndex) {
    Part* part = m_model.getPart(partIndex);
    if (part == nullptr || part->getMesh() == nullptr) {
      continue;
    }

    Mesh* mesh = part->getMesh();
    for (int setIndex = 0; setIndex < mesh->getFaceSetCount(); ++setIndex) {
      const FaceSet& faceSet = mesh->getFaceSet(setIndex);

      json jset;
      jset["id"] = faceSet.getId();
      jset["label"] = faceSet.getLabel();
      jset["partId"] = part->getId();
      jset["faces"] = json::array();

      for (int faceIndex = 0; faceIndex < faceSet.getItemCount(); ++faceIndex) {
        const Face* face = faceSet.getItem(faceIndex);
        if (face == nullptr) {
          continue;
        }

        json jface;
        jface["id"] = face->getId();
        jface["ownerElementId"] = face->getOwnerElementId();
        jface["localFaceIndex"] = face->getLocalFaceIndex();
        jface["nodeIds"] = json::array();
        for (int nodeIndex = 0; nodeIndex < face->getNodeCount(); ++nodeIndex) {
          jface["nodeIds"].push_back(face->getNodeId(nodeIndex));
        }
        jset["faces"].push_back(jface);
      }

      m_json["FaceSets"].push_back(jset);
      totalFaceSets++;
    }
  }

  if (totalFaceSets > 0) {
    std::cout << "Done writing " << totalFaceSets << " face sets." << std::endl;
  }


  if (m_model.getMaterialCount()>0){
    
    if (m_model.getMaterial(0)!= nullptr){
    
    m_json["Materials"]["density0"]     = m_model.getMaterial(0)->getDensityConstant();  
    m_json["Materials"]["youngsModulus"]= m_model.getMaterial(0)->Elastic().E();  
    m_json["Materials"]["poissonsRatio"]= m_model.getMaterial(0)->Elastic().nu();  
    m_json["Materials"]["yieldStress0"] = m_model.getMaterial(0)->yieldStress0;
    if (m_model.getMaterial(0)->strRange.size() >= 2)
      m_json["Materials"]["strRange"] = {m_model.getMaterial(0)->strRange[0], m_model.getMaterial(0)->strRange[1]};
    
    const auto damageJson = johnson_cook_damage_json::write(m_model.getMaterial(0));
    if (!damageJson.is_null()) m_json["Materials"]["johnsonCookDamage"] = damageJson;
    cout << "Checking plastic "<<endl;
    if (m_model.getMaterial(0)->tabulated_enabled) {
      cout << "Tabulated" << endl;
      m_json["Materials"]["type"] = "Tabulated";
      m_json["Materials"]["strdotRange"] = {m_model.getMaterial(0)->er_min, m_model.getMaterial(0)->er_max};
      m_json["Materials"]["tempRange"] = {m_model.getMaterial(0)->T_min, m_model.getMaterial(0)->T_max};
      if (m_model.getMaterial(0)->tabulated_export_csv_reference && !m_model.getMaterial(0)->tableCsvPath.empty()) {
        m_json["Materials"]["flowStressCsv"] = m_model.getMaterial(0)->tableCsvPath;
      } else {
        m_json["Materials"]["flowStressTable"]["strainGrid"] = m_model.getMaterial(0)->tabulatedStrainGrid;
        m_json["Materials"]["flowStressTable"]["strainRateGrid"] = m_model.getMaterial(0)->tabulatedRateGrid;
        m_json["Materials"]["flowStressTable"]["temperatureGrid"] = m_model.getMaterial(0)->tabulatedTemperatureGrid;
        m_json["Materials"]["flowStressTable"]["stressValues"] = m_model.getMaterial(0)->tabulatedStressValues;
      }
    } else if (!m_model.getMaterial(0)->isPlastic()) {
      cout << "Elastic"<<endl;
      m_json["Materials"]["type"] = "Elastic";     
    } else {
      std::vector<double> plasticConst;
      if (m_model.getMaterial(0)->m_plastic){
        switch ( m_model.getMaterial(0)->m_plastic->Material_model ) {
          case BILINEAR:
            cout << "Bilinear"<<endl;
            m_json["Materials"]["type"]= "Bilinear";
            break;
          case JOHNSON_COOK:
            cout << "JohnsonCook"<<endl;
            m_json["Materials"]["type"]= "JohnsonCook";
            break;
          case _GMT_: 
            cout << "GMT"<<endl;
            m_json["Materials"]["type"]= "GMT";  
            m_json["Materials"]["strdotRange"] = {m_model.getMaterial(0)->er_min, m_model.getMaterial(0)->er_max};
            m_json["Materials"]["tempRange"] = {m_model.getMaterial(0)->T_min, m_model.getMaterial(0)->T_max};
            
            break;
          case HOLLOMON:
            cout << "Hollomon"<<endl;
            m_json["Materials"]["type"]= "Hollomon";  

                      
            break;
          case TABULATED:
            cout << "Tabulated" << endl;
            m_json["Materials"]["type"] = "Tabulated";
            m_json["Materials"]["strdotRange"] = {m_model.getMaterial(0)->er_min, m_model.getMaterial(0)->er_max};
            m_json["Materials"]["tempRange"] = {m_model.getMaterial(0)->T_min, m_model.getMaterial(0)->T_max};
            if (m_model.getMaterial(0)->tabulated_enabled) {
              if (m_model.getMaterial(0)->tabulated_export_csv_reference && !m_model.getMaterial(0)->tableCsvPath.empty()) {
                m_json["Materials"]["flowStressCsv"] = m_model.getMaterial(0)->tableCsvPath;
              } else {
                m_json["Materials"]["flowStressTable"]["strainGrid"] = m_model.getMaterial(0)->tabulatedStrainGrid;
                m_json["Materials"]["flowStressTable"]["strainRateGrid"] = m_model.getMaterial(0)->tabulatedRateGrid;
                m_json["Materials"]["flowStressTable"]["temperatureGrid"] = m_model.getMaterial(0)->tabulatedTemperatureGrid;
                m_json["Materials"]["flowStressTable"]["stressValues"] = m_model.getMaterial(0)->tabulatedStressValues;
              }
            }
            break;
          case HENSEL_SPITTEL_1:
            m_json["Materials"]["type"] = "HenselSpittel1";
            m_json["Materials"]["strdotRange"] = {m_model.getMaterial(0)->er_min, m_model.getMaterial(0)->er_max};
            m_json["Materials"]["tempRange"] = {m_model.getMaterial(0)->T_min, m_model.getMaterial(0)->T_max};
            break;
          default:
            break;
        }//Switch material model
        plasticConst = m_model.getMaterial(0)->m_plastic->getPlasticConstants(); //K,n
      } else {
          cout << "ERROR: No plastic present."<<endl;
      }
      if (plasticConst.size()>0)
        m_json["Materials"]["const"] = plasticConst;  // esto crea un array JSON automáticamente
      else if (m_model.getMaterial(0)->m_plastic->Material_model != TABULATED)
        cout << "ERROR: No plastic constants present."<<endl;
    }//PLASTIC
    
    }//if not nullptr
    cout << "Done."<<endl;
  }// MATERIALS

  if (m_json.contains("Materials") && m_json["Materials"].is_object() &&
      m_json["Materials"].contains("flowStressCsv")) {
    std::string relativeCsv;
    if (!PackageExternalCsv(m_json["Materials"]["flowStressCsv"].get<std::string>(), 0,
                            generation.path(), json_path, relativeCsv, &generationError)) {
      std::cerr << "ERROR: " << generationError << std::endl;
      return false;
    }
    m_json["Materials"]["flowStressCsv"] = relativeCsv;
  }

  if (m_model.getStepCount() > 0) {
    m_json["Steps"] = json::array();
    for (int i = 0; i < m_model.getStepCount(); ++i) {
      Step *step = m_model.getStep(i);
      if (!step)
        continue;

      json jstep;
      jstep["id"] = step->getId();
      jstep["name"] = step->getName();
      jstep["type"] = step->isImplicit() ? "Implicit" : "Explicit";
      jstep["nproc"] = std::max(1, step->m_nproc);
      jstep["implicit"]["linearSolver"] = step->m_linearSolver;
      jstep["implicit"]["linearSolverStartSteps"] =
          std::max(0, step->m_linearSolverStartSteps);
      jstep["cflFactor"] = step->m_cflFactor;
      jstep["autoTS"] = {step->m_autoTS[0], step->m_autoTS[1], step->m_autoTS[2]};
      jstep["kernelGradCorr"] = step->m_kernelGradCorr;
      jstep["simTime"] = step->m_simTime;
      jstep["artifViscAlpha"] = step->m_artifViscAlpha;
      jstep["artifViscBeta"] = step->m_artifViscBeta;
      jstep["stabilization"] = {
        {"alpha_free", step->m_stabAlphaFree},
        {"alpha_contact", step->m_stabAlphaContact},
        {"hg_coeff_free", step->m_stabHgCoeffFree},
        {"hg_coeff_contact", step->m_stabHgCoeffContact},
        {"av_coeff_div", step->m_stabAvCoeffDiv},
        {"av_coeff_bulk", step->m_stabAvCoeffBulk},
        {"log_factor", step->m_stabLogFactor},
        {"pspg_scale", step->m_stabPspgScale},
        {"p_pspg_bulkfac", step->m_stabPspgBulkFactor},
        {"J_min", step->m_stabJMin},
        {"hg_visc", step->m_stabHgVisc},
        {"hg_stiff", step->m_stabHgStiff}
      };
      jstep["outTime"] = step->m_outTime;
      jstep["fixedTS"] = step->m_fixedTS;
      jstep["axiSymmVol"] = step->m_axiSymmVol;
      jstep["elemLengthFraction"] = step->m_elemLengthFraction;
      jstep["implicit"]["formulation"] = implicitFormulationToConfigString(step->m_implicitFormulation);
      jstep["implicit"]["profilingEnabled"] = step->m_implicitProfilingEnabled;
      if (step->m_implicitFullSymmetryOutput)
        jstep["implicit"]["symmetryOutput"] = "full";
      jstep["implicit"]["type"] = persistedImplicitSolverType(step);
      jstep["implicit"]["velTol"] = step->m_velTol;
      if (m_model.getAnalysisType() == Solid3D)
        jstep["implicit"]["bubbleVelTol"] = step->m_bubbleVelTol;
      jstep["implicit"]["pressTol"] = step->m_pressTol;
      jstep["implicit"]["pressureJumpStabilization"] = step->m_pressureJumpStabilization;
      jstep["implicit"]["pressureJumpCoefficient"] = step->m_pressureJumpCoefficient;
      jstep["implicit"]["forceTol"] = step->m_forceTol;
      jstep["implicit"]["divTol"] = step->m_divTol;
      jstep["implicit"]["omegaV"] = step->m_omegaV;
      jstep["implicit"]["omegaP"] = step->m_omegaP;
      jstep["implicit"]["maxIter"] = step->m_maxIter;
      jstep["implicit"]["timeStepGrowthFactor"] = step->m_timeStepGrowthFactor;
      jstep["implicit"]["initialTimeStep"] = step->m_initialTimeStep;
      jstep["implicit"]["maxStepRetries"] = step->m_maxStepRetries;
      jstep["implicit"]["nonConvergenceCutbackFactor"] = step->m_nonConvergenceCutbackFactor;
      jstep["implicit"]["useSprings"] = step->m_useWeakSprings;
      jstep["implicit"]["springFactor"] = step->m_springFactor;
      jstep["implicit"]["springStiffness"] = step->m_springStiffness;
      jstep["implicit"]["springMode"] = step->m_springMode;
      jstep["implicit"]["rigidModeStabilization"] = step->m_rigidModeStabilization;
      jstep["implicit"]["rigidModeStabilizationFactor"] = step->m_rigidModeStabilizationFactor;
      jstep["implicit"]["rigidModeContactFade"] = step->m_rigidModeContactFade;
      jstep["implicit"]["rigidModeContactFadeScale"] = step->m_rigidModeContactFadeScale;
      jstep["implicit"]["adaptiveDtLimiter"] = step->m_adaptiveDtLimiter;
      jstep["implicit"]["adaptiveDtMin"] = step->m_adaptiveDtMin;
      jstep["implicit"]["maxNodalDisplacementPerStep"] = step->m_maxNodalDisplacementPerStep;
      jstep["implicit"]["maxEffectiveStrainIncrementPerStep"] = step->m_maxEffectiveStrainIncrementPerStep;
      jstep["implicit"]["picardUseFixedPointResidual"] = step->m_picardUseFixedPointResidual;
      jstep["implicit"]["unilateralActiveSetDamping"] = step->m_unilateralActiveSetDamping;
      jstep["implicit"]["picardStagnationEnabled"] = step->m_picardStagnationEnabled;
      jstep["implicit"]["picardStagnationWindow"] = step->m_picardStagnationWindow;
      jstep["implicit"]["picardStagnationMinIter"] = step->m_picardStagnationMinIter;
      jstep["implicit"]["picardStagnationMinImprovement"] = step->m_picardStagnationMinImprovement;
      jstep["implicit"]["picardStagnationMaxWindows"] = step->m_picardStagnationMaxWindows;
      jstep["implicit"]["picardUseAitken"] = step->m_picardUseAitken;
      jstep["implicit"]["picardAitkenMinOmega"] = step->m_picardAitkenMinOmega;
      jstep["implicit"]["picardAitkenMaxOmega"] = step->m_picardAitkenMaxOmega;
      jstep["implicit"]["picardUseAitkenBubble"] = step->m_picardUseAitkenBubble;
      jstep["implicit"]["omegaBubble"] = step->m_omegaBubble;
      jstep["implicit"]["picardAitkenBubbleMinOmega"] = step->m_picardAitkenBubbleMinOmega;
      jstep["implicit"]["picardAitkenBubbleMaxOmega"] = step->m_picardAitkenBubbleMaxOmega;
      jstep["implicit"]["picardAcceleration"] = step->m_picardAcceleration;
      jstep["implicit"]["picardAndersonDepth"] = step->m_picardAndersonDepth;
      jstep["implicit"]["picardAndersonConditionLimit"] = step->m_picardAndersonConditionLimit;
      jstep["implicit"]["picardAndersonCoefficientLimit"] = step->m_picardAndersonCoefficientLimit;
      jstep["implicit"]["picardAndersonStepFactorLimit"] = step->m_picardAndersonStepFactorLimit;
      jstep["implicit"]["picardAndersonRejectFactor"] = step->m_picardAndersonRejectFactor;
      jstep["implicit"]["picardAndersonMaxRecoveries"] = step->m_picardAndersonMaxRecoveries;
      jstep["implicit"]["picardAndersonRecoveryIterations"] = step->m_picardAndersonRecoveryIterations;
      jstep["implicit"]["picardSmoothViscosity"] = step->m_picardSmoothViscosity;
      jstep["implicit"]["picardStrainRateRegularization"] = step->m_picardStrainRateRegularization;
      m_json["Steps"].push_back(jstep);
    }
  }

  {
    const RemeshingSettings &remeshing = m_model.remeshing();
    m_json["Remeshing"]["enabled"] = remeshing.enabled;
    m_json["Remeshing"]["stepInterval"] = remeshing.stepInterval;
    m_json["Remeshing"]["minStrain"] = remeshing.minStrain;
    m_json["Remeshing"]["maxStrain"] = remeshing.maxStrain;
    m_json["Remeshing"]["mapVel"] = remeshing.mapVel;
    m_json["Remeshing"]["mapAcc"] = remeshing.mapAcc;
    m_json["Remeshing"]["maxCount"] = remeshing.maxCount;
    m_json["Remeshing"]["dampFactor"] = remeshing.dampFactor;
    m_json["Remeshing"]["minFrac"] = remeshing.minFrac;
    m_json["Remeshing"]["maxFrac"] = remeshing.maxFrac;
    m_json["Remeshing"]["epsRef"] = remeshing.epsRef;
    m_json["Remeshing"]["beta"] = remeshing.beta;
    m_json["Remeshing"]["hausdorffTolerance"] = remeshing.hausdorffTolerance;
    m_json["Remeshing"]["type"] = remeshing.type;
    m_json["Remeshing"]["refineOnlyBoundary"] = remeshing.refineOnlyBoundary;
    m_json["Remeshing"]["boundaryLayers"] = remeshing.boundaryLayers;
    m_json["Remeshing"]["debug"] = remeshing.debug;
    m_json["Remeshing"]["minElemAngle"] = remeshing.minElemAngle;
    m_json["Remeshing"]["maxElemAngle"] = remeshing.maxElemAngle;
    m_json["Remeshing"]["transitionAngle"] = remeshing.transitionAngle;
  }

  if (!m_model.symmetryPlanes().empty()) {
    m_json["SymmetryPlanes"] = json::array();
    for (const SymmetryPlane &plane : m_model.symmetryPlanes()) {
      m_json["SymmetryPlanes"].push_back({
        {"enabled", plane.enabled},
        {"axis", plane.axis},
        {"value", plane.value}
      });
    }
  }

  if (m_model.getBCCount() > 0) {
      std::cout << "Writing Boundary Conditions..." << std::endl;

      m_json["BoundaryConditions"] = json::array();

      for (int i = 0; i < m_model.getBCCount(); ++i) {
          BoundaryCondition* bc = m_model.getBC(i);
          json jbc;

          // Tipo
          //std::string typeStr = (bc->getType() == VelocityBC) ? "VelocityBC" : "DisplacementBC";
          std::string typeStr;

          switch (bc->getType()) {
              case VelocityBC:       typeStr = "VelocityBC"; break;
              case DisplacementBC:   typeStr = "DisplacementBC"; break;
              case SymmetryBC:       typeStr = "SymmetryBC"; break;
              default:               typeStr = "Unknown"; break;
          }

          if (bc->getType() == SymmetryBC) {
              double3 n = bc->getNormal();
              jbc["normal"] = { n.x, n.y, n.z };
          }
          
          jbc["type"] = typeStr;

          // ApplyTo
          std::string applyToStr = (bc->getApplyTo() == ApplyToPart) ? "Part" : "NodeSet";
          jbc["applyTo"] = applyToStr;

          // ID objetivo
          jbc["targetId"] = bc->getTargetId();

          // Valor (velocidad o desplazamiento)
          double3 v = bc->getValue();
          jbc["value"] = {v.x, v.y, v.z};
          jbc["valueType"] = static_cast<int>(bc->getValueType());
          jbc["amplitudeFactor"] = bc->getAmplitudeFactor();
          if (bc->usesAmplitude()) {
              jbc["amplitudeTime"] = bc->getAmplitudeTime();
              jbc["amplitudeValue"] = bc->getAmplitudeValue();
          }
          jbc["dofMask"] = {bc->getDofMaskX(), bc->getDofMaskY(), bc->getDofMaskZ()};

          if (bc->hasAngularMotion()) {
              const double3 angularVelocity = bc->getAngularVelocity();
              const double3 rotationCenter = bc->getRotationCenter();
              jbc["valueAng"] = {angularVelocity.x, angularVelocity.y, angularVelocity.z};
              jbc["rotationCenter"] = {rotationCenter.x, rotationCenter.y, rotationCenter.z};
              jbc["angularValueType"] = static_cast<int>(bc->getAngularValueType());
              jbc["angularAmplitudeFactor"] = bc->getAngularAmplitudeFactor();
              if (bc->usesAngularAmplitude()) {
                  jbc["angularAmplitudeTime"] = bc->getAngularAmplitudeTime();
                  jbc["angularAmplitudeValue"] = bc->getAngularAmplitudeValue();
              }
          }

          // Agregar al array
          m_json["BoundaryConditions"].push_back(jbc);
      }

      std::cout << "Done writing " << m_model.getBCCount() << " BCs." << std::endl;
  }  

  if (m_model.getICCount() > 0) {
      m_json["InitialConditions"] = json::array();

      for (int i = 0; i < m_model.getICCount(); ++i) {
          InitialCondition* ic = m_model.getIC(i);
          if (ic == nullptr)
              continue;

          json jic;
          std::string typeStr;
          switch (ic->getType()) {
              case VelocityIC: typeStr = "VelocityIC"; break;
              case TempIC:     typeStr = "TempIC"; break;
              default:         typeStr = "Unknown"; break;
          }

          jic["type"] = typeStr;
          jic["applyTo"] = (ic->getApplyTo() == ApplyToPart) ? "Part" : "NodeSet";
          jic["targetId"] = ic->getTargetId();
          const double3 v = ic->getValue();
          jic["value"] = {v.x, v.y, v.z};
          jic["valueType"] = static_cast<int>(ic->getValueType());
          jic["amplitudeFactor"] = ic->getAmplitudeFactor();
          if (ic->usesAmplitude()) {
              jic["amplitudeTime"] = ic->getAmplitudeTime();
              jic["amplitudeValue"] = ic->getAmplitudeValue();
          }
          jic["dofMask"] = {ic->getDofMaskX(), ic->getDofMaskY(), ic->getDofMaskZ()};
          m_json["InitialConditions"].push_back(jic);
      }
  }
  
  
  
  const fs::path temporaryModelPath = json_dir /
      (json_path.filename().string() + ".tmp." + generation.name());
  if (!WriteJsonAndPublish(m_json, temporaryModelPath, json_path, &generationError)) {
    std::cerr << "ERROR: " << generationError << std::endl;
    return false;
  }
  generation.retain();
  for (const auto& update : pendingMeshSourceUpdates)
    update.first->setMeshSourceFile(update.second);
  return true;
}
