
#include "std.h"
#include <algorithm>
#include "meshcollider.h"

static const int MAX_COLL_TRIS=16;

extern float stats3d[10];

extern gxRuntime *gx_runtime;

static bool triTest( const Vector a[3],const Vector b[3] ){
	bool pb0=false,pb1=false,pb2=false;
	Plane p( a[0],a[1],a[2] ),p0,p1,p2;
	for( int k=0;k<3;++k ){
		Line l( b[k],b[(k+1)%3]-b[k] );
		float t=p.t_intersect( l );
		if( t<0 || t>1 ) continue;
		Vector i=l*t;
		if( !pb0 ){ p0=Plane( a[0]+p.n,a[1],a[0] );pb0=true; }
		if( p0.distance( i )<0 ) continue;
		if( !pb1 ){ p1=Plane( a[1]+p.n,a[2],a[1] );pb1=true; }
		if( p1.distance( i )<0 ) continue;
		if( !pb2 ){ p2=Plane( a[2]+p.n,a[0],a[2] );pb2=true; }
		if( p2.distance( i )<0 ) continue;
		return true;
	}
	return false;
}

static bool trisIntersect( const Vector a[3],const Vector b[3] ){
	return triTest( a,b ) || triTest( b,a );
}

MeshCollider::MeshCollider( const vector<Vertex> &verts,const vector<Triangle> &tris ):
vertices(verts),triangles(tris){
	vector<int> ts;
	tri_centres.clear();
	for( int k=0;k<triangles.size();++k ){
		const MeshCollider::Triangle &t=triangles[k];
		const Vector &v0=vertices[t.verts[0]].coords;
		const Vector &v1=vertices[t.verts[1]].coords;
		const Vector &v2=vertices[t.verts[2]].coords;
		tri_centres.push_back( (v0+v1+v2)/3 );
		ts.push_back( k );
	}
	tree=createNode( ts );
}

MeshCollider::~MeshCollider(){
	delete tree;
}

bool MeshCollider::collide( const Line &line,float radius,Collision *curr_coll,const Transform &tform ){

	if( !tree ) return false;

	//The whole descent runs in object space. It used to run in world space
	//with tform*t_v0/t_v1/t_v2 evaluated for every triangle that survived the
	//box reject; line_box has been object space all along, so this just
	//completes it - the line is transformed once here instead of three
	//vertices per surviving triangle.
	//
	//tform.m is copied out first because the caller may well have handed us
	//a reference into Matrix/Transform's shared scratch ring, and -tform
	//below returns another one.
	const Matrix tform_m=tform.m;
	const Transform &local=-tform;

	//create local box
	Box box( line );
	box.expand( radius );
	Box local_box=local * box;

	//An affine transform leaves the line parameter alone - the point at
	//parameter t maps to the point at parameter t - so collision time comes
	//back in the caller's units and needs no correction. Only the normal has
	//to be carried back, and only on the paths that actually set it.
	Line local_line=local * line;

	if( !collide( local_box,local_line,radius,curr_coll,tree ) ) return false;

	//A plane normal maps across a transform as the transposed inverse, not as
	//the matrix itself: the two agree for a rotation or a uniform scale, which
	//is what transforming the three vertices used to compute, and disagree for
	//a non-uniform one.
	Matrix inv_m=-tform_m;
	Vector world_n=(~inv_m)*curr_coll->normal;
	world_n.normalize();
	curr_coll->normal=world_n;

	return true;
}

bool MeshCollider::collide( const Box &line_box,const Line &line,float radius,Collision *curr_coll,MeshCollider::Node *node ){
	if( !line_box.overlaps( node->box ) ){
		return false;
	}

	bool hit=false;
	if( !node->triangles.size() ){
		if( node->left ) hit|=collide( line_box,line,radius,curr_coll,node->left );
		if( node->right ) hit|=collide( line_box,line,radius,curr_coll,node->right );
		return hit;
	}

	stats3d[0]+=node->triangles.size();

	for( int k=0;k<node->triangles.size();++k ){

		const Triangle &tri=triangles[node->triangles[k]];
		const Vector &t_v0=vertices[ tri.verts[0] ].coords;
		const Vector &t_v1=vertices[ tri.verts[1] ].coords;
		const Vector &t_v2=vertices[ tri.verts[2] ].coords;

		//tri box
		Box tri_box( t_v0 );
		tri_box.update( t_v1 );
		tri_box.update( t_v2 );
		if( !tri_box.overlaps( line_box ) ) continue;

		if( !curr_coll->triangleCollide( line,radius,t_v0,t_v1,t_v2 ) ) continue;

		curr_coll->surface=tri.surface;
		curr_coll->index=tri.index;
		
		hit=true;
	}
	return hit;
}

