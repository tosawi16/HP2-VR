class VRConsole extends HPConsole;

var transient VRLink BridgeActor;
var transient Texture ClearTex,BorderTex;

event Tick(float Delta)
{
    local Harry H;
    local string Page;
    Super.Tick(Delta);
    H=Harry(Viewport.Actor);
    // The Flying Car stays on the 2D screen (see VRLink.UpdateView), but its wand steering and A boost come from here.
    if (H==None) return;
    if (BridgeActor==None || BridgeActor.bDeleteMe || BridgeActor.Owner!=H)
        BridgeActor=H.Spawn(class'VRLink',H);
    if (BridgeActor==None) return;
    Page="0";
    if (menuBook!=None && menuBook.bIsOpen && Root!=None)
    {
        Page="U";
        if (menuBook.curPage==menuBook.MainPage) Page="M";
    }
    // A paused level ticks no actors, so the UDP link reads no packets and HP2VR.exe never learns a menu is open.
    // Only the start menu's own map is unpaused (it is just the menu's backdrop); an in-game pause stays paused.
    // shortcut: in-game pause menus still get no wand pointer; give them one if it is asked for.
    if (Page=="M" && H.Level.Pauser!="" && Left(string(H.Level),8)~="startup.")
    {
        Log("HP2VR: start menu paused by '"$H.Level.Pauser$"', unpaused so the VR link reads packets");
        H.Level.Pauser="";
    }
    BridgeActor.UpdateView(H,Delta,Page);
    VRCanvas(H,Page=="0" && BridgeActor.FullActive && BridgeActor.InView);
    if (BridgeActor.ClickPending && Page!="0" && Root!=None)
    {
        BridgeActor.ClickPending=False;
        MouseX=Root.WinWidth*BridgeActor.ClickX/10000.0;
        MouseY=Root.WinHeight*BridgeActor.ClickY/10000.0;
        Log("HP2VR menu click "$BridgeActor.ClickX$" "$BridgeActor.ClickY$" page "$Page);
        Root.MoveMouse(MouseX,MouseY);
        // 1 = left mouse button (IK_LeftMouse is not defined in this engine build)
        Root.WindowEvent(WM_LMouseDown,None,MouseX,MouseY,1);
        if (Root!=None) Root.WindowEvent(WM_LMouseUp,None,MouseX,MouseY,1);
    }
}

// Outside the VR view (menus, pause, the 2D screen): the canvas origin back at the corner, or the pause menu drew from
// the HUD region's corner into the bottom right. In the VR view: the cinema borders see-through (the subtitle text stays),
// the game's own texture put back otherwise.
function VRCanvas(Harry H,bool InVR)
{
    local HPHud Hud;
    if (!InVR && (class'Canvas'.default.OrgX!=0 || class'Canvas'.default.OrgY!=0))
    {
        class'Canvas'.default.OrgX=0;
        class'Canvas'.default.OrgY=0;
    }
    Hud=HPHud(H.myHUD);
    if (Hud==None || Hud.managerCutScene==None) return;
    if (ClearTex==None) ClearTex=Texture(DynamicLoadObject("HP2Controls.VRClear",class'Texture'));
    if (InVR && ClearTex!=None)
    {
        if (Hud.managerCutScene.textureBorder!=ClearTex)
        {
            BorderTex=Hud.managerCutScene.textureBorder;
            Hud.managerCutScene.textureBorder=ClearTex;
        }
    }
    else if (BorderTex!=None && Hud.managerCutScene.textureBorder==ClearTex)
        Hud.managerCutScene.textureBorder=BorderTex;
}

