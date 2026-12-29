Device& dx(DXGI_DDI_HDEVICE h){return *reinterpret_cast<Device*>(h);}
Resource& surface(DXGI_DDI_HRESOURCE r){return *reinterpret_cast<Resource*>(r);}
template<class F> void dxgi(F& f){
 f.pfnPresent=[](DXGI_DDI_ARG_PRESENT* p)->HRESULT{
  auto& d=dx(p->hDevice);
  if(!d.present||!p->hSurfaceToPresent||p->SrcSubResourceIndex||p->DstSubResourceIndex)return E_NOTIMPL;
  auto& src=surface(p->hSurfaceToPresent);
  if(!src.id||src.mapped||!d.channel.flush())return E_FAIL;
  VkbBoQueryPkt q{};q.hAllocation=src.id;
  if(!d.channel.call(VKB_ESC_BO_QUERY,q)||!q.gpuVa||!q.resId)return E_FAIL;
  DXGIDDICB_PRESENT a{};a.pDXGIContext=p->pDXGIContext;
  a.hSrcAllocation=surface(p->hSurfaceToPresent).id;
  if(p->hDstResource)a.hDstAllocation=surface(p->hDstResource).id;
  HRESULT hr=d.present(d.rt,&a);if(SUCCEEDED(hr))src.dirty={};return hr;
 };
 f.pfnBlt=[](DXGI_DDI_ARG_BLT*)->HRESULT{return E_NOTIMPL;};
 f.pfnGetGammaCaps=[](DXGI_DDI_ARG_GET_GAMMA_CONTROL_CAPS* p)->HRESULT{
  *p->pGammaCapabilities={};return DXGI_ERROR_UNSUPPORTED;
 };
 f.pfnRotateResourceIdentities=[](DXGI_DDI_ARG_ROTATE_RESOURCE_IDENTITIES* p)->HRESULT{
  if(!p->Resources||!p->pResources)return E_INVALIDARG;
  for(UINT i=0;i<p->Resources;i++)if(!p->pResources[i]||surface(p->pResources[i]).mapped)return E_INVALIDARG;
  for(UINT i=1;i<p->Resources;i++){
   auto& a=surface(p->pResources[i-1]);auto& b=surface(p->pResources[i]);
   std::swap(a,b);
  }
  return S_OK;
 };
 f.pfnSetDisplayMode=[](DXGI_DDI_ARG_SETDISPLAYMODE* p)->HRESULT{
  auto& d=dx(p->hDevice);
  if(!d.cb->pfnSetDisplayModeCb||!p->hResource||p->SubResourceIndex)return E_INVALIDARG;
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
  f.pfnResolveSharedResource=[](auto*)->HRESULT{return DXGI_ERROR_UNSUPPORTED;};
  f.pfnBlt1=[](auto*)->HRESULT{return DXGI_ERROR_UNSUPPORTED;};
  f.pfnOfferResources=[](auto*)->HRESULT{return DXGI_ERROR_UNSUPPORTED;};
  f.pfnReclaimResources=[](auto*)->HRESULT{return DXGI_ERROR_UNSUPPORTED;};
  f.pfnGetMultiplaneOverlayCaps=[](auto*)->HRESULT{return DXGI_ERROR_UNSUPPORTED;};
  f.pfnGetMultiplaneOverlayFilterRange=[](auto*)->HRESULT{return DXGI_ERROR_UNSUPPORTED;};
  f.pfnCheckMultiplaneOverlaySupport=[](auto*)->HRESULT{return DXGI_ERROR_UNSUPPORTED;};
  f.pfnPresentMultiplaneOverlay=[](auto*)->HRESULT{return DXGI_ERROR_UNSUPPORTED;};
 }
}
