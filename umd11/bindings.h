// Keep unsupported operations typed. Never report a successful draw or dispatch.
template<class T,class... Args> void unsupported(T (APIENTRY *&slot)(H,Args...)){
 slot=[](H h,Args...)->T{
  dev(h).fail(E_NOTIMPL);
  if constexpr(!std::is_void_v<T>)return T{};
 };
}
template<class T,size_t N> bool setRange(T (&dst)[N],UINT i,UINT n,const T* src){
 if(i>N||n>N-i||(!src&&n))return false;
 if(n)std::copy_n(src,n,dst+i);
 return true;
}
template<class F> void state(F& f){
 constexpr bool newer=std::is_same_v<F,D3D11_1DDI_DEVICEFUNCS>;
#define SLOT(n) unsupported(f.pfn##n);
#define SLOT11(n) if constexpr(newer){SLOT(n)}
#include "slots.inc"
#undef SLOT
#undef SLOT11
#define OBJECT(n) \
 f.pfnCalcPrivate##n##Size=[](H,const auto* p){return sizeof(*p);}; \
 f.pfnCreate##n=[](H,const auto* p,auto h,auto){using D=std::decay_t<decltype(*p)>;new(h.pDrvPrivate) D(*p);}; \
 f.pfnDestroy##n=[](H,auto h){(void)h;};
 OBJECT(BlendState) OBJECT(RasterizerState) OBJECT(DepthStencilState) OBJECT(Sampler)
 OBJECT(ShaderResourceView) OBJECT(DepthStencilView) OBJECT(UnorderedAccessView)
#undef OBJECT
 f.pfnCalcPrivateElementLayoutSize=[](H,const auto*){return sizeof(Elements);};
 f.pfnCreateElementLayout=[](H h,const auto* p,auto x,auto){
  auto e=new(x.pDrvPrivate) Elements{};
  if(!setRange(e->desc,0,p->NumElements,p->pVertexElements))return dev(h).fail(E_INVALIDARG);
  e->count=p->NumElements;
 };
 f.pfnDestroyElementLayout=[](H,auto x){static_cast<Elements*>(x.pDrvPrivate)->~Elements();};
 f.pfnIaSetInputLayout=[](H h,auto x){dev(h).state.layout=x;};
 f.pfnIaSetTopology=[](H h,auto t){dev(h).state.topology=t;};
 f.pfnIaSetIndexBuffer=[](H h,R r,DXGI_FORMAT fmt,UINT offset){
  auto& s=dev(h).state;s.index=r;s.indexFormat=fmt;s.indexOffset=offset;
 };
 f.pfnIaSetVertexBuffers=[](H h,UINT i,UINT n,const R* r,const UINT* stride,const UINT* offset){
  auto& s=dev(h).state;
  if(!setRange(s.vb,i,n,r)||!setRange(s.strides,i,n,stride)||!setRange(s.offsets,i,n,offset))dev(h).fail(E_INVALIDARG);
 };
 f.pfnSetBlendState=[](H h,auto b,const FLOAT* v,UINT mask){
  auto& s=dev(h).state;s.blend=b;s.mask=mask;std::copy_n(v,4,s.factor);
 };
 f.pfnSetDepthStencilState=[](H h,auto d,UINT ref){dev(h).state.depth=d;dev(h).state.stencil=ref;};
 f.pfnSetRasterizerState=[](H h,auto r){dev(h).state.raster=r;};
 f.pfnSetViewports=[](H h,UINT n,UINT,const auto* p){
  auto& s=dev(h).state;if(setRange(s.vp,0,n,p))s.nv=n;else dev(h).fail(E_INVALIDARG);
 };
 f.pfnSetScissorRects=[](H h,UINT n,UINT,const auto* p){
  auto& s=dev(h).state;if(setRange(s.rect,0,n,p))s.nr=n;else dev(h).fail(E_INVALIDARG);
 };
 f.pfnSetRenderTargets=[](H h,const auto* rt,UINT n,UINT,auto depth,const auto* u,const UINT*,UINT i,UINT m,UINT,UINT){
  auto& s=dev(h).state;s.dsv=depth;std::fill_n(s.targets,8,D3D10DDI_HRENDERTARGETVIEW{});
  if(!setRange(s.targets,0,n,rt)||!setRange(s.uav,i,m,u))dev(h).fail(E_INVALIDARG);
 };
 f.pfnCsSetUnorderedAccessViews=[](H h,UINT i,UINT n,const auto* u,const UINT*){
  if(!setRange(dev(h).state.compute,i,n,u))dev(h).fail(E_INVALIDARG);
 };
 auto shader=[](H h,const UINT* code,auto x,auto,auto...){
  auto sh=new(x.pDrvPrivate) Shader{};
  if(!code||code[1]<2||code[1]>(1u<<22))return dev(h).fail(E_INVALIDARG);
  sh->code=new(std::nothrow) UINT[code[1]];
  if(!sh->code)return dev(h).fail(E_OUTOFMEMORY);
  std::copy_n(code,code[1],sh->code);
 };
 f.pfnCalcPrivateShaderSize=[](H,auto...){return sizeof(Shader);};
 f.pfnCalcPrivateTessellationShaderSize=[](H,auto...){return sizeof(Shader);};
 f.pfnDestroyShader=[](H,D3D10DDI_HSHADER x){auto s=static_cast<Shader*>(x.pDrvPrivate);delete[] s->code;s->code=nullptr;};
#define STAGE(n,k,num) \
 f.pfnCreate##k##Shader=shader; \
 f.pfn##n##SetShader=[](H h,auto s){dev(h).state.stages[num].shader=s;}; \
 f.pfn##n##SetShaderResources=[](H h,UINT i,UINT count,const auto* v){if(!setRange(dev(h).state.stages[num].views,i,count,v))dev(h).fail(E_INVALIDARG);}; \
 f.pfn##n##SetSamplers=[](H h,UINT i,UINT count,const auto* v){if(!setRange(dev(h).state.stages[num].samplers,i,count,v))dev(h).fail(E_INVALIDARG);}; \
 f.pfn##n##SetConstantBuffers=[](H h,UINT i,UINT count,const R* v,auto... ranges){ \
  auto& s=dev(h).state.stages[num];if(!setRange(s.constants,i,count,v))return dev(h).fail(E_INVALIDARG); \
  const UINT* span[4]={ranges...,nullptr,nullptr}; \
  for(UINT j=0;j<count;j++){s.first[i+j]=span[0]?span[0][j]:0;s.count[i+j]=span[1]?span[1][j]:4096;}};
 STAGE(Vs,Vertex,0) STAGE(Ps,Pixel,1) STAGE(Gs,Geometry,2)
 STAGE(Hs,Hull,3) STAGE(Ds,Domain,4) STAGE(Cs,Compute,5)
