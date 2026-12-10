#!/usr/bin/env python3
"""Run the GetThingTemplateCount regression on four pinned public sources.
Requires Python 3 and a C11 compiler. Set CC if clang or cc is not on PATH.
Each run uses a temporary directory and fetches four small source files.
No game assets, git clone, binary downloads, Python packages, or credentials.
Each unmodified base must fail six of fourteen. Each proposed head must pass all.
Use --case shiny-before, shiny-head, trist-before, or trist-head for a single run.
"""
import argparse
import os
import pathlib
import re
import shutil
import subprocess
import tempfile
import urllib.request
ROOTS = {
    'shiny-before': ('shinyquagsire23','OpenJKDF2','08ebbaa0e5b0c25f57972802c9965fd0e89f379c'),
    'shiny-head': ('CodaLilitari','OpenJKDF2-MotS-Fixes','d7015447fc38f2b7c8be005dfb7ded5425fea92d'),
    'trist-before': ('tristamus','OpenJKDF2','3b9896e091e66ed449d0867bfc807ab20d710114'),
    'trist-head': ('CodaLilitari','OpenJKDF2-MotS-Fixes','b02fd062c1d4c25c66c7ee84223634fda27179c0'),
}
SOURCES = {
    'template':'src/World/sithTemplate.c', 'vm':'src/Cog/sithCogExec.c',
    'world':'src/World/sithThing.c', 'verb':'src/Cog/sithCogFunction.c',
}

HARNESS = r'''
#include <assert.h>
#include <stdint.h>
#include <math.h>
typedef float cog_flex_t;
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif
static void* allocate_guarded_region(size_t *size) {
#ifdef _WIN32
 SYSTEM_INFO info; GetSystemInfo(&info); *size=info.dwPageSize;
 void *base=VirtualAlloc(NULL,2 * *size,MEM_RESERVE,PAGE_NOACCESS);
 assert(base && VirtualAlloc(base,*size,MEM_COMMIT,PAGE_READWRITE));
#else
 *size=(size_t)sysconf(_SC_PAGESIZE);
 void *base=mmap(NULL,2 * *size,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
 assert(base!=MAP_FAILED && mprotect(base,*size,PROT_READ|PROT_WRITE)==0);
#endif
 return base;
}
static void release_guarded_region(void* base,size_t size) {
#ifdef _WIN32
 (void)size; assert(VirtualFree(base,0,MEM_RELEASE));
#else
 assert(munmap(base,2*size)==0);
#endif
}
enum { SITHCOG_VALUE_SYMBOLID=1, SITHCOG_VALUE_FLOAT=2, SITHCOG_VALUE_INT=3, SITH_THING_CORPSE=9, SITHCOGVM_MAX_STACKSIZE=64 };
#define SITH_ASSERTREL(x) assert(x)
#define stdPlatform_Memcpy32 memmove
typedef double flex64_t;
typedef struct {int32_t type; union {int32_t data[6]; intptr_t dataAsPtrs[3]; float dataAsFloat[6];};} SithCogSymbolValue;
typedef struct {SithCogSymbolValue val;} SithCogSymbol;
typedef struct {SithCogSymbolValue stack[SITHCOGVM_MAX_STACKSIZE]; int stackPos; void* pSymbolTable;} sithCog;
typedef struct SithThing {int type; struct SithThing* pTemplate;} SithThing;
typedef struct {int numThingsLoaded, numThings, numThingTemplates; SithThing* aThings; SithThing* aThingTemplates;} SithWorld;
static SithWorld* sithWorld_g_pCurrentWorld;
static SithWorld* sithWorld_g_pStaticWorld;
static int32_t sithNet_things[32],sithNet_thingsIdx;
static SithCogSymbol* sithCogParse_GetSymbolByID(void* t,int id) {(void)t;(void)id;abort();}
'''

