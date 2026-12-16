#include "Mesh.h"
#include "Node.h"
#include "NastranReader.h"

#include <iostream>
#include <map>
#include <algorithm>
#include <unordered_set>
#include <stdexcept>
#include <cstdint>
#include <locale>
#include <cmath>

#include <gmsh.h>
#include <array>
using namespace std;

namespace {
struct GmshElementRecord
{
  int dim = 0;
  std::vector<int> connectivity;
};

void assignSequentialEntityIds(std::vector<Node*>& nodes, int start_id = 1)
{
  for (std::size_t i = 0; i < nodes.size(); ++i) {
    if (nodes[i] != nullptr) {
      int id = start_id + static_cast<int>(i);
      nodes[i]->setId(id);
    }
  }
}

void assignSequentialEntityIds(std::vector<Element*>& elements, int start_id = 1)
{
  for (std::size_t i = 0; i < elements.size(); ++i) {
    if (elements[i] != nullptr) {
      int id = start_id + static_cast<int>(i);
      elements[i]->setId(id);
    }
  }
}
}

/*
void initValues(  std::vector <Node*>    m_node, //LOCATED ON MODEL SPACE!!!!
                    std::vector <int>      elnod){
  

}
*/

void Mesh::addNode(double x, double y, double z, int id){
  if (hasInitialPlasticStrainHistory()) validateInitialStateTopology();
  int max = 0;
  if (id ==-1){
    for (int i=0;i<m_node.size();i++){
        if (m_node[i]->getId()>max)
          max = m_node[i]->getId();
    }
    id = max+1;
  }
  cout << "adding Node "<<"id "<<id << "x: "<<x<<", y: "<<y<<", z: "<<z<<endl;
  m_node.push_back(new Node(x,y,z,id));
  m_node_count++;
  if (hasInitialPlasticStrainHistory()) validateInitialStateTopology();
}
  
void Mesh::addNode(Node *node){
  if (hasInitialPlasticStrainHistory()) validateInitialStateTopology();
  m_node.push_back(node);
  if (hasInitialPlasticStrainHistory()) validateInitialStateTopology();
}

void Mesh::addElement(Element *el, bool alloc){
    if (hasInitialPlasticStrainHistory()) validateInitialStateTopology();
    Element* new_element = new Element(*el);
    int next_id = 1;
    for (int i = 0; i < m_elem.size(); ++i) {
      if (m_elem[i] != nullptr && m_elem[i]->getId() >= next_id)
        next_id = m_elem[i]->getId() + 1;
    }
    new_element->m_id = next_id;
    m_elem.push_back(new_element);
    if (hasInitialPlasticStrainHistory()) validateInitialStateTopology();

}

bool Mesh::removeElement(Element* element){
  if (element == nullptr) {
    return false;
  }

  std::vector<Element*> elements;
  elements.push_back(element);
  return removeElements(elements) > 0;
}

int Mesh::removeElements(const std::vector<Element*>& elements){
  std::unordered_set<Element*> toRemove;
  for (Element* element : elements) {
    if (element != nullptr) {
      toRemove.insert(element);
    }
  }

  if (toRemove.empty()) {
    return 0;
  }
  if (hasInitialPlasticStrainHistory()) validateInitialStateTopology();

  int removedCount = 0;
  for (std::vector<Element*>::iterator it = m_elem.begin(); it != m_elem.end();) {
    Element* element = *it;
    if (toRemove.find(element) == toRemove.end()) {
      ++it;
      continue;
    }

    for (ElementSet& set : m_element_sets) {
      set.remove(element);
    }
    for (FaceSet& set : m_face_sets) {
      set.removeFacesForOwnerElementId(element->getId());
    }
    for (auto source = m_source_vtk_cell_to_element.begin();
         source != m_source_vtk_cell_to_element.end();) {
      if (source->second == element) source = m_source_vtk_cell_to_element.erase(source);
      else ++source;
    }
    bool ownedByInitialStateImport = false;
    if (m_initial_state_storage) {
      auto& owned = m_initial_state_storage->elements;
      for (auto owner = owned.begin(); owner != owned.end(); ++owner) {
        if (owner->get() == element) {
          owned.erase(owner);
          ownedByInitialStateImport = true;
          break;
        }
      }
    }
    if (!ownedByInitialStateImport) delete element;
    it = m_elem.erase(it);
    ++removedCount;
  }

  if (removedCount > 0) {
    m_elem_count = static_cast<int>(m_elem.size());
    if (hasInitialPlasticStrainHistory()) validateInitialStateTopology();
  }

  return removedCount;
}

void Mesh::adoptInitialStateStorage(std::vector<std::unique_ptr<Node>>&& nodes,
                                    std::vector<std::unique_ptr<Element>>&& elements) {
  if (m_initial_state_storage) {
    throw std::logic_error("Mesh already owns imported initial-state entities.");
  }
  auto storage = std::make_shared<InitialStateMeshStorage>();
  storage->nodes = std::move(nodes);
  storage->elements = std::move(elements);
  m_initial_state_storage = std::move(storage);
}

void Mesh::setInitialStateProvenance(const InitialStateMeshProvenance& provenance) {
  m_initial_state_provenance = provenance;
  if (!provenance.historyValid || !provenance.hasPlasticStrainHistory) {
    m_initial_state_element_nodes.clear();
    m_initial_state_nodes.clear();
    return;
  }
  // Do not let a material reconfirmation refresh a stale topology snapshot.
  if (!m_initial_state_element_nodes.empty()) return;
  m_initial_state_nodes.clear();
  for (const Node* node : m_node) m_initial_state_nodes.insert(node);
  for (const Element* element : m_elem) {
    if (element == nullptr) continue;
    std::vector<const Node*> connectivity;
    connectivity.reserve(element->m_node.size());
    for (const Node* node : element->m_node) connectivity.push_back(node);
    m_initial_state_element_nodes.emplace(element, std::move(connectivity));
  }
}

bool Mesh::initialStateTopologyMatches() const {
  if (m_initial_state_element_nodes.empty()) return false;
  if (m_elem.size() != m_initial_state_element_nodes.size() ||
      m_node.size() != m_initial_state_nodes.size()) return false;
  std::set<const Node*> currentNodes(m_node.begin(), m_node.end());
  if (currentNodes != m_initial_state_nodes) return false;
  for (const Element* element : m_elem) {
    const auto expected = m_initial_state_element_nodes.find(element);
    if (element == nullptr || expected == m_initial_state_element_nodes.end() ||
        expected->second.size() != element->m_node.size()) return false;
    for (std::size_t i = 0; i < expected->second.size(); ++i)
      if (expected->second[i] != element->m_node[i]) return false;
  }
  return true;
}

bool Mesh::validateInitialStateTopology() {
  if (!m_initial_state_provenance || !m_initial_state_provenance->historyValid ||
      !m_initial_state_provenance->hasPlasticStrainHistory) return true;
  if (initialStateTopologyMatches()) return true;
  m_initial_state_provenance->historyValid = false;
  m_initial_state_provenance->historyDiagnostic =
      "La conectividad o el conjunto de entidades cambió después de asociar pl_strain; descarte la historia antes de exportar.";
  return false;
}

bool Mesh::rotateNodesAroundAxis(double angleDeg, const Vector3f& axis,
                                 const Vector3f& pivot) {
  if (!canRotateNodesAroundAxis(angleDeg, axis, pivot)) return false;
  const double length = std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
  const double ux = axis[0] / length, uy = axis[1] / length, uz = axis[2] / length;
  const double radians = angleDeg * 3.14159265358979323846 / 180.0;
  const double cosine = std::cos(radians), sine = std::sin(radians);
  for (Node* node : m_node) {
    if (node == nullptr) continue;
    const double x = node->getPos(0) - pivot[0];
    const double y = node->getPos(1) - pivot[1];
    const double z = node->getPos(2) - pivot[2];
    const double dot = ux * x + uy * y + uz * z;
    const double rx = x * cosine + (uy * z - uz * y) * sine + ux * dot * (1.0 - cosine);
    const double ry = y * cosine + (uz * x - ux * z) * sine + uy * dot * (1.0 - cosine);
    const double rz = z * cosine + (ux * y - uy * x) * sine + uz * dot * (1.0 - cosine);
    node->setPos(rx + pivot[0], ry + pivot[1], rz + pivot[2]);
  }
  return true;
}

