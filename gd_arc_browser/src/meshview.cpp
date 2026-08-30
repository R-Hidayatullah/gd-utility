#include "meshview.hpp"

#include "gizmo.hpp"
#include "panel.hpp"

#include <d3d11.h>
#include <dxgi.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <map>

#include "texture.hpp"

namespace gdarc {
namespace {

// ---------------------------------------------------------------------------
// tiny matrix helpers (row-major, row-vector convention like D3D9/HLSL mul)
// ---------------------------------------------------------------------------

struct Mat4 {
    float m[16]{};

    static Mat4 identity()
    {
        Mat4 r;
        r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f;
        return r;
    }
};

Mat4 operator*(const Mat4& a, const Mat4& b)
{
    Mat4 r;
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) {
            float s = 0;
            for (int k = 0; k < 4; ++k) s += a.m[i * 4 + k] * b.m[k * 4 + j];
            r.m[i * 4 + j] = s;
        }
    return r;
}

Mat4 translation(float x, float y, float z)
{
    Mat4 r = Mat4::identity();
    r.m[12] = x; r.m[13] = y; r.m[14] = z;
    return r;
}

Mat4 scaling3(float x, float y, float z)
{
    Mat4 r = Mat4::identity();
    r.m[0] = x; r.m[5] = y; r.m[10] = z;
    return r;
}

// Row-vector convention throughout, so `a * b` means "apply a, then b".
Mat4 rotation_xyz(float degX, float degY, float degZ)
{
    constexpr float kDeg = 3.14159265358979323846f / 180.0f;
    const float cx = std::cos(degX * kDeg), sx = std::sin(degX * kDeg);
    const float cy = std::cos(degY * kDeg), sy = std::sin(degY * kDeg);
    const float cz = std::cos(degZ * kDeg), sz = std::sin(degZ * kDeg);

    Mat4 rx = Mat4::identity();
    rx.m[5] = cx; rx.m[6] = sx; rx.m[9] = -sx; rx.m[10] = cx;
    Mat4 ry = Mat4::identity();
    ry.m[0] = cy; ry.m[2] = -sy; ry.m[8] = sy; ry.m[10] = cy;
    Mat4 rz = Mat4::identity();
    rz.m[0] = cz; rz.m[1] = sz; rz.m[4] = -sz; rz.m[5] = cz;
    return rx * ry * rz;
}

Mat4 look_at(const float eye[3], const float at[3], const float up[3])
{
    auto sub = [](const float a[3], const float b[3], float o[3]) {
        o[0] = a[0] - b[0]; o[1] = a[1] - b[1]; o[2] = a[2] - b[2];
    };
    auto norm = [](float v[3]) {
        const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        if (l > 1e-8f) { v[0] /= l; v[1] /= l; v[2] /= l; }
    };
    auto cross = [](const float a[3], const float b[3], float o[3]) {
        o[0] = a[1] * b[2] - a[2] * b[1];
        o[1] = a[2] * b[0] - a[0] * b[2];
        o[2] = a[0] * b[1] - a[1] * b[0];
    };
    auto dot = [](const float a[3], const float b[3]) {
        return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    };

    float z[3], x[3], y[3];
    sub(at, eye, z); norm(z);
    cross(up, z, x); norm(x);
    cross(z, x, y);

    Mat4 r = Mat4::identity();
    r.m[0] = x[0]; r.m[1] = y[0]; r.m[2] = z[0];
    r.m[4] = x[1]; r.m[5] = y[1]; r.m[6] = z[1];
    r.m[8] = x[2]; r.m[9] = y[2]; r.m[10] = z[2];
    r.m[12] = -dot(x, eye); r.m[13] = -dot(y, eye); r.m[14] = -dot(z, eye);
    return r;
}

Mat4 perspective(float fovY, float aspect, float zn, float zf)
{
    const float h = 1.0f / std::tan(fovY * 0.5f);
    const float w = h / aspect;
    Mat4 r;
    r.m[0] = w;
    r.m[5] = h;
    r.m[10] = zf / (zf - zn);
    r.m[11] = 1.0f;
    r.m[14] = -zn * zf / (zf - zn);
    return r;
}

Mat4 transpose(const Mat4& a)
{
    Mat4 r;
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) r.m[i * 4 + j] = a.m[j * 4 + i];
    return r;
}

// ---------------------------------------------------------------------------
// camera orientation, as a 3x3 basis rather than a pair of angles
//
// The basis is turned about its *own* axes, so a drag always moves the model
// the way the cursor moves no matter which way the camera already points, and
// there is no orientation the camera cannot reach. Repeated multiplication
// drifts off the rotation group, so the basis is re-orthonormalised after each
// turn -- cheap, and it keeps the up vector exact over a long drag.
// ---------------------------------------------------------------------------

// out = a * b, both row-major 3x3.
void mat3_mul(const float a[9], const float b[9], float out[9])
{
    float t[9];
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) {
            float s = 0;
            for (int k = 0; k < 3; ++k) s += a[i * 3 + k] * b[k * 3 + j];
            t[i * 3 + j] = s;
        }
    std::memcpy(out, t, sizeof t);
}

// Re-establishes right x up == forward after a turn. Column 2 (forward) is
// taken as authoritative, column 0 is made perpendicular to it, and column 1
// is derived as forward x right -- which is exactly the left-handed invariant
// the view matrix assumes.
void mat3_orthonormalise(float m[9])
{
    auto col = [&](int c, float v[3]) { for (int r = 0; r < 3; ++r) v[r] = m[r * 3 + c]; };
    auto setcol = [&](int c, const float v[3]) { for (int r = 0; r < 3; ++r) m[r * 3 + c] = v[r]; };
    auto norm = [](float v[3]) {
        const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        if (l > 1e-6f) { v[0] /= l; v[1] /= l; v[2] /= l; }
    };
    float x[3], y[3], z[3];
    col(0, x); col(1, y); col(2, z);
    norm(z);
    // y := y - (y.z) z, then x := y x z
    const float d = x[0] * z[0] + x[1] * z[1] + x[2] * z[2];
    for (int i = 0; i < 3; ++i) x[i] -= d * z[i];
    norm(x);
    y[0] = z[1] * x[2] - z[2] * x[1];
    y[1] = z[2] * x[0] - z[0] * x[2];
    y[2] = z[0] * x[1] - z[1] * x[0];
    norm(y);
    setcol(0, x); setcol(1, y); setcol(2, z);
}

// Turns the basis about one of its own axes: 0 = right, 1 = up, 2 = forward.
void mat3_turn_local(float m[9], int axis, float angle)
{
    const float c = std::cos(angle), s = std::sin(angle);
    float r[9]{1, 0, 0, 0, 1, 0, 0, 0, 1};
    switch (axis) {
        case 0: r[4] = c; r[5] = -s; r[7] = s; r[8] = c; break;      // about X
        case 1: r[0] = c; r[2] = s; r[6] = -s; r[8] = c; break;      // about Y
        default: r[0] = c; r[1] = -s; r[3] = s; r[4] = c; break;     // about Z
    }
    mat3_mul(m, r, m);
    mat3_orthonormalise(m);
}

template <typename T>
void safe_release(T*& p) { if (p) { p->Release(); p = nullptr; } }

// ---------------------------------------------------------------------------

// How a face set is drawn. Nothing in the .msh says this outright, but the
// material names its shader, and the shader's name is the game's own statement
// of what the surface is: "foliage" is a cutout, "blended" is alpha blended,
// "distortadditive" is additive. Drawing all four the same way is what makes a
// tree look like a set of opaque cards.
enum class SurfaceMode { Opaque, AlphaTest, Blend, Additive };

// One pass of the composite. Not exclusive: any combination can be on, and
// they draw in this order.
enum class Layer { Mesh, Textured, Game, Wire };

// D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT. The shipped shaders use
// b0..b3, but the array is bound whole so the count is the API's, not theirs.
constexpr UINT kMaxCbSlots = 14;

struct GpuBatch {
    UINT startIndex{0};
    UINT indexCount{0};
    // t0 base, t1 bump, t2 spec, t3 glow -- the slots the built-in shader
    // reads, filled from whichever of those the material actually names.
    ID3D11ShaderResourceView* srv[4]{nullptr, nullptr, nullptr, nullptr};
    SurfaceMode mode{SurfaceMode::Opaque};
    int wanted{0};                                 // slots the material named
    std::string material;                          // shader path, for the status line
};

struct MeshState {
    // device
    ID3D11Device* dev{nullptr};
    ID3D11DeviceContext* ctx{nullptr};
    IDXGISwapChain* swap{nullptr};
    ID3D11RenderTargetView* rtv{nullptr};
    ID3D11DepthStencilView* dsv{nullptr};
    ID3D11Texture2D* depth{nullptr};
    ID3D11RasterizerState* raster{nullptr};
    ID3D11DepthStencilState* depthState{nullptr};
    ID3D11DepthStencilState* depthReadOnly{nullptr};   // for blended surfaces
    ID3D11BlendState* blendOpaque{nullptr};
    ID3D11BlendState* blendAlpha{nullptr};
    ID3D11BlendState* blendAdd{nullptr};
    ID3D11SamplerState* sampler{nullptr};
    // Stands in for the maps a viewer has no business supplying -- shadow and
    // depth lookups. An unbound SRV samples as zero, and a zero shadow term
    // means "fully shadowed", which is a black model for reasons that have
    // nothing to do with the shader being wrong.
    ID3D11ShaderResourceView* whiteSrv{nullptr};
    ID3D11Buffer* materialCb{nullptr};                 // b1, per batch

    // geometry
    ID3D11Buffer* vb{nullptr};
    ID3D11Buffer* ib{nullptr};
    std::vector<GpuBatch> batches;
    std::vector<ID3D11ShaderResourceView*> srvs;   // owned

    // shaders
    ID3D11VertexShader* vs{nullptr};
    ID3D11PixelShader* ps{nullptr};
    ID3D11InputLayout* layout{nullptr};
    std::vector<ID3D11Buffer*> vsCbs, psCbs;
    std::vector<std::vector<std::uint8_t>> vsCbData, psCbData;
    // The same buffers again, indexed by the register the shader declared them
    // at rather than by the order they appear in the reflection. These are the
    // arrays that get bound; vsCbs/psCbs only own the objects.
    ID3D11Buffer* vsCbBind[kMaxCbSlots]{};
    ID3D11Buffer* psCbBind[kMaxCbSlots]{};
    ShaderPack pack;
    std::vector<std::uint8_t> sshBytes;             // backing store for pack spans
    bool usingGameShader{false};

    // scene
    Mesh mesh;
    std::string caption;
    std::string status;
    HFONT font{nullptr};

    // Free orientation rather than yaw/pitch angles. A yaw/pitch pair has to
    // clamp pitch short of the pole or the up vector flips and the model spins
    // on its own, which is the limit this viewer used to have; carrying the
    // whole camera basis and turning it about its own axes has neither a pole
    // nor a limit, and lets the model be rolled as well as spun.
    //
    // Columns are the camera's right, up and **forward** axes in world space,
    // and the basis is left handed -- right x up == forward -- which is the
    // convention look_at() and perspective() below are both written in.
    //
    // Column 2 used to be documented and used as "back", while
    // mat3_orthonormalise() maintained up = forward x right, i.e. the
    // left-handed invariant. The two disagreed, and the disagreement is what
    // inverted vertical dragging: see the note above the WM_MOUSEMOVE handler.
    float orient[9]{1, 0, 0,
                    0, 1, 0,
                    0, 0, 1};
    float dist{3.0f};
    float centre[3]{0, 0, 0};
    float panX{0}, panY{0};              // in world units, along the camera plane

    // --- bounds -----------------------------------------------------------
    // Everything about the camera is derived from these rather than from a
    // constant: Grim Dawn meshes run from a 0.2 unit gem to a 60 unit
    // building, and one fixed distance cannot frame both.
    float bbMin[3]{0, 0, 0}, bbMax[3]{0, 0, 0};
    float bbSize[3]{0, 0, 0};
    float radius{1.0f};                  // bounding sphere about `centre`
    float fitDist{3.0f};                 // where that sphere just fills the view
    float minDist{0.1f}, maxDist{1000.0f};
    bool boundsFromFile{false};          // section 10, vs measured from vertices

    // --- model transform, which is *not* the camera -----------------------
    // Camera zoom changes `dist` and leaves the model alone; model scale
    // changes the geometry's size in world units. 100% means modelScale == 1,
    // the mesh's own units, not some camera distance.
    // Held in a GizmoTransform so the manipulator and the renderer read the
    // same numbers rather than each keeping a copy.
    GizmoTransform xform;

    // --- the manipulator --------------------------------------------------
    Gizmo gizmo;
    std::string gizmoError;
    GizmoMode gizmoMode{GizmoMode::None};
    GizmoSpace gizmoSpace{GizmoSpace::Local};
    int gizmoHot{-1}, gizmoDrag{-1};
    POINT gizmoLast{};

    // The last frame's camera, kept so picking and dragging work against
    // exactly what was drawn rather than against a matrix rebuilt from stale
    // state.
    float lastViewProj[16]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float lastCamFwd[3]{0, 0, 1};
    int lastVpW{1}, lastVpH{1};

