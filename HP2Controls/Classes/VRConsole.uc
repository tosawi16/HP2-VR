class VRConsole extends HPConsole;

var transient VRLink BridgeActor;

event Tick(float Delta)
{
    local Harry H;
    local string Page;
    Super.Tick(Delta);
    H=Harry(Viewport.Actor);
    if (H==None || H.IsA('FlyingCarHarry')) return;
    if (BridgeActor==None || BridgeActor.bDeleteMe || BridgeActor.Owner!=H)
        BridgeActor=H.Spawn(class'VRLink',H);
    if (BridgeActor==None) return;
    Page="0";
    if (menuBook!=None && menuBook.bIsOpen && Root!=None)
    {
        Page="U";
        if (menuBook.curPage==menuBook.MainPage) Page="M";
    }
    BridgeActor.UpdateView(H,Delta,Page);
    if (BridgeActor.ClickPending && Page!="0" && Root!=None)
    {
        BridgeActor.ClickPending=False;
        MouseX=Root.WinWidth*BridgeActor.ClickX/10000.0;
        MouseY=Root.WinHeight*BridgeActor.ClickY/10000.0;
        Root.MoveMouse(MouseX,MouseY);
        // 1 = left mouse button (IK_LeftMouse is not defined in this engine build)
        Root.WindowEvent(WM_LMouseDown,None,MouseX,MouseY,1);
        if (Root!=None) Root.WindowEvent(WM_LMouseUp,None,MouseX,MouseY,1);
    }
}

// The frame tag read by HP2VR.exe first: 11 blocks of 8x8 px in the top 8 rows. White, black, eye (0), then 8 bits of the pose frame id.
// Then both eyes in the same frame below it, side by side (left eye in the left half), so they always match.
function PostRender(Canvas C)
{
    local int I,Bits,V,Fov,W;
    local VRLink B;
    local vector Eye;
    local rotator Facing;
    Super.PostRender(C);
    B=BridgeActor;
    if (B==None || !B.InView) return;
    B.CanvasInfo="clip "$int(C.ClipX)$"x"$int(C.ClipY)$" size "$C.SizeX$"x"$C.SizeY$" scale "$B.PortalScale;
    W=C.ClipX*B.PortalScale/2000;
    Bits=1 | ((B.FrameId & 255)<<3);
    if (B.SeqActive) Bits=1 | (B.ShownEye<<2) | ((B.ShownFrame & 255)<<3);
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
function ResetPortal(Canvas C,VRLink B)
{
    C.DrawPortal(C.ClipX,0,C.ClipX,C.ClipY,Viewport.Actor,B.ViewEye,B.ViewFacing,1,False);
}
