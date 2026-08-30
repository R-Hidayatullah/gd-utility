// A translate / rotate / scale gizmo, drawn and picked in screen space.
//
// Deliberately knows nothing about meshes, archives or the viewer's state: it
// takes a transform, a world-to-clip matrix and a viewport size, and gives back
// a picked axis or an updated transform. That keeps it reusable by the map
// viewer, which places objects with the same three operations.
//
//   axis 0, 1, 2   X, Y, Z
//   axis 3         the centre handle -- uniform scale, or screen-plane move
//
// Conventions match the mesh viewer's: matrices are row-major and act on row
// vectors (`v * M`), and the model transform composes as
//
//     v * S * R * T
//
// which is why **scale handles always act on the model's local axes**. S is
// applied before R, so a world-axis scale on a rotated model is a shear and is
// not representable in that transform; offering it would be a lie about what
// the viewer can do.

#pragma once

#include <windows.h>

#include <d3d11.h>

#include <string>

namespace gdarc {

enum class GizmoMode { None, Translate, Rotate, Scale };
enum class GizmoSpace { World, Local };

struct GizmoTransform {
    float position[3]{0, 0, 0};
    float rotationDeg[3]{0, 0, 0};   // applied X, then Y, then Z
    float scale[3]{1, 1, 1};
};

// Everything the gizmo needs to know about the camera.
struct GizmoView {
    float viewProj[16]{};            // world -> clip, row-major, row-vector
    int width{1}, height{1};         // viewport, pixels
    float cameraForward[3]{0, 0, 1}; // into the screen; the rotate handles need
                                     // it to know which way round a drag reads
};

class Gizmo {
public:
    Gizmo() = default;
    ~Gizmo() { destroy(); }
    Gizmo(const Gizmo&) = delete;
    Gizmo& operator=(const Gizmo&) = delete;

    bool init(ID3D11Device* dev, std::string& why);
    void destroy();
    [[nodiscard]] bool ready() const noexcept { return vs_ != nullptr; }

    // `length` is the handle length in world units. The caller scales it with
    // the camera distance so the gizmo keeps a constant apparent size.
    void draw(ID3D11DeviceContext* ctx, const GizmoView& view, const GizmoTransform& t,
              GizmoMode mode, GizmoSpace space, float length, int hotAxis, int dragAxis);

    // The axis under a client point, or -1. Threshold is in pixels.
    [[nodiscard]] static int pick(const GizmoView& view, const GizmoTransform& t,
                                  GizmoMode mode, GizmoSpace space, float length,
                                  POINT p, int thresholdPx = 9);

    // Applies one mouse step. `from` and `to` are viewport-local points.
    static void apply_drag(GizmoTransform& t, GizmoMode mode, GizmoSpace space, int axis,
                           const GizmoView& view, float length, POINT from, POINT to);

private:
    void flush(ID3D11DeviceContext* ctx, const GizmoView& view);

    ID3D11VertexShader* vs_{nullptr};
    ID3D11PixelShader* ps_{nullptr};
    ID3D11InputLayout* layout_{nullptr};
    ID3D11Buffer* vb_{nullptr};
    ID3D11Buffer* cb_{nullptr};
    ID3D11DepthStencilState* noDepth_{nullptr};
    ID3D11RasterizerState* raster_{nullptr};
    ID3D11BlendState* blend_{nullptr};
    unsigned capacity_{0};
};

}  // namespace gdarc
