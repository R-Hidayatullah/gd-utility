#include "gizmo.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace gdarc {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDeg = kPi / 180.0f;

// The gizmo's own line pipeline: position and colour, transformed by one
// matrix. Row-vector convention, matching the mesh viewer's fallback shader.
const char kGizmoHlsl[] = R"(
cbuffer Cb : register(b0) { row_major float4x4 viewProj; };
struct VIn  { float3 pos : POSITION; float4 col : COLOR; };
struct VOut { float4 pos : SV_POSITION; float4 col : COLOR; };
VOut VSMain(VIn i) {
    VOut o;
    o.pos = mul(float4(i.pos, 1.0), viewProj);
    o.col = i.col;
    return o;
}
float4 PSMain(VOut i) : SV_TARGET { return i.col; }
)";

using PFN_D3DCOMPILE = HRESULT(WINAPI*)(LPCVOID, SIZE_T, LPCSTR, const void*, void*,
                                        LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);

template <typename T>
void release(T*& p) { if (p) { p->Release(); p = nullptr; } }

// --- small vector helpers ---------------------------------------------------

void mul3(const float v[3], float s, float out[3])
{
    out[0] = v[0] * s; out[1] = v[1] * s; out[2] = v[2] * s;
}
void add3(const float a[3], const float b[3], float out[3])
{
    out[0] = a[0] + b[0]; out[1] = a[1] + b[1]; out[2] = a[2] + b[2];
}
float dot3(const float a[3], const float b[3])
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

// The model's local axes, as rows of the X-then-Y-then-Z rotation. World space
// just uses the identity.
void axis_frame(const GizmoTransform& t, GizmoSpace space, float ax[3][3])
{
    if (space == GizmoSpace::World) {
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) ax[i][j] = (i == j) ? 1.0f : 0.0f;
        return;
    }
    const float cx = std::cos(t.rotationDeg[0] * kDeg), sx = std::sin(t.rotationDeg[0] * kDeg);
    const float cy = std::cos(t.rotationDeg[1] * kDeg), sy = std::sin(t.rotationDeg[1] * kDeg);
    const float cz = std::cos(t.rotationDeg[2] * kDeg), sz = std::sin(t.rotationDeg[2] * kDeg);

    // Rx * Ry * Rz, row-major, matching rotation_xyz() in the mesh viewer.
    const float rx[9]{1, 0, 0, 0, cx, sx, 0, -sx, cx};
    const float ry[9]{cy, 0, -sy, 0, 1, 0, sy, 0, cy};
    const float rz[9]{cz, sz, 0, -sz, cz, 0, 0, 0, 1};
    auto mul9 = [](const float a[9], const float b[9], float o[9]) {
        float tmp[9];
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) {
                float s = 0;
                for (int k = 0; k < 3; ++k) s += a[i * 3 + k] * b[k * 3 + j];
                tmp[i * 3 + j] = s;
            }
        std::memcpy(o, tmp, sizeof tmp);
    };
    float m[9];
    mul9(rx, ry, m);
    mul9(m, rz, m);
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) ax[i][j] = m[i * 3 + j];
}

// world -> viewport pixels. Returns false when the point is behind the camera.
bool project(const GizmoView& v, const float p[3], float& sx, float& sy)
{
    const float* m = v.viewProj;
    const float x = p[0] * m[0] + p[1] * m[4] + p[2] * m[8] + m[12];
    const float y = p[0] * m[1] + p[1] * m[5] + p[2] * m[9] + m[13];
    const float w = p[0] * m[3] + p[1] * m[7] + p[2] * m[11] + m[15];
    if (w <= 1e-6f) return false;
    sx = (x / w * 0.5f + 0.5f) * float(v.width);
    sy = (1.0f - (y / w * 0.5f + 0.5f)) * float(v.height);
    return true;
}

float dist_point_segment(float px, float py, float ax, float ay, float bx, float by)
{
    const float vx = bx - ax, vy = by - ay;
    const float len2 = vx * vx + vy * vy;
    float t = 0.0f;
    if (len2 > 1e-9f) t = std::clamp(((px - ax) * vx + (py - ay) * vy) / len2, 0.0f, 1.0f);
    const float cx = ax + vx * t, cy = ay + vy * t;
    return std::sqrt((px - cx) * (px - cx) + (py - cy) * (py - cy));
}

