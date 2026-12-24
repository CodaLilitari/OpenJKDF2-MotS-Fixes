"""code.py LEVEL SCRIPT.. : cogc with the scenery cut out (sounds, voices, cameras, lights, texts, shakes, sparks)"""
import os, where
import subprocess,sys,re,os
n=int(os.environ.get('N','2500'))
e=dict(os.environ,N='40000')
for s in sys.argv[2:]:
    o=subprocess.run([sys.executable,where.HERE+'/cogc.py',sys.argv[1],s],capture_output=True,text=True,env=e).stdout
    o=re.sub(r'\b\w+ ?= ?(?=(?:PlayS|PlayV|PlayVoice|PlaySound|jkPlay|PlayMode|PlayKey))','',o,flags=re.I)
    o=re.sub(r'\b(?:jk)?(?:PlaySound\w*|PlayVoice\w*|PlayMode|PlayKey|PrintU\w*|Print\w*|SetSectorLight|SectorLight|SetSurfaceLight|SurfaceLight|ThingLight|SetCameraFocus|SetCurrentCamera|SetPOVShake|StopSound|ChangeSoundVol|ChangeSoundPitch|SetCameraFOV|SetCameraPosition|StopThing|StopAnim|StopKey|SetPulse|SetFaceGeoMode|JKPrintUNIString|jkPrintUNIString|NewColorEffect|FreeColorEffect|ModifyColorEffect|SetThingLight|PlaySong|SetMusicVol|SetThingAttachFlags|CreateBubble|jkSetSaberInfo|SurfaceAnim|StopSurfaceAnim|SlideWall|SlideFloor|SlideCeiling|SetMaterialCel)\((?:[^()]|\((?:[^()]|\([^()]*\))*\))*\);? ?','',o,flags=re.I)
    o=re.sub(r'\b(?:posOffset|angOffset) ?=[^;]*; ?|\bSleep\(GetSoundLen\([^)]*\)\); ?|\bSleep\(0?\.\d+\); ?|\bif ?\([^()]*\) ?(?=[;}])','',o)
    o=re.sub(r'\s+',' ',o.replace('\n','\n~')).replace('~','\n').replace('else { }','').replace('{ }','')
    print(o[:n])
