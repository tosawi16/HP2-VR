class VRLink extends UdpLink transient;

// Harry's hand (HPModels.skHarryHandMesh) with finger poses baked in by HP2VR's hand script (Models\*.psk):
// the right hand holds the wand; the left one closes middle-ring-little on grip and the index on the trigger.
#exec MESH MODELIMPORT MESH=VRHandWand MODELFILE=Models\VRHandWand.psk
#exec MESH MODELIMPORT MESH=VRHandOpen MODELFILE=Models\VRHandOpen.psk
#exec MESH MODELIMPORT MESH=VRHandGrip MODELFILE=Models\VRHandGrip.psk
#exec MESH MODELIMPORT MESH=VRHandIndex MODELFILE=Models\VRHandIndex.psk
#exec MESH MODELIMPORT MESH=VRHandFist MODELFILE=Models\VRHandFist.psk
// A fully masked (see-through) texture: VRConsole swaps it in for the cinema borders while the view is in VR.
#exec TEXTURE IMPORT NAME=VRClear FILE=Models\VRClear.bmp FLAGS=2 MIPS=OFF

var VRProp HandL,HandR,Stick;
// Pose for the camera just prepared by UpdateView. DrawWorld is still using the previous camera.
var vector GripL,GripR,WandBase;
var rotator LeftRot,RightRot;
var bool HandsPending,HideWand;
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
// Controller buttons held (1 A, 2 X, 4 right trigger) now and on the last packet.
var int Buttons,OldButtons;
// Spell lesson arrows from the right stick (HP2VR.exe): a count and the last direction (0 up, 1 down, 2 left, 3 right).
var int Arrows,NewArrows,ArrowDir,LessonKeySet;
var bool ArrowPending,InLesson;
// Full frames (Sequential=2 from HP2VR.exe): hp2vrhook.dll draws both eyes in one pass from the view sent to it every tick.
var bool FullActive,ViewSent;
// A story cinematic is shown on the 2D screen (see IsStory); the Flying Car level is skipped once (see SkipFlyingCar).
var bool Story,SkipDone;
// The wand's direction (VRConsole draws the vendor menu's pointer from it); VendorPick: 1 Yes, 2 No, 0 neither.
var rotator WandRot;
var bool WandShown;
var int VendorPick,WandU,WandT;
var bool VendorShown;
// Console mouse positions over the vendor bar's Yes and No buttons, found once per offer.
var bool VendorFound;
// An answer is held for a few ticks with the mouse kept on its button: the game reads it in PlayerInput, after the
// console's UWindow pass has put the mouse back to the Windows cursor (Game.log: over the button at the press, yet no
// answer). ReplyX/ReplyY are where the mouse must stay; VRConsole puts it back after each render.
var int ReplyTicks;
var float ReplyX,ReplyY;
var float YesX,YesY,NoX,NoY;
// Climbing draws Harry invisibly instead of not at all (see UpdateView).
var bool Climbing;
var ERenderStyle OldStyle;
var float OldGlow,OldOpacity;
// Smoothed floor height for the view (see UpdateView).
var float SmoothZ;
var bool SmoothValid;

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

// A: skips a cutscene (the game's Enter), Flying Car and broom boost. X: next duel spell. Set only when a button changes, so keyboard and gamepad keep working.
function GameButtons(Harry H)
{
    local bool A,X;
    A=(Buttons & 1)!=0;
    X=(Buttons & 2)!=0;
    if (A!=((OldButtons & 1)!=0))
    {
        if (FlyingCarHarry(H)!=None) H.bCarBoost=byte(A);
        if (BroomHarry(H)!=None) H.bBroomBoost=byte(A);
        // Only a press made during the scene: an A still held from a jump must not skip it.
        H.bSkipCutScene=byte(A && HPHud(H.myHUD).bCutSceneMode);
    }
    // The game switches on release (harry.HandleDuelPlayerInput).
    if (X!=((OldButtons & 2)!=0) && (H.bInDuelingMode || !X)) H.bDuelCycleSpell=byte(X);
    Vendor(H);
    Lesson(H);
    OldButtons=Buttons;
}

