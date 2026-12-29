#include "../umd11/layout.h"
using umd::layout;
static_assert(layout(1280,720,false).bytes==3686400);
static_assert(layout(13,1,false).pitch==64);
static_assert(layout(4097,1,true).bytes==8192);
static_assert(!layout(UINT32_MAX,1,false).bytes);
static_assert(!layout(64,UINT32_MAX,false).bytes);
static_assert(!layout(0,1,true).bytes);
int main(){}
