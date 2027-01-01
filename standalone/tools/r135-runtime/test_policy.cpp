#include "VivifyGeometryDonorPolicyR131.hpp"
#include <cassert>
#include <iostream>
int main(){using namespace Vivify;using namespace GeometryDonorR131;
  std::string wire="VR/SpatialMapping/Wireframe", a="Vivify/Grab Pass/CircDist",b="Vivify/Grab Pass/Distort",c="Vivify/Grab Pass/InvertColors";
  std::vector<std::string> n{wire,a,b,c},p=n;
  std::set<std::string> grabs{a,b,c},chosen{wire};
  AddResolvedGrabs(chosen,n,grabs,p,grabs);assert(chosen.size()==4);
  std::set<std::string> none;AddResolvedGrabs(none,n,grabs,p,grabs);assert(none.empty());
  p.push_back(a);chosen={wire};AddResolvedGrabs(chosen,n,grabs,p,grabs);assert(chosen.size()==3&&!chosen.contains(a));
  p=n;chosen={wire};AddResolvedGrabs(chosen,n,grabs,p,{a});assert(chosen.size()==2&&chosen.contains(a));
  for(auto const& name:grabs){
    assert(NativeGrabFix::DonorCandidate("__VivifyEye0__/"+name,"_GrabTexture1__VivifyEye0"));
    assert(NativeGrabFix::DonorCandidate("__VivifyEye1__/"+name,"_GrabTexture1__VivifyResolvedEye1"));
    assert(NativeGrabFix::DonorCandidate("__VivifyMono__/"+name,"_GrabTexture1__VivifyMono"));
    assert(!NativeGrabFix::DonorCandidate("__VivifyEye0__/"+name,"_GrabTexture1__VivifyResolvedEye1"));
    assert(!NativeGrabFix::DonorCandidate(name,"_GrabTexture1"));
    assert(!NativeGrabFix::DonorCandidate("__VivifyMono__/"+name,"_GrabTexture"));
  }
  assert(!NativeGrabFix::DonorCandidate("__VivifyEye0__/Other","_GrabTexture1__VivifyEye0"));
  std::cout<<"R135F donor policy: 23 assertions passed\n";
}