const float kAxisColour[3][4]{
    {0.92f, 0.28f, 0.28f, 1.0f},   // X
    {0.42f, 0.86f, 0.36f, 1.0f},   // Y
    {0.36f, 0.58f, 0.96f, 1.0f},   // Z
};
const float kHot[4]{1.0f, 0.86f, 0.25f, 1.0f};
const float kCentre[4]{0.85f, 0.85f, 0.9f, 1.0f};

}  // namespace

// ---------------------------------------------------------------------------
// setup
// ---------------------------------------------------------------------------

bool Gizmo::init(ID3D11Device* dev, std::string& why)
{
    if (!dev) { why = "no device"; return false; }

    static HMODULE lib = ::LoadLibraryW(L"d3dcompiler_47.dll");
    if (!lib) lib = ::LoadLibraryW(L"d3dcompiler_46.dll");
    if (!lib) { why = "d3dcompiler is not available"; return false; }
    auto compile = reinterpret_cast<PFN_D3DCOMPILE>(
        reinterpret_cast<void*>(::GetProcAddress(lib, "D3DCompile")));
    if (!compile) { why = "D3DCompile export missing"; return false; }

    ID3DBlob* vsb = nullptr;
    ID3DBlob* psb = nullptr;
    ID3DBlob* err = nullptr;
    if (FAILED(compile(kGizmoHlsl, sizeof(kGizmoHlsl) - 1, "gizmo", nullptr, nullptr,
                       "VSMain", "vs_4_0", 0, 0, &vsb, &err))) {
        why = "gizmo vertex shader failed to compile";
        release(err);
        return false;
    }
    release(err);
    if (FAILED(compile(kGizmoHlsl, sizeof(kGizmoHlsl) - 1, "gizmo", nullptr, nullptr,
                       "PSMain", "ps_4_0", 0, 0, &psb, &err))) {
        why = "gizmo pixel shader failed to compile";
        release(err);
        release(vsb);
        return false;
    }
    release(err);

    bool ok = SUCCEEDED(dev->CreateVertexShader(vsb->GetBufferPointer(),
                                                vsb->GetBufferSize(), nullptr, &vs_)) &&
              SUCCEEDED(dev->CreatePixelShader(psb->GetBufferPointer(),
                                               psb->GetBufferSize(), nullptr, &ps_));
    if (ok) {
        const D3D11_INPUT_ELEMENT_DESC ie[]{
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        };
        ok = SUCCEEDED(dev->CreateInputLayout(ie, 2, vsb->GetBufferPointer(),
                                              vsb->GetBufferSize(), &layout_));
    }
    release(vsb);
    release(psb);
    if (!ok) { why = "gizmo pipeline objects failed"; destroy(); return false; }

    D3D11_BUFFER_DESC cbd{};
    cbd.ByteWidth = 64;
    cbd.Usage = D3D11_USAGE_DEFAULT;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(dev->CreateBuffer(&cbd, nullptr, &cb_))) {
        why = "gizmo constant buffer failed";
        destroy();
        return false;
    }

    // The gizmo draws over the model on purpose: a handle buried inside the
    // geometry cannot be grabbed, and this is a manipulator, not part of the
    // scene.
    D3D11_DEPTH_STENCIL_DESC dsd{};
    dsd.DepthEnable = FALSE;
    dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    dsd.DepthFunc = D3D11_COMPARISON_ALWAYS;
    dev->CreateDepthStencilState(&dsd, &noDepth_);

    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    rd.AntialiasedLineEnable = TRUE;
    dev->CreateRasterizerState(&rd, &raster_);

    D3D11_BLEND_DESC bd{};
    bd.RenderTarget[0].BlendEnable = TRUE;
    bd.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
    bd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
    bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    dev->CreateBlendState(&bd, &blend_);

    return true;
}

void Gizmo::destroy()
{
    release(vs_);
    release(ps_);
    release(layout_);
    release(vb_);
    release(cb_);
    release(noDepth_);
    release(raster_);
    release(blend_);
    capacity_ = 0;
}

// ---------------------------------------------------------------------------
// geometry
// ---------------------------------------------------------------------------