bool Mesh::canRotateNodesAroundAxis(double angleDeg, const Vector3f& axis,
                                   const Vector3f& pivot) const {
  const double length = std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
  if (!std::isfinite(angleDeg) || !std::isfinite(length) || length <= 0.0) return false;
  for (int d = 0; d < 3; ++d)
    if (!std::isfinite(pivot[d])) return false;
  const double ux = axis[0] / length, uy = axis[1] / length, uz = axis[2] / length;
  const double radians = angleDeg * 3.14159265358979323846 / 180.0;
  const double cosine = std::cos(radians), sine = std::sin(radians);
  for (const Node* node : m_node) {
    if (node == nullptr) return false;
    const double x = node->getPos(0) - pivot[0];
    const double y = node->getPos(1) - pivot[1];
    const double z = node->getPos(2) - pivot[2];
    const double dot = ux * x + uy * y + uz * z;
    const double rx = x * cosine + (uy * z - uz * y) * sine + ux * dot * (1.0 - cosine);
    const double ry = y * cosine + (uz * x - ux * z) * sine + uy * dot * (1.0 - cosine);
    const double rz = z * cosine + (ux * y - uy * x) * sine + uz * dot * (1.0 - cosine);
    if (!std::isfinite(rx + pivot[0]) || !std::isfinite(ry + pivot[1]) ||
        !std::isfinite(rz + pivot[2])) return false;
  }
  return true;
}

void Mesh::addQuad(int v0, int v1, int v2, int v3, int id){
  
  if (id ==-1){
  int max=0;
  for (int i=0;i<m_elem.size();i++){
      if (m_elem[i]->getId()>max)
        max = m_elem[i]->getId();
  }
    id = max+1;
  }
//CHACK IF ELEMENT DOES NOT EXIST
  Quad* quad = new Quad(m_node[v0],m_node[v1],m_node[v2],m_node[v3]);
  quad->m_id = id;
  m_elem.push_back(quad);
  m_elem_count++;
}

void Mesh::assignValues(  std::vector <Node*>    n, //LOCATED ON MODEL SPACE!!!!
                    std::vector <Element*> e){
  if (hasInitialPlasticStrainHistory()) validateInitialStateTopology();
  m_node.resize(n.size());
  for (int nn=0;nn<n.size(); nn++) m_node[nn]=n[nn];
  m_node_count = n.size();
  
  m_elem.resize(e.size());
  for (int nn=0;nn<e.size(); nn++) {
    //cout << "element nodecount " << e[nn]->m_node.size()<<endl;
    // for (int ne=0;ne<8;ne++)
      // cout << "eleement node id "<< e[nn]->getNodeId(ne)<<endl;
    m_elem[nn]=e[nn];
  }
  m_elem_count = e.size();
  if (hasInitialPlasticStrainHistory()) validateInitialStateTopology();
}

const Vector3f& Mesh::getNodePos(const int &i)const{
  return m_node[i]->getPos();
}


void Mesh::addPlane(double x0, double y0, double lx, double ly, double d){
  addBoxLength(Vector3f(x0,y0,0.0),Vector3f(lx,ly,0.0), d/2.0);
  
  }
  
  