    // --- statistics, for the inspector ------------------------------------
    std::size_t vertexCount{0}, indexCount{0}, triangleCount{0};
    std::size_t faceSetCount{0}, materialCount{0}, boneCount{0};
    bool dragging{false};
    bool rolling{false};                 // right button, or shift
    bool panning{false};                 // middle button
    POINT dragLast{};
    // --- render layers -----------------------------------------------------
    // Composable, not exclusive. They draw in this order and each overwrites
    // what it covers, so leaving the fallback on underneath a game shader is
    // useful rather than wasteful: where the game shader fails to bind, or a
    // pass writes nothing, the fallback shows through and says so.
    bool showMesh{false};        // solid, untextured -- geometry only
    bool showTextured{true};     // built-in shader with the material's textures
    bool showGame{false};        // the shader the material names
    bool showWire{false};        // wireframe overlay
    ID3D11RasterizerState* rasterWire{nullptr};

    // The game shader set, kept *alongside* the fallback rather than instead
    // of it, so both layers can be drawn in one frame.
    ID3D11VertexShader* gameVs{nullptr};
    ID3D11PixelShader* gamePs{nullptr};
    ID3D11InputLayout* gameLayout{nullptr};

    // The fallback's own b0: matrix plus light direction. It used to share the
    // game shader's vsCbs vector, which only worked while exactly one of the
    // two was ever built.
    ID3D11Buffer* fbCb{nullptr};
    std::vector<std::uint8_t> fbCbData;

    // Which style and pass the game layer runs. Resolved through the style
    // table, not by taking the first vertex/pixel pair.
    std::size_t styleIndex{static_cast<std::size_t>(-1)};
    std::size_t passIndex{0};
    std::string styleName;
    // Index into pack.d3d11 of the pixel program the style selected. The draw
    // loop needs its reflection to place textures, and the blob itself is a
    // span into sshBytes, so an index is the safe thing to keep.
    std::size_t gamePsBlob{static_cast<std::size_t>(-1)};

    bool wireframe{false};
    // Default to the built-in shader: the game shaders bind cleanly but a
    // .ssh holds ~30 DXBC blobs (one per pass/style) and picking the right one
    // needs the technique table in the DirectX11 block header, which is not
    // decoded yet. View > Use game shaders (F8) opts into the game path.
    bool forceFallback{true};
};

MeshState* state_of(HWND h)
{
    return reinterpret_cast<MeshState*>(::GetWindowLongPtrW(h, GWLP_USERDATA));
}

// The camera exactly as the last frame drew it. Picking and dragging both work
// against this rather than against a matrix rebuilt from current state, so a
// handle grabbed at the pixel it was drawn at stays grabbed.
GizmoView gizmo_view(const MeshState& st)
{
    GizmoView gv{};
    std::memcpy(gv.viewProj, st.lastViewProj, sizeof gv.viewProj);
    gv.width = st.lastVpW;
    gv.height = st.lastVpH;
    std::memcpy(gv.cameraForward, st.lastCamFwd, sizeof gv.cameraForward);
    return gv;
}

// Handle length in world units, tracking the camera distance so the gizmo
// keeps a constant apparent size however far out the view is.
float gizmo_length(const MeshState& st) { return st.dist * 0.18f; }

// The vertex we actually upload; matches the semantics the game shaders ask for.
struct GpuVertex {
    float pos[3];
    float normal[3];
    float uv[2];
    float tangent[3];
    float binormal[3];
    // The skinning attributes. The built-in shader ignores them, but the game
    // shaders for creatures and armour declare BLENDINDICES and BLENDWEIGHT,
    // and without them in the vertex the input layout cannot be built -- which
    // is what sent every skinned mesh to the fallback.
    std::uint8_t bones[4];
    float weights[4];
};

// ---------------------------------------------------------------------------
// device / swapchain
// ---------------------------------------------------------------------------

bool create_device(HWND hwnd, MeshState& st)
{
    RECT rc{};
    ::GetClientRect(hwnd, &rc);
    const UINT w = std::max<UINT>(1, rc.right);
    const UINT h = std::max<UINT>(1, rc.bottom);

    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 1;
    sd.BufferDesc.Width = w;
    sd.BufferDesc.Height = h;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator = 60;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    const D3D_FEATURE_LEVEL want[]{D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
                                   D3D_FEATURE_LEVEL_10_0};
    D3D_FEATURE_LEVEL got{};
    HRESULT hr = ::D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, want, ARRAYSIZE(want),
        D3D11_SDK_VERSION, &sd, &st.swap, &st.dev, &got, &st.ctx);
    if (FAILED(hr)) {
        hr = ::D3D11CreateDeviceAndSwapChain(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, want, ARRAYSIZE(want),
            D3D11_SDK_VERSION, &sd, &st.swap, &st.dev, &got, &st.ctx);
    }
    if (FAILED(hr)) return false;

    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;          // shipped meshes mix winding
    rd.DepthClipEnable = TRUE;
    st.dev->CreateRasterizerState(&rd, &st.raster);
    // The wireframe overlay's own state. Depth bias pulls the lines a hair
    // toward the camera so they do not z-fight the surface they trace.
    rd.FillMode = D3D11_FILL_WIREFRAME;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthBias = -600;
    rd.SlopeScaledDepthBias = -1.0f;
    st.dev->CreateRasterizerState(&rd, &st.rasterWire);
    rd.FillMode = D3D11_FILL_SOLID;

    D3D11_DEPTH_STENCIL_DESC dd{};
    dd.DepthEnable = TRUE;
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    dd.DepthFunc = D3D11_COMPARISON_LESS;
    st.dev->CreateDepthStencilState(&dd, &st.depthState);

    // Blended and additive surfaces test depth but do not write it, so a
    // translucent sheet does not occlude what is behind it.
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    st.dev->CreateDepthStencilState(&dd, &st.depthReadOnly);

    D3D11_BLEND_DESC bl{};
    bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    st.dev->CreateBlendState(&bl, &st.blendOpaque);

    bl.RenderTarget[0].BlendEnable = TRUE;
    bl.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
    bl.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    bl.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    st.dev->CreateBlendState(&bl, &st.blendAlpha);

    bl.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
    bl.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
    st.dev->CreateBlendState(&bl, &st.blendAdd);

    D3D11_BUFFER_DESC mb{};
    mb.ByteWidth = 16 * 2;                  // two float4s
    mb.Usage = D3D11_USAGE_DYNAMIC;
    mb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    mb.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    st.dev->CreateBuffer(&mb, nullptr, &st.materialCb);

    D3D11_SAMPLER_DESC sm{};
    sm.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sm.AddressU = sm.AddressV = sm.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    sm.MaxLOD = D3D11_FLOAT32_MAX;
    st.dev->CreateSamplerState(&sm, &st.sampler);

    {
        const std::uint32_t white = 0xFFFFFFFFu;
        D3D11_TEXTURE2D_DESC td{};
        td.Width = td.Height = 1;
        td.MipLevels = td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_IMMUTABLE;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA sr{};
        sr.pSysMem = &white;
        sr.SysMemPitch = 4;
        ID3D11Texture2D* tex = nullptr;
        if (SUCCEEDED(st.dev->CreateTexture2D(&td, &sr, &tex))) {
            st.dev->CreateShaderResourceView(tex, nullptr, &st.whiteSrv);
            tex->Release();
        }
    }
    return true;
}

void release_targets(MeshState& st)
{
    safe_release(st.rtv);
    safe_release(st.dsv);
    safe_release(st.depth);
}

bool create_targets(HWND hwnd, MeshState& st)
{
    if (!st.dev || !st.swap) return false;
    release_targets(st);

    RECT rc{};
    ::GetClientRect(hwnd, &rc);
    const UINT w = std::max<UINT>(1, rc.right);
    const UINT h = std::max<UINT>(1, rc.bottom);

    ID3D11Texture2D* back = nullptr;
    if (FAILED(st.swap->GetBuffer(0, __uuidof(ID3D11Texture2D),
                                  reinterpret_cast<void**>(&back)))) return false;
    st.dev->CreateRenderTargetView(back, nullptr, &st.rtv);
    back->Release();

    D3D11_TEXTURE2D_DESC td{};
    td.Width = w;
    td.Height = h;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    if (SUCCEEDED(st.dev->CreateTexture2D(&td, nullptr, &st.depth)))
        st.dev->CreateDepthStencilView(st.depth, nullptr, &st.dsv);
    return st.rtv != nullptr;
}

// ---------------------------------------------------------------------------
// shaders
// ---------------------------------------------------------------------------

// Built-in fallback, compiled at runtime through d3dcompiler_47.dll (present on
// Windows 10). Used only when a game shader cannot be bound.
// The material slots follow the names the shipped materials actually use --
// baseTexture, bumpTexture, specTexture, glowTexture, measured over all 10,977
// of them (tools/mattest.cpp). Binding only the first is why a bumped surface
// used to read flat and a glowing one dark.
const char kFallbackHlsl[] = R"(
cbuffer Cb : register(b0) {
    row_major float4x4 worldViewProj;
    float4 lightDir;
};
cbuffer Material : register(b1) {
    // x: has bump, y: has spec, z: has glow, w: alpha cutoff (0 = no test)
    float4 slots;
    float4 tint;
};
struct VIn  { float3 pos : POSITION; float3 nrm : NORMAL; float2 uv : TEXCOORD0;
              float3 tan : TANGENT;  float3 bin : BINORMAL; };
struct VOut { float4 pos : SV_POSITION; float3 nrm : NORMAL; float2 uv : TEXCOORD0;
              float3 tan : TANGENT;  float3 bin : BINORMAL; };
Texture2D    baseTex : register(t0);
Texture2D    bumpTex : register(t1);
Texture2D    specTex : register(t2);
Texture2D    glowTex : register(t3);
SamplerState samp    : register(s0);

VOut VSMain(VIn i) {
    VOut o;
    o.pos = mul(float4(i.pos, 1.0), worldViewProj);
    o.nrm = i.nrm;
    o.uv  = i.uv;
    o.tan = i.tan;
    o.bin = i.bin;
    return o;
}
float4 PSMain(VOut i) : SV_TARGET {
    float4 base = baseTex.Sample(samp, i.uv);
    if (slots.w > 0.0 && base.a < slots.w) discard;

    float3 n = normalize(i.nrm);
    if (slots.x > 0.5) {
        // Tangent space normal map. The mesh carries TANGENT and the binormal
        // is rebuilt on upload, so the basis is always complete.
        float3 t = normalize(i.tan);
        float3 b = normalize(i.bin);
        float3 m = bumpTex.Sample(samp, i.uv).xyz * 2.0 - 1.0;
        n = normalize(t * m.x + b * m.y + n * m.z);
    }

    float3 l = normalize(lightDir.xyz);
    float  d = saturate(dot(n, -l)) * 0.78 + 0.22;

    float3 c = base.rgb;
    if (dot(c, c) <= 0.0) c = float3(0.75, 0.75, 0.78);
    c *= d;

    if (slots.y > 0.5) {
        // Cheap Blinn term, viewed from straight on -- enough to tell a metal
        // surface from a cloth one without pretending to be the game's model.
        float3 h = normalize(-l + float3(0, 0, -1));
        float  s = pow(saturate(dot(n, h)), 24.0);
        c += specTex.Sample(samp, i.uv).rgb * s;
    }
    if (slots.z > 0.5) c += glowTex.Sample(samp, i.uv).rgb;

    return float4(c * tint.rgb, base.a * tint.a);
}
)";

using PFN_D3DCOMPILE = HRESULT(WINAPI*)(LPCVOID, SIZE_T, LPCSTR, const void*, void*,
                                        LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);

bool compile_fallback(MeshState& st, std::string& why)
{
    static HMODULE lib = ::LoadLibraryW(L"d3dcompiler_47.dll");
    if (!lib) lib = ::LoadLibraryW(L"d3dcompiler_46.dll");
    if (!lib) { why = "d3dcompiler is not available"; return false; }

    auto compile = reinterpret_cast<PFN_D3DCOMPILE>(
        reinterpret_cast<void*>(::GetProcAddress(lib, "D3DCompile")));
    if (!compile) { why = "D3DCompile export missing"; return false; }

    ID3DBlob* vsb = nullptr;
    ID3DBlob* psb = nullptr;
    ID3DBlob* err = nullptr;

    if (FAILED(compile(kFallbackHlsl, sizeof(kFallbackHlsl) - 1, "fallback", nullptr,
                       nullptr, "VSMain", "vs_4_0", 0, 0, &vsb, &err))) {
        why = "fallback vertex shader failed to compile";
        safe_release(err);
        return false;
    }
    safe_release(err);
    if (FAILED(compile(kFallbackHlsl, sizeof(kFallbackHlsl) - 1, "fallback", nullptr,
                       nullptr, "PSMain", "ps_4_0", 0, 0, &psb, &err))) {
        why = "fallback pixel shader failed to compile";
        safe_release(err);
        safe_release(vsb);
        return false;
    }
    safe_release(err);

    bool ok = SUCCEEDED(st.dev->CreateVertexShader(vsb->GetBufferPointer(),
                                                   vsb->GetBufferSize(), nullptr, &st.vs)) &&
              SUCCEEDED(st.dev->CreatePixelShader(psb->GetBufferPointer(),
                                                  psb->GetBufferSize(), nullptr, &st.ps));

    if (ok) {
        const D3D11_INPUT_ELEMENT_DESC ie[]{
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TANGENT",  0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 32, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"BINORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 44, D3D11_INPUT_PER_VERTEX_DATA, 0},
        };
        ok = SUCCEEDED(st.dev->CreateInputLayout(ie, ARRAYSIZE(ie), vsb->GetBufferPointer(),
                                                 vsb->GetBufferSize(), &st.layout));
    }
    if (ok) {
        // one 80 byte constant buffer: matrix + light direction
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = 80;
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        safe_release(st.fbCb);
        if (SUCCEEDED(st.dev->CreateBuffer(&bd, nullptr, &st.fbCb))) {
            st.fbCbData.assign(80, 0);
        } else {
            ok = false;
        }
    }

    safe_release(vsb);
    safe_release(psb);
    if (!ok) why = "device rejected the fallback shader";
    return ok;
}

