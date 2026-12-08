
#include "std.h"
#include <algorithm>
#include <climits>
#include <cmath>
#include <queue>
#include "world.h"

//0=tris compared for collision
//1=max proj err of terrain
//2=terrain max tris (terrainrep)
//3=draw calls this RenderWorld (gxScene::render)
//4=render-state + texture-stage writes this RenderWorld (gxScene)
//5=models culled this RenderWorld (MeshModel::render)
//6=grid cells walked by World::collide (last update)
//7=candidates tested by World::collide (last update)
//8=hitTest calls from World::collide (last update)
//9=hash-grid queries issued by World::collide (last update)
float stats3d[10];

extern gxScene *gx_scene;
extern gxRuntime *gx_runtime;

static vector<Object*> _enabled,_visible;

static void enumEnabled(){
	_enabled.clear();
	for( Entity *e=Entity::orphans();e;e=e->successor() ){
		e->enumEnabled( _enabled );
	}
}

static void enumVisible(){
	_visible.clear();
	for( Entity *e=Entity::orphans();e;e=e->successor() ){
		e->enumVisible( _visible );
	}
}

/******************************* Update *******************************/

static vector<Object*> _objsByType[1000];

// Types whose _objsByType bucket was filled this frame. A scene uses a
// handful of collision types out of the 1000 the engine allows, so clearing
// all 1000 buckets every frame is 1000 calls for almost no work. Fixed
// storage rather than a vector: no allocation on the per-frame path.
static int _usedTypes[1000];
static int _usedTypeCount;

//Hash-grid cell coordinate of v along one axis.
static int cellCoord( float v,float origin,float cell_size ){
	return (int)floorf( (v-origin)/cell_size );
}

//Exact AABB of an affinely transformed box, from centre and row sums of
//absolute matrix entries. Matrix rows in this engine are (i.x,j.x,k.x),
//(i.y,j.y,k.y), (i.z,j.z,k.z) - see Matrix::operator*(Vector). Cheaper than
//transforming 8 corners and tighter-or-equal than Box::operator* by
//construction (it is the same hull, computed analytically).
static Box transformBoxAABB( const Transform &tf,const Box &b ){
	Vector c=b.centre();
	Vector h((b.b.x-b.a.x)*.5f,(b.b.y-b.a.y)*.5f,(b.b.z-b.a.z)*.5f);
	Vector nc=tf*c;
	Vector nh(
		fabsf(tf.m.i.x)*h.x+fabsf(tf.m.j.x)*h.y+fabsf(tf.m.k.x)*h.z,
		fabsf(tf.m.i.y)*h.x+fabsf(tf.m.j.y)*h.y+fabsf(tf.m.k.y)*h.z,
		fabsf(tf.m.i.z)*h.x+fabsf(tf.m.j.z)*h.y+fabsf(tf.m.k.z)*h.z );
	return Box( Vector(nc.x-nh.x,nc.y-nh.y,nc.z-nh.z),Vector(nc.x+nh.x,nc.y+nh.y,nc.z+nh.z) );
}

//World-space bound of the geometry hitTest(obj, method) can actually report
//a hit against, transformed by tf. Bounded=false means no such cheap bound
//exists (polygon tests against non-MeshModel geometry, unknown methods), and
//callers must treat the object as an always-candidate rather than reject it.
//
//Sphere: hitTest tests a ball of radii.x around tf.v in world space, so the
//bound is that ball's AABB - exact, no transform involved.
//Box: hitTest normalises tf's basis columns and inverts that, so the tested
//geometry is the collision box under tf AND under the rotation-only tf.
//A sphere around tf.v covering both corner sets covers either reading,
//including the scale<1 case where tf*box alone would be too small.
//Polygon: MeshCollider tests object-space vertices inside the mesh bounds,
//and tf*bounds is a superset of tf*vertices, so overlap is preserved.
void World::computeMethodBound( Object *obj,const Transform &tf,int method,Box &out,bool &bounded ){

	bounded=false;

	switch( method ){

	case COLLISION_METHOD_SPHERE:{
		out=Box( tf.v );
		out.expand( fabsf( obj->getCollisionRadii().x )+COLLISION_EPSILON );
		bounded=true;
	}break;

	case COLLISION_METHOD_BOX:{
		const Box &cb=obj->getCollisionBox();
		Box b1=tf*cb;
		Matrix rm;
		rm.i=tf.m.i.length()>EPSILON ? tf.m.i.normalized() : Vector(1,0,0);
		rm.j=tf.m.j.length()>EPSILON ? tf.m.j.normalized() : Vector(0,1,0);
		rm.k=tf.m.k.length()>EPSILON ? tf.m.k.normalized() : Vector(0,0,1);
		Transform rt( rm,tf.v );
		Box b2=rt*cb;
		float r=0;
		for( int k=0;k<8;++k ){
			float d=(b1.corner(k)-tf.v).length();
			if( d>r ) r=d;
			d=(b2.corner(k)-tf.v).length();
			if( d>r ) r=d;
		}
		out=Box( tf.v );
		out.expand( r+COLLISION_EPSILON );
		bounded=true;
	}break;

	case COLLISION_METHOD_POLYGON:{
		Model *m=obj->getModel();
		Box local;
		if( !m || !m->getLocalBounds(local) ) return;
		out=transformBoxAABB( tf,local );
		float ext=out.width();
		if( out.height()>ext ) ext=out.height();
		if( out.depth()>ext ) ext=out.depth();
		out.expand( COLLISION_EPSILON+ext*1e-4f );
		bounded=true;
	}break;

	}
}

