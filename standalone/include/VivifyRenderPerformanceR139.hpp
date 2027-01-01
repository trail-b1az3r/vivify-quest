#pragma once
namespace Vivify::RenderPerformanceR139 {
// No depth/MSAA resolves, mip generation, viewport scaling, or sampling
// changes may be folded away. Runtime supplies the actual texture contracts.
struct ImageContract {
  int width=0,height=0,format=0,depthFormat=0,dimension=0,layers=0,vrUsage=0,samples=0;
  int flags=0,filter=0,wrap=0;
  bool fixed=false,persistent=false,created=false;
};
constexpr bool Equivalent(ImageContract const& a,ImageContract const& b){
  return a.created&&b.created&&a.fixed&&b.fixed&&a.persistent&&b.persistent&&
    a.width>0&&a.height>0&&a.width==b.width&&a.height==b.height&&a.format==b.format&&a.depthFormat==b.depthFormat&&
    a.dimension==b.dimension&&a.layers==2&&b.layers==2&&a.vrUsage==b.vrUsage&&
    a.samples==1&&b.samples==1&&a.flags==b.flags&&a.filter==b.filter&&a.wrap==b.wrap;
}
enum class Boundary { Original, PreOnly, PostOnly };
constexpr Boundary Select(bool pre,bool post,bool converted,bool ordinaryMain,bool distinct,bool matching){
  if(!converted||!ordinaryMain||!distinct||!matching||pre==post)return Boundary::Original;
  return pre?Boundary::PreOnly:Boundary::PostOnly;
}
}
