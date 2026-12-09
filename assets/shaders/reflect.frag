#version 430

in vec3 oWorldPos;
in vec3 oWorldNormal;
in vec2 oTexCoord;

layout (binding = 0) uniform sampler2D uDiffuseMap;

const int MAX_POINT_LIGHTS = 6;

uniform vec3 uCameraPos;
uniform vec3 uSunDirection;
uniform vec3 uSunColour;
uniform vec3 uSceneAmbient;

uniform vec3 uKa;
uniform vec3 uKd;
uniform vec3 uKs;
uniform float uShininess;

struct PointLight {
    vec3 position;
    vec3 colour;
};

uniform int uNumPoint;
uniform PointLight uPointLights[MAX_POINT_LIGHTS];

uniform bool uEnableReflection;
uniform samplerCube uSkybox;
uniform samplerCube uNightbox;
uniform float uNightMix;

out vec4 FragColor;

void main()
{
const float dapie = 3.14159265358979323846;

    vec3 N = normalize(oWorldNormal);
    vec3 L = normalize(uSunDirection);
    vec3 V = normalize(uCameraPos - oWorldPos);

    vec3 datex = texture(uDiffuseMap, oTexCoord).rgb;


    float NL = max(dot(N,L), 0.0);
    
    vec3 colour = uSceneAmbient * uKa * datex;
    

    if (NL > 0.0) {
        vec3 specular = vec3(0.0);
        vec3 diffuse = uSunColour * (uKd / dapie) * NL * datex;

        if (uShininess > 0.0) {
            vec3 H = normalize(L + V);
            float NH = max(dot(N,H), 0.0);
            float Factor = (uShininess + 2.0) / 8.0;
            specular = uKs * uSunColour * Factor * pow(NH, uShininess);
        };

        colour += diffuse + specular;
    };

    int count = min(uNumPoint, MAX_POINT_LIGHTS);
    for (int i = 0; i < count; ++i) {
        vec3 toLight = uPointLights[i].position - oWorldPos;
        float square = max(dot(toLight, toLight), 1e-4);
        float opp = 1.0 / square;

        vec3 L_poi = toLight * inversesqrt(square);
        float NL_poi = max(dot(N, L_poi), 0.0);

        if (NL_poi > 0.0) {
            vec3 specular = vec3(0.0);
            vec3 H_poi = normalize(L_poi + V);
            float NH_poi = max(dot(N, H_poi), 0.0);

            vec3 lightRad = uPointLights[i].colour * opp;
            vec3 diffuse = lightRad * (uKd / dapie) * NL_poi * datex;

            if (uShininess > 0.0) {
                float Factor = (uShininess + 2.0) / 8.0;
                specular = uKs * lightRad * Factor * pow(NH_poi, uShininess);
            };
            colour += diffuse + specular;
        };
    };
    
    if (uEnableReflection ) {
        vec3 I = normalize(oWorldPos - uCameraPos);
        vec3 R = reflect(I, N);
        vec3 dayEnv = texture(uSkybox, R).rgb;
        vec3 nightEnv = texture(uNightbox, R).rgb;
        vec3 envColour = mix(dayEnv, nightEnv, uNightMix);
        colour += envColour * uKs;
    }

    FragColor = vec4(colour, 1.0);
}

