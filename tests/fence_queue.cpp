#include "../kmd/fence_queue.h"
#include <cstdlib>
static void check(bool ok){if(!ok)std::abort();}
int main(){
 FenceQueue q{};
 PendingFence item{};
 check(!q.start());
 wire::u32 seq=UINT32_MAX-100;
 for(unsigned round=0;round<1000;round++){
  const auto first=seq;
  for(unsigned i=0;i<FenceQueue::capacity-1;i++)check(q.push({seq++,0,0,i%3==0}));
  check(!q.push({0,0,0,false}));
  check(q.start()&&!q.start());
  for(unsigned i=0;i<FenceQueue::capacity-1;i++){
   check(q.take(item)&&item.fenceId==first+i&&item.preempt==(i%3==0));
   check(!q.start());
  }
  check(q.push({9,0,0,true})&&q.take(item)&&item.fenceId==9);
  check(!q.take(item)&&!q.draining);
 }
 check(q.push({1,0,0,false})&&q.push({2,0,0,true})&&q.start()&&q.take(item));
 q.resetting=true;
 check(!q.push({3,0,0,false})&&!q.take(item)&&!q.start());
 q.clear();
 check(!q.start()&&q.push({4,0,0,false})&&q.start()&&q.take(item)&&item.fenceId==4);
}
