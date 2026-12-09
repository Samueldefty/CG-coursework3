#version 430

in vec3 oTexDirView;

uniform samplerCube uSkybox;
uniform samplerCube uNightbox;
uniform float uNightMix;

out vec4 FragColor;

void main()
{
    vec3 dir = normalize(oTexDirView);
    vec3 dayColour = texture(uSkybox, dir).rgb;
    vec3 nightColour = texture(uNightbox, dir).rgb;
    vec3 finalColour = mix(dayColour, nightColour, uNightMix);
    FragColor = vec4(finalColour, 1.0);
}
