#version 450 core
in  vec2 vTexCoord;
out vec4 FragColor;
uniform sampler2D uOutputTex;
void main() {
    vec4 c = texture(uOutputTex, vTexCoord);
    // Pre-multiplied alpha compositing over dark background
    FragColor = vec4(c.rgb, 1.0);
}
