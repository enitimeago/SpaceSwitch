#include "AlignmentOwnership.h"
#include <cstdio>
#include <initializer_list>
#include <cstdlib>
using namespace alignment;
void check(bool ok) { if (!ok) { std::fputs("ownership test failed\n", stderr); std::exit(1); } }
int main() {
 for (auto method : {Method::Automatic, Method::Cameras, Method::SpaceSync})
 for (unsigned bits=0; bits<32; ++bits) {
   Inputs s{bool(bits&1),bool(bits&2),method,bool(bits&4),bool(bits&8),bool(bits&16)};
   auto want = s.external ? Owner::External :
     s.enabled && method != Method::SpaceSync && (s.connecting||s.hiding||s.holding) ? Owner::Camera :
     method == Method::Cameras ? Owner::Nobody : Owner::SpaceSync;
   check(Decide(s)==want);
 }
 for (auto before : {Owner::Nobody, Owner::SpaceSync, Owner::Camera, Owner::External})
 for (auto after : {Owner::Nobody, Owner::SpaceSync, Owner::Camera, Owner::External})
   check(ResetSpaceSync(before, after) == (before != after));
 Inputs s;
 auto previous = Decide(s);
 check(previous==Owner::SpaceSync);
 s.connecting=true; check(Decide(s)==Owner::Camera);
 check(ResetSpaceSync(previous,Decide(s))); previous=Decide(s);
 s.holding=true; s.connecting=false; // Pause, then lost link: holding wins.
 check(Decide(s)==Owner::Camera); check(!ResetSpaceSync(previous,Decide(s)));
 s.external=true; check(Decide(s)==Owner::External); check(ResetSpaceSync(previous,Decide(s)));
 previous=Decide(s); s.external=false; s.holding=false;
 check(Decide(s)==Owner::SpaceSync); check(ResetSpaceSync(previous,Decide(s)));
 s.method=Method::Cameras; check(Decide(s)==Owner::Nobody);
 s.holding=true; check(Decide(s)==Owner::Camera);
 s.enabled=false; check(Decide(s)==Owner::Nobody);
 s.method=Method::SpaceSync; check(Decide(s)==Owner::SpaceSync);
 std::puts("ownership table and transitions passed");
}