// The frame tag read by HP2VR.exe first: 11 blocks of 8x8 px in the top 8 rows. White, black, eye (0), then 8 bits of the pose frame id.
// Then (portal fallback, without full frames) both eyes in the same frame below it, side by side (left eye in the left
// half), so they always match.
function PostRender(Canvas C)
{
    local int I,Bits,V,Fov,W;
    local VRLink B;
    local vector Eye;
    local rotator Facing;
    local float OX,OY;
    // DrawWorld has now finished with the previous camera and its matching hands.
    if (BridgeActor!=None && !BridgeActor.bDeleteMe && BridgeActor.HandsPending)
        BridgeActor.ApplyHandPose();
    // Full frames: hp2vrhook.dll narrows the canvas to the HUD region after the world, but every Canvas.Reset (the HUD's,
    // UWindow's) puts the origin back to the class defaults, which left the HUD in the top-left corner. So the defaults
    // follow the region: FrameX/FrameY are the whole view, SizeX/SizeY the narrowed canvas. Takes effect from the next
    // Reset (this frame's UWindow, the next frame's HUD).
    if (BridgeActor!=None && BridgeActor.FullActive && C.SizeX<FrameX-1)
    {
        OX=int((FrameX-C.SizeX)/2);
        OY=int((FrameY-C.SizeY)/2);
    }
    if (class'Canvas'.default.OrgX!=OX || class'Canvas'.default.OrgY!=OY)
    {
        Log("HP2VR HUD origin "$OX$" "$OY$" (frame "$FrameX$"x"$FrameY$", canvas "$C.SizeX$"x"$C.SizeY$")");
        class'Canvas'.default.OrgX=OX;
        class'Canvas'.default.OrgY=OY;
        C.SetOrigin(OX,OY);
    }
    Super.PostRender(C);
    // A vendor answer in flight: keep the mouse on its button through the UWindow pass (see VRLink.ReplyTicks).
    if (BridgeActor!=None && BridgeActor.ReplyTicks>0) { MouseX=BridgeActor.ReplyX; MouseY=BridgeActor.ReplyY; }
    B=BridgeActor;
    if (B==None || !B.InView) return;
    B.CanvasInfo="clip "$int(C.ClipX)$"x"$int(C.ClipY)$" size "$C.SizeX$"x"$C.SizeY$" scale "$B.PortalScale;
    W=C.ClipX*B.PortalScale/2000;
    Bits=1 | ((B.FrameId & 255)<<3);
    if (B.SeqActive) Bits=1 | (B.ShownEye<<2) | ((B.ShownFrame & 255)<<3);
    // Full frames: no tag, hp2vrhook.dll hands HP2VR.exe the frame id (and shrinks every canvas draw to the middle of
    // the view, where a tag would be seen). Nothing else to draw: both eyes are the game's own view (see VRLink).
    if (B.FullActive) return;
    C.Style=1;
    for (I=0;I<11;I++)
    {
        V=255*((Bits>>I) & 1);
        C.DrawColor.R=V;
        C.DrawColor.G=V;
        C.DrawColor.B=V;
        C.SetPos(I*8,0);
        C.DrawRect(Texture'UWindow.WhiteTexture',8,8);
    }
    // Sequential eyes: this frame's eye is the game's own view (see VRLink).
    if (B.SeqActive) return;
    Fov=90;
    if (B.Fov>0) Fov=B.Fov/100;
    for (I=0;I<2;I++)
    {
        // Half IPD along the head's right axis (1 m = 60 UU).
        Eye=B.ViewEye+((vect(0,0.06,0)*B.HalfIpd*(I*2-1))>>B.ViewFacing);
        if (!B.FastTrace(Eye,B.ViewEye)) Eye=B.ViewEye;
        Facing=B.ViewFacing;
        // FOV test (DebugMarks in HP2VR.ini): the right half shows the left eye turned 15 degrees right (1) or up (2).
        if (I==1 && (B.DebugMarks==1 || B.DebugMarks==2))
        {
            Eye=B.ViewEye-((vect(0,0.06,0)*B.HalfIpd)>>B.ViewFacing);
            if (!B.FastTrace(Eye,B.ViewEye)) Eye=B.ViewEye;
            if (B.DebugMarks==1) Facing.Yaw+=2731;
            else Facing.Pitch+=2731;
        }
        C.DrawPortal(I*W,8,W,C.ClipY-8,Viewport.Actor,Eye,Facing,Fov,True);
        ResetPortal(C,B);
    }
}

// ICBINDx11 scales and clips every later canvas draw (into the next frame) by the size of the last portal drawn.
// A full-size portal just off screen, 1 degree wide, puts that back to 1:1 without drawing anything visible.
// Canvas draws after it in the same frame never showed (a HUD drawn here); full frames need no portals and show the HUD.
function ResetPortal(Canvas C,VRLink B)
{
    C.DrawPortal(C.ClipX,0,C.ClipX,C.ClipY,Viewport.Actor,B.ViewEye,B.ViewFacing,1,False);
}
