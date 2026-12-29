struct Stage {
 D3D10DDI_HSHADER shader;
 D3D10DDI_HSAMPLER samplers[16];
 D3D10DDI_HSHADERRESOURCEVIEW views[128];
 R constants[14];UINT first[14],count[14];
};
struct Pipeline {
 Stage stages[6];
 D3D10DDI_HELEMENTLAYOUT layout;
 D3D10DDI_HBLENDSTATE blend;FLOAT factor[4];UINT mask;
 D3D10DDI_HRASTERIZERSTATE raster;
 D3D10DDI_HDEPTHSTENCILSTATE depth;UINT stencil;
 D3D10_DDI_VIEWPORT vp[16];D3D10_DDI_RECT rect[16];UINT nv,nr;
 D3D10_DDI_PRIMITIVE_TOPOLOGY topology;
 R vb[32],index;UINT strides[32],offsets[32],indexOffset;DXGI_FORMAT indexFormat;
 D3D10DDI_HRENDERTARGETVIEW targets[8];D3D10DDI_HDEPTHSTENCILVIEW dsv;
 D3D11DDI_HUNORDEREDACCESSVIEW uav[64],compute[64];
};
struct Elements {UINT count;D3D10DDIARG_INPUT_ELEMENT_DESC desc[32];};
struct Shader {UINT* code;};
struct Event {bool complete;};
