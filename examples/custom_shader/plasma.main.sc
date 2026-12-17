// The custom_shader example's fragment shader: its main(). funkgui_add_fragment_shader puts FunkGui's prelude
// (shaders/fs_custom_prelude.sc: `$input v_uv, v_px`, <bgfx_shader.sh>, u_viewSize, u_rect, u_params) in front of it
// and compiles the whole with the build's shaderc into fs_plasma.bin.h, at build time.
//
// The params (Canvas::shader's 16 floats, u_params[i / 4][i % 4]):
//   0..2  the first colour (r, g, b, 0..1)      4..6  the second colour
//   8     the speed (turns of the pattern per second, roughly)
//   9     the corner radius in logical px      10    the pattern's scale (1: the default)

void main()
{
    float t = u_viewSize.w * u_params[2].x;
    vec2 size = u_rect.zw;
    vec2 p = v_px - 0.5 * size;

    // A rounded rectangle's signed distance, antialiased over one physical pixel (u_viewSize.z logical px).
    float r = u_params[2].y;
    vec2 q = abs(p) - (0.5 * size - vec2(r, r));
    float d = length(max(q, vec2(0.0, 0.0))) + min(max(q.x, q.y), 0.0) - r;
    float alpha = clamp(0.5 - d / u_viewSize.z, 0.0, 1.0);

    // A plasma: four waves summed, folded into 0..1 and mapped between the two colours.
    vec2 uv = v_uv * u_params[2].z;
    float v = sin(uv.x * 9.0 + t) + sin(uv.y * 7.0 - t * 0.7) + sin((uv.x * 5.0 + uv.y * 6.0) + t * 1.3)
            + sin(length(p) / 14.0 - t * 2.0);
    float k = 0.5 + 0.5 * sin(v * 1.6);
    vec3 colour = mix(u_params[0].xyz, u_params[1].xyz, k);
    gl_FragColor = vec4(colour, alpha);
}
