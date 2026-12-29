#include "vkb.h"
// Diagnostics serialize requests. A gap must never advance the timeline.
bool VkbRetirePrefix(Adapter*a,u64 n){
 if(n!=a->prefix+1){InterlockedExchange(&a->fault,1);return false;}
 a->prefix=n;return true;
}
