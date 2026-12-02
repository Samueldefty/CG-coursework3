#version 430

in vec3 worldNormal;
out vec4 FragColour;

void main()
{
    vec3 N = normalize(vec3( 0.0, 1.0, 1.0));
    vec3 L = normalize(worldNormal);
    
    float ambient = 0.2;
    float diffuse = max(dot(N, L), 0.0);
    float intensity = ambient + diffuse;

    FragColour = vec4(vec3(intensity), 1.0);
}