;
;	Golden capture: the model and image loaders the other goldens miss.
;
;	Why this exists: golden_x pins the .x reader, golden_2d pins the 2D
;	canvas, and rungame loads a few .3ds and .bmp files through real games.
;	Nothing in tools\gate.ps1 touches loader_b3d.cpp at all, and nothing
;	checks that the FreeImage plugins for jpg, png, pcx, tga or iff still
;	decode. All of those report success by returning a plausible object,
;	so a broken loader can pass every other gate and every smoke case.
;
;	What each section writes itself is written here rather than checked in,
;	so the bytes are pinned by this file and the case needs no binary
;	fixture that can drift:
;
;	  1. a .b3d cube, with VRTS and TRIS chunks, loaded through LoadMesh;
;	  2. a 24 bit uncompressed .tga and a 2 colour .iff (PBM), decoded
;	     through the image path;
;
;	The real fixtures under tools\golden\media cover the formats that are
;	not worth hand-writing: a .3ds mesh and jpg, png, pcx and bmp images.
;	verify.ps1 copies that directory into the working directory before
;	the program runs.
;
;	NOT covered, and why:
;
;	  .md2, .bsp and LoadTerrain all build a Direct3D 7 vertex buffer when
;	  they load, and createScene cannot make one on a current Windows, so
;	  they cannot be loaded in the no-device environment the golden gate
;	  runs in. They are exercised by tools\rungame.ps1 on a machine with a
;	  D3D7 HAL.
;
;	  .dds reaches loadDXTC, which hands the surface description to
;	  DirectDraw's CreateSurface with a DXT fourCC. Whether that succeeds
;	  depends on the display driver, so it is not a stable golden case.
;
;	  PlayMusic and PlayCDTrack produce sound, not a transcript, and are
;	  checked for "does not crash" by tools\smoketest.ps1 instead.
;
;	What is pinned: surface, vertex and triangle counts and every vertex of
;	the .b3d cube; the surface counts and bounding box of the .3ds mesh;
;	image dimensions and three pixels of every image.

Global out

; big endian word and dword, for the IFF fixture
Function wbe16( f,v )
	WriteByte f,(v Shr 8) And 255
	WriteByte f,v And 255
End Function

Function wbe32( f,v )
	WriteByte f,(v Shr 24) And 255
	WriteByte f,(v Shr 16) And 255
	WriteByte f,(v Shr 8) And 255
	WriteByte f,v And 255
End Function

; little endian word, for the TGA fixture
Function wle16( f,v )
	WriteByte f,v And 255
	WriteByte f,(v Shr 8) And 255
End Function

; a four character chunk id as raw bytes
Function wid( f,s$ )
	For k=1 To 4
		WriteByte f,Asc(Mid$(s$,k,1))
	Next
End Function

Function dumpMesh( m,tag$ )
	Local s,surf,i,t,a,b2,c
	WriteLine out,tag$+": surfaces="+CountSurfaces(m)
	For s=1 To CountSurfaces(m)
		surf=GetSurface(m,s)
		WriteLine out,tag$+": surface "+s+" verts="+CountVertices(surf)+" tris="+CountTriangles(surf)
		For i=0 To CountVertices(surf)-1
			WriteLine out,tag$+": v "+i+" "+VertexX(surf,i)+" "+VertexY(surf,i)+" "+VertexZ(surf,i)
		Next
		For t=0 To CountTriangles(surf)-1
			a=TriangleVertex(surf,t,0)
			b2=TriangleVertex(surf,t,1)
			c=TriangleVertex(surf,t,2)
			WriteLine out,tag$+": t "+t+" "+a+" "+b2+" "+c
		Next
	Next
	WriteLine out,tag$+": box "+MeshWidth(m)+" "+MeshHeight(m)+" "+MeshDepth(m)
End Function

Function dumpImage( name$,path$ )
	Local img,buf,w,h
	img=LoadImage(path$)
	If Not img Then
		WriteLine out,"img "+name$+": not loaded"
		Return
	EndIf
	w=ImageWidth(img):h=ImageHeight(img)
	buf=ImageBuffer(img)
	WriteLine out,"img "+name$+": "+w+"x"+h
	WriteLine out,"img "+name$+": p00 "+ReadPixel(0,0,buf)+" p11 "+ReadPixel(1,1,buf)+" pmm "+ReadPixel(Int(w/2),Int(h/2),buf)
	FreeImage img
