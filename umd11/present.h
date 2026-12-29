Device& dx(DXGI_DDI_HDEVICE h){return *reinterpret_cast<Device*>(h);}
Resource& surface(DXGI_DDI_HRESOURCE r){return *reinterpret_cast<Resource*>(r);}
bool ready(Device& d,Resource& r){
 if(!r.id||r.mapped||!r.shared)return false;
 VkbSurfacePkt q{};
 if(!querySurface(d,r.id,q)||q.width!=r.width||q.height!=r.height||
    q.stride!=r.pitch||q.dxgiFormat!=UINT(r.format)||(q.primary!=0)!=r.primary||
    (r.resId&&r.resId!=q.resId))return false;
 r.resId=q.resId;
 return true;
}
template<class F> void dxgi(F& f){
 f.pfnPresent=[](DXGI_DDI_ARG_PRESENT* p)->HRESULT{
  if(!p||!p->hDevice||!p->hSurfaceToPresent)return E_INVALIDARG;
  auto& d=dx(p->hDevice);
  if(!d.present||p->SrcSubResourceIndex||p->DstSubResourceIndex)
   return DXGI_ERROR_UNSUPPORTED;
  auto& src=surface(p->hSurfaceToPresent);
  if(!ready(d,src))return E_FAIL;
  D3DKMT_HANDLE dstId=0;
  if(p->hDstResource){
   auto& dst=surface(p->hDstResource);
   if(!ready(d,dst)||dst.width!=src.width||dst.height!=src.height)return DXGI_ERROR_UNSUPPORTED;
   dstId=dst.id;
  }
  if(!d.channel.flush())return E_FAIL;
  DXGIDDICB_PRESENT a{};a.pDXGIContext=p->pDXGIContext;a.hSrcAllocation=src.id;a.hDstAllocation=dstId;a.hContext=d.wddmCtx;
  HRESULT hr=d.present(d.rt,&a);if(SUCCEEDED(hr))src.dirty={};return hr;
 };
 f.pfnBlt=[](DXGI_DDI_ARG_BLT*)->HRESULT{return E_NOTIMPL;};
 f.pfnGetGammaCaps=[](DXGI_DDI_ARG_GET_GAMMA_CONTROL_CAPS* p)->HRESULT{
  *p->pGammaCapabilities={};return DXGI_ERROR_UNSUPPORTED;
 };
 f.pfnRotateResourceIdentities=[](DXGI_DDI_ARG_ROTATE_RESOURCE_IDENTITIES* p)->HRESULT{
  if(!p||!p->hDevice||!p->Resources||!p->pResources||!p->pResources[0])return E_INVALIDARG;
  const auto& first=surface(p->pResources[0]);
  for(UINT i=0;i<p->Resources;i++){
   if(!p->pResources[i])return E_INVALIDARG;
   auto& r=surface(p->pResources[i]);
   if(!r.shared||!r.id||r.mapped||r.width!=first.width||r.height!=first.height||
      r.format!=first.format||r.pitch!=first.pitch)return E_INVALIDARG;
   for(UINT j=0;j<i;j++)if(surface(p->pResources[j]).id==r.id)return E_INVALIDARG;
  }
  for(UINT i=1;i<p->Resources;i++){
   auto& a=surface(p->pResources[i-1]);auto& b=surface(p->pResources[i]);
   std::swap(a.id,b.id);std::swap(a.resId,b.resId);
   std::swap(a.primary,b.primary);std::swap(a.dirty,b.dirty);
  }
  return S_OK;
 };
 f.pfnSetDisplayMode=[](DXGI_DDI_ARG_SETDISPLAYMODE* p)->HRESULT{
  auto& d=dx(p->hDevice);
  if(!d.cb->pfnSetDisplayModeCb||!p->hResource||p->SubResourceIndex)return E_INVALIDARG;
  auto& r=surface(p->hResource);
  if(!r.primary||!ready(d,r))return DXGI_ERROR_INVALID_CALL;
  D3DDDICB_SETDISPLAYMODE a{};a.hPrimaryAllocation=surface(p->hResource).id;
  return d.cb->pfnSetDisplayModeCb(d.rt,&a);
 };
 f.pfnSetResourcePriority=[](DXGI_DDI_ARG_SETRESOURCEPRIORITY*)->HRESULT{return E_NOTIMPL;};
 f.pfnQueryResourceResidency=[](DXGI_DDI_ARG_QUERYRESOURCERESIDENCY* p)->HRESULT{
  auto& d=dx(p->hDevice);
  if(!d.cb->pfnQueryResidencyCb)return E_NOTIMPL;
  for(SIZE_T i=0;i<p->Resources;i++){
   D3DDDI_RESIDENCYSTATUS status{};
   D3DDDICB_QUERYRESIDENCY a{};a.NumAllocations=1;a.HandleList=&surface(p->pResources[i]).id;a.pResidencyStatus=&status;
   HRESULT hr=d.cb->pfnQueryResidencyCb(d.rt,&a);
   if(FAILED(hr))return hr;
   p->pStatus[i]=static_cast<DXGI_DDI_RESIDENCY>(status);
  }
  return S_OK;
 };
 if constexpr(std::is_same_v<F,DXGI1_2_DDI_BASE_FUNCTIONS>){
  f.pfnResolveSharedResource=[](DXGI_DDI_ARG_RESOLVESHAREDRESOURCE* p)->HRESULT{
   if(!p||!p->hDevice||!p->hResource)return E_INVALIDARG;
   auto& d=dx(p->hDevice);
   return ready(d,surface(p->hResource))&&d.channel.flush()?S_OK:E_FAIL;
  };
  f.pfnBlt1=[](auto*)->HRESULT{return DXGI_ERROR_UNSUPPORTED;};
  f.pfnOfferResources=[](auto*)->HRESULT{return DXGI_ERROR_UNSUPPORTED;};
  f.pfnReclaimResources=[](auto*)->HRESULT{return DXGI_ERROR_UNSUPPORTED;};
  f.pfnGetMultiplaneOverlayCaps=[](auto*)->HRESULT{return DXGI_ERROR_UNSUPPORTED;};
  f.pfnGetMultiplaneOverlayFilterRange=[](auto*)->HRESULT{return DXGI_ERROR_UNSUPPORTED;};
  f.pfnCheckMultiplaneOverlaySupport=[](auto*)->HRESULT{return DXGI_ERROR_UNSUPPORTED;};
  f.pfnPresentMultiplaneOverlay=[](auto*)->HRESULT{return DXGI_ERROR_UNSUPPORTED;};
 }
}
