// D3D11 side of the 3D view (model_view.cpp): mesh upload, offscreen drawing with the manager's own device during the
// ImGui frame.
#include "model_gpu.h"
#include "host.h"

#include <DirectXMath.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <future>

using namespace DirectX;

namespace {

const char kShader[] = R"(
cbuffer C : register(b0) { row_major float4x4 mvp; float4 light; float4 tint; };
struct VI { float3 pos : POSITION; float3 nrm : NORMAL; float2 uv : TEXCOORD0; };
struct PI { float4 pos : SV_POSITION; float3 nrm : NORMAL; float2 uv : TEXCOORD0; };
Texture2D albedo : register(t0);
SamplerState smp : register(s0);
PI vs(VI i) { PI o; o.pos = mul(float4(i.pos, 1), mvp); o.nrm = i.nrm; o.uv = i.uv; return o; }
float4 ps(PI i) : SV_Target {
    float4 c = tint.w > 0.5 ? albedo.Sample(smp, i.uv) : float4(tint.rgb, 1);
    clip(c.a - 0.1); // hair cards and lace: cut-out alpha
    float d = abs(dot(normalize(i.nrm), light.xyz)); // both sides lit: no culling
    return float4(c.rgb * (0.35 + 0.75 * d), 1);
})";

template <class T> void release(T*& p)
{
    if (p) {
        p->Release();
        p = nullptr;
    }
}

struct Pipeline {
    bool tried = false;
    ID3D11VertexShader* vs = nullptr;
    ID3D11PixelShader* ps = nullptr;
    ID3D11InputLayout* layout = nullptr;
    ID3D11Buffer* cb = nullptr;
    ID3D11SamplerState* sampler = nullptr;
    ID3D11RasterizerState* raster = nullptr;
} g_pipe;

struct Target {
    UINT w = 0, h = 0, samples = 1;
    ID3D11Texture2D* color = nullptr;    // drawn into (multisampled when samples > 1)
    ID3D11Texture2D* resolved = nullptr; // what ImGui shows
    ID3D11RenderTargetView* rtv = nullptr;
    ID3D11DepthStencilView* dsv = nullptr;
    ID3D11ShaderResourceView* srv = nullptr;
    void free()
    {
        release(srv), release(dsv), release(rtv), release(resolved), release(color);
        w = h = 0;
    }
};

struct Mesh {
    ID3D11Buffer* vb = nullptr;
    ID3D11Buffer* ib = nullptr;
    std::vector<mdl::Part> parts;
    std::vector<ID3D11ShaderResourceView*> textures;
    XMFLOAT3 center {};
    float radius = 1;
    void free()
    {
        release(vb), release(ib);
        for (auto*& t : textures) release(t);
        textures.clear();
        parts.clear();
    }
};

Mesh g_mesh;
Target g_target;

std::future<void> g_warm;
ID3DBlob *g_warm_vs = nullptr, *g_warm_ps = nullptr;

bool make_pipeline()
{
    if (g_pipe.tried) {
        return g_pipe.vs != nullptr;
    }
    g_pipe.tried = true;
    ID3D11Device* dev = host_device();
    if (g_warm.valid()) {
        g_warm.wait(); // normally long done: the compile ran on a worker while the app opened
    }
    ID3DBlob *vsb = g_warm_vs, *psb = g_warm_ps;
    g_warm_vs = g_warm_ps = nullptr;
    if (!vsb || !psb) {
        release(vsb), release(psb);
        vsb = psb = nullptr;
        if (FAILED(D3DCompile(kShader, sizeof kShader - 1, "model", nullptr, nullptr, "vs", "vs_4_0", 0, 0, &vsb, nullptr)) ||
            FAILED(D3DCompile(kShader, sizeof kShader - 1, "model", nullptr, nullptr, "ps", "ps_4_0", 0, 0, &psb, nullptr))) {
            release(vsb), release(psb);
            return false;
        }
    }
    if (!dev) {
        release(vsb), release(psb);
        return false;
    }
    dev->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), nullptr, &g_pipe.vs);
    dev->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), nullptr, &g_pipe.ps);
    const D3D11_INPUT_ELEMENT_DESC elems[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0 },
    };
    dev->CreateInputLayout(elems, 3, vsb->GetBufferPointer(), vsb->GetBufferSize(), &g_pipe.layout);
    release(vsb), release(psb);
    D3D11_BUFFER_DESC cb { 96, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
    dev->CreateBuffer(&cb, nullptr, &g_pipe.cb);
    D3D11_SAMPLER_DESC s {};
    s.Filter = D3D11_FILTER_ANISOTROPIC;
    s.MaxAnisotropy = 8;
    s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    s.MaxLOD = D3D11_FLOAT32_MAX;
    dev->CreateSamplerState(&s, &g_pipe.sampler);
    D3D11_RASTERIZER_DESC r {};
    r.FillMode = D3D11_FILL_SOLID;
    r.CullMode = D3D11_CULL_NONE; // capes and cloth are single-sided planes
    r.DepthClipEnable = TRUE;
    r.MultisampleEnable = TRUE;
    dev->CreateRasterizerState(&r, &g_pipe.raster);
    return g_pipe.vs && g_pipe.ps && g_pipe.layout && g_pipe.cb && g_pipe.sampler && g_pipe.raster;
}

