#pragma once
#include <algorithm>
#include <cmath>
namespace Vivify::VideoRecoveryR133 {
inline bool WaitForFirstFrame(bool enabled,bool running,bool initial,bool ended,long long frame,double now,double deadline){return enabled&&running&&initial&&!ended&&frame<0&&(deadline<=0||now<deadline);}
struct Position {double target;bool known,looping,ended;};
inline Position Timeline(double elapsed,double length,bool loop,double fps){
  double target=std::isfinite(elapsed)?std::max(0.,elapsed):0.;
  bool known=length>0&&std::isfinite(length),ended=known&&!loop&&target>=length;
  if(known&&loop)target=std::fmod(target,length);
  else if(ended)target=std::max(0.,length-(fps>0&&std::isfinite(fps)?1./fps:.04));
  return {target,known,loop,ended};
}
inline double Drift(double target,double presented,double length,bool loop){
  if(!std::isfinite(presented))return 0.;
  double d=target-presented;
  if(loop&&length>0&&std::isfinite(length)){d=std::fmod(d,length);if(d>length*.5)d-=length;if(d< -length*.5)d+=length;}
  return d;
}
}
