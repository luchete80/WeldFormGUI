#include "io/InputReader.h"
#include "io/InputWriter.h"
#include "io/ModelReader.h"
#include "io/ModelWriter.h"
#include "model/Material.h"
#include "model/Model.h"
#include "model/Step.h"
#include "Material_Db.h"
#include "model/InitialStateMaterialPolicy.h"
#include <nlohmann/json.hpp>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
using json=nlohmann::json;
namespace fs=std::filesystem;
void require(bool ok,const std::string& msg){if(!ok)throw std::runtime_error(msg);}
void writeJson(const fs::path&p,const json&j){std::ofstream f(p);require(bool(f),"fixture open");f<<j.dump(2);}
int main(){
 try {
  const fs::path dir=fs::temp_directory_path()/"wfg_hs_io_test"; fs::create_directories(dir);
  Elastic_ el(210e9,.3); auto *mat=new Material_(el);
  mat->Init_HenselSpittel1(el,120.,.01,.2,.03,-.04,.5,.5,2.,2.,-10.,-10.);
  mat->m_plastic=new HenselSpittel1(120.,.01,.2,.03,-.04); mat->m_isplastic=true;
  auto *clone=mat->m_plastic->clone(); require(clone->getPlasticConstants()==std::vector<double>({120.,.01,.2,.03,-.04}),"clone constants order"); delete clone;
  const double expected=120.*std::exp(.01*(-10.))*std::pow(.5,.2)*std::exp(-.04/.5)*std::pow(2.,.03);
  require(std::abs(CalcHenselSpittel1YieldStress(.5,2.,-10.,mat)/expected-1.)<1e-12,"flow stress formula");
  require(!InitialStateMaterialFingerprint(mat).empty(),"HS fingerprint available");
  auto fingerprint=InitialStateMaterialFingerprint(mat); mat->hs_m4=-.05;
  require(InitialStateMaterialFingerprint(mat)!=fingerprint,"HS scalar values affect fingerprint"); mat->hs_m4=-.04;
  Model model; model.addMaterial(mat);
  const auto wf=dir/"hs.wfmodel", in=dir/"hs.wfinput";
  ModelWriter mw(model); require(mw.writeToFile(wf.string()),"project write");
  Model model2; ModelReader mr(&model2); require(mr.readFromFile(wf.string()),"project read");
  require(model2.getMaterial(0)->hs_m4==-.04,"project coefficient roundtrip");
  auto projectJson=json::parse(std::ifstream(wf));
  auto malformedProject=projectJson; malformedProject["Materials"]["const"][0]=0.; writeJson(dir/"bad.wfmodel",malformedProject);
  Model rejectedProject; ModelReader badProjectReader(&rejectedProject); require(!badProjectReader.readFromFile((dir/"bad.wfmodel").string()),"reject invalid project constants");
  malformedProject=projectJson; malformedProject["Materials"]["tempRange"]={"bad",0.}; writeJson(dir/"bad_project_range.wfmodel",malformedProject);
  Model rejectedProjectRange; ModelReader badProjectRangeReader(&rejectedProjectRange); require(!badProjectRangeReader.readFromFile((dir/"bad_project_range.wfmodel").string()),"reject invalid project range type");
  InputWriter iw(&model2); require(iw.writeToFile(in.string()),"engine input write");
  Model model3; InputReader ir(&model3); require(ir.readFromFile(in.string()),"engine input read");
  auto *round=model3.getMaterial(0); require(round->Material_model==HENSEL_SPITTEL_1&&round->hs_m4==-.04,"engine coefficient roundtrip");
  require(round->T_min==-10&&round->T_max==-10&&round->er_min==2&&round->er_max==2,"equal ranges preserved");
  round->e_min=round->e_max=.5; round->strRange={.5,.5};
  auto *step=new Step(); step->setStepType(ImplicitStep); model3.addStep(step);
  InputWriter implicitWriter(&model3); const auto implicitPath=dir/"hs_implicit.wfinput";
  require(implicitWriter.writeImplicitToFile(implicitPath.string()),"implicit writer HS export");
  std::ifstream implicitFile(implicitPath); json implicitJson; implicitFile>>implicitJson;
  require(implicitJson["Materials"][0]["type"]=="HenselSpittel1"&&implicitJson["Materials"][0]["const"][4]==-.04,"implicit HS constants");
  json bad={{"Materials",json::array({{{"youngsModulus",1e9},{"poissonsRatio",.3},{"type","HenselSpittel1"},{"const",{ -1.,0.,0.,0.,0.}}}})}};
  writeJson(dir/"bad.wfinput",bad); Model invalid; InputReader invalidReader(&invalid); require(!invalidReader.readFromFile((dir/"bad.wfinput").string()),"reject invalid A");
  bad["Materials"][0]["const"][0]=2.; bad["Materials"][0]["strRange"]={0.,0.}; writeJson(dir/"bad_range.wfinput",bad);
  Model invalidRange; InputReader invalidRangeReader(&invalidRange); require(!invalidRangeReader.readFromFile((dir/"bad_range.wfinput").string()),"reject impossible floored range");
  bad["Materials"][0]["strRange"]={"bad",1.}; writeJson(dir/"bad_type.wfinput",bad);
  Model invalidType; InputReader invalidTypeReader(&invalidType); require(!invalidTypeReader.readFromFile((dir/"bad_type.wfinput").string()),"reject wrong range element type");
  bad["Materials"][0]["strRange"]={1.,2.}; bad["Materials"][0]["const"][2]="bad"; writeJson(dir/"bad_const.wfinput",bad);
  Model invalidConst; InputReader invalidConstReader(&invalidConst); require(!invalidConstReader.readFromFile((dir/"bad_const.wfinput").string()),"reject wrong constant type");
  json noRanges={{"Materials",json::array({{{"youngsModulus",1e9},{"poissonsRatio",.3},{"type","HenselSpittel1"},{"const",{5.,.1,.2,.3,-.4}}}})}};
  writeJson(dir/"no_ranges.wfinput",noRanges); Model defaults; InputReader defaultsReader(&defaults);
  require(defaultsReader.readFromFile((dir/"no_ranges.wfinput").string()),"HS omitted ranges load");
  const Material_* defaultMaterial=defaults.getMaterial(0);
  require(defaultMaterial->e_min==1e-8&&defaultMaterial->e_max==1e10&&defaultMaterial->er_min==1e-8&&defaultMaterial->er_max==1e10&&defaultMaterial->T_min==-1e10&&defaultMaterial->T_max==1e10,"HS engine range defaults");
  Material_Db db; db.addMaterial(new Material_(*mat)); const auto dbfile=dir/"materials.json"; require(db.saveToJson(dbfile.string()),"database save");
  Material_Db db2; require(db2.loadFromJson(dbfile.string()),"database load"); require(db2.getAll().size()==1&&db2.getAll()[0]->hs_m4==-.04,"database HS roundtrip");
  json dbbad={{"Materials",json::array({{{"plastic_model",HENSEL_SPITTEL_1},{"plastic_constants",{1.,2.,3.,4.,5.}},{"strRange",json::array()}}})}};
  writeJson(dir/"bad_db.json",dbbad); Material_Db badDb; require(!badDb.loadFromJson((dir/"bad_db.json").string()),"database rejects malformed range");
  std::cout<<"HenselSpittel material IO checks passed\n"; return 0;
 } catch(const std::exception&e){std::cerr<<e.what()<<'\n';return 1;}
}
