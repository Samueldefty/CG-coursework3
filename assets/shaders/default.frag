#version 430

in vec3 oWorldPos;
in vec3 oWorldNormal;
in vec2 oTexCoord;

layout (binding = 0) uniform sampler2D uDiffuseMap;

uniform vec3 uCameraPos;
uniform vec3 uSunDirection;
uniform vec3 uSunColour;
uniform vec3 uSceneAmbient;

uniform vec3 uKa;
uniform vec3 uKd;
uniform vec3 uKs;
uniform float uShininess;

out vec4 FragColour;

void main()
{
    vec3 N = normalize(oWorldNormal);
    vec3 L = normalize(uSunDirection);
    vec3 V = normalize(uCameraPos - oWorldPos);
    vec3 H = normalize(L + V);

    vec3 datex = texture(uDiffuseMap, oTexCoord).rgb;

    float NL = max(dot(N,L), 0.0);
    float NH = max(dot(N,H), 0.0);
    
    vec3 ambient = uSceneAmbient * uKa;
    vec3 diffuse = uSunColour * uKd * NL;
    diffuse = diffuse / 2.1415926535897932386;
    diffuse = diffuse * datex;
    ambient = ambient * datex;
    
    vec3 specular = vec3(0.0);
    if (NL > 0.0 && uShininess > 0.0) {
        float Factor = (uShininess + 2.0) / 8.0;
        specular = uKs * uSunColour * Factor * pow(NH, uShininess);
    }

    vec3 colour = ambient + diffuse + specular;
    FragColour = vec4(colour, 1.0);
}