namespace {

// One line endpoint. File local: nothing outside this translation unit
// needs to know how the gizmo feeds its vertex buffer.
struct LineVertex { float pos[3]; float col[4]; };

void push_line(std::vector<LineVertex>& v, const float a[3], const float b[3],
               const float col[4])
{
    LineVertex p{};
    std::memcpy(p.col, col, sizeof p.col);
    std::memcpy(p.pos, a, sizeof p.pos);
    v.push_back(p);
    std::memcpy(p.pos, b, sizeof p.pos);
    v.push_back(p);
}

// A circle of `radius` about `origin`, in the plane perpendicular to `axis`.
void push_circle(std::vector<LineVertex>& v, const float origin[3], const float axis[3],
                 float radius, const float col[4], int segments = 56)
{
    // Any two vectors perpendicular to the axis will do; pick the more stable
    // of two candidates so a world-aligned axis does not degenerate.
    float ref[3]{0, 0, 1};
    if (std::abs(dot3(axis, ref)) > 0.9f) { ref[0] = 1; ref[1] = 0; ref[2] = 0; }
    float u[3]{axis[1] * ref[2] - axis[2] * ref[1],
               axis[2] * ref[0] - axis[0] * ref[2],
               axis[0] * ref[1] - axis[1] * ref[0]};
    const float ul = std::sqrt(dot3(u, u));
    if (ul < 1e-6f) return;
    mul3(u, 1.0f / ul, u);
    float w[3]{axis[1] * u[2] - axis[2] * u[1],
               axis[2] * u[0] - axis[0] * u[2],
               axis[0] * u[1] - axis[1] * u[0]};

    float prev[3];
    for (int i = 0; i <= segments; ++i) {
        const float a = float(i) / float(segments) * 2.0f * kPi;
        const float c = std::cos(a) * radius, s = std::sin(a) * radius;
        float p[3]{origin[0] + u[0] * c + w[0] * s, origin[1] + u[1] * c + w[1] * s,
                   origin[2] + u[2] * c + w[2] * s};
        if (i > 0) push_line(v, prev, p, col);
        std::memcpy(prev, p, sizeof prev);
    }
}

// A small axis-aligned box, for the scale tips and the uniform handle.
void push_box(std::vector<LineVertex>& v, const float c[3], float h, const float col[4])
{
    float p[8][3];
    for (int i = 0; i < 8; ++i) {
        p[i][0] = c[0] + ((i & 1) ? h : -h);
        p[i][1] = c[1] + ((i & 2) ? h : -h);
        p[i][2] = c[2] + ((i & 4) ? h : -h);
    }
    static const int e[12][2]{{0,1},{2,3},{4,5},{6,7},{0,2},{1,3},
                              {4,6},{5,7},{0,4},{1,5},{2,6},{3,7}};
    for (const auto& pair : e) push_line(v, p[pair[0]], p[pair[1]], col);
}

void build(std::vector<LineVertex>& out, const GizmoTransform& t, GizmoMode mode,
           GizmoSpace space, float length, int hotAxis, int dragAxis)
{
    float ax[3][3];
    axis_frame(t, space, ax);
    const float* o = t.position;

    auto colour_for = [&](int axis) -> const float* {
        if (axis == dragAxis || axis == hotAxis) return kHot;
        return axis == 3 ? kCentre : kAxisColour[axis];
    };

    if (mode == GizmoMode::Rotate) {
        for (int a = 0; a < 3; ++a)
            push_circle(out, o, ax[a], length, colour_for(a));
        return;
    }

    for (int a = 0; a < 3; ++a) {
        float tip[3], dir[3];
        mul3(ax[a], length, dir);
        add3(o, dir, tip);
        push_line(out, o, tip, colour_for(a));

        if (mode == GizmoMode::Translate) {
            // A four-line arrowhead: enough to read the direction without a
            // cone mesh.
            float side[3]{ax[(a + 1) % 3][0], ax[(a + 1) % 3][1], ax[(a + 1) % 3][2]};
            float up[3]{ax[(a + 2) % 3][0], ax[(a + 2) % 3][1], ax[(a + 2) % 3][2]};
            const float back = length * 0.12f, wide = length * 0.05f;
            for (int s = 0; s < 4; ++s) {
                const float sx = (s == 0) ? wide : (s == 1) ? -wide : 0.0f;
                const float sy = (s == 2) ? wide : (s == 3) ? -wide : 0.0f;
                float base[3];
                for (int i = 0; i < 3; ++i)
                    base[i] = tip[i] - ax[a][i] * back + side[i] * sx + up[i] * sy;
                push_line(out, tip, base, colour_for(a));
            }
        } else if (mode == GizmoMode::Scale) {
            push_box(out, tip, length * 0.045f, colour_for(a));
        }
    }

    if (mode == GizmoMode::Scale)
        push_box(out, o, length * 0.06f, colour_for(3));
}

}  // namespace

