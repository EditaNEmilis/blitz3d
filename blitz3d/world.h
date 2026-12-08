
#ifndef WORLD_H
#define WORLD_H

#include <list>

#include "model.h"
#include "camera.h"
#include "light.h"
#include "mirror.h"
#include "listener.h"

class World{
public:
	//collision methods
	enum{
		COLLISION_METHOD_SPHERE=1,
		COLLISION_METHOD_POLYGON=2,
		COLLISION_METHOD_BOX=3
	};

	//collision actions
	enum{
		COLLISION_RESPONSE_NONE=0,
		COLLISION_RESPONSE_STOP=1,
		COLLISION_RESPONSE_SLIDE=2,
		COLLISION_RESPONSE_SLIDEXZ=3,
	};

	void clearCollisions();
	void addCollision( int src_type,int dest_type,int method,int response );

	void update( float elapsed );
	void capture();
	void render( float tween );

	bool checkLOS( Object *src,Object *dest );
	bool hitTest( const Line &line,float radius,Object *obj,const Transform &tf,int method,Collision *curr_coll  );
	Object *traceRay( const Line &line,float radius,ObjCollision *curr_coll );

private:
	struct CollInfo{
		int dst_type,method,response;
	};

	//One destination object in a collision bucket, with the world-space
	//bounds computed once per frame (in update()) instead of letting every
	//source object pay for them. bounds[i]/bounded[i] are indexed by
	//collision method 1..3; indexed 0 is unused. A method with bounded[i]
	//false has no cheap exact bound (Terrain, PlaneModel, ...) and must
	//always be tested. union_bounds/always feed the hash grid, which is
	//method-agnostic: an entry joins the always list if any method is
	//unbounded, because the grid has to be a superset for every query.
	//
	//version is the object's prev-version the bounds were computed from.
	//grid_version is the version at grid build time; it is never refreshed,
	//so a destination processed earlier in the update (whose prev_tform
	//endUpdate has since overwritten) still gets flagged as moved.
	struct CollEntry{
		Object *obj;
		Transform tform;		//prev tform the bounds were computed from
		Box bounds[4];
		bool bounded[4];
		//Bounds are computed lazily, one method at a time and only for
		//methods some registered CollInfo actually queries this type with.
		//valid[m] says bounds[m] holds for tform/version.
		bool valid[4];
		Box union_bounds;
		bool always;
		int version;
		int grid_version;
		CollEntry():obj(0),bounded{false,false,false,false},valid{false,false,false,false},always(true),version(-1),grid_version(-1){}
	};

	//Dense uniform grid in CSR form: cell_off[c]..cell_off[c+1] indexes
	//cell_entries for the entries overlapping cell c, with
	//c=(z*ny+y)*nx+x. A hash grid was tried first and the node-chasing
	//finds cost more per query than the hitTests they saved; a flat
	//array costs a few nanoseconds. buildGrid falls back to no grid
	//(linear AABB reject) when the cell count would be huge.
	struct Grid{
		vector<int> cell_off;	//ncells+1 prefix sums
		vector<int> cell_entries;
		int nx,ny,nz;
		vector<int> always;		//bucket indices in no cell (unbounded or huge)
		//Bucket indices whose prev_tform changed after the grid was built
		//(appended by update() as each object is processed). Their grid
		//cells are stale, so collide() adds them as candidates every query
		//and refreshes their bounds. Static destinations never appear here.
		vector<int> moved;
		vector<int> stamp;		//per-entry last query token, sized to bucket
		int stamp_token;
		float cell_size;
		Vector origin;
		bool valid;
		Grid():nx(0),ny(0),nz(0),stamp_token(0),cell_size(1),valid(false){}
		void clear(){
			cell_off.clear();
			cell_entries.clear();
			always.clear();
			moved.clear();
			stamp.clear();
			stamp_token=0;
			nx=ny=nz=0;
			valid=false;
		}
	};

	vector<CollInfo> _collInfo[1000];
	vector<CollEntry> _objsByType[1000];
	Grid _grids[1000];
	//Per-destination-type bitmask (1<<method) of the methods any registered
	//CollInfo targets it with, rebuilt at the top of update(). Drives lazy
	//bounds and the grid union bound, so both only pay for queried methods.
	int _methodMask[1000];

	void collide( Object *src );
	void buildGrid( int type );

	static void computeMethodBound( Object *obj,const Transform &tf,int method,Box &out,bool &bounded );
	static void computeEntryBounds( CollEntry &e );
	static void refreshEntry( CollEntry &e );
	static void ensureBound( CollEntry &e,int method );
	static void ensureUnion( CollEntry &e,int mask );
	void render( Camera *c,Mirror *m );
	void render( Model *m,const RenderContext &rc );
	void flushTransparent();

};

#endif
