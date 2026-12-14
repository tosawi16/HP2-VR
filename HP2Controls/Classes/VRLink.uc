class VRLink extends UdpLink transient;

// Harry's hand (HPModels.skHarryHandMesh) with finger poses baked in by HP2VR's hand script (Models\*.psk):
// the right hand holds the wand; the left one closes middle-ring-little on grip and the index on the trigger.
#exec MESH MODELIMPORT MESH=VRHandWand MODELFILE=Models\VRHandWand.psk
#exec MESH MODELIMPORT MESH=VRHandOpen MODELFILE=Models\VRHandOpen.psk
#exec MESH MODELIMPORT MESH=VRHandGrip MODELFILE=Models\VRHandGrip.psk
#exec MESH MODELIMPORT MESH=VRHandIndex MODELFILE=Models\VRHandIndex.psk
#exec MESH MODELIMPORT MESH=VRHandFist MODELFILE=Models\VRHandFist.psk

var VRProp HandL,HandR,Stick;
var int Flags,SequenceId,PoseData[18];
var float Age;
var bool HavePacket,InView,NewPacket;
// Body yaw of the VR view; kept through scenes, where the script owns the game camera (InScene).
var int BodyYaw;
var bool InScene;
var IpAddr PacketFrom;
var string PacketText;
var EDrawType OldDraw;
var Actor OldWeapon;
var bool WasHidden,ClickPending,SpeedChanged;
var int ClickX,ClickY,Clicks,Jumps,LastYaw;
var float OriginalSpeed,AppliedSpeed;
// Stereo: EyeSide (unused since both eyes share a frame), half IPD in mm, per-eye horizontal FOV * 100, pose frame id echoed in the frame tag.
var int EyeSide,HalfIpd,Fov,FrameId;
var float OldFov,OldDesiredFov;
// Head centre and facing for this frame; VRConsole.PostRender draws both eyes from them.
var vector ViewEye;
// Per-eye portal width in 1/1000 of half the canvas (from HP2VR.ini), and the canvas size sent back to HP2VR.exe for its log.
var int PortalScale;
// DebugMarks (from HP2VR.ini): 1 or 2 turns the right eye into a FOV test view, see VRConsole.PostRender.
var int DebugMarks;
var string CanvasInfo;
var rotator ViewFacing;
// Hand mesh turn inside the controller's frame, and the mesh axis (0 X, 1 Y, 2 Z) flipped to make the left hand (from HP2VR.exe).
var rotator HandFix;
var int HandMirror,WandTilt,Sequential,SeqEye,SeqFrame,ShownEye,ShownFrame;
var bool SeqActive;
var vector SeqPos;
var vector GripPoint;
// Wand, Open, Grip, Index, Fist (see the #exec lines above).
var Mesh HandMeshes[5];

function AdjustSpeed(Harry H,int Percent)
{
    if (SpeedChanged && H.GroundSpeed!=AppliedSpeed) SpeedChanged=False;
    if (Percent<=0 || H.Physics!=PHYS_Walking)
    {
        if (SpeedChanged) H.GroundSpeed=OriginalSpeed;
        SpeedChanged=False;
        return;
    }
    if (!SpeedChanged) OriginalSpeed=H.GroundSpeed;
    AppliedSpeed=OriginalSpeed*FMin(200,Percent)/100.0;  // over 100: sprint
    H.GroundSpeed=AppliedSpeed;
    SpeedChanged=True;
}