// #include <glm/gtc/matrix_transform.hpp>
void Mesh::addBoxLength(Vector3f V, Vector3f L, double r){
    Vector3f Xp;
    
    int p, nnodz;
    int nel[3];
    m_dim = 2;
    
    if (L[2] > 0.0) m_dim = 3;
    cout << "Dimension set to "<<m_dim<<endl;
    
    nel[0] = (int)(L[0]/(2.0*r));
    nel[1] = (int)(L[1]/(2.0*r));
    nel[2] = (int)(L[1]/(2.0*r));
    
    cout << "Nel x: "<<nel[0]<<", y "<<nel[1]<<endl;
    
    // // m_gp_count = 1;
    // // if (m_dim == 2){
      // // nel[2] = 1;
      // // m_nodxelem = 4;
      // // if (!red_int) m_gp_count = 4;
    // // } else {
      // // nel[2] = (int)(L.z/(2.0*r));
      // // m_nodxelem = 8;
      // // if (!red_int) m_gp_count = 8; 
    // // }
    

    // Xp[2] = V[2] ;
    

    // // // write (*,*) "Creating Mesh ...", "Elements ", neL.y, ", ",neL.z
  
  if (m_dim == 2){
    m_elem_count = nel[0]*nel[1];
    m_node_count = (nel[0] +1) * (nel[1]+1);
  } else { 
    m_elem_count = nel[0]*nel[1]*nel[2];
    m_node_count = (nel[0] +1) * (nel[1]+1) * (nel[2]+1);
  }
  cout << "Mesh created. Element count: "<< nel[0]<<", "<<nel[1]<<", "<<nel[2]<<endl;

  // // //thisAllocateNodes((nel[0] +1) * (nel[1]+1) * (nel[2]+1));
    // // // print *, "Element count in XYZ: ", nel(:)
    // // // write (*,*) "Box Node count ", node_count

	// // this->SetDimension(nc,ne);	 //AFTER CREATING DOMAIN
  // // cout << "Mesh generated. Node count: " << nc<<". Element count: "<<ne<<endl;
  // // cout << "Dimension is: "<<m_dim<<endl;
  // // //SPH::Domain	dom;
	// // //vector_t *x =  (vector_t *)malloc(dom.Particles.size());
	// // vector_t *x_H =  new vector_t [m_node_count];


	// // //int size = dom.Particles.size() * sizeof(vector_t);
	// // cout << "Copying to device..."<<endl;

    if (m_dim == 2) {    
    // cout << "Box Particle Count is " << m_node_count <<endl;
    p = 0;
    Xp.x = 0.0;
    //for (int k = 0; k < (nel[2] +1);k++) {
      Xp.y= V.y;
      for (int j = 0; j < (nel[1] +1);j++){
        Xp.x = V.x;
        for (int i = 0; i < (nel[0] +1);i++){
					//m_node.push_back(new Node(Xp));
					//x_H[p] = Xp;
          //nod%x(p,:) = Xp(:);
          cout << "node " << p <<"X: "<<Xp[0]<<"Y: "<<Xp.y<<"Z: "<<Xp.z<<endl;
          m_node.push_back(new Node(Xp.x,Xp.y,0.0,p + 1));
          p++;
          Xp.x += 2.0 * r;
        }
        Xp.y += 2.0 * r;
      }// 
      // Xp.z = Xp.z + 2 * r;
    } else {
      Xp.z = 0.0;
      p = 0;
      for (int k = 0; k < (nel[2] +1);k++){
        Xp.x = 0.0;
        //for (int k = 0; k < (nel[2] +1);k++) {
        Xp.y= V.y;
        for (int j = 0; j < (nel[1] +1);j++){
          Xp.x = V.x;
          for (int i = 0; i < (nel[0] +1);i++){
            //m_node.push_back(new Node(Xp));
            //x_H[p] = Xp;
            //nod%x(p,:) = Xp(:);
            cout << "node " << p <<"X: "<<Xp[0]<<"Y: "<<Xp.y<<"Z: "<<Xp.z<<endl;
            m_node.push_back(new Node(Xp.x,Xp.y,Xp.z,p + 1));
            p++;
            Xp.x += 2.0 * r;
          }
          Xp.y += 2.0 * r;
        }// 
         Xp.z += 2 * r;     
      }//for k
      
    }
    // //cout <<"m_node size"<<m_node.size()<<endl;
    // } 
		// memcpy_t(this->x, x_H, sizeof(vector_t) * m_node_count);    

    // // // !! ALLOCATE ELEMENTS
    // // // !! DIMENSION = 2
    // int gp = 1;
    // if (m_dim == 2) {
      // // if (redint .eqv. .False.) then
        // // gp = 4
      // // end if 
      // //call AllocateElements(neL.y * neL.z,gp) !!!!REDUCED INTEGRATION
    // } else {
      // // if (redint .eqv. .False.) then
        // // gp = 8
      // // end if 
      // // call AllocateElements(neL.y * neL.z*nel(3),gp) 
    // }

		//int *elnod_h       = new int [m_elem_count * m_nodxelem]; //Flattened

    // int *nodel_count_h  = new int [m_node_count];
    // int *nodel_offset_h = new int [m_node_count];
    
		int ex, ey, ez;
		std::vector <Node*> n;
    if (m_dim == 2) {
			n.resize(4);
      int ei = 0;
      for (int ey = 0; ey < nel[1];ey++){
        for (int ex = 0; ex < nel[0];ex++){
        int iv[4];
        //elnod_h[ei  ] = (nel[0]+1)*ey + ex;        elnod_h[ei+1] = (nel[0]+1)*ey + ex+1;
        //elnod_h[ei+2] = (nel[0]+1)*(ey+1) + ex+1;  elnod_h[ei+3] = (nel[0]+1)*(ey+1) + ex;

        n[0] = m_node[(nel[0]+1)*ey + ex];        n[1] = m_node[(nel[0]+1)*ey + ex+1];
        n[2] = m_node[(nel[0]+1)*(ey+1) + ex+1];  n[3] = m_node[(nel[0]+1)*(ey+1) + ex];
        Quad* quad = new Quad(n);
        quad->m_id = static_cast<int>(m_elem.size()) + 1;
        m_elem.push_back(quad);
				 // for (int i=0;i<m_nodxelem;i++)cout << elnod_h[ei+i]<<", ";
					// cout << "Nel x : "<<nel[0]<<endl;
					// cout << "nodes "<<endl;
					// ei += m_nodxelem;
					}
       } 
    } else { //dim: 3
      int ei = 0; //ELEMENT INTERNAL NODE (GLOBAL INDEX)
      n.resize(8);
      int nnodz = (nel[0]+1)*(nel[1]+1);
      for (int ez = 0; ez < nel[2];ez++){
        for (int ey = 0; ey < nel[1];ey++){
          for (int ex = 0; ex < nel[0];ex++){
            cout << "elem 1"<< endl;
            int iv[8];
            int nb1 = nnodz*ez + (nel[0]+1)*ey + ex;
            int nb2 = nnodz*ez + (nel[0]+1)*(ey+1) + ex;
            
            n[0] = m_node[nb1  ];                        
            n[1] = m_node[nb1+1];                    
            n[2] = m_node[nb2+1];                    
            n[3] = m_node[nb2  ];                      
            
            n[4] = m_node[nb1 + nnodz    ];      
            n[5] = m_node[nb1 + nnodz + 1];    
            n[6] = m_node[nb2 + nnodz + 1];   
            n[7] = m_node[nb2 + nnodz    ];         
            //cout << "largest ind "<<nb2 + nnodz + 1<<endl;
            // for (int i=0;i<8;i++)
              // cout << n[i]->getId()<<", ";
            // cout <<endl;
            Element* element = new Element(n);
            element->m_id = static_cast<int>(m_elem.size()) + 1;
            m_elem.push_back(element);
            
             
             // for (int i=0;i<m_nodxelem;i++)cout << elnod_h[ei+i]<<", ";
             // ei += m_nodxelem;

          }
        } 
      }
		}//if dim 

    assignSequentialEntityIds(m_node);
    assignSequentialEntityIds(m_elem);
    if (hasInitialPlasticStrainHistory()) validateInitialStateTopology();

    // // //cudaMalloc((void **)&m_elnod, m_elem_count * m_nodxelem * sizeof (int));	
    // // malloc_t(m_elnod, unsigned int, m_elem_count * m_nodxelem);
		// // memcpy_t(this->m_elnod, elnod_h, sizeof(int) * m_elem_count * m_nodxelem);    
    
    // // //cudaMalloc(&m_jacob,m_elem_count * sizeof(Matrix ));
    // // malloc_t(m_jacob, Matrix, m_elem_count );
    
    // // //////////////////// ELEMENT SHARED BY NODES (FOR PARALLEL NODAL MODE ASSEMBLY) ///////////////////////////////
    // int nodel_tot = 0;
    // for (int n=0;n<m_node_count;n++){
      // nodel_offset_h[n] = nodel_tot;
      // nodel_tot        += nodel_count_h[n];
      // cout << "Node "<< n << " Shared elements: "<<nodel_count_h[n]<<endl;

    // }
    // // cout << "Size of Nodal shared Elements vector "<< nodel_tot<<endl;
		// // int *nodel_h       = new int [nodel_tot];          //ASSUMED EACH NODE SHARES 8 ELEMENT
    // // int *nodel_loc_h   = new int [nodel_tot];          //ASSUMED EACH NODE SHARES 8 ELEMENT    
    
    // // for (int n=0;n<m_node_count;n++)  nodel_count_h[n] = 0;    
    // // for (int e=0;e<m_elem_count;e++){
      // // int offset = m_nodxelem * e;
      // // for (int ne=0;ne<m_nodxelem;ne++){
        // // int n = elnod_h[offset+ne];
        
        // // nodel_h     [nodel_offset_h[n] + nodel_count_h[n]] = e;
        // // nodel_loc_h [nodel_offset_h[n] + nodel_count_h[n]] = ne;
        
        // // nodel_count_h[n]++;
      // // }//nod x elem 
    // // }

    // // // cudaMalloc((void **)&m_nodel,     nodel_tot * sizeof (int));
    // // // cudaMalloc((void **)&m_nodel_loc, nodel_tot * sizeof (int));
    
    // // malloc_t (m_nodel,        int,nodel_tot);
    // // malloc_t (m_nodel_loc,    int,nodel_tot);
    
    // // malloc_t (m_nodel_offset, int, m_node_count);
    // // malloc_t (m_nodel_count,  int, m_node_count);
    
    // // //THIS IS ONLY FOR COMPLETENESS IN CASE OF CPU, SHOULD BE BETTER TO WRITE ON FINALL ARRAY
		// // memcpy_t(this->m_nodel,         nodel_h,        sizeof(int) * nodel_tot); 
		// // memcpy_t(this->m_nodel_loc,     nodel_loc_h,    sizeof(int) * nodel_tot);
		 
		// // memcpy_t(this->m_nodel_offset,  nodel_offset_h, sizeof(int) * m_node_count);  //OFFSET FOR PREVIOUS ARRAYS
		// // memcpy_t(this->m_nodel_count,    nodel_count_h, sizeof(int) * m_node_count);  //OFFSET FOR PREVIOUS ARRAYS
		    
    // // // ///// TESTING
    // // for (int n=0;n<m_node_count;n++){
      // // cout << "M node offset:"<<nodel_offset_h[n];
      // // cout << "Node  "<< n << " Elements"<<endl;
      // // for (int ne=0;ne<nodel_count_h[n];ne++) cout << nodel_h[nodel_offset_h[n]+ne]<<", ";
      // // cout << endl;
      // // cout << "Node  "<< n << " Elements Internal Node"<<endl;
      // // for (int ne=0;ne<nodel_count_h[n];ne++) cout << nodel_loc_h[nodel_offset_h[n]+ne]<<", ";
      // // cout << endl;
    // // }
    
  

		
		// // delete [] /*elnod_h, */nodel_count_h, nodel_h, nodel_loc_h,nodel_offset_h;
  
} // ADD BOX LENGTH


