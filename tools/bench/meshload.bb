;
;	Blitz3D fork - load-time mesh cost benchmarks
;	(blitz3d/meshcollider.cpp BVH build, surface.cpp updateNormals).
;
;	One 200-segment sphere (80,599 verts / 159,200 tris), built fresh per
;	case so nothing is cached between measurements:
;
;	update-normals-159k   UpdateNormals over the whole sphere. Was a
;	                      map<Vector,Vector> accumulation, one heap node
;	                      per distinct coordinate.
;	collider-build-159k   the lazy MeshCollider build on the first polygon
;	                      pick against it. Was a multimap sort per BVH node.
;
;	Minimum of REPS builds of a fresh sphere each time, for the layout
;	reason documented at the top of bb_exec.bb.
;

; Seven builds, minimum taken. These cases are allocator-heavy (a fresh
; 159k-triangle mesh per build), so the floor moves with heap state between
; processes; min-of-3 was measured to swing 54-71 ms on identical runs.
Const REPS = 7

Global out
Global t, best, k, e
Global m

Graphics3D 320,240,32,2
SetBuffer BackBuffer()
out = WriteFile( "meshload.txt" )

best = 0
For k = 1 To REPS
	m = CreateSphere( 200 )
	t = MilliSecs()
	UpdateNormals m
	t = MilliSecs() - t
	If best = 0 Or t < best Then best = t
	FreeEntity m
Next
WriteLine out,"update-normals-159k" + Chr(9) + REPS + Chr(9) + 1 + Chr(9) + best

best = 0
For k = 1 To REPS
	m = CreateSphere( 200 )
	EntityPickMode m, 2, 1
	PositionEntity m, 0, 0, 50
	t = MilliSecs()
	e = LinePick( 0, 0, 0, 0, 0, 100, 0 )
	t = MilliSecs() - t
	If best = 0 Or t < best Then best = t
	FreeEntity m
Next
WriteLine out,"collider-build-159k" + Chr(9) + REPS + Chr(9) + 1 + Chr(9) + best

ClearWorld
CloseFile out
EndGraphics
End