//Snapshots tform/version and invalidates every method bound. The bounds
//themselves are computed lazily by ensureBound(), only for methods a
//registered CollInfo queries this entry's type with this frame - computing
//all three per object per frame (the box bound alone transforms 16 corners
//and takes 16 square roots) cost more than the broadphase saved.
void World::computeEntryBounds( CollEntry &e ){
	e.tform=e.obj->getPrevWorldTform();
	e.version=e.obj->getPrevVersion();
	e.valid[0]=e.valid[1]=e.valid[2]=e.valid[3]=false;
	e.bounded[0]=e.bounded[1]=e.bounded[2]=e.bounded[3]=false;
	e.always=true;
}

void World::refreshEntry( CollEntry &e ){
	//grid_version deliberately untouched: the grid still holds this entry at
	//its old cells, and the moved-entry scan keys off grid_version.
	computeEntryBounds( e );
}

void World::ensureBound( CollEntry &e,int method ){
	if( e.version!=e.obj->getPrevVersion() ) refreshEntry(e);
	if( method>=1 && method<=3 && !e.valid[method] ){
		computeMethodBound( e.obj,e.tform,method,e.bounds[method],e.bounded[method] );
		e.valid[method]=true;
	}
}

void World::ensureUnion( CollEntry &e,int mask ){
	if( e.version!=e.obj->getPrevVersion() ) refreshEntry(e);
	Box u;
	bool have=false;
	bool always=false;
	for( int method=1;method<=3;++method ){
		if( !(mask&(1<<method)) ) continue;
		ensureBound( e,method );
		if( !e.bounded[method] ){
			always=true;
		}else if( !have ){
			u=e.bounds[method];
			have=true;
		}else{
			u.update( e.bounds[method] );
		}
	}
	e.union_bounds=u;
	//One unbounded queried method puts the entry on the always list for
	//every grid query. Methods nobody queries this frame don't count.
	e.always=always || !have;
}

void World::buildGrid( int type ){

	Grid &g=_grids[type];
	g.clear();

	vector<CollEntry> &bucket=_objsByType[type];
	int n=bucket.size();

	int mask=_methodMask[type];
	if( !mask ) return;	//nothing queries this type this frame

	Box all;
	bool have=false;
	int n_bounded=0;
	for( int i=0;i<n;++i ){
		CollEntry &e=bucket[i];
		e.grid_version=e.version;
		ensureUnion( e,mask );
		if( e.always ) continue;
		if( !have ){ all=e.union_bounds;have=true; }
		else all.update( e.union_bounds );
		++n_bounded;
	}
	if( !have || !n_bounded ) return;

	float ext=all.width();
	if( all.height()>ext ) ext=all.height();
	if( all.depth()>ext ) ext=all.depth();
	if( !(ext>0) || !std::isfinite((double)ext) ) return;

	double vol=(double)all.width()*(double)all.height()*(double)all.depth();
	double cs=vol>0 ? pow( vol/n_bounded,1.0/3.0 ) : (double)ext/16.0;
	if( !(cs>0) || !std::isfinite(cs) ) cs=(double)ext/16.0;
	double min_cs=(double)ext/512.0,max_cs=(double)ext/2.0;
	if( cs<min_cs ) cs=min_cs;
	if( cs>max_cs ) cs=max_cs;

	g.cell_size=(float)cs;
	g.origin=all.a;
	g.stamp.assign( n,0 );
	g.stamp_token=0;

	//Dense dimensions. Cell size comes from volume/entry-count, so the
	//cell count normally lands near the entry count; the cap only bites
	//on pathological distributions, where no grid (linear reject) is the
	//safer answer than an enormous flat array.
	double dnx=floor( (double)all.width()/cs )+1;
	double dny=floor( (double)all.height()/cs )+1;
	double dnz=floor( (double)all.depth()/cs )+1;
	double dcells=dnx*dny*dnz;
	if( !(dcells>=1) || dcells>1048576 ) return;
	g.nx=(int)dnx;g.ny=(int)dny;g.nz=(int)dnz;
	int ncells=g.nx*g.ny*g.nz;

	//Count insertions per cell (cell_off shifted by one for prefix sums).
	//Entries spanning >512 cells (a level-sized mesh) go to the always
	//list instead; they cost one hitTest per query and stay correct.
	g.cell_off.assign( ncells+1,0 );
	long long total=0;
	for( int i=0;i<n;++i ){
		CollEntry &e=bucket[i];
		if( e.always ){ g.always.push_back(i);continue; }
		int x0=cellCoord( e.union_bounds.a.x,g.origin.x,g.cell_size );
		int x1=cellCoord( e.union_bounds.b.x,g.origin.x,g.cell_size );
		int y0=cellCoord( e.union_bounds.a.y,g.origin.y,g.cell_size );
		int y1=cellCoord( e.union_bounds.b.y,g.origin.y,g.cell_size );
		int z0=cellCoord( e.union_bounds.a.z,g.origin.z,g.cell_size );
		int z1=cellCoord( e.union_bounds.b.z,g.origin.z,g.cell_size );
		if( x0<0 ) x0=0;if( y0<0 ) y0=0;if( z0<0 ) z0=0;
		if( x1>=g.nx ) x1=g.nx-1;
		if( y1>=g.ny ) y1=g.ny-1;
		if( z1>=g.nz ) z1=g.nz-1;
		double cnt=(double)(x1-x0+1)*(double)(y1-y0+1)*(double)(z1-z0+1);
		if( cnt>512 ){ g.always.push_back(i);continue; }
		total+=(long long)cnt;
		if( total>16777216 ){ g.cell_off.clear();g.always.clear();return; }
		for( int z=z0;z<=z1;++z )
		for( int y=y0;y<=y1;++y )
		for( int x=x0;x<=x1;++x ){
			g.cell_off[(z*g.ny+y)*g.nx+x+1]++;
		}
	}

	for( int c=0;c<ncells;++c ) g.cell_off[c+1]+=g.cell_off[c];
	g.cell_entries.assign( (size_t)g.cell_off[ncells],0 );

	//Fill, using a cursor copy of the offsets.
	vector<int> cur( g.cell_off.begin(),g.cell_off.end()-1 );
	for( int i=0;i<n;++i ){
		CollEntry &e=bucket[i];
		if( e.always ) continue;
		int x0=cellCoord( e.union_bounds.a.x,g.origin.x,g.cell_size );
		int x1=cellCoord( e.union_bounds.b.x,g.origin.x,g.cell_size );
		int y0=cellCoord( e.union_bounds.a.y,g.origin.y,g.cell_size );
		int y1=cellCoord( e.union_bounds.b.y,g.origin.y,g.cell_size );
		int z0=cellCoord( e.union_bounds.a.z,g.origin.z,g.cell_size );
		int z1=cellCoord( e.union_bounds.b.z,g.origin.z,g.cell_size );
		if( x0<0 ) x0=0;if( y0<0 ) y0=0;if( z0<0 ) z0=0;
		if( x1>=g.nx ) x1=g.nx-1;
		if( y1>=g.ny ) y1=g.ny-1;
		if( z1>=g.nz ) z1=g.nz-1;
		double cnt=(double)(x1-x0+1)*(double)(y1-y0+1)*(double)(z1-z0+1);
		if( cnt>512 ) continue;	//already on the always list
		for( int z=z0;z<=z1;++z )
		for( int y=y0;y<=y1;++y )
		for( int x=x0;x<=x1;++x ){
			int c=(z*g.ny+y)*g.nx+x;
			g.cell_entries[cur[c]++]=i;
		}
	}

	g.valid=true;
}

