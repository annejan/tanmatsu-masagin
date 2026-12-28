// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// Test tool for the PC only: links with the unchanged upstream player and gives it a clock that
// steps a fixed time for each picture. It writes what the player draws into a trace, and it can let
// upstream's own Vulkan code draw the picture as well (reference pictures).
//
//   MSR_FROM, MSR_STEP, MSR_COUNT   times of the pictures, seconds (float)
//   MSR_TIMES                       a file with times instead, one on each line
//   MSR_TRACE                       file for the trace (none: no trace)
//   MSR_DRAW=0                      do not draw, only trace
#include "base/types.hpp"
#include "base/system.hpp"
#include "base/graphics.hpp"
#include "msglib/msg.hpp"
#include "msglib/entity.hpp"
#include "msglib/verb.hpp"
#include "base/vkcore.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static FILE *Trace;
static bool Draw_ = true, Playing;
static int Count = 1<<30, Shown;
static double From = 0, StepT = 1.0/30;
static double *Times; static int TimesN;
static void *Bufs[8192]; static int BufN;
static float LastT;

static void Setup()
{
  static bool done; if(done) return; done = true;
  const char *s;
  if((s=getenv("MSR_FROM"))) From = atof(s);
  if((s=getenv("MSR_STEP"))) StepT = atof(s);
  if((s=getenv("MSR_COUNT"))) Count = atoi(s);
  if((s=getenv("MSR_DRAW"))) Draw_ = atoi(s)!=0;
  if((s=getenv("MSR_TRACE"))) Trace = fopen(s,"wb");
  if((s=getenv("MSR_TIMES"))) {
    FILE *f = fopen(s,"r"); double t; Times = (double*)malloc(sizeof(double)*100000);
    while(f && fscanf(f,"%lf",&t)==1) Times[TimesN++] = t;
    if(f) fclose(f); Count = TimesN;
  }
}

class sFixedTime : public sTimeSource
{
public:
  virtual sBool IsPlaying() { return sTRUE; }
  virtual sF32 GetTime() { return (sF32)(Times ? Times[Shown<TimesN?Shown:TimesN-1] : From+Shown*StepT); }
  virtual sF32 GetLength() { return 1000.0f; }
};

static void W(const void *p,int n) { fwrite(p,1,n,Trace); }

extern "C" void __real__ZN8sMasagin5PaintEP9sViewport(sMasagin *m,sViewport *v);
extern "C" void __wrap__ZN8sMasagin5PaintEP9sViewport(sMasagin *m,sViewport *v)
{
  Setup();
  Playing = !m->MusicPath.IsEmpty() || (m->ScriptPath[0]!='l');
  if(!Playing) { __real__ZN8sMasagin5PaintEP9sViewport(m,v); return; }
  static bool first = true;
  if(first) { first = false; m->SetTimeSource(new sFixedTime); m->Slow = sFALSE; }
  if(Shown>=Count) { if(Trace) fclose(Trace); fflush(stdout); _exit(0); }
  float t = m->GetRealTime();
  LastT = t;
  if(Trace) { W("F",1); W(&t,4); }
  __real__ZN8sMasagin5PaintEP9sViewport(m,v);
  if(Trace) {
    int alive = 0, ops = 0, ents = m->Entities.GetCount(); sEntity *e;
    sFORALL(m->Entities,e) if(e->IsAlive()) { alive++; if(e->Verb) ops += e->Verb->Ops.GetCount(); }
    W("E",1); W(&ents,4); W(&alive,4); W(&ops,4); W(&m->BackgroundColor,4);
  }
  Shown++;
}

extern "C" void __real__Z13vkc_end_framev();
extern "C" void __wrap__Z13vkc_end_framev()
{
  static int n;
  __real__Z13vkc_end_framev();
  if(Playing) fprintf(stderr,"SHOT %05d %.4f\n",n,LastT);   // file number of -dump, time
  n++;
}

extern "C" void __real__Z8vkc_drawRK7VkcDraw(const VkcDraw &d);
extern "C" void __wrap__Z8vkc_drawRK7VkcDraw(const VkcDraw &d)
{
  if(Playing && Trace && (d.Key.Kind==1 || d.Key.Kind==2)) {
    int id = -1, i;
    for(i=0;i<BufN;i++) if(Bufs[i]==d.Vertex.Map) { id = i; break; }
    int vn = 0;
    if(d.Quads) id = -2;
    else if(id<0) {
      id = BufN; Bufs[BufN++] = d.Vertex.Map;
      const unsigned short *ip = (const unsigned short*)d.Index.Map;
      for(i=0;i<d.Count;i++) if(ip[i]>=vn) vn = ip[i]+1;
      W("M",1); W(&id,4); W(&vn,4); W(&d.Count,4); W(d.Vertex.Map,vn*24); W(d.Index.Map,d.Count*2);
    }
    unsigned st = d.Key.Kind | d.Key.BlendOn<<4 | d.Key.SrcC<<8 | d.Key.OpC<<12 | d.Key.DstC<<16 | d.Key.DepthTest<<20
                | d.Key.DepthWrite<<21 | d.Key.ColorMask<<24 | (d.Key.AlphaRef>=0?1u:0u)<<28;
    W("D",1); W(&id,4); W(&st,4); W(d.Push,96);
    if(d.Quads) W(d.Vertex.Map+d.BaseVertex*d.Key.Stride,4*d.Key.Stride);
  }
  if(!Playing || Draw_) __real__Z8vkc_drawRK7VkcDraw(d);
}