bool make_target(Target& t, UINT w, UINT h)
{
    if (t.w == w && t.h == h && t.srv) {
        return true;
    }
    t.free();
    ID3D11Device* dev = host_device();
    UINT quality = 0;
    t.samples = SUCCEEDED(dev->CheckMultisampleQualityLevels(DXGI_FORMAT_R8G8B8A8_UNORM, 4, &quality)) && quality ? 4 : 1;
    D3D11_TEXTURE2D_DESC d {};
    d.Width = w;
    d.Height = h;
    d.MipLevels = d.ArraySize = 1;
    d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = t.samples;
    d.BindFlags = D3D11_BIND_RENDER_TARGET;
    dev->CreateTexture2D(&d, nullptr, &t.color);
    d.SampleDesc.Count = 1;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    dev->CreateTexture2D(&d, nullptr, &t.resolved);
    d.SampleDesc.Count = t.samples;
    d.Format = DXGI_FORMAT_D32_FLOAT;
    d.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    ID3D11Texture2D* depth = nullptr;
    dev->CreateTexture2D(&d, nullptr, &depth);
    if (!t.color || !t.resolved || !depth) {
        release(depth);
        t.free();
        return false;
    }
    dev->CreateRenderTargetView(t.color, nullptr, &t.rtv);
    dev->CreateDepthStencilView(depth, nullptr, &t.dsv);
    dev->CreateShaderResourceView(t.resolved, nullptr, &t.srv);
    release(depth); // the view keeps it
    t.w = w;
    t.h = h;
    return t.rtv && t.dsv && t.srv;
}

unsigned long g_dirty_epoch = 0; // bumped whenever the mesh changes

void upload(const mdl::Model& m)
{
    ++g_dirty_epoch;
    g_mesh.free();
    ID3D11Device* dev = host_device();
    D3D11_BUFFER_DESC b { (UINT)(m.vertices.size() * sizeof(mdl::Vertex)), D3D11_USAGE_IMMUTABLE, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0 };
    D3D11_SUBRESOURCE_DATA data { m.vertices.data(), 0, 0 };
    dev->CreateBuffer(&b, &data, &g_mesh.vb);
    b = { (UINT)(m.indices.size() * 4), D3D11_USAGE_IMMUTABLE, D3D11_BIND_INDEX_BUFFER, 0, 0, 0 };
    data.pSysMem = m.indices.data();
    dev->CreateBuffer(&b, &data, &g_mesh.ib);
    for (const auto& tex : m.textures) {
        D3D11_TEXTURE2D_DESC d {};
        d.Width = tex.width;
        d.Height = tex.height;
        d.MipLevels = (UINT)tex.mips.size();
        d.ArraySize = 1;
        d.Format = (DXGI_FORMAT)tex.dxgi;
        d.SampleDesc.Count = 1;
        d.Usage = D3D11_USAGE_IMMUTABLE;
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        std::vector<D3D11_SUBRESOURCE_DATA> mips;
        for (const auto& mip : tex.mips) {
            mips.push_back({ tex.pixels.data() + mip.offset, mip.pitch, 0 });
        }
        ID3D11Texture2D* t = nullptr;
        ID3D11ShaderResourceView* srv = nullptr;
        if (SUCCEEDED(dev->CreateTexture2D(&d, mips.data(), &t))) { // fails for BC7 on a 10.0 GPU: the part stays plain
            dev->CreateShaderResourceView(t, nullptr, &srv);
            t->Release();
        }
        g_mesh.textures.push_back(srv);
    }
    g_mesh.parts = m.parts;
    const XMVECTOR lo = XMLoadFloat3((const XMFLOAT3*)m.bbmin), hi = XMLoadFloat3((const XMFLOAT3*)m.bbmax);
    XMStoreFloat3(&g_mesh.center, (lo + hi) * 0.5f);
    g_mesh.radius = std::max(XMVectorGetX(XMVector3Length(hi - lo)) * 0.5f, 0.01f);
}