static vector<ObjCollision*> free_colls,used_colls;

static ObjCollision *allocObjColl( Object *with,const Vector &coords,const Collision &coll ){
	ObjCollision *c;
	if( free_colls.size() ){
		c=free_colls.back();
		free_colls.pop_back();
	}else{
		c=new ObjCollision();
	}
	used_colls.push_back( c );
	c->with=with;
	c->coords=coords;
	c->collision=coll;
	return c;
}

static void collided( Object *src,Object *dest,const Line &line,const Collision &coll,float y_scale ){

	ObjCollision *c;
	const Vector &coords=line*coll.time-coll.normal*src->getCollisionRadii().x;

	c=allocObjColl( dest,coords,coll );
	c->coords.y*=y_scale;
	src->addCollision( c );

	c=allocObjColl( src,coords,coll );
	c->coords.y*=y_scale;
	dest->addCollision( c );
}

void World::clearCollisions(){
	for( int k=0;k<1000;++k ){
		_collInfo[k].clear();
	}
}

void World::addCollision( int src_type,int dst_type,int method,int response ){

	vector<CollInfo> &info=_collInfo[src_type];
	for( int k=0;k<info.size();++k ){
		const CollInfo &t=info[k];
		if( dst_type==t.dst_type ) return;
	}

	CollInfo co={dst_type,method,response};
	_collInfo[src_type].push_back(co);
}

bool World::hitTest( const Line &line,float radius,Object *obj,const Transform &tf,int method,Collision *curr_coll  ){
	switch( method ){
	case COLLISION_METHOD_SPHERE:
		return curr_coll->sphereCollide( line,radius,tf.v,obj->getCollisionRadii().x );
	case COLLISION_METHOD_POLYGON:
		return obj->collide( line,radius,curr_coll,tf );
	case COLLISION_METHOD_BOX:
		Transform t=tf;
		t.m.i.normalize();t.m.j.normalize();t.m.k.normalize();
		if( curr_coll->boxCollide( ~t*line,radius,obj->getCollisionBox() ) ){
			curr_coll->normal=t.m*curr_coll->normal;
			return true;
		}
	}
	return false;
}