//~ void Mesh::genFromGmshModel() {

  //~ // Print the model name and dimension:
  //~ std::string name;
  //~ gmsh::model::getCurrent(name);
  //~ std::cout << "Model " << name << " (" << gmsh::model::getDimension()
            //~ << "D)\n";

  //~ //GET PART!!!

  //~ // Geometrical data is made of elementary model `entities', called `points'
  //~ // (entities of dimension 0), `curves' (entities of dimension 1), `surfaces'
  //~ // (entities of dimension 2) and `volumes' (entities of dimension 3). As we
  //~ // have seen in the other C++ tutorials, elementary model entities are
  //~ // identified by their dimension and by a `tag': a strictly positive
  //~ // identification number. Model entities can be either CAD entities (from the
  //~ // built-in `geo' kernel or from the OpenCASCADE `occ' kernel) or `discrete'
  //~ // entities (defined by a mesh). `Physical groups' are collections of model
  //~ // entities and are also identified by their dimension and by a tag.

  //~ // Get all the elementary entities in the model, as a vector of (dimension,
  //~ // tag) pairs:
  //~ std::vector<std::pair<int, int> > entities;
  //~ gmsh::model::getEntities(entities);
  //~ cout << "Entity count "<<entities.size()<<endl;


  //~ std::vector <std::array<float,3>> pts; 

  //~ //std::vector <std::array<int,3>> elnodes; 
  //~ std::vector <std::vector <int> > elnodes; 
  //~ std::map< int,int > nodetagpos;
  //~ int nodecount =0;

  //~ int dim_count[] = {0,0,0,0};
  //~ for(auto e : entities) {
    //~ int dim = e.first, tag = e.second;
    //~ dim_count[dim]++;    
  //~ }
  
  //~ cout << "DIM COUNT "<<endl;
  //~ cout << dim_count[0]<<", "<< dim_count[1]<<", "<< dim_count[2]<<", "<< dim_count[3]<<", "<<endl;
  //~ int max_dim=0;
  //~ for (int i=0;i<4;i++)
    //~ if (dim_count[i]>0) 
      //~ max_dim=i;
  //~ cout << "Max dim "<<max_dim<<endl;
  
  //~ for(auto e : entities) {

    //~ int dim = e.first, tag = e.second;

    //~ // Get the mesh nodes for the entity (dim, tag):
    //~ std::vector<std::size_t> nodeTags;
    //~ std::vector<double> nodeCoords, nodeParams;
    //~ gmsh::model::mesh::getNodes(nodeTags, nodeCoords, nodeParams, dim, tag);


  //~ }

  //~ cout << "Overall node count "<<nodecount<<endl;
  
  //~ int nc=0;
  //~ pts.resize(nodecount+1);

  
  //~ gmsh::model::getEntities(entities);
  //~ for(auto e : entities) {
    //~ cout<<" ---- \n"<<endl;
    //~ // Dimension and tag of the entity:
    //~ int dim = e.first, tag = e.second;


    //~ // Get the mesh nodes for the entity (dim, tag):
    //~ std::vector<std::size_t> nodeTags;
    //~ std::vector<double> nodeCoords, nodeParams;
    //~ gmsh::model::mesh::getNodes(nodeTags, nodeCoords, nodeParams, dim, tag);
    //~ //cout << "Node coords size "<<endl;
    //~ //cout << "Node Coords "<<nodeCoords[0]<<", " << nodeCoords[1]<<", "<<nodeCoords[2]<<endl;

    //~ // Get the mesh elements for the entity (dim, tag):
    //~ std::vector<int> elemTypes;
    //~ std::vector<std::vector<std::size_t> > elemTags, elemNodeTags;
    //~ gmsh::model::mesh::getElements(elemTypes, elemTags, elemNodeTags, dim, tag);

    
    //~ // * Number of mesh nodes and elements:
    //~ int numElem = 0;
    //~ cout << "Element tags size "<<elemTags.size()<<endl;
    //~ for(auto &tags : elemTags) numElem += tags.size();
    
      //~ // std::cout << " - Mesh has " << nodeTags.size() << " nodes and " << numElem
              //~ // << " elements\n";
      //~ // cout << "Node coords size "<<nodeCoords.size()<<endl; 
      
      //~ for (int n=0;n<nodeCoords.size()/3;n++){
        //~ for (int d=0;d<3;d++){
          //~ //cout << "Node "<<n<<": "<<nodeCoords[3*n+d]<<", "<<endl;
        //~ }
        //~ nodetagpos[nodeTags[n]]=nc;
        
        //~ // cout << "Node pos local"<<n << " and global "<<nc<<" has tag "<<nodeTags[n]<<endl;
          //~ //test[n][d]= nodeCoords[3*n+d];
          //~ //float coords[3];
          //~ std::array <float,3> coords;
          //~ for (int d=0;d<3;d++) coords[d] = nodeCoords[3*n+d];
          //~ // IF REAL POSITIONS
          //~ //pts.push_back(coords);

          //~ if (nodeTags[n]<nodecount)
            //~ pts[nodeTags[n]]=coords;
          //~ else
            //~ cout << "ERROR IN NODE "<<nodeTags[n]<<endl;

          //~ nc++;
        //~ //}
      //~ }
      //~ //cout << "Nodes inside nodeTags"<<endl;
      
      //~ for (auto n: nodeTags){
        //~ cout << n<<" ";
      //~ }   
      //~ cout << endl;

    //~ m_node_count = pts.size();
        
    //~ if (dim ==1){ 
      
      //~ cout << "Generating graphic mesh 1D "<<endl;
        //~ for(int ne=0;ne<elemNodeTags[0].size()/3;ne++)   { 
          //~ std::vector <int> conn; conn.resize(2);
          //~ //cout << "Local "  << elemNodeTags[0][2*ne] << ", "<<elemNodeTags[0][2*ne+1] <<endl;
          //~ //cout << "Global " << nodetagpos[elemNodeTags[0][3*ne]] <<", "<< nodetagpos[elemNodeTags[0][3*ne+1]] << endl;
          //~ for (int d=0;d<2;d++) {
            //~ conn[d] = elemNodeTags[0][2*ne+d];
            
            //~ //If defined with gmsh positions 
            //~ //conn[d] = nodetagpos[elemNodeTags[0][3*ne+d]] ;/*elemNodeTags[0][3*ne+d];

          //~ }
          //~ elnodes.push_back(conn);
        //~ }      
        
      //~ }else if (dim ==2){
      //~ for(auto &tags : elemTags){ 
        //~ //cout << "Element inside tags "<<endl;
        //~ //for (int t=0;t<tags.size();t++)
        //~ //  cout <<tags[t]<<" ";
        //~ //cout << endl;
        
        //~ //cout << endl<<"Element nodes size"<< elemNodeTags.size()<<", "<<elemNodeTags[0].size()<<endl;
        //~ //for(auto ne: elemNodeTags[0])   { 
          //~ //cout << ne ;//numElem += tags.size();          
        //~ //}
        //~ //cout << endl;
        
        //~ for(int ne=0;ne<elemNodeTags[0].size()/3;ne++)   { 
          //~ //std::array <int,3> conn;
          //~ std::vector<int> conn;
          //~ conn.resize(3);
          //~ //cout << "Local "  << elemNodeTags[0][3*ne] << ", "<<elemNodeTags[0][3*ne+1] << ", "<<elemNodeTags[0][3*ne+2] <<endl;
          //~ //cout << "Global " << nodetagpos[elemNodeTags[0][3*ne]] <<", "<< nodetagpos[elemNodeTags[0][3*ne+1]]<<", " << nodetagpos[elemNodeTags[0][3*ne+2]] <<endl;
          //~ for (int d=0;d<3;d++) {
            //~ conn[d] = elemNodeTags[0][3*ne+d];
            
            //~ //If defined with gmsh positions 
            //~ //conn[d] = nodetagpos[elemNodeTags[0][3*ne+d]] ;/*elemNodeTags[0][3*ne+d];*/

          //~ }
          //~ elnodes.push_back(conn);
        //~ }
      //~ }//elem tags
    //~ }// dim 2


    //~ // * List all types of elements making up the mesh of the entity:
    //~ for(auto elemType : elemTypes) {
      //~ std::string name;
      //~ int d, order, numv, numpv;
      //~ std::vector<double> param;
      //~ gmsh::model::mesh::getElementProperties(elemType, name, d, order, numv,
                                              //~ param, numpv);
      //~ //std::cout << " - Element type: " << name << ", order " << order << "\n";
      //~ //std::cout << "   with " << numv << " nodes in param coord: (";
      //~ //for(auto p : param) std::cout << p ;
      //~ //std::cout << ")\n";
    //~ }
    //~ cout << "elem tag size: "<<elemTags.size()<<", element nodetag size "<<elemNodeTags.size()<<endl; 
    //~ //for (auto enode : elemNodeTags[0]){
      //~ //cout << elemNodeTags[0][enode]<<endl;}
        
    
  //~ }//entities
  
  //~ cout << "Element Nodes size "<<elnodes.size()<<endl;
  
  //~ for (int p=0;p<pts.size();p++)
    //~ m_node.push_back(new Node(pts[p][0],pts[p][1],pts[p][2],p));

  //~ //TEMPLATIZE
  //~ for (int e=0;e<elnodes.size();e++){
    //~ int ne = elnodes[e].size();
    //~ if (ne==3){
      //~ //Element *elem = new ;
      //~ //vtkNew<vtkTriangle> tri;
      //~ /*
      //~ for (int nn=0;nn<elnodes[e].size();nn++) {
        //~ tri->GetPointIds()->SetId(nn, elnodes[e][nn]);
        //~ cout <<elnodes[e][nn]<<", ";
      //~ }
      //~ cout <<endl;
      //~ polys->InsertNextCell(tri);
      //~ */
    //~ } else if (ne ==2){
      //~ /*
      //~ vtkNew<vtkLine> tri;
      //~ for (int nn=0;nn<elnodes[e].size();nn++) {
        //~ tri->GetPointIds()->SetId(nn, elnodes[e][nn]);
        //~ cout <<elnodes[e][nn]<<", ";
      //~ }
      //~ cout <<endl;
      //~ //polys->InsertNextCell(tri);      
      //~ */
      //~ }
  //~ }
  
  
//~ }