DXGI_FORMAT format_for(const SignatureElement& e)
{
    // Count the components the shader actually reads.
    int n = 0;
    for (int i = 0; i < 4; ++i)
        if (e.mask & (1u << i)) ++n;
    if (n == 0) n = 4;
    switch (n) {
        case 1: return DXGI_FORMAT_R32_FLOAT;
        case 2: return DXGI_FORMAT_R32G32_FLOAT;
        case 3: return DXGI_FORMAT_R32G32B32_FLOAT;
        default: return DXGI_FORMAT_R32G32B32A32_FLOAT;
    }
}

// Maps a shader input semantic onto our fixed GpuVertex. Returns false when the
// mesh cannot supply it, which sends us to the fallback shader.
bool offset_for_semantic(const std::string& sem, UINT& off)
{
    if (sem == "POSITION") { off = offsetof(GpuVertex, pos); return true; }
    if (sem == "NORMAL")   { off = offsetof(GpuVertex, normal); return true; }
    if (sem == "TEXCOORD") { off = offsetof(GpuVertex, uv); return true; }
    if (sem == "TANGENT")  { off = offsetof(GpuVertex, tangent); return true; }
    if (sem == "BINORMAL") { off = offsetof(GpuVertex, binormal); return true; }
    if (sem == "BLENDINDICES") { off = offsetof(GpuVertex, bones); return true; }
    if (sem == "BLENDWEIGHT") { off = offsetof(GpuVertex, weights); return true; }
    return false;
}

// BLENDINDICES is four bytes in the vertex but a uint4 in the shader -- a legal
// pairing, but not one the input signature's component type would tell us. So
// it is named here rather than derived.
bool format_override(const std::string& sem, DXGI_FORMAT& fmt)
{
    if (sem == "BLENDINDICES") { fmt = DXGI_FORMAT_R8G8B8A8_UINT; return true; }
    if (sem == "BLENDWEIGHT") { fmt = DXGI_FORMAT_R32G32B32A32_FLOAT; return true; }
    return false;
}

bool build_game_shader(MeshState& st, std::string& why)
{
    // Which programs a style runs is now read out of the style table rather
    // than guessed at: a pass state of kind 1 is the vertex program and kind 2
    // the pixel program, resolved through the parameter table into the pool.
    // The old heuristic -- the first adjacent vertex/pixel pair in block order
    // -- is kept only for a block whose style table did not parse.
    const ShaderBlob* vs = nullptr;
    const ShaderBlob* ps = nullptr;
    st.styleIndex = static_cast<std::size_t>(-1);
    st.passIndex = 0;
    st.styleName.clear();

    if (!st.pack.styles.empty()) {
        const std::size_t si = st.pack.preferred_style();
        std::size_t vb = 0, pb = 0;
        if (si != static_cast<std::size_t>(-1) && st.pack.style_programs(si, 0, vb, pb)) {
            st.styleIndex = si;
            st.styleName = st.pack.styles[si].name;
            if (vb < st.pack.d3d11.size()) vs = &st.pack.d3d11[vb];
            if (pb < st.pack.d3d11.size()) { ps = &st.pack.d3d11[pb]; st.gamePsBlob = pb; }
        }
    }
    if (!vs || !ps) {
        std::size_t vi = 0, pi = 0;
        if (st.pack.main_pass(vi, pi)) {
            vs = &st.pack.d3d11[st.pack.programs[vi].blob];
            ps = &st.pack.d3d11[st.pack.programs[pi].blob];
        } else {
            vs = st.pack.first(ShaderKind::Vertex);
            ps = st.pack.first(ShaderKind::Pixel);
        }
    }
    if (!vs || !ps) { why = "no vs/ps pair in the DirectX11 profile"; return false; }
    // Eight shipped shaders carry a legacy D3D9 token stream where a pixel
    // program should be. D3D11 cannot consume one, so say so rather than let
    // CreatePixelShader fail with nothing to explain it.
    if (!vs->container || !ps->container) {
        why = "the style's program is a legacy D3D9 token stream, not DXBC";
        return false;
    }

    std::vector<D3D11_INPUT_ELEMENT_DESC> elems;
    std::vector<std::string> keep;                 // stable storage for names
    keep.reserve(vs->inputs.size());
    for (const SignatureElement& e : vs->inputs) {
        UINT off = 0;
        if (!offset_for_semantic(e.semantic, off)) {
            why = std::format("shader wants {}{} which this mesh has no data for",
                              e.semantic, e.index);
            return false;
        }
        keep.push_back(e.semantic);
        D3D11_INPUT_ELEMENT_DESC d{};
        d.SemanticName = keep.back().c_str();
        d.SemanticIndex = e.index;
        DXGI_FORMAT fmt = format_for(e);
        format_override(e.semantic, fmt);
        d.Format = fmt;
        d.InputSlot = 0;
        d.AlignedByteOffset = off;
        d.InputSlotClass = D3D11_INPUT_PER_VERTEX_DATA;
        elems.push_back(d);
    }
    if (elems.empty()) { why = "vertex shader declares no inputs"; return false; }

    if (FAILED(st.dev->CreateVertexShader(vs->bytecode.data(), vs->bytecode.size(),
                                          nullptr, &st.gameVs))) {
        why = "device rejected the game vertex shader";
        return false;
    }
    if (FAILED(st.dev->CreatePixelShader(ps->bytecode.data(), ps->bytecode.size(),
                                         nullptr, &st.gamePs))) {
        why = "device rejected the game pixel shader";
        return false;
    }
    if (FAILED(st.dev->CreateInputLayout(elems.data(), UINT(elems.size()),
                                         vs->bytecode.data(), vs->bytecode.size(),
                                         &st.gameLayout))) {
        why = "input layout does not satisfy the game vertex shader";
        return false;
    }

    // A cbuffer's register is not its position in the reflection's cbuffer
    // list. It is in the resource binding table, as the type 0 entry with the
    // same name -- and the shipped shaders genuinely need the distinction:
    // standardskinned's dLightDiffuse pixel shader declares exactly two
    // buffers, hurtmeplenty and nightmare, at b1 and b3. Binding them at b0
    // and b1 leaves every constant the shader actually reads at zero, which
    // includes diffuseColor, which is why the model drew black.
    auto make_cbs = [&](const ShaderBlob& b, std::vector<ID3D11Buffer*>& out,
                        std::vector<std::vector<std::uint8_t>>& data,
                        ID3D11Buffer** bind) {
        for (const CBufferInfo& cb : b.cbuffers) {
            const UINT sz = (cb.size + 15) & ~15u;   // 16 byte multiple
            D3D11_BUFFER_DESC bd{};
            bd.ByteWidth = std::max<UINT>(16, sz);
            bd.Usage = D3D11_USAGE_DEFAULT;
            bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            ID3D11Buffer* buf = nullptr;
            st.dev->CreateBuffer(&bd, nullptr, &buf);
            out.push_back(buf);
            data.emplace_back(bd.ByteWidth, 0);      // zero is a safe default

            // Fall back to the list position only when the binding table says
            // nothing, which for a DXBC container it always does.
            UINT slot = UINT(out.size() - 1);
            for (const BoundResource& r : b.resources)
                if (r.type == 0 && r.name == cb.name) { slot = r.slot; break; }
            if (buf && slot < kMaxCbSlots) bind[slot] = buf;
        }
    };
    make_cbs(*vs, st.vsCbs, st.vsCbData, st.vsCbBind);
    make_cbs(*ps, st.psCbs, st.psCbData, st.psCbBind);

    st.usingGameShader = true;
    return true;
}

// Writes a value into a constant buffer by reflected variable name.
void set_const(const ShaderBlob& blob,
               std::vector<std::vector<std::uint8_t>>& data,
               std::string_view name, const void* src, std::size_t bytes)
{
    for (std::size_t i = 0; i < blob.cbuffers.size() && i < data.size(); ++i) {
        const CBufferVar* v = blob.cbuffers[i].find(name);
        if (!v) continue;
        if (v->offset + bytes > data[i].size()) continue;
        std::memcpy(data[i].data() + v->offset, src, bytes);
        return;
    }
}

// Fills a whole declared variable by repeating `pattern`. Bone palettes are
// arrays -- standardskinned declares 1296 bytes of boneMatrix, which is 27
// float4x3 -- and writing one matrix into the first 48 bytes leaves the other
// 26 as zero, which collapses every vertex weighted to them onto the origin.
void set_const_repeat(const ShaderBlob& blob,
                      std::vector<std::vector<std::uint8_t>>& data,
                      std::string_view name, const void* pattern, std::size_t bytes)
{
    if (bytes == 0) return;
    for (std::size_t i = 0; i < blob.cbuffers.size() && i < data.size(); ++i) {
        const CBufferVar* v = blob.cbuffers[i].find(name);
        if (!v) continue;
        const std::size_t end = std::min<std::size_t>(v->offset + v->size, data[i].size());
        for (std::size_t o = v->offset; o + bytes <= end; o += bytes)
            std::memcpy(data[i].data() + o, pattern, bytes);
        return;
    }
}

// The game's shaders declare their matrices column_major, so an affine
// transform reaches them as three float4 columns. This is that identity -- the
// bind pose, which is what a viewer with no animation applied should show.
constexpr float kIdentity4x3[12]{1, 0, 0, 0,
                                 0, 1, 0, 0,
                                 0, 0, 1, 0};

// Maps the material's four texture slots onto whatever registers the game
// pixel shader actually declares, by name. Binding t0..t3 blind happens to be
// right for the built-in shader because it was written to match; for a game
// shader it is right only by accident.
void bind_game_textures(MeshState& st, const ShaderBlob* ps, const GpuBatch& b)
{
    ID3D11ShaderResourceView* srv[16]{};
    if (ps) {
        for (const BoundResource& r : ps->resources) {
            if (r.type != 2 || r.slot >= 16) continue;          // 2 = texture
            // The shipped shaders name their textures *Sampler, not *Texture
            // -- the parameter table uses one set of names and the HLSL the
            // other. Both are accepted rather than assuming either.
            int which = -1;
            if (r.name == "baseTexture" || r.name == "baseSampler") which = 0;
            else if (r.name == "bumpTexture" || r.name == "bumpSampler") which = 1;
            else if (r.name == "specTexture" || r.name == "specSampler") which = 2;
            else if (r.name == "glowTexture" || r.name == "glowSampler") which = 3;
            if (which >= 0) { srv[r.slot] = b.srv[which]; continue; }
            // Anything the material cannot supply reads white rather than
            // black, so a lookup the viewer has no data for is a no-op
            // instead of a multiply by zero.
            srv[r.slot] = st.whiteSrv;
        }
    }
    st.ctx->PSSetShaderResources(0, 16, srv);
}

// ---------------------------------------------------------------------------
// geometry upload
// ---------------------------------------------------------------------------

ID3D11ShaderResourceView* make_srv(MeshState& st, const Image& img)
{
    if (!img.valid()) return nullptr;

    // Image is 0xAARRGGBB; DXGI_FORMAT_B8G8R8A8_UNORM reads exactly that
    // byte order on little-endian, so no channel shuffle is needed.
    D3D11_TEXTURE2D_DESC td{};
    td.Width = UINT(img.width);
    td.Height = UINT(img.height);
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA sr{};
    sr.pSysMem = img.pixels.data();
    sr.SysMemPitch = UINT(img.width) * 4;

    ID3D11Texture2D* tex = nullptr;
    if (FAILED(st.dev->CreateTexture2D(&td, &sr, &tex))) return nullptr;
    ID3D11ShaderResourceView* srv = nullptr;
    st.dev->CreateShaderResourceView(tex, nullptr, &srv);
    tex->Release();
    return srv;
}

