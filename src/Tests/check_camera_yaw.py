"""Exercise the first-person yaw helpers against real engine types without game assets."""
from pathlib import Path
import subprocess,tempfile,re,os,argparse,shutil
a=argparse.ArgumentParser(description=__doc__)
a.add_argument('engine',type=Path)
a.add_argument('--overlay',type=Path)
a.add_argument('--cc',default='clang')
args=a.parse_args()
roots=[x/'src' for x in (args.overlay,args.engine) if x]
def load(k):return next((r/k).read_text(encoding='utf8')for r in roots if (r/k).exists())
def extract(src,n):
 m=re.search(r'^[^\s#][^\n;]*\b'+n+r'\([^\n;]*\)\n\{',src,re.M)
 assert m,n
 return src[m.start():src.index('\n}',m.end())+2]
c=load('Devices/sithControl.c')
m=load('Primitives/rdMatrix.c')
cam=load('Engine/sithCamera.c')
cog=load('Cog/sithCogFunctionThing.c')
preamble=r"""
#include "types.h"
#include <stdio.h>
#include <string.h>
#include <assert.h>
#include <math.h>
static SithThing pl,other,*sithPlayer_g_pLocalPlayerThing=&pl;
static SithSector sector;
static SithWorld world, *sithWorld_g_pCurrentWorld = &world;
static int sithControl_msIdle, sithControl_bOpened;
static int stdControl_Open(void) { return 1; }
static int stdControl_Close(void) { return 1; }
static SithCamera sithCamera_g_aCameras[2], *sithCamera_g_pCurCamera=&sithCamera_g_aCameras[0];
static int sithNet_isMulti, sithNet_tickrate, g_sithMode, g_debugmodeFlags;
static flex_t sithTime_g_fps=500, sample;
static flex_t sithControl_GetAxis(int key){assert(key==INPUT_FUNC_TURN);return sample;}
void sithControl_ClearPendingTurn(void);
static void stdControl_ReadControls(void){}
static void stdControl_FinishRead(void){}
static void rdMatrix_Identity34(rdMatrix34 *m){
    memset(m,0,sizeof(*m));
    m->rvec.x=m->lvec.y=m->uvec.z=1;
}
#define stdPlatform_Memcpy32 memcpy
"""
pre=preamble+r'''
#define SITH_ASSERTREL assert
#define COG_SHOULD_SYNC(c) 0
#define SITHTHING_SYNC_POS 1
#define sithThing_SyncThing(p,k) ((void)0)
#define rdVector_Copy3(dst,src) (*(dst)=*(src))
static rdVector3 incoming;
static SithThing* sithCogExec_PopThing(sithCog *_) {return &pl;}
static int sithCogExec_PopVector(sithCog *_,rdVector3 *v) {*v=incoming;return 1;}
static float rdVector_Normalize3Acc(rdVector3 *v){float l=sqrtf(v->x*v->x+v->y*v->y+v->z*v->z);if(l){v->x/=l;v->y/=l;v->z/=l;}return l;}
'''
driver=r"""
static void check(int state){
    assert(!!sithControl_CanPreview(&pl)==state);
}
int main(void){
    SithCamera *cam=sithCamera_g_pCurCamera;
    pl.signature=41;
    pl.sector=&sector;
    pl.type=SITH_THING_PLAYER;
    pl.moveType=SITH_MT_PHYSICS;
    pl.attach_flags=SITH_ATTACH_SURFACE;
    cam->type=1;cam->pPrimaryFocusThing=&pl;
    rdMatrix_Identity34(&pl.orient);
    check(1);
    assert(!sithControl_CanPreview(NULL));
    assert(!sithControl_CanPreview(&other));
    #define REJECT(member,test,reset) do {member=test; check(0);member=reset;check(1);}while(0)
    REJECT(sithNet_isMulti,1,0);
    REJECT(g_sithMode,2,0);
    REJECT(g_debugmodeFlags,DEBUGFLAG_NOCLIP,0);
    REJECT(pl.sector,NULL,&sector);
    REJECT(cam->type,4,1);
    REJECT(cam->pPrimaryFocusThing,&other,&pl);
    REJECT(sithCamera_g_pCurCamera,NULL,cam);
    REJECT(pl.flags,SITH_TF_DEAD,0);
    REJECT(pl.flags,SITH_TF_DESTROYED,0);
    REJECT(pl.actorParams.flags,SITH_AF_CONTROLSDISABLED,0);
    REJECT(pl.physicsParams.flags,SITH_PF_USEANGULARTHRUST,0);
    REJECT(pl.physicsParams.flags,SITH_PF_FLY,0);
    REJECT(pl.physicsParams.angularVelocity.x,1,0);
    REJECT(pl.physicsParams.angularVelocity.z,1,0);
    REJECT(pl.pAttachedThing,&other,NULL);
    REJECT(sector.flags,SITH_SECTOR_USETHRUST,0);
    REJECT(sector.flags,SITH_SECTOR_UNDERWATER,0);
    pl.attach_flags=0;check(1);
    sector.flags=SITH_SECTOR_UNDERWATER;check(1);
    pl.physicsParams.flags=SITH_PF_ONWATERSURFACE;check(1);
    pl.physicsParams.flags=sector.flags=0;
    pl.attach_flags=SITH_ATTACH_SURFACE;
    sithControl_physStepsThisFrame=0;
    sithControl_ReadControls();
    sample=.5f;
    sithControl_SetYaw(&pl,sithControl_GetTurnAxisVelocity(.5));
    sithControl_FinishRead();
    rdMatrix34 out=pl.orient;
    rdVector3 head={15,0,0};
    pl.actorParams.headPYR=head;
    sithControl_PreviewTurn(&out,&pl);
    assert(drawnYaw==.25f && pl.orient.lvec.x==0);
    assert(fabs(atan2(out.lvec.x,out.lvec.y)*57.295779513+.25)<1e-5);
    out=pl.orient;
    sithControl_ApplyInputView(&out,&head,&pl,0);
    assert(out.lvec.x==0);
    sithControl_ApplyInputView(&out,&head,&pl,1);
    assert(fabs(atan2(out.lvec.x,out.lvec.y)*57.295779513+.25)<1e-5);
    pl.orient.lvec.x=.01f;
    out=pl.orient;
    sithControl_ApplyInputView(&out,&head,&pl,1);
    assert(out.lvec.x==.01f);
    pl.orient.lvec.x=0;
    out=pl.orient;
    sithControl_ReadControls();
    readingControls=1;
    sithControl_physStepsThisFrame=1;
    sithControl_SetYaw(&pl,sithControl_TakeTurn(-.125f));
    assert(fabs(turnSpeed*DELTA_PHYSTICK_FPS-.125)<1e-5);
    head.x=12;
    sithControl_ApplyInputView(&out,&head,&pl,0);
    assert(head.x==15 && fabs(atan2(out.lvec.x,out.lvec.y)*57.295779513+.25)<1e-5);
    incoming=(rdVector3){40,0,0};
    sithCogFunctionThing_SetHeadPYR(NULL);
    head=pl.actorParams.headPYR;
    out=pl.orient;
    sithControl_ApplyInputView(&out,&head,&pl,0);
    assert(head.x==40 && out.lvec.x==0);
    sithControl_physStepsThisFrame=5;
    head.x=12;
    sithControl_ApplyInputView(&out,&head,&pl,0);
    assert(head.x==12 && out.lvec.x==0);
    #define PRIME() do { \
        sithControl_ReadControls(); \
        sithControl_physStepsThisFrame=0; \
        sithControl_SetYaw(&pl,sithControl_TakeTurn(.25f)); \
        sithControl_FinishRead(); \
        out=pl.orient; sithControl_PreviewTurn(&out,&pl); \
    } while(0)
    world.aThings = world.pLocalPlayer = &pl;
    world.numThingsLoaded = 1;
    assert(sithControl_Open());
    for (int i=0; i<7; i++) {
        pl.idx = i==4 ? 5 : 0;
        PRIME();
        sithControl_ReadControls();
        sithControl_SetYaw(&pl,75);
        if (i==1) sithControl_ReleaseTurn(&pl);
        if (i==2) sithWorld_g_pCurrentWorld=NULL;
        if (i==3) pl.signature++;
        if (i==5) sithNet_isMulti=1;
        if (i==6) world.pLocalPlayer=&other;
        sithControl_Close();
        assert(!turnOwner && !drawnYaw && !sithControl_turnAxisBank);
        assert(pl.physicsParams.angularVelocity.y==(i?75:0));
        assert(sithControl_Open());
        if (!i) {
            sithControl_SetYaw(&pl,19);
            assert(!pl.physicsParams.angularVelocity.y);
        }
        sithControl_FinishRead();
        world.pLocalPlayer=&pl;
        sithNet_isMulti=0;
        sithWorld_g_pCurrentWorld=&world;
    }
    PRIME();
    assert(drawnYaw==.25f);
    incoming=(rdVector3){1,0,0};
    sithCogFunctionThing_SetThingLook(NULL);
    out=pl.orient;
    sithControl_ApplyInputView(&out,&head,&pl,0);
    assert(fabs(atan2(out.lvec.x,out.lvec.y)*57.295779513-90)<1e-5);
    assert(!sithControl_turnAxisBank && !pl.physicsParams.angularVelocity.y);
    rdMatrix_Identity34(&pl.orient);
    PRIME();
    sithCamera_SetCameraFocus(cam,&other,NULL);
    sithCamera_SetCameraFocus(cam,&pl,NULL);
    assert(!drawnYaw);
    sithControl_ClearPendingTurn();
    PRIME();
    sithControl_ClearPendingTurn();
    assert(!drawnYaw && !sithControl_turnAxisBank);
    PRIME();
    sithControl_ReadControls();
    sithControl_FinishRead();
    assert(!drawnYaw && !sithControl_turnAxisBank && !pl.physicsParams.angularVelocity.y);
    PRIME();
    incoming=(rdVector3){0,125,0};
    sithCogFunctionThing_SetThingRotVel(NULL);
    sithControl_SetYaw(&pl,250);
    sithControl_ReadControls();
    sithControl_FinishRead();
    assert(!sithControl_turnAxisBank && !drawnYaw && pl.physicsParams.angularVelocity.y==125);
    sithControl_ReadControls();
    sithControl_physStepsThisFrame=1;
    sithControl_SetYaw(&pl,0);
    sithControl_FinishRead();
    assert(pl.physicsParams.angularVelocity.y==125 && !scriptOwner);
    PRIME();
    pl.signature++;
    sithControl_ReadControls();
    sithControl_FinishRead();
    assert(!sithControl_turnAxisBank && !drawnYaw && pl.physicsParams.angularVelocity.y==125);
    PRIME();
    sithNet_isMulti=1;
    sithControl_ReadControls();
    sithControl_FinishRead();
    assert(!sithControl_turnAxisBank && !drawnYaw && !pl.physicsParams.angularVelocity.y);
    PRIME();
    assert(!drawnYaw && sithControl_turnAxisBank==.25f);
    sithNet_isMulti=0;
    sithControl_ReadControls();
    assert(!sithControl_turnAxisBank && !pl.physicsParams.angularVelocity.y);
    sithControl_physStepsThisFrame=1;
    sithControl_SetYaw(&pl,75);
    sithControl_FinishRead();
    sithControl_ReadControls();
    sithControl_physStepsThisFrame=-1;
    sithControl_SetYaw(&pl,75);
    sithControl_FinishRead();
    assert(pl.physicsParams.angularVelocity.y==75);
    puts("Draw-only yaw, controls, script overrides, focus, reset, identity and session changes passed");
}
"""
with tempfile.TemporaryDirectory() as folder:
 unit=Path(folder)/'check.c'
 binary=Path(folder)/('check.exe' if os.name=='nt' else 'check')
 unit.write_text('\n'.join([pre,*[extract(m,'rdMatrix_'+n)for n in ('Copy34','Multiply34','PreMultiply34','BuildPlayerYaw34','BuildFromLook34')],c[c.index('int sithControl_physStepsThisFrame ='):c.index('// Added: Toggle crouch state')],*[extract(c,'sithControl_'+n) for n in ('ReadControls','FinishRead','Open','Close')],extract(cam,'sithCamera_SetCameraFocus'),*[extract(cog,'sithCogFunctionThing_'+n) for n in ('SetThingLook','SetHeadPYR','SetThingRotVel')],driver]),encoding='utf8')
 platform=['-DWIN32','-DPLATFORM_MINGW'] if os.name=='nt' else ['-DLINUX','-DPLATFORM_POSIX']
 subprocess.run([args.cc,'-O2','-DSTDSOUND_NULL','-DQOL_IMPROVEMENTS',*platform,*['-I'+str(r)for r in roots],str(unit),'-o',str(binary),*([]if os.name=='nt'else['-lm'])],timeout=45,check=True)
 subprocess.run([str(binary)],timeout=12,check=True)