bool World::checkLOS( Object *src,Object *dest ){

	enumEnabled();

	Object *coll_obj=0;
	Collision curr_coll;

	Line line( src->getWorldPosition(),dest->getWorldPosition()-src->getWorldPosition() );

	vector<Object*>::const_iterator it;

	for( it=_enabled.begin();it!=_enabled.end();++it ){
		Object *obj=*it;

		if( obj==src || obj==dest || !obj->getPickGeometry() || !obj->getObscurer() ) continue;

		//Broadphase reject: only ever skips objects that cannot be hit, and
		//hitTest still sees the live transform for everything that passes.
		{
			Box bounds;
			bool bounded;
			computeMethodBound( obj,obj->getWorldTform(),obj->getPickGeometry(),bounds,bounded );
			if( bounded ){
				Box q( line );
				q.expand( COLLISION_EPSILON );
				if( !q.overlaps(bounds) ) continue;
			}
		}

		if( hitTest( line,0,obj,obj->getWorldTform(),obj->getPickGeometry(),&curr_coll ) ){
			return false;
		}
	}
	return true;
}

Object *World::traceRay( const Line &line,float radius,ObjCollision *curr_coll ){

	enumEnabled();

	Object *coll_obj=0;

	vector<Object*>::const_iterator it;
	for( it=_enabled.begin();it!=_enabled.end();++it ){
		Object *obj=*it;

		if( !obj->getPickGeometry() ) continue;

		//Broadphase reject, as in checkLOS. Iteration order is unchanged, so
		//traceRay still returns the last object that reports a hit.
		{
			Box bounds;
			bool bounded;
			computeMethodBound( obj,obj->getWorldTform(),obj->getPickGeometry(),bounds,bounded );
			if( bounded ){
				Box q( line );
				float qrad=radius;
				if( obj->getPickGeometry()==COLLISION_METHOD_BOX ) qrad=radius*2;
				q.expand( qrad+COLLISION_EPSILON );
				if( !q.overlaps(bounds) ) continue;
			}
		}

		if( hitTest( line,radius,obj,obj->getWorldTform(),obj->getPickGeometry(),&curr_coll->collision ) ){
			coll_obj=obj;
		}
	}
	if( curr_coll->with=coll_obj ){
		curr_coll->coords=line*curr_coll->collision.time-curr_coll->collision.normal*radius;
	}
	return coll_obj;
}