// Spell lessons: a right stick push presses the lesson's arrow for one tick; SpellLessonTrigger.PlayGame still decides
// whether it was the right arrow at the right time. Idea from The-Logeen/HP2VR (MIT).
function Lesson(Harry H)
{
    local SpellLessonTrigger L;
    if (LessonKeySet>0)
    {
        H.bSpellLessonUp=0;
        H.bSpellLessonDown=0;
        H.bSpellLessonLeft=0;
        H.bSpellLessonRight=0;
        LessonKeySet=0;
    }
    L=HPHud(H.myHUD).managerSpellLesson;
    if (!ArrowPending) return;
    ArrowPending=False;
    if (L==None || !L.IsInState('PlayGame')) return;
    if (ArrowDir==0) H.bSpellLessonUp=1;
    else if (ArrowDir==1) H.bSpellLessonDown=1;
    else if (ArrowDir==2) H.bSpellLessonLeft=1;
    else H.bSpellLessonRight=1;
    LessonKeySet=1;
}

// Vendor offers (Yes/No bar): VRConsole draws them as a floating menu picked with the wand. The game checks its own mouse
// against the bar, so the console mouse is kept on the button the wand points at and the right trigger answers.
function Vendor(Harry H)
{
    local VendorManager V;
    local HPConsole Con;
    local vector L,P;
    local float S;
    V=HPHud(H.myHUD).CurrVendorManager;
    Con=HPConsole(H.Player.Console);
    if (ReplyTicks>0)
    {
        ReplyTicks--;
        H.bVendorReply=byte(ReplyTicks>0);
        if (Con!=None) { Con.MouseX=ReplyX; Con.MouseY=ReplyY; }
        if (ReplyTicks>0) return;
    }
    VendorPick=0;
    VendorShown=V!=None && Con!=None && Con.Root!=None && V.IsInState('VendorTransaction');
    if (!VendorShown)
    {
        VendorFound=False;
        return;
    }
    // The menu (drawn by HP2VR.exe, 2 m = 120 UU ahead of the eyes) in tangents: Yes left, No right, 6 to 15 degrees down.
    // The pick is where the wand's ray meets the menu: the hand sits below and beside the eyes, so the ray's direction
    // alone (as before) missed the buttons by about a button's width.
    L=vector(WandRot)<<ViewFacing;
    WandU=9999;
    WandT=9999;
    if (Stick!=None) P=(Stick.Location-ViewEye)<<ViewFacing;
    if (WandShown && Stick!=None && L.X>0.2 && P.X<100)
    {
        S=(120-P.X)/L.X;
        WandU=1000*(P.Y+S*L.Y)/120;
        WandT=1000*(P.Z+S*L.Z)/120;
        if (WandT<-100 && WandT>-260 && Abs(WandU)>30 && Abs(WandU)<300)
        {
            VendorPick=1;
            if (WandU>0) VendorPick=2;
        }
    }
    // Found again at each press: the HUD's layout (canvas size and origin) changes with the view, and buttons found
    // for an older layout left the trigger doing nothing.
    if ((Buttons & 4)!=0 && (OldButtons & 4)==0) VendorFound=False;
    if (!VendorFound && V.VendorCanvas!=None) VendorFound=FindVendorButtons(V,Con);
    if (!VendorFound || VendorPick==0) return;
    Con.MouseX=YesX;
    Con.MouseY=YesY;
    if (VendorPick==2)
    {
        Con.MouseX=NoX;
        Con.MouseY=NoY;
    }
    if ((Buttons & 4)!=0 && (OldButtons & 4)==0)
    {
        H.bVendorReply=1;
        ReplyTicks=4;
        ReplyX=Con.MouseX;
        ReplyY=Con.MouseY;
        // shortcut: logs each vendor answer while the trigger is being sorted out; drop once it works.
        Log("HP2VR vendor reply: pick "$VendorPick$" mouse "$int(Con.MouseX)$","$int(Con.MouseY)$" yes "$YesX$","$YesY$" no "$NoX$","$NoY$" over yes "$V.IsMouseOverVendorYes()$" over no "$V.IsMouseOverVendorNo()$" root "$int(Con.Root.WinWidth)$"x"$int(Con.Root.WinHeight));
    }
}

// For HP2VR.exe's vendor menu overlay: shown, the answer the wand points at, and the wand's tangents * 1000 (9999 when off
// the menu). The rest of the HUD is the game's own, drawn into the eyes.
function string HudLine()
{
    if (!VendorShown) return "0 0 9999 9999";
    return "1 "$VendorPick$" "$WandU$" "$WandT;
}

