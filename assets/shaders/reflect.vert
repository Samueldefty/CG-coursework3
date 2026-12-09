#version 430

layout (location = 0) in vec3 iPosition;
layout (location = 1) in vec3 iNormal;
layout (location = 2) in vec2 iTexCoord;

uniform mat4 uModel;
uniform mat4 uProjCameraWorld;

out vec3 oWorldPos;
out vec3 oWorldNormal;
out vec2 oTexCoord;


void main()
{
    vec4 worldPos4 = uModel * vec4(iPosition, 1.0);
    oWorldPos = worldPos4.xyz;

    mat3 normalMat = transpose(inverse(mat3(uModel)));
    oWorldNormal = normalize(normalMat * iNormal);

    oTexCoord = iTexCoord;
    gl_Position = uProjCameraWorld * worldPos4;
}
