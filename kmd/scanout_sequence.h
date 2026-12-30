#pragma once

// Caller holds the device lock throughout the test and restoration.
static bool TestScanoutSequence(Adapter*a,u32 count,u32* completed,u64* lastVa,u32* lastRes){
 if(!count||count>500||!a->online||a->fault)return false;
 // Test scanouts never replace the selected VidPn primary or its cached ID.
 const VkbAlloc* saved=a->activePrimary;
 u32 done=0;u64 va=0;u32 res=0;
 bool ok=true;
 for(u32 i=0;i<count;i++){
  bool alt=(i&1)!=0;
  VkbAlloc tmp{};
  tmp.primary=true;
  tmp.width=alt?1024u:a->dispW;
  tmp.height=alt?768u:a->dispH;
  tmp.stride=tmp.width*4u;
  tmp.format=kFmtB8G8R8X8;
  tmp.fourcc=kFourccXrgb8888;
  if(!AllocateScanout(a,&tmp)){ok=false;break;}
  va=tmp.gpuVa;res=tmp.resId;
  bool step=ApplyScanout(a,&tmp,true);
  if(!ApplyScanout(a,nullptr,false))step=false;
  if(!DestroyDmaHeapScanout(a,&tmp))step=false;
  if(!step){ok=false;break;}
  done++;
 }
 if(saved&&a->visible){
  if(!a->online||a->fault||!ApplyScanout(a,saved,true))ok=false;
 }
 if(completed)*completed=done;
 if(lastVa)*lastVa=va;
 if(lastRes)*lastRes=res;
 return ok;
}

// Keep the last accepted state when the host rejects a visibility change.
static bool ChangeVisibility(Adapter*a,bool visible){
 if(a->online&&!a->fault){
  const bool cursor=a->cursorVisible&&a->cursorReady&&visible!=a->visible;
  if(cursor&&!visible&&!SyncCursorVisibility(a,false))return false;
  if(a->activePrimary){
   if(visible&&!EnsureScanout(a,a->activePrimary))return false;
   if(!ApplyScanout(a,a->activePrimary,visible)){
    if(cursor&&!visible&&!a->fault)SyncCursorVisibility(a,true);
    return false;
   }
  }
  if(cursor&&visible&&!SyncCursorVisibility(a,true)){
   if(a->activePrimary&&!a->fault)ApplyScanout(a,a->activePrimary,false);
   return false;
  }
 }
 a->visible=visible;
 return true;
}
