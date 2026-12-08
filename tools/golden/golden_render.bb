;
;	Golden capture: headless rendering.
;
;	Exercises World::render end to end with no D3D7 device (the headless rig
;	in gxGraphics::createScene): culling, ordering, the transparent queue,
;	mirrors and the render-state dedupe in gxScene. Untextured meshes only -
;	texture surfaces need the device.
;
;	Everything recorded here is a count or a breadth-first visible decision,
;	never a pixel: draw calls, triangles, models culled and state writes per
;	frame. Any change to culling order, queue handling or state caching shows
;	up as a different number, which is the point - pixels would need a GPU
;	this machine does not have.
;
;	Needs B3_ALLOW_NO_3D_DEVICE, set by tools\verify.ps1.

Global out
Global cam, l1, l2, mir
Global f

Graphics3D 320,240,32,2
SetBuffer BackBuffer()
out = WriteFile( "render.txt" )

cam = CreateCamera()
CameraViewport cam, 0, 0, 320, 240
CameraRange cam, 1, 1000
PositionEntity cam, 0, 0, -10

l1 = CreateLight()
l2 = CreateLight( 2 )
PositionEntity l2, 5, 5, 5

; A row of cubes marching away from the camera, spread so the frustum
; culls a different subset each frame as they rotate.
Global i
Dim cubes(12)
For i = 0 To 11
	cubes(i) = CreateCube()
	PositionEntity cubes(i), (i Mod 4) * 3 - 4, (i / 4) * 3 - 3, i * 2 - 4
Next

; One cube behind the camera: always culled.
Global behind = CreateCube()
PositionEntity behind, 0, 0, -50

; An ordered model, drawn in the ordered pass.
Global ord = CreateCube()
EntityOrder ord, 5
PositionEntity ord, 0, 0, 5

; A transparent-blended cube, drawn through the transparent queue.
Global trans = CreateCube()
EntityBlend trans, 2
PositionEntity trans, 2, 0, 6

For f = 1 To 10
	For i = 0 To 11
		TurnEntity cubes(i), 3, 2, 0
	Next
	RenderWorld
	WriteLine out, "f=" + f + " tris=" + TrisRendered() + " draws=" + Stats3D(3) + " state=" + Stats3D(4) + " culled=" + Stats3D(5)
Next

; Mirror pass: a second camera transform with flipped tris, same scene.
mir = CreateMirror()
PositionEntity mir, 0, 0, 8
For f = 1 To 3
	TurnEntity cubes(0), 10, 0, 0
	RenderWorld
	WriteLine out, "mir=f" + f + " tris=" + TrisRendered() + " draws=" + Stats3D(3) + " state=" + Stats3D(4) + " culled=" + Stats3D(5)
Next

ClearWorld
CloseFile out
EndGraphics
End
