$input v_uv, v_px

// FunkGui's gradient fragment shader (v0.29.0; Canvas::gradient, canvas/PrimList.h GradientDraw has the rule). Linked
// with shaders/vs_custom.sc over the six vertices canvas/Expand.h's expandGradient writes: the quad is the rect grown
// by kImageApron, v_px the logical px from the rect's top-left corner. Every number below that depends on the draw
// comes from canvas/Expand.h's gradientShading, computed once on the CPU; SoftRaster (src/canvas/SoftRaster.cpp
// shadeGradient) follows this line for line, and the two change together. Constant loop bounds, no derivatives, no
// texture: what Metal, SPIR-V, HLSL and GLSL ES 3.00 all take alike.

#include <bgfx_shader.sh>

uniform vec4 u_viewSize;     // as the UI's: z is one physical px in logical px (the antialiasing half-width)
uniform vec4 u_gradRect;     // the rect: x, y, w, h in logical px
uniform vec4 u_gradRadii;    // corner radii: top-left, top-right, bottom-right, bottom-left
uniform vec4 u_gradGeom;     // per kind (gradientShading)
uniform vec4 u_gradParams;   // kind (1 linear, 2 radial, 3 conic, 4 diamond), spread (0 pad, 1 repeat, 2 reflect),
                             // opacity, stop count
uniform vec4 u_gradRange;    // x the first stop, y the period (0: no tiling)
uniform vec4 u_gradPos[8];   // the stops' positions in x
uniform vec4 u_gradCol[8];   // the stops' colours, premultiplied

// The angle of v (y down) clockwise from up, in turns 0..1: a polynomial arctangent (Abramowitz and Stegun 4.4.49;
// canvas/Expand.h gradientTurns).
float fgTurns(vec2 v)
{
    float e = v.x;
    float n = -v.y;
    float ae = abs(e);
    float an = abs(n);
    float a = min(ae, an) / max(max(ae, an), 1e-20);
    float s = a * a;
    float r = (((((((-0.0040540580 * s + 0.0218612288) * s - 0.0559098861) * s + 0.0964200441) * s
              - 0.1390853351) * s + 0.1994653599) * s - 0.3332985605) * s + 0.9999993329) * a;
    if (ae > an)
        r = 1.57079637 - r;
    if (n < 0.0)
        r = 3.14159274 - r;
    if (e < 0.0)
        r = -r;
    float t = r * 0.159154937;
    return t - floor(t);
}

void main()
{
    // The mask: rrect4's signed distance, with the radius of the sample's quadrant (fs_ui.sc), centre-relative.
    vec2  b = u_gradRect.zw * 0.5;
    vec2  p = v_px - b;
    float rTop = p.x > 0.0 ? u_gradRadii.y : u_gradRadii.x;
    float rBot = p.x > 0.0 ? u_gradRadii.z : u_gradRadii.w;
    float r = min(p.y > 0.0 ? rBot : rTop, min(b.x, b.y));
    vec2  q = abs(p) - b + vec2_splat(r);
    float d = length(max(q, vec2_splat(0.0))) + min(max(q.x, q.y), 0.0) - r;
    float aa = u_viewSize.z;
    float cover = (1.0 - smoothstep(-aa, aa, d)) * u_gradParams.z;

    // The gradient parameter of the kind.
    float kind = u_gradParams.x;
    float t = 0.0;
    if (kind < 1.5)
    {
        t = v_px.x * u_gradGeom.x + v_px.y * u_gradGeom.y + u_gradGeom.z;
    }
    else if (kind < 2.5)
    {
        vec2 u = v_px * u_gradGeom.xy + u_gradGeom.zw;
        t = length(u);
    }
    else if (kind < 3.5)
    {
        t = fgTurns(v_px - u_gradGeom.xy) - u_gradGeom.z;
        t = t - floor(t);
    }
    else
    {
        vec2 u = v_px * u_gradGeom.xy + u_gradGeom.zw;
        t = abs(u.x) + abs(u.y);
    }

    // The spread: repeat or reflect over first .. last stop.
    float period = u_gradRange.y;
    if (period > 0.0)
    {
        float w = (t - u_gradRange.x) / period;
        if (u_gradParams.y < 1.5)
        {
            w = w - floor(w);
        }
        else
        {
            w = w - 2.0 * floor(w * 0.5);
            w = w > 1.0 ? 2.0 - w : w;
        }
        t = u_gradRange.x + w * period;
    }

    // The stops, premultiplied, interpolated between the two around t (a hard stop switches at its position).
    vec4 c = u_gradCol[0];
    for (int i = 1; i < 8; i++)
    {
        if (float(i) < u_gradParams.w)
        {
            float p0 = u_gradPos[i - 1].x;
            float p1 = u_gradPos[i].x;
            float f = p1 > p0 ? clamp((t - p0) / (p1 - p0), 0.0, 1.0) : (t >= p1 ? 1.0 : 0.0);
            c = c + (u_gradCol[i] - c) * f;
        }
    }

    float alpha = clamp(c.a * cover, 0.0, 1.0);
    vec3  rgb = min(c.rgb / max(c.a, 1e-5), vec3(1.0, 1.0, 1.0));
    gl_FragColor = vec4(rgb, alpha);
}