// The shader a material names is the game's own statement of what the surface
// is. 82 distinct shaders appear across the shipped meshes and they are named
// systematically -- standardstatic, standardskinned, effects/foliage,
// standardblendedstatic, distortadditivestatic -- so the name is enough to pick
// the blend mode without decoding the shader's own state block.
SurfaceMode surface_mode(std::string_view shaderPath)
{
    std::string s(shaderPath);
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));

    if (s.find("additive") != std::string::npos ||
        s.find("distort") != std::string::npos)
        return SurfaceMode::Additive;
    if (s.find("foliage") != std::string::npos ||
        s.find("bonefade") != std::string::npos)
        return SurfaceMode::AlphaTest;
    if (s.find("blended") != std::string::npos ||
        s.find("transparen") != std::string::npos ||
        s.find("water") != std::string::npos)
        return SurfaceMode::Blend;
    return SurfaceMode::Opaque;
}

// ---------------------------------------------------------------------------
// bounds
//
// Section 10 of a .msh declares a bounding box, but 14 of the shipped meshes
// declare no geometry at all and some declare a box that does not contain their
// vertices, so the vertices are measured and the declared box is only used when
// there are none. Everything the camera does hangs off what comes out of here.
// ---------------------------------------------------------------------------

void compute_bounds(MeshState& st, const Mesh& m)
{
    st.vertexCount = m.vertices.size();
    st.indexCount = m.indices.size();
    st.triangleCount = m.indices.size() / 3;
    st.faceSetCount = m.faceSets.size();
    st.materialCount = m.materials.size();
    st.boneCount = m.bones.size();

    bool have = false;
    float lo[3]{0, 0, 0}, hi[3]{0, 0, 0};

    for (const MeshVertex& v : m.vertices) {
        const float p[3]{v.px, v.py, v.pz};
        for (int i = 0; i < 3; ++i) {
            if (!have) { lo[i] = hi[i] = p[i]; }
            else { lo[i] = std::min(lo[i], p[i]); hi[i] = std::max(hi[i], p[i]); }
        }
        have = true;
    }
    st.boundsFromFile = false;
    if (!have) {
        // No vertices: fall back to the declared box so a bone-only proxy
        // still frames sensibly instead of collapsing to a point.
        for (int i = 0; i < 3; ++i) {
            lo[i] = m.bboxMin[std::size_t(i)];
            hi[i] = m.bboxMax[std::size_t(i)];
        }
        st.boundsFromFile = true;
    }

    float r2 = 0;
    for (int i = 0; i < 3; ++i) {
        st.bbMin[i] = lo[i];
        st.bbMax[i] = hi[i];
        st.bbSize[i] = hi[i] - lo[i];
        st.centre[i] = (lo[i] + hi[i]) * 0.5f;
        const float half = st.bbSize[i] * 0.5f;
        r2 += half * half;
    }
    // The sphere that contains the box, which is what the fit and the zoom
    // limits are expressed in.
    st.radius = std::max(1e-4f, std::sqrt(r2));

    // The vertical field of view is 1 radian (see perspective()), so a sphere
    // of radius r exactly fills the frame at r / sin(fov/2). The margin leaves
    // a little air, and the horizontal direction is handled by the caller,
    // which knows the aspect.
    st.fitDist = st.radius / std::sin(0.5f) * 1.15f;

    // Derived from the model, not a constant: close enough to sit just outside
    // the bounding sphere -- so the camera cannot end up inside the geometry --
    // and far enough out to see a building whole.
    st.minDist = st.radius * 1.02f;
    st.maxDist = st.radius * 400.0f;

    st.dist = std::clamp(st.fitDist, st.minDist, st.maxDist);
    st.panX = st.panY = 0;
    st.xform = GizmoTransform{};
}

// The fit distance for the viewport's actual shape. A wide window is limited by
// the vertical field of view, a tall one by the horizontal, so fit against
// whichever is tighter.
float fit_distance(const MeshState& st, float aspect)
{
    constexpr float kFovY = 1.0f;
    const float halfV = kFovY * 0.5f;
    const float halfH = std::atan(std::tan(halfV) * std::max(0.05f, aspect));
    const float half = std::min(halfV, halfH);
    const float r = st.radius * std::max(0.001f, std::max({st.xform.scale[0],
                                                           st.xform.scale[1],
                                                           st.xform.scale[2]}));
    return r / std::max(0.05f, std::sin(half)) * 1.15f;
}

void upload_geometry(MeshState& st, const AssetResolver& resolve)
{
    const Mesh& m = st.mesh;

    std::vector<GpuVertex> verts(m.vertices.size());
    for (std::size_t i = 0; i < m.vertices.size(); ++i) {
        const MeshVertex& s = m.vertices[i];
        GpuVertex& d = verts[i];
        d.pos[0] = s.px; d.pos[1] = s.py; d.pos[2] = s.pz;
        d.normal[0] = s.nx; d.normal[1] = s.ny; d.normal[2] = s.nz;
        d.uv[0] = s.u; d.uv[1] = s.v;
        d.tangent[0] = s.tx; d.tangent[1] = s.ty; d.tangent[2] = s.tz;
        // binormal = normal x tangent; the file stores one but we recompute so
        // the buffer stays a fixed shape regardless of the source layout
        d.binormal[0] = s.ny * s.tz - s.nz * s.ty;
        d.binormal[1] = s.nz * s.tx - s.nx * s.tz;
        d.binormal[2] = s.nx * s.ty - s.ny * s.tx;
        for (int k = 0; k < 4; ++k) {
            d.bones[k] = s.bones[std::size_t(k)];
            d.weights[k] = s.weights[std::size_t(k)];
        }
    }

    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = UINT(verts.size() * sizeof(GpuVertex));
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA sd{};
    sd.pSysMem = verts.data();
    st.dev->CreateBuffer(&bd, &sd, &st.vb);

    D3D11_BUFFER_DESC ibd{};
    ibd.ByteWidth = UINT(m.indices.size() * 2);
    ibd.Usage = D3D11_USAGE_IMMUTABLE;
    ibd.BindFlags = D3D11_BIND_INDEX_BUFFER;
    D3D11_SUBRESOURCE_DATA isd{};
    isd.pSysMem = m.indices.data();
    st.dev->CreateBuffer(&ibd, &isd, &st.ib);

    // One texture set per face set, resolved through the archive namespace.
    // Textures are cached by path because a mesh's face sets often share them.
    std::map<std::string, ID3D11ShaderResourceView*> cache;
    auto texture_for = [&](const std::string& path) -> ID3D11ShaderResourceView* {
        if (path.empty() || !resolve) return nullptr;
        auto it = cache.find(path);
        if (it == cache.end()) {
            ID3D11ShaderResourceView* srv = nullptr;
            const auto bytes = resolve(path);
            if (!bytes.empty()) {
                std::string err;
                srv = make_srv(st, decode_texture(bytes, err));
            }
            if (srv) st.srvs.push_back(srv);
            it = cache.emplace(path, srv).first;
        }
        return it->second;
    };

    for (const FaceSet& fs : m.faceSets) {
        GpuBatch b;
        b.startIndex = fs.startTriangle * 3;
        b.indexCount = fs.triangleCount * 3;

        if (fs.material < m.materials.size()) {
            const Material& mat = m.materials[fs.material];
            b.material = mat.shaderPath;
            b.mode = surface_mode(mat.shaderPath);

            static constexpr const char* kSlots[4]{"baseTexture", "bumpTexture",
                                                   "specTexture", "glowTexture"};
            for (int s = 0; s < 4; ++s)
                if (const std::string* p = mat.texture(kSlots[s])) {
                    ++b.wanted;
                    b.srv[s] = texture_for(*p);
                }
        }
        st.batches.push_back(b);
    }

    compute_bounds(st, m);
}

void destroy_scene(MeshState& st)
{
    safe_release(st.vb);
    safe_release(st.ib);
    for (auto* s : st.srvs) safe_release(s);
    st.srvs.clear();
    st.batches.clear();
    // Both sets: the built-in fallback and the game shader are held at the
    // same time now, so both have to go.
    safe_release(st.vs);
    safe_release(st.ps);
    safe_release(st.layout);
    safe_release(st.gameVs);
    safe_release(st.gamePs);
    safe_release(st.gameLayout);
    safe_release(st.fbCb);
    st.fbCbData.clear();
    for (auto* b : st.vsCbs) safe_release(b);
    for (auto* b : st.psCbs) safe_release(b);
    st.vsCbs.clear();
    st.psCbs.clear();
    st.vsCbData.clear();
    st.psCbData.clear();
    std::memset(st.vsCbBind, 0, sizeof st.vsCbBind);
    std::memset(st.psCbBind, 0, sizeof st.psCbBind);
    st.pack = ShaderPack{};
    st.sshBytes.clear();
    st.usingGameShader = false;
}

// ---------------------------------------------------------------------------
// render
// ---------------------------------------------------------------------------

