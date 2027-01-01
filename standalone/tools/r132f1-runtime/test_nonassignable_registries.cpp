#include "VivifyFastRuntimeR129.hpp"
#include <cassert>
#include <iostream>
#include <list>
#include <set>
#include <type_traits>
#include <vector>
// Model the relevant constructor/assignment contract of beatsaber-hook SafePtr.
// This does not model IL2CPP GC or Unity object lifetimes.
struct NonAssignableHandle {
    int id;
    explicit NonAssignableHandle(int v) : id(v) {}
    NonAssignableHandle(NonAssignableHandle const&) = default;
    NonAssignableHandle(NonAssignableHandle&&) = default;
    NonAssignableHandle& operator=(NonAssignableHandle const&) = delete;
    NonAssignableHandle& operator=(NonAssignableHandle&&) = delete;
};
static_assert(std::is_move_constructible_v<NonAssignableHandle>);
static_assert(!std::is_move_assignable_v<NonAssignableHandle>);
int main() {
    std::list<NonAssignableHandle> probes;
    std::set<int> probeIndex;
    for(int i=0;i<20;++i){probes.emplace_back(i);probeIndex.insert(i);}
    for(auto it=probes.begin();it!=probes.end();){
        if(it->id%2==0){probeIndex.erase(it->id);it=probes.erase(it);continue;}
        ++it;
    }
    assert(probes.size()==10 && probeIndex.size()==10);
    for(auto const& p:probes)assert(p.id%2==1&&probeIndex.contains(p.id));
    // Same list rotation, budget and node removal as ProveFastNative.
    for(int count: {0,1,2,6,7,23,969,4096}) {
        std::list<NonAssignableHandle> audit,hazards;
        std::vector<NonAssignableHandle> pending;
        for(int i=0;i<count;++i) audit.emplace_back(i);
        std::set<int> visited;
        for(int frame=0;frame<6;++frame) {
            size_t const budget=(audit.size()+Vivify::FastRuntimeR129::NativeAuditFrames-1)/Vivify::FastRuntimeR129::NativeAuditFrames;
            for(size_t n=0;n<budget&&!audit.empty();++n) {
                auto current=audit.begin();visited.insert(current->id);
                audit.splice(audit.end(),audit,current);
            }
        }
        assert(visited.size()==static_cast<size_t>(count));
        // Dead entries and hazards must not require handle assignment.
        for(size_t n=audit.size();n>0&&!audit.empty();--n){
            auto current=audit.begin();int id=current->id;
            if(id%3==0){audit.erase(current);continue;}
            if(id%3==1){hazards.emplace_back(id);audit.erase(current);continue;}
            audit.splice(audit.end(),audit,current);
        }
        hazards.remove_if([](auto const& x){return x.id%2==0;});
        for(auto const& x:audit)assert(x.id%3==2);
        for(auto const& x:hazards)assert(x.id%3==1&&x.id%2==1);
        pending.emplace_back(count+1);
        for(auto const& x:pending)audit.emplace_back(x.id);
        pending.clear();assert(audit.back().id==count+1);
        audit.clear();hazards.clear();assert(audit.empty()&&hazards.empty());
    }
    std::cout<<"Non-assignable handle registry tests passed: probes, round-robin coverage, hazards, pending, clear\n";
}