//
// NEW VERSION
//
void World::collide( Object *src ){

	static const int MAX_HITS=10;

	Vector dv=src->getWorldTform().v;
	Vector sv=src->getPrevWorldTform().v;

	if( sv==dv ){
		if( dv.x!=sv.x || dv.y!=sv.y || dv.z!=sv.z ){
			src->setWorldPosition( sv );
		}
		return;
	}

	Vector panic=sv;

	static Transform y_tform;

	const Vector &radii=src->getCollisionRadii();

	float radius=radii.x,inv_y_scale;
	float y_scale=inv_y_scale=y_tform.m.j.y=1;

	if( radii.x!=radii.y ){
		y_scale=y_tform.m.j.y=radius/radii.y;
		inv_y_scale=1/y_scale;
		sv.y*=y_scale;
		dv.y*=y_scale;
	}

	int n_hit=0;
	Plane planes[2];
	Line coll_line( sv,dv-sv );
	Vector dir=coll_line.d;

	float td=coll_line.d.length();
	float td_xz=Vector( coll_line.d.x,0,coll_line.d.z ).length();

	const vector<CollInfo> &collinfos=_collInfo[src->getCollisionType()];

	int hits=0;
	vector<int> cand;
	cand.reserve( 256 );
	for(;;){

		Collision coll;
		Object *coll_obj=0;
		vector<CollInfo>::const_iterator coll_it,coll_info;

		for( coll_it=collinfos.begin();coll_it!=collinfos.end();++coll_it ){

			const vector<CollEntry> &dst_bucket=_objsByType[coll_it->dst_type];
			int n_dst=dst_bucket.size();

			//Swept query box for this rescan. Every hit appends a slide plane
			//and shrinks coll_line, so it is rebuilt per collinfo per pass.
			Box query( coll_line );
			float qrad=radius;
			if( coll_it->method==COLLISION_METHOD_BOX ) qrad=radius*2;
			query.expand( qrad+COLLISION_EPSILON );

			cand.clear();

			//Broadphase candidate generation. Results are sorted into bucket
			//order before testing, because collide keeps the LAST hit in
			//bucket order, not the nearest - the order is observable.
			bool use_grid=( y_scale==1 && _grids[coll_it->dst_type].valid );
			if( use_grid ) stats3d[9]++;

			if( use_grid ){

				Grid &grid=_grids[coll_it->dst_type];
				if( ++grid.stamp_token==INT_MAX ){
					for( int k=0;k<grid.stamp.size();++k ) grid.stamp[k]=0;
					grid.stamp_token=1;
				}
				int tok=grid.stamp_token;

				double dx0=floor( ((double)query.a.x-grid.origin.x)/grid.cell_size );
				double dx1=floor( ((double)query.b.x-grid.origin.x)/grid.cell_size );
				double dy0=floor( ((double)query.a.y-grid.origin.y)/grid.cell_size );
				double dy1=floor( ((double)query.b.y-grid.origin.y)/grid.cell_size );
				double dz0=floor( ((double)query.a.z-grid.origin.z)/grid.cell_size );
				double dz1=floor( ((double)query.b.z-grid.origin.z)/grid.cell_size );

				//Clamp to the grid; anything outside its extent holds no
				//entries by construction (origin/all cover every bound).
				if( dx0<0 ) dx0=0;if( dy0<0 ) dy0=0;if( dz0<0 ) dz0=0;
				if( dx1>=grid.nx ) dx1=grid.nx-1;
				if( dy1>=grid.ny ) dy1=grid.ny-1;
				if( dz1>=grid.nz ) dz1=grid.nz-1;
				double ncells_clamped=(dx1-dx0+1)*(dy1-dy0+1)*(dz1-dz0+1);

				if( ncells_clamped>0 && ncells_clamped<=8192 ){

					stats3d[6]+=ncells_clamped;

					for( int cz=(int)dz0;cz<=(int)dz1;++cz )
					for( int cy=(int)dy0;cy<=(int)dy1;++cy )
					for( int cx=(int)dx0;cx<=(int)dx1;++cx ){
						int c=(cz*grid.ny+cy)*grid.nx+cx;
						for( int k=grid.cell_off[c];k<grid.cell_off[c+1];++k ){
							int idx=grid.cell_entries[k];
							if( grid.stamp[idx]!=tok ){
								grid.stamp[idx]=tok;
								cand.push_back(idx);
							}
						}
					}

					for( int k=0;k<grid.always.size();++k ){
						int idx=grid.always[k];
						if( grid.stamp[idx]!=tok ){
							grid.stamp[idx]=tok;
							cand.push_back(idx);
						}
					}

					//Destinations processed earlier this update have had their
					//prev_tform overwritten by endUpdate, so their grid cells
					//are stale. update() recorded them in grid.moved as it
					//went; they join the candidates and their bounds refresh.
					//(Entries moved before the grid was built cannot happen:
					//buildGrid runs before any beginUpdate/endUpdate.)
					for( int mi=0;mi<grid.moved.size();++mi ){
						int i=grid.moved[mi];
						CollEntry &e=const_cast<CollEntry&>(dst_bucket[i]);
						if( e.version!=e.obj->getPrevVersion() ) refreshEntry(e);
						if( grid.stamp[i]!=tok ){
							grid.stamp[i]=tok;
							cand.push_back(i);
						}
					}

					std::sort( cand.begin(),cand.end() );

				}else{
					use_grid=false;
				}
			}

			if( !use_grid ){
				//Linear path: every entry is a candidate, the per-method
				//bound reject below does the pruning.
				cand.clear();
				for( int i=0;i<n_dst;++i ) cand.push_back(i);
			}

			for( int ci=0;ci<cand.size();++ci ){

				stats3d[7]++;
				CollEntry &entry=const_cast<CollEntry&>(dst_bucket[cand[ci]]);
				Object *dst=entry.obj;

				if( src==dst ) continue;

				int method=coll_it->method;
				ensureBound( entry,method );

				if( method>=1 && method<=3 && entry.bounded[method] ){
					Box b=entry.bounds[method];
					if( y_scale!=1 ){
						//Bounds were computed unscaled; the query line is in
						//space scaled by y_scale about the origin.
						float y0=b.a.y*y_scale,y1=b.b.y*y_scale;
						b.a.y=y0<y1?y0:y1;
						b.b.y=y0<y1?y1:y0;
					}
					if( !query.overlaps(b) ) continue;
				}

				const Transform &dst_tform=dst->getPrevWorldTform();

				stats3d[8]++;
				if( y_scale==1 ){
					if( hitTest( 
					coll_line,radius,dst,dst_tform,
					coll_it->method,&coll ) ){
						coll_obj=dst;
						coll_info=coll_it;
					}
				}else{
					if( hitTest( 
					coll_line,radius,dst,y_tform * dst_tform,
					coll_it->method,&coll ) ){
						coll_obj=dst;
						coll_info=coll_it;
					}
				}
			}
		}
		if( !coll_obj ) break;

		//register collision
		if( ++hits==MAX_HITS ){
//			exit(0);
			break;
		}

		collided( src,coll_obj,coll_line,coll,inv_y_scale );

		Plane coll_plane( coll_line*coll.time,coll.normal );

		coll_plane.d-=COLLISION_EPSILON;
		coll.time=coll_plane.t_intersect( coll_line );

		if( coll.time>0 ){// && fabs(coll.normal.dot( coll_line.d ))>EPSILON ){
			//update source position - ONLY IF AHEAD!
			sv=coll_line*coll.time;
			td*=1-coll.time;
			td_xz*=1-coll.time;
		}

		if( coll_info->response==COLLISION_RESPONSE_STOP ){
			dv=sv;
			break;
		}

		//find nearest point on plane to dest
		Vector nv=coll_plane.nearest( dv );

		if( n_hit==0 ){
			dv=nv;
		}else if( n_hit==1 ){
			if( planes[0].distance(nv)>=0 ){
				dv=nv;n_hit=0;
			}else if( fabs( planes[0].n.dot( coll_plane.n ) )<1-EPSILON ){
				dv=coll_plane.intersect( planes[0] ).nearest( dv );
			}else{
				//SQUISHED!
				//exit(0);
				hits=MAX_HITS;break;
			}
		}else if( planes[0].distance(nv)>=0 && planes[1].distance(nv)>=0 ){
			dv=nv;n_hit=0;
		}else{
			dv=sv;break;
		}

		Vector dd( dv-sv );

		//going behind initial direction? really necessary?
		if( dd.dot( dir )<=0 ){ dv=sv;break; }

		if( coll_info->response==COLLISION_RESPONSE_SLIDE ){
			float d=dd.length();
			if( d<=EPSILON ){ dv=sv;break; }
			if( d>td ) dd*=td/d;
		}else if( coll_info->response==COLLISION_RESPONSE_SLIDEXZ ){
			float d=Vector( dd.x,0,dd.z ).length();
			if( d<=EPSILON ){ dv=sv;break; }
			if( d>td_xz ) dd*=td_xz/d;
		}

		coll_line.o=sv;
		coll_line.d=dd;dv=sv+dd;
		planes[n_hit++]=coll_plane;
	}

	if( hits ){
		if( hits<MAX_HITS ){
			dv.y*=inv_y_scale;
			src->setWorldPosition( dv );
		}else{
			src->setWorldPosition( panic );
		}
	}
}