void render(HWND hwnd, MeshState& st)
{
    if (!st.ctx || !st.rtv) return;

    RECT rc{};
    ::GetClientRect(hwnd, &rc);
    const float aspect = float(std::max<LONG>(1, rc.right)) / float(std::max<LONG>(1, rc.bottom));

    const float clear[4]{0.11f, 0.11f, 0.13f, 1.0f};
    st.ctx->OMSetRenderTargets(1, &st.rtv, st.dsv);
    st.ctx->ClearRenderTargetView(st.rtv, clear);
    if (st.dsv) st.ctx->ClearDepthStencilView(st.dsv, D3D11_CLEAR_DEPTH, 1.0f, 0);

    D3D11_VIEWPORT vp{};
    vp.Width = float(std::max<LONG>(1, rc.right));
    vp.Height = float(std::max<LONG>(1, rc.bottom));
    vp.MaxDepth = 1.0f;
    st.ctx->RSSetViewports(1, &vp);

    if (st.vb && ((st.vs && st.ps && st.layout) ||
                  (st.gameVs && st.gamePs && st.gameLayout))) {
        // The world matrix already recentres the mesh on the origin, so the
        // camera must orbit the origin too -- aiming it at the bbox centre as
        // well would double-apply the offset and push the mesh out of frame.
        // The camera basis holds the orientation; the eye sits along its back
        // axis and the up vector is its own up column, so any orientation is
        // reachable and none of them degenerate.
        const float right[3]{st.orient[0], st.orient[3], st.orient[6]};
        const float up[3]{st.orient[1], st.orient[4], st.orient[7]};
        const float fwd[3]{st.orient[2], st.orient[5], st.orient[8]};

        const float focus[3]{right[0] * st.panX + up[0] * st.panY,
                             right[1] * st.panX + up[1] * st.panY,
                             right[2] * st.panX + up[2] * st.panY};
        // The eye sits behind the focus along the camera's own forward axis.
        //
        // This line is the vertical-drag fix. It used to read
        //     eye = focus + column2 * dist
        // treating column 2 as a backward axis. look_at() then computed the
        // view's right axis as cross(up, focus - eye) = -column0: the screen's
        // right was the negation of the basis's own right, while the screen's
        // up was the basis's up unchanged. So the two axes had opposite signs
        // relative to the basis every input was expressed in. The horizontal
        // sign conventions had been tuned around that flip and came out
        // correct; the vertical ones had not, and came out inverted.
        //
        // Putting the eye at focus - forward * dist makes look_at()'s
        // cross(up, forward) reproduce column 0 exactly, so screen right is
        // the basis's right, screen up is its up, and both axes now agree.
        // Nothing downstream is negated to compensate -- the orbit and pan
        // expressions below are unchanged, and are correct on both axes.
        const float eye[3]{focus[0] - fwd[0] * st.dist, focus[1] - fwd[1] * st.dist,
                           focus[2] - fwd[2] * st.dist};

        // Recentre on the bounding-box centre first, so the model turns about
        // itself rather than about whatever origin the artist happened to use,
        // then apply the model transform, which is independent of the camera.
        const Mat4 world = translation(-st.centre[0], -st.centre[1], -st.centre[2]) *
                           scaling3(st.xform.scale[0], st.xform.scale[1],
                                    st.xform.scale[2]) *
                           rotation_xyz(st.xform.rotationDeg[0], st.xform.rotationDeg[1],
                                        st.xform.rotationDeg[2]) *
                           translation(st.xform.position[0], st.xform.position[1],
                                       st.xform.position[2]);
        const Mat4 view = look_at(eye, focus, up);
        // Near and far follow the bounds too. A fixed 0.01 near plane on a 60
        // unit building wastes the whole depth range and z-fights; deriving
        // both from where the geometry actually is does not.
        const float maxScale = std::max({st.xform.scale[0], st.xform.scale[1],
                                         st.xform.scale[2]});
        const float shell = std::max(0.001f, st.radius * maxScale);
        const float nearZ = std::max(0.001f, (st.dist - shell * 1.5f) * 0.5f);
        const float farZ = std::max(nearZ * 16.0f, st.dist + shell * 4.0f);
        const Mat4 proj = perspective(1.0f, aspect, nearZ, farZ);
        const Mat4 viewProj = view * proj;
        const Mat4 wvp = world * viewProj;

        // Keep what was actually drawn, so the gizmo picks against it.
        std::memcpy(st.lastViewProj, viewProj.m, sizeof st.lastViewProj);
        st.lastCamFwd[0] = fwd[0];
        st.lastCamFwd[1] = fwd[1];
        st.lastCamFwd[2] = fwd[2];
        st.lastVpW = int(std::max<LONG>(1, rc.right));
        st.lastVpH = int(std::max<LONG>(1, rc.bottom));

        float lightDir[4]{-0.45f, -0.72f, -0.52f, 0.0f};

        if (st.usingGameShader) {
            std::size_t vpi = 0, ppi = 0;
            const ShaderBlob* vsb = st.pack.first(ShaderKind::Vertex);
            const ShaderBlob* psb = st.pack.first(ShaderKind::Pixel);
            if (st.pack.main_pass(vpi, ppi)) {
                vsb = &st.pack.d3d11[st.pack.programs[vpi].blob];
                psb = &st.pack.d3d11[st.pack.programs[ppi].blob];
            }

            // The game shaders declare their matrices column_major (no
            // row_major keyword), so row-major Mat4 values are transposed on
            // the way in. RDEF says a typical standardstatic VS reads only
            // objectToScreenMatrix, objectToWorldMatrix, cameraOrigin, time and
            // the two scroll rates -- everything else stays zero.
            const Mat4 objToScreen = transpose(wvp);
            const Mat4 objToWorld = transpose(world);
            const float zero2[2]{0.0f, 0.0f};
            const float zero3[3]{0.0f, 0.0f, 0.0f};
            const float one4[4]{1, 1, 1, 1};
            const float timeVal = 0.0f;
            // Fog pushed far enough away to be a no-op rather than a grey wash.
            const float farFog[3]{1.0e6f, 1.0e6f, 0.0f};
            const float specPow = 24.0f;
            // A neutral studio light: a cool sky above, a warm bounce below,
            // and a modest specular. None of this is the game's lighting --
            // it is what makes the material readable with no scene around it.
            const float skyAmb[3]{0.55f, 0.58f, 0.65f};
            const float groundAmb[3]{0.26f, 0.24f, 0.22f};
            const float spec3[3]{0.35f, 0.35f, 0.35f};
            const float noClip[4]{0.0f, 0.0f, 0.0f, 1.0f};
            const float nearVal = nearZ;
            const float farVal = farZ;
            const Mat4 worldToObj = transpose(translation(st.centre[0], st.centre[1],
                                                          st.centre[2]));

            auto fill = [&](const ShaderBlob* b, std::vector<std::vector<std::uint8_t>>& data) {
                if (!b) return;
                set_const(*b, data, "objectToScreenMatrix", objToScreen.m, 64);
                set_const(*b, data, "objectToWorldMatrix", objToWorld.m, 64);
                set_const(*b, data, "objectToRegionMatrix", objToWorld.m, 64);
                set_const(*b, data, "worldToScreenMatrix", objToScreen.m, 64);
                set_const(*b, data, "cameraOrigin", eye, 12);
                set_const(*b, data, "cameraDirection", eye, 12);
                set_const(*b, data, "lightDirection", lightDir, 12);
                set_const(*b, data, "time", &timeVal, 4);
                set_const(*b, data, "scrollRate", zero2, 8);
                set_const(*b, data, "bumpScrollRate", zero2, 8);
                set_const(*b, data, "transparencyValue", one4, 16);
                set_const(*b, data, "ambientColor", one4, 12);
                set_const(*b, data, "lightColor", one4, 12);
                set_const(*b, data, "opacity", one4, 4);
                set_const(*b, data, "alphaMaskFactor", one4, 16);

                // The parameter table of a shipped shader names these, and
                // leaving them zero is what made the game layer draw nothing:
                // an unset bone palette sends every skinned vertex to the
                // origin, and a zero fade factor multiplies the result away.
                set_const_repeat(*b, data, "boneMatrix", kIdentity4x3, 48);
                // 420 bytes of per-bone fade in standardskinned. Left at zero
                // it scales every bone's contribution to nothing, which is the
                // other half of why the skinned shaders drew black.
                set_const_repeat(*b, data, "boneFadeFactor", one4, 4);

                set_const(*b, data, "worldToObjectMatrix", worldToObj.m, 64);
                set_const(*b, data, "blendedGlobalFadeFactor", one4, 4);
                set_const(*b, data, "tint", one4, 16);
                set_const(*b, data, "outlineColor", one4, 16);
                set_const(*b, data, "distortion", zero2, 4);
                set_const(*b, data, "screenTextureScale", one4, 8);
                set_const(*b, data, "fogColor", zero3, 12);
                set_const(*b, data, "depthFogParams", farFog, 12);
                set_const(*b, data, "heightFogParams", farFog, 12);
                set_const(*b, data, "specularPower", &specPow, 4);

                // The surface's own colour. This one is not a nicety: every
                // lit style multiplies by diffuseColor, so leaving it zero
                // makes the model black no matter what else is right. The
                // material has no diffuse tint of its own, so white it is.
                set_const(*b, data, "diffuseColor", one4, 16);
                set_const(*b, data, "specularColor", spec3, 12);

                // The hemisphere ambient the ambient styles light entirely
                // from -- both zero is the other way to get a black model.
                set_const(*b, data, "skyAmbientColor", skyAmb, 12);
                set_const(*b, data, "groundAmbientColor", groundAmb, 12);

                // Point-light styles put the light at the camera, far enough
                // out that the distance falloff does not darken anything.
                set_const(*b, data, "lightPosition", eye, 12);
                set_const(*b, data, "lightMaxDistance", &farVal, 4);

                // A shadow term the viewer cannot compute reads as lit, and a
                // clip plane it has no opinion about must not clip.
                set_const(*b, data, "shadowBias", zero2, 4);
                set_const(*b, data, "shadowBluriness", zero2, 4);
                set_const(*b, data, "lightShadowIntensity", zero2, 4);
                set_const(*b, data, "worldToShadowMatrix", objToWorld.m, 64);
                set_const(*b, data, "clipPlane", noClip, 16);

                // The rest of what a shipped vertex shader's constant buffers
                // declare. Everything here is a viewer default, not the value
                // the game would use -- the point is a readable bind pose, and
                // a constant left at zero is not neutral, it is black.
                set_const(*b, data, "invObjectToWorldMatrix", worldToObj.m, 64);
                set_const(*b, data, "objectToCameraMatrix", objToWorld.m, 64);
                set_const(*b, data, "normalMatrix", objToWorld.m, 64);
                set_const(*b, data, "ambientIntensity", one4, 4);
                set_const(*b, data, "saturation", one4, 4);
                set_const(*b, data, "brightnessAdjustment", zero2, 4);
                set_const(*b, data, "contrastAdjustment", one4, 4);
                set_const(*b, data, "saturationAdjustment", one4, 4);
                set_const(*b, data, "iceyAlphaMultiplier", one4, 4);
                set_const(*b, data, "dissolveValue", zero2, 4);
                set_const(*b, data, "dSpecularIntensity", one4, 4);
                set_const(*b, data, "pSpecularIntensity", one4, 4);
                set_const(*b, data, "zNear", &nearVal, 4);
                set_const(*b, data, "zFar", &farVal, 4);
                set_const(*b, data, "farClipDist", &farVal, 4);
                set_const(*b, data, "rimLight", zero2, 4);
                set_const(*b, data, "normalPush", zero2, 4);
                set_const(*b, data, "fresnelAmount", zero2, 4);
                set_const(*b, data, "windStrength", zero2, 4);
                set_const(*b, data, "highlight", zero2, 4);
                set_const(*b, data, "ssaoStrength", zero2, 4);
                set_const(*b, data, "outlineThickness", zero2, 4);

            };
            fill(vsb, st.vsCbData);
            fill(psb, st.psCbData);

            for (std::size_t i = 0; i < st.vsCbs.size(); ++i)
                if (st.vsCbs[i]) st.ctx->UpdateSubresource(st.vsCbs[i], 0, nullptr,
                                                           st.vsCbData[i].data(), 0, 0);
            for (std::size_t i = 0; i < st.psCbs.size(); ++i)
                if (st.psCbs[i]) st.ctx->UpdateSubresource(st.psCbs[i], 0, nullptr,
                                                           st.psCbData[i].data(), 0, 0);
        }

        // The fallback's constants, updated whether or not the game layer is
        // also drawing -- both can be on at once.
        if (st.fbCb && st.fbCbData.size() >= 80) {
            // The fallback HLSL declares the matrix row_major and our Mat4 is
            // already row-major, so it goes across untransposed.
            std::memcpy(st.fbCbData.data(), wvp.m, 64);
            std::memcpy(st.fbCbData.data() + 64, lightDir, 16);
            st.ctx->UpdateSubresource(st.fbCb, 0, nullptr, st.fbCbData.data(), 0, 0);
        }


        const UINT stride = sizeof(GpuVertex);
        const UINT offset = 0;
        st.ctx->IASetVertexBuffers(0, 1, &st.vb, &stride, &offset);
        st.ctx->IASetIndexBuffer(st.ib, DXGI_FORMAT_R16_UINT, 0);
        st.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        // standardskinned's lit pixel shaders declare three -- baseSampler,
        // bumpSampler, shadowSampler -- at s0..s2. One trilinear wrap state
        // serves all of them; the viewer has no reason to vary it per slot.
        ID3D11SamplerState* samplers[4]{st.sampler, st.sampler, st.sampler,
                                        st.sampler};
        st.ctx->PSSetSamplers(0, 4, samplers);

        // One layer of the composite. They are drawn in this order and each
        // overwrites what it covers, which is what makes leaving several on
        // useful: where the game shader cannot bind, or a pass writes nothing,
        // whatever was drawn underneath shows through and says so.
        auto draw_layer = [&](Layer layer) {
            const bool game = (layer == Layer::Game);
            if (game) {
                if (!st.gameVs || !st.gamePs || !st.gameLayout) return;
                st.ctx->IASetInputLayout(st.gameLayout);
                st.ctx->VSSetShader(st.gameVs, nullptr, 0);
                st.ctx->PSSetShader(st.gamePs, nullptr, 0);
                // The whole array every time, nulls included: it puts each
                // buffer at its declared register and clears any slot the
                // built-in layer left bound from its own draw.
                st.ctx->VSSetConstantBuffers(0, kMaxCbSlots, st.vsCbBind);
                st.ctx->PSSetConstantBuffers(0, kMaxCbSlots, st.psCbBind);
            } else {
                if (!st.vs || !st.ps || !st.layout) return;
                st.ctx->IASetInputLayout(st.layout);
                st.ctx->VSSetShader(st.vs, nullptr, 0);
                st.ctx->PSSetShader(st.ps, nullptr, 0);
                if (st.fbCb) {
                    st.ctx->VSSetConstantBuffers(0, 1, &st.fbCb);
                    st.ctx->PSSetConstantBuffers(0, 1, &st.fbCb);
                }
            }
            st.ctx->RSSetState(layer == Layer::Wire && st.rasterWire ? st.rasterWire
                                                                     : st.raster);
            st.ctx->OMSetDepthStencilState(st.depthState, 0);

            const float blendFactor[4]{0, 0, 0, 0};
            // Opaque first, then the translucent face sets, so a tree's alpha
            // blended fronds resolve against the trunk rather than against
            // whatever the clear colour was.
            for (int pass = 0; pass < 2; ++pass) {
                for (const GpuBatch& b : st.batches) {
                    const bool translucent =
                        b.mode == SurfaceMode::Blend || b.mode == SurfaceMode::Additive;
                    if (translucent != (pass == 1)) continue;

                    if (!game && st.materialCb) {
                        D3D11_MAPPED_SUBRESOURCE map{};
                        if (SUCCEEDED(st.ctx->Map(st.materialCb, 0,
                                                  D3D11_MAP_WRITE_DISCARD, 0, &map))) {
                            // Mesh and Wire bind no textures, so the alpha test
                            // has to be off: with a null base map every texel
                            // samples zero and the whole model would discard.
                            const bool textured = (layer == Layer::Textured);
                            float m[8]{
                                textured && b.srv[1] ? 1.0f : 0.0f,
                                textured && b.srv[2] ? 1.0f : 0.0f,
                                textured && b.srv[3] ? 1.0f : 0.0f,
                                textured && b.mode == SurfaceMode::AlphaTest ? 0.5f : 0.0f,
                                1, 1, 1, 1};
                            if (layer == Layer::Wire) {
                                m[4] = 0.55f; m[5] = 0.95f; m[6] = 0.75f; m[7] = 1.0f;
                            }
                            std::memcpy(map.pData, m, sizeof m);
                            st.ctx->Unmap(st.materialCb, 0);
                            st.ctx->PSSetConstantBuffers(1, 1, &st.materialCb);
                        }
                    }

                    // Wireframe is a diagnostic overlay, so it draws opaque
                    // whatever the surface's own blend mode is -- an additive
                    // face set's wires would otherwise wash out.
                    if (layer == Layer::Wire) {
                        st.ctx->OMSetBlendState(st.blendOpaque, blendFactor, 0xFFFFFFFFu);
                        st.ctx->OMSetDepthStencilState(st.depthReadOnly, 0);
                    } else {
                        switch (b.mode) {
                            case SurfaceMode::Blend:
                                st.ctx->OMSetBlendState(st.blendAlpha, blendFactor, 0xFFFFFFFFu);
                                st.ctx->OMSetDepthStencilState(st.depthReadOnly, 0);
                                break;
                            case SurfaceMode::Additive:
                                st.ctx->OMSetBlendState(st.blendAdd, blendFactor, 0xFFFFFFFFu);
                                st.ctx->OMSetDepthStencilState(st.depthReadOnly, 0);
                                break;
                            default:
                                st.ctx->OMSetBlendState(st.blendOpaque, blendFactor, 0xFFFFFFFFu);
                                st.ctx->OMSetDepthStencilState(st.depthState, 0);
                                break;
                        }
                    }

                    if (game) {
                        bind_game_textures(st,
                            st.gamePsBlob < st.pack.d3d11.size()
                                ? &st.pack.d3d11[st.gamePsBlob] : nullptr, b);
                    } else {
                        ID3D11ShaderResourceView* const none[4]{nullptr, nullptr,
                                                                nullptr, nullptr};
                        st.ctx->PSSetShaderResources(0, 4,
                            layer == Layer::Textured ? b.srv : none);
                    }
                    st.ctx->DrawIndexed(b.indexCount, b.startIndex, 0);
                }
            }
        };

        if (st.showMesh) draw_layer(Layer::Mesh);
        if (st.showTextured) draw_layer(Layer::Textured);
        if (st.showGame) draw_layer(Layer::Game);
        if (st.showWire) draw_layer(Layer::Wire);
    }

    // The manipulator, last and over everything. Its handle length tracks the
    // camera distance so it keeps a constant apparent size at any zoom.
    if (st.gizmoMode != GizmoMode::None && st.gizmo.ready() && st.mesh.valid) {
        GizmoView gv{};
        std::memcpy(gv.viewProj, st.lastViewProj, sizeof gv.viewProj);
        gv.width = st.lastVpW;
        gv.height = st.lastVpH;
        std::memcpy(gv.cameraForward, st.lastCamFwd, sizeof gv.cameraForward);
        st.gizmo.draw(st.ctx, gv, st.xform, st.gizmoMode, st.gizmoSpace,
                      st.dist * 0.18f, st.gizmoHot, st.gizmoDrag);
    }

    st.swap->Present(0, 0);

    // Caption and status are drawn with GDI over the presented frame.
    HDC dc = ::GetDC(hwnd);
    HGDIOBJ old = ::SelectObject(dc, st.font);
    ::SetBkMode(dc, TRANSPARENT);
    ::SetTextColor(dc, RGB(190, 205, 225));
    const std::wstring cap(st.caption.begin(), st.caption.end());
    ::TextOutW(dc, 8, 6, cap.c_str(), int(cap.size()));
    ::SetTextColor(dc, st.usingGameShader ? RGB(150, 210, 150) : RGB(220, 190, 130));
    const std::wstring sts(st.status.begin(), st.status.end());
    ::TextOutW(dc, 8, 24, sts.c_str(), int(sts.size()));

    // Diagnostic line: what the pipeline actually has bound this frame.
    UINT idx = 0;
    for (const GpuBatch& b : st.batches) idx += b.indexCount;
    const std::string diag = std::format(
        "rt {}x{}  vb={} ib={} vs={} ps={} il={} batches={} idx={}  dist={:.2f}",
        rc.right, rc.bottom, st.vb != nullptr, st.ib != nullptr, st.vs != nullptr,
        st.ps != nullptr, st.layout != nullptr, st.batches.size(), idx, st.dist);
    ::SetTextColor(dc, RGB(200, 140, 140));
    const std::wstring dw(diag.begin(), diag.end());
    ::TextOutW(dc, 8, 42, dw.c_str(), int(dw.size()));
    ::SelectObject(dc, old);
    ::ReleaseDC(hwnd, dc);
}

