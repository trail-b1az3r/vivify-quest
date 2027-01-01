#!/usr/bin/env python3
"""Compile the actual adapter methods against small host stubs. Not IL2CPP ABI testing."""
from pathlib import Path
import subprocess,tempfile
root=Path(__file__).resolve().parents[2]
source=(root/'src/VivifyComponents.cpp').read_text()
methods=source[source.index('void OffsetBladeMovementData::Init('):source.index('void FollowedSaberTrail::Awake()')]
pre=r'''
#include <cassert>
#include <cmath>
#include <iostream>
namespace UnityEngine {
struct Vector3 {float x=0,y=0,z=0;};
struct Transform {Vector3 TransformVector(Vector3 v){return {v.x*2,v.y*2,v.z*2};}};
}
namespace GlobalNamespace {
using UnityEngine::Vector3;
struct BladeMovementDataElement {float time=0,segmentAngle=0;Vector3 topPos{},bottomPos{},segmentNormal{};};
struct IBladeMovementData {virtual float get_bladeSpeed()=0;virtual BladeMovementDataElement get_lastAddedData()=0;virtual BladeMovementDataElement get_prevAddedData()=0;virtual ~IBladeMovementData()=default;};
}
namespace Vivify {
using UnityEngine::Vector3;
using GlobalNamespace::BladeMovementDataElement;
struct OffsetBladeMovementData : GlobalNamespace::IBladeMovementData {
  GlobalNamespace::IBladeMovementData* _followed=nullptr;
  UnityEngine::Transform* _parent=nullptr;
  Vector3 _topPos{},_bottomPos{};unsigned int _speedReads=0;
  void Init(GlobalNamespace::IBladeMovementData*,UnityEngine::Transform*,Vector3,Vector3);
  float_t get_bladeSpeed() override;
  BladeMovementDataElement get_lastAddedData() override;
  BladeMovementDataElement get_prevAddedData() override;
  BladeMovementDataElement Modify(BladeMovementDataElement);
};
inline bool IsManagedAlive(UnityEngine::Transform* p){return p!=nullptr;}
inline Vector3 AddVectors(Vector3 a,Vector3 b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
'''
post=r'''
}
using namespace Vivify;
using namespace GlobalNamespace;
struct Source:IBladeMovementData {
  float speed=35; int speedReads=0;
  BladeMovementDataElement last{12.f,2.f,{1,2,3},{4,5,6},{7,8,9}},prev{11.98f,1.f,{2,3,4},{5,6,7},{8,9,10}};
  float get_bladeSpeed()override{++speedReads;return speed;}
  BladeMovementDataElement get_lastAddedData()override{return last;}
  BladeMovementDataElement get_prevAddedData()override{return prev;}
};
int main(){
  Source s;OffsetBladeMovementData adapter;adapter.Init(&s,nullptr,{0,0,1},{0,0,.1f});
  IBladeMovementData* p=&adapter;
  assert(p->get_bladeSpeed()==0&&adapter._speedReads==1&&s.speedReads==0);
  s.speed=200;assert(p->get_bladeSpeed()==0&&adapter._speedReads==2&&s.speedReads==0);
  auto a=p->get_lastAddedData(),b=p->get_prevAddedData();
  assert(a.time==12&&a.segmentAngle==2&&a.topPos.x==1&&a.bottomPos.z==6&&a.segmentNormal.y==8);
  assert(b.time==11.98f&&b.segmentAngle==1&&b.topPos.z==4&&b.bottomPos.x==5&&b.segmentNormal.z==10);
  s.last.time=12.01f;s.last.topPos.x=-9;assert(p->get_lastAddedData().time==12.01f&&p->get_lastAddedData().topPos.x==-9);
  UnityEngine::Transform t;adapter.Init(&s,&t,{0,0,1},{0,0,.1f});
  assert(adapter._speedReads==0&&p->get_lastAddedData().topPos.z==8&&p->get_lastAddedData().bottomPos.z==6.2f);
  adapter.Init(nullptr,nullptr,{},{});assert(p->get_lastAddedData().time==0&&p->get_prevAddedData().time==0);
  std::cout<<"R93F movement adapter: 7 host contract cases passed\n";
}
'''
with tempfile.TemporaryDirectory() as d:
 p=Path(d)/'motion.cpp';p.write_text(pre+methods+post)
 exe=Path(d)/'motion';subprocess.run(['g++','-std=c++20','-Wall','-Wextra','-Werror','-pedantic',str(p),'-o',str(exe)],check=True);subprocess.run([str(exe)],check=True)