/*
//
// OLD VERSION
//
void World::collide( Object *src ){

	static const int MAX_HITS=100;

	Vector dv=src->getWorldTform().v;
	Vector sv=src->getPrevWorldTform().v;

	if( sv==dv ){
		if( dv.x!=sv.x || dv.y!=sv.y || dv.z!=sv.z ){
			src->setWorldPosition( sv );
		}
		return;
	}

	Vector panic=sv;

	static Transform y_tform;

	const Vector &radii=src->getCollisionRadii();

	float radius=radii.x,inv_y_scale;
	float y_scale=inv_y_scale=y_tform.m.j.y=1;

	if( radii.x!=radii.y ){
		y_scale=y_tform.m.j.y=radius/radii.y;
		inv_y_scale=1/y_scale;
		sv.y*=y_scale;
		dv.y*=y_scale;
	}

	int n_hit=0;
	Plane planes[2];
	Line coll_line( sv,dv-sv );
	Vector dir=coll_line.d;

	float td=coll_line.d.length();
	float td_xz=Vector( coll_line.d.x,0,coll_line.d.z ).length();

	const vector<CollInfo> &collinfos=_collInfo[src->getCollisionType()];

	int hits=0;
	while( hits<MAX_HITS ){

		Collision coll;
		Object *coll_obj=0;
		vector<CollInfo>::const_iterator coll_it,coll_info;

		for( coll_it=collinfos.begin();coll_it!=collinfos.end();++coll_it ){

			vector<Object*>::const_iterator dst_it;
			
			const vector<Object*> &dst_objs=_objsByType[coll_it->dst_type];

			for( dst_it=dst_objs.begin();dst_it!=dst_objs.end();++dst_it ){

				Object *dst=*dst_it;

				if( src==dst ) continue;

				const Transform &dst_tform=dst->getPrevWorldTform();

				if( y_scale==1 ){

					if( hitTest( 
					coll_line,radius,dst,dst_tform,
					coll_it->method,&coll ) ){
						coll_obj=dst;
						coll_info=coll_it;
					}
				}else{

					if( hitTest( 
					coll_line,radius,dst,y_tform * dst_tform,
					coll_it->method,&coll ) ){
						coll_obj=dst;
						coll_info=coll_it;
					}
				}
			}
		}
		if( !coll_obj ) break;

		//register collision
		++hits;
		collided( src,coll_obj,coll_line,coll,inv_y_scale );

		//create collision plane
		Plane coll_plane( coll_line*coll.time,coll.normal );

		//move plane out a bit (cough)
		coll_plane.d-=.001f;

		if( fabs(coll.normal.dot( coll_line.d ))>EPSILON ){
			float t=coll_plane.t_intersect( coll_line );
			//update source position - ONLY IF AHEAD!
			if( t>0 ){
				sv=coll_line*t;
				td*=1-coll.time;
				td_xz*=1-coll.time;
			}
		}

		//STOP?
		if( coll_info->response==COLLISION_RESPONSE_STOP ){
			dv=sv;
			break; 
		}

		//find nearest point on plane to dest
		Vector nv=coll_plane.nearest( dv );

		//SLIDE!
		if( n_hit==0 ){
			dv=nv;
		}else if( n_hit==1 ){
			if( planes[0].distance(nv)>=0 ){
				dv=nv;n_hit=0;
			}else if( fabs( planes[0].n.dot( coll_plane.n ) )<1-EPSILON ){
				dv=coll_plane.intersect( planes[0] ).nearest( dv );
			}else{
				hits=MAX_HITS;break;
			}
		}else if( planes[0].distance(nv)>=0 && planes[1].distance(nv)>=0 ){
			dv=nv;n_hit=0;
		}else{
			dv=sv;break;
		}

		Vector dd( dv-sv );

		//going behind initial direction? really necessary?
		if( dd.dot( dir )<=0 ){ dv=sv;break; }

		if( coll_info->response==COLLISION_RESPONSE_SLIDE ){
			float d=dd.length();
			if( d<=EPSILON ){ dv=sv;break; }
			if( d>td ) dd*=td/d;
		}else if( coll_info->response==COLLISION_RESPONSE_SLIDEXZ ){
			float d=Vector( dd.x,0,dd.z ).length();
			if( d<=EPSILON ){ dv=sv;break; }
			if( d>td_xz ) dd*=td_xz/d;
		}

		coll_line.o=sv;
		coll_line.d=dd;dv=sv+dd;
		planes[n_hit++]=coll_plane;
	}

	if( hits ){
		if( hits<MAX_HITS ){
			dv.y*=inv_y_scale;
			src->setWorldPosition( dv );
		}else{
			src->setWorldPosition( panic );
		}
	}
}
*/