void Mesh::genFromGmshModel() {
    if (hasInitialPlasticStrainHistory()) validateInitialStateTopology();
    // Limpiar estructuras existentes
    m_node.clear();
    m_elem.clear();

    // Obtener información del modelo
    cout << "Opening mesh "<<endl;
    std::string name;
    gmsh::model::getCurrent(name);
    std::cout << "Model " << name << " (" << gmsh::model::getDimension() << "D)\n";

    // Obtener todas las entidades del modelo
    std::vector<std::pair<int, int>> entities;
    gmsh::model::getEntities(entities);
    std::cout << "Entity count " << entities.size() << std::endl;

    // Contar dimensiones presentes
    int dim_count[] = {0, 0, 0, 0};
    for(auto e : entities) {
        int dim = e.first;
        if(dim >= 0 && dim < 4) dim_count[dim]++;
    }
    
    std::cout << "DIM COUNT: " << dim_count[0] << ", " << dim_count[1] << ", " 
              << dim_count[2] << ", " << dim_count[3] << std::endl;
    
    int max_dim = 0;
    for(int i = 0; i < 4; i++) {
        if(dim_count[i] > 0) max_dim = i;
    }
    std::cout << "Max dim " << max_dim << std::endl;

    // Mapa para relacionar tags de Gmsh con índices locales
    std::map<std::size_t, int> gmshToLocalIndex;
    std::vector<std::array<float, 3>> pts;
    std::vector<GmshElementRecord> elements;

    // Primera pasada: recoger todos los puntos
    int nodeCount = 0;
    for(auto &e : entities) {
        int dim = e.first, tag = e.second;
        
        std::vector<std::size_t> nodeTags;
        std::vector<double> nodeCoords, nodeParams;
        gmsh::model::mesh::getNodes(nodeTags, nodeCoords, nodeParams, dim, tag);
        
        for(std::size_t i = 0; i < nodeTags.size(); i++) {
            if(gmshToLocalIndex.find(nodeTags[i]) == gmshToLocalIndex.end()) {
                std::array<float, 3> coord = {
                    static_cast<float>(nodeCoords[3 * i]),
                    static_cast<float>(nodeCoords[3 * i + 1]),
                    static_cast<float>(nodeCoords[3 * i + 2])
                };
                
                pts.push_back(coord);
                gmshToLocalIndex[nodeTags[i]] = nodeCount;
                nodeCount++;
            }
        }
    }

    std::cout << "Total nodes: " << nodeCount << std::endl;

    // Segunda pasada: procesar elementos
    int elementCount = 0;
    int max_mesh_dim = 0;
    for(auto &e : entities) {
        int dim = e.first, tag = e.second;
        
        std::vector<int> elemTypes;
        std::vector<std::vector<std::size_t>> elemTags, elemNodeTags;
        gmsh::model::mesh::getElements(elemTypes, elemTags, elemNodeTags, dim, tag);

        for(std::size_t i = 0; i < elemTypes.size(); i++) {
            int elemType = elemTypes[i];
            std::string elemName;
            int elemDim, order, numNodes, numPrimaryNodes;
            std::vector<double> param;
            
            gmsh::model::mesh::getElementProperties(elemType, elemName, elemDim, order, 
                                                   numNodes, param, numPrimaryNodes);
            
            std::cout << "Processing element type: " << elemName << " with " << numNodes << " nodes" << std::endl;
            if (elemDim > max_mesh_dim)
                max_mesh_dim = elemDim;

            for(std::size_t j = 0; j < elemTags[i].size(); j++) {
                if (elemDim == 0)
                    continue;

                GmshElementRecord elementRecord;
                elementRecord.dim = elemDim;
                
                // Establecer la conectividad de la celda
                for(int k = 0; k < numNodes; k++) {
                    std::size_t nodeTag = elemNodeTags[i][j * numNodes + k];
                    if(gmshToLocalIndex.find(nodeTag) != gmshToLocalIndex.end()) {
                        int localIndex = gmshToLocalIndex[nodeTag];
                        elementRecord.connectivity.push_back(localIndex);
                    } else {
                        std::cerr << "Error: Node tag " << nodeTag << " not found in mapping!" << std::endl;
                    }
                }
                
                // Guardar conectividad
                elements.push_back(elementRecord);
                elementCount++;
            }
        }
    }

    std::cout << "Total elements: " << elementCount << std::endl;

    // Lower-dimensional entities can have nodes outside the retained mesh.
    std::vector<bool> usedNodes(pts.size(), false);
    for (const auto& element : elements) {
        if (element.dim == max_mesh_dim) {
            for (int nodeIndex : element.connectivity) {
                usedNodes[nodeIndex] = true;
            }
        }
    }

    std::vector<Node*> nodesByIndex(pts.size(), nullptr);
    for(std::size_t p = 0; p < pts.size(); p++) {
        if (usedNodes[p]) {
            auto* node = new Node(pts[p][0], pts[p][1], pts[p][2],
                                  static_cast<int>(m_node.size()) + 1);
            m_node.push_back(node);
            nodesByIndex[p] = node;
        }
    }
    m_node_count = m_node.size();

    // Crear elementos - INSERCIÓN SEGÚN EL TIPO DE ELEMENTO
    for(std::size_t e = 0; e < elements.size(); e++) {
        const int elementDim = elements[e].dim;
        if (elementDim != max_mesh_dim) {
            continue;
        }
        int numNodes = elements[e].connectivity.size();
        std::vector<Node*> elementNodes;
        
        // Crear vector de nodos para el elemento
        for(int nodeIndex : elements[e].connectivity) {
            elementNodes.push_back(nodesByIndex[nodeIndex]);
        }

        if(numNodes == 2) {
            Line* line = new Line(elementNodes);
            line->m_id = static_cast<int>(m_elem.size()) + 1;
            m_elem.push_back(line);
        } else if(numNodes == 3 && elementDim == 2) {
            Tria* tria = new Tria(elementNodes);
            tria->m_id = static_cast<int>(m_elem.size()) + 1;
            m_elem.push_back(tria);
        } else if(numNodes == 4 && elementDim == 2) {
            Quad* quad = new Quad(elementNodes);
            quad->m_id = static_cast<int>(m_elem.size()) + 1;
            m_elem.push_back(quad);
        } else {
            Element* element = new Element(elementNodes);
            element->m_id = static_cast<int>(m_elem.size()) + 1;
            m_elem.push_back(element);
        }
    }

    // Establecer la dimensión de la malla usando la dimensión de los elementos realmente generados
    m_dim = max_mesh_dim;
    
    m_elem_count  =m_elem.size();
    assignSequentialEntityIds(m_node);
    assignSequentialEntityIds(m_elem);

    std::cout << "Mesh created successfully with " << m_node.size() 
              << " nodes and " << m_elem.size() << " elements" << std::endl;
    
    //~ // Si es una malla estructurada 2D, podemos organizar los elementos como en tu ejemplo
    //~ if(m_dim == 2 && isStructuredMesh(elnodes)) {
        //~ organizeStructuredMesh2D();
    //~ } else if(m_dim == 3 && isStructuredMesh(elnodes)) {
        //~ organizeStructuredMesh3D();
    //~ }
}

void Mesh::genFromNastranFile(const std::string& filename) {
    if (hasInitialPlasticStrainHistory()) validateInitialStateTopology();
    m_node.clear();
    m_elem.clear();

    std::cout << "Opening Nastran mesh " << filename << std::endl;
    NastranReader reader(filename.c_str());
    if (!reader.isReadValid())
        throw std::runtime_error("Nastran mesh has malformed connectivity or invalid/duplicate element EIDs: " + filename);

    const double* nodes = reader.getNodes();
    const int* connectivity = reader.getConnectivity();
    const int* nodeIds = reader.getNodeIds();
    const int* elementIds = reader.getElementIds();
    const int nodeCount = reader.getNodeCount();
    const int elemCount = reader.getElemCount();
    const int maxNodesPerElem = reader.getMaxNodesPerElem();

    for(int i = 0; i < nodeCount; ++i) {
        const int nodeId = (nodeIds != nullptr) ? nodeIds[i] : (i + 1);
        m_node.push_back(new Node(nodes[3 * i], nodes[3 * i + 1], nodes[3 * i + 2], nodeId));
    }

    for(int e = 0; e < elemCount; ++e) {
        std::vector<Node*> elementNodes;
        for(int n = 0; n < maxNodesPerElem; ++n) {
            const int nodeIndex = connectivity[maxNodesPerElem * e + n];
            if(nodeIndex >= 0 && nodeIndex < nodeCount) {
                elementNodes.push_back(m_node[nodeIndex]);
            }
        }

        const bool debugTargetTetra =
            reader.dim == 3 &&
            maxNodesPerElem == 4 &&
            elementNodes.size() == 4 &&
            elementNodes[0] != nullptr &&
            elementNodes[1] != nullptr &&
            elementNodes[2] != nullptr &&
            elementNodes[3] != nullptr &&
            elementNodes[0]->getId() == 63 &&
            elementNodes[1]->getId() == 64 &&
            elementNodes[2]->getId() == 489 &&
            elementNodes[3]->getId() == 348;
        if (debugTargetTetra) {
            std::cout << "[debug tetra 3801][mesh] imported as element index " << e
                      << " with node ids "
                      << elementNodes[0]->getId() << ", "
                      << elementNodes[1]->getId() << ", "
                      << elementNodes[2]->getId() << ", "
                      << elementNodes[3]->getId() << std::endl;
        }

        if(elementNodes.size() == 2) {
            Line* line = new Line(elementNodes);
            line->m_id = elementIds ? elementIds[e] : static_cast<int>(m_elem.size()) + 1;
            m_elem.push_back(line);
        } else if(elementNodes.size() == 3) {
            Tria* tria = new Tria(elementNodes);
            tria->m_id = elementIds ? elementIds[e] : static_cast<int>(m_elem.size()) + 1;
            m_elem.push_back(tria);
        } else if(elementNodes.size() == 4 && reader.dim == 2) {
            Quad* quad = new Quad(elementNodes);
            quad->m_id = elementIds ? elementIds[e] : static_cast<int>(m_elem.size()) + 1;
            m_elem.push_back(quad);
        } else {
            Element* element = new Element(elementNodes);
            element->m_id = elementIds ? elementIds[e] : static_cast<int>(m_elem.size()) + 1;
            m_elem.push_back(element);
            if (debugTargetTetra) {
                std::cout << "[debug tetra 3801][mesh] created generic 4-node solid with temp id "
                          << element->getId() << std::endl;
            }
        }
    }

    // Preserve BDF EIDs: the portable .wfmodel history is keyed by these IDs.

    m_dim = reader.dim;
    m_node_count = m_node.size();
    m_elem_count = m_elem.size();

    if (hasInitialPlasticStrainHistory()) validateInitialStateTopology();

    std::cout << "Mesh created successfully from Nastran with " << m_node_count
              << " nodes and " << m_elem_count << " elements" << std::endl;
}

