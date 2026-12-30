// Bounds are in texels (bytes for buffers). Only linear Arena memory is CPU accessible.
using Box=D3D10_DDI_BOX;
bool valid(const Resource& r,const Box& b){
 return !r.shared&&!r.mapped&&r.id&&b.left>=0&&b.top>=0&&b.front==0&&b.back==1&&
  b.left<b.right&&b.top<b.bottom&&UINT(b.right)<=r.width&&UINT(b.bottom)<=r.height;
}
Box full(const Resource& r){return {0,0,0,LONG(r.width),LONG(r.height),1};}
void dirty(Resource& r,Box b){
 if(!r.dirty.back)r.dirty=b;
 else{
  r.dirty.left=(std::min)(r.dirty.left,b.left);r.dirty.top=(std::min)(r.dirty.top,b.top);
  r.dirty.right=(std::max)(r.dirty.right,b.right);r.dirty.bottom=(std::max)(r.dirty.bottom,b.bottom);
 }
}
struct Access {
 H h;R r;D3D10DDI_MAPPED_SUBRESOURCE m{};
 Access(H device,R resource,D3D10_DDI_MAP mode):h(device),r(resource){auto before=res(r).dirty;map(h,r,0,mode,0,&m);res(r).dirty=before;}
 ~Access(){if(m.pData)unmap(h,r,0);}
 BYTE* row(UINT x,UINT y){return static_cast<BYTE*>(m.pData)+y*m.RowPitch+x*res(r).unit;}
};
void clearRects(H h,D3D10DDI_HRENDERTARGETVIEW t,const FLOAT* rgba,const D3D10_DDI_RECT* rects,UINT count){
 auto v=static_cast<View*>(t.pDrvPrivate);
 if(!v||!rgba||(count&&!rects))return dev(h).fail(E_INVALIDARG);
 R r=v->hDrvResource;auto& x=res(r);
 if(x.unit!=4||!valid(x,full(x)))return dev(h).fail(E_NOTIMPL);
 BYTE c[4]{};
 for(UINT i=0;i<4;i++)c[i]=rgba[i]>=1?255:rgba[i]>0?BYTE(rgba[i]*255+.5f):0;
 if(v->Format==DXGI_FORMAT_B8G8R8A8_UNORM||v->Format==DXGI_FORMAT_B8G8R8X8_UNORM)std::swap(c[0],c[2]);
 Access dst(h,r,D3D10_DDI_MAP_WRITE);if(!dst.m.pData)return;
 if(!count){
  for(UINT y=0;y<x.height;y++)for(UINT i=0;i<x.width;i++)memcpy(dst.row(i,y),c,4);
  dirty(x,full(x));
  return;
 }
 for(UINT k=0;k<count;k++){
  LONG l=(std::max)(LONG(0),rects[k].left),t0=(std::max)(LONG(0),rects[k].top);
  LONG ri=(std::min)(LONG(x.width),rects[k].right),bo=(std::min)(LONG(x.height),rects[k].bottom);
  if(l>=ri||t0>=bo)continue;
  for(LONG y=t0;y<bo;y++)for(LONG i=l;i<ri;i++)memcpy(dst.row(UINT(i),UINT(y)),c,4);
  dirty(x,{l,t0,0,ri,bo,1});
 }
}
void clear(H h,D3D10DDI_HRENDERTARGETVIEW t,FLOAT* rgba){clearRects(h,t,rgba,nullptr,0);}
void region(H h,R dst,UINT ds,UINT x,UINT y,UINT z,R src,UINT ss,const Box* box,UINT flags=0){
 auto& a=res(src);auto& b=res(dst);Box s=box?*box:full(a);
 if(ds||ss||z||flags||!b.id||a.id==b.id||a.format!=b.format||a.unit!=b.unit||!valid(a,s)||
    b.shared||b.mapped||x>b.width||y>b.height||UINT(s.right-s.left)>b.width-x||
    UINT(s.bottom-s.top)>b.height-y)return dev(h).fail(E_INVALIDARG);
 Access from(h,src,D3D10_DDI_MAP_READ);if(!from.m.pData)return;
 Access to(h,dst,D3D10_DDI_MAP_WRITE);if(!to.m.pData)return;
 UINT w=UINT(s.right-s.left),n=UINT(s.bottom-s.top);
 for(UINT i=0;i<n;i++)memcpy(to.row(x,y+i),from.row(UINT(s.left),UINT(s.top)+i),w*a.unit);
 dirty(b,{LONG(x),LONG(y),0,LONG(x+w),LONG(y+n),1});
}
void update(H h,R r,UINT sub,const Box* box,const void* data,UINT pitch,UINT,UINT flags=0){
 auto& x=res(r);Box b=box?*box:full(x);
 if(sub||flags||!data||!valid(x,b))return dev(h).fail(E_INVALIDARG);
 UINT bytes=UINT(b.right-b.left)*x.unit;
 if(b.bottom-b.top>1&&pitch<bytes)return dev(h).fail(E_INVALIDARG);
 Access dst(h,r,D3D10_DDI_MAP_WRITE);if(!dst.m.pData)return;
 for(LONG i=b.top;i<b.bottom;i++)
  memcpy(dst.row(UINT(b.left),UINT(i)),static_cast<const BYTE*>(data)+SIZE_T(i-b.top)*pitch,bytes);
 dirty(x,b);
}