void World::update( float elapsed ){

	stats3d[0]=0;
	//Broadphase counters, read back through Stats3D(): 7 candidates tested,
	//8 hitTest calls from collide(), 9 grid queries.
	stats3d[6]=0;
	stats3d[7]=0;
	stats3d[8]=0;
	stats3d[9]=0;

	for( ;used_colls.size();used_colls.pop_back() ){
		free_colls.push_back( used_colls.back() );
	}

	enumEnabled();

	vector<Object*>::const_iterator it;
	for( it=_enabled.begin();it!=_enabled.end();++it ){
		Object *o=*it;

		if( int n=o->getCollisionType() ){
			//buckets are emptied at the end of the previous update, so an
			//empty bucket here is one that has not been used yet this frame
			if( !_objsByType[n].size() ){
				_usedTypes[_usedTypeCount++]=n;
			}
			//Snapshot bounds from prev_tform, which collide() tests against.
			//If this object is processed before a later collide() in the same
			//update, endUpdate rewrites prev_tform and the version check in
			//collide() refreshes the entry - bounds never silently go stale.
			CollEntry e;
			e.obj=o;
			computeEntryBounds(e);
			e.grid_version=e.version;
			_objsByType[n].push_back(e);
			o->setBucketIndex( _objsByType[n].size()-1 );
		}
	}

	//Which methods does anything query each destination type with? Drives
	//lazy bounds and grid unions, so neither pays for unqueried methods.
	for( int t=0;t<1000;++t ) _methodMask[t]=0;
	for( int t=0;t<1000;++t ){
		const vector<CollInfo> &infos=_collInfo[t];
		for( int k=0;k<infos.size();++k ){
			int m=infos[k].method;
			if( m>=1 && m<=3 ) _methodMask[infos[k].dst_type]|=(1<<m);
		}
	}

	//Hash grids for the buckets big enough to need one. Built from the same
	//snapshot bounds; the moved-entry scan in collide() covers entries whose
	//prev_tform changes after this point.
	for( int k=0;k<_usedTypeCount;++k ){
		int n=_usedTypes[k];
		if( _objsByType[n].size()>=256 ) buildGrid( n );
	}

	for( it=_enabled.begin();it!=_enabled.end();++it ){
		Object *o=*it;

		int ver=o->getPrevVersion();

		o->beginUpdate( elapsed );

		if( o->getCollisionType() ) collide( o );

		o->endUpdate();

		//If endUpdate moved prev_tform, this object's collision-bucket
		//entry (if any) is now stale in its grid. Record it once, here,
		//so collide() can pick it up without scanning the whole bucket
		//per query - that scan cost more than the broadphase saved.
		if( o->getPrevVersion()!=ver ){
			int t=o->getCollisionType();
			if( t>0 && t<1000 && _grids[t].valid ){
				int idx=o->getBucketIndex();
				vector<CollEntry> &bucket=_objsByType[t];
				if( idx>=0 && idx<(int)bucket.size() && bucket[idx].obj==o ){
					_grids[t].moved.push_back(idx);
				}
			}
		}
	}

	//k-- evaluates the old value, so this visits every recorded index
	//including 0. The --k form skips index 0, which would leave the
	//first-used type's bucket holding last frame's objects forever:
	//they would never be cleared, would be re-pushed every frame and
	//would collide things that are no longer there.
	for( int k=_usedTypeCount;k--; ){
		_objsByType[_usedTypes[k]].clear();
		_grids[_usedTypes[k]].clear();
	}
	_usedTypeCount=0;
}

/****************************** Render *********************************/

static Transform cam_tform;		//current camera transform

static vector<gxLight*> _lights;
static vector<Mirror*> _mirrors;
static vector<Listener*> _listeners;

struct OrderComp{
	bool operator()( Object *a,Object *b ){
		return a->getOrder()<b->getOrder();
	}
};

struct TransComp{
	bool operator()( Model *a,Model *b )const{
		//squared distance. Vector::distance is a sqrtf and sqrtf is
		//monotonic on non-negative input, so this orders bit-for-bit
		//identically to the distance comparison it replaces - without the
		//two square roots per comparison of an O(n log n) sort that runs
		//per camera per mirror per frame.
		Vector da=a->getRenderTform().v-cam_tform.v;
		Vector db=b->getRenderTform().v-cam_tform.v;
		return da.dot(da)<db.dot(db);
	}
};

