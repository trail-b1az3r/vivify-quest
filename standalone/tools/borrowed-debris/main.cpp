#include "VivifyBorrowedDebris.hpp"
#include <cassert>
#include <iostream>
using namespace Vivify::BorrowedDebris;
float Area(std::vector<Vertex> const& v){float a=0;for(size_t i=0;i<v.size();i+=3){auto n=Cross(v[i+1].p-v[i].p,v[i+2].p-v[i].p);a+=std::sqrt(Dot(n,n))*.5f;}return a;}
int main(){
 Vertex a,b,c;a.p={-1,0,0};b.p={1,0,0};c.p={1,2,0};a.uv={0,0};b.uv={1,0};c.uv={1,1};a.n=b.n=c.n={0,0,1};
 std::vector<Vertex> left,right;Clip({a,b,c},{-1,1,1},left);Clip({a,b,c},{1,-1,-1},right);
 assert(left.size()==3);assert(right.size()==6);assert(std::abs(Area(left)+Area(right)-2.f)<.00001f);for(auto& v:left)assert(v.p.x<=1e-6f);for(auto& v:right)assert(v.p.x>=-1e-6f);
 assert(std::abs(left[1].uv[0]-.5f)<.00001f);assert(left[1].n.z==1.f);
 left.clear();Clip({a,b,c},{1,1,1},left);assert(left.empty());Clip({a,b,c},{-1,-1,-1},left);assert(left.size()==3);
 left.clear();Clip({a,b,c},{0,1,1},left);assert(left.empty());
 Basis basis{{1,2,3},{2,0,0},{0,3,0},{0,0,-4}};V3 inv;assert(InverseVector(basis,basis.Vector({1,2,3}),inv));assert(inv.x==1&&inv.y==2&&inv.z==3);basis.z={};assert(!InverseVector(basis,{1,2,3},inv));
 std::cout<<"Borrowed debris clipping and basis tests passed\n";
}
