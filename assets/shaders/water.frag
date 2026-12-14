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

uniform samplerCube uSkybox;
uniform samplerCube uNightbox;
uniform float uNightMix;
uniform float uTime;

out vec4 FragColor;


vec3 shading(vec3 N, vec3 L, vec3 V, vec3 radi, vec3 datex) {
    const float dapie = 3.14159265358979323846; 
    float NL = max(dot(N, L), 0.0);
    
    if (NL > 0.0) {
        vec3 specular = vec3(0.0);
        vec3 diffuse = radi * (uKd / dapie) * NL * datex;

        if (uShininess > 0.0) {
            vec3 H = normalize(L + V);
            float NH = max(dot(N,H), 0.0);
            float Factor = (uShininess + 2.0) / 8.0;
            specular = uKs * radi * Factor * pow(NH, uShininess);
        }

        return diffuse + specular;
    }
    return vec3(0.0);
}

float computeWater(vec3 worldPos, vec3 al){

    // height masking
    const float dalevel = -1.1;
    float heightMask = 1.0 - smoothstep(dalevel - 0.15, dalevel + 0.35, worldPos.y);

    // Rec 709 luminance
    float luma = dot(al, vec3(0.2126, 0.7152, 0.0722));
    
    // dark enough
    float darkMask = 1.0 - smoothstep(0.12, 0.3, luma);

    float colourMask = mix(0.5, 1.0, darkMask);
    return clamp(heightMask * colourMask, 0.0, 1.0);
}

void main()
{
    // BASE
    vec3 N = normalize(oWorldNormal);
    vec3 V = normalize(uCameraPos - oWorldPos);
    vec3 datex = texture(uDiffuseMap, oTexCoord).rgb;
    
    // ambient
    vec3 colour = uSceneAmbient * uKa * datex;

    // sun
    vec3 sL = normalize(uSunDirection);

    colour += shading(N, sL, V, uSunColour, datex);


    // POINT LIGHTS
    int count = min(uNumPoint, MAX_POINT_LIGHTS);
    for (int i = 0; i < count; ++i) {
        vec3 toLight = uPointLights[i].position - oWorldPos;
        float square = max(dot(toLight, toLight), 1e-4);
        vec3 L_poi = toLight * inversesqrt(square);
        vec3 lightRad = uPointLights[i].colour / square;

        colour += shading(N, L_poi, V, lightRad, datex);
    };
    
    // level
    float watering = computeWater(oWorldPos, datex);

    if (watering > 0.001) {
        float w1 = sin(oWorldPos.x * 0.45 + uTime * 1.4) * cos(oWorldPos.z * 0.45 - uTime * 1.1);
        float w2 = sin((oWorldPos.x + oWorldPos.z) * 1.1 - uTime * 2.0);
        vec3 rippleN = normalize(N + vec3(w1 * 0.04 + w2 * 0.02, 0.0, w2 * 0.04 - w1 * 0.02));

        vec3 I = normalize(oWorldPos - uCameraPos);
        vec3 R = reflect(I, rippleN);
        R.y = abs(R.y);

        vec3 dayEnv = texture(uSkybox, R).rgb;
        vec3 nightEnv = texture(uNightbox, R).rgb;
        vec3 envColour = mix(dayEnv, nightEnv, uNightMix);

        float fre = pow(1.0 - max(dot(rippleN, V), 0.0), 3.0);
        float stre = mix(0.1, 0.35, fre);

        colour += envColour * stre * watering;
    }

    FragColor = vec4(colour, 1.0);
}

