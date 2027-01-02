// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Stand still: 200 moments in 20 made-up songs (chords with drums). Is the chord of the held sound the song's, does it stand evenly,
// as loud as the song? g++ -O2 -std=c++20 -Inative tools/stand-still/check.cpp (and the fdlibm sources)
#include "dsp/al_hold.h"
#include <cstdio>
#include <random>
#include <chrono>
#include <set>
using namespace al::dsp;
int main(){ const double sr=48000; std::mt19937 r(4); std::uniform_real_distribution<double> U(0,1); int right=0,tot=0; double worstWob=0,ms=0,lev=0;
 static const int Q[][4]={{0,4,7,-1},{0,3,7,-1},{0,4,7,10},{0,3,7,10},{0,5,7,-1},{0,4,7,11}};
 for(int song=0;song<20;song++){ double bpm=80+U(r)*70,beat=60/bpm; size_t n=(size_t)(sr*beat*16); std::vector<float>L(n),R(n); std::vector<std::set<int>> ch; 
  for(int c=0;c<8;c++){ int root=r()%12; auto&q=Q[r()%6]; std::set<int> s; for(int k=0;k<4;k++)if(q[k]>=0){ s.insert((root+q[k])%12); double f=440*pow(2,(48+(root+q[k])%24+(k==0?0:12)-69)/12.); double ph=U(r),pan=U(r); bool saw=song%2; for(size_t i=0;i<(size_t)(2*beat*sr);i++){ double t=i/sr,e=saw?std::min(1.,t/.02)*std::min(1.,(2*beat-t)/.05):exp(-t*1.5)*std::min(1.,t/.003); double v=0; for(int h=1;h<12;h++)v+=sin(2*M_PI*(ph+f*h*t))/h*(saw?1:exp(-h*.5)); v*=e*.08; size_t at=(size_t)(c*2*beat*sr)+i; if(at<n){L[at]+=v*(1-pan*.6);R[at]+=v*(.4+pan*.6);} } } ch.push_back(s);} 
  // drums
  for(int b=0;b<16;b++){ size_t a=(size_t)(b*beat*sr); double ph=0; for(size_t i=0;i<9000&&a+i<n;i++){ double t=i/sr; ph+=(45+120*exp(-t*40))/sr; double v=.5*sin(2*M_PI*ph)*exp(-t*12); L[a+i]+=v;R[a+i]+=v; } a+=(size_t)(beat*sr/2); for(size_t i=0;i<3000&&a+i<n;i++){ double v=(U(r)-.5)*.3*exp(-(double)i/600); L[a+i]+=v;R[a+i]+=v; } }
  for(int k=0;k<10;k++){ size_t at=(size_t)(U(r)*(n-sr)+sr/2); int c=(int)(at/(2*beat*sr)); auto t0=std::chrono::steady_clock::now(); auto h=holdSound(L.data(),R.data(),n,sr,at); ms=std::max(ms,std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t0).count()); ++tot; if(h.L.empty())continue;
   // what notes: energy at each pitch class, three octaves, by Goertzel over one second
   auto chroma=[&](const std::vector<float>&x,size_t a){ std::vector<double> e(12); for(int p=48;p<96;p++){ double f=440*pow(2,(p-69)/12.),w=2*M_PI*f/sr,s1=0,s2=0; for(size_t i=0;i<48000;i++){ double s0=x[(a+i)%x.size()]*(.5-.5*cos(2*M_PI*i/48000.))+2*cos(w)*s1-s2; s2=s1;s1=s0; } e[p%12]+=sqrt(std::max(0.,s1*s1+s2*s2-2*cos(w)*s1*s2))/(1+.0*p); } return e; };
   std::vector<float> mm(h.L.size()); for(size_t i=0;i<mm.size();i++)mm[i]=h.L[i]+h.R[i]; auto e=chroma(mm,100000); std::vector<int> o(12); for(int i=0;i<12;i++)o[i]=i; std::sort(o.begin(),o.end(),[&](int a,int b){return e[a]>e[b];}); std::set<int> got(o.begin(),o.begin()+ch[c].size()); right+=got==ch[c];
   double lo=1e9,hi=0,tl=0; for(size_t a=0;a+4800<=mm.size();a+=4800){ double s=0; for(size_t i=0;i<4800;i++)s+=mm[a+i]*mm[a+i]; lo=std::min(lo,s);hi=std::max(hi,s);tl+=s; } worstWob+=10*log10(hi/lo); double s0=0; for(size_t i=0;i<14400;i++){double v=L[at-7200+i]+R[at-7200+i]; s0+=v*v;} lev+=10*log10(tl/(mm.size())/(s0/14400)); } }
 printf("chord right %d of %d, loudness moves %.1f dB on average, level against the song %.1f dB, %.0f ms at most\n",right,tot,worstWob/tot,lev/tot,ms); }