#undef STAGE
 f.pfnCheckDeferredContextHandleSizes=[](H,UINT* n,auto*){*n=0;};
 f.pfnCalcPrivateQuerySize=[](H,const auto*){return sizeof(Event);};
 f.pfnCreateQuery=[](H h,const auto* p,auto q,auto){
  new(q.pDrvPrivate) Event{};
  if(p->Query!=D3D10DDI_QUERY_EVENT)dev(h).fail(E_NOTIMPL);
 };
 f.pfnQueryBegin=[](H,auto q){static_cast<Event*>(q.pDrvPrivate)->complete=false;};
 f.pfnQueryEnd=[](H h,auto q){static_cast<Event*>(q.pDrvPrivate)->complete=dev(h).channel.flush();};
 f.pfnQueryGetData=[](H h,auto q,void* data,UINT size,UINT){
  if(!static_cast<Event*>(q.pDrvPrivate)->complete)return dev(h).fail(DXGI_ERROR_WAS_STILL_DRAWING);
  if(data&&size==sizeof(BOOL))*static_cast<BOOL*>(data)=TRUE;
  else if(data)return dev(h).fail(E_INVALIDARG);
 };
 f.pfnDestroyQuery=[](H,auto q){static_cast<Event*>(q.pDrvPrivate)->~Event();};
}
