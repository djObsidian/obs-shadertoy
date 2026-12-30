void mainImage( out vec4 fragColor, in vec2 fragCoord )
{
    vec2 uv = fragCoord / iResolution.xy;
    vec4 prev = texture(iChannel0, uv);
    float bar = step(abs(uv.x - fract(iTime * 0.25)), 0.04);
    vec3 col = mix(prev.rgb * 0.92, vec3(0.1, 0.8, 1.0), bar);
    fragColor = vec4(col, 1.0);
}