static vector<Model*> ord_mods,unord_mods;

static priority_queue<Model*,vector<Model*>,OrderComp> ord_que;

static priority_queue<Camera*,vector<Camera*>,OrderComp> cam_que;

static priority_queue<Model*,vector<Model*>,TransComp> transparents;

void World::capture(){

	enumVisible();

	vector<Object*>::const_iterator it;
	for( it=_visible.begin();it!=_visible.end();++it ){
		(*it)->capture();
	}
}

void World::render( float tween ){

	//Models culled this frame, read back through Stats3D(5).
	stats3d[5]=0;

	//set render tweens, and build ordered and unordered model lists...
	ord_mods.clear();
	unord_mods.clear();

	_visible.clear();
	_lights.clear();
	_mirrors.clear();
	_listeners.clear();

	enumVisible();

	vector<Object*>::const_iterator it;
	for( it=_visible.begin();it!=_visible.end();++it ){
		Object *o=*it;

		if( !o->beginRender(tween) ) continue;

		if( Light *t=o->getLight() ) _lights.push_back(t->getGxLight());
		else if( Camera *t=o->getCamera() ) cam_que.push(t);
		else if( Mirror *t=o->getMirror() ) _mirrors.push_back(t);
		else if( Listener *t=o->getListener() ) _listeners.push_back(t);
		else if( Model *t=o->getModel() ){
			if( t->getOrder() ) ord_que.push( t );
			else unord_mods.push_back( t );
		}
	}

	for( ;ord_que.size();ord_que.pop() ) ord_mods.push_back( ord_que.top() );

//	gx_runtime->debugLog( "RenderWorld" );

	if( !gx_scene->begin( _lights ) ) return;

	for( ;cam_que.size();cam_que.pop() ){

		Camera *cam=cam_que.top();

		if( !cam->beginRenderFrame() ) continue;

		vector<Mirror*>::const_iterator mir_it;
		for( mir_it=_mirrors.begin();mir_it!=_mirrors.end();++mir_it ){
			render( cam,*mir_it );
		}

		render( cam,0 );
	}

	gx_scene->end();

//	gx_runtime->debugLog( "End RenderWorld" );

	vector<Listener*>::const_iterator lis_it;
	for( lis_it=_listeners.begin();lis_it!=_listeners.end();++lis_it ){
		(*lis_it)->renderListener();
	}
}

void World::render( Camera *cam,Mirror *mirror ){

	if( mirror ){
		const Transform &t=mirror->getRenderTform();
		cam_tform=t * Transform( scaleMatrix( 1,-1,1 ) ) * -t * cam->getRenderTform();
		gx_scene->setFlippedTris( true );
	}else{
		cam_tform=cam->getRenderTform();
		gx_scene->setFlippedTris( false );
	}

	//set camera matrix
	gx_scene->setViewMatrix( (gxScene::Matrix*)&(-cam_tform) );

	//initialize render context
	RenderContext rc( cam_tform,cam->getFrustum(),mirror!=0 );

	//draw everything in order
	int ord=0;
	gx_scene->setZMode( gxScene::ZMODE_DISABLE );
	while( ord<ord_mods.size() && ord_mods[ord]->getOrder()>0 ){
		Model *mod=ord_mods[ord++];
		if( !mod->doAutoFade( cam_tform.v ) ) continue;
		render( mod,rc );
		flushTransparent();
	}

	gx_scene->setZMode( gxScene::ZMODE_NORMAL );
	for( int k=0;k<unord_mods.size();++k ){
		Model *mod=unord_mods[k];
		if( !mod->doAutoFade( cam_tform.v ) ) continue;
		render( mod,rc );
	}
	gx_scene->setZMode( gxScene::ZMODE_CMPONLY );
	flushTransparent();

	gx_scene->setZMode( gxScene::ZMODE_DISABLE );
	while( ord<ord_mods.size() ){
		Model *mod=ord_mods[ord++];
		if( !mod->doAutoFade( cam_tform.v ) ) continue;
		render( mod,rc );
		flushTransparent();
	}
}

void World::render( Model *mod,const RenderContext &rc ){

	bool trans=mod->render( rc );

	if( mod->queueSize( Model::QUEUE_OPAQUE ) ){
		if( mod->getRenderSpace()==Model::RENDER_SPACE_LOCAL ){
			gx_scene->setWorldMatrix( (gxScene::Matrix*)&mod->getRenderTform() );
		}else{
			gx_scene->setWorldMatrix( 0 );
		}
		mod->renderQueue( Model::QUEUE_OPAQUE );
	}

	if( trans || mod->queueSize( Model::QUEUE_TRANSPARENT ) ){
		transparents.push( mod );
	}
}

void World::flushTransparent(){

	bool local=true;

	for( ;transparents.size();transparents.pop() ){
		Model *mod=transparents.top();
		if( mod->getRenderSpace()==Model::RENDER_SPACE_LOCAL ){
			gx_scene->setWorldMatrix( (gxScene::Matrix*)&mod->getRenderTform() );
			local=true;
		}else if( local ){
			gx_scene->setWorldMatrix( 0 );
			local=false;
		}
		mod->renderQueue( Model::QUEUE_TRANSPARENT );
	}
}