LRESULT CALLBACK mesh_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    MeshState* st = state_of(hwnd);

    switch (msg) {
        case WM_NCCREATE:
            ::SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                                reinterpret_cast<LONG_PTR>(new MeshState{}));
            return TRUE;

        case WM_CREATE:
            st->font = ::CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                     DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                                     CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
            // The same three-quarter view the old yaw/pitch defaults gave.
            mat3_turn_local(st->orient, 1, 0.7f);
            mat3_turn_local(st->orient, 0, 0.5f);
            if (!create_device(hwnd, *st)) {
                st->status = "D3D11 device could not be created";
            } else {
                create_targets(hwnd, *st);
                st->status = "no mesh loaded";
                // The gizmo compiles its own small line shader. A failure is
                // recorded and shown in the inspector rather than leaving a
                // viewer whose handles silently never appear.
                std::string why;
                if (!st->gizmo.init(st->dev, why)) st->gizmoError = why;
            }
            return 0;

        case WM_DESTROY:
            if (st) {
                destroy_scene(*st);
                release_targets(*st);
                safe_release(st->sampler);
                safe_release(st->whiteSrv);
                safe_release(st->rasterWire);
                safe_release(st->depthState);
                safe_release(st->depthReadOnly);
                safe_release(st->blendOpaque);
                safe_release(st->blendAlpha);
                safe_release(st->blendAdd);
                safe_release(st->materialCb);
                safe_release(st->raster);
                safe_release(st->swap);
                safe_release(st->ctx);
                safe_release(st->dev);
                if (st->font) ::DeleteObject(st->font);
                delete st;
                ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            }
            return 0;

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps{};
            ::BeginPaint(hwnd, &ps);
            render(hwnd, *st);
            ::EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_SIZE:
            if (st->swap && wp != SIZE_MINIMIZED) {
                release_targets(*st);
                st->swap->ResizeBuffers(0, 0, 0, DXGI_FORMAT_UNKNOWN, 0);
                create_targets(hwnd, *st);
                ::InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_LBUTTONDOWN: {
            ::SetFocus(hwnd);
            // A gizmo handle under the cursor wins: grabbing an axis must not
            // also start an orbit, or the model would spin while being moved.
            if (st->gizmoMode != GizmoMode::None && st->mesh.valid) {
                const POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
                const int axis = Gizmo::pick(gizmo_view(*st), st->xform, st->gizmoMode,
                                             st->gizmoSpace, gizmo_length(*st), p);
                if (axis >= 0) {
                    st->gizmoDrag = axis;
                    st->gizmoLast = p;
                    ::SetCapture(hwnd);
                    ::InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
            }
            if (::GetKeyState(VK_CONTROL) & 0x8000) {
                st->panning = true;
                st->dragging = false;
                st->rolling = false;
            } else {
                st->dragging = true;
                st->panning = false;
                st->rolling = (::GetKeyState(VK_SHIFT) & 0x8000) != 0;
            }
            st->dragLast = POINT{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ::SetCapture(hwnd);
            return 0;
        }

        case WM_RBUTTONDOWN:
            ::SetFocus(hwnd);
            st->dragging = true;
            st->rolling = true;
            st->dragLast = POINT{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ::SetCapture(hwnd);
            return 0;

        case WM_MBUTTONDOWN:
            ::SetFocus(hwnd);
            st->panning = true;
            st->dragging = false;               // a stuck orbit would fight the pan
            st->rolling = false;
            st->dragLast = POINT{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ::SetCapture(hwnd);
            return 0;

        // Turns are applied as increments from the previous position rather
        // than as an absolute offset from where the drag began, because the
        // axes being turned about move with the camera: an absolute mapping
        // would only be right for the first few pixels.
        //
        // Every sign below is derived the same way, from the basis now that it
        // agrees with the screen (see the eye calculation in render()):
        //
        //   orbit, drag right (dx > 0)   the model should follow the cursor
        //                                right, so the camera must swing left,
        //                                so forward tilts toward +right:
        //                                a positive turn about the up axis.
        //   orbit, drag down  (dy > 0)   the model should follow the cursor
        //                                down, so the camera must swing up,
        //                                so forward tilts toward -up:
        //                                a positive turn about the right axis.
        //   pan,   drag right            the model moves right, so the camera
        //                                moves left: focus goes -right.
        //   pan,   drag down             the model moves down, so the camera
        //                                moves up: focus goes +up.
        //
        // Those are the four expressions written below, unchanged from before
        // the basis was fixed -- which is the point. The bug was never in the
        // input signs; it was that one of the two axes they were expressed in
        // pointed the wrong way.
        case WM_MOUSEMOVE: {
            const POINT now{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            const int dx = now.x - st->dragLast.x;
            const int dy = now.y - st->dragLast.y;

            if (st->gizmoDrag >= 0) {
                Gizmo::apply_drag(st->xform, st->gizmoMode, st->gizmoSpace, st->gizmoDrag,
                                  gizmo_view(*st), gizmo_length(*st), st->gizmoLast, now);
                st->gizmoLast = now;
                ::InvalidateRect(hwnd, nullptr, FALSE);
                ::InvalidateRect(::GetParent(hwnd), nullptr, FALSE);
                return 0;
            }
            if (!st->dragging && !st->panning && st->gizmoMode != GizmoMode::None &&
                st->mesh.valid) {
                const int was = st->gizmoHot;
                st->gizmoHot = Gizmo::pick(gizmo_view(*st), st->xform, st->gizmoMode,
                                           st->gizmoSpace, gizmo_length(*st), now);
                if (was != st->gizmoHot) ::InvalidateRect(hwnd, nullptr, FALSE);
            }

            if (st->dragging) {
                if (st->rolling) {
                    mat3_turn_local(st->orient, 2, dx * 0.01f);
                } else {
                    mat3_turn_local(st->orient, 1, dx * 0.01f);
                    mat3_turn_local(st->orient, 0, dy * 0.01f);
                }
                st->dragLast = now;
                ::InvalidateRect(hwnd, nullptr, FALSE);
            } else if (st->panning) {
                // Scaled so a drag moves the focus by roughly the world
                // distance the cursor sweeps at the focus plane: the vertical
                // field of view is 1 radian, so one client pixel is
                // dist / clientHeight world units, and panning tracks the
                // cursor at any zoom instead of drifting away from it.
                RECT rc{};
                ::GetClientRect(hwnd, &rc);
                const float perPixel = st->dist / float(std::max<LONG>(1, rc.bottom));
                st->panX -= dx * perPixel;
                st->panY += dy * perPixel;
                st->dragLast = now;
                ::InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_LBUTTONUP:
        case WM_RBUTTONUP:
            if (st->gizmoDrag >= 0) {
                st->gizmoDrag = -1;
                ::ReleaseCapture();
                ::InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (st->dragging || st->panning) {
                st->dragging = false;
                st->rolling = false;
                st->panning = false;
                ::ReleaseCapture();
            }
            return 0;

        case WM_MBUTTONUP:
            if (st->panning) { st->panning = false; ::ReleaseCapture(); }
            return 0;

        case WM_KEYDOWN:
            // R restores the default three-quarter view; getting back from an
            // upside-down camera by hand is not worth anybody's time. The
            // arrow keys nudge the same pan the middle button drags, so the
            // view can be centred without a mouse.
            if (wp == VK_LEFT || wp == VK_RIGHT || wp == VK_UP || wp == VK_DOWN) {
                const float step = st->dist * 0.05f;
                if (wp == VK_LEFT)  st->panX += step;
                if (wp == VK_RIGHT) st->panX -= step;
                if (wp == VK_UP)    st->panY -= step;
                if (wp == VK_DOWN)  st->panY += step;
                ::InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (wp == 'R') {
                const float id[9]{1, 0, 0, 0, 1, 0, 0, 0, 1};
                std::memcpy(st->orient, id, sizeof id);
                mat3_turn_local(st->orient, 1, 0.7f);
                mat3_turn_local(st->orient, 0, 0.5f);
                st->panX = st->panY = 0;
                ::InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            break;

        case WM_GETDLGCODE:
            return DLGC_WANTARROWS | DLGC_WANTCHARS;

        // Zoom is a dolly along the view axis, anchored on the cursor: the
        // point under the pointer stays under it, the way the texture viewer's
        // wheel zoom does. Without the anchor, zooming into a corner of a
        // model walks it out of frame and needs a pan to recover.
        case WM_MOUSEWHEEL: {
            RECT rc{};
            ::GetClientRect(hwnd, &rc);
            POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ::ScreenToClient(hwnd, &p);          // wheel coordinates are screen ones

            const float before = st->dist;
            st->dist *= (GET_WHEEL_DELTA_WPARAM(wp) > 0) ? 0.85f : 1.18f;
            // Both limits are the model's own: minDist sits just outside the
            // bounding sphere so the camera cannot end up inside the geometry,
            // and maxDist is 400 radii, which is far enough to inspect a
            // building whole without being an arbitrary ceiling.
            st->dist = std::clamp(st->dist, st->minDist, st->maxDist);

            // The cursor's offset from the centre subtends a fixed angle, so
            // the world offset it points at scales with the distance. Moving
            // the focus by the difference keeps that point still.
            const float h = float(std::max<LONG>(1, rc.bottom));
            const float ndcX = (float(p.x) - float(rc.right) * 0.5f) / h;
            const float ndcY = (float(p.y) - h * 0.5f) / h;
            const float delta = before - st->dist;
            if (::PtInRect(&rc, p)) {
                st->panX += ndcX * delta;
                st->panY -= ndcY * delta;
            }
            ::InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        default:
            break;
    }
    return ::DefWindowProcW(hwnd, msg, wp, lp);
}


// ---------------------------------------------------------------------------
// the frame: toolbar, viewport and inspector
// ---------------------------------------------------------------------------

enum : int {
    CmdFit = 1, CmdResetCam, CmdZoomIn, CmdZoomOut,
    CmdScale100, CmdScaleUp, CmdScaleDown,
    CmdRotX, CmdRotY, CmdRotZ, CmdResetXform,
    CmdWire, CmdInfo,
    CmdGizmoOff, CmdGizmoT, CmdGizmoR, CmdGizmoS, CmdGizmoSpace,
    CmdLayerMesh, CmdLayerTex, CmdLayerGame,
};

struct FrameState {
    HWND viewport{nullptr};
    ui::Fonts fonts;
    std::vector<ui::Button> buttons;
    int hot{0};
    int scroll{0};
    int contentH{0};
    bool infoVisible{true};
};

FrameState* frame_of(HWND h)
{
    return reinterpret_cast<FrameState*>(::GetWindowLongPtrW(h, GWLP_USERDATA));
}

// The public entry points are handed the frame; everything about the scene
// lives on the viewport. Accept either, so a caller that already has the
// viewport is not punished for it.
HWND viewport_of(HWND h)
{
    if (!h) return h;
    if (FrameState* f = frame_of(h)) {
        // A viewport stores a MeshState here, not a FrameState. Tell them apart
        // by the class name rather than by guessing at the pointer.
        wchar_t cls[64]{};
        ::GetClassNameW(h, cls, 63);
        if (std::wcscmp(cls, kMeshViewClass) == 0) return f->viewport;
    }
    return h;
}

RECT frame_toolbar_rect(HWND h)
{
    RECT rc{};
    ::GetClientRect(h, &rc);
    return RECT{0, 0, rc.right, ui::kToolbarH};
}

RECT frame_panel_rect(HWND h, const FrameState& f)
{
    RECT rc{};
    ::GetClientRect(h, &rc);
    if (!f.infoVisible) return RECT{rc.right, ui::kToolbarH, rc.right, rc.bottom};
    const int x = std::max(rc.right / 2, rc.right - ui::kPanelW);
    return RECT{x, ui::kToolbarH, rc.right, rc.bottom};
}

RECT frame_viewport_rect(HWND h, const FrameState& f)
{
    RECT rc{};
    ::GetClientRect(h, &rc);
    const RECT p = frame_panel_rect(h, f);
    return RECT{0, ui::kToolbarH, std::max(0L, p.left), rc.bottom};
}

void frame_layout(HWND h, FrameState& f)
{
    ui::layout_buttons(h, f.fonts.ui, f.buttons);
    const RECT v = frame_viewport_rect(h, f);
    if (f.viewport)
        ::MoveWindow(f.viewport, v.left, v.top, std::max(0L, v.right - v.left),
                     std::max(0L, v.bottom - v.top), TRUE);
}

bool frame_button_on(const MeshState* st, const FrameState& f, int cmd)
{
    if (!st) return false;
    switch (cmd) {
        case CmdLayerMesh: return st->showMesh;
        case CmdLayerTex:  return st->showTextured;
        case CmdLayerGame: return st->showGame;
        case CmdWire:      return st->showWire;
        case CmdInfo: return f.infoVisible;
        case CmdScale100:
            return std::abs(st->xform.scale[0] - 1.0f) < 1e-6f &&
                   std::abs(st->xform.scale[1] - 1.0f) < 1e-6f &&
                   std::abs(st->xform.scale[2] - 1.0f) < 1e-6f;
        case CmdGizmoOff: return st->gizmoMode == GizmoMode::None;
        case CmdGizmoT:   return st->gizmoMode == GizmoMode::Translate;
        case CmdGizmoR:   return st->gizmoMode == GizmoMode::Rotate;
        case CmdGizmoS:   return st->gizmoMode == GizmoMode::Scale;
        case CmdGizmoSpace: return st->gizmoSpace == GizmoSpace::World;
        default: return false;
    }
}

void frame_command(HWND h, FrameState& f, int cmd)
{
    MeshState* st = state_of(f.viewport);
    if (!st) return;

    RECT v = frame_viewport_rect(h, f);
    const float aspect = float(std::max(1L, v.right - v.left)) /
                         float(std::max(1L, v.bottom - v.top));

    switch (cmd) {
        case CmdFit:
            // Frame the bounding sphere for this viewport's shape. This is the
            // only control that looks at the window; everything else is scale.
            st->dist = std::clamp(fit_distance(*st, aspect), st->minDist, st->maxDist);
            st->panX = st->panY = 0;
            break;
        case CmdResetCam: {
            const float id[9]{1, 0, 0, 0, 1, 0, 0, 0, 1};
            std::memcpy(st->orient, id, sizeof id);
            mat3_turn_local(st->orient, 1, 0.7f);
            mat3_turn_local(st->orient, 0, 0.5f);
            st->dist = std::clamp(fit_distance(*st, aspect), st->minDist, st->maxDist);
            st->panX = st->panY = 0;
            break;
        }
        case CmdZoomIn:
            st->dist = std::clamp(st->dist * 0.8f, st->minDist, st->maxDist);
            break;
        case CmdZoomOut:
            st->dist = std::clamp(st->dist * 1.25f, st->minDist, st->maxDist);
            break;

        // Model scale, not camera zoom. 100% is the mesh's own units.
        case CmdScale100:
            st->xform.scale[0] = st->xform.scale[1] = st->xform.scale[2] = 1.0f;
            break;
        case CmdScaleUp:
            for (float& v : st->xform.scale) v = std::min(v * 1.25f, 1000.0f);
            break;
        case CmdScaleDown:
            for (float& v : st->xform.scale) v = std::max(v / 1.25f, 0.001f);
            break;

        case CmdRotX: st->xform.rotationDeg[0] = std::fmod(st->xform.rotationDeg[0] + 90.0f, 360.0f); break;
        case CmdRotY: st->xform.rotationDeg[1] = std::fmod(st->xform.rotationDeg[1] + 90.0f, 360.0f); break;
        case CmdRotZ: st->xform.rotationDeg[2] = std::fmod(st->xform.rotationDeg[2] + 90.0f, 360.0f); break;
        case CmdResetXform: st->xform = GizmoTransform{}; break;

        case CmdGizmoOff: st->gizmoMode = GizmoMode::None; st->gizmoHot = -1; break;
        case CmdGizmoT:   st->gizmoMode = GizmoMode::Translate; break;
        case CmdGizmoR:   st->gizmoMode = GizmoMode::Rotate; break;
        case CmdGizmoS:   st->gizmoMode = GizmoMode::Scale; break;
        case CmdGizmoSpace:
            st->gizmoSpace = (st->gizmoSpace == GizmoSpace::Local) ? GizmoSpace::World
                                                                   : GizmoSpace::Local;
            break;

        // The four layers are independent: any combination, including all of
        // them, and they compose in draw order.
        case CmdLayerMesh: st->showMesh = !st->showMesh; break;
        case CmdLayerTex:  st->showTextured = !st->showTextured; break;
        case CmdLayerGame: st->showGame = !st->showGame; break;
        case CmdWire:      st->showWire = !st->showWire; break;
        case CmdInfo:
            f.infoVisible = !f.infoVisible;
            frame_layout(h, f);
            break;
        default: break;
    }
    ::InvalidateRect(h, nullptr, FALSE);
    if (f.viewport) ::InvalidateRect(f.viewport, nullptr, FALSE);
}

void frame_paint_inspector(HDC dc, HWND h, FrameState& f)
{
    const RECT area = frame_panel_rect(h, f);
    if (area.left >= area.right) return;
    ui::paint_panel_background(dc, area);

    MeshState* st = state_of(f.viewport);
    ui::Inspector in(dc, area, f.fonts, f.scroll);

    if (!st || !st->mesh.valid) {
        in.heading(L"Model");
        in.wrapped(st && !st->mesh.error.empty() ? st->mesh.error : "No mesh loaded.");
        f.contentH = in.content_height();
        return;
    }
    const Mesh& m = st->mesh;

    in.heading(L"Model");
    in.pair("Vertices", std::format("{}", st->vertexCount));
    in.pair("Indices", std::format("{}", st->indexCount));
    in.pair("Triangles", std::format("{}", st->triangleCount));
    in.pair("Submeshes", std::format("{}", st->faceSetCount));
    in.pair("Materials", std::format("{}", st->materialCount));
    in.pair("Bones", std::format("{}", st->boneCount));
    in.pair("MSH version", std::format("{}", m.version));
    in.pair("Vertex stride", std::format("{} B", m.stride));
    if (!m.sourceAsset.empty()) in.pair("Source", m.sourceAsset);

    in.rule();
    in.heading(L"Bounds");
    in.pair("Width",  std::format("{:.4g}", st->bbSize[0]));
    in.pair("Height", std::format("{:.4g}", st->bbSize[1]));
    in.pair("Depth",  std::format("{:.4g}", st->bbSize[2]));
    in.pair("Radius", std::format("{:.4g}", st->radius));
    in.pair("Centre", std::format("{:.3g}, {:.3g}, {:.3g}", st->centre[0], st->centre[1],
                                  st->centre[2]));
    in.pair("Min", std::format("{:.3g}, {:.3g}, {:.3g}", st->bbMin[0], st->bbMin[1],
                               st->bbMin[2]));
    in.pair("Max", std::format("{:.3g}, {:.3g}, {:.3g}", st->bbMax[0], st->bbMax[1],
                               st->bbMax[2]));
    if (st->boundsFromFile)
        in.pair_warn("Measured", "from section 10 -- mesh has no vertices");
    else
        in.pair("Measured", "from the vertices");

    in.rule();
    in.heading(L"Camera");
    in.pair("Distance", std::format("{:.4g}", st->dist));
    in.pair("Fit at", std::format("{:.4g}", st->fitDist));
    in.pair("Min / Max", std::format("{:.3g} / {:.4g}", st->minDist, st->maxDist));
    in.pair("Pan", std::format("{:.3g}, {:.3g}", st->panX, st->panY));

    in.rule();
    in.heading(L"Transform");
    in.pair("Position", std::format("{:.3g}, {:.3g}, {:.3g}", st->xform.position[0],
                                    st->xform.position[1], st->xform.position[2]));
    in.pair("Rotation", std::format("{:.0f}, {:.0f}, {:.0f}", st->xform.rotationDeg[0],
                                    st->xform.rotationDeg[1], st->xform.rotationDeg[2]));
    in.pair("Scale", std::format("{:.4g}, {:.4g}, {:.4g}", st->xform.scale[0],
                                 st->xform.scale[1], st->xform.scale[2]));
    in.pair("Scale %", std::format("{:.0f}%, {:.0f}%, {:.0f}%", st->xform.scale[0] * 100.0f,
                                   st->xform.scale[1] * 100.0f,
                                   st->xform.scale[2] * 100.0f));
    in.pair("Gizmo", st->gizmoMode == GizmoMode::None ? "off"
                     : st->gizmoMode == GizmoMode::Translate ? "translate"
                     : st->gizmoMode == GizmoMode::Rotate ? "rotate" : "scale");
    in.pair("Gizmo space", st->gizmoSpace == GizmoSpace::World ? "world" : "local");
    if (!st->gizmoError.empty()) in.pair_warn("Gizmo error", st->gizmoError);

    in.rule();
    in.heading(L"Render layers");
    in.pair("Mesh", st->showMesh ? "on" : "off");
    in.pair("Textured", st->showTextured ? "on" : "off");
    if (st->usingGameShader) in.pair("Game shader", st->showGame ? "on" : "off");
    else in.pair_warn("Game shader", "unavailable");
    in.pair("Wireframe", st->showWire ? "on" : "off");

    in.rule();
    in.heading(L"Shader");
    in.wrapped(st->status);
    if (st->pack.valid) {
        in.pair("Profiles", std::format("{}", st->pack.profiles.size()));
        in.pair("Programs", std::format("{}", st->pack.programs.size()));
        in.pair("Pool entries", std::format("{}", st->pack.pool.size()));
        in.pair("Parameters", std::format("{}", st->pack.params.size()));
        in.pair("Styles", std::format("{}", st->pack.styles.size()));
        in.pair("Block tiled", st->pack.blockTiled ? "yes" : "no");
        if (st->styleIndex != static_cast<std::size_t>(-1)) {
            in.pair("Style", std::format("[{}] {}", st->styleIndex, st->styleName));
            std::size_t vb = 0, pb = 0;
            if (st->pack.style_programs(st->styleIndex, st->passIndex, vb, pb)) {
                in.pair("Pass", std::format("{}", st->passIndex));
                in.pair("Vertex blob", std::format("{}", vb));
                in.pair("Pixel blob", std::format("{}", pb));
            }
        } else if (!st->pack.styles.empty()) {
            in.pair_warn("Style", "none resolved -- using the first vs/ps pair");
        }
        // Every style the shader declares, so a pass that is not being shown
        // is still visible as something that exists.
        for (std::size_t i = 0; i < st->pack.styles.size() && i < 24; ++i) {
            const ShaderStyle& sty = st->pack.styles[i];
            in.mono(std::format("[{:2}] {:<26} {} pass", i, sty.name, sty.passes.size()));
        }
        if (st->pack.styles.size() > 24)
            in.mono(std::format("... {} more", st->pack.styles.size() - 24));
    }

    if (!m.materials.empty()) {
        in.rule();
        in.heading(L"Materials");
        for (std::size_t i = 0; i < m.materials.size(); ++i) {
            const Material& mat = m.materials[i];
            in.pair(std::format("[{}] shader", i),
                    mat.shaderPath.empty() ? "(none)" : mat.shaderPath);
            static constexpr const char* kSlots[4]{"baseTexture", "bumpTexture",
                                                   "specTexture", "glowTexture"};
            for (const char* slot : kSlots)
                if (const std::string* t = mat.texture(slot)) in.mono(std::string("  ") + *t);
        }
    }

    if (!m.bones.empty()) {
        in.rule();
        in.heading(L"Bones");
        for (std::size_t i = 0; i < m.bones.size() && i < 64; ++i)
            in.mono(std::format("[{:2}] {}", i, m.bones[i].name));
        if (m.bones.size() > 64)
            in.mono(std::format("... {} more", m.bones.size() - 64));
    }

    f.contentH = in.content_height();
}

void frame_paint(HWND h, FrameState& f)
{
    PAINTSTRUCT ps{};
    HDC dc = ::BeginPaint(h, &ps);
    RECT rc{};
    ::GetClientRect(h, &rc);

    HDC mem = ::CreateCompatibleDC(dc);
    HBITMAP back = ::CreateCompatibleBitmap(dc, std::max(1L, rc.right),
                                            std::max(1L, rc.bottom));
    HGDIOBJ oldBack = ::SelectObject(mem, back);

    HBRUSH bg = ::CreateSolidBrush(ui::kBg);
    ::FillRect(mem, &rc, bg);
    ::DeleteObject(bg);

    frame_paint_inspector(mem, h, f);

    MeshState* st = state_of(f.viewport);
    std::wstring right;
    if (st && st->mesh.valid)
        right = ui::widen(
            (st->xform.scale[0] == st->xform.scale[1] &&
             st->xform.scale[1] == st->xform.scale[2])
                ? std::format("dist {:.3g}   scale {:.0f}%", st->dist,
                              st->xform.scale[0] * 100.0f)
                : std::format("dist {:.3g}   scale {:.0f}/{:.0f}/{:.0f}%", st->dist,
                              st->xform.scale[0] * 100.0f, st->xform.scale[1] * 100.0f,
                              st->xform.scale[2] * 100.0f));
    ui::paint_toolbar(mem, frame_toolbar_rect(h), f.buttons, f.fonts.ui, f.hot,
                      [&](int c) { return frame_button_on(st, f, c); }, right);

    ::BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
    ::SelectObject(mem, oldBack);
    ::DeleteObject(back);
    ::DeleteDC(mem);
    ::EndPaint(h, &ps);
}

LRESULT CALLBACK frame_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    FrameState* f = frame_of(hwnd);

    switch (msg) {
        case WM_NCCREATE:
            ::SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                                reinterpret_cast<LONG_PTR>(new FrameState{}));
            return TRUE;

        case WM_CREATE: {
            f->fonts.create();
            static const ui::Button kDefs[]{
                {CmdFit,        L"Fit",    L"Frame the model's bounding sphere", false, {}},
                {CmdResetCam,   L"Reset",  L"Default view, framed",              false, {}},
                {CmdZoomOut,    L"\u2212", L"Camera further out",                true,  {}},
                {CmdZoomIn,     L"+",      L"Camera closer in",                  false, {}},
                {CmdScaleDown,  L"S\u2212",L"Scale the model down",              true,  {}},
                {CmdScale100,   L"100%",   L"Native model scale",                false, {}},
                {CmdScaleUp,    L"S+",     L"Scale the model up",                false, {}},
                {CmdRotX,       L"X",      L"Rotate the model 90\u00B0 about X", true,  {}},
                {CmdRotY,       L"Y",      L"Rotate the model 90\u00B0 about Y", false, {}},
                {CmdRotZ,       L"Z",      L"Rotate the model 90\u00B0 about Z", false, {}},
                {CmdResetXform, L"Reset T",L"Reset the model transform",         false, {}},
                {CmdGizmoOff,   L"\u2298", L"No gizmo",                          true,  {}},
                {CmdGizmoT,     L"Move",   L"Translate gizmo",                   false, {}},
                {CmdGizmoR,     L"Rot",    L"Rotate gizmo",                      false, {}},
                {CmdGizmoS,     L"Scale",  L"Scale gizmo -- always local axes",  false, {}},
                {CmdGizmoSpace, L"Local",  L"Toggle local / world axes",         false, {}},
                {CmdLayerMesh,  L"Mesh",   L"Solid, untextured geometry",        true,  {}},
                {CmdLayerTex,   L"Tex",    L"Built-in shader with the material's textures", false, {}},
                {CmdLayerGame,  L"Shader", L"The shader the material names",     false, {}},
                {CmdWire,       L"Wire",   L"Wireframe overlay",                 false, {}},
                {CmdInfo,       L"Info",   L"Show the information panel",        false, {}},
            };
            f->buttons.assign(std::begin(kDefs), std::end(kDefs));

            HINSTANCE inst = reinterpret_cast<HINSTANCE>(
                ::GetWindowLongPtrW(hwnd, GWLP_HINSTANCE));
            f->viewport = ::CreateWindowExW(0, kMeshViewportClass, nullptr,
                                            WS_CHILD | WS_VISIBLE, 0, ui::kToolbarH,
                                            10, 10, hwnd, nullptr, inst, nullptr);
            frame_layout(hwnd, *f);
            return 0;
        }

        case WM_DESTROY:
            if (f) {
                f->fonts.destroy();
                delete f;
                ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            }
            return 0;

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT:
            frame_paint(hwnd, *f);
            return 0;

        case WM_SIZE:
            frame_layout(hwnd, *f);
            ::InvalidateRect(hwnd, nullptr, FALSE);
            return 0;

        case WM_LBUTTONDOWN: {
            const POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            const int cmd = ui::hit_test(f->buttons, p);
            if (cmd) frame_command(hwnd, *f, cmd);
            else if (f->viewport) ::SetFocus(f->viewport);
            return 0;
        }

        case WM_MOUSEMOVE: {
            const POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            const int was = f->hot;
            f->hot = ui::hit_test(f->buttons, p);
            if (was != f->hot) {
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                ::TrackMouseEvent(&tme);
                const RECT bar = frame_toolbar_rect(hwnd);
                ::InvalidateRect(hwnd, &bar, FALSE);
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            f->hot = 0;
            ::InvalidateRect(hwnd, nullptr, FALSE);
            return 0;

        // The panel scrolls independently of the viewport, which is the point
        // of it being a sibling rather than an overlay.
        case WM_MOUSEWHEEL: {
            POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ::ScreenToClient(hwnd, &p);
            const RECT panel = frame_panel_rect(hwnd, *f);
            if (::PtInRect(&panel, p)) {
                const int delta = GET_WHEEL_DELTA_WPARAM(wp);
                const int page = std::max(1, int(panel.bottom - panel.top));
                const int maxScroll = std::max(0, f->contentH - page + 20);
                f->scroll = std::clamp(f->scroll - delta / 2, 0, maxScroll);
                ::InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            break;
        }

        default:
            break;
    }
    return ::DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace

void meshview_register(HINSTANCE inst)
{
    static bool done = false;
    if (done) return;
    done = true;

    // The viewport owns the swap chain, so it has to be its own HWND: a D3D
    // present covers the whole window it targets, and the toolbar and the
    // inspector have to survive that.
    WNDCLASSEXW vp{};
    vp.cbSize = sizeof(vp);
    vp.style = CS_HREDRAW | CS_VREDRAW | CS_OWNDC;
    vp.lpfnWndProc = mesh_proc;
    vp.hInstance = inst;
    vp.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
    vp.lpszClassName = kMeshViewportClass;
    ::RegisterClassExW(&vp);

    WNDCLASSEXW fr{};
    fr.cbSize = sizeof(fr);
    fr.style = CS_HREDRAW | CS_VREDRAW;
    fr.lpfnWndProc = frame_proc;
    fr.hInstance = inst;
    fr.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
    fr.lpszClassName = kMeshViewClass;
    ::RegisterClassExW(&fr);
}

HWND meshview_create(HWND parent, HINSTANCE inst, int id)
{
    return ::CreateWindowExW(WS_EX_CLIENTEDGE, kMeshViewClass, nullptr,
                             WS_CHILD | WS_CLIPCHILDREN | WS_TABSTOP, 0, 0, 100, 100,
                             parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                             inst, nullptr);
}

void meshview_set(HWND hwnd, const Mesh& mesh, AssetResolver resolve, std::string caption)
{
    hwnd = viewport_of(hwnd);
    MeshState* st = state_of(hwnd);
    if (!st || !st->dev) return;

    destroy_scene(*st);
    st->mesh = mesh;
    st->caption = std::move(caption);

    if (!mesh.valid) {
        st->status = "mesh did not parse";
        ::InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }

    // Both sets are built, always. The layers are composable, so the built-in
    // shader has to be there even when the game shader binds -- and when the
    // game shader does not bind, having the fallback underneath is what turns a
    // black viewport into a visible model plus a reason.
    std::string fbWhy;
    const bool haveFallback = compile_fallback(*st, fbWhy);

    std::string why;
    if (resolve && !mesh.materials.empty() && !mesh.materials[0].shaderPath.empty()) {
        st->sshBytes = resolve(mesh.materials[0].shaderPath);
        if (!st->sshBytes.empty()) {
            st->pack = parse_ssh(st->sshBytes);
            if (st->pack.valid && !st->pack.d3d11.empty()) {
                if (!build_game_shader(*st, why)) {
                    safe_release(st->gameVs);
                    safe_release(st->gamePs);
                    safe_release(st->gameLayout);
                    for (auto* b : st->vsCbs) safe_release(b);
                    for (auto* b : st->psCbs) safe_release(b);
                    st->vsCbs.clear();
                    st->psCbs.clear();
                    st->vsCbData.clear();
                    st->psCbData.clear();
                    std::memset(st->vsCbBind, 0, sizeof st->vsCbBind);
                    std::memset(st->psCbBind, 0, sizeof st->psCbBind);
                    st->usingGameShader = false;
                }
            } else {
                why = st->pack.error.empty() ? "no DirectX11 profile" : st->pack.error;
            }
        } else {
            why = std::format("{} not found in this archive",
                              mesh.materials[0].shaderPath);
        }
    } else {
        why = "mesh names no shader";
    }

    if (st->usingGameShader) {
        st->status = std::format(
            "game shader: {}  style \"{}\"  ({} programs)",
            mesh.materials[0].shaderPath,
            st->styleName.empty() ? std::string("(first pair)") : st->styleName,
            st->pack.programs.size());
    } else if (haveFallback) {
        st->status = std::format("built-in shader - game shader unavailable: {}", why);
    } else {
        st->status = std::format("no shader - {} / {}", why, fbWhy);
    }
    // The built-in layer stays on. The game shader binds now, but the viewer
    // does not yet fill its constant buffers -- a skinned shader with an unset
    // boneMatrix palette collapses every vertex to the origin and draws
    // nothing -- so leaving the built-in layer underneath means enabling the
    // game layer shows you what it does rather than an empty viewport.
    st->showTextured = true;
    st->showGame = false;

    upload_geometry(*st, resolve);

    // Say what the submeshes ended up with. A model that comes out untextured
    // should say so here rather than leave the viewer looking broken.
    std::size_t wanted = 0, got = 0;
    for (const GpuBatch& b : st->batches) {
        wanted += std::size_t(b.wanted);
        for (auto* s : b.srv)
            if (s) ++got;
    }
    st->status += std::format("  |  {} submeshes, {} of {} textures",
                              st->batches.size(), got, wanted);

    ::InvalidateRect(hwnd, nullptr, FALSE);
    ::InvalidateRect(::GetParent(hwnd), nullptr, FALSE);   // the inspector
}

void meshview_clear(HWND hwnd)
{
    hwnd = viewport_of(hwnd);
    MeshState* st = state_of(hwnd);
    if (!st) return;
    destroy_scene(*st);
    st->mesh = Mesh{};
    st->caption.clear();
    st->status = "no mesh loaded";
    ::InvalidateRect(hwnd, nullptr, FALSE);
}

std::string meshview_status(HWND hwnd)
{
    MeshState* st = state_of(viewport_of(hwnd));
    return st ? st->status : std::string{};
}

void meshview_force_fallback(HWND hwnd, bool force)
{
    // The menu still calls this 'force fallback'; what it now means is 'do not
    // draw the game shader layer'.
    if (MeshState* st = state_of(viewport_of(hwnd))) {
        st->forceFallback = force;
        st->showGame = !force && st->usingGameShader;
        st->showTextured = !st->showGame;
        ::InvalidateRect(viewport_of(hwnd), nullptr, FALSE);
        ::InvalidateRect(hwnd, nullptr, FALSE);
    }
}

bool meshview_forcing_fallback(HWND hwnd)
{
    MeshState* st = state_of(viewport_of(hwnd));
    return st && st->forceFallback;
}

}  // namespace gdarc