void render(Target& t, const ModelCamera& cam)
{
    ID3D11DeviceContext* ctx = nullptr;
    host_device()->GetImmediateContext(&ctx);
    const float clear[4] = { 0x07 / 255.f, 0x07 / 255.f, 0x06 / 255.f, 1 }; // ui::col::window
    ctx->ClearRenderTargetView(t.rtv, clear);
    ctx->ClearDepthStencilView(t.dsv, D3D11_CLEAR_DEPTH, 1, 0);
    if (g_mesh.vb && g_mesh.ib) {
        ctx->OMSetRenderTargets(1, &t.rtv, t.dsv);
        ctx->OMSetDepthStencilState(nullptr, 0); // default: depth test on (ImGui leaves its own state off)
        ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
        const D3D11_VIEWPORT vp { 0, 0, (float)t.w, (float)t.h, 0, 1 };
        ctx->RSSetViewports(1, &vp);
        ctx->RSSetState(g_pipe.raster);
        ctx->IASetInputLayout(g_pipe.layout);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        const UINT stride = sizeof(mdl::Vertex), offset = 0;
        ctx->IASetVertexBuffers(0, 1, &g_mesh.vb, &stride, &offset);
        ctx->IASetIndexBuffer(g_mesh.ib, DXGI_FORMAT_R32_UINT, 0);
        ctx->VSSetShader(g_pipe.vs, nullptr, 0);
        ctx->VSSetConstantBuffers(0, 1, &g_pipe.cb);
        ctx->PSSetShader(g_pipe.ps, nullptr, 0);
        ctx->PSSetConstantBuffers(0, 1, &g_pipe.cb);
        ctx->PSSetSamplers(0, 1, &g_pipe.sampler);

        const float dist = g_mesh.radius * 2.6f / cam.zoom;
        const XMVECTOR dir = XMVectorSet(std::cos(cam.pitch) * std::sin(cam.yaw), std::sin(cam.pitch),
            std::cos(cam.pitch) * std::cos(cam.yaw), 0);
        const XMVECTOR up = XMVectorSet(0, 1, 0, 0), right = XMVector3Normalize(XMVector3Cross(up, dir));
        const XMVECTOR focus = XMLoadFloat3(&g_mesh.center) + right * cam.pan_x + XMVector3Cross(dir, right) * cam.pan_y;
        const XMMATRIX view = XMMatrixLookAtLH(focus + dir * dist, focus, up);
        const XMMATRIX proj = XMMatrixPerspectiveFovLH(0.75f, (float)t.w / (float)t.h, dist * 0.02f, dist + g_mesh.radius * 4);
        struct {
            XMFLOAT4X4 mvp;
            XMFLOAT4 light, tint;
        } cb;
        XMStoreFloat4x4(&cb.mvp, view * proj);
        XMStoreFloat4(&cb.light, XMVector3Normalize(dir + up * 0.6f - right * 0.4f)); // key light above, beside the camera
        for (const auto& p : g_mesh.parts) {
            ID3D11ShaderResourceView* srv = p.texture >= 0 && p.texture < (int)g_mesh.textures.size() ? g_mesh.textures[p.texture] : nullptr;
            cb.tint = srv ? XMFLOAT4(1, 1, 1, 1) : XMFLOAT4(0.56f, 0.55f, 0.50f, 0); // stone grey where the texture is the game's own
            ctx->UpdateSubresource(g_pipe.cb, 0, nullptr, &cb, 0, 0);
            ctx->PSSetShaderResources(0, 1, &srv);
            ctx->DrawIndexed(p.index_count, p.first_index, 0);
        }
        ID3D11RenderTargetView* none = nullptr;
        ctx->OMSetRenderTargets(1, &none, nullptr);
    }
    if (t.samples > 1) {
        ctx->ResolveSubresource(t.resolved, 0, t.color, 0, DXGI_FORMAT_R8G8B8A8_UNORM);
    } else {
        ctx->CopyResource(t.resolved, t.color);
    }
    ctx->Release();
}

} // namespace

void model_gpu_warm()
{
    g_warm = std::async(std::launch::async, [] {
        D3DCompile(kShader, sizeof kShader - 1, "model", nullptr, nullptr, "vs", "vs_4_0", 0, 0, &g_warm_vs, nullptr);
        D3DCompile(kShader, sizeof kShader - 1, "model", nullptr, nullptr, "ps", "ps_4_0", 0, 0, &g_warm_ps, nullptr);
    });
}

bool model_gpu_begin(unsigned w, unsigned h)
{
    return make_pipeline() && make_target(g_target, std::max(w, 1u), std::max(h, 1u));
}

void model_gpu_upload(const mdl::Model& m)
{
    upload(m);
}

float model_gpu_radius()
{
    return g_mesh.radius;
}

void* model_gpu_draw(const ModelCamera& cam)
{
    // Drawn again only when something changed (camera, mesh, size): a still model costs nothing per frame.
    static ModelCamera last {};
    static const void* last_target = nullptr;
    static unsigned long last_epoch = ~0ul;
    if (g_dirty_epoch != last_epoch || last_target != g_target.srv || std::memcmp(&last, &cam, sizeof cam) != 0) {
        render(g_target, cam);
        last = cam;
        last_target = g_target.srv;
        last_epoch = g_dirty_epoch;
    }
    return g_target.srv;
}

void model_gpu_free_mesh()
{
    ++g_dirty_epoch;
    g_mesh.free();
}

void model_gpu_release()
{
    g_mesh.free();
    g_target.free();
    release(g_pipe.raster), release(g_pipe.sampler), release(g_pipe.cb), release(g_pipe.layout), release(g_pipe.ps), release(g_pipe.vs);
    g_pipe.tried = false;
}