End Function

Graphics 320,240,32,2
out=WriteFile("media.txt")

;
;	The generated files. A canvas mode is needed for SaveImage and for the
;	image loads below; the .b3d file itself needs no graphics at all.
;
Local b=WriteFile("cube.b3d")
; root: version, then one NODE holding one MESH with VRTS and TRIS
wid b,"BB3D":WriteInt b,173
WriteInt b,0
wid b,"NODE":WriteInt b,161
WriteByte b,Asc("m"):WriteByte b,Asc("e"):WriteByte b,Asc("s"):WriteByte b,Asc("h"):WriteByte b,0
WriteFloat b,0.0:WriteFloat b,0.0:WriteFloat b,0.0
WriteFloat b,1.0:WriteFloat b,1.0:WriteFloat b,1.0
WriteFloat b,1.0:WriteFloat b,0.0:WriteFloat b,0.0:WriteFloat b,0.0
wid b,"MESH":WriteInt b,108
WriteInt b,-1
wid b,"VRTS":WriteInt b,60
WriteInt b,0:WriteInt b,0:WriteInt b,0
WriteFloat b,-1.0:WriteFloat b,-1.0:WriteFloat b,0.0
WriteFloat b, 1.0:WriteFloat b,-1.0:WriteFloat b,0.0
WriteFloat b, 1.0:WriteFloat b, 1.0:WriteFloat b,0.0
WriteFloat b,-1.0:WriteFloat b, 1.0:WriteFloat b,0.0
wid b,"TRIS":WriteInt b,28
WriteInt b,-1
WriteInt b,0:WriteInt b,1:WriteInt b,2
WriteInt b,0:WriteInt b,2:WriteInt b,3
CloseFile b

; 24 bit uncompressed TGA, 2x2, written bottom-up in BGR order
Local tg=WriteFile("test.tga")
WriteByte tg,0:WriteByte tg,0:WriteByte tg,2
For k=1 To 5:WriteByte tg,0:Next
wle16 tg,0:wle16 tg,0:wle16 tg,2:wle16 tg,2
WriteByte tg,24:WriteByte tg,0
WriteByte tg,0:WriteByte tg,0:WriteByte tg,255
WriteByte tg,0:WriteByte tg,255:WriteByte tg,0
WriteByte tg,255:WriteByte tg,0:WriteByte tg,0
WriteByte tg,255:WriteByte tg,255:WriteByte tg,255
CloseFile tg

; 8x8 two colour PBM (an uncompressed IFF/LBM in non-interlaced form)
Local iff=WriteFile("test.iff")
wid iff,"FORM":wbe32 iff,118
wid iff,"PBM "
wid iff,"BMHD":wbe32 iff,20
wbe16 iff,8:wbe16 iff,8
wbe16 iff,0:wbe16 iff,0
WriteByte iff,1:WriteByte iff,0:WriteByte iff,0:WriteByte iff,0
wbe16 iff,0
WriteByte iff,1:WriteByte iff,1
wbe16 iff,8:wbe16 iff,8
wid iff,"CMAP":wbe32 iff,6
For k=0 To 2:WriteByte iff,0:Next
For k=0 To 2:WriteByte iff,255:Next
wid iff,"BODY":wbe32 iff,64
For y=0 To 7
	For x=0 To 7
		If x<=y Then WriteByte iff,1 Else WriteByte iff,0
	Next
Next
CloseFile iff

;
;	1. the .b3d cube
;
Local m=LoadMesh("cube.b3d")
If m Then
	dumpMesh(m,"b3d")
Else
	WriteLine out,"b3d: not loaded"
EndIf

;
;	2. a real .3ds mesh
;
m=LoadMesh("asteroid.3ds")
If m Then
	dumpMesh(m,"3ds")
Else
	WriteLine out,"3ds: not loaded"
EndIf

;
;	3. the image formats
;
dumpImage "tga","test.tga"
dumpImage "iff","test.iff"
dumpImage "bmp","blood.bmp"
dumpImage "jpg","b3dlogo.jpg"
dumpImage "png","Title.png"
dumpImage "pcx","GargoyleSkin.PCX"

CloseFile out
EndGraphics
End
