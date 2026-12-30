#pragma once

// A successful query can return a null mode. Only consume outputs on success.
template<class Set, class Interface, class Mode, class VidPn, class Acquire, class Release, class Validate>
static NTSTATUS QueryPinnedMode(VidPn vidpn, Acquire acquire, Release release, bool& pinned,Validate validate){
 Set set{};
 const Interface* modes=nullptr;
 auto status=acquire(vidpn,0,&set,&modes);
 if(!NT_SUCCESS(status))return status;

 const Mode* mode=nullptr;
 status=modes->pfnAcquirePinnedModeInfo(set,&mode);
 if(NT_SUCCESS(status)){
  pinned=mode!=nullptr;
  if(mode){
   const auto validation=validate(*mode);
   status=modes->pfnReleaseModeInfo(set,mode);
   if(NT_SUCCESS(status))status=validation;
  }
 }
 const auto released=release(vidpn,set);
 return NT_SUCCESS(status)?released:status;
}
