// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// How often "Compare With Old Take" (native/app/ai/take_compare.h) is right. Sounds: voices.py; the file names of w/ in "list".
#include "ai/take_compare.h"
#include "ai/measure.h"
#include <cstdio>
#include <map>
#include <cmath>
#include <algorithm>
#include <fstream>
using namespace fn::ai;
int main(){ std::map<std::string,std::map<std::string,std::map<std::string,std::map<int,TakeLook>>>> M; std::ifstream f("list"); std::string n; while(f>>n){ Audio a; std::string e; if(!readWav("w/"+n,a,e)){puts(e.c_str());continue;} size_t p=n.find('_'),q=n.find('_',p+1),r=n.find('_',q+1); M[n.substr(0,p)][n.substr(p+1,q-p-1)][n.substr(q+1,r-q-1)][n[r+1]-'0']=lookAt(a);} 
 for(auto&[room,D]:M){ std::vector<double> v[5]; int fa=0,ff=0,tot=0; for(auto&[d,S]:D)for(auto&[s,L]:S)for(int i=0;i<2;i++){auto&a=L[i],&b=L[i+1]; v[0].push_back(fabs(a.fall-b.fall));v[1].push_back(fabs(a.level-b.level));v[2].push_back(fabs(a.noise-b.noise));v[3].push_back(fabs(a.low-b.low));v[4].push_back(fabs(a.high-b.high)); auto q=differs(a,b); ++tot; fa+=!q.empty(); for(auto&x:q)ff+=x.what.find("micro")!=std::string::npos;}
  printf("%s same place: 97%% fall %.1f level %.1f noise %.1f low %.1f high %.1f | anything said %d, distance said %d of %d\n",room.c_str(),percentile(v[0],.97),percentile(v[1],.97),percentile(v[2],.97),percentile(v[3],.97),percentile(v[4],.97),fa,ff,tot);
  for(auto [x,y]:{std::pair<const char*,const char*>{"0.1","0.2"},{"0.2","0.4"},{"0.1","0.4"}}){ int right=0,wrong=0,lvl=0,t=0; for(auto&[s,L]:D[x])for(int i=0;i<3;i++)for(int way=0;way<2;way++){ auto&a=L[i],&b=D[y][s][(i+1)%3]; auto q=way?differs(b,a):differs(a,b); ++t; for(auto&k:q){ if(k.what.rfind(way?"Closer":"Further",0)==0)++right; if(k.what.rfind(way?"Further":"Closer",0)==0)++wrong; if(k.what==(way?"Louder":"Quieter"))++lvl;} } printf("   %s to %s m: distance right %d%% wrong %d%%, level right %d%%\n",x,y,100*right/t,100*wrong/t,100*lvl/t);} } }