//~ // Función auxiliar para verificar si la malla es estructurada
//~ bool Mesh::isStructuredMesh(const std::vector<std::vector<int>>& elnodes) {
    //~ // Implementar lógica para detectar malla estructurada
    //~ // Por ahora, retornamos false para mallas no estructuradas
    //~ return false;
//~ }

//~ // Función para organizar malla estructurada 2D (similar a tu ejemplo)
//~ void Mesh::organizeStructuredMesh2D() {
    //~ // Implementación similar a tu ejemplo de Quad
    //~ // int nel[2] = {num_elems_x, num_elems_y};
    //~ // std::vector<Node*> n(4);
    
    //~ // for(int ey = 0; ey < nel[1]; ey++) {
    //~ //     for(int ex = 0; ex < nel[0]; ex++) {
    //~ //         n[0] = m_node[(nel[0]+1)*ey + ex];
    //~ //         n[1] = m_node[(nel[0]+1)*ey + ex+1];
    //~ //         n[2] = m_node[(nel[0]+1)*(ey+1) + ex+1];
    //~ //         n[3] = m_node[(nel[0]+1)*(ey+1) + ex];
    //~ //         m_elem.push_back(new Quad(n));
    //~ //     }
    //~ // }
//~ }

//~ // Función para organizar malla estructurada 3D (similar a tu ejemplo)
//~ void Mesh::organizeStructuredMesh3D() {
    //~ // Implementación similar a tu ejemplo de Hexahedron
    //~ // int nel[3] = {num_elems_x, num_elems_y, num_elems_z};
    //~ // std::vector<Node*> n(8);
    //~ // int nnodz = (nel[0]+1)*(nel[1]+1);
    
    //~ // for(int ez = 0; ez < nel[2]; ez++) {
    //~ //     for(int ey = 0; ey < nel[1]; ey++) {
    //~ //         for(int ex = 0; ex < nel[0]; ex++) {
    //~ //             int nb1 = nnodz*ez + (nel[0]+1)*ey + ex;
    //~ //             int nb2 = nnodz*ez + (nel[0]+1)*(ey+1) + ex;
                
    //~ //             n[0] = m_node[nb1];
    //~ //             n[1] = m_node[nb1+1];
    //~ //             n[2] = m_node[nb2+1];
    //~ //             n[3] = m_node[nb2];
    //~ //             n[4] = m_node[nb1 + nnodz];
    //~ //             n[5] = m_node[nb1 + nnodz + 1];
    //~ //             n[6] = m_node[nb2 + nnodz + 1];
    //~ //             n[7] = m_node[nb2 + nnodz];
                
    //~ //             m_elem.push_back(new Hexahedron(n));
    //~ //         }
    //~ //     }
    //~ // }
//~ }

#include <fstream>
#include <iomanip>
#include <sstream>
#include <set>

std::string formatLSDynaNumber(double value) {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(13);
    
    // Para números negativos, el signo ocupa un espacio
    if (value < 0) {
        oss << std::setw(15) << value;
    } else {
        // Para números positivos, agregamos un espacio extra
        oss << " " << std::setw(15) << value;
    }
    return oss.str();
}

