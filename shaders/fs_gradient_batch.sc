$input v_px, v_clip, v_row

// The fragment shader of the batched gradient program (v0.29.0; src/gpu/GradientGpu.h, gpu/BgfxSink.h "Gradient
// runs"), linked with shaders/vs_gradient_batch.sc. It is shaders/fs_gradient.sc with the draw's numbers read from a
// row of the gradient table instead of uniforms, the arithmetic written exactly as there, so a run drawn in one call
// gives the pixels its draws give one call each; the two change together (and with SoftRaster's shadeGradient).
// The table is RGBA32F, one row per draw, read with texelFetch only (no filtering, no derivative), texel by texel:
//   0 u_gradRect, 1 u_gradRadii, 2 u_gradGeom, 3 u_gradParams, 4 u_gradRange, 5..12 u_gradCol[0..7],
//   13..20 u_gradPos[0..7]
// The unbatched draw's scissor is v_clip, tested against gl_FragCoord (a pixel's centre: x + 0.5, y + 0.5, the
// rows counted as the target's scissor counts them), and a pixel outside it is discarded: the same pixels.

#include <bgfx_shader.sh>

SAMPLER2D(s_gradTable, 0);

uniform vec4 u_viewSize;     // as the UI's: z is one physical px in logical px (the antialiasing half-width)

// The angle of v (y down) clockwise from up, in turns 0..1: a polynomial arctangent (Abramowitz and Stegun 4.4.49;
// canvas/Expand.h gradientTurns). fs_gradient.sc's, as it is written there.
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
    if (gl_FragCoord.x < v_clip.x || gl_FragCoord.x >= v_clip.z || gl_FragCoord.y < v_clip.y
        || gl_FragCoord.y >= v_clip.w)
        discard;
    int row = int(floor(v_row.x + 0.5));
    vec4 gradRect = texelFetch(s_gradTable, ivec2(0, row), 0);
    vec4 gradRadii = texelFetch(s_gradTable, ivec2(1, row), 0);
    vec4 gradGeom = texelFetch(s_gradTable, ivec2(2, row), 0);
    vec4 gradParams = texelFetch(s_gradTable, ivec2(3, row), 0);
    vec4 gradRange = texelFetch(s_gradTable, ivec2(4, row), 0);

    // The mask: rrect4's signed distance, with the radius of the sample's quadrant (fs_ui.sc), centre-relative.
    vec2  b = gradRect.zw * 0.5;
    vec2  p = v_px - b;
    float rTop = p.x > 0.0 ? gradRadii.y : gradRadii.x;
    float rBot = p.x > 0.0 ? gradRadii.z : gradRadii.w;
    float r = min(p.y > 0.0 ? rBot : rTop, min(b.x, b.y));
    vec2  q = abs(p) - b + vec2_splat(r);
    float d = length(max(q, vec2_splat(0.0))) + min(max(q.x, q.y), 0.0) - r;
    float aa = u_viewSize.z;
    float cover = (1.0 - smoothstep(-aa, aa, d)) * gradParams.z;

    // The gradient parameter of the kind.
    float kind = gradParams.x;
    float t = 0.0;
    if (kind < 1.5)
    {
        t = v_px.x * gradGeom.x + v_px.y * gradGeom.y + gradGeom.z;
    }
    else if (kind < 2.5)
    {
        vec2 u = v_px * gradGeom.xy + gradGeom.zw;
        t = length(u);
    }
    else if (kind < 3.5)
    {
        t = fgTurns(v_px - gradGeom.xy) - gradGeom.z;
        t = t - floor(t);
    }
    else
    {
        vec2 u = v_px * gradGeom.xy + gradGeom.zw;
        t = abs(u.x) + abs(u.y);
    }

    // The spread: repeat or reflect over first .. last stop.
    float period = gradRange.y;
    if (period > 0.0)
    {
        float w = (t - gradRange.x) / period;
        if (gradParams.y < 1.5)
        {
            w = w - floor(w);
        }
        else
        {
            w = w - 2.0 * floor(w * 0.5);
            w = w > 1.0 ? 2.0 - w : w;
        }
        t = gradRange.x + w * period;
    }

    // The stops, premultiplied, interpolated between the two around t (a hard stop switches at its position).
    vec4 c = texelFetch(s_gradTable, ivec2(5, row), 0);
    for (int i = 1; i < 8; i++)
    {
        if (float(i) < gradParams.w)
        {
            float p0 = texelFetch(s_gradTable, ivec2(12 + i, row), 0).x;
            float p1 = texelFetch(s_gradTable, ivec2(13 + i, row), 0).x;
            vec4  ci = texelFetch(s_gradTable, ivec2(5 + i, row), 0);
            float f = p1 > p0 ? clamp((t - p0) / (p1 - p0), 0.0, 1.0) : (t >= p1 ? 1.0 : 0.0);
            c = c + (ci - c) * f;
        }
    }

    float alpha = clamp(c.a * cover, 0.0, 1.0);
    vec3  rgb = min(c.rgb / max(c.a, 1e-5), vec3(1.0, 1.0, 1.0));
    gl_FragColor = vec4(rgb, alpha);
}