Box MeshCollider::nodeBox( const vector<int> &tris ){
	Box box;
	for( int k=0;k<tris.size();++k ){
		const Triangle &t=triangles[ tris[k] ];
		for( int j=0;j<3;++j ) box.update( vertices[t.verts[j]].coords );
	}
	return box;
}

MeshCollider::Node *MeshCollider::createLeaf( const vector<int> &tris ){

	Node *c=d_new Node;
	c->box=nodeBox( tris );
	c->triangles=tris;
	leaves.push_back( c );
	return c;
}

MeshCollider::Node *MeshCollider::createNode( const vector<int> &tris ){

	if( tris.size()<=MAX_COLL_TRIS ) return createLeaf( tris );

	Node *c=d_new Node;
	c->box=nodeBox( tris );

	//find longest axis
	//
	float max=c->box.width();
	if( c->box.height()>max ) max=c->box.height();
	if( c->box.depth()>max ) max=c->box.depth();
	int axis=0;
	if( max==c->box.height() ) axis=1;
	else if( max==c->box.depth() ) axis=2;

	//sort by axis
	//
	//Was a multimap<float,int> built per node: one heap node per element,
	//and the whole build was O(n log n) allocations on top of the sort.
	//A stable_sort over a flat vector produces the identical sequence -
	//multimap iterates equal keys in insertion order, and so does a stable
	//sort - so the tree built, median split included, is bit-identical.
	int k;
	vector<pair<float,int> > axis_pairs;
	axis_pairs.reserve( tris.size() );
	for( k=0;k<tris.size();++k ){
		pair<float,int> p( tri_centres[tris[k]][axis],tris[k] );
		axis_pairs.push_back( p );
	}
	std::stable_sort( axis_pairs.begin(),axis_pairs.end(),
		[]( const pair<float,int> &a,const pair<float,int> &b ){ return a.first<b.first; } );

	//generate left node
	//
	vector<int> new_tris;
	new_tris.reserve( axis_pairs.size()/2 );
	for( k=0;k<(int)axis_pairs.size()/2;++k ){
		new_tris.push_back( axis_pairs[k].second );
	}
	c->left=createNode( new_tris );

	//generate right node
	//
	new_tris.clear();
	for( k=axis_pairs.size()/2;k<(int)axis_pairs.size();++k ){
		new_tris.push_back( axis_pairs[k].second );
	}
	c->right=createNode( new_tris );

	return c;
}

bool MeshCollider::intersects( const MeshCollider &c,const Transform &t )const{

	static Vector a[MAX_COLL_TRIS][3],b[3];
	
	if( !(t * tree->box).overlaps( c.tree->box ) ) return false;
	for( int k=0;k<leaves.size();++k ){
		Node *p=leaves[k];
		Box box=t*p->box;
		bool tformed=false;
		for( int j=0;j<c.leaves.size();++j ){
			Node *q=c.leaves[j];
			if( !box.overlaps( q->box ) ) continue;
			if( !tformed ){
				for( int n=0;n<p->triangles.size();++n ){
					const Triangle &tri=triangles[p->triangles[n]];
					a[n][0]=t * vertices[tri.verts[0]].coords;
					a[n][1]=t * vertices[tri.verts[1]].coords;
					a[n][2]=t * vertices[tri.verts[2]].coords;
				}
				tformed=true;
			}
			for( int n=0;n<q->triangles.size();++n ){
				const Triangle &tri=c.triangles[q->triangles[n]];
				b[0]=c.vertices[tri.verts[0]].coords;
				b[1]=c.vertices[tri.verts[1]].coords;
				b[2]=c.vertices[tri.verts[2]].coords;
				for( int t=0;t<p->triangles.size();++t ){
					if( trisIntersect( a[t],b ) ) return true;
				}
			}
		}
	}
	return false;
}
