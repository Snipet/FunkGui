$input a_position, i_data0, i_data1, i_data2, i_data3, i_data4
$output v_px, v_clip, v_row

// The vertex shader of the batched gradient program (v0.29.0; src/gpu/GradientGpu.h, gpu/BgfxSink.h "Gradient
// runs"): one instance of the context's unit quad per gradient draw of a run, whose corners a_position holds ((0, 0),
// (1, 0), (1, 1), (0, 1): a, b, c, d, drawn as the triangles a, b, c and a, c, d, expandGradient's order). From an
// 80-byte record (canvas/Expand.h's Inst size) it makes the vertex shaders/vs_custom.sc makes from expandGradient's
// six vertices, bit for bit: the position and v_px are picked, never computed, from the record's corners, and the
// transform is vs_custom.sc's as it is written there. So shaders/fs_gradient_batch.sc gets the very v_px that
// shaders/fs_gradient.sc gets.
//   i_data0  the quad's top-left and bottom-right corners in logical px (expandGradient's a.x, a.y, c.x, c.y)
//   i_data1  v_px at those corners (a's px, py and c's)
//   i_data2  the pixels the draw may write, as gl_FragCoord counts them: x0, y0, x1, y1 (gradientPixels: the
//            unbatched draw's scissor, which one draw call of many cannot have)
//   i_data3  x: the draw's row in the gradient table (s_gradTable)
//   i_data4  unused (0): the record is the UI instances' size, so both share one instance data buffer

#include <bgfx_shader.sh>

uniform vec4 u_viewSize;

void main()
{
    bool right  = a_position.x > 0.5;
    bool bottom = a_position.y > 0.5;
    vec2 pos = vec2(right ? i_data0.z : i_data0.x, bottom ? i_data0.w : i_data0.y);

    // vs_custom.sc's transform, as it is written there.
    vec2 ndc = vec2(pos.x / u_viewSize.x * 2.0 - 1.0,
                    1.0 - pos.y / u_viewSize.y * 2.0);
    gl_Position = vec4(ndc, 0.0, 1.0);
    v_px = vec2(right ? i_data1.z : i_data1.x, bottom ? i_data1.w : i_data1.y);
    v_clip = i_data2;
    v_row = vec2(i_data3.x, i_data4.x);
}
