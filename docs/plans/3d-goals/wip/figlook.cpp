// quick look: poses side by side, clay shaded
#include "core/Figure.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
using namespace Figure;
int main(int c,char**v){
 int det=c>2?atoi(v[2]):1; const int W=1500,H=900; std::vector<float> z(W*H,-1e9f); std::vector<unsigned char> im(W*H*3,235);
 float zoom=c>3?atof(v[3]):400, cy=c>4?atof(v[4]):-0.1f, gap=c>5?atof(v[5]):300; 
 auto t0=std::chrono::steady_clock::now(); const Skin&s=Grown(det); auto t1=std::chrono::steady_clock::now();
 printf("points %zu triangles %zu grown %.0f ms\n",s.bind.size(),s.triangles.size()/3,std::chrono::duration<double,std::milli>(t1-t0).count());
 for(int k=0;k<5;k++){ Pose p=Standing(); State st; float m[9]; float view=0;
  auto knee=[&](Side sd,float hip,float bend){ About(m,{0,0,1},hip);Turn(p,Of(sd,kThigh),m); Vec ax={0,0,-1}; About(m,ax,bend);Turn(p,Of(sd,kShank),m); 
    Place half=p[Of(sd,kThigh)]; float h[9]; About(h,ax,bend/2); float o[9]; for(int i=0;i<3;i++)for(int j=0;j<3;j++)o[i*3+j]=h[i*3]*half.turn[j]+h[i*3+1]*half.turn[3+j]+h[i*3+2]*half.turn[6+j]; for(int i=0;i<9;i++)p[Of(sd,kKnee)].turn[i]=o[i];};
  auto elbow=[&](Side sd,float sh,float bend){ About(m,{0,0,1},sh);Turn(p,Of(sd,kArm),m); About(m,{0,0,1},bend/2);Turn(p,Of(sd,kElbow),m); About(m,{0,0,1},bend);Turn(p,Of(sd,kFore),m);};
  if(k==0) view=-1.5708f; if(k==1) view=-0.8f; if(k==2) view=1.5708f+0.5f;
  if(k==3){ knee(kRight,1.5f,2.3f); knee(kLeft,0,0); elbow(kRight,0.3f,2.2f); st.active[1][kBiceps]=1; for(int f=0;f<10;f++){float q[9];About(q,{1,0,0},f<2?0.3f:0.8f);Turn(p,Of(kRight,kFinger+f),q);} view=0;}
  if(k==4){ knee(kRight,0.45f,0.25f); knee(kLeft,-0.35f,0.7f); elbow(kRight,-0.5f,0.4f); elbow(kLeft,0.6f,0.8f); for(int q=0;q<11;q++)st.active[1][q]=1; view=-0.5f;}
  std::vector<Point> o; std::vector<float> g; auto a=std::chrono::steady_clock::now(); for(int r=0;r<5;r++)Lay(det,p,st,o,&g); auto b=std::chrono::steady_clock::now(); printf("lay %.1f ms\n",std::chrono::duration<double,std::milli>(b-a).count()/5);
  float C=cosf(view),S=sinf(view); auto rot=[&](Vec q){return Vec{q.x*C-q.z*S,q.y,q.x*S+q.z*C};};
  int only=c>6?atoi(v[6]):-1; if(only>=0&&k!=only)continue; float X0=only>=0?W/2:150+k*gap; float cx=c>7?atof(v[7]):0;
  for(size_t i=0;i<s.triangles.size();i+=3){ Vec q[3],n[3]; for(int j=0;j<3;j++){q[j]=rot(o[s.triangles[i+j]].at);n[j]=rot(o[s.triangles[i+j]].normal);q[j].x=X0+(q[j].x-cx)*zoom;q[j].y=H/2-(q[j].y-cy)*zoom;}
   float ar=(q[1].x-q[0].x)*(q[2].y-q[0].y)-(q[1].y-q[0].y)*(q[2].x-q[0].x); if(fabsf(ar)<1e-9f)continue; bool eye=(int)s.triangles[i]>=s.eyes;
   int x0=std::max(0.f,floorf(std::min({q[0].x,q[1].x,q[2].x}))),x1=std::min(W-1.f,ceilf(std::max({q[0].x,q[1].x,q[2].x}))),y0=std::max(0.f,floorf(std::min({q[0].y,q[1].y,q[2].y}))),y1=std::min(H-1.f,ceilf(std::max({q[0].y,q[1].y,q[2].y})));
   for(int y=y0;y<=y1;y++)for(int x=x0;x<=x1;x++){ float w1=((x-q[0].x)*(q[2].y-q[0].y)-(y-q[0].y)*(q[2].x-q[0].x))/ar,w2=((q[1].x-q[0].x)*(y-q[0].y)-(q[1].y-q[0].y)*(x-q[0].x))/ar,w0=1-w1-w2; if(w0<0||w1<0||w2<0)continue;
    float d=w0*q[0].z+w1*q[1].z+w2*q[2].z; if(d<=z[y*W+x])continue; z[y*W+x]=d; Vec N={w0*n[0].x+w1*n[1].x+w2*n[2].x,w0*n[0].y+w1*n[1].y+w2*n[2].y,w0*n[0].z+w1*n[1].z+w2*n[2].z}; float l=sqrtf(N.x*N.x+N.y*N.y+N.z*N.z)+1e-9f;
    float li=0.18f+0.75f*std::max(0.f,(-0.5f*N.x+0.6f*N.y+0.62f*N.z)/l)+0.15f*std::max(0.f,N.x/l); float gl=g[s.triangles[i]]; if(N.z<0){im[(y*W+x)*3]=255;im[(y*W+x)*3+1]=0;im[(y*W+x)*3+2]=255;continue;}
    float col[3]={eye?.95f:.85f,eye?.95f:.66f-.35f*gl,eye?.95f:.55f-.3f*gl}; for(int j=0;j<3;j++)im[(y*W+x)*3+j]=(unsigned char)std::min(255.f,255*powf(std::min(1.f,li*col[j]),1/1.8f)); } } }
 FILE*f=fopen(v[1],"wb"); fprintf(f,"P6 %d %d 255\n",W,H); fwrite(im.data(),1,im.size(),f); fclose(f);}
