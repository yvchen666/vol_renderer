#version 450 core

in vec3 vFragPos;
in vec3 vNormal;

uniform vec3 uLightPos;
uniform vec3 uViewPos;
uniform vec3 uMeshColor;

out vec4 fragColor;

void main()
{
    vec3 N = normalize(vNormal);
    vec3 L = normalize(uLightPos - vFragPos);
    vec3 V = normalize(uViewPos  - vFragPos);
    vec3 H = normalize(L + V);

    // Ambient
    vec3 ambient = 0.12 * uMeshColor;

    // Diffuse (two-sided)
    float diff = max(abs(dot(N, L)), 0.0);
    vec3 diffuse = diff * uMeshColor;

    // Specular (Blinn-Phong)
    float spec = pow(max(dot(N, H), 0.0), 64.0);
    vec3 specular = spec * vec3(1.0);

    vec3 color = ambient + diffuse + specular;

    // Slight rim lighting
    float rim = 1.0 - max(dot(N, V), 0.0);
    rim = pow(rim, 3.0) * 0.3;
    color += rim * vec3(0.4, 0.6, 1.0);

    fragColor = vec4(color, 1.0);
}