event PostBeginPlay()
{
    local int I;
    Super.PostBeginPlay();
    LinkMode=MODE_Text;
    // Not RMODE_Manual: the x64 IpDrv stores DataPending in the upper half of its resolve pointer,
    // so a packet left unread at the end of a tick crashes AInternetLink::Tick on the next one.
    ReceiveMode=RMODE_Event;
    if (BindPort(27942)==0)
        Log("HP2VR UDP port unavailable");
    HandL=Spawn(class'VRProp');
    HandR=Spawn(class'VRProp');
    Stick=Spawn(class'VRProp');
    // By name: UCC runs the #exec import after compiling the code, so a literal would not resolve.
    HandMeshes[0]=Mesh(DynamicLoadObject("HP2Controls.VRHandWand",class'Mesh',True));
    HandMeshes[1]=Mesh(DynamicLoadObject("HP2Controls.VRHandOpen",class'Mesh',True));
    HandMeshes[2]=Mesh(DynamicLoadObject("HP2Controls.VRHandGrip",class'Mesh',True));
    HandMeshes[3]=Mesh(DynamicLoadObject("HP2Controls.VRHandIndex",class'Mesh',True));
    HandMeshes[4]=Mesh(DynamicLoadObject("HP2Controls.VRHandFist",class'Mesh',True));
    for (I=0;I<5;I++)
        if (HandMeshes[I]==None) HandMeshes[I]=SkeletalMesh'HPModels.skHarryHandMesh';
    HandL.Mesh=HandMeshes[1];
    HandR.Mesh=HandMeshes[0];
    HandL.MultiSkins[0]=Texture'HPModels.Skins.skHarryHandTex0';
    HandR.MultiSkins[0]=HandL.MultiSkins[0];
    Stick.Mesh=SkeletalMesh'HPModels.WandMesh';
}

// One packet per tick (IpDrv reads one in RMODE_Event); the companion waits for each reply before sending the next.
event ReceivedText(IpAddr Addr, string Text)
{
    PacketFrom=Addr;
    PacketText=Text;
    NewPacket=True;
}

function int TakeInt(out string S)
{
    local int N,V;
    N=InStr(S," ");
    V=int(Left(S,N));
    S=Mid(S,N+1);
    return V;
}

function vector OffsetAt(int I)
{
    local vector V;
    V.X=PoseData[I];
    V.Y=PoseData[I+1];
    V.Z=PoseData[I+2];
    return V*0.06;
}

function rotator FacingAt(int I)
{
    local rotator R;
    R.Pitch=PoseData[I+3];
    R.Yaw=PoseData[I+4];
    R.Roll=PoseData[I+5];
    return R;
}

// Flying Car: the wand steers like a joystick. Pointing it 30 degrees left, right, up or down from the F8 forward is a full
// turn (the mouse's own limit); the car reads aJoyBroomYaw/Pitch in PlayerMove and PlayerTrack.
// shortcut: assumes the engine clears these input axes before PlayerInput, not between our Tick and the car's; check in game.
function SteerCar(FlyingCarHarry C)
{
    local rotator R;
    local float Yaw,Pitch;
    if (C==None || C.fJoyBroomSensitivity<=0) return;
    R=FacingAt(12);
    Yaw=FClamp((((R.Yaw+32768) & 65535)-32768)/5461.0,-1,1);
    Pitch=FClamp((((R.Pitch+32768) & 65535)-32768)/5461.0,-1,1);
    if (Abs(Yaw)<0.15) Yaw=0;
    if (Abs(Pitch)<0.15) Pitch=0;
    // fYawControl=aJoyBroomYaw*sens (positive turns right); fPitchControl=-aJoyBroomPitch*sens, flipped by the invert option.
    C.aJoyBroomYaw=1.2*Yaw/C.fJoyBroomSensitivity;
    C.aJoyBroomPitch=-Pitch/C.fJoyBroomSensitivity;
    if (C.bInvertBroomPitch) C.aJoyBroomPitch=-C.aJoyBroomPitch;
}

// Local turns a mesh inside Base's own frame (rotator + rotator only adds the angles, which twists tilted hands).
function rotator Compose(rotator Base,rotator Local)
{
    local vector X,Y,Z;
    GetAxes(Local,X,Y,Z);
    return OrthoRotation(X>>Base,Y>>Base,Z>>Base);
}

