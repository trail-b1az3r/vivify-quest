#pragma once
#include <array>
#include <vector>
#include <algorithm>
#include <cmath>
namespace Vivify::BorrowedDebris {
struct V3 {float x=0,y=0,z=0;};
inline V3 operator+(V3 a,V3 b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
inline V3 operator-(V3 a,V3 b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
inline V3 operator*(V3 a,float b){return {a.x*b,a.y*b,a.z*b};}
inline float Dot(V3 a,V3 b){return a.x*b.x+a.y*b.y+a.z*b.z;}
inline V3 Cross(V3 a,V3 b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
inline bool Finite(V3 a){return std::isfinite(a.x)&&std::isfinite(a.y)&&std::isfinite(a.z);}
inline V3 Unit(V3 a){float l=std::sqrt(Dot(a,a));return l>1e-8f?a*(1.f/l):V3{};}
struct Basis {V3 origin,x,y,z;V3 Vector(V3 v)const{return x*v.x+y*v.y+z*v.z;}V3 Point(V3 v)const{return origin+Vector(v);}};
inline bool InverseVector(Basis const& b,V3 v,V3& out){float d=Dot(b.x,Cross(b.y,b.z));if(!std::isfinite(d)||std::abs(d)<1e-9f)return false;out={Dot(v,Cross(b.y,b.z))/d,Dot(v,Cross(b.z,b.x))/d,Dot(v,Cross(b.x,b.y))/d};return Finite(out);}
// All values remain in the donor's original mesh-local coordinates.
struct Vertex {V3 p,n;std::array<float,4> tangent{},color{};std::array<float,2> uv{};};
inline Vertex Mix(Vertex const& a,Vertex const& b,float t){Vertex v;v.p=a.p+(b.p-a.p)*t;v.n=Unit(a.n+(b.n-a.n)*t);for(int i=0;i<4;i++){v.tangent[i]=a.tangent[i]+(b.tangent[i]-a.tangent[i])*t;v.color[i]=a.color[i]+(b.color[i]-a.color[i])*t;}auto tangent=Unit({v.tangent[0],v.tangent[1],v.tangent[2]});v.tangent={tangent.x,tangent.y,tangent.z,v.tangent[3]<0?-1.f:1.f};for(int i=0;i<2;i++)v.uv[i]=a.uv[i]+(b.uv[i]-a.uv[i])*t;return v;}
inline void Clip(std::array<Vertex,3> const& triangle,std::array<float,3> const& distance,std::vector<Vertex>& out){
  std::array<Vertex,4> poly;int n=0;
  for(int i=0;i<3;i++){int j=(i+1)%3;float a=distance[i],b=distance[j];bool ia=a<=0,ib=b<=0;if(ia)poly[n++]=triangle[i];if(ia!=ib)poly[n++]=Mix(triangle[i],triangle[j],std::clamp(a/(a-b),0.f,1.f));}
  for(int i=1;i+1<n;i++){auto cross=Cross(poly[i].p-poly[0].p,poly[i+1].p-poly[0].p);if(Dot(cross,cross)<1e-14f)continue;out.insert(out.end(),{poly[0],poly[i],poly[i+1]});}
}
}
