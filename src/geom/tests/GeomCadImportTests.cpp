#include "geom/Geom.h"

#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepBndLib.hxx>
#include <Bnd_Box.hxx>
#include <IGESControl_Writer.hxx>
#include <STEPControl_Writer.hxx>
#include <IFSelect_ReturnStatus.hxx>
#include <TopoDS_Shape.hxx>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <string>

namespace {
int failures = 0;

void check(bool condition, const std::string& message) {
  if (!condition) {
    ++failures;
    std::cerr << "FAIL: " << message << '\n';
  }
}

bool writeStep(const TopoDS_Shape& shape, const std::filesystem::path& path) {
  STEPControl_Writer writer;
  return writer.Transfer(shape, STEPControl_AsIs) == IFSelect_RetDone &&
         writer.Write(path.string().c_str()) == IFSelect_RetDone;
}

bool writeIges(const TopoDS_Shape& shape, const std::filesystem::path& path) {
  IGESControl_Writer writer;
  if (!writer.AddShape(shape)) return false;
  writer.ComputeModel();
  return writer.Write(path.string().c_str());
}

bool hasExpectedBounds(const TopoDS_Shape& shape) {
  Bnd_Box bounds;
  BRepBndLib::Add(shape, bounds);
  if (bounds.IsVoid()) return false;
  double xmin, ymin, zmin, xmax, ymax, zmax;
  bounds.Get(xmin, ymin, zmin, xmax, ymax, zmax);
  return std::abs((xmax - xmin) - 10.0) < 1e-5 &&
         std::abs((ymax - ymin) - 20.0) < 1e-5 &&
         std::abs((zmax - zmin) - 30.0) < 1e-5;
}
}

int main() {
  const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
  const auto directory = std::filesystem::temp_directory_path() /
                         ("wfg_geom_cad_import_" + std::to_string(nonce));
  std::filesystem::create_directories(directory);
  const TopoDS_Shape source = BRepPrimAPI_MakeBox(10.0, 20.0, 30.0).Shape();
  const auto step = directory / "fixture.STEP";
  const auto iges = directory / "fixture.IGS";
  check(writeStep(source, step), "OCCT writes the STEP fixture");
  check(writeIges(source, iges), "OCCT writes the IGES fixture");

  Geom stepGeom;
  check(stepGeom.LoadSTEP(step.string()) && hasExpectedBounds(stepGeom.getShape()),
        "uppercase STEP extension loads with expected dimensions");
  Geom igesGeom;
  check(igesGeom.LoadSTEP(iges.string()) && hasExpectedBounds(igesGeom.getShape()),
        "uppercase IGS extension loads with expected dimensions");

  for (const auto* extension : {".igs", ".iges", ".IGES", ".IgS"}) {
    const auto path = directory / (std::string("fixture") + extension);
    std::filesystem::copy_file(iges, path);
    Geom loaded(path.string());
    check(loaded.hasShape() && hasExpectedBounds(loaded.getShape()),
          std::string("constructor imports IGES extension ") + extension);
  }

  Geom centered;
  centered.SetShape(source);
  check(centered.LoadSTEP(iges.string(), 50.0, 60.0, 70.0),
        "IGES overload with target origin succeeds");
  if (centered.hasShape()) {
    Bnd_Box bounds;
    BRepBndLib::Add(centered.getShape(), bounds);
    double xmin, ymin, zmin, xmax, ymax, zmax;
    bounds.Get(xmin, ymin, zmin, xmax, ymax, zmax);
    check(hasExpectedBounds(centered.getShape()) &&
          std::abs((xmin + xmax) / 2.0 - 50.0) < 1e-5 &&
          std::abs((ymin + ymax) / 2.0 - 60.0) < 1e-5 &&
          std::abs((zmin + zmax) / 2.0 - 70.0) < 1e-5,
          "IGES is centered at the requested origin without changing dimensions");
  }

  Geom preserved;
  check(preserved.SetShape(source), "initial shape can be assigned");
  const TopoDS_Shape* original = &preserved.getShape();
  check(!preserved.LoadSTEP((directory / "missing.IGES").string()),
        "missing IGES file fails");
  check(preserved.hasShape() && &preserved.getShape() == original,
        "failed import preserves the existing shape");

  std::error_code ec;
  std::filesystem::remove_all(directory, ec);
  if (failures) std::cerr << failures << " geometry CAD import check(s) failed\n";
  return failures == 0 ? 0 : 1;
}
