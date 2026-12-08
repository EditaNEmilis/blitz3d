;
;	Does the render rig exist on this machine?
;
;	With B3_ALLOW_NO_3D_DEVICE set (tools\bench.ps1 sets it),
;	gxGraphics::createScene() returns a headless gxScene when no D3D7
;	device can be created: gxScene/gxMesh guard every D3D call on a null
;	dir3dDev and meshes live in heap buffers. RenderWorld then runs the
;	full CPU-side path - culling, ordering, state churn - and only the
;	driver calls are counted instead of issued.
;
;	So this program either writes the answer and exits 0, or it hangs on the
;	runtime's modal "Error!" box. tools\bench.ps1 tells the two apart by
;	timeout, which is the same trick tools\smoketest.ps1 uses for the
;	320x240 exclusive case.
;
;	Everything that measures the 3D submission path depends on the answer
;	to this file.

Global out
out = WriteFile( "probe3d.txt" )

Graphics3D 320,240,32,2
SetBuffer BackBuffer()

; If we got here a device exists. Prove it by asking for a camera, a light
; and a mesh entity and rendering a frame.
Global cam
cam = CreateCamera()
Global light
light = CreateLight()
Global mesh
mesh = CreateMesh()
AddMesh mesh, CreateCube()

PositionEntity cam, 0, 0, -10

For f = 1 To 5
	TurnEntity mesh, 5, 2, 0
	RenderWorld
	Flip
Next

WriteLine out,"graphics3d: yes"
WriteLine out,"width=" + GraphicsWidth()
WriteLine out,"height=" + GraphicsHeight()
WriteLine out,"depth=" + GraphicsDepth()
WriteLine out,"tris=" + TrisRendered()

CloseFile out
EndGraphics
End