CASES = r'''
enum WorldKind { POSTPROCESSED, ZERO_INITIALIZED, HIGH_WATER_AT_CAPACITY };
typedef struct {
 const char* name;
 int capacity;
 const char* arrangement; // X=matching, O=other, C=matching corpse, S=stock template X, .=free
 int expected_high;
 int template_id;
 int expected_count; // -1 expects the invalid lookup to leave no result
 enum WorldKind kind;
} Case;
int main(void) {
 const Case tests[]={
  {"empty unallocated",0,"",-1,1,0},
  {"allocated but empty",7,".......",-1,1,0},
  {"sole live thing in slot zero",1,"X",0,1,1},
  {"ordinary contiguous",5,"XXO",2,1,2},
  {"different template at high-water",6,".X.O",3,1,1},
  {"interior + high-water matches",9,".XX..X",5,1,3},
  {"sparse final allocated slot",8,".X.....X",7,1,2},
  {"only final allocated slot",8,".......X",7,1,1},
  {"all allocated slots",8,"XXXXXXXX",7,1,8},
  {"reject corpse and free including final corpse",7,"X....CC",6,1,1},
  {"static and level template identities",5,"X.S.S",4,0x8001,2},
  {"invalid template ID preserves stack behavior",3,"..X",2,-1,-1},
  {"zero-initialized world, no slots or level templates",0,"",0,0x8001,0,ZERO_INITIALIZED},
  {"full pool, high-water equals capacity",8,"XXXXXXXX",8,1,8,HIGH_WATER_AT_CAPACITY},
 };
 size_t pg; void* mem=allocate_guarded_region(&pg);
 SithThing tpl[3]={0},stat[3]={0};int failures=0;
 for(size_t c=0;c<sizeof(tests)/sizeof(tests[0]);++c) {
  const Case* t=&tests[c];
  SithThing* slots=t->capacity ? (SithThing*)((char*)mem+pg-sizeof(SithThing)*(size_t)t->capacity) : NULL;
  if(slots)memset(slots,0,sizeof(*slots)*(size_t)t->capacity);
  SithWorld world={t->capacity,77,3,slots,tpl},static_world={0,-1,3,NULL,stat};
  sithWorld_g_pCurrentWorld=&world;sithWorld_g_pStaticWorld=&static_world;
  for(int i=0;i<t->capacity;++i){
   char ch=i<(int)strlen(t->arrangement)?t->arrangement[i]:'.';
   slots[i].type=ch=='.'?0:ch=='C'?SITH_THING_CORPSE:5;
   slots[i].pTemplate=ch=='S'?&stat[1]:ch=='O'?&tpl[2]:&tpl[1];
  }
  if(t->kind==ZERO_INITIALIZED) {
   world=(SithWorld){0};
   assert(world.aThings==NULL && world.numThingsLoaded==0 && world.numThings==0);
   // The valid static-world template makes the tested verb run its loop.
   assert(sithTemplate_GetTemplateByIndex(t->template_id)==&stat[1]);
  } else {
   sithThing_LoadPostProcess();
   if(t->kind==HIGH_WATER_AT_CAPACITY) {
    assert(world.numThings+1==world.numThingsLoaded);
    world.numThings=world.numThingsLoaded;
   }
  }
  assert(world.numThings==t->expected_high);
  sithCog cog={0};sithCogFunction_GetThingCount(&cog);
  assert(cog.stackPos==1 && cog.stack[0].type==SITHCOG_VALUE_INT && cog.stack[0].data[0]==t->capacity);cog.stackPos=0;
  sithCogExec_PushInt(&cog,t->template_id);sithCogFunction_GetThingTemplateCount(&cog);
  int result=cog.stackPos==0?-1:cog.stack[0].data[0];assert(cog.stackPos<=1);
  int ok=result==t->expected_count;failures+=!ok;
  printf("%s | expected=%d actual=%d high=%d capacity=%d | %s\n",t->name,t->expected_count,result,world.numThings,t->capacity,ok?"PASS":"FAIL");
 }
 release_guarded_region(mem,pg);
 printf("TOTAL %d failures out of %u\n",failures,(unsigned)(sizeof(tests)/sizeof(tests[0])));
 return failures!=0;
}
'''

def extract(source, name):
    marker = re.search(r'^[a-zA-Z_][^\n;{}]*\b' + name + r'\([^\n]*?\)\s*\{', source, re.M)
    if not marker:
        raise ValueError(f'Missing {name}')
    return source[marker.start():source.index('\n}', marker.end())+2]

def run(case, directory, compiler):
    owner, repo, ref = ROOTS[case]
    raw = f'https://raw.githubusercontent.com/{owner}/{repo}/{ref}/'
    sources = {}
    for key, path in SOURCES.items():
        with urllib.request.urlopen(raw + path, timeout=25) as response:
            sources[key] = response.read().decode('utf8')
    funcs = [('template','sithTemplate_GetTemplateByIndex'),('vm','sithCogExec_PopSymbol'),
             ('vm','sithCogExec_PopTemplate'),('vm','sithCogExec_PushStack'),('vm','sithCogExec_PushInt'),
             ('world','sithThing_LoadPostProcess'),('verb','sithCogFunction_GetThingCount'),
             ('verb','sithCogFunction_GetThingTemplateCount')]
    if case.startswith('trist'):
        funcs.insert(1, ('vm','sithCogExec_FlexToInt'))
    directory.mkdir()
    program = directory / 'check.c'
    executable = directory / ('check.exe' if os.name == 'nt' else 'check')
    program.write_text('\n'.join([HARNESS, *(extract(sources[file], name) for file, name in funcs), CASES]), encoding='utf8')
    args = [compiler,'-std=c11','-O1','-D_DEFAULT_SOURCE','-Wno-unused-variable',str(program),'-o',str(executable)]
    if os.name != 'nt':
        args.append('-lm')
    subprocess.run(args, check=True, timeout=60)
    result = subprocess.run([str(executable)], capture_output=True, text=True, timeout=15)
    print(f'\n{case} at {ref}\n{result.stdout}',flush=True)
    expected = 6 if case.endswith('before') else 0
    if result.returncode != int(bool(expected)) or f'TOTAL {expected} failures out of 14' not in result.stdout:
        raise RuntimeError(result.stderr or 'Unexpected results')

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--case', choices=ROOTS)
    args = parser.parse_args()
    cc = os.environ.get('CC') or shutil.which('clang') or shutil.which('cc')
    if not cc:
        parser.error('Install a C11 compiler or set CC to its executable.')
    with tempfile.TemporaryDirectory(prefix='jk-thing-count-') as tmp:
        for case in ([args.case] if args.case else ROOTS):
            run(case, pathlib.Path(tmp)/case, cc)

if __name__ == '__main__':
    main()