bool Mesh::exportToLSDYNA(const std::string& filename) {
    std::ofstream outfile(filename);
    if (!outfile.is_open()) {
        std::cerr << "Error: Cannot open file " << filename << " for writing" << std::endl;
        return false;
    }

    // Escribir encabezado del archivo
    outfile << "*KEYWORD" << std::endl;
    outfile << "*TITLE" << std::endl;
    outfile << "LS-DYNA Export from Mesh Class" << std::endl;
    outfile << "Created by Mesh::exportToLSDYNA()" << std::endl;
    outfile << "$# END OF HEADER" << std::endl;
    

    // Escribir nodos
    outfile << "*NODE" << std::endl;
    outfile << "$#   nid               x               y               z      tc      rc" << std::endl;
    
    for (size_t i = 0; i < m_node.size(); i++) {
        Node* node = m_node[i];
        //const std::array<float, 3>& pos = node->getPos();
        Vector3f pos = node->getPos();
        outfile << std::setw(8) << i + 1   // ID del nodo (1-based)
                << std::scientific << std::setprecision(10)
                << formatLSDynaNumber(pos.x)  
                << formatLSDynaNumber(pos.y)  
                << formatLSDynaNumber(pos.z)  
                << std::setw(6) << 0       // tc (default 0)
                << std::setw(6) << 0       // rc (default 0)
                << std::endl;
    }
    outfile << "$# END OF NODES" << std::endl;
    

    // Escribir elementos
    int shellElementCount = 0;
    int solidElementCount = 0;

    for (size_t i = 0; i < m_elem.size(); i++) {
        Element* elem = m_elem[i];
        int numNodes = elem->getNodeCount();

        // Determinar el tipo de elemento LS-DYNA
        int elemType = 0;
        //~ std::string elemName;

        //~ if (numNodes == 2) {
            //~ // Elemento barra (BEAM)
            //~ elemType = 1;
            //~ elemName = "BEAM";
        //~ } else if (numNodes == 3) {
            //~ // Shell triangular (SHELL)
            //~ elemType = 2;
            //~ elemName = "SHELL";
            //~ shellElementCount++;
        //~ } else if (numNodes == 4) {
            //~ if (m_dim == 2) {
                //~ // Shell cuadrangular (SHELL)
                //~ elemType = 2;
                //~ elemName = "SHELL";
                //~ shellElementCount++;
            //~ } else {
                //~ // Tetraedro (SOLID)
                //~ elemType = 4;
                //~ elemName = "SOLID";
                //~ solidElementCount++;
            //~ }
        //~ } else if (numNodes == 8) {
            //~ // Hexaedro (SOLID)
            //~ elemType = 1; // SOLID tipo 1 en LS-DYNA
            //~ elemName = "SOLID";
            //~ solidElementCount++;
        //~ }

        // Escribir encabezado de sección de elementos si es necesario
        if (i == 0) {
            cout << "ELEM NAME" <<endl;
            if (m_dim == 2)
            //outfile << "*ELEMENT_" << elemName << std::endl;
            outfile << "*ELEMENT_SHELL" << std::endl;
            else
            //outfile << "*ELEMENT_" << elemName << std::endl;
            outfile << "*ELEMENT_SOLID" << std::endl;
            outfile << "$#   eid     pid      n1      n2      n3      n4      n5      n6      n7      n8" << std::endl;
        }

        
        bool out = false;
        if (m_dim == 2){
          if (numNodes== 3 || numNodes == 4)
            out = true;
          } else if (m_dim == 3){
            
            if (numNodes==4)
            out = true;
        }
        if (out){
          // Escribir elemento
          outfile << std::setw(8) << i + 1   // ID del elemento (1-based)
                  << std::setw(8) << 1 ;     // PID (Part ID) - default 1          
          // Escribir conectividad de nodos
          for (int j = 0; j < std::min(numNodes, 8); j++) {
              int nodeId = elem->getNodeId(j)+1;
              outfile << std::setw(8) << nodeId ;
          }

          // Completar con ceros si tiene menos de 8 nodos
          for (int j = numNodes; j < 8; j++) {
              outfile << std::setw(8) << 0 ;
          }

        outfile << std::endl;
        
      }// if out
    }// Elements
    outfile << "$# END OF ELEMENTS" << std::endl;
    

    // Escribir definición de PART
    outfile << "*PART" << std::endl;
    outfile << "$#     pid       secid       mid     eosid      hgid      grav    adpopt      tmid" << std::endl;
    outfile << std::setw(8) << 1   // PID
            << std::setw(8) << 1   // SECID
            << std::setw(8) << 1   // MID (Material ID)
            << std::setw(8) << 0   // EOSID
            << std::setw(8) << 0   // HGID
            << std::setw(8) << 0   // GRAV
            << std::setw(8) << 0   // ADPOPT
            << std::setw(8) << 0   // TMID
            << std::endl;
    outfile << "$# END OF PART" << std::endl;
    

    // Escribir definición de SECTION según el tipo de elementos
    if (shellElementCount > 0) {
        outfile << "*SECTION_SHELL" << std::endl;
        outfile << "$#   secid    elform      shrf       nip     propt   qr/irid     icomp     setyp" << std::endl;
        outfile << std::setw(8) << 1   // SECID
                << std::setw(8) << 2   // ELFORM (2: Belytschko-Tsay shell)
                << std::setw(8) << 1.0  // SHRF (shear factor)
                << std::setw(8) << 2   // NIP (integration points)
                << std::setw(8) << 1.0  // PROPT
                << std::setw(8) << 0   // QR/IRID
                << std::setw(8) << 0   // ICOMP
                << std::setw(8) << 1   // SETYP (shell type)
                << std::endl;
        outfile << "$# END OF SHELL SECTION" << std::endl;
        
    }

    if (solidElementCount > 0) {
        outfile << "*SECTION_SOLID" << std::endl;
        outfile << "$#   secid    elform       aet    unused    unused    unused    unused    unused" << std::endl;
        outfile << std::setw(8) << 2   // SECID (diferente al de shells)
                << std::setw(8) << 1   // ELFORM (1: constant stress solid)
                << std::setw(8) << 0   // AET
                << std::setw(8) << 0   // unused
                << std::setw(8) << 0   // unused
                << std::setw(8) << 0   // unused
                << std::setw(8) << 0   // unused
                << std::setw(8) << 0   // unused
                << std::endl;
        outfile << "$# END OF SOLID SECTION" << std::endl;
        
    }

    // Escribir definición de MATERIAL básico
    outfile << "*MAT_ELASTIC" << std::endl;
    outfile << "$#     mid        ro         e        pr        da        db         k" << std::endl;
    outfile << std::setw(8) << 1   // MID
            << std::scientific << std::setprecision(6)
            << std::setw(12) << 7850.0   // RO (densidad)
            << std::setw(12) << 2.1e11   // E (módulo elástico)
            << std::setw(12) << 0.3      // PR (coef. Poisson)
            << std::setw(12) << 0.0      // DA
            << std::setw(12) << 0.0      // DB
            << std::setw(12) << 0.0      // K
            << std::endl;
    outfile << "$# END OF MATERIAL" << std::endl;
    

    // Escribir condiciones de contorno básicas (ejemplo)
    outfile << "*BOUNDARY_SPC_SET" << std::endl;
    outfile << "$#      id       cid      dofx      dofy      dofz     dofrx     dofry     dofrz" << std::endl;
    outfile << std::setw(8) << 1   // ID
            << std::setw(8) << 0   // CID
            << std::setw(8) << 1   // DOFX (fijo)
            << std::setw(8) << 1   // DOFY (fijo)
            << std::setw(8) << 1   // DOFZ (fijo)
            << std::setw(8) << 0   // DOFRX (libre)
            << std::setw(8) << 0   // DOFRY (libre)
            << std::setw(8) << 0   // DOFRZ (libre)
            << std::endl;
    outfile << "$# END OF BOUNDARY CONDITIONS" << std::endl;
    

    // Escribir terminador del archivo
    outfile << "*END" << std::endl;
    outfile.flush();
    if (!outfile.good()) {
        std::cerr << "Error: Failed while writing LSDYNA file " << filename << std::endl;
        outfile.close();
        return false;
    }
    outfile.close();
    if (outfile.fail()) {
        std::cerr << "Error: Failed while closing LSDYNA file " << filename << std::endl;
        return false;
    }

    std::cout << "LS-DYNA export completed successfully!" << std::endl;
    std::cout << "File: " << filename << std::endl;
    std::cout << "Nodes: " << m_node.size() << std::endl;
    std::cout << "Elements: " << m_elem.size() << std::endl;
    std::cout << "Shell elements: " << shellElementCount << std::endl;
    std::cout << "Solid elements: " << solidElementCount << std::endl;

    return true;
}


#include <fstream>
#include <iomanip>
#include <sstream>
#include <vector>
#include <string>
#include <iostream>

// Suponiendo que tienes estas clases definidas

//~ class Element {
//~ public:
    //~ int getNodeCount() const { return 0; }
    //~ int getNodeId(int) const { return 0; }
    //~ std::string getType() const { return ""; }
    //~ // ... otras funciones
//~ };

//~ class Mesh {
//~ public:
    //~ std::vector<Node*> m_node;
    //~ std::vector<Element*> m_elem;
    //~ int m_dim;
    
    //~ bool exportToNASTRAN(const std::string& filename);
//~ };

// Formatea un real en campo corto Nastran (8 caracteres), e.g. " 4.125+0" o "-1.342+2".
std::string formatNastranNumber(double value) {
    if (value == 0.0) return "      0.";

    int exponent = static_cast<int>(std::floor(std::log10(std::abs(value))));
    double mantissa = value / std::pow(10.0, exponent);

    for (int decimals = 3; decimals >= 0; --decimals) {
        std::ostringstream mantissa_stream;
        mantissa_stream.imbue(std::locale::classic());
        mantissa_stream << std::fixed << std::setprecision(decimals) << mantissa;
        std::string mantissa_str = mantissa_stream.str();

        while (mantissa_str.size() > 2 && mantissa_str.back() == '0' && mantissa_str.find('.') != std::string::npos)
            mantissa_str.pop_back();
        if (!mantissa_str.empty() && mantissa_str.back() == '.')
            mantissa_str.push_back('0');

        std::string exponent_str = (exponent >= 0 ? "+" : "-") + std::to_string(std::abs(exponent));
        std::string result = mantissa_str + exponent_str;
        if (result.size() <= 8) {
            if (result.size() < 8)
                result = std::string(8 - result.size(), ' ') + result;
            return result;
        }
    }

    std::ostringstream fallback;
    fallback.imbue(std::locale::classic());
    fallback << std::scientific << std::setprecision(1) << value;
    std::string s = fallback.str();
    if (s.size() > 8) s = s.substr(0, 8);
    if (s.size() < 8) s = std::string(8 - s.size(), ' ') + s;
    return s;
}

//~ // Función auxiliar para formatear números con ancho fijo de 8 caracteres
//~ std::string formatNastranNumber(double value) {
    //~ std::ostringstream oss;
    //~ oss << std::fixed << std::scientific << std::setprecision(1);
    
    //~ // Para números negativos, el signo ocupa un espacio
    //~ if (value < 0) {
        //~ oss << std::setw(7) << value;
    //~ } else {
        //~ // Para números positivos, agregamos un espacio extra
        //~ oss << " " << std::setw(7) << value;
    //~ }
    //~ return oss.str();
//~ }

// Función para formatear en notación científica sin punto decimal
std::string formatScientific(double value) {
    std::ostringstream oss;
    
    if (value == 0.0) {
        oss << std::setw(8) << "0";
        return oss.str();
    }
    
    int exponent = static_cast<int>(std::floor(std::log10(std::abs(value))));
    double mantissa = value * std::pow(10, -exponent);
    
    // Ajustar mantissa para que esté entre 1 y 10 (sin punto decimal)
    int int_mantissa = static_cast<int>(std::round(mantissa));
    
    // Formatear: mantissaE+exponente (ejemplo: 1234E-05)
    oss << std::setw(4) << int_mantissa 
        << "E" 
        << std::setw(3) << std::setfill('0') 
        << (exponent >= 0 ? "+" : "-")
        << std::setw(2) << std::abs(exponent);
    
    return oss.str();
}

//~ std::string formatNastranNumber(double value) {
    //~ std::ostringstream oss;
    //~ oss << std::fixed << std::setprecision(6) 
        //~ << std::internal << std::setw(8) << value;
    //~ return oss.str();
//~ }