// ---------------------------------------------------------------------------
// draw
// ---------------------------------------------------------------------------

void Gizmo::flush(ID3D11DeviceContext* ctx, const GizmoView& view)
{
    ctx->UpdateSubresource(cb_, 0, nullptr, view.viewProj, 0, 0);
}

void Gizmo::draw(ID3D11DeviceContext* ctx, const GizmoView& view, const GizmoTransform& t,
                 GizmoMode mode, GizmoSpace space, float length, int hotAxis, int dragAxis)
{
    if (!ready() || !ctx || mode == GizmoMode::None || length <= 0) return;

    std::vector<LineVertex> verts;
    verts.reserve(512);
    build(verts, t, mode, space, length, hotAxis, dragAxis);
    if (verts.empty()) return;

    ID3D11Device* dev = nullptr;
    ctx->GetDevice(&dev);
    if (!dev) return;

    if (verts.size() > capacity_) {
        release(vb_);
        capacity_ = unsigned(verts.size() + 256);
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = UINT(capacity_ * sizeof(LineVertex));
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(dev->CreateBuffer(&bd, nullptr, &vb_))) { dev->Release(); return; }
    }
    dev->Release();

    D3D11_MAPPED_SUBRESOURCE map{};
    if (FAILED(ctx->Map(vb_, 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) return;
    std::memcpy(map.pData, verts.data(), verts.size() * sizeof(LineVertex));
    ctx->Unmap(vb_, 0);

    flush(ctx, view);

    const UINT stride = sizeof(LineVertex), offset = 0;
    ctx->IASetInputLayout(layout_);
    ctx->IASetVertexBuffers(0, 1, &vb_, &stride, &offset);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
    ctx->VSSetShader(vs_, nullptr, 0);
    ctx->VSSetConstantBuffers(0, 1, &cb_);
    ctx->PSSetShader(ps_, nullptr, 0);
    if (noDepth_) ctx->OMSetDepthStencilState(noDepth_, 0);
    if (raster_) ctx->RSSetState(raster_);
    if (blend_) {
        const float bf[4]{0, 0, 0, 0};
        ctx->OMSetBlendState(blend_, bf, 0xFFFFFFFF);
    }
    ctx->Draw(UINT(verts.size()), 0);

    // Leave the pipeline as we found it enough for the next frame's mesh pass.
    ctx->OMSetDepthStencilState(nullptr, 0);
    ctx->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
}

// ---------------------------------------------------------------------------
// picking
// ---------------------------------------------------------------------------

int Gizmo::pick(const GizmoView& view, const GizmoTransform& t, GizmoMode mode,
                GizmoSpace space, float length, POINT p, int thresholdPx)
{
    if (mode == GizmoMode::None || length <= 0) return -1;

    float ax[3][3];
    axis_frame(t, space, ax);
    const float* o = t.position;

    float ox = 0, oy = 0;
    if (!project(view, o, ox, oy)) return -1;

    const float px = float(p.x), py = float(p.y);
    int best = -1;
    float bestD = float(thresholdPx);

    if (mode == GizmoMode::Rotate) {
        // Sample each circle and take the nearest segment.
        for (int a = 0; a < 3; ++a) {
            float ref[3]{0, 0, 1};
            if (std::abs(dot3(ax[a], ref)) > 0.9f) { ref[0] = 1; ref[1] = 0; ref[2] = 0; }
            float u[3]{ax[a][1] * ref[2] - ax[a][2] * ref[1],
                       ax[a][2] * ref[0] - ax[a][0] * ref[2],
                       ax[a][0] * ref[1] - ax[a][1] * ref[0]};
            const float ul = std::sqrt(dot3(u, u));
            if (ul < 1e-6f) continue;
            mul3(u, 1.0f / ul, u);
            float w[3]{ax[a][1] * u[2] - ax[a][2] * u[1],
                       ax[a][2] * u[0] - ax[a][0] * u[2],
                       ax[a][0] * u[1] - ax[a][1] * u[0]};

            constexpr int kSeg = 48;
            float prevX = 0, prevY = 0;
            bool havePrev = false;
            for (int i = 0; i <= kSeg; ++i) {
                const float ang = float(i) / kSeg * 2.0f * kPi;
                const float c = std::cos(ang) * length, s = std::sin(ang) * length;
                const float q[3]{o[0] + u[0] * c + w[0] * s, o[1] + u[1] * c + w[1] * s,
                                 o[2] + u[2] * c + w[2] * s};
                float qx = 0, qy = 0;
                if (!project(view, q, qx, qy)) { havePrev = false; continue; }
                if (havePrev) {
                    const float d = dist_point_segment(px, py, prevX, prevY, qx, qy);
                    if (d < bestD) { bestD = d; best = a; }
                }
                prevX = qx; prevY = qy; havePrev = true;
            }
        }
        return best;
    }

    for (int a = 0; a < 3; ++a) {
        float tip[3], dir[3];
        mul3(ax[a], length, dir);
        add3(o, dir, tip);
        float tx = 0, ty = 0;
        if (!project(view, tip, tx, ty)) continue;
        const float d = dist_point_segment(px, py, ox, oy, tx, ty);
        if (d < bestD) { bestD = d; best = a; }
    }

    // The centre handle wins ties: it is the smaller target and sits under the
    // point where all three axes meet.
    if (mode == GizmoMode::Scale) {
        const float d = std::sqrt((px - ox) * (px - ox) + (py - oy) * (py - oy));
        if (d < float(thresholdPx)) return 3;
    }
    return best;
}

// ---------------------------------------------------------------------------
// dragging
// ---------------------------------------------------------------------------

void Gizmo::apply_drag(GizmoTransform& t, GizmoMode mode, GizmoSpace space, int axis,
                       const GizmoView& view, float length, POINT from, POINT to)
{
    if (mode == GizmoMode::None || axis < 0 || length <= 0) return;

    float ax[3][3];
    axis_frame(t, space, ax);
    const float* o = t.position;

    float ox = 0, oy = 0;
    if (!project(view, o, ox, oy)) return;

    if (mode == GizmoMode::Rotate) {
        if (axis > 2) return;
        // The signed screen angle swept about the gizmo origin. Screen y runs
        // down, so a visually anticlockwise sweep decreases atan2 -- and a
        // positive turn about an axis pointing at the viewer looks
        // anticlockwise. Hence the negation, flipped again when the axis points
        // away from the camera.
        const float a0 = std::atan2(float(from.y) - oy, float(from.x) - ox);
        const float a1 = std::atan2(float(to.y) - oy, float(to.x) - ox);
        float d = a1 - a0;
        while (d > kPi) d -= 2 * kPi;
        while (d < -kPi) d += 2 * kPi;
        const float facing = dot3(ax[axis], view.cameraForward) > 0.0f ? 1.0f : -1.0f;
        t.rotationDeg[axis] = std::fmod(t.rotationDeg[axis] + d * facing / kDeg, 360.0f);
        return;
    }

    if (axis == 3) {
        // Uniform scale from vertical drag: up grows, which is the convention
        // every modelling tool uses for a centre handle.
        const float k = 1.0f - float(to.y - from.y) * 0.01f;
        for (int i = 0; i < 3; ++i)
            t.scale[i] = std::clamp(t.scale[i] * k, 0.001f, 1000.0f);
        return;
    }
    if (axis > 2) return;

    float tip[3], dir[3];
    mul3(ax[axis], length, dir);
    add3(o, dir, tip);
    float tx = 0, ty = 0;
    if (!project(view, tip, tx, ty)) return;

    const float sx = tx - ox, sy = ty - oy;
    const float segLen = std::sqrt(sx * sx + sy * sy);
    // Nearly edge on: one pixel of mouse would be a huge world step, so refuse
    // rather than teleport the model.
    if (segLen < 6.0f) return;

    const float mx = float(to.x - from.x), my = float(to.y - from.y);
    const float alongPx = (mx * sx + my * sy) / segLen;

    if (mode == GizmoMode::Translate) {
        const float world = alongPx * (length / segLen);
        for (int i = 0; i < 3; ++i) t.position[i] += ax[axis][i] * world;
    } else {
        // Scale handles act on the model's own axes whatever the space toggle
        // says -- S is applied before R, so a world-axis scale on a rotated
        // model is a shear this transform cannot represent.
        const float k = 1.0f + alongPx / segLen;
        t.scale[axis] = std::clamp(t.scale[axis] * std::max(0.05f, k), 0.001f, 1000.0f);
    }
}

}  // namespace gdarc