function Restore(Harry H)
{
    AdjustSpeed(H,0);
    if (!InView) return;
    if (H.Cam!=None) H.Cam.Enable('Tick');
    H.DrawType=OldDraw;
    H.FovAngle=OldFov;
    H.DesiredFOV=OldDesiredFov;
    if (OldWeapon!=None) OldWeapon.bHidden=WasHidden;
    HandL.bHidden=True;
    HandR.bHidden=True;
    Stick.bHidden=True;
    InView=False;
    InScene=False;
}

function UpdateView(Harry H,float Delta,string Page)
{
    local IpAddr From;
    local string S;
    local int I,J,NewYaw,NewJump,NewClick,MoveSpeed,YawStep;
    local int PX,PY;
    local bool Ready,Playing,Scene;
    local vector Origin,Eye,GripL,GripR;
    local rotator Body,Facing,RightRot,LeftRot;

    ClickPending=False;
    // Menus, pause, death and the Flying Car stay on the 2D screen.
    Ready=Page=="0" && H.Cam!=None && HPHud(H.myHUD)!=None && H.Health>0 &&
        H.Cam.CameraMode!=CM_FlyingCar && Level.Pauser=="";
    // One-liners and NPC remarks (popup subtitles, Harry free) stay playable.
    Playing=Ready && H.ViewTarget==H.Cam && H.Cam.CameraMode!=CM_CutScene && !HPHud(H.myHUD).bCutSceneMode &&
        !HPHud(H.myHUD).managerCutScene.bBothBordersActive && H.IsInState('PlayerWalking');
    // In-engine cutscenes (Harry captured, script camera) and other script states: VR from Harry's eyes,
    // the game camera left to the script so the scene runs on.
    Scene=Ready && !Playing;
    Age+=Delta;
    for (J=0;J<16;J++)
    {
        if (!NewPacket) break;
        NewPacket=False;
        From=PacketFrom;
        S=PacketText;
        if (Left(IpAddrToString(From),10)!="127.0.0.1:" || Left(S,4)!="VR2 ") continue;
        S=Mid(S,4);
        Flags=TakeInt(S);
        SequenceId=TakeInt(S);
        NewYaw=TakeInt(S);
        NewJump=TakeInt(S);
        MoveSpeed=TakeInt(S);
        NewClick=TakeInt(S);
        PX=TakeInt(S);
        PY=TakeInt(S);
        if (HavePacket && Age<0.4)
        {
            YawStep=((NewYaw-LastYaw+32768) & 65535)-32768;
            if (Playing && InView)
            {
                H.Cam.rCurrRotation.Yaw+=YawStep;
                H.Cam.rDestRotation.Yaw+=YawStep;
                if (NewJump==Jumps+1) H.bPressedJump=True;
            }
            if (Scene && InView) BodyYaw+=YawStep;
            if (Page!="0" && NewClick==Clicks+1 && PX>=0 && PY>=0 && PX<=10000 && PY<=10000)
            {
                ClickPending=True;
                ClickX=PX;
                ClickY=PY;
            }
        }
        LastYaw=NewYaw;
        Jumps=NewJump;
        Clicks=NewClick;
        for (I=0;I<18;I++) PoseData[I]=TakeInt(S);
        EyeSide=TakeInt(S);
        HalfIpd=TakeInt(S);
        Fov=TakeInt(S);
        FrameId=TakeInt(S);
        PortalScale=TakeInt(S);
        if (PortalScale<=0) PortalScale=1000;
        DebugMarks=TakeInt(S);
        HandFix.Pitch=TakeInt(S);
        HandFix.Yaw=TakeInt(S);
        HandFix.Roll=TakeInt(S);
        HandMirror=TakeInt(S);
        GripPoint.X=TakeInt(S)/10.0;
        GripPoint.Y=TakeInt(S)/10.0;
        GripPoint.Z=TakeInt(S)/10.0;
        WandTilt=TakeInt(S);
        Sequential=TakeInt(S);
        Age=0;
        HavePacket=True;
        // shortcut: state and camera mode in the reply only for HP2VR.log while scenes are being sorted out.
        if (Ready) SendText(From,"1 "$CanvasInfo$" state "$H.GetStateName()$" cam "$int(H.Cam.CameraMode)$" scene "$int(Scene)$" seq "$int(SeqActive));
        else SendText(From,Page);
    }
    if (Page=="0" && HavePacket && Age<0.4 && (Flags & 2)!=0 && H.Cam!=None && H.Cam.CameraMode==CM_FlyingCar)
        SteerCar(FlyingCarHarry(H));
    if (!Ready || !HavePacket || Age>0.4)
    {
        Restore(H);
        return;
    }
    if (!InView)
    {
        OldDraw=H.DrawType;
        OldWeapon=H.Weapon;
        if (OldWeapon!=None) WasHidden=OldWeapon.bHidden;
        OldFov=H.FovAngle;
        OldDesiredFov=H.DesiredFOV;
        BodyYaw=H.Cam.rCurrRotation.Yaw;
        InView=True;
    }
    if (Scene)
    {
        H.Cam.Enable('Tick');
        InScene=True;
    }
    else
    {
        // Back from a scene: the body keeps the direction the player had, whatever the script camera did.
        if (InScene)
        {
            H.Cam.rCurrRotation.Yaw=BodyYaw;
            H.Cam.rDestRotation.Yaw=BodyYaw;
            InScene=False;
        }
        // The game camera's Tick turns it back towards Harry, which made the view orbit him; the headset drives it instead.
        H.Cam.Disable('Tick');
        BodyYaw=H.Cam.rCurrRotation.Yaw;
    }
    if (J>0) AdjustSpeed(H,MoveSpeed);
    H.DrawType=DT_None;
    if (OldWeapon!=None) OldWeapon.bHidden=True;
    Body.Yaw=BodyYaw;
    Origin=H.Location;
    Origin.Z+=H.BaseEyeHeight;
    Eye=Origin+(OffsetAt(0)>>Body);
    if (!FastTrace(Eye,Origin)) Eye=Origin;
    Facing=Body+FacingAt(0);
    ViewEye=Eye;
    ViewFacing=Facing;
    // Sequential eyes (Sequential=1 in HP2VR.ini): the game's own view draws the left and right eye on alternate frames.
    // Portals draw meshes over nearer walls; the game's view does not. Scenes keep the portals (the script owns the camera).
    SeqActive=Sequential!=0 && Playing;
    if (SeqActive)
    {
        // The game draws a frame from the camera placed one update earlier (measured: the tagged eye was the other one),
        // so the tag names the eye and pose of the previous update.
        ShownEye=SeqEye;
        ShownFrame=SeqFrame;
        SeqFrame=FrameId;
        SeqEye=1-SeqEye;
        SeqPos=Eye+((vect(0,0.06,0)*HalfIpd*(SeqEye*2-1))>>Facing);
        if (!FastTrace(SeqPos,Eye)) SeqPos=Eye;
    }
    if (Fov>0)
    {
        H.FovAngle=Fov/100.0;        H.DesiredFOV=H.FovAngle;
    }
    HandL.bHidden=(Flags & 1)==0;
    HandR.bHidden=(Flags & 2)==0;
    Stick.bHidden=HandR.bHidden || (Flags & 4)==0;
    GripL=Origin+(OffsetAt(6)>>Body);
    GripR=Origin+(OffsetAt(12)>>Body);
    LeftRot=Body+FacingAt(6);
    RightRot=Body+FacingAt(12);
    if (DebugMarks>=3)
    {
        // Hand test: both controllers 30 cm in front of the eyes, pointing straight ahead (3) or to the right (4, side view).
        HandL.bHidden=False;
        HandR.bHidden=False;
        Stick.bHidden=False;
        GripL=Eye+(vect(30,-10,-6)>>Facing);
        GripR=Eye+(vect(30,10,-6)>>Facing);
        LeftRot=Facing;
        if (DebugMarks==4) LeftRot=Compose(Facing,rot(0,16384,0));
        RightRot=LeftRot;
    }
    // The mesh (VRHand.psk) is a right fist: forearm-to-knuckles along +Y, palm facing +X, thumb side +Z,
    // and a wand through the fist runs along +Z. Mirroring X makes the left hand.
    // HandFix turns it into the controller frame, WandTilt then pitches it so the wand, leaving the fist
    // between thumb and index at 45 degrees to the forearm, points along the controller. GripPoint (mesh units)
    // is the fist centre, put on the controller pivot.
    // Left hand pose from HP2VR.exe: Flags 8 = grip held, 16 = trigger held.
    HandL.Mesh=HandMeshes[1+((Flags>>3)&1)+2*((Flags>>4)&1)];
    HandL.DrawScale3D=vect(1,1,1);
    if (HandMirror==0) HandL.DrawScale3D.X=-1;
    else if (HandMirror==2) HandL.DrawScale3D.Z=-1;
    else HandL.DrawScale3D.Y=-1;
    HandL.SetRotation(Compose(Compose(LeftRot,rot(1,0,0)*WandTilt),HandFix));
    HandR.SetRotation(Compose(Compose(RightRot,rot(1,0,0)*WandTilt),HandFix));
    HandL.SetLocation(GripL-((GripPoint*vect(-1,1,1))>>HandL.Rotation));
    HandR.SetLocation(GripR-(GripPoint>>HandR.Rotation));
    // WandMesh runs along local -Z from the handle; the handle sits just behind the fist.
    Stick.SetLocation(GripR-vector(RightRot)*4);
    Stick.SetRotation(Compose(RightRot,rot(16384,0,0)));
    // The eyes are drawn from ViewEye/ViewFacing; the game camera only steers spell targeting, so it follows the wand while aiming.
    if (Playing)
    {
        if (SeqActive)
        {
            H.Cam.SetLocation(SeqPos);
            H.Cam.SetRotation(Facing);
        }
        else if (H.bIsAiming && !Stick.bHidden)
        {
            H.Cam.SetLocation(GripR);
            H.Cam.SetRotation(RightRot);
        }
        else
        {
            H.Cam.SetLocation(Eye);
            H.Cam.SetRotation(Facing);
        }
        // Spells fly from WeaponLoc+20*Z(WeaponRot) and the charge glow sits at WeaponLoc-20*Z; Harry's hidden mesh no longer updates them.
        // WeaponLoc at the VR wand tip (the wand is about 20 units): the spell starts just ahead of it, the glow at the handle.
        H.WeaponRot=Compose(RightRot,rot(-16384,0,0));
        H.WeaponLoc=Stick.Location+vector(RightRot)*20;
        // SpellCursor traces from CamTarget along vForward; the camera's own Tick (off in VR) normally updates both.
        H.Cam.vForward=vector(H.Cam.Rotation);
        if (H.Cam.CamTarget!=None) H.Cam.CamTarget.SetLocation(H.Cam.Location);
        // With sequential eyes the camera is the view, so aiming steers only the trace (from the wand, along it).
        if (SeqActive && H.bIsAiming && !Stick.bHidden)
        {
            H.Cam.vForward=vector(RightRot);
            if (H.Cam.CamTarget!=None) H.Cam.CamTarget.SetLocation(GripR);
        }
    }
}

event Destroyed()
{
    if (Harry(Owner)!=None) Restore(Harry(Owner));
    if (HandL!=None) HandL.Destroy();
    if (HandR!=None) HandR.Destroy();
    if (Stick!=None) Stick.Destroy();
    Super.Destroyed();
}
