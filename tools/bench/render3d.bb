;
;	Blitz3D fork - headless RenderWorld CPU benchmarks
;	(blitz3d/world.cpp render, meshmodel culling, gxScene state).
;
;	Runs RenderWorld with no D3D7 device (the headless rig in
;	gxGraphics::createScene): meshes upload to heap buffers and draws are
;	counted, not issued. What is timed is everything either side of the
;	driver call - visibility enumeration, per-model frustum culling,
;	ordering, queue building and render-state churn. On a machine with a
;	real D3D7 device the same numbers would include driver call overhead
;	only in gxMesh::render/gxScene, which is exactly the part this rig
;	cannot measure; the counts (Stats3D) are identical either way.
;
;	Output format matches tools\bench\scene.bb: one line per case,
;	name <TAB> reps <TAB> iterations <TAB> best_ms. Minimum of REPS for
;	the layout reason documented at the top of bb_exec.bb.
;

Const FRAMES = 60
Const REPS = 3

Global out
Dim ents(1200)
Global i,f,t,best,g_sink#
Global cam, light

Graphics3D 320,240,32,2
SetBuffer BackBuffer()
out = WriteFile( "render3d.txt" )

cam = CreateCamera()
CameraViewport cam, 0, 0, 320, 240
CameraRange cam, 1, 1000
PositionEntity cam, 0, 0, -10
light = CreateLight()

;
;	1 render-200: 200 error-free cubes spread through the frustum, all
;	rotating. Per frame: enumVisible walk, per-model cull, queue build,
;	state sets, 200 counted draws.
;
ClearWorld
For i = 0 To 199
	ents(i) = CreateCube()
	PositionEntity ents(i), (i Mod 20) * 2 - 20, ((i / 20) Mod 10) * 2 - 10, (i / 40) * 4
Next
best = 0
For f = 1 To REPS
	t = MilliSecs()
	For f = 0 To FRAMES - 1
		For i = 0 To 199
			TurnEntity ents(i), 1, 2, 0
		Next
		RenderWorld
	Next
	t = MilliSecs() - t
	If best = 0 Or t < best Then best = t
Next
WriteLine out,"render-200" + Chr(9) + REPS + Chr(9) + FRAMES + Chr(9) + best + Chr(9) + "draws=" + Stats3D(3) + " state=" + Stats3D(4) + " culled=" + Stats3D(5)

;
;	2 render-1000: same at 1000 cubes. The enum/cull/queue costs are the
;	scaling question; the state-write count shows dedupe behaviour.
;
ClearWorld
For i = 0 To 999
	ents(i) = CreateCube()
	PositionEntity ents(i), (i Mod 40) * 2 - 40, ((i / 40) Mod 25) * 2 - 25, (i / 100) * 4
Next
best = 0
For f = 1 To REPS
	t = MilliSecs()
	For f = 0 To FRAMES - 1
		For i = 0 To 999
			TurnEntity ents(i), 1, 2, 0
		Next
		RenderWorld
	Next
	t = MilliSecs() - t
	If best = 0 Or t < best Then best = t
Next
WriteLine out,"render-1000" + Chr(9) + REPS + Chr(9) + FRAMES + Chr(9) + best + Chr(9) + "draws=" + Stats3D(3) + " state=" + Stats3D(4) + " culled=" + Stats3D(5) + " tris=" + TrisRendered()

ClearWorld
CloseFile out
EndGraphics
End
