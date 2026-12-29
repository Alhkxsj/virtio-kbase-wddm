#pragma once
#include <stdint.h>
namespace umd {
struct Layout { uint32_t pitch,bytes; };
constexpr Layout layout(uint32_t width,uint32_t height,bool buffer){
 const uint64_t pitch=buffer?width:(uint64_t(width)*4+63)&~63ull;
 if(!width||!height||pitch>UINT32_MAX||height>(UINT32_MAX-4095)/pitch)return {};
 return {uint32_t(pitch),uint32_t((pitch*height+4095)&~4095ull)};
}
}