// Story cinematics play on HP2VR.exe's 2D screen: Harry captured under both cinema borders, by a scene that plays once.
// NPC chatter (scenes that can play again) and vendors stay in VR.
// shortcut: "plays once" stands for "story"; check in game which scenes land on which side.
function bool IsStory(HPHud Hud)
{
    local CutScene C;
    if (!Hud.bCutSceneMode && !Hud.managerCutScene.bBothBordersActive) return False;
    if (Hud.CurrVendorManager!=None && Hud.CurrVendorManager.IsInState('VendorTransaction')) return False;
    foreach AllActors(class'CutScene',C)
        if (C.bPlaying && C.bPlayOnce) return True;
    return False;
}

// The Flying Car level is skipped in VR (there the car is the player's own body): its own exit is taken at once.
function SkipFlyingCar(Harry H)
{
    local TriggerChangeLevel T;
    if (SkipDone || FlyingCarHarry(H)==None || Level.TimeSeconds<1) return;
    SkipDone=True;
    foreach AllActors(class'TriggerChangeLevel',T)
        if (T.NewMapName!="" && InStr(Caps(T.NewMapName),"STARTUP")<0)
        {
            Log("HP2VR: Flying Car level skipped in VR, loading "$T.NewMapName);
            H.LoadLevel(T.NewMapName);
            return;
        }
    Log("HP2VR: Flying Car level has no exit to skip to");
}

// Full frames: the head's centre and facing, half the eye distance (UU), the FOV and the frame id, to hp2vrhook.dll.
// Sent every tick before the frame is drawn; "VIEW 0" stops it (the game then draws its own camera again).
function SendView(bool On,float FovAngle)
{
    local IpAddr A;
    A=PacketFrom;
    A.Port=27944;
    if (!On)
    {
        if (ViewSent) SendText(A,"VIEW 0");
        ViewSent=False;
        return;
    }
    SendText(A,"VIEW "$ViewEye.X$" "$ViewEye.Y$" "$ViewEye.Z$" "$ViewFacing.Pitch$" "$ViewFacing.Yaw$" "$ViewFacing.Roll$" "$(HalfIpd*0.06)$" "$FovAngle$" "$(FrameId & 255));
    ViewSent=True;
}

// shortcut: scans the console mouse over the screen (8-unit steps) with the game's own hit test, once per offer; a few ms.
function bool FindVendorButtons(VendorManager V,HPConsole Con)
{
    local float X,Y,SaveX,SaveY,W,H;
    local bool Yes,No;
    SaveX=Con.MouseX;
    SaveY=Con.MouseY;
    // The whole view, not just the root window: in full frames the root is narrowed to the HUD region while the
    // buttons sit at its moved origin, outside the root's own size.
    W=FMax(Con.Root.WinWidth,Con.FrameX/FMax(Con.Root.GUIScale,0.1));
    H=FMax(Con.Root.WinHeight,Con.FrameY/FMax(Con.Root.GUIScale,0.1));
    for (Y=0;Y<H && !(Yes && No);Y+=8)
        for (X=0;X<W;X+=8)
        {
            Con.MouseX=X;
            Con.MouseY=Y;
            if (!Yes && V.IsMouseOverVendorYes())
            {
                Yes=True;
                YesX=X+4;
                YesY=Y+4;
            }
            if (!No && V.IsMouseOverVendorNo())
            {
                No=True;
                NoX=X+4;
                NoY=Y+4;
            }
        }
    Con.MouseX=SaveX;
    Con.MouseY=SaveY;
    return Yes && No;
}

// Local turns a mesh inside Base's own frame (rotator + rotator only adds the angles, which twists tilted hands).
function rotator Compose(rotator Base,rotator Local)
{
    local vector X,Y,Z;
    GetAxes(Local,X,Y,Z);
    return OrthoRotation(X>>Base,Y>>Base,Z>>Base);
}

function EndClimb(Harry H)
{
    if (!Climbing) return;
    H.Style=OldStyle;
    H.ScaleGlow=OldGlow;
    H.Opacity=OldOpacity;
    Climbing=False;
}

