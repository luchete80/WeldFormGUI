#pragma once

#include "io/InitialStateVtkReader.h"
#include "model/Element.h"
#include "model/Mesh.h"
#include "model/Node.h"

#include <limits>
#include <cmath>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <unordered_map>
#include <vector>

// Detached conversion result. Mesh stores raw pointers, so the adjacent owner
// vectors keep nodes and elements alive until a later model/part commit adopts
// this whole result. Declaration order ensures Mesh is destroyed before its
// referenced nodes and elements.
struct InitialStateVtkModelMesh {
  std::vector<std::unique_ptr<Node>> ownedNodes;
  std::vector<std::unique_ptr<Element>> ownedElements;
  std::unique_ptr<Mesh> mesh;
  std::map<vtkIdType, Element*> sourceCellIdToElement;
};

inline double InitialStateVtkQuadPlanarityTolerance(const InitialStateVtkMesh& source,
                                                    const std::vector<vtkIdType>& selected) {
  double minX = std::numeric_limits<double>::infinity(), minY = minX;
  double maxX = -minX, maxY = -minX;
  std::set<vtkIdType> points;
  for (vtkIdType cellId : selected) {
    if (cellId < 0 || cellId >= source.dataset->GetNumberOfCells())
      throw std::runtime_error("La selección contiene un índice de celda fuera de rango.");
    if (source.dataset->GetCellType(cellId) != VTK_QUAD) continue;
    vtkNew<vtkIdList> ids; source.dataset->GetCellPoints(cellId, ids);
    for (vtkIdType i = 0; i < ids->GetNumberOfIds(); ++i) points.insert(ids->GetId(i));
  }
  for (vtkIdType id : points) {
    double p[3]; source.dataset->GetPoint(id, p);
    if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2]))
      throw std::runtime_error("QUAD4 contiene coordenadas no finitas.");
    minX = std::min(minX, p[0]); maxX = std::max(maxX, p[0]);
    minY = std::min(minY, p[1]); maxY = std::max(maxY, p[1]);
  }
  const double diagonal = points.empty() ? 0.0 : std::hypot(maxX - minX, maxY - minY);
  // The MINI2D import convention is global XY: no rotation, translation, or projection.
  return 1e-10 * std::max(1.0, diagonal);
}

inline InitialStateVtkModelMesh ConvertInitialStateVtkCellsToMesh(
    const InitialStateVtkMesh& source,
    const std::vector<vtkIdType>& selectedSourceCellIds) {
  if (!source.dataset) {
    throw std::runtime_error("No hay un dataset VTK preparado para convertir.");
  }
  if (selectedSourceCellIds.empty()) {
    throw std::runtime_error("Debe seleccionarse al menos un Tet4 o QUAD4 para convertir.");
  }
  if (selectedSourceCellIds.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
    throw std::runtime_error("La selección excede el rango de IDs de elemento del modelo.");
  }

  const bool quadMesh = source.tetCellIds.empty();
  const auto& importableCells = quadMesh ? source.quadCellIds : source.tetCellIds;
  std::set<vtkIdType> allowedCells(importableCells.begin(), importableCells.end());
  std::set<vtkIdType> seenCells;
  std::unordered_map<vtkIdType, Node*> sourcePointIdToNode;
  std::vector<Node*> meshNodes;
  std::vector<Element*> meshElements;

  InitialStateVtkModelMesh result;
  result.mesh = std::make_unique<Mesh>();
  result.mesh->setDim(quadMesh ? 2 : 3);
  result.ownedElements.reserve(selectedSourceCellIds.size());
  meshElements.reserve(selectedSourceCellIds.size());
  const double planeTolerance = quadMesh
      ? InitialStateVtkQuadPlanarityTolerance(source, selectedSourceCellIds) : 0.0;

  for (vtkIdType sourceCellId : selectedSourceCellIds) {
    if (sourceCellId < 0 || sourceCellId >= source.dataset->GetNumberOfCells() ||
        allowedCells.find(sourceCellId) == allowedCells.end() ||
        source.dataset->GetCellType(sourceCellId) != (quadMesh ? VTK_QUAD : VTK_TETRA)) {
      throw std::runtime_error("La selección contiene una celda deformable no admitida.");
    }
    if (!seenCells.insert(sourceCellId).second) {
      throw std::runtime_error("La selección contiene índices de celda repetidos.");
    }

    vtkNew<vtkIdList> sourcePointIds;
    source.dataset->GetCellPoints(sourceCellId, sourcePointIds);
    if (sourcePointIds->GetNumberOfIds() != 4) {
      throw std::runtime_error("Conectividad inválida: Tet4/QUAD4 requiere cuatro nodos.");
    }

    std::vector<Node*> elementNodes;
    elementNodes.reserve(4);
    std::set<vtkIdType> uniquePointIds;
    for (vtkIdType localPoint = 0; localPoint < 4; ++localPoint) {
      const vtkIdType sourcePointId = sourcePointIds->GetId(localPoint);
      if (sourcePointId < 0 || sourcePointId >= source.dataset->GetNumberOfPoints()) {
        throw std::runtime_error("Conectividad contiene un ID de nodo fuera de rango.");
      }
      if (!uniquePointIds.insert(sourcePointId).second) {
        throw std::runtime_error("Conectividad contiene un nodo repetido.");
      }

      Node* node = nullptr;
      const auto foundNode = sourcePointIdToNode.find(sourcePointId);
      if (foundNode != sourcePointIdToNode.end()) {
        node = foundNode->second;
      } else {
        if (result.ownedNodes.size() >= static_cast<std::size_t>(std::numeric_limits<int>::max())) {
          throw std::runtime_error("La selección excede el rango de IDs de nodo del modelo.");
        }
        double point[3];
        source.dataset->GetPoint(sourcePointId, point);
        if (!std::isfinite(point[0]) || !std::isfinite(point[1]) || !std::isfinite(point[2])) {
          throw std::runtime_error("La malla contiene coordenadas no finitas.");
        }
        if (quadMesh) {
          if (std::abs(point[2]) > planeTolerance)
            throw std::runtime_error("La malla QUAD4 debe estar en el plano XY global; no se rota, traslada ni proyecta.");
        }
        const int nodeId = static_cast<int>(result.ownedNodes.size()) + 1;
        result.ownedNodes.emplace_back(std::make_unique<Node>(point[0], point[1], point[2], nodeId));
        node = result.ownedNodes.back().get();
        sourcePointIdToNode.emplace(sourcePointId, node);
        meshNodes.push_back(node);
      }
      elementNodes.push_back(node);
    }

    int elementId = static_cast<int>(result.ownedElements.size()) + 1;
    result.ownedElements.emplace_back(std::make_unique<Element>(elementNodes));
    Element* element = result.ownedElements.back().get();
    element->setId(elementId);
    element->setSourceVtkCellId(static_cast<std::int64_t>(sourceCellId));
    meshElements.push_back(element);
    result.sourceCellIdToElement.emplace(sourceCellId, element);
    result.mesh->registerSourceVtkCellElement(static_cast<std::int64_t>(sourceCellId), element);
  }

  result.mesh->assignValues(meshNodes, meshElements);
  result.mesh->setDim(quadMesh ? 2 : 3);
  return result;
}

inline InitialStateVtkModelMesh ConvertInitialStateVtkTet4CellsToMesh(
    const InitialStateVtkMesh& source, const std::vector<vtkIdType>& selectedSourceCellIds) {
  return ConvertInitialStateVtkCellsToMesh(source, selectedSourceCellIds);
}
