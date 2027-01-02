// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// How often "Live follows what I play" (native/app/song/part_ear.h) goes to the right part: the melodies of POP909 (github.com/music-x-lab/POP909-Dataset)
// with the parts people marked in them (POP909 structure labels), played by a made-up player who is late, misses and hits beside.
//   g++ -O2 -std=c++20 -Inative/app tools/play-goes/check.cpp -o check && ./check FOLDER_OF_SONGS 500 700
#include "song/part_ear.h"
#include <cstdio>
#include <fstream>
#include <map>
#include <random>
#include <sstream>
using namespace fn::song; using N=PartEar::Note;
struct Song{std::vector<PartEar::Part> parts; std::vector<char> letter;};
bool load(const std::string&d,Song&s){ std::ifstream l(d+"/human_label1.txt"),m(d+"/melody.txt"),c(d+"/finalized_chord.txt"); std::string lab; if(!(l>>lab))return false;
 std::vector<N> mel,ch; double t=0; int p; double n; while(m>>p>>n){ if(p>0)mel.push_back({t,p}); t+=n/4; }
 double x=0; for(size_t i=0;i<lab.size();){ char L=lab[i++]; int b=0; while(i<lab.size()&&isdigit(lab[i]))b=b*10+lab[i++]-'0'; if(!b)return false;
  PartEar::Part q; q.id=std::to_string(s.parts.size()); q.len=b*4; q.voices.resize(1); for(auto&k:mel)if(k.at>=x&&k.at<x+b*4)q.voices[0].push_back({k.at-x,k.pitch}); s.parts.push_back(q); s.letter.push_back(L); x+=b*4; }
 return s.parts.size()>3; }
int main(int a,char**v){ std::string root=v[1]; int lo=atoi(v[2]),hi=atoi(v[3]); std::mt19937 r(5); std::normal_distribution<double> G(0,1); std::uniform_real_distribution<double> U(0,1);
 int songs=0,tot=0,ok2=0,ok4=0,wrong=0,neg=0,negj=0,own=0,ownj=0,oth=0,othj=0; Song prev;
 for(int i=lo;i<hi;i++){ char b[8]; snprintf(b,8,"%03d",i); Song s; if(!load(root+"/"+b,s))continue; ++songs; PartEar e; e.parts=s.parts;
  auto play=[&](const std::vector<N>&src,double skip,int cur,double&when,int&res){ // returns jump
    e.forget(); std::vector<N> pl; double late=G(r)*.02; for(auto&n:src){ if(U(r)<.07)continue; int p=n.pitch; if(U(r)<.05)p+=U(r)<.5?1:-1; pl.push_back({n.at-skip+late+G(r)*.04+8,p}); }
    std::sort(pl.begin(),pl.end(),[](const N&a,const N&b){return a.at<b.at;}); size_t k=0; res=-1; for(double now=8;now<=8+16.3;now+=.25){ while(k<pl.size()&&pl[k].at<=now)e.hear(pl[k].at,pl[k].pitch),++k; auto h=e.ask(now,std::to_string(cur)); if(!h.part.empty()){res=atoi(h.part.c_str());when=now-8; return;} } };
  std::map<char,int> first; for(size_t p=0;p<s.parts.size();p++)if(isupper(s.letter[p])&&s.letter[p]!='X'&&s.parts[p].voices[0].size()>=8)first.emplace(s.letter[p],p);
  for(auto&[L,p]:first)for(auto&[C,c]:first){ double w; int res; if(C!=L){ play(s.parts[p].voices[0],0,c,w,res); ++tot; if(res>=0){ bool good=s.letter[res]==L; if(!good)++wrong; else {++ok4; ok2+=w<=8.3;} } }
    else { play(s.parts[p].voices[0],0,c,w,res); ++own; ownj+=res>=0; } }
  // improvising in the song's own notes: its own pitches, a random order and rhythm
  if(!first.empty())for(int k=0;k<6;k++){ std::vector<int> ps; for(auto&q:s.parts)for(auto&n:q.voices[0])ps.push_back(n.pitch); std::vector<N> im; double t=0; while(t<16){ im.push_back({t,ps[r()%ps.size()]}); t+=.5*(1+r()%3); } double w;int res; play(im,0,first.begin()->second,w,res); ++neg; negj+=res>=0; }
  if(songs>1&&!first.empty())for(auto&q:prev.parts)if(q.voices[0].size()>8){ double w;int res; play(q.voices[0],0,first.begin()->second,w,res); ++oth; othj+=res>=0; }
  prev=s; }
 printf("songs %d | other part played %d: right within 2 bars %.1f%%, within 4 bars %.1f%%, wrong part %.1f%% | own part %d jumps %d | improvising %d jumps %d | another song %d jumps %d\n",songs,tot,100.*ok2/tot,100.*ok4/tot,100.*wrong/tot,own,ownj,neg,negj,oth,othj); }
