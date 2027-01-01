#include "VivifyModelCatalog.hpp"
#include <iostream>
#include <cassert>
int main(int argc,char**argv){
  int eligible=0;
  for(int i=1;i<argc;++i){auto c=Vivify::Models::Scan(argv[i]);int n=0,s=0;
    for(auto& x:c){(x.notes?n:s)++;auto k=Vivify::Models::Encode(x);
      if(x.notes){assert(x.sourceColors);for(int slot:{0,3}){assert(Vivify::Models::Resolve(k,slot));assert(Vivify::Models::PreviewSpec(x,slot));}assert(!Vivify::Models::Resolve(k,1));}
      else{for(int slot:{1,2}){assert(Vivify::Models::Resolve(k,slot));assert(Vivify::Models::PreviewSpec(x,slot));}assert(!Vivify::Models::Resolve(k,0));}
    }eligible+=!c.empty();std::cout<<argv[i]<<" notes="<<n<<" sabers="<<s<<"\n";
  }std::cout<<"Eligible: "<<eligible<<" / "<<argc-1<<"\n";
}