function Restore(Harry H)
{
    AdjustSpeed(H,0);
    SendView(False,0);
    FullActive=False;
    HandsPending=False;
    if (!InView) return;
    EndClimb(H);
    SmoothValid=False;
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
    local string S,Reply;
    local int I,J,NewYaw,NewJump,NewClick,MoveSpeed,YawStep;
    local int PX,PY;
    local bool Ready,Playing,Scene;
    local vector Origin,Eye;
    local rotator Body,Facing;
    local HPHud Hud;

    ClickPending=False;
    Hud=HPHud(H.myHUD);
    Story=Page=="0" && Hud!=None && IsStory(Hud);
    // During a spell lesson the right stick gives the arrows, so it does not turn the body.
    InLesson=Hud!=None && Hud.managerSpellLesson!=None && Hud.managerSpellLesson.IsInState('PlayGame');
    // Menus, pause, death, story cinematics and the Flying Car stay on the 2D screen.
    Ready=Page=="0" && H.Cam!=None && Hud!=None && H.Health>0 &&
        H.Cam.CameraMode!=CM_FlyingCar && Level.Pauser=="" && !Story;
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
            if (InLesson) YawStep=0;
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
        Buttons=TakeInt(S);
        NewArrows=TakeInt(S);
        ArrowDir=TakeInt(S);
        if (HavePacket && NewArrows!=Arrows) ArrowPending=True;
        Arrows=NewArrows;
        Age=0;
        HavePacket=True;
        // "seq": 2 full frames, 1 sequential eyes, 0 side-by-side portals (HP2VR.exe sizes the eyes by it).
        // shortcut: state and camera mode in the reply only for HP2VR.log while scenes are being sorted out.
        // Every reply ends in " #<frame id>": HP2VR.exe sends its next packet only once its latest one is answered, so
        // packets sent while the game was loading do not stay queued (one is read per tick) and delay every pose after.
        if (Ready) Reply="1 "$CanvasInfo$" state "$H.GetStateName()$" cam "$int(H.Cam.CameraMode)$" scene "$int(Scene)$" seq "$(2*int(FullActive)+int(SeqActive))$" hud "$HudLine();
        else if (Story) Reply="C";
        else Reply=Page;
        SendText(From,Reply$" #"$FrameId);
    }
    if (Page=="0" && HavePacket && Age<0.4) SkipFlyingCar(H);
    if (Page=="0" && HavePacket && Age<0.4 && (Flags & 2)!=0 && H.Cam!=None && H.Cam.CameraMode==CM_FlyingCar)
        SteerCar(FlyingCarHarry(H));
    if (Page=="0" && HavePacket && Age<0.4 && HPHud(H.myHUD)!=None) GameButtons(H);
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
    // Climbing moves Harry onto the ledge by the climb animation's root motion, which an undrawn mesh skipped: he only
    // rose and fell back (confirmed in game). While climbing he is drawn, but additive at 1% opacity: the glow alone
    // still showed a see-through Harry.
    // shortcut: not 0% in case the renderer skips fully transparent meshes (and their root motion); check in game.
    if (H.IsInState('Mounting') || H.IsInState('MountFinish'))
    {
        if (!Climbing)
        {
            OldStyle=H.Style;
            OldGlow=H.ScaleGlow;
            OldOpacity=H.Opacity;
            Climbing=True;
        }
        H.DrawType=OldDraw;
        H.Style=STY_Translucent;
        H.ScaleGlow=0;
        H.Opacity=0.01;
    }
    else
    {
        EndClimb(H);
        H.DrawType=DT_None;
    }
    if (OldWeapon!=None) OldWeapon.bHidden=True;
    Body.Yaw=BodyYaw;
    Origin=H.Location;
    // Stair steps lift or drop Harry at once; the view glides after him instead (about 0.3 s per step), like on a ramp.
    // Jumps, falls and anything over 64 UU (teleports, level parts) still move the view at once.
    if (H.Physics==PHYS_Walking && SmoothValid && Abs(Origin.Z-SmoothZ)<64)
        SmoothZ+=(Origin.Z-SmoothZ)*FMin(1,Delta*10);
    else
        SmoothZ=Origin.Z;
    SmoothValid=True;
    Origin.Z=SmoothZ+H.BaseEyeHeight;
    Eye=Origin+(OffsetAt(0)>>Body);
    if (!FastTrace(Eye,Origin)) Eye=Origin;
    Facing=Body+FacingAt(0);
    ViewEye=Eye;
    ViewFacing=Facing;
    // Sequential eyes (Sequential=1 in HP2VR.ini): the game's own view draws the left and right eye on alternate frames.
    // Portals draw meshes over nearer walls; the game's view does not. Scenes keep the portals (the script owns the camera).
    SeqActive=Sequential==1 && Playing;
    // Full frames (HP2VR.exe sends 2 when hp2vrhook.dll hooked the engine): every frame is drawn once per eye from this
    // view, in play and in scenes alike; the game camera stays free for aiming and for the scene's script.
    if (Fov>0)
    {
        H.FovAngle=Fov/100.0;
        H.DesiredFOV=H.FovAngle;
    }
    FullActive=Sequential==2;
    SendView(FullActive,H.FovAngle);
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
    GripL=Origin+(OffsetAt(6)>>Body);
    GripR=Origin+(OffsetAt(12)>>Body);
    LeftRot=Body+FacingAt(6);
    RightRot=Body+FacingAt(12);
    WandRot=RightRot;
    WandShown=(Flags & 2)!=0;
    if (DebugMarks>=3)
    {
        // Hand test: both controllers 30 cm in front of the eyes, pointing straight ahead (3) or to the right (4, side view).
        GripL=Eye+(vect(30,-10,-6)>>Facing);
        GripR=Eye+(vect(30,10,-6)>>Facing);
        LeftRot=Facing;
        if (DebugMarks==4) LeftRot=Compose(Facing,rot(0,16384,0));
        RightRot=LeftRot;
    }
    // Keep aiming on the current controller sample. Only the visible actors wait for the matching camera.
    HideWand=DebugMarks<3 && (Flags & 6)!=6;
    WandBase=GripR-vector(RightRot)*4;
    HandsPending=True;
    if (!FullActive && !SeqActive) ApplyHandPose(); // DrawPortal uses this tick's ViewEye.
    // The eyes are drawn from ViewEye/ViewFacing; the game camera only steers spell targeting, so it follows the wand while aiming.
    if (Playing)
    {
        // With full frames hp2vrhook.dll draws from this camera when it sits on the eye (the VIEW packet can be a tick
        // old), so it stays on the eye while aiming too; aiming then steers only the trace, as with sequential eyes.
        if (SeqActive)
        {
            H.Cam.SetLocation(SeqPos);
            H.Cam.SetRotation(Facing);
        }
        else if (H.bIsAiming && !HideWand && !FullActive)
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
        H.WeaponLoc=WandBase+vector(RightRot)*20;
        // SpellCursor traces from CamTarget along vForward; the camera's own Tick (off in VR) normally updates both.
        H.Cam.vForward=vector(H.Cam.Rotation);
        if (H.Cam.CamTarget!=None) H.Cam.CamTarget.SetLocation(H.Cam.Location);
        // With sequential eyes the camera is the view, so aiming steers only the trace (from the wand, along it).
        if ((SeqActive || FullActive) && H.bIsAiming && !HideWand)
        {
            H.Cam.vForward=vector(RightRot);
            if (H.Cam.CamTarget!=None) H.Cam.CamTarget.SetLocation(GripR);
        }
    }
}

// In full and sequential modes the engine takes the camera before Console.Tick, then draws the
// world after Tick. Leave the three actors together at the captured pose until that draw finishes.
function ApplyHandPose()
{
    HandsPending=False;
    HandL.bHidden=DebugMarks<3 && (Flags & 1)==0;
    HandR.bHidden=DebugMarks<3 && (Flags & 2)==0;
    Stick.bHidden=HideWand;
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
    Stick.SetLocation(WandBase);
    Stick.SetRotation(Compose(RightRot,rot(16384,0,0)));
}

event Destroyed()
{
    if (Harry(Owner)!=None) Restore(Harry(Owner));
    if (HandL!=None) HandL.Destroy();
    if (HandR!=None) HandR.Destroy();
    if (Stick!=None) Stick.Destroy();
    Super.Destroyed();
}

// Menus pause the level, and a paused level ticks no actors: without this the UDP link reads nothing in menus,
// so HP2VR.exe never learns a menu is open and its wand pointer (and VR Options) stay off.
defaultproperties
{
    bAlwaysTick=True
}