bool Mesh::exportToNASTRAN(const std::string& filename, MeshNastranExportPurpose purpose,
                           std::map<const Element*, int>* writtenElementIds) {
    validateInitialStateTopology();
    if (hasInitialPlasticStrainHistory() &&
        purpose != MeshNastranExportPurpose::ProjectSnapshot &&
        purpose != MeshNastranExportPurpose::InitialStatePackage) {
        std::cerr << "Error: NASTRAN export cannot preserve imported CELL_DATA pl_strain history yet; refusing to write "
                  << filename << std::endl;
        return false;
    }
    std::ofstream outfile(filename);
    if (!outfile.is_open()) {
        std::cerr << "Error: Cannot open file " << filename << " for writing" << std::endl;
        return false;
    }
    outfile.imbue(std::locale::classic());
    if (writtenElementIds != nullptr) writtenElementIds->clear();

    // Escribir encabezado del archivo NASTRAN
    outfile << "$ WeldFormGUI NASTRAN export" << std::endl;
    outfile << "BEGIN BULK" << std::endl;
    outfile << "MAT1    " << std::setw(8) << 1
            << formatNastranNumber(2.1e11)
            << std::setw(8) << ""
            << formatNastranNumber(0.3)
            << std::endl;
    if (m_dim == 2) {
        outfile << "PSHELL  " << std::setw(8) << 1
                << std::setw(8) << 1
                << formatNastranNumber(1.0)
                << std::endl;
    }

       
    static const std::set<int> debugNodeIds = {5, 8, 27};

    std::cout << "[Mesh::exportToNASTRAN] writing " << filename << std::endl;

    // Escribir nodos (GRID)
    for (size_t i = 0; i < m_node.size(); i++) {
        Node* node = m_node[i];
        auto pos = node->getPos();

        const int nodeId = node != nullptr ? node->getId() : static_cast<int>(i) + 1;
        if (debugNodeIds.count(nodeId) > 0) {
            std::cout << "  node " << nodeId
                      << " export=(" << pos.x << ", " << pos.y << ", " << pos.z << ")"
                      << std::endl;
        }
        
        outfile << "GRID    " 
            << std::setw(8) << nodeId  // ID del nodo (1-based)
            << std::setw(8) << ""      // CP
            << formatNastranNumber(pos[0])
            << formatNastranNumber(pos[1])
            << formatNastranNumber(pos[2]) 
            << std::endl;
    }

    // Contadores para diferentes tipos de elementos
    int cquad4Count = 0;
    int ctri3Count = 0;
    int cbarCount = 0;
    int cbeamCount = 0;
    int ctria3Count = 0;
    int ctetraCount = 0;
    int chexaCount = 0;

    // Escribir elementos
    for (size_t i = 0; i < m_elem.size(); i++) {
        Element* elem = m_elem[i];
        int numNodes = elem->getNodeCount();
        //std::string elemType = elem->getType();

//        if (elemType == "BAR" || numNodes == 2) {

        // Line elements are used by rigid 2D contact meshes and must be exported
        // even when the parent mesh dimension is 2.
        if ( numNodes == 2 && (m_dim == 1 || m_dim == 2)) {
            // Elemento barra CBAR
            outfile << "CBAR    " << std::setw(8) << elem->getId()  // EID
                    << std::setw(8) << 1          // PID
                    << std::setw(8) << elem->getNodeId(0)  // GA
                    << std::setw(8) << elem->getNodeId(1)  // GB
                    //<< ",,0.0,1.0,0.0" // Vector de orientación 
                    << std::endl;     
            cbarCount++;
            if (writtenElementIds != nullptr) (*writtenElementIds)[elem] = elem->getId();
        }
//        else if (elemType == "BEAM" || (numNodes == 2 && elemType == "BEAM")) {
            // // Elemento viga CBEAM
            // outfile << "CBEAM," << std::setw(8) << i + 1  // EID
                    // << std::setw(8) << 2           // PID
                    // << std::setw(8) << elem->getNodeId(0) + 1  // GA
                    // << std::setw(8) << elem->getNodeId(1) + 1  // GB
                    // << ",,0.0,1.0,0.0" << std::endl;     // Vector de orientación
            // cbeamCount++;
        // }
        else if (numNodes == 3 && m_dim == 2) {
            // Elemento triangular 2D CTRIA3
            outfile << "CTRIA3  " << std::setw(8) << elem->getId()  // EID
                    << std::setw(8) << 1           // PID
                    << std::setw(8) << elem->getNodeId(0)
                    << std::setw(8) << elem->getNodeId(1)
                    << std::setw(8) << elem->getNodeId(2)
                    << std::endl;
            ctri3Count++;
            if (writtenElementIds != nullptr) (*writtenElementIds)[elem] = elem->getId();
        }
        else if (numNodes == 4 && m_dim == 2) {
            // Elemento cuadrilátero 2D CQUAD4
            outfile << "CQUAD4  " << std::setw(8) << elem->getId()  // EID
                    << std::setw(8) << 1           // PID
                    << std::setw(8) << elem->getNodeId(0)
                    << std::setw(8) << elem->getNodeId(1)
                    << std::setw(8) << elem->getNodeId(2)
                    << std::setw(8) << elem->getNodeId(3)
                    << std::endl;
            cquad4Count++;
            if (writtenElementIds != nullptr) (*writtenElementIds)[elem] = elem->getId();
        }
        else if (numNodes == 4 && m_dim == 3) {
            // Elemento tetraédrico CTETRA
            outfile << "CTETRA  " << std::setw(8) << elem->getId()  // EID
                    << std::setw(8) << 5           // PID
                    << std::setw(8) << elem->getNodeId(0)
                    << std::setw(8) << elem->getNodeId(1)
                    << std::setw(8) << elem->getNodeId(2)
                    << std::setw(8) << elem->getNodeId(3)
                    << std::endl;
            ctetraCount++;
            if (writtenElementIds != nullptr) (*writtenElementIds)[elem] = elem->getId();
        }
        else if (numNodes == 8 && m_dim == 3) {
            // Elemento hexaédrico CHEXA
            outfile << "CHEXA   " << std::setw(8) << elem->getId()  // EID
                    << std::setw(8) << 6           // PID
                    << std::setw(8) << elem->getNodeId(0)
                    << std::setw(8) << elem->getNodeId(1)
                    << std::setw(8) << elem->getNodeId(2)
                    << std::setw(8) << elem->getNodeId(3)
                    << std::setw(8) << elem->getNodeId(4)
                    << std::setw(8) << elem->getNodeId(5)
                    << std::endl;
            outfile << std::setw(8) << ""
                    << std::setw(8) << elem->getNodeId(6)
                    << std::setw(8) << elem->getNodeId(7)
                    << std::endl;
            chexaCount++;
            if (writtenElementIds != nullptr) (*writtenElementIds)[elem] = elem->getId();
        }
    }
    // Escribir propiedades de elementos (PBAR, PBEAM, PSHELL, etc.)
    
    if (cbarCount > 0) {
        outfile << "PBAR    " << std::setw(8) << 1  // PID
                << std::setw(8) << 1      // MID
                << ",1.0,0.1,0.01,0.01"         // A, I1, I2, J
                << std::endl;
    }
    
    if (cbeamCount > 0) {
        outfile << "PBEAM   " << std::setw(8) << 2  // PID
                << std::setw(8) << 1       // MID
                << ",1.0,0.1,0.01,0.01"          // A, I1, I2, J
                << std::endl;
    }
    
    // Escribir materiales
    //~ outfile << "$ Materials" << std::endl;
    //~ outfile << "MAT1," << std::setw(8) << 1        // MID
            //~ << ",2.1E11,,0.3,7850.0"              // E, G, NU, RHO
            //~ << std::endl;

    //~ // Condiciones de contorno (SPC)
    //~ outfile << "$ Boundary conditions" << std::endl;
    //~ outfile << "SPC,1,123456,1" << std::endl;  // SPC set 1, todos los DOFs, node 1

    // Finalizar archivo
    outfile << "ENDDATA" << std::endl;
    
    outfile.flush();
    if (!outfile.good()) {
        std::cerr << "Error: Failed while writing NASTRAN file " << filename << std::endl;
        outfile.close();
        return false;
    }
    outfile.close();
    if (outfile.fail()) {
        std::cerr << "Error: Failed while closing NASTRAN file " << filename << std::endl;
        return false;
    }

    std::cout << "NASTRAN export completed successfully!" << std::endl;
    std::cout << "File: " << filename << std::endl;
    std::cout << "Nodes: " << m_node.size() << std::endl;
    std::cout << "Elements: " << m_elem.size() << std::endl;
    std::cout << "CBAR elements: " << cbarCount << std::endl;
    std::cout << "CBEAM elements: " << cbeamCount << std::endl;
    std::cout << "CTRIA3 elements: " << ctri3Count << std::endl;
    std::cout << "CQUAD4 elements: " << cquad4Count << std::endl;
    std::cout << "CTETRA elements: " << ctetraCount << std::endl;
    std::cout << "CHEXA elements: " << chexaCount << std::endl;

    return true;
}
